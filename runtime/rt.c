/* rt.c - loader, dispatcher and helpers for recompiled AArch64 code */
#include "rt.h"
#ifndef _WIN32
#include "linux_compat.h"   /* the few Win32 calls used outside the _WIN32 blocks (native Linux build) */
#endif
#include "rt_dev.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <pthread.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#include <time.h>
#endif
#ifdef _WIN32   /* a dev trigger file exists (output\\WZM\\<name>.flag) */
#define RT_FLAG_FILE(f) (GetFileAttributesA(f) != INVALID_FILE_ATTRIBUTES)
#else
#define RT_FLAG_FILE(f) (access((f), 0) == 0)
#endif

uint64_t rt_img_base;
static uint64_t rt_img_size;
static uint64_t rt_text_end = ~0ull;
uint64_t rt_img_size_get(void) { return rt_img_size; }

typedef struct { uint64_t va; void (*fn)(Ctx *); } FnEnt;
extern const FnEnt rt_fn_table[];
extern const size_t rt_fn_count;

typedef struct { uint32_t p_type, p_flags; uint64_t p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_align; } Phdr;
typedef struct { uint64_t r_offset, r_info; int64_t r_addend; } Rela;
typedef struct { uint32_t st_name; uint8_t st_info, st_other; uint16_t st_shndx; uint64_t st_value, st_size; } Sym;
typedef struct { int64_t d_tag; uint64_t d_val; } Dyn;
/* ---------------- modules ----------------
 * Module 0 is libgame.so (rt_img_base). Further AArch64 libraries shipped in the APK (libvmpc.so, libzgslppm.so) are
 * translated the same way into their own tables (rt_fn_table_m<N>) and loaded at their own bases. */
typedef struct {
    const char *soname; uint64_t base, size; Sym *symtab; const char *strtab; uint32_t nsyms;
    const FnEnt *tab; size_t ntab; int loaded; uint64_t init[256]; size_t ninit;
} Module;
#define RT_MAX_MODS 4
uint64_t rt_mod_base[RT_MAX_MODS];
static Module mods[RT_MAX_MODS];
extern const FnEnt rt_fn_table_m1[] __attribute__((weak)); extern const size_t rt_fn_count_m1 __attribute__((weak));
extern const FnEnt rt_fn_table_m2[] __attribute__((weak)); extern const size_t rt_fn_count_m2 __attribute__((weak));
extern const FnEnt rt_fn_table_m3[] __attribute__((weak)); extern const size_t rt_fn_count_m3 __attribute__((weak));
#ifdef WZM_TARGET_452
static const char *const mod_sonames[RT_MAX_MODS] = { "libgame.so", "libeevsdgz.so", "libvmpc.so", "libc++_shared.so" };
#define PROT_RES_START 0xde48000ull
#define PROT_RES_END   0xde48400ull
#define PROT_RES_TABLE 0xde48200ull
#define PROT_STUB_MAX  61
#define PROT_MOD_NAME  "libeevsdgz.so"
#else
static const char *const mod_sonames[RT_MAX_MODS] = { "libgame.so", "libzgslppm.so", "libvmpc.so", NULL };
#define PROT_RES_START 0xee48000ull
#define PROT_RES_END   0xee485c0ull
#define PROT_RES_TABLE 0xee48200ull
#define PROT_STUB_MAX  120
#define PROT_MOD_NAME  "libzgslppm.so"
#endif
typedef struct { const char *name; void (*fn)(Ctx *); } ImpEnt;
extern const ImpEnt rt_imp_table[];
extern const size_t rt_imp_count;

/* ---------------- diagnostics ---------------- */
static __attribute__((noreturn)) void rt_die(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "[rt] fatal: "); vfprintf(stderr, fmt, ap); fprintf(stderr, "\n");
    va_end(ap); fflush(stderr); abort();
}
void rt_trap(Ctx *c, uint64_t at, const char *what) {
    rt_die("unsupported instruction at guest 0x%llx: %s (lr=0x%llx)", (unsigned long long)(at - rt_img_base), what,
           (unsigned long long)(c->x[30] - rt_img_base));
}
void rt_brk(Ctx *c, uint64_t at, uint32_t imm) {
    rt_die("guest brk #0x%x at 0x%llx (guest assert/abort), lr=0x%llx", imm, (unsigned long long)(at - rt_img_base),
           (unsigned long long)(c->x[30] - rt_img_base));
}
void rt_indirect_jump_miss(Ctx *c, uint64_t at, uint64_t target) {
    (void)c; rt_die("indirect jump at 0x%llx to unknown target 0x%llx", (unsigned long long)(at - rt_img_base), (unsigned long long)target);
}

/* ---------------- host thunks (imports and host callbacks) ----------------
 * Each import / host function gets a unique fake address inside a reserved
 * block. Guest code may store and call these addresses like real pointers. */
#define RT_MAX_THUNKS 65536
static uint8_t rt_thunk_area[RT_MAX_THUNKS * 4] __attribute__((aligned(16)));
static void (*rt_thunk_fn[RT_MAX_THUNKS])(Ctx *);
static const char *rt_thunk_name[RT_MAX_THUNKS];
static int rt_thunk_n;
static void *rt_thunk_user[RT_MAX_THUNKS];
static __thread void *rt_cur_user;
static __thread const char *rt_cur_thunk;
static volatile int rt_thunk_lock;
static void tl_lock(void) { while (__atomic_exchange_n(&rt_thunk_lock, 1, __ATOMIC_ACQUIRE)) { } }
static void tl_unlock(void) { __atomic_store_n(&rt_thunk_lock, 0, __ATOMIC_RELEASE); }
/* a thunk with its own user pointer (always a new slot): one handler can serve many host functions */
uint64_t rt_register_thunk_user(const char *name, void (*fn)(Ctx *), void *user) {
    tl_lock();
    int n = rt_thunk_n;
    if (n >= RT_MAX_THUNKS) { tl_unlock(); rt_die("too many thunks"); }
    rt_thunk_fn[n] = fn; rt_thunk_name[n] = name; rt_thunk_user[n] = user;
    __atomic_store_n(&rt_thunk_n, n + 1, __ATOMIC_RELEASE);
    tl_unlock();
    return (uint64_t)(uintptr_t)&rt_thunk_area[4 * n];
}
void *rt_current_thunk_user(void) { return rt_cur_user; }

uint64_t rt_register_thunk(const char *name, void (*fn)(Ctx *)) {
    tl_lock();
    int n = rt_thunk_n;
    for (int i = 0; i < n; i++) if (rt_thunk_fn[i] == fn && rt_thunk_name[i] == name && !rt_thunk_user[i]) { tl_unlock(); return (uint64_t)(uintptr_t)&rt_thunk_area[i * 4]; }
    if (n >= RT_MAX_THUNKS) { tl_unlock(); rt_die("too many thunks"); }
    rt_thunk_fn[n] = fn; rt_thunk_name[n] = name; rt_thunk_user[n] = NULL;
    __atomic_store_n(&rt_thunk_n, n + 1, __ATOMIC_RELEASE);   /* publish after the slot is filled */
    tl_unlock();
    return (uint64_t)(uintptr_t)&rt_thunk_area[4 * n];
}

extern const ImpEnt rt_imp_table_m1[] __attribute__((weak)); extern const size_t rt_imp_count_m1 __attribute__((weak));
extern const ImpEnt rt_imp_table_m2[] __attribute__((weak)); extern const size_t rt_imp_count_m2 __attribute__((weak));
extern const ImpEnt rt_imp_table_m3[] __attribute__((weak)); extern const size_t rt_imp_count_m3 __attribute__((weak));
static void (*rt_lookup_import(const char *name))(Ctx *) {
    /* libgame.so's imports, then those of the extra modules: one host shim per name, whichever table lists it */
    const ImpEnt *tabs[4] = { rt_imp_table, rt_imp_table_m1, rt_imp_table_m2, rt_imp_table_m3 };
    size_t counts[4] = { rt_imp_count, &rt_imp_count_m1 ? rt_imp_count_m1 : 0, &rt_imp_count_m2 ? rt_imp_count_m2 : 0, &rt_imp_count_m3 ? rt_imp_count_m3 : 0 };
    for (int t = 0; t < 4; t++)
        for (size_t i = 0; tabs[t] && i < counts[t]; i++)
            if (tabs[t][i].name && tabs[t][i].fn && !strcmp(tabs[t][i].name, name)) return tabs[t][i].fn;
    return NULL;
}

/* import profile (WZM_PROFILE=1): time spent inside each host shim, summed over all threads. Shows whether a
 * thread that looks busy is really waiting in the OS (file opens, reads, sleeps, waits). */
#define RT_IMP_PROF_MAX RT_MAX_THUNKS
static int64_t rt_imp_ns[RT_IMP_PROF_MAX], rt_imp_calls[RT_IMP_PROF_MAX]; static int rt_imp_prof_on;
static int64_t rt_now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec; }
void rt_imp_prof_init(void) {   /* timing every import call costs two clock reads per call (memcpy, strlen, math...):
                                  * only with WZM_PROFILE=2 or WZM_PROFILE_IMPORTS=1; WZM_PROFILE=1 keeps the thread sampling */
    const char *e = getenv("WZM_PROFILE"), *i = getenv("WZM_PROFILE_IMPORTS");
    rt_imp_prof_on = (e && !strcmp(e, "2")) || (i && *i && strcmp(i, "0"));
}
void rt_imp_prof_report(void) {
    if (!rt_imp_prof_on) return;
    int n = __atomic_load_n(&rt_thunk_n, __ATOMIC_ACQUIRE); if (n > RT_IMP_PROF_MAX) n = RT_IMP_PROF_MAX;
    int top[16]; int nt = 0;
    for (int i = 0; i < n; i++) {   /* keep the 16 largest, sorted (top[] is only read where it was written) */
        if (!rt_imp_ns[i]) continue;
        int k;
        if (nt < 16) k = nt++;
        else { if (rt_imp_ns[i] <= rt_imp_ns[top[15]]) continue; k = 15; }
        top[k] = i; while (k > 0 && rt_imp_ns[top[k]] > rt_imp_ns[top[k - 1]]) { int t = top[k]; top[k] = top[k - 1]; top[k - 1] = t; k--; }
    }
    char b[2000]; int o = 0;
    for (int k = 0; k < nt && o < (int)sizeof b - 100; k++) { int i = top[k];
        o += snprintf(b + o, sizeof b - o, " %s %.1fs/%lld", rt_thunk_name[i] ? rt_thunk_name[i] : "?", rt_imp_ns[i] / 1e9, (long long)rt_imp_calls[i]); }
    fprintf(stderr, "[profile] time inside imports (all threads, since start):%s\n", b);
}
/* ---------------- dispatcher ---------------- */
/* page index over the sorted function table: entries [idx[p], idx[p+1]) start in 4 KB page p. Turns the ~18-step
 * binary search of every indirect call (virtual calls, function pointers, rt_call) into a few steps within a page.
 * Built once on first use; a racing second builder just discards its copy. */
static uint32_t *volatile rt_fn_pidx; static size_t rt_fn_npages;
static uint32_t *rt_fn_page_index(void) {
    uint32_t *ix = rt_fn_pidx; if (ix) return ix;
    if (!rt_fn_count) return NULL;
    size_t np = (size_t)(rt_fn_table[rt_fn_count - 1].va >> 12) + 2;
    ix = malloc(np * sizeof *ix); if (!ix) return NULL;
    size_t k = 0;
    for (size_t pg = 0; pg < np; pg++) { while (k < rt_fn_count && rt_fn_table[k].va < ((uint64_t)pg << 12)) k++; ix[pg] = (uint32_t)k; }
    rt_fn_npages = np;
    uint32_t *expect = NULL;
    if (!__atomic_compare_exchange_n(&rt_fn_pidx, &expect, ix, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) { free(ix); return expect; }
    return ix;
}
static void (*rt_find_fn(uint64_t va))(Ctx *) {
    uint32_t *ix = rt_fn_page_index(); size_t pg = (size_t)(va >> 12);
    if (ix && pg + 1 < rt_fn_npages) {
        size_t lo = ix[pg], hi = ix[pg + 1];
        while (lo < hi) { size_t mid = (lo + hi) / 2; if (rt_fn_table[mid].va < va) lo = mid + 1; else hi = mid; }
        return (lo < rt_fn_count && rt_fn_table[lo].va == va) ? rt_fn_table[lo].fn : NULL;
    }
    size_t lo = 0, hi = rt_fn_count;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (rt_fn_table[mid].va < va) lo = mid + 1; else hi = mid;
    }
    if (lo < rt_fn_count && rt_fn_table[lo].va == va) return rt_fn_table[lo].fn;
    return NULL;
}

/* A call to an address that is neither recompiled code nor a host thunk: usually machine code the game
 * wrote into memory at run time, or a pointer into a system library it located by itself. Describe it
 * (who made that memory, its first instruction words) so the cause can be found from the log.
 * WZM_UNKNOWN_CALL=skip returns 0 to the caller instead of stopping. */
const char *rt_describe_addr(uint64_t a);   /* shims_io.c: which mmap / allocation this lies in */
static void rt_unknown_call(Ctx *c, uint64_t target) {
    /* Protector (libeevsdgz.so / libzgslppm.so) emits tiny 4-insn Linux ARM64 syscall stubs into
     * anonymous mmap pages: `mov x8, x6; mov x6, #0; svc #0; ret` (or `svc #0; ret`). Dispatch
     * them through our Linux syscall emulation layer (rt_svc) instead of skipping. */
    if (target >= 0x10000 && !(target & 3) && !IsBadReadPtr((void *)(uintptr_t)target, 16)) {
        uint32_t w0 = ld32(target), w1 = ld32(target + 4), w2 = ld32(target + 8), w3 = ld32(target + 12);
        if (w0 == 0xaa0603e8u && w1 == 0xd2800006u && w2 == 0xd4000001u && w3 == 0xd65f03c0u) {
            uint64_t nr = c->x[6];
            c->x[8] = nr; c->x[6] = 0;
            rt_svc(c, target);
            static int nlog;
            if (nlog < 30) {
                nlog++;
                fprintf(stderr, "[dyn-svc] nr=%llu x0=%#llx x1=%#llx x2=%#llx -> %#llx\n",
                        (unsigned long long)nr, (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                        (unsigned long long)c->x[2], (unsigned long long)c->x[0]);
            }
            return;
        }
        if (w0 == 0xd4000001u && w1 == 0xd65f03c0u) {
            rt_svc(c, target);
            return;
        }
    }
    unsigned long long lr = c->x[30] - rt_img_base;
    fprintf(stderr, "[rt] call to unknown address %#llx (lr=0x%llx) %s\n", (unsigned long long)target, lr, rt_describe_addr(target));
    int readable = 0;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION mi;
    if (VirtualQuery((void *)(uintptr_t)(target & ~3ull), &mi, sizeof mi)) {
        readable = mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD));
        fprintf(stderr, "[rt]   memory: state %#lx protect %#lx, region base %p size %#llx, allocation base %p\n", (unsigned long)mi.State,
                (unsigned long)mi.Protect, mi.BaseAddress, (unsigned long long)mi.RegionSize, mi.AllocationBase);
    }
#else
    readable = getenv("WZM_DUMP_UNSAFE") != NULL;
#endif
    if (readable && !(target & 3)) {
        fprintf(stderr, "[rt]   first words:");
        for (int i = 0; i < 8; i++) fprintf(stderr, " %08x", ld32(target + 4 * i));
        fprintf(stderr, "\n");
    }
    fprintf(stderr, "[rt]   x0=%#llx x1=%#llx x2=%#llx x8=%#llx x16=%#llx x17=%#llx\n", (unsigned long long)c->x[0], (unsigned long long)c->x[1],
            (unsigned long long)c->x[2], (unsigned long long)c->x[8], (unsigned long long)c->x[16], (unsigned long long)c->x[17]);
    const char *m = getenv("WZM_UNKNOWN_CALL");
    if (m && !strcmp(m, "skip")) { c->x[0] = 0; c->v[0] = vzero(); return; }
    rt_die("call to unknown address %#llx (lr=0x%llx)", (unsigned long long)target, lr);
}
/* A jump or call into the game's code at an address the translator did not make an entry point (typically a
 * jump-table target it could not resolve statically). The address is appended to missing_entries.txt; the next
 * build adds it (builder.py -> known_entries.txt -> translator). WZM_UNKNOWN_CALL=skip keeps the run going. */
uint64_t rt_load_extra(Ctx *c, const char *soname);
uint64_t rt_module_export(int id, const char *name);
/* DRM defeat: when the engine calls into the protector (via the resolver below) we take a setjmp here; if the
 * protector then calls exit() we longjmp back and return 0 to the engine, so its anti-tamper call "passes". */
__thread void *rt_prot_jb[32];
__thread void *rt_zone_jb[32];
__thread volatile int rt_zone_active;   /* set while a survivable zone load runs; crash_veh longjmps here on an arena fault */
__thread int rt_prot_active = 0;
__thread int rt_prot_idx = -1; __thread uint64_t rt_prot_site = 0; __thread int rt_prot_streamops = 0;
const char *rt_cur_thread_name(void);
static void rt_missing_entry(Ctx *c, uint64_t target) {
    static uint64_t seen[256]; static int nseen; static volatile int lk;
    uint64_t off = target - rt_img_base; int fresh = 1;
    /* 0xee48000..0xee485c0: the protector's resolver, shipped in the file. It dlopen()s libzgslppm.so (packaged in
     * the APK) and jumps to the export named in its table at +0x200 (8-byte slots, index in x14). */
    if (off >= rt_text_end || (off >= PROT_RES_START && off < PROT_RES_END)) {
        /* not code in the file: the protector's run-time area right after the image. Its stubs
         * ("mov x14, #index; adrp x15, <end of image>; br x15") route protected functions through it. */
        static uint32_t said[4]; uint64_t idx = c->x[14];
        static uint64_t resolved[128]; static pthread_mutex_t res_mu = PTHREAD_MUTEX_INITIALIZER;
        if (idx < PROT_STUB_MAX && (off >= PROT_RES_START && off < PROT_RES_END)) {
            /* WZM_PROT_SKIP="9,.." : return 0 for these anti-tamper functions without running the protector's
             * virtualized code (sanctioned bypass). Used for ones whose VM mis-executes under recompilation. */
            static int skip_done; static uint64_t skip_mask;
            if (!skip_done) { skip_done = 1; const char *e = getenv("WZM_PROT_SKIP");
                for (; e && *e; ) { char *end; unsigned long v = strtoul(e, &end, 0); if (end == e) break; if (v < 64) skip_mask |= 1ull << v; e = (*end == ',') ? end + 1 : end; } }
            if (idx < 64 && (skip_mask & (1ull << idx))) {
                static uint32_t said2[2];
                if (!(said2[idx / 32] & (1u << (idx % 32)))) { said2[idx / 32] |= 1u << (idx % 32);
                    fprintf(stderr, "[drm] protected function #%llu skipped (WZM_PROT_SKIP) -> returning 0\n", (unsigned long long)idx); }
                c->x[0] = 0; c->v[0] = vzero(); return;
            }
            uint64_t t = __atomic_load_n(&resolved[idx], __ATOMIC_ACQUIRE);
            if (!t) {
                pthread_mutex_lock(&res_mu);
                if (!(t = resolved[idx])) {
                    if (rt_load_extra(c, PROT_MOD_NAME)) {
#ifdef WZM_TARGET_452
                        uint64_t rva = ld64(rt_img_base + PROT_RES_TABLE + idx * 8);
                        if (rva) t = rt_mod_base[1] + rva;
                        fprintf(stderr, "[enc] protected function #%llu = %s+0x%llx -> %s\n", (unsigned long long)idx, PROT_MOD_NAME, (unsigned long long)rva, t ? "resolved" : "NOT FOUND");
#else
                        char name[9]; memcpy(name, (const char *)HP(rt_img_base + PROT_RES_TABLE + idx * 8), 8); name[8] = 0;
                        t = rt_module_export(1, name);
                        fprintf(stderr, "[enc] protected function #%llu = %s!%s -> %s\n", (unsigned long long)idx, PROT_MOD_NAME, name, t ? "resolved" : "NOT FOUND");
#endif
                    }
                    if (t) __atomic_store_n(&resolved[idx], t, __ATOMIC_RELEASE);
                }
                pthread_mutex_unlock(&res_mu);
            }
            if (t) {
                if (getenv("WZM_NO_EXIT")) {
                    void *prev_jb[32]; int prev_active = rt_prot_active;
                    if (prev_active) memcpy(prev_jb, rt_prot_jb, sizeof prev_jb);
                    Ctx saved = *c;
                    /* Snapshot the libgame memory-scope subsystem (its scope-stack pointers live in
                     * [0xe053000, 0xe05d000)). When the protector aborts via longjmp below, any scope the
                     * protector pushed through libgame has its matching pop skipped by the unwind, so the
                     * scope-stack pointers drift; later scope-enters then read garbage cookies (Havok/float
                     * bytes from beyond the array) and crash during mp_frontend_mgl. Restoring this region on
                     * abort undoes exactly the aborted call's scope changes (nothing it did should persist). */
                    enum { SCOPE_OFF = 0xe053000, SCOPE_LEN = 0xa000, STAT_LEN = 0x400, NODETAB_LEN = 0x80 };
                    static int scope_restore = -1; if (scope_restore < 0) scope_restore = getenv("WZM_SCOPE_RESTORE") ? 1 : 0;
                    uint8_t sb[SCOPE_LEN]; uint8_t stat_sb[STAT_LEN]; uint64_t stat_root = 0;
                    uint8_t nodetab_sb[NODETAB_LEN]; static __thread uint8_t node_sb[16][0x6020]; uint64_t node_sv[16] = {0};
                    if (scope_restore) {
                        memcpy(sb, HP(rt_img_base + SCOPE_OFF), SCOPE_LEN);
                        /* The real arena bump pointer and bookkeeping live in the stat-root struct on the heap
                         * (stat_root[0x100] = bump), NOT in the image region above. The protector's calls bump-
                         * allocate from this arena; its longjmp skips their frees, so the arena overflows past its
                         * end into an adjacent read-only Havok mmap -> later scope reads get tagfile bytes. Snapshot
                         * the arena bookkeeping and restore it on abort to undo the protector's net allocations. */
                        stat_root = ld64(rt_img_base + 0x56613a8);
                        if (stat_root > 0x10000 && !IsBadReadPtr((void*)(uintptr_t)stat_root, STAT_LEN)) memcpy(stat_sb, HP(stat_root), STAT_LEN);
                        else stat_root = 0;
                        memcpy(nodetab_sb, HP(rt_img_base + 0xbf3b1d8), NODETAB_LEN);       /* 16 category node pointers */
                        for (int ni = 0; ni < 16; ni++) { uint64_t nd = ld64(rt_img_base + 0xbf3b1d8 + ni * 8);
                            node_sv[ni] = nd;
                            if (nd > 0x10000 && !IsBadReadPtr((void*)(uintptr_t)nd, 0x6020) && !IsBadWritePtr((void*)(uintptr_t)nd, 0x20)) memcpy(node_sb[ni], HP(nd), 0x6020);
                            else node_sv[ni] = 0; }
                    }
                    /* DIAGNOSTIC: which protected fn corrupts the scope cookie? (WZM_SCOPEDIAG) */
                    static int scopediag = -1; if (scopediag < 0) scopediag = getenv("WZM_SCOPEDIAG") ? 1 : 0;
                    uint64_t base_before = 0, ck_before = 0;
                    if (scopediag) { base_before = ld64(rt_img_base + 0xe0568f8);
                        uint64_t pp = ld64(rt_img_base + 0xe053ac0);
                        if (pp > 0x10000 && !IsBadReadPtr((void*)(uintptr_t)pp, 8)) ck_before = ld64(pp); }
                    int prev_idx = rt_prot_idx; uint64_t prev_site = rt_prot_site; int prev_ops = rt_prot_streamops;
                    rt_prot_idx = (int)idx; rt_prot_site = saved.x[30] - rt_img_base; rt_prot_streamops = 0;
                    int jv_ = RT_SETJMP(rt_prot_jb);
                    if (jv_ == 0) {
                        rt_prot_active = 1;
                        rt_call(c, t);
                    } else {
                        *c = saved; c->x[0] = 0; c->v[0] = vzero();
                        if (scope_restore) { memcpy(HP(rt_img_base + SCOPE_OFF), sb, SCOPE_LEN);
                            if (stat_root && !IsBadWritePtr((void*)(uintptr_t)stat_root, STAT_LEN)) memcpy(HP(stat_root), stat_sb, STAT_LEN);
                            memcpy(HP(rt_img_base + 0xbf3b1d8), nodetab_sb, NODETAB_LEN);
                            for (int ni = 0; ni < 16; ni++) if (node_sv[ni] && !IsBadWritePtr((void*)(uintptr_t)node_sv[ni], 0x6020)) memcpy(HP(node_sv[ni]), node_sb[ni], 0x6020); }   /* undo leaked arena allocations */
                        if (jv_ == 2) fprintf(stderr, "[drm] an anti-tamper check faulted -> aborted its call (scope state restored), returning 0 to the engine\n");
                        else fprintf(stderr, "[drm] protector tried to exit -> aborted its call (scope state restored), returning 0 to the engine\n");
                    }
                    if (scopediag) { static int dn = 0; if (dn < 100) {
                        uint64_t base_after = ld64(rt_img_base + 0xe0568f8), ck_after = 0;
                        uint64_t pp = ld64(rt_img_base + 0xe053ac0);
                        if (pp > 0x10000 && !IsBadReadPtr((void*)(uintptr_t)pp, 8)) ck_after = ld64(pp);
                        int bad = (ck_after >= 0x2000000000ull && ck_after <= 0xFFFFFFFFFFFFFFFCull);
                        if (base_after != base_before || ck_before != ck_after || bad) { dn++;
                            fprintf(stderr, "[scopediag] prot#%llu base %#llx->%#llx cookie[ac0] %#llx->%#llx%s\n",
                                (unsigned long long)idx, (unsigned long long)base_before, (unsigned long long)base_after,
                                (unsigned long long)ck_before, (unsigned long long)ck_after, bad ? "  *** BAD ***" : ""); fflush(stderr); } } }
                    if (jv_ != 0 || rt_prot_streamops) { static int n = 0; if (n < 40) { n++;
                        fprintf(stderr, "[loaddiag] wrapped call #%d from %#llx on thread %s: %s, %d zone-stream ops ran inside it\n", rt_prot_idx,
                            (unsigned long long)rt_prot_site, rt_cur_thread_name(), jv_ ? "ABORTED" : "returned", rt_prot_streamops); fflush(stderr); } }
                    rt_prot_idx = prev_idx; rt_prot_site = prev_site; rt_prot_streamops = prev_ops;
                    rt_prot_active = prev_active;
                    if (prev_active) memcpy(rt_prot_jb, prev_jb, sizeof prev_jb);
                    return;
                }
                rt_call(c, t); return;
            }
        }
        int first = idx < 128 && !(said[idx / 32] & (1u << (idx % 32)));
        if (idx < 128) said[idx / 32] |= 1u << (idx % 32);
        if (first || idx >= 128)
            fprintf(stderr, "[enc] protected function #%llu (%s) called through the protector's resolver (0x%llx), lr=0x%llx%s\n",
                    (unsigned long long)idx, PROT_MOD_NAME,
                    (unsigned long long)off, (unsigned long long)(c->x[30] - rt_img_base),
                    getenv("WZM_UNKNOWN_CALL") ? " -> returning 0" : "");
        const char *m = getenv("WZM_UNKNOWN_CALL");
        if (m && !strcmp(m, "skip")) { c->x[0] = 0; c->v[0] = vzero(); return; }
        rt_die("protected function #%llu needs the protector's run-time code, which is not part of the file", (unsigned long long)idx);
    }
    while (__atomic_exchange_n(&lk, 1, __ATOMIC_ACQUIRE)) { }
    for (int i = 0; i < nseen; i++) if (seen[i] == off) fresh = 0;
    if (fresh && nseen < 256) seen[nseen++] = off;
    if (fresh) { FILE *f = fopen("missing_entries.txt", "a"); if (f) { fprintf(f, "%llx\n", (unsigned long long)off); fclose(f); } }
    __atomic_store_n(&lk, 0, __ATOMIC_RELEASE);
    fprintf(stderr, "[rt] call to guest 0x%llx which is not a known function entry (lr=0x%llx)%s\n", (unsigned long long)off,
            (unsigned long long)(c->x[30] - rt_img_base), fresh ? ": recorded in missing_entries.txt for the next build" : "");
    const char *m = getenv("WZM_UNKNOWN_CALL");
    if (m && !strcmp(m, "skip")) { c->x[0] = 0; c->v[0] = vzero(); return; }
    rt_die("call to guest 0x%llx which is not a known function entry", (unsigned long long)off);
}
static void (*mod_find_fn(const Module *m, uint64_t va))(Ctx *) {
    size_t lo = 0, hi = m->ntab;
    while (lo < hi) { size_t mid = (lo + hi) / 2; if (m->tab[mid].va < va) lo = mid + 1; else hi = mid; }
    return lo < m->ntab && m->tab[lo].va == va ? m->tab[lo].fn : NULL;
}
/* diagnostic: describe the caller's module+offset (guest lr), and whether it is the protector (module 1) */
const char *rt_caller_desc(Ctx *c) {
    static __thread char buf[72];
    uint64_t lr = c->x[30];
    if (lr >= rt_img_base && lr < rt_img_base + rt_img_size) { snprintf(buf, sizeof buf, "libgame.so+0x%llx", (unsigned long long)(lr - rt_img_base)); return buf; }
    for (int i = 1; i < RT_MAX_MODS; i++)
        if (mods[i].loaded && lr >= mods[i].base && lr < mods[i].base + mods[i].size) {
            snprintf(buf, sizeof buf, "%s+0x%llx", mods[i].soname, (unsigned long long)(lr - mods[i].base)); return buf;
        }
    snprintf(buf, sizeof buf, "lr=%#llx", (unsigned long long)lr); return buf;
}
int rt_caller_is_protector(Ctx *c) {
    uint64_t lr = c->x[30];
    return mods[1].loaded && lr >= mods[1].base && lr < mods[1].base + mods[1].size;
}
/* diagnostic: print which module/offset the caller (guest lr) is in, so a decision site can be located statically */
void rt_report_caller(Ctx *c, const char *what) {
    uint64_t lr = c->x[30];
    if (lr >= rt_img_base && lr < rt_img_base + rt_img_size)
        fprintf(stderr, "[who] %s called from libgame.so+0x%llx\n", what, (unsigned long long)(lr - rt_img_base));
    else {
        for (int i = 1; i < RT_MAX_MODS; i++)
            if (mods[i].loaded && lr >= mods[i].base && lr < mods[i].base + mods[i].size) {
                fprintf(stderr, "[who] %s called from %s+0x%llx\n", what, mods[i].soname, (unsigned long long)(lr - mods[i].base));
                return;
            }
        fprintf(stderr, "[who] %s called from lr=%#llx (outside known modules)\n", what, (unsigned long long)lr);
    }
}
/* WZM_VERIFY_CALLSETS=1 translation: after a call with a reduced register sync, every register the caller keeps in
 * host locals is compared with the guest state; a difference means the call-set analysis was wrong for that call. */
void rt_callset_bad(Ctx *c, uint64_t at, int reg) {
    static uint64_t seen[256]; static int nseen; static volatile int lk;
    while (__atomic_exchange_n(&lk, 1, __ATOMIC_ACQUIRE)) { }
    int fresh = 1; for (int i = 0; i < nseen; i++) if (seen[i] == (at << 8 | (unsigned)reg)) fresh = 0;
    if (fresh && nseen < 256) seen[nseen++] = at << 8 | (unsigned)reg;
    __atomic_store_n(&lk, 0, __ATOMIC_RELEASE);
    if (!fresh) return;
    fprintf(stderr, "[callset] VIOLATION: the call at 0x%llx changed %s%d (callee outside its call set)\n",
            (unsigned long long)(at - rt_img_base), reg >= 32 ? "v" : "x", reg >= 32 ? reg - 32 : reg);
    fflush(stderr); (void)c;
}
static __thread struct { uint64_t t; void (*fn)(Ctx *); } rt_call_cache[4096];   /* indirect-call targets seen by this thread */
/* [callfast] (2026-12-12): the cache hit is a compare and a jump. With the slow path in the same function the compiler
 * set up its whole frame (8 pushes, 0x88 bytes) before the compare, on every indirect call. */
static __attribute__((noinline)) void rt_call_slow(Ctx *c, uint64_t target, unsigned ci);
void rt_call(Ctx *c, uint64_t target) {
    unsigned ci = (unsigned)(target >> 2 ^ target >> 14) & 4095;
    if (__builtin_expect(rt_call_cache[ci].t == target, 1)) { rt_call_cache[ci].fn(c); return; }
    rt_call_slow(c, target, ci);
}
static __attribute__((noinline)) void rt_call_slow(Ctx *c, uint64_t target, unsigned ci) {
    if (target >= rt_img_base && target < rt_img_base + rt_img_size) {
        void (*fn)(Ctx *) = rt_find_fn(target - rt_img_base);
        if (fn) { rt_call_cache[ci].t = target; rt_call_cache[ci].fn = fn; fn(c); return; }
        rt_missing_entry(c, target);
        return;
    }
    for (int i = 1; i < RT_MAX_MODS; i++) {
        const Module *m = &mods[i];
        if (m->loaded && target >= m->base && target < m->base + m->size) {
            void (*fn)(Ctx *) = mod_find_fn(m, target - m->base);
            if (fn) { rt_call_cache[ci].t = target; rt_call_cache[ci].fn = fn; fn(c); return; }
            /* as for libgame.so: remember the address for the next build ("m<N> <hex>" in missing_entries.txt) */
            static uint64_t seen_m[256]; static int nseen_m; static volatile int lk_m; int fresh = 1;
            uint64_t off = target - m->base, key = ((uint64_t)i << 56) | off;
            while (__atomic_exchange_n(&lk_m, 1, __ATOMIC_ACQUIRE)) { }
            for (int k = 0; k < nseen_m; k++) if (seen_m[k] == key) fresh = 0;
            if (fresh && nseen_m < 256) seen_m[nseen_m++] = key;
            if (fresh) { FILE *f = fopen("missing_entries.txt", "a"); if (f) { fprintf(f, "m%d %llx\n", i, (unsigned long long)off); fclose(f); } }
            __atomic_store_n(&lk_m, 0, __ATOMIC_RELEASE);
            fprintf(stderr, "[rt] call into %s at +0x%llx, which is not a known function entry (lr=%#llx)%s\n", m->soname,
                    (unsigned long long)off, (unsigned long long)c->x[30], fresh ? ": recorded in missing_entries.txt for the next build" : "");
            const char *mm = getenv("WZM_UNKNOWN_CALL");
            if (mm && !strcmp(mm, "skip")) { c->x[0] = 0; c->v[0] = vzero(); return; }
            rt_die("call into %s at +0x%llx: not a function entry", m->soname, (unsigned long long)off);
        }
    }
    uint64_t ta = (uint64_t)(uintptr_t)rt_thunk_area;
    if (target >= ta && target < ta + sizeof rt_thunk_area) {
        size_t i = (target - ta) / 4;
        if ((target - ta) % 4 == 0 && i < (size_t)__atomic_load_n(&rt_thunk_n, __ATOMIC_ACQUIRE)) {
            rt_cur_thunk = rt_thunk_name[i]; rt_cur_user = rt_thunk_user[i];
            /* WZM_PROT_TRACE: log every import call the protector (libzgslppm) makes -- name, args, result, call site */
            static int pt = -1; if (pt < 0) pt = getenv("WZM_PROT_TRACE") ? 1 : 0;
            static volatile int ptn = 0;
            if (pt && ptn < 6000 && mods[1].loaded && c->x[30] >= mods[1].base && c->x[30] < mods[1].base + mods[1].size) {
                uint64_t a0 = c->x[0], a1 = c->x[1], a2 = c->x[2], lr = c->x[30] - mods[1].base;
                const char *nm = rt_thunk_name[i] ? rt_thunk_name[i] : "?";
                rt_thunk_fn[i](c);
                if (ptn < 6000) { ptn++;
                    char sa[48] = ""; if (a0 > 0x10000 && (!strcmp(nm, "strcmp") || !strncmp(nm, "str", 3) || strstr(nm, "open") || !strcmp(nm, "stat") || !strcmp(nm, "access") || !strcmp(nm, "dlsym") || !strcmp(nm, "__system_property_get") || !strcmp(nm, "getenv")) && !IsBadReadPtr((void *)(uintptr_t)a0, 1)) { snprintf(sa, sizeof sa, " \"%.40s\"", (const char *)(uintptr_t)a0); }
                    fprintf(stderr, "[ptrace] %s(%#llx,%#llx,%#llx)%s -> %#llx  @+%#llx %s\n", nm, (unsigned long long)a0, (unsigned long long)a1,
                            (unsigned long long)a2, sa, (unsigned long long)c->x[0], (unsigned long long)lr, rt_cur_thread_name()); }
                return;
            }
            if (rt_imp_prof_on) { int64_t t0 = rt_now_ns(); rt_thunk_fn[i](c); int64_t dt = rt_now_ns() - t0;
                __atomic_add_fetch(&rt_imp_ns[i], dt, __ATOMIC_RELAXED); __atomic_add_fetch(&rt_imp_calls[i], 1, __ATOMIC_RELAXED); return; }
            rt_thunk_fn[i](c); return;
        }
    }
    rt_unknown_call(c, target);
}

/* ---------------- ELF loader ---------------- */

/* data imports (objects, not functions) are resolved by this hook */
uint64_t (*rt_resolve_data_import)(const char *name) = NULL;
static void missing_import(Ctx *c);
static const char *rt_missing_names[4096]; static int rt_missing_n;


static uint64_t module_export(const Module *m, const char *name) {
    if (!m->loaded || !m->symtab) return 0;
    for (uint32_t i = 0; i < m->nsyms; i++)
        if (m->symtab[i].st_shndx != 0 && m->symtab[i].st_value && !strcmp(m->strtab + m->symtab[i].st_name, name)) return m->base + m->symtab[i].st_value;
    return 0;
}
uint64_t rt_find_export(const char *name) { return module_export(&mods[0], name); }
/* a symbol defined by any loaded module (libgame first), as the dynamic linker would find it */
uint64_t rt_any_export(const char *name) {
    for (int i = 0; i < RT_MAX_MODS; i++) { uint64_t v = module_export(&mods[i], name); if (v) return v; }
    return 0;
}
int rt_module_id(const char *soname) {
    const char *b = strrchr(soname, '/'); b = b ? b + 1 : soname;
    for (int i = 0; i < RT_MAX_MODS && mod_sonames[i]; i++) if (!strcmp(b, mod_sonames[i])) return i;
    return -1;
}
int rt_module_loaded(int id) { return id >= 0 && id < RT_MAX_MODS && mods[id].loaded; }
int rt_module_info(int id, uint64_t *base, uint64_t *size, const char **soname) {
    if (id < 0 || id >= RT_MAX_MODS || !mods[id].loaded) return 0;
    if (base) *base = mods[id].base; if (size) *size = mods[id].size; if (soname) *soname = mods[id].soname;
    return 1;
}
uint64_t rt_module_export(int id, const char *name) { return id >= 0 && id < RT_MAX_MODS ? module_export(&mods[id], name) : 0; }

