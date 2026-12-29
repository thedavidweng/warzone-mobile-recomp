package game

import (
	"archive/tar"
	"archive/zip"
	"bufio"
	"bytes"
	"compress/gzip"
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"

	"github.com/ulikunitz/xz"
)

type component struct {
	name   string
	url    string
	sha256 string
	size   int64
	// keep is the part of the archive to install, by its path there; empty is all of it.
	keep string
}

const (
	pythonURL = "https://github.com/astral-sh/python-build-standalone/releases/download/20261215/cpython-3.14.11%2B20261215-"
	pythonEnd = "-install_only_stripped.tar.gz"
	sdlURL    = "https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/"
	mingwURL  = "https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/"
	moltenURL = "https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.2/"
)

var (
	macSDL    = component{"SDL2.framework", sdlURL + "SDL2-2.32.10.dmg", "4a7ac31640d70214e848f994be8a12849c0f97918a7e6c2e27a40036166d1a7f", 2041846, "SDL2.framework"}
	macMolten = component{"libMoltenVK.dylib", moltenURL + "MoltenVK-macos.tar", "f95765a6229cb7b915990a2890ce12ebe36a730b021545d3d52ae69ce4c4024e", 59563008, "MoltenVK/MoltenVK/dynamic/dylib/macOS/libMoltenVK.dylib"}
)

var componentsFor = map[string][]component{
	"darwin/arm64": {
		{"python", pythonURL + "aarch64-apple-darwin" + pythonEnd, "31560ea435133f1f81691492e56a84471e618ce242a835eb87e24c79c57c993c", 24151264, "python"},
		macSDL, macMolten,
	},
	"darwin/amd64": {
		{"python", pythonURL + "x86_64-apple-darwin" + pythonEnd, "9e108fdb39f20ebcd1e618c3ece8d34e9b98731429e5f81729c867e94604b191", 24054998, "python"},
		macSDL, macMolten,
	},
	"windows/amd64": {
		{"python", pythonURL + "x86_64-pc-windows-msvc" + pythonEnd, "2f672c11688b2da2978d8cdad544ae6b8260e015a913f0890b57855da0d7a69d", 23771439, "python"},
		{"llvm-mingw", mingwURL + "llvm-mingw-20261215-ucrt-x86_64.zip", "3a8a99a53ba23f48e8f9c41214e3170a97aeb1b0b7d9dd2eb4e2c514669a2797", 190743735, "llvm-mingw-20261215-ucrt-x86_64"},
	},
	"linux/amd64": {
		{"python", pythonURL + "x86_64-unknown-linux-gnu" + pythonEnd, "af8720bd1e0d71d84f3da6cbf0d8ac93fc1bc381e868f173c880a3f134bd0b19", 32766168, "python"},
		// Built for making Windows programs, but its clang and lld make Linux ones too, at a tenth of the size of LLVM's own release.
		{"llvm", mingwURL + "llvm-mingw-20261215-ucrt-ubuntu-22.04-x86_64.tar.xz", "7f4e94c4c3a22644d55d161c15c3c0cb4aae2373a83af87e460bb8c0af7058be", 84086044, "llvm-mingw-20261215-ucrt-ubuntu-22.04-x86_64"},
		// Debian 11's headers and libraries, as Chromium is built with.
		{"sysroot", "https://commondatastorage.googleapis.com/chrome-linux-sysroot/f851add76bdae472fb6c94b4f920bc4a132d85ac607951391297f636af7e934e", "f851add76bdae472fb6c94b4f920bc4a132d85ac607951391297f636af7e934e", 19314716, ""},
		{"SDL2", sdlURL + "SDL2-2.32.10.tar.gz", "5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165", 7630262, "SDL2-2.32.10/include"},
	},
	"linux/arm64": {
		{"python", pythonURL + "aarch64-unknown-linux-gnu" + pythonEnd, "0d5e1d3b73331d78d11d2d8653f20fb6efb1ac2fac62845cd7fdd87dc2da2758", 28284866, "python"},
	},
}

func platformComponents() []component { return componentsFor[runtime.GOOS+"/"+runtime.GOARCH] }

// installComponents downloads what is missing from dir. A component's folder appears only once it is complete.
func installComponents(ctx context.Context, dir string, list []component, progress func(done, total int64)) error {
	var missing []component
	var total int64
	for _, c := range list {
		stamp, _ := os.ReadFile(filepath.Join(dir, c.name+".sha256"))
		if string(stamp) != c.sha256 || !exists(filepath.Join(dir, c.name)) {
			missing = append(missing, c)
			total += c.size
		}
	}
	var before int64
	for _, c := range missing {
		if err := installComponent(ctx, dir, c, func(n int64) { progress(before+n, total) }); err != nil {
			return fmt.Errorf("%s: %w", c.name, err)
		}
		before += c.size
	}
	return nil
}

func installComponent(ctx context.Context, dir string, c component, progress func(int64)) error {
	tmp := filepath.Join(dir, "."+c.name+".new")
	if err := os.RemoveAll(tmp); err != nil {
		return err
	}
	defer func() { _ = os.RemoveAll(tmp) }()
	unpacked := filepath.Join(tmp, "files")
	if err := os.MkdirAll(unpacked, 0o755); err != nil {
		return err
	}
	archive := filepath.Join(tmp, filepath.Base(c.url))
	if err := download(ctx, c, archive, progress); err != nil {
		return err
	}
	if err := unpack(ctx, archive, unpacked, c.keep); err != nil {
		return err
	}
	dst := filepath.Join(dir, c.name)
	if err := os.RemoveAll(dst); err != nil {
		return err
	}
	if err := os.Rename(filepath.Join(unpacked, filepath.FromSlash(c.keep)), dst); err != nil {
		return err
	}
	return os.WriteFile(dst+".sha256", []byte(c.sha256), 0o600)
}

