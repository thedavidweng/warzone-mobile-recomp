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
	// UpdateLauncher installs a newer launcher and starts it, or returns false when there is none.
	UpdateLauncher(context.Context, func(done, total int64)) (bool, error)
}

type page int

const (
	pageSetup page = iota
	pageWorking
	pagePlaying
	pageReady
	pageOutdated
	pageRepair
	pageFiles
)

type job int

const (
	jobInstall job = iota
	jobUpdate
	jobCheck
	jobRebuild
	jobDownload
	jobLauncher
)

// repair is a repair that succeeded.
type repair int

const (
	repairNone repair = iota
	repairContent
	repairShaders
)

// stepLauncher is the one step of jobLauncher.
const stepLauncher game.Step = "launcher"

type problem struct {
	text   string
	action string
	run    func()
}

type App struct {
	game    *game.Game
	host    Host
	version string
	// console is whether the launcher runs without a desktop, as in the Steam Deck's Game Mode: no other window, no mouse.
	console bool
	nav     nav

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
	repaired   *ui.Signal[repair]
	asking     *ui.Signal[bool]
	latestNote *ui.Signal[bool]
	pad        *ui.Signal[bool]
	getting    func() string
	browser    *browser
	cancel     context.CancelFunc
	stopped    chan struct{}
	// latest is progress that the window has not shown yet.
	latest atomic.Pointer[game.Progress]
}

func New(g *game.Game, host Host, version string, console bool) *App {
	a := &App{
		game: g, host: host, version: version, console: console,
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
		repaired:   ui.NewSignal(repairNone),
		asking:     ui.NewSignal(false),
		latestNote: ui.NewSignal(false),
		pad:        ui.NewSignal(false),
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

// pick asks for a file or folder: in a dialog of the system, or in the launcher itself where a controller must do.
func (a *App) pick(folder bool, use func(string)) func() {
	return func() {
		if a.console || a.pad.Peek() {
			a.browse(folder, use)
			return
		}
		ask := a.host.PickFile
		if folder {
			ask = a.host.PickFolder
		}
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
		a.start(kind, a.game.Install, nil)
	}
}

// download adds a part to the installed game. The checkboxes follow when it is there.
func (a *App) download(name func() string, parts game.Parts) {
	a.getting = name
	a.start(jobDownload, func(ctx context.Context, report func(game.Progress)) error {
		return a.game.Download(ctx, parts, report)
	}, nil)
}

func (a *App) checkContent() {
	a.start(jobCheck, a.game.RepairContent, func() { a.repaired.Set(repairContent) })
}

func (a *App) checkForUpdates() {
	if !a.console {
		a.host.CheckForUpdates()
		return
	}
	newer := false
	a.start(jobLauncher, func(ctx context.Context, report func(game.Progress)) error {
		var err error
		newer, err = a.host.UpdateLauncher(ctx, func(done, total int64) { report(game.Progress{Step: stepLauncher, Done: done, Total: total}) })
		return err
	}, func() { a.latestNote.Set(!newer) })
}

func (a *App) start(kind job, work func(context.Context, func(game.Progress)) error, done func()) {
	ctx, cancel := context.WithCancel(context.Background())
	a.cancel = cancel
	stopped := make(chan struct{})
	a.stopped = stopped
	a.job.Set(kind)
	a.clear()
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
			if kind == jobCheck && a.installed() {
				a.page.Set(pageRepair)
			}
			if err == nil && done != nil {
				done()
			} else if err != nil && !errors.Is(err, context.Canceled) {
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

// clear forgets what the last action left on the page.
func (a *App) clear() {
	a.problem.Set(nil)
	a.repaired.Set(repairNone)
	a.asking.Set(false)
	a.latestNote.Set(false)
}

func (a *App) installed() bool {
	switch a.page.Get() {
	case pageReady, pageOutdated, pageRepair:
		return true
	}
	return false
}

// home shows the page with the Play button.
func (a *App) home() {
	if a.page.Peek() == pageRepair {
		a.clear()
		a.showState()
	}
}

func (a *App) repair() {
	if a.page.Peek() != pageRepair {
		a.clear()
		a.page.Set(pageRepair)
	}
}

// back is what the B button and Escape do.
func (a *App) back() {
	switch {
	case a.page.Peek() == pageFiles:
		a.browser.leave()
	case a.asking.Peek():
		a.asking.Set(false)
	default:
		a.home()
	}
}

func (a *App) stop() {
	a.stopping.Set(true)
	a.cancel()
}

func (a *App) play() {
	a.clear()
	before := a.page.Peek()
	a.page.Set(pagePlaying)
	a.host.Playing(true)
	go func() {
		err := a.game.Play()
		a.host.Update(func() {
			a.page.Set(before)
			a.host.Playing(false)
			if err != nil {
				a.problem.Set(a.withLog(locales.ErrorCrash(), a.game.GameLogPath()))
			}
		})
	}()
}

// withLog offers a log file, where the system can show one.
func (a *App) withLog(text, path string) *problem {
	if a.console {
		return &problem{text: text}
	}
	return &problem{text, locales.OpenLog(), func() { a.host.OpenPath(path) }}
}

func (a *App) clearShaders() {
	a.clear()
	if err := a.game.ClearShaders(); err != nil {
		a.fail(err.Error())
		return
	}
	a.repaired.Set(repairShaders)
}

func (a *App) explain(err error) *problem {
	log := func(text string) *problem { return a.withLog(text, a.game.LogPath()) }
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
	case errors.Is(err, game.ErrNoSDL):
		return &problem{text: locales.ErrorSdl()}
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