/* number of dynamic symbols from DT_GNU_HASH (libraries without DT_HASH) */
static uint32_t gnu_hash_nsyms(const uint32_t *gh) {
    uint32_t nbuckets = gh[0], symoffset = gh[1], bloom_size = gh[2];
    const uint32_t *buckets = gh + 4 + bloom_size * 2, *chain = buckets + nbuckets;
    uint32_t last = 0;
    for (uint32_t i = 0; i < nbuckets; i++) if (buckets[i] > last) last = buckets[i];
    if (last < symoffset) return symoffset;
    while (!(chain[last - symoffset] & 1)) last++;
    return last + 1;
}

static uint64_t load_module(int id, const char *path, uint64_t *init_array, size_t *init_count, size_t init_max) {
    Module *m = &mods[id];
    FILE *f = fopen(path, "rb");
    if (!f) rt_die("cannot open %s", path);
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *file = malloc((size_t)n);
    if (fread(file, 1, (size_t)n, f) != (size_t)n) rt_die("read %s", path);
    fclose(f);
    if (memcmp(file, "\x7f" "ELF", 4) || file[4] != 2 || *(uint16_t *)(file + 0x12) != 183) rt_die("%s: not an AArch64 ELF64", path);
    uint64_t phoff = *(uint64_t *)(file + 0x20); uint16_t phnum = *(uint16_t *)(file + 0x38);
    Phdr *ph = (Phdr *)(file + phoff);
    uint64_t lo = ~0ull, hi = 0;
    for (int i = 0; i < phnum; i++) if (ph[i].p_type == 1) {
        if (ph[i].p_vaddr < lo) lo = ph[i].p_vaddr;
        if (ph[i].p_vaddr + ph[i].p_memsz > hi) hi = ph[i].p_vaddr + ph[i].p_memsz;
    }
    if (lo != 0) rt_die("%s: image does not start at vaddr 0", path);
    uint64_t size = (hi + 0xffff) & ~0xffffull;
#ifdef _WIN32
    uint8_t *base = VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    uint8_t *base = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) base = NULL;
#endif
    if (!base) rt_die("cannot reserve %llu bytes for %s", (unsigned long long)size, path);
    m->soname = mod_sonames[id]; m->base = (uint64_t)(uintptr_t)base; m->size = size; rt_mod_base[id] = m->base;
    if (id == 0) { rt_img_base = m->base; rt_img_size = size; rt_text_end = hi; }  /* past the last loaded byte */
    if (id == 1) { m->tab = rt_fn_table_m1; m->ntab = &rt_fn_count_m1 ? rt_fn_count_m1 : 0; }
    if (id == 2) { m->tab = rt_fn_table_m2; m->ntab = &rt_fn_count_m2 ? rt_fn_count_m2 : 0; }
    if (id == 3) { m->tab = rt_fn_table_m3; m->ntab = &rt_fn_count_m3 ? rt_fn_count_m3 : 0; }
    Dyn *dyn = NULL;
    for (int i = 0; i < phnum; i++) {
        if (ph[i].p_type == 1) memcpy(base + ph[i].p_vaddr, file + ph[i].p_offset, ph[i].p_filesz);
        if (ph[i].p_type == 2) dyn = (Dyn *)(base + ph[i].p_vaddr);
    }
    Rela *rela = NULL, *jmprel = NULL; uint64_t relasz = 0, pltrelsz = 0; Sym *symtab = NULL; const char *strtab = NULL;
    uint64_t init_arr = 0, init_arrsz = 0; uint32_t nsyms = 0; const uint32_t *gnuhash = NULL;
    for (Dyn *d = dyn; d && d->d_tag; d++) {
        switch (d->d_tag) {
        case 7: rela = (Rela *)(base + d->d_val); break;      /* DT_RELA */
        case 8: relasz = d->d_val; break;                      /* DT_RELASZ */
        case 23: jmprel = (Rela *)(base + d->d_val); break;    /* DT_JMPREL */
        case 2: pltrelsz = d->d_val; break;                    /* DT_PLTRELSZ */
        case 6: symtab = (Sym *)(base + d->d_val); break;      /* DT_SYMTAB */
        case 5: strtab = (const char *)(base + d->d_val); break; /* DT_STRTAB */
        case 25: init_arr = d->d_val; break;                   /* DT_INIT_ARRAY */
        case 27: init_arrsz = d->d_val; break;                 /* DT_INIT_ARRAYSZ */
        case 4: nsyms = ((uint32_t *)(base + d->d_val))[1]; break;   /* DT_HASH: nchain = number of symbols */
        case 0x6ffffef5: gnuhash = (const uint32_t *)(base + d->d_val); break;   /* DT_GNU_HASH */
        }
    }
    if (!nsyms && gnuhash) nsyms = gnu_hash_nsyms(gnuhash);
    m->symtab = symtab; m->strtab = strtab; m->nsyms = nsyms;
    m->loaded = 1;      /* its own exports are visible from here on (self references) */
    for (int pass = 0; pass < 2; pass++) {
        Rela *r = pass ? jmprel : rela; uint64_t cnt = (pass ? pltrelsz : relasz) / sizeof(Rela);
        for (uint64_t i = 0; r && i < cnt; i++) {
            uint32_t type = (uint32_t)r[i].r_info, si = (uint32_t)(r[i].r_info >> 32);
            uint64_t *where = (uint64_t *)(base + r[i].r_offset);
            if (type == 1027) { *where = m->base + (uint64_t)r[i].r_addend; continue; }          /* RELATIVE */
            if (type == 257 || type == 1025 || type == 1026) {                                    /* ABS64 GLOB_DAT JUMP_SLOT */
                Sym *sy = &symtab[si]; const char *name = strtab + sy->st_name; uint64_t val = 0;
                if (sy->st_shndx != 0) val = m->base + sy->st_value;
                else if ((val = rt_any_export(name)) != 0) { }                                     /* defined by another loaded module (e.g. libc++_shared.so) */
                else if ((sy->st_info & 0xf) == 1 /* OBJECT */ ) {
                    val = rt_resolve_data_import ? rt_resolve_data_import(name) : 0;
                    if (!val) { fprintf(stderr, "[rt] warning: %s: unresolved data import %s\n", mod_sonames[id], name); }
                } else {
                    void (*fn)(Ctx *) = rt_lookup_import(name);
                    if (!fn && (sy->st_info >> 4) == 2) val = 0;              /* weak import with no host implementation: absent */
                    else {
                        if (!fn) { fn = missing_import; if (rt_missing_n < 4096) rt_missing_names[rt_missing_n++] = name; }
                        val = rt_register_thunk(name, fn);
                    }
                }
                *where = val + (type == 1026 ? 0 : (uint64_t)r[i].r_addend);
                continue;
            }
            if (type == 0) continue;
            rt_die("%s: unsupported relocation type %u at 0x%llx", mod_sonames[id], type, (unsigned long long)r[i].r_offset);
        }
    }
    size_t k = 0;
    for (uint64_t i = 0; init_arr && i < init_arrsz / 8 && k < 256; i++) {
        uint64_t p = *(uint64_t *)(base + init_arr + i * 8);
        if (p != 0 && p != ~0ull) m->init[k++] = p;
    }
    m->ninit = k;
    if (init_array && init_count) {
        size_t j = 0;
        for (uint64_t i = 0; init_arr && i < init_arrsz / 8 && j < init_max; i++) {
            uint64_t p = *(uint64_t *)(base + init_arr + i * 8);
            if (p != 0 && p != ~0ull) init_array[j++] = p;
        }
        *init_count = j;
    }
    free(file);
    if (id) fprintf(stderr, "[rt] loaded %s at %#llx (%llu bytes, %zu functions, %u symbols, %zu initialisers)\n", mod_sonames[id],
                    (unsigned long long)m->base, (unsigned long long)size, m->ntab, nsyms, m->ninit);
    { extern void rt_write_procmaps(void); rt_write_procmaps(); }   /* refresh /proc/self/maps so it lists this lib too */
    return m->base;
}
uint64_t rt_load_image(const char *path, uint64_t *init_array, size_t *init_count, size_t init_max) {
    return load_module(0, path, init_array, init_count, init_max);
}
/* Load an extra library (as the dynamic linker would for dlopen / System.loadLibrary) and run its initialisers
 * on the calling context. Returns its base, or 0 if it is not one of the translated modules or its file is missing. */
uint64_t rt_load_extra(Ctx *c, const char *soname) {
    int id = rt_module_id(soname);
    if (id <= 0) return 0;
    if (mods[id].loaded) return mods[id].base;
    const void *has_tab = (id == 1 ? (const void *)rt_fn_table_m1 : id == 2 ? (const void *)rt_fn_table_m2 : (const void *)rt_fn_table_m3);
    if (!has_tab) {
        fprintf(stderr, "[rt] %s was not translated into this build\n", mod_sonames[id]); return 0;
    }
    char path[1024]; snprintf(path, sizeof path, "%s", mod_sonames[id]);
    FILE *t = fopen(path, "rb"); if (!t) { fprintf(stderr, "[rt] %s not found next to wzm.exe\n", path); return 0; } fclose(t);
    load_module(id, path, NULL, NULL, 0);
    Module *m = &mods[id];
    uint64_t save_lr = c->x[30], save_x0 = c->x[0], save_x1 = c->x[1], save_x2 = c->x[2];
    for (size_t i = 0; i < m->ninit; i++) {
        c->x[0] = 0; c->x[1] = 0; c->x[2] = 0; c->x[30] = 0;
        rt_call(c, m->init[i]);
    }
    c->x[30] = save_lr; c->x[0] = save_x0; c->x[1] = save_x1; c->x[2] = save_x2;
    return m->base;
}

static void missing_import(Ctx *c) {
    rt_die("import '%s' (called through a pointer) has no host implementation yet (lr=0x%llx)", rt_cur_thunk ? rt_cur_thunk : "?",
           (unsigned long long)(c->x[30] - rt_img_base));
}
void rt_import_missing(Ctx *c, const char *name) {
    rt_die("import '%s' has no host implementation yet (called from guest 0x%llx)", name, (unsigned long long)(c->x[30] - rt_img_base));
}

/* ---------------- system registers / syscalls ---------------- */
uint64_t rt_mrs(Ctx *c, const char *reg) {
    if (!strcmp(reg, "FPCR")) return c->fpcr;
    if (!strcmp(reg, "FPSR")) return c->fpsr;
    if (!strcmp(reg, "CNTFRQ_EL0")) return 1000000000ull;
    if (!strcmp(reg, "CNTVCT_EL0")) {
#ifdef _WIN32
        LARGE_INTEGER q, fr; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&fr);
        return (uint64_t)((double)q.QuadPart * 1e9 / (double)fr.QuadPart);
#else
        struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
    }
    if (!strcmp(reg, "MIDR_EL1")) return 0x410fd080ull; /* Cortex-A72 */
    if (!strcmp(reg, "DCZID_EL0")) return 4;            /* 64-byte DC ZVA */
    if (!strcmp(reg, "CTR_EL0")) return 0x8444c004ull;
    rt_die("mrs of unsupported system register %s", reg);
    return 0;
}
void rt_msr(Ctx *c, const char *reg, uint64_t v) {
    if (!strcmp(reg, "FPCR")) { c->fpcr = (uint32_t)v; return; }
    if (!strcmp(reg, "FPSR")) { c->fpsr = (uint32_t)v; return; }
    rt_die("msr to unsupported system register %s", reg);
}
void (*rt_syscall_hook)(Ctx *c, uint64_t at) = NULL;
void rt_svc(Ctx *c, uint64_t at) {
    if (rt_syscall_hook) { rt_syscall_hook(c, at); return; }
    rt_die("guest syscall %llu at 0x%llx (no syscall layer installed)", (unsigned long long)c->x[8], (unsigned long long)(at - rt_img_base));
}

/* ---------------- FP estimates (Arm ARM FPRecipEstimate / FPRSqrtEstimate) ---------------- */
static uint64_t recip_est_calc(uint64_t a) { a = a * 2 + 1; uint64_t b = (1ull << 19) / a; return (b + 1) / 2; }
static uint64_t rsqrt_est_calc(uint64_t a) {
    if (a < 256) a = a * 2 + 1; else { a = (a >> 1) << 1; a = (a + 1) * 2; }
    uint64_t b = 512; while (a * (b + 1) * (b + 1) < (1ull << 28)) b++;   /* up to ~500 steps: never at run time */
    return (b + 1) / 2;
}
/* The estimates depend only on a 9-bit input (recip 256..511, rsqrt 128..511): tables built once at start-up from
 * the reference definitions above, so results are bit-identical. FRSQRTE emulation was ~11 % of the main thread
 * and both job workers in a match (the linear search above ran on every instruction). */
static uint16_t rsqrt_tab[512], recip_tab[512];
__attribute__((constructor)) static void fp_est_tables(void) {
    for (uint64_t a = 128; a < 512; a++) rsqrt_tab[a] = (uint16_t)rsqrt_est_calc(a);
    for (uint64_t a = 256; a < 512; a++) recip_tab[a] = (uint16_t)recip_est_calc(a);
}
static inline uint64_t recip_est(uint64_t a) { return recip_tab[a & 511]; }
static inline uint64_t rsqrt_est(uint64_t a) { return rsqrt_tab[a & 511]; }
/* generic over N=32/64: E exponent bits, F fraction bits */
static uint64_t recpe_bits(uint64_t op, int N) {
    int E = N == 32 ? 8 : 11, F = N == 32 ? 23 : 52;
    uint64_t sign = op >> (N - 1), expmax = (1ull << E) - 1;
    int64_t exp = (int64_t)((op >> F) & expmax); uint64_t frac = op & ((1ull << F) - 1);
    if (exp == (int64_t)expmax && frac) return op | (1ull << (F - 1));                     /* NaN -> quiet */
    if (exp == (int64_t)expmax) return sign << (N - 1);                                    /* inf -> 0 */
    if (exp == 0 && frac == 0) return (sign << (N - 1)) | (expmax << F);                   /* 0 -> inf */
    uint64_t fr52 = frac << (52 - F);
    /* tiny: |x| < 2^-(bias+1)  -> overflow to inf (round to nearest) */
    if (exp == 0 && (fr52 >> 50) == 0) return (sign << (N - 1)) | (expmax << F);
    if (exp == 0) {
        if (!((fr52 >> 51) & 1)) { exp = -1; fr52 = (fr52 & ((1ull << 50) - 1)) << 2; }
        else { fr52 = (fr52 & ((1ull << 51) - 1)) << 1; }
    }
    uint64_t scaled = (1ull << 8) | ((fr52 >> 44) & 0xff);
    int64_t rexp = (N == 32 ? 253 : 2045) - exp;
    uint64_t est = recip_est(scaled);
    uint64_t rf = (est & 0xff) << 44;
    if (rexp == 0) rf = (1ull << 51) | (rf >> 1);
    else if (rexp == -1) { rf = (1ull << 50) | (rf >> 2); rexp = 0; }
    return (sign << (N - 1)) | ((uint64_t)rexp << F) | (rf >> (52 - F));
}
static uint64_t rsqrte_bits(uint64_t op, int N) {
    int E = N == 32 ? 8 : 11, F = N == 32 ? 23 : 52;
    uint64_t sign = op >> (N - 1), expmax = (1ull << E) - 1;
    int64_t exp = (int64_t)((op >> F) & expmax); uint64_t frac = op & ((1ull << F) - 1);
    if (exp == (int64_t)expmax && frac) return op | (1ull << (F - 1));
    if (exp == 0 && frac == 0) return (sign << (N - 1)) | (expmax << F);
    if (sign) return N == 32 ? 0x7fc00000ull : 0x7ff8000000000000ull;
    if (exp == (int64_t)expmax) return 0;
    uint64_t fr52 = frac << (52 - F);
    if (exp == 0) {
        while (!((fr52 >> 51) & 1)) { fr52 = (fr52 << 1) & ((1ull << 52) - 1); exp--; }
        fr52 = (fr52 << 1) & ((1ull << 52) - 1);
    }
    uint64_t scaled = (exp & 1) == 0 ? ((1ull << 8) | ((fr52 >> 44) & 0xff)) : ((1ull << 7) | ((fr52 >> 45) & 0x7f));
    int64_t num = (N == 32 ? 380 : 3068) - exp;
    int64_t rexp = num >= 0 ? num / 2 : -((-num + 1) / 2);
    uint64_t est = rsqrt_est(scaled);
    return ((uint64_t)rexp << F) | (((est & 0xff) << 44) >> (52 - F));
}
float frecpe_f(float x) { return u2f((uint32_t)recpe_bits(f2u(x), 32)); }
double frecpe_d(double x) { return u2d(recpe_bits(d2u(x), 64)); }
float frsqrte_f(float x) { return u2f((uint32_t)rsqrte_bits(f2u(x), 32)); }
double frsqrte_d(double x) { return u2d(rsqrte_bits(d2u(x), 64)); }

/* ---------------- crypto ---------------- */
static const uint8_t SBOX[256] = {
0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16};
static uint8_t INV_SBOX[256]; static int inv_ready;
static uint8_t xt(uint8_t x) { return (uint8_t)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }
static uint8_t gmul(uint8_t a, uint8_t b) { uint8_t r = 0; while (b) { if (b & 1) r ^= a; a = xt(a); b >>= 1; } return r; }
void aes_sub_shift(V128 *s, int inv) {
    if (!inv_ready) { for (int i = 0; i < 256; i++) INV_SBOX[SBOX[i]] = (uint8_t)i; inv_ready = 1; }
    uint8_t o[16];
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) {
        if (!inv) o[r + 4 * c] = SBOX[s->b[r + 4 * ((c + r) % 4)]];
        else o[r + 4 * c] = INV_SBOX[s->b[r + 4 * ((c - r + 4) % 4)]];
    }
    memcpy(s->b, o, 16);
}
void aes_mix(V128 *s, int inv) {
    for (int c = 0; c < 4; c++) {
        uint8_t *p = &s->b[4 * c], a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
        if (!inv) {
            p[0] = gmul(a0, 2) ^ gmul(a1, 3) ^ a2 ^ a3; p[1] = a0 ^ gmul(a1, 2) ^ gmul(a2, 3) ^ a3;
            p[2] = a0 ^ a1 ^ gmul(a2, 2) ^ gmul(a3, 3); p[3] = gmul(a0, 3) ^ a1 ^ a2 ^ gmul(a3, 2);
        } else {
            p[0] = gmul(a0, 14) ^ gmul(a1, 11) ^ gmul(a2, 13) ^ gmul(a3, 9); p[1] = gmul(a0, 9) ^ gmul(a1, 14) ^ gmul(a2, 11) ^ gmul(a3, 13);
            p[2] = gmul(a0, 13) ^ gmul(a1, 9) ^ gmul(a2, 14) ^ gmul(a3, 11); p[3] = gmul(a0, 11) ^ gmul(a1, 13) ^ gmul(a2, 9) ^ gmul(a3, 14);
        }
    }
}
static uint32_t r32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static uint32_t l32(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
static uint64_t r64(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }
V128 sha256h(V128 X, V128 Y, V128 W, int part2) {
    for (int e = 0; e < 4; e++) {
        uint32_t chs = ((Y.s[1] ^ Y.s[2]) & Y.s[0]) ^ Y.s[2];
        uint32_t maj = (X.s[0] & X.s[1]) | ((X.s[0] | X.s[1]) & X.s[2]);
        uint32_t t = Y.s[3] + (r32(Y.s[0], 6) ^ r32(Y.s[0], 11) ^ r32(Y.s[0], 25)) + chs + W.s[e];
        X.s[3] = t + X.s[3];
        Y.s[3] = t + (r32(X.s[0], 2) ^ r32(X.s[0], 13) ^ r32(X.s[0], 22)) + maj;
        /* <Y, X> = ROL(Y:X, 32) */
        uint32_t ytop = Y.s[3], xtop = X.s[3];
        X.s[3] = X.s[2]; X.s[2] = X.s[1]; X.s[1] = X.s[0]; X.s[0] = ytop;
        Y.s[3] = Y.s[2]; Y.s[2] = Y.s[1]; Y.s[1] = Y.s[0]; Y.s[0] = xtop;
    }
    return part2 ? Y : X;
}
V128 sha256su0(V128 d, V128 n) {
    uint32_t T[4] = { d.s[1], d.s[2], d.s[3], n.s[0] }; V128 r;
    for (int e = 0; e < 4; e++) r.s[e] = (r32(T[e], 7) ^ r32(T[e], 18) ^ (T[e] >> 3)) + d.s[e];
    return r;
}
V128 sha256su1(V128 d, V128 n, V128 m) {
    uint32_t T0[4] = { n.s[1], n.s[2], n.s[3], m.s[0] }; V128 r;
    for (int e = 0; e < 2; e++) { uint32_t x = m.s[2 + e]; r.s[e] = (r32(x, 17) ^ r32(x, 19) ^ (x >> 10)) + d.s[e] + T0[e]; }
    for (int e = 2; e < 4; e++) { uint32_t x = r.s[e - 2]; r.s[e] = (r32(x, 17) ^ r32(x, 19) ^ (x >> 10)) + d.s[e] + T0[e]; }
    return r;
}
V128 sha1op(V128 X, uint32_t Y, V128 W, int op) {
    for (int e = 0; e < 4; e++) {
        uint32_t x = X.s[1], y = X.s[2], z = X.s[3], t;
        if (op == 0) t = ((y ^ z) & x) ^ z; else if (op == 1) t = x ^ y ^ z; else t = (x & y) | ((x | y) & z);
        Y = Y + l32(X.s[0], 5) + t + W.s[e];
        X.s[1] = l32(X.s[1], 30);
        /* <Y, X> = ROL(Y:X, 32) on 160 bits */
        uint32_t top = X.s[3];
        X.s[3] = X.s[2]; X.s[2] = X.s[1]; X.s[1] = X.s[0]; X.s[0] = Y; Y = top;
    }
    return X;
}
V128 sha1su0(V128 d, V128 n, V128 m) { V128 r; r.d[0] = d.d[1]; r.d[1] = n.d[0]; r.q ^= d.q ^ m.q; return r; }
V128 sha1su1(V128 d, V128 n) {
    V128 T; T.q = d.q ^ (n.q >> 32); V128 r;
    r.s[0] = l32(T.s[0], 1); r.s[1] = l32(T.s[1], 1); r.s[2] = l32(T.s[2], 1); r.s[3] = l32(T.s[3], 1) ^ l32(T.s[0], 2);
    return r;
}
V128 sha512h(V128 W, V128 X, V128 Y) {
    V128 v; uint64_t s1 = r64(Y.d[1], 14) ^ r64(Y.d[1], 18) ^ r64(Y.d[1], 41);
    v.d[1] = (Y.d[1] & X.d[0]) ^ (~Y.d[1] & X.d[1]);
    v.d[1] = v.d[1] + s1 + W.d[1];
    uint64_t tmp = v.d[1] + Y.d[0];
    s1 = r64(tmp, 14) ^ r64(tmp, 18) ^ r64(tmp, 41);
    v.d[0] = (tmp & Y.d[1]) ^ (~tmp & X.d[0]);
    v.d[0] = v.d[0] + s1 + W.d[0];
    return v;
}
V128 sha512h2(V128 W, V128 X, V128 Y) {
    V128 v; uint64_t s0 = r64(Y.d[0], 28) ^ r64(Y.d[0], 34) ^ r64(Y.d[0], 39);
    v.d[1] = (X.d[0] & Y.d[1]) ^ (X.d[0] & Y.d[0]) ^ (Y.d[1] & Y.d[0]);
    v.d[1] = v.d[1] + s0 + W.d[1];
    s0 = r64(v.d[1], 28) ^ r64(v.d[1], 34) ^ r64(v.d[1], 39);
    v.d[0] = (v.d[1] & Y.d[0]) ^ (v.d[1] & Y.d[1]) ^ (Y.d[1] & Y.d[0]);
    v.d[0] = v.d[0] + s0 + W.d[0];
    return v;
}
V128 sha512su0(V128 W, V128 X) {
    V128 v; uint64_t s = r64(W.d[1], 1) ^ r64(W.d[1], 8) ^ (W.d[1] >> 7); v.d[0] = W.d[0] + s;
    s = r64(X.d[0], 1) ^ r64(X.d[0], 8) ^ (X.d[0] >> 7); v.d[1] = W.d[1] + s; return v;
}
V128 sha512su1(V128 W, V128 X, V128 Y) {
    V128 v; uint64_t s = r64(X.d[1], 19) ^ r64(X.d[1], 61) ^ (X.d[1] >> 6); v.d[1] = W.d[1] + s + Y.d[1];
    s = r64(X.d[0], 19) ^ r64(X.d[0], 61) ^ (X.d[0] >> 6); v.d[0] = W.d[0] + s + Y.d[0]; return v;
}
uint64_t pmull64(uint64_t a, uint64_t b, uint64_t *hi) {
    u128 r = 0; for (int i = 0; i < 64; i++) if (b >> i & 1) r ^= (u128)a << i;
    *hi = (uint64_t)(r >> 64); return (uint64_t)r;
}
uint32_t crc32_upd(uint32_t crc, uint64_t v, unsigned bytes, int castagnoli) {
    uint32_t poly = castagnoli ? 0x82F63B78u : 0xEDB88320u;
    for (unsigned i = 0; i < bytes; i++) {
        crc ^= (uint8_t)(v >> (8 * i));
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ ((crc & 1) ? poly : 0);
    }
    return crc;
}

/* ---------------- per-thread guest state ---------------- */
#define GUEST_STACK (8u << 20)
#define TLS_SIZE 0x10000

/* ---------------- guest thread registry (for status reports) ---------------- */
typedef struct { Ctx *volatile c; const char *volatile wait; volatile uint64_t wait_lr; char name[32]; int id; void *stack, *tls, *hthread; uint64_t cpu_prev; } RtThread;
#define RT_MAX_THREADS 1024
static RtThread rt_threads[RT_MAX_THREADS]; static int rt_nthreads;
static volatile long rt_threads_lk;   /* guards slot allocation / release */
static __thread RtThread *rt_me;
void rt_wait_begin(Ctx *c, const char *what) { if (rt_me) { rt_me->wait_lr = c->x[30]; rt_me->wait = what; } }
void rt_wait_end(void) { if (rt_me) rt_me->wait = NULL; }
const char *rt_cur_thread_name(void) { return rt_me ? rt_me->name : "?"; }
void rt_set_thread_name(const char *name) {
    if (rt_me && name) { snprintf(rt_me->name, sizeof rt_me->name, "%s", name); extern void rt_write_proctask(void); rt_write_proctask(); }
#ifdef _WIN32
    /* [svprio] the game's server thread ("Server": bots, scripts, snapshots) above the render / job threads, so a busy CPU
     * delays the snapshots less (late server frames = "feels like high ping"). The game's own setpriority /
     * pthread_setschedparam calls are no-ops here. [perf] server_priority: 0 off (default; not shown to help yet: the server kept 50 ms frames on the dev PC), 1 above
     * normal, 2 highest. */
    if (name && !strcmp(name, "Server")) {
        extern const char *rt_setting(const char *, const char *, const char *);
        const char *v = rt_setting("perf", "server_priority", "0"); int lv = v ? atoi(v) : 0;
        if (lv > 0) { BOOL ok = SetThreadPriority(GetCurrentThread(), lv >= 2 ? THREAD_PRIORITY_HIGHEST : THREAD_PRIORITY_ABOVE_NORMAL);
            fprintf(stderr, "[perf] server thread priority %s%s\n", lv >= 2 ? "highest" : "above normal", ok ? "" : " (failed)"); fflush(stderr); }
    }
#endif
}
/* Linux thread ids: the process's first thread has tid == pid (4242); the others follow it. Used by gettid() and
 * by the /proc/self/task listing so both agree, as on a real device. */
int rt_cur_thread_tid(void) { return rt_me ? 4242 + rt_me->id : 0; }
int rt_thread_info(int i, int *tid, const char **name) {
    int n = __atomic_load_n(&rt_nthreads, __ATOMIC_ACQUIRE); if (n > RT_MAX_THREADS) n = RT_MAX_THREADS;
    if (i < 0 || i >= n || !rt_threads[i].c) return 0;
    if (tid) *tid = 4242 + rt_threads[i].id; if (name) *name = rt_threads[i].name; return 1;
}
void rt_dump_threads(void) {
    int n = __atomic_load_n(&rt_nthreads, __ATOMIC_ACQUIRE); if (n > RT_MAX_THREADS) n = RT_MAX_THREADS;
    fprintf(stderr, "[threads] %d guest threads:\n", n);
    for (int i = 0; i < n; i++) {
        RtThread *t = &rt_threads[i]; const char *w = t->wait; if (!t->c) continue;
        if (w) {
            /* guest call chain from the frame-pointer records (x29 -> {prev x29, lr}): who is waiting, and why */
            char chain[400]; int o = 0; uint64_t fp = t->c ? t->c->x[29] : 0;
            for (int k = 0; k < 10 && fp && !(fp & 7); k++) {
#ifdef _WIN32
                if (IsBadReadPtr((void *)(uintptr_t)fp, 16)) break;
#endif
                uint64_t lr = ((uint64_t *)(uintptr_t)fp)[1], nfp = ((uint64_t *)(uintptr_t)fp)[0];
                if (lr >= rt_img_base && lr < rt_img_base + rt_img_size) o += snprintf(chain + o, sizeof chain - o, " <- 0x%llx", (unsigned long long)(lr - rt_img_base));
                if (nfp <= fp) break; fp = nfp;
            }
            chain[o] = 0;
            fprintf(stderr, "[threads]   #%d %-16s waiting in %s (called from 0x%llx)%s\n", t->id, t->name[0] ? t->name : "?", w,
                       (unsigned long long)(t->wait_lr - rt_img_base), chain);
        }
        else fprintf(stderr, "[threads]   #%d %-16s running guest code\n", t->id, t->name[0] ? t->name : "?");
    }
}
/* Sampling profiler for busy threads: the recompiled code stores the return address (x30) into the
 * context at every call, so sampling c->x[30] from another thread shows where a thread keeps calling. */
static int cmp_u64(const void *a, const void *b) { uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return x < y ? -1 : x > y; }
/* Sampling profiler. Windows: every guest thread is suspended briefly and its host instruction pointer read; hot spots
 * are printed as offsets into wzm.exe ("wzm+0x..."), which tools/symbolize.py maps to recompiled functions (f_<guest
 * address>) with the link map. Also each thread's CPU use over the sample window (is the work really spread over cores?).
 * Elsewhere: the guest return address (x30) is sampled instead. */
#ifdef _WIN32
/* "ntdll.dll!NtCreateFile+0x14" for an address in a system DLL: module from the address, nearest export below it */
static void host_symbol(uint64_t a, char *out, size_t n) {
    HMODULE m = NULL;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(uintptr_t)a, &m) || !m) {
        snprintf(out, n, "%#llx", (unsigned long long)a); return; }
    char path[MAX_PATH]; GetModuleFileNameA(m, path, sizeof path); const char *bn = strrchr(path, '\\'); bn = bn ? bn + 1 : path;
    uint8_t *b = (uint8_t *)m; uint32_t rva = (uint32_t)(a - (uint64_t)(uintptr_t)m), best = 0; const char *bname = NULL;
    IMAGE_DOS_HEADER *dh = (IMAGE_DOS_HEADER *)b; IMAGE_NT_HEADERS64 *nh = (IMAGE_NT_HEADERS64 *)(b + dh->e_lfanew);
    IMAGE_DATA_DIRECTORY dd = nh->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (dd.VirtualAddress) {
        IMAGE_EXPORT_DIRECTORY *ed = (IMAGE_EXPORT_DIRECTORY *)(b + dd.VirtualAddress);
        uint32_t *fns = (uint32_t *)(b + ed->AddressOfFunctions), *names = (uint32_t *)(b + ed->AddressOfNames); uint16_t *ords = (uint16_t *)(b + ed->AddressOfNameOrdinals);
        for (uint32_t i = 0; i < ed->NumberOfNames; i++) { uint32_t f = fns[ords[i]]; if (f <= rva && f > best) { best = f; bname = (const char *)(b + names[i]); } }
    }
    if (bname) snprintf(out, n, "%s!%s+0x%x", bn, bname, rva - best); else snprintf(out, n, "%s+0x%x", bn, rva);
}
#endif
void rt_sample_threads(int ms) {
    int n = __atomic_load_n(&rt_nthreads, __ATOMIC_ACQUIRE); if (n > RT_MAX_THREADS) n = RT_MAX_THREADS;
    enum { S = 2000 };
    int nt = n < 64 ? n : 64, k = 0;
    static uint64_t buf[64][S];
#ifdef _WIN32
    uint64_t base = (uint64_t)(uintptr_t)GetModuleHandleA(NULL);
    static int stk_on = -1; static const char *stk_name; static FILE *stk_f; static uint64_t stk_fr[64];
    if (stk_on < 0) { stk_name = getenv("WZM_PROFILE_STACKS"); stk_on = WZM_DEV && stk_name && *stk_name && strcmp(stk_name, "0");
                      if (stk_on) stk_f = fopen("profile_stacks.txt", "ab"); if (!stk_f) stk_on = 0; }
    uint64_t cpu0[64]; double w0; { LARGE_INTEGER f, q; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&q); w0 = (double)q.QuadPart / f.QuadPart; }
    for (int i = 0; i < nt; i++) { FILETIME a_, b_, kt, ut; cpu0[i] = 0;
        if (rt_threads[i].c && rt_threads[i].hthread && GetThreadTimes(rt_threads[i].hthread, &a_, &b_, &kt, &ut))
            cpu0[i] = ((uint64_t)kt.dwHighDateTime << 32 | kt.dwLowDateTime) + ((uint64_t)ut.dwHighDateTime << 32 | ut.dwLowDateTime); }
    for (; k < S && k < ms; k++) {
        for (int i = 0; i < nt; i++) {
            buf[i][k] = 0; HANDLE h = rt_threads[i].hthread;
            if (!rt_threads[i].c || !h || rt_threads[i].wait) continue;
            if (GetThreadId(h) == GetCurrentThreadId()) continue;          /* never suspend ourselves (the sampler runs on a guest thread) */
            if (SuspendThread(h) == (DWORD)-1) continue;
            CONTEXT ctx; memset(&ctx, 0, sizeof ctx); ctx.ContextFlags = CONTEXT_CONTROL;
            int want_stk = stk_on && rt_threads[i].name && strstr(rt_threads[i].name, stk_name) != NULL;
            if (want_stk) ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
            int nf = 0;
            if (GetThreadContext(h, &ctx)) {
                buf[i][k] = ctx.Rip;
                /* WZM_PROFILE_STACKS=<thread name part>: host call stack of that thread (translated functions call each
                 * other as C functions, so it is the guest call stack); no allocation while the thread is suspended */
                if (want_stk) {
                    for (; nf < 64; nf++) {
                        uint64_t ip = ctx.Rip; if (!ip) break;
                        stk_fr[nf] = ip;
                        DWORD64 ib = 0; PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(ip, &ib, NULL);
                        if (!rf) { ctx.Rip = *(DWORD64 *)(uintptr_t)ctx.Rsp; ctx.Rsp += 8; continue; }   /* leaf */
                        void *hd = NULL; DWORD64 ef = 0;
                        RtlVirtualUnwind(UNW_FLAG_NHANDLER, ib, ip, rf, &ctx, &hd, &ef, NULL);
                        if (ctx.Rip < 0x10000) break;
                    }
                }
            }
            ResumeThread(h);
            if (nf && stk_f) {
                fprintf(stk_f, "%s", rt_threads[i].name);
                for (int q = 0; q < nf; q++) { uint64_t a = stk_fr[q];
                    if (a >= base && a < base + 0x60000000ull) fprintf(stk_f, "\t%llx", (unsigned long long)(a - base));
                    else { char hs[200]; host_symbol(a, hs, sizeof hs); char *pl = strchr(hs, '+'); if (pl) *pl = 0; fprintf(stk_f, "\t@%s", hs); } }
                fputc('\n', stk_f);
            }
        }
        Sleep(1);
    }
    if (stk_f) fflush(stk_f);
    double w1; { LARGE_INTEGER f, q; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&q); w1 = (double)q.QuadPart / f.QuadPart; }
    double total_cpu = 0;
#else
    uint64_t base = rt_img_base;
    for (; k < S && k < ms * 2; k++) {
        for (int i = 0; i < nt; i++) { Ctx *cc = rt_threads[i].c; buf[i][k] = (!cc || rt_threads[i].wait) ? 0 : cc->x[30]; }
        struct timespec ts = { 0, 500000 }; nanosleep(&ts, NULL);
    }
#endif
    for (int i = 0; i < nt; i++) {
        if (!rt_threads[i].c) continue;
        double cpu_pct = 0;
#ifdef _WIN32
        { FILETIME a_, b_, kt, ut; if (rt_threads[i].hthread && cpu0[i] && GetThreadTimes(rt_threads[i].hthread, &a_, &b_, &kt, &ut)) {
            uint64_t c1 = ((uint64_t)kt.dwHighDateTime << 32 | kt.dwLowDateTime) + ((uint64_t)ut.dwHighDateTime << 32 | ut.dwLowDateTime);
            cpu_pct = (double)(c1 - cpu0[i]) / 1e7 / (w1 - w0) * 100.0; total_cpu += cpu_pct; } }
#endif
        {   /* WZM_PROFILE_DUMP=1: every sample in wzm.exe appended to profile_samples.txt ("<thread name>\t<hex offset>"),
             * for per-function totals (tools/profagg.py with the link map) */
            static int dump = -1; static FILE *df;
            if (dump < 0) { const char *e = getenv("WZM_PROFILE_DUMP"); dump = WZM_DEV && e && !strcmp(e, "1"); if (dump) df = fopen("profile_samples.txt", "ab"); }
            if (dump && df) {
                for (int s2 = 0; s2 < k; s2++) { uint64_t a = buf[i][s2]; if (a >= base && a < base + 0x60000000ull) fprintf(df, "%s\t%llx\n", rt_threads[i].name, (unsigned long long)(a - base)); }
                fflush(df);
            }
        }
        qsort(buf[i], k, 8, cmp_u64);
        uint64_t top[8] = {0}; int cnt[8] = {0}, busy = 0;
        for (int a = 0; a < k; ) {
            int b = a; while (b < k && buf[i][b] == buf[i][a]) b++;
            if (buf[i][a]) {
                busy += b - a;
                for (int s = 0; s < 8; s++) if (b - a > cnt[s]) { for (int m = 7; m > s; m--) { cnt[m] = cnt[m - 1]; top[m] = top[m - 1]; } cnt[s] = b - a; top[s] = buf[i][a]; break; }
            }
            a = b;
        }
        if (cpu_pct < 5 && busy * 100 / (k ? k : 1) < 5) continue;
        char line[2400]; int o = snprintf(line, sizeof line, "[profile] #%d %s: CPU %.0f%%; hot spots:", rt_threads[i].id, rt_threads[i].name, cpu_pct);
        for (int s = 0; s < 8 && cnt[s]; s++) {
            uint64_t a = top[s];
            if (a >= base && a < base + 0x60000000ull) o += snprintf(line + o, sizeof line - o, " wzm+0x%llx(%d%%)", (unsigned long long)(a - base), cnt[s] * 100 / k);
            else {
#ifdef _WIN32
                char hs[200]; host_symbol(a, hs, sizeof hs); o += snprintf(line + o, sizeof line - o, " %s(%d%%)", hs, cnt[s] * 100 / k);
#else
                o += snprintf(line + o, sizeof line - o, " %#llx(%d%%)", (unsigned long long)a, cnt[s] * 100 / k);
#endif
            }
        }
        fprintf(stderr, "%s\n", line);
    }
