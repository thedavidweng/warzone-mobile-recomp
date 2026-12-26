/* targets/4.5.2/match_452.c — Offline local match hosting, loopback routing, AI bot manager,
 * third-person camera, and live graphics dvar controls for Warzone Mobile 4.5.2 (build 22729281). */
#include "rt.h"
#ifndef _WIN32
#include "linux_compat.h"
#include <pthread.h>
#include <time.h>
#endif
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint64_t rt_mod_base[];
extern __thread int rt_prot_active;

static double now_ms_452(void) {
#ifndef _WIN32
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#else
    return (double)GetTickCount64();
#endif
}

/* ---------------- Match configuration & state ---------------- */
typedef struct {
    const char *id;
    const char *engine_name;
} Map452;

static const Map452 g_maps_452[] = {
    { "nuketown",  "mp_mgl_nuketown" },
    { "crash",     "mp_mgl_crash2" },
    { "verdansk",  "mp_mgl_wz2_sierra" },
    { "hardhat",        "mp_mgl_hardhat" },
    { "shipment",       "mp_mgl_slaughterhouse" },
    { "slaughterhouse", "mp_mgl_slaughterhouse" },
    { "downtown",       "mp_mgl_ftue_downtown" },
    { "rebirth",        "mp_mgl_escape4" },
};

typedef struct {
    const char *id;
    uint64_t hash;
} Mode452;

static const Mode452 g_modes_452[] = {
    { "tdm",            0x3f9bd6e4038d651dull },
    { "domination",     0x6cec28f740df15dbull },
    { "hardpoint",      0x7727d380d55d0e58ull },
    { "kc",             0x39e8297d7f7df31dull },
    { "kill_confirmed", 0x39e8297d7f7df31dull },
    { "sd",             0x1dbcd710fe215368ull },
    { "frontline",      0x7aa5ae4c378e7c80ull },
};

static volatile int g_flow_active;
static volatile int g_frontend_room;
static volatile uint32_t g_frontend_sv_frames;
static volatile int g_from_room;
static volatile int g_mp_active;
static volatile int g_room_stopped;
static volatile int g_pending_match;
static char g_req_map[64] = "mp_mgl_nuketown";
static uint64_t g_req_mode_hash = 0x3f9bd6e4038d651dull;
static int g_req_enemies = 5;
static int g_req_allies = 2;
static int g_req_diff = 2; /* 0=Recruit, 1=Regular, 2=Hardened, 3=Veteran */

static volatile int g_start_released;
static volatile int g_server_to_client;
static volatile int g_world_byte;
static volatile int g_human_entered;
static volatile int g_connect_steer_on;
static volatile int g_slot_copied;
static volatile int g_seen_cl_state4;
static volatile int g_gamestate_armed;
static volatile uint64_t g_gamestate_client;
static volatile int g_ui_restart_armed;
static double g_enter_world_ms;
static volatile int g_ui_restarted;
static volatile int g_natural_restart;
static volatile int g_class_sent;
static double g_cl_state8_ms;
static int g_loadout_index = 0;

static __thread int g_route_strt;
static __thread uint64_t g_oob_buf;
static char g_oob_tok[64];
static char g_strt_resp_str[] = "strt_resp";
static char g_conn_resp_str[] = "connectResponse";
static char g_class_sel_str[] = "class_select";

static __thread int g_in_hook_fn;
static __thread int g_omnvar_missing_thr;
static __thread uint64_t g_null_ent_fallback;
static __thread int g_in_bot_add;
static __thread int g_in_ai_create;

/* ---------------- Public match trigger API ---------------- */
int wzm452_queue_match(const char *map_id, const char *mode_id, int enemies, int allies, int diff) {
    const char *eng_map = map_id;
    for (size_t i = 0; i < sizeof(g_maps_452) / sizeof(g_maps_452[0]); i++) {
        if (!strcmp(g_maps_452[i].id, map_id)) { eng_map = g_maps_452[i].engine_name; break; }
    }
    uint64_t mhash = g_modes_452[0].hash;
    for (size_t i = 0; i < sizeof(g_modes_452) / sizeof(g_modes_452[0]); i++) {
        if (!strcmp(g_modes_452[i].id, mode_id)) { mhash = g_modes_452[i].hash; break; }
    }
    if (enemies < 1) enemies = 1;
    if (enemies > 6) enemies = 6;
    if (allies < 0) allies = 0;
    if (allies > 6) allies = 6;
    if (enemies + allies > 8) allies = 8 - enemies;
    if (diff < 0) diff = 0;
    if (diff > 3) diff = 3;

    snprintf(g_req_map, sizeof g_req_map, "%s", eng_map);
    g_req_mode_hash = mhash;
    g_req_enemies = enemies;
    g_req_allies = allies;
    g_req_diff = diff;
    g_from_room = g_frontend_room;
    g_pending_match = 1;
    fprintf(stderr, "[452-match] queued offline match: map=%s mode=%s (%#llx) enemies=%d allies=%d diff=%d\n",
            g_req_map, mode_id, (unsigned long long)g_req_mode_hash, enemies, allies, diff);
    fflush(stderr);
    return 1;
}

uint32_t wzm452_client0_state(void) {
    uint64_t p = IMG(0x54bb7e8ull);
    if (IsBadReadPtr((void *)(uintptr_t)p, 8)) return 0xffffffffu;
    uint64_t c0 = ld64(p);
    if (!c0 || IsBadReadPtr((void *)(uintptr_t)c0, 16)) return 0xffffffffu;
    return ld32(c0 + 8);
}

/* ---------------- Module 1 VM branch steering ---------------- */
static const int32_t g_steer_sites[] = {
    0x3d6a, 0x54e0, 0x1a6ecc, 0x1aecda, 0x1aed38, 0x8cd84, 0x94b02, 0x94b70,
    0x843c4, 0x8c142, 0x8c1b0, 0xbb484, 0xc3272, 0xc32e0, 0xc397e, 0xd0346,
    0xd80c4, 0xd811a, 0x6f502, 0x7bb84, 0x9d2f4, 0x9d362, 0xa5a62, 0xa5ab8,
    0x19e4a8, 0x243498, -0xaf80, 0x184cda, 0x1b34a8, 0x1bb008, 0x1cfed4,
    0x21d830, 0x21d876, 0x220704, 0x15bcbc, 0x1680c8, 0x22f3d0, 0x1df04,
    0x1df4a, 0x273f8a, 0x289e8, 0x1c662a, 0x174894, 0x25d582, 0x25d5e0,
    0x28063a, 0x1d9e1e, 0x1e3630, 0x352b8, 0x2996d4, 0x24d0ee, 0x24d134,
    0x3f70c, 0x2a759c, 0x500a6, 0x50124, 0x5558e, 0x2b7f08, 0x2b7f66,
    0xba438, 0xba496, 0x62e3c, 0x28cee4, 0xe9a18, 0xafc4c, 0xafcaa, 0xf5a68,
    0x191590, 0x2694da
};

static const int32_t g_zero_sites[] = {
    0x54e0, 0x1aecda, 0x94b02, 0x8c142, 0xc3272, 0xd80c4, 0x9d2f4, 0xa5a62,
    0x21d830, 0x1df04, 0x25d582, 0x24d0ee, 0x500a6, 0x2b7f08, 0xba438, 0xafc4c
};

static int in_i32_list(int32_t v, const int32_t *arr, size_t n) {
    for (size_t i = 0; i < n; i++) if (arr[i] == v) return 1;
    return 0;
}

int rt_mod_fn_hook(Ctx *c, int mod, uint64_t off) {
    if (mod != 1 || !g_flow_active) return 0;
    if (off != 0x36b5d8ull && off != 0x36b614ull && off != 0x36b650ull) return 0;
    uint64_t ctx = c->x[0];
    if (!ctx || IsBadReadPtr((void *)(uintptr_t)ctx, 0x168)) return 0;
    uint64_t vbase = rt_mod_base[1];
    int32_t cursor = (int32_t)(ld64(ctx + 0x160) - (vbase + 0x5d6ce6ull));
    if (in_i32_list(cursor, g_steer_sites, sizeof(g_steer_sites) / sizeof(g_steer_sites[0]))) {
        uint16_t want = in_i32_list(cursor, g_zero_sites, sizeof(g_zero_sites) / sizeof(g_zero_sites[0])) ? 0 : 1;
        uint64_t slot = (off == 0x36b614ull) ? (ctx + 0xbc) : (off == 0x36b650ull) ? (ctx + 0x150) : ctx;
        st16(slot, want);
        static volatile long n_steers;
        long cnt = __atomic_add_fetch(&n_steers, 1, __ATOMIC_RELAXED);
        if (cnt <= 10 || (cnt % 500) == 0) {
            fprintf(stderr, "[452-vm] steer #%ld off=%#llx cursor=%#x want=%u\n",
                    cnt, (unsigned long long)off, (unsigned)cursor, (unsigned)want);
            fflush(stderr);
        }
    }
    return 0;
}

/* ---------------- Omnvar seed & Lua asset cache ---------------- */
static void seed_omnvar_452(void) {
    const uint64_t hash = 0x750bd5872bb1d322ull;
    uint64_t buckets = IMG(0x7b12880ull);
    uint64_t entries = IMG(0x7b6d880ull);
    uint64_t descs   = IMG(0x7b16880ull);
    if (IsBadWritePtr((void *)(uintptr_t)buckets, 0x4000) ||
        IsBadWritePtr((void *)(uintptr_t)entries, 1800 * 16) ||
        IsBadWritePtr((void *)(uintptr_t)descs, 1800 * 0x30)) return;
    uint32_t b = (uint32_t)(hash & 0xfffu);
    int32_t cur = (int32_t)ld32(buckets + (uint64_t)b * 4);
    int32_t prev = -1;
    for (int guard = 0; cur >= 0 && cur < 1800 && guard < 1800; guard++) {
        if (ld64(entries + (uint64_t)cur * 16) == hash) return;
        prev = cur;
        cur = (int32_t)ld32(entries + (uint64_t)cur * 16 + 8);
    }
    int32_t free_idx = -1, tmpl_idx = -1;
    for (int32_t i = 0; i < 1800; i++) {
        if (free_idx < 0 && ld64(entries + (uint64_t)i * 16) == 0) free_idx = i;
        if (tmpl_idx < 0 && ld8(descs + (uint64_t)i * 0x30 + 0x29) == 2) tmpl_idx = i;
    }
    if (free_idx < 0 || tmpl_idx < 0) return;
    memcpy((void *)(uintptr_t)(descs + (uint64_t)free_idx * 0x30),
           (const void *)(uintptr_t)(descs + (uint64_t)tmpl_idx * 0x30), 0x30);
    st64(entries + (uint64_t)free_idx * 16, hash);
    st32(entries + (uint64_t)free_idx * 16 + 8, (uint32_t)-1);
    if (prev >= 0) st32(entries + (uint64_t)prev * 16 + 8, (uint32_t)free_idx);
    else st32(buckets + (uint64_t)b * 4, (uint32_t)free_idx);
}

