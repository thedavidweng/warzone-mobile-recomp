"""Integration tests for tools/scrub_log.py."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import scrub_log  # noqa: E402

SCRUB_LOG = REPO / "tools" / "scrub_log.py"


class TestScrubLogPipeline(unittest.TestCase):
    def test_scrubs_paths_ips_emails_and_tokens(self):
        sample = (
            "Loaded /Users/alice/wzm/run/libgame.so and C:\\Users\\bob\\game\\wzm.exe\n"
            "Peer 192.168.1.42 contacted alice@example.com with Authorization: secret_tok_123\n"
        )
        out = scrub_log.scrub_text(sample)
        self.assertNotIn("alice", out)
        self.assertNotIn("bob", out)
        self.assertNotIn("192.168.1.42", out)
        self.assertNotIn("secret_tok_123", out)
        self.assertIn("/Users/<user>/wzm/run/libgame.so", out)
        self.assertIn("<redacted-ip>", out)
        self.assertIn("<redacted-email>", out)
        self.assertIn("<redacted>", out)

    def test_cli_scrubs_file_to_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "wzm_log.txt"
            dst = Path(tmp) / "clean.txt"
            src.write_text("path=/home/charlie/build token=abc999\n", encoding="utf-8")
            cp = subprocess.run(
                [sys.executable, str(SCRUB_LOG), str(src), "-o", str(dst)],
                capture_output=True,
                text=True,
                check=True,
            )
            self.assertEqual(cp.returncode, 0)
            cleaned = dst.read_text(encoding="utf-8")
            self.assertNotIn("charlie", cleaned)
            self.assertNotIn("abc999", cleaned)
            self.assertIn("/home/<user>/build", cleaned)


if __name__ == "__main__":
    unittest.main()
