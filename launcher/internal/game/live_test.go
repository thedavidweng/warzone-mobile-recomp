//go:build live

package game

import (
	"os"
	"testing"
	"time"
)

// Downloads the real build tools into WZM_LIVE_TOOLS: go test -tags live -run TestLiveComponents ./internal/game
func TestLiveComponents(t *testing.T) {
	if err := installComponents(t.Context(), os.Getenv("WZM_LIVE_TOOLS"), platformComponents(), func(int64, int64) {}); err != nil {
		t.Fatal(err)
	}
}

// Installs the real game as the launcher does. WZM_LIVE_CONTENT must be a complete copy:
// WZM_LIVE_KIT=<app resources> WZM_LIVE_APK= WZM_LIVE_DIR= WZM_LIVE_CONTENT= go test -tags live -timeout 0 -v -run TestLiveInstall ./internal/game
func TestLiveInstall(t *testing.T) {
	g := &Game{Kit: os.Getenv("WZM_LIVE_KIT"), Settings: Settings{
		APK: os.Getenv("WZM_LIVE_APK"), Dir: os.Getenv("WZM_LIVE_DIR"), Content: os.Getenv("WZM_LIVE_CONTENT"), Parts: Parts{true, true, true},
	}}
	var step Step
	err := g.Install(t.Context(), func(p Progress) {
		if p.Step != step || p.Done%100 == 0 {
			t.Log(time.Now().Format(time.TimeOnly), p)
		}
		step = p.Step
	})
	if err != nil {
		t.Fatal(err)
	}
	if s := g.State(); s != Ready {
		t.Errorf("state %v after installing", s)
	}
}
