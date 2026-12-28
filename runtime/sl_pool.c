/* Script-string pool replacement -- a port of the Lab mod's "compact pool" (lab_script.js, labInstallCompactPool).
 *
 * The engine keeps script strings (SL) in a fixed 13 MB pool at img+0xc6ffd60: 524288 blocks of 26 bytes, handed out
 * by a buddy allocator (alloc 0x259afc4, free 0x259b634, resize 0x259ba18) that rounds every request up to a power of
 * two blocks. Warzone Mobile's global zones fill ~87 % of it before a match, and a match's server scripts then run it
 * out ("DEV ERROR 7216", followed by a recursive error and a stack overflow). The Lab mod replaces the three
 * functions on the phone; this is the same allocator in C:
 *  - per-block length table instead of the buddy free lists; string allocations from SL_GetString (return address
 *    0x2595250) are packed to the exact block count ("compact"), everything else keeps power-of-two size and alignment;
 *  - "external text": once 300000 blocks are in use, a string longer than 24 bytes keeps only its 20-byte header and
 *    4 bytes in the pool and its text in a heap buffer. The 47 places in the SL code that form "node + 0x14" (the text
 *    address) are translated with rt_sl_translate() (tools/sl_access_sites.txt -> arm64rec.py), so they read and write
 *    the heap copy;
 *  - the per-block meta bytes at img+0xc67fd58 and the use counter at img+0xc67fcb4 are kept as the engine expects;
 *    the engine's pool initialisers write 0x4d into meta[0] just before reserving ID zero, which resets this
 *    allocator (also after a mode change).
 * WZM_SL_POOL=0 restores the original allocator; WZM_SL_EXTERNAL=0 keeps all text in the pool. */
#include "rt.h"
#ifndef _WIN32
#include "linux_compat.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
static SRWLOCK sl_lock = SRWLOCK_INIT;
#define LOCK() AcquireSRWLockExclusive(&sl_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&sl_lock)
#else
#include <pthread.h>
static pthread_mutex_t sl_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK() pthread_mutex_lock(&sl_lock)
#define UNLOCK() pthread_mutex_unlock(&sl_lock)
#endif

typedef unsigned int U;
typedef uint64_t UP;
typedef unsigned char B;

#define N 524288U
#define INTERIOR 0xffffffffU
#define POOL_BYTES 0xd00000UL
#define EXTERNAL_THRESHOLD 300000U

static B *base, *meta; static U *counter_p;          /* engine memory: pool, meta bytes, use counter */
static UP string_caller;                                 /* return address inside SL_GetString */
static U lengths[N];                                     /* block count at an allocation's first block, INTERIOR inside */
static UP origins[N];                                    /* caller of each allocation (failure report) */
static B *texts[N];                                      /* external text of a string node, or 0 */
static uint64_t freebits[N / 64];                        /* 1 = block free (mirrors lengths[] == 0): word-wise skipping in allocate */
static void bits_used(U i, U n) { for (U j = i; j < i + n; j++) freebits[j >> 6] &= ~(1ull << (j & 63)); }
static void bits_free(U i, U n) { for (U j = i; j < i + n; j++) freebits[j >> 6] |= 1ull << (j & 63); }
static int is_free(U j) { return (freebits[j >> 6] >> (j & 63)) & 1; }
static U next_, used, allocations, failures, bad_frees, compact_allocations;
static U external_bytes, external_count, external_enable = 1;

