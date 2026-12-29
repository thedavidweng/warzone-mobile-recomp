package view

import (
	"os"
	"path/filepath"
	"strings"

	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/internal/game"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/locales"
)

// browser finds a file or folder with a controller, which the system's dialog cannot.
type browser struct {
	folder bool
	at     *ui.Signal[string]
	use    func(string)
	leave  func()
}

func (a *App) browse(folder bool, use func(string)) {
	before := a.page.Peek()
	b := &browser{folder: folder, leave: func() { a.page.Set(before) }}
	b.use = func(path string) {
		b.leave()
		use(path)
	}
	start := places()[0].path
	if folder {
		start = filepath.Dir(a.dir.Peek())
	}
	b.at = ui.NewSignal(start)
	a.browser = b
	a.page.Set(pageFiles)
}

type place struct{ name, path string }

// places are where files usually are: downloads, the home folder and other drives.
func places() []place {
	home, err := os.UserHomeDir()
	if err != nil {
		return []place{{"/", "/"}}
	}
	out := []place{{locales.HomeFolder(), home}}
	if downloads := filepath.Join(home, "Downloads"); isDir(downloads) {
		out = append([]place{{locales.Downloads(), downloads}}, out...)
	}
	for _, pattern := range []string{"/run/media/*", "/run/media/" + filepath.Base(home) + "/*", "/media/" + filepath.Base(home) + "/*", "/Volumes/*"} {
		drives, _ := filepath.Glob(pattern)
		for _, drive := range drives {
			if name := filepath.Base(drive); isDir(drive) && name != filepath.Base(home) && !strings.HasPrefix(name, ".") {
				out = append(out, place{name, drive})
			}
		}
	}
	return out
}

func isDir(path string) bool {
	info, err := os.Stat(path)
	return err == nil && info.IsDir()
}

// entries lists the folders in dir, and the game files unless a folder is wanted. A folder that cannot be read is empty.
func (b *browser) entries(dir string) (bundles, folders []string) {
	found, _ := os.ReadDir(dir)
	for _, e := range found {
		path := filepath.Join(dir, e.Name())
		switch {
		case strings.HasPrefix(e.Name(), "."):
		case isDir(path):
			folders = append(folders, path)
		case !b.folder && game.IsBundle(path):
			bundles = append(bundles, path)
		}
	}
	return bundles, folders
}

func (a *App) files() {
	b := a.browser
	a.panel(map[bool]func() string{true: locales.FolderTitle, false: locales.FileTitle}[b.folder], func() {
		ui.Row().Style(s.Gap(0.6*unit), s.Padding(0, 1.7*unit, unit), s.Wrap(true)).Children(func() {
			for _, p := range places() {
				a.button(plainLook, small, func() string { return p.name }, func() { b.at.Set(p.path) })
			}
		})
	}, func() {
		ui.DynamicOn(b.at.Get, func(dir string) {
			bundles, folders := b.entries(dir)
			for i, path := range bundles {
				a.entry(filepath.Base(path), false, func() { b.use(path) }).first = i == 0
			}
			if parent := filepath.Dir(dir); parent != dir {
				a.entry(locales.ParentFolder(), true, func() { b.at.Set(parent) })
			}
			for _, path := range folders {
				a.entry(filepath.Base(path), true, func() { b.at.Set(path) })
			}
		})
	}, func() {
		if b.folder {
			a.button(mainLook, small, locales.UseFolder, func() { b.use(b.at.Peek()) }).first = true
		}
		a.button(plainLook, small, locales.Cancel, b.leave)
		ui.Text(b.at).Style(quiet, s.SingleLine(true), s.Grow(1), s.MinWidth(0))
	})
}

func (a *App) entry(name string, folder bool, open func()) *stop {
	el := ui.ButtonBase().Label(name).FocusRingOffset(-2).OnClick(open).
		Style(s.Width(s.Fill), s.Height(control), s.Padding(0, 1.7*unit), s.Justify(s.Start), s.Gap(unit), s.Hover(s.Background(raised)))
	st := &stop{el: el, run: open}
	a.nav.add(st)
	el.Children(func() {
		ui.Text(name).Style(s.SingleLine(true), s.Grow(1), s.MinWidth(0), s.When(!folder, bold))
		if folder {
			ui.Icon(iconPlay).Style(s.FontSize(0.6*unit), quiet)
		}
	})
	return st
}
