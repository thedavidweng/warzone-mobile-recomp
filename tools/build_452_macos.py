#!/usr/bin/env python3
"""Build a native macOS Apple Silicon (arm64) binary for Warzone Mobile 4.5.2."""

import argparse
import concurrent.futures as cf
import glob
import json
import os
import shutil
import subprocess
import sys
import time

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "tools"))
from build_wzm import (  # noqa: E402
    HOT_OPT_FLAG,
    SLOW_OPT_FLAG,
    BASELINE_OPT_FLAG,
    extract_opt_flag,
    is_obj_cached,
    load_target_tiers,
    native_cpu_flags,
    plan_translated_jobs,
    replace_opt_flag,
    resolve_pgo_flags,
    translated_cpu_flags,
    write_opt_stamp,
)
from build_wzm import LARGE_CHUNK_BYTES as LARGE_CHUNK_BYTES  # noqa: E402
from build_wzm import load_addr_set as load_addr_set  # noqa: E402
from build_wzm import resolve_chunk_opt_flags as resolve_chunk_opt_flags  # noqa: E402
from build_wzm import scan_defined_addrs as scan_defined_addrs  # noqa: E402


def pkg(cmd):
    return subprocess.check_output(cmd, text=True).split()


def find_llvm_tool(llvm_bin, name):
    if llvm_bin:
        p = os.path.join(llvm_bin, name)
        if os.path.exists(p):
            return p
    for d in ("/opt/homebrew/opt/llvm/bin", "/usr/local/opt/llvm/bin"):
        p = os.path.join(d, name)
        if os.path.exists(p):
            return p
    return shutil.which(name) or name


