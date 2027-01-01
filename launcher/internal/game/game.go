// Package game installs, repairs and starts the recompiled game. It drives the Python scripts in tools/.
package game

import (
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"runtime"
	"strings"
)

// Settings are the user's choices, kept between runs.
type Settings struct {
	APK string `json:"apk"`
	// Dir holds everything the launcher makes: the build, the game content and the build tools.
	Dir string `json:"dir"`
	// Content is a copy of the game content somewhere else. Empty is Dir/content.
	Content string `json:"content,omitempty"`
	Parts
}

// Parts are the optional downloads. The game fetches textures that are missing while it runs, but not maps.
type Parts struct {
	Verdansk bool `json:"verdansk"`
	Textures bool `json:"textures"`
	// Skins are the textures of operator and weapon skins. They need Textures.
	Skins bool `json:"skins"`
}

func (p Parts) covers(want Parts) bool {
	return (p.Verdansk || !want.Verdansk) && (p.Textures || !want.Textures) && (p.Skins || !want.Skins || !want.Textures)
}

type State int

const (
	NotInstalled State = iota
	// Unfinished is an installation that was stopped or failed. Installing again goes on from there.
	Unfinished
	// Outdated is a game built from other sources than those of this launcher. It still runs.
	Outdated
	Ready
)

// Game is one installation. Kit is the folder with recompiler/, runtime/, targets/ and tools/.
type Game struct {
	Kit        string
	ConfigPath string
	Settings   Settings
}

func Open(kit, configPath, defaultDir string) (*Game, error) {
	g := &Game{Kit: kit, ConfigPath: configPath, Settings: Settings{Dir: defaultDir, Parts: Parts{true, true, true}}}
	data, err := os.ReadFile(configPath)
	if errors.Is(err, fs.ErrNotExist) {
		return g, nil
	}
	if err != nil {
		return nil, err
	}
	return g, json.Unmarshal(data, &g.Settings)
}

func (g *Game) Save() error {
	data, err := json.MarshalIndent(g.Settings, "", "  ")
	if err != nil {
		return err
	}
	if err := os.MkdirAll(filepath.Dir(g.ConfigPath), 0o755); err != nil {
		return err
	}
	return replaceFile(g.ConfigPath, data)
}

func replaceFile(path string, data []byte) error {
	if err := os.WriteFile(path+".new", data, 0o600); err != nil {
		return err
	}
	return os.Rename(path+".new", path)
}

func (g *Game) path(parts ...string) string {
	return filepath.Join(append([]string{g.Settings.Dir}, parts...)...)
}

func (g *Game) contentDir() string {
	if g.Settings.Content != "" {
		return g.Settings.Content
	}
	return g.path("content")
}

func (g *Game) LogPath() string { return g.path("launcher.log") }

func (g *Game) GameLogPath() string { return g.path("run", "game.log") }

func (g *Game) launchScript() string {
	if runtime.GOOS == "windows" {
		return g.path("run", "launch.bat")
	}
	return g.path("run", "launch.sh")
}

func (g *Game) stampPath() string { return g.path("installed.json") }

type stamp struct {
	Kit string `json:"kit"`
}

func (g *Game) State() State {
	data, err := os.ReadFile(g.stampPath())
	if err != nil {
		if exists(g.path("build")) || exists(g.path("content")) || exists(g.path("tools")) {
			return Unfinished
		}
		return NotInstalled
	}
	var s stamp
	if json.Unmarshal(data, &s) != nil || !exists(g.launchScript()) {
		return Unfinished
	}
	if digest, err := g.kitDigest(); err != nil || digest != s.Kit {
		return Outdated
	}
	return Ready
}

func (g *Game) markInstalled() error {
	digest, err := g.kitDigest()
	if err != nil {
		return err
	}
	data, err := json.Marshal(stamp{Kit: digest})
	if err != nil {
		return err
	}
	return replaceFile(g.stampPath(), data)
}

// kitDigest tells whether the game needs a new build: it changes only with the sources the game is built from.
func (g *Game) kitDigest() (string, error) {
	h := sha256.New()
	for _, dir := range []string{"recompiler", "runtime", "targets", "tools"} {
		err := filepath.WalkDir(filepath.Join(g.Kit, dir), func(p string, d fs.DirEntry, err error) error {
			if err != nil {
				return err
			}
			if d.IsDir() {
				if d.Name() == "__pycache__" {
					return fs.SkipDir
				}
				return nil
			}
			rel, _ := filepath.Rel(g.Kit, p)
			_, _ = io.WriteString(h, filepath.ToSlash(rel)+"\x00")
			f, err := os.Open(p)
			if err != nil {
				return err
			}
			_, err = io.Copy(h, f)
			return errors.Join(err, f.Close())
		})
		if err != nil {
			return "", err
		}
	}
	return hex.EncodeToString(h.Sum(nil)), nil
}

func exists(p string) bool {
	_, err := os.Stat(p)
	return err == nil
}

// IsBundle tells whether a file can be the game's APK, by its name.
func IsBundle(path string) bool {
	switch strings.ToLower(filepath.Ext(path)) {
	case ".apk", ".apks", ".apkm", ".xapk":
		return true
	}
	return false
}

func existingParent(dir string) string {
	for !exists(dir) && filepath.Dir(dir) != dir {
		dir = filepath.Dir(dir)
	}
	return dir
}

const folderName = "Warzone Mobile Recompiled"

// InstallDir is where the game goes when the user picks a folder: into the folder itself when it is empty or holds an
// installation already, else into a new folder inside.
func InstallDir(picked string) string {
	if exists(filepath.Join(picked, "installed.json")) || exists(filepath.Join(picked, "launcher.log")) {
		return picked
	}
	if entries, err := os.ReadDir(picked); err == nil && len(entries) == 0 {
		return picked
	}
	return filepath.Join(picked, folderName)
}

// IsContent tells whether a folder is a copy of the game content, as cdn_backup.py makes it.
func IsContent(dir string) bool { return exists(filepath.Join(dir, "shard_cache", "xxh64")) }