#ifdef _WIN32
    fprintf(stderr, "[profile] all guest threads together: CPU %.0f%% (100%% = one core)\n", total_cpu);
#endif
}
/* ===== [hitch] frame hitch probe (dev builds; WZM_HITCH=1 or [debug] hitch=1; [debug] hitch_ms, default 40) =====
 * A sampler thread records, every ~1 ms, the host call stack (or the wait the thread is blocked in) of the threads that
 * make a frame: WZM_Main, Backend, Server, Present. rt_hitch_frame() is called at every present; a frame slower than
 * hitch_ms writes the samples of its time window to hitch_stacks.txt ("H<n>\t<ms>\t<thread>\t<age ms>\t<frames>" with
 * wzm.exe offsets, or "W:<wait>@<guest lr>" for a blocked thread) and a one-line summary with the per-frame counters
 * (rt_hc_*) to the log. Use tools/profagg.py-style aggregation with the link map. */
volatile long long rt_hc_wait_us, rt_hc_uploads, rt_hc_astc_us, rt_hc_submits, rt_hc_files;
#ifdef _WIN32
enum { HS_T = 64, HS_N = 1024, HS_F = 20 };
typedef struct { double t; int nf; uint64_t lr; const char *wait; uint64_t fr[HS_F]; } HSamp;
static HSamp (*hs_ring)[HS_N]; static volatile unsigned hs_pos[HS_T];
static SRWLOCK hs_lock = SRWLOCK_INIT;
static double hs_now(void) { static double f; LARGE_INTEGER q; if (!f) { LARGE_INTEGER fr; QueryPerformanceFrequency(&fr); f = (double)fr.QuadPart; } QueryPerformanceCounter(&q); return q.QuadPart / f; }
/* (2026-12-10) the sampled thread's stack range (TEB NT_TIB StackLimit..StackBase): the unwind below stops when rsp
 * leaves it. Without it a frame without unwind data (driver / system code) sent the "*(rsp)" fallback into reserved,
 * uncommitted stack memory and the SAMPLER crashed the game (0xC0000005 on a host thread, 2026-12-07 and 12-10). */
static int hs_stack(HANDLE h, uint64_t *lo, uint64_t *hi) {
    typedef LONG (WINAPI *NQIT)(HANDLE, int, PVOID, ULONG, PULONG); static NQIT q;
    if (!q) q = (NQIT)(void *)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationThread");
    struct { LONG st; PVOID teb; PVOID cid[2]; ULONG_PTR aff; LONG pri, bpri; } tbi; memset(&tbi, 0, sizeof tbi);
    if (!q || q(h, 0, &tbi, sizeof tbi, NULL) < 0 || !tbi.teb) return 0;
    *hi = ((uint64_t *)tbi.teb)[1]; *lo = ((uint64_t *)tbi.teb)[2];
    return *hi > *lo;
}
/* every guest thread (rt_threads index < 64), not only the frame threads: a stall can sit in a loader / stream thread */
static DWORD WINAPI hs_thread(LPVOID unused) {
    (void)unused;
    for (;;) {
        int n = __atomic_load_n(&rt_nthreads, __ATOMIC_ACQUIRE); if (n > HS_T) n = HS_T;
        for (int k = 0; k < n; k++) {
            RtThread *t = &rt_threads[k]; if (!t->c || !t->hthread) continue;
            if (GetThreadId(t->hthread) == GetCurrentThreadId()) continue;
            HSamp sm; memset(&sm, 0, sizeof sm); sm.t = hs_now();
            const char *w = t->wait;
            if (w) { sm.wait = w; sm.lr = t->wait_lr; }
            else {
                HANDLE h = t->hthread;
                static uint64_t slo[HS_T], shi[HS_T];
                if (!shi[k] && !hs_stack(h, &slo[k], &shi[k])) continue;
                if (SuspendThread(h) == (DWORD)-1) continue;
                CONTEXT ctx; memset(&ctx, 0, sizeof ctx); ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
                if (GetThreadContext(h, &ctx)) {
                    for (; sm.nf < HS_F; sm.nf++) {
                        uint64_t ip = ctx.Rip; if (ip < 0x10000) break;
                        if (ctx.Rsp < slo[k] || ctx.Rsp + 64 > shi[k]) break;   /* left the thread's committed stack */
                        sm.fr[sm.nf] = ip;
                        DWORD64 ib = 0; PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(ip, &ib, NULL);
                        if (!rf) { ctx.Rip = *(DWORD64 *)(uintptr_t)ctx.Rsp; ctx.Rsp += 8; continue; }
                        void *hd = NULL; DWORD64 ef = 0;
                        RtlVirtualUnwind(UNW_FLAG_NHANDLER, ib, ip, rf, &ctx, &hd, &ef, NULL);
                    }
                }
                ResumeThread(h);
            }
            AcquireSRWLockExclusive(&hs_lock);
            hs_ring[k][hs_pos[k]++ % HS_N] = sm;
            ReleaseSRWLockExclusive(&hs_lock);
        }
        Sleep(1);
    }
    return 0;
}
static int hitch_on(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("WZM_HITCH"); extern const char *rt_setting(const char *, const char *, const char *);
        on = WZM_DEV ? (e && atoi(e) ? atoi(e) : atoi(rt_setting("debug", "hitch", "0"))) : 0;
        /* hitch=2 (WZM_HITCH=2): frame-time counters and the per-minute summary only, no stack sampler thread (the
         * sampler is suspected of the 0xC0000005 crashes on a host thread in long dev runs) */
        if (on == 1) { hs_ring = calloc(HS_T, sizeof *hs_ring); if (!hs_ring) on = 2; }
        if (on == 1) CreateThread(NULL, 0, hs_thread, NULL, 0, NULL);
        if (on) { fprintf(stderr, "[hitch] probe on (threshold %s ms%s)\n", rt_setting("debug", "hitch_ms", "40"), on == 1 ? ", stack sampler" : ", counters only"); fflush(stderr); } }
    return on;
}
void rt_hitch_frame(void) {
    if (!hitch_on()) return;
    static double last; static int thr = -1, nh; static FILE *f; static long long frames;
    extern const char *rt_setting(const char *, const char *, const char *);
    if (thr < 0) thr = atoi(rt_setting("debug", "hitch_ms", "40"));
    double now = hs_now(); double dt = last ? (now - last) * 1000.0 : 0; double t0 = last; last = now; frames++;
    long long wu = __atomic_exchange_n(&rt_hc_wait_us, 0, __ATOMIC_RELAXED), up = __atomic_exchange_n(&rt_hc_uploads, 0, __ATOMIC_RELAXED),
              au = __atomic_exchange_n(&rt_hc_astc_us, 0, __ATOMIC_RELAXED), sb = __atomic_exchange_n(&rt_hc_submits, 0, __ATOMIC_RELAXED),
              fo = __atomic_exchange_n(&rt_hc_files, 0, __ATOMIC_RELAXED);
    {   /* a minute's summary: frame times and the per-frame counters of all frames, not only the slow ones */
        static double m_t0, m_sum, m_wait, m_astc; static long long m_n, m_up, m_sb, m_fo, m_b20, m_b33, m_b50, m_b100;
        if (!m_t0) m_t0 = now;
        if (t0) { m_n++; m_sum += dt; m_wait += wu / 1000.0; m_astc += au / 1000.0; m_up += up; m_sb += sb; m_fo += fo;
                  if (dt > 20) m_b20++; if (dt > 33) m_b33++; if (dt > 50) m_b50++; if (dt > 100) m_b100++; }
        extern int rt_setting_int(const char *, const char *, int); int sum_s = rt_setting_int("debug", "hitch_sum", 60);   /* seconds per summary */
        if (now - m_t0 >= sum_s) {
            fprintf(stderr, "[hitch] last %d s: %lld frames (%.0f fps, avg %.2f ms), >20 ms %lld, >33 ms %lld, >50 ms %lld, >100 ms %lld | per frame: waitidle %.2f ms, astc %.2f ms, submits %.1f, uploads %.1f, file opens %.2f\n",
                    sum_s, m_n, m_n / (now - m_t0), m_n ? m_sum / m_n : 0, m_b20, m_b33, m_b50, m_b100, m_n ? m_wait / m_n : 0, m_n ? m_astc / m_n : 0,
                    m_n ? (double)m_sb / m_n : 0, m_n ? (double)m_up / m_n : 0, m_n ? (double)m_fo / m_n : 0);
            fflush(stderr); m_t0 = now; m_sum = m_wait = m_astc = 0; m_n = m_up = m_sb = m_fo = m_b20 = m_b33 = m_b50 = m_b100 = 0;
        }
    }
    if (!t0 || dt < thr || nh >= 2000) return;
    nh++;
    if (!hs_ring) { fprintf(stderr, "[hitch] H%d frame %lld: %.0f ms | waitidle %.1f ms, uploads %lld, astc %.1f ms, submits %lld, file opens %lld\n",
                            nh, frames, dt, wu / 1000.0, up, au / 1000.0, sb, fo); fflush(stderr); return; }
    if (!f) f = fopen("hitch_stacks.txt", "ab");
    uint64_t base = (uint64_t)(uintptr_t)GetModuleHandleA(NULL);
    char sum[1400]; int so = 0;
    AcquireSRWLockShared(&hs_lock);
    int nthr = __atomic_load_n(&rt_nthreads, __ATOMIC_ACQUIRE); if (nthr > HS_T) nthr = HS_T;
    for (int k = 0; k < nthr; k++) {
        const char *tn = rt_threads[k].name[0] ? rt_threads[k].name : "?";
        int busy = 0, waits = 0; const char *topw = NULL; int topwn = 0; uint64_t toplr = 0;
        unsigned p = hs_pos[k], cnt = p < HS_N ? p : HS_N;
        for (unsigned j = 0; j < cnt; j++) {
            HSamp *sm = &hs_ring[k][(p - 1 - j) % HS_N];
            if (sm->t < t0) break; if (sm->t > now) continue;
            if (sm->wait) { waits++; if (!topw || sm->wait == topw) { topw = sm->wait; toplr = sm->lr; topwn++; } }
            else busy++;
            if (f && !sm->wait) {   /* busy samples of every thread; waits only for the frame threads */
                fprintf(f, "H%d\t%.0f\t%s\t%.0f", nh, dt, tn, (now - sm->t) * 1000.0);
                for (int q = 0; q < sm->nf; q++) { uint64_t a = sm->fr[q];
                    if (a >= base && a < base + 0x60000000ull) fprintf(f, "\t%llx", (unsigned long long)(a - base)); else fprintf(f, "\t@%llx", (unsigned long long)a); }
                fputc('\n', f);
            } else if (f && (!strcmp(tn, "WZM_Main") || !strcmp(tn, "Backend") || !strcmp(tn, "Server") || !strcmp(tn, "Present")))
                fprintf(f, "H%d\t%.0f\t%s\t%.0f\tW:%s@%llx\n", nh, dt, tn, (now - sm->t) * 1000.0, sm->wait, (unsigned long long)sm->lr);
        }
        int key = !strcmp(tn, "WZM_Main") || !strcmp(tn, "Backend") || !strcmp(tn, "Server");
        if ((key || busy * 2 > busy + waits) && busy + waits && so < (int)sizeof sum - 120) {
            int w2 = snprintf(sum + so, sizeof sum - so, " %s %d busy/%d wait", tn, busy, waits); if (w2 > 0) so += w2;
            if (topw && key && so < (int)sizeof sum - 120) { w2 = snprintf(sum + so, sizeof sum - so, " (%s@%llx)", topw, (unsigned long long)toplr); if (w2 > 0) so += w2; }
            if (so > (int)sizeof sum - 1) so = (int)sizeof sum - 1;
        }
    }
    ReleaseSRWLockShared(&hs_lock);
    if (f) fflush(f);
    fprintf(stderr, "[hitch] H%d frame %lld: %.0f ms | waitidle %.1f ms, uploads %lld, astc %.1f ms, submits %lld, file opens %lld |%s\n",
            nh, frames, dt, wu / 1000.0, up, au / 1000.0, sb, fo, sum);
    fflush(stderr);
}
#else
void rt_hitch_frame(void) {}
#endif
Ctx *rt_new_thread_ctx(void) {
    Ctx *c = calloc(1, sizeof *c);
    uint8_t *stack = malloc(GUEST_STACK);
    uint8_t *tls = calloc(1, TLS_SIZE);
    c->sp = ((uint64_t)(uintptr_t)(stack + GUEST_STACK) - 64) & ~15ull;
    c->tpidr = (uint64_t)(uintptr_t)(tls + TLS_SIZE / 2);           /* bionic TLS slots live around TPIDR_EL0 */
    uint64_t canary = 0x5a3c9e1d7b2f4801ull;                       /* TLS_SLOT_STACK_GUARD (slot 5) */
    memcpy(tls + TLS_SIZE / 2 + 5 * 8, &canary, 8);
    /* Registry slot: reuse the slot of a thread that has exited (Linux reuses tids too), else append. Short-lived
     * threads are common (curl starts one per name lookup), so slots and their memory must be recycled. */
    while (__atomic_exchange_n(&rt_threads_lk, 1, __ATOMIC_ACQUIRE)) { }
    int n = rt_nthreads, id = -1;
    for (int i = 1; i < n && i < RT_MAX_THREADS; i++) if (!rt_threads[i].c) { id = i; break; }
    if (id < 0) id = n < RT_MAX_THREADS ? n : -1;
    if (id >= 0) { RtThread *t = &rt_threads[id]; t->wait = NULL; t->wait_lr = 0; t->id = id; t->stack = stack; t->tls = tls; t->cpu_prev = 0;
#ifdef _WIN32
        t->hthread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, GetCurrentThreadId());
#endif
        snprintf(t->name, sizeof t->name, id == 0 ? "main" : "thread-%d", id); __atomic_store_n(&t->c, c, __ATOMIC_RELEASE);
        if (id == n) __atomic_store_n(&rt_nthreads, n + 1, __ATOMIC_RELEASE);
        rt_me = t; }
    __atomic_store_n(&rt_threads_lk, 0, __ATOMIC_RELEASE);
    if (id >= 0) { extern void rt_write_proctask(void); rt_write_proctask(); }
    return c;
}
/* A guest thread is finished (its start routine returned or it called pthread_exit, after the key destructors ran):
 * free its guest stack, TLS block and context and release its registry slot / /proc/self/task entry. Without this
 * every thread leaked ~8 MB, and offline (where telemetry lookups fail and retry constantly) the game ran out of
 * memory after ~600 resolver threads. */
void rt_release_thread_ctx(Ctx *c) {
    RtThread *t = rt_me; if (!t || t->c != c || t->id == 0) return;
    int tid = 4242 + t->id; void *stack = t->stack, *tls = t->tls;
    while (__atomic_exchange_n(&rt_threads_lk, 1, __ATOMIC_ACQUIRE)) { }
    __atomic_store_n(&t->c, NULL, __ATOMIC_RELEASE); t->stack = t->tls = NULL; t->wait = NULL;
#ifdef _WIN32
    if (t->hthread) { CloseHandle(t->hthread); t->hthread = NULL; }
#endif
    __atomic_store_n(&rt_threads_lk, 0, __ATOMIC_RELEASE);
    rt_me = NULL;
    extern void rt_remove_proctask(int tid); rt_remove_proctask(tid);
    free(stack); free(tls); free(c);
}


/* ---------------- setjmp / longjmp ----------------
 * guest jmp_buf (bionic arm64: 32 x u64): word0 = host RtJmp*, word1 = magic */
#if defined(_WIN32)
/* x64 Windows setjmp/longjmp without unwinding (see rt.h). Buffer: 0 rbx, 1 rbp, 2 rsp after return,
 * 3 return address, 4 rdi, 5 rsi, 6-9 r12-r15, 10 mxcsr | x87 control word, bytes 96..255 xmm6-xmm15.
 * Both are leaf functions that never move rsp before the final jump, so they need no unwind data. */
__asm__(
    ".text\n.globl rt_hsetjmp\n.def rt_hsetjmp; .scl 2; .type 32; .endef\n.p2align 4\nrt_hsetjmp:\n"
    "  movq %rbx, 0(%rcx)\n  movq %rbp, 8(%rcx)\n  leaq 8(%rsp), %rdx\n  movq %rdx, 16(%rcx)\n"
    "  movq (%rsp), %rdx\n  movq %rdx, 24(%rcx)\n  movq %rdi, 32(%rcx)\n  movq %rsi, 40(%rcx)\n"
    "  movq %r12, 48(%rcx)\n  movq %r13, 56(%rcx)\n  movq %r14, 64(%rcx)\n  movq %r15, 72(%rcx)\n"
    "  stmxcsr 80(%rcx)\n  fnstcw 84(%rcx)\n"
    "  movdqu %xmm6, 96(%rcx)\n  movdqu %xmm7, 112(%rcx)\n  movdqu %xmm8, 128(%rcx)\n  movdqu %xmm9, 144(%rcx)\n"
    "  movdqu %xmm10, 160(%rcx)\n  movdqu %xmm11, 176(%rcx)\n  movdqu %xmm12, 192(%rcx)\n  movdqu %xmm13, 208(%rcx)\n"
    "  movdqu %xmm14, 224(%rcx)\n  movdqu %xmm15, 240(%rcx)\n"
    "  xorl %eax, %eax\n  ret\n"
    ".globl rt_hlongjmp\n.def rt_hlongjmp; .scl 2; .type 32; .endef\n.p2align 4\nrt_hlongjmp:\n"
    "  movl %edx, %eax\n  testl %eax, %eax\n  jnz 1f\n  movl $1, %eax\n1:\n"
    "  movq 0(%rcx), %rbx\n  movq 8(%rcx), %rbp\n  movq 32(%rcx), %rdi\n  movq 40(%rcx), %rsi\n"
    "  movq 48(%rcx), %r12\n  movq 56(%rcx), %r13\n  movq 64(%rcx), %r14\n  movq 72(%rcx), %r15\n"
    "  ldmxcsr 80(%rcx)\n  fldcw 84(%rcx)\n"
    "  movdqu 96(%rcx), %xmm6\n  movdqu 112(%rcx), %xmm7\n  movdqu 128(%rcx), %xmm8\n  movdqu 144(%rcx), %xmm9\n"
    "  movdqu 160(%rcx), %xmm10\n  movdqu 176(%rcx), %xmm11\n  movdqu 192(%rcx), %xmm12\n  movdqu 208(%rcx), %xmm13\n"
    "  movdqu 224(%rcx), %xmm14\n  movdqu 240(%rcx), %xmm15\n"
    "  movq 16(%rcx), %rsp\n  jmpq *24(%rcx)\n");
#elif defined(__x86_64__) && defined(__linux__)
/* System V x86-64 version (see rt.h): same layout. Callee-saved: rbx, rbp, r12-r15 (no xmm), mxcsr / x87 cw.
 * Buffer: 0 rbx, 1 rbp, 2 rsp after return, 3 return address, 4 RT_HSJ_MAGIC, 6-9 r12-r15, 10 mxcsr|fcw. */
#define RT_HSJ_MAGIC 0x4a53485f4d5a5752ull
__asm__(
    ".pushsection .text\n.globl rt_hsetjmp\n.type rt_hsetjmp, @function\n.p2align 4\nrt_hsetjmp:\n"
    "  movq %rbx, 0(%rdi)\n  movq %rbp, 8(%rdi)\n  leaq 8(%rsp), %rdx\n  movq %rdx, 16(%rdi)\n"
    "  movq (%rsp), %rdx\n  movq %rdx, 24(%rdi)\n  movabsq $0x4a53485f4d5a5752, %rdx\n  movq %rdx, 32(%rdi)\n"
    "  movq %r12, 48(%rdi)\n  movq %r13, 56(%rdi)\n  movq %r14, 64(%rdi)\n  movq %r15, 72(%rdi)\n"
    "  stmxcsr 80(%rdi)\n  fnstcw 84(%rdi)\n"
    "  xorl %eax, %eax\n  ret\n.size rt_hsetjmp, .-rt_hsetjmp\n"
    ".globl rt_hlongjmp\n.type rt_hlongjmp, @function\n.p2align 4\nrt_hlongjmp:\n"
    "  movl %esi, %eax\n  testl %eax, %eax\n  jnz 1f\n  movl $1, %eax\n1:\n"
    "  movq 0(%rdi), %rbx\n  movq 8(%rdi), %rbp\n"
    "  movq 48(%rdi), %r12\n  movq 56(%rdi), %r13\n  movq 64(%rdi), %r14\n  movq 72(%rdi), %r15\n"
    "  ldmxcsr 80(%rdi)\n  fldcw 84(%rdi)\n"
    "  movq 16(%rdi), %rsp\n  jmpq *24(%rdi)\n.size rt_hlongjmp, .-rt_hlongjmp\n.popsection\n");
#elif defined(__aarch64__) && defined(__linux__)
/* AAPCS64 version (see rt.h). Callee-saved: x19-x29, sp, d8-d15; x30 is the return address.
 * Buffer: 0-1 x19-x20, 2 sp, 3 x30, 4-11 x21-x28, 12 x29, 13-20 d8-d15. */
__asm__(
    ".pushsection .text\n.globl rt_hsetjmp\n.type rt_hsetjmp, %function\n.p2align 4\nrt_hsetjmp:\n"
    "  stp x19, x20, [x0]\n  mov x2, sp\n  stp x2, x30, [x0, #16]\n"
    "  stp x21, x22, [x0, #32]\n  stp x23, x24, [x0, #48]\n  stp x25, x26, [x0, #64]\n  stp x27, x28, [x0, #80]\n"
    "  str x29, [x0, #96]\n"
    "  stp d8, d9, [x0, #104]\n  stp d10, d11, [x0, #120]\n  stp d12, d13, [x0, #136]\n  stp d14, d15, [x0, #152]\n"
    "  mov w0, #0\n  ret\n.size rt_hsetjmp, .-rt_hsetjmp\n"
    ".globl rt_hlongjmp\n.type rt_hlongjmp, %function\n.p2align 4\nrt_hlongjmp:\n"
    "  ldp x19, x20, [x0]\n  ldp x2, x30, [x0, #16]\n  mov sp, x2\n"
    "  ldp x21, x22, [x0, #32]\n  ldp x23, x24, [x0, #48]\n  ldp x25, x26, [x0, #64]\n  ldp x27, x28, [x0, #80]\n"
    "  ldr x29, [x0, #96]\n"
    "  ldp d8, d9, [x0, #104]\n  ldp d10, d11, [x0, #120]\n  ldp d12, d13, [x0, #136]\n  ldp d14, d15, [x0, #152]\n"
    "  cmp w1, #0\n  csinc w0, w1, wzr, ne\n  ret\n.size rt_hlongjmp, .-rt_hlongjmp\n.popsection\n");
#endif
#define JMP_MAGIC 0x524543534a4d5021ull
RtJmp *rt_setjmp_prepare(Ctx *c, uint64_t gbuf) {
    RtJmp *j = NULL;
    if (ld64(gbuf + 8) == JMP_MAGIC) j = (RtJmp *)(uintptr_t)ld64(gbuf);
    if (!j) { j = calloc(1, sizeof *j); st64(gbuf, (uint64_t)(uintptr_t)j); st64(gbuf + 8, JMP_MAGIC); }
#if defined(__x86_64__) && defined(__linux__)
    j->hb[4] = 0;               /* rt_hsetjmp sets its mark again; __builtin_setjmp leaves it 0 */
#elif defined(__APPLE__)
    /* On macOS arm64, _setjmp uses hb[0..23] (192 bytes); hb[2] is x21, not sp.
     * Store the caller's host frame pointer in hb[31] for the frame-liveness check in do_longjmp. */
    uintptr_t *fp = (uintptr_t *)__builtin_frame_address(0);
    j->hb[31] = (void *)(fp ? *fp : 0);
#endif
    j->snap = *c;               /* guest registers at the setjmp call (callee-saved ones are what matter) */
    return j;
}
void rt_setjmp_resume(Ctx *c, RtJmp *j) {
    /* called after the host setjmp returned a second time: restore guest callee-saved state, return value */
    for (int i = 19; i <= 30; i++) c->x[i] = j->snap.x[i];
    c->sp = j->snap.sp;
    for (int i = 8; i <= 15; i++) c->v[i] = j->snap.v[i];
    c->x[0] = j->val;
}
static void do_longjmp(Ctx *c, uint64_t gbuf, uint64_t val) {
    if (ld64(gbuf + 8) != JMP_MAGIC) rt_die("longjmp to a jmp_buf that was never set (buffer %#llx, lr=%#llx)",
                                            (unsigned long long)gbuf, (unsigned long long)(c->x[30] - rt_img_base));
    RtJmp *j = (RtJmp *)(uintptr_t)ld64(gbuf);
    j->val = (uint32_t)val ? (uint32_t)val : 1;
    /* Check host frame liveness: if the saved frame is below the current one, the C frame that ran
     * setjmp has already returned and jumping there would crash. */
    uintptr_t here = (uintptr_t)__builtin_frame_address(0);
#if defined(__APPLE__)
    uintptr_t saved = (uintptr_t)j->hb[31];
#else
    uintptr_t saved = (uintptr_t)j->hb[2];
#endif
    static int nlog = 0;
    if (nlog < 20 || saved < here) {
        nlog++;
        fprintf(stderr, "[rt] longjmp(buffer %#llx, %d) from guest lr %#llx to the setjmp at %#llx (thread %s)%s\n",
                (unsigned long long)gbuf, (int)j->val, (unsigned long long)(c->x[30] - rt_img_base),
                (unsigned long long)(j->snap.x[30] - rt_img_base), rt_me ? rt_me->name : "?",
                saved < here ? ": that setjmp's frame has already returned" : "");
    }
    if (c->x[30] - rt_img_base == 0x1443970) {   /* the engine's error-drop handler: its message buffer (printed at 0x1443924) */
        static int ne = 0;
        if (ne++ < 40) { char m[600]; const char *src = (const char *)(uintptr_t)(rt_img_base + 0x639ac58); size_t k = 0;
                         for (; k < sizeof m - 1 && src[k]; k++) m[k] = (src[k] >= 32 && src[k] < 127) ? src[k] : ' ';
                         m[k] = 0; fprintf(stderr, "[engine error] error drop: \"%s\"\n", m);
            {   /* who raised it: the guest call chain from the frame-pointer records */
                char chain[400]; int o = 0; uint64_t fp = c->x[29];
                for (int q = 0; q < 12 && fp && !(fp & 7) && !IsBadReadPtr((void *)(uintptr_t)fp, 16); q++) {
                    uint64_t lr2 = ((uint64_t *)(uintptr_t)fp)[1], nfp = ((uint64_t *)(uintptr_t)fp)[0];
                    if (lr2 >= rt_img_base && lr2 < rt_img_base + rt_img_size) o += snprintf(chain + o, sizeof chain - o, " <- 0x%llx", (unsigned long long)(lr2 - rt_img_base));
                    if (nfp <= fp || o > (int)sizeof chain - 24) break; fp = nfp;
                }
                chain[o] = 0; fprintf(stderr, "[engine error]   raised on thread %s via%s\n", rt_me ? rt_me->name : "?", chain);
            }
            /* the client connection the frontend scene needs (0x20ec9c0 drops when it is not in states 3..5) and the
             * online-service socket router that creates it (0x17f5b48: [dw+0x258]) */
            #define RD(a) ((a) && !IsBadReadPtr((void *)(uintptr_t)(a), 8) ? *(uint64_t *)(uintptr_t)(a) : 0)
            uint64_t dw = RD(rt_img_base + 0x5f94c08), router = dw ? RD(dw + 0x258) : 0;
            uint32_t dws = dw && !IsBadReadPtr((void *)(uintptr_t)(dw + 0x5ba0), 4) ? *(uint32_t *)(uintptr_t)(dw + 0x5ba0) : 0xffffffffu;
            uint64_t cl = RD(RD(rt_img_base + 0x56579f8)), conn = cl ? RD(cl + 0x20438) : 0, inner = RD(conn), st = inner ? RD(inner + 0x138) : 0;
            uint32_t sv = st && !IsBadReadPtr((void *)(uintptr_t)(st + 0x28), 4) ? *(uint32_t *)(uintptr_t)(st + 0x28) : 0xffffffffu;
            fprintf(stderr, "[engine error]   online service %#llx (status %d), socket router %#llx; client connection %#llx -> %#llx -> state obj %#llx = %d\n",
                    (unsigned long long)dw, (int)dws, (unsigned long long)router, (unsigned long long)conn, (unsigned long long)inner, (unsigned long long)st, (int)sv);
            #undef RD
        }
    }
    if (saved < here) rt_die("longjmp into a function that has already returned (setjmp at guest %#llx)", (unsigned long long)(j->snap.x[30] - rt_img_base));
#if defined(__x86_64__) && defined(__linux__)
    /* a recompiled file built before the Linux rt_hsetjmp still holds a __builtin_setjmp buffer (no mark) */
    if (j->hb[4] != (void *)(uintptr_t)RT_HSJ_MAGIC) __builtin_longjmp(j->hb, 1);
#endif
    RT_LONGJMP(j->hb);
}
void imp_longjmp(Ctx *c) { do_longjmp(c, c->x[0], c->x[1]); }
void imp_siglongjmp(Ctx *c) { do_longjmp(c, c->x[0], c->x[1]); }
void imp__longjmp(Ctx *c) { do_longjmp(c, c->x[0], c->x[1]); }

/* ---------------- encrypted functions ----------------
 * Functions stored encrypted on disk are compiled as a guard that lands here. Every distinct function
 * is reported once (with the function that called it) on stderr and in encrypted_calls.txt, so we know
 * which ones the game really needs. WZM_ENCRYPTED=stop ends the run at the first one; the default
 * "skip" returns 0 to the caller and keeps going, which is enough to map what gets reached. */
#define ENC_SLOTS 8192
static uint64_t enc_seen[ENC_SLOTS]; static uint32_t enc_hits[ENC_SLOTS];
static volatile int enc_lock; static int enc_mode = -1, enc_distinct; static FILE *enc_file;
void rt_encrypted_call(Ctx *c, uint64_t fn, uint64_t entry) {
    if (enc_mode < 0) { const char *m = getenv("WZM_ENCRYPTED"); enc_mode = (m && !strcmp(m, "stop")) ? 1 : 0; }
    uint64_t lr = c->x[30];
    while (__atomic_exchange_n(&enc_lock, 1, __ATOMIC_ACQUIRE)) { }
    unsigned h = (unsigned)((entry >> 2) * 2654435761u) % ENC_SLOTS; int fresh = 0;
    for (int i = 0; i < ENC_SLOTS; i++, h = (h + 1) % ENC_SLOTS) {
        if (enc_seen[h] == entry) break;
        if (!enc_seen[h]) { enc_seen[h] = entry; fresh = 1; enc_distinct++; break; }
    }
    enc_hits[h]++;
    if (fresh) {
        if (!enc_file) enc_file = fopen("encrypted_calls.txt", "w");
        unsigned long long f = fn - rt_img_base, e = entry - rt_img_base, l = lr - rt_img_base;
        fprintf(stderr, "[enc] call #%d into encrypted function 0x%llx%s (called from 0x%llx)%s\n", enc_distinct, f,
                e != f ? " (secondary entry)" : "", l, enc_mode ? "" : " -> returning 0");
        if (enc_file) { fprintf(enc_file, "%llx entry=%llx caller=%llx\n", f, e, l); fflush(enc_file); }
    }
    __atomic_store_n(&enc_lock, 0, __ATOMIC_RELEASE);
    if (enc_mode) rt_die("stopped at encrypted function 0x%llx (WZM_ENCRYPTED=stop)", (unsigned long long)(fn - rt_img_base));
    c->x[0] = 0; c->v[0] = vzero();
}

/* ---------------- crash reporter ----------------
 * On a hardware fault (access violation, illegal instruction, ...) print what was running: the faulting host
 * address, the recompiled game function it lies in (nearest function start below it), the guest return address
 * of the faulting thread, and every thread's state. Then the process ends as it would have. */
/* Find the translated function (any module) whose host code starts nearest below pc, and name it by module +
 * guest va. Used by the crash reporter and the anti-tamper fault path to pinpoint the faulting guest instruction. */