static U units(U bytes) { if (bytes < 16) bytes = 16; return (bytes + 25) / 26; }
static U rounded(U n) { U v = 1; while (v < n && v < N) v <<= 1; return v; }
static B flag(U n) { U c = 0, v = 1; while (v < n) { v <<= 1; c++; } return (B)((c << 2) | 3); }
static void counter(void) { *counter_p = used > 0 ? used - 1 : 0; }
static void free_text(U i) {
    if (texts[i]) { UP *h = (UP *)texts[i] - 1; external_bytes -= (U)*h; external_count--; free(h); texts[i] = 0; }
}
static int make_text(U i, U bytes) {
    UP n = (UP)bytes - 20 + 40; UP *h = malloc(n); if (!h) return 0;
    *h = n; texts[i] = (B *)(h + 1); memset(h + 1, 0, n - 8); external_bytes += (U)n; external_count++; return 1;
}
static void reset(void) {
    for (U i = 0; i < N; i++) free_text(i);
    memset(lengths, 0, sizeof lengths); memset(origins, 0, sizeof origins); memset(meta, 0, N);
    memset(freebits, 0xff, sizeof freebits);
    next_ = 0; used = 0; allocations = 0; failures = 0; bad_frees = 0; compact_allocations = 0; counter();
}
static void mark(U i, U n) {
    lengths[i] = n; meta[i] = (B)((meta[i] & 128) | flag(n));
    for (U j = 1; j < n; j++) { lengths[i + j] = INTERIOR; meta[i + j] &= 128; }
    bits_used(i, n);
    memset(base + (UP)i * 26, 0, (UP)n * 26); used += n; next_ = i + n; allocations++; counter();
}
static void *allocate(U bytes, U compact) {
    U n = units(bytes), start, pass, i, j, end;
    if (n > N || bytes > POOL_BYTES) return 0;
    if (!compact) n = rounded(n);
    start = next_ < N ? next_ : 0;
    for (pass = 0; pass < 2; pass++) {
        i = pass ? 0 : start; end = pass ? start : N;
        while (i + n <= end) {
            if (!compact) { i = (i + n - 1) & ~(n - 1); if (i + n > end) break; }
            if (!is_free(i)) {
                /* next free block: skip whole words of used blocks */
                uint64_t w = freebits[i >> 6] & (~0ull << (i & 63));
                while (!w) { i = (i | 63) + 1; if (i >= end) break; w = freebits[i >> 6]; }
                if (i >= end) break;
                i = (i & ~63u) | (U)__builtin_ctzll(w);
                continue;
            }
            for (j = 1; j < n && is_free(i + j); j++);
            if (j == n) { mark(i, n); if (compact) compact_allocations++; return base + (UP)i * 26; }
            i += j + 1;
        }
    }
    return 0;
}
static U index_of(UP p) { UP delta = p - (UP)base; if (p < (UP)base || delta >= POOL_BYTES || delta % 26) return N; return (U)(delta / 26); }
static void release(U i) {
    U n = lengths[i]; free_text(i);
    for (U j = 0; j < n; j++) { lengths[i + j] = 0; if (j) origins[i + j] = 0; meta[i + j] &= 128; }   /* [dobjcount] the head keeps its last owner for a bad free's report */
    bits_free(i, n);
    used -= n; if (i < next_) next_ = i; counter();
}

static void failure(U size, U used_now, U kind) {
    static int said = 0; if (said >= 20) return; said++;
    /* largest callers by blocks held, like the Lab's failure report */
    UP who[8] = {0}; U held[8] = {0};
    for (U i = 0; i < N; i++) {
        U n = lengths[i]; if (!n || n == INTERIOR) continue;
        UP o = origins[i]; int k;
        for (k = 0; k < 8 && who[k] && who[k] != o; k++);
        if (k < 8) { who[k] = o; held[k] += n; }
    }
    fprintf(stderr, "[slpool] %s failed: %u (blocks in use %u of %u, external text %u strings / %u bytes); held by:",
            kind == 1 ? "allocation" : kind == 2 ? "free/resize of a non-allocation" : "operation", size, used_now, N,
            external_count, external_bytes);
    for (int k = 0; k < 8 && who[k]; k++) fprintf(stderr, " 0x%llx:%u", (unsigned long long)(who[k] - rt_img_base), held[k]);
    fprintf(stderr, "\n"); fflush(stderr);
}

