#!/usr/bin/env python3
"""Download and verify Warzone Mobile CDN shards, aggregates, and streamed assets."""

import argparse
import concurrent.futures as cf
import hashlib
import http.client
import json
import os
import re
import struct
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import decode_cdn  # noqa: E402

CDNI_HOST = "prod.cdni.callofduty.com"
ASSETS_HOST = "cod-assets.cdn.callofduty.com"
UA = {"User-Agent": "Dalvik/2.1.0"}
XPAK_PAD = 0xA7A7A7A7A7A7A7A7

_tls = threading.local()
PROGRESS = False


def progress(step, done=0, total=0):
    """Same lines as tools/build_wzm.py --progress."""
    if PROGRESS:
        print(f"@progress {step} {done} {total}", flush=True)


def manifest_from_apk(apk, out_dir):
    """Decode the list of downloads that ships in the APK, and keep it where the build looks for it."""
    def find(zf):
        for n in zf.namelist():
            if n == "assets/shard/meta_archive":
                return zf.read(n)
        for n in zf.namelist():
            if n.endswith("split_asset_pack.apk"):
                with zf.open(n) as f, zipfile.ZipFile(f) as inner:
                    return find(inner)
        return None

    if os.path.isdir(apk):
        apk = os.path.join(apk, "split_asset_pack.apk")
    with zipfile.ZipFile(apk) as zf:
        blob = find(zf)
    if blob is None:
        raise SystemExit(f"No content list (assets/shard/meta_archive) in {apk}")
    entries = decode_cdn.parse_meta_archive(blob)["entries"]
    manifest = next(e["plaintext"] for e in entries if e["name"] == "manifest.json")
    path = os.path.join(out_dir, "manifest_decoded.json")
    save_atomic(path, manifest)
    return path


def damaged_shards(shard_dir, ids, jobs):
    """Shards on disk whose contents do not match their checksum. They stay until a good copy replaces them."""
    names = [x for x in ids if ids[x] and os.path.exists(os.path.join(shard_dir, x))]
    bad = set()
    with cf.ThreadPoolExecutor(max_workers=min(jobs, os.cpu_count() or 4)) as ex:
        for i, (x, sha) in enumerate(zip(names, ex.map(lambda x: sha1_file(os.path.join(shard_dir, x)), names), strict=True), 1):
            if sha != ids[x]:
                bad.add(x)
            if i % 100 == 0 or i == len(names):
                progress("verify", i, len(names))
    print(f"[backup] Checked {len(names)} shards, {len(bad)} damaged", flush=True)
    return bad


def _conn(host, fresh=False):
    conns = getattr(_tls, "conns", None)
    if conns is None:
        conns = _tls.conns = {}
    if fresh and host in conns:
        try:
            conns[host].close()
        except Exception:
            pass
        del conns[host]
    c = conns.get(host)
    if c is None:
        c = conns[host] = http.client.HTTPSConnection(host, timeout=60)
    return c


def fetch(url, want_size=None, tries=4):
    u = urllib.parse.urlsplit(url)
    err = None
    for attempt in range(tries):
        try:
            c = _conn(u.netloc)
            c.request("GET", u.path, headers=UA)
            r = c.getresponse()
            data = r.read()
            if r.status in (301, 302, 303, 307, 308):
                with urllib.request.urlopen(urllib.request.Request(url, headers=UA), timeout=60) as r2:
                    data = r2.read()
            elif r.status != 200:
                raise urllib.error.HTTPError(url, r.status, r.reason, r.headers, None)
            if want_size is not None and len(data) != want_size:
                raise IOError(f"size {len(data)}, expected {want_size}")
            return data
        except urllib.error.HTTPError as e:
            if e.code in (403, 404, 410):
                raise
            err = e
        except Exception as e:
            err = e
            _conn(u.netloc, fresh=True)
        time.sleep(2 * (attempt + 1))
    raise err


def fetch_stream(url, sink, tries=3):
    u = urllib.parse.urlsplit(url)
    err = None
    for attempt in range(tries):
        try:
            c = http.client.HTTPSConnection(u.netloc, timeout=180)
            try:
                c.request("GET", u.path, headers=UA)
                r = c.getresponse()
                if r.status != 200:
                    raise urllib.error.HTTPError(url, r.status, r.reason, r.headers, None)
                if sink(r):
                    return True
            finally:
                c.close()
            err = IOError("incomplete stream")
        except urllib.error.HTTPError as e:
            if e.code in (403, 404, 410):
                raise
            err = e
        except Exception as e:
            err = e
        time.sleep(3 * (attempt + 1))
    raise err


