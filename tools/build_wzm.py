#!/usr/bin/env python3
"""Unified cross-platform builder for Warzone Mobile static recompilation (macOS, Linux, Windows).

Takes ANY user-supplied official Warzone Mobile .apkm/.apks/.xapk/.apk (or extracted .so folder),
auto-detects the target build (e.g. 4.5.2.22729281 or 3.10.0.19854920) via tools/target_detect.py,
disassembles, translates AArch64 -> C, compiles in parallel, links a native executable, and
prepares a runnable directory with launcher scripts.
"""

import argparse
import concurrent.futures as cf
import glob
import hashlib
import io
import json
import os
import platform
import re
import shlex
import shutil
import stat
import struct
import subprocess
import sys
import threading
import time
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "tools"))
import target_detect  # noqa: E402


PROGRESS = False


def progress(step, done=0, total=0):
    """One line per change for a program that runs this script (--progress): step, done, total. Total 0 is unknown."""
    if PROGRESS:
        print(f"@progress {step} {done} {total}", flush=True)


def find_tool(name, toolchain=""):
    win = platform.system() == "Windows"
    exe = name + (".exe" if win and not name.endswith(".exe") else "")
    if toolchain:
        for sub in ("bin", ""):
            p = os.path.join(toolchain, sub, exe)
            if os.path.exists(p):
                return p
    if platform.system() == "Darwin":
        for d in ("/opt/homebrew/opt/llvm/bin", "/usr/local/opt/llvm/bin"):
            p = os.path.join(d, exe)
            if os.path.exists(p):
                return p
    p = shutil.which(exe) or shutil.which(name)
    if not p:
        raise SystemExit(
            f"Required tool not found: {name}. "
            "Install LLVM/Clang (macOS: brew install llvm sdl2 molten-vk vulkan-loader; "
            "Linux: apt/dnf/pacman install clang lld llvm libsdl2-dev; "
            "Windows: pass --toolchain <llvm-mingw-dir>)."
        )
    return p


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def extract_bundle(apk_path, apks_dir, bins_dir):
    """Extract split APKs and arm64-v8a .so libraries into apks_dir and bins_dir."""
    os.makedirs(apks_dir, exist_ok=True)
    os.makedirs(bins_dir, exist_ok=True)
    extracted_apks = []

    def extract_so_from_zip(zf):
        for n in zf.namelist():
            if n.startswith("lib/arm64-v8a/") and n.endswith(".so"):
                base = os.path.basename(n)
                dst = os.path.join(bins_dir, base)
                if not os.path.exists(dst):
                    with zf.open(n) as src, open(dst, "wb") as out:
                        shutil.copyfileobj(src, out)

    if os.path.isdir(apk_path):
        for r, _, fs in os.walk(apk_path):
            for f in sorted(fs):
                fp = os.path.join(r, f)
                if f.endswith(".so"):
                    dst = os.path.join(bins_dir, f)
                    if not os.path.exists(dst):
                        shutil.copy2(fp, dst)
                elif f.endswith(".apk"):
                    dst = os.path.join(apks_dir, f)
                    if not os.path.exists(dst):
                        shutil.copy2(fp, dst)
                    extracted_apks.append(dst)
                    if "arm64" in f:
                        with zipfile.ZipFile(fp) as z:
                            extract_so_from_zip(z)
    elif apk_path.lower().endswith(".so"):
        d = os.path.dirname(os.path.abspath(apk_path))
        for f in sorted(os.listdir(d)):
            if f.endswith(".so"):
                dst = os.path.join(bins_dir, f)
                if not os.path.exists(dst):
                    shutil.copy2(os.path.join(d, f), dst)
    else:
        with zipfile.ZipFile(apk_path) as z:
            names = z.namelist()
            if any(n.startswith("lib/arm64-v8a/") for n in names):
                dst = os.path.join(apks_dir, os.path.basename(apk_path))
                if not os.path.exists(dst):
                    shutil.copy2(apk_path, dst)
                extracted_apks.append(dst)
                extract_so_from_zip(z)
            else:
                for n in sorted(names):
                    if n.endswith(".apk"):
                        base = os.path.basename(n)
                        dst = os.path.join(apks_dir, base)
                        if not os.path.exists(dst):
                            with z.open(n) as src, open(dst, "wb") as out:
                                shutil.copyfileobj(src, out)
                        extracted_apks.append(dst)
                        if "arm64" in base:
                            with zipfile.ZipFile(dst) as z2:
                                extract_so_from_zip(z2)

    # Prefer unmodified clean binary if a modded APK ships liblab.clean.so
    clean_so = os.path.join(bins_dir, "liblab.clean.so")
    game_so = os.path.join(bins_dir, "libgame.so")
    if os.path.exists(clean_so):
        shutil.copy2(clean_so, game_so)
    return extracted_apks


