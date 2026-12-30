package view

import (
	"path/filepath"
	"strconv"

	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/internal/game"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/locales"
)

// lowWindow is the height below which the pages move closer together.
const lowWindow = 600

// View is the content of the launcher's window.
func (a *App) View() {
	c := ui.Current()
	c.SetThemes(theme(), theme())
	size := c.Size()
	ui.Effect(func() {
		in, zoom := size.Get(), c.Zoom()
		want := zoomFor(in.Width*zoom, in.Height*zoom)
		if a.console { // a handheld's small screen, or a television across the room
			want *= 1.2
		}
		if max(want-zoom, zoom-want) > 0.002 {
			c.SetZoom(want)
		}
	})
	low := ui.NewMemo(func() bool { return size.Get().Height*c.Zoom() < lowWindow })
	a.listen(c)
	ui.Box().Style(s.Width(s.Fill), s.Height(s.Fill), s.LineHeight(1.5), s.TextColor(text), s.Overflow(s.Clip)).
		OnPressInside(func() {
			a.nav.on = false
			a.pad.Set(false)
		}).
		OnFileDrop(func(paths []string) {
			if a.page.Peek() == pageSetup {
				a.setAPK(paths[0])
			}
		}).
		Children(func() {
			ui.Image(artHero).Fit(ui.Cover).ObjectPosition(0.7, 0.4).Style(fill).AccessHidden(true)
			for _, shade := range []s.Attr{shadeLeft, shadeBottom, shadeTop} {
				ui.Box().Style(fill, shade)
			}
			ui.Column().Style(fill).Children(func() {
				a.header(c)
				ui.DynamicOn(a.page.Get, func(p page) {
					a.nav.had = false
					a.show(p, low)
				})
			})
		})
}

// listen takes the arrow keys, Escape and the controllers.
func (a *App) listen(c *ui.Context) {
	a.nav.c = c
	for d, key := range []ui.Key{up: ui.KeyUp, down: ui.KeyDown, left: ui.KeyLeft, right: ui.KeyRight} {
		ui.Shortcut(0, key, func() { a.nav.move(direction(d)) })
	}
	ui.Shortcut(0, ui.KeyEscape, a.back)
	active := c.WindowActive()
	done := make(chan struct{})
	ui.OnCleanup(func() { close(done) })
	go watchPads(func(cmds []command) {
		c.Post(func() {
			// The controller belongs to the program in front.
			if a.console || ui.Untrack(active.Get) {
				a.command(cmds)
			}
		})
	}, done)
}

func (a *App) command(cmds []command) {
	a.pad.Set(true)
	for _, cmd := range cmds {
		switch cmd {
		case cmdPress:
			a.nav.press()
		case cmdBack:
			a.back()
		case cmdPrevious:
			a.home()
		case cmdNext:
			if ui.Untrack(a.installed) {
				a.repair()
			}
		default:
			a.nav.move(direction(cmd))
		}
	}
}

// button makes a button that a controller can reach.
func (a *App) button(look, size s.Attr, label func() string, run func()) *stop {
	st := &stop{run: run}
	st.el = ui.ButtonBase().Style(look, size).OnClick(run)
	st.el.Children(func() { ui.Text(label) })
	a.nav.add(st)
	return st
}

// offWhen disables a button while off is true.
func (st *stop) offWhen(off func() bool) *stop {
	st.off = off
	st.el.Disabled(off)
	return st
}

