package game

import (
	"errors"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"

	"golang.org/x/sys/unix"
)

func format(st *unix.Statfs_t) string {
	switch st.Type {
	case unix.EXFAT_SUPER_MAGIC:
		return "exFAT"
	case unix.MSDOS_SUPER_MAGIC:
		return "FAT"
	}
	return ""
}

// compiler is a component on x86-64, because SteamOS has neither a compiler nor a way to install one that lasts.
// Elsewhere it is the system's.
func compiler(tools string) (string, []string, error) {
	if runtime.GOARCH == "amd64" {
		return filepath.Join(tools, "llvm"), nil, linkSDL(filepath.Join(tools, "libSDL2.so"))
	}
	for _, tool := range []string{"clang", "clang++", "llvm-objdump", "ld.lld"} {
		if _, err := exec.LookPath(tool); err != nil {
			return "", nil, ErrNoCompiler
		}
	}
	if exec.Command("pkg-config", "--exists", "sdl2").Run() != nil {
		return "", nil, ErrNoCompiler
	}
	return "", nil, nil
}

var sdlDirs = []string{"/usr/lib64", "/usr/lib/x86_64-linux-gnu", "/usr/lib"}

// linkSDL puts the system's SDL2 where the build looks for it.
func linkSDL(link string) error {
	for _, dir := range sdlDirs {
		lib := filepath.Join(dir, "libSDL2-2.0.so.0")
		if !exists(lib) {
			continue
		}
		if err := os.Remove(link); err != nil && !errors.Is(err, os.ErrNotExist) {
			return err
		}
		return os.Symlink(lib, link)
	}
	return ErrNoSDL
}