def apply_code_patches(so_path, patches_path, out_so):
    if not patches_path or not os.path.exists(patches_path):
        return so_path
    lines = [l.split("#", 1)[0].split() for l in open(patches_path, encoding="utf-8")]
    lines = [l for l in lines if l]
    if not lines:
        return so_path
    d = bytearray(open(so_path, "rb").read())
    shoff = struct.unpack_from("<Q", d, 0x28)[0]
    shes, shn = struct.unpack_from("<HH", d, 0x3A)
    secs = [struct.unpack_from("<IIQQQQ", d, shoff + i * shes) for i in range(shn)]

    def va2off(va):
        for _, st, _, addr, off, size in secs:
            if st != 8 and addr and addr <= va < addr + size:
                return off + va - addr
        raise SystemExit(f"code_patches.txt: vaddr {va:#x} not in file")

    for va_s, old_s, new_s in lines:
        va, old, new = int(va_s, 16), bytes.fromhex(old_s), bytes.fromhex(new_s)
        o = va2off(va)
        cur = bytes(d[o : o + len(old)])
        if cur == new:
            continue
        if cur != old or len(old) != len(new):
            raise SystemExit(f"code_patches.txt: unexpected bytes at {va:#x}")
        d[o : o + len(new)] = new
    if not os.path.exists(out_so) or open(out_so, "rb").read() != bytes(d):
        with open(out_so, "wb") as f:
            f.write(d)
    return out_so


def disassemble_if_needed(objdump, elf_path, dis_path):
    stamp = dis_path + ".sha256"
    want = sha256_file(elf_path)
    if os.path.exists(dis_path) and os.path.getsize(dis_path) > 0 and os.path.exists(stamp):
        if open(stamp, encoding="utf-8").read().strip() == want:
            print(f"[disasm] Reusing {os.path.basename(dis_path)}", flush=True)
            return
    print(f"[disasm] Disassembling {os.path.basename(elf_path)} -> {os.path.basename(dis_path)}...", flush=True)
    tmp = dis_path + ".tmp"
    with open(tmp, "wb") as out:
        subprocess.check_call([objdump, "-d", "--no-show-raw-insn", "--section=.text", elf_path], stdout=out)
    os.replace(tmp, dis_path)
    with open(stamp, "w", encoding="utf-8") as f:
        f.write(want + "\n")


def translate_module(elf_path, dis_path, out_dir, module_id, target_dir, target_cfg, ins_per_file, jobs):
    os.makedirs(out_dir, exist_ok=True)
    cmd = [
        sys.executable,
        os.path.join(REPO, "recompiler", "arm64rec.py"),
        elf_path,
        dis_path,
        out_dir,
        "--module", str(module_id),
        "--ins-per-file", str(ins_per_file),
        "--jobs", str(jobs),
    ]
    hooks = os.path.join(target_dir, target_cfg.get("hooks", "hooks.txt"))
    if os.path.exists(hooks):
        cmd += ["--hooks", hooks]
    if module_id == 0:
        for key, flag in (
            ("insn_hooks", "--insn-hooks"),
            ("known_entries", "--known-entries"),
            ("br_targets", "--br-targets"),
            ("sl_access_sites", "--sl-sites"),
        ):
            rel = target_cfg.get(key)
            if rel:
                p = os.path.join(target_dir, rel)
                if os.path.exists(p):
                    cmd += [flag, p]
        emutls = target_cfg.get("emutls_fn", "0x0")
        if emutls and int(emutls, 0) != 0:
            cmd += ["--emutls-fn", emutls]
    inputs = [elf_path, *glob.glob(os.path.join(REPO, "recompiler", "*.py")), *glob.glob(os.path.join(target_dir, "*.txt")), os.path.join(target_dir, "target.json")]
    key = files_digest(inputs) + f" {ins_per_file} {module_id}"
    key_path = os.path.join(out_dir, "translate.key")
    if os.path.exists(key_path) and open(key_path, encoding="utf-8").read() == key:
        print(f"[translate] Reusing module {module_id}", flush=True)
        return
    print(f"[translate] Module {module_id} ({os.path.basename(elf_path)})...", flush=True)
    subprocess.check_call(cmd)
    with open(key_path, "w", encoding="utf-8") as f:
        f.write(key)


LARGE_CHUNK_BYTES = 3_500_000
HOT_OPT_FLAG = "-O3"
_OPT_FLAGS = frozenset(("-O0", "-O1", "-O2", "-O3", "-Os", "-Oz"))


def native_cpu_flags():
    """Return the CPU codegen flags for this host. x86-64-v3 (AVX2, FMA: Intel Haswell, AMD Excavator, Steam Deck) turns the
    Arm fused multiply-adds into single instructions, and the ASTC decoder needs SSE4.1."""
    if platform.system() == "Darwin" and platform.machine().lower() in ("arm64", "aarch64"):
        return ["-mcpu=native"]
    if platform.machine().lower() in ("x86_64", "amd64"):
        return ["-march=x86-64-v3"]
    return []


def translated_cpu_flags():
    """Return native_cpu_flags for translated code, without LLVM's machine scheduler there: its cost is quadratic in the
    length of a basic block, which is what makes the longest translated functions take minutes, and an out-of-order CPU
    gains next to nothing from it."""
    flags = native_cpu_flags()
    return flags + ["-mllvm", "-enable-misched=false"] if flags else flags


# Level for files that time out or need several GB at the normal one; without the scheduler -O1 is affordable.
SLOW_OPT_FLAG = "-O1" if native_cpu_flags() else "-O0"
# Level for ordinary translated files. On a warm MacBook Air, -O2 gives 7 % more frames than -O1.
BASELINE_OPT_FLAG = "-O2" if native_cpu_flags() else "-O1"


def _file_sha256_prefix(path, length=12):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()[:length]


