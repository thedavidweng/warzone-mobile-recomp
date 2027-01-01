"""Parts of the runtime, compiled for the host and driven by a small C program each (*_harness.c)."""

import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
CC = shutil.which("clang")


@unittest.skipIf(sys.platform == "win32" or not CC, "needs clang on a POSIX system")
class TestRuntimeHarnesses(unittest.TestCase):
    def build_and_run(self, name):
        with tempfile.TemporaryDirectory() as tmp:
            harness = Path(tmp) / name
            build = subprocess.run(
                [CC, "-O2", "-w", "-pthread", "-DWZM_TARGET_452", "-I", REPO / "runtime", "-o", harness,
                 REPO / "tests" / "integration" / f"{name}.c", "-lm"],
                capture_output=True,
                text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([harness], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, f"exit {run.returncode}\n{run.stderr}")

    def test_message_encryption_matches_the_published_vectors(self):
        self.build_and_run("net_crypto_harness")

    def test_engine_events_lose_no_wake_up(self):
        self.build_and_run("event_harness")

    def test_a_controller_drives_the_menu(self):
        self.build_and_run("menu_pad_harness")

    def test_asset_lookups_match_the_games_own(self):
        self.build_and_run("assets_harness")


if __name__ == "__main__":
    unittest.main()
