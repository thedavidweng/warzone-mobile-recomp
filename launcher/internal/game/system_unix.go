//go:build unix

package game

import (
	"os/exec"
	"syscall"

	"golang.org/x/sys/unix"
)

// ownGroup lets a cancelled script take its compilers with it, and the game outlive a signal to the launcher.
func ownGroup(cmd *exec.Cmd) {
	cmd.SysProcAttr = &syscall.SysProcAttr{Setpgid: true}
	if cmd.Cancel != nil {
		cmd.Cancel = func() error { return syscall.Kill(-cmd.Process.Pid, syscall.SIGKILL) }
	}
}

// DriveOf describes the drive that a folder is on, or will be on.
func DriveOf(dir string) (Drive, error) {
	var st unix.Statfs_t
	if err := unix.Statfs(existingParent(dir), &st); err != nil {
		return Drive{}, err
	}
	cluster := uint64(st.Bsize)
	return Drive{Format: format(&st), Free: uint64(st.Bavail) * cluster, Cluster: cluster}, nil
}
