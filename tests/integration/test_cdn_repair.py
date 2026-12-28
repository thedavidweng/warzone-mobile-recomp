"""Integration test for repairing a local copy of the game content (tools/cdn_backup.py --apk --verify)."""

import hashlib
import json
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
sys.path.insert(0, str(REPO / "tests" / "integration"))
import cdn_backup  # noqa: E402
from test_cdn_decode_pipeline import build_eccm_archive  # noqa: E402

GOOD, SAME = b"good shard", b"intact shard"


class TestContentRepair(unittest.TestCase):
    def repair(self, root, fetch):
        shards = [
            {"shard_xhash": name, "shard_size": len(data), "shard_id": hashlib.sha1(data).hexdigest()}
            for name, data in (("aa01", GOOD), ("bb02", SAME))
        ]
        archive = build_eccm_archive([("", "manifest.json", json.dumps({"shards": shards}).encode())])
        inner = root / "split_asset_pack.apk"
        with zipfile.ZipFile(inner, "w") as z:
            z.writestr("assets/shard/meta_archive", archive)
        bundle = root / "game.apkm"
        with zipfile.ZipFile(bundle, "w") as z:
            z.write(inner, inner.name)
        cache = root / "content" / "shard_cache" / "xxh64"
        cache.mkdir(parents=True)
        (cache / "aa01").write_bytes(b"BAD" + GOOD[3:])
        (cache / "bb02").write_bytes(SAME)
        argv = ["cdn_backup.py", "--apk", str(bundle), "--out", str(root / "content"), "--verify"]
        with mock.patch.object(sys, "argv", argv), mock.patch.object(cdn_backup, "fetch", fetch):
            return cdn_backup.main(), cache

    def test_damaged_shard_is_downloaded_again(self):
        urls = []

        def fetch(url, *_args, **_kwargs):
            urls.append(url)
            return GOOD

        with tempfile.TemporaryDirectory() as tmp:
            rc, cache = self.repair(Path(tmp), fetch)
            self.assertEqual(rc, 0)
            self.assertEqual((cache / "aa01").read_bytes(), GOOD)
        self.assertEqual([u.rsplit("/", 1)[-1] for u in urls], ["aa01.shard"])

    def test_damaged_shard_stays_when_the_server_is_gone(self):
        with tempfile.TemporaryDirectory() as tmp:
            rc, cache = self.repair(Path(tmp), mock.Mock(side_effect=OSError("offline")))
            self.assertEqual(rc, 1)
            self.assertTrue((cache / "aa01").exists())

    def test_shard_names_cannot_leave_the_content_folder(self):
        with tempfile.TemporaryDirectory() as tmp:
            manifest = Path(tmp) / "manifest.json"
            manifest.write_text(json.dumps({"shards": [{"shard_xhash": "../../evil", "shard_size": 1}]}))
            with self.assertRaises(SystemExit):
                cdn_backup.backup_from_manifest(str(manifest), tmp)

    def test_optional_parts_are_left_out_and_named(self):
        def part(name, kind, files):
            return {"scenario_name": name, "scenario_type": kind, "files": [{"file_name": n, "shards": i, **more} for n, i, *m in files for more in (m or [{}])]}

        shards = [{"shard_xhash": f"{i:02x}", "shard_size": 1} for i in range(5)]
        manifest = {
            "shards": shards,
            "scenarios": [
                part("root", "mandatory", [("zone/root.ff", [0]), ("zone/shared.ff", [1])]),
                part("maps_sierra", "optional", [("zone/shared.ff", [1]), ("zone/sierra.ff", [2]), ("zone/eng_sierra.ff", [4], {"file_lang": "eng"})]),
            ],
        }
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "manifest.json"
            path.write_text(json.dumps(manifest))
            with mock.patch.object(cdn_backup, "fetch", return_value=b"x"):
                self.assertEqual(cdn_backup.backup_from_manifest(str(path), tmp, skip_scenarios=["maps_sierra"]), 0)
                # Shard 3 belongs to no part and the game always wants shard 4, so they are not optional.
                self.assertEqual(sorted(p.name for p in (Path(tmp) / "shard_cache" / "xxh64").iterdir()), ["00", "01", "03", "04"])
                self.assertEqual(json.loads((Path(tmp) / "backup_summary.json").read_text())["skipped_scenarios"], ["maps_sierra"])
                with self.assertRaises(SystemExit):
                    cdn_backup.backup_from_manifest(str(path), tmp, skip_scenarios=["root"])


if __name__ == "__main__":
    unittest.main()