def resolve_pgo_flags(pgo_gen=False, pgo_use=""):
    """Return (compile_flags, link_flags, variant_subdir) for optional LLVM PGO builds."""
    if pgo_gen and pgo_use:
        raise ValueError("--pgo-gen and --pgo-use are mutually exclusive")
    if pgo_gen:
        return ["-fprofile-instr-generate", "-DWZM_PGO_GEN"], ["-fprofile-instr-generate"], "pgo-gen"
    if pgo_use:
        prof = os.path.abspath(pgo_use)
        if not os.path.isfile(prof):
            raise FileNotFoundError(f"PGO profile data not found: {prof}")
        return [f"-fprofile-instr-use={prof}"], [], f"pgo-use-{_file_sha256_prefix(prof)}"
    return [], [], ""
_DEFN_ADDR_RE = re.compile(
    rb"^(?:RT_OPTNONE )?(?:static )?void (?:m\d+_)?(?:f|fb)_([0-9a-fA-F]+)\([^;{\n]*\)\s*\{",
    re.M,
)


def load_addr_set(path):
    """Load hex guest function starts from a hot_functions.txt or slow_files.txt list."""
    if not path or not os.path.isfile(path):
        return frozenset()
    addrs = set()
    with open(path, encoding="utf-8") as f:
        for raw in f:
            tok = raw.split("#", 1)[0].strip()
            if tok:
                addrs.add(int(tok, 16))
    return frozenset(addrs)


def load_target_tiers(target_dir, target_cfg=None):
    """Return (hot_addrs, slow_addrs) resolved from target_cfg or default filenames in target_dir."""
    cfg = target_cfg or {}
    hot_rel = cfg.get("hot_functions", "hot_functions.txt")
    slow_rel = cfg.get("slow_files", "slow_files.txt")
    hot_addrs = load_addr_set(os.path.join(target_dir, hot_rel)) if hot_rel else frozenset()
    slow_addrs = load_addr_set(os.path.join(target_dir, slow_rel)) if slow_rel else frozenset()
    return hot_addrs, slow_addrs


def scan_defined_addrs(src):
    """Return hex function starts defined (not merely prototyped) in a generated C chunk."""
    if not os.path.isfile(src):
        return frozenset()
    with open(src, "rb") as f:
        data = f.read()
    return frozenset(int(m, 16) for m in _DEFN_ADDR_RE.findall(data))


def replace_opt_flag(flags, opt):
    """Return a copy of compiler flags with its -O* flag replaced by opt (or appended)."""
    out = [opt if x in _OPT_FLAGS else x for x in flags]
    if opt not in out:
        out.append(opt)
    return out


def extract_opt_flag(flags, default="-O1"):
    """Return the active -O* flag from a compiler flag list."""
    for x in flags:
        if x in _OPT_FLAGS:
            return x
    return default


def resolve_chunk_opt_flags(
    src,
    base_flags,
    hot_addrs=frozenset(),
    slow_addrs=frozenset(),
    allow_o0_fallback=True,
    large_bytes=LARGE_CHUNK_BYTES,
):
    """Resolve tiered (-O3 hot / baseline / SLOW_OPT_FLAG slow or oversized) flags for a translated C file."""
    base = os.path.basename(src)
    if base.startswith("m1_rec_"):
        # Protector VM uses direct-threaded tail calls; -O2 enables sibling tail-call optimization.
        return replace_opt_flag(base_flags, "-O2"), "O2(m1)"

    is_rec = base.startswith("rec_")
    defined = None
    if allow_o0_fallback and os.path.isfile(src):
        if slow_addrs and is_rec:
            defined = scan_defined_addrs(src)
            if defined & slow_addrs:
                return replace_opt_flag(base_flags, SLOW_OPT_FLAG), SLOW_OPT_FLAG[1:] + "(slow)"
        if os.path.getsize(src) >= large_bytes:
            return replace_opt_flag(base_flags, SLOW_OPT_FLAG), SLOW_OPT_FLAG[1:] + "(large)"

    if hot_addrs and is_rec and os.path.isfile(src):
        if defined is None:
            defined = scan_defined_addrs(src)
        if defined & hot_addrs:
            return replace_opt_flag(base_flags, HOT_OPT_FLAG), "O3(hot)"

    return list(base_flags), ""


