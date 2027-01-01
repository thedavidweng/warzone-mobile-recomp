//go:build unix

package game

import (
	"archive/tar"
	"bytes"
	"compress/gzip"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"runtime"
	"slices"
	"strings"
	"testing"

	"github.com/ulikunitz/xz"
)

// fakePython stands in for the scripts in tools/: it records its arguments and leaves what they would leave.
const fakePython = `#!/bin/sh
: "${PYTHONDONTWRITEBYTECODE:?}"
shift
script=$(basename "$1"); shift
echo "$script $*" >> "$WZM_TEST_CALLS"
case $script in
target_detect.py) echo "{\"matched_target\": \"${WZM_TEST_TARGET:-4.5.2}\"}" ;;
cdn_backup.py)
  echo "@progress maps 5 10"
  if [ "$WZM_TEST_OFFLINE" ]; then exit 1; fi
  streams=3; case $* in *--skip-streams*) streams=0 ;; esac
  skins=false; case $* in *--skip-skins*) skins=true ;; esac
  maps=; case $* in *"--skip-scenario maps_sierra"*) maps='"maps_sierra"' ;; esac
  echo "{\"total_shards\": 2, \"failed_shards\": 0, \"total_streams\": $streams, \"failed_streams\": 0, \"skipped_scenarios\": [$maps], \"skipped_skins\": $skins}" > "$4/backup_summary.json" ;;
build_wzm.py)
  echo "@progress compile 1 2"
  echo "compiler output"
  if [ "$WZM_TEST_FAIL" ]; then exit 1; fi
  if [ "$WZM_TEST_HANG" ]; then sleep 30 & echo $! > "$WZM_TEST_HANG"; wait; fi
  mkdir -p "$4/run" "$4/build"
  printf '#!/bin/sh\necho started\nexit 3\n' > "$4/run/launch.sh"; chmod +x "$4/run/launch.sh" ;;
esac
`

func write(t *testing.T, path, data string) {
	t.Helper()
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, []byte(data), 0o755); err != nil {
		t.Fatal(err)
	}
}