func (a *App) header(c *ui.Context) {
	bar := c.TitleBar()
	ui.Row().DragWindow().Style(s.NoShrink(true), s.Height(4.4*unit), s.Dynamic(func() s.Attr {
		b := bar.Get()
		return s.Padding(0, max(side, b.Right+unit), 0, max(side, b.Left+unit))
	})).Children(func() {
		ui.Row().Style(s.Grow(1), s.Basis(0), s.Gap(0.8*unit)).Children(func() {
			ui.Image(iconLogo).AccessHidden(true).Style(s.Width(1.98*unit), s.Height(1.6*unit))
			ui.Text(a.version).Style(quiet)
		})
		ui.Show(a.installed, func() {
			ui.Row().Role(ui.RoleNavigation).Style(s.Gap(0.6 * unit)).Children(func() {
				shoulder := func(name string) {
					ui.Show(a.pad, func() { ui.Text(name).Style(quiet) })
				}
				shoulder("LB")
				ui.Row().Children(func() {
					a.tab(locales.Home, func() bool { return a.page.Get() != pageRepair }, a.home)
					a.tab(locales.Repair, func() bool { return a.page.Get() == pageRepair }, a.repair)
				})
				shoulder("RB")
			})
		})
		ui.Row().Style(s.Grow(1), s.Basis(0), s.Justify(s.End), s.Margin(0, -0.9*unit, 0, 0)).Children(func() {
			link := s.Of(s.Height(control), s.Padding(0, 0.9*unit), s.NoWrap(true))
			ui.Show(func() bool { return !a.console && a.page.Get() != pageSetup && a.page.Get() != pageFiles }, func() {
				a.button(bareLook, link, locales.OpenFolder, func() { a.host.OpenPath(a.game.Settings.Dir) })
			})
			// In the console, the update takes over the page, which must not hide other work.
			ui.Show(func() bool { return !a.console || a.installed() || a.page.Get() == pageSetup }, func() {
				a.button(bareLook, link, func() string {
					if a.latestNote.Get() {
						return locales.UpToDate()
					}
					return locales.CheckUpdates()
				}, a.checkForUpdates)
			})
		})
	})
}

func (a *App) tab(name func() string, current func() bool, open func()) {
	st := a.button(bareLook, s.Of(s.Height(2.6*unit), s.Padding(0, 1.7*unit), bold), name, open)
	st.el.Style(s.When(current, s.Of(s.Background(state), s.TextColor(ink), s.Hover(s.TextColor(ink))))).Checked(current)
}

func (a *App) show(p page, low ui.Reader[bool]) {
	switch p {
	case pageSetup:
		a.setup()
	case pageFiles:
		a.files()
	case pageRepair:
		a.repairs()
	case pageWorking, pagePlaying, pageReady, pageOutdated:
		ui.Column().Style(s.Grow(1), s.MinHeight(0), s.Justify(s.End), s.Padding(0, side, side), s.Gap(func() float32 {
			if low.Get() {
				return 1.4 * unit
			}
			return 2 * unit
		})).Children(func() {
			ui.Show(func() bool { return !low.Get() || a.problem.Get() == nil }, mark)
			switch p {
			case pageWorking:
				a.working()
			case pagePlaying:
				ui.Column().Children(func() {
					ui.Text(locales.PlayingTitle).Style(heading)
					ui.Text(a.menuHint).Style(quiet)
				})
			default:
				ui.Dynamic(func() {
					if p := a.problem.Get(); p != nil {
						ui.Row().Style(panel, s.BorderColor(danger), s.AlignSelf(s.Start), s.Padding(0.6*unit, 0.6*unit, 0.6*unit, 1.1*unit)).Children(func() { a.message(p) })
					}
				})
				a.actions(p == pageOutdated)
				a.tiles(low)
			}
		})
	}
}

// mark is the name of the game in letters, as large as the window lets it be. Each line is as high as its capitals.
func mark() {
	size := ui.Current().Size()
	em := ui.NewMemo(func() float32 { return min(8*unit, size.Get().Height*0.15) })
	letters := func(text string, k float32, weight s.Weight, spacing, left float32) {
		ui.Box().Style(s.Height(func() float32 { return em.Get() * k * capitals }), s.Margin(func() s.Edges { return s.Edges{Left: left * em.Get()} })).Children(func() {
			ui.Text(text).Style(s.Font(markFont), s.FontWeight(weight), s.NoWrap(true), s.NoShrink(true), s.LineHeight(1.5),
				s.Margin(func() s.Edges { return s.Edges{Top: -em.Get() * k * aboveCapitals} }), s.FontSize(func() float32 { return em.Get() * k }), s.LetterSpacing(func() float32 { return em.Get() * k * spacing }))
		})
	}
	ui.Column().Role(ui.RoleImage).Label(locales.AppName()).Style(s.NoShrink(true), s.Gap(func() float32 { return 0.2 * em.Get() })).Children(func() {
		letters("WZM", 1, 800, 0, -0.012)
		letters("RECOMPILED", 0.27, s.Semibold, 0.275, 0.018)
	})
}

