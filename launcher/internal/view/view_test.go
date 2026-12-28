//go:build unix

package view

import (
	"context"
	"image/png"
	"os"
	"path/filepath"
	"testing"

	"github.com/egoist/mygo/ui"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/internal/game"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/locales"
)

type host struct {
	file, folder, opened string
	playing              []bool
	queue                chan func()
}

func (h *host) Update(fn func())      { h.queue <- fn }
func (h *host) PickFile() string      { return h.file }
func (h *host) PickFolder() string    { return h.folder }
func (h *host) OpenPath(path string)  { h.opened = path }
func (h *host) Working(bool, float64) {}
func (h *host) Playing(on bool)       { h.playing = append(h.playing, on) }
func (h *host) CheckForUpdates()      {}

type harness struct {
	*testing.T
	*host
	app *App
	tt  *ui.Tester
}

func open(t *testing.T) *harness {
	t.Helper()
	root := t.TempDir()
	for _, dir := range []string{"recompiler", "runtime", "targets", "tools"} {
		if err := os.MkdirAll(filepath.Join(root, "kit", dir), 0o755); err != nil {
			t.Fatal(err)
		}
	}
	g, err := game.Open(filepath.Join(root, "kit"), filepath.Join(root, "config.json"), filepath.Join(root, "Warzone Mobile Recompiled"))
	if err != nil {
		t.Fatal(err)
	}
	h := &harness{T: t, host: &host{queue: make(chan func(), 8)}}
	h.app = New(g, h.host, "1.2.3")
	h.tt = ui.NewTester(h.app.View, 760, 640)
	t.Cleanup(func() {
		if u := h.tt.Untracked(); len(u) > 0 {
			t.Errorf("signals read once: %v", u)
		}
	})
	return h
}

func (h *harness) click(label string) {
	h.Helper()
	if err := h.tt.Click(label); err != nil {
		h.Fatal(err)
	}
}

// settle runs what a goroutine sent to the window.
func (h *harness) settle() {
	(<-h.queue)()
	h.tt.Frame()
}

func (h *harness) want(texts ...string) {
	h.Helper()
	for _, text := range texts {
		if !h.tt.HasText(text) {
			h.Errorf("%q is not shown: %q", text, h.tt.Texts())
		}
	}
}

// shot saves what the window shows when WZM_SHOTS names a folder.
func (h *harness) shot(name string) {
	dir := os.Getenv("WZM_SHOTS")
	if dir == "" {
		return
	}
	for _, dark := range []bool{true, false} {
		h.tt.SetDark(dark)
		h.tt.SetScale(2)
		h.tt.Frame()
		mode := map[bool]string{true: "dark", false: "light"}[dark]
		f, err := os.Create(filepath.Join(dir, name+"-"+mode+".png"))
		if err != nil {
			h.Fatal(err)
		}
		if err := png.Encode(f, h.tt.Image()); err != nil {
			h.Fatal(err)
		}
		_ = f.Close()
	}
}

func (h *harness) installed() {
	h.Helper()
	dir := h.app.game.Settings.Dir
	if err := os.MkdirAll(filepath.Join(dir, "run"), 0o755); err != nil {
		h.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "run", "launch.sh"), []byte("#!/bin/sh\nexit 1\n"), 0o755); err != nil {
		h.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "installed.json"), []byte("{}"), 0o600); err != nil {
		h.Fatal(err)
	}
	h.app.showState()
	h.tt.Frame()
}