def compile_one(args):
    compiler, flags, src, dst, allow_o0_fallback, dep_mtime, *rest = args
    note = rest[0] if rest else ""
    use_flags = list(flags)
    want_opt = extract_opt_flag(use_flags)
    if is_obj_cached(src, dst, want_opt, allow_o0_fallback, dep_mtime):
        return (src, 0, "", "cached")
    cmd = [compiler] + use_flags + ["-c", src, "-o", dst]
    try:
        r = subprocess.run(
            cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            errors="replace",
            timeout=240 if allow_o0_fallback else 300,
        )
        if r.returncode == 0 and allow_o0_fallback:
            write_opt_stamp(dst, want_opt)
        return (src, r.returncode, r.stdout, note)
    except subprocess.TimeoutExpired:
        if allow_o0_fallback and want_opt != "-O0":
            ladder = ("-O1", "-O0") if want_opt in ("-O3", "-O2") else ("-O0",)
            for fb_opt in ladder:
                fb_flags = replace_opt_flag(use_flags, fb_opt)
                try:
                    r = subprocess.run(
                        [compiler] + fb_flags + ["-c", src, "-o", dst],
                        stdout=subprocess.PIPE,
                        stderr=subprocess.STDOUT,
                        text=True,
                        errors="replace",
                        timeout=300,
                    )
                    if r.returncode == 0:
                        write_opt_stamp(dst, fb_opt)
                    return (src, r.returncode, r.stdout, f"{fb_opt.lstrip('-')}(timeout-fallback)")
                except subprocess.TimeoutExpired:
                    continue
        return (src, 124, "compile timed out", "timeout")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--translated", required=True, help="directory containing gen/ and gen_m1..3/")
    ap.add_argument("--bins", required=True, help="directory containing libgame.so, libeevsdgz.so, libvmpc.so, libc++_shared.so")
    ap.add_argument("--out", required=True, help="build output directory")
    ap.add_argument("--llvm-bin", default="", help="path to Homebrew LLVM bin directory")
    ap.add_argument("--jobs", type=int, default=6, help="parallel compiler jobs")
    ap.add_argument("--dev", action="store_true", help="development build: omit -DWZM_RELEASE and compile in diagnostic capture (wzm_shot.flag, WZM_DIAG_SHOT)")
    ap.add_argument("--pgo-gen", action="store_true", help="instrument runtime and hot chunks with -fprofile-instr-generate")
    ap.add_argument("--pgo-use", default="", help="optimize runtime and hot chunks using merged LLVM .profdata")
    a = ap.parse_args()

    try:
        pgo_cflags, pgo_ldflags, pgo_subdir = resolve_pgo_flags(a.pgo_gen, a.pgo_use)
    except (ValueError, FileNotFoundError) as exc:
        ap.error(str(exc))

    cc = find_llvm_tool(a.llvm_bin, "clang")
    cxx = find_llvm_tool(a.llvm_bin, "clang++")
    obj_dir = os.path.join(a.out, "obj")
    # runtime/target objects depend on WZM_RELEASE and PGO mode and are cached by mtime
    rt_obj_dir = os.path.join(obj_dir, "dev") if a.dev else obj_dir
    hot_obj_dir = os.path.join(obj_dir, pgo_subdir) if pgo_subdir else ""
    if pgo_subdir:
        rt_obj_dir = os.path.join(rt_obj_dir, pgo_subdir)
    for d in (obj_dir, rt_obj_dir, *([hot_obj_dir] if hot_obj_dir else [])):
        os.makedirs(d, exist_ok=True)

    sdl_cflags = pkg(["pkg-config", "--cflags", "sdl2"])
    sdl_libs = pkg(["pkg-config", "--libs", "sdl2"])

    gen_dir = os.path.join(a.translated, "gen")
    target_dir = os.path.join(REPO, "targets", "4.5.2")
    with open(os.path.join(target_dir, "target.json"), encoding="utf-8") as f:
        target_cfg = json.load(f)
    lua_inc_flags = []
    lua_hdrs = []
    lua_rel = target_cfg.get("lua_dir")
    if lua_rel:
        lua_src_dir = os.path.join(target_dir, lua_rel)
        lua_out_dir = os.path.join(a.out, "lua_gen")
        subprocess.check_call([
            sys.executable,
            os.path.join(REPO, "recompiler", "gen_lab_lua.py"),
            "--lua-dir", lua_src_dir,
            "--out", lua_out_dir,
        ])
        lua_inc_flags = ["-I", lua_out_dir]
        lua_hdrs = glob.glob(os.path.join(lua_out_dir, "*.h"))
    cpu_flags = native_cpu_flags()
    common_cflags = [
        "-w",
        "-DWZM_TARGET_452",
        *([] if a.dev else ["-DWZM_RELEASE"]),
        "-fno-crash-diagnostics",
        "-ffp-contract=off",
        "-fno-strict-aliasing",
        "-fwrapv",
        *cpu_flags,
        "-I", os.path.join(REPO, "runtime"),
        "-I", os.path.join(REPO, "runtime", "fsr"),
        *lua_inc_flags,
        "-I", gen_dir,
    ]
    rt_cflags = common_cflags + ["-O2"] + pgo_cflags + sdl_cflags
    gen_cflags = common_cflags + translated_cpu_flags() + [BASELINE_OPT_FLAG]
    cxxflags = [
        "-w", "-O2", "-std=c++20", *cpu_flags,
        "-DASTCENC_DECOMPRESS_ONLY",
        "-DASTCENC_SSE=0", "-DASTCENC_AVX=0",
        "-DASTCENC_POPCNT=0", "-DASTCENC_F16C=0",
        "-DASTCENC_NEON=1",
        "-I", os.path.join(REPO, "runtime"),
    ]

    rt_c_files = [
        "rt.c", "main.c", "shims_libc.c", "shims_core.c", "shims_pthread.c",
        "shims_libm_str.c", "shims_sys.c", "shims_proc.c", "shims_io.c",
        "shims_android.c", "shims_audio.c", "shims_misc.c", "shims_vulkan.c", "pso_async.c",
        "shims_window.c", "inflate.c", "jni.c", "jni_table.c", "wzmnet.c",
        "settings.c", "console.c", "gfx_settings.c", "overlay_vk.c", "sl_pool.c", "bc7_encode.c", "fsr4.c",
        os.path.join("fsr", "fsr_cpu.c"),
    ]
    rt_headers = (
        glob.glob(os.path.join(REPO, "runtime", "*.h"))
        + glob.glob(os.path.join(REPO, "runtime", "*.inc"))
        + glob.glob(os.path.join(REPO, "runtime", "fsr", "*.h"))
        + glob.glob(os.path.join(target_dir, "*.h"))
        + lua_hdrs
    )
    rt_dep_mtime = max((os.path.getmtime(p) for p in rt_headers), default=0.0)

    jobs = []
    objs = []
    for rel in rt_c_files:
        src = os.path.join(REPO, "runtime", rel)
        dst = os.path.join(rt_obj_dir, "rt_" + rel.replace(os.sep, "_") + ".o")
        jobs.append((cc, rt_cflags, src, dst, False, rt_dep_mtime))
        objs.append(dst)

    for rel in ("hooks_452.c", "match_452.c", "bots_452.c", "stubs_452.c"):
        src = os.path.join(REPO, "targets", "4.5.2", rel)
        dst = os.path.join(rt_obj_dir, "t452_" + rel + ".o")
        jobs.append((cc, rt_cflags, src, dst, False, rt_dep_mtime))
        objs.append(dst)

    # Auto-generate cross-module PLT forwarding bridge (libgame <-> libc++_shared / libvmpc / libeevsdgz)
    bridge_c = os.path.join(a.out, "mod_bridge.c")
    bridge_cmd = [
        sys.executable,
        os.path.join(REPO, "tools", "gen_mod_bridge.py"),
        "--imports-table", os.path.join(gen_dir, "imports_table.c"),
        "--imports-table", os.path.join(a.translated, "gen_m1", "m1_imports_table.c"),
        "--imports-table", os.path.join(a.translated, "gen_m2", "m2_imports_table.c"),
        "--imports-table", os.path.join(a.translated, "gen_m3", "m3_imports_table.c"),
        "--mod", f"{os.path.join(a.bins, 'libgame.so')}:0",
        "--mod", f"{os.path.join(a.bins, 'libeevsdgz.so')}:1",
        "--mod", f"{os.path.join(a.bins, 'libvmpc.so')}:2",
        "--mod", f"{os.path.join(a.bins, 'libc++_shared.so')}:3",
        "--out", bridge_c,
    ]
    subprocess.check_call(bridge_cmd)
    bridge_o = os.path.join(rt_obj_dir, "mod_bridge.c.o")
    jobs.append((cc, rt_cflags, bridge_c, bridge_o, False, rt_dep_mtime))
    objs.append(bridge_o)

    rt_cpp_files = [os.path.join(REPO, "runtime", "astc_decode.cpp")] + sorted(
        glob.glob(os.path.join(REPO, "runtime", "astc", "astcenc_*.cpp"))
    )
    for src in rt_cpp_files:
        dst = os.path.join(obj_dir, "cpp_" + os.path.basename(src) + ".o")
        jobs.append((cxx, cxxflags, src, dst, False, 0.0))
        objs.append(dst)

    t0 = time.time()
    print(f"[build] Compiling {len(jobs)} runtime/target files...", flush=True)
    with cf.ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for src, rc, out, _ in ex.map(compile_one, jobs):
            if rc != 0:
                print(f"[ERROR] {src}:\n{out[:2000]}", flush=True)
                return 1
    print(f"[build] Runtime compiled OK in {time.time() - t0:.1f}s", flush=True)

    gen_srcs = sorted(glob.glob(os.path.join(gen_dir, "rec_*.c"))) + [
        os.path.join(gen_dir, "functable.c"),
        os.path.join(gen_dir, "imports_table.c"),
    ]
    for m in (1, 2, 3):
        mdir = os.path.join(a.translated, f"gen_m{m}")
        if os.path.isdir(mdir):
            gen_srcs += sorted(glob.glob(os.path.join(mdir, f"m{m}_rec_*.c"))) + [
                os.path.join(mdir, f"m{m}_functable.c"),
                os.path.join(mdir, f"m{m}_imports_table.c"),
            ]

    hot_addrs, slow_addrs = load_target_tiers(target_dir, target_cfg)
    gjobs, gen_objs, tier_counts = plan_translated_jobs(
        cc,
        gen_cflags,
        gen_srcs,
        obj_dir,
        hot_addrs=hot_addrs,
        slow_addrs=slow_addrs,
        max_workers=a.jobs,
        hot_extra_flags=pgo_cflags,
        hot_obj_dir=hot_obj_dir,
    )
    objs.extend(gen_objs)

    t1 = time.time()
    done = 0
    failed = 0
    print(
        f"[build] Compiling {len(gjobs)} translated C files "
        f"(baseline {BASELINE_OPT_FLAG}: {tier_counts['baseline']}, hot {HOT_OPT_FLAG}: {tier_counts['hot']}, "
        f"slow {SLOW_OPT_FLAG}: {tier_counts['slow']}, large {SLOW_OPT_FLAG}: {tier_counts['large']}, "
        f"m1 -O2: {tier_counts['m1']}; {a.jobs} workers)...",
        flush=True,
    )
    with cf.ThreadPoolExecutor(max_workers=a.jobs) as ex:
        futs = [ex.submit(compile_one, j) for j in gjobs]
        for fut in cf.as_completed(futs):
            src, rc, out, note = fut.result()
            done += 1
            if rc != 0:
                failed += 1
                print(f"[ERROR] {src}:\n{out[:1500]}", flush=True)
                if failed >= 5:
                    return 1
            if note and note not in ("cached", "O2(m1)"):
                print(f"[build] {os.path.basename(src)}: {note}", flush=True)
            if done % 50 == 0 or done == len(gjobs):
                print(f"[build] translated {done}/{len(gjobs)} ({time.time() - t1:.1f}s)", flush=True)
    if failed:
        return 1

    exe = os.path.join(a.out, "wzm")
    rsp = os.path.join(a.out, "objs.rsp")
    with open(rsp, "w") as f:
        for o in objs:
            f.write(f'"{o}"\n')
    link_cmd = [cxx, f"@{rsp}", "-o", exe] + pgo_ldflags + ["-lm", "-lpthread", "-lz"] + sdl_libs
    print(f"[build] Linking {exe} ({len(objs)} objects)...", flush=True)
    t2 = time.time()
    r = subprocess.run(link_cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if r.returncode != 0:
        print(f"[LINK ERROR]\n{r.stdout[:4000]}", flush=True)
        return 1
    print(f"[build] Linked {exe} in {time.time() - t2:.1f}s ({os.path.getsize(exe)/1e6:.1f} MB)", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
