//go:build unix

package view

import (
	"context"
	"fmt"
	"image/png"
	"os"
	"path/filepath"
	"slices"
	"testing"
	"time"

	"github.com/egoist/mygo/i18n"
	"github.com/egoist/mygo/plugins/game/gamepad"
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
func (h *host) UpdateLauncher(context.Context, func(int64, int64)) (bool, error) {
	return false, nil
}

// WZM_LANG shows the pages in another language than the system's.
func init() {
	if tag := os.Getenv("WZM_LANG"); tag != "" {
		i18n.SetLocaleFunc(func() string { return tag })
	}
}

type harness struct {
	*testing.T
	*host
	app *App
	tt  *ui.Tester
}

func open(t *testing.T) *harness { return openIn(t, false) }

func openIn(t *testing.T, console bool) *harness {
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
	h.app = New(g, h.host, "1.2.3", console)
	h.tt = ui.NewTester(h.app.View, 1120, 700)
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
	h.Helper()
	select {
	case fn := <-h.queue:
		fn()
	case <-time.After(10 * time.Second):
		h.Fatal("nothing happened")
	}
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

// shot saves what windows of several sizes show when WZM_SHOTS names a folder. The Steam Deck's screen is 1280x800.
func (h *harness) shot(name string) {
	dir := os.Getenv("WZM_SHOTS")
	if dir == "" {
		return
	}
	for _, size := range [][2]float32{{760, 520}, {1120, 700}, {1280, 800}, {1728, 1080}} {
		h.tt.Resize(size[0], size[1])
		h.tt.Advance(time.Second)
		f, err := os.Create(filepath.Join(dir, fmt.Sprintf("%s-%s-%.0f.png", name, i18n.Locale(), size[0])))
		if err != nil {
			h.Fatal(err)
		}
		if err := png.Encode(f, h.tt.Image()); err != nil {
			h.Fatal(err)
		}
		_ = f.Close()
	}
	h.tt.Resize(1120, 700)
	h.tt.Frame()
}

// press does what a controller's buttons do.
func (h *harness) press(cmds ...command) {
	for _, cmd := range cmds {
		h.app.command([]command{cmd})
		h.tt.Advance(100 * time.Millisecond)
	}
}

func (h *harness) wantFocus(label string) {
	h.Helper()
	if !h.tt.Focused(label) {
		on := "nothing"
		for _, text := range h.tt.Texts() {
			if h.tt.Focused(text) {
				on = text
			}
		}
		h.Fatalf("the focus is on %q, not on %q", on, label)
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
	h.shot("setup-empty")
	h.click(locales.Install())
	if h.app.Busy() {
		t.Fatal("installs without a game file")
	}

	h.tt.DropFiles(ui.Point{X: 380, Y: 300}, "/tmp/photo.png")
	h.want(locales.FileInvalid())
	h.shot("setup-problem")

	h.file = "/tmp/warzone-mobile-4.5.2.apkm"
	h.click(locales.Choose())
	h.settle()
	h.want("warzone-mobile-4.5.2.apkm")
	if h.tt.HasText(locales.FileInvalid()) {
		t.Error("the old problem still shows")
	}
	h.shot("setup")

	h.click(locales.PartRequired())
	h.click(locales.PartSkins())
	h.want(locales.SpaceNote("31.1 GB"), locales.PartLater())
	h.click(locales.PartTextures())
	h.want(locales.SpaceNote("22.6 GB"))
	h.click(locales.PartSkins())
	h.want(locales.SpaceNote("38.4 GB"))
	h.click(locales.PartTextures())
	h.want(locales.SpaceNote("22.6 GB"))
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
	h.want(locales.WorkingTitle(), locales.StageContent(), locales.ProgressBytes("4.2 GB", "12.0 GB"))
	h.shot("content")
	h.app.report(game.Progress{Step: game.StepTranslate})
	h.settle()
	h.shot("translate")
	h.app.report(game.Progress{Step: game.StepCompile, Done: 480, Total: 1204})
	h.settle()
	h.want(locales.ProgressFiles("480", "1204"), locales.BuildNote())
	h.shot("compile")
}

func TestPlayAndCrash(t *testing.T) {
	h := open(t)
	h.installed()
	h.want(locales.UpdateGame(), locales.UpdateNote(), locales.Installed())
	h.shot("outdated")
	h.click(locales.Play())
	h.want(locales.PlayingTitle())
	h.shot("playing")
	h.settle()
	h.want(locales.ErrorCrash())
	if len(h.playing) != 2 || !h.playing[0] || h.playing[1] {
		t.Errorf("the window was hidden and shown as %v", h.playing)
	}
	h.app.page.Set(pageReady)
	h.tt.Frame()
	h.shot("crash")
	h.click(locales.OpenLog())
	if filepath.Base(h.opened) != "game.log" {
		t.Errorf("opened %q", h.opened)
	}
}

func TestRepair(t *testing.T) {
	h := open(t)
	h.installed()
	h.click(locales.Repair())
	h.shot("repair")
	h.click(locales.RepairShaders())
	h.want(locales.RepairShadersDone())
	h.shot("repair-done")
	h.click(locales.RepairRebuild())
	h.want(locales.RebuildAsk())
	h.shot("rebuild")
	h.click(locales.Cancel())
	if h.tt.HasText(locales.RebuildAsk()) || h.app.Busy() {
		t.Error("goes on after Cancel")
	}
	h.click(locales.Home())
	h.want(locales.UpdateGame())
}

func TestReadyOffersWhatWasLeftOut(t *testing.T) {
	h := open(t)
	h.app.game.Settings.Parts = game.Parts{}
	h.installed()
	h.app.page.Set(pageReady)
	h.tt.Frame()
	h.want(locales.Play(), locales.Download(), "2.6 GB", "8.5 GB", "15.7 GB")
	h.shot("ready-missing")
	h.app.page.Set(pageSetup)
	h.app.game.Settings.Parts = game.Parts{Verdansk: true, Textures: true, Skins: true}
	h.app.page.Set(pageReady)
	h.tt.Frame()
	if h.tt.HasText(locales.Download()) {
		t.Error("offers what is there")
	}
	h.shot("ready")
}

func TestControllerReachesEverything(t *testing.T) {
	h := openIn(t, true)
	h.installed()
	h.press(command(down))
	h.wantFocus(locales.UpdateGame())
	h.press(command(right))
	h.wantFocus(locales.Play())
	h.shot("pad-home")
	h.press(cmdNext)
	h.wantFocus(locales.RepairContent())
	h.press(command(down), command(down))
	h.wantFocus(locales.RepairRebuild())
	h.press(cmdPress)
	h.want(locales.RebuildAsk())
	h.wantFocus(locales.Cancel())
	h.shot("pad-rebuild")
	h.press(cmdBack)
	h.wantFocus(locales.RepairRebuild())
	h.press(cmdBack)
	h.wantFocus(locales.UpdateGame())
	h.press(command(up), command(right), command(right))
	h.wantFocus(locales.CheckUpdates())
	h.press(cmdPress)
	h.settle()
	h.want(locales.UpToDate())
}

func TestControllerChoosesFiles(t *testing.T) {
	home := t.TempDir()
	t.Setenv("HOME", home)
	if err := os.MkdirAll(filepath.Join(home, "Downloads", "games"), 0o755); err != nil {
		t.Fatal(err)
	}
	for _, name := range []string{"notes.txt", "warzone.apkm"} {
		if err := os.WriteFile(filepath.Join(home, "Downloads", name), nil, 0o600); err != nil {
			t.Fatal(err)
		}
	}
	h := openIn(t, true)
	h.press(command(down))
	h.wantFocus(locales.Choose())
	h.press(cmdPress)
	h.want("warzone.apkm", "games", locales.ParentFolder())
	if h.tt.HasText("notes.txt") {
		t.Error("offers a file that is not a game")
	}
	h.wantFocus("warzone.apkm")
	h.shot("pad-files")
	h.press(cmdPress)
	h.want(locales.SetupTitle(), "warzone.apkm")
	h.wantFocus(locales.Install())
	h.press(command(up), command(up))
	h.wantFocus(locales.PartTextures())
	h.press(cmdPress)
	h.want(locales.SpaceNote("22.6 GB"))
	h.shot("pad-setup")
	h.press(command(down), command(down))
	h.wantFocus(locales.Install())
}

func TestHeldDirectionRepeats(t *testing.T) {
	var s gamepad.State
	var p pad
	now := time.Unix(0, 0)
	s.Axes[gamepad.LeftY] = 1
	count := 0
	for range 100 { // one second
		count += len(p.read(s, now))
		now = now.Add(10 * time.Millisecond)
	}
	if count < 5 || count > 8 {
		t.Errorf("%d moves in a second", count)
	}
	s = gamepad.State{}
	s.Buttons[gamepad.South] = 1
	if got := p.read(s, now); !slices.Equal(got, []command{cmdPress}) {
		t.Errorf("South gives %v", got)
	}
	if got := p.read(s, now); len(got) != 0 {
		t.Errorf("a held South gives %v", got)
	}
}

func TestCloseStopsTheWork(t *testing.T) {
	h := open(t)
	ended := false
	h.app.start(jobInstall, func(ctx context.Context, _ func(game.Progress)) error {
		<-ctx.Done()
		ended = true
		return ctx.Err()
	}, nil)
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
