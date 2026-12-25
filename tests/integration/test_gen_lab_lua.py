import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
GEN_SCRIPT = REPO / "recompiler" / "gen_lab_lua.py"


class TestGenLabLua(unittest.TestCase):
    def test_generates_headers_externally_and_preserves_mtime(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            lua_dir = tmp_path / "lua_src"
            out_dir = tmp_path / "lua_out"
            lua_dir.mkdir()
            surv_file = lua_dir / "wzmSurvival.lua"
            shop_file = lua_dir / "wzmShop.lua"
            surv_file.write_text("return 'surv:ok'\n", encoding="utf-8")
            shop_file.write_text("return 'shop:ok'\n", encoding="utf-8")

            r1 = subprocess.run(
                [sys.executable, str(GEN_SCRIPT), "--lua-dir", str(lua_dir), "--out", str(out_dir)],
                capture_output=True,
                text=True,
                check=True,
            )
            self.assertIn("wzm_surv_lua.h", r1.stdout)
            hdr = out_dir / "wzm_surv_lua.h"
            self.assertTrue(hdr.is_file())
            txt = hdr.read_text(encoding="utf-8")
            self.assertIn("wzm_surv_lua[]", txt)
            self.assertIn("wzm_surv_lua_len = 17;", txt)
            self.assertIn("wzm_shop_lua[]", txt)
            self.assertIn("wzm_shop_lua_len = 17;", txt)

            # Ensure nothing was written into runtime/
            self.assertFalse((REPO / "runtime" / "wzm_surv_lua.h").exists())

            mtime1 = hdr.stat().st_mtime_ns
            time.sleep(0.05)

            # Re-run unchanged -> must preserve mtime
            r2 = subprocess.run(
                [sys.executable, str(GEN_SCRIPT), "--lua-dir", str(lua_dir), "--out", str(out_dir)],
                capture_output=True,
                text=True,
                check=True,
            )
            self.assertIn("(unchanged)", r2.stdout)
            self.assertEqual(hdr.stat().st_mtime_ns, mtime1)

            # Mutate input -> must update content and advance mtime
            time.sleep(0.05)
            surv_file.write_text("return 'surv:updated'\n", encoding="utf-8")
            subprocess.run(
                [sys.executable, str(GEN_SCRIPT), "--lua-dir", str(lua_dir), "--out", str(out_dir)],
                capture_output=True,
                text=True,
                check=True,
            )
            self.assertIn("wzm_surv_lua_len = 22;", hdr.read_text(encoding="utf-8"))
            self.assertGreater(hdr.stat().st_mtime_ns, mtime1)

    def test_452_target_manifest_and_lua_embed(self):
        import json

        manifest = json.loads((REPO / "targets" / "4.5.2" / "target.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest.get("lua_dir"), "lua")
        lua_dir = REPO / "targets" / "4.5.2" / manifest["lua_dir"]
        self.assertTrue((lua_dir / "wzmSurvival.lua").is_file())
        self.assertTrue((lua_dir / "wzmShop.lua").is_file())

        with tempfile.TemporaryDirectory() as tmp:
            out_dir = Path(tmp) / "gen_452"
            subprocess.run(
                [sys.executable, str(GEN_SCRIPT), "--lua-dir", str(lua_dir), "--out", str(out_dir)],
                capture_output=True,
                text=True,
                check=True,
            )
            hdr = (out_dir / "wzm_surv_lua.h").read_text(encoding="utf-8")
            self.assertIn("wzm_surv_lua[]", hdr)
            self.assertIn("wzm_shop_lua[]", hdr)
            self.assertNotIn("wzm_surv_lua_len = 0;", hdr)
            self.assertNotIn("wzm_shop_lua_len = 0;", hdr)
            self.assertFalse(os.path.exists(REPO / "runtime" / "wzm_surv_lua.h"))


if __name__ == "__main__":
    unittest.main()