/* [dobjcount] a bad free or resize says which it was, who asked (guest return address), on which thread, and what the block
 * is now: free (with the caller of its last allocation), inside another allocation (its head and owner), or not in the pool at all.
 * Before, one number for both ("free/resize of a non-allocation failed: 84728") and no caller. Called under the lock. */
static char bad_text[240];
static void bad_line(const char *t) {   /* the first 20, then the 32nd, 64th, ...: a run of bad frees must not fill the log */
    static volatile int n; int k = __atomic_add_fetch(&n, 1, __ATOMIC_RELAXED);
    if (k <= 20 || !(k & (k - 1))) { fprintf(stderr, "[slpool] bad %s\n", t); fflush(stderr); }
}
static void bad_op_text(int resize, UP p, U bytes, UP caller) {
    extern const char *rt_cur_thread_name(void);
    U i = index_of(p); size_t o;
    if (resize) o = (size_t)snprintf(bad_text, sizeof bad_text, "resize to %u bytes of block %u", bytes, i);
    else o = (size_t)snprintf(bad_text, sizeof bad_text, "free of block %u", i);
    o += (size_t)snprintf(bad_text + o, sizeof bad_text - o, " from 0x%llx, thread %s: ", (unsigned long long)(caller - rt_img_base), rt_cur_thread_name());
    if (o >= sizeof bad_text) return;
    if (i == N) snprintf(bad_text + o, sizeof bad_text - o, "not in the pool (0x%llx)", (unsigned long long)p);
    else if (!lengths[i]) snprintf(bad_text + o, sizeof bad_text - o, "already free, last allocated from 0x%llx", origins[i] ? (unsigned long long)(origins[i] - rt_img_base) : 0ull);
    else { U h = i; while (h && lengths[h] == INTERIOR) h--;
        snprintf(bad_text + o, sizeof bad_text - o, "inside the allocation at block %u (%u blocks, from 0x%llx)", h, lengths[h] == INTERIOR ? 0u : lengths[h],
                 origins[h] ? (unsigned long long)(origins[h] - rt_img_base) : 0ull); }
}

static int sl_enabled(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("WZM_SL_POOL"); int v = !(e && !strcmp(e, "0"));
        const char *x = getenv("WZM_SL_EXTERNAL"); external_enable = !(x && !strcmp(x, "0"));
        base = (B *)HP(IMG(0xc6ffd60)); meta = (B *)HP(IMG(0xc67fd58)); counter_p = (U *)HP(IMG(0xc67fcb4));
        string_caller = IMG(0x2595250);
        memset(freebits, 0xff, sizeof freebits);
        fprintf(stderr, "[slpool] script-string pool: %s (compact strings, external text %s from %u blocks)\n",
                v ? "Lab compact allocator" : "original buddy allocator", external_enable ? "on" : "off", EXTERNAL_THRESHOLD);
        on = v;
    }
    return on;
}

/* ---------------- Generic FixedHeap-backed compact SL pool (registered by targets via rt_sl_heap_register) ---------------- */
#define FH_INTERIOR 0xffffu
#define FH_EXT_MAGIC 0x534c455854343532ull

typedef struct {
    uint64_t magic;
    uint32_t unit;
    uint32_t bytes;
} FhExtHdr;

typedef struct {
    uint32_t unit;   /* 0 = empty, 0xffffffff = tombstone */
    B       *ptr;
} FhExtEnt;

static RtSlHeapConfig fh_cfg;
static volatile int fh_registered;
static int fh_on = -1;
static int fh_ext_on = 1;
static B *fh_buf;               /* FixedHeap::GetBase() (original buf pointer) */
static B *fh_hdr;               /* aligned FixedHeap header at *(pool_obj) */
static U  fh_buf_bytes;         /* total pool size in bytes */
static U  fh_unit_bytes;        /* 8 bytes */
static U  fh_text_off;          /* 0x14 */
static U  fh_first_unit;        /* first allocatable unit (> hdr + hdr_reserve) */
static U  fh_total_units;       /* total allocatable units */
static U  fh_ext_thresh;        /* external spillover threshold (75% of pool units) */
static uint16_t *fh_len;        /* length in units at block start, FH_INTERIOR inside */
static uint64_t *fh_freebits;   /* 1 = unit free */
static U  fh_next, fh_used, fh_allocs, fh_fails, fh_bad_frees;
static volatile U fh_ext_count;
static U  fh_ext_bytes;
static FhExtEnt *fh_ext_tab;
static U  fh_ext_cap;           /* power of two */