static const char *rt_locate(uint64_t pc) {
    static char out[128]; const Module *bm = NULL; uint64_t bfn = 0, bva = 0;
    for (int mi = 0; mi < RT_MAX_MODS; mi++) {
        const Module *m = &mods[mi]; if (!m->loaded || !m->tab) continue;
        for (size_t i = 0; i < m->ntab; i++) { uint64_t f = (uint64_t)(uintptr_t)m->tab[i].fn;
            if (f <= pc && f > bfn) { bfn = f; bva = m->tab[i].va; bm = m; } }
    }
    if (bm && pc - bfn < (1u << 22)) snprintf(out, sizeof out, "%s!0x%llx (host +0x%llx)", bm->soname, (unsigned long long)bva, (unsigned long long)(pc - bfn));
    else snprintf(out, sizeof out, "0x%llx (no translated function)", (unsigned long long)pc);
    return out;
}
static void (*nearest_fn(uint64_t pc, uint64_t *va_out))(Ctx *) {
    void (*best)(Ctx *) = NULL; uint64_t bva = 0, bfn = 0;
    for (size_t i = 0; i < rt_fn_count; i++) {
        uint64_t f = (uint64_t)(uintptr_t)rt_fn_table[i].fn;
        if (f <= pc && f > bfn) { bfn = f; best = rt_fn_table[i].fn; bva = rt_fn_table[i].va; }
    }
    if (va_out) *va_out = bva;
    return (best && pc - bfn < (1u << 22)) ? best : NULL;   /* within 4 MB: generated functions are not larger */
}
const char *rt_locate_pub(uint64_t pc) {   /* libgame first (nearest_fn), then the other modules */
    static char o[96]; uint64_t g = 0;
    if (nearest_fn(pc, &g)) { snprintf(o, sizeof o, "libgame!0x%llx", (unsigned long long)g); return o; }
    return rt_locate(pc);
}
int rt_stream_trace;
FILE *rt_strace_file(void) { static FILE *f; if (!f) f = fopen("stream_trace.txt", "w"); return f; }
#ifdef _WIN32
static volatile uint64_t rt_hwbp_addr;
void rt_arm_hwbp(uint64_t addr) {   /* set a write data-breakpoint (DR0, 8 bytes) on the current thread */
    rt_hwbp_addr = addr;
    CONTEXT ctx; memset(&ctx, 0, sizeof ctx); ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    HANDLE t = GetCurrentThread();
    if (!GetThreadContext(t, &ctx)) { fprintf(stderr, "[hwbp] GetThreadContext failed\n"); return; }
    ctx.Dr0 = addr;
    ctx.Dr7 &= ~((DWORD64)0xf << 16);          /* clear RW0/LEN0 */
    ctx.Dr7 |= (DWORD64)1 << 0;                /* L0 enable */
    ctx.Dr7 |= (DWORD64)1 << 16;               /* RW0 = 01 (write) */
    ctx.Dr7 |= (DWORD64)3 << 18;               /* LEN0 = 11 (8 bytes) */
    ctx.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (!SetThreadContext(t, &ctx)) fprintf(stderr, "[hwbp] SetThreadContext failed %lu\n", GetLastError());
    else fprintf(stderr, "[hwbp] armed DR0 on stat_root+0x100 = %#llx (thread %s)\n", (unsigned long long)addr, rt_me ? rt_me->name : "?");
}
#endif
static volatile int crash_once;
static void crash_report(const char *what, uint64_t pc, uint64_t addr) {
    if (__atomic_exchange_n(&crash_once, 1, __ATOMIC_ACQ_REL)) return;
    fprintf(stderr, "\n[crash] %s at host pc %#llx (accessing %#llx)\n", what, (unsigned long long)pc, (unsigned long long)addr);
    uint64_t gva = 0;
    if (nearest_fn(pc, &gva)) fprintf(stderr, "[crash] in (or inlined into) the recompiled game function 0x%llx; the guest return address below shows the active call\n", (unsigned long long)gva);
    else fprintf(stderr, "[crash] not inside recompiled game code (runtime, C library or a driver)\n");
    fprintf(stderr, "[crash] nearest translated function: %s\n", rt_locate(pc));
#ifdef _WIN32
    {   MEMORY_BASIC_INFORMATION mi; memset(&mi, 0, sizeof mi);
        if (VirtualQuery((void *)(uintptr_t)addr, &mi, sizeof mi))
            fprintf(stderr, "[crash] fault address: state %s, protect %#lx, alloc base %p, region %p+%#llx %s\n",
                mi.State == MEM_COMMIT ? "COMMIT" : mi.State == MEM_RESERVE ? "RESERVE(not committed)" : "FREE",
                (unsigned long)mi.Protect, mi.AllocationBase, mi.BaseAddress, (unsigned long long)mi.RegionSize, rt_describe_addr(addr));
    }
#endif
    if (rt_me && rt_me->c) {
        Ctx *c = rt_me->c;
        fprintf(stderr, "[crash] thread #%d %s, guest return address 0x%llx, guest sp %#llx\n", rt_me->id, rt_me->name,
                (unsigned long long)(c->x[30] >= rt_img_base && c->x[30] < rt_img_base + rt_img_size ? c->x[30] - rt_img_base : c->x[30]),
                (unsigned long long)c->sp);
        fprintf(stderr, "[crash] x0=%#llx x1=%#llx x2=%#llx x19=%#llx x20=%#llx\n", (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                (unsigned long long)c->x[2], (unsigned long long)c->x[19], (unsigned long long)c->x[20]);
        for (int i = 3; i <= 28; i++) if (i < 19 || i > 20) fprintf(stderr, "%sx%d=%#llx%s", (i == 3 || i == 21) ? "[crash] " : " ", i, (unsigned long long)c->x[i], (i == 18 || i == 28) ? "\n" : "");
#ifdef _WIN32
        {   /* pseudo-backtrace: values on the guest stack that point into the game's code */
            int hits = 0; fprintf(stderr, "[crash] guest stack code pointers:");
            for (uint64_t p = c->sp & ~7ull; p < (c->sp & ~7ull) + 0x4000 && hits < 48; p += 8) {
                if (IsBadReadPtr((void *)(uintptr_t)p, 8)) break;
                uint64_t v = *(uint64_t *)(uintptr_t)p;
                if (v >= rt_img_base + 0xec4000 && v < rt_img_base + 0x550e9c4 && !(v & 3)) { fprintf(stderr, " %#llx", (unsigned long long)(v - rt_img_base)); hits++; }
            }
            fprintf(stderr, "\n");
        }
#endif
    } else fprintf(stderr, "[crash] on a host thread without guest state\n");
    rt_dump_threads();
    fflush(stderr);
}
#ifdef _WIN32
static int rt_keep_going_on_drm_fault;
static LONG WINAPI crash_veh(EXCEPTION_POINTERS *ep) {
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code == EXCEPTION_SINGLE_STEP && rt_hwbp_addr && (ep->ContextRecord->Dr6 & 1)) {
        /* write-watch on the zone loader's stream position: keep a ring of recent writes and, when the
           position first leaves writable memory, dump the ring and a symbolized backtrace of the writer. */
        static uint64_t ring_v[64], ring_pc[64]; static unsigned ring_n; static uint64_t prev; static int dumps;
        uint64_t pc = ep->ContextRecord->Rip, val = 0;
        if (!IsBadReadPtr((void *)(uintptr_t)rt_hwbp_addr, 8)) val = *(volatile uint64_t *)(uintptr_t)rt_hwbp_addr;
        int bad = val > 0x10000 && IsBadWritePtr((void *)(uintptr_t)val, 8);
        int prevbad = prev > 0x10000 && IsBadWritePtr((void *)(uintptr_t)prev, 8);
        if (bad && !prevbad && dumps < 3) { dumps++;
            fprintf(stderr, "[hwbp] ===== stream position left writable memory: %#llx -> %#llx (delta %#llx) =====\n",
                (unsigned long long)prev, (unsigned long long)val, (unsigned long long)(val - prev));
            { MEMORY_BASIC_INFORMATION mi; if (VirtualQuery((void *)(uintptr_t)val, &mi, sizeof mi))
                fprintf(stderr, "[hwbp]   target: state %#lx protect %#lx allocbase %p regionsize %#llx\n", mi.State, mi.Protect, mi.AllocationBase, (unsigned long long)mi.RegionSize);
              if (VirtualQuery((void *)(uintptr_t)prev, &mi, sizeof mi))
                fprintf(stderr, "[hwbp]   prev:   state %#lx protect %#lx allocbase %p base %p regionsize %#llx\n", mi.State, mi.Protect, mi.AllocationBase, mi.BaseAddress, (unsigned long long)mi.RegionSize); }
            unsigned cnt = ring_n < 64 ? ring_n : 64;
            for (unsigned k = 0; k < cnt; k++) { unsigned ix = (ring_n - cnt + k) & 63; uint64_t g = 0;
                if (nearest_fn(ring_pc[ix], &g)) fprintf(stderr, "[hwbp]   ring[-%02u] pos=%#llx by libgame 0x%llx\n", cnt - k, (unsigned long long)ring_v[ix], (unsigned long long)g);
                else fprintf(stderr, "[hwbp]   ring[-%02u] pos=%#llx by %s\n", cnt - k, (unsigned long long)ring_v[ix], rt_locate(ring_pc[ix])); }
            { void *fr[62]; USHORT nf = RtlCaptureStackBackTrace(0, 62, fr, NULL);
              fprintf(stderr, "[hwbp]   writer host pc %#llx; backtrace:\n", (unsigned long long)pc);
              for (USHORT fi = 0; fi < nf; fi++) { uint64_t fpc = (uint64_t)(uintptr_t)fr[fi]; uint64_t g = 0;
                  if (nearest_fn(fpc, &g)) fprintf(stderr, "[hwbp]     [%02d] libgame guest 0x%llx (host %#llx)\n", fi, (unsigned long long)g, (unsigned long long)fpc);
                  else fprintf(stderr, "[hwbp]     [%02d] %s (host %#llx)\n", fi, rt_locate(fpc), (unsigned long long)fpc); } }
            fflush(stderr); }
        ring_v[ring_n & 63] = val; ring_pc[ring_n & 63] = pc; ring_n++; prev = val;
        ep->ContextRecord->Dr6 = 0;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    const char *w = code == EXCEPTION_ACCESS_VIOLATION ? "access violation" : code == EXCEPTION_ILLEGAL_INSTRUCTION ? "illegal instruction" :
                    code == EXCEPTION_INT_DIVIDE_BY_ZERO ? "integer divide by zero" : code == EXCEPTION_STACK_OVERFLOW ? "stack overflow" :
                    code == EXCEPTION_IN_PAGE_ERROR ? "in-page error" : NULL;
    if (!w) return EXCEPTION_CONTINUE_SEARCH;          /* C++/debug exceptions etc. are not ours */
    /* A fault inside a resolved anti-tamper function of libzgslppm.so: abort that call and hand the engine 0, the
     * same outcome the protector's own exit() gets (defeating the mod's tamper checks is sanctioned here). Only
     * while the engine asked us to keep going. rt_prot_active/rt_prot_jb are set around each such call. */
    extern __thread int rt_prot_active; extern __thread void *rt_prot_jb[32];
    if (rt_keep_going_on_drm_fault && rt_prot_active) {
        static volatile int nabort;
        if (nabort < 40) { nabort++;
            uint64_t faddr = ep->ExceptionRecord->NumberParameters >= 2 ? (uint64_t)ep->ExceptionRecord->ExceptionInformation[1] : 0;
            fprintf(stderr, "[drm] fault (%s accessing %#llx) in %s -> aborting its call\n", w, (unsigned long long)faddr,
                    rt_locate((uint64_t)(uintptr_t)ep->ExceptionRecord->ExceptionAddress));
            Ctx *cc = rt_me && rt_me->c ? rt_me->c : NULL;
            if (cc) { fprintf(stderr, "[drm]  ");
                for (int gi = 0; gi < 31; gi++) fprintf(stderr, " x%d=%#llx", gi, (unsigned long long)cc->x[gi]);
                fprintf(stderr, " sp=%#llx\n", (unsigned long long)cc->sp); }
            /* host backtrace: which libzgslppm guest fn / runtime helper is faulting and who called it */
            { void *fr[32]; USHORT nf = RtlCaptureStackBackTrace(0, 32, fr, NULL);
              uint64_t ib, isz; const char *so;
              fprintf(stderr, "[drm]   host backtrace:\n");
              for (USHORT fi = 0; fi < nf; fi++) { uint64_t pc = (uint64_t)(uintptr_t)fr[fi];
                  uint64_t gva = 0; (void)ib; (void)isz; (void)so;
                  const char *loc = rt_locate(pc);
                  if (nearest_fn(pc, &gva)) fprintf(stderr, "[drm]     [%02d] %#llx  libgame guest 0x%llx\n", fi, (unsigned long long)pc, (unsigned long long)gva);
                  else fprintf(stderr, "[drm]     [%02d] %#llx  %s\n", fi, (unsigned long long)pc, loc); }
            }
            fflush(stderr); }
        ep->ContextRecord->Rip = (DWORD64)(uintptr_t)rt_hlongjmp;   /* resume as if rt_hlongjmp(rt_prot_jb, 2) was called */
        ep->ContextRecord->Rcx = (DWORD64)(uintptr_t)rt_prot_jb;
        ep->ContextRecord->Rdx = 2;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    { extern __thread volatile int rt_zone_active; extern __thread void *rt_zone_jb[32];
      if (rt_zone_active && !rt_prot_active && code == EXCEPTION_ACCESS_VIOLATION) {
        static volatile int zn = 0; if (zn < 8) { zn++;
            uint64_t fa = ep->ExceptionRecord->NumberParameters >= 2 ? (uint64_t)ep->ExceptionRecord->ExceptionInformation[1] : 0;
            fprintf(stderr, "[zonesurvive] %s accessing %#llx in %s -> aborting this zone load, continuing\n", w, (unsigned long long)fa,
                rt_locate((uint64_t)(uintptr_t)ep->ExceptionRecord->ExceptionAddress)); fflush(stderr); }
        rt_zone_active = 0;
        ep->ContextRecord->Rip = (DWORD64)(uintptr_t)rt_hlongjmp;
        ep->ContextRecord->Rcx = (DWORD64)(uintptr_t)rt_zone_jb;
        ep->ContextRecord->Rdx = 1;
        return EXCEPTION_CONTINUE_EXECUTION;
      } }
    uint64_t addr = ep->ExceptionRecord->NumberParameters >= 2 ? (uint64_t)ep->ExceptionRecord->ExceptionInformation[1] : 0;
    crash_report(w, (uint64_t)(uintptr_t)ep->ExceptionRecord->ExceptionAddress, addr);
    {   /* [hostcrash] which host module faulted, and the host return addresses on its stack that point into modules */
        static volatile int hc; if (!__atomic_exchange_n(&hc, 1, __ATOMIC_ACQ_REL)) {
            char hs[200]; host_symbol((uint64_t)(uintptr_t)ep->ExceptionRecord->ExceptionAddress, hs, sizeof hs);
            fprintf(stderr, "[crash] host pc: %s\n", hs);
            uint64_t *sp = (uint64_t *)(uintptr_t)ep->ContextRecord->Rsp; int nf = 0;
            MEMORY_BASIC_INFORMATION mi; uint64_t lim = (uint64_t)(uintptr_t)sp + 0x4000;
            if (VirtualQuery(sp, &mi, sizeof mi)) { uint64_t e = (uint64_t)(uintptr_t)mi.BaseAddress + mi.RegionSize; if (e < lim) lim = e; }
            for (uint64_t *q = sp; (uint64_t)(uintptr_t)q < lim && nf < 16; q++) {
                HMODULE m = NULL; uint64_t v = *q;
                if (v < 0x10000 || !GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(uintptr_t)v, &m) || !m) continue;
                host_symbol(v, hs, sizeof hs); fprintf(stderr, "[crash] host stack +%#llx: %s\n", (unsigned long long)((uint64_t)(uintptr_t)q - (uint64_t)(uintptr_t)sp), hs); nf++; }
            fflush(stderr); } }
    { extern void rt_log_flush(void); rt_log_flush(); }
    return EXCEPTION_CONTINUE_SEARCH;
}
void rt_install_crash_reporter(void) {
    const char *da = getenv("WZM_DRM_ABORT");   /* abort a faulting anti-tamper call and return 0 (default on; =0 to get a full crash report) */
    rt_keep_going_on_drm_fault = getenv("WZM_NO_EXIT") && !(da && !strcmp(da, "0")) ? 1 : 0;
    AddVectoredExceptionHandler(1, crash_veh);
}
#else
#include <signal.h>
#ifndef __APPLE__
#include <ucontext.h>
#else
#include <sys/ucontext.h>
#endif
static int rt_keep_going_on_drm_fault;
static void crash_sig(int sig, siginfo_t *si, void *uc_) {
    ucontext_t *uc = uc_; uint64_t pc = 0;
#if defined(__APPLE__) && defined(__aarch64__)
    pc = (uint64_t)uc->uc_mcontext->__ss.__pc;
#elif defined(__x86_64__)
    pc = (uint64_t)uc->uc_mcontext.gregs[16];          /* REG_RIP in the x86-64 Linux ABI */
#elif defined(__aarch64__)
    pc = (uint64_t)uc->uc_mcontext.pc;
#endif
    if (rt_prot_active && rt_keep_going_on_drm_fault) {
        fprintf(stderr, "[drm] protector call #%d faulted (%s at %#llx, addr %#llx) -> recovering\n",
                rt_prot_idx, sig == SIGSEGV ? "SIGSEGV" : sig == SIGILL ? "SIGILL" : sig == SIGBUS ? "SIGBUS" : "sig",
                (unsigned long long)pc, (unsigned long long)(uintptr_t)si->si_addr);
        fflush(stderr);
        rt_prot_active = 0;
        sigset_t empty; sigemptyset(&empty); sigprocmask(SIG_SETMASK, &empty, NULL);
        RT_LONGJMP(rt_prot_jb);
    }
    crash_report(sig == SIGSEGV ? "access violation" : sig == SIGILL ? "illegal instruction" : sig == SIGFPE ? "arithmetic fault" : "bus error",
                 pc, (uint64_t)(uintptr_t)si->si_addr);
    fflush(stderr);
    signal(sig, SIG_DFL); raise(sig);
}
void rt_install_crash_reporter(void) {
    const char *da = getenv("WZM_DRM_ABORT");
    rt_keep_going_on_drm_fault = getenv("WZM_NO_EXIT") && !(da && !strcmp(da, "0")) ? 1 : 0;
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_sigaction = crash_sig;
#ifdef __APPLE__
    sa.sa_flags = SA_SIGINFO;
#else
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    static uint8_t altstack[1 << 16]; stack_t ss = { altstack, 0, sizeof altstack }; sigaltstack(&ss, NULL);
#endif
    sigaction(SIGSEGV, &sa, NULL); sigaction(SIGILL, &sa, NULL); sigaction(SIGFPE, &sa, NULL); sigaction(SIGBUS, &sa, NULL);
}
#endif

/* ---------------- diagnostic entry hooks (tools/hooks.txt) ----------------
 * The translator inserts rt_fn_hook(c, start) at the entry of the listed functions. They only log;
 * the guest function then runs unchanged. WZM_HOOK_LOG=0 silences them. */
static const char *ossl_lib_name(unsigned lib) {
    switch (lib) {
    case 2: return "SYS"; case 3: return "BN"; case 4: return "RSA"; case 5: return "DH"; case 6: return "EVP";
    case 7: return "BUF"; case 8: return "OBJ"; case 9: return "PEM"; case 10: return "DSA"; case 11: return "X509";
    case 13: return "ASN1"; case 14: return "CONF"; case 15: return "CRYPTO"; case 16: return "EC"; case 20: return "SSL";
    case 32: return "BIO"; case 33: return "PKCS7"; case 34: return "X509V3"; case 35: return "PKCS12"; case 36: return "RAND";
    case 37: return "DSO"; case 38: return "ENGINE"; case 39: return "OCSP"; case 40: return "UI"; case 41: return "COMP";
    case 42: return "ECDSA"; case 43: return "ECDH"; case 44: return "OSSL_STORE"; case 45: return "FIPS"; case 46: return "CMS";
    case 47: return "TS"; case 48: return "HMAC"; case 50: return "CT"; case 51: return "ASYNC"; case 52: return "KDF"; case 53: return "SM2";
    default: return "?";
    }
}
#if WZM_OLDMAPS
uint64_t oldmap_req_obj[65536]; int oldmap_req_rec[65536]; volatile long oldmap_req_n;
static void oldmap_pso_line(const char *msg) {   /* [oldmap] PSO / image request log (WZM_PSO_LOG=1), own file: the hook_line budget is 600 */
    static FILE *pf; static int tried; if (!tried) { tried = 1; pf = fopen("oldmap_pso.txt", "w"); }
    if (pf) { fprintf(pf, "%s\n", msg); fflush(pf); }
}
#endif /* WZM_OLDMAPS */
static volatile uint32_t mf_cnt6; static volatile int mf_have6;   /* [mfrace] see case 0x15983fc */
static void hook_line(const char *tag, const char *msg) {
    /* a line budget per tag: one chatty hook (curl) used to exhaust a shared budget and silence the engine-error
     * and scene lines. Errors and Lab/scene/graphics lines get a larger budget. */
    static struct { const char *tag; int n; } t[64]; static int nt = 0; static int on = -1;
    if (on < 0) { const char *e = getenv("WZM_HOOK_LOG"); on = !(e && !strcmp(e, "0")); }
    if (!on) return;
    int i; for (i = 0; i < nt; i++) if (t[i].tag == tag || !strcmp(t[i].tag, tag)) break;
    if (i == nt) { if (nt == 64) return; t[nt].tag = tag; t[nt].n = 0; nt++; }
    int cap = (!strcmp(tag, "engine error") || !strcmp(tag, "lab") || !strcmp(tag, "scene") || !strcmp(tag, "gfx") || !strcmp(tag, "net")) ? 5000 : 600;
    if (t[i].n >= cap) return;
    if (++t[i].n == cap) { fprintf(stderr, "[%s] (further lines from this hook suppressed)\n", tag); return; }
    size_t l = strlen(msg); while (l && (msg[l - 1] == '\n' || msg[l - 1] == '\r')) l--;
    fprintf(stderr, "[%s] %.*s\n", tag, (int)l, msg);
}
/* A recompiled function found the guest sp changed across a call: guest code unwound past it (rt.h RT_UNWIND_CHECK). */
void rt_unwind_note(Ctx *c, uint64_t expected_sp) {
    static volatile int n = 0;
    if (n < 60) { n++; fprintf(stderr, "[unwind] host frame left: guest sp %#llx (was %#llx at the call), guest lr %#llx\n",
                               (unsigned long long)c->sp, (unsigned long long)expected_sp, (unsigned long long)(c->x[30] - rt_img_base)); }
}
static uint64_t name_hash(const uint8_t *p) {
    if (p[0] == 0) return 0;
    if (p[0] == '#' && p[1] == 'x') return p[2] == '0' ? strtoull((const char *)p + 3, NULL, 16) : 0;
    uint64_t h = 0xcbf29ce484222325ull;
    for (const uint8_t *q = p; *q; q++) { int64_t v = (int8_t)*q; if ((uint8_t)(*q - 0x41) < 26) v = (int32_t)v + 0x20; h = (h ^ (uint64_t)v) * 0x100000001b3ull; }
    return h;
}
typedef struct { uint64_t tab, ents, sig; uint32_t n, cap; uint64_t *keys; uint32_t *vals; } NameIdx;   /* vals: entry index + 1 */
static NameIdx name_idx[8]; static int name_idx_next; static pthread_mutex_t name_idx_mu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t table_sig(uint64_t ents, uint32_t n) {
    uint64_t s = ents * 0x9e3779b97f4a7c15ull ^ n;
    for (uint32_t i = 0; i < n; i++) { uint64_t e = ents + (uint64_t)i * 0x128; s = (s ^ ld32(e + 0x14)) * 0x100000001b3ull; s = (s ^ ld64(e + 0x18)) * 0x100000001b3ull; }
    return s;
}
uint64_t rt_name_table_lookup(uint64_t tab, uint64_t want) {
    uint32_t n = ld16(tab + 0x1c); uint64_t ents = ld64(tab + 0x38);
    if (!n) return 0;
    uint64_t sig = table_sig(ents, n), r = 0;
    pthread_mutex_lock(&name_idx_mu);
    NameIdx *ix = NULL;
    for (int k = 0; k < 8; k++) if (name_idx[k].tab == tab) ix = &name_idx[k];
    if (!ix || ix->sig != sig || ix->ents != ents || ix->n != n) {
        if (!ix) { ix = &name_idx[name_idx_next++ & 7]; }
        free(ix->keys); free(ix->vals);
        uint32_t total = 0; for (uint32_t i = 0; i < n; i++) total += ld32(ents + (uint64_t)i * 0x128 + 0x14);
        uint32_t cap = 16; while (cap < total * 2 + 16) cap <<= 1;
        ix->keys = calloc(cap, 8); ix->vals = calloc(cap, 4); ix->cap = cap; ix->tab = tab; ix->ents = ents; ix->n = n; ix->sig = sig;
        for (uint32_t i = 0; i < n; i++) {
            uint64_t e = ents + (uint64_t)i * 0x128; uint32_t cnt = ld32(e + 0x14); uint64_t names = ld64(e + 0x18);
            for (uint32_t j = 0; j < cnt; j++) {
                uint64_t h = names ? name_hash((const uint8_t *)HP(names + (uint64_t)j * 64)) : 0;
                uint32_t sl = (uint32_t)(h * 0x9e3779b97f4a7c15ull >> 32) & (cap - 1);
                while (ix->vals[sl] && ix->keys[sl] != h) sl = (sl + 1) & (cap - 1);
                if (!ix->vals[sl]) { ix->keys[sl] = h; ix->vals[sl] = (i & 0xffff) + 1; }   /* first entry wins, like the scan */
            }
        }
    }
    uint32_t sl = (uint32_t)(want * 0x9e3779b97f4a7c15ull >> 32) & (ix->cap - 1);
    while (ix->vals[sl]) { if (ix->keys[sl] == want) { r = ents + (uint64_t)(ix->vals[sl] - 1) * 0x128; break; } sl = (sl + 1) & (ix->cap - 1); }
    pthread_mutex_unlock(&name_idx_mu);
    return r;
}
const char *rt_host_path(const char *g, char *out, size_t n);
static volatile int rt_shard_stuck = 0;   /* set by the shard FS poll hook while a read context makes no progress */
/* ---------------- extra engine job workers ([perf] engine_workers, default 6) ----------------
 * The engine runs its job system on two workers (thread contexts 2 Worker0 / 3 Worker1, worker index = context - 2).
 * The active count img+0x6f04368 follows the int dvar 0x25f9d7317ab629d3 (dvar node via GOT img+0x565b2f0, value
 * +0x28; per-frame check 0x16676bc, boot setter 0x16672f4). Inactive workers park on a wake event: an array of only
 * two 0x60-byte events at img+0x6190888 (wait 0x134a868, set 0x134a8c0, reset 0x134a8d8).
 * Extra workers 2..5 run the engine's own worker function 0x1666d40 on four thread contexts this port never starts
 * (43 "Cornmeal", 46 "Memory Tracker", 53 "Umbra collection build", 54 "WebView System heartbeat timeout": every
 * per-context table has their slots; nothing compares against them but <= 54 bounds checks), with their own wake
 * events here. The worker function gets its context as argument: the hook maps them to 4..7
 * (index 2..5). Details: Project progress-2026-11-28-workers4.md. */
static uint64_t rt_now_us(void) {
#ifdef _WIN32
    static double f = 0; LARGE_INTEGER q; if (f == 0) { LARGE_INTEGER fr; QueryPerformanceFrequency(&fr); f = 1e6 / (double)fr.QuadPart; }
    QueryPerformanceCounter(&q); return (uint64_t)((double)q.QuadPart * f);
#else
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000;
#endif
}
/* ---------------- private temp stacks (PMem) for the extra workers and the asynchronous LUI job ----------------
 * The engine's "PMem GAME" temp stack (alloc 0x17159e0, free 0x1715a2c; 1.75 MB, ends at img+0x7141a08 / +0x7141a20,
 * lock img+0x71419c8) is double-ended: the main thread allocates at one end, any other thread at the other end, strictly
 * LIFO per end. More threads using the non-main end at the same time (the four extra job workers, the LUI job of
 * [perf] ui_async) free out of order and overflow it: "Memory Error: 12202 - 16" (0x171f040), seen on Worker4 while it
 * ran Lua during zone loading. Each such thread gets a stack of its own here (LIFO within the thread). The engine's
 * workers 0/1 and every other thread keep the engine's stack. WZM_PRIVATE_PMEM=0 / [debug] lui_stack=0 turn it off. */
static __thread int lui_job_thread = 0, wx_extra_thread = 0, wx_extra_idx = -1, pstk_idx = -1;
#define PSTK_N 8
#define PSTK_SIZE (8ull << 20)
static struct { uint8_t *base; volatile uint64_t top; } pstk[PSTK_N];
static volatile int pstk_n = 0;
static int lui_stack_on(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("WZM_PRIVATE_PMEM"); on = !(e && !strcmp(e, "0")); }
    return on;
}
static int pstk_mine(void) {   /* this thread's private stack index, created on first use */
    if (pstk_idx >= 0) return pstk_idx;
    int i = __atomic_fetch_add(&pstk_n, 1, __ATOMIC_ACQ_REL);
    if (i >= PSTK_N) return pstk_idx = -2;
#ifdef _WIN32
    pstk[i].base = VirtualAlloc(NULL, PSTK_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    pstk[i].base = aligned_alloc(4096, PSTK_SIZE);
#endif
    pstk[i].top = 0;
    return pstk_idx = pstk[i].base ? i : -2;
}
static uint64_t lui_stack_alloc(uint64_t size) {
    int i = pstk_mine(); if (i < 0) return 0;
    if (pstk[i].top + size > PSTK_SIZE) { static int said; if (!said++) fprintf(stderr, "[pmem] private temp stack full (%llu MB): falling back to the engine's\n", (unsigned long long)(PSTK_SIZE >> 20)); return 0; }
    uint64_t p = (uint64_t)(uintptr_t)pstk[i].base + pstk[i].top; pstk[i].top += size; return p;
}
static int lui_stack_owns(uint64_t p) {
    for (int i = 0; i < PSTK_N && i < pstk_n; i++) if (pstk[i].base && p >= (uint64_t)(uintptr_t)pstk[i].base && p < (uint64_t)(uintptr_t)pstk[i].base + PSTK_SIZE) return 1;
    return 0;
}
static void lui_stack_free(uint64_t p) {
    for (int i = 0; i < PSTK_N && i < pstk_n; i++) if (pstk[i].base && p >= (uint64_t)(uintptr_t)pstk[i].base && p < (uint64_t)(uintptr_t)pstk[i].base + PSTK_SIZE) {
        uint64_t o = p - (uint64_t)(uintptr_t)pstk[i].base; if (o < pstk[i].top) pstk[i].top = o; return; }
}
#define WX_MAX 4                                   /* extra workers (indices 2..5) */
/* Engine thread contexts for the extra workers. They must be contexts the engine never starts itself: 43 Cornmeal,
 * 46 Memory Tracker, 53 "Umbra collection build" and 54 WebView heartbeat are real engine threads. Taking 53 stopped
 * the Umbra build job from ever running (job flag img+0xab4b8a0 stuck at 1, region set img+0xbb53f34 stuck at 2), so
 * Rebirth's cell zones (mp_mgl_escape4_cg_*_tr) never replaced the coarse low tiles (2026-12-06, the "slab" buildings).
 * 39..42 are "PSO Worker12..15"; this build starts 4 PSO workers (contexts 27..30, count img+0x7c97654). */
static const int wx_ctx[WX_MAX] = { 39, 40, 41, 42 };
static uint8_t wx_ev[WX_MAX][0x60] __attribute__((aligned(64)));
static char wx_name[WX_MAX][16] = { "Worker2", "Worker3", "Worker4", "Worker5" };
static volatile int wx_spawned = 0;
static volatile int g_wx_registered = 0;
static int wx_want(void) {                         /* wanted active worker count, 2..6 (2 = the engine's own) */
    static int v = -1, sgen = -1; static uint32_t next = 0;
    extern int rt_settings_gen(void);
    int g = rt_settings_gen();
#ifdef _WIN32
    uint32_t now = GetTickCount(); SYSTEM_INFO si; GetSystemInfo(&si); int ncpu = (int)si.dwNumberOfProcessors;
#else
    uint32_t now = (uint32_t)time(NULL) * 1000u; int ncpu = (int)sysconf(_SC_NPROCESSORS_ONLN);
#endif
    if (v < 0 || g != sgen || (int32_t)(now - next) >= 0) {
        extern int rt_setting_int(const char *, const char *, int);
        const char *e = getenv("WZM_ENGINE_WORKERS");
        int def_w = __atomic_load_n(&g_wx_registered, __ATOMIC_ACQUIRE) ? 4 : 6;
        int n = e ? atoi(e) : rt_setting_int("perf", "engine_workers", def_w);
        if (n < 2) n = 2;
        if (n > 2 + WX_MAX) n = 2 + WX_MAX;
        if (ncpu < n + 2) n = ncpu - 2 < 2 ? 2 : ncpu - 2;   /* leave the main thread and one more core free */
        if (!wx_spawned && n > 2) n = 2;           /* no extra threads (spawn failed or not yet): engine default */
        v = n; sgen = g; next = now + 1000;
    }
    return v;
}
static void wx_spawn(Ctx *c) {
    extern int rt_setting_int(const char *, const char *, int);
    const char *e = getenv("WZM_ENGINE_WORKERS");
    int n = e ? atoi(e) : rt_setting_int("perf", "engine_workers", 6);
    if (n <= 2 || wx_spawned) return;
    uint64_t sv[31]; memcpy(sv, c->x, sizeof sv); uint64_t lr = c->x[30];
    uint64_t w0 = IMG(0x6195ea8) + 2 * 0x28;       /* Worker0's descriptor: stack size, priority, affinity */
    int ok = 0;
    for (int i = 0; i < WX_MAX; i++) {
        c->x[0] = 0; c->x[1] = 0; c->x[2] = (uint64_t)(uintptr_t)wx_ev[i]; c->x[30] = 0;
        rt_call(c, IMG(0x1709db8));                /* event init, as 0x134a8f0 does for events 0 and 1 */
        uint64_t d = IMG(0x6195ea8) + (uint64_t)wx_ctx[i] * 0x28;
        st64(d + 8, (uint64_t)(uintptr_t)wx_name[i]);
        st32(d + 0x10, ld32(w0 + 0x10)); st32(d + 0x14, ld32(w0 + 0x14)); st32(d + 0x18, ld32(w0 + 0x18));
        st32(d + 0x1c, ld32(w0 + 0x1c)); st8(d + 0x20, ld8(w0 + 0x20));
        c->x[0] = d; c->x[1] = IMG(0x1666d40); c->x[2] = 1; c->x[30] = 0;
        rt_call(c, IMG(0x17096ec));                /* the engine's thread spawn (descriptor, function) */
        if (c->x[0] & 1) ok++;
        else fprintf(stderr, "[workers] could not start extra worker %d (context %d)\n", i + 2, wx_ctx[i]);
    }
    memcpy(c->x, sv, sizeof sv); c->x[30] = lr;
    if (ok == WX_MAX) { wx_spawned = 1; fprintf(stderr, "[workers] %d extra engine workers started (contexts %d, %d, %d, %d); active count follows [perf] engine_workers = %d\n", WX_MAX, wx_ctx[0], wx_ctx[1], wx_ctx[2], wx_ctx[3], n); }
}
static void wx_event(Ctx *c, int idx, uint64_t fn) {   /* guest event call on extra event idx (2..) */
    uint64_t sv[31]; memcpy(sv, c->x, sizeof sv);
    c->x[0] = (uint64_t)(uintptr_t)wx_ev[idx - 2]; c->x[30] = 0;
    rt_call(c, IMG(fn));
    memcpy(c->x, sv, sizeof sv);
}

/* Version-agnostic target-registered engine_workers support (used by targets that register RtWorkersConfig). */
static RtWorkersConfig g_wx_cfg;
static uint64_t g_wx_futex_ev[WX_MAX] __attribute__((aligned(64)));

void rt_workers_register(const RtWorkersConfig *cfg) {
    if (!cfg || !cfg->worker_fn || !cfg->thread_spawn || !cfg->desc_table) return;
    g_wx_cfg = *cfg;
    __atomic_store_n(&g_wx_registered, 1, __ATOMIC_RELEASE);
}

void rt_workers_on_boot(Ctx *c) {
    if (!__atomic_load_n(&g_wx_registered, __ATOMIC_ACQUIRE) || wx_spawned) return;
    extern int rt_setting_int(const char *, const char *, int);
    const char *e = getenv("WZM_ENGINE_WORKERS");
    int n = e ? atoi(e) : rt_setting_int("perf", "engine_workers", 4);
    if (n <= 2) return;
    uint64_t sv[31]; memcpy(sv, c->x, sizeof sv); uint64_t lr = c->x[30];
    uint64_t w0 = IMG(g_wx_cfg.desc_table) + 2ull * g_wx_cfg.desc_stride;
    int ok = 0;
    for (int i = 0; i < WX_MAX; i++) {
        if (g_wx_cfg.use_futex_wake) {
            __atomic_store_n(&g_wx_futex_ev[i], 0ull, __ATOMIC_RELEASE);
        } else if (g_wx_cfg.event_init_fn) {
            c->x[0] = 0; c->x[1] = 0; c->x[2] = (uint64_t)(uintptr_t)wx_ev[i]; c->x[30] = 0;
            rt_call(c, IMG(g_wx_cfg.event_init_fn));
        }
        uint64_t d = IMG(g_wx_cfg.desc_table) + (uint64_t)g_wx_cfg.ctx_ids[i] * g_wx_cfg.desc_stride;
        st64(d + 8, (uint64_t)(uintptr_t)wx_name[i]);
        if (g_wx_cfg.desc_copy_len > 0) {
            memcpy(HP(d + g_wx_cfg.desc_copy_off), HP(w0 + g_wx_cfg.desc_copy_off), g_wx_cfg.desc_copy_len);
        }
        c->x[0] = d; c->x[1] = IMG(g_wx_cfg.worker_fn); c->x[2] = 1; c->x[30] = 0;
        rt_call(c, IMG(g_wx_cfg.thread_spawn));
        if (c->x[0] & 1) ok++;
        else fprintf(stderr, "[workers] could not start extra worker %d (context %d)\n", i + 2, g_wx_cfg.ctx_ids[i]);
    }
    memcpy(c->x, sv, sizeof sv); c->x[30] = lr;
    if (ok == WX_MAX) {
        wx_spawned = 1;
        fprintf(stderr, "[workers] %d extra engine workers started (contexts %d, %d, %d, %d); active count follows [perf] engine_workers = %d\n",
                WX_MAX, g_wx_cfg.ctx_ids[0], g_wx_cfg.ctx_ids[1], g_wx_cfg.ctx_ids[2], g_wx_cfg.ctx_ids[3], n);
        fflush(stderr);
    }
}

void rt_workers_on_frame(Ctx *c) {
    (void)c;
    if (!__atomic_load_n(&g_wx_registered, __ATOMIC_ACQUIRE) || !g_wx_cfg.dvar_got) return;
    int n = wx_want();
    uint64_t slot = ld64(IMG(g_wx_cfg.dvar_got));
    if (!slot || IsBadReadPtr((void *)(uintptr_t)slot, 8)) return;
    uint64_t node = ld64(slot);
    if (!node || IsBadWritePtr((void *)(uintptr_t)(node + 0x28), 0x18)) return;
    static int raised = 0;
    if (n > 2 && (int32_t)ld32(node + 0x28) != n) {
        st32(node + 0x28, (uint32_t)n);
        st32(node + 0x38, (uint32_t)n);
        raised = 1;
    } else if (n <= 2 && raised && (int32_t)ld32(node + 0x28) > 2) {
        st32(node + 0x28, 2);
        st32(node + 0x38, 2);
        raised = 0;
    }
}

int rt_workers_on_entry(Ctx *c) {
    if (!__atomic_load_n(&g_wx_registered, __ATOMIC_ACQUIRE)) return 0;
    for (int i = 0; i < WX_MAX; i++) {
        if ((uint32_t)c->x[0] == (uint32_t)g_wx_cfg.ctx_ids[i]) {
            c->x[0] = (uint64_t)(4 + i);
            wx_extra_thread = 1;
            wx_extra_idx = i;
            return 1;
        }
    }
    return 0;
}

int rt_workers_extra_index(void) { return wx_extra_idx; }

int rt_workers_on_wake(Ctx *c, int op) {
    if (!__atomic_load_n(&g_wx_registered, __ATOMIC_ACQUIRE)) return 0;
    int idx = (int32_t)c->x[0];
    if (idx < 2) return 0;
    if (idx >= 2 + WX_MAX || !wx_spawned) return 1;
    if (g_wx_cfg.use_futex_wake) {
        uint64_t *ev = &g_wx_futex_ev[idx - 2];
        if (op == 0) { /* wait */
            __atomic_add_fetch((volatile uint32_t *)HP(IMG(g_wx_cfg.sleep_cnt)), 1, __ATOMIC_SEQ_CST);
            uint64_t prev = __atomic_fetch_and(ev, ~1ull, __ATOMIC_ACQ_REL);
            if (!(prev & 1ull) && g_wx_cfg.wake_wait_fn) {
                uint64_t sv[31]; memcpy(sv, c->x, sizeof sv);
                c->x[0] = (uint64_t)(uintptr_t)ev; c->x[30] = 0;
                rt_call(c, IMG(g_wx_cfg.wake_wait_fn));
                memcpy(c->x, sv, sizeof sv);
            }
            __atomic_sub_fetch((volatile uint32_t *)HP(IMG(g_wx_cfg.sleep_cnt)), 1, __ATOMIC_SEQ_CST);
        } else if (op == 1) { /* set */
            uint64_t prev = __atomic_fetch_or(ev, 1ull, __ATOMIC_ACQ_REL);
            if ((prev >> 32) != 0 && g_wx_cfg.wake_set_fn) {
                uint64_t sv[31]; memcpy(sv, c->x, sizeof sv);
                c->x[0] = (uint64_t)(uintptr_t)ev; c->x[30] = 0;
                rt_call(c, IMG(g_wx_cfg.wake_set_fn));
                memcpy(c->x, sv, sizeof sv);
            }
        } else { /* reset */
            __atomic_fetch_and(ev, ~1ull, __ATOMIC_ACQ_REL);
        }
        return 1;
    }
    if (op == 0) {
        __atomic_add_fetch((volatile uint32_t *)HP(IMG(g_wx_cfg.sleep_cnt)), 1, __ATOMIC_SEQ_CST);
        wx_event(c, idx, g_wx_cfg.wake_wait_fn);
        __atomic_sub_fetch((volatile uint32_t *)HP(IMG(g_wx_cfg.sleep_cnt)), 1, __ATOMIC_SEQ_CST);
    } else {
        wx_event(c, idx, op == 1 ? g_wx_cfg.wake_set_fn : g_wx_cfg.wake_reset_fn);
    }
    return 1;
}

/* bl __emutls_get_address from translated code (arm64rec.py): only x0 in and out, no register write-back around it.
 * The compiler-runtime helper follows the AArch64 ABI (it clobbers only caller-saved registers and keeps sp).
 * Lock-free _Thread_local fast path: single atomic-acquire index load + direct thread-local table index. */
uint64_t rt_emutls(Ctx *c, uint64_t k) {
#ifdef WZM_TARGET_452
    (void)c;
    struct EmutlsCtrl { uint64_t size, align, offset; uint64_t value; };
    struct EmutlsCtrl *ctrl = (struct EmutlsCtrl *)HP(k);
    static _Thread_local uint64_t *tls_arr;
    static _Thread_local size_t tls_cap;

    uint64_t idx = __atomic_load_n(&ctrl->offset, __ATOMIC_ACQUIRE);
    if (__builtin_expect(idx != 0 && idx < tls_cap && tls_arr[idx] != 0, 1))
        return tls_arr[idx];

    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static pthread_key_t tls_key;
    static int key_ready;
    if (!__atomic_load_n(&key_ready, __ATOMIC_ACQUIRE)) {
        pthread_mutex_lock(&mu);
        if (!key_ready) { pthread_key_create(&tls_key, free); __atomic_store_n(&key_ready, 1, __ATOMIC_RELEASE); }
        pthread_mutex_unlock(&mu);
    }
    if (!idx) {
        static uint64_t next_idx = 1;
        pthread_mutex_lock(&mu);
        if (!(idx = ctrl->offset)) { idx = next_idx++; __atomic_store_n(&ctrl->offset, idx, __ATOMIC_RELEASE); }
        pthread_mutex_unlock(&mu);
    }
    if (idx >= tls_cap) {
        size_t ncap = tls_cap ? tls_cap * 2 : 64;
        while (ncap <= idx) ncap *= 2;
        uint64_t *narr = calloc(ncap, sizeof *narr);
        if (tls_arr) { memcpy(narr, tls_arr, tls_cap * sizeof *tls_arr); free(tls_arr); }
        tls_arr = narr;
        tls_cap = ncap;
        pthread_setspecific(tls_key, narr);
    }
    if (!tls_arr[idx]) {
        size_t align = ctrl->align ? (size_t)ctrl->align : 8;
        if (align < sizeof(void *)) align = sizeof(void *);
        size_t sz = (size_t)ctrl->size;
        uint8_t *obj = rt_galloc(sz, align);
        if (ctrl->value) memcpy(obj, HP(ctrl->value), sz);
        else if (sz) memset(obj, 0, sz);
        tls_arr[idx] = (uint64_t)(uintptr_t)obj;
    }
    return tls_arr[idx];
#else
    static __thread uint64_t ek[64], ev[64];
    unsigned h = (unsigned)(k >> 4) & 63;
    if (ek[h] == k && ev[h]) return ev[h];
    uint64_t sv[31]; memcpy(sv, c->x, sizeof sv);
    c->x[0] = k; c->x[30] = 0; rt_call(c, IMG(0x54dd704));
    uint64_t r = c->x[0];
    memcpy(c->x, sv, sizeof sv);
    if (r) { ek[h] = k; ev[h] = r; }
    return r;
#endif
}
static __attribute__((noinline)) int rt_fn_hook_slow(Ctx *c, uint64_t off) {   /* every other hook ([hookfast] below) */
    char b[2300];
    switch (off) {
    case 0x1cb830c: {   /* LUI (Lua UI / HUD) frame update (called from the client frame 0x1ad0ce8): ~24 % of the main thread in
                         * Verdansk at ~180 fps. [perf] ui_rate = N (Hz, 0 = every frame) runs it at most N times a second;
                         * skipped frames keep the last UI state. Re-read every second. */
        static int hz = -1; static uint64_t next_cfg = 0, last = 0; uint64_t now = rt_now_us();
        if (now >= next_cfg) { extern int rt_setting_int(const char *, const char *, int); const char *e = getenv("WZM_UI_RATE");
                               hz = e ? atoi(e) : rt_setting_int("perf", "ui_rate", 0); next_cfg = now + 1000000; }
        if (hz <= 0) return 0;
        uint64_t period = 1000000ull / (uint64_t)hz;
        if (last && now - last < period - period / 8) return 1;
        last = now;
        return 0;
    }
    case 0x166c55c: {   /* job system "help while waiting": 0x166c55c(pred, arg, from, to) runs jobs of ANY type until pred(arg).
                         * Waiting for one job type (0x1666760: pred 0x166caf8, arg = &type) the main thread picks up unrelated,
                         * often long jobs (~17 % of its time in Verdansk) while 4-6 workers have capacity left.
                         * [perf] main_jobs = 0: the main thread only runs jobs of the type it waits for (and spins otherwise);
                         * after 3 ms without the type finishing it falls back to the engine's helping. 1 = engine behaviour. */
        if (c->x[0] != IMG(0x166caf8)) return 0;
        static __thread int is_main = -1;
        if (is_main < 0) { uint64_t sv[31]; memcpy(sv, c->x, sizeof sv); c->x[30] = 0; rt_call(c, IMG(0x17091dc));
                           is_main = (uint32_t)c->x[0] == 0; memcpy(c->x, sv, sizeof sv); }
        if (!is_main) return 0;
        static int mode = -1; static uint64_t next_cfg = 0; uint64_t now = rt_now_us();
        if (now >= next_cfg) { extern int rt_setting_int(const char *, const char *, int); const char *e = getenv("WZM_MAIN_JOBS");
                               mode = e ? atoi(e) : rt_setting_int("perf", "main_jobs", 1); next_cfg = now + 1000000; }
        if (mode != 0) return 0;
        int32_t T = (int32_t)ld32(c->x[1]);
        if (T < 0 || T >= 274) return 0;
        uint64_t cnt = IMG(0x6e47400) + (uint64_t)T * 0xc0 + 0x10;
        uint64_t sv[31]; memcpy(sv, c->x, sizeof sv); uint64_t t0 = now;
        int done = 0;
        for (int spins = 0;; spins++) {
            if ((int32_t)__atomic_load_n((volatile uint32_t *)HP(cnt), __ATOMIC_ACQUIRE) < 1) { done = 1; break; }
            c->x[0] = (uint64_t)(uint32_t)T; c->x[30] = 0; rt_call(c, IMG(0x166cb50));   /* run one job of type T */
            if (!(c->x[0] & 1)) {
#ifdef _WIN32
                YieldProcessor();
#endif
                if ((spins & 63) == 63 && rt_now_us() - t0 > 3000) break;
            }
        }
        memcpy(c->x, sv, sizeof sv);
        if (done) { __atomic_thread_fence(__ATOMIC_SEQ_CST); return 1; }
        return 0;
    }
    case 0x1e95634: {   /* asynchronous LUI job (job 0x87 handler): mark this thread while it runs (temp-stack fix below) */
        static __thread int inside = 0;
        if (inside) return 0;                              /* the re-entered call: the engine's handler itself */
        int delay = 0; if (WZM_DEV) { extern int rt_setting_int(const char *, const char *, int); delay = rt_setting_int("debug", "lui_job_delay_ms", 0); }
        inside = 1; lui_job_thread = 1;
        uint64_t sv[31]; memcpy(sv, c->x, sizeof sv); uint64_t lr = c->x[30];
        rt_call(c, IMG(0x1e95634));
        if (delay > 0) {   /* dev: stretch the job so it overlaps other threads' temp allocations (reproduces 12202) */
#ifdef _WIN32
            Sleep((DWORD)delay);
#endif
        }
        memcpy(c->x + 19, sv + 19, (29 - 19) * sizeof(uint64_t)); c->x[30] = lr;
        lui_job_thread = 0; inside = 0;
        return 1;
    }
    case 0x20e2924: {   /* gamepad view-angle update(client) (WZM 3.10): once per user command on the main thread, called by all three
                         * command builders (0x20dd9a4, 0x20df820, 0x43de9e4). It decodes the client's view angles (cl =
                         * [[img+0x5657a00]][client]; pitch cl+0x42c, yaw +0x430, roll +0x434, each stored XOR (t * (t + 2)) with
                         * t = key ^ (low 32 bits of the field address), key at cl+0x132ec), adds the right stick's turn, steps the
                         * key by [cl+0x50] and stores them again. Mouse aim ([input] mouse_aim = direct, shims_window.c) runs it
                         * first and then adds the mouse counts to the angles with the new key: 1:1, no stick in between. */
        static __thread int inside = 0;
        if (inside) return 0;                                         /* the re-entered call: the game's own function */
        int client = (int)(int32_t)c->x[0];
        uint64_t cl = 0;
        if (client >= 0 && client < 4) { uint64_t arr = *(uint64_t *)HP(rt_img_base + 0x5657a00); if (arr) cl = *(uint64_t *)(uintptr_t)(arr + (uint64_t)client * 8); }
        uint32_t key0 = cl ? *(volatile uint32_t *)(uintptr_t)(cl + 0x132ec) : 0;
        inside = 1;
        uint64_t sv[31]; memcpy(sv, c->x, sizeof sv); uint64_t lr = c->x[30];
        rt_call(c, IMG(0x20e2924));
        memcpy(c->x + 19, sv + 19, (29 - 19) * sizeof(uint64_t)); c->x[30] = lr;
        inside = 0;
        extern void rt_kbm_look_seen(void); extern int rt_kbm_look_take(float *dpitch, float *dyaw);
        rt_kbm_look_seen();
        { /* prompts: the game resolves "[{+frag}]" once per text; when keyboard + mouse <-> controller changes, let it resolve
           * them again (LUI directive invalidation 0x1cb9630(controller), as the game's own input-type change 0x1cb91fc does,
           * with the same phase flag at img+0x5f81018), so the 0x1f6e05c hook can swap the buttons for keys */
          extern int rt_kbm_prompt_state(void); static int last = 0; int st = rt_kbm_prompt_state();
          if (st != last && client == 0) { last = st;
              volatile uint32_t *ph = (volatile uint32_t *)HP(rt_img_base + 0x5f81018); uint32_t ph0 = *ph;
              uint64_t sv2[31]; memcpy(sv2, c->x, sizeof sv2);
              if (ph0 != 0 && ph0 != 1) *ph = 1;
              c->x[0] = 0; c->x[30] = 0; rt_call(c, IMG(0x1cb9630));
              if (ph0 != 0 && ph0 != 1) *ph = 2;
              memcpy(c->x, sv2, sizeof sv2);
              char b[120]; snprintf(b, sizeof b, "prompts now show %s", st ? "keyboard + mouse keys" : "controller buttons"); hook_line("kbm", b); } }
        float dp = 0, dy = 0;
        if (!rt_kbm_look_take(&dp, &dy) || !cl || (!dp && !dy)) return 1;
        uint32_t key = *(volatile uint32_t *)(uintptr_t)(cl + 0x132ec);
        if (key == key0 && *(volatile uint32_t *)(uintptr_t)(cl + 0x50) != 0) return 1;   /* the game skipped the update (view frozen): drop */
        { float pr = *(volatile float *)HP(rt_img_base + 0xb82081c);   /* rendered pitch: do not push past the game's +-85 */
          if (pr == pr && pr > -100 && pr < 100) { if (dp > 0 && pr + dp > 85.0f) dp = pr < 85.0f ? 85.0f - pr : 0; if (dp < 0 && pr + dp < -85.0f) dp = pr > -85.0f ? -85.0f - pr : 0; } }
        float add[2] = { dp, dy };
        for (int i = 0; i < 2; i++) { if (!add[i]) continue;
            uint64_t fa = cl + 0x42c + 4 * (uint64_t)i; uint32_t t = key ^ (uint32_t)fa, m = t * (t + 2u);
            uint32_t bits = *(volatile uint32_t *)(uintptr_t)fa ^ m; float f; memcpy(&f, &bits, 4);
            if (f != f) continue;
            f += add[i]; memcpy(&bits, &f, 4); *(volatile uint32_t *)(uintptr_t)fa = bits ^ m; }
        { static int n = 0; if (n < 3) { n++; char b[160]; snprintf(b, sizeof b, "mouse turns the view directly (pitch %+.3f, yaw %+.3f deg this command, client %d)", dp, dy, client); hook_line("aim", b); } }
        return 1;
    }
    case 0x207f910: {   /* gamepad move(client, cmd, ?, ?): runs once per user command on the main thread, before the command
                         * takes the client's view angles. Mouse aim ([input] mouse_aim = native) adds the mouse movement to
                         * those angles here: cl = [[img+0x5657a00]][client]; angles at cl+0x42c/+0x430/+0x434, each stored
                         * XOR (t * (t + 2)) with t = key ^ (low 32 bits of the field address), key at cl+0x132ec (the game
                         * changes the key every frame, so decode + add + encode happen here, on its thread).
                         * [debug] ang_d0 / ang_d1 / ang_d2: constant test values per call. */
        extern int rt_kbm_gyro_take(float *pitch, float *yaw);
        static int gen = -1; static float td[3]; extern int rt_settings_gen(void); extern const char *rt_setting(const char *, const char *, const char *);
        int g = rt_settings_gen(); if (g != gen) { gen = g; td[0] = (float)atof(rt_setting("debug", "ang_d0", "0")); td[1] = (float)atof(rt_setting("debug", "ang_d1", "0")); td[2] = (float)atof(rt_setting("debug", "ang_d2", "0")); }
        float p = 0, y = 0; int have = rt_kbm_gyro_take(&p, &y);
        float add[3] = { p + td[0], y + td[1], td[2] };
        { static uint64_t calls, last_t; calls++; uint64_t now = rt_now_us();   /* how often the game calls this (test) */
          if (now - last_t > 5000000) { fprintf(stderr, "[aim] gamepad move called %llu times (client %d)\n", (unsigned long long)calls, (int)(int32_t)c->x[0]); last_t = now; } }
        if (!add[0] && !add[1] && !add[2]) return 0;
        int client = (int)(int32_t)c->x[0]; if (client < 0 || client > 3) return 0;
        uint64_t arr = *(uint64_t *)HP(rt_img_base + 0x5657a00); if (!arr) return 0;
        uint64_t cl = *(uint64_t *)(uintptr_t)(arr + (uint64_t)client * 8); if (!cl) return 0;
        uint32_t key = *(volatile uint32_t *)(uintptr_t)(cl + 0x132ec);
        for (int i = 0; i < 3; i++) { if (!add[i]) continue;
            uint64_t fa = cl + 0x42c + 4 * (uint64_t)i; uint32_t t = key ^ (uint32_t)fa, m = t * (t + 2u);
            uint32_t bits = *(volatile uint32_t *)(uintptr_t)fa ^ m; float f; memcpy(&f, &bits, 4); f += add[i]; memcpy(&bits, &f, 4);
            *(volatile uint32_t *)(uintptr_t)fa = bits ^ m; }
        { static int n = 0; if (n < 6) { n++; float v[3]; for (int i = 0; i < 3; i++) { uint64_t fa = cl + 0x42c + 4 * (uint64_t)i; uint32_t t = key ^ (uint32_t)fa, m = t * (t + 2u), bits = *(volatile uint32_t *)(uintptr_t)fa ^ m; memcpy(&v[i], &bits, 4); }
            fprintf(stderr, "[aim] view angles += %.3f %.3f %.3f -> %.3f %.3f %.3f (client %d)\n", add[0], add[1], add[2], v[0], v[1], v[2], client); } }
        (void)have; return 0;
    }
    case 0x28926d0: {   /* look delta source(out pitch, out yaw, msec) — the game's gyro / touch-look input, added to the
                         * right stick's look values (0x20800e0, 0x2080648). Mouse aim ([input] mouse_aim = native) puts the
                         * mouse movement here. [debug] gyro_pitch / gyro_yaw: constant test values per call. */
        extern int rt_kbm_gyro_take(float *pitch, float *yaw);
        static int gen = -1; static float tp, ty; extern int rt_settings_gen(void); extern const char *rt_setting(const char *, const char *, const char *);
        int g = rt_settings_gen(); if (g != gen) { gen = g; tp = (float)atof(rt_setting("debug", "gyro_pitch", "0")); ty = (float)atof(rt_setting("debug", "gyro_yaw", "0")); }
        float p = 0, y = 0; int have = rt_kbm_gyro_take(&p, &y);
        if (!have && !tp && !ty) return 0;
        *(float *)(uintptr_t)c->x[0] = p + tp; *(float *)(uintptr_t)c->x[1] = y + ty;
        { static int n = 0; if (n < 3) { n++; char b[120]; snprintf(b, sizeof b, "look input from the port (pitch %.3f, yaw %.3f, %llu ms)", p + tp, y + ty, (unsigned long long)c->x[2]); hook_line("aim", b); } }
        c->x[0] = 1; return 1;
    }
    case 0x21efd58: { extern int lab_hb_hook(Ctx *c); return lab_hb_hook(c); }   /* [humanbots] bot user command: human-like layer (lab_offline.c) */
    case 0x40789c0: case 0x4070928: case 0x4070b64: case 0x40a4a90: {   /* Lab BR: squad placement, bot guns, downed protection */
        extern int lab_br_hook(Ctx *c, uint64_t off); return lab_br_hook(c, off); }
    case 0x19a6480: {   /* cinematic (Bink) playback request: logged (BR infil video investigation) */
        static int n = 0; char b[300], nm[80] = ""; uint64_t a0 = c->x[0];
        if (a0 && !IsBadReadPtr((void *)(uintptr_t)a0, 64)) { const char *q = (const char *)(uintptr_t)a0; int k = 0;
            for (; k < 79 && q[k] >= 32 && q[k] < 127; k++) nm[k] = q[k]; nm[k] = 0; }
        if (n++ < 40) { snprintf(b, sizeof b, "cinematic request x0 %#llx \"%s\" x1 %#llx x2 %#llx x3 %#llx (lr %#llx)", (unsigned long long)a0, nm,
                                 (unsigned long long)c->x[1], (unsigned long long)c->x[2], (unsigned long long)c->x[3], (unsigned long long)(c->x[30] - rt_img_base)); hook_line("cine", b); }
        return 0;
    }
    case 0x2a34214: { extern int lab_variant_exists(Ctx *c); return lab_variant_exists(c); }
    case 0x1f58c8c: { extern int lab_mapready_diag(Ctx *c); return lab_mapready_diag(c); }   /* map-ready diagnostics */
#if WZM_OLDMAPS
    case 0x199a694: {   /* [oldmap] visibility job: visible-surface bitset -> draw list (x2 = {bitset, ...}, w3..w4 = the surface
                         * range of one category, x5 -> category at +0x20). Converted older maps keep their 2.11 Umbra data, which
                         * gives a wrong visible set in 3.10 (Luxury: street, facades, ground missing in some views). For them
                         * every surface of the range is marked visible before the list is made; the GPU frustum / occlusion
                         * culling of the surfaces still runs. WZM_OLDMAP_ALLSURF=0 turns it off. */
        extern volatile int rt_oldmap_live;
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_OLDMAP_ALLSURF"); on = !(e && !strcmp(e, "0")); }
        if (!on || !rt_oldmap_live || !c->x[2]) return 0;
        uint32_t lo = (uint32_t)c->x[3], hi = (uint32_t)c->x[4];
        uint64_t bs = *(uint64_t *)HP(c->x[2]);
        uint32_t cat = c->x[5] ? *(uint32_t *)HP(c->x[5] + 0x20) : 0;
        static volatile long n; long k = InterlockedIncrement(&n);
        if (k <= 12 || (k % 20000) == 0) { snprintf(b, sizeof b, "converted map: surfaces %u..%u of category %u all visible (call %ld)", lo, hi, cat, k); hook_line("oldmap", b); }
        if (!bs || hi <= lo || hi - lo > 0x100000) return 0;
        volatile uint32_t *w = (volatile uint32_t *)HP(bs);
        for (uint32_t i = lo; i < hi; ) {
            uint32_t wi = i >> 5, b0 = i & 31, b1 = (hi - (i & ~31u)) < 32 ? (hi & 31) : 32;
            uint32_t m = (b1 == 32 ? 0xffffffffu : ((1u << b1) - 1)) & ~((1u << b0) - 1);
            __atomic_or_fetch(&w[wi], m, __ATOMIC_RELAXED);
            i = (i & ~31u) + 32;
        }
        return 0;
    }
    case 0x1cd9e08: {   /* [glyph] Lua native PreCacheGlyphs(font, chars): queues glyphs that the render thread then renders, one
                         * per frame, as SDF with FreeType (2026-12-10 stutter: ~3,500 glyph renders over the first ~40 s after a map
                         * loads = the BR pre-match / plane hitches; Rebirth first minute: frames > 33 ms 94-108 -> 7-10). Default
                         * [graphics] glyph_precache=0 (WZM_GLYPH_PRECACHE): skipped while a match is up (frontend scene state 0);
                         * glyphs are then made when text first shows them (~50/s for a few seconds). 1 = the game's precache. */
        static int mode = -1; if (mode < 0) { const char *e = getenv("WZM_GLYPH_PRECACHE"); extern const char *rt_setting(const char *, const char *, const char *);
                                              mode = e ? atoi(e) : atoi(rt_setting("graphics", "glyph_precache", "0")); }
        int sv = rt_img_base ? *(volatile int32_t *)(uintptr_t)(rt_img_base + 0xba11cb8) : -1;
        static volatile long n, ns;
        int skip = mode == 0 && sv == 0;
        long k = InterlockedIncrement(&n); if (skip) InterlockedIncrement(&ns);
        if (k <= 40 || (k % 100) == 0) { snprintf(b, sizeof b, "PreCacheGlyphs call %ld (scene state %d)%s", k, sv, skip ? ": skipped in the match" : ""); hook_line("glyph", b); }
        if (skip) { c->x[0] = 0; return 1; }
        return 0;
    }
#if WZM_DEV && defined(_WIN32)
    case 0x4b9bec8: {   /* [glyph] FT_Outline_Render(library, outline, params): with WZM_GLYPH_LOG=1 the first calls' raster params
                         * and target bitmap, and per second how many renders repeat an outline seen before (glyph cache churn) */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_GLYPH_LOG"); on = e && atoi(e) != 0; }
        if (!on || !c->x[1] || !c->x[2]) return 0;
        uint64_t ol = c->x[1], pr = c->x[2];
        int16_t nc = *(int16_t *)HP(ol), np = *(int16_t *)HP(ol + 2); uint64_t pts = *(uint64_t *)HP(ol + 8);
        uint64_t h = 1469598103934665603ull;   /* FNV over the points (16 bytes each) + contour count */
        if (pts && np > 0 && np < 4096) { const uint8_t *q = (const uint8_t *)HP(pts); for (int i = 0; i < np * 16; i++) { h ^= q[i]; h *= 1099511628211ull; } }
        h ^= (uint64_t)nc << 40;
        uint64_t tb = *(uint64_t *)HP(pr); int32_t fl = *(int32_t *)HP(pr + 16);
        uint32_t rows = tb ? *(uint32_t *)HP(tb) : 0, width = tb ? *(uint32_t *)HP(tb + 4) : 0; int32_t pitch = tb ? *(int32_t *)HP(tb + 8) : 0;
        h ^= ((uint64_t)rows << 20) ^ ((uint64_t)width << 32) ^ (uint64_t)(uint32_t)pitch;
        static volatile long shown, n, rep; static uint64_t seen[4096]; static volatile LONG64 t0; LONG64 now = (LONG64)GetTickCount64();
        if (InterlockedIncrement(&shown) <= 4) {
            snprintf(b, sizeof b, "render params: outline %d contours %d points flags %d; target %#llx rows %u width %u pitch %d buffer %#llx grays %u mode %u; source %#llx spans %#llx/%#llx user %#llx clip %lld %lld %lld %lld; lr %#llx",
                     nc, np, fl, (unsigned long long)tb, rows, width, pitch, (unsigned long long)(tb ? *(uint64_t *)HP(tb + 16) : 0), tb ? *(uint16_t *)HP(tb + 24) : 0, tb ? *(uint8_t *)HP(tb + 26) : 0,
                     (unsigned long long)*(uint64_t *)HP(pr + 8), (unsigned long long)*(uint64_t *)HP(pr + 24), (unsigned long long)*(uint64_t *)HP(pr + 32), (unsigned long long)*(uint64_t *)HP(pr + 56),
                     (long long)*(int64_t *)HP(pr + 64), (long long)*(int64_t *)HP(pr + 72), (long long)*(int64_t *)HP(pr + 80), (long long)*(int64_t *)HP(pr + 88), (unsigned long long)(c->x[30] - rt_img_base));
            hook_line("glyph", b); }
        InterlockedIncrement(&n);
        { unsigned i = (unsigned)(h % 4096); for (int j = 0; j < 8; j++, i = (i + 1) % 4096) { if (seen[i] == h) { InterlockedIncrement(&rep); break; } if (!seen[i]) { seen[i] = h; break; } } }
        if (!t0) t0 = now;
        if (now - t0 >= 1000) { t0 = now; long k = InterlockedExchange(&n, 0), r = InterlockedExchange(&rep, 0);
            snprintf(b, sizeof b, "outline renders: %ld in the last second, %ld of them an outline + size rendered before", k, r); hook_line("glyph", b); }
        return 0;
    }
#endif /* WZM_DEV && _WIN32 */
#if WZM_DEV && defined(_WIN32)
    case 0x1a3bb74: {   /* [glyph] glyph curve flattener (quadratic/conic, s0..s5 = 3 points): with WZM_GLYPH_LOG=1 calls per second,
                         * how many get a NaN coordinate and how many are degenerate (all points within 1/64 px). Dev builds only. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_GLYPH_LOG"); on = e && atoi(e) != 0; }
        if (!on) return 0;
        static volatile long n, nn, nd; static volatile LONG64 t0; LONG64 now = (LONG64)GetTickCount64();
        if (!t0) t0 = now;
        InterlockedIncrement(&n);
        { float p[6]; int bad = 0; for (int i = 0; i < 6; i++) { p[i] = c->v[i].f[0]; if (p[i] != p[i]) bad = 1; }
          if (bad) InterlockedIncrement(&nn);
          else if (fabsf(p[0] - p[2]) < 0.016f && fabsf(p[1] - p[3]) < 0.016f && fabsf(p[0] - p[4]) < 0.016f && fabsf(p[1] - p[5]) < 0.016f) InterlockedIncrement(&nd); }
        if (now - t0 >= 1000) { t0 = now; long k = InterlockedExchange(&n, 0), kn = InterlockedExchange(&nn, 0), kd = InterlockedExchange(&nd, 0);
            snprintf(b, sizeof b, "curve flattener: %ld calls in the last second, %ld with a NaN point, %ld degenerate", k, kn, kd); hook_line("glyph", b); }
        return 0;
    }
#endif /* WZM_DEV && _WIN32 */
#if WZM_DEV && defined(_WIN32)
    case 0x4b9b62c: {   /* [glyph] FreeType outline decompose (glyph rasterization on the render thread): with WZM_GLYPH_LOG=1 the
                         * number of outlines per second is logged (stutter in the BR plane phase, 2026-12-10). Dev builds only. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_GLYPH_LOG"); on = e && atoi(e) != 0; }
        if (!on) return 0;
        static volatile long n; static volatile LONG64 t0; static long pts; LONG64 now = (LONG64)GetTickCount64();
        if (!t0) t0 = now;
        InterlockedIncrement(&n); { uint64_t o = c->x[0]; if (o) pts += *(volatile int16_t *)HP(o + 2); }
        { static volatile long shown; if (InterlockedIncrement(&shown) <= 3) {   /* guest frame chain, once: where glyphs are made */
            int k = snprintf(b, sizeof b, "outline decompose chain: x0 %#llx x1 %#llx x2 %#llx lr %#llx", (unsigned long long)c->x[0], (unsigned long long)c->x[1], (unsigned long long)c->x[2], (unsigned long long)(c->x[30] - rt_img_base));
            uint64_t fp = c->x[29];
            for (int i = 0; i < 16 && fp > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)HP(fp), 16) && k < (int)sizeof b - 40; i++) {
                uint64_t lr = *(uint64_t *)HP(fp + 8); k += snprintf(b + k, sizeof b - k, " < %#llx", (unsigned long long)(lr - rt_img_base)); fp = *(uint64_t *)HP(fp); }
            hook_line("glyph", b); } }
        if (now - t0 >= 1000) { long k = InterlockedExchange(&n, 0); t0 = now;
            snprintf(b, sizeof b, "%ld glyph outlines rasterized in the last second (%ld points, caller %#llx, lr2 %#llx)", k, pts,
                     (unsigned long long)(c->x[30] - rt_img_base), (unsigned long long)(c->x[29] && !IsBadReadPtr((void *)(uintptr_t)HP(c->x[29] + 8), 8) ? *(uint64_t *)HP(c->x[29] + 8) - rt_img_base : 0));
            pts = 0; hook_line("glyph", b); }
        return 0;
    }
