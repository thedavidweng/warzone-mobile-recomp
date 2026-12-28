package view

import (
	"embed"
	"path/filepath"
	"strconv"

	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/internal/game"
	"github.com/thedavidweng/warzone-mobile-recomp/launcher/locales"
)

//go:embed icons/*.svg
var iconFiles embed.FS

func icon(name string) *ui.SVG {
	data, err := iconFiles.ReadFile("icons/" + name + ".svg")
	if err != nil {
		panic(err)
	}
	return ui.MustParseSVG(data)
}

var (
	iconPlay    = icon("play")
	iconDone    = icon("check-circle")
	iconWaiting = icon("circle")
	iconProblem = icon("warning-circle")
)

const contentWidth = 600

var (
	title    = s.Of(s.FontSize(26), s.FontWeight(s.Semibold), s.LetterSpacing(-0.3))
	muted    = s.Of(s.TextColor(s.Palette.TextMuted), s.LineHeight(1.45))
	heading  = s.Of(s.FontSize(13), s.FontWeight(s.Semibold))
	panel    = s.Of(s.Background(s.LightDark(s.Hex("#ffffff"), s.Hex("#20231f"))), s.BorderWidth(1), s.BorderColor(s.Palette.Border), s.Radius(12))
	row      = s.Of(s.Gap(16), s.Padding(12, 16), s.MinHeight(56), s.Align(s.Center))
	big      = s.Of(s.Height(44), s.Padding(0, 28), s.FontSize(15), s.FontWeight(s.Semibold), s.Radius(10))
	rowTitle = s.Of(s.FontWeight(s.Medium))
	small    = s.Of(s.FontSize(12), s.TextColor(s.Palette.TextMuted), s.LineHeight(1.4))
)

func theme(base ui.Theme) *ui.Theme {
	t := base
	t.FontSize = 14
	t.Radius = 8
	if t.Dark {
		t.Background = s.Hex("#171916")
		t.Surface = s.Hex("#2a2e28")
		t.SurfaceHover = s.Hex("#343931")
		t.SurfacePressed = s.Hex("#3e443a")
		t.Border = s.Hex("#363b33")
		t.Text = s.Hex("#eef0ea")
		t.TextMuted = s.Hex("#a3aa9b")
		t.Accent = s.Hex("#c8d96f")
		t.AccentHover = s.Hex("#d5e485")
		t.AccentPressed = s.Hex("#b4c55c")
		t.AccentText = s.Hex("#1b1f0c")
		t.Focus = s.Hex("#c8d96f")
	} else {
		t.Background = s.Hex("#f4f5f1")
		t.Surface = s.Hex("#e8eae3")
		t.SurfaceHover = s.Hex("#dfe2d8")
		t.SurfacePressed = s.Hex("#d3d7ca")
		t.Border = s.Hex("#d9dcd2")
		t.Text = s.Hex("#1d201a")
		t.TextMuted = s.Hex("#5f665a")
		t.Accent = s.Hex("#4f6113")
		t.AccentHover = s.Hex("#5d711b")
		t.AccentPressed = s.Hex("#42520e")
		t.AccentText = s.Hex("#ffffff")
		t.Focus = s.Hex("#4f6113")
	}
	return &t
}

// View is the content of the launcher's window.
func (a *App) View() {
	c := ui.Current()
	c.SetThemes(theme(*ui.LightTheme()), theme(*ui.DarkTheme()))
	bar := c.TitleBar()
	ui.Column().Style(s.Width(s.Fill), s.Height(s.Fill), s.Background(s.Palette.Background)).
		OnFileDrop(func(files []string) {
			if a.page.Peek() == pageSetup {
				a.setAPK(files[0])
			}
		}).
		Children(func() {
			ui.Box().DragWindow().Style(s.NoShrink(true), s.Height(func() s.Length { return s.Px(max(bar.Get().Height, 28)) }))
			ui.ScrollView().Style(s.Grow(1)).Children(func() {
				ui.Column().Style(s.Width(s.Fill), s.MinHeight(s.Fill), s.Align(s.Center), s.Justify(s.Center), s.Padding(12, 40, 24)).Children(func() {
					ui.Column().Style(s.Width(s.Fill), s.MaxWidth(contentWidth), s.Gap(20)).Children(func() {
						ui.DynamicOn(a.page.Get, a.show)
					})
				})
			})
			a.footer()
		})
}

