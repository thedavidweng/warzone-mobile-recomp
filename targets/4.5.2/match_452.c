/* targets/4.5.2/match_452.c — Offline local match hosting, loopback routing, AI bot manager,
 * third-person camera, and live graphics dvar controls for Warzone Mobile 4.5.2 (build 22729281). */
#include "rt.h"
#include "symbols_452.h"
#include "rt_event.h"
#ifndef _WIN32
#include "linux_compat.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#else
#include <winsock2.h>
#include <ws2tcpip.h>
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

/* Mode-10 (br_mgl) gametype hashes from 0x3ab2464(0) in 4.5.2 build 22729281 */
static const Mode452 g_br_modes_452[] = {
    { "vanilla",        0x5a3ad5c06d772821ull },
    { "resurgence",     0x7bdf4bf3e5ef9db9ull },
    { "br_resurgence",  0x7bdf4bf3e5ef9db9ull },
    { "mini",           0x6c8d74fb673c175bull },
    { "plunder",        0x76ad7728191875fcull },
    { "rumble",         0x71c2aa214447f821ull },
    { "rumble_mgl",     0x71c2aa214447f821ull },
    { "buyback",        0x37cca344bd7e75feull },
    { "arcade",         0x0ee0b2e057fc2f8cull },
    { "arms_race",      0x1441279747f337b7ull },
};

static volatile int g_flow_active;
static volatile int g_frontend_room;
static volatile uint32_t g_frontend_sv_frames;
static volatile int g_from_room;
static volatile int g_mp_active;
static volatile int g_room_stopped;
static volatile int g_pending_match;
static volatile int g_pending_lobby;
static volatile int g_lobby_clean_return;
static volatile int g_is_br;
static uint8_t g_req_mode_idx = 11; /* 11=mp_mgl (MP), 10=br_mgl (BR) */
static uint32_t g_saved_fe_flag = 1;
static uint8_t g_saved_fe_byte = 1;
static char g_req_map[64] = "mp_mgl_nuketown";
static char g_req_mode_id[32] = "tdm";
static uint64_t g_req_mode_hash = 0x3f9bd6e4038d651dull;
static int g_req_enemies = 5;
static int g_req_allies = 2;
static int g_req_diff = 2; /* 0=Recruit, 1=Regular, 2=Hardened, 3=Veteran */

static volatile int g_start_released;
static volatile int g_server_to_client;
static volatile int g_world_byte;
static volatile int g_human_entered;
static volatile int g_remote_human_entered;
static volatile int g_remote_party_present;
enum { LAN452_OFF = 0, LAN452_HOST = 1, LAN452_CLIENT = 2 };
static int g_lan_role;
static volatile int g_connect_steer_on;
static volatile int g_slot_copied;
static volatile int g_seen_cl_state4;
static volatile int g_gamestate_armed;
static volatile uint64_t g_gamestate_client;
static volatile int g_remote_gs_armed;
static volatile uint64_t g_remote_gs_client;
static volatile int g_ui_restart_armed;
static double g_enter_world_ms;
static volatile int g_ui_restarted;
static volatile int g_natural_restart;
static volatile int g_class_sent;
static double g_cl_state8_ms;
static int g_loadout_index = 0;

static __thread int g_route_strt;
static __thread int g_native_remote_oob;
static __thread uint64_t g_oob_buf;
static char g_oob_tok[64];
static char g_strt_resp_str[] = "strt_resp";
static char g_conn_resp_str[] = "connectResponse";
static char g_class_sel_str[] = "class_select";

static __thread int g_in_hook_fn;
static uint64_t g_global_ncs_header;
static uint8_t g_global_ncs_asset[0x28];
static int g_global_ncs_saved;
static void save_global_ncs_asset_452(void) {
    if (g_global_ncs_saved || !g_global_ncs_header ||
        IsBadReadPtr((void *)(uintptr_t)g_global_ncs_header, 0x28)) return;
    uint32_t count = ld32(g_global_ncs_header + 20);
    uint64_t table = ld64(g_global_ncs_header + 32);
    if (!count || count > 4096 || !table ||
        IsBadReadPtr((void *)(uintptr_t)table, (size_t)count * 8)) return;
    size_t bytes = 0;
    for (uint32_t i = 0; i < count; i++) {
        const char *s = (const char *)(uintptr_t)ld64(table + (uint64_t)i * 8);
        if (!s || IsBadReadPtr((void *)(uintptr_t)s, 1)) return;
        size_t len = strnlen(s, 1024);
        if (len == 1024) return;
        bytes += len + 1;
    }
    uint64_t *table_copy = malloc((size_t)count * 8);
    char *string_copy = malloc(bytes);
    if (!table_copy || !string_copy) { free(table_copy); free(string_copy); return; }
    size_t pos = 0;
    for (uint32_t i = 0; i < count; i++) {
        const char *s = (const char *)(uintptr_t)ld64(table + (uint64_t)i * 8);
        size_t len = strlen(s) + 1;
        table_copy[i] = (uint64_t)(uintptr_t)(string_copy + pos);
        memcpy(string_copy + pos, s, len);
        pos += len;
    }
    memcpy(g_global_ncs_asset, (const void *)(uintptr_t)g_global_ncs_header, 0x28);
    uint64_t table_addr = (uint64_t)(uintptr_t)table_copy;
    memcpy(g_global_ncs_asset + 32, &table_addr, 8);
    g_global_ncs_saved = 1;
    fprintf(stderr, "[452-lan] retained global_stream_cfwd NCS data (%u strings)\n", count);
    fflush(stderr);
}

static __thread int g_omnvar_missing_thr;
static __thread uint64_t g_null_ent_fallback;
static __thread int g_in_bot_add;
static __thread int g_in_ai_create;

static int is_br_mode_name(const char *mode_id) {
    if (!mode_id) return 0;
    if (!strcmp(mode_id, "br") || !strcmp(mode_id, "br_mgl") ||
        !strcmp(mode_id, "br_solo") || !strcmp(mode_id, "br_duos") ||
        !strcmp(mode_id, "br_trios") || !strcmp(mode_id, "br_quads"))
        return 1;
    for (size_t i = 0; i < sizeof(g_br_modes_452) / sizeof(g_br_modes_452[0]); i++) {
        if (!strcmp(g_br_modes_452[i].id, mode_id)) return 1;
    }
    return 0;
}

static void br452_reset(const char *eng_map, int total_bots, int allies);
extern int bots452_usercmd_hook(Ctx *c, int is_br);
extern void bots452_reset(int is_br);

/* ---------------- Public match trigger API ---------------- */
static void lan452_on_lobby_queued(void);
static void lan452_on_match_queued(void);

static volatile int g_ov_play_pending;   /* a match that starts once the lobby is live (request_match_452) */

/* The newest choice counts: both of these drop a match that still waits. */
int wzm452_queue_lobby(void) {
    g_ov_play_pending = 0;
    g_pending_match = 0;
    g_pending_lobby = 1;
    lan452_on_lobby_queued();
    fprintf(stderr, "[452-room] queued return to 3D frontend lobby\n");
    fflush(stderr);
    return 1;
}

static void surv452_reset(int arm);

int wzm452_is_in_match(void);

int wzm452_queue_match(const char *map_id, const char *mode_id, int enemies, int allies, int diff) {
    g_ov_play_pending = 0;
    const char *eng_map = map_id;
    for (size_t i = 0; i < sizeof(g_maps_452) / sizeof(g_maps_452[0]); i++) {
        if (!strcmp(g_maps_452[i].id, map_id)) { eng_map = g_maps_452[i].engine_name; break; }
    }
    int is_surv = (mode_id && (!strcmp(mode_id, "survival") || !strcmp(mode_id, "surv")));
    int is_br = !is_surv && is_br_mode_name(mode_id);
    uint64_t mhash = g_modes_452[0].hash;
    if (is_br) {
        /* Default generic "br" to resurgence on Rebirth (escape4) and vanilla on Verdansk (sierra). */
        mhash = strstr(eng_map, "escape4") ? g_br_modes_452[1].hash : g_br_modes_452[0].hash;
        for (size_t i = 0; i < sizeof(g_br_modes_452) / sizeof(g_br_modes_452[0]); i++) {
            if (!strcmp(g_br_modes_452[i].id, mode_id)) { mhash = g_br_modes_452[i].hash; break; }
        }
    } else {
        for (size_t i = 0; i < sizeof(g_modes_452) / sizeof(g_modes_452[0]); i++) {
            if (!strcmp(g_modes_452[i].id, mode_id)) { mhash = g_modes_452[i].hash; break; }
        }
    }
    if (is_br) {
        if (enemies < 1) enemies = 1;
        if (enemies > 40) enemies = 40;
        if (allies < 0) allies = 0;
        if (allies > 3) allies = 3;
        if (enemies + allies > 40) enemies = 40 - allies;
    } else if (is_surv) {
        if (enemies < 2) enemies = 6;
        if (enemies > 6) enemies = 6;
        allies = 0; /* Survival: player solo vs waves of enemy bots */
    } else {
        if (enemies < 1) enemies = 1;
        if (enemies > 6) enemies = 6;
        if (allies < 0) allies = 0;
        if (allies > 6) allies = 6;
        if (enemies + allies > 8) allies = 8 - enemies;
    }
    if (diff < 0) diff = 0;
    if (diff > 3) diff = 3;

    snprintf(g_req_map, sizeof g_req_map, "%s", eng_map);
    snprintf(g_req_mode_id, sizeof g_req_mode_id, "%s", mode_id ? mode_id : "tdm");
    g_is_br = is_br;
    g_req_mode_idx = is_br ? 10 : 11; /* 10=br_mgl (WZM Battle Royale), 11=mp_mgl (WZM Multiplayer) */
    g_req_mode_hash = mhash;
    g_req_enemies = enemies;
    g_req_allies = allies;
    g_req_diff = diff;
    g_from_room = g_frontend_room;
    g_pending_lobby = 0;
    g_pending_match = 1;
    br452_reset(eng_map, enemies + allies, allies);
    bots452_reset(is_br);
    surv452_reset(is_surv);
    lan452_on_match_queued();
    fprintf(stderr, "[452-match] queued offline %s match: map=%s mode=%s (idx=%u hash=%#llx) enemies=%d allies=%d diff=%d\n",
            is_br ? "BR" : "MP", g_req_map, g_req_mode_id, (unsigned)g_req_mode_idx,
            (unsigned long long)g_req_mode_hash, enemies, allies, diff);
    fflush(stderr);
    return 1;
}

uint32_t wzm452_client0_state(void) {
    uint64_t p = IMG(GOT_clientConnections);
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
    uint64_t buckets = IMG(G_omnvarBuckets);
    uint64_t entries = IMG(G_omnvarEntries);
    uint64_t descs   = IMG(G_omnvarDescs);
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
    rt_call(c, IMG(FN_DB_FindXAssetHeader));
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
    uint64_t tptr = IMG(GOT_statsBuffers);
    if (IsBadReadPtr((void *)(uintptr_t)tptr, 8)) return;
    uint64_t table = ld64(tptr);
    if (!table || IsBadWritePtr((void *)(uintptr_t)table, 0x500)) return;
    uint32_t sz = ld32(IMG(G_statsBufferSize));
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
        int32_t slot = (int32_t)ld32(IMG(G_statsSlots) + (uint64_t)g * 16);
        if (slot >= 0 && slot < 64) {
            st32(IMG(G_statsTasks) + (uint64_t)slot * 0x68 + 0x18, 2);
        }
        if (ld64(IMG(G_statsHandles) + (uint64_t)g * 16) != 0) {
            c->x[0] = 0; c->x[1] = 0; c->x[2] = (uint64_t)g; c->x[30] = 0;
            rt_call(c, IMG(FN_Stats_BindDdl));
            c->x[0] = 0; c->x[1] = 1; c->x[2] = (uint64_t)g; c->x[30] = 0;
            rt_call(c, IMG(FN_Stats_BindDdl));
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
static uint64_t g_seen_clients[128];
static int g_seen_n;
static uint8_t *g_zero400;
static char *g_empty_names[128];
static double g_diff_scan_ms;

static int client_seen(uint64_t ptr) {
    for (int i = 0; i < g_seen_n; i++) if (g_seen_clients[i] == ptr) return 1;
    return 0;
}
static void client_mark_seen(uint64_t ptr) {
    if (ptr && !client_seen(ptr) && g_seen_n < 128) g_seen_clients[g_seen_n++] = ptr;
}

static uint64_t find_new_client_with_marker(uint32_t want_marker) {
    uint64_t cnt_p = ld64(IMG(GOT_svMaxClients));
    uint64_t arr = ld64(IMG(GOT_svClients));
    if (!cnt_p || !arr || IsBadReadPtr((void *)(uintptr_t)cnt_p, 4)) return 0;
    int32_t cnt = (int32_t)ld32(cnt_p);
    if (cnt <= 0 || cnt > 128) cnt = 128;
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
    /* Defer Host bot spawning briefly (at most 15s) while waiting for a remote party human to enter,
     * so bots never remain permanently suppressed if the remote peer disconnects or fails to join. */
    if (g_lan_role == LAN452_HOST && !g_remote_human_entered &&
        g_enter_world_ms > 0.0 && (t - g_enter_world_ms) < 15000.0 &&
        (g_remote_party_present ||
         (ld8(IMG(G_lobbyParty) + 0x4419) && ld32(IMG(G_lobbyParty) + 0x440c) > 1)))
        return;
    if (!g_zero400) { g_zero400 = (uint8_t *)rt_galloc(0x400, 16); memset(g_zero400, 0, 0x400); }

    if (g_bot_stage == 0) {
        g_bot_stage = 1;
        g_bot_last_ms = t;
        g_seen_n = 0;
        uint64_t arr = ld64(IMG(GOT_svClients));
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
        uint64_t svp = ld64(IMG(GOT_svStatic));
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
        c->x[30] = 0; rt_call(c, IMG(FN_Party_GetBotParty));
        uint64_t bparty = c->x[0];
        if (bparty && !IsBadWritePtr((void *)(uintptr_t)(bparty + 0x54), 8) && ld64(bparty + 0x54) == 0)
            st64(bparty + 0x54, 0x0f0f1ce5ull);
        g_in_ai_create = 1;
        c->x[0] = (uint64_t)(uintptr_t)g_empty_names[g_ai_done];
        c->x[1] = 0; c->x[2] = 0; c->x[3] = 0; c->x[30] = 0;
        rt_call(c, IMG(FN_SV_AddBot));
        g_in_ai_create = 0;
        uint64_t cl = find_new_client_with_marker(2);
        if (cl) {
            client_mark_seen(cl);
            c->x[0] = cl; c->x[30] = 0;
            rt_call(c, IMG(FN_SV_SendClientGameState)); /* sendGame */
            c->x[0] = cl; c->x[1] = (uint64_t)(uintptr_t)g_zero400; c->x[30] = 0;
            rt_call(c, IMG(FN_SV_ClientEnterWorld)); /* enterWorld */
            uint64_t ai = ld64(cl + 0x6c0);
            if (ai && !IsBadReadPtr((void *)(uintptr_t)ai, 0xb260)) {
                c->x[0] = ai; c->x[1] = (uint64_t)g_req_diff; c->x[30] = 0;
                rt_call(c, IMG(FN_Bot_SetDifficulty)); /* setDifficulty */
            }
            g_ai_done++;
        } else if (!g_prime_used) {
            /* Prime server bot pool with one test client (crash2_real_bots.js pattern) */
            g_prime_used = 1;
            g_in_bot_add = 1;
            c->x[0] = 0; c->x[1] = 0; c->x[2] = 0; c->x[3] = 0; c->x[30] = 0;
            rt_call(c, IMG(FN_SV_AddTestClient));
            g_in_bot_add = 0;
            uint64_t pcl = find_new_client_with_marker(1);
            if (pcl) {
                client_mark_seen(pcl);
                st8(pcl + 0x280, 1);
                c->x[0] = pcl; c->x[30] = 0; rt_call(c, IMG(FN_SV_SendClientGameState));
                c->x[0] = pcl; c->x[1] = (uint64_t)(uintptr_t)g_zero400; c->x[30] = 0; rt_call(c, IMG(FN_SV_ClientEnterWorld));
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
        uint64_t arr = ld64(IMG(GOT_svClients));
        int scan_n = g_is_br ? 64 : 20;
        if (!arr || IsBadReadPtr((void *)(uintptr_t)arr, (size_t)scan_n * 8)) return;
        Ctx sv = *c;
        for (int i = 0; i < scan_n; i++) {
            uint64_t cl = ld64(arr + (uint64_t)i * 8);
            if (!cl || IsBadReadPtr((void *)(uintptr_t)cl, 0xb670)) continue;
            if (ld32(cl + 0xb668) != 2) continue;
            uint64_t ai = ld64(cl + 0x6c0);
            if (ai && !IsBadReadPtr((void *)(uintptr_t)ai, 0xb260) && ld8(ai + 0xb258) != (uint8_t)g_req_diff) {
                c->x[0] = ai; c->x[1] = (uint64_t)g_req_diff; c->x[30] = 0;
                rt_call(c, IMG(FN_Bot_SetDifficulty));
            }
        }
        *c = sv;
    }
}

/* ---------------- 3rd-person camera, INI-driven graphics Dvars, LAN & Survival ---------------- */
extern const char *rt_setting(const char *sec, const char *key, const char *def);
extern int         rt_setting_int(const char *sec, const char *key, int def);
extern double      rt_setting_num(const char *sec, const char *key, double def);
extern int         rt_settings_gen(void);
extern int         rt_gfx_render_scale(void);
extern int         rt_gfx_fps_limit(void);
extern void        wzmnet_cmd(const char *cmd);

static volatile int g_cam3p_enabled;
static volatile int g_cam3p_inited;
static volatile uint64_t g_local_player_state;
static double g_local_ps_ms;
static volatile int g_gfx_dvars_dirty = 1;
static volatile int g_fov_dirty = 1;
static volatile int g_last_applied_gen = -1;

/* Overlay Play-tab pending request (consumed on LUI thread in wzm452_poll_match_triggers) */
static char g_ov_play_map[32];
static char g_ov_play_mode[32];
static int  g_ov_play_en = 5, g_ov_play_al = 2, g_ov_play_df = 1;
int rt_target_map_missing(const char *map) {
    extern int rt_content_skipped(const char *scenario);
    return !strcmp(map, "verdansk") && rt_content_skipped("maps_sierra");
}
static void request_match_452(const char *map, const char *mode, int en, int al, int df) {
    if (rt_target_map_missing(map)) {
        fprintf(stderr, "[452-match] %s is not downloaded: add it in the launcher\n", map);
        return;
    }
    snprintf(g_ov_play_map, sizeof g_ov_play_map, "%s", map);
    snprintf(g_ov_play_mode, sizeof g_ov_play_mode, "%s", mode);
    g_ov_play_en = en; g_ov_play_al = al; g_ov_play_df = df;
    g_ov_play_pending = 1;
}

/* ---------------- 4.5.2 Real Engine LAN Multiplayer (DemonWare bdNet UDP 28960-28999) ---------------- */
extern int rt_net_is_offline(void);
extern void wzm452_before_match_lua(Ctx *c);
extern int wzmnet_route(uint32_t dst, uint16_t dport, uint16_t sport, const void *buf, size_t n);
extern int wzmnet_map_src(uint32_t *ip, uint16_t *port);
extern void wzmnet_target_ports(uint16_t lo, uint16_t game, uint16_t hi);
extern uint32_t rt_lan_direct_ip;

#define LAN452_PORT_MIN       28960
#define LAN452_PORT_MAX       28999
#define LAN452_BDNET_MIN      28960
#define LAN452_BDNET_MAX      28969
#define LAN452_DISC_MIN       28970
#define LAN452_DISC_MAX       28979
#define LAN452_DISC_CLI_MIN   28980
#define LAN452_DISC_CLI_MAX   28999
#define LAN452_XSESSION_SIZE  0x6c

typedef struct {
    int  valid;
    char map[32];
    char mode[32];
    int  enemies, allies, diff;
    char state[16];
    int  match_id;
    int  bdnet_port;
    int  max_clients;
    int  max_agents;
    int  max_agents_cap;
    char host_name[48];
    char raw[256];
} Lan452Sync;

static char        g_lan_status[160] = "OFFLINE";
static int         g_lan_port_cur = LAN452_BDNET_MIN;
static int         g_lan_role = LAN452_OFF;
static int         g_lan_disc_sock = -1;
static int         g_lan_disc_port = 0;
static int         g_lan_bdnet_port_bound = 0;
static int         g_lan_atexit_reg = 0;
static char        g_lan_host_ip[48] = "127.0.0.1";
static int         g_lan_host_disc_port = LAN452_DISC_MIN;
static int         g_lan_match_id = 0;
static int         g_lan_client_match_id = 0;
static int         g_lan_auto_join = 0;
static int         g_lan_join_explicit_ip = 0;
static double      g_lan_disc_reply_ms = 0.0;
static volatile int g_lan_remote_connect = 0;
static volatile int g_lan_pending_host_party = 0;
static volatile int g_lan_pending_party_join = 0;
static volatile int g_lan_pending_cl_connect = 0;
static volatile int g_lan_pending_leave = 0;
static int         g_lan_party_join_sent = 0;
static double      g_lan_party_join_ms = 0.0;
static double      g_lan_last_scan_ms = 0.0;
static double      g_lan_last_status_log_ms = 0.0;
static char        g_lan_host_payload[256] = "";
static char        g_lan_found_ip[48] = "";
static int         g_lan_found_disc_port = 0;
static uint8_t     g_lan_host_xsession[LAN452_XSESSION_SIZE];
static int         g_lan_host_xsession_valid = 0;
static uint64_t    g_lan_host_session_id = 0;
static Lan452Sync  g_lan_sync;

/* Pending command queue from Overlay / UI thread -> LUI guest thread */
static volatile int g_lan_cmd_mu;
static char         g_lan_cmd_q[8][128];
static int          g_lan_cmd_head, g_lan_cmd_tail;

static __thread int g_in_lan_hook;

static int lan452_clamp_port(int p) {
    return (p >= LAN452_PORT_MIN && p <= LAN452_PORT_MAX) ? p : LAN452_PORT_MIN;
}

static int lan452_bdnet_start_port(void) {
    const char *pe = getenv("WZM_LAN_PORT");
    if (pe && *pe) {
        int p = atoi(pe);
        if (p >= LAN452_BDNET_MIN && p <= LAN452_BDNET_MAX) return p;
    }
    const char *role = getenv("WZM_LAN_ROLE");
    if (role && !strcmp(role, "client")) return LAN452_BDNET_MIN + 1; /* 28961 */
    return LAN452_BDNET_MIN; /* 28960 */
}

static const char *lan452_short_map(const char *eng) {
    if (!eng || !*eng) return "nuketown";
    for (size_t i = 0; i < sizeof(g_maps_452) / sizeof(g_maps_452[0]); i++) {
        if (!strcmp(g_maps_452[i].engine_name, eng) || !strcmp(g_maps_452[i].id, eng))
            return g_maps_452[i].id;
    }
    return eng;
}

static const char *lan452_eng_map(const char *short_id) {
    if (!short_id || !*short_id) return "mp_mgl_nuketown";
    for (size_t i = 0; i < sizeof(g_maps_452) / sizeof(g_maps_452[0]); i++) {
        if (!strcmp(g_maps_452[i].id, short_id) || !strcmp(g_maps_452[i].engine_name, short_id))
            return g_maps_452[i].engine_name;
    }
    return short_id;
}

static void lan452_close_sock(void) {
    if (g_lan_disc_sock >= 0) {
#ifdef _WIN32
        closesocket(g_lan_disc_sock);
#else
        close(g_lan_disc_sock);
#endif
        g_lan_disc_sock = -1;
    }
    g_lan_disc_port = 0;
}

static int lan452_open_disc_sock(int preferred_port, int is_host) {
    lan452_close_sock();
    if (!g_lan_atexit_reg) {
        g_lan_atexit_reg = 1;
        atexit(lan452_close_sock);
    }
    int fd = (int)socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof yes);
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, (const char *)&yes, sizeof yes);
#ifndef _WIN32
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
#else
    u_long nb = 1;
    ioctlsocket(fd, FIONBIO, &nb);
#endif
    int bound = 0;
    int lo = is_host ? LAN452_DISC_MIN : LAN452_DISC_CLI_MIN;
    int hi = is_host ? LAN452_DISC_MAX : LAN452_DISC_CLI_MAX;
    if (is_host && preferred_port >= LAN452_DISC_MIN && preferred_port <= LAN452_DISC_MAX) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_ANY);
        sa.sin_port = htons((uint16_t)preferred_port);
        if (bind(fd, (struct sockaddr *)&sa, sizeof sa) == 0) bound = preferred_port;
    }
    for (int p = lo; p <= hi && !bound; p++) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_ANY);
        sa.sin_port = htons((uint16_t)p);
        if (bind(fd, (struct sockaddr *)&sa, sizeof sa) == 0) {
            bound = p;
            break;
        }
    }
    if (!bound) {
#ifdef _WIN32
        closesocket(fd);
#else
        close(fd);
#endif
        return -1;
    }
    g_lan_disc_sock = fd;
    g_lan_disc_port = bound;
    return bound;
}

static int lan452_send_raw(const struct sockaddr_in *dst, const void *buf, size_t len) {
    if (g_lan_disc_sock < 0 || !dst || !buf || !len) return -1;
    uint32_t hip = ntohl(dst->sin_addr.s_addr);
    uint16_t hport = ntohs(dst->sin_port);
    if (wzmnet_route(hip, hport, (uint16_t)g_lan_disc_port, buf, len)) return (int)len;
#ifdef _WIN32
    return sendto(g_lan_disc_sock, (const char *)buf, (int)len, 0, (const struct sockaddr *)dst, sizeof(*dst));
#else
    return (int)sendto(g_lan_disc_sock, buf, len, MSG_NOSIGNAL, (const struct sockaddr *)dst, sizeof(*dst));
#endif
}

static int lan452_send_oob_text(const struct sockaddr_in *dst, const char *text) {
    char pkt[1400];
    size_t n = strlen(text);
    if (n + 4 >= sizeof pkt) n = sizeof(pkt) - 5;
    pkt[0] = '\xff'; pkt[1] = '\xff'; pkt[2] = '\xff'; pkt[3] = '\xff';
    memcpy(pkt + 4, text, n);
    return lan452_send_raw(dst, pkt, n + 4);
}

static int lan452_hex_encode(const uint8_t *src, size_t len, char *dst, size_t cap) {
    static const char H[] = "0123456789abcdef";
    if (cap < len * 2 + 1) return 0;
    for (size_t i = 0; i < len; i++) {
        dst[i * 2]     = H[(src[i] >> 4) & 0xf];
        dst[i * 2 + 1] = H[src[i] & 0xf];
    }
    dst[len * 2] = 0;
    return 1;
}

static int lan452_hex_nibble(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
    if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
    return -1;
}

static int lan452_hex_decode(const char *src, size_t slen, uint8_t *dst, size_t want_len) {
    if (slen != want_len * 2) return 0;
    for (size_t i = 0; i < want_len; i++) {
        int hi = lan452_hex_nibble(src[i * 2]);
        int lo = lan452_hex_nibble(src[i * 2 + 1]);
        if (hi < 0 || lo < 0) return 0;
        dst[i] = (uint8_t)((hi << 4) | lo);
    }
    return 1;
}

/* Read real engine lobby party (IMG(0x613a4f0)) member count and XSESSION_INFO validity */
static int lan452_lobby_party_members(int *out_active, int *out_host) {
    uint64_t party = IMG(G_lobbyParty);
    if (IsBadReadPtr((void *)(uintptr_t)party, 0x4420)) {
        if (out_active) *out_active = 0;
        if (out_host) *out_host = 0;
        return 0;
    }
    int act = (int)ld8(party + 0x4419);
    int hst = (int)ld8(party + 0x4418);
    if (out_active) *out_active = act;
    if (out_host) *out_host = hst;
    if (!act) return 0;
    uint64_t pm = ld64(party + 0x20f8);
    if (!pm || IsBadReadPtr((void *)(uintptr_t)pm, 0x240)) return 0;
    int n = 0;
    for (int i = 0; i < 18; i++) {
        uint64_t m = pm + (uint64_t)i * 0x240ull;
        if (IsBadReadPtr((void *)(uintptr_t)m, 0x240)) break;
        if (ld8(m + 0x1f2) != 0 && ld64(m + 0x1f8) != 0) n++;
    }
    return n;
}

