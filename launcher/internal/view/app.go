// Package view is the launcher's interface. It knows the game only through package game and the system through Host.
package view

import (
	"context"
	"errors"
	"fmt"
	"runtime"
	"sync/atomic"

	"github.com/egoist/mygo/ui"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/internal/game"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/locales"
)

// Host is what the interface needs from the desktop. PickFile and PickFolder block, and return "" when canceled.
type Host interface {
	Update(func())
	PickFile() string
	PickFolder() string
	OpenPath(string)
	Working(working bool, done float64)
	Playing(bool)
	CheckForUpdates()
}

type page int

const (
	pageSetup page = iota
	pageWorking
	pagePlaying
	pageReady
	pageOutdated
)

type job int

const (
	jobInstall job = iota
	jobUpdate
	jobRepair
	jobDownload
)

type problem struct {
	text   string
	action string
	run    func()
}

type App struct {
	game    *game.Game
	host    Host
	version string

	page       *ui.Signal[page]
	unfinished *ui.Signal[bool]
	apk        *ui.Signal[string]
	dir        *ui.Signal[string]
	content    *ui.Signal[string]
	verdansk   *ui.Signal[bool]
	textures   *ui.Signal[bool]
	skins      *ui.Signal[bool]
	job        *ui.Signal[job]
	progress   *ui.Signal[game.Progress]
	stopping   *ui.Signal[bool]
	problem    *ui.Signal[*problem]
	notice     *ui.Signal[string]
	cancel     context.CancelFunc
	stopped    chan struct{}
	// latest is progress that the window has not shown yet.
	latest atomic.Pointer[game.Progress]
}

func New(g *game.Game, host Host, version string) *App {
	a := &App{
		game: g, host: host, version: version,
		page:       ui.NewSignal(pageSetup),
		unfinished: ui.NewSignal(false),
		apk:        ui.NewSignal(g.Settings.APK),
		dir:        ui.NewSignal(g.Settings.Dir),
		content:    ui.NewSignal(g.Settings.Content),
		verdansk:   ui.NewSignal(g.Settings.Verdansk),
		textures:   ui.NewSignal(g.Settings.Textures),
		skins:      ui.NewSignal(g.Settings.Skins),
		job:        ui.NewSignal(jobInstall),
		progress:   ui.NewSignal(game.Progress{}),
		stopping:   ui.NewSignal(false),
		problem:    ui.NewSignal[*problem](nil),
		notice:     ui.NewSignal(""),
	}
	a.showState()
	return a
}

// Busy tells whether closing the launcher would stop something.
func (a *App) Busy() bool { return a.page.Peek() == pageWorking || a.page.Peek() == pagePlaying }

// Close stops the work in progress and waits until its programs ended. A running game goes on.
func (a *App) Close() {
	if a.page.Peek() == pageWorking {
		a.cancel()
		<-a.stopped
	}
}

func (a *App) showState() {
	state := a.game.State()
	a.unfinished.Set(state == game.Unfinished)
	switch state {
	case game.Ready:
		a.page.Set(pageReady)
	case game.Outdated:
		a.page.Set(pageOutdated)
	case game.NotInstalled, game.Unfinished:
		a.page.Set(pageSetup)
	}
}

func (a *App) fail(text string) { a.problem.Set(&problem{text: text}) }

// save keeps the settings, or goes back to old when they cannot be written.
func (a *App) save(old game.Settings) bool {
	if err := a.game.Save(); err != nil {
		a.game.Settings = old
		a.fail(err.Error())
		return false
	}
	return true
}

func (a *App) setAPK(path string) {
	if path == "" {
		return
	}
	if !game.IsBundle(path) {
		a.fail(locales.FileInvalid())
		return
	}
	a.problem.Set(nil)
	old := a.game.Settings
	a.game.Settings.APK = path
	if a.save(old) {
		a.apk.Set(path)
	}
}

func (a *App) setDir(picked string) {
	if picked == "" {
		return
	}
	if !game.Writable(picked) {
		if d, err := game.DriveOf(picked); err == nil && d.Format == "NTFS" && runtime.GOOS == "darwin" {
			a.fail(locales.FolderNtfs())
		} else {
			a.fail(locales.FolderReadOnly())
		}
		return
	}
	old := a.game.Settings
	a.game.Settings.Dir = game.InstallDir(picked)
	if a.save(old) {
		a.problem.Set(nil)
		a.dir.Set(a.game.Settings.Dir)
		a.showState()
	}
}

func (a *App) setContent(dir string) {
	if dir != "" && !game.IsContent(dir) {
		a.fail(locales.ContentInvalid())
		return
	}
	old := a.game.Settings
	a.game.Settings.Content = dir
	if a.save(old) {
		a.problem.Set(nil)
		a.content.Set(dir)
	}
}