// The height of Saira's capitals and the room above them in a line 1.5 high, as shares of the font size.
const (
	capitals      = 0.7
	aboveCapitals = 0.398
)

// message is the content of a box or row that shows a problem.
func (a *App) message(p *problem) {
	ui.Row().Role(ui.RoleAlert).Style(s.Gap(0.8*unit), s.Grow(1), s.MinWidth(0)).Children(func() {
		ui.Icon(iconWarning).Style(s.FontSize(1.4*unit), s.TextColor(danger), s.NoShrink(true))
		ui.Text(p.text).Style(s.Grow(1), s.MinWidth(0))
		if p.action != "" {
			st := a.button(plainLook, small, func() string { return p.action }, p.run)
			st.el.Style(s.Margin(0, 0, 0, 1.2*unit))
		}
	})
}

// menuHint tells how to open the game's own menu.
func (a *App) menuHint() string {
	if a.console || a.pad.Get() {
		return locales.MenuHintPad()
	}
	return locales.MenuHint()
}

func (a *App) actions(outdated bool) {
	tall := s.Of(big, s.Height(4.2*unit))
	ui.Row().Style(s.Gap(0.9 * unit)).Children(func() {
		note := func(lines ...func() string) {
			ui.Column().Style(quiet, s.Margin(0, 0, 0, 0.7*unit), s.MinWidth(0)).Children(func() {
				for _, line := range lines {
					ui.Text(line)
				}
			})
		}
		if outdated {
			a.button(mainLook, s.Of(tall, s.Width(17*unit)), locales.UpdateGame, func() { a.install(jobUpdate) }).first = true
			a.button(plainLook, s.Of(s.Height(4.2*unit), s.Padding(0, 2.2*unit)), locales.Play, a.play)
			note(locales.UpdateNote)
			return
		}
		st := &stop{run: a.play, first: true}
		st.el = ui.ButtonBase().Style(mainLook, tall, s.Width(17*unit)).OnClick(a.play)
		st.el.Children(func() {
			ui.Icon(iconPlay).Style(s.FontSize(unit))
			ui.Text(locales.Play)
		})
		a.nav.add(st)
		note(a.menuHint, locales.ShaderNote)
	})
}

// tiles show the parts of the game, and offer those that were left out.
func (a *App) tiles(low ui.Reader[bool]) {
	have := a.game.Settings.Parts
	add := func(change func(*game.Parts)) game.Parts {
		p := have
		change(&p)
		return p
	}
	ui.Box().Role(ui.RoleGroup).Label(locales.ContentLabel()).Style(s.Columns(s.Repeat(4, s.Fr(1))), s.Gap(unit), s.MaxWidth(92*unit), s.Width(s.Fill)).Children(func() {
		a.tile(low, locales.PartRequired, artBase, 0, nil)
		one := func(name func() string, picture *ui.Bitmap, there bool, size uint64, parts game.Parts) {
			if there {
				a.tile(low, name, picture, 0, nil)
			} else {
				a.tile(low, name, picture, size, func() { a.download(name, parts) })
			}
		}
		drive := ui.Untrack(a.drive)
		one(locales.PartVerdansk, artVerdansk, have.Verdansk, game.Verdansk.On(drive), add(func(p *game.Parts) { p.Verdansk = true }))
		one(locales.PartTextures, artTextures, have.Textures, game.Textures.On(drive), add(func(p *game.Parts) { p.Textures, p.Skins = true, false }))
		skins := game.Skins.On(drive)
		if !have.Textures {
			skins += game.Textures.On(drive)
		}
		one(locales.PartSkins, artSkins, have.Skins && have.Textures, skins, add(func(p *game.Parts) { p.Textures, p.Skins = true, true }))
	})
}