def plan_translated_jobs(
    compiler,
    base_flags,
    gen_srcs,
    obj_dir,
    hot_addrs=frozenset(),
    slow_addrs=frozenset(),
    max_workers=1,
    large_bytes=LARGE_CHUNK_BYTES,
    hot_extra_flags=(),
    hot_obj_dir="",
    dep_digest="",
):
    """Build compile jobs, object list, and tier counts for translated C sources."""
    need_scan = bool(hot_addrs or slow_addrs)
    cache_path = os.path.join(obj_dir, "tier_scan_cache.json") if (need_scan and obj_dir) else ""
    scan_cache = {}
    if cache_path and os.path.isfile(cache_path):
        try:
            with open(cache_path, encoding="utf-8") as f:
                loaded = json.load(f)
            if isinstance(loaded, dict):
                scan_cache = loaded
        except (OSError, ValueError):
            scan_cache = {}
    cache_dirty = False
    cache_lock = threading.Lock()

    def _defined_for(src):
        nonlocal cache_dirty
        if not os.path.isfile(src):
            return frozenset()
        st = os.stat(src)
        key = f"{os.path.basename(os.path.dirname(src))}/{os.path.basename(src)}"
        with cache_lock:
            entry = scan_cache.get(key)
        if isinstance(entry, list) and len(entry) == 3 and entry[0] == st.st_mtime_ns and entry[1] == st.st_size:
            return frozenset(entry[2])
        addrs = scan_defined_addrs(src)
        with cache_lock:
            scan_cache[key] = [st.st_mtime_ns, st.st_size, sorted(addrs)]
            cache_dirty = True
        return addrs

    def _resolve(src):
        base = os.path.basename(src)
        if base.startswith("m1_rec_"):
            return replace_opt_flag(base_flags, "-O2"), "O2(m1)"
        is_rec = base.startswith("rec_")
        defined = None
        if os.path.isfile(src):
            if slow_addrs and is_rec:
                defined = _defined_for(src)
                if defined & slow_addrs:
                    return replace_opt_flag(base_flags, SLOW_OPT_FLAG), SLOW_OPT_FLAG[1:] + "(slow)"
            if os.path.getsize(src) >= large_bytes:
                return replace_opt_flag(base_flags, SLOW_OPT_FLAG), SLOW_OPT_FLAG[1:] + "(large)"
            if hot_addrs and is_rec:
                if defined is None:
                    defined = _defined_for(src)
                if defined & hot_addrs:
                    flags = replace_opt_flag(base_flags, HOT_OPT_FLAG)
                    if hot_extra_flags:
                        flags = flags + list(hot_extra_flags)
                    return flags, "O3(hot)"
        return list(base_flags), ""

    if need_scan and max_workers > 1 and len(gen_srcs) > 16:
        with cf.ThreadPoolExecutor(max_workers=max_workers) as ex:
            resolved = list(ex.map(_resolve, gen_srcs))
    else:
        resolved = [_resolve(src) for src in gen_srcs]

    if cache_dirty and cache_path and os.path.isdir(obj_dir):
        tmp_cache = cache_path + ".tmp"
        try:
            with open(tmp_cache, "w", encoding="utf-8") as f:
                json.dump(scan_cache, f)
            os.replace(tmp_cache, cache_path)
        except OSError:
            pass

    jobs = []
    objs = []
    counts = {"hot": 0, "slow": 0, "large": 0, "m1": 0, "baseline": 0}
    for src, (use_flags, note) in zip(gen_srcs, resolved, strict=True):
        tag = os.path.basename(os.path.dirname(src))
        dst_dir = hot_obj_dir if (hot_obj_dir and note == "O3(hot)") else obj_dir
        dst = os.path.join(dst_dir, f"{tag}_{os.path.basename(src)}.o")
        jobs.append((compiler, use_flags, src, dst, True, dep_digest, note))
        objs.append(dst)
        if note == "O3(hot)":
            counts["hot"] += 1
        elif note.endswith("(slow)"):
            counts["slow"] += 1
        elif note.endswith("(large)"):
            counts["large"] += 1
        elif note == "O2(m1)":
            counts["m1"] += 1
        else:
            counts["baseline"] += 1
    return jobs, objs, counts


def spread_heavy_jobs(jobs):
    """Put the slow and large files evenly between the others. Each can need 4.5 GB of memory, and in the translator's order
    most of them come first, so that all workers would compile one at the same time."""
    heavy = [j for j in jobs if j[-1].endswith(("(slow)", "(large)"))]
    light = [j for j in jobs if not j[-1].endswith(("(slow)", "(large)"))]
    step = len(light) // len(heavy) if heavy else 0
    out = []
    for i, job in enumerate(heavy):
        out += [job, *light[i * step:(i + 1) * step]]
    return out + light[len(heavy) * step:]


def files_digest(paths):
    """Digest of file contents, for the headers a group of objects depends on."""
    h = hashlib.sha256()
    for p in sorted(paths):
        h.update(os.path.basename(p).encode() + b"\0" + sha256_file(p).encode())
    return h.hexdigest()


def compiler_id(compiler):
    return subprocess.check_output([compiler, "--version"], text=True).strip()


def object_key(flags, src, dep_digest):
    """What an object was built from. Contents, not times: an update replaces every source file at once, with times that
    can be older than the objects. Include paths are left out, so moving the source folder does not force a rebuild."""
    kept, skip = [], False
    for f in flags:
        if skip:
            skip = False
        elif f == "-I":
            skip = True
        else:
            kept.append(f)
    h = hashlib.sha256("\0".join([*kept, dep_digest]).encode())
    with open(src, "rb") as f:
        h.update(f.read())
    return h.hexdigest()


def is_obj_cached(dst, key):
    try:
        with open(dst + ".key", encoding="utf-8") as f:
            return f.read() == key and os.path.getsize(dst) > 0
    except OSError:
        return False


def compile_one(args):
    compiler, flags, src, dst, translated, dep_digest, *rest = args
    note = rest[0] if rest else ""
    key = object_key(flags, src, dep_digest)
    if is_obj_cached(dst, key):
        return (src, 0, "", "cached")
    want_opt = extract_opt_flag(flags)
    ladder = [want_opt]
    if translated:
        ladder += {"-O3": ["-O1", "-O0"], "-O2": ["-O1", "-O0"], "-O0": []}.get(want_opt, ["-O0"])
    for opt in ladder:
        cmd = [compiler, *(flags if opt == want_opt else replace_opt_flag(flags, opt)), "-c", src, "-o", dst]
        try:
            r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", timeout=300)
        except subprocess.TimeoutExpired:
            continue
        if r.returncode == 0:
            with open(dst + ".key", "w", encoding="utf-8") as f:
                f.write(key)
        return (src, r.returncode, r.stdout, note if opt == want_opt else f"{opt.lstrip('-')}(timeout)")
    return (src, 124, "compile timed out", "timeout")


