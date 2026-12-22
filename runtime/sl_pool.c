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
    for (U j = 0; j < n; j++) { lengths[i + j] = 0; origins[i + j] = 0; meta[i + j] &= 128; }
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

/* text address of a string node: node + 0x14, or its external copy */
uint64_t rt_sl_translate(uint64_t p) {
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
static void pool_free(UP p) {
    U i, used_now, bad = 0; if (!p) return;
    LOCK(); i = index_of(p);
    if (i == N || !lengths[i] || lengths[i] == INTERIOR) { bad_frees++; bad = 1; } else release(i);
    used_now = used; UNLOCK(); if (bad) failure(i, used_now, 2);
}
static UP pool_resize(UP p, U bytes) {
    U i, old, n, j, used_now, bad = 0; void *out = (void *)(uintptr_t)p;
    if (!p) return 0;
    if (bytes > POOL_BYTES) { failure(bytes, used, 1); return 0; }
    LOCK(); i = index_of(p); n = rounded(units(bytes));
    if (i == N || !lengths[i] || lengths[i] == INTERIOR) { bad_frees++; bad = 2; out = 0; }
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
    used_now = used; UNLOCK(); if (bad) failure(bytes, used_now, bad); return (UP)out;
}

/* rt_fn_hook entry points (rt.c): 1 = handled (result in x0) */
int rt_sl_pool_hook(Ctx *c, uint64_t off) {
    if (!sl_enabled()) return 0;
    switch (off) {
    case 0x259afc4: c->x[0] = pool_alloc((U)c->x[0], c->x[30]); return 1;   /* (size, tag) -> node */
    case 0x259b634: pool_free(c->x[0]); return 1;                            /* (node) */
    case 0x259ba18: c->x[0] = pool_resize(c->x[0], (U)c->x[1]); return 1;   /* (node, size) -> node */
    }
    return 0;
}