static int lan452_xsession_nonzero(const uint8_t *xs) {
    int addr_nz = 0, sec_nz = 0;
    for (int i = 0; i < 0x54; i++) if (xs[i]) { addr_nz = 1; break; }
    for (int i = 0x54; i < 0x5c; i++) if (xs[i]) { sec_nz = 1; break; }
    return addr_nz && sec_nz;
}

static void lan452_refresh_host_payload(const char *state_override) {
    int host_match_ready = (!g_frontend_room && g_human_entered && wzm452_is_in_match());
    const char *st = state_override ? state_override : (host_match_ready ? "match" : "lobby");
    const char *smap = lan452_short_map(g_req_map);
    const char *mode = g_req_mode_id[0] ? g_req_mode_id : "tdm";
    int en = g_req_enemies > 0 ? g_req_enemies : 5;
    int al = g_req_allies >= 0 ? g_req_allies : 2;
    int df = (g_req_diff >= 0 && g_req_diff <= 3) ? g_req_diff : 1;
    int bp = g_lan_bdnet_port_bound ? g_lan_bdnet_port_bound : lan452_bdnet_start_port();
    uint32_t maxc = 0, maxa = 0, maxe = 0;
    if (host_match_ready) {
        uint64_t cnt_p = ld64(IMG(GOT_svMaxClients));
        if (cnt_p && !IsBadReadPtr((void *)(uintptr_t)cnt_p, 4)) maxc = ld32(cnt_p);
        uint64_t svpp = ld64(IMG(GOT_svStatic));
        if (svpp && !IsBadReadPtr((void *)(uintptr_t)svpp, 8)) {
            uint64_t svp = ld64(svpp);
            if (svp && !IsBadReadPtr((void *)(uintptr_t)(svp + 88), 2)) {
                maxa = ld16(svp + 80);
                maxe = ld16(svp + 88);
            }
        }
    }
    snprintf(g_lan_host_payload, sizeof g_lan_host_payload,
             "map=%s;mode=%s;enemies=%d;allies=%d;diff=%d;state=%s;match_id=%d;port=%d;maxc=%u;maxa=%u;maxe=%u",
             smap, mode, en, al, df, st, g_lan_match_id, bp, maxc, maxa, maxe);
    if (g_lan_role == LAN452_HOST) {
        int act = 0, hst = 0;
        int mem = lan452_lobby_party_members(&act, &hst);
        snprintf(g_lan_status, sizeof g_lan_status, "HOSTING bdNet :%d (%s %s | %d in party)",
                 bp, smap, mode, mem > 0 ? mem : 1);
    }
}

/* Parse \key\value from a Quake/IW info string (\k1\v1\k2\v2...). */
static size_t lan452_info_val(const char *info, const char *key, const char **out) {
    if (!info || !key) return 0;
    size_t kl = strlen(key);
    for (const char *p = info; *p; ) {
        if (*p == '\\') p++;
        const char *ks = p;
        while (*p && *p != '\\') p++;
        size_t len = (size_t)(p - ks);
        if (!*p) break;
        p++;
        const char *vs = p;
        while (*p && *p != '\\') p++;
        if (len == kl && !memcmp(ks, key, kl)) {
            if (out) *out = vs;
            return (size_t)(p - vs);
        }
    }
    return 0;
}

static void lan452_parse_wzm_payload(const char *wzm, size_t wlen, const char *host_name) {
    char tmp[256];
    if (wlen >= sizeof tmp) wlen = sizeof(tmp) - 1;
    memcpy(tmp, wzm, wlen);
    tmp[wlen] = 0;
    snprintf(g_lan_sync.raw, sizeof g_lan_sync.raw, "%s", tmp);
    snprintf(g_lan_sync.host_name, sizeof g_lan_sync.host_name, "%s",
             (host_name && *host_name) ? host_name : "WZM-452-HOST");
    if (!g_lan_sync.map[0]) snprintf(g_lan_sync.map, sizeof g_lan_sync.map, "nuketown");
    if (!g_lan_sync.mode[0]) snprintf(g_lan_sync.mode, sizeof g_lan_sync.mode, "tdm");
    if (!g_lan_sync.state[0]) snprintf(g_lan_sync.state, sizeof g_lan_sync.state, "lobby");
    for (char *p = tmp; *p; ) {
        char *semi = strchr(p, ';');
        if (semi) *semi = 0;
        char *eq = strchr(p, '=');
        if (eq) {
            *eq = 0;
            const char *k = p, *v = eq + 1;
            if (!strcmp(k, "map"))           snprintf(g_lan_sync.map, sizeof g_lan_sync.map, "%s", v);
            else if (!strcmp(k, "mode"))     snprintf(g_lan_sync.mode, sizeof g_lan_sync.mode, "%s", v);
            else if (!strcmp(k, "enemies"))  g_lan_sync.enemies = atoi(v);
            else if (!strcmp(k, "allies"))   g_lan_sync.allies = atoi(v);
            else if (!strcmp(k, "diff"))     g_lan_sync.diff = atoi(v);
            else if (!strcmp(k, "state"))    snprintf(g_lan_sync.state, sizeof g_lan_sync.state, "%s", v);
            else if (!strcmp(k, "match_id")) g_lan_sync.match_id = atoi(v);
            else if (!strcmp(k, "port"))     g_lan_sync.bdnet_port = atoi(v);
            else if (!strcmp(k, "maxc"))     g_lan_sync.max_clients = atoi(v);
            else if (!strcmp(k, "maxa"))     g_lan_sync.max_agents = atoi(v);
            else if (!strcmp(k, "maxe"))     g_lan_sync.max_agents_cap = atoi(v);
        }
        if (!semi) break;
        p = semi + 1;
    }
    g_lan_sync.valid = 1;
}

/* Discovery-only responder (UDP 28970-28979): advertises Host's real 0x6c-byte XSESSION_INFO from
 * g_lobbyParty (IMG(0x613a4f0)) so Client can join via real engine PartyJoin (0x162c0fc) + bdNet. */
static void lan452_send_discovery_info(const struct sockaddr_in *dst) {
    uint64_t party = IMG(G_lobbyParty);
    uint8_t xs[LAN452_XSESSION_SIZE];
    memset(xs, 0, sizeof xs);
    if (!IsBadReadPtr((void *)(uintptr_t)party, LAN452_XSESSION_SIZE)) {
        memcpy(xs, (const void *)(uintptr_t)party, LAN452_XSESSION_SIZE);
    }
    if (!lan452_xsession_nonzero(xs)) {
        fprintf(stderr, "[452-lan] host discovery: g_lobbyParty XSESSION_INFO not ready yet (active=%u host=%u)\n",
                (unsigned)ld8(party + 0x4419), (unsigned)ld8(party + 0x4418));
        fflush(stderr);
        return;
    }
    uint64_t session_id = ld64(party + 0x4438);
    char xhex[LAN452_XSESSION_SIZE * 2 + 1];
    lan452_hex_encode(xs, LAN452_XSESSION_SIZE, xhex, sizeof xhex);
    lan452_refresh_host_payload(NULL);
    const char *smap = lan452_short_map(g_req_map);
    const char *mode = g_req_mode_id[0] ? g_req_mode_id : "tdm";
    int act = 0, hst = 0;
    int mem = lan452_lobby_party_members(&act, &hst);
    char out[1200];
    snprintf(out, sizeof out,
             "inforesponse\n\\hostname\\WZM-452-HOST\\mapname\\%s\\gametype\\%s\\islobby\\%d\\clients\\%d\\sv_maxclients\\18\\xsession\\%s\\sessionid\\%llx\\wzm\\%s",
             smap, mode, wzm452_is_in_match() ? 0 : 1, mem > 0 ? mem : 1, xhex,
             (unsigned long long)session_id, g_lan_host_payload);
    lan452_send_oob_text(dst, out);
}

static void lan452_send_scan_probes(void) {
    if (g_lan_disc_sock < 0 && lan452_open_disc_sock(LAN452_DISC_CLI_MIN, 0) < 0) return;
    uint32_t addrs[3];
    int na = 0;
    if (g_lan_auto_join && g_lan_join_explicit_ip && rt_lan_direct_ip) {
        addrs[na++] = htonl(rt_lan_direct_ip);
    } else {
        addrs[na++] = htonl(0x7f000001u);
        if (rt_lan_direct_ip && rt_lan_direct_ip != 0x7f000001u) addrs[na++] = htonl(rt_lan_direct_ip);
        addrs[na++] = htonl(0xffffffffu);
    }
    for (int a = 0; a < na; a++) {
        struct sockaddr_in dst;
        memset(&dst, 0, sizeof dst);
        dst.sin_family = AF_INET;
        dst.sin_addr.s_addr = addrs[a];
        for (int p = LAN452_DISC_MIN; p <= LAN452_DISC_MAX; p++) {
            dst.sin_port = htons((uint16_t)p);
            lan452_send_oob_text(&dst, "getinfo\n");
        }
    }
    g_lan_last_scan_ms = now_ms_452();
}

static void lan452_exec_cmd(Ctx *c, const char *cmd) {
    (void)c;
    if (!cmd || !*cmd) return;
    fprintf(stderr, "[452-lan] exec lan:%s\n", cmd);
    fflush(stderr);
    if (!strncmp(cmd, "host", 4)) {
        int port = LAN452_BDNET_MIN;
        if (cmd[4] == ':' || cmd[4] == ' ') port = atoi(cmd + 5);
        port = lan452_clamp_port(port);
        g_lan_port_cur = port;
        int dport = LAN452_DISC_MIN + ((port >= LAN452_BDNET_MIN && port <= LAN452_BDNET_MAX) ? (port - LAN452_BDNET_MIN) : 0);
        int bound = lan452_open_disc_sock(dport, 1);
        if (bound < 0) {
            snprintf(g_lan_status, sizeof g_lan_status, "HOST DISC BIND FAILED");
            fprintf(stderr, "[452-lan] failed to bind host discovery UDP (errno=%d)\n", errno);
            fflush(stderr);
            return;
        }
        g_lan_role = LAN452_HOST;
        g_lan_remote_connect = 0;
        g_lan_pending_host_party = 1;
        lan452_refresh_host_payload(NULL);
        fprintf(stderr, "[452-lan] host active: bdNet UDP :%d, discovery UDP :%d, payload='%s'\n",
                g_lan_bdnet_port_bound ? g_lan_bdnet_port_bound : lan452_bdnet_start_port(),
                bound, g_lan_host_payload);
        fflush(stderr);
    } else if (!strncmp(cmd, "scan", 4)) {
        g_lan_auto_join = 0;
        g_lan_join_explicit_ip = 0;
        if (g_lan_role != LAN452_CLIENT) {
            g_lan_role = LAN452_CLIENT;
            g_lan_party_join_sent = 0;
            g_lan_host_xsession_valid = 0;
            g_lan_host_session_id = 0;
            g_lan_found_ip[0] = 0;
        }
        if (g_lan_disc_sock < 0) lan452_open_disc_sock(LAN452_DISC_CLI_MIN, 0);
        lan452_send_scan_probes();
        snprintf(g_lan_status, sizeof g_lan_status, "SCANNING UDP 28970-28979 (local :%d)", g_lan_disc_port);
        fprintf(stderr, "[452-lan] scan: sent getinfo probes to UDP 28970-28979 from local UDP :%d\n", g_lan_disc_port);
        fflush(stderr);
    } else if (!strncmp(cmd, "join", 4) && (cmd[4] == ':' || cmd[4] == ' ' || cmd[4] == 0)) {
        int explicit_ip = 0;
        if (cmd[4] == ':' || cmd[4] == ' ') {
            const char *arg = cmd + 5;
            while (*arg == ' ') arg++;
            const char *sep = strchr(arg, ':');
            if (!sep) sep = strchr(arg, ' ');
            char ip[48] = "127.0.0.1";
            if (sep && (size_t)(sep - arg) < sizeof ip) {
                memcpy(ip, arg, (size_t)(sep - arg));
                ip[sep - arg] = 0;
            } else if (*arg) {
                snprintf(ip, sizeof ip, "%s", arg);
            }
            snprintf(g_lan_host_ip, sizeof g_lan_host_ip, "%s", ip);
            struct in_addr ia;
            if (inet_pton(AF_INET, ip, &ia) == 1) {
                rt_lan_direct_ip = ntohl(ia.s_addr);
                if (strcmp(ip, "0.0.0.0") != 0 && strcmp(ip, "255.255.255.255") != 0)
                    explicit_ip = 1;
            }
        }
        g_lan_join_explicit_ip = explicit_ip;
        /* Invalidate cached discovery XSESSION_INFO if joining a different target IP or re-joining. */
        if ((explicit_ip && (!g_lan_found_ip[0] || strcmp(g_lan_found_ip, g_lan_host_ip) != 0)) ||
            g_lan_party_join_sent) {
            g_lan_host_xsession_valid = 0;
            g_lan_host_session_id = 0;
            g_lan_party_join_sent = 0;
            g_lan_found_ip[0] = 0;
            g_lan_client_match_id = 0;
        }
        g_lan_role = LAN452_CLIENT;
        g_lan_auto_join = 1;
        if (g_lan_host_xsession_valid) {
            g_lan_pending_party_join = 1;
            snprintf(g_lan_status, sizeof g_lan_status, "JOINING PARTY %s (bdNet :%d)...",
                     g_lan_found_ip[0] ? g_lan_found_ip : g_lan_host_ip, g_lan_sync.bdnet_port);
        } else {
            if (g_lan_disc_sock < 0) lan452_open_disc_sock(LAN452_DISC_CLI_MIN, 0);
            lan452_send_scan_probes();
            snprintf(g_lan_status, sizeof g_lan_status, "DISCOVERING XSESSION_INFO %s...", g_lan_host_ip);
        }
    } else if (!strcmp(cmd, "leave")) {
        g_lan_auto_join = 0;
        g_lan_pending_party_join = 0;
        g_lan_pending_cl_connect = 0;
        g_lan_pending_leave = 1;
        lan452_close_sock();
        snprintf(g_lan_status, sizeof g_lan_status, "LEAVING ENGINE PARTY...");
        fprintf(stderr, "[452-lan] queued real engine Party_Leave (0x1610b78)\n");
        fflush(stderr);
    } else {
        wzmnet_cmd(cmd);
    }
}

void wzm452_lan_cmd(const char *cmd) {
    if (!cmd || !*cmd) return;
    while (__atomic_test_and_set(&g_lan_cmd_mu, __ATOMIC_ACQUIRE)) {}
    int next = (g_lan_cmd_tail + 1) & 7;
    if (next != g_lan_cmd_head) {
        snprintf(g_lan_cmd_q[g_lan_cmd_tail], sizeof g_lan_cmd_q[0], "%s", cmd);
        g_lan_cmd_tail = next;
    }
    __atomic_clear(&g_lan_cmd_mu, __ATOMIC_RELEASE);
    if (!strncmp(cmd, "host", 4))       snprintf(g_lan_status, sizeof g_lan_status, "HOSTING LAN...");
    else if (!strncmp(cmd, "scan", 4))  snprintf(g_lan_status, sizeof g_lan_status, "SCANNING LAN...");
    else if (!strncmp(cmd, "join", 4))  snprintf(g_lan_status, sizeof g_lan_status, "JOINING PARTY...");
    else if (!strcmp(cmd, "leave"))     snprintf(g_lan_status, sizeof g_lan_status, "LEAVING PARTY...");
}

static void lan452_on_match_queued(void) {
    if (g_lan_role != LAN452_HOST) return;
    g_lan_match_id++;
    g_lan_pending_host_party = 1;
    lan452_refresh_host_payload("lobby");
    fprintf(stderr, "[452-lan] host match_id=%d queued (waiting for SV_SpawnServer before advertising state=match)\n", g_lan_match_id);
    fflush(stderr);
}

static void lan452_on_lobby_queued(void) {
    if (g_lan_role != LAN452_HOST) return;
    lan452_refresh_host_payload("lobby");
}

static void lan452_enforce_systemlink_dvars(void) {
    if (g_lan_role == LAN452_OFF) return;
    if (g_lan_role == LAN452_HOST && !IsBadWritePtr((void *)(uintptr_t)IMG(G_lobbyParty + 0x441a), 1))
        st8(IMG(G_lobbyParty + 0x441a), 1);
    if (g_lan_role == LAN452_HOST) {
        uint64_t dvpp = ld64(IMG(0x54be2a8ull));
        uint64_t dv = dvpp && !IsBadReadPtr((void *)(uintptr_t)dvpp, 8) ? ld64(dvpp) : 0;
        if (dv && !IsBadWritePtr((void *)(uintptr_t)(dv + 0x28), 1))
            st8(dv + 0x28, 1); /* required by 0x381400c to finalize a remote member */
    }
    const uint64_t lan_dvars[3][2] = {
        { GOT_dvar_onlinegame, 0 }, /* onlinegame = 0 */
        { GOT_dvar_systemlink, 1 }, /* systemlink = 1 */
        { GOT_dvar_xblive_privatematch, 1 }, /* xblive_privatematch = 1 */
    };
    for (int di = 0; di < 3; di++) {
        uint64_t dvpp = ld64(IMG(lan_dvars[di][0]));
        if (dvpp && !IsBadReadPtr((void *)(uintptr_t)dvpp, 8)) {
            uint64_t dv = ld64(dvpp);
            if (dv && !IsBadWritePtr((void *)(uintptr_t)(dv + 0x28), 1))
                st8(dv + 0x28, (uint8_t)lan_dvars[di][1]);
        }
    }
}

/* Main-thread session-manager tick (0x1617e74): execute real engine PartyHost / PartyJoin / CL_Connect_Party / Party_Leave */
static void lan452_session_tick(Ctx *c) {
    uint64_t party = IMG(G_lobbyParty);
    lan452_enforce_systemlink_dvars();
    if (g_lan_role != LAN452_OFF && ld64(IMG(G_currentGametype) + 0x30) == 0) {
        void *rbuf = rt_galloc(0x8000, 16);
        memset(rbuf, 0, 0x8000);
        st64(IMG(G_currentGametype) + 0x30, (uint64_t)(uintptr_t)rbuf);
        fprintf(stderr, "[452-lan] initialized session recipe buffer %p for remote party flow\n", rbuf);
        fflush(stderr);
    }

    /* 1. Host: ensure g_lobbyParty is active as Host with real populated 0x6c-byte XSESSION_INFO */
    if (g_lan_role == LAN452_HOST && g_lan_pending_host_party) {
        uint32_t net_st = ld32(IMG(G_networkState));
        uint8_t act = ld8(party + 0x4419);
        uint8_t hst = ld8(party + 0x4418);
        uint8_t xs[LAN452_XSESSION_SIZE];
        memcpy(xs, (const void *)(uintptr_t)party, sizeof xs);
        if (act && hst && lan452_xsession_nonzero(xs)) {
            g_lan_pending_host_party = 0;
            char xhex[65];
            lan452_hex_encode(xs, 32, xhex, sizeof xhex);
            fprintf(stderr, "[452-lan] host g_lobbyParty ALREADY ready (active=1 host=1 net=%u xs[0..31]=%s...)\n",
                    net_st, xhex);
            fflush(stderr);
        } else if (net_st >= 2) {
            /* Enable private/LAN party dvar (**IMG(0x54bd7b8) + 0x28 = 1) checked by 0x160b6bc so
             * PartyHost_StartParty (0x1623634) skips the online playlist lookup 0x1616454 cleanly. */
            /* Set native IW9 SystemLink/LAN dvars: onlinegame=0 (0x54bd790), systemlink=1 (0x54bd798),
             * xblive_privatematch=1 (0x54bd7b8) so PartyHost_StartParty + PartyHost_AddLocalPlayer run natively offline. */
            const uint64_t lan_dvars[3][2] = {
                { GOT_dvar_onlinegame, 0 }, /* onlinegame = 0 */
                { GOT_dvar_systemlink, 1 }, /* systemlink = 1 */
                { GOT_dvar_xblive_privatematch, 1 }, /* xblive_privatematch = 1 */
            };
            for (int di = 0; di < 3; di++) {
                uint64_t dvpp = ld64(IMG(lan_dvars[di][0]));
                if (dvpp && !IsBadReadPtr((void *)(uintptr_t)dvpp, 8)) {
                    uint64_t dv = ld64(dvpp);
                    if (dv && !IsBadWritePtr((void *)(uintptr_t)(dv + 0x28), 1))
                        st8(dv + 0x28, (uint8_t)lan_dvars[di][1]);
                }
            }
            fprintf(stderr, "[452-lan] host calling real engine PartyHost_StartLobby 0x1623564 (net=%u act=%u hst=%u onlinegame=0 systemlink=1 priv=1)\n",
                    net_st, (unsigned)act, (unsigned)hst);
            fflush(stderr);
            Ctx sv = *c;
            /* PartyHost_StartParty serializes the current session task. Select the frontend's
             * existing default task for the lobby; the real match-start state switches to MP/TDM. */
            if (!ld64(IMG(G_currentGametype))) {
                c->x[0] = 0; c->x[30] = 0;
                rt_call(c, IMG(FN_GameMode_GetDefaultGametype));
                uint64_t default_task = c->x[0];
                if (!default_task || IsBadReadPtr((void *)(uintptr_t)default_task, 8)) {
                    *c = sv;
                    return;
                }
                uint64_t default_task_id = ld64(default_task);
                c->x[0] = default_task_id; c->x[30] = 0;
                rt_call(c, IMG(FN_GameMode_SetGametype));
                fprintf(stderr, "[452-lan] host selected real lobby task: id=%#llx select=%u task=%#llx list=%#llx mode=%u/%u\n",
                        (unsigned long long)default_task_id, (unsigned)(c->x[0] & 0xff),
                        (unsigned long long)ld64(IMG(G_currentGametype)),
                        (unsigned long long)ld64(IMG(G_gametypeList)),
                        (unsigned)ld8(IMG(G_gameMode)), (unsigned)ld8(IMG(G_pendingGameMode)));
                fflush(stderr);
                if (!c->x[0] || !ld64(IMG(G_currentGametype))) {
                    *c = sv;
                    return;
                }
            }
            /* Clear pending before the party calls so a Com_Error longjmp cannot loop. */
            g_lan_pending_host_party = 0;
            /* 0x16167d0 initializes party[0x441a]=1 (required by 0x160ec58 inside 0x1623634) */
            c->x[0] = party; c->x[1] = 0; c->x[2] = 1; c->x[30] = 0;
            rt_call(c, IMG(FN_Party_InitLan));
            c->x[0] = party; c->x[1] = 0; c->x[2] = 0; c->x[3] = 33; c->x[4] = 1; c->x[5] = 0; c->x[30] = 0;
            rt_call(c, IMG(FN_PartyHost_StartLobby));
            uint32_t old_limit = ld32(party + 0x4410);
            if (old_limit < 2) st32(party + 0x4410, 2);
            fprintf(stderr, "[452-lan] host lobby member limit: %u -> %u\n", old_limit, ld32(party + 0x4410));
            c->x[0] = party; c->x[30] = 0;
            rt_call(c, IMG(0x1611c80ull));
            *c = sv;
            fprintf(stderr, "[452-lan] host session tasks after PartyHost_StartParty: task=%#llx list=%#llx recipe=%#llx\n",
                    (unsigned long long)ld64(IMG(G_currentGametype)),
                    (unsigned long long)ld64(IMG(G_gametypeList)),
                    (unsigned long long)ld64(IMG(G_currentGametype) + 0x30));
            fflush(stderr);
            memcpy(xs, (const void *)(uintptr_t)party, sizeof xs);
            if (lan452_xsession_nonzero(xs)) {
                char xhex[65];
                lan452_hex_encode(xs, 32, xhex, sizeof xhex);
                fprintf(stderr, "[452-lan] host started real engine g_lobbyParty via 0x1623564 (active=%u host=%u gm=%u xs[0..31]=%s...)\n",
                        (unsigned)ld8(party + 0x4419), (unsigned)ld8(party + 0x4418),
                        (unsigned)ld8(IMG(0xb426738ull)), xhex);
                fflush(stderr);
            } else {
                fprintf(stderr, "[452-lan] host 0x1623564 completed but XSESSION_INFO still zero (active=%u host=%u gm=%u)\n",
                        (unsigned)ld8(party + 0x4419), (unsigned)ld8(party + 0x4418),
                        (unsigned)ld8(IMG(0xb426738ull)));
                fflush(stderr);
            }
        }
    }

    /* 2. Client: real engine PartyJoin_Direct (0x162c0fc -> 0x162e010 + 0x162d360) */
    if (g_lan_role == LAN452_CLIENT && g_lan_pending_party_join && g_lan_host_xsession_valid && wzm452_client0_state() >= 8) {
        g_lan_pending_party_join = 0;
        static uint8_t *s_xs_guest;
        if (!s_xs_guest) s_xs_guest = (uint8_t *)rt_galloc(LAN452_XSESSION_SIZE + 16, 16);
        memcpy(s_xs_guest, g_lan_host_xsession, LAN452_XSESSION_SIZE);
        g_lan_remote_connect = 1;
        g_lan_party_join_sent = 1;
        g_lan_party_join_ms = now_ms_452();
        {
            const uint64_t lan_dvars[3][2] = {
                { GOT_dvar_onlinegame, 0 }, /* onlinegame = 0 */
                { GOT_dvar_systemlink, 1 }, /* systemlink = 1 */
                { GOT_dvar_xblive_privatematch, 1 }, /* xblive_privatematch = 1 */
            };
            for (int di = 0; di < 3; di++) {
                uint64_t dvpp = ld64(IMG(lan_dvars[di][0]));
                if (dvpp && !IsBadReadPtr((void *)(uintptr_t)dvpp, 8)) {
                    uint64_t dv = ld64(dvpp);
                    if (dv && !IsBadWritePtr((void *)(uintptr_t)(dv + 0x28), 1))
                        st8(dv + 0x28, (uint8_t)lan_dvars[di][1]);
                }
            }
        }
        /* Leave the local frontend server before joining the remote party. Otherwise the frame pump
         * selects the local server queues and never dequeues the remote party reply. */
        if (g_frontend_room || wzm452_client0_state() >= 1) {
            static const char kCliShut[] = "";
            Ctx sv_s = *c;
            st32(IMG(G_ecsWorldUpdateCounter), 0);
            c->x[0] = 0; c->x[30] = 0; rt_call(c, IMG(0x134754cull));
            c->x[0] = (uint64_t)(uintptr_t)kCliShut; c->x[30] = 0; rt_call(c, IMG(FN_Com_ShutdownServer));
            c->x[30] = 0; rt_call(c, IMG(0x218fbd4ull));
            c->x[0] = 1; c->x[30] = 0; rt_call(c, IMG(FN_Com_UnloadWorld));
            *c = sv_s;
            fprintf(stderr, "[452-lan] client stopped local mp_frontend_mgl cleanly before PartyJoin_Direct\n");
            fflush(stderr);
        }
        g_frontend_room = 0;
        g_mp_active = 0;
        if (!IsBadWritePtr((void *)(uintptr_t)IMG(G_frontEndState), 4)) {
            uint32_t v = ld32(IMG(G_frontEndState));
            if (v) g_saved_fe_flag = v;
            st32(IMG(G_frontEndState), 0);
        }
        uint64_t fep = ld64(IMG(GOT_frontEndEnabled));
        if (fep && !IsBadWritePtr((void *)(uintptr_t)fep, 1)) {
            uint8_t b = ld8(fep);
            if (b) g_saved_fe_byte = b;
            st8(fep, 0);
        }
        fprintf(stderr, "[452-lan] client invoking real engine PartyJoin_Direct 0x162c0fc(host_xs=%p, ctrl=0, session=0x%llx)\n",
                (void *)s_xs_guest, (unsigned long long)g_lan_host_session_id);
        fflush(stderr);
        Ctx sv = *c;
        c->x[0] = (uint64_t)(uintptr_t)s_xs_guest;
        c->x[1] = 0;
        c->x[2] = g_lan_host_session_id;
        c->x[30] = 0;
        rt_call(c, IMG(FN_PartyJoin_Direct));
        *c = sv;
    }

    /* 3. Client: real engine CL_Connect_Party (0x15e465c) to connect directly to Host's SV_SpawnServer */
    if (g_lan_role == LAN452_CLIENT && g_lan_pending_cl_connect && g_lan_host_xsession_valid) {
        g_lan_pending_cl_connect = 0;
        static uint8_t *s_xs_cl;
        static char *s_map_cl;
        static char *s_mode_cl;
        if (!s_xs_cl)   s_xs_cl   = (uint8_t *)rt_galloc(LAN452_XSESSION_SIZE + 16, 16);
        if (!s_map_cl)  s_map_cl  = (char *)rt_galloc(64, 8);
        if (!s_mode_cl) s_mode_cl = (char *)rt_galloc(32, 8);
        memcpy(s_xs_cl, g_lan_host_xsession, LAN452_XSESSION_SIZE);
        const char *emap = lan452_eng_map(g_lan_sync.map);
        snprintf(s_map_cl, 64, "%s", emap);
        snprintf(s_mode_cl, 32, "%s", g_lan_sync.mode[0] ? g_lan_sync.mode : "tdm");
        uint64_t mhash = g_modes_452[0].hash;
        if (is_br_mode_name(s_mode_cl)) {
            mhash = strstr(emap, "escape4") ? g_br_modes_452[1].hash : g_br_modes_452[0].hash;
            for (size_t mi = 0; mi < sizeof(g_br_modes_452) / sizeof(g_br_modes_452[0]); mi++) {
                if (!strcmp(g_br_modes_452[mi].id, s_mode_cl)) { mhash = g_br_modes_452[mi].hash; break; }
            }
        } else {
            for (size_t mi = 0; mi < sizeof(g_modes_452) / sizeof(g_modes_452[0]); mi++) {
                if (!strcmp(g_modes_452[mi].id, s_mode_cl)) { mhash = g_modes_452[mi].hash; break; }
            }
        }
        snprintf(g_req_map, sizeof g_req_map, "%s", emap);
        snprintf(g_req_mode_id, sizeof g_req_mode_id, "%s", s_mode_cl);
        g_req_mode_hash = mhash;

        uint8_t midx = is_br_mode_name(s_mode_cl) ? 10 : 11;
        st8(IMG(G_gameMode), midx);
        st8(IMG(G_pendingGameMode), midx);
        st64(IMG(G_gametypeList), 0);
        if (ld64(IMG(G_currentGametype) + 0x30) == 0) {
            void *rbuf = rt_galloc(0x8000, 16);
            memset(rbuf, 0, 0x8000);
            st64(IMG(G_currentGametype) + 0x30, (uint64_t)(uintptr_t)rbuf);
            fprintf(stderr, "[452-lan] client allocated fallback recipe buffer %p for 0x6ba3db0+0x30\n", rbuf);
            fflush(stderr);
        }

        g_frontend_room = 0;
        g_mp_active = 0; /* Client is NOT hosting a local server! */
        g_lan_remote_connect = 1;
        g_flow_active = 1;
        g_connect_steer_on = 1;
        g_class_sent = 0;
        g_cl_state8_ms = 0;
        g_seen_cl_state4 = 0;

        /* Set map dvar for Client's fastfile load inside 0x15e465c -> 0x3a876a0 */
        uint64_t mpp = ld64(IMG(GOT_dvar_mapname));
        if (mpp && !IsBadReadPtr((void *)(uintptr_t)mpp, 8)) {
            uint64_t mdv = ld64(mpp);
            if (mdv && !IsBadWritePtr((void *)(uintptr_t)(mdv + 0x28), 8))
                st64(mdv + 0x28, (uint64_t)(uintptr_t)s_map_cl);
        }

        Ctx sv = *c;
        if (mhash) {
            c->x[0] = mhash; c->x[30] = 0;
            rt_call(c, IMG(FN_GameMode_SetGametype));
            *c = sv;
        }
        /* Match Host's SV_SpawnServer (maxClients, maxAgents, maxAgentsCap) so CL_ParseGamestate
         * (0x15f29e0/0x15f29ec/0x15f29fc) passes cls+424/428/436 validation without DEV ERROR. */
        if (g_lan_sync.max_clients > 0) {
            uint64_t mcpp = ld64(IMG(GOT_dvar_maxclients));
            if (mcpp && !IsBadReadPtr((void *)(uintptr_t)mcpp, 8)) {
                uint64_t mcdv = ld64(mcpp);
                if (mcdv && !IsBadWritePtr((void *)(uintptr_t)(mcdv + 40), 4))
                    st32(mcdv + 40, (uint32_t)g_lan_sync.max_clients);
            }
            if (!IsBadWritePtr((void *)(uintptr_t)(IMG(G_currentGametype) + 0x4b4a), 2))
                st16(IMG(G_currentGametype) + 0x4b4a, (uint16_t)g_lan_sync.max_agents);
            uint64_t ecpp = ld64(IMG(0x54be868ull));
            if (ecpp && !IsBadReadPtr((void *)(uintptr_t)ecpp, 8)) {
                uint64_t ecdv = ld64(ecpp);
                if (ecdv && !IsBadWritePtr((void *)(uintptr_t)(ecdv + 40), 4))
                    st32(ecdv + 40, (uint32_t)g_lan_sync.max_agents_cap);
            }
        }
        fprintf(stderr, "[452-lan] client invoking real engine CL_Connect_Party 0x15e465c(0, host_xs, map='%s', mode='%s' hash=%#llx, 0) sync(maxc=%d maxa=%d maxe=%d)\n",
                s_map_cl, s_mode_cl, (unsigned long long)mhash,
                g_lan_sync.max_clients, g_lan_sync.max_agents, g_lan_sync.max_agents_cap);
        fflush(stderr);
        c->x[0] = 0;
        c->x[1] = (uint64_t)(uintptr_t)s_xs_cl;
        c->x[2] = (uint64_t)(uintptr_t)s_map_cl;
        c->x[3] = mhash;
        c->x[4] = 0;
        c->x[30] = 0;
        rt_call(c, IMG(FN_CL_Connect_Party));
        *c = sv;
        /* CL_Connect_Party passes sync=0 to 0x15e4588 -> 0x3abaf54, deferring level fastfile
         * loading to Com_Frame while Host's UDP gamestate arrives within ~1s. Synchronously load
         * & sync the level zones (0x199efac(map, 0) -> 0x19addf4(1) -> 0x199ef98), return the
         * loader to idle (0x3abb0d8(0)), clear dvar 0x54bd408 so ncs_xcm_global_shared_mp is
         * hashed like Host, and rebuild NetConstStrings so CL_ParseGamestate matches Host (c1, c2). */
        {
            st8(IMG(0xb23c87cull), 0);
            c->x[0] = (uint64_t)(uintptr_t)s_map_cl; c->x[1] = 2; c->x[30] = 0;
            rt_call(c, IMG(FN_DB_LoadZonesForMap));
            *c = sv;
            c->x[0] = 1; c->x[30] = 0;
            rt_call(c, IMG(0x19addf4ull));
            *c = sv;
            c->x[30] = 0;
            rt_call(c, IMG(0x199ef98ull));
            *c = sv;
            c->x[0] = (uint64_t)(uintptr_t)s_map_cl; c->x[30] = 0;
            rt_call(c, IMG(0x15fb6e0ull));
            *c = sv;
            c->x[30] = 0;
            rt_call(c, IMG(0x19ade38ull));
            *c = sv;
            c->x[0] = 0; c->x[30] = 0;
            rt_call(c, IMG(0x3abb0d8ull));
            *c = sv;
            c->x[30] = 0;
            rt_call(c, IMG(0x367964cull));
            *c = sv;
            c->x[0] = (uint64_t)(uintptr_t)s_map_cl; c->x[30] = 0;
            rt_call(c, IMG(0x367baecull));
            *c = sv;
            c->x[30] = 0; rt_call(c, IMG(0x1e2e18cull));
            c->x[30] = 0; rt_call(c, IMG(0x2b0efccull));
            *c = sv;
            uint64_t clsp = ld64(IMG(GOT_cls));
            if (clsp && !IsBadReadPtr((void *)(uintptr_t)(clsp + 424), 16)) {
                fprintf(stderr, "[452-lan] client post-CL_Connect_Party cls: maxc=%u maxa=%u maxe=%u ncs(lists=%u ents=%u c1=%#x c2=%#x)\n",
                        ld32(clsp + 424), ld32(clsp + 428), ld32(clsp + 436),
                        (unsigned)ld16(IMG(G_ncsListCount)), (unsigned)ld16(IMG(G_ncsEntryCount)),
                        ld32(IMG(G_ncsChecksum1)), ld32(IMG(G_ncsChecksum2)));
                fflush(stderr);
            }
        }
    }

    /* 4. Client/Host: real engine Party_Leave (0x1610b78) + clean disconnect */
    if (g_lan_pending_leave) {
        g_lan_pending_leave = 0;
        int was_remote = g_lan_remote_connect;
        int was_client = (g_lan_role == LAN452_CLIENT);
        int was_host = (g_lan_role == LAN452_HOST);
        g_lan_pending_host_party = 0;
        g_lan_party_join_sent = 0;
        g_lan_host_xsession_valid = 0;
        g_lan_host_session_id = 0;
        g_lan_found_ip[0] = 0;
        g_lan_join_explicit_ip = 0;
        g_lan_client_match_id = 0;
        g_remote_party_present = 0;
        g_remote_human_entered = 0;
        if (was_client || was_host) {
            uint8_t act = ld8(party + 0x4419);
            uint8_t hst = ld8(party + 0x4418);
            if ((was_client && act && !hst) || (was_host && act)) {
                static uint64_t *s_reason;
                static uint64_t *s_zero;
                if (!s_reason) s_reason = (uint64_t *)rt_galloc(64, 16);
                if (!s_zero)   s_zero   = (uint64_t *)rt_galloc(16, 16);
                memset(s_reason, 0, 64);
                *s_zero = 0;
                Ctx sv = *c;
                c->x[0] = (uint64_t)(uintptr_t)s_reason;
                c->x[1] = (uint64_t)(uintptr_t)s_zero;
                c->x[2] = 0x17;
                c->x[30] = 0;
                rt_call(c, IMG(FN_Party_MakeLeaveReason));
                c->x[0] = party;
                c->x[1] = (uint64_t)(uintptr_t)s_reason;
                c->x[30] = 0;
                rt_call(c, IMG(FN_Party_Leave));
                *c = sv;
                fprintf(stderr, "[452-lan] %s called real engine Party_Leave 0x1610b78 (active now=%u host now=%u)\n",
                        was_host ? "host" : "client",
                        (unsigned)ld8(party + 0x4419), (unsigned)ld8(party + 0x4418));
                fflush(stderr);
            }
            if (was_client && was_remote && wzm452_client0_state() >= 1) {
                wzm452_queue_lobby();
            }
        }
        g_lan_role = LAN452_OFF;
        g_lan_remote_connect = 0;
        snprintf(g_lan_status, sizeof g_lan_status, "LEFT LAN (OFFLINE)");
    }
}