# The runtime opens the paths in these files with fopen, which takes the ANSI code page on Windows.
PATHS_ENCODING = "mbcs" if os.name == "nt" else "utf-8"
MAX_CONTENT_PATH = 380  # the runtime adds names of up to 130 bytes and has room for 511


def setup_run_dir(run_dir, exe_path, apks, bins_dir, cdn_dir, libs_dir=""):
    os.makedirs(run_dir, exist_ok=True)
    sys_name = platform.system()
    if apks:
        with open(os.path.join(run_dir, "apk_paths.txt"), "w", encoding=PATHS_ENCODING) as f:
            for p in apks:
                f.write(os.path.abspath(p) + "\n")

    def link_or_copy(src, dst):
        if os.path.lexists(dst):
            return
        try:
            os.symlink(os.path.abspath(src), dst)
        except OSError:
            shutil.copy2(src, dst)

    for so in glob.glob(os.path.join(bins_dir, "*.so")):
        link_or_copy(so, os.path.join(run_dir, os.path.basename(so)))

    # Protector self-image check opens /data/app/.../split_config.arm64_v8a.apk via lab_original_split.apk.
    for p in apks:
        if os.path.basename(p).startswith("split_config.arm64_v8a"):
            link_or_copy(p, os.path.join(run_dir, "lab_original_split.apk"))
            break

    # runtime/content.c reads the content there.
    if cdn_dir:
        with open(os.path.join(run_dir, "content_path.txt"), "w", encoding=PATHS_ENCODING) as f:
            f.write(os.path.abspath(cdn_dir) + "\n")

    if sys_name == "Windows":
        bat = os.path.join(run_dir, "launch.bat")
        with open(bat, "w", encoding="utf-8", newline="") as f:
            f.write("@echo off\r\npushd \"%~dp0\"\r\n")
            f.write("set WZM_OFFLINE=1\r\nset WZM_NO_EXIT=1\r\nset WZM_TRUST_SHARDS=1\r\n")
            f.write("set WZM_UNKNOWN_CALL=skip\r\nset WZM_RUN_SECONDS=100000000\r\nset WZM_ZONE_SURVIVE=1\r\n")
            f.write("set WZM_APP_TASKS=0\r\nset WZM_DEFAULTS=0\r\nset WZM_JNI_QUIET=1\r\n")
            f.write(f'"{os.path.abspath(exe_path)}" libgame.so %*\r\n')
            f.write("set WZM_RC=%ERRORLEVEL%\r\npopd\r\nexit /b %WZM_RC%\r\n")
    else:
        sh = os.path.join(run_dir, "launch.sh")
        with open(sh, "w", encoding="utf-8") as f:
            f.write("#!/usr/bin/env bash\nset -euo pipefail\n")
            f.write('cd "$(dirname "$0")"\n')
            if libs_dir and sys_name == "Darwin":
                f.write(f"export WZM_VULKAN_LIB={shlex.quote(os.path.join(os.path.abspath(libs_dir), 'libMoltenVK.dylib'))}\n")
            elif sys_name == "Darwin":
                f.write('export VK_ICD_FILENAMES="${VK_ICD_FILENAMES:-/opt/homebrew/etc/vulkan/icd.d/MoltenVK_icd.json}"\n')
                f.write('export DYLD_FALLBACK_LIBRARY_PATH="${DYLD_FALLBACK_LIBRARY_PATH:-/opt/homebrew/lib}"\n')
            if sys_name == "Darwin":
                f.write('export MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS=1\n')
                f.write('export MVK_CONFIG_FULL_IMAGE_VIEW_SWIZZLE=1\n')
                f.write('export MVK_CONFIG_TEXTURE_1D_AS_2D=1\n')
            f.write("export WZM_OFFLINE=${WZM_OFFLINE:-1}\n")
            f.write("export WZM_NO_EXIT=${WZM_NO_EXIT:-1}\n")
            f.write("export WZM_TRUST_SHARDS=${WZM_TRUST_SHARDS:-1}\n")
            f.write("export WZM_UNKNOWN_CALL=${WZM_UNKNOWN_CALL:-skip}\n")
            f.write("export WZM_RUN_SECONDS=${WZM_RUN_SECONDS:-100000000}\n")
            f.write("export WZM_ZONE_SURVIVE=${WZM_ZONE_SURVIVE:-1}\n")
            f.write("export WZM_APP_TASKS=${WZM_APP_TASKS:-0}\n")
            f.write("export WZM_DEFAULTS=${WZM_DEFAULTS:-0}\n")
            f.write("export WZM_JNI_QUIET=${WZM_JNI_QUIET:-1}\n")
            f.write(f'exec {shlex.quote(os.path.abspath(exe_path))} libgame.so "$@"\n')
        os.chmod(sh, os.stat(sh).st_mode | stat.S_IEXEC)


