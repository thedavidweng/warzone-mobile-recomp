package game

import (
	"bufio"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"slices"
	"strconv"
	"strings"
	"sync"
)

type Step string

const (
	StepTools     Step = "tools"
	StepVerify    Step = "verify"
	StepMaps      Step = "maps"
	StepTextures  Step = "textures"
	StepExtract   Step = "extract"
	StepTranslate Step = "translate"
	StepCompile   Step = "compile"
	StepLink      Step = "link"
)

// Progress is how far a step got. Total is 0 while it is unknown.
type Progress struct {
	Step        Step
	Done, Total int64
}

var (
	ErrNoCompiler     = errors.New("no C compiler")
	ErrNoSDL          = errors.New("no SDL2")
	ErrUnsupportedAPK = errors.New("unsupported game version")
	ErrContent        = errors.New("some game content could not be downloaded")
	ErrBuild          = errors.New("the build failed")
)

// SpaceError reports a disk without room for the installation, in bytes.
type SpaceError struct{ Need, Free uint64 }

func (e *SpaceError) Error() string {
	return fmt.Sprintf("%d bytes needed, %d free", e.Need, e.Free)
}

const (
	supportedTarget = "4.5.2"
	verdanskName    = "maps_sierra" // in the game's list of downloads
	buildSpace      = 10_000_000_000
	usualCluster    = 4096
)

// Download is the size of a part on a drive with clusters of 4 KB. Larger clusters add their rest for each file.
type Download struct{ bytes, files uint64 }

var (
	Required = Download{10_000_000_000, 25_000}
	Verdansk = Download{2_650_000_000, 24_600} // with its textures
	Textures = Download{8_500_000_000, 99_000}
	Skins    = Download{7_200_000_000, 331_000}
)

// On is the room a part takes on a drive, in bytes.
func (d Download) On(drive Drive) uint64 {
	return d.bytes + d.files*(max(drive.Cluster, usualCluster)-usualCluster)
}

func (p Parts) on(drive Drive) uint64 {
	var need uint64
	if p.Verdansk {
		need += Verdansk.On(drive)
	}
	if p.Textures {
		need += Textures.On(drive)
	}
	if p.Skins && p.Textures {
		need += Skins.On(drive)
	}
	return need
}

// SpaceNeeded is the room a first installation takes on a drive, in bytes.
func SpaceNeeded(ownContent bool, p Parts, d Drive) uint64 {
	if ownContent {
		return buildSpace
	}
	return buildSpace + Required.On(d) + p.on(d)
}

// Install does what is missing: build tools, game content, build. It can be stopped and run again.
func (g *Game) Install(ctx context.Context, report func(Progress)) error {
	if g.State() == NotInstalled {
		drive, err := DriveOf(g.Settings.Dir)
		if err != nil {
			return err
		}
		if need := SpaceNeeded(g.Settings.Content != "", g.Settings.Parts, drive); drive.Free < need {
			return &SpaceError{Need: need, Free: drive.Free}
		}
	}
	return g.run(ctx, report, func(r *runner) error {
		if err := r.prepare(); err != nil {
			return err
		}
		if err := r.content(false); err != nil {
			return err
		}
		return r.build()
	})
}

// Download adds optional parts to an installed game. The settings change only when everything arrived.
func (g *Game) Download(ctx context.Context, parts Parts, report func(Progress)) error {
	drive, err := DriveOf(g.contentDir())
	if err != nil {
		return err
	}
	if need := parts.on(drive) - g.Settings.Parts.on(drive); drive.Free < need {
		return &SpaceError{Need: need, Free: drive.Free}
	}
	next := *g
	next.Settings.Parts = parts
	err = next.run(ctx, report, func(r *runner) error {
		if err := r.prepare(); err != nil {
			return err
		}
		return r.content(false)
	})
	if err != nil {
		return err
	}
	g.Settings.Parts = parts
	return g.Save()
}