void rt_sl_heap_register(const RtSlHeapConfig *cfg) {
    if (!cfg || !cfg->pool_obj || !cfg->alloc_fn || !cfg->free_fn) return;
    fh_cfg = *cfg;
    __atomic_store_n(&fh_registered, 1, __ATOMIC_RELEASE);
}

static int fh_enabled(void) {
    if (fh_on < 0) {
        const char *e = getenv("WZM_SL_POOL");
        const char *x = getenv("WZM_SL_EXTERNAL");
        fh_ext_on = !(x && !strcmp(x, "0"));
        fh_on = !(e && !strcmp(e, "0"));
    }
    return fh_on;
}

static void fh_bits_used(U i, U n) { for (U j = i; j < i + n; j++) fh_freebits[j >> 6] &= ~(1ull << (j & 63)); }
static void fh_bits_free(U i, U n) { for (U j = i; j < i + n; j++) fh_freebits[j >> 6] |= (1ull << (j & 63)); }
static int  fh_is_free(U j) { return (int)((fh_freebits[j >> 6] >> (j & 63)) & 1ull); }

static void fh_ext_grow(void) {
    U ncap = fh_ext_cap ? fh_ext_cap * 2u : 4096u;
    FhExtEnt *nt = (FhExtEnt *)calloc(ncap, sizeof *nt);
    if (!nt) return;
    U mask = ncap - 1u;
    for (U i = 0; i < fh_ext_cap; i++) {
        U u = fh_ext_tab[i].unit;
        if (u && u != 0xffffffffu && fh_ext_tab[i].ptr) {
            U s = (u * 2654435761u) & mask;
            while (nt[s].unit) s = (s + 1u) & mask;
            nt[s] = fh_ext_tab[i];
        }
    }
    free(fh_ext_tab);
    fh_ext_tab = nt;
    fh_ext_cap = ncap;
}

static B *fh_ext_find(U unit) {
    if (!fh_ext_cap || !fh_ext_tab) return NULL;
    U mask = fh_ext_cap - 1u;
    U s = (unit * 2654435761u) & mask;
    for (U step = 0; step < fh_ext_cap; step++) {
        U u = fh_ext_tab[s].unit;
        if (!u) return NULL;
        if (u == unit) return fh_ext_tab[s].ptr;
        s = (s + 1u) & mask;
    }
    return NULL;
}

static int fh_ext_make(U unit, U bytes) {
    if (!fh_ext_cap || (fh_ext_count + 1u) * 2u >= fh_ext_cap) fh_ext_grow();
    if (!fh_ext_cap) return 0;
    size_t pay = (size_t)(bytes > fh_text_off ? bytes - fh_text_off : 16) + 64;
    FhExtHdr *h = (FhExtHdr *)calloc(1, sizeof(FhExtHdr) + pay);
    if (!h) return 0;
    h->magic = FH_EXT_MAGIC;
    h->unit = unit;
    h->bytes = (U)pay;
    B *p = (B *)(h + 1);
    U mask = fh_ext_cap - 1u;
    U s = (unit * 2654435761u) & mask;
    while (fh_ext_tab[s].unit && fh_ext_tab[s].unit != 0xffffffffu && fh_ext_tab[s].unit != unit)
        s = (s + 1u) & mask;
    fh_ext_tab[s].unit = unit;
    fh_ext_tab[s].ptr = p;
    fh_ext_bytes += (U)pay;
    __atomic_add_fetch(&fh_ext_count, 1u, __ATOMIC_RELEASE);
    return 1;
}