def save_atomic(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".part"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def sha1_file(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        while True:
            b = f.read(1 << 20)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def xpak_entries(data):
    out, i = [], 0x8000
    while i + 20 <= len(data):
        k, s1, z, _s2 = struct.unpack_from("<QIII", data, i)
        if k in (0, XPAK_PAD) or z:
            break
        out.append((k, s1))
        i += 20
    return out


def backup_from_manifest(manifest_path, out_dir, stream_dirs=("android/wzm_2/23",), jobs=32, all_langs=True, langs=None, skip_streams=False, verify=False, skip_scenarios=(), skip_skins=False):
    d = json.load(open(manifest_path, encoding="utf-8"))
    shards = d["shards"]
    for s in shards:
        if not re.fullmatch(r"[0-9a-f]+", s["shard_xhash"]):  # it becomes a file name
            raise SystemExit(f"Bad shard name in the content list: {s['shard_xhash']!r}")
    suffix = d.get("suffix") or ""
    if not suffix and "." in os.path.basename(manifest_path):
        suffix = os.path.basename(manifest_path).rsplit(".", 1)[-1]

    optional = {sc["scenario_name"] for sc in d.get("scenarios", []) if sc["scenario_type"] == "optional"}
    if not optional.issuperset(skip_scenarios):
        raise SystemExit(f"Only these scenarios can be skipped: {', '.join(sorted(optional))}")
    scenarios = [sc for sc in d.get("scenarios", []) if sc["scenario_name"] not in skip_scenarios]
    # The game wants the text and the default shaders of every part, installed or not. When they are missing, its own
    # installer runs and deletes content that this device does not need, such as other languages.
    always = [f for sc in d.get("scenarios", []) for f in sc["files"] if f.get("file_lang") or f.get("file_dsss_idx") == 0]
    kept = {i for f in [*always, *(f for sc in scenarios for f in sc["files"])] for i in f["shards"]}
    skipped = {i for sc in d.get("scenarios", []) for f in sc["files"] for i in f["shards"]} - kept

    shard_dir = os.path.join(out_dir, "shard_cache", "xxh64")
    os.makedirs(shard_dir, exist_ok=True)

    need = {}
    ids = {}
    if all_langs:
        for i, s in enumerate(shards):
            if i not in skipped:
                need[s["shard_xhash"]] = s["shard_size"]
                ids[s["shard_xhash"]] = s.get("shard_id", "")
    else:
        lang_set = set(langs or ["eng"])
        for sc in scenarios:
            for f in sc.get("files", []):
                lang = f.get("file_lang")
                if lang is None or lang in lang_set:
                    for idx in f["shards"]:
                        s = shards[idx]
                        need[s["shard_xhash"]] = s["shard_size"]
                        ids[s["shard_xhash"]] = s.get("shard_id", "")

    damaged = damaged_shards(shard_dir, ids, jobs) if verify else set()

    def shard_ok(x, n):
        if x in damaged:
            return False
        p = os.path.join(shard_dir, x)
        return os.path.exists(p) and os.path.getsize(p) == n

    todo = {x: n for x, n in need.items() if not shard_ok(x, n)}
    print(f"[backup] {len(need)} total shards ({sum(need.values())/1e9:.2f} GB), {len(todo)} missing ({sum(todo.values())/1e9:.2f} GB)", flush=True)

    # 1) Download aggregates when available
    agg_suffix = d.get("suffix")
    if isinstance(agg_suffix, int):
        agg_suffix = f"{agg_suffix:x}"
    aggs = d.get("aggregates") or []
    lock = threading.Lock()
    got_bytes = [0]
    total_todo_bytes = sum(todo.values()) or 1
    last_log = [0.0]
    last_progress = [0.0]

    def log_progress(prefix, n):
        with lock:
            got_bytes[0] += n
            now = time.time()
            if now - last_progress[0] > 0.5:
                last_progress[0] = now
                progress("maps", got_bytes[0], total_todo_bytes)
            if now - last_log[0] > 5:
                last_log[0] = now
                pct = 100.0 * got_bytes[0] / total_todo_bytes
                print(f"[backup] {prefix}: {got_bytes[0]/1e9:.2f}/{total_todo_bytes/1e9:.2f} GB ({pct:.1f}%)", flush=True)

    if todo and aggs and agg_suffix:
        plan = []
        left = dict(todo)
        agg_list = []
        for a in aggs:
            items = [(shards[i]["shard_xhash"], shards[i]["shard_size"]) for i in a.get("shards", [])]
            total = sum(n for _, n in items)
            if total:
                agg_list.append((a["aggregate_name"], items, total))
        while agg_list:
            best = None
            for k, (name, items, total) in enumerate(agg_list):
                want = sum(n for x, n in dict(items).items() if x in left)
                if want >= 4_000_000 and want >= 0.5 * total and (best is None or want > best[0]):
                    best = (want, k)
            if best is None:
                break
            name, items, _ = agg_list.pop(best[1])
            plan.append((name, items))
            for x, _ in items:
                left.pop(x, None)

        print(f"[backup] Downloading {len(plan)} aggregates (covering {len(todo) - len(left)} shards), {len(left)} single shards remaining", flush=True)

        def dl_agg(entry):
            name, items = entry
            url = f"https://{CDNI_HOST}/wzm/shard_cdn/android/_aggregate/{name}.{agg_suffix}"
            def sink(r):
                for x, n in items:
                    buf = bytearray()
                    while len(buf) < n:
                        chunk = r.read(min(n - len(buf), 1 << 20))
                        if not chunk:
                            return False
                        buf += chunk
                    if x in todo and not shard_ok(x, n):
                        data = bytes(buf)
                        exp_sha = ids.get(x)
                        if exp_sha and hashlib.sha1(data).hexdigest() != exp_sha:
                            raise IOError(f"sha1 mismatch for shard {x} in aggregate {name}")
                        save_atomic(os.path.join(shard_dir, x), data)
                        damaged.discard(x)
                        log_progress("aggregates", n)
                return True
            try:
                fetch_stream(url, sink)
            except Exception as e:
                print(f"[backup] aggregate {name} failed ({e}); will fall back to single shards", flush=True)

        with cf.ThreadPoolExecutor(max_workers=min(12, max(4, jobs // 3))) as ex:
            list(ex.map(dl_agg, plan))

    # 2) Download any remaining single shards
    single = [(x, n) for x, n in need.items() if not shard_ok(x, n)]
    failed_shards = []
    if single:
        print(f"[backup] Downloading {len(single)} single shards ({sum(n for _, n in single)/1e9:.2f} GB)...", flush=True)
        def dl_one(it):
            x, n = it
            url = f"https://{CDNI_HOST}/wzm/shard_cdn/android/{x[:2]}/{x}.shard"
            try:
                data = fetch(url, n)
                exp_sha = ids.get(x)
                if exp_sha and hashlib.sha1(data).hexdigest() != exp_sha:
                    raise IOError(f"sha1 mismatch for {x}")
                save_atomic(os.path.join(shard_dir, x), data)
                damaged.discard(x)
                log_progress("shards", n)
            except Exception as e:
                with lock:
                    failed_shards.append((x, str(e)))
        with cf.ThreadPoolExecutor(max_workers=jobs) as ex:
            list(ex.map(dl_one, single))

    print(f"[backup] Shards phase done: {len(failed_shards)} failed", flush=True)

    # 3) Streamed texture/model chunks from *_cdn.xpak
    failed_streams = []
    total_streams = 0
    if not skip_streams and stream_dirs:
        chunks = {}
        seen_files = set()
        for sc in scenarios:
            for f in sc.get("files", []):
                fname = f["file_name"]
                if not fname.endswith("_cdn.xpak") or fname in seen_files or (skip_skins and fname.endswith("_mtx_cdn.xpak")):
                    continue
                seen_files.add(fname)
                parts = [shards[i] for i in f["shards"]]
                if not all(shard_ok(p["shard_xhash"], p["shard_size"]) for p in parts):
                    continue
                data = b"".join(open(os.path.join(shard_dir, p["shard_xhash"]), "rb").read() for p in parts)
                for k, s1 in xpak_entries(data):
                    chunks[(k, s1)] = s1 >> 1
        total_streams = len(chunks)
        stream_root = os.path.join(out_dir, "cdn_cache")
        ctodo = []
        for (k, s1), sz in chunks.items():
            tail = f"{k & 0xff:02x}/{k:016x}_{sz:08x}_{s1 & 1}"
            if any(os.path.exists(os.path.join(stream_root, *sd.split("/"), *tail.split("/"))) and os.path.getsize(os.path.join(stream_root, *sd.split("/"), *tail.split("/"))) == sz for sd in stream_dirs):
                continue
            ctodo.append((tail, sz))
        print(f"[backup] Streamed chunks: {total_streams} total ({sum(chunks.values())/1e9:.2f} GB), {len(ctodo)} missing ({sum(x[1] for x in ctodo)/1e9:.2f} GB), dirs={list(stream_dirs)}", flush=True)

        sgot = [0]
        stotal = sum(x[1] for x in ctodo) or 1
        slast = [0.0]

        def dl_chunk(item):
            tail, sz = item
            last_err = None
            for sd in stream_dirs:
                rel = f"{sd}/{tail}"
                url = f"https://{ASSETS_HOST}/{rel}"
                try:
                    data = fetch(url, sz, tries=2)
                    dst = os.path.join(stream_root, *rel.split("/"))
                    save_atomic(dst, data)
                    with lock:
                        sgot[0] += sz
                        now = time.time()
                        if now - last_progress[0] > 0.5:
                            last_progress[0] = now
                            progress("textures", sgot[0], stotal)
                        if now - slast[0] > 5:
                            slast[0] = now
                            print(f"[backup] streams: {sgot[0]/1e9:.2f}/{stotal/1e9:.2f} GB ({100.0*sgot[0]/stotal:.1f}%)", flush=True)
                    return
                except urllib.error.HTTPError as e:
                    last_err = e
                    if e.code != 404:
                        break
                except Exception as e:
                    last_err = e
            with lock:
                failed_streams.append((tail, str(last_err)))

        if ctodo:
            with cf.ThreadPoolExecutor(max_workers=jobs) as ex:
                list(ex.map(dl_chunk, ctodo))
        print(f"[backup] Streams phase done: {len(failed_streams)} failed out of {total_streams}", flush=True)

    summary = {
        "manifest": manifest_path,
        "total_shards": len(need),
        "failed_shards": len(failed_shards),
        "total_streams": total_streams,
        "failed_streams": len(failed_streams),
        "skipped_scenarios": list(skip_scenarios),  # runtime/content.c and the launcher read this
        "skipped_skins": skip_skins,
        "timestamp": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
    }
    with open(os.path.join(out_dir, "backup_summary.json"), "w") as f:
        json.dump(summary, f, indent=2)
    print("[backup] Summary:", json.dumps(summary), flush=True)
    return 0 if not failed_shards and not failed_streams else 1


def main():
    ap = argparse.ArgumentParser()
    source = ap.add_mutually_exclusive_group(required=True)
    source.add_argument("--manifest", help="manifest.json from tools/decode_cdn.py")
    source.add_argument("--apk", help="take the manifest from the game's APK bundle, or a folder of split APKs")
    ap.add_argument("--out", required=True)
    ap.add_argument("--stream-dir", default="android/wzm_2/23,android/iw9_2/23", help="comma-separated stream CDN prefixes to try")
    ap.add_argument("--jobs", type=int, default=32)
    ap.add_argument("--langs", default="all", help="'all' or comma-separated lang codes")
    ap.add_argument("--skip-streams", action="store_true")
    ap.add_argument("--skip-skins", action="store_true", help="leave out the streamed textures of operator and weapon skins")
    ap.add_argument("--skip-scenario", action="append", default=[], metavar="NAME", help="leave out an optional part, such as maps_sierra (Verdansk)")
    ap.add_argument("--verify", action="store_true", help="check the shards on disk and download damaged ones again")
    ap.add_argument("--progress", action="store_true", help="print machine-readable progress lines")
    a = ap.parse_args()
    global PROGRESS
    PROGRESS = a.progress
    all_langs = a.langs.strip().lower() == "all"
    langs = None if all_langs else [x.strip() for x in a.langs.split(",") if x.strip()]
    sdirs = tuple(x.strip() for x in a.stream_dir.split(",") if x.strip())
    manifest = a.manifest or manifest_from_apk(a.apk, a.out)
    return backup_from_manifest(manifest, a.out, sdirs, a.jobs, all_langs, langs, a.skip_streams, a.verify, a.skip_scenario, a.skip_skins)


if __name__ == "__main__":
    sys.exit(main())