func (a *App) tile(low ui.Reader[bool], name func() string, picture *ui.Bitmap, size uint64, get func()) {
	lit := ui.NewSignal(get == nil)
	var el ui.Element
	if get == nil {
		el = ui.Box()
	} else {
		el = ui.ButtonBase().Label(name()).OnClick(get).OnHover(lit.Set).OnFocus(lit.Set)
		a.nav.add(&stop{el: el, run: get})
	}
	el.Style(s.Direction(s.Vertical), s.Align(s.Stretch), s.Justify(s.End), s.Overflow(s.Clip), s.Background(background), s.BorderWidth(hairline), s.BorderColor(line), s.MinWidth(0),
		s.Height(func() float32 {
			if low.Get() {
				return 7 * unit
			}
			return 9.6 * unit
		}))
	if get != nil {
		el.Style(fade, s.Hover(s.BorderColor(state)))
	}
	el.Children(func() {
		ui.Image(picture).Fit(ui.Cover).Grayscale(func() bool { return !lit.Get() }).Style(fill, s.Opacity(func() float32 {
			if lit.Get() {
				return 1
			}
			return 0.72
		})).AccessHidden(true)
		ui.Box().Style(fill, shadeTile)
		ui.Text(name).Style(bold, s.LineHeight(1.3), s.Padding(0, 0.9*unit, 0.3*unit))
		strip := ui.Row().Style(s.Height(2.4*unit), s.Padding(0, 0.9*unit), s.Gap(0.5*unit), s.NoShrink(true))
		if get == nil {
			strip.Style(quiet).Children(func() {
				ui.Icon(iconCheck).Style(s.TextColor(state), s.FontSize(0.95*unit))
				ui.Text(locales.Installed)
			})
			return
		}
		strip.Style(s.Justify(s.SpaceBetween), fade, s.Background(raised), s.When(lit, s.Of(s.Background(state), s.TextColor(ink)))).Children(func() {
			ui.Text(locales.Download).Style(bold)
			ui.Text(gigabytes(size))
		})
	})
}

// panel is a form at the bottom left of the window. Its middle scrolls when the window is low.
func (a *App) panel(title func() string, top, body, foot func()) {
	ui.Column().Style(s.Grow(1), s.MinHeight(0), s.Justify(s.End), s.Align(s.Start), s.Padding(0, side, side)).Children(func() {
		ui.Column().Style(panel, s.Width(47*unit), s.MaxWidth(s.Percent(100)), s.MinHeight(0)).Children(func() {
			ui.Text(title).Style(heading, s.NoShrink(true), s.Padding(1.3*unit, 1.7*unit, 0.7*unit))
			top()
			ui.ScrollView().Style(s.MinHeight(0)).Children(body)
			if foot != nil {
				ui.Row().Style(ruled, s.NoShrink(true), s.Gap(1.3*unit), s.Padding(1.4*unit, 1.7*unit)).Children(foot)
			}
		})
	})
}

// problemRow shows the last problem at the top of a panel.
func (a *App) problemRow() {
	ui.Dynamic(func() {
		if p := a.problem.Get(); p != nil {
			ui.Row().Style(ruled, s.NoShrink(true), s.Padding(0.7*unit, 1.7*unit)).Children(func() { a.message(p) })
		}
	})
}

func field(name func() string, detail, action func()) {
	ui.Row().Style(s.Gap(unit), s.MinHeight(4*unit), s.Padding(0, 1.7*unit)).Children(func() {
		ui.Text(name).Style(bold, s.Width(labelWidth), s.NoShrink(true))
		ui.Row().Style(s.Grow(1), s.MinWidth(0)).Children(detail)
		action()
	})
}

const labelWidth = 6 * unit