static void fh_ext_free(U unit) {
    if (!fh_ext_cap || !fh_ext_tab || !fh_ext_count) return;
    U mask = fh_ext_cap - 1u;
    U s = (unit * 2654435761u) & mask;
    for (U step = 0; step < fh_ext_cap; step++) {
        U u = fh_ext_tab[s].unit;
        if (!u) return;
        if (u == unit) {
            B *p = fh_ext_tab[s].ptr;
            if (p) {
                FhExtHdr *h = (FhExtHdr *)p - 1;
                fh_ext_bytes -= h->bytes;
                h->magic = 0;
                free(h);
            }
            fh_ext_tab[s].unit = 0xffffffffu;
            fh_ext_tab[s].ptr = NULL;
            __atomic_sub_fetch(&fh_ext_count, 1u, __ATOMIC_RELEASE);
            return;
        }
        s = (s + 1u) & mask;
    }
}

static void fh_ext_clear_all(void) {
    if (fh_ext_tab) {
        for (U i = 0; i < fh_ext_cap; i++) {
            U u = fh_ext_tab[i].unit;
            if (u && u != 0xffffffffu && fh_ext_tab[i].ptr) {
                FhExtHdr *h = (FhExtHdr *)fh_ext_tab[i].ptr - 1;
                h->magic = 0;
                free(h);
            }
        }
        memset(fh_ext_tab, 0, fh_ext_cap * sizeof *fh_ext_tab);
    }
    fh_ext_bytes = 0;
    __atomic_store_n(&fh_ext_count, 0u, __ATOMIC_RELEASE);
}

static int fh_ensure_init(uint64_t pool_ptr) {
    uint64_t hdr_addr = ld64(pool_ptr);
    if (!hdr_addr || IsBadReadPtr((void *)(uintptr_t)hdr_addr, 0x30)) return 0;
    uint64_t buf_addr = ld64(hdr_addr + 0x18);
    U bsz = ld32(hdr_addr + 0x24);
    if (!buf_addr || bsz < 0x1000) return 0;
    if (fh_buf == (B *)(uintptr_t)buf_addr && fh_hdr == (B *)(uintptr_t)hdr_addr && fh_buf_bytes == bsz && fh_len)
        return 1;

    fh_ext_clear_all();
    free(fh_len); fh_len = NULL;
    free(fh_freebits); fh_freebits = NULL;

    fh_buf = (B *)(uintptr_t)buf_addr;
    fh_hdr = (B *)(uintptr_t)hdr_addr;
    fh_buf_bytes = bsz;
    fh_unit_bytes = fh_cfg.unit_bytes ? fh_cfg.unit_bytes : 8u;
    fh_text_off = fh_cfg.text_offset ? fh_cfg.text_offset : 0x14u;
    U reserve = fh_cfg.hdr_reserve ? fh_cfg.hdr_reserve : 0x40u;
    UP min_ptr = hdr_addr + reserve;
    UP end_ptr = hdr_addr + bsz;
    U first_u = (U)(((min_ptr - buf_addr) + fh_unit_bytes - 1u) / fh_unit_bytes);
    if (first_u < 1u) first_u = 1u;
    U total_u = (U)((end_ptr - buf_addr) / fh_unit_bytes);
    fh_first_unit = first_u;
    fh_total_units = total_u;
    fh_ext_thresh = (U)(((uint64_t)(total_u - first_u) * 3ull) / 4ull);

    fh_len = (uint16_t *)calloc(total_u, sizeof *fh_len);
    fh_freebits = (uint64_t *)malloc(((total_u + 63u) / 64u) * sizeof *fh_freebits);
    if (!fh_len || !fh_freebits) {
        free(fh_len); fh_len = NULL;
        free(fh_freebits); fh_freebits = NULL;
        return 0;
    }
    memset(fh_freebits, 0xff, ((total_u + 63u) / 64u) * sizeof *fh_freebits);
    fh_bits_used(0, first_u);
    /* mark tail bits past total_u as used so word-wise scan never walks off end */
    U rem = total_u & 63u;
    if (rem) fh_freebits[total_u >> 6] &= (1ull << rem) - 1ull;
    fh_next = first_u;
    fh_used = 0;
    fh_allocs = 0;
    fh_fails = 0;
    fh_bad_frees = 0;

    static int logged = 0;
    if (!logged++) {
        fprintf(stderr, "[slpool] FixedHeap compact allocator active: %u KB (%u x %u-byte units, ext spillover %s at 75%%)\n",
                bsz >> 10, total_u - first_u, fh_unit_bytes, fh_ext_on ? "on" : "off");
        fflush(stderr);
    }
    return 1;
}