/* Lua asset cache for type 0x4b (preserves menu Lua files across world reload) */
typedef struct { uint64_t key; uint64_t copy; } LuaAssetEnt;
static LuaAssetEnt *g_lua_cache;
static size_t g_lua_cache_n;
static int g_lua_cache_ready;

static int lua_ent_cmp(const void *a, const void *b) {
    uint64_t ka = ((const LuaAssetEnt *)a)->key, kb = ((const LuaAssetEnt *)b)->key;
    return (ka < kb) ? -1 : (ka > kb) ? 1 : 0;
}

static int valid_lua_node(uint64_t p) {
    if (!p || IsBadReadPtr((void *)(uintptr_t)p, 0x50)) return 0;
    uint64_t h = ld64(p);
    uint32_t sz = ld32(p + 0x34);
    uint64_t pay = ld64(p + 0x38);
    uint16_t dc = ld16(p + 0x30);
    uint64_t dep = ld64(p + 0x28);
    if (!h || sz == 0 || sz > (8u << 20)) return 0;
    if (!pay || IsBadReadPtr((void *)(uintptr_t)pay, 1) || IsBadReadPtr((void *)(uintptr_t)(pay + sz - 1), 1)) return 0;
    if (dc && (!dep || IsBadReadPtr((void *)(uintptr_t)dep, 1))) return 0;
    return 1;
}

void wzm452_capture_lua_assets(Ctx *c) {
    if (g_lua_cache_ready) return;
    Ctx sv = *c;
    c->x[0] = 0x4b; c->x[1] = 0x56794f44b636e9f1ull; c->x[2] = 0; c->x[30] = 0;
    g_in_hook_fn = 1;
    rt_call(c, IMG(0x19a9930ull));
    g_in_hook_fn = 0;
    uint64_t anchor = c->x[0];
    *c = sv;
    if (!valid_lua_node(anchor)) return;

    uint64_t lo = anchor, hi = anchor;
    for (int i = 0; i < 8192 && valid_lua_node(lo - 0x50); i++) lo -= 0x50;
    for (int i = 0; i < 8192 && valid_lua_node(hi + 0x50); i++) hi += 0x50;
    size_t cnt = (size_t)((hi - lo) / 0x50) + 1;
    if (cnt > 16384) cnt = 16384;
    LuaAssetEnt *arr = (LuaAssetEnt *)calloc(cnt, sizeof *arr);
    uint64_t *origs = (uint64_t *)calloc(cnt, sizeof *origs);
    if (!arr || !origs) { free(arr); free(origs); return; }

    size_t n = 0;
    for (size_t i = 0; i < cnt; i++) {
        uint64_t p = lo + i * 0x50;
        if (!valid_lua_node(p)) continue;
        uint8_t *nc = (uint8_t *)rt_galloc(0x50, 8);
        memcpy(nc, (const void *)(uintptr_t)p, 0x50);
        uint32_t sz = ld32(p + 0x34);
        uint8_t *pc = (uint8_t *)rt_galloc(sz, 8);
        memcpy(pc, (const void *)(uintptr_t)ld64(p + 0x38), sz);
        *(uint64_t *)(nc + 0x38) = (uint64_t)(uintptr_t)pc;
        uint16_t dc = ld16(p + 0x30);
        if (dc) {
            uint64_t *dp = (uint64_t *)rt_galloc((size_t)dc * 8, 8);
            memcpy(dp, (const void *)(uintptr_t)ld64(p + 0x28), (size_t)dc * 8);
            *(uint64_t *)(nc + 0x28) = (uint64_t)(uintptr_t)dp;
        }
        origs[n] = p;
        arr[n].key = ld64(p) & 0x7fffffffffffffffull;
        arr[n].copy = (uint64_t)(uintptr_t)nc;
        n++;
    }
    /* Remap dependency pointers from old nodes to copied nodes */
    for (size_t i = 0; i < n; i++) {
        uint64_t nc = arr[i].copy;
        uint16_t dc = ld16(nc + 0x30);
        uint64_t dep = ld64(nc + 0x28);
        for (uint16_t j = 0; j < dc; j++) {
            uint64_t d = ld64(dep + (uint64_t)j * 8);
            if (d >= lo && d <= hi && ((d - lo) % 0x50) == 0) {
                for (size_t k = 0; k < n; k++) {
                    if (origs[k] == d) { st64(dep + (uint64_t)j * 8, arr[k].copy); break; }
                }
            }
        }
    }
    free(origs);
    qsort(arr, n, sizeof *arr, lua_ent_cmp);
    g_lua_cache = arr;
    g_lua_cache_n = n;
    g_lua_cache_ready = 1;
    fprintf(stderr, "[452-match] cached %zu Lua 0x4b assets\n", n);
    fflush(stderr);
}

static uint64_t lookup_lua_cache(uint64_t hash) {
    if (!g_lua_cache_ready || !g_lua_cache_n) return 0;
    uint64_t k = hash & 0x7fffffffffffffffull;
    size_t lo = 0, hi = g_lua_cache_n;
    while (lo < hi) {
        size_t m = (lo + hi) / 2;
        if (g_lua_cache[m].key < k) lo = m + 1; else hi = m;
    }
    return (lo < g_lua_cache_n && g_lua_cache[lo].key == k) ? g_lua_cache[lo].copy : 0;
}

/* ---------------- Party data & profile binding ---------------- */
void wzm452_bind_local_profile(Ctx *c) {
    static int done;
    if (done) return;
    uint64_t tptr = IMG(0x54bcb10ull);
    if (IsBadReadPtr((void *)(uintptr_t)tptr, 8)) return;
    uint64_t table = ld64(tptr);
    if (!table || IsBadWritePtr((void *)(uintptr_t)table, 0x500)) return;
    uint32_t sz = ld32(IMG(0xc13b090ull));
    for (int g = 0; g < 2; g++) {
        uint64_t ent = table + (uint64_t)g * 0x248;
        if (ld64(ent) == 0) {
            void *buf = rt_galloc(0x66000, 16);
            memset(buf, 0, 0x66000);
            st64(ent, (uint64_t)(uintptr_t)buf);
            st32(ent + 8, sz);
        }
        st8(ent + 0x244, 1);
        st8(ent + 0x247, 0);
    }
    Ctx sv = *c;
    for (int g = 0; g < 14; g++) {
        int32_t slot = (int32_t)ld32(IMG(0xc1df528ull) + (uint64_t)g * 16);
        if (slot >= 0 && slot < 64) {
            st32(IMG(0xc1de450ull) + (uint64_t)slot * 0x68 + 0x18, 2);
        }
        if (ld64(IMG(0xc1df520ull) + (uint64_t)g * 16) != 0) {
            c->x[0] = 0; c->x[1] = 0; c->x[2] = (uint64_t)g; c->x[30] = 0;
            rt_call(c, IMG(0x331aaecull));
            c->x[0] = 0; c->x[1] = 1; c->x[2] = (uint64_t)g; c->x[30] = 0;
            rt_call(c, IMG(0x331aaecull));
        }
    }
    *c = sv;
    done = 1;
    fprintf(stderr, "[452] bound local profile stats (groups 0..13)\n");
    fflush(stderr);
}

/* ---------------- Server-thread AI bot state machine ---------------- */
static int g_bot_stage;        /* 0=idle, 1=wait_after_enter, 2=ai_create, 4=diff_guard */
static double g_bot_last_ms;
static int g_ph_done;
static int g_ai_done;
static int g_enemy_assigned;
static volatile int g_party_applied;
static int g_prime_used;
static uint64_t g_seen_clients[32];
static int g_seen_n;
static uint8_t *g_zero400;
static char *g_empty_names[16];
static double g_diff_scan_ms;

static int client_seen(uint64_t ptr) {
    for (int i = 0; i < g_seen_n; i++) if (g_seen_clients[i] == ptr) return 1;
    return 0;
}
static void client_mark_seen(uint64_t ptr) {
    if (ptr && !client_seen(ptr) && g_seen_n < 32) g_seen_clients[g_seen_n++] = ptr;
}

static uint64_t find_new_client_with_marker(uint32_t want_marker) {
    uint64_t cnt_p = ld64(IMG(0x54cafa8ull));
    uint64_t arr = ld64(IMG(0x54cafb0ull));
    if (!cnt_p || !arr || IsBadReadPtr((void *)(uintptr_t)cnt_p, 4)) return 0;
    int32_t cnt = (int32_t)ld32(cnt_p);
    if (cnt <= 0 || cnt > 24) cnt = 24;
    for (int i = 0; i < cnt; i++) {
        if (IsBadReadPtr((void *)(uintptr_t)(arr + (uint64_t)i * 8), 8)) break;
        uint64_t cl = ld64(arr + (uint64_t)i * 8);
        if (!cl || client_seen(cl) || IsBadReadPtr((void *)(uintptr_t)cl, 0xb670)) continue;
        if (ld32(cl + 0xb668) == want_marker) return cl;
    }
    return 0;
}