func (a *App) setup() {
	over := ui.NewSignal(false)
	a.panel(locales.SetupTitle, a.problemRow, func() {
		noFile := func() bool { return a.apk.Get() == "" }
		value := s.Of(s.SingleLine(true), s.MinWidth(0))
		ui.Column().Style(ruled, s.When(over, s.Background(raised))).OnFileDragOver(over.Set).
			OnFileDrop(func(paths []string) { a.setAPK(paths[0]) }).
			Children(func() {
				field(locales.FileLabel, func() {
					ui.Text(func() string {
						switch {
						case !noFile():
							return filepath.Base(a.apk.Get())
						case a.console:
							return locales.FilePackage()
						}
						return locales.FileHint()
					}).Style(value, s.When(noFile, quiet))
				}, func() {
					ui.Show(noFile, func() {
						a.button(mainLook, small, locales.Choose, a.pick(false, a.setAPK)).first = true
					}, func() { a.button(plainLook, small, locales.Change, a.pick(false, a.setAPK)) })
				})
			})
		ui.Column().Style(ruled).Children(func() {
			field(locales.FolderLabel, func() { ui.Text(a.dir).Style(value) }, func() {
				a.button(plainLook, small, locales.Change, a.pick(true, a.setDir))
			})
			ui.Dynamic(func() {
				if d, err := game.DriveOf(a.dir.Get()); err == nil && !d.Recommended() {
					ui.Row().Style(s.Padding(0, 1.7*unit, 0.9*unit)).Children(func() {
						a.message(&problem{text: locales.DriveWarning(d.Format, game.BestFormat)})
					})
				}
			})
		})
		ui.Column().Style(ruled).Children(func() {
			own := func() bool { return a.content.Get() != "" }
			field(locales.ContentLabel, func() {
				ui.Text(func() string {
					if own() {
						return a.content.Get()
					}
					return locales.ContentDownload()
				}).Style(value)
			}, func() {
				ui.Show(own, func() {
					a.button(plainLook, small, locales.ContentReset, func() { a.setContent("") })
				}, func() { a.button(plainLook, small, locales.ContentUse, a.pick(true, a.setContent)) })
			})
			ui.Show(own, func() {}, a.downloads)
		})
	}, func() {
		a.button(mainLook, s.Of(big, s.Width(13*unit), s.Height(3.6*unit)), func() string {
			if a.unfinished.Get() {
				return locales.Resume()
			}
			return locales.Install()
		}, func() { a.install(jobInstall) }).offWhen(func() bool { return a.apk.Get() == "" }).first = true
		ui.Text(func() string {
			if a.unfinished.Get() {
				return ""
			}
			return locales.SpaceNote(gigabytes(game.SpaceNeeded(a.content.Get() != "", a.parts(), a.drive())))
		}).Style(quiet, s.MinWidth(0))
	})
}

func (a *App) parts() game.Parts {
	return game.Parts{Verdansk: a.verdansk.Get(), Textures: a.textures.Get(), Skins: a.skins.Get()}
}

// downloads lets the user choose what to download. Skins need textures.
func (a *App) downloads() {
	ui.Column().Style(s.Padding(0, 1.7*unit, 0.9*unit, 1.7*unit+labelWidth+unit)).Children(func() {
		a.part(ui.NewSignal(true), locales.PartRequired, game.Required, nil)
		a.part(a.verdansk, locales.PartVerdansk, game.Verdansk, func() {})
		a.part(a.textures, locales.PartTextures, game.Textures, func() {
			if !a.textures.Peek() {
				a.skins.Set(false)
			}
		})
		a.part(a.skins, locales.PartSkins, game.Skins, func() {
			if a.skins.Peek() {
				a.textures.Set(true)
			}
		})
	})
}

// part is a check box for a download. Without changed it cannot be left out.
func (a *App) part(on *ui.Signal[bool], name func() string, size game.Download, changed func()) {
	box := ui.CheckboxBase(on).Label(name()).Style(s.Height(2.1*unit), s.Gap(0.7*unit), s.Padding(0, 0.5*unit), s.Margin(0, -0.5*unit)).FocusRingOffset(-1)
	if changed == nil {
		box.Disabled(true)
	} else {
		box.OnChange(changed)
		a.nav.add(&stop{el: box, run: func() {
			on.Set(!on.Peek())
			changed()
		}})
	}
	box.Children(func() {
		ui.Row().Style(s.Width(1.2*unit), s.Height(1.2*unit), s.NoShrink(true), s.Justify(s.Center), s.BorderWidth(hairline), s.BorderColor(muted), s.TextColor(ink), s.Dynamic(func() s.Attr {
			switch {
			case changed == nil:
				return s.Background(muted)
			case on.Get():
				return s.Of(s.Background(state), s.BorderColor(state))
			}
			return s.Of()
		})).Children(func() {
			ui.Show(on, func() { ui.Icon(iconCheck).Style(s.FontSize(0.9 * unit)) })
		})
		ui.Text(name).Style(s.Grow(1), s.MinWidth(0))
		ui.Text(func() string {
			// The game fetches textures that are missing while it runs, but not maps.
			if !on.Get() && on != a.verdansk {
				return locales.PartLater()
			}
			return gigabytes(size.On(a.drive()))
		}).Style(quiet, s.NoWrap(true), s.FontFeatures("tnum"))
	})
}