#endif /* WZM_DEV && _WIN32 */
#if WZM_DEV && defined(_WIN32)
    case 0x1437964: {   /* [dvarmiss] Dvar_FindVar(hash): with WZM_DVAR_MISS=1 every distinct (hash, caller) that is NOT a
                         * registered dvar is logged once - the scripts' getdvar*() of dvars that only the online playlists
                         * set (armor plates 2 of 3 investigation, 2026-12-10). Dev builds only. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_DVAR_MISS"); on = e && atoi(e) != 0; }
        if (!on) return 0;
        uint64_t h = c->x[0], lr = c->x[30] - rt_img_base;
        uint64_t e = *(volatile uint64_t *)HP(IMG(0x626ccd8) + 8 * (h % 0x36fc));
        for (int g = 0; e && g < 64; g++) { if (*(volatile uint64_t *)HP(e) == h) return 0; e = *(volatile uint64_t *)HP(e + 8); }
        static volatile uint64_t seen[8192]; uint64_t key = (h ^ (lr * 0x9e3779b97f4a7c15ull)) | 1;
        for (unsigned i = (unsigned)(key % 8192), j = 0; j < 64; i = (i + 1) % 8192, j++) {
            uint64_t cur = seen[i]; if (cur == key) return 0;
            if (!cur) { if (InterlockedCompareExchange64((volatile LONG64 *)&seen[i], (LONG64)key, 0) != 0) continue;
                snprintf(b, sizeof b, "unregistered dvar %016llx asked by %#llx (lr2 %#llx)", (unsigned long long)h, (unsigned long long)lr,
                         (unsigned long long)(c->x[29] && !IsBadReadPtr((void *)(uintptr_t)HP(c->x[29] + 8), 8) ? *(uint64_t *)HP(c->x[29] + 8) - rt_img_base : 0));
                hook_line("dvarmiss", b); return 0; }
        }
        return 0;
    }
#endif /* WZM_DEV && _WIN32 */
    case 0x2599d14: {   /* [oldmap] script list add (dst, list, ?, name hash, namespace hash, required): log who adds what
                         * (the converted Shipment failed one required entry, DEV ERROR 11357). WZM_SCRIPTLIST_LOG=1 */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_SCRIPTLIST_LOG"); on = e && atoi(e) != 0; }
        static volatile long n = 0;
        if (on && InterlockedIncrement(&n) <= 300) {
            snprintf(b, sizeof b, "script list add: name %016llx ns %016llx required %d (caller %#llx)", (unsigned long long)c->x[3], (unsigned long long)c->x[4],
                     (int)(c->x[5] & 1), (unsigned long long)(c->x[30] - rt_img_base));
            hook_line("oldmap", b);
        }
        break;
    }
    case 0x1945fb0: {   /* [oldmap] diagnostic (WZM_TQ_DIAG=1): on entry, repeat the query cache lookup 0x1968b74(IMG(0xa889cc8),
                         * x1 = 4-float key) that 0x1945fb0 does at 0x19460c4 (the call is inlined, so it has no hook of its own); which crashed on converted maps with real terrain (reading -1). Runs the
                         * lookup, then checks every returned 48-byte entry: id = +0x24 & 0xfff into the table at
                         * [*IMG(0xd78bea0) + 0x1f30 + 0x10] (0x293c02c); logs entries whose slot is 0 / -1 / unreadable. */
        static __thread int inside; if (inside) break;
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_TQ_DIAG"); on = e && atoi(e) > 0; }
        if (!on) break;
        Ctx *sv = malloc(sizeof *sv); if (!sv) break; *sv = *c;
        c->x[0] = IMG(0xa889cc8);   /* x1 (the key) stays */
        inside = 1; rt_call(c, IMG(0x1968b74)); inside = 0;
        uint64_t res = c->x[0]; *c = *sv; free(sv);
        static volatile long calls = 0, bad = 0; long ncall = InterlockedIncrement(&calls);
        if (ncall <= 2) {   /* the slow path walks objects at [x0 + 0xae650 + 8*i]: check their pointers */
            uint64_t sys0 = c->x[0]; int nobj = 0, nbad = 0;
            for (int i = 0; i < 8192; i++) {
                uint64_t pa = sys0 + 0xae650 + 8ull * i;
                if (IsBadReadPtr(HP(pa), 8)) break;
                uint64_t o = *(uint64_t *)HP(pa);
                if (!o) continue;
                nobj++;
                int okp = !IsBadReadPtr(HP(o), 0x60);
                uint64_t f28 = okp ? *(uint64_t *)HP(o + 0x28) : 0, f30 = okp ? *(uint64_t *)HP(o + 0x30) : 0, f38 = okp ? *(uint64_t *)HP(o + 0x38) : 0,
                         f40 = okp ? *(uint64_t *)HP(o + 0x40) : 0, f50 = okp ? *(uint64_t *)HP(o + 0x50) : 0;
                #define TQB(v) ((v) == ~0ull || ((v) && IsBadReadPtr(HP(v), 4)))
                if (!okp || TQB(f28) || TQB(f30) || TQB(f38) || TQB(f40) || TQB(f50) || nobj <= 2) {
                    char hx[260]; int q = 0;
                    if (okp) for (int j = 0; j < 0x60; j++) q += snprintf(hx + q, sizeof hx - q, "%02x", ((uint8_t *)HP(o))[j]); else snprintf(hx, sizeof hx, "unreadable");
                    if (okp && !(TQB(f28) || TQB(f30) || TQB(f38) || TQB(f40) || TQB(f50))) ; else nbad++;
                    if (nbad <= 40 || nobj <= 2) { snprintf(b, sizeof b, "tq obj[%d] %#llx %s: %s", i, (unsigned long long)o, (okp && !(TQB(f28)||TQB(f30)||TQB(f38)||TQB(f40)||TQB(f50))) ? "ok" : "BAD", hx); fprintf(stderr, "[oldmap] %s\n", b); fflush(stderr); }
                }
                #undef TQB
            }
            snprintf(b, sizeof b, "tq objects: %d non-null, %d bad (system %#llx)", nobj, nbad, (unsigned long long)sys0); fprintf(stderr, "[oldmap] %s\n", b); fflush(stderr);
        }
        if (ncall <= 3 || (ncall % 5000) == 0) { snprintf(b, sizeof b, "tq entry %ld: lookup -> %#llx (key %#llx)", ncall, (unsigned long long)res, (unsigned long long)c->x[1]); fprintf(stderr, "[oldmap] %s\n", b); fflush(stderr); }
        if (res && !IsBadReadPtr(HP(res), 16)) {
            uint64_t arr = *(uint64_t *)HP(res); uint32_t n = *(uint32_t *)HP(res + 8);
            uint64_t g = *(uint64_t *)HP(IMG(0xd78bea0)), tab = (g && !IsBadReadPtr(HP(g + 0x1f30), 0x18)) ? *(uint64_t *)HP(g + 0x1f30 + 0x10) : 0;
            if (ncall <= 3) { snprintf(b, sizeof b, "tq call %ld: list %#llx n %u arr %#llx table %#llx", ncall, (unsigned long long)res, n, (unsigned long long)arr, (unsigned long long)tab); { fprintf(stderr, "[oldmap] %s\n", b); fflush(stderr); } }
            for (uint32_t i = 0; i < n && i < 100000 && arr && !IsBadReadPtr(HP(arr + 0x30ull * i), 0x30); i++) {
                const uint8_t *e = (const uint8_t *)HP(arr + 0x30ull * i);
                uint32_t id = *(const uint32_t *)(e + 0x24);
                uint64_t slot = (tab && !IsBadReadPtr(HP(tab + 8ull * (id & 0xfff)), 8)) ? *(uint64_t *)HP(tab + 8ull * (id & 0xfff)) : 0;
                int ok = slot && slot != ~0ull && !IsBadReadPtr(HP(slot), 8);
                if ((!ok || (ncall <= 2 && i < 3)) && InterlockedIncrement(&bad) <= 60) {
                    char hx[200]; int q = 0; for (int j = 0; j < 0x30; j++) q += snprintf(hx + q, sizeof hx - q, "%02x", e[j]);
                    snprintf(b, sizeof b, "tq %s entry %u/%u id %#x slot %#llx: %s", ok ? "ok" : "BAD", i, n, id, (unsigned long long)slot, hx);
                    { fprintf(stderr, "[oldmap] %s\n", b); fflush(stderr); }
                }
            }
        }
        break;   /* the original runs normally */
    }
    case 0x2dd7798: {   /* [oldmap] UGB world data: build the surface buffers of one world group (x0 ?, w1, x2 = group, w3, w4).
                         * The converted Shipment has groups whose 12-byte entry array (group+0x10) was never allocated: the
                         * function then wrote to [0 + 12*i + 4] and the game crashed at load state 7. Skip such a group
                         * (its surfaces are not built) and log it. WZM_UGB_GUARD=0 = off. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_UGB_GUARD"); on = !(e && !strcmp(e, "0")); }
        if (!on) break;
        uint64_t g = c->x[2];
        if (g > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)HP(g), 0x18) && *(uint64_t *)HP(g + 0x10) == 0) {
            static volatile long n = 0;
            if (InterlockedIncrement(&n) <= 40) { snprintf(b, sizeof b, "UGB world group %#llx without its entry array: skipped (w1 %u w3 %u w4 %u, group words %llx %llx)",
                (unsigned long long)g, (unsigned)c->x[1], (unsigned)c->x[3], (unsigned)c->x[4], (unsigned long long)*(uint64_t *)HP(g), (unsigned long long)*(uint64_t *)HP(g + 8)); hook_line("oldmap", b); }
            return 1;
        }
        break;
    }
    case 0x187513c: {   /* [oldmap] PSO / stream "still busy?" (1 = busy). The load wait 0xfd3c28 loops on it (calls from 0xfd3c68 /
                         * 0xfd3c80). The converted Shipment keeps 230 pipeline objects of its techsets record pending for ever
                         * (record 536/835), so the client stayed at load state 3. WZM_PSO_WAIT_MAX=<s>: after that many seconds
                         * in one wait, answer "done" (the pipelines left are built when first drawn, or never). 0 = off. */
        uint64_t lr = c->x[30] - rt_img_base;
        if (lr != 0xfd3c6c && lr != 0xfd3c84) break;
        {   /* [nkpend] (2026-12-11, WZM_PSO_LOG=1 only): every 5 s of the load wait list the requests still pending
             * (+0x10 bit 0x8000) with their first words and their two shader objects (+0x50 / +0x68), into oldmap_pso.txt */
            static int plog = -1; if (plog < 0) { const char *e = getenv("WZM_PSO_LOG"); plog = e && atoi(e) != 0; }
            static uint64_t tl; static int nrep; uint64_t nw = GetTickCount64();
            if (plog && nw - tl > 400 && nrep < 80 && RT_FLAG_FILE("nkpend.flag")) { tl = nw; nrep++;   /* started by creating output\\WZM\\nkpend.flag */
                extern uint64_t oldmap_req_obj[65536]; extern int oldmap_req_rec[65536]; extern volatile long oldmap_req_n;
                long nq = oldmap_req_n < 65536 ? oldmap_req_n : 65536; int np = 0; char nb[900];
                uint32_t cnt = *(uint32_t *)HP(IMG(0x7c975f0 + 0x251948)); uint8_t fl2 = *(uint8_t *)HP(IMG(0x7c975f0 + 0x23592a));
                snprintf(nb, sizeof nb, "[nkpend] wait call %d (lr %#llx): counter %u flag %u, %ld requests logged", nrep, (unsigned long long)lr, cnt, fl2, nq); oldmap_pso_line(nb);
                (void)np;   /* the request objects are reused memory by now: their pending bit says nothing. Records instead: */
                { uint64_t rbase = *(uint64_t *)HP(IMG(0x7b57018)); int cur = *(int *)HP(IMG(0x7b57010));
                  snprintf(nb, sizeof nb, "[nkpend] not-ready count [0x7e576e0] %u, [0x7e57724] %u, current record %d, base %#llx", *(uint32_t *)HP(IMG(0x7e576e0)), *(uint32_t *)HP(IMG(0x7e57724)), cur, (unsigned long long)rbase); oldmap_pso_line(nb);
                  for (int r = 0; r < 24 && rbase; r++) { uint64_t rec = rbase + (uint64_t)r * 0x58; if (IsBadReadPtr((void *)(uintptr_t)HP(rec), 0x58)) break;
                      char nm[0x49]; memcpy(nm, (void *)(uintptr_t)HP(rec), 0x48); nm[0x48] = 0; for (int z = 0; z < 0x48; z++) if (nm[z] && (nm[z] < 32 || nm[z] > 126)) nm[z] = '?';
                      uint32_t tot = *(uint32_t *)HP(rec + 0x48), dn = *(uint32_t *)HP(rec + 0x4c);
                      if (!nm[0] && !tot) continue;
                      snprintf(nb, sizeof nb, "[nkpend] record %d \"%s\" done %u / total %u, +50 %08x +54 %02x", r, nm, dn, tot, *(uint32_t *)HP(rec + 0x50), *(uint8_t *)HP(rec + 0x54)); oldmap_pso_line(nb); } } } }
        static int maxs = -1; if (maxs < 0) { const char *e = getenv("WZM_PSO_WAIT_MAX"); maxs = e ? atoi(e) : 0; }
        if (maxs <= 0) break;
        static uint64_t t0; static int told;
        uint64_t now = GetTickCount64();
        if (lr == 0xfd3c6c) { t0 = now; told = 0; break; }
        if (!t0 || now - t0 < (uint64_t)maxs * 1000) break;
        { static uint64_t fixed_t0; if (fixed_t0 != t0) { fixed_t0 = t0;
            /* first: mark the requests still pending (+0x10 bit 0x8000) as finished, count them into their record's done
             * (+0x4c), like the completion paths do, then let the wait look again */
            extern uint64_t oldmap_req_obj[65536]; extern int oldmap_req_rec[65536]; extern volatile long oldmap_req_n;
            long nq = oldmap_req_n < 65536 ? oldmap_req_n : 65536; int nf = 0, cnt = 0; uint64_t rbase = *(uint64_t *)HP(IMG(0x7b57018));
            for (long i = 0; i < nq && rbase; i++) { uint64_t o = oldmap_req_obj[i]; int r = oldmap_req_rec[i];
                if (o < 0x10000 || r < 0 || r > 64 || IsBadWritePtr((void *)(uintptr_t)HP(o), 0x80)) continue;
                volatile uint16_t *fl = (volatile uint16_t *)HP(o + 0x10); if (!(*fl & 0x8000)) continue;
                uint64_t rec = rbase + (uint64_t)r * 0x58; if (IsBadWritePtr((void *)(uintptr_t)HP(rec), 0x58)) continue;
                volatile uint32_t *tot = (volatile uint32_t *)HP(rec + 0x48), *dn = (volatile uint32_t *)HP(rec + 0x4c);
                if (*dn >= *tot) continue;
                int add = *(uint8_t *)HP(o + 0x12) * *(uint8_t *)HP(o + 0x7d);
                *fl = (uint16_t)((*fl & ~0x8000) | 0x4000); InterlockedExchangeAdd((volatile long *)dn, add); nf++; cnt += add; }
            snprintf(b, sizeof b, "PSO load wait over %d s: %d pending pipeline requests (%d parts) marked finished", maxs, nf, cnt); hook_line("oldmap", b);
            t0 = now; break; } }
        if (!told) { told = 1; uint64_t rb = *(uint64_t *)HP(IMG(0x7b57018));
            snprintf(b, sizeof b, "PSO load wait over %d s: going on without the pipelines still pending (first record %s %u/%u)", maxs,
                     rb ? (const char *)HP(rb) : "?", rb ? *(uint32_t *)HP(rb + 0x4c) : 0, rb ? *(uint32_t *)HP(rb + 0x48) : 0);
            hook_line("oldmap", b); }
        c->x[0] = 0; return 1;
    }
    case 0x18aaf18: {   /* [oldmap] image upload request (image x0, x1, PSO/stream record w2, w3, x4): the record's total (+0x48)
                         * grows by image[0x12] * image[0x7d] (mips x faces); done (+0x4c) as the parts arrive. Log each
                         * request with the image's first bytes. WZM_PSO_LOG=1 */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_PSO_LOG"); on = e && atoi(e) != 0; }
        static volatile long n = 0; long k = on ? InterlockedIncrement(&n) : 200001;
        { extern uint64_t oldmap_req_obj[65536]; extern int oldmap_req_rec[65536]; extern volatile long oldmap_req_n;
          long q = InterlockedIncrement(&oldmap_req_n) - 1; if (q < 65536) { oldmap_req_obj[q] = c->x[0]; oldmap_req_rec[q] = (int)c->x[2]; } }
        if (k <= 200000) {
            uint64_t m = c->x[0]; int o = snprintf(b, sizeof b, "img req #%ld: image %#llx record %d w3 %d x4 %#llx x1 %#llx caller %#llx:", k, (unsigned long long)m, (int)c->x[2],
                (int)c->x[3], (unsigned long long)c->x[4], (unsigned long long)c->x[1], (unsigned long long)(c->x[30] - rt_img_base));
            if (m > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)m, 0x80)) for (int i = 0; i < 16 && o < (int)sizeof b - 20; i++) o += snprintf(b + o, sizeof b - o, " %016llx", (unsigned long long)((uint64_t *)HP(m))[i]);
            oldmap_pso_line(b);
        }
        break;
    }
    case 0x18ab238: {   /* [oldmap] material PSO request (material x0, PSO record x1; from the material load 0xfc15b0 / 0x18ab334
                         * and the not-ready rescan 0x1a3857c). Converted Shipment waits at load state 3 with its record at
                         * 536/835: log each (techset, caller) once and every 2000th call. WZM_PSO_LOG=1 */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_PSO_LOG"); on = e && atoi(e) != 0; }
        if (!on) break;
        static uint64_t seen[4096]; static volatile long ns = 0, ncall = 0; long nc = InterlockedIncrement(&ncall);
        uint64_t m = c->x[0], lr = c->x[30] - rt_img_base, ts = 0, mh = 0, th = 0, h70 = 0; uint32_t t2c = 0; uint16_t d0 = 0, d1 = 0, d2 = 0;
        if (m > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)m, 0x20)) { mh = ((uint64_t *)HP(m))[0]; ts = ((uint64_t *)HP(m))[2]; }
        if (ts > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)ts, 0x78)) { th = *(uint64_t *)HP(ts); t2c = *(uint32_t *)HP(ts + 0x2c);
            d0 = *(uint16_t *)HP(ts + 0x20); d1 = *(uint16_t *)HP(ts + 0x22); d2 = *(uint16_t *)HP(ts + 0x24); h70 = *(uint64_t *)HP(ts + 0x70); }
        uint64_t key = ts ^ (lr << 48); int dup = 0;
        for (long i = 0; i < ns && i < 4096; i++) if (seen[i] == key) { dup = 1; break; }
        if (!dup && ns < 4096) seen[InterlockedIncrement(&ns) - 1] = key;
        if (!dup || nc % 2000 == 0) {
            snprintf(b, sizeof b, "pso req #%ld: material %#llx (%016llx) record %d techset %#llx (%016llx) +2c %08x dims %u/%u/%u +70 %llx api %u caller %#llx",
                     nc, (unsigned long long)m, (unsigned long long)mh, (int)c->x[1], (unsigned long long)ts, (unsigned long long)th, t2c, d0, d1, d2,
                     (unsigned long long)h70, *(uint32_t *)HP(IMG(0x5694b00)), (unsigned long long)lr);
            oldmap_pso_line(b);
        }
        break;
    }
    case 0xfc1420: { extern int lab_matidx_guard(Ctx *c); return lab_matidx_guard(c); }   /* material pool index: non-material pointer guard (lab_offline.c) */
    case 0x194c58c: { extern int lab_decalvol_guard(Ctx *c); return lab_decalvol_guard(c); }   /* decalvolumematerial post-load: null image guard (lab_offline.c) */
    case 0x1580c00: { extern int lab_local_map_entry(Ctx *c); return lab_local_map_entry(c); }   /* manifest file entry for maps from older versions (lab_offline.c) */
    case 0xfe6a84: {   /* [oldmap] (2026-12-10) a converted map installed from a CLASSIC MAPS recipe (launcher) has no techsets zone
                        * of its own: from the zone loader's techsets call (return 0xfc85d8, x2 = the map name) load crash2's
                        * real one instead, as the phone does (wzm_android.js om_ts_enter). Only when files/zone has no
                        * techsets_<map>_default.ff (the dev deployment has its own copy). WZM_OLDMAP_TECHSETS=0 off. */
        if (c->x[30] - rt_img_base != 0xfc85d8 || !c->x[2]) break;
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_OLDMAP_TECHSETS"); on = !(e && !strcmp(e, "0")); }
        if (!on) break;
        static const char *const refs[] = { "mp_mgl_catedral", "mp_mgl_luxury", "mp_scrapyard_mobile", "mp_mgl_shipment_iw9", "mp_shoothouse2_mobile" };
        const char *nm = (const char *)HP(c->x[2]);
        for (size_t i = 0; i < sizeof refs / sizeof *refs; i++) if (!strcmp(nm, refs[i])) {
            char g[256], hp[2048]; snprintf(g, sizeof g, "/storage/emulated/0/Android/data/com.activision.callofduty.wzm310x/files/zone/techsets_%s_default.ff", nm);
            rt_host_path(g, hp, sizeof hp);
            FILE *f = fopen(hp, "rb"); if (f) { fclose(f); break; }
            static const char crash2[] = "mp_mgl_crash2";
            c->x[2] = (uint64_t)(uintptr_t)crash2;
            static volatile long n = 0; if (InterlockedIncrement(&n) <= 5) { snprintf(b, sizeof b, "techsets of %s: crash2's (no techsets zone of its own)", refs[i]); hook_line("oldmap", b); }
            break;
        }
        break;
    }
