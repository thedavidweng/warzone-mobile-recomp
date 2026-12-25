"""End-to-end integration tests for tools/target_detect.py and targets/*/target.json."""

import json
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
TARGET_DETECT = REPO / "tools" / "target_detect.py"


def build_minimal_elf64_with_build_id(build_id_hex: str) -> bytes:
    """Construct a minimal ELF64 AArch64 binary containing a PT_NOTE GNU Build-ID."""
    desc = bytes.fromhex(build_id_hex)
    name = b"GNU\x00"
    note_hdr = struct.pack("<III", len(name), len(desc), 3)  # NT_GNU_BUILD_ID = 3
    name_padded = name + b"\x00" * ((4 - len(name) % 4) % 4)
    desc_padded = desc + b"\x00" * ((4 - len(desc) % 4) % 4)
    note_blob = note_hdr + name_padded + desc_padded

    ehdr_size = 64
    phdr_size = 56
    note_off = ehdr_size + phdr_size

    e_ident = b"\x7fELF" + bytes([2, 1, 1]) + b"\x00" * 9
    ehdr = (
        e_ident
        + struct.pack(
            "<HHIQQQIHHHHHH",
            3,          # ET_DYN
            183,        # EM_AARCH64
            1,          # EV_CURRENT
            0,          # e_entry
            ehdr_size,  # e_phoff
            0,          # e_shoff
            0,          # e_flags
            ehdr_size,  # e_ehsize
            phdr_size,  # e_phentsize
            1,          # e_phnum
            64,         # e_shentsize
            0,          # e_shnum
            0,          # e_shstrndx
        )
    )
    phdr = struct.pack(
        "<IIQQQQQQ",
        4,               # PT_NOTE
        4,               # PF_R
        note_off,        # p_offset
        note_off,        # p_vaddr
        note_off,        # p_paddr
        len(note_blob),  # p_filesz
        len(note_blob),  # p_memsz
        4,               # p_align
    )
    return ehdr + phdr + note_blob


class TestTargetDetectPipeline(unittest.TestCase):
    def test_all_target_manifests_reference_existing_files(self):
        manifest_paths = sorted((REPO / "targets").glob("*/target.json"))
        self.assertGreaterEqual(len(manifest_paths), 2)

        for mp in manifest_paths:
            with self.subTest(manifest=str(mp)):
                data = json.loads(mp.read_text(encoding="utf-8"))
                self.assertIn("id", data)
                self.assertIn("libgame_buildid", data)
                self.assertIn("libgame_sha256", data)
                tdir = mp.parent

                for key in (
                    "hooks",
                    "insn_hooks",
                    "code_patches",
                    "known_entries",
                    "sl_access_sites",
                    "hot_functions",
                    "slow_files",
                ):
                    if key in data:
                        ref = tdir / data[key]
                        self.assertTrue(ref.is_file(), f"missing {key}: {ref}")
                        self.assertGreater(ref.stat().st_size, 0, f"empty {key}: {ref}")

                if "lua_dir" in data:
                    lua_dir = tdir / data["lua_dir"]
                    self.assertTrue(lua_dir.is_dir(), f"missing lua_dir: {lua_dir}")
                    self.assertTrue(list(lua_dir.glob("*.lua")), f"no .lua files in {lua_dir}")

    def test_cli_detects_452_from_nested_apkm_bundle(self):
        t452 = json.loads((REPO / "targets" / "4.5.2" / "target.json").read_text(encoding="utf-8"))
        elf = build_minimal_elf64_with_build_id(t452["libgame_buildid"])

        with tempfile.TemporaryDirectory() as tmp:
            inner_apk = Path(tmp) / "split_config.arm64_v8a.apk"
            with zipfile.ZipFile(inner_apk, "w") as zf:
                zf.writestr("lib/arm64-v8a/libgame.so", elf)
                zf.writestr("lib/arm64-v8a/libvmpc.so", b"\x7fELFdummy")

            apkm = Path(tmp) / "warzone_452.apkm"
            with zipfile.ZipFile(apkm, "w") as zf:
                zf.write(inner_apk, arcname="split_config.arm64_v8a.apk")

            cp = subprocess.run(
                [sys.executable, str(TARGET_DETECT), str(apkm)],
                capture_output=True,
                text=True,
                check=True,
            )
            result = json.loads(cp.stdout)
            self.assertEqual(result["matched_target"], "4.5.2")
            self.assertEqual(result["version_name"], t452["version_name"])
            self.assertEqual(result["target_status"], "verified")
            self.assertEqual(result["libgame_buildid"], t452["libgame_buildid"])
            self.assertFalse(result["used_clean_copy"])
            self.assertEqual(result["arm64_libs"], ["libgame.so", "libvmpc.so"])

    def test_cli_prefers_clean_copy_in_modded_apk(self):
        t310 = json.loads((REPO / "targets" / "3.10" / "target.json").read_text(encoding="utf-8"))
        clean_elf = build_minimal_elf64_with_build_id(t310["libgame_buildid"])
        modded_elf = build_minimal_elf64_with_build_id("deadbeef" * 4)

        with tempfile.TemporaryDirectory() as tmp:
            apk = Path(tmp) / "modded_310.apk"
            with zipfile.ZipFile(apk, "w") as zf:
                zf.writestr("lib/arm64-v8a/libgame.so", modded_elf)
                zf.writestr("lib/arm64-v8a/liblab.clean.so", clean_elf)

            cp = subprocess.run(
                [sys.executable, str(TARGET_DETECT), str(apk)],
                capture_output=True,
                text=True,
                check=True,
            )
            result = json.loads(cp.stdout)
            self.assertTrue(result["used_clean_copy"])
            self.assertEqual(result["matched_target"], "3.10")
            self.assertEqual(result["libgame_buildid"], t310["libgame_buildid"])

    def test_cli_rejects_bundle_without_libgame(self):
        with tempfile.TemporaryDirectory() as tmp:
            empty_apk = Path(tmp) / "empty.apk"
            with zipfile.ZipFile(empty_apk, "w") as zf:
                zf.writestr("AndroidManifest.xml", b"dummy")

            cp = subprocess.run(
                [sys.executable, str(TARGET_DETECT), str(empty_apk)],
                capture_output=True,
                text=True,
            )
            self.assertNotEqual(cp.returncode, 0)
            self.assertIn("No arm64 libgame.so found", cp.stderr)


if __name__ == "__main__":
    unittest.main()