static void fh_reset(uint64_t pool_ptr) {
    LOCK();
    if (fh_ensure_init(pool_ptr)) {
        fh_ext_clear_all();
        memset(fh_len, 0, fh_total_units * sizeof *fh_len);
        memset(fh_freebits, 0xff, ((fh_total_units + 63u) / 64u) * sizeof *fh_freebits);
        fh_bits_used(0, fh_first_unit);
        U rem = fh_total_units & 63u;
        if (rem) fh_freebits[fh_total_units >> 6] &= (1ull << rem) - 1ull;
        fh_next = fh_first_unit;
        fh_used = 0;
    }
    UNLOCK();
}

static UP fh_alloc(uint64_t pool_ptr, U bytes) {
    LOCK();
    if (!fh_ensure_init(pool_ptr)) { UNLOCK(); return 0; }
    if (bytes < 24u) bytes = 24u;
    int ext = fh_ext_on && fh_used >= fh_ext_thresh && bytes > 24u;
    U eff_bytes = ext ? 24u : bytes;
    U n = (eff_bytes + fh_unit_bytes - 1u) / fh_unit_bytes;
    if (n == 0 || n >= FH_INTERIOR || n > fh_total_units - fh_first_unit) {
        fh_fails++;
        UNLOCK();
        return 0;
    }
    U start = (fh_next >= fh_first_unit && fh_next < fh_total_units) ? fh_next : fh_first_unit;
    U found = 0;
    for (U pass = 0; pass < 2 && !found; pass++) {
        U i = pass ? fh_first_unit : start;
        U end = pass ? start : fh_total_units;
        while (i + n <= end) {
            if (!fh_is_free(i)) {
                uint64_t w = fh_freebits[i >> 6] & (~0ull << (i & 63));
                while (!w) {
                    i = (i | 63u) + 1u;
                    if (i >= end) break;
                    w = fh_freebits[i >> 6];
                }
                if (i >= end) break;
                i = (i & ~63u) | (U)__builtin_ctzll(w);
                continue;
            }
            U j = 1;
            for (; j < n && fh_is_free(i + j); j++) {}
            if (j == n) { found = i; break; }
            i += j + 1u;
        }
    }
    if (!found) {
        fh_fails++;
        UNLOCK();
        static int said = 0;
        if (said++ < 10) fprintf(stderr, "[slpool] FixedHeap compact alloc failed: %u bytes (used %u/%u)\n", bytes, fh_used, fh_total_units);
        return 0;
    }
    fh_len[found] = (uint16_t)n;
    for (U j = 1; j < n; j++) fh_len[found + j] = FH_INTERIOR;
    fh_bits_used(found, n);
    B *p = fh_buf + (UP)found * fh_unit_bytes;
    memset(p, 0, (size_t)n * fh_unit_bytes);
    if (ext && !fh_ext_make(found, bytes)) {
        for (U j = 0; j < n; j++) fh_len[found + j] = 0;
        fh_bits_free(found, n);
        fh_fails++;
        UNLOCK();
        return 0;
    }
    fh_used += n;
    fh_next = found + n;
    fh_allocs++;
    UNLOCK();
    return (UP)p;
}