static void tick_bots_on_sv_frame(Ctx *c) {
    if (!g_human_entered || g_frontend_room) return;
    double t = now_ms_452();
    if (!g_zero400) { g_zero400 = (uint8_t *)rt_galloc(0x400, 16); memset(g_zero400, 0, 0x400); }

    if (g_bot_stage == 0) {
        g_bot_stage = 1;
        g_bot_last_ms = t;
        g_seen_n = 0;
        uint64_t arr = ld64(IMG(0x54cafb0ull));
        if (arr && !IsBadReadPtr((void *)(uintptr_t)arr, 24 * 8)) {
            for (int i = 0; i < 24; i++) {
                uint64_t cl = ld64(arr + (uint64_t)i * 8);
                /* Only mark already-active slots (human slot 0); empty slots have non-null preallocated pointers. */
                if (cl && !IsBadReadPtr((void *)(uintptr_t)cl, 0xb670) &&
                    (ld8(cl + 8) != 0 || ld32(cl + 0xb668) != 0))
                    client_mark_seen(cl);
            }
        }
        return;
    }
    if (g_bot_stage == 1) {
        if (!g_party_applied || !g_class_sent || t - g_bot_last_ms < 2500.0) return;
        /* Bump server bot id counter if < 5 */
        uint64_t svp = ld64(IMG(0x54d1118ull));
        if (svp && !IsBadReadPtr((void *)(uintptr_t)svp, 8)) {
            uint64_t sv = ld64(svp);
            if (sv && !IsBadWritePtr((void *)(uintptr_t)(sv + 0x80), 2) && ld16(sv + 0x80) < 5)
                st16(sv + 0x80, 5);
        }
        g_bot_stage = 2;
        g_bot_last_ms = t;
        return;
    }
    if (g_bot_stage == 2) {
        if (t - g_bot_last_ms < 350.0) return;
        int total_ai = g_req_enemies + g_req_allies;
        if (g_ai_done >= total_ai) {
            g_bot_stage = 4;
            g_diff_scan_ms = t;
            fprintf(stderr, "[452-bots] spawned %d native AI bots (enemies=%d allies=%d diff=%d)\n",
                    g_ai_done, g_req_enemies, g_req_allies, g_req_diff);
            fflush(stderr);
            return;
        }
        if (!g_empty_names[g_ai_done]) {
            g_empty_names[g_ai_done] = (char *)rt_galloc(8, 8);
            g_empty_names[g_ai_done][0] = 0;
        }
        Ctx sv = *c;
        /* Ensure active party address (+0x54) stays valid for SV_AddBot (0x3910ee0 check). */
        c->x[30] = 0; rt_call(c, IMG(0x375bda4ull));
        uint64_t bparty = c->x[0];
        if (bparty && !IsBadWritePtr((void *)(uintptr_t)(bparty + 0x54), 8) && ld64(bparty + 0x54) == 0)
            st64(bparty + 0x54, 0x0f0f1ce5ull);
        g_in_ai_create = 1;
        c->x[0] = (uint64_t)(uintptr_t)g_empty_names[g_ai_done];
        c->x[1] = 0; c->x[2] = 0; c->x[3] = 0; c->x[30] = 0;
        rt_call(c, IMG(0x3cd6960ull));
        g_in_ai_create = 0;
        uint64_t cl = find_new_client_with_marker(2);
        if (cl) {
            client_mark_seen(cl);
            c->x[0] = cl; c->x[30] = 0;
            rt_call(c, IMG(0x3cd53bcull)); /* sendGame */
            c->x[0] = cl; c->x[1] = (uint64_t)(uintptr_t)g_zero400; c->x[30] = 0;
            rt_call(c, IMG(0x3cd0a00ull)); /* enterWorld */
            uint64_t ai = ld64(cl + 0x6c0);
            if (ai && !IsBadReadPtr((void *)(uintptr_t)ai, 0xb260)) {
                c->x[0] = ai; c->x[1] = (uint64_t)g_req_diff; c->x[30] = 0;
                rt_call(c, IMG(0x265ea3cull)); /* setDifficulty */
            }
            g_ai_done++;
        } else if (!g_prime_used) {
            /* Prime server bot pool with one test client (crash2_real_bots.js pattern) */
            g_prime_used = 1;
            g_in_bot_add = 1;
            c->x[0] = 0; c->x[1] = 0; c->x[2] = 0; c->x[3] = 0; c->x[30] = 0;
            rt_call(c, IMG(0x3cd64e8ull));
            g_in_bot_add = 0;
            uint64_t pcl = find_new_client_with_marker(1);
            if (pcl) {
                client_mark_seen(pcl);
                st8(pcl + 0x280, 1);
                c->x[0] = pcl; c->x[30] = 0; rt_call(c, IMG(0x3cd53bcull));
                c->x[0] = pcl; c->x[1] = (uint64_t)(uintptr_t)g_zero400; c->x[30] = 0; rt_call(c, IMG(0x3cd0a00ull));
                fprintf(stderr, "[452-bots] primed bot pool with client %#llx\n", (unsigned long long)pcl);
                fflush(stderr);
            }
        }
        *c = sv;
        g_bot_last_ms = t;
        return;
    }
    if (g_bot_stage == 4 && t - g_diff_scan_ms >= 1000.0) {
        g_diff_scan_ms = t;
        uint64_t arr = ld64(IMG(0x54cafb0ull));
        if (!arr || IsBadReadPtr((void *)(uintptr_t)arr, 20 * 8)) return;
        Ctx sv = *c;
        for (int i = 0; i < 20; i++) {
            uint64_t cl = ld64(arr + (uint64_t)i * 8);
            if (!cl || IsBadReadPtr((void *)(uintptr_t)cl, 0xb670)) continue;
            if (ld32(cl + 0xb668) != 2) continue;
            uint64_t ai = ld64(cl + 0x6c0);
            if (ai && !IsBadReadPtr((void *)(uintptr_t)ai, 0xb260) && ld8(ai + 0xb258) != (uint8_t)g_req_diff) {
                c->x[0] = ai; c->x[1] = (uint64_t)g_req_diff; c->x[30] = 0;
                rt_call(c, IMG(0x265ea3cull));
            }
        }
        *c = sv;
    }
}

/* ---------------- 3rd-person camera & live graphics Dvars ---------------- */
static volatile int g_cam3p_enabled;
static volatile uint64_t g_local_player_state;
static double g_local_ps_ms;

void wzm452_toggle_cam3p(void) {
    g_cam3p_enabled = !g_cam3p_enabled;
    fprintf(stderr, "[452-cam] 3rd-person camera: %s\n", g_cam3p_enabled ? "ON" : "OFF");
    fflush(stderr);
}

static volatile const char *g_hotkey_map;
int rt_target_hotkey(int vk) {
    switch (vk) {
    case 0x75: g_hotkey_map = "nuketown"; return 1; /* F6: Nuketown TDM */
    case 0x76: g_hotkey_map = "crash";    return 1; /* F7: Crash TDM */
    case 0x77: g_hotkey_map = "shipment"; return 1; /* F8: Shipment TDM */
    case 0x78: wzm452_toggle_cam3p();     return 1; /* F9: 3rd-person camera toggle */
    default: return 0;
    }
}

typedef struct { uint64_t hash; uint64_t addr; uint32_t val; } GfxDvarEnt;
static GfxDvarEnt g_gfx_dvars[] = {
    { 0x19e76c718fbb7351ull, 0, 6 },           /* preset = Native */
    { 0x1b1ba5e9ed47837eull, 0, 6 },
    { 0xcaa98f528ccd5f26ull, 0, 4 },           /* fps = Uncapped */
    { 0xd2a2a59552643885ull, 0, 1 },           /* AA = SMAA */
    { 0x7b374f8d8b8f7d8eull, 0, 1 },           /* SMAA Low */
    { 0xfa96a2168c519506ull, 0, 1 },           /* Upscaler = CAS */
    { 0xc56180de91339fecull, 0, 0x3f4ccccdu }, /* sharpen = 0.8f */
    { 0x791caebb225b800dull, 0, 2 },           /* Textures = Very High */
    { 0xe3f56fe404e467cbull, 0, 7 },           /* Detail = Ultra */
    { 0xc89d1f42b13d341cull, 0, 5 },           /* Aniso 16x */
    { 0x80362e18112ccf7dull, 0, 0x3f800000u }, /* 1.0f */
    { 0xd3d2a87b1e1ae9acull, 0, 0x3f800000u }, /* 1.0f */
    { 0x270baabe0eb3399eull, 0, 100 },         /* pct = 100 */
    { 0x0ba9243ff7e168cfull, 0, 100 },         /* pct = 100 */
};

static uint64_t find_dvar_addr(uint64_t base, uint64_t hash) {
    for (int dir = -1; dir <= 1; dir += 2) {
        int misses = 0;
        for (int step = (dir < 0 ? 1 : 0); step < 8192 && misses < 400; step++) {
            uint64_t p = base + (uint64_t)(int64_t)(dir * step) * 0x58ull;
            if ((step & 63) == 0 && IsBadReadPtr((void *)(uintptr_t)p, 0x58)) break;
            if (ld64(p + 8) != 0 || ld8(p + 0x14) > 1 || ld8(p + 0x15) >= 16) { misses++; continue; }
            misses = 0;
            if (ld64(p) == hash) return p;
        }
    }
    return 0;
}

void wzm452_apply_gfx_dvars(void) {
    static double last_ms;
    static uint64_t cached_base;
    double t = now_ms_452();
    if (t - last_ms < 2000.0) return;
    last_ms = t;
    uint64_t pp = IMG(0x54bd7b8ull);
    if (IsBadReadPtr((void *)(uintptr_t)pp, 8)) return;
    uint64_t p1 = ld64(pp);
    if (!p1 || IsBadReadPtr((void *)(uintptr_t)p1, 8)) return;
    uint64_t dvars = ld64(p1);
    if (!dvars || IsBadReadPtr((void *)(uintptr_t)dvars, 0x58)) return;

    size_t n = sizeof(g_gfx_dvars) / sizeof(g_gfx_dvars[0]);
    if (dvars != cached_base) {
        cached_base = dvars;
        for (size_t i = 0; i < n; i++) g_gfx_dvars[i].addr = find_dvar_addr(dvars, g_gfx_dvars[i].hash);
    }
    for (size_t i = 0; i < n; i++) {
        uint64_t a = g_gfx_dvars[i].addr;
        if (a) {
            st32(a + 0x28, g_gfx_dvars[i].val);
            st32(a + 0x38, g_gfx_dvars[i].val);
        }
    }
}

extern void wzm452_before_match_lua(Ctx *c);
int wzm452_is_flow_active(void) { return g_flow_active; }
int wzm452_is_frontend_room(void) { return g_frontend_room; }
int wzm452_is_mp_active(void)   { return g_mp_active || g_pending_match; }
int wzm452_is_in_match(void) {
    return g_mp_active && g_human_entered && !g_frontend_room && wzm452_client0_state() == 8;
}
int rt_target_in_frontend(void) {
    return !wzm452_is_in_match();
}