func (a *App) show(p page) {
	switch p {
	case pageSetup:
		header(locales.SetupTitle, locales.SetupIntro)
		a.messages()
		a.setup()
	case pageWorking:
		header(map[job]func() string{
			jobInstall: locales.WorkingTitle, jobUpdate: locales.UpdatingTitle, jobRepair: locales.RepairingTitle, jobDownload: locales.DownloadingTitle,
		}[a.job.Peek()], locales.WorkingIntro)
		a.working()
	case pagePlaying:
		header(locales.PlayingTitle, locales.PlayingIntro)
	case pageReady:
		header(locales.ReadyTitle, locales.ReadyIntro)
		a.messages()
		ui.Row().Style(s.Gap(16)).Children(func() {
			a.playButton(true)
			ui.Text(locales.ShaderNote).Style(small, s.Grow(1), s.MinWidth(0))
		})
		a.missing()
		a.repairs()
	case pageOutdated:
		header(locales.OutdatedTitle, locales.OutdatedIntro)
		a.messages()
		ui.Row().Style(s.Gap(10)).Children(func() {
			ui.PrimaryButton(locales.UpdateGame).Style(big).OnClick(func() { a.install(jobUpdate) })
			a.playButton(false)
		})
		a.repairs()
	}
}

func header(name, intro func() string) {
	ui.Column().Style(s.Gap(6)).Children(func() {
		ui.Text(name).Style(title)
		ui.Text(intro).Style(muted)
	})
}

func (a *App) playButton(primary bool) {
	b := ui.Button[string]
	if primary {
		b = ui.PrimaryButton[string]
	}
	color := s.Palette.Text
	if primary {
		color = s.Palette.AccentText
	}
	b("").Label(locales.Play()).Style(big, s.Gap(10), s.NoShrink(true)).OnClick(a.play).Children(func() {
		ui.Icon(iconPlay).Style(s.FontSize(16), s.TextColor(color))
		ui.Text(locales.Play)
	})
}

// messages shows the last problem, or how the last repair went.
func (a *App) messages() {
	ui.Dynamic(func() {
		if p := a.problem.Get(); p != nil {
			message(iconProblem, s.Palette.Danger, p.text, p.action, p.run)
		} else if text := a.notice.Get(); text != "" {
			message(iconDone, s.Palette.Success, text, "", nil)
		}
	})
}

func message(icon *ui.SVG, color s.Color, text, action string, run func()) {
	ui.Row().Style(panel, row, s.BorderColor(color)).Role(ui.RoleAlert).Children(func() {
		ui.Icon(icon).Style(s.FontSize(20), s.TextColor(color), s.NoShrink(true))
		ui.Text(text).Style(s.Grow(1), s.MinWidth(0), s.LineHeight(1.4))
		if action != "" {
			ui.Button(action).OnClick(run)
		}
	})
}

func field(name func() string, detail func(), action func()) {
	ui.Row().Style(row).Children(func() {
		ui.Text(name).Style(rowTitle, s.Width(120), s.NoShrink(true))
		ui.Box().Style(s.Grow(1), s.MinWidth(0)).Children(detail)
		action()
	})
}