static void fh_free(uint64_t pool_ptr, UP p) {
    if (!p) return;
    LOCK();
    if (!fh_len || !fh_buf) { (void)pool_ptr; UNLOCK(); return; }
    UP delta = p - (UP)fh_buf;
    if (p < (UP)fh_buf || (delta % fh_unit_bytes) != 0) { fh_bad_frees++; UNLOCK(); return; }
    U u = (U)(delta / fh_unit_bytes);
    if (u < fh_first_unit || u >= fh_total_units || !fh_len[u] || fh_len[u] == FH_INTERIOR) {
        fh_bad_frees++;
        UNLOCK();
        return;
    }
    U n = fh_len[u];
    if (fh_ext_count) fh_ext_free(u);
    for (U j = 0; j < n; j++) fh_len[u + j] = 0;
    fh_bits_free(u, n);
    fh_used -= n;
    if (u < fh_next) fh_next = u;
    UNLOCK();
}

static int fh_convert_from_string(UP text_ptr, uint32_t *out_id) {
    if (!fh_buf || !fh_hdr) return 0;
    if (text_ptr > (UP)fh_hdr && text_ptr < (UP)fh_hdr + fh_buf_bytes) {
        *out_id = (uint32_t)((text_ptr - (UP)fh_buf - fh_text_off) & ~((UP)fh_unit_bytes - 1u));
        return 1;
    }
    if (fh_ext_count && text_ptr > sizeof(FhExtHdr) && !IsBadReadPtr((void *)(uintptr_t)(text_ptr - sizeof(FhExtHdr)), sizeof(FhExtHdr))) {
        const FhExtHdr *h = (const FhExtHdr *)(uintptr_t)(text_ptr - sizeof(FhExtHdr));
        if (h->magic == FH_EXT_MAGIC && h->unit >= fh_first_unit && h->unit < fh_total_units) {
            *out_id = h->unit * fh_unit_bytes;
            return 1;
        }
    }
    return 0;
}

/* text address of a string node: node + 0x14, or its external copy */
uint64_t rt_sl_translate(uint64_t p) {
    if (__atomic_load_n(&fh_registered, __ATOMIC_ACQUIRE)) {
        if (__builtin_expect(!__atomic_load_n(&fh_ext_count, __ATOMIC_ACQUIRE), 1)) return p;
        if (!fh_buf || p < (UP)fh_buf + fh_text_off || p >= (UP)fh_hdr + fh_buf_bytes) return p;
        UP off = p - (UP)fh_buf - fh_text_off;
        if (off & (fh_unit_bytes - 1u)) return p;
        U u = (U)(off / fh_unit_bytes);
        LOCK();
        B *ext = fh_ext_find(u);
        UNLOCK();
        return ext ? (uint64_t)(UP)ext : p;
    }
    UP delta = p - (UP)base; U i;
    if (!base || p < (UP)base || delta >= POOL_BYTES || delta % 26 != 20) return p;
    i = (U)(delta / 26); return texts[i] ? (uint64_t)(UP)texts[i] : p;
}