/* Check file / env triggers on LUI frame */
void wzm452_poll_match_triggers(Ctx *c) {
    /* Apply party bot request once on LUI thread after local player enters world */
    if (g_human_entered && !g_frontend_room && !g_party_applied) {
        g_party_applied = 1;
        Ctx sv = *c;
        c->x[30] = 0; rt_call(c, IMG(0x1601ffcull)); /* getParty */
        uint64_t party = c->x[0];
        if (party && !IsBadWritePtr((void *)(uintptr_t)party, 0x4660)) {
            if (ld64(party + 0x4650) == 0) st64(party + 0x4650, 0x0f0f1ce5ull);
            if (ld64(party + 0x54) == 0)   st64(party + 0x54,   0x0f0f1ce5ull);
            uint8_t *req = (uint8_t *)rt_galloc(32, 8);
            memset(req, 0, 32);
            *(uint32_t *)(req + 0) = 0;
            *(int32_t  *)(req + 4) = -1;
            *(int32_t  *)(req + 8) = g_req_enemies + g_req_allies;
            req[12] = 0; req[13] = 1;
            c->x[0] = party; c->x[1] = (uint64_t)(uintptr_t)req; c->x[30] = 0;
            rt_call(c, IMG(0x162a90cull));
            fprintf(stderr, "[452-bots] party apply ret=%d (goal=%d)\n", (int)c->x[0], g_req_enemies + g_req_allies);
            fflush(stderr);
        }
        *c = sv;
    }
    /* Send class_select 3 s after cl_state0 == 8 so player spawns cleanly and bot pool unlocks */
    uint32_t cs0 = wzm452_client0_state();
    /* Detect clean leave-match -> return to frontend menu */
    {
        static int saw_in_match;
        if (wzm452_is_in_match()) saw_in_match = 1;
        else if (saw_in_match && g_mp_active && !g_pending_match && cs0 < 5) {
            saw_in_match = 0;
            g_mp_active = 0;
            g_human_entered = 0;
            g_flow_active = 0;
            g_connect_steer_on = 0;
            g_class_sent = 0;
            g_cl_state8_ms = 0;
            g_bot_stage = 0;
            fprintf(stderr, "[452-match] match ended / left (clc0=%u) -> returned to frontend\n", cs0);
            fflush(stderr);
        }
    }
    if (cs0 == 8 && !g_class_sent && !g_frontend_room && g_human_entered) {
        double t = now_ms_452();
        if (g_cl_state8_ms == 0) g_cl_state8_ms = t;
        else if (t - g_cl_state8_ms >= 3000.0) {
            g_class_sent = 1;
            Ctx sv = *c;
            c->x[0] = 0; c->x[1] = (uint64_t)(uintptr_t)g_class_sel_str; c->x[2] = (uint64_t)g_loadout_index; c->x[30] = 0;
            rt_call(c, IMG(0x21cca38ull));
            *c = sv;
            fprintf(stderr, "[452-match] sent class_select:%d\n", g_loadout_index);
            fflush(stderr);
        }
    }
    /* One-shot env auto-play trigger: WZM_AUTO_PLAY=nuketown:tdm:5:2:2
     * Wait until CDNi is Idle (state 24 at 0x5759db8) AND frontend hub is live (cls==2, mode==10). */
    static int auto_checked;
    if (!auto_checked) {
        const char *ap = getenv("WZM_AUTO_PLAY");
        if (ap && *ap) {
            uint32_t cdni_st = ld32(IMG(0x5759db8ull));
            uint32_t cls = ld32(IMG(0xcdcd768ull));
            uint8_t mode = ld8(IMG(0xc115ea8ull));
            static double menu_ready_ms;
            double t = now_ms_452();
            if (cdni_st == 24 && cls >= 2 && mode == 10) {
                if (menu_ready_ms == 0) menu_ready_ms = t;
                if (t - menu_ready_ms >= 4000.0) {
                    auto_checked = 1;
                    char map[32] = "nuketown", mode_s[32] = "tdm";
                    int en = 5, al = 2, df = 2;
                    sscanf(ap, "%31[^:]:%31[^:]:%d:%d:%d", map, mode_s, &en, &al, &df);
                    wzm452_before_match_lua(c);
                    wzm452_capture_lua_assets(c);
                    wzm452_queue_match(map, mode_s, en, al, df);
                }
            }
        } else {
            auto_checked = 1;
        }
    }
    /* Hotkey quick-launch trigger (F6=Nuketown, F7=Crash, F8=Shipment) */
    const char *hmap = (const char *)g_hotkey_map;
    if (hmap) {
        g_hotkey_map = NULL;
        if (!g_frontend_room) wzm452_before_match_lua(c);
        wzm452_capture_lua_assets(c);
        wzm452_queue_match(hmap, "tdm", 5, 2, 2);
    }
    /* Live file trigger: wzm_play.flag ("nuketown tdm 5 2 2") */
    FILE *f = fopen("wzm_play.flag", "rb");
    if (f) {
        char map[32] = "nuketown", mode[32] = "tdm";
        int en = 5, al = 2, df = 2;
        if (fscanf(f, "%31s %31s %d %d %d", map, mode, &en, &al, &df) >= 1) {
            if (!g_frontend_room) wzm452_before_match_lua(c);
            wzm452_capture_lua_assets(c);
            wzm452_queue_match(map, mode, en, al, df);
        }
        fclose(f);
        remove("wzm_play.flag");
    }
}

/* cl = [[img+0x54bcfd8]][client]. Pitch is at cl+0x137dc and yaw at cl+0x137e0, each stored XOR t * (t + 2) with
 * t = key ^ (low 32 bits of the field address). The game changes the key at cl+0x138d0 as it runs, so decode, add and
 * encode belong on the thread that updates the view. */
static uint64_t client_active_452(int client) {
    if (client < 0 || client >= 4) return 0;
    uint64_t arr = ld64(IMG(0x54bcfd8ull));
    if (!arr || IsBadReadPtr((void *)(uintptr_t)(arr + (uint64_t)client * 8), 8)) return 0;
    uint64_t cl = ld64(arr + (uint64_t)client * 8);
    if (!cl || IsBadWritePtr((void *)(uintptr_t)(cl + 0x137dc), 8) || IsBadReadPtr((void *)(uintptr_t)(cl + 0x138d0), 0x38)) return 0;
    return cl;
}

static void add_view_angles_452(uint64_t cl, float dpitch, float dyaw) {
    uint32_t key = ld32(cl + 0x138d0);
    float add[2] = { dpitch, dyaw };
    for (int i = 0; i < 2; i++) {
        if (!add[i]) continue;
        uint64_t fa = cl + 0x137dc + 4 * (uint64_t)i;
        uint32_t t = key ^ (uint32_t)fa, m = t * (t + 2u);
        uint32_t bits = ld32(fa) ^ m;
        float f;
        memcpy(&f, &bits, 4);
        if (f != f) continue;
        f += add[i];
        if (i == 0) {
            if (f > 85.0f) f = 85.0f;
            if (f < -85.0f) f = -85.0f;
        }
        memcpy(&bits, &f, 4);
        st32(fa, bits ^ m);
    }
}