func (a *App) setup() {
	over := ui.NewSignal(false)
	ui.Column().Style(panel, s.When(over, s.BorderColor(s.Palette.Accent))).OnFileDragOver(over.Set).
		OnFileDrop(func(files []string) { a.setAPK(files[0]) }).
		Children(func() {
			field(locales.FileLabel, func() {
				ui.Text(func() string {
					if a.apk.Get() == "" {
						return locales.FileHint()
					}
					return filepath.Base(a.apk.Get())
				}).Style(s.TextColor(func() s.Color {
					if a.apk.Get() == "" {
						return s.Palette.TextMuted
					}
					return s.Palette.Text
				}))
			}, func() { ui.Button(locales.Choose).OnClick(a.pick(a.host.PickFile, a.setAPK)) })
			ui.Divider()
			field(locales.FolderLabel, func() { ui.Text(a.dir).Style(s.SingleLine(true)) }, func() {
				ui.Button(locales.Change).OnClick(a.pick(a.host.PickFolder, a.setDir))
			})
			ui.Divider()
			field(locales.ContentLabel, func() {
				ui.Text(func() string {
					if a.content.Get() == "" {
						return locales.ContentDownload()
					}
					return a.content.Get()
				}).Style(s.SingleLine(true))
			}, func() {
				own := func() bool { return a.content.Get() != "" }
				ui.Show(own, func() {
					ui.Button(locales.ContentReset).OnClick(func() { a.setContent("") })
				}, func() {
					ui.Button(locales.ContentUse).OnClick(a.pick(a.host.PickFolder, a.setContent))
				})
			})
			ui.Show(func() bool { return a.content.Get() == "" }, func() {
				ui.Divider()
				a.downloads()
			})
		})
	ui.Dynamic(func() {
		if d, err := game.DriveOf(a.dir.Get()); err == nil && !d.Recommended() {
			message(iconProblem, s.Palette.Warning, locales.DriveWarning(d.Format, game.BestFormat), "", nil)
		}
	})
	ui.Row().Style(s.Gap(16)).Children(func() {
		ui.PrimaryButton(func() string {
			if a.unfinished.Get() {
				return locales.Resume()
			}
			return locales.Install()
		}).Style(big).Disabled(func() bool { return a.apk.Get() == "" }).OnClick(func() { a.install(jobInstall) })
		ui.Text(func() string {
			if a.unfinished.Get() {
				return ""
			}
			return locales.SpaceNote(gigabytes(game.SpaceNeeded(a.content.Get() != "", a.parts(), a.drive())))
		}).Style(small)
	})
}

func (a *App) parts() game.Parts {
	return game.Parts{Verdansk: a.verdansk.Get(), Textures: a.textures.Get(), Skins: a.skins.Get()}
}

// downloads lets the user choose what to download.
func (a *App) downloads() {
	line := func(on *ui.Signal[bool], name func() string, size game.Download) ui.Element {
		row := ui.Row().Style(s.Gap(16), s.Width(s.Fill))
		var box ui.Element
		row.Children(func() {
			box = ui.Checkbox(on, name())
			ui.Box().Style(s.Grow(1))
			ui.Text(func() string { return gigabytes(size.On(a.drive())) }).Style(small, s.NoWrap(true))
		})
		return box
	}
	ui.Row().Style(row, s.Align(s.Start)).Children(func() {
		ui.Text(locales.DownloadsLabel).Style(rowTitle, s.Width(120), s.NoShrink(true))
		ui.Column().Style(s.Grow(1), s.MinWidth(0), s.Gap(10)).Children(func() {
			line(ui.NewSignal(true), locales.PartRequired, game.Required).Disabled(true)
			line(a.verdansk, locales.PartVerdansk, game.Verdansk)
			line(a.textures, locales.PartTextures, game.Textures)
			ui.Show(a.textures.Get, func() { line(a.skins, locales.PartSkins, game.Skins) })
			ui.Text(locales.DownloadsHint).Style(small)
		})
	})
}

