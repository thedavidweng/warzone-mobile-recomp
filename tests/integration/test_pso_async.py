"""Deferred and parallel pipeline builds (runtime/pso_async.c), compiled for the host with a stub Vulkan driver."""

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CC = shutil.which("cc") or shutil.which("clang")
SCENARIOS = (
    "parallel",
    "frame_first",
    "defer",
    "quick_build_is_ready",
    "destroy_while_pending",
    "drain_waits_for_load",
    "deferred_builds_count",
    "unknown_extension",
)


@unittest.skipIf(sys.platform == "win32" or not CC, "needs a POSIX C compiler")
class TestPsoAsync(unittest.TestCase):
    def test_scenarios(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "pso_harness"
            sources = [REPO / "tests" / "integration" / "pso_harness.c", REPO / "runtime" / "pso_async.c"]
            flags = ["-g", "-fsanitize=address", "-pthread", "-I", REPO / "runtime"]
            subprocess.run([CC, *flags, "-o", exe, *sources], check=True)
            for name in SCENARIOS:
                with self.subTest(name):
                    run = subprocess.run([exe, name], capture_output=True, text=True, timeout=30)
                    self.assertEqual(run.returncode, 0, run.stderr)


if __name__ == "__main__":
    unittest.main()
