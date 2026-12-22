#!/usr/bin/env python3
"""build.py - build the recompiled game from YOUR OWN copy of libgame.so.

Windows: install Python 3.10+ and llvm-mingw (https://github.com/mstorsjo/llvm-mingw,
         the "ucrt-x86_64" zip), then e.g.
    py build.py --game E:\\WZM\\lib\\libgame.so --toolchain C:\\llvm-mingw --out E:\\wzm-build
Linux:   install clang, lld, llvm (llvm-objdump), python3 and the SDL2 development files, then
    python3 build.py --game libgame.so --out build-linux   (uses clang from PATH; or ./wzm-build.sh)

Steps: disassemble -> translate to C (tools/arm64rec.py) -> compile in parallel -> link.
Nothing from the game is included in this project; everything is generated locally.
"""
import argparse, os, re, subprocess, sys, shutil, time, concurrent.futures, glob, platform

HERE = os.path.dirname(os.path.abspath(__file__))

def run(cmd, **kw):
    print('>', ' '.join(cmd) if isinstance(cmd, list) else cmd, flush=True)
    subprocess.check_call(cmd, **kw)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--game', required=True, help='path to libgame.so (or a patched copy from tools/patch_image.py)')
    ap.add_argument('--out', required=True, help='build directory (needs ~6 GB free)')
    ap.add_argument('--toolchain', help='llvm-mingw directory (Windows)')
    ap.add_argument('--jobs', type=int, default=os.cpu_count() or 4)
    ap.add_argument('--opt', default=os.environ.get('WZM_OPT', '-O2'), help='optimisation level for generated code (default -O2; WZM_OPT overrides)')
    ap.add_argument('--skip-translate', action='store_true')
    ap.add_argument('--pgo', default=None, help='profile-guided build of the generated code: gen (instrumented build that writes '
                    'wzm-pgo-*.profraw), use (tools/wzm.profdata, the default when it exists), off. Default: WZM_PGO, else pgo.txt next to build.py, else use')
    ap.add_argument('--release', action='store_true', default=os.environ.get('WZM_RELEASE') == '1',
                    help='release build: the runtime is compiled with WZM_RELEASE (no development tools; runtime/rt_dev.h)')
    ap.add_argument('--extra', action='append', default=[], metavar='LIB.so:N',
                    help='another AArch64 library of the game, translated as module N (libzgslppm.so:1, libvmpc.so:2)')
    a = ap.parse_args()
    rel_flags = ['-DWZM_RELEASE'] if a.release else []
    # profile-guided optimisation (PGO). The profile (tools/wzm.profdata) comes from instrumented runs ('gen'); profraw
    # files those runs left in <out>/WZM are merged into it by the next build that is not 'gen'.
    pgo = a.pgo or os.environ.get('WZM_PGO') or ''
    if not pgo:
        pf = os.path.join(HERE, 'pgo.txt')
        pgo = open(pf).read().strip() if os.path.exists(pf) else 'use'
    pgo = pgo.lower()
    if pgo not in ('gen', 'use', 'off'): sys.exit('--pgo must be gen, use or off (got %r)' % pgo)
    profdata = os.path.join(HERE, 'tools', 'wzm.profdata')
    if pgo == 'gen': rel_flags = rel_flags + ['-DWZM_PGO_GEN']
    print('build mode: %s' % ('release' if a.release else 'development'), flush=True)

    win = platform.system() == 'Windows'
    tc = a.toolchain
    def tool(name):
        if tc:
            p = os.path.join(tc, 'bin', name + ('.exe' if win else ''))
            if os.path.exists(p): return p
        p = shutil.which(name)
        if not p: sys.exit('cannot find %s (%s)' % (name, 'install llvm-mingw and pass --toolchain' if win else
                           'install clang, lld and llvm, e.g. sudo apt install clang lld llvm / sudo dnf install clang lld llvm / sudo pacman -S clang lld llvm'))
        return p
    cc = tool('x86_64-w64-mingw32-clang') if win else tool('clang')
    cxx = tool('x86_64-w64-mingw32-clang++') if win else tool('clang++')   # ASTC decoder (C++)
    objdump = tool('llvm-objdump')

    os.makedirs(a.out, exist_ok=True)
    dis = os.path.join(a.out, 'libgame.dis')
    gen = os.path.join(a.out, 'gen')
    objdir = os.path.join(a.out, 'obj')
    os.makedirs(objdir, exist_ok=True)

    # Code patches (tools/code_patches.txt): instruction-level changes ported from the Lab mod, applied to a
    # copy of libgame.so that only the translator reads (the runtime still maps the original image).
    # Line format: <vaddr hex> <expected bytes hex> <new bytes hex>   # comment
    cp_file = os.path.join(HERE, 'tools', 'code_patches.txt')
    cp_lines = [l.split('#', 1)[0].split() for l in open(cp_file)] if os.path.exists(cp_file) else []
    cp_lines = [l for l in cp_lines if l]
    if cp_lines:
        import struct as _st
        d = bytearray(open(a.game, 'rb').read())
        shoff = _st.unpack_from('<Q', d, 0x28)[0]; shes, shn = _st.unpack_from('<HH', d, 0x3a)
        secs = [_st.unpack_from('<IIQQQQ', d, shoff + i * shes) for i in range(shn)]
        def va2off(va):
            for _n, st, _f, addr, off, size in secs:
                if st != 8 and addr and addr <= va < addr + size: return off + va - addr
            sys.exit('code_patches.txt: address %#x is not in the file' % va)
        for va_s, old_s, new_s in cp_lines:
            va, old, new = int(va_s, 16), bytes.fromhex(old_s), bytes.fromhex(new_s)
            o = va2off(va)
            if bytes(d[o:o + len(old)]) == new: continue
            if bytes(d[o:o + len(old)]) != old or len(old) != len(new):
                sys.exit('code_patches.txt: unexpected bytes at %#x (game build differs)' % va)
            d[o:o + len(new)] = new
        patched = os.path.join(a.out, 'libgame.patched.so')
        if not os.path.exists(patched) or open(patched, 'rb').read() != bytes(d):
            with open(patched, 'wb') as f: f.write(d)
        print('%d code patch(es) applied for translation' % len(cp_lines))
        a.game = patched
    ft = os.path.join(gen, 'functable.c')
    import hashlib
    stamp_file = os.path.join(a.out, 'translator.stamp')
    h = hashlib.sha256()
    for f in ('arm64rec.py', 'elfmodel.py'): h.update(open(os.path.join(HERE, 'tools', f), 'rb').read())
    known = os.path.join(HERE, 'known_entries.txt')            # entry points the game reached at run time (see builder.py)
    if os.path.exists(known): h.update(open(known, 'rb').read())
    hooks = os.path.join(HERE, 'tools', 'hooks.txt')           # diagnostic entry hooks (rt_fn_hook)
    if os.path.exists(hooks): h.update(open(hooks, 'rb').read())
    slsites = os.path.join(HERE, 'tools', 'sl_access_sites.txt')    # script-string text accesses (runtime/sl_pool.c)
    if os.path.exists(slsites): h.update(open(slsites, 'rb').read())
    if os.path.exists(cp_file): h.update(open(cp_file, 'rb').read())
    h.update(('callsets=%s verify=%s' % (os.environ.get('WZM_CALLSETS', '1'), os.environ.get('WZM_VERIFY_CALLSETS', ''))).encode())   # translator modes
    h.update(('inline=%s' % os.environ.get('WZM_INLINE_MAX', '12')).encode())
    h.update(open(a.game, 'rb').read(1 << 20)); stamp = h.hexdigest()
    old_stamp = open(stamp_file).read().strip() if os.path.exists(stamp_file) else None
    if old_stamp == stamp and os.path.exists(ft) and os.path.getsize(ft) > 0:
        print('reusing the existing translation in', gen)
        a.skip_translate = True
    elif os.path.exists(ft):
        print('the translator or the game file changed: translating again (only changed files are rewritten and recompiled)')
    if not a.skip_translate:
        t0 = time.time()
        # keep the existing files: the translator only rewrites files whose content changed
        # an interrupted run (PC off, disk full, window closed) used to leave a cut-off libgame.dis that every later run
        # reused: the translator then found 0 functions and stopped with "script-string text accesses not translated"
        # (player log 2026-12-02). Now it is written under a temporary name and renamed when objdump has finished, and
        # one far smaller than the game's code (a full one is ~700 MB) is made again.
        if not os.path.exists(dis) or os.path.getmtime(dis) < os.path.getmtime(a.game) or os.path.getsize(dis) < 4 * os.path.getsize(a.game):
            if os.path.exists(dis): print('disassembling libgame.so again (the earlier libgame.dis was incomplete)', flush=True)
            with open(dis + '.tmp', 'w') as f:
                run([objdump, '-d', '--no-show-raw-insn', '--section=.text', a.game], stdout=f)
            os.replace(dis + '.tmp', dis)
        run([sys.executable, os.path.join(HERE, 'tools', 'arm64rec.py'), a.game, dis, gen, '--per-file', '400', '--ins-per-file', '25000']   # small files: a change recompiles little, and each compile needs little RAM
            + (['--known-entries', known] if os.path.exists(known) else [])
            + (['--hooks', hooks] if os.path.exists(hooks) else [])
            + (['--sl-sites', slsites] if os.path.exists(slsites) else []))
        print('translation took %.0f s' % (time.time() - t0))
    with open(stamp_file, 'w') as f: f.write(stamp)
    if os.path.exists(os.path.join(a.out, 'STOP_AFTER_TRANSLATE')):
        sys.exit('translation done; stopping as output/work/build/STOP_AFTER_TRANSLATE asks')

    srcs = sorted(glob.glob(os.path.join(gen, 'rec_*.c'))) + [os.path.join(gen, 'functable.c'), os.path.join(gen, 'imports_table.c')]
    # extra modules: the game's other libraries (protected functions live in libzgslppm.so, which needs libvmpc.so)
    for spec in a.extra:
        lib, n = spec.rsplit(':', 1); n = int(n)
        mgen = os.path.join(a.out, 'gen_m%d' % n); mdis = os.path.join(a.out, 'm%d.dis' % n)
        mstamp_file = os.path.join(a.out, 'translator_m%d.stamp' % n)
        hm = hashlib.sha256()
        for f in ('arm64rec.py', 'elfmodel.py'): hm.update(open(os.path.join(HERE, 'tools', f), 'rb').read())
        hm.update(open(lib, 'rb').read()); hm.update(str(n).encode())
        if os.path.exists(known): hm.update(open(known, 'rb').read())
        mstamp = hm.hexdigest()
        mft = os.path.join(mgen, 'm%d_functable.c' % n)
        if (open(mstamp_file).read().strip() if os.path.exists(mstamp_file) else None) == mstamp and os.path.exists(mft):
            print('reusing the existing translation of', os.path.basename(lib))
        else:
            t0 = time.time()
            with open(mdis + '.tmp', 'w') as f:
                run([objdump, '-d', '--no-show-raw-insn', '--section=.text', lib], stdout=f)
            os.replace(mdis + '.tmp', mdis)
            run([sys.executable, os.path.join(HERE, 'tools', 'arm64rec.py'), lib, mdis, mgen, '--per-file', '1500', '--module', str(n)]
                + (['--known-entries', known] if os.path.exists(known) else []))
            print('translation of %s took %.0f s' % (os.path.basename(lib), time.time() - t0))
            with open(mstamp_file, 'w') as f: f.write(mstamp)
        srcs += sorted(glob.glob(os.path.join(mgen, 'm%d_rec_*.c' % n))) + [mft, os.path.join(mgen, 'm%d_imports_table.c' % n)]
    run([sys.executable, os.path.join(HERE, 'tools', 'gen_lab_lua.py')])   # embedded Lua (recomp_lab/*.lua -> runtime/*_lua.h)
    rt = [os.path.join(HERE, 'runtime', f) for f in ('rt.c', 'shims_libc.c', 'shims_core.c', 'shims_pthread.c', 'shims_libm_str.c', 'shims_sys.c', 'shims_proc.c', 'shims_io.c', 'shims_android.c', 'shims_audio.c', 'shims_misc.c', 'shims_vulkan.c', 'shims_window.c', 'inflate.c', 'jni.c', 'jni_table.c', 'lab_offline.c', 'wzmnet.c', 'sl_pool.c', 'console.c', 'settings.c', 'gfx_settings.c', 'astc_decode.cpp', 'bc7_encode.c', 'oldmap_tool.c', 'fsr4.c', os.path.join('fsr', 'fsr_cpu.c'))]
    # switching between development and release builds: the runtime objects are compiled again (generated code is not affected)
    mode_file = os.path.join(a.out, 'build_mode.txt'); mode = ('release' if a.release else 'dev') + ('+pgogen' if pgo == 'gen' else '') + '+v3rt'
    if (open(mode_file).read().strip() if os.path.exists(mode_file) else 'dev') != mode:
        for f in rt:
            o = os.path.join(objdir, os.path.basename(f) + '.o')
            if os.path.exists(o): os.remove(o)
        print('build mode changed to %s: runtime objects are rebuilt' % mode, flush=True)
    rt += sorted(glob.glob(os.path.join(HERE, 'runtime', 'astc', 'astcenc_*.cpp')))   # Arm ASTC codec, decompress-only
    # the game build already requires AVX2/FMA/BMI2 (main() checks), so the ASTC decoder uses the AVX2 paths too
    cxxflags = ['-w', '-O2', '-std=c++20', '-mavx2', '-mfma', '-mbmi', '-mbmi2', '-mpopcnt', '-mf16c', '-DASTCENC_DECOMPRESS_ONLY', '-DASTCENC_SSE=41', '-DASTCENC_AVX=2',
                '-DASTCENC_POPCNT=1', '-DASTCENC_F16C=1', '-DASTCENC_NEON=0', '-I', os.path.join(HERE, 'runtime')]
    cflags = ['-w', '-fno-crash-diagnostics', '-ffp-contract=off', '-fno-strict-aliasing', '-fwrapv', '-I', os.path.join(HERE, 'runtime'), '-I', os.path.join(HERE, 'runtime', 'fsr'), '-I', gen]
    if win: cflags += ['-D_WIN32_WINNT=0x0A00']
    sdl_libs = []
    if not win:   # Linux: window, input, controllers and sound come from SDL2 (runtime/shims_window_sdl.inc, shims_audio.c)
        def sdl_cfg(arg):
            for cmd in (['sdl2-config', arg], ['pkg-config', arg, 'sdl2']):
                try: return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, check=True).stdout.split()
                except (OSError, subprocess.CalledProcessError): pass
            return None
        sdl_c, sdl_libs = sdl_cfg('--cflags'), sdl_cfg('--libs')
        if sdl_c is None or sdl_libs is None:
            sys.exit('cannot find SDL2 (install its development files, e.g. sudo apt install libsdl2-dev / sudo dnf install SDL2-devel / sudo pacman -S sdl2)')
        cflags += sdl_c

    def oom_victim():
        # Linux: when memory runs out, the kernel should kill this compiler and not the terminal, the desktop or the
        # build script (a compiler that is killed is retried below; raising our own score needs no rights)
        try:
            with open('/proc/self/oom_score_adj', 'w') as fh: fh.write('1000')
        except OSError: pass
    def is_oom(r):
        # out of memory: the compiler says so, or the kernel killed it (SIGKILL: -9 / 137 / clang's 'Killed' message)
        if r.returncode == 0: return False
        if r.returncode in (-9, 137): return True
        return bool(re.search(r'out of memory|bad_alloc|cannot allocate memory|unable to execute command: Killed|'
                              r'signal 9|SIGKILL|LLVM ERROR: out of', r.stdout or '', re.I))
    proc_of = {}                               # running compiler per build thread (Linux: its memory use is read live)
    def run_limited(cmd, timeout):
        # like subprocess.run, but on timeout kills the whole process tree (clang may run its compiler as a child process)
        p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace',
                             preexec_fn=None if win else oom_victim)
        proc_of[threading.get_ident()] = p.pid
        try:
            out, _ = p.communicate(timeout=timeout)
        except subprocess.TimeoutExpired:
            if win: subprocess.run(['taskkill', '/F', '/T', '/PID', str(p.pid)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            else: p.kill()
            p.communicate()
            raise
        finally: proc_of.pop(threading.get_ident(), None)
        return subprocess.CompletedProcess(cmd, p.returncode, out, None)
    if win:
        import ctypes, ctypes.wintypes as wt
        class PE32(ctypes.Structure):
            _fields_ = [('dwSize', wt.DWORD), ('cntUsage', wt.DWORD), ('th32ProcessID', wt.DWORD), ('th32DefaultHeapID', ctypes.c_size_t),
                        ('th32ModuleID', wt.DWORD), ('cntThreads', wt.DWORD), ('th32ParentProcessID', wt.DWORD), ('pcPriClassBase', ctypes.c_long),
                        ('dwFlags', wt.DWORD), ('szExeFile', ctypes.c_wchar * 260)]
        class PMC(ctypes.Structure):
            _fields_ = [('cb', wt.DWORD), ('PageFaultCount', wt.DWORD), ('PeakWorkingSetSize', ctypes.c_size_t), ('WorkingSetSize', ctypes.c_size_t),
                        ('QuotaPeakPagedPoolUsage', ctypes.c_size_t), ('QuotaPagedPoolUsage', ctypes.c_size_t),
                        ('QuotaPeakNonPagedPoolUsage', ctypes.c_size_t), ('QuotaNonPagedPoolUsage', ctypes.c_size_t),
                        ('PagefileUsage', ctypes.c_size_t), ('PeakPagefileUsage', ctypes.c_size_t)]
        _k32 = ctypes.WinDLL('kernel32', use_last_error=True)
        _k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
        _k32.OpenProcess.restype = wt.HANDLE
        _k32.K32GetProcessMemoryInfo.argtypes = [wt.HANDLE, ctypes.POINTER(PMC), wt.DWORD]
        _k32.CreateToolhelp32Snapshot.argtypes = [wt.DWORD, wt.DWORD]
        _k32.Process32FirstW.argtypes = [wt.HANDLE, ctypes.POINTER(PE32)]
        _k32.Process32NextW.argtypes = [wt.HANDLE, ctypes.POINTER(PE32)]
        _k32.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
        _k32.CloseHandle.argtypes = [wt.HANDLE]
        _tree = {'t': 0.0, 'kids': {}}
        def _children():
            # parent pid -> child pids, from one process snapshot (refreshed at most every 0.5 s)
            now = time.time()
            if now - _tree['t'] < 0.5: return _tree['kids']
            kids = {}
            h = _k32.CreateToolhelp32Snapshot(0x2, 0)              # TH32CS_SNAPPROCESS
            if h and h != ctypes.c_void_p(-1).value:
                try:
                    e = PE32(); e.dwSize = ctypes.sizeof(PE32)
                    ok = _k32.Process32FirstW(h, ctypes.byref(e))
                    while ok:
                        kids.setdefault(e.th32ParentProcessID, []).append(e.th32ProcessID)
                        ok = _k32.Process32NextW(h, ctypes.byref(e))
                finally: _k32.CloseHandle(h)
            _tree['t'] = now; _tree['kids'] = kids
            return kids
        def _ws_gb(pid):
            h = _k32.OpenProcess(0x1000 | 0x0010, False, pid)       # PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ
            if not h: return None
            try:
                m = PMC(); m.cb = ctypes.sizeof(PMC)
                return m.WorkingSetSize / 2**30 if _k32.K32GetProcessMemoryInfo(h, ctypes.byref(m), m.cb) else None
            finally: _k32.CloseHandle(h)
    def rss_gb(tid):
        # memory the compiler of build thread tid uses now; None when unknown. Linux: the clang process (it runs its
        # compiler in-process). Windows: the whole process tree (the llvm-mingw wrapper starts clang-23, which compiles).
        pid = proc_of.get(tid)
        if not pid: return None
        if win:
            try:
                kids = _children(); seen = set(); todo = [pid]; tot = 0.0; got = False
                while todo:
                    q = todo.pop()
                    if q in seen: continue
                    seen.add(q); todo += kids.get(q, [])
                    g = _ws_gb(q)
                    if g is not None: tot += g; got = True
                return tot if got else None
            except Exception: return None
        try:
            with open('/proc/%d/statm' % pid) as fh: return int(fh.read().split()[1]) * os.sysconf('SC_PAGE_SIZE') / 2**30
        except (OSError, ValueError, IndexError): return None

    def obj_complete(obj):
        """True if the object file is whole (a build cut short by a crash or power loss can leave a truncated
        object with a new timestamp, which then links with missing functions)."""
        import struct
        try:
            size = os.path.getsize(obj)
            with open(obj, 'rb') as fh: head = fh.read(64)
            if head[:4] in (b'BC\xc0\xde', b'\xde\xc0\x17\x0b'):       # LLVM bitcode (ThinLTO object)
                return size > 64
            if head[:4] == b'\x7fELF':                                   # ELF64: section headers end the file
                shoff, = struct.unpack_from('<Q', head, 0x28); shentsize, shnum = struct.unpack_from('<HH', head, 0x3a)
                return shoff + shentsize * shnum <= size and shoff > 0
            if head[:4] == b'\x00\x00\xff\xff':                             # COFF big-object header
                symptr, nsym = struct.unpack_from('<II', head, 48); ssz = 20
            else:                                                           # plain COFF
                symptr, nsym = struct.unpack_from('<II', head, 8); ssz = 18
            if symptr == 0 or symptr + nsym * ssz + 4 > size: return False
            with open(obj, 'rb') as fh:
                fh.seek(symptr + nsym * ssz); strsz, = struct.unpack('<I', fh.read(4))
            return symptr + nsym * ssz + strsz == size
        except (OSError, struct.error):
            return False

    # objects of generated code built with another optimisation level are rebuilt (the level is recorded per build)
    opt_file = os.path.join(objdir, 'generated_opt_level.txt')
    os.makedirs(objdir, exist_ok=True)
    prev_opt = open(opt_file).read().strip() if os.path.exists(opt_file) else '-O1'
    opt_changed = prev_opt != a.opt
    if opt_changed: print('generated code: optimisation level %s -> %s, recompiling it (this takes a while once)' % (prev_opt, a.opt), flush=True)
    # Hot code (tools/hot_functions.txt: function starts the sampling profiler found busy) is compiled with -O2, the
    # rest of the generated code with --opt (WZM_OPT, default -O1 in WZM-Test.bat). Each object of generated code
    # records the SHA-1 of the source it was built from and the level it was built for (<obj>.src), so a file the
    # translator rewrote with the same content is not compiled again.
    import hashlib, json, threading
    hot_file = os.path.join(HERE, 'tools', 'hot_functions.txt')
    hot = set()
    if os.path.exists(hot_file):
        for line in open(hot_file):
            line = line.split('#')[0].strip()
            if line: hot.add(int(line, 16))
    info_path = os.path.join(objdir, 'source_info.json')
    try: src_info = json.load(open(info_path))
    except (OSError, ValueError): src_info = {}
    info_lock = threading.Lock()
    fn_re = re.compile(rb'^(?:RT_OPTNONE )?(?:static )?void (?:m\d+_)?fb?_([0-9a-f]+)\(', re.M)
    def source_info(src):
        st = os.stat(src); key = os.path.basename(src)
        with info_lock: e = src_info.get(key)
        if e and e[0] == st.st_mtime and e[1] == st.st_size and len(e) > 4: return e[2], e[3]
        data = open(src, 'rb').read()
        sha = hashlib.sha1(data).hexdigest()
        is_hot = any(int(x, 16) in hot for x in fn_re.findall(data)) if hot else False
        has_sj = b'RT_SETJMP' in data   # its code depends on rt.h (RT_SETJMP), see sj_stale
        with info_lock: src_info[key] = [st.st_mtime, st.st_size, sha, is_hot, has_sj]
        return sha, is_hot
    rt_h_mtime = os.path.getmtime(os.path.join(HERE, 'runtime', 'rt.h'))
    def sj_stale(src, obj):
        """(2026-12-13) a generated file with a guest setjmp is compiled again when rt.h is newer than its object:
        RT_SETJMP comes from rt.h (Linux changed from __builtin_setjmp to rt_hsetjmp), and the object of an unchanged
        rec_*.c was otherwise reused with the old code."""
        source_info(src)
        with info_lock: e = src_info.get(os.path.basename(src))
        return bool(e and len(e) > 4 and e[4]) and os.path.getmtime(obj) < rt_h_mtime
    # generated code is built for x86-64-v3 (AVX2, FMA, BMI, LZCNT: Intel Haswell / AMD Excavator and newer): the
    # Arm fused multiply-adds become single instructions instead of library calls, clz/popcount/rbit get their own
    # instructions. main.c checks the CPU at start. The tag below is part of each object's record.
    GEN_ARCH = ['-march=x86-64-v3']
    GEN_TAG = 'v3'
    if pgo != 'gen':                                   # merge the counts of instrumented runs into the profile
        game_dirs = sorted({os.path.abspath(d_) for d_ in (os.path.join(a.out, 'WZM'), os.path.join(HERE, 'output', 'WZM'),
                            os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(a.out))), 'WZM')) if os.path.isdir(d_)})
        raws = sorted(r_ for d_ in game_dirs for r_ in glob.glob(os.path.join(d_, 'wzm-pgo-*.profraw')) if os.path.getsize(r_) > 0)
        if raws:
            pd_tool = tool('llvm-profdata')
            inputs = raws + ([profdata] if os.path.exists(profdata) else [])
            print('PGO: merging %d profile file(s) into tools/wzm.profdata' % len(raws), flush=True)
            run([pd_tool, 'merge', '-o', profdata + '.tmp'] + inputs)
            os.replace(profdata + '.tmp', profdata)
            for r_ in raws:
                used = os.path.join(os.path.dirname(r_), 'pgo_merged'); os.makedirs(used, exist_ok=True)
                os.replace(r_, os.path.join(used, os.path.basename(r_)))
    if pgo == 'gen':
        GEN_ARCH = GEN_ARCH + ['-fprofile-instr-generate']; GEN_TAG = 'v3,pgogen'
        print('PGO: instrumented build (counts go to wzm-pgo-*.profraw while the game runs)', flush=True)
    if pgo == 'use' and os.path.exists(profdata) and not win:
        # Linux: the profile was written by the Windows toolchain's clang; an older system clang cannot read a newer
        # profile format (every compile would fail), so check it with this clang's llvm-profdata first
        pd = shutil.which('llvm-profdata')
        okp = False
        if pd:
            try: okp = subprocess.run([pd, 'show', profdata], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=120).returncode == 0
            except (OSError, subprocess.TimeoutExpired): okp = False
        if not okp:
            print('PGO: tools/wzm.profdata cannot be read by this clang (%s): building without it' % ('different profile version' if pd else 'llvm-profdata not found'), flush=True)
            pgo = 'off'
    if pgo == 'gen':
        pass
    elif pgo == 'use' and os.path.exists(profdata):
        h = hashlib.sha1(open(profdata, 'rb').read()).hexdigest()[:10]
        GEN_ARCH = GEN_ARCH + ['-fprofile-instr-use=' + profdata.replace('\\', '/'), '-Wno-profile-instr-out-of-date',
                               '-Wno-profile-instr-unprofiled', '-Wno-profile-instr-missing']
        GEN_TAG = 'v3,pgo-' + h
        print('PGO: optimising with the profile tools/wzm.profdata (%s)' % h, flush=True)
    # ThinLTO of the generated code (WZM_LTO=thin, or lto.txt next to build.py containing "thin"): the objects carry LLVM
    # bitcode and the link step optimises across files, so small translated functions can be inlined into callers in
    # other files (the register write-back / reload around such a call then mostly disappears).
    lto = (os.environ.get('WZM_LTO') or (open(os.path.join(HERE, 'lto.txt')).read().strip() if os.path.exists(os.path.join(HERE, 'lto.txt')) else '')).lower()
    if lto == 'thin' and not win and not shutil.which('ld.lld'):
        print('ThinLTO needs lld on Linux (not found): building without it', flush=True); lto = ''
    if lto == 'thin':
        GEN_ARCH = GEN_ARCH + ['-flto=thin']; GEN_TAG = GEN_TAG + ',lto'
        print('ThinLTO: generated code is linked with cross-file optimisation', flush=True)
    # the hand-written runtime is built for the same CPU level as the generated code (2026-12-12; it was plain x86-64).
    # Not main.c (linked separately below): it checks the CPU at start and must still run far enough to say so.
    RT_ARCH = ['-march=x86-64-v3']
    def gen_flags(src):
        return GEN_ARCH if re.match(r'(m\d+_)?rec_', os.path.basename(src)) else rel_flags + RT_ARCH   # runtime sources: release define
    def wanted_opt(src):
        if not re.match(r'(m\d+_)?rec_', os.path.basename(src)): return '-O2'
        return ('-O2' if source_info(src)[1] else a.opt) + ',' + GEN_TAG
    def record(obj, src, want):
        if re.match(r'(m\d+_)?rec_', os.path.basename(src)):
            with open(obj + '.src', 'w') as fh: fh.write('%s %s\n' % (source_info(src)[0], want))
        return obj
    def optnone_share(src):
        """share of a generated file's bytes in RT_OPTNONE function definitions (0..1)"""
        try:
            with open(src, 'r', errors='replace') as fh: t = fh.read()
        except OSError: return 0.0
        ds = list(re.finditer(r'^(RT_OPTNONE )?(?:static )?void (?:m\d+_)?(?:f|fb)_[0-9a-f]+\([^;{\n]*\)\s*\{', t, re.M))
        if not ds or not t: return 0.0
        on = sum((b.start() if b else len(t)) - d.start() for d, b in zip(ds, ds[1:] + [None]) if d.group(1))
        return on / len(t)
    def compile_one(src):
        obj = os.path.join(objdir, os.path.basename(src) + '.o')
        if re.match(r'(m\d+_)?rec_', os.path.basename(src)) and os.path.exists(obj + '.src') and os.path.exists(obj):
            rec_sha, rec_opt = (open(obj + '.src').read().split() + ['', ''])[:2]
            want = wanted_opt(src)
            if rec_opt == want and (os.path.getmtime(obj) > os.path.getmtime(src) or rec_sha == source_info(src)[0]) and obj_complete(obj) and not sj_stale(src, obj):
                return obj
            return compile_rec(src, obj, want)
        if re.match(r'(m\d+_)?rec_', os.path.basename(src)) and os.path.exists(obj) and wanted_opt(src) != prev_opt:
            return compile_rec(src, obj, wanted_opt(src))    # legacy object (no record) built for another level
        return compile_rec(src, obj, wanted_opt(src), legacy=True)
    _slow_cache = []
    def shipped_slow():   # tools/slow_files.txt: files the dev build found too slow to optimise (fresh installs skip the timeouts)
        if not _slow_cache:
            ks = set()
            try:
                for l in open(os.path.join(HERE, 'tools', 'slow_files.txt')):
                    l = l.strip()
                    if l and not l.startswith('#'): ks.add(l)
            except OSError: pass
            _slow_cache.append(ks)
        return _slow_cache[0]
    def compile_rec(src, obj, want, legacy=False):
        newest = os.path.getmtime(src)
        if not legacy and os.path.exists(obj):
            newest = max(newest, os.path.getmtime(obj) + 1)   # forces this object to be rebuilt
        if not re.match(r'(m\d+_)?rec_', os.path.basename(src)):     # hand-written runtime: also depends on rt.h
            newest = max(newest, os.path.getmtime(os.path.join(HERE, 'runtime', 'rt.h')))
            # and on the local headers it includes (e.g. lab_default_lua.h, fsr_spv.h): an edited header used to be
            # missed because only the .c file's time was compared
            try:
                for inc in re.findall(r'#\s*include\s+"([^"]+)"', open(src, errors='ignore').read()):
                    for d in (os.path.dirname(src), os.path.join(HERE, 'runtime'), os.path.join(HERE, 'runtime', 'fsr')):
                        hp = os.path.join(d, inc)
                        if os.path.exists(hp): newest = max(newest, os.path.getmtime(hp)); break
            except OSError: pass
        if os.path.exists(obj) and os.path.getmtime(obj) > newest:
            if obj_complete(obj): return record(obj, src, want)
            print('  %s: object file is incomplete (earlier build interrupted?): compiling again' % os.path.basename(obj), flush=True)
            os.remove(obj)
        mem_gate_enter(mem_need_gb(src))       # a compiler runs from here on: take a slot (free memory permitting)
        if src.endswith('.cpp'):
            r = run_limited([cxx] + cxxflags + ['-c', src, '-o', obj + '.tmp'], 1200)
            if r.returncode != 0: raise RuntimeError('could not compile %s:\n%s' % (src, r.stdout[-4000:]))
            os.replace(obj + '.tmp', obj); return obj
        opt = want.split(',')[0]
        # this file timed out before: compile it without optimisation straight away. The marker is named after the
        # first function the file DEFINES, so it still applies when a new translation renumbers the files. (Until
        # 2026-12-09 it was the first match of any "void f_xxx(", which is the first of the prototypes at the top: many
        # files share it, so one marker sent unrelated files to -O0 / -O1. tools/slow_files.txt still lists those
        # first-prototype keys: they are unique for its five files and are matched as before.)
        slow_marker = obj + '.slow'; m_ = d_ = None
        if re.match(r'(m\d+_)?rec_', os.path.basename(src)):
            with open(src, 'r', errors='replace') as fh:
                head = fh.read(1 << 16)
                m_ = re.search(r'^(?:RT_OPTNONE )?(?:static )?void (m\d+_)?(?:f|fb)_([0-9a-f]+)\(', head, re.M)
                defn = r'^(?:RT_OPTNONE )?(?:static )?void (m\d+_)?(?:f|fb)_([0-9a-f]+)\([^;{\n]*\)\s*\{'
                d_ = re.search(defn, head, re.M)
                while not d_:                  # long prototype lists: read on (1 MB at a time) to the first definition
                    more = fh.read(1 << 20)
                    if not more: break
                    head = head[-4096:] + more; d_ = re.search(defn, head, re.M)
            if d_: slow_marker = os.path.join(objdir, 'slow_%s%s.marker' % (d_.group(1) or '', d_.group(2)))
        if os.path.exists(slow_marker) or os.path.exists(obj + '.slow'): opt = '-O0'
        elif re.match(r'(m\d+_)?rec_', os.path.basename(src)) and m_ and ((m_.group(1) or '') + m_.group(2)) in shipped_slow(): opt = '-O0'
        # (2026-12-13) a very large generated file that is all RT_OPTNONE code (functions too big to optimise, arm64rec
        # optnone_fn): the -O1 / -O2 code generator needs far more memory for it than -O0. rec_0316.c (one 15.7 MB
        # function with a 129,000-case entry switch) took over 10.7 GB at -O2, over 5.7 GB at -O1 and 1.65 GB at -O0; on a
        # 14 GB Linux PC the whole system ran out of memory and the build was killed. On PCs with less than 24 GB RAM such
        # files are compiled with -O0 straight away. (Not for smaller all-optnone files: -O2 still makes their machine
        # code about half the size, measured on rec_0448.c, and they compile in well under 1 GB.)
        if (opt != '-O0' and lto != 'thin' and ram_gb and ram_gb < 24 and os.path.getsize(src) >= 10_000_000
                and re.match(r'(m\d+_)?rec_', os.path.basename(src)) and optnone_share(src) >= 0.98):
            print('  %s: one huge unoptimised function, %.0f GB RAM: compiling with -O0 (optimising it needs over 10 GB)'
                  % (os.path.basename(src), ram_gb), flush=True)
            opt = '-O0'
        # this file ran out of memory on this machine before, even with nothing else compiling: start at the level that
        # worked (oom_<function>.marker holds it and the RAM it was measured with; more RAM now = try the wanted level again)
        oom_marker = slow_marker.replace('slow_', 'oom_') if os.path.basename(slow_marker).startswith('slow_') else obj + '.oom'
        try:
            m_lvl, m_ram = (open(oom_marker).read().split() + ['', '0'])[:2]
            rank = {'-O0': 0, '-O1': 1}
            if m_lvl in rank and ram_gb <= float(m_ram) + 2 and rank[m_lvl] < rank.get(opt, 2):
                print('  %s: ran out of memory here before: compiling with %s' % (os.path.basename(src), m_lvl), flush=True)
                opt = m_lvl
        except (OSError, ValueError): pass
        def compile_at(o):
            # out of memory (the compiler says so, or the kernel killed it): wait until nothing else compiles and try
            # again alone at the same level; if it still runs out alone, compile it one level lower
            r = run_limited([cc, o] + cflags + gen_flags(src) + ['-c', src, '-o', obj + '.tmp'], None if o == '-O0' else 1800)
            if not is_oom(r): return r, False
            if os.path.exists(obj + '.tmp'): os.remove(obj + '.tmp')
            if getattr(gate_tl, 'alone', False): return r, True   # it already ran alone (a large estimate alone does not mean that)
            print('  %s: out of memory with %s (%.1f GB free): retrying with nothing else compiling' % (os.path.basename(src), o, mem_gb()[1]), flush=True)
            mem_gate_exclusive()
            r = run_limited([cc, o] + cflags + gen_flags(src) + ['-c', src, '-o', obj + '.tmp'], None if o == '-O0' else 1800)
            if not is_oom(r): return r, False
            if os.path.exists(obj + '.tmp'): os.remove(obj + '.tmp')
            return r, True
        # some compiler versions crash on the very large generated functions: retry, then fall back to -O0
        levels = [opt, opt, '-O0']; attempt = 0; oom_lowered = False
        while attempt < len(levels):
            o = levels[attempt]
            try:
                r, oom = compile_at(o)
                if oom:
                    lower = {'-O0': None, '-O1': '-O0'}.get(o, '-O1')
                    if lower is None:
                        raise RuntimeError('could not compile %s: out of memory even with -O0 and nothing else compiling '
                                           '(%.0f GB RAM). Add swap space (see README-linux.md) and build again.' % (os.path.basename(src), ram_gb))
                    print('  %s: out of memory with %s even alone: compiling with %s (remembered for the next builds)'
                          % (os.path.basename(src), o, lower), flush=True)
                    try:
                        with open(oom_marker, 'w') as fh: fh.write('%s %.1f\n' % (lower, ram_gb))
                    except OSError: pass
                    levels = levels[:attempt + 1] + [lower, '-O0'] if lower != '-O0' else levels[:attempt + 1] + ['-O0']
                    oom_lowered = True; attempt += 1; continue
            except subprocess.TimeoutExpired:
                if o != '-O1' and o != '-O0':     # -O2 too slow: try -O1 before giving up on optimisation
                    print('  %s: took over 30 min with %s, trying -O1' % (os.path.basename(src), o), flush=True)
                    try:
                        r = run_limited([cc, '-O1'] + cflags + gen_flags(src) + ['-c', src, '-o', obj + '.tmp'], 2400)
                        if r.returncode == 0: os.replace(obj + '.tmp', obj); return record(obj, src, want)
                    except subprocess.TimeoutExpired: pass
                print('  %s: too slow to optimise, compiling without optimisation' % os.path.basename(src), flush=True)
                open(slow_marker, 'w').close()
                if os.path.exists(obj): os.remove(obj)
                r = run_limited([cc, '-O0'] + cflags + gen_flags(src) + ['-c', src, '-o', obj + '.tmp'], None)
                if r.returncode == 0: os.replace(obj + '.tmp', obj); return record(obj, src, want)
                break
            if r.returncode == 0:
                os.replace(obj + '.tmp', obj)          # only a finished object gets the real name
                if attempt: print('  %s: compiled on retry %d with %s' % (os.path.basename(src), attempt, o), flush=True)
                # built below the wanted level after compiler failures: record that, so the next build tries again
                # (a level lowered for lack of memory is remembered in the marker: recorded as wanted, no rebuild every time)
                return record(obj, src, want if (o == opt or oom_lowered) else want + '-fallback')
            first = (r.stdout or '').strip().splitlines()
            print('  %s: compiler failed with %s (%s)' % (os.path.basename(src), o, first[0][:200] if first else 'no output'), flush=True)
            if os.path.exists(obj): os.remove(obj)
            attempt += 1
        raise RuntimeError('could not compile %s:\n%s' % (src, r.stdout[-4000:]))

    # biggest files first, and only a few of the huge ones at the same time (each can need several GB of RAM)
    import threading
    # Parallel compiles: one per CPU thread, limited only by free memory. A slot is taken when a compiler is about to
    # start (compile_rec calls mem_gate_enter); an object that is up to date never waits here. (Before, every file went
    # through the gate with a 50 ms pause under one lock: an unchanged build took a second per 20 files, and files
    # that compile quickly never ran more than a few at a time.)
    # A compile starts while FREE_GB of physical memory stay free after setting START_GB aside for every running compile
    # younger than START_S seconds (it has not claimed its memory yet). At least two always run; an out-of-memory
    # failure is retried (oom_gate above).
    # Besides that, every compile reserves an estimate of the memory it will need (mem_need_gb: the large generated files
    # need up to ~0.75 GB per MB of source at -O2; a 16 MB file was killed at 10.7 GB on a 14 GB machine) from a budget
    # of the memory free at the start. A file larger than the whole budget compiles alone. Without this, 16 compiles
    # started on a 14 GB machine while memory was still free, grew together and the kernel killed them (and the terminal).
    FREE_GB = 1.5; START_GB = 0.75; START_S = 10.0
    if win:
        import ctypes
        class MS(ctypes.Structure):
            _fields_ = [('dwLength', ctypes.c_ulong), ('dwMemoryLoad', ctypes.c_ulong), ('ullTotalPhys', ctypes.c_ulonglong),
                        ('ullAvailPhys', ctypes.c_ulonglong), ('ullTotalPageFile', ctypes.c_ulonglong), ('ullAvailPageFile', ctypes.c_ulonglong),
                        ('ullTotalVirtual', ctypes.c_ulonglong), ('ullAvailVirtual', ctypes.c_ulonglong), ('ullAvailExtendedVirtual', ctypes.c_ulonglong)]
        def mem_gb():
            ms = MS(); ms.dwLength = ctypes.sizeof(MS); ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(ms))
            return ms.ullTotalPhys / 2**30, ms.ullAvailPhys / 2**30
    else:
        def mem_gb():
            # MemAvailable (free + reclaimable cache) is what a new process can really get; SC_AVPHYS_PAGES is only MemFree
            tot = os.sysconf('SC_PAGE_SIZE') * os.sysconf('SC_PHYS_PAGES') / 2**30
            try:
                with open('/proc/meminfo') as fh:
                    for l in fh:
                        if l.startswith('MemAvailable:'): return tot, int(l.split()[1]) / 2**20
            except (OSError, ValueError, IndexError): pass
            try: av = os.sysconf('SC_PAGE_SIZE') * os.sysconf('SC_AVPHYS_PAGES') / 2**30
            except (ValueError, OSError): av = tot / 2
            return tot, av
    try: ram_gb, free_gb = mem_gb()
    except Exception: ram_gb, free_gb = 0, 0
    # The budget follows the memory: it starts at what is free at the start and grows when more becomes free later
    # (other programs closed during the build; ticket #0044: 16 GB PC with 3.8 GB free at the start -> a 2.3 GB budget,
    # nearly every file compiled alone for hours, and closing programs afterwards did not help). Memory the running
    # compiles already use counts as available to the build. It never shrinks (the free-memory check below still
    # holds new compiles back when memory gets short) and stays 2 GB below the RAM size.
    B = {'gb': max(2.0, free_gb - FREE_GB) if free_gb else 1e9, 'told': 0.0}
    def budget_update(free_now):
        if not free_gb or not ram_gb: return
        used = 0.0
        for tid_ in list(reserved.keys()):
            u_ = rss_gb(tid_)
            if u_: used += u_
        cand = min(ram_gb - 2.0, free_now + used - FREE_GB)
        if cand > B['gb'] + 0.5:
            print('  more memory free now (%.1f GB): memory budget %.1f -> %.1f GB' % (free_now, B['gb'], cand), flush=True)
            B['gb'] = cand
    def mem_need_gb(src):
        mb = os.path.getsize(src) / 1e6
        if src.endswith('.cpp'): return 0.5
        if not re.match(r'(m\d+_)?rec_', os.path.basename(src)): return 0.3 + 0.3 * mb
        return min(B['gb'], 0.3 + 0.5 * mb)
    print('compiling up to %d files at a time (%d CPU threads; %.0f GB RAM, %.1f GB free; a compile starts while %.1f GB are free, '
          'memory budget %.1f GB)' % (a.jobs, os.cpu_count() or 0, ram_gb, free_gb, FREE_GB, B['gb']), flush=True)
    if ram_gb and free_gb and free_gb < 6.0 and free_gb < 0.5 * ram_gb:
        print('NOTE: only %.1f of %.0f GB RAM are free: other programs use the rest, so large files compile one at a '
              'time and this step can take hours. Close other programs (browser, Discord, games, launchers): the build '
              'uses the memory as soon as it is free.' % (free_gb, ram_gb), flush=True)
    if not win and ram_gb and ram_gb < 24:
        try: swap_gb = int([l for l in open('/proc/meminfo') if l.startswith('SwapTotal:')][0].split()[1]) / 2**20
        except Exception: swap_gb = -1
        if 0 <= swap_gb < 8:
            print('note: %.0f GB RAM and %.0f GB swap: the largest files are compiled one at a time; adding 16 GB of swap '
                  '(README-linux.md) lets them be optimised fully' % (ram_gb, swap_gb), flush=True)
    run_cv = threading.Condition(); start_lock = threading.Lock(); gate_tl = threading.local()
    gs = {'run': 0, 'peak': 0, 'started': 0, 'area': 0.0, 't': time.time(), 'waited': 0.0, 'first': None, 'last': None, 'res': 0.0}
    started_at = {}                            # running compiles: thread -> start time
    reserved = {}                              # running compiles: thread -> reserved GB
    alone_tids = set()                         # running compiles that must stay alone (a grown budget does not change that)
    def gate_count(delta):                     # caller holds run_cv; 'area' = compilers x seconds, for the average
        now = time.time()
        gs['area'] += gs['run'] * (now - gs['t']); gs['t'] = now
        gs['run'] += delta; gs['peak'] = max(gs['peak'], gs['run'])
    def mem_gate_enter(need=0.0, alone=False):
        if getattr(gate_tl, 'held', False): return
        with start_lock:                       # one waiter at a time, in turn (a big file waiting holds the others back)
            t = told = time.time()
            with run_cv:
                while True:
                    now = time.time(); n = gs['run']
                    young = sum(1 for s_ in started_at.values() if now - s_ < START_S)
                    try: free = mem_gb()[1]
                    except Exception: free = 99
                    budget_update(free)
                    if n == 0: break
                    if not alone:
                        # what each running compile already uses is gone from 'free'; set aside only how much more it
                        # is still expected to take (its estimate minus its memory now; the whole estimate while its
                        # memory cannot be read). A compile that runs alone reserves the whole budget: nothing joins it.
                        # (Windows used the budget alone until 2026-12-09: the largest files then compiled 2 at a time
                        # with 18 GB free.)
                        grow = 0.0
                        for tid_, r_ in list(reserved.items()):
                            u_ = rss_gb(tid_)
                            grow += r_ if (u_ is None or r_ >= B['gb'] - 1e-6 or tid_ in alone_tids) else max(0.0, r_ - u_)
                        if free - grow >= need + FREE_GB: break
                    if now - told >= 30:
                        print('  waiting for free memory: %d compiling, %.1f GB free%s' % (n, free, ' (next file compiles alone)' if alone or need >= B['gb'] else ''), flush=True); told = now
                        if free < 6.0 and ram_gb and free < 0.5 * ram_gb and now - B['told'] >= 300:
                            B['told'] = now
                            print('  NOTE: little free memory (%.1f of %.0f GB): closing other programs makes this step much faster' % (free, ram_gb), flush=True)
                    run_cv.wait(0.25)          # woken when a compile ends
                now = time.time(); gs['waited'] += now - t
                if alone: need = B['gb']
                if alone or need >= B['gb'] - 1e-6: alone_tids.add(threading.get_ident())
                gate_tl.alone = alone                  # compile_at: did an out-of-memory failure happen with nothing else running?
                gate_count(+1); gs['started'] += 1; started_at[threading.get_ident()] = now
                reserved[threading.get_ident()] = need; gs['res'] += need
                if gs['first'] is None: gs['first'] = now
            gate_tl.held = True
    def mem_gate_exit():
        if not getattr(gate_tl, 'held', False): return
        gate_tl.held = False
        with run_cv:
            gate_count(-1); started_at.pop(threading.get_ident(), None); alone_tids.discard(threading.get_ident()); gs['res'] -= reserved.pop(threading.get_ident(), 0.0)
            gs['last'] = time.time(); run_cv.notify_all()
    def mem_gate_exclusive():
        # give up this compile's slot and take it back once nothing else compiles (retry after running out of memory)
        mem_gate_exit()
        with run_cv: gs['started'] -= 1
        mem_gate_enter(alone=True)
    big_gate = threading.Semaphore(max(1, a.jobs // 4))
    def compile_sched(src):
        try:
            if os.path.getsize(src) > 12_000_000:
                with big_gate: return compile_one(src)
            return compile_one(src)
        finally: mem_gate_exit()
    order = sorted(srcs + rt, key=lambda f: -os.path.getsize(f))
    t0 = time.time(); objs = []; t_stat = t0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as ex:
        futs = {ex.submit(compile_sched, s): s for s in order}
        for i, f in enumerate(concurrent.futures.as_completed(futs)):
            try: objs.append(f.result())
            except Exception as e:
                print('\nBUILD FAILED while compiling %s:\n%s' % (os.path.basename(futs[f]), e), flush=True)
                for g in futs: g.cancel()       # files not started yet are dropped; running compiles finish first
                ex.shutdown(wait=True, cancel_futures=True)
                sys.exit(1)
            print('[%d/%d] %s' % (i + 1, len(futs), os.path.basename(futs[f])), flush=True)
            if time.time() - t_stat >= 60:     # once a minute: how many compilers run, for the log
                t_stat = time.time()
                try: print('  %d compiling at the moment, %.1f GB free' % (gs['run'], mem_gb()[1]), flush=True)
                except Exception: pass
    if gs['started']:
        with run_cv: gate_count(0)
        span = max(0.001, (gs['last'] or time.time()) - gs['first'])
        print('compile took %.0f s: %d compiled, %d up to date; %.1f compilers at a time on average, %d at most (limit %d)%s'
              % (time.time() - t0, gs['started'], len(futs) - gs['started'], gs['area'] / span, gs['peak'], a.jobs,
                 '; %.0f s waiting for free memory' % gs['waited'] if gs['waited'] >= 5 else ''))
    else:
        print('compile took %.0f s (everything up to date)' % (time.time() - t0))
    with open(opt_file, 'w') as fh: fh.write(a.opt)
    with open(info_path, 'w') as fh: json.dump(src_info, fh)

    main_c = os.path.join(HERE, 'runtime', 'main.c')
    exe = os.path.join(a.out, 'wzm.exe' if win else 'wzm')
    ldflags = ['-static', '-Wl,--stack,268435456', '-lpthread', '-lws2_32', '-lwinmm', '-lsynchronization', '-luser32', '-lgdi32', '-lbcrypt', '-lwinhttp', '-lpdh', '-lole32', '-liphlpapi'] if win else (['-fuse-ld=lld'] if shutil.which('ld.lld') else []) + ['-lm', '-lpthread', '-ldl'] + sdl_libs
    rsp = os.path.join(a.out, 'link.rsp')     # response file: the object list is too long for a Windows command line
    with open(rsp, 'w') as f:
        for o in objs: f.write('"%s"\n' % o.replace('\\', '/'))
    lto_link = []
    link = lambda extra: [cxx, '-O2'] + cflags + rel_flags + (['-fprofile-instr-generate'] if pgo == 'gen' else []) + extra + ['-x', 'c', main_c, '-x', 'none', '@' + rsp, '-o', exe] + ldflags + (['-Wl,-Map=' + exe + '.map'] if win else [])
    if lto == 'thin':
        # ThinLTO: the linker optimises the generated code, one module per job. With an empty cache (first build, or
        # obj/ moved away) every module is optimised here, and the largest ones need ~10 GB each: 16 jobs ran out of
        # memory (2026-12-09, rec_0316 "LLVM ERROR: out of memory"). lld optimises the largest modules first, so a link
        # that runs out of memory does so early: first all CPU threads, then about one job per 2.5 GB free, then a third
        # of that, then 1. Finished modules stay in the cache, so a retry only redoes the rest. (6 jobs from the start
        # took ~2 h for a cold cache.)
        cache = os.path.join(objdir, 'ltocache'); os.makedirs(cache, exist_ok=True)
        lto_link = ['-flto=thin', '-march=x86-64-v3', '-Wl,--thinlto-cache-dir=' + cache.replace('\\', '/')]
        t_l = time.time()
        try: free_now = mem_gb()[1]
        except Exception: free_now = 0
        jc = a.jobs or os.cpu_count() or 4
        jm = max(1, min(jc, int(free_now / 2.5))) if free_now else jc
        tries = []
        for j in (jc, jm, max(1, jm // 3), 1):
            if j not in tries: tries.append(j)
        for i, j in enumerate(tries):
            cmd = link(lto_link + ['-Wl,--thinlto-jobs=%d' % j])
            print('>', ' '.join(cmd), flush=True)
            r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
            if r.stdout: print(r.stdout.rstrip()[-20000:], flush=True)
            if r.returncode == 0: break
            if i + 1 < len(tries) and is_oom(r):
                print('ThinLTO link ran out of memory with %d jobs: linking again with %d' % (j, tries[i + 1]), flush=True)
                continue
            raise subprocess.CalledProcessError(r.returncode, cmd)
        print('ThinLTO link took %.0f s (%d jobs)' % (time.time() - t_l, j), flush=True)
    else:
        run(link([]))
    # (link: the map is for tools/symbolize.py; the C++ driver links libc++ for the ASTC codec)
    if win:   # [fsr4] AMD's signed FSR SDK DLLs (runtime/ffx_sdk/signedbin) go next to wzm.exe; runtime/fsr4.c loads them
        for dn in ('amd_fidelityfx_loader_vk.dll', 'amd_fidelityfx_upscaler_vk.dll', 'amd_fidelityfx_framegeneration_vk.dll'):
            src_dll, dst_dll = os.path.join(HERE, 'runtime', 'ffx_sdk', 'signedbin', dn), os.path.join(a.out, dn)
            try:
                if os.path.exists(src_dll) and (not os.path.exists(dst_dll) or os.path.getsize(dst_dll) != os.path.getsize(src_dll) or os.path.getmtime(dst_dll) < os.path.getmtime(src_dll)):
                    shutil.copy2(src_dll, dst_dll); print('copied', dn)
            except OSError as e: print('could not copy %s (%s): no FSR 4 / 3.1' % (dn, e))
    print('built', exe)
    with open(mode_file, 'w') as fh: fh.write(mode)

if __name__ == '__main__':
    main()