func download(ctx context.Context, c component, dst string, progress func(int64)) error {
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, c.url, nil)
	if err != nil {
		return err
	}
	resp, err := http.DefaultClient.Do(req)
	if err != nil {
		return err
	}
	defer func() { _ = resp.Body.Close() }()
	if resp.StatusCode != http.StatusOK {
		return fmt.Errorf("the server answered %s", resp.Status)
	}
	f, err := os.Create(dst)
	if err != nil {
		return err
	}
	h := sha256.New()
	_, err = io.Copy(io.MultiWriter(f, h, &counter{report: progress}), resp.Body)
	if err := errors.Join(err, f.Close()); err != nil {
		return err
	}
	if got := hex.EncodeToString(h.Sum(nil)); got != c.sha256 {
		return fmt.Errorf("the download is damaged (SHA-256 %s)", got)
	}
	return nil
}

type counter struct {
	n      int64
	report func(int64)
}

func (c *counter) Write(p []byte) (int, error) {
	c.n += int64(len(p))
	c.report(c.n)
	return len(p), nil
}

func unpack(ctx context.Context, archive, dst, keep string) error {
	switch {
	case strings.HasSuffix(archive, ".dmg"):
		return unpackDMG(ctx, archive, dst, keep)
	case strings.HasSuffix(archive, ".zip"):
		return unpackZip(archive, dst)
	}
	f, err := os.Open(archive)
	if err != nil {
		return err
	}
	defer func() { _ = f.Close() }()
	// By its first bytes: not every download is named after its format.
	in := bufio.NewReader(f)
	magic, err := in.Peek(6)
	if err != nil {
		return err
	}
	var r io.Reader = in
	switch {
	case bytes.HasPrefix(magic, []byte{0x1f, 0x8b}):
		r, err = gzip.NewReader(in)
	case bytes.Equal(magic, []byte("\xfd7zXZ\x00")):
		r, err = xz.NewReader(in)
	}
	if err != nil {
		return err
	}
	return unpackTar(r, dst, keep)
}

func unpackDMG(ctx context.Context, archive, dst, keep string) error {
	// Not beside the archive: macOS mounts nothing inside an external drive that ignores ownership.
	mount, err := os.MkdirTemp("", "wzm-launcher-")
	if err != nil {
		return err
	}
	defer func() { _ = os.Remove(mount) }()
	if out, err := exec.CommandContext(ctx, "/usr/bin/hdiutil", "attach", "-nobrowse", "-readonly", "-mountpoint", mount, archive).CombinedOutput(); err != nil {
		return fmt.Errorf("open disk image: %w: %s", err, out)
	}
	defer func() { _ = exec.Command("/usr/bin/hdiutil", "detach", mount).Run() }()
	if out, err := exec.CommandContext(ctx, "/usr/bin/ditto", filepath.Join(mount, keep), filepath.Join(dst, keep)).CombinedOutput(); err != nil {
		return fmt.Errorf("copy from disk image: %w: %s", err, out)
	}
	return nil
}

func unpackTar(r io.Reader, dst, keep string) error {
	root, err := os.OpenRoot(dst)
	if err != nil {
		return err
	}
	defer func() { _ = root.Close() }()
	tr := tar.NewReader(r)
	for {
		h, err := tr.Next()
		if errors.Is(err, io.EOF) {
			return nil
		}
		if err != nil {
			return err
		}
		name := filepath.Clean(filepath.FromSlash(h.Name))
		if keep != "" && name != filepath.FromSlash(keep) && !strings.HasPrefix(name, filepath.FromSlash(keep)+string(filepath.Separator)) {
			continue
		}
		if err := root.MkdirAll(filepath.Dir(name), 0o755); err != nil {
			return err
		}
		switch h.Typeflag {
		case tar.TypeDir:
			err = root.MkdirAll(name, 0o755)
		case tar.TypeSymlink:
			err = root.Symlink(h.Linkname, name)
		case tar.TypeLink:
			err = root.Link(filepath.Clean(filepath.FromSlash(h.Linkname)), name)
		case tar.TypeReg:
			err = writeFile(root, name, tr, h.FileInfo().Mode().Perm())
		}
		if err != nil {
			return err
		}
	}
}

func unpackZip(archive, dst string) error {
	root, err := os.OpenRoot(dst)
	if err != nil {
		return err
	}
	defer func() { _ = root.Close() }()
	zr, err := zip.OpenReader(archive)
	if err != nil {
		return err
	}
	defer func() { _ = zr.Close() }()
	for _, f := range zr.File {
		name := filepath.Clean(filepath.FromSlash(f.Name))
		if f.FileInfo().IsDir() {
			if err := root.MkdirAll(name, 0o755); err != nil {
				return err
			}
			continue
		}
		if err := root.MkdirAll(filepath.Dir(name), 0o755); err != nil {
			return err
		}
		src, err := f.Open()
		if err != nil {
			return err
		}
		err = writeFile(root, name, src, 0o755)
		_ = src.Close()
		if err != nil {
			return err
		}
	}
	return nil
}

func writeFile(root *os.Root, name string, r io.Reader, perm os.FileMode) error {
	f, err := root.OpenFile(name, os.O_CREATE|os.O_WRONLY|os.O_TRUNC, perm)
	if err != nil {
		return err
	}
	_, err = io.Copy(f, r)
	return errors.Join(err, f.Close())
}