static void lan452_tick(Ctx *c) {
    double now = now_ms_452();

    /* 1. One-shot env trigger: WZM_LAN_ROLE=host|client (+ optional WZM_LAN_PORT, WZM_LAN_HOST) */
    static int lan_env_done;
    if (!lan_env_done) {
        const char *role = getenv("WZM_LAN_ROLE");
        if (role && *role) {
            uint32_t cdni_st = ld32(IMG(G_cdniState));
            uint32_t cls = ld32(IMG(G_clsState));
            uint8_t mode = ld8(IMG(G_gameMode));
            if (cdni_st == 24 && cls >= 2 && mode >= 10) {
                lan_env_done = 1;
                int port = lan452_bdnet_start_port();
                if (!strcmp(role, "host")) {
                    char buf[64];
                    snprintf(buf, sizeof buf, "host:%d", port);
                    lan452_exec_cmd(c, buf);
                } else if (!strcmp(role, "client")) {
                    const char *he = getenv("WZM_LAN_HOST");
                    if (he && *he) {
                        char buf[64];
                        snprintf(buf, sizeof buf, "join:%s", he);
                        lan452_exec_cmd(c, buf);
                    } else {
                        lan452_exec_cmd(c, "scan");
                        g_lan_auto_join = 1;
                    }
                }
            }
        } else {
            lan_env_done = 1;
        }
    }

    /* 2. Live file trigger: wzm_lan.flag ("host 28960", "scan", "join 127.0.0.1", "leave") */
    FILE *lf = fopen("wzm_lan.flag", "rb");
    if (lf) {
        char line[128] = {0};
        if (fgets(line, sizeof line, lf)) {
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' || line[len - 1] == ' '))
                line[--len] = 0;
            fclose(lf);
            remove("wzm_lan.flag");
            const char *cmd = line;
            if (!strncmp(cmd, "lan:", 4)) cmd += 4;
            if (*cmd) lan452_exec_cmd(c, cmd);
        } else {
            fclose(lf);
            remove("wzm_lan.flag");
        }
    }

    /* 3. Drain queued commands from Overlay / UI thread */
    for (;;) {
        char cmd[128] = {0};
        while (__atomic_test_and_set(&g_lan_cmd_mu, __ATOMIC_ACQUIRE)) {}
        if (g_lan_cmd_head != g_lan_cmd_tail) {
            snprintf(cmd, sizeof cmd, "%s", g_lan_cmd_q[g_lan_cmd_head]);
            g_lan_cmd_head = (g_lan_cmd_head + 1) & 7;
        }
        __atomic_clear(&g_lan_cmd_mu, __ATOMIC_RELEASE);
        if (!cmd[0]) break;
        lan452_exec_cmd(c, cmd);
    }

    if (g_lan_role == LAN452_OFF) return;

    lan452_enforce_systemlink_dvars();

    /* Ensure pending Host party startup or leave fires on the main thread */
    if ((g_lan_role == LAN452_HOST && g_lan_pending_host_party) || g_lan_pending_leave)
        lan452_session_tick(c);

    /* 4. Periodic real engine party state diagnostic log */
    if (now - g_lan_last_status_log_ms >= 3000.0) {
        g_lan_last_status_log_ms = now;
        int act = 0, hst = 0;
        int mem = lan452_lobby_party_members(&act, &hst);
        uint64_t pj = ld64(IMG(GOT_partyJoin));
        uint32_t pj_st = (pj && !IsBadReadPtr((void *)(uintptr_t)(pj + 0x10110), 0x20)) ? ld32(pj) : 0xffffffffu;
        uint8_t xs_cur[LAN452_XSESSION_SIZE];
        memset(xs_cur, 0, sizeof xs_cur);
        if (!IsBadReadPtr((void *)(uintptr_t)IMG(G_lobbyParty), sizeof xs_cur))
            memcpy(xs_cur, (const void *)(uintptr_t)IMG(G_lobbyParty), sizeof xs_cur);
        fprintf(stderr, "[452-lan] status role=%d party(active=%d host=%d members=%d limit=%u xs=%d) gm=%u pj_st=%u clc0=%u remote=%d\n",
                g_lan_role, act, hst, mem, ld32(IMG(G_lobbyParty + 0x4410)), lan452_xsession_nonzero(xs_cur),
                (unsigned)ld8(IMG(0xb426738ull)), pj_st, wzm452_client0_state(), g_lan_remote_connect);
        fflush(stderr);
        if (g_lan_role == LAN452_HOST) lan452_refresh_host_payload(NULL);
        else if (g_lan_role == LAN452_CLIENT && act && !hst) {
            snprintf(g_lan_status, sizeof g_lan_status, "IN PARTY (%d members | %s %s)",
                     mem, g_lan_sync.map[0] ? g_lan_sync.map : "nuketown",
                     g_lan_sync.mode[0] ? g_lan_sync.mode : "tdm");
        }
    }

    /* 5. Discovery-only UDP packet pump (strictly UDP 28970-28999: getinfo <-> inforesponse) */
    if (g_lan_disc_sock >= 0) {
        for (int iter = 0; iter < 16; iter++) {
            char pkt[1500];
            struct sockaddr_in src;
            socklen_t sl = sizeof src;
            ssize_t n = recvfrom(g_lan_disc_sock, pkt, sizeof(pkt) - 1, 0, (struct sockaddr *)&src, &sl);
            if (n <= 0) break;
            pkt[n] = 0;
            if (n < 5 || (uint8_t)pkt[0] != 0xff || (uint8_t)pkt[1] != 0xff ||
                (uint8_t)pkt[2] != 0xff || (uint8_t)pkt[3] != 0xff)
                continue;
            const char *body = pkt + 4;
            uint32_t hip = ntohl(src.sin_addr.s_addr);
            uint16_t sport = ntohs(src.sin_port);
            if (wzmnet_map_src(&hip, &sport)) {
                src.sin_addr.s_addr = htonl(hip);
                src.sin_port = htons(sport);
            }
            char sip[48] = {0};
            inet_ntop(AF_INET, &src.sin_addr, sip, sizeof sip);

            if (g_lan_role == LAN452_HOST) {
                if (!strncmp(body, "getinfo", 7)) {
                    if (sport == 0 || (hip == 0x7f000001u && (int)sport == g_lan_disc_port))
                        continue;
                    /* Rate-limit unauthenticated UDP discovery replies (<=5/s) to prevent reflection amplification. */
                    if (g_lan_disc_reply_ms > 0.0 && (now - g_lan_disc_reply_ms) < 200.0)
                        continue;
                    g_lan_disc_reply_ms = now;
                    fprintf(stderr, "[452-lan] host rx discovery getinfo from %s:%u\n", sip, sport);
                    fflush(stderr);
                    lan452_send_discovery_info(&src);
                }
            } else if (g_lan_role == LAN452_CLIENT) {
                if (!strncmp(body, "inforesponse\n", 13)) {
                    if (g_lan_auto_join && g_lan_join_explicit_ip && g_lan_host_ip[0] &&
                        strcmp(sip, g_lan_host_ip) != 0)
                        continue;
                    const char *info = body + 13;
                    const char *wzm = NULL;
                    size_t wlen = lan452_info_val(info, "wzm", &wzm);
                    const char *hn = NULL;
                    size_t hnl = lan452_info_val(info, "hostname", &hn);
                    char hbuf[48] = "WZM-452-HOST";
                    if (hnl) {
                        if (hnl >= sizeof hbuf) hnl = sizeof(hbuf) - 1;
                        memcpy(hbuf, hn, hnl);
                        hbuf[hnl] = 0;
                    }
                    if (wlen) lan452_parse_wzm_payload(wzm, wlen, hbuf);

                    const char *xhex = NULL;
                    size_t xlen = lan452_info_val(info, "xsession", &xhex);
                    uint8_t xs_new[LAN452_XSESSION_SIZE];
                    int xs_ok = (xlen == LAN452_XSESSION_SIZE * 2) &&
                                lan452_hex_decode(xhex, xlen, xs_new, LAN452_XSESSION_SIZE) &&
                                lan452_xsession_nonzero(xs_new);
                    const char *session_hex = NULL;
                    size_t session_len = lan452_info_val(info, "sessionid", &session_hex);
                    if (session_len > 0 && session_len <= 16) {
                        char session_buf[17];
                        memcpy(session_buf, session_hex, session_len);
                        session_buf[session_len] = 0;
                        g_lan_host_session_id = strtoull(session_buf, NULL, 16);
                    }
                    if (xs_ok) {
                        int changed = !g_lan_host_xsession_valid || memcmp(g_lan_host_xsession, xs_new, LAN452_XSESSION_SIZE) != 0;
                        memcpy(g_lan_host_xsession, xs_new, LAN452_XSESSION_SIZE);
                        g_lan_host_xsession_valid = 1;
                        snprintf(g_lan_found_ip, sizeof g_lan_found_ip, "%s", sip);
                        g_lan_found_disc_port = sport;
                        if (changed) {
                            fprintf(stderr, "[452-lan] client discovered host '%s' (%s bdNet :%d) map=%s mode=%s state=%s match_id=%d (valid 0x6c XSESSION_INFO)\n",
                                    g_lan_sync.host_name, sip, g_lan_sync.bdnet_port,
                                    g_lan_sync.map, g_lan_sync.mode, g_lan_sync.state, g_lan_sync.match_id);
                            fprintf(stderr, "[452-lan] host party session id=0x%llx\n",
                                    (unsigned long long)g_lan_host_session_id);
                            fflush(stderr);
                        }
                        if (!g_lan_party_join_sent) {
                            snprintf(g_lan_status, sizeof g_lan_status, "FOUND %s (bdNet :%d | %s %s)",
                                     sip, g_lan_sync.bdnet_port, g_lan_sync.map, g_lan_sync.mode);
                            if (g_lan_auto_join) g_lan_pending_party_join = 1;
                        }
                    }

                    /* If Host is already in a match (join-in-progress or post-party-join) and Client has not
                     * connected to this match_id yet, queue real engine CL_Connect_Party (0x15e465c) — NEVER wzm452_queue_match! */
                    if (g_lan_host_xsession_valid && g_lan_party_join_sent &&
                        g_lan_sync.valid && !strcmp(g_lan_sync.state, "match") &&
                        g_lan_sync.match_id > 0 && g_lan_sync.match_id != g_lan_client_match_id &&
                        now - g_lan_party_join_ms >= 2000.0) {
                        g_lan_client_match_id = g_lan_sync.match_id;
                        wzm452_before_match_lua(c);
                        wzm452_capture_lua_assets(c);
                        g_lan_pending_cl_connect = 1;
                        fprintf(stderr, "[452-lan] client saw host active match_id=%d (%s %s) -> queuing real CL_Connect_Party (0x15e465c)\n",
                                g_lan_sync.match_id, g_lan_sync.map, g_lan_sync.mode);
                        fflush(stderr);
                    }
                }
            }
        }
    }

    /* 6. Client periodic discovery refresh (for finding Host or detecting when Host enters match) */
    if (g_lan_role == LAN452_CLIENT) {
        if ((!g_lan_host_xsession_valid && g_lan_auto_join && now - g_lan_last_scan_ms >= 1500.0) ||
            (g_lan_party_join_sent && !wzm452_is_in_match() && now - g_lan_last_scan_ms >= 2500.0)) {
            lan452_send_scan_probes();
        }
    }
}

/* ---------------- Survival wave director & BO6 shop native state ---------------- */
#define SURV452_MAXC 128

typedef struct {
    const char *id;
    const char *cat;   /* weapon | equipment | killstreak */
    const char *name;
    const char *wref;  /* primary weapon/equipment/streak ref for BG_GetWeaponForName */
    const char *wref2; /* fallback verified 4.5.2 ref */
    int         price;
} SurvItem452;

static const SurvItem452 g_surv_catalog[] = {
    /* BO6 / WZM 4.5.2 Weapons */
    { "ar_m4",        "weapon",     "M4 / XM4 ASSAULT RIFLE",  "iw9_ar_mike4_mp",        "iw9_ar_mike4_mp",        500  },
    { "smg_mp5",      "weapon",     "C9 / LACHMANN SUB SMG",   "iw9_sm_mpapa5_mp",       "iw9_sm_alpha57_mp",      400  },
    { "ar_holger",    "weapon",     "HOLGER 556 / KRIG AR",    "jup_jp01_ar_golf36_mp",  "iw9_ar_golf3_mp",        750  },
    { "br_basb",      "weapon",     "BAS-B / MODEL L RIFLE",   "jup_jp02_ar_bromeo805_mp","iw9_ar_golf3_mp",       900  },
    /* Equipment */
    { "eq_frag",      "equipment",  "FRAG GRENADE",            "frag_grenade_mp",        "iw9_pi_golf17_mp",       200  },
    { "eq_semtex",    "equipment",  "SEMTEX",                  "semtex_mp",              "iw9_pi_golf18_mp",       250  },
    { "eq_flash",     "equipment",  "FLASHBANG",               "flash_grenade_mp",       "iw9_pi_papa220_mp",      150  },
    { "eq_stim",      "equipment",  "STIM SHOT + AMMO REFILL", "stim_mp",                "iw9_ar_mike4_mp",        300  },
    /* Killstreaks */
    { "ks_uav",       "killstreak", "UAV RECON",               "radar_drone_overwatch",  "uav",                    600  },
    { "ks_airstrike", "killstreak", "PRECISION AIRSTRIKE",     "precision_airstrike",    "airstrike",              1000 },
    { "ks_sentry",    "killstreak", "SENTRY TURRET",           "sentry_gun",             "auto_drone",             1200 },
    { "ks_chopper",   "killstreak", "CHOPPER GUNNER",          "chopper_gunner",         "chopper",                2500 },
};

typedef struct {
    volatile int active;
    volatile int armed;
    int wave;
    int phase;              /* 0=intermission, 1=wave, 2=gameover */
    int kills_in_wave;
    int quota;
    int total_kills;
    int cash;
    int lives;
    int cap;
    int dmg_to_player_pct;
    int dmg_to_bot_pct;
    double intermission_end_ms;
    double banner_until_ms;
    double msg_until_ms;
    char banner[96];
    char last_msg[96];
    uint8_t parked[SURV452_MAXC];
    uint8_t has_orig[SURV452_MAXC];
    uint8_t was_alive[SURV452_MAXC];
    float   orig[SURV452_MAXC][3];
    double  last_hit_ms[SURV452_MAXC];
    int     active_bots;
    int     parked_bots;
    /* Queued server-frame actions */
    volatile int buy_lock;
    char buy_q[8][32];
    int  nbuy;
    volatile int killbot_req;
    volatile int nextwave_req;
    volatile int shop_toggle_req;
    volatile int shop_tab_req;
    volatile int shop_buy_idx_req;
    volatile int uav_active;
} Surv452;

static Surv452 g_surv;

static int surv452_quota(int w) { return 3 + w * 2; }                      /* W1=5, W2=7, W3=9 */
static int surv452_cap(int w, int total) {
    int c = 1 + w;
    if (total > 0 && c > total) c = total;
    return c < 1 ? 1 : c;
}
static int surv452_kill_cash(int w) { return 100 + 25 * (w - 1); }
static int surv452_wave_bonus(int w) { return 250 * w; }
static int surv452_dmg_in(int w) { int m = 60 + 15 * w; return m > 250 ? 250 : m; }
static int surv452_dmg_out(int w) { int m = 110 - 10 * w; return m < 35 ? 35 : m; }

static void surv452_banner(const char *txt, double secs) {
    snprintf(g_surv.banner, sizeof g_surv.banner, "%s", txt ? txt : "");
    g_surv.banner_until_ms = now_ms_452() + secs * 1000.0;
}

static void surv452_msg(const char *txt, double secs) {
    snprintf(g_surv.last_msg, sizeof g_surv.last_msg, "%s", txt ? txt : "");
    g_surv.msg_until_ms = now_ms_452() + secs * 1000.0;
}

static void surv452_reset(int arm) {
    memset(&g_surv, 0, sizeof g_surv);
    g_surv.armed = arm ? 1 : 0;
    if (!arm) return;
    g_surv.active = 1;
    g_surv.wave = 1;
    g_surv.phase = 1; /* start directly into Wave 1 once spawned */
    g_surv.quota = surv452_quota(1);
    g_surv.cap = surv452_cap(1, g_req_enemies);
    g_surv.cash = 500;
    g_surv.lives = 3;
    g_surv.dmg_to_player_pct = surv452_dmg_in(1);
    g_surv.dmg_to_bot_pct = surv452_dmg_out(1);
    surv452_banner("SURVIVAL // WAVE 1 INCOMING!", 5.0);
    fprintf(stderr, "[452-surv] Survival armed: Wave 1 (quota=%d cap=%d cash=$%d lives=%d dmg_in=%d%% dmg_out=%d%%)\n",
            g_surv.quota, g_surv.cap, g_surv.cash, g_surv.lives, g_surv.dmg_to_player_pct, g_surv.dmg_to_bot_pct);
    fflush(stderr);
}

static void surv452_start_wave(int w) {
    g_surv.wave = w;
    g_surv.phase = 1;
    g_surv.kills_in_wave = 0;
    g_surv.quota = surv452_quota(w);
    g_surv.cap = surv452_cap(w, g_req_enemies);
    g_surv.dmg_to_player_pct = surv452_dmg_in(w);
    g_surv.dmg_to_bot_pct = surv452_dmg_out(w);
    char b[96];
    snprintf(b, sizeof b, "WAVE %d STARTED // %d HOSTILES", w, g_surv.quota);
    surv452_banner(b, 4.5);
    fprintf(stderr, "[452-surv] WAVE %d STARTED (quota=%d cap=%d dmg_in=%d%% dmg_out=%d%% cash=$%d)\n",
            w, g_surv.quota, g_surv.cap, g_surv.dmg_to_player_pct, g_surv.dmg_to_bot_pct, g_surv.cash);
    fflush(stderr);
}

