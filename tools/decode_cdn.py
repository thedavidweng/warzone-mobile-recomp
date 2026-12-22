#!/usr/bin/env python3
"""Decode Warzone Mobile CDNi ENCRYPT_COMPRESS blobs and ECCm meta archives."""

import argparse
import json
import struct
import subprocess
import zlib
from pathlib import Path

# Present at 3.10 libgame.so:0x5729f2 and 4.5.2 libgame.so:0x568e6c.
KEY = bytes.fromhex("79dbfaea7c90f0778c883cadcab4edca3085aac97b286e1602422444a300dcf6")
IV = bytes.fromhex("7afae344c0e9c0c287050f5bb4dbd323")

MASK64 = (1 << 64) - 1
X64P1 = 11400714785074694791
X64P2 = 14029467366897019727
X64P3 = 1609587929392839161
X64P4 = 9650029242287828579
X64P5 = 2870177450012600261


def rol64(x, r):
    return ((x << r) | (x >> (64 - r))) & MASK64


def xxh64(data, seed=0):
    n = len(data)
    i = 0
    if n >= 32:
        v1 = (seed + X64P1 + X64P2) & MASK64
        v2 = (seed + X64P2) & MASK64
        v3 = seed & MASK64
        v4 = (seed - X64P1) & MASK64
        while i + 32 <= n:
            out = []
            for j, v in enumerate((v1, v2, v3, v4)):
                lane = struct.unpack_from("<Q", data, i + j * 8)[0]
                v = (v + lane * X64P2) & MASK64
                out.append(rol64(v, 31) * X64P1 & MASK64)
            v1, v2, v3, v4 = out
            i += 32
        h = (rol64(v1, 1) + rol64(v2, 7) + rol64(v3, 12) + rol64(v4, 18)) & MASK64
        for v in (v1, v2, v3, v4):
            v = rol64(v * X64P2 & MASK64, 31) * X64P1 & MASK64
            h ^= v
            h = (h * X64P1 + X64P4) & MASK64
    else:
        h = (seed + X64P5) & MASK64
    h = (h + n) & MASK64
    while i + 8 <= n:
        k = struct.unpack_from("<Q", data, i)[0] * X64P2 & MASK64
        k = rol64(k, 31) * X64P1 & MASK64
        h ^= k
        h = (rol64(h, 27) * X64P1 + X64P4) & MASK64
        i += 8
    if i + 4 <= n:
        h ^= struct.unpack_from("<I", data, i)[0] * X64P1 & MASK64
        h = (rol64(h, 23) * X64P2 + X64P3) & MASK64
        i += 4
    while i < n:
        h ^= data[i] * X64P5 & MASK64
        h = rol64(h, 11) * X64P1 & MASK64
        i += 1
    h ^= h >> 33
    h = h * X64P2 & MASK64
    h ^= h >> 29
    h = h * X64P3 & MASK64
    h ^= h >> 32
    return h & MASK64


MASK32 = (1 << 32) - 1
X32P1 = 2654435761
X32P2 = 2246822519
X32P3 = 3266489917
X32P4 = 668265263
X32P5 = 374761393


def rol32(x, r):
    return ((x << r) | (x >> (32 - r))) & MASK32


def xxh32(data, seed=0):
    n = len(data)
    i = 0
    if n >= 16:
        v1 = (seed + X32P1 + X32P2) & MASK32
        v2 = (seed + X32P2) & MASK32
        v3 = seed & MASK32
        v4 = (seed - X32P1) & MASK32
        while i + 16 <= n:
            out = []
            for j, v in enumerate((v1, v2, v3, v4)):
                lane = struct.unpack_from("<I", data, i + j * 4)[0]
                v = (v + lane * X32P2) & MASK32
                out.append(rol32(v, 13) * X32P1 & MASK32)
            v1, v2, v3, v4 = out
            i += 16
        h = (rol32(v1, 1) + rol32(v2, 7) + rol32(v3, 12) + rol32(v4, 18)) & MASK32
    else:
        h = (seed + X32P5) & MASK32
    h = (h + n) & MASK32
    while i + 4 <= n:
        h = (h + struct.unpack_from("<I", data, i)[0] * X32P3) & MASK32
        h = rol32(h, 17) * X32P4 & MASK32
        i += 4
    while i < n:
        h = (h + data[i] * X32P5) & MASK32
        h = rol32(h, 11) * X32P1 & MASK32
        i += 1
    h ^= h >> 15
    h = h * X32P2 & MASK32
    h ^= h >> 13
    h = h * X32P3 & MASK32
    h ^= h >> 16
    return h & MASK32


