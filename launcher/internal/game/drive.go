package game

import (
	"os"
	"runtime"
	"slices"
)

// Drive is the volume that holds a folder.
type Drive struct {
	// Format is the name of the file system as users know it.
	Format string
	Free   uint64
	// Cluster is the smallest space a file takes.
	Cluster uint64
}

// BestFormat is the file system to recommend.
var BestFormat = map[string]string{"darwin": "APFS", "windows": "NTFS", "linux": "ext4"}[runtime.GOOS]

// Recommended tells whether the game is known to work on the drive. FAT drives waste a lot of space on small files, and
// only some systems can make links on them.
func (d Drive) Recommended() bool {
	good := map[string][]string{"darwin": {"APFS", "HFS"}, "windows": {"NTFS", "ReFS"}}[runtime.GOOS]
	if good == nil {
		return d.Format != "exFAT" && d.Format != "FAT"
	}
	return slices.Contains(good, d.Format)
}

// Writable tells whether files can be made in a folder, or in the closest folder above that exists.
func Writable(dir string) bool {
	probe, err := os.MkdirTemp(existingParent(dir), ".wzm-launcher-")
	if err != nil {
		return false
	}
	return os.Remove(probe) == nil
}
