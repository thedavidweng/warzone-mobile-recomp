"""Integration tests for tools/gen_target_matrix.py."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import gen_target_matrix  # noqa: E402

GEN_SCRIPT = REPO / "tools" / "gen_target_matrix.py"


class TestGenTargetMatrix(unittest.TestCase):
    def test_rendered_matrix_includes_known_targets(self):
        md = gen_target_matrix.render_targets_markdown(REPO)
        self.assertIn("| `4.5.2` |", md)
        self.assertIn("| `3.10` |", md)

    def test_cli_check_passes_for_fresh_file_and_fails_for_stale(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "targets.md"
            subprocess.run([sys.executable, str(GEN_SCRIPT), "--out", str(out)], check=True)
            cp_ok = subprocess.run(
                [sys.executable, str(GEN_SCRIPT), "--out", str(out), "--check"],
                capture_output=True,
                text=True,
            )
            self.assertEqual(cp_ok.returncode, 0)

            out.write_text("stale\n", encoding="utf-8")
            cp_bad = subprocess.run(
                [sys.executable, str(GEN_SCRIPT), "--out", str(out), "--check"],
                capture_output=True,
                text=True,
            )
            self.assertNotEqual(cp_bad.returncode, 0)


if __name__ == "__main__":
    unittest.main()
