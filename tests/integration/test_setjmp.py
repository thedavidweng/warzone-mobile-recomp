"""RT_SETJMP / RT_LONGJMP (runtime/rt.h), compiled for the host and driven by setjmp_harness.c."""

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CC = shutil.which("clang")


@unittest.skipIf(sys.platform == "win32" or not CC, "needs clang on a POSIX system")
class TestSetjmp(unittest.TestCase):
    def build_and_run(self, opt):
        with tempfile.TemporaryDirectory() as tmp:
            harness = Path(tmp) / "setjmp_harness"
            sources = [REPO / "tests" / "integration" / "setjmp_harness.c"]
            link = []
            if sys.platform == "linux":
                # The Linux pair is assembly in rt.c. The linker drops the rest of rt.c, which needs the whole runtime.
                # rt.c only compiles with the target define that tools/build_wzm.py passes.
                sources.append(REPO / "runtime" / "rt.c")
                link = ["-DWZM_TARGET_452", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-lm", "-pthread"]
            build = subprocess.run(
                [CC, opt, "-w", "-I", REPO / "runtime", "-o", harness, *sources, *link],
                capture_output=True,
                text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([harness], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, f"exit {run.returncode}\n{run.stderr}")

    def test_setjmp_returns_twice_unoptimized(self):
        self.build_and_run("-O0")

    def test_longjmp_restores_callee_saved_registers_optimized(self):
        self.build_and_run("-O2")


if __name__ == "__main__":
    unittest.main()
