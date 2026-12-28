package game

import (
	"os/exec"
	"path/filepath"
	"strconv"

	"golang.org/x/sys/windows"
)

// ownGroup lets a cancelled script take its compilers with it.
func ownGroup(cmd *exec.Cmd) {
	cmd.SysProcAttr = &windows.SysProcAttr{CreationFlags: windows.CREATE_NO_WINDOW}
	if cmd.Cancel != nil {
		cmd.Cancel = func() error {
			return exec.Command("taskkill", "/T", "/F", "/PID", strconv.Itoa(cmd.Process.Pid)).Run()
		}
	}
}

func freeSpace(dir string) (uint64, error) {
	path, err := windows.UTF16PtrFromString(existingParent(dir))
	if err != nil {
		return 0, err
	}
	var free uint64
	err = windows.GetDiskFreeSpaceEx(path, &free, nil, nil)
	return free, err
}

func compiler(tools string) (string, []string, error) {
	return filepath.Join(tools, "llvm-mingw"), nil, nil
}