static void surv452_credit_kill(int bot_id) {
    if (!g_surv.active || g_surv.phase != 1) return;
    int award = surv452_kill_cash(g_surv.wave);
    g_surv.kills_in_wave++;
    g_surv.total_kills++;
    g_surv.cash += award;
    fprintf(stderr, "[452-surv] kill bot=%d wave=%d (%d/%d) +$%d -> cash=$%d\n",
            bot_id, g_surv.wave, g_surv.kills_in_wave, g_surv.quota, award, g_surv.cash);
    fflush(stderr);
    if (g_surv.kills_in_wave >= g_surv.quota) {
        int bonus = surv452_wave_bonus(g_surv.wave);
        g_surv.cash += bonus;
        g_surv.phase = 0; /* intermission */
        g_surv.intermission_end_ms = now_ms_452() + 8000.0;
        char b[96];
        snprintf(b, sizeof b, "WAVE %d CLEARED! +$%d  |  SHOP OPEN [B]", g_surv.wave, bonus);
        surv452_banner(b, 6.0);
        fprintf(stderr, "[452-surv] WAVE %d CLEARED! bonus=+$%d -> cash=$%d; intermission 8s before Wave %d\n",
                g_surv.wave, bonus, g_surv.cash, g_surv.wave + 1);
        fflush(stderr);
    }
}

void wzm452_surv_cmd(const char *cmd) {
    if (!cmd || !*cmd) return;
    if (!strncmp(cmd, "buy:", 4)) {
        const char *item_id = cmd + 4;
        const SurvItem452 *it = NULL;
        for (size_t i = 0; i < sizeof(g_surv_catalog) / sizeof(g_surv_catalog[0]); i++) {
            if (!strcmp(g_surv_catalog[i].id, item_id)) { it = &g_surv_catalog[i]; break; }
        }
        if (!it) {
            fprintf(stderr, "[452-surv] buy unknown item '%s'\n", item_id);
            fflush(stderr);
            return;
        }
        if (!g_surv.active) {
            fprintf(stderr, "[452-surv] buy ignored (survival inactive): %s\n", item_id);
            fflush(stderr);
            return;
        }
        if (g_surv.cash < it->price) {
            char m[96];
            snprintf(m, sizeof m, "INSUFFICIENT FUNDS: %s COSTS $%d (HAVE $%d)", it->name, it->price, g_surv.cash);
            surv452_msg(m, 4.0);
            fprintf(stderr, "[452-surv] buy REJECTED (insufficient funds): %s costs $%d, have $%d\n",
                    it->id, it->price, g_surv.cash);
            fflush(stderr);
            return;
        }
        g_surv.cash -= it->price;
        while (__atomic_test_and_set(&g_surv.buy_lock, __ATOMIC_ACQUIRE)) {}
        if (g_surv.nbuy < 8) {
            snprintf(g_surv.buy_q[g_surv.nbuy++], sizeof g_surv.buy_q[0], "%s", it->id);
        }
        __atomic_clear(&g_surv.buy_lock, __ATOMIC_RELEASE);
        char m[96];
        snprintf(m, sizeof m, "PURCHASED %s (-$%d) | CASH $%d", it->name, it->price, g_surv.cash);
        surv452_msg(m, 4.5);
        fprintf(stderr, "[452-surv] buy ACCEPTED: category=%s item=%s (%s) -$%d -> cash=$%d\n",
                it->cat, it->id, it->name, it->price, g_surv.cash);
        fflush(stderr);
    } else if (!strcmp(cmd, "nextwave")) {
        g_surv.nextwave_req = 1;
        fprintf(stderr, "[452-surv] nextwave requested\n");
        fflush(stderr);
    } else if (!strcmp(cmd, "killbot")) {
        g_surv.killbot_req++;
        fprintf(stderr, "[452-surv] killbot requested (pending=%d)\n", g_surv.killbot_req);
        fflush(stderr);
    } else if (!strcmp(cmd, "shop=toggle")) {
        g_surv.shop_toggle_req = 1;
    } else if (!strncmp(cmd, "shop=tab:", 9)) {
        g_surv.shop_tab_req = atoi(cmd + 9);
    } else if (!strncmp(cmd, "shop=buy:", 9)) {
        g_surv.shop_buy_idx_req = atoi(cmd + 9);
    } else if (!strncmp(cmd, "cash=", 5)) {
        g_surv.cash = atoi(cmd + 5);
        fprintf(stderr, "[452-surv] cash set to $%d\n", g_surv.cash);
        fflush(stderr);
    } else {
        fprintf(stderr, "[452-surv] cmd: %s\n", cmd);
        fflush(stderr);
    }
}

int wzm452_surv_is_active(void) { return g_surv.active; }

static void esc_lua_str(const char *src, char *dst, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; src && src[i] && j + 2 < cap; i++) {
        char ch = src[i];
        if (ch == '\'' || ch == '\\') dst[j++] = '\\';
        if ((unsigned char)ch >= 32 && (unsigned char)ch < 127) dst[j++] = ch;
    }
    dst[j] = 0;
}

int wzm452_surv_state_lua(char *buf, size_t cap) {
    double now = now_ms_452();
    const char *hud_style = rt_setting("game", "hud_style", "console");
    if (!hud_style || (strcmp(hud_style, "mobile") && strcmp(hud_style, "console"))) hud_style = "console";
    const char *phase = g_surv.phase == 0 ? "intermission" : (g_surv.phase == 2 ? "gameover" : "wave");
    int irest = 0;
    if (g_surv.phase == 0 && g_surv.intermission_end_ms > now)
        irest = (int)((g_surv.intermission_end_ms - now + 999.0) / 1000.0);
    int left = g_surv.quota - g_surv.kills_in_wave;
    if (left < 0) left = 0;
    char ban[160], msg[160];
    esc_lua_str(now < g_surv.banner_until_ms ? g_surv.banner : "", ban, sizeof ban);
    esc_lua_str(now < g_surv.msg_until_ms ? g_surv.last_msg : "", msg, sizeof msg);
    int stog = __atomic_exchange_n(&g_surv.shop_toggle_req, 0, __ATOMIC_SEQ_CST);
    int stab = __atomic_exchange_n(&g_surv.shop_tab_req, 0, __ATOMIC_SEQ_CST);
    int sbuy = __atomic_exchange_n(&g_surv.shop_buy_idx_req, 0, __ATOMIC_SEQ_CST);
    return snprintf(buf, cap,
        "{active=%s,wave=%d,phase='%s',enemiesLeft=%d,totalBots=%d,cash=%d,lives=%d,kills=%d,"
        "intermissionLeft=%d,banner='%s',lastMsg='%s',shopToggle=%d,shopTab=%d,shopBuyIdx=%d,hudStyle='%s'}",
        g_surv.active ? "true" : "false", g_surv.wave, phase, left, g_req_enemies,
        g_surv.cash, g_surv.lives, g_surv.total_kills, irest, ban, msg, stog, stab, sbuy, hud_style);
}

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
    case 'B':
        if (g_surv.active && wzm452_is_in_match()) {
            g_surv.shop_toggle_req = 1;
            return 1;
        }
        return 0;
    default: return 0;
    }
}

/* ---------------- Weak target callback overrides (runtime/rt.h) ---------------- */
void rt_target_request_resize(void) {
    g_gfx_dvars_dirty = 1;
    fprintf(stderr, "[452-gfx] render_scale update queued (%d%%)\n", rt_gfx_render_scale() ? rt_gfx_render_scale() : 100);
    fflush(stderr);
}

int rt_target_fps_apply(Ctx *c, int fps_limit) {
    int v = fps_limit ? fps_limit : 120; /* 0 = unlock mobile 30 FPS menu cap to 120 FPS */
    static int last_set = -1;
    int game = (int)(int32_t)ld32(IMG(G_frameRateTarget));
    if (v != last_set) {
        fprintf(stderr, "[452-gfx] frame-rate target: game %d -> %d (ini fps_limit=%d)\n", game, v, fps_limit);
        fflush(stderr);
        last_set = v;
    }
    st32(IMG(G_frameRateTarget), (uint32_t)v);
    if (c) c->x[19] = (uint32_t)v;
    return 0;
}

const char *rt_target_texture_quality_path(void) {
    return "/storage/emulated/0/Android/data/com.activision.callofduty.warzone/files/local-texture-quality.txt";
}

void rt_target_on_gfx_setting_changed(const char *key, const char *val) {
    g_gfx_dvars_dirty = 1;
    if (!key || !val) return;
    if (!strcmp(key, "cam3p")) {
        g_cam3p_enabled = atoi(val) != 0;
        fprintf(stderr, "[452-cam] 3rd-person camera (setting): %s\n", g_cam3p_enabled ? "ON" : "OFF");
        fflush(stderr);
    } else if (!strcmp(key, "fov") || !strcmp(key, "game_fov")) {
        g_fov_dirty = 1;
    }
}

int rt_target_overlay_action(const char *cmd) {
    if (!cmd || !*cmd) return 0;
    if (!strncmp(cmd, "play:", 5)) {
        char map[32] = "nuketown", mode[32] = "tdm";
        int en = 5, al = 2, df = 1, side = 0;
        sscanf(cmd + 5, "%31[^:]:%31[^:]:%d:%d:%d:%d", map, mode, &en, &al, &df, &side);
        request_match_452(map, mode, en, al, df);
        fprintf(stderr, "[452-ovl] play: map=%s mode=%s enemies=%d allies=%d diff=%d side=%d\n",
                map, mode, en, al, df, side);
        fflush(stderr);
        return 1;
    }
    if (!strcmp(cmd, "lobby")) {
        return wzm452_queue_lobby();
    }
    if (!strncmp(cmd, "lan:", 4)) {
        wzm452_lan_cmd(cmd + 4);
        return 1;
    }
    if (!strncmp(cmd, "surv:", 5)) {
        wzm452_surv_cmd(cmd + 5);
        return 1;
    }
    return 0;
}

void rt_target_overlay_status(char *buf, size_t cap) {
    if (!buf || !cap) return;
    if (g_surv.active && wzm452_is_in_match()) {
        snprintf(buf, cap, "SURVIVAL W%d | CASH $%d | LAN: %s", g_surv.wave, g_surv.cash, g_lan_status);
    } else if (wzm452_is_in_match()) {
        snprintf(buf, cap, "IN MATCH: %s (%s) | LAN: %s", g_req_map, g_req_mode_id, g_lan_status);
    } else {
        snprintf(buf, cap, "LOBBY READY | LAN: %s", g_lan_status);
    }
}

int wzm452_wanted_fov(void) {
    int f = rt_setting_int("graphics", "fov", -1);
    if (f < 60 || f > 120) f = rt_setting_int("game_graphics", "fov", -1);
    if (f < 60 || f > 120) f = 90;
    return f;
}

int wzm452_consume_fov_dirty(void) {
    return __atomic_exchange_n(&g_fov_dirty, 0, __ATOMIC_SEQ_CST);
}

