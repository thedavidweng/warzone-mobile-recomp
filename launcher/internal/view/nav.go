package view

import (
	"math"
	"time"

	"github.com/egoist/mygo/plugins/game/gamepad"
	"github.com/egoist/mygo/ui"
)

type direction int

const (
	up direction = iota
	down
	left
	right
)

// stop is a control that a controller or the arrow keys can reach.
type stop struct {
	el    ui.Element
	run   func()
	off   func() bool
	first bool
}

// nav moves the focus between the controls on the page. MyGo's own spatial focus takes keys only, not controllers.
type nav struct {
	c     *ui.Context
	stops []*stop
	// on is whether the last input was a controller or an arrow key.
	on   bool
	last ui.Rect
	had  bool
}

func (n *nav) add(st *stop) {
	n.stops = append(n.stops, st)
	ui.OnCleanup(func() {
		for i, own := range n.stops {
			if own == st {
				n.stops = append(n.stops[:i], n.stops[i+1:]...)
				break
			}
		}
		n.keepSoon()
	})
}

func (st *stop) ready() bool {
	r := st.el.Bounds()
	return r.W > 0 && r.H > 0 && (st.off == nil || !ui.Untrack(st.off))
}

func (n *nav) focused() *stop {
	for _, st := range n.stops {
		if ui.Untrack(st.el.Focused) && st.ready() {
			return st
		}
	}
	return nil
}

func (n *nav) focus(st *stop) {
	st.el.Focus(ui.FocusOptions{FocusVisible: true})
	n.last, n.had = st.el.Bounds(), true
}

// keepSoon is keep after the next layout, which places the controls of a new page.
func (n *nav) keepSoon() { n.c.After(20*time.Millisecond, n.keep) }

// keep puts a lost focus back: next to where it was, or on the main control of a new page.
func (n *nav) keep() {
	if !n.on || n.focused() != nil {
		return
	}
	var best *stop
	bestScore := float32(math.MaxFloat32)
	for _, st := range n.stops {
		if !st.ready() {
			continue
		}
		b := st.el.Bounds()
		dx, dy := b.X+b.W/2-n.last.X-n.last.W/2, b.Y+b.H/2-n.last.Y-n.last.H/2
		score := dx*dx + dy*dy
		if !n.had {
			score = 1
			if st.first {
				score = 0
			}
		}
		if score < bestScore {
			best, bestScore = st, score
		}
	}
	if best != nil {
		n.focus(best)
	} else if len(n.stops) > 0 {
		n.keepSoon()
	}
}

func (n *nav) move(d direction) {
	n.on = true
	from := n.focused()
	if from == nil {
		n.keep()
		return
	}
	a := from.el.Bounds()
	var best *stop
	bestScore := float32(math.MaxFloat32)
	for _, st := range n.stops {
		if st == from || !st.ready() {
			continue
		}
		if score, ok := distance(d, a, st.el.Bounds()); ok && score < bestScore {
			best, bestScore = st, score
		}
	}
	if best != nil {
		n.focus(best)
	}
}

// distance is how far b is from a in a direction. Sideways, only what is on the same height counts.
func distance(d direction, a, b ui.Rect) (float32, bool) {
	const slack = 1
	between := func(a0, a1, b0, b1 float32) float32 { return max(b0-a1, a0-b1, 0) }
	var ahead float32
	switch d {
	case up:
		ahead = a.Y - (b.Y + b.H)
	case down:
		ahead = b.Y - (a.Y + a.H)
	case left:
		ahead = a.X - (b.X + b.W)
	case right:
		ahead = b.X - (a.X + a.W)
	}
	aside := between(a.X, a.X+a.W, b.X, b.X+b.W)
	if d == left || d == right {
		aside = between(a.Y, a.Y+a.H, b.Y, b.Y+b.H)
		if aside > 0 {
			return 0, false
		}
	}
	return ahead + aside, ahead >= -slack
}

func (n *nav) press() {
	n.on = true
	if st := n.focused(); st != nil {
		st.run()
	} else {
		n.keep()
	}
}

// pad turns the states of a controller into presses. A held direction repeats.
type pad struct {
	last gamepad.State
	held direction
	next time.Time
}

type command int

const (
	// The first four are the directions.
	cmdPress command = iota + 4
	cmdBack
	cmdPrevious
	cmdNext
)

const (
	repeatAfter = 400 * time.Millisecond
	repeatEvery = 110 * time.Millisecond
	stickPushed = 0.6
)

func (p *pad) read(s gamepad.State, now time.Time) []command {
	var out []command
	for b, c := range map[gamepad.Button]command{
		gamepad.South: cmdPress, gamepad.Start: cmdPress, gamepad.East: cmdBack,
		gamepad.LeftShoulder: cmdPrevious, gamepad.RightShoulder: cmdNext,
	} {
		if s.JustPressed(p.last, b) {
			out = append(out, c)
		}
	}
	d, pushed := pushedTo(s)
	if before, was := pushedTo(p.last); pushed && (!was || before != d) {
		p.held, p.next = d, now.Add(repeatAfter)
		out = append(out, command(d))
	} else if pushed && p.held == d && !now.Before(p.next) {
		p.next = now.Add(repeatEvery)
		out = append(out, command(d))
	}
	p.last = s
	return out
}

func pushedTo(s gamepad.State) (direction, bool) {
	for d, b := range []gamepad.Button{up: gamepad.Up, down: gamepad.Down, left: gamepad.Left, right: gamepad.Right} {
		if s.Pressed(b) {
			return direction(d), true
		}
	}
	x, y := s.LeftStick()
	switch {
	case max(x, -x, y, -y) < stickPushed:
		return 0, false
	case max(y, -y) >= max(x, -x) && y < 0:
		return up, true
	case max(y, -y) >= max(x, -x):
		return down, true
	case x < 0:
		return left, true
	}
	return right, true
}

// watchPads sends what the controllers do to the window until done closes.
func watchPads(send func([]command), done <-chan struct{}) {
	known := map[*gamepad.Pad]*pad{}
	for {
		pads := gamepad.Pads()
		for _, p := range pads {
			if known[p] == nil {
				known[p] = &pad{last: p.State()}
			}
			if out := known[p].read(p.State(), time.Now()); len(out) > 0 {
				send(out)
			}
		}
		wait := time.Second
		if len(pads) > 0 {
			wait = 8 * time.Millisecond
		}
		select {
		case <-done:
			return
		case <-time.After(wait):
		}
	}
}
