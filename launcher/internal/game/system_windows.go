package game

import (
	"os/exec"
	"path/filepath"
	"strconv"
	"unsafe"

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

var getDiskFreeSpace = windows.NewLazySystemDLL("kernel32.dll").NewProc("GetDiskFreeSpaceW")

// DriveOf describes the drive that a folder is on, or will be on.
func DriveOf(dir string) (Drive, error) {
	path, err := windows.UTF16PtrFromString(existingParent(dir))
	if err != nil {
		return Drive{}, err
	}
	root := make([]uint16, windows.MAX_PATH+1)
	if err := windows.GetVolumePathName(path, &root[0], uint32(len(root))); err != nil {
		return Drive{}, err
	}
	name := make([]uint16, windows.MAX_PATH+1)
	if err := windows.GetVolumeInformation(&root[0], nil, 0, nil, nil, nil, &name[0], uint32(len(name))); err != nil {
		return Drive{}, err
	}
	d := Drive{Format: windows.UTF16ToString(name)}
	if d.Format == "FAT32" {
		d.Format = "FAT"
	}
	if err := windows.GetDiskFreeSpaceEx(path, &d.Free, nil, nil); err != nil {
		return Drive{}, err
	}
	var sectors, bytes, free, total uint32
	if ok, _, err := getDiskFreeSpace.Call(uintptr(unsafe.Pointer(&root[0])), uintptr(unsafe.Pointer(&sectors)),
		uintptr(unsafe.Pointer(&bytes)), uintptr(unsafe.Pointer(&free)), uintptr(unsafe.Pointer(&total))); ok == 0 {
		return Drive{}, err
	}
	d.Cluster = uint64(sectors) * uint64(bytes)
	return d, nil
}

func compiler(tools string) (string, []string, error) {
	return filepath.Join(tools, "llvm-mingw"), nil, nil
}
