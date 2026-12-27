"""Integration test for setup_run_dir on Windows, where symlinks may be refused (tools/build_wzm.py)."""

import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import build_wzm  # noqa: E402


class TestSetupRunDirWindows(unittest.TestCase):
    def test_directories_become_junctions_and_launch_bat_changes_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            bins = root / "bins"
            bins.mkdir()
            (bins / "libgame.so").write_bytes(b"so")
            cdn = root / "cdn"
            (cdn / "cdn_cache").mkdir(parents=True)
            (cdn / "shard_cache").mkdir()
            run = root / "run"

            junctions = []

            def fake_junction(src, dst):
                junctions.append((Path(src), Path(dst)))
                os.mkdir(dst)

            fake_winapi = mock.Mock(CreateJunction=fake_junction)
            with (
                mock.patch.object(build_wzm.platform, "system", return_value="Windows"),
                mock.patch.object(build_wzm.os, "symlink", side_effect=OSError("symlink refused")),
                mock.patch.dict(sys.modules, {"_winapi": fake_winapi}),
            ):
                build_wzm.setup_run_dir(str(run), str(root / "libgame.exe"), [], str(bins), {}, str(cdn))

            self.assertEqual(
                sorted(junctions),
                sorted([
                    (cdn / "cdn_cache", run / "cdn_cache"),
                    (cdn / "shard_cache", run / "fs" / "storage" / "emulated" / "0" / "Android" / "data" / "com.activision.callofduty.warzone" / "files" / "shard_cache"),
                ]),
            )
            self.assertEqual((run / "libgame.so").read_bytes(), b"so")
            self.assertTrue((run / "launch.bat").read_bytes().startswith(b'@echo off\r\npushd "%~dp0"\r\n'))

    def test_failed_junction_leaves_no_empty_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "cdn" / "cdn_cache").mkdir(parents=True)
            run = root / "run"

            def failing_junction(src, dst):
                os.mkdir(dst)
                raise OSError("no reparse points on this volume")

            with (
                mock.patch.object(build_wzm.platform, "system", return_value="Windows"),
                mock.patch.object(build_wzm.os, "symlink", side_effect=OSError("symlink refused")),
                mock.patch.dict(sys.modules, {"_winapi": mock.Mock(CreateJunction=failing_junction)}),
                self.assertRaises(OSError),
            ):
                build_wzm.setup_run_dir(str(run), str(root / "libgame.exe"), [], str(root), {}, str(root / "cdn"))
            self.assertFalse((run / "cdn_cache").exists())


if __name__ == "__main__":
    unittest.main()