def main():
    ap = argparse.ArgumentParser(description="Build native Warzone Mobile binary from any official APK/APKS/APKM.")
    ap.add_argument("--apk", required=True, help="Path to .apkm/.apks/.xapk/.apk, libgame.so, or extracted folder")
    ap.add_argument("--out", required=True, help="Output/work directory (placed outside the git repo; needs ~10 GB)")
    ap.add_argument("--cdn-dir", default="", help="Optional local offline CDN backup directory (cdn_cache/, shard_cache/, manifest_decoded.json)")
    ap.add_argument("--toolchain", default="", help="Optional LLVM / llvm-mingw toolchain directory")
    ap.add_argument("--jobs", type=int, default=max(1, min(os.cpu_count() or 4, 8)), help="Parallel workers")
    ap.add_argument("--opt", default=BASELINE_OPT_FLAG, choices=("O0", "O1", "O2", "O3", "-O0", "-O1", "-O2", "-O3"), help="Optimization level for translated C (default: O2 on Apple Silicon, else O1)")
    ap.add_argument("--ins-per-file", type=int, default=15000, help="Instructions per generated C chunk")
    ap.add_argument("--skip-translate", action="store_true", help="Reuse existing translated C under <out>/translated")
    ap.add_argument("--dev", action="store_true", help="development build: omit -DWZM_RELEASE and compile in diagnostic capture (wzm_shot.flag, WZM_DIAG_SHOT)")
    ap.add_argument("--pgo-gen", action="store_true", help="instrument runtime and hot chunks with -fprofile-instr-generate")
    ap.add_argument("--pgo-use", default="", help="optimize runtime and hot chunks using merged LLVM .profdata")
    ap.add_argument("--libs", default="", help="folder with the libraries to use instead of the system's. macOS: SDL2.framework and libMoltenVK.dylib. Linux x86-64: sysroot/, SDL2/ (headers) and libSDL2.so")
    ap.add_argument("--progress", action="store_true", help="print machine-readable progress lines")
    a = ap.parse_args()
    if len(os.path.abspath(a.cdn_dir or ".").encode()) > MAX_CONTENT_PATH:
        raise SystemExit(f"The path of the content folder is too long. Move it to one of at most {MAX_CONTENT_PATH} bytes.")
    global PROGRESS
    PROGRESS = a.progress

    try:
        pgo_cflags, pgo_ldflags, pgo_subdir = resolve_pgo_flags(a.pgo_gen, a.pgo_use)
    except (ValueError, FileNotFoundError) as exc:
        ap.error(str(exc))

    out_dir = os.path.abspath(a.out)
    apks_dir = os.path.join(out_dir, "apks")
    bins_dir = os.path.join(out_dir, "bins")
    tr_dir = os.path.join(out_dir, "translated")
    build_dir = os.path.join(out_dir, "build")
    obj_dir = os.path.join(build_dir, "obj")
    run_dir = os.path.join(out_dir, "run")
    # runtime/target objects depend on WZM_RELEASE and PGO mode and must not share a path
    rt_obj_dir = os.path.join(obj_dir, "dev") if a.dev else obj_dir
    hot_obj_dir = os.path.join(obj_dir, pgo_subdir) if pgo_subdir else ""
    if pgo_subdir:
        rt_obj_dir = os.path.join(rt_obj_dir, pgo_subdir)
    for d in (out_dir, tr_dir, obj_dir, rt_obj_dir, *( [hot_obj_dir] if hot_obj_dir else [] )):
        os.makedirs(d, exist_ok=True)

    progress("extract")
    meta = target_detect.inspect_input(a.apk)
    tid = meta["matched_target"]
    if not tid:
        raise SystemExit(
            f"Unsupported Warzone Mobile build (sha256={meta['libgame_sha256']}, buildid={meta['libgame_buildid']})."
        )
    target_dir = os.path.join(REPO, "targets", tid)
    with open(os.path.join(target_dir, "target.json"), encoding="utf-8") as f:
        target_cfg = json.load(f)
    print(f"[target] Detected Warzone Mobile {target_cfg['version_name']} (target={tid})", flush=True)

    apks = extract_bundle(a.apk, apks_dir, bins_dir)
    if not apks and os.path.isdir(apks_dir):
        apks = sorted(glob.glob(os.path.join(apks_dir, "*.apk")))

    sys_name = platform.system()
    arch = platform.machine().lower()
    win = sys_name == "Windows"
    mac = sys_name == "Darwin"
    cc = find_tool("x86_64-w64-mingw32-clang" if win else "clang", a.toolchain)
    cxx = find_tool("x86_64-w64-mingw32-clang++" if win else "clang++", a.toolchain)
    objdump = find_tool("llvm-objdump", a.toolchain)

    game_so = os.path.join(bins_dir, "libgame.so")
    patched_so = apply_code_patches(
        game_so,
        os.path.join(target_dir, target_cfg.get("code_patches", "code_patches.txt")),
        os.path.join(tr_dir, "libgame.patched.so"),
    )

    gen0 = os.path.join(tr_dir, "gen")
    if not a.skip_translate:
        progress("translate")
        dis0 = os.path.join(tr_dir, "libgame.dis")
        disassemble_if_needed(objdump, patched_so, dis0)
        translate_module(patched_so, dis0, gen0, 0, target_dir, target_cfg, a.ins_per_file, a.jobs)
        for ex in target_cfg.get("extra_libs", []):
            ex_so = os.path.join(bins_dir, ex["name"])
            if not os.path.exists(ex_so):
                raise SystemExit(f"Missing required library {ex['name']} in {bins_dir}")
            m = int(ex["module"])
            ex_dis = os.path.join(tr_dir, f"m{m}.dis")
            disassemble_if_needed(objdump, ex_so, ex_dis)
            translate_module(ex_so, ex_dis, os.path.join(tr_dir, f"gen_m{m}"), m, target_dir, target_cfg, a.ins_per_file, a.jobs)

    # Platform compiler & linker flags
    sdl_cflags, sdl_libs, target_flags = [], [], []
    if a.libs and sys_name == "Linux":
        libs = os.path.abspath(a.libs)
        target_flags = ["--target=x86_64-linux-gnu", f"--sysroot={os.path.join(libs, 'sysroot')}"]
        sdl_cflags = ["-I", os.path.join(libs, "SDL2")]
        # The system's SDL2 can need a newer libc than the sysroot has. It runs with the system's.
        sdl_libs = ["-fuse-ld=lld", "-Wl,--allow-shlib-undefined", os.path.join(libs, "libSDL2.so")]
    elif a.libs:
        libs = os.path.abspath(a.libs)
        sdl_cflags = ["-F", libs, "-I", os.path.join(libs, "SDL2.framework", "Headers")]
        sdl_libs = ["-F", libs, "-framework", "SDL2", f"-Wl,-rpath,{libs}"]
    elif not win:
        sdl_cflags = subprocess.check_output(["pkg-config", "--cflags", "sdl2"], text=True).split()
        sdl_libs = subprocess.check_output(["pkg-config", "--libs", "sdl2"], text=True).split()

    lua_inc_flags = []
    lua_hdrs = []
    lua_rel = target_cfg.get("lua_dir")
    if lua_rel:
        lua_src_dir = os.path.join(target_dir, lua_rel)
        lua_out_dir = os.path.join(build_dir, "lua_gen")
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
        "-w", "-fno-crash-diagnostics", "-ffp-contract=off",
        "-fno-strict-aliasing", "-fwrapv",
        *target_flags,
        *cpu_flags,
        *([] if a.dev else ["-DWZM_RELEASE"]),
        "-I", os.path.join(REPO, "runtime"),
        "-I", os.path.join(REPO, "runtime", "fsr"),
        *lua_inc_flags,
        "-I", gen0,
    ]
    if tid == "4.5.2":
        common_cflags.append("-DWZM_TARGET_452")
    opt_flag = a.opt if a.opt.startswith("-") else "-" + a.opt
    rt_cflags = common_cflags + ["-O2"] + pgo_cflags + sdl_cflags
    gen_cflags = common_cflags + translated_cpu_flags() + [opt_flag]

    is_arm64 = arch in ("arm64", "aarch64")
    cxxflags = [
        "-w", "-O2", "-std=c++20", *target_flags, *cpu_flags, "-DASTCENC_DECOMPRESS_ONLY",
        f"-DASTCENC_NEON={1 if is_arm64 else 0}",
        f"-DASTCENC_SSE={0 if is_arm64 else 41}",
        "-DASTCENC_AVX=0", "-DASTCENC_POPCNT=0", "-DASTCENC_F16C=0",
        "-I", os.path.join(REPO, "runtime"),
    ]

    rt_c_files = [
        "rt.c", "main.c", "shims_libc.c", "shims_core.c", "shims_pthread.c",
        "shims_libm_str.c", "shims_sys.c", "shims_proc.c", "shims_io.c",
        "shims_android.c", "shims_audio.c", "shims_misc.c", "shims_vulkan.c",
        "shims_window.c", "content.c", "inflate.c", "jni.c", "jni_table.c", "wzmnet.c",
        "settings.c", "console.c", "gfx_settings.c", "overlay_vk.c", "sl_pool.c", "bc7_encode.c", "fsr4.c",
        os.path.join("fsr", "fsr_cpu.c"),
    ]
    if tid != "4.5.2":
        rt_c_files += ["lab_offline.c"]
    if sys_name == "Darwin":
        rt_c_files += ["pso_async.c"]

    rt_headers = (
        glob.glob(os.path.join(REPO, "runtime", "**", "*.h"), recursive=True)
        + glob.glob(os.path.join(REPO, "runtime", "**", "*.inc"), recursive=True)
        + glob.glob(os.path.join(target_dir, "*.h"))
        + lua_hdrs
    )
    cc_id = compiler_id(cc)
    rt_deps = cc_id + files_digest(rt_headers)

    jobs, objs = [], []
    for rel in rt_c_files:
        src = os.path.join(REPO, "runtime", rel)
        dst = os.path.join(rt_obj_dir, "rt_" + rel.replace(os.sep, "_") + ".o")
        jobs.append((cc, rt_cflags, src, dst, False, rt_deps))
        objs.append(dst)

    if tid == "4.5.2":
        for rel in ("hooks_452.c", "match_452.c", "bots_452.c", "stubs_452.c"):
            src = os.path.join(target_dir, rel)
            dst = os.path.join(rt_obj_dir, "t452_" + rel + ".o")
            jobs.append((cc, rt_cflags, src, dst, False, rt_deps))
            objs.append(dst)

        bridge_c = os.path.join(build_dir, "mod_bridge.c")
        bridge_cmd = [
            sys.executable, os.path.join(REPO, "tools", "gen_mod_bridge.py"),
            "--imports-table", os.path.join(gen0, "imports_table.c"),
            "--mod", f"{game_so}:0",
        ]
        for ex in target_cfg.get("extra_libs", []):
            m = int(ex["module"])
            bridge_cmd += [
                "--imports-table", os.path.join(tr_dir, f"gen_m{m}", f"m{m}_imports_table.c"),
                "--mod", f"{os.path.join(bins_dir, ex['name'])}:{m}",
            ]
        bridge_cmd += ["--out", bridge_c]
        subprocess.check_call(bridge_cmd)
        bridge_o = os.path.join(rt_obj_dir, "mod_bridge.c.o")
        jobs.append((cc, rt_cflags, bridge_c, bridge_o, False, rt_deps))
        objs.append(bridge_o)

    rt_cpp_files = [os.path.join(REPO, "runtime", "astc_decode.cpp")] + sorted(
        glob.glob(os.path.join(REPO, "runtime", "astc", "astcenc_*.cpp"))
    )
    cpp_deps = cc_id + files_digest(glob.glob(os.path.join(REPO, "runtime", "astc", "*.h")))
    for src in rt_cpp_files:
        dst = os.path.join(obj_dir, "cpp_" + os.path.basename(src) + ".o")
        jobs.append((cxx, cxxflags, src, dst, False, cpp_deps))
        objs.append(dst)

    t0 = time.time()
    print(f"[build] Compiling {len(jobs)} runtime/target files...", flush=True)
    with cf.ThreadPoolExecutor(max_workers=a.jobs) as ex:
        for src, rc, out, _ in ex.map(compile_one, jobs):
            if rc != 0:
                print(f"[ERROR] {src}:\n{out[:2000]}", flush=True)
                return 1
    print(f"[build] Runtime compiled OK in {time.time() - t0:.1f}s", flush=True)

    gen_srcs = sorted(glob.glob(os.path.join(gen0, "rec_*.c"))) + [
        os.path.join(gen0, "functable.c"),
        os.path.join(gen0, "imports_table.c"),
    ]
    for ex in target_cfg.get("extra_libs", []):
        m = int(ex["module"])
        mdir = os.path.join(tr_dir, f"gen_m{m}")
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
        dep_digest=cc_id + files_digest([os.path.join(REPO, "runtime", "rt.h"), *glob.glob(os.path.join(tr_dir, "gen*", "*imports.h"))]),
    )
    objs.extend(gen_objs)

    t1 = time.time()
    done, failed = 0, 0
    print(
        f"[build] Compiling {len(gjobs)} translated C files "
        f"(baseline {opt_flag}: {tier_counts['baseline']}, hot {HOT_OPT_FLAG}: {tier_counts['hot']}, "
        f"slow {SLOW_OPT_FLAG}: {tier_counts['slow']}, large {SLOW_OPT_FLAG}: {tier_counts['large']}, "
        f"m1 -O2: {tier_counts['m1']}; {a.jobs} workers)...",
        flush=True,
    )
    with cf.ThreadPoolExecutor(max_workers=a.jobs) as ex:
        futs = [ex.submit(compile_one, j) for j in spread_heavy_jobs(gjobs)]
        for fut in cf.as_completed(futs):
            src, rc, out, note = fut.result()
            done += 1
            progress("compile", done, len(gjobs))
            if rc != 0:
                failed += 1
                print(f"[ERROR] {src}:\n{out[:1500]}", flush=True)
                if failed >= 5:
                    return 1
            if note and note not in ("cached", "O2(m1)"):
                print(f"[build] {os.path.basename(src)}: {note}", flush=True)
            if done % 100 == 0 or done == len(gjobs):
                print(f"[build] translated {done}/{len(gjobs)} ({time.time() - t1:.1f}s)", flush=True)
    if failed:
        return 1

    exe = os.path.join(build_dir, "wzm.exe" if win else "wzm")
    rsp = os.path.join(build_dir, "objs.rsp")
    with open(rsp, "w", encoding="utf-8") as f:
        for o in objs:
            f.write(f'"{o}"\n')

    if win:
        link_libs = ["-luser32", "-lgdi32", "-lole32", "-lws2_32", "-lwinmm", "-lbcrypt", "-liphlpapi", "-lshlwapi", "-lxinput"]
    elif mac:
        link_libs = ["-lm", "-lpthread", "-lz"] + sdl_libs
    else:
        link_libs = ["-lm", "-lpthread", "-lz", "-ldl", "-lX11"] + sdl_libs

    progress("link")
    print(f"[build] Linking {exe} ({len(objs)} objects)...", flush=True)
    t2 = time.time()
    r = subprocess.run([cxx, *target_flags, f"@{rsp}", "-o", exe] + pgo_ldflags + link_libs, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if r.returncode != 0:
        print(f"[LINK ERROR]\n{r.stdout[:4000]}", flush=True)
        return 1
    print(f"[build] Linked {exe} in {time.time() - t2:.1f}s ({os.path.getsize(exe) / 1e6:.1f} MB)", flush=True)

    setup_run_dir(run_dir, exe, apks, bins_dir, a.cdn_dir, a.libs)
    print(f"[done] Ready to run: {os.path.join(run_dir, 'launch.bat' if win else 'launch.sh')}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
