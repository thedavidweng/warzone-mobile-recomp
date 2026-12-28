package game

import (
	"os/exec"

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

func compiler(string) (string, []string, error) {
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