typedef struct { uint64_t hash; uint64_t addr; uint32_t val; } GfxDvarEnt;
enum {
    DV_PRESET_A = 0, DV_PRESET_B, DV_FPS, DV_AA, DV_SMAA, DV_TEMPORAL,
    DV_UPSCALER, DV_SHARPEN, DV_TEX, DV_DETAIL, DV_SHADER, DV_SHADOWS,
    DV_FILTER, DV_AO, DV_AOQ, DV_DYN_A, DV_DYN_B, DV_PCT_A, DV_PCT_B,
    DV_COUNT
};
static GfxDvarEnt g_gfx_dvars[DV_COUNT] = {
    [DV_PRESET_A] = { 0x19e76c718fbb7351ull, 0, 6 },           /* preset = Native */
    [DV_PRESET_B] = { 0x1b1ba5e9ed47837eull, 0, 6 },
    [DV_FPS]      = { 0xcaa98f528ccd5f26ull, 0, 4 },           /* fps = Uncapped */
    [DV_AA]       = { 0xd2a2a59552643885ull, 0, 1 },           /* AA = SMAA */
    [DV_SMAA]     = { 0x7b374f8d8b8f7d8eull, 0, 1 },           /* SMAA quality */
    [DV_TEMPORAL] = { 0x5cd1f66da730bbcaull, 0, 2 },           /* Temporal AA (SMAA T2x) */
    [DV_UPSCALER] = { 0xfa96a2168c519506ull, 0, 1 },           /* Upscaler = CAS */
    [DV_SHARPEN]  = { 0xc56180de91339fecull, 0, 0x3f4ccccdu }, /* sharpen = 0.8f */
    [DV_TEX]      = { 0x791caebb225b800dull, 0, 2 },           /* Textures = Very High (never Ultra=1 which flickers) */
    [DV_DETAIL]   = { 0xe3f56fe404e467cbull, 0, 7 },           /* Lighting/Detail = Ultra */
    [DV_SHADER]   = { 0xb96259c923b7ac85ull, 0, 2 },           /* Shader Quality = High */
    [DV_SHADOWS]  = { 0x6d194d6c7f21172eull, 0, 3 },           /* Shadows = High (1..3) */
    [DV_FILTER]   = { 0xc89d1f42b13d341cull, 0, 5 },           /* Texture Filter = Aniso 16x */
    [DV_AO]       = { 0xa2745f0302a0d8dfull, 0, 1 },           /* Safe AO = GT AO (never 3 GT GI which crashes) */
    [DV_AOQ]      = { 0xaea2a028c757852full, 0, 2 },           /* AO Quality = High */
    [DV_DYN_A]    = { 0x80362e18112ccf7dull, 0, 0x3f800000u }, /* dynamic rescale = 1.0f */
    [DV_DYN_B]    = { 0xd3d2a87b1e1ae9acull, 0, 0x3f800000u },
    [DV_PCT_A]    = { 0x270baabe0eb3399eull, 0, 100 },         /* render_scale percent */
    [DV_PCT_B]    = { 0x0ba9243ff7e168cfull, 0, 100 },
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

static uint32_t float_bits_452(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

void wzm452_apply_gfx_dvars(void) {
    static double last_ms;
    static uint64_t cached_base;
    int gen = rt_settings_gen();
    double t = now_ms_452();
    int force = g_gfx_dvars_dirty || (gen != g_last_applied_gen);
    if (!force && (t - last_ms < 2000.0)) return;
    last_ms = t;

    if (!g_cam3p_inited) {
        g_cam3p_inited = 1;
        g_cam3p_enabled = rt_setting_int("game", "cam3p", 0) != 0;
    }

    /* Read live values from wzm_settings.ini; [graphics] preset (native60 | balanced | ultra)
     * chooses safe native-resolution defaults, and explicit [dvars] overrides always win. */
    const char *preset_env = getenv("WZM_GFX_PRESET");
    const char *gfx_preset = (preset_env && *preset_env) ? preset_env : rt_setting("graphics", "preset", "balanced");
    int is_n60 = !strcmp(gfx_preset, "native60");
    int is_ult = !strcmp(gfx_preset, "ultra");
    int pct = rt_gfx_render_scale();
    if (pct <= 0) pct = 100;
    int def_aa       = is_n60 ? 0 : (pct < 100 ? 2 : 1); /* 2 = SGSR 2, which also upscales */
    int def_smaa     = is_n60 ? 0 : 1;
    int def_temporal = is_ult ? 2 : 0;
    int def_upscaler = is_n60 ? 0 : 1;
    double def_sharp = is_n60 ? 0.0 : (is_ult ? 0.80 : 0.50);
    int def_detail   = is_n60 ? 3 : (is_ult ? 7 : 5);
    int def_shader   = is_n60 ? 1 : 2;
    int def_shadows  = is_n60 ? 1 : (is_ult ? 3 : 2);
    int def_filter   = is_n60 ? 3 : (is_ult ? 5 : 4);
    int def_ao       = is_ult ? 1 : 0;
    int def_aoq      = is_ult ? 2 : 0;

    int fps_lim = rt_gfx_fps_limit();
    uint32_t fps_enum = (fps_lim > 0 && fps_lim <= 30) ? 1u
                      : (fps_lim > 0 && fps_lim <= 45) ? 2u
                      : (fps_lim > 0 && fps_lim <= 60) ? 3u : 4u;
    int preset   = rt_setting_int("dvars", "19e76c718fbb7351", -1); if (preset < 0 || preset > 6) preset = 6;
    int aa       = rt_setting_int("dvars", "d2a2a59552643885", -1); if (aa < 0 || aa > 2) aa = def_aa;
    int smaa     = rt_setting_int("dvars", "7b374f8d8b8f7d8e", -1); if (smaa < 0 || smaa > 1) smaa = def_smaa;
    int temporal = rt_setting_int("dvars", "5cd1f66da730bbca", -1); if (temporal < 0 || temporal > 2) temporal = (aa == 1 ? def_temporal : 0);
    int upscaler = rt_setting_int("dvars", "fa96a2168c519506", -1); if (upscaler < 0 || upscaler > 2) upscaler = def_upscaler;
    float sharp  = (float)rt_setting_num("dvars", "c56180de91339fec", def_sharp);
    if (sharp < 0.0f) sharp = 0.0f; if (sharp > 1.0f) sharp = 1.0f;
    int tex      = rt_setting_int("dvars", "791caebb225b800d", -1);
    if (tex < 2 || tex > 6) tex = 2; /* Very High (2); avoid Ultra (1) which flickers */
    int detail   = rt_setting_int("dvars", "e3f56fe404e467cb", -1); if (detail < 0 || detail > 7) detail = def_detail;
    int shader   = rt_setting_int("dvars", "b96259c923b7ac85", -1); if (shader < 0 || shader > 2) shader = def_shader;
    int shadows  = rt_setting_int("dvars", "6d194d6c7f21172e", -1); if (shadows < 1 || shadows > 3) shadows = def_shadows;
    int filter   = rt_setting_int("dvars", "c89d1f42b13d341c", -1); if (filter < 0 || filter > 5) filter = def_filter;
    int ao       = rt_setting_int("dvars", "a2745f0302a0d8df", -1);
    if (ao < 0) ao = def_ao;
    if (ao > 1) ao = 1; /* clamp away from GT Bent Normals / GT Global Illum. (3 crashes matches) */
    int aoq      = rt_setting_int("dvars", "aea2a028c757852f", -1); if (aoq < 0 || aoq > 3) aoq = def_aoq;

    g_gfx_dvars[DV_PRESET_A].val = (uint32_t)preset;
    g_gfx_dvars[DV_PRESET_B].val = (uint32_t)preset;
    g_gfx_dvars[DV_FPS].val      = fps_enum;
    g_gfx_dvars[DV_AA].val       = (uint32_t)aa;
    g_gfx_dvars[DV_SMAA].val     = (uint32_t)smaa;
    g_gfx_dvars[DV_TEMPORAL].val = (uint32_t)temporal;
    g_gfx_dvars[DV_UPSCALER].val = (uint32_t)upscaler;
    g_gfx_dvars[DV_SHARPEN].val  = float_bits_452(sharp);
    g_gfx_dvars[DV_TEX].val      = (uint32_t)tex;
    g_gfx_dvars[DV_DETAIL].val   = (uint32_t)detail;
    g_gfx_dvars[DV_SHADER].val   = (uint32_t)shader;
    g_gfx_dvars[DV_SHADOWS].val  = (uint32_t)shadows;
    g_gfx_dvars[DV_FILTER].val   = (uint32_t)filter;
    g_gfx_dvars[DV_AO].val       = (uint32_t)ao;
    g_gfx_dvars[DV_AOQ].val      = (uint32_t)aoq;
    g_gfx_dvars[DV_PCT_A].val    = (uint32_t)pct;
    g_gfx_dvars[DV_PCT_B].val    = (uint32_t)pct;

    uint64_t pp = IMG(GOT_dvar_xblive_privatematch);
    if (IsBadReadPtr((void *)(uintptr_t)pp, 8)) return;
    uint64_t p1 = ld64(pp);
    if (!p1 || IsBadReadPtr((void *)(uintptr_t)p1, 8)) return;
    uint64_t dvars = ld64(p1);
    if (!dvars || IsBadReadPtr((void *)(uintptr_t)dvars, 0x58)) return;

    int resolved = 0;
    if (dvars != cached_base) {
        cached_base = dvars;
        for (size_t i = 0; i < DV_COUNT; i++) g_gfx_dvars[i].addr = find_dvar_addr(dvars, g_gfx_dvars[i].hash);
    }
    for (size_t i = 0; i < DV_COUNT; i++) {
        uint64_t a = g_gfx_dvars[i].addr;
        if (a) {
            st32(a + 0x28, g_gfx_dvars[i].val);
            st32(a + 0x38, g_gfx_dvars[i].val);
            resolved++;
        }
    }
    if (force) {
        g_gfx_dvars_dirty = 0;
        g_last_applied_gen = gen;
        g_fov_dirty = 1;
        int log_aniso = rt_setting("graphics", "anisotropy", NULL)
                      ? rt_setting_int("graphics", "anisotropy", 16)
                      : (is_n60 ? 4 : is_ult ? 16 : 8);
        fprintf(stderr,
                "[452-gfx] applied INI settings (%d/%d dvars, preset=%s): fps_limit=%d (enum=%u) render_scale=%d%% fov=%d "
                "aa=%d(smaa=%d,t=%d) shadows=%d shader=%d detail=%d tex=%d filter=%d ao=%d(q=%d) aniso=%d hud_style=%s\n",
                resolved, (int)DV_COUNT, gfx_preset, fps_lim, fps_enum, pct, wzm452_wanted_fov(),
                aa, smaa, temporal, shadows, shader, detail, tex, filter, ao, aoq,
                log_aniso, rt_setting("game", "hud_style", "console"));
        fflush(stderr);
    }
}

extern void wzm452_before_match_lua(Ctx *c);
int wzm452_is_flow_active(void) { return g_flow_active; }
int wzm452_is_frontend_room(void) { return g_frontend_room; }
int wzm452_is_mp_active(void)   { return g_mp_active || g_pending_match; }
int wzm452_is_in_match(void) {
    return (g_mp_active || g_lan_remote_connect) && (g_human_entered || g_lan_remote_connect) && !g_frontend_room && wzm452_client0_state() == 8;
}
int rt_target_in_frontend(void) {
    return !wzm452_is_in_match();
}

/* Mark optional Verdansk (maps_sierra / wz2_sierra) file registry records as installed offline.
 * Root at IMG(0x575a880), u16 count at +0x22, table at +0x50, stride 0x78 (inline name at +0, installed u8 at +0x50). */
static void wzm452_ensure_packs_installed(void) {
    static double last_ms;
    static int logged_summary;
    double t = now_ms_452();
    if (last_ms > 0 && t - last_ms < 2000.0) return;
    last_ms = t;

    uint64_t root_slot = IMG(G_packRegistry);
    if (IsBadReadPtr((void *)(uintptr_t)root_slot, 8)) return;
    uint64_t root = ld64(root_slot) & 0x00ffffffffffffffull;
    if (!root || root < 0x10000ull || IsBadReadPtr((void *)(uintptr_t)root, 0x60)) return;
    uint16_t count = ld16(root + 0x22);
    uint64_t table = ld64(root + 0x50) & 0x00ffffffffffffffull;
    if (!table || table < 0x10000ull || count == 0 || count > 20000) return;
    if (IsBadReadPtr((void *)(uintptr_t)table, 0x78)) return;

    int sierra_matched = 0, sierra_set = 0, other_uninstalled = 0;
    for (uint16_t i = 0; i < count; i++) {
        uint64_t rec = table + (uint64_t)i * 0x78ull;
        if ((i & 255) == 0 && IsBadWritePtr((void *)(uintptr_t)rec, 0x78)) break;
        const char *nm = (const char *)(uintptr_t)rec;
        if (nm[0] == 0) continue;
        if (strstr(nm, "sierra") != NULL || strstr(nm, "escape4") != NULL || strstr(nm, "br_") != NULL) {
            sierra_matched++;
            if (ld8(rec + 0x50) != 1) {
                st8(rec + 0x50, 1);
                sierra_set++;
            }
        } else if (!logged_summary && ld8(rec + 0x50) != 1) {
            other_uninstalled++;
            if (other_uninstalled <= 10) {
                fprintf(stderr, "[452-pack] other uninstalled rec[%u]: %.79s\n", (unsigned)i, nm);
            }
        }
    }
    if (sierra_set > 0 || (!logged_summary && sierra_matched > 0)) {
        fprintf(stderr, "[452-pack] registry count=%u pack_matched=%d marked_installed=%d other_uninstalled=%d\n",
                (unsigned)count, sierra_matched, sierra_set, other_uninstalled);
        fflush(stderr);
        logged_summary = 1;
    }
}

/* ---------------- Battle Royale 4.5.2 subsystem (fixed drop, bot guns, death drops, downed protection) ---------------- */
#define BR452_MAXC 128
#define BR452_WDESC_SZ 0x46u
#define BR452_WMAP_STRIDE 0x48u
#define BR452_USERCMD_SZ 0x268u
#define BR452_USERCMD_WEAP_OFF 0x40u
#define BR452_PS_TEAM 0x7f20

typedef struct {
    int16_t id;
    uint8_t n;
    float pos[3];
    uint8_t desc[3][0x48];
} BrDrop452;

static uint32_t g_br_cfg[2048]; /* [0]=on, [1]=squads, [2]=verdansk, [16+id*8..]=per-client, [600+team]=slots */
static uint8_t g_br_settled[BR452_MAXC];
static int32_t g_br_grounded[BR452_MAXC];
static int32_t g_br_last_clock = -1;
static uint8_t g_br_cmd[BR452_MAXC][BR452_USERCMD_SZ];
static struct { uint16_t id; uint8_t desc[0x48]; const char *ref; } g_br_guns[16];
static int g_br_nguns, g_br_guns_done;
static int g_br_pistol_class = -1; /* the modes hand out different pistols */

static uint8_t g_brdd_desc[BR452_MAXC][3][0x48];
static uint8_t g_brdd_n[BR452_MAXC];
static int32_t g_brdd_t[BR452_MAXC];
static uint8_t g_brdd_alive[BR452_MAXC];
static BrDrop452 g_brdd_q[32];
static int g_brdd_qn;
static volatile long g_brdd_lock;
static int g_br_squad_size = 2;

static int br452_enabled(void) {
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("WZM_BR_LAB");
        on = !(e && !strcmp(e, "0"));
    }
    return on;
}

static void br452_clear_guns(void) {
    for (int i = 0; i < BR452_MAXC; i++) {
        g_br_grounded[i] = -1;
        g_br_settled[i] = 0;
        g_brdd_n[i] = 0;
        g_brdd_t[i] = 0;
        g_brdd_alive[i] = 0;
    }
    g_br_nguns = 0;
    g_br_guns_done = 0;
    g_br_pistol_class = -1;
    g_br_last_clock = -1;
    g_brdd_qn = 0;
}

static void br452_reset(const char *eng_map, int total_bots, int allies) {
    memset(g_br_cfg, 0, sizeof g_br_cfg);
    br452_clear_guns();
    int squad = (allies >= 1) ? (allies + 1) : 2;
    if (squad < 1) squad = 1;
    if (squad > 4) squad = 4;
    g_br_squad_size = squad;
    int players = total_bots + 1;
    int squads = (players + squad - 1) / squad;
    if (squads < 2) squads = 2;
    if (squads > 60) squads = 60;
    int is_verdansk = (eng_map && strstr(eng_map, "sierra") != NULL);
    int is_rebirth = (eng_map && strstr(eng_map, "escape4") != NULL);
    g_br_cfg[1] = (uint32_t)squads;
    g_br_cfg[2] = (uint32_t)is_verdansk;
    g_br_cfg[0] = (uint32_t)(g_is_br && br452_enabled() && (is_verdansk || is_rebirth));
    fprintf(stderr, "[452-br] reset: active=%u map=%s squads=%d squad_size=%d (%s)\n",
            g_br_cfg[0], eng_map ? eng_map : "?", squads, squad, is_verdansk ? "Verdansk" : (is_rebirth ? "Rebirth" : "other"));
    fflush(stderr);
}

/* Rumble is two teams with respawns: the game drops everybody over its own area. */
static int br452_is_rumble(void) { return g_is_br && !strncmp(g_req_mode_id, "rumble", 6); }

/* Dvars the online playlists set. Offline nobody registers them, and the scripts fall back to paths that need the server. */
static void br452_script_dvars(Ctx *c) {
    static const struct { uint64_t hash; int32_t val; const char *what; } D[] = {
        { 0xdd208e4b059eae0full, 1, "placement and match summary when the squad is out, instead of a black screen" },
        { 0x98ad200418c78f99ull, 0, "no Plunder extraction helicopter, its model is not in the maps" },
        { 0xddfa90008c99da3cull, 1, "Plunder always has the circle, without it the bots' landing script never ends" },
    };
    for (size_t i = 0; i < sizeof D / sizeof *D; i++) {
        c->x[0] = D[i].hash; c->x[1] = (uint32_t)D[i].val; c->x[2] = 0x80000000u; c->x[3] = 0x7fffffffu;
        c->x[4] = 0; c->x[5] = 0; c->x[30] = 0;
        rt_call(c, IMG(FN_Dvar_RegisterInt));
        uint64_t dv = c->x[0];
        if (!dv || IsBadWritePtr((void *)(uintptr_t)dv, 0x58)) continue;
        /* a dvar the scripts registered before keeps its own value */
        st32(dv + 0x28, (uint32_t)D[i].val);
        st32(dv + 0x38, (uint32_t)D[i].val);
        fprintf(stderr, "[452-br] dvar %016llx = %d: %s\n", (unsigned long long)D[i].hash, D[i].val, D[i].what);
    }
    fflush(stderr);
}

static int32_t br452_now(void) {
    uint64_t lv = ld64(IMG(GOT_level));
    if (!lv || IsBadReadPtr((void *)(uintptr_t)(lv + 0x7c), 4)) return 0;
    return (int32_t)ld32(lv + 0x7c);
}

static uint64_t br452_ent(int id) {
    if (id < 0 || id >= BR452_MAXC) return 0;
    uint64_t p = ld64(IMG(GOT_gEntities));
    if (!p || IsBadReadPtr((void *)(uintptr_t)p, 8)) return 0;
    uint64_t base = ld64(p);
    if (!base || base < 0x10000ull || base >= 0x0001000000000000ull) return 0;
    uint64_t e = base + (uint64_t)id * 0x6f0ull;
    if (IsBadReadPtr((void *)(uintptr_t)e, 0x200)) return 0;
    return e;
}

static int br452_is_downed(uint64_t ps) {
    /* 4.5.2 gclient_s->lastStand boolean byte at +0xffa8 (set in 0x29a3420, equiv of 3.10 +0x8824) */
    if (!ps || IsBadReadPtr((void *)(uintptr_t)(ps + 0xffa8), 1)) return 0;
    return ld8(ps + 0xffa8) != 0;
}

static uint64_t br452_call(Ctx *c, uint64_t off, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3) {
    c->x[0] = a0; c->x[1] = a1; c->x[2] = a2; c->x[3] = a3; c->x[30] = 0;
    rt_call(c, IMG(off));
    return c->x[0];
}

static uint64_t br452_call7(Ctx *c, uint64_t off, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5, uint64_t a6) {
    c->x[0] = a0; c->x[1] = a1; c->x[2] = a2; c->x[3] = a3; c->x[4] = a4; c->x[5] = a5; c->x[6] = a6; c->x[30] = 0;
    rt_call(c, IMG(off));
    return c->x[0];
}

static uint32_t br452_weapon_limit(void) {
    if (IsBadReadPtr((void *)(uintptr_t)IMG(G_weaponCount), 4)) return 2048;
    uint32_t lim = ld32(IMG(G_weaponCount));
    return (lim > 0 && lim < 65536) ? lim : 2048;
}

static uint16_t br452_wmap_limit(void) {
    if (!IsBadReadPtr((void *)(uintptr_t)IMG(G_weaponMapLimit), 2)) {
        uint16_t v = ld16(IMG(G_weaponMapLimit));
        if (v > 0) return v;
    }
    return 511;
}

static int br452_weapon_class(Ctx *c, uint64_t w) {
    return (int)(int32_t)br452_call(c, FN_BG_GetWeaponClass, w, 0, 0, 0);
}

static int br452_firearm(Ctx *c, uint64_t w) {
    if (!w || IsBadReadPtr((void *)(uintptr_t)w, 2)) return 0;
    uint16_t id = ld16(w);
    if (!id || id > br452_weapon_limit()) return 0;
    int k = br452_weapon_class(c, w);
    return k >= 1 && k <= 6;
}

static int br452_weapon_has_model(unsigned wid) {
    if (!wid || wid > br452_weapon_limit()) return 0;
    uint64_t t = ld64(IMG(GOT_weaponDefs));
    if (!t || IsBadReadPtr((void *)(uintptr_t)(t + (uint64_t)wid * 8), 8)) return 0;
    uint64_t d = ld64(t + (uint64_t)wid * 8);
    if (!d || IsBadReadPtr((void *)(uintptr_t)(d + 0x3b8), 8)) return 0;
    return ld64(d + 0x3b0) != 0;
}

static uint64_t br452_inv(uint64_t entries, unsigned h) {
    return entries + (uint64_t)h * BR452_WMAP_STRIDE + 2;
}

static void br452_teleport(Ctx *c, uint64_t ent, float *p, float *ang) {
    br452_call(c, FN_G_TeleportEntity, 0, ent, (uint64_t)(uintptr_t)p, (uint64_t)(uintptr_t)ang);
}

static void br452_dd_snap(Ctx *c, int id, uint64_t ps, int now) {
    if (g_brdd_t[id] && now - g_brdd_t[id] < 1000 && now >= g_brdd_t[id]) return;
    g_brdd_t[id] = now ? now : 1;
    uint64_t map = br452_call(c, FN_BgWeaponMap_Get, 0, 0, 0, 0);
    if (!map || IsBadReadPtr((void *)(uintptr_t)(map + 8), 8)) return;
    uint64_t entries = ld64(map + 8);
    if (!entries) return;
    uint16_t lim = br452_wmap_limit();
    int n = 0;
    for (int i = 0; i < 15 && n < 3; i++) {
        uint16_t h = ld16(ps + 0x12d8 + 2 * (uint64_t)i);
        if (!h || h >= lim) continue;
        uint64_t o = br452_inv(entries, h);
        if (IsBadReadPtr((void *)(uintptr_t)o, BR452_WDESC_SZ)) continue;
        if (!br452_firearm(c, o) || !br452_weapon_has_model(ld16(o))) continue;
        memset(g_brdd_desc[id][n], 0, sizeof g_brdd_desc[id][n]);
        memcpy(g_brdd_desc[id][n], (const void *)(uintptr_t)o, BR452_WDESC_SZ);
        n++;
    }
    g_brdd_n[id] = (uint8_t)n;
}

static void br452_dd_died(int id, const float *pos) {
    if (!g_brdd_n[id]) return;
    while (__atomic_exchange_n(&g_brdd_lock, 1, __ATOMIC_ACQUIRE)) {
        while (g_brdd_lock) {}
    }
    if (g_brdd_qn < 32) {
        BrDrop452 *d = &g_brdd_q[g_brdd_qn++];
        d->id = (int16_t)id;
        d->n = g_brdd_n[id];
        for (int j = 0; j < 3; j++) d->pos[j] = pos[j];
        memcpy(d->desc, g_brdd_desc[id], sizeof d->desc);
    }
    g_brdd_n[id] = 0;
    g_brdd_t[id] = 0;
    __atomic_store_n(&g_brdd_lock, 0, __ATOMIC_RELEASE);
}

static void br452_dd_run(Ctx *c) {
    if (!g_brdd_qn) return;
    BrDrop452 q[32];
    int n;
    while (__atomic_exchange_n(&g_brdd_lock, 1, __ATOMIC_ACQUIRE)) {
        while (g_brdd_lock) {}
    }
    n = g_brdd_qn;
    memcpy(q, g_brdd_q, sizeof(BrDrop452) * (size_t)n);
    g_brdd_qn = 0;
    __atomic_store_n(&g_brdd_lock, 0, __ATOMIC_RELEASE);
    for (int k = 0; k < n; k++) {
        uint64_t ent = br452_ent(q[k].id);
        if (!ent) continue;
        int got = 0;
        for (int j = 0; j < q[k].n; j++) {
            uint8_t w[0x48];
            memcpy(w, q[k].desc[j], sizeof w);
            uint16_t wid = *(uint16_t *)w;
            if (!br452_weapon_has_model(wid)) continue;
            uint64_t item = br452_call7(c, FN_G_DropWeapon, ent, (uint64_t)(uintptr_t)w, 0, 0, 0, 0, 0);
            if (!item) item = br452_call(c, FN_G_SpawnWeaponItem, ent, (uint64_t)(uintptr_t)w, 0, 0);
            if (!item || IsBadWritePtr((void *)(uintptr_t)item, 0x24)) continue;
            if (ld32(item + 0x18) != 4) {
                float o[3];
                float a = (float)j * 2.094f + (float)q[k].id;
                o[0] = q[k].pos[0] + 28.0f * cosf(a);
                o[1] = q[k].pos[1] + 28.0f * sinf(a);
                o[2] = q[k].pos[2] + 20.0f;
                br452_call(c, FN_G_SetItemOrigin, item, (uint64_t)(uintptr_t)o, 1, 0);
                st32(item + 0x1c, (uint32_t)br452_now());
            }
            got++;
            static int nlog_dd;
            if (nlog_dd++ < 120) {
                fprintf(stderr, "[452-br] bot %d died: weapon %u dropped (item %#llx at %.0f %.0f %.0f)\n",
                        q[k].id, (unsigned)wid, (unsigned long long)item, q[k].pos[0], q[k].pos[1], q[k].pos[2]);
                fflush(stderr);
            }
        }
        if (!got) {
            static int nf;
            if (nf++ < 20) {
                fprintf(stderr, "[452-br] bot %d died: drop failed (%d guns)\n", q[k].id, q[k].n);
                fflush(stderr);
            }
        }
    }
}

static void br452_load_guns(Ctx *c) {
    static const char *refs[] = {
        "iw9_ar_mike4_mp", "iw9_ar_golf3_mp", "iw9_sm_beta_mp", "iw9_sm_mpapa5_mp",
        "iw9_sm_alpha57_mp", "iw9_pi_golf18_mp", "iw9_pi_swhiskey_mp", "iw9_pi_papa220_mp",
        "iw9_pi_decho_mp", "jup_jp01_ar_golf36_mp", "jup_jp02_ar_bromeo805_mp", "jup_jp04_sm_umike45_mp"
    };
    if (g_br_guns_done) return;
    uint8_t w[0x48];
    static const char pistol[] = "iw9_pi_golf17_mp";
    memset(w, 0, sizeof w);
    if (br452_call(c, FN_BG_ParseWeaponName, (uint64_t)(uintptr_t)pistol, (uint64_t)(uintptr_t)w, 0, 0) & 1u)
        g_br_pistol_class = br452_weapon_class(c, (uint64_t)(uintptr_t)w);
    for (unsigned i = 0; i < sizeof(refs) / sizeof(refs[0]) && g_br_nguns < 16; i++) {
        memset(w, 0, sizeof w);
        if (!(br452_call(c, FN_BG_ParseWeaponName, (uint64_t)(uintptr_t)refs[i], (uint64_t)(uintptr_t)w, 0, 0) & 1u)) continue;
        if (!br452_firearm(c, (uint64_t)(uintptr_t)w)) continue;
        g_br_guns[g_br_nguns].id = *(uint16_t *)w;
        memcpy(g_br_guns[g_br_nguns].desc, w, BR452_WDESC_SZ);
        g_br_guns[g_br_nguns].ref = refs[i];
        g_br_nguns++;
    }
    g_br_guns_done = 1;
    fprintf(stderr, "[452-br] bot starter guns: %d of %d resolved (pistol class %d)\n",
            g_br_nguns, (int)(sizeof(refs) / sizeof(refs[0])), g_br_pistol_class);
    fflush(stderr);
}

static void br452_place(Ctx *c, uint64_t ent) {
    if (!ent || IsBadReadPtr((void *)(uintptr_t)ent, 0x200)) return;
    int id = (int)(int16_t)ld16(ent);
    if (id < 0 || id >= BR452_MAXC) return;
    uint64_t ps = ld64(ent + 0x170);
    if (!ps || IsBadReadPtr((void *)(uintptr_t)ps, 0x9500)) return;
    int pm = (int)(int32_t)ld32(ps + 0x10);
    int hp = (int)(int32_t)ld32(ent + 0x1d8);
    float *pos = (float *)(uintptr_t)(ps + 0x48);
    int now = br452_now();

    if (id <= 1) {
        int dn = br452_is_downed(ps);
        static int lastpm[2] = { -9, -9 }, lasthp[2] = { -9, -9 }, lastdn[2] = { -9, -9 }, nlog = 0;
        if ((pm != lastpm[id] || (hp <= 0) != (lasthp[id] <= 0) || dn != lastdn[id]) && nlog++ < 80) {
            fprintf(stderr, "[452-br] trace client %d: pm=%d hp=%d downed=%d pos=%.0f,%.0f,%.0f t=%d\n",
                    id, pm, hp, dn, pos[0], pos[1], pos[2], now);
            fflush(stderr);
        }
        lastpm[id] = pm; lasthp[id] = hp; lastdn[id] = dn;
    }

    if (id >= 1) {
        if (hp <= 0) {
            if (g_brdd_alive[id]) {
                g_brdd_alive[id] = 0;
                br452_dd_died(id, pos);
            }
            return;
        }
        g_brdd_alive[id] = 1;
        if (g_br_cfg[16 + id * 8] == 3 || g_br_settled[id])
            br452_dd_snap(c, id, ps, now);
    }

    if (id < 1 || id >= 64) return;
    uint32_t *row = g_br_cfg + 16 + id * 8;
    if (pm == 1) {
        if (!row[0]) row[0] = 1;
        return;
    }
    if (pm != 0 || hp <= 0) return;
    float *saved = (float *)(row + 3);
    float floor_z = g_br_cfg[2] ? -2000.0f : 0.0f;

    if (row[0] == 2) {
        float z = *(float *)(uintptr_t)(ps + 0x50);
        float vz = *(float *)(uintptr_t)(ps + 0x5c);
        float dx = pos[0] - saved[0], dy = pos[1] - saved[1];
        if (z < floor_z || dx * dx + dy * dy > 250000.0f) { row[0] = 3; saved[2] = z; return; }
        if (br452_is_downed(ps) || (now - (int)row[6] > 500 && z < saved[2] - 10.0f && vz > -1.0f && vz < 1.0f)) {
            row[0] = 3; saved[2] = z; return;
        }
        if (now - (int)row[6] > 25000) { row[0] = 3; saved[2] = z; return; }
        float p[3] = { saved[0], saved[1], z - 1.0f };
        float ang[3] = { 0, 0, 0 };
        br452_teleport(c, ent, p, ang);
        *(float *)(uintptr_t)(ps + 0x54) = 0;
        *(float *)(uintptr_t)(ps + 0x58) = 0;
        *(float *)(uintptr_t)(ps + 0x5c) = vz;
        return;
    }
    if (row[0] != 1) return;
    if (br452_is_rumble()) { row[0] = 3; return; }

    unsigned team = ld8(ps + BR452_PS_TEAM);
    if (team < 1 || team > 60) team = (unsigned)((id / (g_br_squad_size > 0 ? g_br_squad_size : 2)) + 1);
    if (team > g_br_cfg[1]) team = ((team - 1) % g_br_cfg[1]) + 1;
    unsigned slot = g_br_cfg[600 + team]++;
    unsigned spots = g_br_cfg[1] < 16 ? g_br_cfg[1] : 16;
    unsigned grp = (team - 1) % spots, layer = (team - 1) / spots;
    int index = spots > 1 ? (int)((grp * 15 + (spots - 1) / 2) / (spots - 1)) : 0;
    float off = (float)layer * 400.0f;
    float p[3] = {
        (float)((index % 2) * 3000 - 1500 + (int)(slot % 2) * 90) + off,
        (float)((index / 2) * 3000 - 9000 + (int)(slot / 2) * 90),
        2200.0f
    };
    if (index == 15) { p[0] = -4500.0f + (float)((slot % 2) * 90) + off; p[1] = (float)((slot / 2) * 90); }
    if (g_br_cfg[2]) {
        p[0] = (float)((index % 4) * 10000 - 15000 + (int)(slot % 2) * 90) + off;
        p[1] = (float)((index / 4) * 10000 - 15000 + (int)(slot / 2) * 90);
        p[2] = 4000.0f;
    }
    if (!g_br_cfg[2] && (p[0] < -5000 || p[0] > 5000 || p[1] < -12000 || p[1] > 15000)) { row[0] = 3; return; }
    float ang[3] = { 0, 0, 0 };
    row[0] = 2; row[1] = team; row[2] = slot; row[6] = (uint32_t)now;
    for (int j = 0; j < 3; j++) saved[j] = p[j];
    br452_teleport(c, ent, p, ang);
    for (int j = 0; j < 3; j++) *(float *)(uintptr_t)(ps + 0x54 + 4 * (uint64_t)j) = 0;
    static int nlog_drop;
    if (nlog_drop++ < 64) {
        fprintf(stderr, "[452-br] drop: client %d squad %u slot %u at %.0f %.0f %.0f\n",
                id, team, slot, p[0], p[1], p[2]);
        fflush(stderr);
    }
}

static void br452_arm(Ctx *c, int id) {
    if (id < 1 || id >= BR452_MAXC || g_br_settled[id]) return;
    int now = br452_now();
    if (g_br_last_clock >= 0 && now + 5000 < g_br_last_clock) br452_clear_guns();
    g_br_last_clock = now;
    uint64_t ent = br452_ent(id);
    if (!ent) return;
    uint64_t ps = ld64(ent + 0x170);
    if (!ps || IsBadReadPtr((void *)(uintptr_t)ps, 0x9500)) return;
    uint32_t placement = g_br_cfg[16 + id * 8];
    if (placement != 3 || (int32_t)ld32(ent + 0x1d8) <= 0 || ld32(ps + 0x10) != 0 || br452_is_downed(ps)) {
        g_br_grounded[id] = -1;
        return;
    }
    if (g_br_grounded[id] < 0) g_br_grounded[id] = now;
    if (now - g_br_grounded[id] < 10000) return;

    uint64_t map = br452_call(c, FN_BgWeaponMap_Get, 0, 0, 0, 0);
    if (!map || IsBadReadPtr((void *)(uintptr_t)(map + 8), 8)) return;
    uint64_t entries = ld64(map + 8);
    if (!entries) return;
    br452_load_guns(c);
    if (!g_br_nguns) return;

    uint16_t lim = br452_wmap_limit();
    for (int i = 0; i < 15; i++) {
        uint16_t h = ld16(ps + 0x12d8 + 2 * (uint64_t)i);
        if (!h || h >= lim) continue;
        uint64_t owned = br452_inv(entries, h);
        if (IsBadReadPtr((void *)(uintptr_t)owned, 2)) continue;
        if (br452_firearm(c, owned) && br452_weapon_class(c, owned) != g_br_pistol_class) {
            g_br_settled[id] = 1;
            return;
        }
    }
    uint8_t w[0x48];
    int pick = rand() % g_br_nguns;
    memset(w, 0, sizeof w);
    memcpy(w, g_br_guns[pick].desc, BR452_WDESC_SZ);
    g_br_settled[id] = 1;
    uint64_t wp = (uint64_t)(uintptr_t)w;
    uint64_t gave = br452_call7(c, FN_G_GivePlayerWeapon, ps, 0, wp, 0, 0, 0, 0);
    int32_t slot = (int32_t)br452_call(c, FN_BG_FindWeaponSlot, map, ps, wp, 0);
    if (!(gave & 1u) || slot < 0) {
        fprintf(stderr, "[452-br] bot %d: starter %s rejected (gave=%llu slot=%d)\n",
                id, g_br_guns[pick].ref, (unsigned long long)gave, slot);
        fflush(stderr);
        return;
    }
    br452_call(c, FN_G_GiveWeaponMaxAmmo, ps, wp, 0, 0);
    uint64_t handler = br452_call(c, FN_BG_GetWeaponEventHandler, 0, 0, 0, 0);
    br452_call(c, FN_BG_EquipWeapon, map, ps, wp, handler);
    static int nlog_arm;
    if (nlog_arm++ < 64) {
        fprintf(stderr, "[452-br] bot %d: starter %s equipped (wid=%u slot=%d)\n",
                id, g_br_guns[pick].ref, (unsigned)g_br_guns[pick].id, slot);
        fflush(stderr);
    }
}

static uint64_t br452_command(Ctx *c, uint64_t ent, uint64_t cmd) {
    if (!ent || !cmd || IsBadReadPtr((void *)(uintptr_t)ent, 0x200) || IsBadReadPtr((void *)(uintptr_t)cmd, BR452_USERCMD_SZ)) return 0;
    int id = (int)(int16_t)ld16(ent);
    if (id < 1 || id >= BR452_MAXC || !g_br_settled[id] || g_br_cfg[16 + id * 8] != 3) return 0;
    uint64_t ps = ld64(ent + 0x170);
    if (!ps || IsBadReadPtr((void *)(uintptr_t)ps, 0x9500)) return 0;
    if ((int32_t)ld32(ent + 0x1d8) <= 0 || ld32(ps + 0x10) != 0 || br452_is_downed(ps)) return 0;
    uint64_t req = cmd + BR452_USERCMD_WEAP_OFF;
    uint16_t rid = ld16(req);
    if (rid && (rid > br452_weapon_limit() || br452_weapon_class(c, req) != 15)) return 0;
    uint64_t map = br452_call(c, FN_BgWeaponMap_Get, 0, 0, 0, 0);
    if (!map || IsBadReadPtr((void *)(uintptr_t)(map + 8), 8)) return 0;
    uint64_t entries = ld64(map + 8);
    if (!entries) return 0;
    uint16_t lim = br452_wmap_limit();
    uint64_t gun = 0, fallback = 0;
    for (int i = 0; i < 15 && !gun; i++) {
        uint16_t h = ld16(ps + 0x12d8 + 2 * (uint64_t)i);
        if (!h || h >= lim) continue;
        uint64_t owned = br452_inv(entries, h);
        if (IsBadReadPtr((void *)(uintptr_t)owned, BR452_WDESC_SZ)) continue;
        if (!br452_firearm(c, owned)) continue;
        if (br452_weapon_class(c, owned) != g_br_pistol_class) gun = owned;
        else fallback = owned;
    }
    if (!gun) gun = fallback;
    if (!gun) return 0;
    memcpy(g_br_cmd[id], (const void *)(uintptr_t)cmd, BR452_USERCMD_SZ);
    memcpy(g_br_cmd[id] + BR452_USERCMD_WEAP_OFF, (const void *)(uintptr_t)gun, BR452_WDESC_SZ);
    static int nlog_cmd;
    if (nlog_cmd++ < 20) {
        fprintf(stderr, "[452-br] bot %d: fists->gun fallback (req_wid=%u -> wid=%u)\n",
                id, (unsigned)rid, (unsigned)ld16(gun));
        fflush(stderr);
    }
    return (uint64_t)(uintptr_t)g_br_cmd[id];
}

/* ---------------- Survival server-frame helpers (called from ClientThink_real & G_Damage) ---------------- */
static void surv452_grant_item(Ctx *c, uint64_t ent, const char *item_id) {
    const SurvItem452 *it = NULL;
    for (size_t i = 0; i < sizeof(g_surv_catalog) / sizeof(g_surv_catalog[0]); i++) {
        if (!strcmp(g_surv_catalog[i].id, item_id)) { it = &g_surv_catalog[i]; break; }
    }
    if (!it || !ent) return;
    uint64_t ps = ld64(ent + 0x170);
    if (!ps || IsBadReadPtr((void *)(uintptr_t)ps, 0x9500)) return;

    if (!strcmp(it->cat, "weapon")) {
        /* Safe MP weapon grant: upgrade player damage tier + refill all carried weapons/mags via G_GiveWeaponMaxAmmo
         * (avoids BgWeaponMap::AddWeapon 0x2900e7c Com_Error on weapons not pre-registered in the MP fastfile). */
        uint64_t map = br452_call(c, FN_BgWeaponMap_Get, 0, 0, 0, 0);
        uint64_t entries = (map && !IsBadReadPtr((void *)(uintptr_t)(map + 8), 8)) ? ld64(map + 8) : 0;
        uint16_t lim = br452_wmap_limit();
        int nref = 0;
        for (int i = 0; i < 15 && entries; i++) {
            uint16_t h = ld16(ps + 0x12d8 + 2 * (uint64_t)i);
            if (!h || h >= lim) continue;
            uint64_t owned = br452_inv(entries, h);
            if (IsBadReadPtr((void *)(uintptr_t)owned, BR452_WDESC_SZ)) continue;
            uint8_t ow[0x48]; memset(ow, 0, sizeof ow);
            memcpy(ow, (const void *)(uintptr_t)owned, BR452_WDESC_SZ);
            br452_call(c, FN_G_GiveWeaponMaxAmmo, ps, (uint64_t)(uintptr_t)ow, 0, 0);
            nref++;
        }
        g_surv.dmg_to_bot_pct += 20;
        if (g_surv.dmg_to_bot_pct > 250) g_surv.dmg_to_bot_pct = 250;
        fprintf(stderr, "[452-surv] buy GRANTED weapon: %s (%s) refilled_slots=%d dmg_out=%d%%\n",
                it->id, it->name, nref, g_surv.dmg_to_bot_pct);
        fflush(stderr);
    } else if (!strcmp(it->cat, "equipment")) {
        /* Full health/armor boost + refill all carried weapons & tactical/lethal equipment via G_GiveWeaponMaxAmmo */
        if (!IsBadWritePtr((void *)(uintptr_t)(ent + 0x1d8), 4)) {
            int32_t cur_hp = (int32_t)ld32(ent + 0x1d8);
            int32_t target_hp = !strcmp(it->id, "eq_stim") ? 150 : 125;
            if (cur_hp < target_hp) st32(ent + 0x1d8, (uint32_t)target_hp);
        }
        uint64_t map = br452_call(c, FN_BgWeaponMap_Get, 0, 0, 0, 0);
        uint64_t entries = (map && !IsBadReadPtr((void *)(uintptr_t)(map + 8), 8)) ? ld64(map + 8) : 0;
        uint16_t lim = br452_wmap_limit();
        int nref = 0;
        for (int i = 0; i < 15 && entries; i++) {
            uint16_t h = ld16(ps + 0x12d8 + 2 * (uint64_t)i);
            if (!h || h >= lim) continue;
            uint64_t owned = br452_inv(entries, h);
            if (IsBadReadPtr((void *)(uintptr_t)owned, BR452_WDESC_SZ)) continue;
            uint8_t ow[0x48]; memset(ow, 0, sizeof ow);
            memcpy(ow, (const void *)(uintptr_t)owned, BR452_WDESC_SZ);
            br452_call(c, FN_G_GiveWeaponMaxAmmo, ps, (uint64_t)(uintptr_t)ow, 0, 0);
            nref++;
        }
        fprintf(stderr, "[452-surv] buy GRANTED equipment: %s (%s) refilled_slots=%d hp=%d\n",
                it->id, it->name, nref, (int32_t)ld32(ent + 0x1d8));
        fflush(stderr);
    } else if (!strcmp(it->cat, "killstreak")) {
        int ok = 1;
        int struck = 0;
        if (!strcmp(it->id, "ks_uav")) {
            g_surv.uav_active = 1;
            surv452_banner("UAV RECON ONLINE // HOSTILES TRACKED", 3.5);
        } else if (!strcmp(it->id, "ks_sentry")) {
            if (!IsBadWritePtr((void *)(uintptr_t)(ent + 0x1d8), 4)) st32(ent + 0x1d8, 200);
            surv452_banner("SENTRY TURRET DEPLOYED // ARMOR BOOSTED", 3.5);
        } else {
            /* Airstrike / Chopper Gunner: damage active non-parked wave bots */
            int max_hits = !strcmp(it->id, "ks_chopper") ? 4 : 2;
            for (int bid = 1; bid < SURV452_MAXC && struck < max_hits; bid++) {
                if (g_surv.parked[bid]) continue;
                uint64_t be = br452_ent(bid);
                if (!be || IsBadWritePtr((void *)(uintptr_t)(be + 0x1d8), 4)) continue;
                if ((int32_t)ld32(be + 0x1d8) > 0) {
                    st32(be + 0x1d8, 0);
                    g_surv.last_hit_ms[bid] = now_ms_452();
                    struck++;
                }
            }
            surv452_banner(!strcmp(it->id, "ks_chopper") ? "CHOPPER GUNNER ENGAGING!" : "PRECISION AIRSTRIKE INBOUND!", 3.5);
        }
        fprintf(stderr, "[452-surv] buy GRANTED killstreak: %s (resolved=%d struck=%d uav=%d)\n",
                it->id, ok, struck, g_surv.uav_active);
        fflush(stderr);
    }
}

static volatile int g_surv_think_mu;

static void surv452_client_think(Ctx *c, uint64_t ent) {
    if (!g_surv.active || !ent || IsBadReadPtr((void *)(uintptr_t)ent, 0x200)) return;
    int id = (int)(int16_t)ld16(ent);
    if (id < 0 || id >= SURV452_MAXC) return;
    uint64_t ps = ld64(ent + 0x170);
    if (!ps || IsBadReadPtr((void *)(uintptr_t)ps, 0x8000)) return;
    int32_t hp = (int32_t)ld32(ent + 0x1d8);
    uint32_t pm = ld32(ps + 0x10);
    int alive = (hp > 0 && pm == 0);
    double now = now_ms_452();

    if (id == 0) {
        /* Human death tracking */
        if (g_surv.was_alive[0] && !alive && g_surv.phase != 2) {
            if (g_surv.lives > 0) g_surv.lives--;
            fprintf(stderr, "[452-surv] player died -> lives remaining=%d\n", g_surv.lives);
            fflush(stderr);
            if (g_surv.lives <= 0) {
                g_surv.phase = 2;
                surv452_banner("GAME OVER // ALL LIVES LOST", 10.0);
                fprintf(stderr, "[452-surv] GAME OVER at Wave %d (total kills=%d)\n", g_surv.wave, g_surv.total_kills);
                fflush(stderr);
            }
        }
        g_surv.was_alive[0] = (uint8_t)alive;

        /* Intermission -> Next Wave timer */
        if (g_surv.phase == 0 && (now >= g_surv.intermission_end_ms || g_surv.nextwave_req)) {
            g_surv.nextwave_req = 0;
            surv452_start_wave(g_surv.wave + 1);
        }

        /* Process queued BO6 Shop grants */
        if (g_surv.nbuy > 0) {
            char item_id[32] = {0};
            while (__atomic_test_and_set(&g_surv.buy_lock, __ATOMIC_ACQUIRE)) {}
            if (g_surv.nbuy > 0) {
                snprintf(item_id, sizeof item_id, "%s", g_surv.buy_q[0]);
                for (int k = 1; k < g_surv.nbuy; k++) memcpy(g_surv.buy_q[k - 1], g_surv.buy_q[k], sizeof g_surv.buy_q[0]);
                g_surv.nbuy--;
            }
            __atomic_clear(&g_surv.buy_lock, __ATOMIC_RELEASE);
            if (item_id[0]) surv452_grant_item(c, ent, item_id);
        }

        /* Respawn bots that were downed via killbot after 1.2s so Wave 2/3/N always have active hostiles */
        if (g_surv.phase == 1) {
            for (int bid = 1; bid < SURV452_MAXC; bid++) {
                if (g_surv.last_hit_ms[bid] > 0.0 && (now - g_surv.last_hit_ms[bid]) >= 1200.0) {
                    uint64_t be = br452_ent(bid);
                    if (be && !IsBadWritePtr((void *)(uintptr_t)(be + 0x1d8), 4) && (int32_t)ld32(be + 0x1d8) <= 0) {
                        st32(be + 0x1d8, 100);
                        g_surv.last_hit_ms[bid] = 0.0;
                    }
                }
            }
        }

        /* Optional server-frame bot-kill trigger (exercises the exact alive->dead wave pipeline) */
        if (g_surv.killbot_req > 0 && g_surv.phase == 1) {
            int killed = 0;
            for (int pass = 0; pass < 2 && !killed; pass++) {
                for (int bid = 1; bid < SURV452_MAXC; bid++) {
                    if (pass == 0 && g_surv.parked[bid]) continue;
                    uint64_t be = br452_ent(bid);
                    if (!be || IsBadWritePtr((void *)(uintptr_t)(be + 0x1d8), 4)) continue;
                    if ((int32_t)ld32(be + 0x1d8) > 0) {
                        g_surv.parked[bid] = 0;
                        st32(be + 0x1d8, 0);
                        g_surv.last_hit_ms[bid] = now;
                        g_surv.killbot_req--;
                        killed = 1;
                        break;
                    }
                }
            }
        }
        return;
    }

    /* Enemy bot (id >= 1): thread-safe spawn capture, kill credit, and non-reentrant parking */
    while (__atomic_test_and_set(&g_surv_think_mu, __ATOMIC_ACQUIRE)) {}
    float *pos = (float *)(uintptr_t)(ps + 0x48);
    if (alive && !g_surv.parked[id] && !g_surv.has_orig[id] && pos[2] > -1000.0f) {
        g_surv.orig[id][0] = pos[0];
        g_surv.orig[id][1] = pos[1];
        g_surv.orig[id][2] = pos[2];
        g_surv.has_orig[id] = 1;
    }

    if (g_surv.was_alive[id] && !alive && !g_surv.parked[id] && g_surv.phase == 1) {
        surv452_credit_kill(id);
    }
    g_surv.was_alive[id] = (uint8_t)alive;

    /* Count currently active non-parked bots */
    int act = 0;
    for (int k = 1; k < SURV452_MAXC; k++) {
        if (g_surv.was_alive[k] && !g_surv.parked[k]) act++;
    }

    int should_park = (g_surv.phase != 1) || (g_surv.parked[id] ? (act >= g_surv.cap) : (act > g_surv.cap));
    if (alive && g_surv.has_orig[id]) {
        if (should_park) {
            if (!g_surv.parked[id]) {
                g_surv.parked[id] = 1;
                fprintf(stderr, "[452-surv] parked bot %d (wave=%d phase=%d cap=%d)\n",
                        id, g_surv.wave, g_surv.phase, g_surv.cap);
                fflush(stderr);
            }
            /* Hold parked bot cleanly above map without calling re-entrant SV_LinkEntity/teleport on worker threads */
            pos[0] = g_surv.orig[id][0];
            pos[1] = g_surv.orig[id][1];
            pos[2] = g_surv.orig[id][2] + 420.0f;
            *(float *)(uintptr_t)(ps + 0x54) = 0;
            *(float *)(uintptr_t)(ps + 0x58) = 0;
            *(float *)(uintptr_t)(ps + 0x5c) = 0;
        } else if (g_surv.parked[id]) {
            g_surv.parked[id] = 0;
            pos[0] = g_surv.orig[id][0];
            pos[1] = g_surv.orig[id][1];
            pos[2] = g_surv.orig[id][2];
            *(float *)(uintptr_t)(ps + 0x54) = 0;
            *(float *)(uintptr_t)(ps + 0x58) = 0;
            *(float *)(uintptr_t)(ps + 0x5c) = 0;
            fprintf(stderr, "[452-surv] released bot %d for Wave %d (cap=%d)\n",
                    id, g_surv.wave, g_surv.cap);
            fflush(stderr);
        }
    }
    __atomic_clear(&g_surv_think_mu, __ATOMIC_RELEASE);
}

/* Check file / env / overlay triggers on LUI frame */
void wzm452_poll_match_triggers(Ctx *c) {
    wzm452_ensure_packs_installed();
    lan452_tick(c);
    /* Apply party bot request once on LUI thread after local player enters world */
    if (g_lan_role == LAN452_OFF && !g_pending_lobby && g_human_entered && !g_frontend_room && !g_party_applied) {
        g_party_applied = 1;
        Ctx sv = *c;
        c->x[30] = 0; rt_call(c, IMG(FN_Party_GetActive)); /* getParty */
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
            rt_call(c, IMG(FN_Party_ApplyBotRequest));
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
        else if (saw_in_match && g_mp_active && !g_pending_match && !g_pending_lobby && cs0 < 5) {
            saw_in_match = 0;
            /* The engine shows its menu but starts no 3D lobby by itself, and the next match can only start from there. */
            int play = g_ov_play_pending;
            wzm452_queue_lobby();
            g_ov_play_pending = play;
            fprintf(stderr, "[452-match] match ended / left (clc0=%u) -> returned to frontend\n", cs0);
            fflush(stderr);
        }
    }
    if (cs0 == 8 && !g_class_sent && !g_frontend_room && (g_human_entered || g_lan_remote_connect)) {
        double t = now_ms_452();
        if (g_cl_state8_ms == 0) g_cl_state8_ms = t;
        else if (t - g_cl_state8_ms >= 3000.0) {
            g_class_sent = 1;
            if (!g_is_br) {
                Ctx sv = *c;
                c->x[0] = 0; c->x[1] = (uint64_t)(uintptr_t)g_class_sel_str; c->x[2] = (uint64_t)g_loadout_index; c->x[30] = 0;
                rt_call(c, IMG(FN_CL_SendMenuResponse));
                *c = sv;
                fprintf(stderr, "[452-match] sent class_select:%d\n", g_loadout_index);
                fflush(stderr);
            } else {
                fprintf(stderr, "[452-br] BR match live (clc0=8), bot spawning unlocked\n");
                fflush(stderr);
            }
        }
    }
    /* One-shot env auto-play trigger: WZM_AUTO_PLAY=nuketown:tdm:5:2:2 */
    static int auto_checked;
    if (!auto_checked) {
        auto_checked = 1;
        const char *ap = getenv("WZM_AUTO_PLAY");
        if (ap && *ap) {
            char map[32] = "nuketown", mode_s[32] = "tdm";
            int en = 5, al = 2, df = 2;
            sscanf(ap, "%31[^:]:%31[^:]:%d:%d:%d", map, mode_s, &en, &al, &df);
            request_match_452(map, mode_s, en, al, df);
        }
    }
    /* Hotkey quick-launch trigger (F6=Nuketown, F7=Crash, F8=Shipment) */
    const char *hmap = (const char *)g_hotkey_map;
    if (hmap) {
        g_hotkey_map = NULL;
        request_match_452(hmap, "tdm", 5, 2, 2);
    }
    /* Live file trigger: wzm_play.flag ("nuketown tdm 5 2 2" or "lobby") */
    FILE *f = fopen("wzm_play.flag", "rb");
    if (f) {
        char map[32] = "nuketown", mode[32] = "tdm";
        int en = 5, al = 2, df = 2;
        int nread = fscanf(f, "%31s %31s %d %d %d", map, mode, &en, &al, &df);
        fclose(f);
        remove("wzm_play.flag");
        if (nread >= 1) {
            if (!strcmp(map, "lobby") || !strcmp(map, "leave")) {
                wzm452_queue_lobby();
            } else {
                request_match_452(map, mode, en, al, df);
            }
        }
    }
    /* Start the match that was asked for once the lobby is live (CDNi idle, menu up, player in the lobby's world for 4 s).
     * From a running match, leave for the lobby first: this code runs inside the match's screen update, a map load waits
     * for the render thread to draw a frame, and the render thread draws none until that update is over. The picture
     * would stop for good. A match that is left as soon as the player enters it crashes, so that waits 10 s. */
    if (g_ov_play_pending && g_human_entered && !g_pending_lobby && !g_pending_match) {
        double in_world_ms = now_ms_452() - g_enter_world_ms;
        if (!g_frontend_room) {
            if (in_world_ms >= 10000.0) { wzm452_queue_lobby(); g_ov_play_pending = 1; }
        } else if (in_world_ms >= 4000.0 && ld32(IMG(G_cdniState)) == 24 && ld32(IMG(G_clsState)) >= 2 && ld8(IMG(G_gameMode)) == 10) {
            wzm452_capture_lua_assets(c);
            wzm452_queue_match(g_ov_play_map, g_ov_play_mode, g_ov_play_en, g_ov_play_al, g_ov_play_df);
        }
    }
}

/* cl = [[img+0x54bcfd8]][client]. Pitch is at cl+0x137dc and yaw at cl+0x137e0, each stored XOR t * (t + 2) with
 * t = key ^ (low 32 bits of the field address). The game changes the key at cl+0x138d0 as it runs, so decode, add and
 * encode belong on the thread that updates the view. */
static uint64_t client_active_452(int client) {
    if (client < 0 || client >= 4) return 0;
    uint64_t arr = ld64(IMG(GOT_clientActive));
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
    case FN_CL_InitWorldAndMap: { /* Pre-match world/map init: run the 11 real engine calls and skip inline 41KB Arxan block at 0x3a87724 */
        if (ld8(IMG(G_modeApplyGate)) == 1) {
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
            uint64_t mpp = ld64(IMG(GOT_dvar_mapname));
            uint64_t mdv = mpp ? ld64(mpp) : 0;
            c->x[0] = mdv ? ld64(mdv + 0x28) : 0; c->x[30] = 0; rt_call(c, IMG(0x2e411ecull));
            *c = sv;
        }
        st8(IMG(G_modeApplyGate), 0);
        return 1;
    }
    case FN_FrontEnd_StartLocalServer: { /* Local FrontEnd server start */
        if (g_mp_active) {
            fprintf(stderr, "[452-room] suppressed Local FrontEnd server start while MP match active\n");
            fflush(stderr);
            return 1;
        }
        if (g_lobby_clean_return) {
            g_lobby_clean_return = 0;
            /* Clear Com_Error notice banner state so returning to 3D lobby shows no sign-in NOTICE popup */
            if (!IsBadWritePtr((void *)(uintptr_t)IMG(G_errorNotice), 0x60)) {
                st8(IMG(G_errorNotice), 0);
                st64(IMG(0xc04d830ull), 0);
            }
            if (!IsBadWritePtr((void *)(uintptr_t)IMG(G_errorNoticePending), 1))
                st8(IMG(G_errorNoticePending), 0);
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
            g_remote_gs_armed = 0;
            g_remote_gs_client = 0;
            g_ui_restart_armed = 0;
            g_ui_restarted = 0;
            fprintf(stderr, "[452-room] Local FrontEnd server starting (flow + connect steer enabled)\n");
            fflush(stderr);
        }
        return 0;
    }
    case FN_FrontEnd_UpdatePreviewWeapon: { /* Frontend 3D preview guard */
        uint64_t p_cnt = ld64(IMG(GOT_frontEndClientCount));
        uint64_t p_act = ld64(IMG(GOT_frontEndClientActive));
        uint64_t p_arr = ld64(IMG(GOT_frontEndClients));
        int32_t cnt = (p_cnt && !IsBadReadPtr((void *)(uintptr_t)p_cnt, 4)) ? (int32_t)ld32(p_cnt) : 0;
        int32_t act = (p_act && !IsBadReadPtr((void *)(uintptr_t)p_act, 4)) ? (int32_t)ld32(p_act) : 0;
        uint64_t arr = (p_arr && !IsBadReadPtr((void *)(uintptr_t)p_arr, 8)) ? ld64(p_arr) : 0;
        if (act == 0 || cnt <= 0 || arr == 0) { c->x[0] = 0; return 1; }
        return 0;
    }
    case FN_Session_ManagerTick: { /* Session manager tick — consume pending lobby return, LAN actions, or match request */
        if (g_in_hook_fn) return 0;
        lan452_session_tick(c);
        if (g_pending_lobby) {
            g_pending_lobby = 0;
            int was_br = g_is_br;
            g_mp_active = 0;
            g_is_br = 0;
            g_br_cfg[0] = 0;
            bots452_reset(0);
            surv452_reset(0);
            g_frontend_room = 0;
            g_from_room = 0;
            g_human_entered = 0;
            g_remote_human_entered = 0;
            g_remote_party_present = 0;
            g_start_released = 0;
            g_server_to_client = 0;
            g_world_byte = 0;
            g_slot_copied = 0;
            g_seen_cl_state4 = 0;
            g_gamestate_armed = 0;
            g_gamestate_client = 0;
            g_remote_gs_armed = 0;
            g_remote_gs_client = 0;
            g_ui_restart_armed = 0;
            g_ui_restarted = 0;
            g_class_sent = 0;
            g_cl_state8_ms = 0;
            g_bot_stage = 0;
            g_flow_active = 0;
            g_connect_steer_on = 0;

            /* Restore mode 10 (Frontend hub) and re-enable FrontEndScene BEFORE disconnecting */
            st8(IMG(G_gameMode), 10);
            st8(IMG(G_pendingGameMode), 10);
            st64(IMG(G_gametypeList), 0);
            if (!IsBadWritePtr((void *)(uintptr_t)IMG(G_frontEndState), 4))
                st32(IMG(G_frontEndState), g_saved_fe_flag ? g_saved_fe_flag : 1);
            uint64_t fep = ld64(IMG(GOT_frontEndEnabled));
            if (fep && !IsBadWritePtr((void *)(uintptr_t)fep, 1))
                st8(fep, g_saved_fe_byte ? g_saved_fe_byte : 1);

            /* Use the engine's own Com_Disconnect (0x3a55818 -> ERR_DISCONNECT) so the main loop cleanly
             * tears down both client & server (invoking 0x3bf06f8 on BR) before rendering, then boots mp_frontend_mgl. */
            g_lobby_clean_return = 1;
            fprintf(stderr, "[452-room] requesting clean disconnect from %s match -> 3D frontend lobby (mode=10)\n",
                    was_br ? "BR" : "MP");
            fflush(stderr);
            Ctx sv = *c;
            c->x[0] = 1;
            c->x[1] = 0;
            c->x[2] = 0;
            c->x[30] = 0;
            rt_call(c, IMG(FN_Com_Disconnect));
            *c = sv;
            return 0;
        }
        if (g_mp_active || g_lan_remote_connect) {
            /* Keep FrontEndScene disabled while match is starting/active so Com_FrontEndScene_Frame
             * cannot shut down our match server and re-launch mp_frontend_mgl. */
            if (!IsBadWritePtr((void *)(uintptr_t)IMG(G_frontEndState), 4) && ld32(IMG(G_frontEndState)) != 0)
                st32(IMG(G_frontEndState), 0);
            uint64_t fep = ld64(IMG(GOT_frontEndEnabled));
            if (fep && !IsBadWritePtr((void *)(uintptr_t)fep, 1) && ld8(fep) != 0)
                st8(fep, 0);
        }
        g_room_stopped = 0;
        if (!g_pending_match) return 0;
        /* Wait until Frontend server thread finishes initial spawn and ticks SV_Frame cleanly,
         * preventing 0x3a5462c from racing against a mid-spawn Server thread. */
        if (g_frontend_room && g_frontend_sv_frames < 5) return 0;
        /* Save original FrontEndScene enable values before disabling for match */
        if (!IsBadReadPtr((void *)(uintptr_t)IMG(G_frontEndState), 4)) {
            uint32_t v = ld32(IMG(G_frontEndState));
            if (v) g_saved_fe_flag = v;
        }
        {
            uint64_t fep = ld64(IMG(GOT_frontEndEnabled));
            if (fep && !IsBadReadPtr((void *)(uintptr_t)fep, 1)) {
                uint8_t b = ld8(fep);
                if (b) g_saved_fe_byte = b;
            }
        }
        g_pending_match = 0;
        g_frontend_room = 0;
        g_mp_active = 1;
        g_human_entered = 0;
        g_remote_human_entered = 0;
        g_start_released = 0;
        g_server_to_client = 0;
        g_world_byte = 0;
        g_slot_copied = 0;
        g_seen_cl_state4 = 0;
        g_gamestate_armed = 0;
        g_gamestate_client = 0;
        g_remote_gs_armed = 0;
        g_remote_gs_client = 0;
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
            st32(IMG(G_ecsWorldUpdateCounter), 0);
            c->x[0] = 0; c->x[30] = 0; rt_call(c, IMG(0x134754cull));
            c->x[0] = (uint64_t)(uintptr_t)kShutdownMsg; c->x[30] = 0;
            rt_call(c, IMG(FN_Com_ShutdownServer)); /* full Com/SV shutdown: clears sv_running & frees previous server */
            c->x[30] = 0; rt_call(c, IMG(0x218fbd4ull));
            c->x[0] = 1; c->x[30] = 0; rt_call(c, IMG(FN_Com_UnloadWorld));
            g_room_stopped = 1;
            fprintf(stderr, "[452-room] previous server stopped cleanly for match switch\n");
            fflush(stderr);
        }
        /* Disable FrontEndScene state machine AFTER room teardown so it cannot re-launch mp_frontend_mgl. */
        if (!IsBadWritePtr((void *)(uintptr_t)IMG(G_frontEndState), 4)) st32(IMG(G_frontEndState), 0);
        {
            uint64_t fep = ld64(IMG(GOT_frontEndEnabled));
            if (fep && !IsBadWritePtr((void *)(uintptr_t)fep, 1)) st8(fep, 0);
        }
        *c = sv;

        /* Set map dvar & sv_wait */
        char *mcopy = (char *)rt_galloc(strlen(g_req_map) + 1, 8);
        strcpy(mcopy, g_req_map);
        uint64_t mpp = ld64(IMG(GOT_dvar_mapname));
        if (mpp && !IsBadReadPtr((void *)(uintptr_t)mpp, 8)) {
            uint64_t mdv = ld64(mpp);
            if (mdv && !IsBadWritePtr((void *)(uintptr_t)(mdv + 0x28), 8))
                st64(mdv + 0x28, (uint64_t)(uintptr_t)mcopy);
        }
        if (g_is_br) { br452_script_dvars(c); *c = sv; }
        uint64_t svw = ld64(IMG(G_dvar_sv_wait));
        if (svw && !IsBadWritePtr((void *)(uintptr_t)(svw + 0x28), 4)) st32(svw + 0x28, 60000);

        /* Force mode index (10=br_mgl for BR, 11=mp_mgl for MP) and clear gametype cache */
        uint8_t midx = g_req_mode_idx ? g_req_mode_idx : 11;
        st8(IMG(G_gameMode), midx);
        st8(IMG(G_pendingGameMode), midx);
        st64(IMG(G_gametypeList), 0);

        /* Ensure recipe buffer at 0x6ba3db0+0x30 is non-null before 0x1e51c3c (avoids memcpy(NULL)) */
        if (ld64(IMG(G_currentGametype) + 0x30) == 0) {
            void *rbuf = rt_galloc(0x8000, 16);
            memset(rbuf, 0, 0x8000);
            st64(IMG(G_currentGametype) + 0x30, (uint64_t)(uintptr_t)rbuf);
            fprintf(stderr, "[452-match] allocated fallback recipe buffer %p for 0x6ba3db0+0x30\n", rbuf);
            fflush(stderr);
        }

        /* Dynamically discover BR gametype hash from 0x3ab2464(0) (mode 10 = br_mgl) */
        uint64_t use_hash = g_req_mode_hash;
        if (g_is_br && use_hash == 0) {
            uint8_t try_modes[3] = { 10, 9, 11 };
            uint64_t gtlist = 0;
            for (int tm = 0; tm < 3 && !gtlist; tm++) {
                midx = try_modes[tm];
                st8(IMG(G_gameMode), midx);
                st8(IMG(G_pendingGameMode), midx);
                st64(IMG(G_gametypeList), 0);
                c->x[0] = 0; c->x[30] = 0;
                rt_call(c, IMG(FN_GameMode_GetGametypeList));
                gtlist = c->x[0];
                fprintf(stderr, "[452-br] probe mode %u -> gtlist=%#llx\n", (unsigned)midx, (unsigned long long)gtlist);
                fflush(stderr);
            }
            if (gtlist && !IsBadReadPtr((void *)(uintptr_t)gtlist, 0x20)) {
                uint32_t cnt = ld32(gtlist + 8);
                uint64_t arr = ld64(gtlist + 0x10);
                fprintf(stderr, "[452-br] mode %u gametype list=%#llx count=%u arr=%#llx\n",
                        (unsigned)midx, (unsigned long long)gtlist, cnt, (unsigned long long)arr);
                uint64_t first_br = 0, pick_h = 0, first_any = 0;
                int want_resurg = (strstr(g_req_mode_id, "resurg") != NULL || strstr(g_req_map, "escape4") != NULL);
                for (uint32_t i = 0; i < cnt && i < 128 && arr && !IsBadReadPtr((void *)(uintptr_t)(arr + (uint64_t)i * 8), 8); i++) {
                    uint64_t ent = ld64(arr + (uint64_t)i * 8);
                    if (!ent || IsBadReadPtr((void *)(uintptr_t)ent, 0x20)) continue;
                    uint64_t h = ld64(ent) & 0x7fffffffffffffffull;
                    const char *nm = NULL;
                    uint64_t p1 = ld64(ent + 8);
                    if (p1 >= 0x10000ull && p1 < 0x0001000000000000ull && !IsBadReadPtr((void *)(uintptr_t)p1, 2))
                        nm = (const char *)(uintptr_t)p1;
                    fprintf(stderr, "[452-br]   gt[%u]: hash=%#llx name=%.40s\n", i, (unsigned long long)h, nm ? nm : "?");
                    if (!first_any && h) first_any = h;
                    if (nm) {
                        if (!first_br && (!strcmp(nm, "br") || !strncmp(nm, "br_", 3) || strstr(nm, "resurg") || strstr(nm, "rebirth")))
                            first_br = h;
                        if (!pick_h) {
                            if (want_resurg && (strstr(nm, "resurg") || strstr(nm, "rebirth") || !strcmp(nm, "br_mini"))) pick_h = h;
                            else if (!want_resurg && (!strcmp(nm, "br") || !strcmp(nm, "br_quads") || !strcmp(nm, "br_duos") || !strcmp(nm, "br_solo") || !strcmp(nm, "br_mgl"))) pick_h = h;
                        }
                    }
                }
                fflush(stderr);
                use_hash = pick_h ? pick_h : (first_br ? first_br : first_any);
                g_req_mode_hash = use_hash;
                g_req_mode_idx = midx;
                fprintf(stderr, "[452-br] selected mode=%u BR gametype hash=%#llx\n", (unsigned)midx, (unsigned long long)use_hash);
                fflush(stderr);
            }
            *c = sv;
        }

        if (use_hash) {
            c->x[0] = use_hash; c->x[30] = 0;
            rt_call(c, IMG(FN_GameMode_SetGametype));
        }
        g_flow_active = 1;

        /* Call original session manager */
        *c = sv;
        g_in_hook_fn = 1;
        rt_call(c, IMG(FN_Session_ManagerTick));
        g_in_hook_fn = 0;
        uint64_t ret = c->x[0];

        /* Re-force selected mode index */
        st8(IMG(G_gameMode), midx);
        st8(IMG(G_pendingGameMode), midx);

        if (!g_room_stopped) {
            c->x[0] = 0; c->x[30] = 0; rt_call(c, IMG(0x134754cull));
            c->x[30] = 0; rt_call(c, IMG(0x3a545c0ull));
            c->x[30] = 0; rt_call(c, IMG(0x218fbd4ull));
            c->x[0] = 1; c->x[30] = 0; rt_call(c, IMG(FN_Com_UnloadWorld));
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
        rt_call(c, IMG(FN_Session_HostStart));
        *c = sv;
        c->x[0] = ret;
        return 1;
    }
    case FN_Party_InitDataBuffers: { /* Party data buffers */
        if (g_flow_active) wzm452_bind_local_profile(c);
        return 0;
    }
    case FN_bdNetStartParams_ctor: { /* bdNetStartParams ctor: remap gamePort 3074 -> UDP 28960-28999 for LAN */
        if (g_in_hook_fn) return 0;
        uint64_t params = c->x[0];
        g_in_hook_fn = 1;
        rt_call(c, IMG(FN_bdNetStartParams_ctor));
        g_in_hook_fn = 0;
        uint16_t want_port = (uint16_t)lan452_bdnet_start_port();
        wzmnet_target_ports(LAN452_BDNET_MIN, LAN452_BDNET_MAX, LAN452_PORT_MAX);
        if (params && !IsBadWritePtr((void *)(uintptr_t)params, 0x1b4)) {
            st16(params + 0x2, want_port);
            st32(params + 0x1a4, 1);  /* sequential +1 on EADDRINUSE */
            st32(params + 0x1a8, 10); /* up to 10 retries -> stays inside 28960-28969 */
            st32(params + 0x1ac, 10);
            g_lan_bdnet_port_bound = (int)want_port;
            fprintf(stderr, "[452-lan] hook 0x4231748 (bdNetStartParams): gamePort 3074 -> %u (sequential 28960-28969)\n",
                    (unsigned)want_port);
            fflush(stderr);
        }
        return 1;
    }
    case FN_Live_IsInSystemlinkLobby: { /* Live_IsInSystemlinkLobby: stubbed to 0 on mobile; return 1 when LAN active */
        if (g_lan_role != LAN452_OFF && lr != 0x1b2f688ull) {
            c->x[0] = 1;
            return 1;
        }
        return 0;
    }

    case FN_Live_GetXuid: { /* Live_GetXuid */
        if (g_lan_role == LAN452_CLIENT) {
            c->x[0] = 0x0000000100000000ull | (uint32_t)lan452_bdnet_start_port();
            return 1;
        }
        return 0;
    }
    case FN_Live_GetGamertag: { /* Live_GetGamertag */
        if (g_lan_role == LAN452_CLIENT) {
            static char lan_name[36];
            snprintf(lan_name, sizeof lan_name, "LAN-%u", (unsigned)lan452_bdnet_start_port());
            c->x[0] = (uint64_t)(uintptr_t)lan_name;
            return 1;
        }
        return 0;
    }
    case FN_Party_PumpPackets: { /* Main-thread party packet pump remains active after frontend LUI exits. */
        if (g_lan_role == LAN452_CLIENT && !g_in_hook_fn) {
            g_in_hook_fn = 1;
            lan452_tick(c);
            lan452_session_tick(c);
            g_in_hook_fn = 0;
        }
        return 0;
    }
    case FN_PartyHost_AdvertiseNewMember: { /* PartyHost advertise new member: guard empty name string */
        if (g_lan_role == LAN452_HOST && c->x[2] &&
            !IsBadWritePtr((void *)(uintptr_t)c->x[2], 4) && ld8(c->x[2]) == 0)
            memcpy((void *)(uintptr_t)c->x[2], "LAN", 4);
        return 0;
    }
    case FN_PartyHost_FinalizeNewMember: { /* PartyHost finalize new member */
        if (g_lan_role == LAN452_HOST) {
            g_remote_party_present = 1;
            fprintf(stderr, "[452-lan] host finalized remote party member=%#llx lr=%#llx\n",
                    (unsigned long long)c->x[0], (unsigned long long)lr);
            fflush(stderr);
        }
        return 0;
    }
    case FN_GameMode_LoadsAsync: { /* CL_Connect_Party asynchronous-loading predicate */
        if (g_lan_role == LAN452_CLIENT && g_lan_remote_connect &&
            (lr == 0x15e45b0ull || lr == 0x15e46bcull)) {
            c->x[0] = 0;
            return 1;
        }
        return 0;
    }
    case FN_CL_Connect_Party: { /* CL_Connect_Party */
        const char *m = (c->x[2] && !IsBadReadPtr((void *)(uintptr_t)c->x[2], 1)) ? (const char *)(uintptr_t)c->x[2] : "<null>";
        fprintf(stderr, "[452-lan] hook 0x15e465c (CL_Connect_Party): lc=%u host_rec=%#llx map='%.48s' mode_hash=%#llx flags=%u lr=%#llx\n",
                (unsigned)c->x[0], (unsigned long long)c->x[1], m, (unsigned long long)c->x[3], (unsigned)c->x[4], (unsigned long long)lr);
        fflush(stderr);
        if (g_lan_role == LAN452_CLIENT) {
            g_lan_remote_connect = 1;
            g_flow_active = 1;
            g_connect_steer_on = 1;
        }
        return 0;
    }

    case FN_NET_MarkChannelConnected: { /* Force loopback flag ONLY for local self-connect, NEVER for remote bdNet peers */
        int is_local = 0;

        if (c->x[1] && !IsBadReadPtr((void *)(uintptr_t)c->x[1], 8)) {
            uint64_t h = ld64(c->x[1]);

            if (h && !IsBadReadPtr((void *)(uintptr_t)(h + 0x10), 8)) {
                uint64_t ca = ld64(h + 0x10);
                if (ca && !IsBadReadPtr((void *)(uintptr_t)(ca + 0x3c0), 1))
                    is_local = (int)ld8(ca + 0x3c0);
            }
        }

        if (g_flow_active && !g_lan_remote_connect && g_lan_role != LAN452_CLIENT && (is_local || !g_human_entered)) {
            c->x[2] |= 2ull;
        } else if (g_lan_role == LAN452_CLIENT && g_lan_remote_connect && g_connect_steer_on &&
                   lr == 0x3ba214cull) {
            /* The offline router never performs the online asynchronous connected transition.
             * The route itself is already established; keep NA_ROUTER transport and use the
             * engine's synchronous connected path so CL_CheckForResend can send real packets. */
            c->x[2] |= 2ull;
            fprintf(stderr, "[452-lan] enabling synchronous connected state for established Client game route\n");
            fflush(stderr);
        }
        return 0;
    }
    case FN_CL_WaitOnlineServices: { /* LAN Hook #1 (3.10 0x200177c): skip online-services wait after connectResponse offline */
        if (g_in_lan_hook) return 0;
        const char *kw = getenv("WZM_JOIN_ONLINE_WAIT");
        if (!rt_net_is_offline() || (kw && kw[0] == '1')) return 0;
        uint32_t lc = (uint32_t)c->x[0];
        g_in_lan_hook = 1;
        Ctx sv = *c;
        c->x[30] = 0; rt_call(c, IMG(0x12ab0e8ull));
        int early = (int)(uint32_t)c->x[0];
        *c = sv;
        if (early) { g_in_lan_hook = 0; return 1; }
        c->x[0] = lc; c->x[30] = 0; rt_call(c, IMG(0x1396878ull));
        *c = sv;
        c->x[30] = 0; rt_call(c, IMG(0x3b76234ull));
        *c = sv;
        c->x[0] = lc; c->x[30] = 0; rt_call(c, IMG(0x1b28bf8ull));
        int st20 = (int)(uint32_t)c->x[0];
        *c = sv;
        if (st20 == 2) { g_in_lan_hook = 0; return 0; }
        fprintf(stderr, "[452-lan] hook 0x3b66f1c: client %u skipped online-services wait after connectResponse (offline, lr=%#llx)\n",
                lc, (unsigned long long)lr);
        fflush(stderr);
        c->x[0] = lc; c->x[30] = 0; rt_call(c, IMG(0x3b6d850ull));
        *c = sv;
        uint64_t pending_addr = IMG(0xc1bd428ull) + (uint64_t)lc;
        for (int i = 0; i < 500 && !IsBadReadPtr((void *)(uintptr_t)pending_addr, 1) && ld8(pending_addr); i++) {
#ifdef _WIN32
            Sleep(10);
#else
            usleep(10000);
#endif
        }
        g_in_lan_hook = 0;
        return 1;
    }
    case FN_Party_IsFull: { /* LAN Hook #2 (3.10 0x145d304): party full-game join check -> 0 */
        const char *kf = getenv("WZM_KEEP_FULLGAME_CHECK");
        if (kf && kf[0] == '1') return 0;
        static int n_fg;
        if (n_fg++ < 20) {
            fprintf(stderr, "[452-lan] hook 0x1623de0: party full-game join check (party=%#llx lr=%#llx) -> 0 (LAN joiners allowed)\n",
                    (unsigned long long)c->x[0], (unsigned long long)lr);
            fflush(stderr);
        }
        c->x[0] = 0;
        return 1;
    }
    case FN_Party_RemoveMember: { /* LAN Hook #3 (3.10 0x119bec8): party member removal xuid hash-map null-link guard */
        uint64_t party = c->x[0];
        if (party && !IsBadReadPtr((void *)(uintptr_t)party, 0x4010)) {
            int fixed = 0, nodes = 0;
            for (int b = 0; b < 0x185; b++) {
                uint64_t head = party + 0x33e0ull + (uint64_t)b * 8ull;
                uint64_t prev = head;
                uint64_t cur = ld64(head);
                int hop = 0;
                while (cur != head && hop++ < 64) {
                    if (!cur || cur < 0x10000ull || cur >= 0x0001000000000000ull || (cur & 7) ||
                        IsBadReadPtr((void *)(uintptr_t)cur, 16)) {
                        if (!IsBadWritePtr((void *)(uintptr_t)prev, 8)) st64(prev, head);
                        fixed++;
                        break;
                    }
                    nodes++;
                    prev = cur;
                    cur = ld64(cur);
                }
            }
            int slot = (int)(int32_t)c->x[1];
            if (g_lan_role == LAN452_HOST && party == IMG(G_lobbyParty) && slot > 0 &&
                !IsBadReadPtr((void *)(uintptr_t)(party + 0x4410), 4) && ld32(party + 0x440c) <= 2) {
                g_remote_party_present = 0;
                g_remote_human_entered = 0;
            }
            if (lr != 0x1610cf4ull || nodes > 0 || fixed > 0 || slot == 0) {
                fprintf(stderr, "[452-lan] hook 0x16140c8: party member removal (party=%#llx slot=%d lr=%#llx): xuid map %d node(s), %d null link(s) repaired\n",
                        (unsigned long long)party, slot, (unsigned long long)lr, nodes, fixed);
                fflush(stderr);
            }
        }
        return 0;
    }
    case FN_NET_OutOfBandPrint: { /* LAN Hook #4 (3.10 0x24491cc): NET_OutOfBandPrint strt* tracker + \wzm\ append */

        if (c->x[2] && !IsBadReadPtr((void *)(uintptr_t)c->x[2], 14) &&
            !strncmp((const char *)(uintptr_t)c->x[2], "inforesponse\n", 13) &&
            g_lan_host_payload[0]) {
            static __thread char lan_oob_out[1400];
            const char *src_txt = (const char *)(uintptr_t)c->x[2];
            if (!strstr(src_txt, "\\wzm\\")) {
                snprintf(lan_oob_out, sizeof lan_oob_out, "%s\\wzm\\%s", src_txt, g_lan_host_payload);
            } else {
                snprintf(lan_oob_out, sizeof lan_oob_out, "%s", src_txt);
            }
            c->x[2] = (uint64_t)(uintptr_t)lan_oob_out;
            fprintf(stderr, "[452-lan] hook 0x3ba1708 (NET_OutOfBandPrint): appended \\wzm\\%s to inforesponse (%zu bytes, lr=%#llx)\n",
                    g_lan_host_payload, strlen(lan_oob_out), (unsigned long long)lr);
            fflush(stderr);
            return 0;
        }

        if (g_in_hook_fn || !g_flow_active) return 0;
        int is_strt = (c->x[2] && !IsBadReadPtr((void *)(uintptr_t)c->x[2], 4) &&
                       !strncmp((const char *)(uintptr_t)c->x[2], "strt", 4));
        if (!is_strt) return 0;
        g_route_strt = 1;
        g_in_hook_fn = 1;
        rt_call(c, IMG(FN_NET_OutOfBandPrint));
        g_in_hook_fn = 0;
        g_route_strt = 0;
        return 1;
    }
    case FN_Info_SetValueForKey_Xuid: { /* Info_SetValueForKey: keep party and connect identities consistent. */
        if (g_lan_role == LAN452_CLIENT && c->x[1] &&
            !IsBadReadPtr((void *)(uintptr_t)c->x[1], 5) &&
            !strcmp((const char *)(uintptr_t)c->x[1], "xuid")) {
            static char lan_xuid[32];
            snprintf(lan_xuid, sizeof lan_xuid, "%llu",
                     (unsigned long long)(0x0000000100000000ull | (uint32_t)lan452_bdnet_start_port()));
            c->x[2] = (uint64_t)(uintptr_t)lan_xuid;
        }
        return 0;
    }
    case FN_Info_ValueForKey: { /* LAN Hook #5 (3.10 0x13c6444): Info_ValueForKey client \wzm\ settings sync */
        if (c->x[0] && c->x[1] &&
            !IsBadReadPtr((void *)(uintptr_t)c->x[0], 16) &&
            !IsBadReadPtr((void *)(uintptr_t)c->x[1], 9)) {
            const char *info = (const char *)(uintptr_t)c->x[0];
            const char *key  = (const char *)(uintptr_t)c->x[1];
            if (!strcmp(key, "rejected")) {
                const char *wzm = NULL;
                size_t wlen = lan452_info_val(info, "wzm", &wzm);
                if (wlen) {
                    const char *hn = NULL;
                    size_t hnl = lan452_info_val(info, "hostname", &hn);
                    char hbuf[48] = "WZM-452-HOST";
                    if (hnl) {
                        if (hnl >= sizeof hbuf) hnl = sizeof(hbuf) - 1;
                        memcpy(hbuf, hn, hnl);
                        hbuf[hnl] = 0;
                    }
                    lan452_parse_wzm_payload(wzm, wlen, hbuf);
                    fprintf(stderr, "[452-lan] hook 0x3f244bc (Info_ValueForKey): synced \\wzm\\ from '%s': %s (map=%s mode=%s en=%d al=%d diff=%d state=%s match_id=%d)\n",
                            g_lan_sync.host_name, g_lan_sync.raw, g_lan_sync.map, g_lan_sync.mode,
                            g_lan_sync.enemies, g_lan_sync.allies, g_lan_sync.diff,
                            g_lan_sync.state, g_lan_sync.match_id);
                    fflush(stderr);
                }
            }
        }
        return 0;
    }
    case FN_NET_SendPacket: { /* Loopback packet route rewrite (NEVER rewrite remote bdNet UDP peers!) */
        uint64_t addr = c->x[0] + 0x10;
        if (IsBadWritePtr((void *)(uintptr_t)addr, 12)) return 0;
        /* Client connecting to a remote Host MUST send over real NA_ROUTER (3), never loopback (1) */
        if (g_lan_remote_connect || g_lan_role == LAN452_CLIENT) {

            return 0;
        }
        if (!g_flow_active) return 0;
        /* On Host after local client 0 has entered world, any NA_ROUTER packet targeting a remote peer
         * must stay NA_ROUTER (3) so it transmits over real bdNet UDP. */
        int from_oob      = (lr == 0x3ba1884ull);
        int from_reliable = (lr == 0x3ba1310ull);
        int from_reply    = (lr == 0x3ba1954ull);
        int from_text     = (g_route_strt && lr == 0x3ba17acull);
        /* Host's own local client 0 uses addr_id=0xff00ff00/0 (must rewrite to loopback type=1).
         * Only real remote bdNet peers (addr_id != 0xff00ff00 && addr_id != 0) stay NA_ROUTER (3). */
        uint32_t addr_id = ld32(addr);
        if (g_lan_role == LAN452_HOST && g_human_entered && ld8(addr + 6) == 3 &&
            addr_id != 0xff00ff00u && addr_id != 0u) {

            return 0;
        }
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
    case FN_NET_ParseOobToken: { /* OOB token capture from 0x3cefc4c */
        if (g_in_hook_fn || !g_flow_active || lr != 0x3cefc4cull) return 0;
        uint64_t out = c->x[1];
        g_in_hook_fn = 1;
        rt_call(c, IMG(FN_NET_ParseOobToken));
        g_in_hook_fn = 0;
        if (out && !IsBadReadPtr((void *)(uintptr_t)out, 1)) {
            const char *s = (const char *)(uintptr_t)out;
            size_t i = 0;
            while (s[i] && s[i] != '\n' && s[i] != '\r' && s[i] != ' ' && s[i] != '\t' && i + 1 < sizeof g_oob_tok) {
                g_oob_tok[i] = s[i]; i++;
            }
            g_oob_tok[i] = 0;
            if (!strncmp(g_oob_tok, "strt_cmd", 8)) strcpy(g_oob_tok, "strt_cmd");
            if (g_lan_role == LAN452_HOST && !g_frontend_room && g_human_entered) {
                if (!g_native_remote_oob && !strcmp(g_oob_tok, "strt_cmd") && g_gamestate_client) {
                    g_gamestate_armed = 1;
                } else if (g_native_remote_oob && !strcmp(g_oob_tok, "strt_cmd") && g_remote_gs_client) {
                    g_remote_gs_armed = 1;
                }
            }
        }
        return 1;
    }
    case FN_Live_IsOnlineReady: { /* Flow predicate -> 1 */
        if (g_in_hook_fn || (!g_flow_active && g_lan_role == LAN452_OFF)) return 0;
        g_in_hook_fn = 1; rt_call(c, IMG(FN_Live_IsOnlineReady)); g_in_hook_fn = 0;
        c->x[0] = 1;
        return 1;
    }
    case FN_UI_EarlyRestart: { /* Skip early UI restart from 0x15c7bdc */
        if (g_in_hook_fn || !g_flow_active || g_natural_restart || lr != 0x15c7bdcull) return 0;
        g_in_hook_fn = 1; rt_call(c, IMG(FN_UI_EarlyRestart)); g_in_hook_fn = 0;
        c->x[0] = 0;
        return 1;
    }
    case FN_SV_RequestSpawn: {
        if (g_flow_active) st8(c->sp + 8, 0);
        return 0;
    }
    case FN_Omnvar_InitRegistry: {
        if (g_in_hook_fn) return 0;
        g_in_hook_fn = 1; rt_call(c, IMG(FN_Omnvar_InitRegistry)); g_in_hook_fn = 0;
        seed_omnvar_452();
        return 1;
    }
    case FN_UI_RestartInit: {
        seed_omnvar_452();
        return 0;
    }
    case FN_NetConstStrings_Deserialize: { /* Retain the exact global_stream_cfwd NCS asset across level loading. */
        if (g_in_hook_fn || !c->x[1] || IsBadReadPtr((void *)(uintptr_t)c->x[1], 8)) return 0;
        uint64_t stream = c->x[1];
        g_in_hook_fn = 1; rt_call(c, IMG(off)); g_in_hook_fn = 0;
        uint64_t after = ld64(stream);
        uint64_t resolved = after && !IsBadReadPtr((void *)(uintptr_t)after, 8) ? ld64(after) : 0;
        if (resolved == 0x7f731c3bf434eec2ull) {
            g_global_ncs_header = after;
            save_global_ncs_asset_452();
        }
        return 1;
    }
    case FN_DB_FindXAssetHeader: { /* DB_FindXAssetHeader Lua cache fallback */
        if (g_in_hook_fn || !g_lua_cache_ready || (int)c->x[0] != 0x4b) return 0;
        uint64_t h = c->x[1];
        g_in_hook_fn = 1; rt_call(c, IMG(FN_DB_FindXAssetHeader)); g_in_hook_fn = 0;
        if (c->x[0] == 0) {
            uint64_t cached = lookup_lua_cache(h);
            if (cached) c->x[0] = cached;
        }
        return 1;
    }
    case FN_DB_LinkXAsset: { /* The link callbacks of asset types 165 and 167 take the streaming lock under the asset table's write
                              * lock. The main thread takes them the other way round (streaming update, then an asset lookup),
                              * so both froze when a map loaded at that moment: take the streaming lock first here too. */
        static __thread int linking;
        if (linking || ((uint32_t)c->x[0] != 165 && (uint32_t)c->x[0] != 167)) return 0;
        uint64_t lock = ld64(IMG(GOT_streamingLock));
        Ctx args = *c;
        c->x[0] = lock;
        rt_call(c, IMG(FN_RecursiveLock_Acquire));
        *c = args;
        linking = 1; rt_call(c, IMG(FN_DB_LinkXAsset)); linking = 0;
        uint32_t *word = (uint32_t *)(uintptr_t)lock;
        uint32_t held = __atomic_sub_fetch(word, 0x1000, __ATOMIC_SEQ_CST);
        if (!(held & 0x3ffff000)) {
            uint32_t no_waiters = (held & 0xfff) | 0x80000000u;
            if (!__atomic_compare_exchange_n(word, &no_waiters, 0, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
                Ctx result = *c;
                c->x[0] = lock;
                rt_call(c, IMG(FN_RecursiveLock_WakeNext));
                *c = result;
            }
        }
        return 1;
    }
    case FN_Omnvar_IsRegistryActive: { /* Missing omnvar lookup guard */
        if (g_in_hook_fn || !g_flow_active || lr != 0x341db50ull) return 0;
        uint64_t name_h = c->x[22];
        g_in_hook_fn = 1; rt_call(c, IMG(FN_Omnvar_IsRegistryActive)); g_in_hook_fn = 0;
        if (c->x[0] != 0) {
            Ctx sv = *c;
            c->x[0] = name_h; c->x[30] = 0;
            rt_call(c, IMG(FN_Omnvar_FindIndex));
            int idx = (int)c->x[0];
            *c = sv;
            if (idx == -1) { c->x[0] = 0; g_omnvar_missing_thr = 1; }
        }
        return 1;
    }
    case FN_LuaOmnvar_GetInt: {
        if (g_in_hook_fn || !g_flow_active) return 0;
        uint64_t L = c->x[0];
        g_omnvar_missing_thr = 0;
        g_in_hook_fn = 1; rt_call(c, IMG(FN_LuaOmnvar_GetInt)); g_in_hook_fn = 0;
        if (g_omnvar_missing_thr && c->x[0] == 0) {
            g_omnvar_missing_thr = 0;
            Ctx sv = *c;
            c->x[0] = L; c->x[1] = 0; c->x[30] = 0;
            rt_call(c, IMG(FN_lua_pushinteger));
            *c = sv;
            c->x[0] = 1;
        }
        return 1;
    }
    case FN_LuaOmnvar_Exists: {
        if (g_in_hook_fn || !g_flow_active) return 0;
        uint64_t L = c->x[0];
        g_in_hook_fn = 1; rt_call(c, IMG(FN_LuaOmnvar_Exists)); g_in_hook_fn = 0;
        if (c->x[0] == 1 && g_omnvar_missing_thr) {
            g_omnvar_missing_thr = 0;
            Ctx sv = *c;
            c->x[0] = L; c->x[1] = 1; c->x[30] = 0;
            rt_call(c, IMG(FN_lua_pushboolean));
            *c = sv;
        }
        return 1;
    }
    /* Connect / OOB return overrides */
    case 0x3ba1518ull:

        if (!g_native_remote_oob && !g_in_hook_fn && g_flow_active && lr == 0x3ccd738ull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=(g_in_ai_create || g_in_bot_add) ? 1 : 0; return 1; } return 0;
    case 0x3f02e0cull:
        if (g_native_remote_oob && !g_in_hook_fn && lr == 0x3ccf028ull) {
            g_in_hook_fn = 1; rt_call(c, IMG(off)); g_in_hook_fn = 0;
            c->x[0] = 1;
            return 1;
        }
        if (!g_native_remote_oob && !g_in_hook_fn && g_flow_active && (lr == 0x3ccf028ull || ((g_in_ai_create || g_in_bot_add) && lr == 0x3ccd198ull))) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=1; return 1; } return 0;
    case 0x3ba22a4ull:

        if (!g_native_remote_oob && !g_in_hook_fn && g_flow_active && lr == 0x3ccd860ull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=1; return 1; } return 0;
    case 0x3f0a088ull:

        if (!g_native_remote_oob && !g_in_hook_fn && g_flow_active && lr == 0x3ccebbcull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=0; return 1; } return 0;
    case 0x3a566d4ull: if (!g_in_hook_fn && g_flow_active && lr == 0x3cf0908ull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=1; return 1; } return 0;
    case 0x3a5670cull: if (!g_in_hook_fn && g_flow_active && lr == 0x3cf0910ull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; c->x[0]=0; return 1; } return 0;
    case 0x3ba2388ull: if (!g_in_hook_fn && g_flow_active && g_start_released) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; if ((c->x[0]&1)==0) c->x[0]=1; return 1; } return 0;
    case 0x369a4b0ull: if (!g_in_hook_fn && g_flow_active && g_start_released && lr == 0x36a14acull) { g_in_hook_fn=1; rt_call(c,IMG(off)); g_in_hook_fn=0; if ((c->x[0]&1)==0) c->x[0]=1; return 1; } return 0;
    case FN_CL_DropConnection: if (g_flow_active && lr == 0x15daf9cull) return 1; return 0;
    case 0x3ba1478ull: {
        if (g_flow_active && !g_native_remote_oob && !g_slot_copied && lr == 0x3cce510ull) {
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
    case FN_SV_Frame: { /* SV_Frame: one-shot gamestate + server-thread AI bot queue */
        if (g_frontend_room) g_frontend_sv_frames++;
        if (g_gamestate_armed && g_gamestate_client) {
            g_gamestate_armed = 0;
            uint64_t cl = g_gamestate_client;
            Ctx sv = *c;
            c->x[30] = 0; rt_call(c, IMG(0x3d160c0ull));
            c->x[0] = cl; c->x[30] = 0; rt_call(c, IMG(FN_SV_SendClientGameState));
            *c = sv;
            fprintf(stderr, "[452-match] sent one-shot gamestate to client %#llx\n", (unsigned long long)cl);
            fflush(stderr);
        }
        if (g_remote_gs_armed && g_remote_gs_client) {
            g_remote_gs_armed = 0;
            uint64_t cl = g_remote_gs_client;
            if (!IsBadReadPtr((void *)(uintptr_t)(cl + 8), 1)) {
                uint8_t st0 = ld8(cl + 8);
                if (st0 >= 1 && st0 <= 5) {
                    Ctx sv = *c;
                    c->x[30] = 0; rt_call(c, IMG(0x3d160c0ull));
                    c->x[0] = cl; c->x[30] = 0; rt_call(c, IMG(FN_SV_SendClientGameState));
                    *c = sv;
                    uint8_t st1 = ld8(cl + 8);
                    fprintf(stderr, "[452-lan] sent gamestate to remote client %#llx (state %u -> %u)\n",
                            (unsigned long long)cl, st0, st1);
                    fflush(stderr);
                } else {
                    static int s_rgs_skip;
                    if (s_rgs_skip < 5) {
                        s_rgs_skip++;
                        fprintf(stderr, "[452-lan] skipped remote gamestate for %#llx (state=%u)\n",
                                (unsigned long long)cl, st0);
                        fflush(stderr);
                    }
                }
            }
        }
        if (g_human_entered && !g_frontend_room && !g_ui_restarted && g_enter_world_ms > 0 && now_ms_452() - g_enter_world_ms >= 6000.0) {
            g_ui_restart_armed = 1;
        }
        tick_bots_on_sv_frame(c);
        return 0;
    }
    case FN_SV_ClientEnterWorld: { /* clientEnterWorld */
        uint64_t cl = c->x[0];
        if (g_flow_active && cl && !IsBadWritePtr((void *)(uintptr_t)(cl + 0x280), 4)) {
            uint8_t gate = ld8(cl + 0x280);
            uint64_t p0_s = ld64(IMG(GOT_svClients));
            uint64_t b0_s = (p0_s && !IsBadReadPtr((void *)(uintptr_t)p0_s, 8)) ? ld64(p0_s) : 0;
            int64_t slot_idx = (b0_s && cl >= b0_s && ((cl - b0_s) % 0x8fad8ull) == 0)
                ? (int64_t)((cl - b0_s) / 0x8fad8ull) : -1;
            uint32_t bot_mk = (!IsBadReadPtr((void *)(uintptr_t)(cl + 0xb668), 4)) ? ld32(cl + 0xb668) : 0;
            if (!g_human_entered) {
                g_human_entered = 1;
                g_connect_steer_on = 0;
                g_enter_world_ms = now_ms_452();
                fprintf(stderr, "[452-%s] clientEnterWorld! slot=%lld client=%#llx gate=%u bot_mk=%u (cl_state0=%u)\n",
                        g_frontend_room ? "room" : "match", (long long)slot_idx,
                        (unsigned long long)cl, gate, bot_mk, wzm452_client0_state());
                fflush(stderr);
                if (!g_frontend_room) {
                    /* Fix party member slot state/team */
                    uint64_t p0 = ld64(IMG(GOT_svClients));
                    uint64_t base0 = (p0 && !IsBadReadPtr((void *)(uintptr_t)p0, 8)) ? ld64(p0) : 0;
                    if (base0 && cl >= base0 && ((cl - base0) % 0x8fad8ull) == 0) {
                        uint64_t idx = (cl - base0) / 0x8fad8ull;
                        uint64_t pm = ld64(IMG(G_lobbyParty) + 0x20f8);
                        if (idx < 18 && pm && !IsBadWritePtr((void *)(uintptr_t)(pm + idx * 0x240), 0x240)) {
                            uint64_t m = pm + idx * 0x240;
                            if (ld64(m + 0x1f8) != 0) {
                                if (ld8(m + 0x1f2) != 4 || ld32(m + 0x1e0) == 0) st8(m + 0x1f2, 4);
                                if (ld32(m + 0x1e0) == 0) st32(m + 0x1e0, 2);
                            }
                        }
                    }
                    if (g_lan_role == LAN452_HOST) {
                        lan452_refresh_host_payload("match");
                        fprintf(stderr, "[452-lan] host match_id=%d live -> advertising payload='%s' ncs(lists=%u ents=%u c1=%#x c2=%#x)\n",
                                g_lan_match_id, g_lan_host_payload,
                                (unsigned)ld16(IMG(G_ncsListCount)), (unsigned)ld16(IMG(G_ncsEntryCount)),
                                ld32(IMG(G_ncsChecksum1)), ld32(IMG(G_ncsChecksum2)));
                        fflush(stderr);
                    }
                }
            }
            else if (!g_frontend_room && bot_mk == 0 && slot_idx > 0) {
                static uint64_t s_rem_cl[18];
                if (slot_idx < 18 && s_rem_cl[slot_idx] != cl) {
                    s_rem_cl[slot_idx] = cl;
                    g_remote_human_entered = 1;
                    fprintf(stderr, "[452-lan] REMOTE HUMAN clientEnterWorld on Host! slot=%lld client=%#llx gate=%u\n",
                            (long long)slot_idx, (unsigned long long)cl, gate);
                    fflush(stderr);
                }
            }
            if (gate == 7) st8(cl + 0x280, 2);
        }
        return 0;
    }
    case FN_SV_GetClientTeam: { /* Team assignment hook from 0x298f8bc */
        if (g_in_hook_fn || !g_flow_active || lr != 0x298f8bcull) return 0;
        uint32_t cnum = (uint32_t)c->x[0];
        g_in_hook_fn = 1; rt_call(c, IMG(FN_SV_GetClientTeam)); g_in_hook_fn = 0;
        if (c->x[0] == 0) {
            uint64_t want = g_is_br ? 1 : 2;
            if (cnum != 0) {
                uint64_t arr = ld64(IMG(GOT_svClients));
                uint64_t cl = (arr && !IsBadReadPtr((void *)(uintptr_t)(arr + (uint64_t)cnum * 8), 8)) ? ld64(arr + (uint64_t)cnum * 8) : 0;
                uint32_t marker = (cl && !IsBadReadPtr((void *)(uintptr_t)(cl + 0xb668), 4)) ? ld32(cl + 0xb668) : 0;
                if (g_is_br) {
                    if (marker == 2) {
                        if (g_enemy_assigned < g_req_enemies) {
                            int sq = (g_br_squad_size > 0) ? g_br_squad_size : 2;
                            want = br452_is_rumble() ? 2 : (uint64_t)(2 + (g_enemy_assigned / sq));
                            g_enemy_assigned++;
                        } else {
                            want = 1; /* human squad ally */
                        }
                    } else {
                        want = 2;
                    }
                } else {
                    if (marker == 2) {
                        if (g_enemy_assigned < g_req_enemies) { g_enemy_assigned++; want = 1; }
                        else want = 2;
                    } else {
                        want = 1;
                    }
                }
            }
            c->x[0] = want;
        }
        return 1;
    }
    case 0x3b9eab4ull: {
        uint64_t p = c->x[0];
        if (!p || p < 0x10000ull || p >= 0x0001000000000000ull || (p & 7) ||
            IsBadReadPtr((void *)(uintptr_t)p, 0x3db0)) {
            static int n_guard;
            if (n_guard++ < 10) {
                fprintf(stderr, "[452-bots] guarded bad party ptr %#llx in 0x3b9eab4 (lr=%#llx)\n",
                        (unsigned long long)p, (unsigned long long)lr);
                fflush(stderr);
            }
            c->x[0] = 0;
            return 1;
        }
        return 0;
    }
    case 0x3baa1c4ull: {
        if (g_in_hook_fn || !g_flow_active) return 0;
        g_in_hook_fn = 1; rt_call(c, IMG(0x3baa1c4ull)); g_in_hook_fn = 0;
        if (c->x[0] < 0x10000000ull || (c->x[0] & 7)) c->x[0] = 0;
        return 1;
    }
    case FN_SV_DirectConnect: {

        if ((g_in_bot_add || g_in_ai_create) && c->x[0] && !IsBadWritePtr((void *)(uintptr_t)c->x[0], 8)) {
            if (ld32(c->x[0]) == 0) {
                static const uint8_t pat[6] = { 0x00, 0xff, 0x00, 0xff, 0x00, 0x00 };
                memcpy((void *)(uintptr_t)c->x[0], pat, 6);
            }
            st8(c->x[0] + 6, 1);
        }
        return 0;
    }
    case FN_SV_InitBotClient: {
        if (g_in_hook_fn || !g_in_bot_add) return 0;
        g_in_hook_fn = 1; rt_call(c, IMG(FN_SV_InitBotClient)); g_in_hook_fn = 0;
        uint64_t cl = c->x[0];
        if (cl && !IsBadWritePtr((void *)(uintptr_t)(cl + 0xb668), 4)) st32(cl + 0xb668, 1);
        return 1;
    }
    case FN_SV_BotSystem_Frame: /* SV_BotSystem_Frame null guard during room -> match switch */
    case FN_SV_BotSystem_Frame2: {
        if (ld64(IMG(G_botSystem)) == 0) return 1;
        return 0;
    }
    case FN_hkReferencedObject_removeReference: { /* hkReferencedObject::removeReference guard for unloaded Havok shapes */
        uint64_t p = c->x[0];
        if (!p || p < 0x10000ull || p >= 0x0001000000000000ull || (p & 7) ||
            IsBadReadPtr((void *)(uintptr_t)p, 0x18)) return 1;
        return 0;
    }
    case 0x4058628ull: { /* Null guard after suppressed DEV ERROR 0xAA561EA1 */
        if (c->x[0] == 0) return 1;
        return 0;
    }
    case FN_SV_KickClient: /* The local player is the host: a kick (for giving no input) would end the match.
                            * Plunder kicks bots it counts as idle, and nobody takes their place. */
        if ((uint32_t)c->x[0] != 0) return g_is_br && !strcmp(g_req_mode_id, "plunder");
        fprintf(stderr, "[452-match] kick of the local player ignored (reason=%#llx, lr=%#llx)\n",
                (unsigned long long)ld64(c->x[1]), (unsigned long long)lr);
        return 1;
    case FN_Com_Disconnect: /* Alternate fatal-error entry sharing the Com_Error longjmp tail */
        if (g_lobby_clean_return || (g_pending_lobby && c->x[0] == 1 && c->x[1] == 0x05a08cb6dbd090c0ull)) {
            g_lobby_clean_return = 0;
            fprintf(stderr, "[452-room] clean disconnect requested\n");
            fflush(stderr);
            return 0;
        }
        fprintf(stderr, "[452-err] fatal error(code=%u, lr=0x%llx, value=%#llx, args=%#llx)\n",
                (unsigned)c->x[0], (unsigned long long)lr,
                (unsigned long long)c->x[1], (unsigned long long)c->x[2]);
        fflush(stderr);
        return 0;
    case FN_Com_Error: { /* Com_Error(code, fmt, ...): log exact error & backtrace */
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
    case FN_CL_IsThirdPerson: { /* 3rd-person camera predicate */
        if (g_in_hook_fn || !g_cam3p_enabled) return 0;
        int is_local = (g_local_player_state != 0 && c->x[1] == g_local_player_state &&
                        (now_ms_452() - g_local_ps_ms) < 6000.0);
        g_in_hook_fn = 1; rt_call(c, IMG(FN_CL_IsThirdPerson)); g_in_hook_fn = 0;
        if (is_local && (c->x[0] & 1) == 0) c->x[0] = 1;
        return 1;
    }
    case FN_R_ClampResolutionPreset: { /* Resolution preset clamp: return immediately to preserve PC Native preset */
        return 1;
    }
    case FN_R_SetSceneSize: { /* Fixed Native / INI render_scale 3D scene sizing */
        if (g_in_hook_fn) return 0;
        uint32_t w = (uint32_t)c->x[0], h = (uint32_t)c->x[1];
        uint64_t a5 = c->x[5], out = c->x[8];
        uint32_t lvl = (uint32_t)c->x[6];
        int pct = rt_gfx_render_scale();
        if (pct <= 0) pct = 100;
        if (w >= 640 && h >= 360 && w > h && lvl <= 15) {
            if (g_gfx_dvars[DV_PCT_A].addr) { st32(g_gfx_dvars[DV_PCT_A].addr + 0x28, (uint32_t)pct); st32(g_gfx_dvars[DV_PCT_A].addr + 0x38, (uint32_t)pct); }
            if (g_gfx_dvars[DV_PCT_B].addr) { st32(g_gfx_dvars[DV_PCT_B].addr + 0x28, (uint32_t)pct); st32(g_gfx_dvars[DV_PCT_B].addr + 0x38, (uint32_t)pct); }
            c->v[0].f[0] = (float)pct / 100.0f;
            if (pct >= 100 && a5 && !IsBadReadPtr((void *)(uintptr_t)(a5 + 0x1c), 4) && (ld32(a5 + 0x1c) & 1)) {
                c->x[6] = 0;
            } else if (pct < 100) {
                /* Map INI render_scale (<100%) onto the engine's own DRS quality level (0..6) so the post-process upscaler fills 100% of the viewport */
                uint32_t drs = (pct <= 55) ? 6 : (pct <= 70) ? 4 : (pct <= 85) ? 2 : 1;
                c->x[6] = drs;
            }
            uint64_t save_lr = c->x[30];
            g_in_hook_fn = 1;
            rt_call(c, IMG(FN_R_SetSceneSize));
            g_in_hook_fn = 0;
            c->x[30] = save_lr;
            if (out && !IsBadReadPtr((void *)(uintptr_t)(out + 0x10), 8)) {
                uint32_t sw = ld32(out + 0x10), sh = ld32(out + 0x14);
                static uint32_t last_dw, last_dh, last_sw, last_sh;
                static int last_pct = -1;
                if (w != last_dw || h != last_dh || sw != last_sw || sh != last_sh || pct != last_pct) {
                    last_dw = w; last_dh = h; last_sw = sw; last_sh = sh; last_pct = pct;
                    fprintf(stderr, "[452-gfx] scene_size (0x2eaf78c): display=%ux%u -> 3d_scene=%ux%u (render_scale=%d%%)\n",
                            w, h, sw, sh, pct);
                    fflush(stderr);
                }
            }
            return 1;
        }
        return 0;
    }
    /* Frame-rate target setter (4.5.2 equiv of 3.10 0x209f6f0, caller 0x3a5b340, target int 0x56268c8) */
    case FN_Com_SetFrameRateTarget: {
        if (c->x[30] != IMG(0x3a5b340ull)) return 0;
        return rt_target_fps_apply(c, rt_gfx_fps_limit());
    }
    /* SwappyVk doQueuePresent bypass: present directly via mpfnQueuePresentKHR (x0+0x370) */
    case FN_SwappyVkFallback_doQueuePresent:
    case FN_SwappyVkGoogleDisplayTiming_doQueuePresent: {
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
    case FN_CL_GamepadViewAngles: {
        static __thread int inside_aim = 0;
        if (inside_aim) return 0;
        int client = (int)(int32_t)c->x[0];
        uint64_t cl = client_active_452(client);
        uint32_t key0 = cl ? ld32(cl + 0x138d0) : 0;
        inside_aim = 1;
        uint64_t sv[31];
        memcpy(sv, c->x, sizeof sv);
        uint64_t save_lr = c->x[30];
        rt_call(c, IMG(FN_CL_GamepadViewAngles));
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
            uint64_t phase = IMG(G_luiPhase);
            uint32_t ph0 = ld32(phase);
            uint64_t regs[31];
            memcpy(regs, c->x, sizeof regs);
            if (ph0 > 1) st32(phase, 1);
            c->x[0] = 0;
            c->x[30] = 0;
            rt_call(c, IMG(FN_LUI_RefreshButtonPrompts));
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
    case FN_CL_GamepadMove: {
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
    case FN_CL_LookDelta: {
        extern int rt_kbm_gyro_take(float *pitch, float *yaw);
        float p = 0, y = 0;
        if (!rt_kbm_gyro_take(&p, &y)) return 0;
        *(float *)(uintptr_t)c->x[0] = p;
        *(float *)(uintptr_t)c->x[1] = y;
        c->x[0] = 1;
        return 1;
    }
    /* KBM HUD key prompt text (4.5.2 equiv of 3.10 0x1f6e05c) */
    case FN_LUI_GetKeyPromptText: {
        extern const char *rt_kbm_prompt_text(int keynum);
        const char *t = rt_kbm_prompt_text((int)(c->x[1] & 0xff));
        if (!t) return 0;
        c->x[0] = (uint64_t)(uintptr_t)t;
        return 1;
    }
    /* Battle Royale 4.5.2 hooks (GWeaponMap_Limit, ClientThink_real, BotThink, BotUserCmd, G_Damage, Thread 0x35 stop) */
    case FN_GWeaponMap_Limit: { /* GWeaponMap_Limit(x0=gt, x1=cfg, w2=count, x3=u16 *bits_out) */
        uint32_t cnt = (uint32_t)(c->x[2] & 0xffffu);
        uint64_t bits_out = c->x[3];
        uint32_t use = cnt;
        if (g_is_br && use < 511u) use = 511u;
        if (use > 0xffu && bits_out && !IsBadWritePtr((void *)(uintptr_t)bits_out, 2)) {
            uint16_t bits = (uint16_t)(32 - __builtin_clz(use));
            st16(bits_out, bits);
            c->x[0] = use;
            static int nlog_wm;
            if (nlog_wm++ < 20) {
                fprintf(stderr, "[452-br] GWeaponMap_Limit: gt=%u cnt=%u -> %u (bits=%u)\n",
                        (unsigned)c->x[0], cnt, use, (unsigned)bits);
                fflush(stderr);
            }
            return 1;
        }
        return 0;
    }
    case FN_ClientThink_real: { /* ClientThink_real(ent) — BR fixed squad drop & Survival wave director */
        if (g_surv.active) {
            Ctx sv = *c;
            surv452_client_think(c, sv.x[0]);
            *c = sv;
        }
        if (!g_br_cfg[0]) return 0;
        Ctx sv = *c;
        br452_place(c, sv.x[0]);
        *c = sv;
        return 0;
    }
    case FN_BotThink: { /* BotThink(clientNum) — BR bot death drops & starter weapon equip */
        if (!g_br_cfg[0]) return 0;
        Ctx sv = *c;
        br452_dd_run(c);
        *c = sv;
        br452_arm(c, (int)(int32_t)sv.x[0]);
        *c = sv;
        return 0;
    }
    case FN_BotUserCmd: { /* BotUserCmd(ent, cmd, ...) — BR bot fists->gun fallback */
        if (!g_br_cfg[0]) return 0;
        Ctx sv = *c;
        uint64_t nc = br452_command(c, sv.x[0], sv.x[1]);
        *c = sv;
        if (nc) c->x[1] = nc;
        return 0;
    }
    case FN_Bot_BuildUserCmd: { /* Bot_BuildUserCmd(sv_client_t *client, usercmd_s *cmd) — Human-like Bots */
        if (!g_mp_active || g_frontend_room) return 0;
        return bots452_usercmd_hook(c, g_is_br);
    }
    case FN_G_Damage: { /* G_Damage(targ, inflictor, attacker, ..., w5=damage) — Survival scaling & BR downed protection */
        if (g_surv.active && c->x[0] && !IsBadReadPtr((void *)(uintptr_t)c->x[0], 0x180)) {
            int vid = (int)(int16_t)ld16(c->x[0]);
            int att = (c->x[2] && !IsBadReadPtr((void *)(uintptr_t)c->x[2], 4)) ? (int)(int16_t)ld16(c->x[2]) : -1;
            if ((vid >= 1 && vid < SURV452_MAXC && g_surv.parked[vid]) ||
                (att >= 1 && att < SURV452_MAXC && g_surv.parked[att]) ||
                g_surv.phase != 1) {
                c->x[0] = 0;
                return 1; /* no damage to/from parked bots or during intermission */
            }
            int dmg = (int)(int32_t)c->x[5];
            if (dmg > 0) {
                if (vid == 0 && att >= 1 && att < SURV452_MAXC) {
                    int nd = (dmg * g_surv.dmg_to_player_pct) / 100;
                    if (nd < 1) nd = 1;
                    c->x[5] = (uint32_t)nd;
                } else if (att == 0 && vid >= 1 && vid < SURV452_MAXC) {
                    g_surv.last_hit_ms[vid] = now_ms_452();
                    int nd = (dmg * g_surv.dmg_to_bot_pct) / 100;
                    if (nd < 1) nd = 1;
                    c->x[5] = (uint32_t)nd;
                }
            }
        }
        if (!g_is_br || !br452_enabled() || !c->x[0] || !c->x[2]) return 0;
        if (IsBadReadPtr((void *)(uintptr_t)c->x[0], 0x180) || IsBadReadPtr((void *)(uintptr_t)c->x[2], 4)) return 0;
        int att = (int)(int16_t)ld16(c->x[2]);
        if (att < 1 || att >= BR452_MAXC) return 0;
        int vid = (int)(int16_t)ld16(c->x[0]);
        if (vid != 0) return 0; /* human player only; downed bots can still be finished */
        uint64_t vc = ld64(c->x[0] + 0x170);
        if (!vc || !br452_is_downed(vc)) return 0;
        static int nlog_dp;
        if (nlog_dp++ < 32) {
            fprintf(stderr, "[452-br] downed protection: dropped hit on downed human by bot %d (hp=%d downed=1)\n",
                    att, (int)(int32_t)ld32(c->x[0] + 0x1d8));
            fflush(stderr);
        }
        c->x[0] = 0;
        return 1;
    }
    case FN_Sys_StopEngineThread35: { /* Stop engine thread 0x35 (Umbra collection) and wait (4.5.2 equiv of 3.10 0x134b838) */
        static int on = -1;
        if (on < 0) { const char *e = getenv("WZM_THREAD35_WAIT"); on = !(e && !strcmp(e, "0")); }
        if (!on) return 0;
        Ctx sv = *c;
        /* Set stop flag via 0x3ed2140(0x35) and wake futex word at IMG(0xc30aaf0) via 0x3ed2f18 */
        c->x[0] = 0x35; c->x[30] = 0;
        rt_call(c, IMG(FN_Sys_RequestThreadStop));
        volatile uint64_t *fw = (volatile uint64_t *)(uintptr_t)IMG(G_thread35Wake);
        uint64_t old = __atomic_fetch_or(fw, 1ull, __ATOMIC_RELEASE);
        if ((old >> 32) != 0) {
            c->x[0] = IMG(G_thread35Wake); c->x[30] = 0;
            rt_call(c, IMG(FN_Sys_FutexWake));
        }
        int acked = 0;
        for (int ms = 0; ms < 3000; ms += 2) {
            c->x[0] = 0x35; c->x[30] = 0;
            rt_call(c, IMG(FN_Sys_IsThreadStopped));
            if (c->x[0] & 1u) { acked = 1; break; }
            Sleep(2);
        }
        if (acked) {
            c->x[0] = 0x35; c->x[30] = 0; rt_call(c, IMG(0x3ed20ecull));
            c->x[0] = 0x35; c->x[30] = 0; rt_call(c, IMG(0x3ed21a0ull));
            *c = sv;
            c->x[0] = 0;
            return 1;
        }
        fprintf(stderr, "[452-br] engine thread 0x35 did not stop within 3 s: bypassing wait for clean exit\n");
        fflush(stderr);
        *c = sv;
        c->x[0] = 0;
        return 1;
    }
    /* Engine events: every function that touches one, see shims_pthread.c */
    case FN_Sys_SetEvent: rt_guest_event_set(c->x[0]); return 1;
    case FN_Sys_ResetEvent: rt_guest_event_reset(c->x[0]); return 1;
    case FN_Sys_CreateEvent: rt_guest_event_init(c->x[2], (int)c->x[0], (int)c->x[1]); return 1;
    case FN_Sys_DestroyEvent: return 1;
    case FN_Sys_WaitEventTimeout: c->x[0] = (uint64_t)rt_guest_event_wait(c, c->x[0], (uint32_t)c->x[1]); return 1;
    case FN_Sys_WaitEvent: rt_guest_event_wait(c, c->x[0], 0xffffffffu); return 1;
    default:
        return 0;
    }
}

/* ---------------- Mid-function instruction hooks (--insn-hooks) ---------------- */
extern void db_find_free_asset_entry(Ctx *c);
int rt_insn_hook(Ctx *c, int mod, uint64_t off) {
    if (mod != 0) return 0;
    if (off == SITE_DB_FindFreeAssetEntry) { db_find_free_asset_entry(c); return 0; }

    if (off == 0x15db3dcull) {
        /* Party_RequestStart can time out after the remote match is already live. */
        if (g_lan_role == LAN452_CLIENT && g_lan_remote_connect && wzm452_client0_state() >= 7) {
            static int logged;
            if (!logged) {
                logged = 1;
                fprintf(stderr, "[452-lan] ignoring redundant party-start request on established remote route\n");
                fflush(stderr);
            }
            c->x[0] = 0;
            return 1;
        }
        return 0;
    }

    if (off == 0x367bde0ull) {
        /* The frontend-to-level transition may recycle global_stream_cfwd_mp's DB entry.
         * Include its retained NCS asset in the native sort list without overwriting the new entry. */
        if (g_lan_role == LAN452_CLIENT && g_global_ncs_saved && c->x[21] < 0x44c) {
            int found = 0;
            for (uint32_t i = 0; i < (uint32_t)c->x[21]; i++) {
                uint64_t asset = ld64(c->sp + 0x88 + (uint64_t)i * 8);
                if (asset && !IsBadReadPtr((void *)(uintptr_t)asset, 8) &&
                    ld64(asset) == 0x7f731c3bf434eec2ull) { found = 1; break; }
            }
            if (!found) {
                st64(c->sp + 0x88 + c->x[21] * 8, (uint64_t)(uintptr_t)g_global_ncs_asset);
                c->x[21]++;
                fprintf(stderr, "[452-lan] included retained global_stream_cfwd in native NCS build\n");
                fflush(stderr);
            }
        }
        return 0;
    }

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
    if (off == 0x3e969f4ull) {
        /* The main thread cancels the image streams and waits here for their reads while it holds
         * critical section 0x28. Only the database thread submits queued reads, and it takes the
         * same lock when a zone finishes loading. Submit from here so the wait always ends. */
        c->x[0] = IMG(G_fileStreamManager);
        rt_call(c, IMG(FN_FileStream_SubmitReads));
        c->x[0] = 0;  /* the sleep time that this instruction passes on */
        return 0;
    }
    if (off == 0x3a5b33cull) {
        /* Frame-rate target override (4.5.2 equiv of 3.10 0x1449cec, target int 0x56268c8) */
        return rt_target_fps_apply(c, rt_gfx_fps_limit());
    }
    if (off == SITE_CL_ThirdPersonCall) {
        if (c->x[24]) { g_local_player_state = c->x[24]; g_local_ps_ms = now_ms_452(); }
        return 0;
    }
    if (off == 0x362c03cull) {
        if ((int32_t)c->x[0] == -1) c->x[0] = 0;
        return 0;
    }
    if (off == 0x3a564bcull || off == 0x3a5666cull) {
        if (g_ui_restart_armed && !g_ui_restarted && !g_lan_remote_connect && !g_pending_lobby) {
            g_ui_restart_armed = 0;
            g_ui_restarted = 1;
            Ctx sv = *c;
            c->x[30] = 0; rt_call(c, IMG(FN_UI_PrepareRestart));
            c->x[30] = 0; rt_call(c, IMG(FN_UI_RestartInit));
            *c = sv;
            fprintf(stderr, "[452-match] triggered post-enter UI restart\n");
            fflush(stderr);
        }
        return 0;
    }

    if (off == 0x3cf0998ull) {
        /* 3.10 parity (0x2234568): restore SV_PacketEvent Loop 1 draining remote DemonWare/bdNet
         * packets via NET_GetRouterPacket (0x3bae068) into SV_PacketDispatch (0x3cefbe0).
         * Non-server OOB packets (infoRequest, joinParty, partyHeartbeat, etc.) are deferred
         * natively by 0x3cefbe0 -> 0x3ba1558 to CL_PacketPump (0x3ba15f8) on the main thread. */
        if (g_lan_role == LAN452_HOST && (c->x[22] & 1) && !g_in_hook_fn) {
            uint64_t sv_dvar = ld64(IMG(0xbeae000ull) + 3576);
            int sv_running = (sv_dvar && !IsBadReadPtr((void *)(uintptr_t)(sv_dvar + 40), 1) &&
                              (ld8(sv_dvar + 40) & 1));
            if (sv_running) {
                uint64_t pkt = c->x[0];
                Ctx sv = *c;
                for (int iter = 0; iter < 64; iter++) {
                    c->x[0] = pkt;
                    c->x[1] = 0x800ull;
                    c->x[30] = 0;
                    rt_call(c, IMG(FN_NET_InitPacket));
                    c->x[0] = pkt;
                    c->x[30] = 0;
                    rt_call(c, IMG(FN_NET_GetRouterPacket));
                    int r = (int32_t)c->x[0];
                    if (r <= 0) break;

                    c->x[0] = pkt;
                    c->x[30] = 0;
                    g_native_remote_oob = 1;
                    rt_call(c, IMG(FN_SV_PacketDispatch));
                    g_native_remote_oob = 0;
                }
                *c = sv;
            }
        }
        return 0;
    }

    if (!g_flow_active) return 0;

    switch (off) {
    case 0x3a26c0cull: { /* A closing remote-party menu can leave this Lua context table null. */
        uint64_t address = c->x[8] + 0x20c0;
        if (g_lan_role == LAN452_HOST && IsBadReadPtr((void *)(uintptr_t)address, 8)) {
            c->x[0] = 0;
            return 1;
        }
        return 0;
    }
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
        if ((g_connect_steer_on || g_in_ai_create || g_in_bot_add ||
             (g_lan_role == LAN452_HOST && !g_frontend_room)) && (c->x[26] & 0xff) == 0)
            c->x[26] = 1;
        return 0;
    case 0x3ccd18cull:
        if (!g_native_remote_oob &&
            (g_connect_steer_on || g_in_ai_create || g_in_bot_add ||
             (g_lan_role == LAN452_HOST && !g_frontend_room)))
            c->x[26] = 0;
        return 0;
    case 0x3ccd738ull:
        if (g_native_remote_oob) c->x[26] = 0;
        return 0;
    case 0x3cce530ull:
        if (!g_native_remote_oob &&
            (g_connect_steer_on || (g_lan_role == LAN452_HOST && !g_frontend_room)))
            c->x[0] = 0;
        return 0;
    case 0x3ccee30ull:
        if (!g_native_remote_oob && g_connect_steer_on && c->x[22] && !IsBadWritePtr((void *)(uintptr_t)(c->x[22] + 8), 1)) {
            st8(c->x[22] + 8, 5);
            g_gamestate_client = c->x[22];
        } else if (g_native_remote_oob && g_lan_role == LAN452_HOST && !g_frontend_room && c->x[22] &&
                   !IsBadWritePtr((void *)(uintptr_t)(c->x[22] + 8), 1)) {
            uint8_t st = ld8(c->x[22] + 8);
            g_remote_gs_client = c->x[22];
            st8(c->x[22] + 8, 5);
            fprintf(stderr, "[452-lan] SV_DirectConnect remote slot %#llx (state=%u -> 5)\n",
                    (unsigned long long)c->x[22], st);
            fflush(stderr);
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
            uint64_t base = ld64(IMG(GOT_clientConnections));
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
        if (!g_gamestate_client || c->x[0] == g_gamestate_client) {
            if ((b == 5 || b == 7) && (!g_start_released || g_world_byte)) c->x[20] = 0;
            else if (g_connect_steer_on && b >= 5) c->x[20] = 0;
        }
        return 0;
    }
    case 0x3ccf91cull:
        if ((!g_gamestate_client || c->x[19] == g_gamestate_client) && g_start_released && !g_world_byte) {
            c->x[8] = 7;
            g_world_byte = 1;
        }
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
        if (g_gamestate_client && !(g_lan_role == LAN452_CLIENT && g_lan_remote_connect)) g_gamestate_armed = 1;
        fprintf(stderr, "[452-match] strt_resp accepted -> armed gamestate for %#llx\n", (unsigned long long)g_gamestate_client);
        fflush(stderr);
        return 0;
    default:
        return 0;
    }
}
