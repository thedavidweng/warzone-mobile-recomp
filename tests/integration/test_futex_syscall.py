"""The emulated Linux futex syscall in runtime/shims_sys.c, compiled for the host and driven through imp_syscall."""

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CC = shutil.which("cc") or shutil.which("clang")


@unittest.skipIf(sys.platform == "win32" or not CC, "needs a POSIX C compiler")
class TestFutexSyscall(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.harness = Path(cls.tmp.name) / "futex_harness"
        sources = [REPO / "tests" / "integration" / "futex_harness.c", REPO / "runtime" / "shims_sys.c"]
        build = subprocess.run(
            [CC, "-O1", "-w", "-pthread", "-I", REPO / "runtime", "-o", cls.harness, *sources],
            capture_output=True,
            text=True,
        )
        if build.returncode:
            raise AssertionError(build.stderr)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_scenario(self, name):
        run = subprocess.run([self.harness, name], capture_output=True, text=True, timeout=30)
        self.assertEqual(run.returncode, 0, f"{name}: exit {run.returncode}\n{run.stderr}")

    def test_wake_reaches_the_waiter_of_its_own_address(self):
        self.run_scenario("wake_other_address")

    def test_wake_count(self):
        self.run_scenario("wake_count")

    def test_wake_all(self):
        self.run_scenario("wake_all")

    def test_value_mismatch(self):
        self.run_scenario("value_mismatch")

    def test_wait_takes_a_relative_timeout(self):
        self.run_scenario("wait_relative")

    def test_wait_bitset_takes_a_monotonic_deadline(self):
        self.run_scenario("bitset_monotonic_deadline")

    def test_wait_bitset_takes_a_realtime_deadline(self):
        self.run_scenario("bitset_realtime_deadline")

    def test_wait_bitset_with_a_past_deadline(self):
        self.run_scenario("bitset_past_deadline")


if __name__ == "__main__":
    unittest.main()