// drive is where the game goes. An unknown drive counts as an ordinary one.
func (a *App) drive() game.Drive {
	d, _ := game.DriveOf(a.dir.Get())
	return d
}

type stage struct {
	name  func() string
	steps []game.Step
}

var (
	stageTools     = stage{locales.StageTools, []game.Step{game.StepTools}}
	stageContent   = stage{locales.StageContent, []game.Step{game.StepVerify, game.StepMaps, game.StepTextures}}
	stageCheck     = stage{locales.StageCheck, stageContent.steps}
	stageTranslate = stage{locales.StageTranslate, []game.Step{game.StepExtract, game.StepTranslate}}
	stageCompile   = stage{locales.StageCompile, []game.Step{game.StepCompile, game.StepLink}}
	stageLauncher  = stage{locales.StageLauncher, []game.Step{stepLauncher}}
)

func (a *App) stages(kind job) (title string, stages []stage) {
	switch kind {
	case jobUpdate:
		return locales.UpdatingTitle(), []stage{stageTools, stageContent, stageTranslate, stageCompile}
	case jobCheck:
		return locales.CheckingTitle(), []stage{stageTools, stageCheck}
	case jobRebuild:
		return locales.RebuildingTitle(), []stage{stageTools, stageTranslate, stageCompile}
	case jobDownload:
		return locales.DownloadingTitle(a.getting()), []stage{stageTools, stageContent}
	case jobLauncher:
		return locales.LauncherTitle(), []stage{stageLauncher}
	}
	return locales.WorkingTitle(), []stage{stageTools, stageContent, stageTranslate, stageCompile}
}

func stageOf(stages []stage, step game.Step) int {
	for i, st := range stages {
		for _, own := range st.steps {
			if own == step {
				return i
			}
		}
	}
	return 0
}

func (a *App) working() {
	kind := a.job.Peek()
	title, stages := a.stages(kind)
	current := ui.NewMemo(func() int { return stageOf(stages, a.progress.Get().Step) })
	ui.Text(title).Style(heading)
	ui.Row().Style(s.Gap(unit), s.Align(s.Start)).Children(func() {
		for i, st := range stages {
			now := func() bool { return current.Get() == i }
			ui.Column().Style(s.Grow(1), s.Basis(0), s.MinWidth(0)).Children(func() {
				ui.Dynamic(func() {
					bar := s.Of(s.Height(0.4*unit), s.Width(s.Fill), s.Radius(0))
					switch at := current.Get(); {
					case i < at:
						ui.Box().Style(bar, s.Background(state))
					case i == at:
						a.bar(st.name()).Style(bar)
					default:
						ui.Box().Style(bar, s.Background(line))
					}
				})
				ui.Text(st.name).Style(bold, s.Margin(0.6*unit, 0, 0), s.When(func() bool { return current.Get() < i }, quiet))
				ui.Text(func() string {
					if !now() {
						return ""
					}
					return describe(a.progress.Get())
				}).Style(quiet, s.MinHeight(1.5*unit), s.FontFeatures("tnum"))
			})
		}
	})
	ui.Row().Style(s.Gap(0.9 * unit)).Children(func() {
		a.button(plainLook, small, func() string {
			switch {
			case a.stopping.Get():
				return locales.Stopping()
			case kind == jobCheck || kind == jobDownload || kind == jobLauncher:
				return locales.Stop()
			}
			return locales.Pause()
		}, a.stop).offWhen(a.stopping.Get).first = true
		if !a.console {
			a.button(plainLook, small, locales.OpenLog, func() { a.host.OpenPath(a.game.LogPath()) })
		}
		ui.Text(func() string {
			if current.Get() == len(stages)-1 && kind != jobCheck && kind != jobDownload && kind != jobLauncher {
				return locales.BuildNote()
			}
			return ""
		}).Style(quiet, s.Margin(0, 0, 0, 0.7*unit), s.MinWidth(0))
	})
}

