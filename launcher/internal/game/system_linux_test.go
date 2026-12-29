package game

import (
	"errors"
	"os"
	"path/filepath"
	"testing"
)

// The computer that runs the tests may not have SDL2.
func TestMain(m *testing.M) {
	dir, err := os.MkdirTemp("", "sdl")
	if err == nil {
		err = os.WriteFile(filepath.Join(dir, "libSDL2-2.0.so.0"), nil, 0o644)
	}
	if err != nil {
		panic(err)
	}
	sdlDirs = []string{dir}
	code := m.Run()
	_ = os.RemoveAll(dir)
	os.Exit(code)
}

func TestLinkSDL(t *testing.T) {
	link := filepath.Join(t.TempDir(), "libSDL2.so")
	for range 2 {
		if err := linkSDL(link); err != nil || !exists(link) {
			t.Fatalf("SDL2 was not linked: %v", err)
		}
	}
	found := sdlDirs
	defer func() { sdlDirs = found }()
	sdlDirs = nil
	if err := linkSDL(link); !errors.Is(err, ErrNoSDL) {
		t.Errorf("without SDL2: %v", err)
	}
}