// RepairContent checks the maps on disk and downloads damaged or missing files again.
func (g *Game) RepairContent(ctx context.Context, report func(Progress)) error {
	return g.run(ctx, report, func(r *runner) error {
		if err := r.prepare(); err != nil {
			return err
		}
		return r.content(true)
	})
}

// Rebuild builds the game from nothing. Content, settings and saves stay.
func (g *Game) Rebuild(ctx context.Context, report func(Progress)) error {
	return g.run(ctx, report, func(r *runner) error {
		if err := r.prepare(); err != nil {
			return err
		}
		for _, path := range []string{g.stampPath(), g.path("build"), g.path("translated")} {
			if err := os.RemoveAll(path); err != nil {
				return err
			}
		}
		return r.build()
	})
}

// ClearShaders removes the compiled shaders. The game makes them again while playing.
func (g *Game) ClearShaders() error {
	err := os.Remove(g.path("run", "pipeline_cache.bin"))
	if errors.Is(err, os.ErrNotExist) {
		return nil
	}
	return err
}

type runner struct {
	*Game
	ctx    context.Context
	report func(Progress)
	log    io.Writer
}

func (g *Game) run(ctx context.Context, report func(Progress), work func(*runner) error) error {
	if err := os.MkdirAll(g.path("tools"), 0o755); err != nil {
		return err
	}
	log, err := os.Create(g.LogPath())
	if err != nil {
		return err
	}
	err = work(&runner{Game: g, ctx: ctx, report: report, log: log})
	if ctx.Err() != nil {
		err = ctx.Err()
	}
	if err != nil {
		_, _ = fmt.Fprintln(log, "stopped:", err)
	}
	return errors.Join(err, log.Close())
}

func (r *runner) prepare() error {
	if _, _, err := compiler(r.path("tools")); err != nil {
		return err
	}
	r.report(Progress{Step: StepTools})
	err := installComponents(r.ctx, r.path("tools"), platformComponents(), func(done, total int64) {
		r.report(Progress{StepTools, done, total})
	})
	if err != nil {
		return err
	}
	out, err := r.python("target_detect.py", r.Settings.APK).Output()
	if err != nil {
		_, _ = r.log.Write(stderrOf(err))
		return ErrUnsupportedAPK
	}
	var found struct {
		Target string `json:"matched_target"`
	}
	if err := json.Unmarshal(out, &found); err != nil {
		return err
	}
	if found.Target != supportedTarget {
		_, _ = r.log.Write(out)
		return ErrUnsupportedAPK
	}
	return nil
}

func stderrOf(err error) []byte {
	var exit *exec.ExitError
	if errors.As(err, &exit) {
		return exit.Stderr
	}
	return []byte(err.Error() + "\n")
}

func (r *runner) content(verify bool) error {
	dir := r.contentDir()
	if err := os.MkdirAll(filepath.Join(dir, "cdn_cache"), 0o755); err != nil {
		return err
	}
	if !verify && r.contentComplete() {
		return nil
	}
	r.report(Progress{Step: StepMaps})
	args := []string{"--apk", r.Settings.APK, "--out", dir, "--progress"}
	if verify {
		args = append(args, "--verify")
	}
	if !r.Settings.Verdansk {
		args = append(args, "--skip-scenario", verdanskName)
	}
	if !r.Settings.Textures {
		args = append(args, "--skip-streams")
	}
	if !r.Settings.Skins {
		args = append(args, "--skip-skins")
	}
	if err := r.follow(r.python("cdn_backup.py", args...)); err != nil {
		return fmt.Errorf("%w: %w", ErrContent, err)
	}
	return nil
}

