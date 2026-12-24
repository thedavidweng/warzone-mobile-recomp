"""End-to-end integration tests for tools/decode_cdn.py (ENCRYPT_COMPRESS and ECCm)."""

import json
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "tools"))
import decode_cdn  # noqa: E402

DECODE_CDN = REPO / "tools" / "decode_cdn.py"


def aes256_cbc_encrypt(plain: bytes) -> bytes:
    """Encrypt a 16-byte-aligned plaintext using the same key/IV as tools/decode_cdn.py."""
    assert len(plain) % 16 == 0
    try:
        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

        enc = Cipher(algorithms.AES256(decode_cdn.KEY), modes.CBC(decode_cdn.IV)).encryptor()
        return enc.update(plain) + enc.finalize()
    except ImportError:
        cp = subprocess.run(
            [
                "openssl",
                "enc",
                "-aes-256-cbc",
                "-e",
                "-nopad",
                "-K",
                decode_cdn.KEY.hex(),
                "-iv",
                decode_cdn.IV.hex(),
            ],
            input=plain,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=True,
        )
        return cp.stdout


def encode_segment(payload: bytes) -> bytes:
    z = zlib.compress(payload)
    pad = (16 - (len(z) % 16)) % 16
    return aes256_cbc_encrypt((b"\x01" * pad) + z)


def build_eccm_archive(entries_spec: list[tuple[str, str, bytes]]) -> bytes:
    """Build a valid ECCm meta_archive matching tools/decode_cdn.py's verifier."""
    header_len = 0x400
    dir_parts = []
    ct_parts = []
    for group, name, plain in entries_spec:
        ct = encode_segment(plain)
        ct_parts.append(ct)
        dir_parts.append(
            struct.pack(
                "<4I",
                len(ct),
                decode_cdn.xxh32(ct),
                len(plain),
                decode_cdn.xxh32(plain),
            )
            + group.encode("utf-8")
            + b"\x00"
            + name.encode("utf-8")
            + b"\x00"
        )

    directory = b"".join(dir_parts)
    dir_ct = encode_segment(directory)
    payload = b"".join(ct_parts)
    archive_len = header_len + len(dir_ct) + len(payload)

    hdr = bytearray(header_len)
    hdr[0:4] = b"ECCm"
    hdr[4:12] = b"35411930"
    hdr[12] = ord("a")
    hdr[13:21] = b"22729281"
    struct.pack_into("<H", hdr, 0x15, header_len)
    struct.pack_into("<4I", hdr, 0x20, 0x10000, len(payload), len(directory), len(dir_ct))
    struct.pack_into("<QQ", hdr, 0x30, decode_cdn.xxh64(dir_ct), decode_cdn.xxh64(payload))
    struct.pack_into("<II", hdr, 0x40, len(entries_spec), archive_len)
    hdr[0x200 : 0x200 + len(b"prod.cdni.callofduty.com")] = b"prod.cdni.callofduty.com"

    header_hash = decode_cdn.xxh64(bytes(hdr[0x1F:header_len]))
    struct.pack_into("<Q", hdr, 0x17, header_hash)
    return bytes(hdr) + dir_ct + payload


class TestCdnDecodePipeline(unittest.TestCase):
    def test_cli_decodes_encrypt_compress_blob(self):
        original = json.dumps({"build": "3.10.0.19854920", "shards": ["a.shard", "b.shard"]}).encode("utf-8")
        blob = b"ENCRYPT_COMPRESS" + encode_segment(original)

        with tempfile.TemporaryDirectory() as tmp:
            inp = Path(tmp) / "manifest.enc"
            out = Path(tmp) / "manifest.json"
            inp.write_bytes(blob)

            cp = subprocess.run(
                [sys.executable, str(DECODE_CDN), str(inp), "--out", str(out)],
                capture_output=True,
                text=True,
                check=True,
            )
            summary = json.loads(cp.stdout)
            self.assertEqual(summary["type"], "ENCRYPT_COMPRESS")
            self.assertEqual(summary["bytes"], len(original))
            self.assertEqual(out.read_bytes(), original)

    def test_cli_decodes_and_extracts_eccm_meta_archive(self):
        manifest_obj = {
            "channel_id": 35411930,
            "data_ver": 22729281,
            "exe_ver": 22729281,
            "patch_ver": 0,
            "suffix": "645c2d81",
            "server_url": "prod.cdni.callofduty.com",
            "dev_server_url": "dev.cdni.callofduty.com",
        }
        manifest_bytes = json.dumps(manifest_obj).encode("utf-8")
        extra_bytes = b"shard-table-v25\n"
        archive = build_eccm_archive([
            ("manifest", "manifest.json", manifest_bytes),
            ("meta", "sub/shards.txt", extra_bytes),
        ])

        with tempfile.TemporaryDirectory() as tmp:
            inp = Path(tmp) / "meta_archive"
            dir_out = Path(tmp) / "meta.decoded"
            ext_dir = Path(tmp) / "extracted"
            inp.write_bytes(archive)

            cp = subprocess.run(
                [
                    sys.executable,
                    str(DECODE_CDN),
                    str(inp),
                    "--out",
                    str(dir_out),
                    "--extract-dir",
                    str(ext_dir),
                ],
                capture_output=True,
                text=True,
                check=True,
            )
            result = json.loads(cp.stdout)
            self.assertEqual(result["type"], "ECCm")
            self.assertEqual(result["channel"], 35411930)
            self.assertEqual(result["build_text"], "22729281")
            self.assertEqual(len(result["entries"]), 2)
            self.assertEqual(
                result["cdn_url"],
                "https://prod.cdni.callofduty.com/wzm/shard_cdn/android/_manifest/cdni_meta_35411930.645c2d81",
            )
            self.assertEqual((ext_dir / "manifest.json").read_bytes(), manifest_bytes)
            self.assertEqual((ext_dir / "sub" / "shards.txt").read_bytes(), extra_bytes)
            self.assertTrue(dir_out.is_file())

    def test_cli_rejects_corrupted_eccm_payload(self):
        archive = bytearray(build_eccm_archive([("manifest", "manifest.json", b'{"ok": true}')]))
        archive[-1] ^= 0xFF

        with tempfile.TemporaryDirectory() as tmp:
            inp = Path(tmp) / "bad_meta"
            inp.write_bytes(bytes(archive))

            cp = subprocess.run(
                [sys.executable, str(DECODE_CDN), str(inp)],
                capture_output=True,
                text=True,
            )
            self.assertNotEqual(cp.returncode, 0)
            self.assertIn("xxh64 mismatch", cp.stderr)


if __name__ == "__main__":
    unittest.main()