#endif /* WZM_OLDMAPS */
    case 0x134b838: {   /* stop engine thread 0x35 and wait for it (stop flag [0x7113ee8+i], acknowledgement [0x7113f1f+i],
                         * wake-up event 0x6190588). Leaving (or an error drop in) a Battle Royale match waits here from
                         * 0x198109c, and the thread never acknowledged: the game froze at 0 fps (main thread spinning).
                         * Wait at most 3 s; then leave the thread alone and go on. WZM_THREAD35_WAIT=0 = the old wait. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_THREAD35_WAIT"); on = !(e && !strcmp(e, "0")); }
        if (!on) return 0;
        extern void rt_guest_event_set(uint64_t ev);
        volatile uint8_t *stop = (volatile uint8_t *)(uintptr_t)IMG(0x7113ee8 + 0x35), *ack = (volatile uint8_t *)(uintptr_t)IMG(0x7113f1f + 0x35);
        *stop = 1; rt_guest_event_set(IMG(0x6190588));
        for (int ms = 0; ms < 3000 && !*ack; ms += 2) Sleep(2);
        if (*ack) return 0;   /* acknowledged: the original join / cleanup runs */
        hook_line("thread", "engine thread 0x35 did not stop within 3 s: not waited for (leaving a BR match froze here)");
        c->x[0] = 0; return 1;
    }
    case 0x4522194: {   /* GWeaponMap handle limit (x0 game type, x1 ?, x2 cfg, w3 count, x4 -> u16 bits out). The original:
                         * game type <= 0x14 and flag [[0x5672120]+0x28] bit 0 clear -> 255, else the count; then
                         * bits = 32 - clz(limit). Too small a limit stops a match with "GWeaponMap: unable to acquire
                         * handle. Limit %i exceeded." (error drop on the Server thread). Logged; [debug] weapon_map_limit
                         * = N (> the game's value) raises it. */
        uint64_t fp = *(uint64_t *)(uintptr_t)IMG(0x5672120); uint8_t flag = fp ? *(uint8_t *)(uintptr_t)(*(uint64_t *)(uintptr_t)fp + 0x28) : 0;
        uint32_t gt = (uint32_t)c->x[0], cnt = (uint32_t)(c->x[3] & 0xffff), lim = cnt;
        if (gt <= 0x14 && !(flag & 1)) lim = 0xff;
        static int want = 0, want_read = 0; if (!want_read) { extern const char *rt_setting(const char *, const char *, const char *);
            const char *v = rt_setting("debug", "weapon_map_limit", ""); want = v && *v ? atoi(v) : 0; want_read = 1; }
        /* Battle Royale (game type 16) comes with count 511 but the flag is clear offline, so the map was capped at
         * 255 and Rebirth / Verdansk stopped while loading ("Limit 255 exceeded", main thread then hung). Use the
         * configured count (what the flag selects) unless [debug] weapon_map_limit=-1. */
        uint32_t orig = lim;
        if (want == 0 && cnt > lim) lim = cnt;
        uint32_t use = (want > 0 && (uint32_t)want > lim) ? (uint32_t)want : lim; if (use > 0xffff) use = 0xffff;
        static int n = 0; char b[200];
        if (n < 40) { n++; snprintf(b, sizeof b, "weapon map limit: game type %u, x1 %u, count %u, flag %u -> %u%s", gt, (unsigned)c->x[1], cnt, flag, use, use != orig ? " (raised)" : ""); hook_line("wmap", b); }
        if (use == orig) return 0;
        uint16_t bits = (uint16_t)(32 - __builtin_clz(use & 0xffff));
        *(uint16_t *)(uintptr_t)c->x[4] = bits; c->x[0] = use; return 1;
    }
    case 0x1716514: {   /* engine memory arena create(size, name, ?, ?): reserves size (rounded to 16 KB), commits on use.
                         * Logged once per name. A full arena stops the game with "Memory Error: 12200 - 6"
                         * (Verdansk with a 100-player lobby). [debug] arena_scale = "name:factor,name:factor" or the
                         * built-in list below enlarges an arena: it is only reserved address space until used. */
        const char *nm = c->x[1] ? (const char *)(uintptr_t)c->x[1] : "?";
        uint64_t sz = c->x[0], want = sz;
        static const struct { const char *name; int pct; } builtin[] = { { NULL, 0 } };
        static char cfg[256]; static int have_cfg = -1;
        if (have_cfg < 0) { extern const char *rt_setting(const char *, const char *, const char *);
            const char *v = rt_setting("debug", "arena_scale", ""); snprintf(cfg, sizeof cfg, "%s", v ? v : ""); have_cfg = cfg[0] != 0; }
        int pct = 0;
        for (int i = 0; builtin[i].name; i++) if (!strcmp(builtin[i].name, nm)) pct = builtin[i].pct;
        if (have_cfg) {   /* name:factor pairs (factor in percent if > 20, else a multiplier) */
            const char *q = cfg; size_t ln = strlen(nm);
            while (*q) { while (*q == ' ' || *q == ',') q++; const char *colon = strchr(q, ':'); if (!colon) break;
                if ((size_t)(colon - q) == ln && !strncmp(q, nm, ln)) { double f = atof(colon + 1); pct = f > 20 ? (int)f : (int)(f * 100); }
                q = strchr(colon, ','); if (!q) break; }
        }
        if (pct > 100) { want = sz * (uint64_t)pct / 100; c->x[0] = want; }
        static int n = 0; char b[200];
        if (n < 120) { n++; snprintf(b, sizeof b, "arena \"%s\" %llu KB%s%llu KB", nm, (unsigned long long)(sz >> 10),
                                     want != sz ? " -> " : "", (unsigned long long)(want != sz ? want >> 10 : 0)); hook_line("pmem", b); }
        return 0;
    }
    case 0x54dd704: {   /* __emutls_get_address(control): ~2.4 % of all guest calls (every thread-local access). The address
                         * of a thread's copy never changes once made, so a per-thread cache answers repeats without the
                         * guest's pthread_getspecific path. WZM_EMUTLS_CACHE=0 turns it off. */
        static __thread uint64_t ek[64], ev[64]; static __thread int inside = 0; static int on = -1;
        if (on < 0) { const char *e = getenv("WZM_EMUTLS_CACHE"); on = !(e && !strcmp(e, "0")); }
        if (!on || inside) return 0;
        uint64_t k = c->x[0]; unsigned h = (unsigned)(k >> 4) & 63;
        if (ek[h] == k && ev[h]) { c->x[0] = ev[h]; return 1; }
        uint64_t sv[11]; memcpy(sv, c->x + 19, sizeof sv); uint64_t lr = c->x[30];
        inside = 1; rt_call(c, IMG(0x54dd704)); inside = 0;
        memcpy(c->x + 19, sv, sizeof sv); c->x[30] = lr;
        if (c->x[0]) { ek[h] = k; ev[h] = c->x[0]; }
        return 1;
    }
    case 0x143e508: {   /* Dvar_RegisterString(hash, default, flags, description): the player name. Two string dvars default
                         * to "androidUser" (registered at 0x3553260 / 0x35532a4, hashes below); the game shows it as
                         * "<name>(<id>/<device model>)". [game] player_name (launcher: Game > Player name) replaces it. */
        uint64_t h = c->x[0];
        if (h != 0x1608f16826157abeull && h != 0xd4e4468b64a83acbull) return 0;
        static char nm[40]; static int have = -1;
        if (have < 0) {
            extern const char *rt_setting(const char *, const char *, const char *);
            const char *e = getenv("WZM_PLAYER_NAME"); const char *v = e ? e : rt_setting("game", "player_name", "");
            int n = 0;
            for (const char *q = v ? v : ""; *q && n < 24; q++) if ((unsigned char)*q >= 0x20 && (unsigned char)*q < 0x7f && *q != '^' && *q != '"' && *q != '\\') nm[n++] = *q;
            while (n && nm[n - 1] == ' ') n--;
            nm[n] = 0; have = n > 0;
            { extern int rt_pname_on; rt_pname_on = have; }
            if (have) fprintf(stderr, "[game] player name: %s\n", nm);
        }
        if (have) c->x[1] = (uint64_t)(uintptr_t)nm;
        return 0;
    }
    case 0x16672f4:   /* boot: worker count from the CPU count; start the extra workers first */
        wx_spawn(c);
        return 0;
    case 0x16676bc: {   /* per-frame: active count follows the dvar; raise the dvar to the wanted count */
        {   /* [perf] ui_async: the engine's asynchronous LUI update (job 0x87 on a worker, waited for before the next UI access;
             * 0x1cb8434 -> 0x1e955bc). It is switched by a compile-time constant byte img+0x58abd4 (0 in this build) read
             * through the GOT (img+0x565ec90); the update also needs byte img+0x5689a08 == 0. Re-read every second. */
            static int cur = -1; static uint64_t next_cfg = 0; uint64_t now = rt_now_us();
            if (now >= next_cfg) {
                next_cfg = now + 1000000;
                extern int rt_setting_int(const char *, const char *, int); const char *e = getenv("WZM_UI_ASYNC");
                int v = (e ? atoi(e) : rt_setting_int("perf", "ui_async", 0)) ? 1 : 0;
                if (v != cur) {
                    uint8_t *b = (uint8_t *)HP(IMG(0x58abd4));
#ifdef _WIN32
                    DWORD op; if (VirtualProtect(b, 1, PAGE_READWRITE, &op)) { *(volatile uint8_t *)b = (uint8_t)v; VirtualProtect(b, 1, op, &op); }
#else
                    *(volatile uint8_t *)b = (uint8_t)v;
#endif
                    fprintf(stderr, "[ui] asynchronous LUI update %s (flag byte now %u, blocker byte %u)\n", v ? "on" : "off", *(volatile uint8_t *)b, ld8(IMG(0x5689a08)));
                    cur = v;
                }
            }
        }
        int n = wx_want(); static int raised = 0;
        uint64_t node = ld64(ld64(IMG(0x565b2f0)));
        if (node && n > 2 && (int32_t)ld32(node + 0x28) != n) { st32(node + 0x28, (uint32_t)n); st32(node + 0x38, (uint32_t)n); raised = 1; }
        else if (node && n <= 2 && raised && (int32_t)ld32(node + 0x28) > 2) { st32(node + 0x28, 2); st32(node + 0x38, 2); raised = 0; }
        return 0;
    }
    case 0x47ded18: { extern int lab_lua_bridge(Ctx *c); return lab_lua_bridge(c); }   /* Lab offline Lua bridge */
    /* [lobby] (lab_offline.c): the lobby host's settings travel in its LAN inforesponse (\wzm\...), read by the guests */
    case 0x24491cc: { extern int lab_lobby_oob_hook(Ctx *c); return lab_lobby_oob_hook(c); }    /* NET_OutOfBandPrint */
    case 0x13c6444: { extern int lab_lobby_info_hook(Ctx *c); return lab_lobby_info_hook(c); }  /* Info_ValueForKey */
    case 0x2a340a4: {   /* device spec getter: returns the int dvar 5ca85511226b7c1c (0 low, 1 base, 2 high; hwconfig sets it
                         * from the device). It selects the "_device_low" / "_device_base" file packages of the manifest
                         * (file_device_spec 0 / 1), the "_base" / "_high" zone variants (0x2a340e8: e.g. mp_mgl_verdansk_base)
                         * and so the detail of the maps: an unknown GPU (this PC) gets 0 = the content of the weakest phones, and
                         * Rebirth's buildings were crude low-poly shapes (2026-11-30, dev PC: base = the phone's detail).
                         * The content (CDNi) code picks its packages at start-up, so the tier is fixed for the whole run:
                         * [game] device_spec -1 (default) = base (1), except when the last map chosen on the main menu
                         * ([game] last_map, saved by gfx_settings.c) is Verdansk: its base pack never finishes loading (the match
                         * stays in loading, scene state 8 <-> 9), so Verdansk runs keep the game's own (low) tier.
                         * 0..2 = that tier (1 / 2 again not for Verdansk). WZM_DEVICE_SPEC (testing) forces a tier. */
        static int v = -2, env = 0, said = 0;
        extern int rt_tier_base;   /* gfx_settings.c: 1 = this run has base content (the menu Lua is told) */
        if (v == -2) { extern int rt_setting_int(const char *, const char *, int); extern const char *rt_setting(const char *, const char *, const char *);
                       const char *e = getenv("WZM_DEVICE_SPEC");
                       env = e != NULL; v = e ? atoi(e) : rt_setting_int("game", "device_spec", -1); if (v > 2) v = 2; if (v < -1) v = -1;
                       /* auto (-1): base for every map. Verdansk starts with it because defaultLua.lua asks for the tier's
                        * map name (mp_mgl_verdansk_base); its terrain colours were wrong until the 3D ASTC uploads were
                        * fixed (shims_vulkan.c, 2026-11-30). */
                       if (!env && v < 0) v = 1;
                       { extern int rt_tier; rt_tier = v; }
                       rt_tier_base = 0;   /* no map needs a restart any more (the menu note and the Verdansk refusal stay off) */
                       if (v >= 0) snprintf(b, sizeof b, "device spec %d (0 low, 1 base, 2 high)%s", v, env ? ", forced by WZM_DEVICE_SPEC" : " for the map detail of the phones");
                       else snprintf(b, sizeof b, "device spec: the game's own value");
                       hook_line("gfx", b); said = 1; }
        (void)said;
        if (v >= 0) { c->x[0] = (uint64_t)v; return 1; }
        break;
    }
    case 0x24c1a04: case 0x11c9ef0: case 0xfce498: {   /* stream page pool diagnostics (map-test "Memory Error 12187"):
                         * 0x24c1a04(pool obj, pool index, pages, x3) sets a pool's page count (obj 0xc115c40 = stream pool);
                         * 0x11c9ef0(budget 0x5f80cf8, pages) sets the page budget; 0xfce498 allocates pages for a zone
                         * (x2 = byte size, w4 = pool). Logged with the caller when WZM_POOL_LOG=1 (off by default). */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_POOL_LOG"); on = e && atoi(e) != 0; }
        static volatile long n1, n2, n3; volatile long *n = off == 0x24c1a04 ? &n1 : off == 0x11c9ef0 ? &n2 : &n3;
        if (on && InterlockedIncrement(n) <= 400) {
            uint64_t obj = c->x[0] >= rt_img_base ? c->x[0] - rt_img_base : c->x[0];
            snprintf(b, sizeof b, "%s obj img+%#llx a1 %lld a2 %lld a3 %#llx a4 %lld (lr %#llx)",
                     off == 0x24c1a04 ? "pool-set" : off == 0x11c9ef0 ? "budget-set" : "zone-alloc",
                     (unsigned long long)obj, (long long)(int32_t)c->x[1], (long long)c->x[2], (unsigned long long)c->x[3], (long long)(int32_t)c->x[4],
                     (unsigned long long)(c->x[30] >= rt_img_base ? c->x[30] - rt_img_base : c->x[30]));
            hook_line("pool", b);
        }
        break;
    }
    case 0x2922c30: {   /* shader (techset) variant choice, w0 = table (0: _default/_lowqual/_nonbindless/_nofp16 ..., 1: _lq.._uq).
                         * It reads the shader-quality dvar b96259c923b7ac85 (Default/Medium/Low; Low gives the "_lowqual"
                         * techset zones) and others. The [dvars] overrides are applied first, so a shader quality set there
                         * decides which techset zones get loaded. */
        extern void rt_dvar_overrides_now(void); rt_dvar_overrides_now();
        /* [graphics] half_float_shaders=0 (WZM_HALF_FLOAT_SHADERS=0): the engine's "no fp16" device flag
         * (device info 0x6975ec8 + 0x140, set at 0x14dff94 only for Mali drivers older than r19) is set, so the
         * "_nofp16" shader set (32-bit float math) is chosen and every other user of the flag agrees. */
        { static int hf = -1; extern int rt_setting_int(const char *, const char *, int);
          if (hf < 0) { const char *e = getenv("WZM_HALF_FLOAT_SHADERS"); hf = e ? atoi(e) != 0 : rt_setting_int("graphics", "half_float_shaders", 1) != 0;
                        if (!hf) hook_line("gfx", "half-float shaders off: the game uses its _nofp16 shader set"); }
          if (!hf) *(uint8_t *)HP(rt_img_base + 0x6976008) = 1; }
        static int said = 0; if (said++ < 4) { snprintf(b, sizeof b, "shader variant choice for table %d ([dvars] overrides applied first)", (int)c->x[0]); hook_line("gfx", b); }
        break;
    }
    case 0x208d60c: {   /* per-frame video-restart check (called by the main thread at 0x144ae78 and by the render
                         * Backend thread at 0x24e13e8). When a restart is pending the routine ends in 0x1cb6f68, which takes
                         * engine critical section 0x37 = the Lua lock (mutex img+0xd441120 + 0x37*0x28). The Lab's offline
                         * script makes the main thread load MP assets synchronously inside a Lua call (holding that lock and
                         * waiting for loads the Backend services): a restart picked up by the Backend then deadlocked the
                         * game on the loading screen. The Backend now skips the check while another thread holds the Lua
                         * lock; the main thread runs it itself on its next frame. WZM_RESTART_GUARD=0 off. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_RESTART_GUARD"); on = !(e && !strcmp(e, "0")); }
        if (!on || c->x[30] != IMG(0x24e13ec)) break;
        extern int rt_guest_mutex_trylock(uint64_t); extern void rt_guest_mutex_unlock(uint64_t);
        uint64_t m = IMG(0xd441120 + 0x37 * 0x28);
        if (rt_guest_mutex_trylock(m) == 0) { rt_guest_mutex_unlock(m); break; }
        static int n = 0; if (n < 5) { n++; hook_line("gfx", "video-restart check skipped on the Backend thread: the Lua lock is held elsewhere"); }
        return 1; }
    case 0x489594c: { extern int rt_gfx_swappy_bypass_wanted(void);
        if (rt_gfx_swappy_bypass_wanted()) {
            uint64_t fn = ld64(IMG(0xdd61460));
            if (fn) { uint64_t lr = c->x[30]; rt_call(c, fn); c->x[30] = lr; return 1; }
        }
        break; }   /* SwappyVk_queuePresent */
    case 0x209f6f0: { extern int rt_gfx_fps_hook(Ctx *c); extern void lab_side_keep_frame(Ctx *c);
        if (c->x[30] == IMG(0x1449cec)) lab_side_keep_frame(c);   /* [side] keep our lobby slot on the picked side (lab_offline.c) */
        if (rt_gfx_fps_hook(c)) return 1; break; }   /* frame-rate limit (gfx_settings.c) */
    case 0x157dc18: {   /* content-table lookup by name hash (x0 = &hash, x1 = table): the "Stream HTTP Pre" thread spent
                         * 100% of a core here (linear scan re-hashing every name, FNV-1a lower-case, or "#x0<hex>").
                         * Native, with an index per table (hash -> first entry), rebuilt whenever the table's shape changes
                         * (entry array, count, per-entry name counts / pointers). Same result as the original scan.
                         * Entries 0x128 bytes at [tab+0x38], count u16 [tab+0x1c]; per entry: name count u32 [+0x14],
                         * names (64 bytes each) at [+0x18]. Returns the entry or 0. */
        extern uint64_t rt_name_table_lookup(uint64_t tab, uint64_t want);
        uint64_t tab = c->x[1];
        c->x[0] = tab ? rt_name_table_lookup(tab, ld64(c->x[0])) : 0; return 1; }
    case 0x1443974: {   /* engine error reporter (int severity, const char *fmt, ...): the Lab mod logs these too */
#if WZM_OLDMAPS
        {   /* [ncs] (2026-12-10) DEV ERROR 16 on a GUEST joining a converted map: the match-start check 0x1450038 wants a
             * net-const-string table "ncs_level_<category>" (asset type 79) for every category; the two categories new in
             * 3.10 are only in the converted map's srv_ zone (conv/srvextra.py), which only the host loads. The check only
             * tests for existence (the type-79 pool is walked afterwards, the host's tables are empty), so the error from
             * it (return address 0x1450084) is dropped while a converted map is loaded. WZM_KEEP_NCS16=1 keeps it. */
            extern volatile int rt_oldmap_live;
            if (c->x[30] - rt_img_base == 0x1450084 && (int)c->x[2] == 16 && rt_oldmap_live) {
                static int keep = -1; if (keep < 0) { const char *e = getenv("WZM_KEEP_NCS16"); keep = e && atoi(e) != 0; }
                if (!keep) { static int nl = 0; if (nl++ < 4) hook_line("oldmap", "DEV ERROR 16 skipped: a net-const-string table of the converted map is only in its srv_ zone (guest)"); c->x[0] = 0; return 1; }
            }
        }
#endif /* WZM_OLDMAPS */
        static int n = 0; if (n >= 200 || !c->x[1]) break; n++;
        char m[900]; rt_guest_format(c, m, sizeof m, 1);
        snprintf(b, sizeof b, "severity %d: %s (caller %#llx)", (int)c->x[0], m, (unsigned long long)(c->x[30] - rt_img_base));
        hook_line("engine error", b);
        if (c->x[30] - rt_img_base == 0x20a9858 && (int)c->x[2] == 0x2e6b) {
            /* DEV ERROR 11883: the registered-file lookup 0x20a9784 found no entry (seen: frontend lobby animation
             * 'fe_lobby_plow_player_01_intro_01', missing from the mobile data, when the System Link lobby opens).
             * Both callers (0x20cc4f0, 0x20cc734) treat "not found" as "skip this entry", so the error is dropped and
             * the lookup returns 0. WZM_KEEP_11883=1 restores the error. */
            static int keep = -1; if (keep < 0) { const char *e = getenv("WZM_KEEP_11883"); keep = e && atoi(e) != 0; }
            if (!keep) { hook_line("engine error", "DEV ERROR 11883 (missing registered file) skipped: the caller treats it as not found"); c->x[0] = 0; return 1; }
        }
#if WZM_OLDMAPS
        if (c->x[30] - rt_img_base == 0x40b5414 && (int)c->x[2] == 0x2c5d) {
            /* [oldmap] DEV ERROR 11357: a script of the map/game type list (0x40b5284, entry name x22) did not load. Seen
             * on the converted 2.11.3 Shipment. Log which one; WZM_SKIP_11357=1 drops the error (the script is left out). */
            /* the loop entry (0x28 bytes, x25 = entry + 0x28): name hash at -0x10, namespace hash at -8 (x22 already holds
             * the failed result here) */
            uint64_t e = c->x[25] - 0x28; char nb[200] = "?";
            if (!IsBadReadPtr((void *)(uintptr_t)e, 0x28)) { const uint64_t *q = (const uint64_t *)HP(e);
                snprintf(nb, sizeof nb, "name %016llx namespace %016llx (entry %llx %llx %llx %llx %llx)", (unsigned long long)q[3], (unsigned long long)q[4],
                         (unsigned long long)q[0], (unsigned long long)q[1], (unsigned long long)q[2], (unsigned long long)q[3], (unsigned long long)q[4]); }
            snprintf(b, sizeof b, "DEV ERROR 11357: script %s did not load", nb);
            hook_line("oldmap", b);
            static int skip = -1; if (skip < 0) { const char *e = getenv("WZM_SKIP_11357"); skip = e && atoi(e) != 0; }
            if (skip) { c->x[0] = 0; return 1; }
        }
#endif /* WZM_OLDMAPS */
        if (c->x[30] - rt_img_base == 0x238d944 && (int)c->x[2] == 1244) {
            /* [e1244] (2026-12-11, bug #0045, Rebirth BR ~12 min in) DEV ERROR 1244: a script built-in (0x40c6d8c ->
             * 0x238d754(ent x19, x20, name x21, x22)) looked up an asset of type 5 by name (0x1450eec(5, hash)) and it is
             * not in the loaded zones. Log the name (x21: text, ",name" or "#x<hash>") and the entity so we know which. */
            char nm[160] = "(null)"; uint64_t s = c->x[21];
            if (s && !IsBadReadPtr((void *)(uintptr_t)s, 1)) { int k = 0;
                for (; k < (int)sizeof nm - 1 && !IsBadReadPtr((void *)(uintptr_t)(s + k), 1); k++) { char ch = *(const char *)HP(s + k); if (!ch) break; nm[k] = (ch >= 32 && ch < 127) ? ch : '?'; }
                nm[k] = 0; }
            snprintf(b, sizeof b, "DEV ERROR 1244: missing asset (type 5) \"%s\" asked for by a script (entity %#llx, args %#llx %#llx)",
                     nm, (unsigned long long)c->x[19], (unsigned long long)c->x[20], (unsigned long long)c->x[22]);
            hook_line("e1244", b);
        }
        if (c->x[30] - rt_img_base == 0x106bf1c) {   /* 14-slot table full (0x106bc00: x19 = table, x20 = &key; 0x1c-byte slots, 8-byte key) */
            int o = snprintf(b, sizeof b, "slot table %#llx full; wanted key %016llx; slots:", (unsigned long long)c->x[19], (unsigned long long)ld64(c->x[20]));
            for (int k = 0; k < 14 && o < (int)sizeof b - 20; k++) o += snprintf(b + o, sizeof b - o, " %016llx", (unsigned long long)ld64(c->x[19] + (uint64_t)k * 0x1c));
            hook_line("engine error", b);
        }
        break;
    }
    case 0x15a1534: {   /* CDNi install state machine step(out, int state): log transitions */
        static int last = -2, n = 0; int st = (int)c->x[1];
        if (st == 6) {   /* [mfrace] RequestManifest: note the request counter before this step bumps it */
            __atomic_store_n(&mf_cnt6, *(volatile uint32_t *)HP(rt_img_base + 0x6c18dc8 + 0x79c), __ATOMIC_RELEASE);
            __atomic_store_n(&mf_have6, 1, __ATOMIC_RELEASE);
        }
        if (st == last || n >= 400) break; n++; last = st;
        snprintf(b, sizeof b, "state %#x (ver cur %u target %u, shard FS pause %u, free req objs %d)", st,
                 *(uint32_t *)HP(rt_img_base + 0x6c18dc8), *(uint32_t *)HP(rt_img_base + 0x6c18dc8 + 8), ld8(rt_img_base + 0xc028bf8 + 0xc80d),
                 (int)*(int16_t *)HP(rt_img_base + 0x6c183b0));
        hook_line("cdni", b); break;
    }
    case 0x2468bd8: {   /* shard FS SetPaused(fs, bool) */
        static int n = 0; if (n >= 200) break; n++;
        snprintf(b, sizeof b, "shard FS %s (caller %#llx)", (c->x[1] & 1) ? "PAUSED" : "resumed", (unsigned long long)(c->x[30] - rt_img_base));
        hook_line("cdni", b); break;
    }
    case 0x158673c: { static int n = 0; if (n >= 60) break; n++;
        snprintf(b, sizeof b, "worker task 0xd started (arg %#llx)", (unsigned long long)c->x[0]); hook_line("cdni", b); break; }
    case 0x15af814: { static int n = 0; if (n >= 60) break; n++; hook_line("cdni", "task 0xd completion callback (resumes shard FS)"); break; }
    case 0x12753d8: { static int n = 0; if (n >= 20) break; n++;
        uint64_t p = c->x[1]; unsigned sz = (unsigned)c->x[2];
        snprintf(b, sizeof b, "tagfile load buf=%#llx size=%u lr=%#llx", (unsigned long long)p, sz, (unsigned long long)(c->x[30] - rt_img_base)); hook_line("havok", b); break; }
    case 0x22f1be8: {   /* arena/bump allocator(w0 = alignment mask). WZM_ARENA_WATCH: wrap the real call and
         * catch the moment stat_root[0x100] (the bump) is set into a read-only region (the Havok mmap) -- log
         * the caller so we can find who seeds the arena base wrong. */
        if (rt_prot_active) rt_prot_streamops++;
        static __thread int in_awrap = 0;
        if (in_awrap) return 0;                               /* re-entry from rt_call below -> run the body */
        /* WZM_ARENA_FIX (offline): category 15's arena bump (stat_root[0x100]) can point into a read-only Havok
         * mmap at mp_frontend_mgl, so the next allocation/record-write faults. Redirect the bump to a fresh
         * writable zeroed region; records then read as 0 and the scope-enters take their safe empty path. */
        { static int af = -1; if (af < 0) af = getenv("WZM_ARENA_FIX") ? 1 : 0;
          if (af) {
            static char *safe; static size_t off; static volatile long lk;
            #define RT_SCRATCH(need) ({ while (__atomic_exchange_n(&lk,1,__ATOMIC_ACQUIRE)){} if(!safe) safe=(char*)VirtualAlloc(NULL,(SIZE_T)256<<20,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE); uint64_t r_=0; if(safe){ if(off+(need)+0x1000>((size_t)256<<20)) off=0; r_=(uint64_t)(uintptr_t)(safe+off); off+=((need)+0xfff)&~0xfffULL; } __atomic_store_n(&lk,0,__ATOMIC_RELEASE); r_; })
            uint64_t root = ld64(rt_img_base + 0x56613a8);
            int did = 0;
            if (root > 0x10000 && !IsBadReadPtr((void*)(uintptr_t)(root + 0x200), 8)) {
                uint64_t bump = ld64(root + 0x100);
                if (bump > 0x10000 && IsBadWritePtr((void*)(uintptr_t)bump, 0x40)) { uint64_t n = RT_SCRATCH(0x40000); if (n) { st64(root + 0x100, n); did = 1; } }
                int idx = (int)lds32(root + 0x188);
                if (idx >= 0 && idx < 64) { uint64_t nodep = rt_img_base + 0xbf3b1d8 + (uint64_t)idx * 8; uint64_t node = ld64(nodep);
                    if (node > 0x10000 && IsBadWritePtr((void*)(uintptr_t)(node + 0x6010), 8)) { uint64_t nn = RT_SCRATCH(0x8000); if (nn) { st64(nodep, nn); did = 1; } } }
            }
            uint64_t eb = ld64(rt_img_base + 0xe0568f8);
            if (eb > 0x10000 && IsBadWritePtr((void*)(uintptr_t)eb, 0x40)) { uint64_t nb = RT_SCRATCH(0x40000); if (nb) { st64(rt_img_base + 0xe0568f8, nb); did = 1; } }
            if (did) { static int sn = 0; if (sn < 12) { sn++; fprintf(stderr, "[arenafix] redirected read-only arena state -> writable scratch\n"); fflush(stderr); } }
          }
        }
        static int aw = -1; if (aw < 0) aw = getenv("WZM_ARENA_WATCH") ? 1 : 0;
        if (!aw) return 0;
        uint64_t root = ld64(rt_img_base + 0x56613a8);
        uint64_t before = (root > 0x10000 && !IsBadReadPtr((void*)(uintptr_t)(root + 0x108), 8)) ? ld64(root + 0x100) : 0;
        uint64_t lr = c->x[30];
        in_awrap = 1; rt_call(c, rt_img_base + 0x22f1be8); in_awrap = 0;      /* run the real allocator */
        uint64_t after = (root > 0x10000 && !IsBadReadPtr((void*)(uintptr_t)(root + 0x108), 8)) ? ld64(root + 0x100) : 0;
        if (after > 0x10000 && IsBadWritePtr((void*)(uintptr_t)after, 8)) {    /* bump now in a read-only/unmapped region */
            static int n = 0; if (n < 15) { n++;
                int idx188 = root > 0x10000 ? (int)lds32(root + 0x188) : -1;
                uint64_t node = (idx188 >= 0 && idx188 < 64) ? ld64(rt_img_base + 0xbf3b1d8 + (uint64_t)idx188 * 8) : 0;
                fprintf(stderr, "[arenawatch] bump %#llx -> %#llx (READ-ONLY) idx188=%d node=%#llx lr=%#llx\n",
                    (unsigned long long)before, (unsigned long long)after, idx188, (unsigned long long)node,
                    (unsigned long long)(lr - rt_img_base)); fflush(stderr); }
        }
        return 1;                                             /* we ran it */
    }
    case 0x22f22b4: {   /* zone loader: begin asset (w0 = asset type, x1 = asset struct) -- trace only */
        extern int rt_stream_trace; extern FILE *rt_strace_file(void);
        if (rt_stream_trace) { FILE *f = rt_strace_file(); if (f) { fprintf(f, "ASSET type=%u ptr=%#llx lr=%#llx\n", (unsigned)c->x[0],
            (unsigned long long)c->x[1], (unsigned long long)(c->x[30] - rt_img_base)); fflush(f); } }
        return 0;
    }
    case 0xfd7938: {    /* zone loader Load_Stream(w0=atStreamStart, x1=dest, x2=size): reads size bytes of zone
         * data to dest and advances the arena bump. ALWAYS-ON arena guard + defensive absurd-size skip;
         * verbose per-read trace only when WZM_STREAMTRACE names this zone. */
        extern int rt_stream_trace; extern FILE *rt_strace_file(void);
        static __thread int in_w = 0;
        if (in_w) return 0;
        uint64_t root = ld64(rt_img_base + 0x56613a8);
        uint32_t at = (uint32_t)c->x[0]; uint64_t dst = c->x[1], sz = c->x[2], lr = c->x[30] - rt_img_base;
        int blk = (root > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)(root + 0x18c), 4)) ? (int)lds32(root + 0x188) : -1;
        FILE *f = rt_stream_trace ? rt_strace_file() : NULL;
        if (f) { uint64_t pos = ld64(root + 0x100), tot = ld64(rt_img_base + 0x58eb2f0);
            fprintf(f, "LOAD at=%u blk=%d pos=%#llx dst=%#llx size=%#llx fileoff=%#llx lr=%#llx%s", at, blk, (unsigned long long)pos,
                (unsigned long long)dst, (unsigned long long)sz, (unsigned long long)tot, (unsigned long long)lr,
                sz > 0x8000000 ? "  <<< ABSURD SIZE" : ""); }
        /* Defensive: an at=0 read of an absurd size is a misparsed count*stride -- skip the body so the bump
         * does not run off the mapped arena and fault. (With the count guard below this should never fire for
         * the known walker; if it fires elsewhere, the loud log points at a new misparse to handle.) */
        static int ag = -1; if (ag < 0) ag = getenv("WZM_ARENA_GUARD") ? 1 : 0;
        if (ag && sz > 0x8000000) {
            static int n = 0; if (n < 20) { n++; fprintf(stderr, "[arenaguard] SKIPPED absurd Load_Stream size %#llx at lr=%#llx blk=%d (bump left un-advanced)\n",
                (unsigned long long)sz, (unsigned long long)lr, blk); fflush(stderr); }
            if (f) { fprintf(f, "  [skipped]\n"); fflush(f); }
            c->x[0] = 0; return 1;
        }
        in_w = 1; rt_call(c, rt_img_base + 0xfd7938); in_w = 0;
        /* Arena guard (offline): walker 0x3acb5cc reads dword0 of a 0x20 block-15 header as an element count and
         * then streams count*0x38. A frontend array is never > a few MB; when count*0x38 would exceed 64MB the
         * dword is misparsed data (a float), so zero it -> the walker takes its empty path and never issues the
         * ~185GB read that runs the bump off the arena. The asset (a tournament spectator camera) is simply absent. */
        if (ag && at != 1 && blk == 15 && lr == 0x3acb66c && dst > 0x10000 && !IsBadWritePtr((void *)(uintptr_t)dst, 4)) {
            uint32_t cnt = *(uint32_t *)(uintptr_t)dst;
            if ((uint64_t)cnt * 0x38 > 0x4000000) {
                static int n = 0; if (n < 20) { n++; fprintf(stderr, "[arenaguard] zeroed bogus block-15 array count %#x (would stream %#llx bytes) at walker 0x3acb5cc\n",
                    cnt, (unsigned long long)((uint64_t)cnt * 0x38)); fflush(stderr); }
                *(uint32_t *)(uintptr_t)dst = 0;
            }
        }
