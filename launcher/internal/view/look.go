package view

import (
	"embed"
	"time"

	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

//go:embed icons/*.svg art/*.jpg fonts/*.ttf
var files embed.FS

func file(name string) []byte {
	data, err := files.ReadFile(name)
	if err != nil {
		panic(err)
	}
	return data
}

func icon(name string) *ui.SVG { return ui.MustParseSVG(file("icons/" + name + ".svg")) }

func art(name string) *ui.Bitmap {
	b, err := ui.DecodeBitmap(file("art/" + name + ".jpg"))
	if err != nil {
		panic(err)
	}
	return b
}

var (
	iconPlay    = icon("play")
	iconCheck   = icon("check")
	iconWarning = icon("warning")
	iconLogo    = icon("logo")

	artHero     = art("hero")
	artBase     = art("base")
	artVerdansk = art("verdansk")
	artTextures = art("textures")
	artSkins    = art("skins")
)

const (
	textFont = "Saira Semi Condensed"
	markFont = "Saira Condensed"
)

func init() {
	for name, family := range map[string]string{
		"SairaSemiCondensed-Medium": textFont, "SairaSemiCondensed-Bold": textFont,
		"SairaCondensed-SemiBold": markFont, "SairaCondensed-ExtraBold": markFont,
	} {
		if err := ui.RegisterFont(file("fonts/"+name+".ttf"), family); err != nil {
			panic(err)
		}
	}
}

// unit is the size of body text, which every other size is a multiple of. The window's zoom fits it to the window.
const unit = 16

func zoomFor(w, h float32) float32 { return min(max(13, min(w*0.0105, h*0.0175)), 26) / unit }

// Colors are named by use. accent is for the next step and for work in progress, state for what is current, done or
// pointed at, danger for problems. Everything else is neutral.
var (
	background = s.Hex("#08090b")
	surface    = s.RGBA(12, 17, 18, 0.94)
	raised     = s.Hex("#1c2526")
	line       = s.RGBA(241, 244, 242, 0.26)
	text       = s.Hex("#f1f4f2")
	muted      = s.Hex("#b4bebb")
	ink        = s.Hex("#0b0d0c")
	accent     = s.Hex("#ffd000")
	state      = s.Hex("#a9d8cc")
	danger     = s.Hex("#ff9d75")
)

func theme() *ui.Theme {
	t := *ui.DarkTheme()
	t.DisableAutoDimming = true
	t.Font, t.FontSize, t.Radius = textFont, unit, 0
	t.Background, t.Text, t.TextMuted, t.Border = background, text, muted, line
	t.Surface, t.SurfaceHover, t.SurfacePressed = raised, raised, s.Hex("#161e1f")
	t.Accent, t.AccentHover, t.AccentPressed, t.AccentText = accent, s.Hex("#ffdc3d"), s.Hex("#e0b700"), ink
	t.Danger, t.Success, t.Focus = danger, state, state
	t.FocusRingOffset = 2
	t.Scrollbar = line
	return &t
}

const (
	hairline = 0.5
	control  = 2.8 * unit
	side     = 3 * unit
)

var (
	bold     = s.FontWeight(s.Bold)
	heading  = s.Of(s.FontSize(1.7*unit), bold, s.LineHeight(1.3))
	quiet    = s.TextColor(muted)
	fade     = ui.Animate(&ui.Transition{Animation: ui.Animation{Duration: 250 * time.Millisecond, Ease: ui.EaseOut}, Colors: true})
	mainLook = s.Of(s.Background(accent), s.TextColor(ink), bold,
		s.Hover(s.Background(s.Palette.AccentHover)), s.Pressed(s.Background(s.Palette.AccentPressed)),
		s.Disabled(s.Background(raised), s.TextColor(muted)))
	plainLook = s.Of(s.Background(raised), s.BorderWidth(hairline), s.BorderColor(line), s.TextColor(text), bold, fade,
		s.Hover(s.BorderColor(state)), s.Pressed(s.Background(s.Palette.SurfacePressed)))
	bareLook = s.Of(s.TextColor(muted), fade, s.Hover(s.TextColor(text)))
	small    = s.Of(s.Height(control), s.Padding(0, 1.3*unit), s.NoWrap(true))
	big      = s.Of(s.FontSize(1.3*unit), s.Gap(0.8*unit))
	panel    = s.Of(s.Background(surface), s.BorderWidth(hairline), s.BorderColor(line))
	ruled    = s.Of(s.BorderWidth(hairline, 0, 0, 0), s.BorderColor(line))
	fill     = s.Of(s.Position(s.Absolute), s.Top(0), s.Left(0), s.Width(s.Fill), s.Height(s.Fill))
)

func shade(angle float32, stops ...ui.GradientStop) s.Attr {
	return ui.GradientFill(ui.LinearGradient{Angle: angle, Stops: stops})
}

func at(place, opacity float32) ui.GradientStop {
	return ui.GradientStop{Color: s.RGBA(6, 8, 9, opacity), At: place}
}

var (
	// The picture is dark where the text is: along the left, the bottom and the top.
	shadeLeft   = shade(90, at(0, 0.82), at(0.34, 0.5), at(0.62, 0))
	shadeBottom = shade(0, at(0, 0.96), at(0.3, 0.86), at(0.62, 0))
	shadeTop    = shade(180, at(0, 0.78), at(0.16, 0))
	shadeTile   = shade(0, at(0.24, 0.92), at(0.56, 0.4), at(0.82, 0))
)