// contentComplete reads the summary that cdn_backup.py leaves, so that an update does not look at every file again.
func (r *runner) contentComplete() bool {
	data, err := os.ReadFile(filepath.Join(r.contentDir(), "backup_summary.json"))
	if err != nil {
		return false
	}
	var s struct {
		Shards        int `json:"total_shards"`
		FailedShards  int `json:"failed_shards"`
		Streams       int `json:"total_streams"`
		FailedStreams int `json:"failed_streams"`
		// Summaries of older versions have no list of what was left out, because nothing was.
		Skipped      []string `json:"skipped_scenarios"`
		SkippedSkins bool     `json:"skipped_skins"`
	}
	if json.Unmarshal(data, &s) != nil {
		return false
	}
	have := Parts{Verdansk: !slices.Contains(s.Skipped, verdanskName), Textures: s.Streams > 0, Skins: !s.SkippedSkins}
	return s.Shards > 0 && s.FailedShards == 0 && s.FailedStreams == 0 && have.covers(r.Settings.Parts)
}

func (r *runner) build() error {
	toolchain, env, err := compiler(r.path("tools"))
	if err != nil {
		return err
	}
	args := []string{
		"--apk", r.Settings.APK, "--out", r.Settings.Dir, "--cdn-dir", r.contentDir(),
		"--jobs", strconv.Itoa(buildJobs()), "--progress",
	}
	if toolchain != "" {
		args = append(args, "--toolchain", toolchain)
	}
	if runtime.GOOS == "darwin" || runtime.GOOS == "linux" && toolchain != "" {
		args = append(args, "--libs", r.path("tools"))
	}
	cmd := r.python("build_wzm.py", args...)
	cmd.Env = append(cmd.Env, env...)
	if err := r.follow(cmd); err != nil {
		return fmt.Errorf("%w: %w", ErrBuild, err)
	}
	return r.markInstalled()
}

// buildJobs leaves a core for the user. Each job needs up to 1.5 GB of memory, a few files 4.5 GB, which more jobs would not leave.
func buildJobs() int { return min(max(runtime.NumCPU()-1, 1), 8) }

func (r *runner) python(script string, args ...string) *exec.Cmd {
	bin := r.path("tools", "python", "bin", "python3")
	if runtime.GOOS == "windows" {
		bin = r.path("tools", "python", "python.exe")
	}
	cmd := exec.CommandContext(r.ctx, bin, append([]string{"-u", filepath.Join(r.Kit, "tools", script)}, args...)...)
	// A cache file beside the scripts would break the signature of the app. The scripts start more Pythons, so -B is not enough.
	cmd.Env = append(os.Environ(), "PYTHONUTF8=1", "PYTHONDONTWRITEBYTECODE=1")
	ownGroup(cmd)
	return cmd
}

// follow runs a script, keeps its output in the log and reports its progress lines.
func (r *runner) follow(cmd *exec.Cmd) error {
	out, in, err := os.Pipe()
	if err != nil {
		return err
	}
	cmd.Stdout, cmd.Stderr = in, in
	if err := errors.Join(cmd.Start(), in.Close()); err != nil {
		_ = out.Close()
		return err
	}
	var reading sync.WaitGroup
	reading.Go(func() {
		lines := bufio.NewReader(out)
		for {
			line, err := lines.ReadString('\n')
			if p, ok := parseProgress(line); ok {
				r.report(p)
			} else {
				_, _ = io.WriteString(r.log, line)
			}
			if err != nil {
				return
			}
		}
	})
	err = cmd.Wait()
	reading.Wait()
	return errors.Join(err, out.Close())
}

func parseProgress(line string) (Progress, bool) {
	f := strings.Fields(line)
	if len(f) != 4 || f[0] != "@progress" {
		return Progress{}, false
	}
	done, err1 := strconv.ParseInt(f[2], 10, 64)
	total, err2 := strconv.ParseInt(f[3], 10, 64)
	return Progress{Step(f[1]), done, total}, err1 == nil && err2 == nil
}

// Play starts the game and waits until it ends.
func (g *Game) Play() error {
	log, err := os.Create(g.GameLogPath())
	if err != nil {
		return err
	}
	cmd := exec.Command(g.launchScript())
	cmd.Stdout, cmd.Stderr = log, log
	ownGroup(cmd)
	return errors.Join(cmd.Run(), log.Close())
}