func newGame(t *testing.T) (*Game, func() string) {
	t.Helper()
	root := t.TempDir()
	for _, dir := range []string{"recompiler", "runtime", "targets", "tools"} {
		write(t, filepath.Join(root, "kit", dir, "source"), dir)
	}
	g, err := Open(filepath.Join(root, "kit"), filepath.Join(root, "config.json"), filepath.Join(root, "game"))
	if err != nil {
		t.Fatal(err)
	}
	g.Settings.APK = "game.apkm"
	for _, c := range platformComponents() {
		write(t, filepath.Join(root, "ready", c.name+".sha256"), c.sha256)
		write(t, filepath.Join(root, "ready", c.name, "file"), "")
	}
	write(t, filepath.Join(root, "ready", "python", "bin", "python3"), fakePython)
	if err := os.MkdirAll(g.Settings.Dir, 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.Rename(filepath.Join(root, "ready"), g.path("tools")); err != nil {
		t.Fatal(err)
	}
	if runtime.GOOS == "linux" {
		for _, tool := range []string{"clang", "clang++", "llvm-objdump", "ld.lld", "pkg-config"} {
			write(t, filepath.Join(root, "bin", tool), "#!/bin/sh\n")
		}
		t.Setenv("PATH", filepath.Join(root, "bin")+":"+os.Getenv("PATH"))
	}
	calls := filepath.Join(root, "calls")
	t.Setenv("WZM_TEST_CALLS", calls)
	return g, func() string {
		data, _ := os.ReadFile(calls)
		_ = os.Remove(calls)
		var names []string
		for line := range strings.Lines(string(data)) {
			names = append(names, strings.Fields(line)[0])
		}
		return strings.Join(names, " ")
	}
}

func ignore(Progress) {}

func TestInstallThenUpdateThenRepair(t *testing.T) {
	g, calls := newGame(t)
	var seen []Progress
	if err := g.Install(t.Context(), func(p Progress) { seen = append(seen, p) }); err != nil {
		t.Fatal(err)
	}
	if got := calls(); got != "target_detect.py cdn_backup.py build_wzm.py" {
		t.Fatalf("calls: %s", got)
	}
	for _, want := range []Progress{{StepMaps, 5, 10}, {StepCompile, 1, 2}} {
		if !slices.Contains(seen, want) {
			t.Errorf("%v not reported in %v", want, seen)
		}
	}
	if log, _ := os.ReadFile(g.LogPath()); !strings.Contains(string(log), "compiler output") || strings.Contains(string(log), "@progress") {
		t.Errorf("log: %q", log)
	}
	if g.State() != Ready {
		t.Fatalf("state %v after installing", g.State())
	}

	write(t, filepath.Join(g.Kit, "runtime", "source"), "newer")
	if g.State() != Outdated {
		t.Fatalf("state %v with newer sources", g.State())
	}
	if err := g.Install(t.Context(), ignore); err != nil {
		t.Fatal(err)
	}
	if got := calls(); got != "target_detect.py build_wzm.py" {
		t.Errorf("an update downloaded the content again: %s", got)
	}

	write(t, g.path("run", "wzm_settings.ini"), "[graphics]")
	write(t, g.path("run", "pipeline_cache.bin"), "shaders")
	if err := errors.Join(g.ClearShaders(), g.ClearShaders(), g.RepairContent(t.Context(), ignore), g.Rebuild(t.Context(), ignore)); err != nil {
		t.Fatal(err)
	}
	if exists(g.path("run", "pipeline_cache.bin")) || !exists(g.path("run", "wzm_settings.ini")) || g.State() != Ready {
		t.Errorf("after the repairs: state %v", g.State())
	}
}

func TestFailedRebuildIsNotReady(t *testing.T) {
	g, _ := newGame(t)
	if err := g.Install(t.Context(), func(Progress) {}); err != nil {
		t.Fatal(err)
	}
	t.Setenv("WZM_TEST_FAIL", "1")
	if err := g.Rebuild(t.Context(), func(Progress) {}); !errors.Is(err, ErrBuild) {
		t.Fatalf("got %v", err)
	}
	if s := g.State(); s != Unfinished {
		t.Errorf("state %v without a build", s)
	}
}

func TestInstallFailures(t *testing.T) {
	t.Run("another game version", func(t *testing.T) {
		g, calls := newGame(t)
		t.Setenv("WZM_TEST_TARGET", "3.10")
		if err := g.Install(t.Context(), ignore); !errors.Is(err, ErrUnsupportedAPK) {
			t.Errorf("error %v", err)
		}
		if got := calls(); got != "target_detect.py" {
			t.Errorf("went on with %s", got)
		}
	})
	t.Run("offline", func(t *testing.T) {
		g, _ := newGame(t)
		t.Setenv("WZM_TEST_OFFLINE", "1")
		if err := g.Install(t.Context(), ignore); !errors.Is(err, ErrContent) || g.State() != Unfinished {
			t.Errorf("error %v, state %v", err, g.State())
		}
	})
}

func TestCancelStopsTheCompilers(t *testing.T) {
	g, _ := newGame(t)
	pidFile := filepath.Join(t.TempDir(), "pid")
	t.Setenv("WZM_TEST_HANG", pidFile)
	ctx, cancel := context.WithCancel(t.Context())
	err := g.Install(ctx, func(p Progress) {
		if p.Step == StepCompile {
			go func() {
				for !exists(pidFile) {
					runtime.Gosched()
				}
				cancel()
			}()
		}
	})
	if !errors.Is(err, context.Canceled) || g.State() != Unfinished {
		t.Errorf("error %v, state %v", err, g.State())
	}
}

func TestPlayReportsHowTheGameEnded(t *testing.T) {
	g, _ := newGame(t)
	if err := g.Install(t.Context(), ignore); err != nil {
		t.Fatal(err)
	}
	if err := g.Play(); err == nil {
		t.Error("exit status 3 was not reported")
	}
	if log, _ := os.ReadFile(g.GameLogPath()); string(log) != "started\n" {
		t.Errorf("game log %q", log)
	}
}

func TestComponentDownload(t *testing.T) {
	t.Run("gzip", func(t *testing.T) {
		testComponentDownload(t, func(w io.Writer) (io.WriteCloser, error) { return gzip.NewWriter(w), nil })
	})
	t.Run("xz", func(t *testing.T) {
		testComponentDownload(t, func(w io.Writer) (io.WriteCloser, error) { return xz.NewWriter(w) })
	})
}

func testComponentDownload(t *testing.T, compress func(io.Writer) (io.WriteCloser, error)) {
	var archive bytes.Buffer
	gz, err := compress(&archive)
	if err != nil {
		t.Fatal(err)
	}
	tw := tar.NewWriter(gz)
	for name, data := range map[string]string{"top/keep/file": "data", "top/other": "no"} {
		if err := tw.WriteHeader(&tar.Header{Name: name, Size: int64(len(data)), Mode: 0o755, Typeflag: tar.TypeReg}); err != nil {
			t.Fatal(err)
		}
		_, _ = tw.Write([]byte(data))
	}
	if err := tw.WriteHeader(&tar.Header{Name: "top/keep/same", Linkname: "top/keep/file", Typeflag: tar.TypeLink}); err != nil {
		t.Fatal(err)
	}
	if err := errors.Join(tw.Close(), gz.Close()); err != nil {
		t.Fatal(err)
	}
	requests := 0
	srv := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, _ *http.Request) {
		requests++
		_, _ = w.Write(archive.Bytes())
	}))
	defer srv.Close()
	sum := sha256.Sum256(archive.Bytes())
	good := component{"tool", srv.URL + "/tool", hex.EncodeToString(sum[:]), int64(archive.Len()), "top/keep"}
	dir := t.TempDir()
	var done int64
	for range 2 {
		if err := installComponents(t.Context(), dir, []component{good}, func(n, _ int64) { done = n }); err != nil {
			t.Fatal(err)
		}
	}
	if data, _ := os.ReadFile(filepath.Join(dir, "tool", "same")); string(data) != "data" || requests != 1 || done != good.size {
		t.Errorf("file %q, %d requests, %d bytes reported", data, requests, done)
	}

	bad := good
	bad.name, bad.sha256 = "bad", strings.Repeat("0", 64)
	if err := installComponents(t.Context(), dir, []component{bad}, func(int64, int64) {}); err == nil || exists(filepath.Join(dir, "bad")) {
		t.Errorf("a damaged download was installed: %v", err)
	}
}