/* ---------------- Function-entry hooks (called from hooks_452.c) ---------------- */
int wzm452_match_fn_hook(Ctx *c, uint64_t off) {
    uint64_t lr = c->x[30] - rt_img_base;

    switch (off) {
    case 0x3a876a0ull: { /* Pre-match world/map init: run the 11 real engine calls and skip inline 41KB Arxan block at 0x3a87724 */
        if (ld8(IMG(0xc0ea0c0ull)) == 1) {
            Ctx sv = *c;
            c->x[30] = 0; rt_call(c, IMG(0x39c2278ull));
            c->x[1] = 1; c->x[2] = 0; c->x[30] = 0; rt_call(c, IMG(0x39c24bcull));
            c->x[30] = 0; rt_call(c, IMG(0x366e478ull));
            c->x[30] = 0; rt_call(c, IMG(0x3aadd40ull));
            c->x[30] = 0; rt_call(c, IMG(0x3a7eefcull));
            c->x[30] = 0; rt_call(c, IMG(0x13d4494ull));
            c->x[30] = 0; rt_call(c, IMG(0x3a919a4ull));
            c->x[30] = 0; rt_call(c, IMG(0x3938370ull));
            c->x[30] = 0; rt_call(c, IMG(0x3ee4110ull));
            c->x[30] = 0; rt_call(c, IMG(0x13b33d0ull));
            uint64_t mpp = ld64(IMG(0x54be5e8ull));
            uint64_t mdv = mpp ? ld64(mpp) : 0;
            c->x[0] = mdv ? ld64(mdv + 0x28) : 0; c->x[30] = 0; rt_call(c, IMG(0x2e411ecull));
            *c = sv;
        }
        st8(IMG(0xc0ea0c0ull), 0);
        return 1;
    }
    case 0x3cc990cull: { /* Local FrontEnd server start */
        if (g_mp_active) {
            fprintf(stderr, "[452-room] suppressed Local FrontEnd server start while MP match active\n");
            fflush(stderr);
            return 1;
        }
        if (!g_frontend_room) {
            g_frontend_room = 1;
            g_frontend_sv_frames = 0;
            g_flow_active = 1;
            /* Enable loopback connect steering so the local client completes handshake into
             * mp_frontend_mgl (clc0: 2 -> 5 -> 8) and renders the live 3D operator lobby background. */
            g_connect_steer_on = 1;
            g_human_entered = 0;
            g_start_released = 0;
            g_server_to_client = 0;
            g_world_byte = 0;
            g_slot_copied = 0;
            g_seen_cl_state4 = 0;
            g_gamestate_armed = 0;
            g_gamestate_client = 0;
            g_ui_restart_armed = 0;
            g_ui_restarted = 0;
            fprintf(stderr, "[452-room] Local FrontEnd server starting (flow + connect steer enabled)\n");
            fflush(stderr);
        }
        return 0;
    }
    case 0x355ca54ull: { /* Frontend 3D preview guard */
        uint64_t p_cnt = ld64(IMG(0x54bcd30ull));
        uint64_t p_act = ld64(IMG(0x54bcd38ull));
        uint64_t p_arr = ld64(IMG(0x54bcd40ull));
        int32_t cnt = (p_cnt && !IsBadReadPtr((void *)(uintptr_t)p_cnt, 4)) ? (int32_t)ld32(p_cnt) : 0;
        int32_t act = (p_act && !IsBadReadPtr((void *)(uintptr_t)p_act, 4)) ? (int32_t)ld32(p_act) : 0;
        uint64_t arr = (p_arr && !IsBadReadPtr((void *)(uintptr_t)p_arr, 8)) ? ld64(p_arr) : 0;
        if (act == 0 || cnt <= 0 || arr == 0) { c->x[0] = 0; return 1; }
        return 0;
    }
    case 0x1617e74ull: { /* Session manager tick — consume pending match request */
        if (g_in_hook_fn) return 0;
        if (g_mp_active) {
            /* Keep FrontEndScene disabled while MP match is starting/active so Com_FrontEndScene_Frame
             * cannot shut down our MP server and re-launch mp_frontend_mgl. */
            if (!IsBadWritePtr((void *)(uintptr_t)IMG(0xc115e60ull), 4) && ld32(IMG(0xc115e60ull)) != 0)
                st32(IMG(0xc115e60ull), 0);
            uint64_t fep = ld64(IMG(0x54d9b10ull));
            if (fep && !IsBadWritePtr((void *)(uintptr_t)fep, 1) && ld8(fep) != 0)
                st8(fep, 0);
        }
        g_room_stopped = 0;
        if (!g_pending_match) return 0;
        /* Wait until Frontend server thread finishes initial spawn and ticks SV_Frame cleanly,
         * preventing 0x3a5462c from racing against a mid-spawn Server thread. */
        if (g_frontend_room && g_frontend_sv_frames < 5) return 0;
        g_pending_match = 0;
        g_frontend_room = 0;
        g_mp_active = 1;
        g_human_entered = 0;
        g_start_released = 0;
        g_server_to_client = 0;
        g_world_byte = 0;
        g_slot_copied = 0;
        g_seen_cl_state4 = 0;
        g_gamestate_armed = 0;
        g_gamestate_client = 0;
        g_ui_restart_armed = 0;
        g_ui_restarted = 0;
        g_class_sent = 0;
        g_cl_state8_ms = 0;
        g_bot_stage = 0;
        g_ph_done = 0;
        g_ai_done = 0;
        g_enemy_assigned = 0;
        g_party_applied = 0;
        g_prime_used = 0;
        g_connect_steer_on = 1;

        Ctx sv = *c;
        if (g_from_room && !g_room_stopped) {
            /* Match pipeline.js line 385 exactly: pause ECS world update counter (*0xbeb07f4=0), then run
             * prep1(0)=0x134754c, prep2()=0x3a545c0, prep3()=0x218fbd4, worldUnload(1)=0x138462c BEFORE
             * disabling FrontEndScene or mutating mode/map/gametype (calling 0x3aadd40 before worldUnload
             * frees frontend physics memory while Havok broadphase still references it!). */
            static const char kShutdownMsg[] = "";
            st32(IMG(0xbeb07f4ull), 0);
            c->x[0] = 0; c->x[30] = 0; rt_call(c, IMG(0x134754cull));
            c->x[0] = (uint64_t)(uintptr_t)kShutdownMsg; c->x[30] = 0;
            rt_call(c, IMG(0x3a5462cull)); /* full Com/SV shutdown: clears sv_running & frees 1-slot FrontEnd server */
            c->x[30] = 0; rt_call(c, IMG(0x218fbd4ull));
            c->x[0] = 1; c->x[30] = 0; rt_call(c, IMG(0x138462cull));
            g_room_stopped = 1;
            fprintf(stderr, "[452-room] room server stopped cleanly for match switch\n");
            fflush(stderr);
        }
        /* Disable FrontEndScene state machine AFTER room teardown so it cannot re-launch mp_frontend_mgl. */
        if (!IsBadWritePtr((void *)(uintptr_t)IMG(0xc115e60ull), 4)) st32(IMG(0xc115e60ull), 0);
        {
            uint64_t fep = ld64(IMG(0x54d9b10ull));
            if (fep && !IsBadWritePtr((void *)(uintptr_t)fep, 1)) st8(fep, 0);
        }
        *c = sv;

        /* Set map dvar & sv_wait */
        char *mcopy = (char *)rt_galloc(strlen(g_req_map) + 1, 8);
        strcpy(mcopy, g_req_map);
        uint64_t mpp = ld64(IMG(0x54be5e8ull));
        if (mpp && !IsBadReadPtr((void *)(uintptr_t)mpp, 8)) {
            uint64_t mdv = ld64(mpp);
            if (mdv && !IsBadWritePtr((void *)(uintptr_t)(mdv + 0x28), 8))
                st64(mdv + 0x28, (uint64_t)(uintptr_t)mcopy);
        }
        uint64_t svw = ld64(IMG(0x600f968ull));
        if (svw && !IsBadWritePtr((void *)(uintptr_t)(svw + 0x28), 4)) st32(svw + 0x28, 60000);

        /* Force MP mode index 11 and clear gametype cache */
        st8(IMG(0xc115ea8ull), 11);
        st8(IMG(0xc115eb0ull), 11);
        st64(IMG(0xc115e88ull), 0);

        /* Ensure recipe buffer at 0x6ba3db0+0x30 is non-null before 0x1e51c3c (avoids memcpy(NULL)) */
        if (ld64(IMG(0x6ba3db0ull) + 0x30) == 0) {
            void *rbuf = rt_galloc(0x8000, 16);
            memset(rbuf, 0, 0x8000);
            st64(IMG(0x6ba3db0ull) + 0x30, (uint64_t)(uintptr_t)rbuf);
            fprintf(stderr, "[452-match] allocated fallback recipe buffer %p for 0x6ba3db0+0x30\n", rbuf);
            fflush(stderr);
        }

        c->x[0] = g_req_mode_hash; c->x[30] = 0;
        rt_call(c, IMG(0x1e51c3cull));
        g_flow_active = 1;

        /* Call original session manager */
        *c = sv;
        g_in_hook_fn = 1;
        rt_call(c, IMG(0x1617e74ull));
        g_in_hook_fn = 0;
        uint64_t ret = c->x[0];

        /* Re-force MP mode index 11 */
        st8(IMG(0xc115ea8ull), 11);
        st8(IMG(0xc115eb0ull), 11);

        if (!g_room_stopped) {
            c->x[0] = 0; c->x[30] = 0; rt_call(c, IMG(0x134754cull));
            c->x[30] = 0; rt_call(c, IMG(0x3a545c0ull));
            c->x[30] = 0; rt_call(c, IMG(0x218fbd4ull));
            c->x[0] = 1; c->x[30] = 0; rt_call(c, IMG(0x138462cull));
        }
        /* Now that Server thread is stopped, cleanly tear down Frontend XAsset(0x22) table at 0x7585bb0
         * before 0x1621ab0 unloads Frontend fastfiles (avoids stale pointer deref in 0x27bace4). */
        {
            uint64_t a22 = ld64(IMG(0x7585bb0ull));
            if (a22) {
                int ok = !IsBadReadPtr((void *)(uintptr_t)a22, 0x20);
                if (ok) {
                    uint32_t cnt = ld32(a22 + 0x10);
                    uint64_t arr = ld64(a22 + 0x18);
                    if (cnt > 0 && (!arr || arr >= 0x0001000000000000ull || IsBadReadPtr((void *)(uintptr_t)arr, 16)))
                        ok = 0;
                }
                if (ok) {
                    c->x[30] = 0;
                    rt_call(c, IMG(0x27bace4ull));
                }
                st64(IMG(0x7585bb0ull), 0);
            }
        }
        fprintf(stderr, "[452-match] calling host start 0x1621ab0 for %s\n", g_req_map);
        fflush(stderr);
        c->x[30] = 0;
        rt_call(c, IMG(0x1621ab0ull));
        *c = sv;
        c->x[0] = ret;
        return 1;
    }
    case 0x15d8a74ull: { /* Party data buffers */
        if (g_flow_active) wzm452_bind_local_profile(c);
        return 0;
    }
    case 0x1b2fee8ull: { /* Force loopback flag */
        if (g_flow_active) c->x[2] |= 2ull;
        return 0;
    }
    case 0x3ba1708ull: { /* Track strt* text packets */
        if (g_in_hook_fn || !g_flow_active) return 0;
        int is_strt = (c->x[2] && !IsBadReadPtr((void *)(uintptr_t)c->x[2], 4) &&
                       !strncmp((const char *)(uintptr_t)c->x[2], "strt", 4));
        if (!is_strt) return 0;
        g_route_strt = 1;
        g_in_hook_fn = 1;
        rt_call(c, IMG(0x3ba1708ull));
        g_in_hook_fn = 0;
        g_route_strt = 0;
        return 1;
    }
    case 0x3badfa0ull: { /* Loopback packet route rewrite */
        if (!g_flow_active) return 0;
        uint64_t addr = c->x[0] + 0x10;
        if (IsBadWritePtr((void *)(uintptr_t)addr, 12)) return 0;
        int from_oob      = (lr == 0x3ba1884ull);
        int from_reliable = (lr == 0x3ba1310ull);
        int from_reply    = (lr == 0x3ba1954ull);
        int from_text     = (g_route_strt && lr == 0x3ba17acull);
        int to_client     = (from_reliable && g_server_to_client && ld32(addr + 8) != 2);
        (void)from_oob;
        if (ld8(addr + 6) != 3 && !to_client) return 0;
        if (!from_reply && !from_text && !to_client && ld32(addr + 8) != 2) return 0;
        if (from_reply && ld32(addr + 8) != 0) return 0;
        if (from_text  && ld32(addr + 8) >  2) return 0;
        if (to_client) st32(addr + 8, 0);
        st8(addr + 6, 1);
        return 0;
    }
    case 0x3b8d19cull: { /* OOB token capture from 0x3cefc4c */
        if (g_in_hook_fn || !g_flow_active || lr != 0x3cefc4cull) return 0;
        uint64_t out = c->x[1];
        g_in_hook_fn = 1;
        rt_call(c, IMG(0x3b8d19cull));
        g_in_hook_fn = 0;
        if (out && !IsBadReadPtr((void *)(uintptr_t)out, 1)) {
            const char *s = (const char *)(uintptr_t)out;
            size_t i = 0;
            while (s[i] && s[i] != '\n' && s[i] != '\r' && s[i] != ' ' && s[i] != '\t' && i + 1 < sizeof g_oob_tok) {
                g_oob_tok[i] = s[i]; i++;
            }
            g_oob_tok[i] = 0;
            if (!strncmp(g_oob_tok, "strt_cmd", 8)) strcpy(g_oob_tok, "strt_cmd");
        }
        return 1;
    }
    case 0x375afccull: { /* Flow predicate -> 1 */
        if (g_in_hook_fn || !g_flow_active) return 0;
        g_in_hook_fn = 1; rt_call(c, IMG(0x375afccull)); g_in_hook_fn = 0;
        c->x[0] = 1;
        return 1;
    }
    case 0x1384370ull: { /* Skip early UI restart from 0x15c7bdc */
        if (g_in_hook_fn || !g_flow_active || g_natural_restart || lr != 0x15c7bdcull) return 0;
        g_in_hook_fn = 1; rt_call(c, IMG(0x1384370ull)); g_in_hook_fn = 0;
        c->x[0] = 0;
        return 1;
    }
    case 0x3cc9780ull: {
        if (g_flow_active) st8(c->sp + 8, 0);
        return 0;
    }
    case 0x2b0e1c4ull: {
        if (g_in_hook_fn) return 0;
        g_in_hook_fn = 1; rt_call(c, IMG(0x2b0e1c4ull)); g_in_hook_fn = 0;
        seed_omnvar_452();
        return 1;
    }
    case 0x138456cull: {
        seed_omnvar_452();
        return 0;
    }
    case 0x19a9930ull: { /* DB_FindXAssetHeader Lua cache fallback */
        if (g_in_hook_fn || !g_lua_cache_ready || (int)c->x[0] != 0x4b) return 0;
        uint64_t h = c->x[1];
        g_in_hook_fn = 1; rt_call(c, IMG(0x19a9930ull)); g_in_hook_fn = 0;
        if (c->x[0] == 0) {
            uint64_t cached = lookup_lua_cache(h);
            if (cached) c->x[0] = cached;
        }
        return 1;
    }
    case 0x2b0cdf4ull: { /* Missing omnvar lookup guard */
        if (g_in_hook_fn || !g_flow_active || lr != 0x341db50ull) return 0;
        uint64_t name_h = c->x[22];
        g_in_hook_fn = 1; rt_call(c, IMG(0x2b0cdf4ull)); g_in_hook_fn = 0;
        if (c->x[0] != 0) {
            Ctx sv = *c;
            c->x[0] = name_h; c->x[30] = 0;
            rt_call(c, IMG(0x2b0f170ull));
            int idx = (int)c->x[0];
            *c = sv;
            if (idx == -1) { c->x[0] = 0; g_omnvar_missing_thr = 1; }
        }
        return 1;
    }
    case 0x341db10ull: {
        if (g_in_hook_fn || !g_flow_active) return 0;
        uint64_t L = c->x[0];
        g_omnvar_missing_thr = 0;
        g_in_hook_fn = 1; rt_call(c, IMG(0x341db10ull)); g_in_hook_fn = 0;
        if (g_omnvar_missing_thr && c->x[0] == 0) {
            g_omnvar_missing_thr = 0;
            Ctx sv = *c;
            c->x[0] = L; c->x[1] = 0; c->x[30] = 0;
            rt_call(c, IMG(0x44844a0ull));
            *c = sv;
            c->x[0] = 1;
        }
        return 1;
    }
    case 0x341dd78ull: {
        if (g_in_hook_fn || !g_flow_active) return 0;
        uint64_t L = c->x[0];
        g_in_hook_fn = 1; rt_call(c, IMG(0x341dd78ull)); g_in_hook_fn = 0;
        if (c->x[0] == 1 && g_omnvar_missing_thr) {
            g_omnvar_missing_thr = 0;
            Ctx sv = *c;
            c->x[0] = L; c->x[1] = 1; c->x[30] = 0;
            rt_call(c, IMG(0x448487cull));
            *c = sv;
        }
        return 1;
    }
    /* Connect / OOB return overrides */
    case 0x3ba1518ull: if (!g_in_hook_fn && g_flow_active && lr == 0x3ccd738ull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=(g_in_ai_create || g_in_bot_add) ? 1 : 0; return 1; } return 0;
    case 0x3f02e0cull: if (!g_in_hook_fn && g_flow_active && (lr == 0x3ccf028ull || ((g_in_ai_create || g_in_bot_add) && lr == 0x3ccd198ull))) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=1; return 1; } return 0;
    case 0x3ba22a4ull: if (!g_in_hook_fn && g_flow_active && lr == 0x3ccd860ull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=1; return 1; } return 0;
    case 0x3f0a088ull: if (!g_in_hook_fn && g_flow_active && lr == 0x3ccebbcull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=0; return 1; } return 0;
    case 0x3a566d4ull: if (!g_in_hook_fn && g_flow_active && lr == 0x3cf0908ull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=1; return 1; } return 0;
    case 0x3a5670cull: if (!g_in_hook_fn && g_flow_active && lr == 0x3cf0910ull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=0; return 1; } return 0;
    case 0x3ba2388ull: if (!g_in_hook_fn && g_flow_active && g_start_released) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; if ((c->x[0]&1)==0) c->x[0]=1; return 1; } return 0;
    case 0x369a4b0ull: if (!g_in_hook_fn && g_flow_active && g_start_released && lr == 0x36a14acull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; if ((c->x[0]&1)==0) c->x[0]=1; return 1; } return 0;
    case 0x15d9fb8ull: if (g_flow_active && lr == 0x15daf9cull) return 1; return 0;
    case 0x3ba1478ull: {
        if (g_flow_active && !g_slot_copied && lr == 0x3cce510ull) {
            g_slot_copied = 1;
            uint64_t slot = c->x[1] - 0x88;
            if (!IsBadWritePtr((void *)(uintptr_t)(slot + 0x88), 0x30) && !IsBadReadPtr((void *)(uintptr_t)c->x[0], 16)) {
                memcpy((void *)(uintptr_t)(slot + 0x88), (const void *)(uintptr_t)c->x[0], 16);
                st32(slot + 0x98, (uint32_t)c->x[21]);
                st8(slot + 0xa0, 0);
                uint64_t src = c->x[29] - 0x710 + 0x78;
                if (!IsBadReadPtr((void *)(uintptr_t)src, 0x15))
                    memcpy((void *)(uintptr_t)(slot + 0xa1), (const void *)(uintptr_t)src, 0x15);
            }
        }
        return 0;
    }
    case 0x3cf10e0ull: { /* SV_Frame: one-shot gamestate + server-thread AI bot queue */
        if (g_frontend_room) g_frontend_sv_frames++;
        if (g_gamestate_armed && g_gamestate_client) {
            g_gamestate_armed = 0;
            uint64_t cl = g_gamestate_client;
            Ctx sv = *c;
            c->x[30] = 0; rt_call(c, IMG(0x3d160c0ull));
            c->x[0] = cl; c->x[30] = 0; rt_call(c, IMG(0x3cd53bcull));
            *c = sv;
            fprintf(stderr, "[452-match] sent one-shot gamestate to client %#llx\n", (unsigned long long)cl);
            fflush(stderr);
        }
        if (g_human_entered && !g_frontend_room && !g_ui_restarted && g_enter_world_ms > 0 && now_ms_452() - g_enter_world_ms >= 6000.0) {
            g_ui_restart_armed = 1;
        }
        tick_bots_on_sv_frame(c);
        return 0;
    }
    case 0x3cd0a00ull: { /* clientEnterWorld */
        uint64_t cl = c->x[0];
        if (g_flow_active && cl && !IsBadWritePtr((void *)(uintptr_t)(cl + 0x280), 4)) {
            uint8_t gate = ld8(cl + 0x280);
            if (!g_human_entered) {
                g_human_entered = 1;
                g_connect_steer_on = 0;
                g_enter_world_ms = now_ms_452();
                fprintf(stderr, "[452-%s] clientEnterWorld! client=%#llx gate=%u (cl_state0=%u)\n",
                        g_frontend_room ? "room" : "match",
                        (unsigned long long)cl, gate, wzm452_client0_state());
                fflush(stderr);
                if (!g_frontend_room) {
                    /* Fix party member slot state/team */
                    uint64_t p0 = ld64(IMG(0x54cafb0ull));
                    uint64_t base0 = (p0 && !IsBadReadPtr((void *)(uintptr_t)p0, 8)) ? ld64(p0) : 0;
                    if (base0 && cl >= base0 && ((cl - base0) % 0x8fad8ull) == 0) {
                        uint64_t idx = (cl - base0) / 0x8fad8ull;
                        uint64_t pm = ld64(IMG(0x613a4f0ull) + 0x20f8);
                        if (idx < 18 && pm && !IsBadWritePtr((void *)(uintptr_t)(pm + idx * 0x240), 0x240)) {
                            uint64_t m = pm + idx * 0x240;
                            if (ld64(m + 0x1f8) != 0) {
                                if (ld8(m + 0x1f2) != 4 || ld32(m + 0x1e0) == 0) st8(m + 0x1f2, 4);
                                if (ld32(m + 0x1e0) == 0) st32(m + 0x1e0, 2);
                            }
                        }
                    }
                }
            }
            if (gate == 7) st8(cl + 0x280, 2);
        }
        return 0;
    }
    case 0x3cd7598ull: { /* Team assignment hook from 0x298f8bc */
        if (g_in_hook_fn || !g_flow_active || lr != 0x298f8bcull) return 0;
        uint32_t cnum = (uint32_t)c->x[0];
        g_in_hook_fn = 1; rt_call(c, IMG(0x3cd7598ull)); g_in_hook_fn = 0;
        if (c->x[0] == 0) {
            uint64_t want = 2;
            if (cnum != 0) {
                uint64_t arr = ld64(IMG(0x54cafb0ull));
                uint64_t cl = (arr && !IsBadReadPtr((void *)(uintptr_t)(arr + (uint64_t)cnum * 8), 8)) ? ld64(arr + (uint64_t)cnum * 8) : 0;
                uint32_t marker = (cl && !IsBadReadPtr((void *)(uintptr_t)(cl + 0xb668), 4)) ? ld32(cl + 0xb668) : 0;
                if (marker == 2) {
                    if (g_enemy_assigned < g_req_enemies) { g_enemy_assigned++; want = 1; }
                    else want = 2;
                } else {
                    want = 1;
                }
            }
            c->x[0] = want;
        }
        return 1;
    }
    case 0x3b9eab4ull: if (c->x[0] == 0) { c->x[0] = 0; return 1; } return 0;
    case 0x3baa1c4ull: {
        if (g_in_hook_fn || !g_flow_active) return 0;
        g_in_hook_fn = 1; rt_call(c, IMG(0x3baa1c4ull)); g_in_hook_fn = 0;
        if (c->x[0] < 0x10000000ull || (c->x[0] & 7)) c->x[0] = 0;
        return 1;
    }
    case 0x3ccc9b0ull: {
        if ((g_in_bot_add || g_in_ai_create) && c->x[0] && !IsBadWritePtr((void *)(uintptr_t)c->x[0], 8)) {
            if (ld32(c->x[0]) == 0) {
                static const uint8_t pat[6] = { 0x00, 0xff, 0x00, 0xff, 0x00, 0x00 };
                memcpy((void *)(uintptr_t)c->x[0], pat, 6);
            }
            st8(c->x[0] + 6, 1);
        }
        return 0;
    }
    case 0x3cd9fc4ull: {
        if (g_in_hook_fn || !g_in_bot_add) return 0;
        g_in_hook_fn = 1; rt_call(c, IMG(0x3cd9fc4ull)); g_in_hook_fn = 0;
        uint64_t cl = c->x[0];
        if (cl && !IsBadWritePtr((void *)(uintptr_t)(cl + 0xb668), 4)) st32(cl + 0xb668, 1);
        return 1;
    }
    case 0x2678d48ull: /* SV_BotSystem_Frame null guard during room -> match switch */
    case 0x2679648ull: {
        if (ld64(IMG(0x74a93e0ull)) == 0) return 1;
        return 0;
    }
    case 0x5043c68ull: { /* hkReferencedObject::removeReference guard for unloaded frontend Havok shapes */
        if (g_from_room && (!c->x[0] || IsBadReadPtr((void *)(uintptr_t)c->x[0], 0x18))) return 1;
        return 0;
    }
    case 0x4058628ull: { /* Null guard after suppressed DEV ERROR 0xAA561EA1 */
        if (c->x[0] == 0) return 1;
        return 0;
    }
    case 0x3a55cc4ull: { /* Com_Error(code, fmt, ...): log exact error & backtrace */
        if (lr == 0x13baac0ull && (uint32_t)c->x[2] == 0xaa561ea1u) {
            static int n_aa;
            if (n_aa++ < 5) { fprintf(stderr, "[452-room] suppressed missing-asset DEV ERROR 0xAA561EA1 (#%d)\n", n_aa); fflush(stderr); }
            return 1;
        }
        const char *fmt = (c->x[1] && !IsBadReadPtr((void *)(uintptr_t)c->x[1], 1)) ? (const char *)(uintptr_t)c->x[1] : "<null>";
        fprintf(stderr, "[452-err] Com_Error(code=%u, lr=0x%llx, x2=0x%llx, x3=0x%llx) fmt=\"%.240s\"\n",
                (unsigned)c->x[0], (unsigned long long)lr, (unsigned long long)c->x[2], (unsigned long long)c->x[3], fmt);
        fprintf(stderr, "[452-err] bt:");
        uint64_t fp = c->x[29];
        for (int i = 0; i < 12 && fp && !(fp & 7) && !IsBadReadPtr((void *)(uintptr_t)fp, 16); i++) {
            uint64_t prev = ld64(fp), ret = ld64(fp + 8);
            if (ret >= rt_img_base && ret - rt_img_base < 0x10000000ull)
                fprintf(stderr, " <- 0x%llx", (unsigned long long)(ret - rt_img_base));
            else
                fprintf(stderr, " <- %#llx", (unsigned long long)ret);
            if (prev <= fp || prev - fp > 0x100000) break;
            fp = prev;
        }
        fprintf(stderr, "\n"); fflush(stderr);
        return 0;
    }
    case 0x3d025e8ull: { /* Guard null [*(IMG+0x54be710)+8] during room->match teardown */
        uint64_t p = ld64(IMG(0x54be710ull));
        if (!p || IsBadReadPtr((void *)(uintptr_t)p, 16) || ld64(p + 8) == 0) {
            c->x[0] = 1;
            return 1;
        }
        return 0;
    }
    /* Camera & live graphics */
    case 0x1f6e840ull: { /* 3rd-person camera predicate */
        if (g_in_hook_fn || !g_cam3p_enabled) return 0;
        int is_local = (g_local_player_state != 0 && c->x[1] == g_local_player_state &&
                        (now_ms_452() - g_local_ps_ms) < 6000.0);
        g_in_hook_fn = 1; rt_call(c, IMG(0x1f6e840ull)); g_in_hook_fn = 0;
        if (is_local && (c->x[0] & 1) == 0) c->x[0] = 1;
        return 1;
    }
    case 0x2ef61f8ull: { /* Resolution preset clamp: return immediately to preserve PC Native preset */
        return 1;
    }
    case 0x2eaf78cull: { /* Fixed Native scene size */
        uint32_t w = (uint32_t)c->x[0], h = (uint32_t)c->x[1];
        uint64_t a5 = c->x[5];
        uint32_t lvl = (uint32_t)c->x[6];
        if (w >= 1200 && h >= 600 && w > h && lvl <= 15 && a5 && !IsBadReadPtr((void *)(uintptr_t)(a5 + 0x1c), 4) && (ld32(a5 + 0x1c) & 1)) {
            c->x[6] = 0;
        }
        return 0;
    }
    /* Frame-rate target setter (4.5.2 equiv of 3.10 0x209f6f0, caller 0x3a5b340, target int 0x56268c8) */
    case 0x13d1de4ull: {
        if (c->x[30] != IMG(0x3a5b340ull)) return 0;
        extern int rt_gfx_fps_limit(void);
        int v = rt_gfx_fps_limit();
        if (v == 0) v = 120; /* Default to smooth 120 FPS target instead of mobile 30 FPS menu cap */
        static int last_game = -1, last_set = -1;
        int game = (int)(int32_t)ld32(IMG(0x56268c8ull));
        if (game != last_game || v != last_set) {
            fprintf(stderr, "[452-gfx] frame-rate target: game %d -> %d\n", game, v);
            fflush(stderr);
            last_game = game;
            last_set = v;
        }
        st32(IMG(0x56268c8ull), (uint32_t)v);
        c->x[19] = (uint32_t)v;
        return 0;
    }
    /* SwappyVk doQueuePresent bypass: present directly via mpfnQueuePresentKHR (x0+0x370) */
    case 0x52ca4d0ull:
    case 0x52ca930ull: {
        extern int rt_setting_int(const char *, const char *, int);
        static int sw_checked = 0, sw_keep = 0;
        if (!sw_checked) {
            const char *e = getenv("WZM_SWAPPY");
            sw_keep = e ? !strcmp(e, "1") : (rt_setting_int("graphics", "frame_pacing", 0) == 1);
            sw_checked = 1;
            fprintf(stderr, "[452-gfx] present: %s\n", sw_keep ? "through Swappy" : "direct (Swappy frame pacing bypassed)");
            fflush(stderr);
        }
        if (sw_keep) return 0;
        uint64_t self = c->x[0];
        if (!self || IsBadReadPtr((void *)(uintptr_t)(self + 0x370), 8)) return 0;
        uint64_t fn = ld64(self + 0x370);
        if (!fn) return 0;
        uint64_t queue = c->x[1], pinfo = c->x[3], save_lr = c->x[30];
        c->x[0] = queue;
        c->x[1] = pinfo;
        rt_call(c, fn);
        c->x[30] = save_lr;
        return 1;
    }
    /* Direct 1:1 mouse aim (4.5.2 equiv of 3.10 0x20e2924): the game's gamepad view-angle update. */
    case 0x15cd90cull: {
        static __thread int inside_aim = 0;
        if (inside_aim) return 0;
        int client = (int)(int32_t)c->x[0];
        uint64_t cl = client_active_452(client);
        uint32_t key0 = cl ? ld32(cl + 0x138d0) : 0;
        inside_aim = 1;
        uint64_t sv[31];
        memcpy(sv, c->x, sizeof sv);
        uint64_t save_lr = c->x[30];
        rt_call(c, IMG(0x15cd90cull));
        memcpy(c->x + 19, sv + 19, (29 - 19) * sizeof(uint64_t));
        c->x[30] = save_lr;
        inside_aim = 0;
        extern void rt_kbm_look_seen(void);
        extern int rt_kbm_look_take(float *dpitch, float *dyaw);
        rt_kbm_look_seen();
        /* The game resolves "[{+frag}]" prompts once per text, so when keyboard + mouse <-> controller changes, resolve
         * them again (0x337ea60, as the game's input-type change 0x337e5cc does, under the same phase flag). */
        extern int rt_kbm_prompt_state(void);
        static int prompt_keys;
        int keys = rt_kbm_prompt_state();
        if (client == 0 && keys != prompt_keys) {
            prompt_keys = keys;
            uint64_t phase = IMG(0x5f99138ull);
            uint32_t ph0 = ld32(phase);
            uint64_t regs[31];
            memcpy(regs, c->x, sizeof regs);
            if (ph0 > 1) st32(phase, 1);
            c->x[0] = 0;
            c->x[30] = 0;
            rt_call(c, IMG(0x337ea60ull));
            if (ph0 > 1) st32(phase, 2);
            memcpy(c->x, regs, sizeof regs);
            fprintf(stderr, "[452-kbm] prompts now show %s\n", keys ? "keyboard + mouse keys" : "controller buttons");
            fflush(stderr);
        }
        float dp = 0, dy = 0;
        if (!rt_kbm_look_take(&dp, &dy) || !cl || (!dp && !dy)) return 1;
        if (ld32(cl + 0x138d0) == key0 && ld32(cl + 0x13904) != 0) return 1; /* game skipped update (view frozen) */
        add_view_angles_452(cl, dp, dy);
        static int aim_log = 0;
        if (aim_log < 5) {
            aim_log++;
            fprintf(stderr, "[452-aim] direct 1:1 mouse aim active (pitch %+.3f, yaw %+.3f deg, client %d)\n", dp, dy, client);
            fflush(stderr);
        }
        return 1;
    }
    /* Gamepad move(client, cmd, ...) (4.5.2 equiv of 3.10 0x207f910): once per user command on the main thread, before
     * the command takes the view angles. [input] mouse_aim = native adds the mouse movement to them here. */
    case 0x137688cull: {
        extern int rt_kbm_gyro_take(float *pitch, float *yaw);
        int client = (int)(int32_t)c->x[0];
        static int seen;
        if (!seen) {
            seen = 1;
            fprintf(stderr, "[452-pad] gamepad move hook active (client %d)\n", client);
            fflush(stderr);
        }
        float dp = 0, dy = 0;
        if (!rt_kbm_gyro_take(&dp, &dy) || (!dp && !dy)) return 0;
        uint64_t cl = client_active_452(client);
        if (!cl) return 0;
        add_view_angles_452(cl, dp, dy);
        static int native_log = 0;
        if (native_log < 3) {
            native_log++;
            fprintf(stderr, "[452-pad] native mouse aim added to the view angles (pitch %+.3f, yaw %+.3f deg)\n", dp, dy);
            fflush(stderr);
        }
        return 0;
    }
    /* Native look delta / gyro input source (4.5.2 equiv of 3.10 0x28926d0) */
    case 0x15b6ab8ull: {
        extern int rt_kbm_gyro_take(float *pitch, float *yaw);
        float p = 0, y = 0;
        if (!rt_kbm_gyro_take(&p, &y)) return 0;
        *(float *)(uintptr_t)c->x[0] = p;
        *(float *)(uintptr_t)c->x[1] = y;
        c->x[0] = 1;
        return 1;
    }
    /* KBM HUD key prompt text (4.5.2 equiv of 3.10 0x1f6e05c) */
    case 0x3abc700ull: {
        extern const char *rt_kbm_prompt_text(int keynum);
        const char *t = rt_kbm_prompt_text((int)(c->x[1] & 0xff));
        if (!t) return 0;
        c->x[0] = (uint64_t)(uintptr_t)t;
        return 1;
    }
    /* Engine event set / wait (4.5.2 equiv of 3.10 0x1709d34 / 0x1709fa0) */
    case 0x3ed2c04ull: {
        extern void rt_guest_event_set(uint64_t ev);
        static int on = -1;
        if (on < 0) { const char *e = getenv("WZM_EVENT_SIGNAL"); on = !(e && !strcmp(e, "0")); }
        if (!on) return 0;
        rt_guest_event_set(c->x[0]);
        return 1;
    }
    case 0x3ed2ea4ull: {
        extern void rt_guest_event_wait(Ctx *c, uint64_t ev);
        extern int rt_event_spin, rt_event_signal_one;
        extern int rt_setting_int(const char *, const char *, int);
        static int on = -1;
        if (on < 0) {
            const char *e = getenv("WZM_EVENT_SIGNAL");
            on = !(e && !strcmp(e, "0"));
            rt_event_spin = rt_setting_int("perf", "event_spin", 1000);
            rt_event_signal_one = rt_setting_int("perf", "event_signal_one", 0);
        }
        if (!on) return 0;
        rt_guest_event_wait(c, c->x[0]);
        return 1;
    }
    default:
        return 0;
    }
}

