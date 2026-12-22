#!/usr/bin/env python3
"""Detect Warzone Mobile target version and extract binaries/splits from any APK/APKS/APKM."""

import argparse
import glob
import hashlib
import io
import json
import os
import struct
import sys
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load_targets():
    out = []
    for p in sorted(glob.glob(os.path.join(REPO, "targets", "*", "target.json"))):
        with open(p, encoding="utf-8") as f:
            t = json.load(f)
            t["_dir"] = os.path.dirname(p)
            out.append(t)
    return out


def elf_build_id(data):
    if len(data) < 64 or data[:4] != b"\x7fELF" or data[4] != 2:
        return None
    phoff = struct.unpack_from("<Q", data, 0x20)[0]
    phentsz, phnum = struct.unpack_from("<HH", data, 0x36)
    for i in range(phnum):
        p_type, _, p_off, _, _, p_filesz, _, _ = struct.unpack_from("<IIQQQQQQ", data, phoff + i * phentsz)
        if p_type != 4:  # PT_NOTE
            continue
        pos, end = p_off, min(len(data), p_off + p_filesz)
        while pos + 12 <= end:
            nsz, dsz, ntype = struct.unpack_from("<III", data, pos)
            name = data[pos + 12 : pos + 12 + nsz].rstrip(b"\x00")
            desc_off = pos + 12 + ((nsz + 3) & ~3)
            if name == b"GNU" and ntype == 3 and desc_off + dsz <= end:
                return data[desc_off : desc_off + dsz].hex()
            pos = desc_off + ((dsz + 3) & ~3)
    return None


def inspect_input(path):
    """Inspect .apkm/.apks/.xapk/.apk/.so or directory and return metadata dict."""
    arm64_bytes = None
    libs = {}

    def scan_apk_zip(zf):
        for n in zf.namelist():
            if n.startswith("lib/arm64-v8a/") and n.endswith(".so"):
                base = os.path.basename(n)
                libs[base] = zf.read(n)

    if os.path.isdir(path):
        for r, _, fs in os.walk(path):
            for f in fs:
                fp = os.path.join(r, f)
                if f.endswith(".so"):
                    libs[f] = open(fp, "rb").read()
                elif f.endswith(".apk") and "arm64" in f:
                    with zipfile.ZipFile(fp) as z:
                        scan_apk_zip(z)
    elif path.lower().endswith(".so"):
        libs["libgame.so"] = open(path, "rb").read()
        d = os.path.dirname(os.path.abspath(path))
        for f in os.listdir(d):
            if f.endswith(".so") and f != os.path.basename(path):
                libs[f] = open(os.path.join(d, f), "rb").read()
    else:
        with zipfile.ZipFile(path) as z:
            names = z.namelist()
            if any(n.startswith("lib/arm64-v8a/") for n in names):
                scan_apk_zip(z)
            else:
                for n in names:
                    if n.endswith(".apk") and "arm64" in n:
                        arm64_bytes = z.read(n)
                        with zipfile.ZipFile(io.BytesIO(arm64_bytes)) as z2:
                            scan_apk_zip(z2)
                        break

    # Prefer unmodified clean copy when a modded APK bundles liblab.clean.so
    game_bytes = libs.get("liblab.clean.so") or libs.get("libgame.so")
    if not game_bytes:
        raise SystemExit(f"No arm64 libgame.so found in {path}")

    sha = hashlib.sha256(game_bytes).hexdigest()
    bid = elf_build_id(game_bytes)
    targets = load_targets()
    matched = None
    for t in targets:
        if t.get("libgame_sha256") == sha or (bid and t.get("libgame_buildid") == bid):
            matched = t
            break

    return {
        "input": os.path.abspath(path),
        "libgame_size": len(game_bytes),
        "libgame_sha256": sha,
        "libgame_buildid": bid,
        "used_clean_copy": "liblab.clean.so" in libs,
        "arm64_libs": sorted(libs.keys()),
        "matched_target": matched["id"] if matched else None,
        "target_status": matched.get("status") if matched else "unknown",
        "version_name": matched.get("version_name") if matched else None,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("inputs", nargs="+", help="APK/APKS/APKM/XAPK/SO files or folders to inspect")
    a = ap.parse_args()
    for p in a.inputs:
        print(json.dumps(inspect_input(p), indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