func TestInstallDirNeverTakesOverAFolderInUse(t *testing.T) {
	picked := t.TempDir()
	if got := InstallDir(picked); got != picked {
		t.Errorf("empty folder: %s", got)
	}
	write(t, filepath.Join(picked, "build", "mine"), "")
	if got := InstallDir(picked); got != filepath.Join(picked, folderName) {
		t.Errorf("folder in use: %s", got)
	}
	write(t, filepath.Join(picked, "installed.json"), "{}")
	if got := InstallDir(picked); got != picked {
		t.Errorf("installation: %s", got)
	}
}

func TestDownloadAddsWhatWasLeftOut(t *testing.T) {
	g, calls := newGame(t)
	g.Settings.Parts = Parts{}
	if err := g.Install(t.Context(), ignore); err != nil {
		t.Fatal(err)
	}
	calls()
	if err := g.Install(t.Context(), ignore); err != nil {
		t.Fatal(err)
	}
	if got := calls(); got != "target_detect.py build_wzm.py" {
		t.Errorf("content that is complete was downloaded again: %s", got)
	}
	want := Parts{Verdansk: true}
	t.Setenv("WZM_TEST_OFFLINE", "1")
	if err := g.Download(t.Context(), want, ignore); !errors.Is(err, ErrContent) || g.Settings.Parts != (Parts{}) {
		t.Errorf("error %v, parts %v after a failed download", err, g.Settings.Parts)
	}
	t.Setenv("WZM_TEST_OFFLINE", "")
	calls()
	if err := g.Download(t.Context(), want, ignore); err != nil {
		t.Fatal(err)
	}
	if got := calls(); got != "target_detect.py cdn_backup.py" {
		t.Errorf("calls: %s", got)
	}
	saved, err := Open(g.Kit, g.ConfigPath, "")
	if err != nil || saved.Settings.Parts != want || g.State() != Ready {
		t.Errorf("saved %+v, state %v, error %v", saved.Settings, g.State(), err)
	}
}

func TestSettingsOfOlderVersionsKeepTheirMeaning(t *testing.T) {
	config := filepath.Join(t.TempDir(), "config.json")
	write(t, config, `{"textures": false}`)
	g, err := Open("", config, "")
	if err != nil {
		t.Fatal(err)
	}
	// Such an installation has Verdansk, and no textures or skins.
	if !(Parts{Verdansk: true}).covers(g.Settings.Parts) || (Parts{}).covers(g.Settings.Parts) {
		t.Errorf("wants %+v", g.Settings.Parts)
	}
}

func TestSpaceNeededGrowsWithTheClusters(t *testing.T) {
	all := Parts{true, true, true}
	// The content takes 81 GB on a drive with clusters of 128 KB, as large exFAT drives have.
	if need := SpaceNeeded(false, all, Drive{Cluster: 131072}); need < 91e9 || need > 105e9 {
		t.Errorf("%d bytes", need)
	}
	if need := SpaceNeeded(false, all, Drive{Cluster: 4096}); need != 38.35e9 {
		t.Errorf("%d bytes", need)
	}
}
