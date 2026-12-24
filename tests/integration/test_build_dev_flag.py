"""Integration tests for the --dev flag of tools/build_wzm.py and tools/build_452_macos.py."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import build_452_macos  # noqa: E402
import build_wzm  # noqa: E402


def runtime_jobs(builder, argv):
    """Run builder.main() with the toolchain stubbed out; map runtime/target source name -> (flags, object path)."""
    jobs = {}

    def fake_compile(job):
        _, flags, src, dst, *_ = job
        jobs[Path(src).name] = (flags, dst)
        return (src, 0, "", "")

    def fake_link(cmd, **_):
        Path(cmd[cmd.index("-o") + 1]).touch()
        return subprocess.CompletedProcess(cmd, 0, "")

    with (
        mock.patch.object(sys, "argv", argv),
        mock.patch.object(builder, "compile_one", fake_compile),
        mock.patch.object(subprocess, "check_call"),
        mock.patch.object(subprocess, "check_output", return_value=""),
        mock.patch.object(subprocess, "run", fake_link),
    ):
        assert builder.main() == 0
    return jobs


class TestBuildDevFlag(unittest.TestCase):
    def assert_variants(self, release, dev):
        for name in ("main.c", "hooks_452.c"):
            self.assertIn("-DWZM_RELEASE", release[name][0])
            self.assertNotIn("-DWZM_RELEASE", dev[name][0])
            # objects are cached by mtime, so the two variants must not share a path
            self.assertNotEqual(release[name][1], dev[name][1])

    def test_build_452_macos(self):
        with tempfile.TemporaryDirectory() as tmp:
            argv = ["build_452_macos.py", "--translated", tmp, "--bins", tmp, "--out", tmp]
            self.assert_variants(
                runtime_jobs(build_452_macos, argv),
                runtime_jobs(build_452_macos, [*argv, "--dev"]),
            )

    def test_build_wzm(self):
        with (
            tempfile.TemporaryDirectory() as tmp,
            mock.patch.object(build_wzm, "find_tool", lambda name, _: name),
            mock.patch.object(build_wzm.target_detect, "inspect_input", return_value={"matched_target": "4.5.2"}),
            mock.patch.object(build_wzm, "extract_bundle", return_value=[]),
            mock.patch.object(build_wzm, "apply_code_patches"),
            mock.patch.object(build_wzm, "setup_run_dir"),
        ):
            argv = ["build_wzm.py", "--apk", tmp, "--out", tmp, "--skip-translate"]
            self.assert_variants(
                runtime_jobs(build_wzm, argv),
                runtime_jobs(build_wzm, [*argv, "--dev"]),
            )

    def test_help_documents_dev(self):
        for script in ("build_wzm.py", "build_452_macos.py"):
            out = subprocess.run(
                [sys.executable, str(REPO / "tools" / script), "--help"],
                capture_output=True,
                text=True,
                check=True,
            ).stdout
            self.assertIn("--dev", out)


if __name__ == "__main__":
    unittest.main()