#if WZM_OLDMAPS
        /* [oldmap] Converted maps (Luxury etc., from 2.11.3): world (BSP) cluster cone culling off, 2026-12-10. The GPU world
         * pass (cluster_culling_two_pass_test_compacted) drops a cluster when dot(normalize(view), cone axis) >= cutoff
         * (32-byte cluster record: +16 packed 10:10:10 axis, +20 apex offset, +24 float cutoff; cutoff <= 0 = no test).
         * The cone data of the converted maps does not match 3.10's convention, so flat clusters (floors, walls, facades)
         * vanished depending on the view direction (Luxury: the street and buildings seen from inside the hotel).
         * The map's cluster array is read at 0x3a6537c (converted Luxury, stream trace) or at the same code in the sibling
         * loader 0x3a4a78c (count = header word +8, x32): after it is loaded, every positive cutoff
         * becomes 0. Frustum and occlusion culling stay. WZM_OLDMAP_CONES=1 keeps the converted cones (for tests). */
        if ((lr == 0x3a65380 || lr == 0x3a4a790) && at != 1 && sz >= 32 && dst > 0x10000) {
            extern volatile int rt_oldmap_live;
            static int keep = -1; if (keep < 0) { const char *e = getenv("WZM_OLDMAP_CONES"); keep = e && !strcmp(e, "1"); }
            if (rt_oldmap_live && !keep && !IsBadWritePtr((void *)(uintptr_t)dst, (size_t)sz)) {
                uint64_t n = sz / 32, off = 0;
                for (uint64_t i = 0; i < n; i++) {
                    volatile uint32_t *cut = (volatile uint32_t *)(uintptr_t)(dst + i * 32 + 24);
                    uint32_t v = *cut;
                    if (v != 0xff7fffffu && v != 0 && !(v & 0x80000000u)) { *cut = 0; off++; }
                }
                snprintf(b, sizeof b, "converted map: cone culling turned off for %llu of %llu world clusters", (unsigned long long)off, (unsigned long long)n);
                hook_line("oldmap", b);
            }
        }
#endif /* WZM_OLDMAPS */
        if (f) { uint64_t lim = sz < 128 ? sz : 128;
            if (at != 1 && sz && dst > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)dst, lim)) {
                fprintf(f, "  data:"); for (uint64_t k = 0; k < lim; k++) fprintf(f, "%s%02x", (k & 7) ? "" : " ", *(uint8_t *)(uintptr_t)(dst + k)); }
            if (lr == 0x3acb608 || lr == 0x3acb66c || lr == 0x3acb6ac) {   /* walker 0x3acb5cc: dump the asset's decision fields */
                uint64_t a = ld64(rt_img_base + 0xe056bd0);
                fprintf(f, "\n  [walker] asset=%#llx", (unsigned long long)a);
                if (a > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)a, 0x80)) {
                    static const int offs[] = {0x28,0x30,0x38,0x48,0x50,0x58,0x60,0x68,0x70};
                    for (unsigned oi = 0; oi < sizeof offs/sizeof offs[0]; oi++) fprintf(f, " [+%#x]=%#llx", offs[oi], (unsigned long long)ld64(a + offs[oi])); }
            }
            fprintf(f, "\n"); fflush(f); }
        return 1;
    }
    case 0x12279b4: {   /* Havok tagfile asset load(x0=&buf, x1=&size). When the asset payload is absent
         * (buf==0 or size==0) the reader 0x12753d8 would parse garbage and write tagfile section markers
         * ("TAG0" etc.) through an uninitialised scope -- corrupting neighbouring allocations, which is
         * what turns up later as bogus memory-profiler scope cookies. Skip the reader entirely and return
         * NULL so the asset is simply absent (the caller's handler tolerates a null object). */
        static int hs = -1; if (hs < 0) hs = getenv("WZM_HAVOK_SKIP") ? 1 : 0;
        if (!hs) return 0;                 /* gated off: run the real reader (default) */
        uint64_t buf = ld64(c->x[0]); uint32_t size = ld32(c->x[1]);
        if (buf == 0 || size == 0) {
            static int n = 0; if (n < 20) { n++; hook_line("havok", "empty tagfile asset -> skipping reader, returning NULL"); }
            c->x[0] = 0; return 1;
        }
        return 0;   /* real data -> run the loader */
    }
    case 0x22f1e1c: {
        if (rt_prot_active) rt_prot_streamops++;   /* memory-profiler histogram lookup(idx=w0, int *io=x1). The caller derives *io from a
         * packed scope cookie and then uses the returned value as a byte offset into an array (`ldr x8,[x8,x9]`).
         * On a thread whose scope buffer was overwritten (e.g. with Havok "TAG0" bytes) the input *io is wild
         * (observed 0x30474153 / 0xc5557fff, ~0.8-3.3 GB) and the result indexes out of bounds and faults.
         * Every legitimate input seen is <= ~0x20230 (131 KB); the gap to the garbage range is enormous. When
         * *io is absurd (> 16 MB), neutralise this one accounting call (write 0 -> the caller indexes element 0;
         * the grand-caller restores the scope pointer regardless, so game logic is unaffected). A normal input
         * runs the real lookup. The register holding the cookie varies between call sites, so the robust signal
         * is the already-computed value *io, not a fixed register. */
        static int hg = -1; if (hg < 0) hg = getenv("WZM_HISTO_GUARD") ? 1 : 0;
        if (hg && ld32(c->x[1]) > 0x20000000) {
            if (getenv("WZM_SCOPEDIAG")) { static int dn = 0; if (dn < 8) { dn++;
                uint64_t base = ld64(rt_img_base + 0xe0568f8);
                uint64_t p_ac0 = ld64(rt_img_base + 0xe053ac0), p_e50 = ld64(rt_img_base + 0xe053e50);
                uint64_t ck_ac0 = (p_ac0 > 0x10000 && !IsBadReadPtr((void*)(uintptr_t)p_ac0,8)) ? ld64(p_ac0) : 0;
                uint64_t ck_e50 = (p_e50 > 0x10000 && !IsBadReadPtr((void*)(uintptr_t)p_e50,8)) ? ld64(p_e50) : 0;
                fprintf(stderr, "[scopediag] garbage v=%#x idx=%u | base[e0568f8]=%#llx ac0=%#llx(ck %#llx) e50=%#llx(ck %#llx) lr=%#llx\n",
                    (unsigned)ld32(c->x[1]),(unsigned)c->x[0],(unsigned long long)base,
                    (unsigned long long)p_ac0,(unsigned long long)ck_ac0,(unsigned long long)p_e50,(unsigned long long)ck_e50,
                    (unsigned long long)(c->x[30]-rt_img_base)); fflush(stderr); } }
            st32(c->x[1], 0); c->x[0] = 0; return 1;
        }
        return 0;
    }
    case 0x47e3108: {   /* LuaJIT error throw (lua_State *L, int errcode): log the message and the C-frame chain */
        static int n = 0; if (n >= 80) break; n++;
        uint64_t L = c->x[0], sv[9], lr = c->x[30]; int code = (int)c->x[1];
        for (int i = 0; i < 9; i++) sv[i] = c->x[i];
        c->x[0] = L; c->x[1] = (uint64_t)(int64_t)-1; c->x[2] = 0; c->x[30] = 0;
        rt_call(c, rt_img_base + 0x47dbd60);                       /* lua_tolstring(L, -1, NULL) */
        const char *m = c->x[0] ? (const char *)HP(c->x[0]) : "(error object is not a string)";
        int o = snprintf(b, sizeof b, "error thrown (code %d, L %#llx, sp %#llx): %.1400s | cframes:", code, (unsigned long long)L, (unsigned long long)c->sp, m);
        for (int i = 0; i < 9; i++) c->x[i] = sv[i];
        c->x[30] = lr;
        uint64_t cf = ld64(L + 0x50);
        for (int k = 0; k < 8 && cf && o < (int)sizeof b - 60; k++) { uint64_t raw = cf & ~3ull;
            if (!raw) { o += snprintf(b + o, sizeof b - o, " %#llx(raw 0!)", (unsigned long long)cf); break; }
            o += snprintf(b + o, sizeof b - o, " %#llx(nres %d)", (unsigned long long)cf, (int)*(int32_t *)HP(raw + 0xc8));
            cf = ld64(raw + 0xa0); }
        hook_line("lua", b); break;
    }
    case 0x2467c10: {   /* shard FS pump(fs) — diagnostic while stuck */
        static int n = 0; if (!rt_shard_stuck || n >= 12) break; n++;
        uint64_t fs = c->x[0]; int q = 0;
        for (int i = 0; i < 256; i++) { uint64_t x = fs + 8 + (uint64_t)i * 0x80; if ((ld8(x) & 1) && (ld8(x + 1) & 1) && *(uint32_t *)HP(x + 0x70)) q++; }
        snprintf(b, sizeof b, "pump fs %#llx pause %u/%u qualifying ctx %d (caller %#llx)", (unsigned long long)(fs - rt_img_base), ld8(fs + 0xc80d), ld8(fs + 0xc80e), q,
                 (unsigned long long)(c->x[30] - rt_img_base));
        hook_line("shard", b); break;
    }
    case 0x2467df0: {   /* shard FS submit(fs, ctx) — diagnostic while stuck */
        static int n = 0; if (!rt_shard_stuck || n >= 12) break; n++;
        uint64_t fs = c->x[0], x = c->x[1]; int ring = *(int16_t *)HP(fs + 0xc80a);
        snprintf(b, sizeof b, "submit ctx %#llx lock %#x remaining %u slotring %d slot state %u", (unsigned long long)x, *(uint32_t *)HP(x + 4), *(uint32_t *)HP(x + 0x70),
                 ring, ld8(fs + 0x8008 + (uint64_t)(ring & 0xff) * 0x48));
        hook_line("shard", b); break;
    }
    case 0x1585d24: { static int n = 0; if (!rt_shard_stuck || n >= 12) break; n++;
        snprintf(b, sizeof b, "0x1585d24 entered (caller %#llx)", (unsigned long long)(c->x[30] - rt_img_base)); hook_line("shard", b); break; }
    case 0x158cc58: { static int n = 0; if (!rt_shard_stuck || n >= 12) break; n++;
        snprintf(b, sizeof b, "0x158cc58 entered (caller %#llx)", (unsigned long long)(c->x[30] - rt_img_base)); hook_line("shard", b); break; }
    case 0x159b87c: {   /* async read submit(req, off, len, buf): refuses when fewer than 9 request objects are free */
        static int n = 0, nlow = 0; int freeobj = *(int16_t *)HP(rt_img_base + 0x6c183b0);
        if (freeobj < 9 && nlow < 10) { nlow++; snprintf(b, sizeof b, "async read refused: only %d request objects free (off %#llx len %#llx)", freeobj,
                                                          (unsigned long long)c->x[1], (unsigned long long)c->x[2]); hook_line("shard", b); }
        if (!rt_shard_stuck || n >= 12) break; n++;
        snprintf(b, sizeof b, "async read req %#llx off %#llx len %#llx buf %#llx free objs %d", (unsigned long long)c->x[0], (unsigned long long)c->x[1],
                 (unsigned long long)c->x[2], (unsigned long long)c->x[3], freeobj); hook_line("shard", b); break;
    }
    case 0x24677c4: {   /* shard FS StartRead(fs, file, x2, x3, x4, w5) — diagnostic */
        static int n = 0; if (n >= 300 || !getenv("WZM_SHARD_LOG")) break; n++;
        snprintf(b, sizeof b, "StartRead file %#llx x2 %#llx x3 %#llx x4 %#llx w5 %d (caller %#llx)", (unsigned long long)c->x[1],
                 (unsigned long long)c->x[2], (unsigned long long)c->x[3], (unsigned long long)c->x[4], (int)c->x[5],
                 (unsigned long long)(c->x[30] - rt_img_base));
        hook_line("shard", b); break;
    }
    case 0x2468074: {   /* shard FS poll(fs, w1, ctx, &bytes) — log a context that is polled many times without progress */
        if (!getenv("WZM_SHARD_LOG")) break;
        uint64_t x = c->x[2]; if (!x) break;
        static uint64_t lctx; static uint32_t lrem, ldone, lout; static int same = 0, nlog = 0;
        uint32_t rem = *(volatile uint32_t *)HP(x + 0x70), done = *(volatile uint32_t *)HP(x + 0x74), out = *(volatile uint32_t *)HP(x + 0x78);
        if (x == lctx && rem == lrem && done == ldone && out == lout) same++; else { same = 0; lctx = x; lrem = rem; ldone = done; lout = out; }
        if (same == 2000) rt_shard_stuck = 1; else if (same == 0) rt_shard_stuck = 0;
        if (same == 2000 && nlog < 40) {   /* dump the shard FS state once per stuck context */
            uint64_t fs = rt_img_base + 0xc028bf8; int o = 0, nz = 0;
            for (int i = 0; i < 256; i++) if (ld8(fs + 0x8008 + i * 0x48)) nz++;
            o = snprintf(b, sizeof b, "fs state: ctxring %d slotring %d bytes c80c..f %u %u %u %u busy slots %d; this=%#llx thread-is-db %s",
                         (int)*(int16_t *)HP(fs + 0xc808), (int)*(int16_t *)HP(fs + 0xc80a), ld8(fs + 0xc80c), ld8(fs + 0xc80d), ld8(fs + 0xc80e), ld8(fs + 0xc80f),
                         nz, (unsigned long long)(c->x[0] - rt_img_base), "?");
            hook_line("shard", b);
            int shown = 0;
            for (int i = 0; i < 256 && shown < 16; i++) { uint64_t q = fs + 8 + (uint64_t)i * 0x80;
                if (!ld8(q)) continue; shown++;
                snprintf(b, sizeof b, "ctx[%d] %#llx b0 %u b1 %u prio %d lock %#x file %#llx size %u f4c %u chunk %u start %#llx buf %#llx off %#llx remaining %u done %u outstanding %d",
                         i, (unsigned long long)q, ld8(q), ld8(q + 1), (int)(int8_t)ld8(q + 2), *(uint32_t *)HP(q + 4), (unsigned long long)ld64(q + 0x40),
                         *(uint32_t *)HP(q + 0x48), *(uint32_t *)HP(q + 0x4c), (unsigned)*(uint16_t *)HP(q + 0x50), (unsigned long long)ld64(q + 0x58),
                         (unsigned long long)ld64(q + 0x60), (unsigned long long)ld64(q + 0x68), *(uint32_t *)HP(q + 0x70), *(uint32_t *)HP(q + 0x74), (int)*(uint32_t *)HP(q + 0x78));
                hook_line("shard", b); }
        }
        if ((same == 2000 || same == 200000) && nlog < 40) { nlog++;
            uint64_t file = ld64(x + 0x40);
            snprintf(b, sizeof b, "poll STUCK ctx %#llx file %#llx chunk %u/%u remaining %u done %u outstanding %d f48 %u f4c %u b0 %u b1 %u b2 %u",
                     (unsigned long long)x, (unsigned long long)file, (unsigned)*(uint16_t *)HP(x + 0x50), file ? (unsigned)*(uint16_t *)HP(file + 0x5a) : 0,
                     rem, done, (int)out, *(uint32_t *)HP(x + 0x48), *(uint32_t *)HP(x + 0x4c), ld8(x), ld8(x + 1), ld8(x + 2));
            hook_line("shard", b); }
        break;
    }
    case 0x24674c8: {   /* CDNI_GetShardHandleAndOffset(shard record r, u64 *offset): r[0] says where the shard lives:
                         * 0xff = on-disc (APK asset), 0xfe = loose file in shard_cache (sha1 name, then xxh64/<xhash>),
                         * 1..0xe0 = inside aggregate range file r[0]-1, 0 = not installed. Shards fetched outside CDNi
                         * (output/WZM/fetch_shards.py) are in shard_cache/xxh64 but CDNi's encrypted install DB still
                         * says 0, so a read of them is never issued and the Database thread waits forever. When the
                         * loose file exists, mark the record 0xfe so the engine's own loose-path code reads it.
                         * WZM_SHARD_LOOSE=0 disables. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_SHARD_LOOSE"); on = !(e && !strcmp(e, "0")); }
        uint64_t r = c->x[0];
        if (r && getenv("WZM_SHARD_LOG")) {   /* diagnostic: each distinct shard record and its location byte */
            static uint64_t seen[512]; static int ns = 0; uint64_t key = ld64(r + 0x10) ^ ((uint64_t)ld8(r) << 56);
            int found = 0; for (int i = 0; i < ns; i++) if (seen[i] == key) { found = 1; break; }
            static int nstuck = 0; if (found && rt_shard_stuck && nstuck < 20) { nstuck++; found = 0; }
            if (!found && ns < 512) { seen[ns++] = key;
                snprintf(b, sizeof b, "lookup %016llx loc %#x rec %#llx (caller %#llx)", (unsigned long long)ld64(r + 0x10), ld8(r),
                         (unsigned long long)(r - rt_img_base), (unsigned long long)(c->x[30] - rt_img_base));
                hook_line("shard", b); }
        }
        if (!on || !r || ld8(r) != 0) break;
        char g[256], hp[2048];
        snprintf(g, sizeof g, "/storage/emulated/0/Android/data/com.activision.callofduty.wzm310x/files/shard_cache/xxh64/%016llx",
                 (unsigned long long)ld64(r + 0x10));
        rt_host_path(g, hp, sizeof hp);
        FILE *f = fopen(hp, "rb"); if (!f) break; fclose(f);
        *(volatile uint8_t *)HP(r) = 0xfe;
        static int n = 0; if (n < 40) { n++; snprintf(b, sizeof b, "shard %016llx: not registered with CDNi, present in shard_cache/xxh64 -> read as loose file",
                                                     (unsigned long long)ld64(r + 0x10)); hook_line("shard", b); }
        break;
    }
    case 0x188a710: {   /* render-resolution percent(w0 = 100, w1 = preset, w2 = window w, w3 = h) -> percent of the window.
                         * Presets 1..8 are pixel budgets (0.39 / 0.52 / 0.79 / 1.05 / 1.57 / 2.10 / 3.15 / 4.19 MP):
                         * percent = 100 * sqrt(budget / (w*h)); preset 0 = native; a dvar switches to a custom budget in
                         * K pixels. The caller (0x188631c) treats > 99 as native, rounds height and width to multiples of
                         * 32 and keeps the window's aspect (width +-32). [graphics] render_scale = 25..100 (percent of
                         * the window) replaces the game's choice; 0 / unset = the game's own setting. WZM_RENDER_SCALE overrides. */
        extern int rt_gfx_render_scale(void);   /* re-read on every call: the ADVANCED GRAPHICS menu changes it live */
        int pct = rt_gfx_render_scale();
        static int said = 0;
        if (said < 40) { said++; char b[200]; snprintf(b, sizeof b, "render resolution: game preset %d for %dx%d%s", (int)c->x[1], (int)c->x[2], (int)c->x[3],
                                                     pct ? " -> overridden by render_scale" : ""); hook_line("gfx", b); }
        if (!pct) break;
        c->x[0] = (uint64_t)pct; return 1;
    }
    case 0x17f5270: {   /* online-service connect retry(int controller). The connect state machine (0x17f4b8c, state in
                         * [0x77c2fc0], retry mode in [0x77c2fc4]) calls this whenever the Demonware connection fails: it
                         * tears the connection down (0x374db74, which polls every 20 ms for up to 1 s until the sockets
                         * drain) and starts a new attempt. The give-up test calls 0x356a18c, which always answers 0 in
                         * this build, so offline it retried every frame and the main thread spent most of each frame
                         * asleep in that teardown (menu at 2-7 fps). Offline there is nothing to connect to: take the
                         * function's own give-up exit (state 5 "failed", mode 3 = no further retries) without the
                         * teardown. WZM_NET_RETRY=1 keeps the original behaviour. */
        static int on = -1;
        if (on < 0) { extern int rt_net_no_internet(void); const char *e = getenv("WZM_NET_RETRY"); on = rt_net_no_internet() && !(e && !strcmp(e, "1")); }
        if (!on) break;
        *(volatile uint32_t *)(rt_img_base + 0x77c2fc0) = 5;
        *(volatile uint32_t *)(rt_img_base + 0x77c2fc4) = 3;
        static int said = 0; if (!said) { said = 1; hook_line("net", "offline: online-service reconnect loop stopped (no teardown/retry each frame)"); }
        return 1;
    }
    case 0x1f63e50: {   /* frontend scene state machine reset (state -> 0); who resets it, from which state */
        static int n = 0; if (n >= 60) break; n++;
        snprintf(b, sizeof b, "scene reset from state %d (caller %#llx, lr2 %#llx)", (int)ld32(rt_img_base + 0xba11cb8), (unsigned long long)(c->x[30] - rt_img_base),
                 (unsigned long long)(c->x[29] ? ld64(c->x[29] + 8) - rt_img_base : 0));
        hook_line("scene", b); break;
    }
    case 0x1f63cc8:     /* frontend scene: second reset path (state -> 0) */
    case 0x1f63f2c: {   /* frontend scene: start (state 0 -> 1) */
        static int n = 0; if (n >= 80) break; n++;
        snprintf(b, sizeof b, "scene %s in state %d (caller %#llx, lr2 %#llx)", off == 0x1f63cc8 ? "reset(2)" : "start",
                 (int)ld32(rt_img_base + 0xba11cb8), (unsigned long long)(c->x[30] - rt_img_base), (unsigned long long)(c->x[29] ? ld64(c->x[29] + 8) - rt_img_base : 0));
        hook_line("scene", b); break;
    }
    case 0x2441618: {   /* stream FS: register a file in the 14-slot table at obj+0x15188 (key = 8 bytes at arg1+0x54) */
        static int n = 0; if (n >= 150 || !c->x[1]) break; n++;
        snprintf(b, sizeof b, "stream register key %016llx (scene state %d, caller %#llx, lr2 %#llx)", (unsigned long long)ld64(c->x[1] + 0x54),
                 (int)ld32(rt_img_base + 0xba11cb8), (unsigned long long)(c->x[30] - rt_img_base), (unsigned long long)(c->x[29] ? ld64(c->x[29] + 8) - rt_img_base : 0));
        hook_line("scene", b); break;
    }
    case 0x374c650: {   /* Demonware bdNet status setter(net, status) -> [net+0x5ba0]; statuses (table 0x55717b0): -4
                         * PARAMS_CONFIG_ERROR, -3 BIND_ERROR, -2 ONLINE_FAILED, -1 INIT_FAILED, 0 STOPPED, 1 PENDING, 2 DONE.
                         * Offline the "online" step (NAT discovery via genesis.stun.*.demonware.net) fails -> ONLINE_FAILED,
                         * and the socket router then never drives connections, including the local client<->server
                         * connection the frontend 3D scene needs (0x20ec9c0 drops it: "#x466982181117add69"). Offline we
                         * finish the start-up as DONE without NAT discovery. WZM_BDNET_LOCAL=0 off. */
        static int on = -1; if (on < 0) { extern int rt_net_no_internet(void); const char *e = getenv("WZM_BDNET_LOCAL"); on = rt_net_no_internet() && !(e && !strcmp(e, "0")); }
        static int n = 0; if (n < 30) { n++; snprintf(b, sizeof b, "bdNet status -> %d%s (caller %#llx)", (int)c->x[1], on && (int)c->x[1] == -2 ? " -> DONE (offline, local only)" : "", (unsigned long long)(c->x[30] - rt_img_base)); hook_line("net", b); }
        if (on && (int)c->x[1] == -2) c->x[1] = 2;
        break;   /* run the setter with the (possibly changed) status */
    }
    case 0x374ccb0: {   /* Demonware bdNet pump (x0 = bdNet object, status [x0+0x5ba0], start params at x0+0x5570).
                         * Start params +4 / +5 enable the two internet discovery steps (STUN NAT-type discovery via
                         * genesis.stun.*.demonware.net, object +0x268; second discovery service, object +0x270).
                         * Offline both fail, bdNet ends at -2 ONLINE_FAILED, the socket router is never brought up and
                         * no local common address exists -- so the in-process client<->listen-server connection
                         * (frontend 3D lobby, private matches) stays in state 1 forever. With both steps disabled the
                         * pump takes Demonware's own LAN path: local common address from the interface list, status
                         * 2 DONE. Applied while there is no internet connection. WZM_BDNET_LAN=0 off. */
        static int on = -1; if (on < 0) { extern int rt_net_no_internet(void); const char *e = getenv("WZM_BDNET_LAN"); on = rt_net_no_internet() && !(e && !strcmp(e, "0")); }
        if (!on || !c->x[0]) break;
        volatile uint8_t *pf = (volatile uint8_t *)(uintptr_t)(c->x[0] + 0x5574);
        int32_t st = *(volatile int32_t *)(uintptr_t)(c->x[0] + 0x5ba0);
        if (st == 1 && (pf[0] || pf[1])) {
            snprintf(b, sizeof b, "bdNet start: internet discovery steps (NAT %u, second %u) disabled -> LAN mode (offline)", pf[0], pf[1]);
            hook_line("net", b); pf[0] = 0; pf[1] = 0;
        }
        break;
    }
    case 0x12446f4: {   /* party join failure telemetry (dlog_event_client_join_failure): log the error fields it sends.
                         * x0 = party/lobby join object; [x0+0x101e0+0x1c] error_state, +0x29 error_reason, +0x2b error_response,
                         * x0+0x10200 error message source. */
        static volatile long n = 0; if (InterlockedIncrement(&n) > 20) break;
        uint8_t *o = (uint8_t *)HP(c->x[0]); const uint8_t *e = o + 0x10200; char hx[200]; int k = 0;
        for (int i = 0; i < 64 && k < 190; i++) k += snprintf(hx + k, sizeof hx - k, "%02x", e[i]);
        snprintf(b, sizeof b, "join failure: error_state %d error_reason %u error_response %u lobby fields %#x/%#x; error src %s (lr %#llx)",
                 *(int32_t *)(o + 0x101e0 + 0x1c), o[0x101e0 + 0x29], o[0x101e0 + 0x2b], *(uint32_t *)(o + 0x101e0 + 8), *(uint32_t *)(o + 0x101e0 + 0xc),
                 hx, (unsigned long long)(c->x[30] - rt_img_base));
        hook_line("lan", b);
        break;
    }
    case 0x145d304: {   /* party "joiners need the full game" check (0x145d304(party) -> 1). A LAN host refuses a joiner whose join
                         * request says it is not a full-game client with pa_joinfailed reason 36 ("This content is only available
                         * in the full game", sent at 0x14653dc / 0x1465e10). This offline build has no trial/launch-chunk
                         * clients, so the check always answers 0. WZM_KEEP_FULLGAME_CHECK=1 restores it. */
        static int keep = -1; if (keep < 0) { const char *e = getenv("WZM_KEEP_FULLGAME_CHECK"); keep = e && atoi(e) != 0; }
        if (keep) break;
        static volatile long n = 0;
        if (InterlockedIncrement(&n) <= 5) {
            snprintf(b, sizeof b, "full-game join check (0x145d304, caller %#llx) -> 0: LAN joiners are accepted", (unsigned long long)(c->x[30] - rt_img_base));
            hook_line("lan", b);
        }
        c->x[0] = 0; return 1;
    }
    case 0x1549bd4: case 0x1549d10: case 0x154a04c: case 0x154a110: case 0x1549c70: case 0x1549ddc: case 0x1549b6c: case 0x1549b04:
    case 0x114b350: case 0x154a6d0: {
        /* LAN party-state writer trace (host side of the joiner desync): writes called from the partystate writer
         * (0x145aaf0..0x145c080) -> lan_msg_w.txt with caller, bit position before the write and the value. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_LAN_MSG_TRACE"); on = e && atoi(e) != 0; }   /* hooks only in tools/hooks.txt when tracing */
        uint64_t lr = c->x[30] - rt_img_base;
        if (!on || lr < 0x145aaf0 || lr >= 0x145c080) break;
        static FILE *f; static volatile long lines = 0;
        if (lines > 20000) break;
        if (!f) f = fopen("lan_msg_w.txt", "w"); if (!f) break;
        uint64_t m = off == 0x114b350 ? c->x[1] : c->x[0];
        fprintf(f, "W %#llx from %#llx bitpos %d x1 %#llx x2 %#llx\n", (unsigned long long)off, (unsigned long long)lr,
                *(int32_t *)HP(m + 0x28), (unsigned long long)c->x[1], (unsigned long long)c->x[2]);
        fflush(f); InterlockedIncrement(&lines);
        break;
    }
    case 0x1248198: case 0x154c944: case 0x154c83c: case 0x154cc94: case 0x154ca14: case 0x154c8b8: case 0x154d184: case 0x154ed14: {
        /* LAN party-state message trace (joiner crash: the state handler 0x1248198 read member slot 0xd1).
         * Entry of 0x1248198(party, ?, msg, ?): dump the message. Reads (byte 0x154c944, bit 0x154c83c, 0x154cc94, 0x154ca14,
         * bits(n) 0x154c8b8, 0x154d184, 0x154ed14) called from the handler: log caller and bit position. -> lan_msg.txt */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_LAN_MSG_TRACE"); on = e && atoi(e) != 0; }   /* hooks only in tools/hooks.txt when tracing */
        if (!on) break;
        uint64_t lr = c->x[30] - rt_img_base;
        static FILE *f; static volatile long lines = 0;
        if (off == 0x1248198) {
            if (lines > 20000) break;
            if (!f) f = fopen("lan_msg.txt", "w"); if (!f) break;
            uint64_t m = c->x[2];
            uint64_t d1 = *(uint64_t *)HP(m + 8), d2 = *(uint64_t *)HP(m + 0x10);
            int s1 = *(int32_t *)HP(m + 0x1c), s2 = *(int32_t *)HP(m + 0x20), bp = *(int32_t *)HP(m + 0x28);
            fprintf(f, "MSG party %#llx x1 %#llx x3 %#llx lr %#llx: overflow %u size1 %d size2 %d bitpos %d head %08x %08x %08x\n",
                    (unsigned long long)c->x[0], (unsigned long long)c->x[1], (unsigned long long)c->x[3], (unsigned long long)lr,
                    *(uint8_t *)HP(m), s1, s2, bp, *(uint32_t *)HP(m + 0x14), *(uint32_t *)HP(m + 0x18), *(uint32_t *)HP(m + 0x24));
            for (int part = 0; part < 2; part++) {
                uint64_t d = part ? d2 : d1; int sz = part ? s2 : s1; if (!d || sz <= 0) continue; if (sz > 4096) sz = 4096;
                fprintf(f, "DATA%d", part + 1);
                for (int i = 0; i < sz; i++) fprintf(f, "%s%02x", (i % 32) ? "" : "\n  ", *(uint8_t *)HP(d + i));
                fprintf(f, "\n");
            }
            fflush(f); lines += 10; break;
        }
        if (lr < 0x1248198 || lr >= 0x1249ac0 || !f || lines > 20000) break;
        fprintf(f, "R %#llx from %#llx bitpos %d n %d ovf %u\n", (unsigned long long)off, (unsigned long long)lr,
                *(int32_t *)HP(c->x[0] + 0x28), (int)c->x[1], *(uint8_t *)HP(c->x[0]));
        InterlockedIncrement(&lines);
        fflush(f);
        break;
    }
    case 0x119bec8: {   /* party member removal (0x119bec8(party, slot, ...)): it unlinks the member's xuid from the party's
                         * xuid hash map (0x185 bucket heads at party+0x1f5d8, circular lists [next, key], an empty bucket
                         * points to itself, count at party+0x20200). A LAN joiner crashed here (Ally log 2026-11-29 23:51:
                         * null node, "accessing 0x8") because a chain held a null link. Repair null links to the bucket
                         * itself (= end of list) before the walk. WZM_PARTY_MAP_FIX=0 off. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_PARTY_MAP_FIX"); on = !(e && !strcmp(e, "0")); }
        if (!on || !c->x[0]) break;
        uint64_t base = c->x[0] + 0x1f5d8; int fixed = 0, nodes = 0;
        for (int i = 0; i < 0x185; i++) {
            uint64_t head = base + 8ull * (uint64_t)i, p = head;
            for (int k = 0; k < 64; k++) {
                uint64_t n = *(uint64_t *)HP(p);
                if (n == head) break;
                if (!n) { *(uint64_t *)HP(p) = head; fixed++; break; }
                nodes++; p = n;
            }
        }
        static volatile long nl = 0;
        if (InterlockedIncrement(&nl) <= 20) {
            snprintf(b, sizeof b, "member removal (party %#llx, slot %d, caller %#llx): xuid map %d node(s), %d null link(s) repaired",
                     (unsigned long long)c->x[0], (int)c->x[1], (unsigned long long)(c->x[30] - rt_img_base), nodes, fixed);
            hook_line("lan", b);
        }
        break;
    }
    case 0x1246174: {   /* party leave with error (0x1246174(party, x1, show_error, err)): who makes the joiner leave */
        { extern void lab_lobby_drop(int, int); lab_lobby_drop(1, (int)c->x[2]); }   /* [lobby] the guest's DISCONNECTED dialog */
        static volatile long n = 0; if (InterlockedIncrement(&n) > 20) break;
        char hx[80] = ""; int k = 0;
        if (c->x[3]) for (int i = 0; i < 24; i++) k += snprintf(hx + k, sizeof hx - k, "%02x", *(uint8_t *)HP(c->x[3] + i));
        snprintf(b, sizeof b, "party leave 0x1246174(party %#llx x1 %#llx w2 %u err %s) lr %#llx", (unsigned long long)c->x[0],
                 (unsigned long long)c->x[1], (unsigned)c->x[2], hx, (unsigned long long)(c->x[30] - rt_img_base));
        hook_line("lan", b);
        break;
    }
    case 0x1244f90: case 0x1ca8aa8: case 0x119c6b8: {   /* LAN join error source: 0x1244f90(obj, reason, category) sets the party
                         * join error (reason 36 = "only available in the full game"); 0x1ca8aa8(ctl, reason, ...) local lobby error;
                         * 0x119c6b8 client handler for a host reply. Log args + caller, and the three bool dvars 0x1246xxx checks. */
        if (off == 0x1ca8aa8) { extern void lab_lobby_drop(int, int); lab_lobby_drop(2, (int)c->x[1]); }   /* [lobby] lobby error */
        static volatile long n = 0; if (InterlockedIncrement(&n) > 40) break;
        char dv[300]; int k = 0; static const uint32_t slots[3] = { 0x5658be0, 0x5659a48, 0x5659a50 };
        for (int i = 0; i < 3; i++) {
            uint64_t pp = *(uint64_t *)HP(rt_img_base + slots[i]); uint64_t d = pp ? *(uint64_t *)HP(pp) : 0;
            k += snprintf(dv + k, sizeof dv - k, " dvar%d %#llx:", i, (unsigned long long)d);
            if (d) for (int j = 0; j < 0x30 && k < 280; j += 8) k += snprintf(dv + k, sizeof dv - k, " %016llx", (unsigned long long)*(uint64_t *)HP(d + j));
        }
        snprintf(b, sizeof b, "join error %#llx(x0 %#llx w1 %u w2 %u w3 %u) lr %#llx;%s", (unsigned long long)off, (unsigned long long)c->x[0],
                 (unsigned)c->x[1], (unsigned)c->x[2], (unsigned)c->x[3], (unsigned long long)(c->x[30] - rt_img_base), dv);
        hook_line("lan", b);
        break;
    }
    case 0x365bf90: {   /* telemetry: add string field; log the join-failure error_message (called from 0x124494c) */
        if (c->x[30] - rt_img_base != 0x1244950) break;
        const char *v = (const char *)HP(c->x[2]);
        snprintf(b, sizeof b, "join failure: error_message '%.300s'", v ? v : "(null)");
        hook_line("lan", b);
        break;
    }
    case 0x20a9784: {   /* registered-file lookup by path hash (0x20a9784(hash) -> found; not found raises DEV ERROR 11883).
                         * LAN test: log the path string the two callers hash (x19[x22] at 0x20cc4f0, x19[x23] at 0x20cc734). */
        uint64_t ret = c->x[30] - rt_img_base; static volatile long n = 0;
        if ((ret == 0x20cc4f4 || ret == 0x20cc738) && InterlockedIncrement(&n) <= 300) {
            const char *str = *(const char **)(c->x[19] + 8 * (ret == 0x20cc4f4 ? c->x[22] : c->x[23]));
            snprintf(b, sizeof b, "file lookup hash %#llx '%.200s' (lr %#llx)", (unsigned long long)c->x[0], str ? str : "(null)", (unsigned long long)ret);
            hook_line("lan", b);
        }
        break;
    }
    case 0x2447de4: case 0x2447a40: case 0x17f5bc8: case 0x14c76f8: case 0x1244d24:
    case 0x378cf8c: case 0x37735cc: case 0x37732b0: case 0x3785180: case 0x3778650: case 0x377e874: {   /* + socket router init (vt[4] 0x378cf8c) and its checks */
        /* LAN join trace (WZM_LAN_TRACE=0 off): the party join (0x14c76f8 -> 0x1244d24) opens a socket-router connection
         * (0x2447de4 -> 0x2441618 endpoint, 0x2447a40 new connection) and asks the bdNet object to connect it
         * (0x17f5bc8 -> bdNet vtable +0x38). Logged with args and the bdNet object's vtable target. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_LAN_TRACE"); on = !(e && !strcmp(e, "0")); }
        static volatile long n = 0; if (!on || InterlockedIncrement(&n) > 200) break;
        uint64_t bd = *(uint64_t *)HP(rt_img_base + 0x5f94c08), vt = bd ? *(uint64_t *)HP(bd) : 0;
        uint64_t f38 = vt ? *(uint64_t *)HP(vt + 0x38) : 0;
        snprintf(b, sizeof b, "trace %#llx(x0 %#llx x1 %#llx x2 %#llx x3 %#llx x4 %#llx) lr %#llx; bdNet %#llx status %d vt+0x38 img+%#llx",
                 (unsigned long long)off, (unsigned long long)c->x[0], (unsigned long long)c->x[1], (unsigned long long)c->x[2], (unsigned long long)c->x[3], (unsigned long long)c->x[4],
                 (unsigned long long)(c->x[30] - rt_img_base), (unsigned long long)bd, bd ? (int)*(int32_t *)HP(bd + 0x5ba0) : -1,
                 (unsigned long long)(f38 >= rt_img_base ? f38 - rt_img_base : f38));
        hook_line("lan", b);
        if (off == 0x17f5bc8 && c->x[1]) {   /* connection: [x1] -> obj, [[obj+0x10]+0x3c0] already-connected flag, [obj+0x28] state */
            uint64_t o = *(uint64_t *)HP(c->x[1]); uint64_t o10 = o ? *(uint64_t *)HP(o + 0x10) : 0;
            { int q = snprintf(b, sizeof b, "  conn obj %#llx state %d, sub %#llx flag3c0 %d count+0x18 %d; sub bytes:", (unsigned long long)o, o ? (int)*(int32_t *)HP(o + 0x28) : -1, (unsigned long long)o10, o10 ? (int)*(uint8_t *)HP(o10 + 0x3c0) : -1, o10 ? (int)*(int32_t *)HP(o10 + 0x18) : -1);
              for (int k = 0; o10 && k < 0xc0 && q < (int)sizeof b - 4; k++) q += snprintf(b + q, sizeof b - q, "%s%02x", (k & 15) ? "" : " ", *(uint8_t *)HP(o10 + k)); }
            hook_line("lan", b);
            uint64_t rtr = bd ? *(uint64_t *)HP(bd + 0x258) : 0, rvt = rtr ? *(uint64_t *)HP(rtr) : 0;
            int o2 = snprintf(b, sizeof b, "  router %#llx state+0x78 %d vtable img+%#llx:", (unsigned long long)rtr, rtr ? (int)*(int32_t *)HP(rtr + 0x78) : -99, (unsigned long long)(rvt ? rvt - rt_img_base : 0));
            for (int k = 0; rvt && k < 16 && o2 < (int)sizeof b - 24; k++) { uint64_t f = *(uint64_t *)HP(rvt + 8 * k); o2 += snprintf(b + o2, sizeof b - o2, " %#llx", (unsigned long long)(f >= rt_img_base ? f - rt_img_base : f)); }
            hook_line("lan", b);
        }
        break;
    }
    case 0x200177c: {   /* LAN join: after the host's connectResponse the joining client calls 0x200177c(localClient), which
                         * busy-loops (no frames) pumping the network (0x17f7a88) until state 25 is in the client's state set
                         * ([[img+0x565bf40] + lc*0xa8]: int count at +120, entries from +12; 0x1516404 = "contains"),
                         * i.e. until the online services are connected. Offline they never are: the joiner hung at 0 fps
                         * (2026-12-02, PC joining the Ally). Offline and without state 25: skip that wait, still run the
                         * follow-up 0x20017f8(lc) and its second wait (byte [img+0xba6f57c+lc], at most 5 s), then return.
                         * WZM_JOIN_ONLINE_WAIT=1 keeps the original wait. */
        static int on = -1; if (on < 0) { extern int rt_net_no_internet(void); const char *e = getenv("WZM_JOIN_ONLINE_WAIT"); on = rt_net_no_internet() && !(e && !strcmp(e, "1")); }
        if (!on) break;
        int lc = (int32_t)c->x[0];
        uint64_t base = *(uint64_t *)HP(IMG(0x565bf40));
        if (!base || lc < 0 || lc > 3) break;
        uint64_t obj = base + (uint64_t)lc * 0xa8;
        int32_t cnt = *(int32_t *)HP(obj + 120), has = 0;
        for (int i = 0; i < cnt && i < 64; i++) if (*(uint32_t *)HP(obj + 12 + 4 * (uint64_t)i) == 25) { has = 1; break; }
        if (has) break;                                       /* online state already there: the original loop ends at once */
        snprintf(b, sizeof b, "join: client %d waits for online services (state 25 not set, %d states): wait skipped (offline)", lc, (int)cnt);
        hook_line("lan", b);
        uint64_t sv[31]; memcpy(sv, c->x, sizeof sv);
        c->x[0] = (uint64_t)(uint32_t)lc; c->x[30] = 0; rt_call(c, IMG(0x20017f8));
        int loops = 0;
        for (; loops < 500 && *(volatile uint8_t *)HP(IMG(0xba6f57c) + (uint64_t)lc); loops++) {   /* 500 x ~10 ms */
#ifdef _WIN32
            Sleep(10);
#else
            usleep(10000);
#endif
            c->x[0] = (uint64_t)(uint32_t)lc; c->x[30] = 0; rt_call(c, IMG(0x17f7a88));
            c->x[0] = IMG(0x5f7e4f0); c->x[30] = 0; rt_call(c, IMG(0x11bfdc0));
        }
        snprintf(b, sizeof b, "join: follow-up done (second wait %s after %d loops)", *(volatile uint8_t *)HP(IMG(0xba6f57c) + (uint64_t)lc) ? "GAVE UP" : "ended", loops);
        hook_line("lan", b);
        memcpy(c->x, sv, sizeof sv);
        return 1;
    }
    case 0x2448238:     /* connection usable (state 3..5) */
    case 0x2448ad0: {   /* connection connected (state 5) -- EXPERIMENT: the client connect routine 0x20ec9c0 checks the
                         * local client<->server connection (a Demonware socket-router connection) synchronously right
                         * after creating it; offline it never leaves state 1 and the engine drops ("#x466982181117add69").
                         * Answer 1 for the two calls in 0x20ec9c0 only (ret 0x20eca70 / 0x20ecaa0). WZM_LOCAL_CONN=0 off. */
        static int on = -1; if (on < 0) { extern int rt_net_no_internet(void); const char *e = getenv("WZM_LOCAL_CONN"); on = rt_net_no_internet() && !(e && !strcmp(e, "0")); }
        uint64_t ret = c->x[30] - rt_img_base;
        if (!on || (ret != 0x20eca70 && ret != 0x20ecaa0)) break;
        static int n = 0; if (n < 20) { n++; snprintf(b, sizeof b, "client connect: local connection check %s answered 1 (offline)", off == 0x2448238 ? "usable" : "connected"); hook_line("net", b); }
        c->x[0] = 1; return 1;
    }
    case 0x2446ab8: {   /* "online service usable" (-> 0x17f4f18: connect state [0x77c2fc0] in 2..4). The frontend scene state
                         * machine (0x1f64410, state 4, call at 0x1f646b8) waits for it before loading the 3D lobby scene
                         * (operator models; the Lab Lua binds Play only once the scene is renderable). Offline the
                         * service never connects (it rests in state 5 "gave up"), so the scene waited forever. Answered 1
                         * for that call site only while offline. WZM_SCENE_GATE=0 off. */
        static int on = -1; if (on < 0) { extern int rt_net_no_internet(void); const char *e = getenv("WZM_SCENE_GATE"); on = rt_net_no_internet() && !(e && !strcmp(e, "0")); }
        if (!on || c->x[30] - rt_img_base != 0x1f646bc) break;
        static int said = 0; if (!said) { said = 1; hook_line("lab", "scene gate: online-service check answered 1 for the frontend scene (offline)"); }
        c->x[0] = 1; return 1;
    }
    case 0x134febc: {   /* client-state flag test (int client, uint flagBit) -> bool. The Lab mod's "scoped scene gate":
                         * when the frontend-scene state machine (0x1f6416c, call at 0x1f64684) asks client 0 for flag
                         * 0x2000 (the connected-to-server state), answer 1 so the scene proceeds without the
                         * "connecting to server" phase. The check is a pure read, so it is not run. WZM_SCENE_GATE=0 off. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_SCENE_GATE"); on = !(e && !strcmp(e, "0")); }
        /* Fence index = log2(flag) into the table at 0x55248c8: 0x2000 = ONLINE (what the Lab mod answers), 4 =
         * NETWORKING, asked right after at 0x1f64694. On a phone NETWORKING passes because the device has a network;
         * offline here it never does, so the frontend scene stopped in state 3 (isSceneRenderable false: no operator
         * models, Play never bound by the Lab Lua). Same scoped answer for that one call site. */
        uint64_t ret = c->x[30] - rt_img_base;
        int online = ret == 0x1f64688 && (uint32_t)c->x[1] == 0x2000, net = ret == 0x1f64698 && (uint32_t)c->x[1] == 4;
        if (!on || (int)c->x[0] != 0 || (!online && !net)) break;
        static int said = 0, said2 = 0;
        if (online && !said) { said = 1; hook_line("lab", "scene gate: client 0 ONLINE fence answered 1 (Lab mod skips the connecting screen)"); }
        if (net && !said2) { said2 = 1; hook_line("lab", "scene gate: client 0 NETWORKING fence answered 1 (offline: no network to wait for)"); }
        c->x[0] = 1; return 1;
    }
    case 0x2854a30: {   /* legacy GPU allow-list check (returns 1 = supported). The Lab mod overrides a 0 result to 1 when
                         * it is called from the start-up gate (0x19ea3d0) or the CDN-download gate (0x15ab9ac) and Vulkan
                         * is already up (renderer at [0x5657488] with its device pointers set). Same rule here; for those
                         * two callers the check's own answer then no longer matters, so it is not run. WZM_GPU_GATE=0 off. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_GPU_GATE"); on = !(e && !strcmp(e, "0")); }
        uint64_t ret = c->x[30] - rt_img_base;
        if (!on || (ret != 0x19ea3d4 && ret != 0x15ab9b0)) break;
        uint64_t vk = ld64(rt_img_base + 0x5657488);   /* renderer.readPointer() in the Lab script */
        if (!vk || !ld64(vk) || !ld64(vk + 0x240)) break;
        static int said = 0; if (!said) { said = 1; hook_line("gpu", "legacy GPU allow-list check overridden for start-up/download gates (as the Lab mod does)"); }
        c->x[0] = 1; return 1;
    }
    case 0x48e7ed4: {   /* ERR_put_error(int lib, int func, int reason, const char *file, int line) */
        unsigned lib = (unsigned)c->x[0] & 0xff, func = (unsigned)c->x[1] & 0xfff, reason = (unsigned)c->x[2] & 0xfff;
        const char *file = c->x[3] ? (const char *)HP(c->x[3]) : "?";
        snprintf(b, sizeof b, "error %s(%u) func %u reason %u at %s:%u  (code %08X)", ossl_lib_name(lib), lib, func, reason,
                 file, (unsigned)c->x[4], (lib << 24) | (func << 12) | reason);
        hook_line("openssl", b); break;
    }
    case 0x48ade84:     /* Curl_failf(struct Curl_easy *, const char *fmt, ...) */
        if (c->x[1]) { rt_guest_format(c, b, sizeof b, 1); hook_line("curl error", b); } break;
    case 0x48adf70:     /* Curl_infof(struct Curl_easy *, const char *fmt, ...): only reached when verbose is on */
        if (c->x[1]) { rt_guest_format(c, b, sizeof b, 1); hook_line("curl", b); } break;
    case 0x4a838e8: {   /* OpenSSL by_dir get_cert_by_subject(X509_LOOKUP *, X509_LOOKUP_TYPE, X509_NAME *, X509_OBJECT *):
                         * log the DER of the name being looked up (X509_NAME: +0x10 BUF_MEM *bytes {length, data}) */
        uint64_t nm = c->x[2]; if (!nm) break;
        uint64_t bm = ld64(nm + 0x10); if (!bm) break;
        uint64_t len = ld64(bm), dp = ld64(bm + 8); if (!dp || len > 1000) break;
        int o = snprintf(b, sizeof b, "lookup type %u name DER (%llu bytes): ", (unsigned)c->x[1], (unsigned long long)len);
        for (uint64_t k = 0; k < len && o < (int)sizeof b - 3; k++) o += snprintf(b + o, sizeof b - o, "%02x", ld8(dp + k));
        hook_line("ca", b); break;
    }
    case 0xfca1e0: {    /* engine: open a zone's fastfile (x0 = zone name) */
#if WZM_OLDMAPS
        {   /* [oldmap] zone redirect: a converted map's techsets zone is a byte copy of a 3.10 map's (crash2). Loaded
             * under its own name its shaders/images are never streamed (the in-game PSO compile stops at 536/835 and
             * the client waits at load state 3); loaded under the original name it streams like that map does.
             * WZM_ZONE_REDIRECT="from=to,..." replaces the default; "0" turns it off. */
            static char zr[8][2][64]; static int nzr = -1;
            if (nzr < 0) { nzr = 0; char buf[600]; const char *e = getenv("WZM_ZONE_REDIRECT");
                if (e && *e && strcmp(e, "0")) {   /* off unless set (the Shipment->crash2 techsets test did not help) */
                    snprintf(buf, sizeof buf, "%s", e);
                    for (char *t = strtok(buf, ","); t && nzr < 8; t = strtok(NULL, ",")) { char *q = strchr(t, '='); if (!q) continue; *q = 0;
                        snprintf(zr[nzr][0], 64, "%s", t); snprintf(zr[nzr][1], 64, "%s", q + 1); nzr++; } } }
            {   /* [nktown] Nuketown runs as Hardhat with the map zone swapped (lab_offline.c lab_nk_live, set by the start line) */
                extern volatile int lab_nk_live; static char nkz[] = "mp_mgl_nuketown";
                if (lab_nk_live && c->x[0] && !strcmp((const char *)HP(c->x[0]), "mp_mgl_hardhat")) {
                    hook_line("oldmap", "zone mp_mgl_hardhat loaded as mp_mgl_nuketown (Nuketown start)");
                    c->x[0] = (uint64_t)(uintptr_t)nkz; }
            }
            if (c->x[0]) for (int i = 0; i < nzr; i++) if (!strcmp((const char *)HP(c->x[0]), zr[i][0])) {
                snprintf(b, sizeof b, "zone %s loaded as %s (same content, that zone's streams)", zr[i][0], zr[i][1]); hook_line("oldmap", b);
                c->x[0] = (uint64_t)(uintptr_t)zr[i][1]; break; }
        }
#endif /* WZM_OLDMAPS */
        static int n = 0; int zlog = n < 400; if (zlog) n++;
#ifdef _WIN32
        { extern int rt_stream_trace; const char *zn = c->x[0] ? (const char *)HP(c->x[0]) : "";
          const char *want = getenv("WZM_STREAMTRACE");
          rt_stream_trace = (want && !strcmp(zn, want)) ? 1 : 0;
          if (rt_stream_trace) { fprintf(stderr, "[strace] tracing zone %s -> stream_trace.txt\n", zn); fflush(stderr); } }
        if (getenv("WZM_HWBP") && c->x[0] && !strcmp((const char *)HP(c->x[0]), "mp_frontend_mgl")) {
            uint64_t sr0 = ld64(rt_img_base + 0x56613a8); extern void rt_arm_hwbp(uint64_t); if (sr0 > 0x10000) rt_arm_hwbp(sr0 + 0x100); }
#endif
        uint64_t sr = ld64(rt_img_base + 0x56613a8), bump = 0, idx188 = 0;
        if (sr > 0x10000 && !IsBadReadPtr((void*)(uintptr_t)(sr+0x190), 8)) { bump = ld64(sr + 0x100); idx188 = (uint64_t)(int64_t)lds32(sr + 0x188); }
        snprintf(b, sizeof b, "load %s (flags %#llx) arena bump=%#llx idx188=%lld", c->x[0] ? (const char *)HP(c->x[0]) : "(null)",
                 (unsigned long long)(c->x[5] & 0xff), (unsigned long long)bump, (long long)idx188);
        if (zlog) hook_line("zone", b);
        /* zone-survive: wrap the mp_frontend_mgl load so an arena fault during it aborts just this background
         * zone (the Database thread) instead of crashing the process -- the already-loaded menu can then render. */
        { extern __thread void *rt_zone_jb[32]; extern __thread volatile int rt_zone_active;
          const char *zn = c->x[0] ? (const char *)HP(c->x[0]) : "";
          static int zs = -1; if (zs < 0) zs = getenv("WZM_ZONE_SURVIVE") ? 1 : 0;
          if (zs && !rt_zone_active && !strcmp(zn, "mp_frontend_mgl")) {
              /* Snapshot what an aborted load must not leave half-done: the guest register file (the longjmp only
               * restores host registers), the stream-allocator root (bump/category/scope depth), the image region
               * holding the scope-stack pointers and loader globals, and the 16 category nodes. Same set the
               * DRM-abort path restores. */
              enum { Z_SCOPE_OFF = 0xe053000, Z_SCOPE_LEN = 0xa000, Z_STAT_LEN = 0x400, Z_NODETAB = 0xbf3b1d8, Z_NODE_LEN = 0x6020 };
              static uint8_t z_scope[Z_SCOPE_LEN], z_stat[Z_STAT_LEN], z_nodetab[0x80], z_node[16][Z_NODE_LEN];
              static uint64_t z_node_va[16];
              Ctx z_saved = *c;
              memcpy(z_scope, HP(rt_img_base + Z_SCOPE_OFF), Z_SCOPE_LEN);
              uint64_t z_root = ld64(rt_img_base + 0x56613a8);
              if (z_root > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)z_root, Z_STAT_LEN)) memcpy(z_stat, HP(z_root), Z_STAT_LEN); else z_root = 0;
              memcpy(z_nodetab, HP(rt_img_base + Z_NODETAB), 0x80);
              for (int ni = 0; ni < 16; ni++) { uint64_t nd = ld64(rt_img_base + Z_NODETAB + ni * 8); z_node_va[ni] = 0;
                  if (nd > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)nd, Z_NODE_LEN)) { memcpy(z_node[ni], HP(nd), Z_NODE_LEN); z_node_va[ni] = nd; } }
              int jv = RT_SETJMP(rt_zone_jb);
              if (jv == 0) { rt_zone_active = 1; rt_call(c, rt_img_base + 0xfca1e0); rt_zone_active = 0; }
              else {
                  rt_zone_active = 0;
                  *c = z_saved;
                  memcpy(HP(rt_img_base + Z_SCOPE_OFF), z_scope, Z_SCOPE_LEN);
                  if (z_root && !IsBadWritePtr((void *)(uintptr_t)z_root, Z_STAT_LEN)) memcpy(HP(z_root), z_stat, Z_STAT_LEN);
                  memcpy(HP(rt_img_base + Z_NODETAB), z_nodetab, 0x80);
                  for (int ni = 0; ni < 16; ni++) if (z_node_va[ni] && !IsBadWritePtr((void *)(uintptr_t)z_node_va[ni], Z_NODE_LEN)) memcpy(HP(z_node_va[ni]), z_node[ni], Z_NODE_LEN);
                  c->x[0] = 3;   /* the loader's own "zone skipped" status (same as its early-out at 0xfca720) */
                  fprintf(stderr, "[zonesurvive] mp_frontend_mgl load aborted after fault -> guest state + allocator restored, reported as skipped (3)\n"); fflush(stderr);
              }
              return 1;
          }
        }
        break;
    }
    case 0x1083174: {   /* engine file table: size of file handle w0 (entries of 0x140 bytes at 0x5cc1d90, size at +0x130) */
        static int n = 0; if (n >= 600) break; n++;
        int idx = (int)c->x[0];
        uint64_t ent = rt_img_base + 0x5cc1d90 + (int64_t)idx * 0x140;
        int64_t sz = (int64_t)ld64(ent + 0x130);
        uint64_t h = ld64(ent + 0x108), be = ld64(ent + 0x110), vt = be ? ld64(be) : 0;
        uint64_t gs = vt ? ld64(vt + 0x20) : 0, rd = vt ? ld64(vt + 0x38) : 0;
        snprintf(b, sizeof b, "file handle %d size %lld (caller %#llx) handle %#llx backend vtable %#llx getsize %#llx read %#llx",
                 idx, (long long)sz, (unsigned long long)(c->x[30] - rt_img_base), (unsigned long long)h,
                 (unsigned long long)(vt ? vt - rt_img_base : 0), (unsigned long long)(gs ? gs - rt_img_base : 0), (unsigned long long)(rd ? rd - rt_img_base : 0));
        hook_line("ff", b); break;
    }
    case 0x48df7a4: {   /* curl_easy_setopt(CURL *, CURLoption, ...) */
        static int verbose = -1;
        if (verbose < 0) { const char *e = getenv("WZM_CURL_VERBOSE"); verbose = e && *e && strcmp(e, "0");   /* curl's own trace: WZM_CURL_VERBOSE=1 (off by default: ~70k lines per boot) */ }
        /* data->set.verbose lives in the bit field at +0xaae, bit 4 (see Curl_infof's own test) */
        if (verbose && c->x[0]) { uint8_t *f = (uint8_t *)HP(c->x[0] + 0xaae); *f |= 0x10; }
        unsigned opt = (unsigned)c->x[1]; uint64_t v = c->x[2];
        /* WZM_OFFLINE: the content-installer hosts (prod/dev.cdni.callofduty.com, cod-assets.cdn.callofduty.com) are
         * answered on loopback by the CDN cache + local responder, which speak plain HTTP: downgrade those URLs. */
        if (opt == 10002 && v) { extern int rt_net_is_offline(void);
            const char *u = (const char *)HP(v);
            if (rt_net_is_offline() && !strncmp(u, "https://", 8)) {
                const char *h = u + 8;
                if (!strncmp(h, "prod.cdni.callofduty.com", 24) || !strncmp(h, "dev.cdni.callofduty.com", 23) || !strncmp(h, "cod-assets.cdn.callofduty.com", 29)) {
                    size_t L = strlen(u); char *nu = malloc(L + 1);
                    if (nu) { memcpy(nu, "http://", 7); memcpy(nu + 7, h, L - 8 + 1); c->x[2] = v = (uint64_t)(uintptr_t)nu;
                        static int nr = 0; if (nr < 10) { nr++; fprintf(stderr, "[net] offline: %s -> plain http (local CDN)\n", nu); } }
                }
            }
        }
        /* [cdnagg] the content installer gives every package of ~140 MB 20 s in all (CURLOPT_TIMEOUT), tries four times and then
         * gives up for good ("Connecting to the update server" for ever). Less than ~60 Mbit/s was too slow. 20 is used by the
         * installer only; 30 minutes instead. A connection that stands still is closed by our responder (cdn_agg.h). */
        if (opt == 13 && v == 20) { extern int rt_net_is_offline(void); if (rt_net_is_offline()) c->x[2] = v = 1800; }
        const char *name = NULL;
        switch (opt) {
        case 10002: name = "URL"; break;               case 10065: name = "CAINFO"; break;
        case 10097: name = "CAPATH"; break;            case 40309: name = "CAINFO_BLOB"; break;
        case 20108: name = "SSL_CTX_FUNCTION"; break;  case 64: name = "SSL_VERIFYPEER"; break;
        case 81: name = "SSL_VERIFYHOST"; break;       case 216: name = "SSL_OPTIONS"; break;
        case 10004: name = "PROXY"; break;             case 10230: name = "PINNEDPUBLICKEY"; break;
        case 13: name = "TIMEOUT"; break;              case 155: name = "TIMEOUT_MS"; break;
        case 19: name = "LOW_SPEED_LIMIT"; break;      case 20: name = "LOW_SPEED_TIME"; break;
        case 32: name = "SSLVERSION"; break;           case 10083: name = "SSL_CIPHER_LIST"; break;
        default: break;
        }
        if (!name) break;
        if (opt >= 10000 && opt < 20000) snprintf(b, sizeof b, "setopt %s = %s", name, v ? (const char *)HP(v) : "(null)");
        else if (opt == 40309 && v) snprintf(b, sizeof b, "setopt %s = %llu bytes", name, (unsigned long long)ld64(v + 8));
        else snprintf(b, sizeof b, "setopt %s = 0x%llx", name, (unsigned long long)v);
        hook_line("curl", b); break;
    }
    case 0x15983fc: {   /* [mfrace] CDNi HttpDownloadManifest job (worker thread). State 6 posts this job and only then
                         * clears the result byte 0x6c161a8 and the 16 MB buffer at [0x6c16198] and bumps the counter
                         * 0x6c18dc8+0x79c. With the local CDN the job used to finish first: the result was wiped and
                         * FetchingManifest (state 7) waited for ever ("Data Version 0", fresh installs only). Wait for the
                         * counter to move (at most 3 s); WZM_MF_WAIT=0 = the old behaviour. */
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_MF_WAIT"); on = !(e && !strcmp(e, "0")); }
        if (!on || !__atomic_load_n(&mf_have6, __ATOMIC_ACQUIRE)) break;
        uint32_t want = __atomic_load_n(&mf_cnt6, __ATOMIC_ACQUIRE); volatile uint32_t *cnt = (volatile uint32_t *)HP(rt_img_base + 0x6c18dc8 + 0x79c);
        int ms = 0; for (; ms < 3000 && *cnt == want; ms++) Sleep(1);
        snprintf(b, sizeof b, "manifest download: waited %d ms for RequestManifest to finish%s", ms, ms >= 3000 ? " (timed out)" : "");
        hook_line("cdni", b); break;
    }
    default: {          /* generic trace: first 20 entries of each other hooked function */
        static struct { uint64_t off; int n; } seen[64]; static int nseen = 0; int k;
        for (k = 0; k < nseen && seen[k].off != off; k++) ;
        if (k == nseen) { if (nseen == 64) break; seen[nseen].off = off; seen[nseen].n = 0; nseen++; }
        if (seen[k].n++ >= 20) break;
        snprintf(b, sizeof b, "enter %#llx x0=%#llx x1=%#llx x2=%#llx x3=%#llx lr=%#llx", (unsigned long long)off,
                 (unsigned long long)c->x[0], (unsigned long long)c->x[1], (unsigned long long)c->x[2], (unsigned long long)c->x[3],
                 (unsigned long long)(c->x[30] >= rt_img_base ? c->x[30] - rt_img_base : c->x[30]));
        hook_line("trace", b); break;
    }
    }
    return 0;
}
/* [hookfast] (2026-12-12, review follow-up): every hooked game function enters here. The hooks below run thousands of
 * times a second (engine events, worker wake-ups, temp stack, arena, script-string pool) and are handled in this small
 * function; all others go to rt_fn_hook_slow, whose 5 KB stack frame (diagnostic buffers) made every hook call pay a
 * stack probe and a full register save. The case bodies are unchanged, only moved. */