def aes256_cbc_decrypt(ct):
    if len(ct) % 16:
        raise ValueError("ciphertext length is not a multiple of 16")
    try:
        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
        dec = Cipher(algorithms.AES256(KEY), modes.CBC(IV)).decryptor()
        return dec.update(ct) + dec.finalize()
    except ImportError:
        cp = subprocess.run(
            ["openssl", "enc", "-aes-256-cbc", "-d", "-nopad", "-K", KEY.hex(), "-iv", IV.hex()],
            input=ct, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        if cp.returncode:
            raise RuntimeError(cp.stderr.decode(errors="replace"))
        return cp.stdout


def decode_segment(ct):
    """Decode one independently keyed AES-CBC + leading-one-padded zlib segment."""
    plain = aes256_cbc_decrypt(ct)
    pad = 0
    while pad < len(plain) and plain[pad] == 1:
        pad += 1
    if pad >= 16:
        raise ValueError("invalid leading-one padding")
    obj = zlib.decompressobj()
    out = obj.decompress(plain[pad:])
    if not obj.eof:
        raise ValueError("truncated zlib stream")
    if obj.unused_data:
        raise ValueError("trailing data after zlib stream")
    return out, pad


def decode_encrypt_compress(blob):
    if not blob.startswith(b"ENCRYPT_COMPRESS"):
        raise ValueError("missing ENCRYPT_COMPRESS magic")
    return decode_segment(blob[16:])


def cstring(buf, pos):
    end = buf.index(0, pos)
    return buf[pos:end].decode("utf-8"), end + 1


def parse_meta_archive(blob, verify=True):
    if len(blob) < 0x400 or blob[:4] != b"ECCm":
        raise ValueError("missing ECCm header")
    channel = int(blob[4:12].decode("ascii"))
    platform = chr(blob[12])
    build_text = blob[13:21].decode("ascii")
    header_len = struct.unpack_from("<H", blob, 0x15)[0]
    header_hash = struct.unpack_from("<Q", blob, 0x17)[0]
    workspace_size, payload_len, dir_plain_len, dir_ct_len = struct.unpack_from("<4I", blob, 0x20)
    dir_hash, payload_hash = struct.unpack_from("<QQ", blob, 0x30)
    entry_count, archive_len = struct.unpack_from("<II", blob, 0x40)
    if archive_len != len(blob):
        raise ValueError(f"archive length mismatch: header {archive_len}, file {len(blob)}")
    if header_len + dir_ct_len + payload_len != len(blob):
        raise ValueError("archive component lengths do not add up")
    if verify:
        if xxh64(blob[0x1f:header_len]) != header_hash:
            raise ValueError("ECCm header xxh64 mismatch")
        if xxh64(blob[header_len:header_len + dir_ct_len]) != dir_hash:
            raise ValueError("ECCm directory xxh64 mismatch")
        if xxh64(blob[header_len + dir_ct_len:]) != payload_hash:
            raise ValueError("ECCm payload xxh64 mismatch")

    directory, dir_pad = decode_segment(blob[header_len:header_len + dir_ct_len])
    if len(directory) != dir_plain_len:
        raise ValueError(f"directory length mismatch: got {len(directory)}, want {dir_plain_len}")

    entries = []
    pos = 0
    for index in range(entry_count):
        stored_len, stored_xxh32, decoded_len, decoded_xxh32 = struct.unpack_from("<4I", directory, pos)
        pos += 16
        group, pos = cstring(directory, pos)
        name, pos = cstring(directory, pos)
        entries.append({
            "index": index, "group": group, "name": name,
            "stored_len": stored_len, "stored_xxh32": stored_xxh32,
            "decoded_len": decoded_len, "decoded_xxh32": decoded_xxh32,
        })
    if pos != len(directory):
        raise ValueError("directory has trailing bytes")
    if sum(e["stored_len"] for e in entries) != payload_len:
        raise ValueError("entry sizes do not match payload length")

    payload_pos = header_len + dir_ct_len
    for e in entries:
        ct = blob[payload_pos:payload_pos + e["stored_len"]]
        payload_pos += e["stored_len"]
        if verify and xxh32(ct) != e["stored_xxh32"]:
            raise ValueError(f"{e['name']}: stored xxh32 mismatch")
        plain, pad = decode_segment(ct)
        if len(plain) != e["decoded_len"]:
            raise ValueError(f"{e['name']}: decoded length mismatch")
        if verify and xxh32(plain) != e["decoded_xxh32"]:
            raise ValueError(f"{e['name']}: plaintext xxh32 mismatch")
        e["plaintext"] = plain
        e["one_padding"] = pad

    return {
        "channel": channel, "platform": platform, "build_text": build_text,
        "header_len": header_len, "workspace_size": workspace_size,
        "payload_len": payload_len, "directory": directory,
        "directory_one_padding": dir_pad, "entries": entries,
        "prod_base": blob[0x200:0x280].split(b"\0", 1)[0].decode("ascii", "replace"),
        "dev_base": blob[0x280:0x300].split(b"\0", 1)[0].decode("ascii", "replace"),
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("input", type=Path)
    ap.add_argument("--out", type=Path, help="output file for ENCRYPT_COMPRESS, or decoded directory for ECCm")
    ap.add_argument("--extract-dir", type=Path, help="extract ECCm member files here")
    ap.add_argument("--no-verify", action="store_true")
    args = ap.parse_args()
    blob = args.input.read_bytes()

    if blob.startswith(b"ENCRYPT_COMPRESS"):
        out, pad = decode_encrypt_compress(blob)
        outpath = args.out or args.input.with_suffix(args.input.suffix + ".decoded")
        outpath.parent.mkdir(parents=True, exist_ok=True)
        outpath.write_bytes(out)
        print(json.dumps({"type": "ENCRYPT_COMPRESS", "output": str(outpath), "bytes": len(out), "one_padding": pad}))
        return

    meta = parse_meta_archive(blob, verify=not args.no_verify)
    dir_out = args.out or args.input.with_name(args.input.name + ".decoded")
    dir_out.parent.mkdir(parents=True, exist_ok=True)
    dir_out.write_bytes(meta["directory"])
    extract_dir = args.extract_dir
    written = []
    if extract_dir:
        extract_dir.mkdir(parents=True, exist_ok=True)
        for e in meta["entries"]:
            name = e["name"] or e["group"] or f"entry{e['index']}"
            path = extract_dir / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(e["plaintext"])
            written.append(str(path))
    result = {
        "type": "ECCm", "channel": meta["channel"], "platform": meta["platform"],
        "build_text": meta["build_text"], "directory_output": str(dir_out),
        "entries": [{k: e[k] for k in ("index", "group", "name", "stored_len", "decoded_len", "one_padding")} for e in meta["entries"]],
        "extracted": written,
    }
    first = meta["entries"][0]["plaintext"] if meta["entries"] else b""
    try:
        manifest = json.loads(first)
        result["manifest"] = {k: manifest.get(k) for k in (
            "channel_id", "data_ver", "exe_ver", "patch_ver", "suffix", "server_url", "dev_server_url")}
        result["cdn_url"] = "https://%s/wzm/shard_cdn/android/_manifest/cdni_meta_%s.%s" % (
            manifest["server_url"], manifest["channel_id"], manifest["suffix"])
    except Exception:
        pass
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
