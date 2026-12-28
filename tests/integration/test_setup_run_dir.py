"""The run folder points the game at its content without links, which exFAT lacks on Windows (tools/build_wzm.py, runtime/content.c)."""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import build_wzm  # noqa: E402

CC = os.environ.get("WZM_TEST_CC") or shutil.which("cc") or shutil.which("clang")
FILES = "/storage/emulated/0/Android/data/game/files/"


class TestSetupRunDir(unittest.TestCase):
    def setUp(self):
        # WZM_TEST_DIR puts the test on another drive.
        tmp = tempfile.TemporaryDirectory(dir=os.environ.get("WZM_TEST_DIR"))
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.run_dir = self.root / "run"
        self.content = self.root / "Überall content"
        for name in ("shard_cache/xxh64/aa01", "cdn_cache/android/x", "manifest_decoded.json"):
            path = self.content / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"data")
        (self.root / "bins").mkdir()
        (self.root / "bins" / "libgame.so").write_bytes(b"so")

    def set_up(self):
        build_wzm.setup_run_dir(str(self.run_dir), str(self.root / "wzm"), [], str(self.root / "bins"), str(self.content))

    def test_libraries_are_copied_where_links_are_refused(self):
        with mock.patch.object(build_wzm.os, "symlink", side_effect=OSError("no links on this drive")):
            self.set_up()
        self.assertEqual((self.run_dir / "libgame.so").read_bytes(), b"so")
        self.assertFalse((self.run_dir / "libgame.so").is_symlink())

    def test_windows_launch_script_changes_dir(self):
        with mock.patch.object(build_wzm.platform, "system", return_value="Windows"):
            self.set_up()
        self.assertTrue((self.run_dir / "launch.bat").read_bytes().startswith(b'@echo off\r\npushd "%~dp0"\r\n'))

    @unittest.skipUnless(CC, "needs a C compiler")
    def test_runtime_finds_the_content(self):
        exe = self.root / "harness.exe"
        sources = [REPO / "tests" / "integration" / "content_harness.c", REPO / "runtime" / "content.c"]
        subprocess.run([CC, "-pthread", *(["-static"] if os.name == "nt" else []), "-o", exe, *sources], check=True)

        def ask(*paths):
            out = subprocess.run([exe, *paths], cwd=self.run_dir, capture_output=True, check=True).stdout
            return [line.rsplit(" ", 1) for line in out.decode(build_wzm.PATHS_ENCODING).splitlines()]

        self.run_dir.mkdir()
        self.assertEqual(ask("cdn_cache/android/x", FILES + "shard_cache/xxh64/aa01"), [["cdn_cache/android/x", "missing"], ["-", "missing"]])
        self.set_up()
        root = str(self.content)
        self.assertEqual(
            ask("cdn_cache/android/x", "manifest_decoded.json", FILES + "shard_cache/xxh64/aa01", "/sdcard/Android/data/game/files/shard_cache/xxh64/aa01"),
            [[f"{root}/cdn_cache/android/x", "found"], [f"{root}/manifest_decoded.json", "found"], *[[f"{root}/shard_cache/xxh64/aa01", "found"]] * 2],
        )
        self.assertEqual(ask("?maps_sierra"), [["?maps_sierra", "downloaded"]])
        (self.content / "backup_summary.json").write_text(json.dumps({"skipped_scenarios": ["maps_sierra"]}, indent=2))
        self.assertEqual(ask("?maps_sierra", "?maps"), [["?maps_sierra", "skipped"], ["?maps", "downloaded"]])
        self.assertEqual(ask(FILES + "shard_cache_old/a", FILES + "save.dat"), [["-", "missing"]] * 2)


if __name__ == "__main__":
    unittest.main()