static UP pool_alloc(U bytes, UP caller) {
    void *p; U used_now, compact, external;
    LOCK();
    if (meta[0] == 0x4d) reset();
    compact = caller == string_caller && caller != 0;
    external = compact && external_enable && used >= EXTERNAL_THRESHOLD && bytes > 24;
    p = allocate(external ? 24 : bytes, compact);
    if (p) { U i = (U)(((B *)p - base) / 26); origins[i] = caller; if (external && !make_text(i, bytes)) { release(i); p = 0; } }
    used_now = used; if (!p) failures++;
    UNLOCK();
    if (!p) failure(bytes, used_now, 1);
    return (UP)p;
}
static void pool_free(UP p, UP caller) {
    U i, used_now, bad = 0; if (!p) return;
    LOCK(); i = index_of(p);
    if (i == N || !lengths[i] || lengths[i] == INTERIOR) { bad_frees++; bad = 1; bad_op_text(0, p, 0, caller); } else release(i);
    char said[sizeof bad_text]; if (bad) memcpy(said, bad_text, sizeof said);   /* (bad_text is shared: copied under the lock) */
    used_now = used; UNLOCK(); if (bad) { bad_line(said); failure(i, used_now, 2); }
}
static UP pool_resize(UP p, U bytes, UP caller) {
    U i, old, n, j, used_now, bad = 0; void *out = (void *)(uintptr_t)p;
    if (!p) return 0;
    if (bytes > POOL_BYTES) { failure(bytes, used, 1); return 0; }
    LOCK(); i = index_of(p); n = rounded(units(bytes));
    if (i == N || !lengths[i] || lengths[i] == INTERIOR) { bad_frees++; bad = 2; out = 0; bad_op_text(1, p, bytes, caller); }
    else {
        old = lengths[i];
        if (n <= old) {
            for (j = n; j < old; j++) { lengths[i + j] = 0; meta[i + j] &= 128; }
            if (old > n) bits_free(i + n, old - n);
            lengths[i] = n; meta[i] = (B)((meta[i] & 128) | flag(n)); used -= old - n; counter();
        } else {
            j = old; if ((i & (n - 1)) == 0) for (; i + j < N && j < n && lengths[i + j] == 0; j++);
            if (j == n) {
                for (j = old; j < n; j++) { lengths[i + j] = INTERIOR; meta[i + j] &= 128; }
                bits_used(i + old, n - old);
                lengths[i] = n; meta[i] = (B)((meta[i] & 128) | flag(n)); used += n - old; counter();
            } else {
                out = allocate(bytes, 0);
                if (out) { memcpy(out, (void *)(uintptr_t)p, (UP)old * 26); origins[((B *)out - base) / 26] = origins[i]; release(i); }
                else { failures++; bad = 1; }
            }
        }
    }
    char said[sizeof bad_text]; if (bad == 2) memcpy(said, bad_text, sizeof said);   /* (bad_text is shared: copied under the lock) */
    used_now = used; UNLOCK(); if (bad == 2) bad_line(said); if (bad) failure(bytes, used_now, bad); return (UP)out;
}

/* rt_fn_hook entry points (rt.c / target hooks): 1 = handled (result in x0) */
int rt_sl_pool_hook(Ctx *c, uint64_t off) {
    if (__atomic_load_n(&fh_registered, __ATOMIC_ACQUIRE)) {
        if (!fh_enabled()) return 0;
        uint64_t sl_obj = IMG(fh_cfg.pool_obj);
        if (off == fh_cfg.alloc_fn) {
            if (c->x[0] != sl_obj) return 0;
            c->x[0] = fh_alloc(sl_obj, (U)c->x[1]);
            return 1;
        }
        if (off == fh_cfg.free_fn) {
            if (c->x[0] != sl_obj) return 0;
            fh_free(sl_obj, c->x[1]);
            return 1;
        }
        if (fh_cfg.reset_fn && off == fh_cfg.reset_fn) {
            if (c->x[0] != sl_obj) return 0;
            fh_reset(sl_obj);
            return 0; /* also let FixedHeap::Reset re-init its header fields */
        }
        if (fh_cfg.from_str_fn && off == fh_cfg.from_str_fn) {
            uint32_t id = 0;
            if (fh_convert_from_string(c->x[0], &id)) {
                c->x[0] = id;
                return 1;
            }
            return 0;
        }
        return 0;
    }
    if (!sl_enabled()) return 0;
    switch (off) {
    case 0x259afc4: c->x[0] = pool_alloc((U)c->x[0], c->x[30]); return 1;   /* (size, tag) -> node */
    case 0x259b634: pool_free(c->x[0], c->x[30]); return 1;                            /* (node) */
    case 0x259ba18: c->x[0] = pool_resize(c->x[0], (U)c->x[1], c->x[30]); return 1;   /* (node, size) -> node */
    }
    return 0;
}
