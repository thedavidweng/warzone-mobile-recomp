package game

import (
	"os/exec"
	"path/filepath"
	"strings"

	"golang.org/x/sys/unix"
)

func format(st *unix.Statfs_t) string {
	name := unix.ByteSliceToString(st.Fstypename[:])
	if known, ok := map[string]string{"apfs": "APFS", "hfs": "HFS", "exfat": "exFAT", "msdos": "FAT", "ntfs": "NTFS"}[name]; ok {
		return known
	}
	return name
}

// compiler finds Apple's command line tools. xcrun is not asked first: without the tools it opens a dialog of its own.
func compiler(string) (string, []string, error) {
	if exec.Command("/usr/bin/xcode-select", "-p").Run() != nil {
		return "", nil, ErrNoCompiler
	}
	clang, err := exec.Command("/usr/bin/xcrun", "--find", "clang").Output()
	if err != nil {
		return "", nil, ErrNoCompiler
	}
	sdk, err := exec.Command("/usr/bin/xcrun", "--sdk", "macosx", "--show-sdk-path").Output()
	if err != nil {
		return "", nil, ErrNoCompiler
	}
	bin := filepath.Dir(strings.TrimSpace(string(clang)))
	return filepath.Dir(bin), []string{"SDKROOT=" + strings.TrimSpace(string(sdk))}, nil
}

// InstallCompiler opens Apple's installer for the command line tools.
func InstallCompiler() error { return exec.Command("/usr/bin/xcode-select", "--install").Run() }
