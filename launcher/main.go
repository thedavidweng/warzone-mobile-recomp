// The launcher installs, updates, repairs and starts the recompiled game.
package main

import (
	"context"
	"fmt"
	"log"
	"os"
	"path/filepath"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/plugins/updater"
	"github.com/egoist/mygo/ui"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/internal/game"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/internal/view"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/locales"
)

func main() {
	if !mygo.App.RequestSingleInstanceLock() {
		return
	}
	d := &desktop{console: os.Getenv("XDG_CURRENT_DESKTOP") == "gamescope"}
	if !d.console {
		mygo.Use(updater.Plugin)
	}
	mygo.App.WhenReady(func() {
		if err := d.open(); err != nil {
			mygo.Dialog.Error(locales.AppName(), err.Error())
			mygo.App.Exit(1)
		}
	})
	if err := mygo.App.Run(); err != nil {
		log.Fatal(err)
	}
}

type desktop struct {
	// console is Steam's Game Mode: one window fills the screen, and nothing needs a mouse. The updater's own window would.
	console bool
	win     *mygo.Window
	app     *view.App
	awake   func()
}

func (d *desktop) open() error {
	kit, err := mygo.App.Path(mygo.PathResources)
	if err != nil {
		return err
	}
	if _, err := os.Stat(filepath.Join(kit, "tools", "build_wzm.py")); err != nil {
		return fmt.Errorf("the launcher is incomplete, download it again: %w", err)
	}
	data, err := mygo.App.Path(mygo.PathUserData)
	if err != nil {
		return err
	}
	home, err := mygo.App.Path(mygo.PathHome)
	if err != nil {
		return err
	}
	g, err := game.Open(kit, filepath.Join(data, "config.json"), game.InstallDir(home))
	if err != nil {
		return err
	}
	mygo.Theme.SetSource(mygo.ThemeDark)
	d.app = view.New(g, d, mygo.App.Version(), d.console)
	d.win = mygo.NewWindow(mygo.WindowOptions{
		Title:         locales.AppName(),
		Width:         1120,
		Height:        700,
		MinWidth:      760,
		MinHeight:     520,
		FullScreen:    d.console,
		StateKey:      "main",
		TitleBarStyle: mygo.TitleBarHidden,
		// The header's height in a window of this size.
		TitleBarHeight: 57,
		Content:        ui.View(d.app.View),
	})
	if !d.console {
		d.setMenu()
		mygo.App.OnLocaleChanged(func(string) { d.setMenu() })
	}
	mygo.App.OnSecondInstance(func([]string, string) { d.win.Show() })
	d.win.OnClose(func(e *mygo.CloseEvent) {
		if d.app.Busy() && !e.Quitting {
			e.PreventDefault()
			d.win.Hide()
		}
	})
	mygo.App.OnQuit(d.app.Close)
	mygo.App.OnActivate(func(bool) { d.win.Show() })
	return nil
}

func (d *desktop) setMenu() {
	mygo.App.SetMenu(mygo.NewMenu([]*mygo.MenuItem{
		{Label: locales.AppName(), Submenu: []*mygo.MenuItem{
			{Role: mygo.RoleAbout}, updater.MenuItem(), mygo.Separator(), {Role: mygo.RoleQuit},
		}},
		{Role: mygo.RoleEditMenu},
		{Role: mygo.RoleWindowMenu},
	}))
}

func (d *desktop) Update(fn func()) { d.win.Update(fn) }

func (d *desktop) PickFile() string {
	return d.pick(mygo.OpenDialogOptions{
		Parent: d.win, Title: locales.FileLabel(),
		Filters: []mygo.FileFilter{{Name: "APK", Extensions: []string{"apkm", "apks", "xapk", "apk"}}},
	})
}

func (d *desktop) PickFolder() string {
	return d.pick(mygo.OpenDialogOptions{Parent: d.win, Directory: true})
}

func (d *desktop) pick(o mygo.OpenDialogOptions) string {
	paths, err := mygo.Dialog.Open(o)
	if err != nil {
		mygo.Dialog.Error(locales.AppName(), err.Error())
	}
	if len(paths) == 0 {
		return ""
	}
	return paths[0]
}

func (d *desktop) OpenPath(path string) {
	if err := mygo.Shell.OpenPath(path); err != nil {
		mygo.Dialog.Error(locales.AppName(), err.Error())
	}
}

func (d *desktop) Working(working bool, done float64) {
	switch {
	case working && d.awake == nil:
		d.awake = mygo.Power.KeepAwake(locales.WorkingTitle(), false)
	case !working && d.awake != nil:
		d.awake()
		d.awake = nil
	}
	d.win.SetProgressBar(mygo.ProgressBar{Value: max(done, 0)})
}

func (d *desktop) Playing(playing bool) {
	if playing {
		d.win.Hide()
	} else {
		d.win.Show()
	}
}

func (d *desktop) CheckForUpdates() { updater.CheckForUpdates() }

func (d *desktop) UpdateLauncher(ctx context.Context, report func(done, total int64)) (bool, error) {
	newer, err := mygo.Updater.Check(ctx)
	if err != nil || newer == nil {
		return false, err
	}
	if err := newer.Install(ctx, report); err != nil {
		return false, err
	}
	mygo.App.Relaunch()
	return true, nil
}