func TestChooseTheGameFile(t *testing.T) {
	h := open(t)
	h.want(locales.FileHint(), locales.PartRequired(), "10.0 GB", locales.SpaceNote("38.4 GB"))
	h.shot("setup")
	h.click(locales.Install())
	if h.app.Busy() {
		t.Fatal("installs without a game file")
	}

	h.tt.DropFiles(ui.Point{X: 380, Y: 300}, "/tmp/photo.png")
	h.want(locales.FileInvalid())
	h.shot("setup-problem")

	h.file = "/tmp/warzone.apkm"
	h.click(locales.Choose())
	h.settle()
	h.want("warzone.apkm")
	if h.tt.HasText(locales.FileInvalid()) {
		t.Error("the old problem still shows")
	}

	h.click(locales.PartRequired())
	h.click(locales.PartSkins())
	h.want(locales.SpaceNote("31.1 GB"))
	h.click(locales.PartTextures())
	h.want(locales.SpaceNote("22.6 GB"))
	if h.tt.HasText(locales.PartSkins()) {
		t.Error("offers skins without textures")
	}
	h.click(locales.PartVerdansk())
	h.want(locales.SpaceNote("20.0 GB"))
	h.shot("setup-smallest")

	h.folder = t.TempDir()
	h.click(locales.ContentUse())
	h.settle()
	h.want(locales.ContentInvalid())
	if err := os.MkdirAll(filepath.Join(h.folder, "shard_cache", "xxh64"), 0o755); err != nil {
		t.Fatal(err)
	}
	h.click(locales.ContentUse())
	h.settle()
	h.want(locales.ContentReset(), locales.SpaceNote("10.0 GB"))
}

func TestProgressWhileInstalling(t *testing.T) {
	h := open(t)
	h.app.page.Set(pageWorking)
	for _, p := range []game.Progress{
		{Step: game.StepMaps, Done: 1, Total: 12e9},
		{Step: game.StepMaps, Done: 4.2e9, Total: 12e9},
	} {
		h.app.report(p)
	}
	h.settle()
	h.want(locales.StageContent(), locales.ProgressBytes("4.2 GB", "12.0 GB"))
	h.shot("content")
	h.app.report(game.Progress{Step: game.StepCompile, Done: 480, Total: 1204})
	h.settle()
	h.want(locales.ProgressFiles("480", "1204"))
	h.shot("compile")
}

func TestPlayAndCrash(t *testing.T) {
	h := open(t)
	h.installed()
	h.want(locales.OutdatedTitle(), locales.UpdateGame(), locales.RepairShaders())
	h.shot("outdated")
	h.click(locales.Play())
	h.want(locales.PlayingTitle())
	h.settle()
	h.want(locales.ErrorCrash())
	if len(h.playing) != 2 || !h.playing[0] || h.playing[1] {
		t.Errorf("the window was hidden and shown as %v", h.playing)
	}
	h.click(locales.OpenLog())
	if filepath.Base(h.opened) != "game.log" {
		t.Errorf("opened %q", h.opened)
	}
	h.click(locales.RepairShaders())
	h.want(locales.RepairShadersDone())
	h.app.page.Set(pageReady)
	h.tt.Frame()
	h.shot("ready")
	h.click(locales.RepairRebuild())
	h.want(locales.RebuildAsk())
	h.shot("rebuild")
}

func TestReadyOffersWhatWasLeftOut(t *testing.T) {
	h := open(t)
	h.app.game.Settings.Parts = game.Parts{Textures: true}
	h.installed()
	h.app.page.Set(pageReady)
	h.tt.Frame()
	h.want(locales.MissingTitle(), locales.PartVerdansk(), locales.PartSkins())
	if h.tt.HasText(locales.PartTextures()) {
		t.Error("offers textures again")
	}
	h.shot("ready-missing")
}

func TestCloseStopsTheWork(t *testing.T) {
	h := open(t)
	ended := false
	h.app.start(jobInstall, func(ctx context.Context, _ func(game.Progress)) error {
		<-ctx.Done()
		ended = true
		return ctx.Err()
	}, "")
	h.app.Close()
	if !ended {
		t.Error("closed while the work goes on")
	}
}

func TestFolderThatCannotBeWritten(t *testing.T) {
	h := open(t)
	before := h.app.dir.Peek()
	h.folder = t.TempDir()
	if err := os.Chmod(h.folder, 0o500); err != nil {
		t.Fatal(err)
	}
	h.click(locales.Change())
	h.settle()
	h.want(locales.FolderReadOnly())
	if h.app.dir.Peek() != before {
		t.Errorf("installs in %s", h.app.dir.Peek())
	}
}