// bar shows the progress of the current stage. A short part of it slides along while the length is unknown.
func (a *App) bar(name string) ui.Element {
	bar := ui.Box().Role(ui.RoleProgress).Label(name).Style(s.Background(line))
	bar.Draw(func(p *ui.Painter, r ui.Rect) {
		done := float32(fraction(a.progress.Peek()))
		if done < 0 {
			p.AnimationFrame()
			w := r.W * 0.3
			x := r.X - w + (r.W+w)*float32(p.Now().UnixMilli()%1600)/1600
			p.Clip(r, 0, func() { p.Fill(ui.Rect{X: x, Y: r.Y, W: w, H: r.H}, accent, 0) })
			return
		}
		p.Fill(ui.Rect{X: r.X, Y: r.Y, W: r.W * min(done, 1), H: r.H}, accent, 0)
	})
	ui.Effect(func() {
		a.progress.Get()
		bar.Repaint()
	})
	return bar
}

func describe(p game.Progress) string {
	switch {
	case p.Step == game.StepVerify:
		return locales.StepVerify()
	case p.Total <= 0:
		return ""
	case p.Step == game.StepCompile:
		return locales.ProgressFiles(strconv.FormatInt(p.Done, 10), strconv.FormatInt(p.Total, 10))
	}
	return locales.ProgressBytes(gigabytes(p.Done), gigabytes(p.Total))
}

func (a *App) repairs() {
	button := s.Of(s.Height(control), s.Width(10*unit), s.NoWrap(true))
	row := func(name, hint func() string, done func() string, is repair, actions func()) {
		ui.Row().Style(ruled, s.Gap(1.6*unit), s.MinHeight(5.8*unit), s.Padding(0.8*unit, 1.7*unit)).Children(func() {
			ui.Column().Style(s.Grow(1), s.MinWidth(0)).Children(func() {
				ui.Text(name).Style(bold)
				ui.Show(func() bool { return is != repairNone && a.repaired.Get() == is }, func() {
					ui.Row().Role(ui.RoleStatus).Style(s.Gap(0.5 * unit)).Children(func() {
						ui.Icon(iconCheck).Style(s.TextColor(state), s.FontSize(0.95*unit))
						ui.Text(done)
					})
				}, func() { ui.Text(hint).Style(quiet) })
			})
			ui.Row().Style(s.Gap(0.8*unit), s.NoShrink(true)).Children(actions)
		})
	}
	a.panel(locales.RepairTitle, a.problemRow, func() {
		row(locales.RepairContentFor, locales.RepairContentHint, locales.RepairContentDone, repairContent, func() {
			a.button(plainLook, button, locales.RepairContent, a.checkContent).first = true
		})
		row(locales.RepairShadersFor, locales.RepairShadersHint, locales.RepairShadersDone, repairShaders, func() {
			a.button(plainLook, button, locales.RepairShaders, a.clearShaders)
		})
		row(locales.RepairRebuildFor, func() string {
			if a.asking.Get() {
				return locales.RebuildAsk()
			}
			return locales.RepairRebuildHint()
		}, nil, repairNone, func() {
			ui.Show(a.asking, func() {
				a.button(mainLook, button, locales.RepairRebuild, func() { a.start(jobRebuild, a.game.Rebuild, nil) })
				a.button(plainLook, button, locales.Cancel, func() { a.asking.Set(false) })
			}, func() {
				a.button(plainLook, button, locales.RepairRebuild, func() {
					a.clear()
					a.asking.Set(true)
				})
			})
		})
	}, nil)
}