// missing offers the parts that the installed game was set up without.
func (a *App) missing() {
	have := a.game.Settings.Parts
	offer := func(name func() string, size game.Download, add func(*game.Parts)) {
		ui.Row().Style(row).Children(func() {
			ui.Text(name).Style(rowTitle, s.Grow(1), s.MinWidth(0))
			ui.Text(func() string { return gigabytes(size.On(a.drive())) }).Style(small, s.NoWrap(true))
			ui.Button(locales.Download).OnClick(func() { a.download(add) })
		})
	}
	if have.Verdansk && have.Textures && have.Skins {
		return
	}
	ui.Column().Style(s.Gap(10), s.Margin(12, 0, 0)).Children(func() {
		ui.Text(locales.MissingTitle).Style(heading)
		ui.Column().Style(panel).Children(func() {
			if !have.Verdansk {
				offer(locales.PartVerdansk, game.Verdansk, func(p *game.Parts) { p.Verdansk = true })
			}
			if !have.Verdansk && !(have.Textures && have.Skins) {
				ui.Divider()
			}
			if !have.Textures {
				offer(locales.PartTextures, game.Textures, func(p *game.Parts) { p.Textures, p.Skins = true, false })
			} else if !have.Skins {
				offer(locales.PartSkins, game.Skins, func(p *game.Parts) { p.Skins = true })
			}
		})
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

var stages = []stage{
	{locales.StageTools, []game.Step{game.StepTools}},
	{locales.StageContent, []game.Step{game.StepVerify, game.StepMaps, game.StepTextures}},
	{locales.StageTranslate, []game.Step{game.StepExtract, game.StepTranslate}},
	{locales.StageCompile, []game.Step{game.StepCompile, game.StepLink}},
}

func stageOf(step game.Step) int {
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
	current := ui.NewMemo(func() int { return stageOf(a.progress.Get().Step) })
	ui.Column().Style(panel).Children(func() {
		for i, st := range stages {
			if i > 0 {
				ui.Divider()
			}
			ui.Row().Style(row).Children(func() {
				ui.Box().Style(s.Width(20), s.Height(20), s.NoShrink(true), s.Align(s.Center), s.Justify(s.Center)).Children(func() {
					ui.Dynamic(func() {
						switch at := current.Get(); {
						case i < at:
							ui.Icon(iconDone).Style(s.FontSize(20), s.TextColor(s.Palette.Accent))
						case i == at:
							ui.Spinner()
						default:
							ui.Icon(iconWaiting).Style(s.FontSize(20), s.TextColor(s.Palette.Border))
						}
					})
				})
				ui.Column().Style(s.Grow(1), s.MinWidth(0), s.Gap(8)).Children(func() {
					ui.Row().Style(s.Gap(12)).Children(func() {
						ui.Text(st.name).Style(rowTitle, s.Grow(1))
						ui.Show(func() bool { return current.Get() == i }, func() {
							ui.Text(func() string { return describe(a.progress.Get()) }).Style(small, s.NoWrap(true))
						})
					})
					ui.Show(func() bool { return current.Get() == i }, func() {
						ui.ProgressBar(func() float64 { return fraction(a.progress.Get()) }).Label(st.name())
					})
				})
			})
		}
	})
	ui.Row().Style(s.Gap(10)).Children(func() {
		ui.Button(func() string {
			if a.stopping.Get() {
				return locales.Stopping()
			}
			return locales.Stop()
		}).Disabled(a.stopping).OnClick(a.stop)
		ui.Button(locales.OpenLog).OnClick(func() { a.host.OpenPath(a.game.LogPath()) })
	})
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
	asking := ui.NewSignal(false)
	ui.Column().Style(s.Gap(10), s.Margin(12, 0, 0)).Children(func() {
		ui.Text(locales.RepairTitle).Style(heading)
		ui.Column().Style(panel).Children(func() {
			repair := func(name, hint func() string, run func()) {
				ui.Row().Style(row).Children(func() {
					ui.Text(hint).Style(small, s.Grow(1), s.MinWidth(0))
					ui.Button(name).OnClick(run)
				})
			}
			repair(locales.RepairContent, locales.RepairContentHint, func() {
				a.start(jobRepair, a.game.RepairContent, locales.RepairContentDone())
			})
			ui.Divider()
			repair(locales.RepairShaders, locales.RepairShadersHint, a.clearShaders)
			ui.Divider()
			repair(locales.RepairRebuild, locales.RepairRebuildHint, func() { asking.Set(true) })
		})
	})
	ui.AlertDialog(asking, locales.RebuildAsk, locales.RebuildAskDetail,
		ui.AlertButton{Label: locales.Cancel()},
		ui.AlertButton{Label: locales.RepairRebuild(), OnClick: func() { a.start(jobRepair, a.game.Rebuild, "") }},
	)
}

func (a *App) footer() {
	ui.Row().Style(s.NoShrink(true), s.Gap(4), s.Padding(8, 16), s.BorderWidth(1, 0, 0, 0), s.BorderColor(s.Palette.Border)).Children(func() {
		ui.Text(a.version).Style(small, s.Grow(1))
		link := func(name func() string, run func()) {
			ui.Button(name).Style(s.Background(s.Transparent), s.BorderWidth(0), s.FontSize(12), s.TextColor(s.Palette.TextMuted), s.Hover(s.Background(s.Palette.SurfaceHover))).OnClick(run)
		}
		link(locales.OpenFolder, func() { a.host.OpenPath(a.game.Settings.Dir) })
		link(locales.CheckUpdates, a.host.CheckForUpdates)
	})
}