func (a *App) pick(ask func() string, use func(string)) func() {
	return func() {
		go func() {
			if path := ask(); path != "" {
				a.host.Update(func() {
					if !a.Busy() {
						use(path)
					}
				})
			}
		}()
	}
}

func (a *App) install(kind job) {
	old := a.game.Settings
	a.game.Settings.Parts = game.Parts{Verdansk: a.verdansk.Peek(), Textures: a.textures.Peek(), Skins: a.skins.Peek()}
	if a.save(old) {
		a.start(kind, a.game.Install, "")
	}
}

// download adds a part to the installed game. The checkboxes follow when it is there.
func (a *App) download(add func(*game.Parts)) {
	parts := a.game.Settings.Parts
	add(&parts)
	a.start(jobDownload, func(ctx context.Context, report func(game.Progress)) error {
		return a.game.Download(ctx, parts, report)
	}, locales.DownloadDone())
}

func (a *App) start(kind job, work func(context.Context, func(game.Progress)) error, done string) {
	ctx, cancel := context.WithCancel(context.Background())
	a.cancel = cancel
	stopped := make(chan struct{})
	a.stopped = stopped
	a.job.Set(kind)
	a.problem.Set(nil)
	a.notice.Set("")
	a.stopping.Set(false)
	a.progress.Set(game.Progress{Step: game.StepTools})
	a.page.Set(pageWorking)
	a.host.Working(true, 0)
	go func() {
		err := work(ctx, a.report)
		close(stopped)
		a.host.Update(func() {
			cancel()
			a.host.Working(false, 0)
			a.verdansk.Set(a.game.Settings.Verdansk)
			a.textures.Set(a.game.Settings.Textures)
			a.skins.Set(a.game.Settings.Skins)
			a.showState()
			if err == nil {
				a.notice.Set(done)
			} else if !errors.Is(err, context.Canceled) {
				a.problem.Set(a.explain(err))
			}
		})
	}()
}

// report shows only the newest progress, so that a fast step cannot fill the window's queue.
func (a *App) report(p game.Progress) {
	if a.latest.Swap(&p) != nil {
		return
	}
	a.host.Update(func() {
		p := a.latest.Swap(nil)
		a.progress.Set(*p)
		a.host.Working(true, fraction(*p))
	})
}

func fraction(p game.Progress) float64 {
	if p.Total <= 0 {
		return -1
	}
	return float64(p.Done) / float64(p.Total)
}

func (a *App) stop() {
	a.stopping.Set(true)
	a.cancel()
}

func (a *App) play() {
	a.problem.Set(nil)
	a.notice.Set("")
	before := a.page.Peek()
	a.page.Set(pagePlaying)
	a.host.Playing(true)
	go func() {
		err := a.game.Play()
		a.host.Update(func() {
			a.page.Set(before)
			a.host.Playing(false)
			if err != nil {
				a.problem.Set(&problem{locales.ErrorCrash(), locales.OpenLog(), func() { a.host.OpenPath(a.game.GameLogPath()) }})
			}
		})
	}()
}

func (a *App) clearShaders() {
	if err := a.game.ClearShaders(); err != nil {
		a.fail(err.Error())
		return
	}
	a.problem.Set(nil)
	a.notice.Set(locales.RepairShadersDone())
}

func (a *App) explain(err error) *problem {
	log := func(text string) *problem {
		return &problem{text, locales.OpenLog(), func() { a.host.OpenPath(a.game.LogPath()) }}
	}
	var space *game.SpaceError
	switch {
	case errors.As(err, &space):
		return &problem{text: locales.ErrorSpace(gigabytes(space.Need), gigabytes(space.Free))}
	case errors.Is(err, game.ErrNoCompiler) && runtime.GOOS == "darwin":
		return &problem{locales.ErrorCompiler(), locales.InstallCompiler(), func() {
			if err := game.InstallCompiler(); err != nil {
				a.fail(err.Error())
			}
		}}
	case errors.Is(err, game.ErrNoCompiler):
		return &problem{text: locales.ErrorCompilerLinux()}
	case errors.Is(err, game.ErrUnsupportedAPK):
		return &problem{text: locales.ErrorApk()}
	case errors.Is(err, game.ErrContent):
		return log(locales.ErrorContent())
	case errors.Is(err, game.ErrBuild):
		return log(locales.ErrorBuild())
	}
	return log(err.Error())
}

func gigabytes[N int64 | uint64](n N) string { return fmt.Sprintf("%.1f GB", float64(n)/1e9) }