__attribute__((weak)) int rt_mod_fn_hook(Ctx *c, int mod, uint64_t off) { (void)c; (void)mod; (void)off; return 0; }
__attribute__((weak)) int rt_insn_hook(Ctx *c, int mod, uint64_t off) { (void)c; (void)mod; (void)off; return 0; }
__attribute__((weak)) int rt_target_hotkey(int vk) { (void)vk; return 0; }
__attribute__((weak)) void rt_target_boot_status(void) {}
__attribute__((weak)) void rt_target_request_resize(void) {
#ifndef WZM_TARGET_452
    extern int rt_gfx_render_scale(void);
    uint64_t p = ld64(IMG(0x5657488));
    if (!p) return;
    __atomic_fetch_or((uint32_t *)HP(p + 0xe550), 0x40u, __ATOMIC_SEQ_CST);
    fprintf(stderr, "[gfx] render resolution change requested (%d%%)\n", rt_gfx_render_scale());
#endif
}
__attribute__((weak)) int rt_target_fps_apply(Ctx *c, int fps_limit) {
#ifndef WZM_TARGET_452
    if (c->x[30] != IMG(0x1449cec)) return 0;
    static int last_game = -1, last_set = -1;
    int game = (int)(int32_t)ld32(IMG(0x567e3e4));
    if (game != last_game || fps_limit != last_set) {
        fprintf(stderr, "[gfx] frame-rate target: game %d -> %s%d\n", game, fps_limit ? "" : "unchanged ", fps_limit ? fps_limit : game);
        fflush(stderr);
        last_game = game; last_set = fps_limit;
    }
    if (fps_limit) { st32(IMG(0x567e3e4), (uint32_t)fps_limit); c->x[19] = (uint32_t)fps_limit; }
#else
    (void)c; (void)fps_limit;
#endif
    return 0;
}
__attribute__((weak)) const char *rt_target_texture_quality_path(void) {
#ifndef WZM_TARGET_452
    return "/storage/emulated/0/Android/data/com.activision.callofduty.wzm310x/files/local-texture-quality.txt";
#else
    return NULL;
#endif
}
__attribute__((weak)) void rt_target_on_gfx_setting_changed(const char *key, const char *val) { (void)key; (void)val; }
__attribute__((weak)) int rt_target_overlay_action(const char *cmd) { (void)cmd; return 0; }
__attribute__((weak)) int rt_target_map_missing(const char *map) { (void)map; return 0; }
__attribute__((weak)) void rt_target_overlay_status(char *buf, size_t cap) { if (buf && cap) buf[0] = 0; }
int rt_fn_hook(Ctx *c, uint64_t off) {
#ifdef WZM_TARGET_452
    extern int rt_fn_hook_452(Ctx *c, uint64_t off);
    return rt_fn_hook_452(c, off);
#else
    switch (off) {
    case 0x1f6e05c: {   /* key -> prompt text(controller, keynum) (WZM 3.10): while keyboard + mouse are in use, a controller button
                         * becomes the key bound to it as plain text, "[Q]" (shims_window.c rt_kbm_prompt_text) */
        extern const char *rt_kbm_prompt_text(int keynum);
        const char *t = rt_kbm_prompt_text((int)(c->x[1] & 0xff));
        if (!t) return 0;
        c->x[0] = (uint64_t)(uintptr_t)t; return 1;   /* plain text: the prompt formatter copies non-glyph text as it is */
    }
    case 0x1666d40:   /* engine worker function (argument = thread context): extra workers get index 2 / 3 */
        for (int i = 0; i < WX_MAX; i++) if ((uint32_t)c->x[0] == (uint32_t)wx_ctx[i]) { c->x[0] = 4 + i; wx_extra_thread = 1; break; }
        return 0;
    case 0x134a868: case 0x134a8c0: case 0x134a8d8: {   /* worker wake event: wait / set / reset (w0 = worker index) */
        int idx = (int32_t)c->x[0];
        if (idx < 2) return 0;
        if (idx >= 2 + WX_MAX || !wx_spawned) return 1;
        if (off == 0x134a868) {
            __atomic_add_fetch((volatile uint32_t *)HP(IMG(0x618f068)), 1, __ATOMIC_SEQ_CST);
            wx_event(c, idx, 0x1709fa0);
            __atomic_sub_fetch((volatile uint32_t *)HP(IMG(0x618f068)), 1, __ATOMIC_SEQ_CST);
        } else wx_event(c, idx, off == 0x134a8c0 ? 0x1709d34 : 0x1709d88);
        return 1;
    }
    case 0x1709d34: {   /* engine event set: one wake-up for auto-reset events (shims_pthread.c rt_guest_event_set) */
        extern void rt_guest_event_set(uint64_t ev);
        static int on = -1; if (on < 0) { const char *e = getenv("WZM_EVENT_SIGNAL"); on = !(e && !strcmp(e, "0")); }
        if (!on) return 0;
        rt_guest_event_set(c->x[0]);
        return 1;
    }
    case 0x1709fa0: {   /* engine event wait: poll briefly, then block (shims_pthread.c rt_guest_event_wait) */
        extern void rt_guest_event_wait(Ctx *c, uint64_t ev); extern int rt_event_spin;
        static int on = -1; static uint64_t next_cfg = 0; uint64_t now = rt_now_us();
        if (on < 0 || now >= next_cfg) { const char *e = getenv("WZM_EVENT_SIGNAL"); on = !(e && !strcmp(e, "0"));
            extern int rt_setting_int(const char *, const char *, int); rt_event_spin = rt_setting_int("perf", "event_spin", 1000);
            { extern int rt_event_signal_one; rt_event_signal_one = rt_setting_int("perf", "event_signal_one", 0); } next_cfg = now + 1000000; }
        if (!on) return 0;
        rt_guest_event_wait(c, c->x[0]);
        return 1;
    }
    case 0x1716728: {   /* engine memory arena alloc(arena, size, align): note the arena that runs full before the error */
        uint64_t a = c->x[0]; if (!a) return 0;
        uint64_t end = *(uint64_t *)(uintptr_t)a, pos = *(uint64_t *)(uintptr_t)(a + 0x10), al = c->x[2] ? c->x[2] : 1;
        uint64_t need = ((pos + al - 1) & ~(al - 1)) + c->x[1];
        if (need > end) {
            uint64_t base = a; const char *nm = *(const char **)(uintptr_t)(a + 0x18);
            char b[240]; snprintf(b, sizeof b, "arena \"%s\" FULL: %llu KB in use, %llu KB reserved, wants %llu KB more (caller %#llx)",
                                  nm ? nm : "?", (unsigned long long)((pos - base) >> 10), (unsigned long long)((end - base) >> 10),
                                  (unsigned long long)(c->x[1] >> 10), (unsigned long long)(c->x[30] - rt_img_base));
            hook_line("pmem", b);
        }
        return 0;
    }
    case 0x17159e0: {   /* engine temp stack alloc (out {ptr,size}, size): the async LUI job gets its own stack */
        if (!lui_stack_on()) return 0;
        if (!(lui_job_thread || wx_extra_thread)) {
            /* [debug] pmem_all = 1 (dev): every thread but the main thread uses a private stack (tests this path) */
            static int all = -1; static uint64_t nca = 0; uint64_t nw = rt_now_us();
            if (nw >= nca) { extern int rt_setting_int(const char *, const char *, int); all = WZM_DEV ? rt_setting_int("debug", "pmem_all", 0) : 0; nca = nw + 1000000; }
            if (!all) return 0;
            static __thread int is_main = -1;
            if (is_main < 0) { uint64_t sv[31]; memcpy(sv, c->x, sizeof sv); c->x[30] = 0; rt_call(c, IMG(0x1334278)); is_main = (int)(c->x[0] & 1); memcpy(c->x, sv, sizeof sv); }
            if (is_main) return 0;
        }
        { static uint64_t nc = 0; static int on = 1, dus = 0; uint64_t now = rt_now_us();   /* [debug] lui_stack = 0: engine stack (A/B) */
          if (now >= nc) { extern int rt_setting_int(const char *, const char *, int); on = rt_setting_int("debug", "lui_stack", 1);
                           dus = WZM_DEV ? rt_setting_int("debug", "lui_alloc_delay_us", 0) : 0; nc = now + 1000000; }
          if (dus > 0) { uint64_t t = rt_now_us(); while (rt_now_us() - t < (uint64_t)dus) { } }   /* dev: stretch the job's allocations */
          static volatile long nalloc; if (__atomic_add_fetch(&nalloc, 1, __ATOMIC_RELAXED) % 100000 == 1)
              fprintf(stderr, "[pmem] private temp-stack allocations: %ld (%s; %s thread)\n", nalloc, on ? "on" : "off", lui_job_thread ? "LUI job" : "extra worker");
          if (!on) return 0; }
        uint64_t out = c->x[0], size = (c->x[1] + 0x7f) & ~0x7full, p = lui_stack_alloc(size);
        if (!p) return 0;                                 /* full: the engine's own stack, as before */
        st64(out, p); st64(out + 8, size); c->x[0] = p;
        return 1;
    }
    case 0x1715a2c: {   /* engine temp stack free ({ptr,size}) */
        uint64_t in = c->x[0], p = ld64(in);
        if (!lui_stack_owns(p)) return 0;
        if (ld64(in + 8)) lui_stack_free(p);
        st64(in + 8, 0);
        return 1;
    }
    case 0x259afc4:     /* script-string pool alloc / free / resize: replaced by the Lab mod's compact allocator */
    case 0x259b634:     /* (runtime/sl_pool.c; WZM_SL_POOL=0 keeps the engine's buddy allocator) */
    case 0x259ba18:
        if (rt_sl_pool_hook(c, off)) return 1;
        break;
    default:
        return rt_fn_hook_slow(c, off);
    }
    return 0;
#endif
}

/* ---------------- profile-guided build (build.py --pgo gen, pgo.txt) ----------------
 * An instrumented build counts how often each piece of game code runs. The counts are written to
 * wzm-pgo-<pid>.profraw next to wzm.exe: every minute and when the game ends (it ends with ExitProcess /
 * TerminateProcess, which skip the compiler runtime's own exit handler). The next normal build merges them. */
#ifdef WZM_PGO_GEN
int __llvm_profile_write_file(void);
void __llvm_profile_set_filename(const char *);
#endif
void rt_pgo_start(void) {
#ifdef WZM_PGO_GEN
    const char *env_file = getenv("LLVM_PROFILE_FILE");
    if (!env_file || !*env_file) __llvm_profile_set_filename("wzm-pgo-%p.profraw");
    fprintf(stderr, "[pgo] instrumented build: counts go to %s\n", (env_file && *env_file) ? env_file : "wzm-pgo-<pid>.profraw");
#endif
}
void rt_pgo_flush(const char *why) {
#ifdef WZM_PGO_GEN
    static volatile int lk; while (__atomic_exchange_n(&lk, 1, __ATOMIC_ACQUIRE)) { }
    int r = __llvm_profile_write_file();
    fprintf(stderr, "[pgo] profile written (%s): %s\n", why, r == 0 ? "ok" : "FAILED"); fflush(stderr);
    __atomic_store_n(&lk, 0, __ATOMIC_RELEASE);
#else
    (void)why;
#endif
}
