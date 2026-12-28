package game

import "os/exec"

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
