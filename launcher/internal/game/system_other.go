//go:build !darwin

package game

import "errors"

// InstallCompiler has nothing to open: Windows gets its compiler with the build tools, Linux from the package manager.
func InstallCompiler() error { return errors.ErrUnsupported }