/* ---------------- Mid-function instruction hooks (--insn-hooks) ---------------- */
int rt_insn_hook(Ctx *c, int mod, uint64_t off) {
    if (mod != 0) return 0;

    if (off == 0x4d597a0ull) {
        /* Havok LtRemoveBodies: when tearing down mp_frontend_mgl into a match, the frontend fastfile
         * containing hknpShape* (x0) may already be unmapped. Clear body->m_shape so removeReference
         * skips it cleanly, then skip the shape vtable query. */
        if (!c->x[0] || IsBadReadPtr((void *)(uintptr_t)c->x[0], 0x20)) {
            static int n_guard;
            if (n_guard++ < 3) {
                fprintf(stderr, "[452-room] guarded unmapped Havok shape %#llx in LtRemoveBodies\n", (unsigned long long)c->x[0]);
                fflush(stderr);
            }
            uint64_t body = c->x[28] + c->x[19] * c->x[25];
            if (!IsBadWritePtr((void *)(uintptr_t)(body + 0x78), 8)) st64(body + 0x78, 0);
            c->x[0] = 0;
            c->x[9] = 0;
            return 2;
        }
        return 0;
    }
    if (off == 0x4d597acull) {
        if (c->x[0] == 0) return 2;
        return 0;
    }
    if (off == 0x3a5b33cull) {
        /* Frame-rate target override (4.5.2 equiv of 3.10 0x1449cec, target int 0x56268c8) */
        extern int rt_gfx_fps_limit(void);
        int v = rt_gfx_fps_limit();
        if (v == 0) v = 120; /* Unlock mobile 30 FPS menu cap to smooth 120 FPS (VSync clamps to display Hz) */
        static int last_game = -1, last_set = -1;
        int game = (int)(int32_t)ld32(IMG(0x56268c8ull));
        if (game != last_game || v != last_set) {
            fprintf(stderr, "[452-gfx] frame-rate target: game %d -> %d\n", game, v);
            fflush(stderr);
            last_game = game;
            last_set = v;
        }
        st32(IMG(0x56268c8ull), (uint32_t)v);
        c->x[19] = (uint32_t)v;
        return 0;
    }
    if (off == 0x2326aacull) {
        if (c->x[24]) { g_local_player_state = c->x[24]; g_local_ps_ms = now_ms_452(); }
        return 0;
    }
    if (off == 0x362c03cull) {
        if ((int32_t)c->x[0] == -1) c->x[0] = 0;
        return 0;
    }
    if (off == 0x3a564bcull || off == 0x3a5666cull) {
        if (g_ui_restart_armed && !g_ui_restarted) {
            g_ui_restart_armed = 0;
            g_ui_restarted = 1;
            Ctx sv = *c;
            c->x[30] = 0; rt_call(c, IMG(0x1384ee4ull));
            c->x[30] = 0; rt_call(c, IMG(0x138456cull));
            *c = sv;
            fprintf(stderr, "[452-match] triggered post-enter UI restart\n");
            fflush(stderr);
        }
        return 0;
    }

    if (!g_flow_active) return 0;

    switch (off) {
    case 0x337f800ull:
        if (c->x[0] == 0) return 2; /* skip bl 0x333af54 on null entity */
        return 0;
    case 0x3cefcfcull:
        if (g_oob_tok[0] && (!strcmp(g_oob_tok, "getchallenge") || !strcmp(g_oob_tok, "connect") ||
                             !strcmp(g_oob_tok, "stats") || !strcmp(g_oob_tok, "strt_cmd"))) {
            static char tok_copy[64];
            strcpy(tok_copy, g_oob_tok);
            g_oob_tok[0] = 0;
            c->x[8] = (uint64_t)(uintptr_t)tok_copy;
        }
        return 0;
    case 0x3ccca68ull:
        if ((g_connect_steer_on || g_in_ai_create || g_in_bot_add) && (c->x[26] & 0xff) == 0) c->x[26] = 1;
        return 0;
    case 0x3ccd18cull:
        if (g_connect_steer_on || g_in_ai_create || g_in_bot_add) c->x[26] = 0;
        return 0;
    case 0x3cce530ull:
        if (g_connect_steer_on) c->x[0] = 0;
        return 0;
    case 0x3ccee30ull:
        if (g_connect_steer_on && c->x[22] && !IsBadWritePtr((void *)(uintptr_t)(c->x[22] + 8), 1)) {
            st8(c->x[22] + 8, 5);
            g_gamestate_client = c->x[22];
        } else if ((g_in_ai_create || g_in_bot_add) && c->x[22] && !IsBadWritePtr((void *)(uintptr_t)(c->x[22] + 8), 1)) {
            st8(c->x[22] + 8, 5);
        }
        return 0;
    case 0x15e169cull:
        if (g_connect_steer_on && c->x[23] == 0xf) c->x[23] = 0;
        return 0;
    case 0x15d9f58ull:
        if (g_connect_steer_on) return 1; /* skip client reset */
        return 0;
    case 0x15e58ccull:
        if (g_connect_steer_on && c->x[9] == 3) c->x[9] = 5;
        return 0;
    case 0x15e58e0ull:
        if (g_connect_steer_on && c->x[8] && !IsBadWritePtr((void *)(uintptr_t)(c->x[8] + 8), 4)) {
            st32(c->x[8] + 8, 5);
            return 2; /* skip original store */
        }
        return 0;
    case 0x15e1100ull: {
        uint64_t idx = c->x[0];
        if (g_connect_steer_on && idx <= 8) {
            uint64_t base = ld64(IMG(0x54bb7e8ull));
            if (base && !IsBadWritePtr((void *)(uintptr_t)(base + idx * 0x1ec + 8), 4)) {
                uint32_t st = ld32(base + idx * 0x1ec + 8);
                if (st == 4) g_seen_cl_state4 = 1;
                else if (g_seen_cl_state4 && st == 3) st32(base + idx * 0x1ec + 8, 5);
            }
        }
        return 0;
    }
    case 0x3ccf884ull: {
        uint8_t b = (uint8_t)(c->x[20] & 0xff);
        if ((b == 5 || b == 7) && (!g_start_released || g_world_byte)) c->x[20] = 0;
        else if (g_connect_steer_on && b >= 5) c->x[20] = 0;
        return 0;
    }
    case 0x3ccf91cull:
        if (g_start_released && !g_world_byte) { c->x[8] = 7; g_world_byte = 1; }
        return 0;
    case 0x3d0cf84ull:
        if (g_start_released && !g_gamestate_armed && c->x[20] && !IsBadReadPtr((void *)(uintptr_t)(c->x[20] + 8), 1)) {
            uint8_t st = ld8(c->x[20] + 8);
            if ((st == 1 || st == 5 || st == 7) && (c->x[8] & 0xff) == 0) c->x[8] = 1;
        }
        return 0;
    case 0x3cd0c14ull:
        if (g_start_released && !g_gamestate_armed && (c->x[8] & 0xff) != 0) c->x[8] = 0;
        return 0;
    case 0x15da2d8ull: {
        uint32_t cs0 = wzm452_client0_state();
        if (cs0 == 5 && c->x[21] && !IsBadReadPtr((void *)(uintptr_t)c->x[21], 9) &&
            !strncmp((const char *)(uintptr_t)c->x[21], "strt_resp", 9)) {
            c->x[21] = (uint64_t)(uintptr_t)g_strt_resp_str;
        } else if (cs0 == 2) {
            c->x[21] = (uint64_t)(uintptr_t)g_conn_resp_str;
        }
        return 0;
    }
    case 0x15da794ull:
        g_start_released = 1;
        g_server_to_client = 1;
        if (g_gamestate_client) g_gamestate_armed = 1;
        fprintf(stderr, "[452-match] strt_resp accepted -> armed gamestate for %#llx\n", (unsigned long long)g_gamestate_client);
        fflush(stderr);
        return 0;
    default:
        return 0;
    }
}
