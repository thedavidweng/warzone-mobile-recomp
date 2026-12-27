/* Lab mod offline port (task 11) — the Lua-injection bridge.
 *
 * The Lab mod's entire offline experience (boot -> MainMenuMobile -> local match) is a 34 KB Lua
 * state machine that the mod injects into the game's global lua_State once every ~1.5 s. On Android
 * it does this with a Frida onLeave hook on lua_pcall; here we port it as a native intercept in
 * rt_fn_hook (runtime/rt.c, case 0x47ded18). Each tick we run the engine's real pcall, then push
 * loadstring(defaultLua), run it, and dispatch the one-line status it returns.
 *
 * Lua C-API entry points (image offsets) and the global-state pointer come from the Lab script
 * (recomp_lab/lab_script.js) / recomp/lab_patch_map.csv. defaultLua is embedded verbatim.
 */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>   /* [survival] VirtualQuery (debug weapon names) */
#endif
#include "rt.h"
#ifndef _WIN32
#include "linux_compat.h"   /* Interlocked* etc. used outside the _WIN32 blocks (native Linux build) */
#endif
#include "rt_dev.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "lab_default_lua.h"
#include "wzm_gfx_lua.h"
#include "wzm_surv_lua.h"   /* [survival] wzmSurvival.lua + wzmShop.lua */

/* Diagnostic probe (WZM_LAB_PROBE=1): report which frontend UI globals exist, to see how far init got. */
static const char lab_probe_lua[] =
  "local r={} local function has(n) local v=rawget(_G,n) r[#r+1]=n..(v~=nil and '+' or '-') end "
  "for _,n in ipairs({'MenuBuilder','OPERATOR','LUI','FrontEndScene','PLAYER_DATA','CoD','Engine','Fences','DataSources','CDNI','Lobby','MatchRules','Dvar','Streaming','Prefetch','DownloadManager'}) do has(n) end "
  "local lui=rawget(_G,'LUI') r[#r+1]='primaryRoot'..((lui and lui.primaryRoot) and '+' or '-') "
  "return table.concat(r,' ')";   /* SAFE globals probe only — DataSource/LoadFile access crashes the VM (scene not built) */

#define LUA_GETTOP        0x47d9c6c   /* int   lua_gettop(L) */
#define LUA_SETTOP        0x47d9c7c   /* void  lua_settop(L, idx) */
#define LUA_GETFIELD      0x47dd3f4   /* void  lua_getfield(L, idx, const char *k) */
#define LUA_PUSHSTRING    0x47dcb60   /* void  lua_pushstring(L, const char *s) */
#define LUA_PCALL         0x47ded18   /* int   lua_pcall(L, nargs, nresults, errfunc) */
#define LUA_TOLSTRING     0x47dbd60   /* const char *lua_tolstring(L, idx, size_t *len) */
#define LUA_GLOBALSINDEX  (-10002)
#define LAB_GLOBAL_STATE  0xb7e0958   /* *(img+this) = the lua_State the engine's frontend uses */

/* Set while we are driving our own pcalls, so the hook lets those run the real function. */
static __thread int lab_in_bridge = 0;
static __thread uint64_t lab_bridge_since;   /* when lab_in_bridge was set (see lab_lua_bridge) */

/* Call guest function at image offset `off` with args in x0..x3; returns x0. Caller sets lab_in_bridge. */
static uint64_t lab_call(Ctx *c, uint64_t off, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3) {
    c->x[0] = a0; c->x[1] = a1; c->x[2] = a2; c->x[3] = a3; c->x[30] = 0;
    rt_call(c, IMG(off));
    return c->x[0];
}

static uint64_t lab_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

/* six-argument guest call (x0..x5) */
static uint64_t lab_call6(Ctx *c, uint64_t off, uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5) {
    c->x[0] = a0; c->x[1] = a1; c->x[2] = a2; c->x[3] = a3; c->x[4] = a4; c->x[5] = a5; c->x[30] = 0;
    rt_call(c, IMG(off));
    return c->x[0];
}

/* lab310CreateMatch (Lab script L763-779), the native half of the Lab's local Play button: the Lua returns
 * "local-create-match-lobby:<map>:<squad>" once per Play press (phase create -> start), then sets the match rules,
 * bot teams and calls MP_COMMON.StartPrivateMatch itself. Native steps: 0x20e5690(0); flags = 0x145c3ac();
 * maxPlayers = dvar at **(img+0x5658b98), value +0x28; party = 0x118ca08(); 0x119e908(party, 0, 1);
 * 0x145c9f0(party, 0, 0, flags, maxPlayers, 0) = create the local lobby. The BR-only parts of the Lab version
 * (fixed squad placement, BR bot weapons) are not needed for the Multiplayer modes. */
/* ---- Battle Royale: the Lab's fixed squad placement, BR bot starter weapons and downed protection ----
 * Ported from the Lab script (lab_script.js: "Map-specific fixed-squad placement" L446-501, installBattleRoyaleBotWeapons
 * L566-761, "Downed protection" L505-532). Offline nobody flies the infil plane, so without the placement every squad
 * stays where the pre-match put it (Rebirth: in the water) and the bots never get a gun. Hooks (tools/hooks.txt, rt.c):
 *   0x40789c0 (per client, server): a client that enters the match (pm_type 1 -> 0) is put high above its squad's spot
 *             (Rebirth 2 x 8 grid at 2200 units, Verdansk 4 x 4 at 4000) and held over it until it lands;
 *   0x4070928 (per client id): 15 s after a bot has landed it gets a random starter gun (+ ammo, equipped);
 *   0x4070b64 (bot command): a bot command that asks for fists is given the bot's gun instead;
 *   0x40a4a90 (damage): attacks by clients 1..63 on a HUMAN player who is already downed are dropped.
 * Active on mp_mgl_escape4 / mp_mgl_verdansk (lab_br_reset from lab_create_match). WZM_BR_LAB=0 off. */
#define BR_MAXC 128   /* BR clients handled (2026-12-06: up to 120 bots on Verdansk; was 64) */
static uint32_t br_cfg[2048];                 /* [0] on, [1] squads, [2] Verdansk, [16 + id*8 ..] per client, [600 + team] slots (Lab grid, <= 72 clients) */
static int br_teams_per_spot = 1;
static int br_host_too = 0;   /* [debug] br_place_host=1: the host is placed like the bots */
static uint8_t br_settled[BR_MAXC]; static int32_t br_grounded[BR_MAXC]; static int32_t br_last_clock = -1;
static uint8_t br_cmd[BR_MAXC][0x258];
static struct { uint16_t id; uint8_t desc[0x5e]; const char *ref; } br_guns[16]; static int br_nguns, br_guns_done; static uint16_t br_pistol;
static int br_enabled(void) { static int on = -1; if (on < 0) { const char *e = getenv("WZM_BR_LAB"); on = !(e && !strcmp(e, "0")); } return on; }
static void br_clear(void) { for (int i = 0; i < BR_MAXC; i++) { br_grounded[i] = -1; br_settled[i] = 0; } br_nguns = 0; br_guns_done = 0; br_pistol = 0; br_last_clock = -1; }
static void brd_reset(void);   /* BR bot director (below) */
static void lab_br_reset(const char *map, int squad, int players) {
    memset(br_cfg, 0, sizeof br_cfg); br_clear(); brd_reset();
    if (squad < 1 || squad > 4) squad = 2;   /* 1 = SOLOS (2026-12-07) */
    int squads = players / squad; if (squads < 2) squads = 2; if (squads > 60) squads = 60;
    br_cfg[1] = (uint32_t)squads; br_cfg[2] = !strcmp(map, "mp_mgl_verdansk");
    br_teams_per_spot = (squads + 15) / 16;
    { extern const char *rt_setting(const char *, const char *, const char *); const char *v = rt_setting("debug", "br_place_host", "0"); br_host_too = v && atoi(v) == 1; }
    br_cfg[0] = br_enabled() && (!strcmp(map, "mp_mgl_escape4") || !strcmp(map, "mp_mgl_verdansk"));
    fprintf(stderr, "[lab] br placement %s: %d squads of %d%s\n", br_cfg[0] ? "on" : "off", squads, squad, br_cfg[2] ? " (Verdansk)" : ""); fflush(stderr);
}
#define BR_RD32(a)  (*(volatile int32_t *)(uintptr_t)(a))
#define BR_RDU16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define BR_RD64(a)  (*(volatile uint64_t *)(uintptr_t)(a))
static int32_t br_now(void) { uint64_t lv = BR_RD64(IMG(0x5657e08)); return lv ? BR_RD32(lv + 0x74) : 0; }
typedef struct { uint64_t x[32]; V128 v[32]; uint32_t nzcv; } BrSave;
static void br_save(Ctx *c, BrSave *s) { memcpy(s->x, c->x, sizeof s->x); memcpy(s->v, c->v, sizeof s->v); s->nzcv = c->nzcv; }
static void br_load(Ctx *c, BrSave *s) { memcpy(c->x, s->x, sizeof s->x); memcpy(c->v, s->v, sizeof s->v); c->nzcv = s->nzcv; }
static void br_teleport(Ctx *c, uint64_t ent, float *p, float *ang) { lab_call(c, 0x407ff18, 0, ent, (uint64_t)(uintptr_t)p, (uint64_t)(uintptr_t)ang); }
/* ---- BR bot director (2026-12-06): the first drop, zone / hunt goals; the gulag and its redeploys are the game's ----
 * Offline nobody jumps: the plane ejects everyone at the end of its path at once (one spot, often over the sea), where
 * they all land together and kill each other. The Lab grid dropped squads from 2200 units onto fixed spots (roofs, apart
 * from their squad). After a death the game sends the client to the GULAG (the "staging area" in the sea, x -12600..
 * -14000, z -1500 on Rebirth: the respawns fight there); the winners are redeployed by the game (pm 1 for ~1.5 s, then
 * a skydive from ~9000 above the map). Taking respawns out of the gulag (an earlier version of this block) broke that.
 * The game's own bot logic only gives "hunt" goals (type 1) at random path nodes, also outside the gas.
 * This block:
 *   - path nodes: *(img+0x5657f30) = {+8 count, +0x10 nodes}, 0xc8 bytes per node, origin at +0x20 (the nodes the
 *     bots' hunt goals use, 312 on Rebirth);
 *   - first drop (the first pm 1 -> 0 of a client in a match): a bot is put on a path node (next to a squad mate who
 *     has landed, else a free node inside the next safe circle, spread from the other drops); a human is put high
 *     above such a node and skydives down (the normal infil). Nothing in the gulag; a later plane exit is the game's
 *     redeploy of a gulag winner and is left alone;
 *   - goals (bots): 0x2210f9c(bot, origin, radius s0, type, yaw*, s1, w4) = BotSetScriptGoal, 0x21e9e14(bot) = clear;
 *     bot = *(client + 0x6b0) for clients of type 2 (client + 0xb360). Type 5 "critical" towards a node inside the
 *     circle when the bot is outside it, type 4 "objective" to a node inside when the game's hunt goal lies outside,
 *     and now and then to the nearest enemy;
 *   - safe circle: read on the main thread (lab_gfx_tick) with the cgame's own 0x435a108 / 0x4359fd4(cg, 0, 0, out):
 *     out {A xy, B xy, current xy, rA, rB, rCurrent} (A = the closing circle, B = the next one).
 * [debug] br_director=0 switches it off (back to the Lab grid). */
static volatile float brc_c[9]; static volatile int brc_valid; static volatile uint32_t brc_seq;
typedef struct { int32_t dead, deployed, prev_pm, deploy_t, stage_t, next_t, mode, mode_until, last_move_t, upgraded, up_t, stg, stg_t, jumped, skill_t;
                 float last[3], goal[3]; } BrBot;
static volatile uint64_t brd_srv_ms;   /* last run of the per-client server hook (a match is on) */
static BrBot brb[BR_MAXC]; static float brd_spot[BR_MAXC][3];   /* where each client was dropped (its position follows once the teleport ran) */
static int brd_used[64]; static int brd_nused; static int brd_last_eject = -1;
/* [droppath] the aircraft's flight line (2026-12-10, user: "your drop off point ... corresponds to where the helicopter /
 * plane is, just like the normal game"): the first and the latest position of the clients riding it (pm 1, before their
 * first drop), so the bots of other squads drop near the line it flew */
static float brd_path[4]; static int brd_path_n;
/* the per-client hook runs on several server worker threads at once (every bot leaves the plane in the same frame), and
 * the CRT rand() state is per thread (each new thread starts at the same seed), so: one lock and an own generator */
static volatile long brd_lock_v; static volatile uint64_t brd_rng_s = 0x9e3779b97f4a7c15ull;
#if defined(__x86_64__)
#define cpu_relax() __builtin_ia32_pause()
#else
#define cpu_relax() __asm__ volatile("yield")
#endif
static void brd_lock(void) { while (__atomic_exchange_n(&brd_lock_v, 1, __ATOMIC_ACQUIRE)) { while (brd_lock_v) cpu_relax(); } }
static void brd_unlock(void) { __atomic_store_n(&brd_lock_v, 0, __ATOMIC_RELEASE); }
static unsigned brd_rand(void) {
    uint64_t x = __atomic_add_fetch(&brd_rng_s, 0x9e3779b97f4a7c15ull, __ATOMIC_RELAXED);
    x ^= x >> 30; x *= 0xbf58476d1ce4e5b9ull; x ^= x >> 27; x *= 0x94d049bb133111ebull; x ^= x >> 31; return (unsigned)(x >> 1);
}
static int brd_on(void) { static int on = -1; if (on < 0) { extern const char *rt_setting(const char *, const char *, const char *); const char *v = rt_setting("debug", "br_director", "1"); on = !(v && atoi(v) == 0); } return on; }
/* [humanbots] per-bot state of the human-like layer (hb_* below; port of tools/android/br_director.c, 2026-12-10) */
typedef struct { int t, fire_t, fire_start, sprint_t, next_jump, next_crouch, crouch_until, slide_t, flick, os_t, mskill_t;
                 float raw[2], acc[2], o[2], v[2], d[2], dv[2]; int run_t, tac_t, strafe_t, strafe_dir; } HbBot;   /* run_t..: [hbcombat] */
static HbBot hb_st[BR_MAXC]; static int hb_stat[8], hb_stat_t, hb_logs, hb_nstat, hb_cst[10];
static void brd_reset(void) { brd_path_n = 0; memset(brd_path, 0, sizeof brd_path); memset(hb_st, 0, sizeof hb_st); memset(hb_stat, 0, sizeof hb_stat); hb_stat_t = 0; memset(hb_cst, 0, sizeof hb_cst); memset(brb, 0, sizeof brb); for (int i = 0; i < BR_MAXC; i++) brb[i].prev_pm = -1; brd_nused = 0; brd_last_eject = -1; brc_valid = 0; }
static uint64_t brd_nodes(int *n) {
    uint64_t g = BR_RD64(IMG(0x5657f30)); if (!g) { *n = 0; return 0; }
    int k = BR_RD32(g + 8); uint64_t a = BR_RD64(g + 0x10);
    if (!a || k <= 0 || k > 20000) { *n = 0; return 0; }
    *n = k; return a;
}
static float *brd_node(uint64_t a, int i) { return (float *)(uintptr_t)(a + (uint64_t)i * 0xc8 + 0x20); }
static float brd_d2(const float *a, const float *b) { float dx = a[0] - b[0], dy = a[1] - b[1]; return dx * dx + dy * dy; }
static int brd_nearest(const float *p, float *d2out) {
    int n; uint64_t a = brd_nodes(&n); int best = -1; float bd = 3.4e38f;
    for (int i = 0; i < n; i++) { float d = brd_d2(brd_node(a, i), p); if (d < bd) { bd = d; best = i; } }
    if (d2out) *d2out = bd; return best;
}
static int brd_nearest2d(const float *p) {   /* the node under a point in the air (x / y only) */
    int n; uint64_t a = brd_nodes(&n); int best = -1; float bd = 3.4e38f;
    for (int i = 0; i < n; i++) { float *q = brd_node(a, i); if (q[0] == 0.f && q[1] == 0.f) continue;
        float dx = q[0] - p[0], dy = q[1] - p[1], d = dx * dx + dy * dy; if (d < bd) { bd = d; best = i; } }
    return best;
}
static int brd_offmap(const float *p) {   /* [droppath] over the sea / past the map edge: farther from the nearest path node
                                         * (x / y) than 1.5 x the nodes' mean spacing (Rebirth ~1450, Verdansk wider) */
    int n; uint64_t a = brd_nodes(&n); if (!a || n < 4) return 0;
    float b0[4] = { 3.4e38f, 3.4e38f, -3.4e38f, -3.4e38f }, bd = 3.4e38f; int m = 0;
    for (int i = 0; i < n; i++) { float *q = brd_node(a, i); if (q[0] == 0.f && q[1] == 0.f) continue; m++;
        if (q[0] < b0[0]) b0[0] = q[0]; if (q[1] < b0[1]) b0[1] = q[1]; if (q[0] > b0[2]) b0[2] = q[0]; if (q[1] > b0[3]) b0[3] = q[1];
        float dx = q[0] - p[0], dy = q[1] - p[1], d = dx * dx + dy * dy; if (d < bd) bd = d; }
    if (m < 4) return 0;
    float sp2 = (b0[2] - b0[0]) * (b0[3] - b0[1]) / (float)m;   /* mean spacing squared */
    return bd > 2.25f * sp2;
}
static float brd_path_d2(const float *q) {   /* squared x / y distance to the flight line (straight); 0 when not known */
    if (brd_path_n < 2) return 0.f;
    float ax = brd_path[0], ay = brd_path[1], bx = brd_path[2] - ax, by = brd_path[3] - ay, L = bx * bx + by * by;
    if (L < 1000.f * 1000.f) return 0.f;
    float t = ((q[0] - ax) * bx + (q[1] - ay) * by) / L;   /* the whole straight line: a human may have jumped early */
    float dx = q[0] - (ax + t * bx), dy = q[1] - (ay + t * by); return dx * dx + dy * dy;
}
/* the safe circle to steer by: the next one (B) when it is known, else the closing one (A) */
static int brd_circle(float *cx, float *cy, float *r) {
    if (!brc_valid) return 0;
    float rb = brc_c[7], ra = brc_c[6];
    if (rb > 100.f && rb < 200000.f) { *cx = brc_c[2]; *cy = brc_c[3]; *r = rb; return 1; }
    if (ra > 100.f && ra < 200000.f) { *cx = brc_c[0]; *cy = brc_c[1]; *r = ra; return 1; }
    return 0;
}
static int brd_inside(const float *p, float margin) {
    float cx, cy, r; if (!brd_circle(&cx, &cy, &r)) return 1;
    float dx = p[0] - cx, dy = p[1] - cy, rr = r * margin; return dx * dx + dy * dy <= rr * rr;
}
/* main thread (lab_gfx_tick): the cgame's safe-circle state */
static void br_circle_tick(Ctx *c) {
    if (!br_cfg[0] || !brd_on()) { brc_valid = 0; return; }
    /* only while a BR match runs: the per-client server hook ran in the last 2 s (the map-name dvar at img+0xb8d85b0
     * still says mp_frontend_mgl in a match, so it can't tell) */
    if (!brd_srv_ms || lab_now_ms() - brd_srv_ms > 2000) { brc_valid = 0; return; }
    static int ndiag, lastdiag;
    uint64_t tab = BR_RD64(IMG(0x56581f0)); uint64_t cg = tab ? BR_RD64(tab) : 0;
    if (!cg) { if (ndiag < 12 && (unsigned)(br_now() - lastdiag) > 10000u) { ndiag++; lastdiag = br_now(); fprintf(stderr, "[lab] br circle: no cgame (tab %#llx)\n", (unsigned long long)tab); fflush(stderr); } return; }
    BrSave s; br_save(c, &s);
    static float out[16]; memset(out, 0, sizeof out);
    uint64_t f = BR_RD64(IMG(0xebe03e8)); int alt = f && (*(volatile uint8_t *)(uintptr_t)(f + 0x28) & 1);
    uint64_t ok = lab_call(c, alt ? 0x4359fd4 : 0x435a108, cg, 0, 0, (uint64_t)(uintptr_t)out) & 1;
    br_load(c, &s);
    if (!ok) { brc_valid = 0;
        if (ndiag < 12 && (unsigned)(br_now() - lastdiag) > 10000u) { ndiag++; lastdiag = br_now();
            fprintf(stderr, "[lab] br circle: none yet (alt %d, out %.0f %.0f %.0f %.0f r %.0f %.0f %.0f, t %d)\n", alt, out[0], out[1], out[2], out[3], out[6], out[7], out[8], br_now()); fflush(stderr); }
        return; }
    for (int i = 0; i < 9; i++) brc_c[i] = out[i];
    brc_valid = 1; brc_seq++;
    static float lr[2] = { -1, -1 }; static int nlog;
    if ((out[6] != lr[0] || out[7] != lr[1]) && nlog++ < 40) {
        lr[0] = out[6]; lr[1] = out[7];
        fprintf(stderr, "[lab] br circle: A (%.0f %.0f) r %.0f, next B (%.0f %.0f) r %.0f, now (%.0f %.0f) r %.0f\n",
                out[0], out[1], out[6], out[2], out[3], out[7], out[4], out[5], out[8]); fflush(stderr);
    }
}
static int brd_maxc(void) {   /* the server's client slots (*(*(img+0x5657ea0)), as the bot natives check), at most BR_MAXC */
    uint64_t p = BR_RD64(IMG(0x5657ea0)); int n = p ? BR_RD32(p) : 64;
    return n < 1 ? 1 : n > BR_MAXC ? BR_MAXC : n;
}
/* BR bot difficulty from the match start (0..3 the game's, 4 ELITE = the game's VETERAN plus the skill below, more
 * hunting, the upgrade gun sooner). The skill: the game's own per-bot difficulty settings, set by name through
 * 0x21ef5d8(bot, name, value) (= botsetdifficultysetting; names in the table at img+0xbee2738, the values live at
 * bot + 0x6758 + id). VETERAN: inaccuracy 0.25..0.75, aim response 50..150 ms, reaction 100 ms, yaw 6 / pitch 5.5,
 * bursts 450..600 ms with 600..700 ms between, awareness 25 deg, weapon range x1.5. Re-applied every 20 s (the game
 * resets them when it changes a bot's difficulty). */
int brd_diff = 4;
static int brd_elite(void) { return brd_diff >= 4; }
static const char *const brd_skill[][2] = {
    { "minInaccuracy", "0.1" }, { "maxInaccuracy", "0.35" }, { "minAimResponse", "20" }, { "maxAimResponse", "60" },
    { "minNonAutoFireDelay", "80" }, { "maxNonAutoFireDelay", "180" }, { "adsDelayFireTime", "25" }, { "adsDelayFireTimeScoped", "150" },
    { "minBurstFireTime", "700" }, { "maxBurstFireTime", "1000" }, { "minTimeBetweenBursts", "250" }, { "maxTimeBetweenBursts", "400" },
    { "averageEnemySightTime", "100" }, { "sightTurnAroundPenalty", "0.2" }, { "reactionTime", "50" },
    { "yawSpeed", "9" }, { "yawSpeedAds", "8" }, { "pitchSpeed", "8" }, { "pitchSpeedAds", "7" }, { "awareViewAngle", "60" },
    { "slideChance", "0.8" }, { "chanceToSeekOutKiller", "1" }, { "grenadeThrowbackChance", "0.5" },
    { "absoluteMaxWeapRangeScale_Rifle", "2" }, { "absoluteMaxWeapRangeScale_SMG", "2" }, { "absoluteMaxWeapRangeScale_Sniper", "2" },
    { "absoluteMaxWeapRangeScale_MG", "2" }, { "absoluteMaxWeapRangeScale_Pistol", "2" }, { "absoluteMaxWeapRangeScale_Spread", "2" },
};
static void brd_apply_skill(Ctx *c, int id, uint64_t bs) {
    int ok = 0, n = (int)(sizeof brd_skill / sizeof *brd_skill);
    for (int i = 0; i < n; i++) ok += (int)(lab_call(c, 0x21ef5d8, bs, (uint64_t)(uintptr_t)brd_skill[i][0], (uint64_t)(uintptr_t)brd_skill[i][1], 0) & 1);
    static int nl; if (nl++ < 3) { fprintf(stderr, "[lab] br elite skill: client %d, %d of %d settings set\n", id, ok, n); fflush(stderr); }
}
static uint64_t brd_ent(int i) { uint64_t all = BR_RD64(BR_RD64(IMG(0x56579d0))); return all ? all + (uint64_t)i * 0x6d8 : 0; }
static uint64_t brd_bot(int i) {
    uint64_t cl = BR_RD64(IMG(0x5657e70)); if (!cl) return 0;
    uint64_t client = BR_RD64(cl + (uint64_t)i * 8); if (!client) return 0;
    if (*(volatile uint32_t *)(uintptr_t)(client + 0xb360) != 2) return 0;
    return BR_RD64(client + 0x6b0);
}
static int brd_is_bot(int i) { return brd_bot(i) != 0; }
static int brd_alive(int i, uint64_t *psout) {
    uint64_t e = brd_ent(i); if (!e) return 0; uint64_t ps = BR_RD64(e + 0x168); if (!ps) return 0;
    if (BR_RD32(e + 0x1d0) <= 0 || BR_RD32(ps + 0x10) != 0) return 0;
    if (psout) *psout = ps; return 1;
}
/* ---- [humanbots] human-like bots (2026-12-10; Android: tools/android/br_director.c hb_*): on the bot's per-frame user
 * command (0x21efd58(server client, usercmd), hook in rt.c; client+0x6b0 = bot, bot[0] = its entity). After the game
 * filled the command:
 *   - aim: a fast turn that stops (the bot snapped onto something) starts a damped spring in the turn's direction (the
 *     view runs past and settles back); long sprays drift (random walk + slow climb); a small tremor in fights. Written
 *     to the command's view angles (+0x2c pitch, +0x30 yaw: 20-bit sign+magnitude of degrees/180); the bot's own aim is
 *     untouched, so it keeps firing while the view swings past.
 *   - movement (command bits: attack 0x1, sprint 0x2, crouch 0x80, jump 0x100): sprint while travelling, slide going into
 *     a fight, jump shots and crouch drops in fights; the game's strafe / sprint / corner-jump / slide settings.
 *   - more aggressive shooting (hb_fire): faster reactions, longer bursts, more range, seek out the killer (not on
 *     ELITE BR bots, which have the sharper brd_skill set).
 * Battle Royale (br_cfg[0]) after the plane, and multiplayer. [game] humanbots=0 turns it off, humanbots_aggr=0 only
 * the aggressive shooting. */
static const char *const hb_skill[4][2] = { { "strafeChance", "0.6" }, { "intelligentSprintLevel", "1" }, { "cornerJumpChance", "0.3" }, { "slideChance", "0.5" } };
static const char *const hb_fire[][2] = {
    { "reactionTime", "80" }, { "averageEnemySightTime", "150" }, { "minAimResponse", "30" }, { "maxAimResponse", "90" },
    { "minInaccuracy", "0.15" }, { "maxInaccuracy", "0.45" }, { "sightTurnAroundPenalty", "0.3" }, { "awareViewAngle", "55" },
    { "minBurstFireTime", "600" }, { "maxBurstFireTime", "1000" }, { "minTimeBetweenBursts", "250" }, { "maxTimeBetweenBursts", "450" },
    { "minNonAutoFireDelay", "100" }, { "maxNonAutoFireDelay", "220" }, { "adsDelayFireTime", "40" }, { "chanceToSeekOutKiller", "1" },
    { "absoluteMaxWeapRangeScale_Rifle", "1.5" }, { "absoluteMaxWeapRangeScale_SMG", "1.5" }, { "absoluteMaxWeapRangeScale_MG", "1.5" },
    { "absoluteMaxWeapRangeScale_Pistol", "1.5" }, { "absoluteMaxWeapRangeScale_Spread", "1.5" },
};
/* [hbcombat] (2026-12-11, user: "bots should tackle sprint and aim down sights when shoot, ... quickly move left to right
 * and back when shooting and when shooting they should not stop until their target is dead"; Android: br_director.c).
 * [game] humanbots_combat bits (default 15): 1 tactical sprint, 2 ADS when shooting, 4 strafe left/right while
 * shooting, 8 keep firing (no pauses between bursts). */
static const char *const hb_ads[][2] = { { "adsAllowed", "1" }, { "fireFromHipDist", "0" } };
static const char *const hb_hold[][2] = {
    { "minBurstFireTime", "6000" }, { "maxBurstFireTime", "10000" }, { "minTimeBetweenBursts", "0" }, { "maxTimeBetweenBursts", "40" },
    { "minNonAutoFireDelay", "70" }, { "maxNonAutoFireDelay", "140" },
};
static int hb_cfg_v(int k) {   /* 0 on, 1 aggressive shooting, 2 combat bits */
    static int v[3] = { -1, -1, 15 };
    if (v[0] < 0) { extern const char *rt_setting(const char *, const char *, const char *);
        const char *a = rt_setting("game", "humanbots", "1"), *b = rt_setting("game", "humanbots_aggr", "1"), *cc = rt_setting("game", "humanbots_combat", "15");
        v[1] = !(b && atoi(b) == 0); v[0] = !(a && atoi(a) == 0); v[2] = cc ? atoi(cc) : 15;
        fprintf(stderr, "[lab] human-like bots %s%s\n", v[0] ? "on" : "off", v[0] ? (v[1] ? " (aggressive shooting on)" : " (aggressive shooting off)") : ""); fflush(stderr); }
    return v[k];
}
static void hb_skills(Ctx *c, uint64_t bs, int move, int fire) {   /* caller saves / restores the registers */
    if (move) for (int i = 0; i < 4; i++) lab_call(c, 0x21ef5d8, bs, (uint64_t)(uintptr_t)hb_skill[i][0], (uint64_t)(uintptr_t)hb_skill[i][1], 0);
    if (fire) for (int i = 0; i < (int)(sizeof hb_fire / sizeof hb_fire[0]); i++) lab_call(c, 0x21ef5d8, bs, (uint64_t)(uintptr_t)hb_fire[i][0], (uint64_t)(uintptr_t)hb_fire[i][1], 0);
    int cm = hb_cfg_v(2);   /* [hbcombat] last: wins over the sets above */
    if (cm & 2) for (int i = 0; i < 2; i++) lab_call(c, 0x21ef5d8, bs, (uint64_t)(uintptr_t)hb_ads[i][0], (uint64_t)(uintptr_t)hb_ads[i][1], 0);
    if (cm & 8) for (int i = 0; i < (int)(sizeof hb_hold / sizeof hb_hold[0]); i++) lab_call(c, 0x21ef5d8, bs, (uint64_t)(uintptr_t)hb_hold[i][0], (uint64_t)(uintptr_t)hb_hold[i][1], 0);
}
static float hb_dec(int v) { float m = (float)(v & 0x7ffff) * (180.f / 524287.f); return (v >> 19) & 1 ? -m : m; }
static int hb_enc(float a) {
    while (a > 180.f) a -= 360.f; while (a < -180.f) a += 360.f;
    int neg = a < 0.f; float m = neg ? -a : a; if (m > 180.f) m = 180.f;
    int q = (int)(m * (524287.f / 180.f) + 0.5f); if (q > 524287) q = 524287;
    return (neg << 19) | q;
}
static float hb_wrap(float a) { while (a > 180.f) a -= 360.f; while (a < -180.f) a += 360.f; return a; }
static float hb_u(void) { return (float)(brd_rand() & 0xffff) / 65535.f; }
static float hb_n(void) { return (hb_u() + hb_u() + hb_u() - 1.5f) * 1.41f; }
static float hb_abs(float x) { return x < 0.f ? -x : x; }
static float hb_clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
#define HB_FIRE 0
#define HB_SPRINT 1
#define HB_JUMP 8
#define HB_CROUCH 7
#define HB_ADS 9
#define HB_TAC 44
/* [realistic] Multiplayer: the layer runs only on the bots of a team whose difficulty is REALISTIC (5, BOTS page), from the
 * match start line ("local-create-match-lobby:<map>:<squad>:0:<team 1>:<team 2>", online "...:lan-lobby-start:<n>:mp:<t1>:<t2>",
 * defaultLua.lua; free-for-all: both the same). Battle Royale: always on (2026-12-10, user: "make the realistic bots their own
 * difficulty in multiplayer"). */
int hb_real[2];
static void hb_real_parse(const char *p) {   /* p: "<team 1>:<team 2>" or NULL */
    hb_real[0] = p ? atoi(p) != 0 : 0; const char *q = p ? strchr(p, ':') : NULL; hb_real[1] = q ? atoi(q + 1) != 0 : 0;
    fprintf(stderr, "[lab] realistic bots (multiplayer): team 1 %s, team 2 %s\n", hb_real[0] ? "on" : "off", hb_real[1] ? "on" : "off"); fflush(stderr);
}
static void hb_apply(Ctx *c, uint64_t client, uint8_t *cmd) {
    int mp = !br_cfg[0];
    if (!mp && brd_last_eject < 0) return;
    uint64_t bot = BR_RD64(client + 0x6b0); if (!bot) return;
    uint64_t ent = BR_RD64(bot); if (!ent) return;
    int id = *(int16_t *)(uintptr_t)ent; if (id < 0 || id >= BR_MAXC) return;
    uint64_t ps = BR_RD64(ent + 0x168); if (!ps) return;
    if (mp && !hb_real[*(uint8_t *)(uintptr_t)(ps + 0x7bfc) == 2]) return;   /* [realistic] this team's difficulty is not REALISTIC */
    BrBot *b = &brb[id]; HbBot *h = &hb_st[id];
    int now = br_now();
    if (BR_RD32(ent + 0x1d0) <= 0 || BR_RD32(ps + 0x10) != 0 || *(volatile uint8_t *)(uintptr_t)(ps + 0x8824) || (!mp && (!b->deployed || b->dead || b->stg))) { h->t = 0; h->flick = 0; return; }
    if (!h->mskill_t || now - h->mskill_t > 20000 || now < h->mskill_t) {   /* the game's movement settings + aggressive shooting, every 20 s */
        uint64_t bs0 = brd_bot(id);
        if (bs0) { BrSave sv0; br_save(c, &sv0); hb_skills(c, bs0, 1, hb_cfg_v(1) && (mp || !brd_elite())); br_load(c, &sv0); }
        h->mskill_t = now ? now : 1;
    }
    int dtm = h->t ? now - h->t : 50; h->t = now;
    if (dtm <= 0) return;
    if (dtm > 200) { dtm = 50; h->o[0] = h->o[1] = h->v[0] = h->v[1] = h->d[0] = h->d[1] = h->dv[0] = h->dv[1] = 0.f; h->flick = 0; h->raw[0] = 999.f; }
    float dt = (float)dtm * 0.001f;
    uint64_t *btn = (uint64_t *)cmd; uint64_t cb = *btn;
    int32_t *ang = (int32_t *)(cmd + 0x2c);
    float *vel = (float *)(uintptr_t)(ps + 0x4c);
    float sp = vel[0] * vel[0] + vel[1] * vel[1];
    int firing = (int)((cb >> HB_FIRE) & 1ULL);
    if (firing) { if (!h->fire_t || now - h->fire_t > 300) h->fire_start = now; h->fire_t = now; }
    int fight = h->fire_t && now - h->fire_t < 2500;
    hb_stat[6]++; if (fight) hb_stat[5]++; if (firing) hb_stat[7]++;
    if (!hb_stat_t) hb_stat_t = now;
    else if (now - hb_stat_t >= 30000) {
        if (hb_nstat++ < 200) { fprintf(stderr, "[lab] hb last 30 s: overshoots %d, sprint frames %d, slides %d, jumps %d, crouches %d, fight frames %d of %d, firing %d (%s)\n",
            hb_stat[0], hb_stat[1], hb_stat[2], hb_stat[3], hb_stat[4], hb_stat[5], hb_stat[6], hb_stat[7], mp ? "multiplayer" : "BR"); fflush(stderr); }
        if (hb_cfg_v(2) && hb_nstat < 200) { int *q = hb_cst; fprintf(stderr, "[lab] hb combat last 30 s: tactical sprints %d, ads frames %d, strafe turns %d, speed sprint %d / tactical %d, while shooting %d\n",
            q[0], q[1], q[2], q[4] ? q[3] / q[4] : 0, q[6] ? q[5] / q[6] : 0, q[9] ? q[8] / q[9] : 0); fflush(stderr); }
        memset(hb_stat, 0, sizeof hb_stat); memset(hb_cst, 0, sizeof hb_cst); hb_stat_t = now;
    }
    /* movement */
    signed char fwd = (signed char)cmd[0xf4];
    if (!fight && fwd > 60 && !((cb >> HB_CROUCH) & 1ULL)) { cb |= 1ULL << HB_SPRINT; h->sprint_t = now; hb_stat[1]++; }
    if (fight) {
        if (h->sprint_t && now - h->sprint_t < 400 && sp > 180.f * 180.f && now - h->slide_t > 4000 && hb_u() < 0.6f) {
            cb |= (1ULL << HB_SPRINT) | (1ULL << HB_CROUCH); h->slide_t = now; h->crouch_until = now + 350; hb_stat[2]++; }
        if (!h->next_jump) h->next_jump = now + 1200 + (int)(hb_u() * 2500.f);
        else if (now >= h->next_jump) { if (hb_u() < 0.45f && sp > 40.f * 40.f) { cb |= 1ULL << HB_JUMP; hb_stat[3]++; } h->next_jump = now + 1800 + (int)(hb_u() * 3500.f); }
        if (!h->next_crouch) h->next_crouch = now + 1500 + (int)(hb_u() * 3000.f);
        else if (now >= h->next_crouch) { if (firing && hb_u() < 0.4f) { h->crouch_until = now + 350 + (int)(hb_u() * 600.f); hb_stat[4]++; } h->next_crouch = now + 2500 + (int)(hb_u() * 4000.f); }
    } else { h->next_jump = 0; h->next_crouch = 0; }
    if (now < h->crouch_until) cb |= 1ULL << HB_CROUCH;
    {   /* [hbcombat] */
        int cm = hb_cfg_v(2), shooting = firing || (h->fire_t && now - h->fire_t < 500);
        float spd = __builtin_sqrtf(sp);
        if ((cm & 1) && !fight && ((cb >> HB_SPRINT) & 1ULL) && !((cb >> HB_CROUCH) & 1ULL)) {
            /* tactical sprint = command bit 44, held (found 2026-12-11 on Android by probing bits while sprinting: speed
             * ~205 -> ~283; a second sprint press does nothing). After 0.3 s of running; the game ends / recharges it. */
            if (!h->run_t) h->run_t = now;
            if (now - h->run_t > 300 && fwd > 60) { cb |= 1ULL << HB_TAC; if (!h->tac_t || now - h->tac_t > 1500) hb_cst[0]++; h->tac_t = now; hb_cst[5] += (int)spd; hb_cst[6]++; }
            else { hb_cst[3] += (int)spd; hb_cst[4]++; }
        } else h->run_t = 0;
        if ((cm & 2) && shooting && now - h->slide_t > 450) { cb |= 1ULL << HB_ADS; cb &= ~(1ULL << HB_SPRINT); hb_cst[1]++; }
        if (shooting) { hb_cst[8] += (int)spd; hb_cst[9]++; }
        if ((cm & 4) && shooting) {   /* quick left / right steps while shooting */
            if (now >= h->strafe_t || now < h->strafe_t - 1000) { h->strafe_dir = h->strafe_dir > 0 ? -1 : 1; h->strafe_t = now + 200 + (int)(hb_u() * 350.f); hb_cst[2]++; }
            cmd[0xf5] = (uint8_t)(int8_t)(h->strafe_dir > 0 ? 127 : -127);
        }
    }
    *btn = cb;
    /* aim */
    float raw[2] = { hb_dec(ang[0]), hb_dec(ang[1]) };
    if (h->raw[0] > 900.f) { h->raw[0] = raw[0]; h->raw[1] = raw[1]; return; }
    float d0 = hb_wrap(raw[0] - h->raw[0]), d1 = hb_wrap(raw[1] - h->raw[1]);
    h->raw[0] = raw[0]; h->raw[1] = raw[1];
    float rate = (hb_abs(d0) + hb_abs(d1)) / dt;
    if (now - h->os_t < 600) { h->flick = 0; }
    else if (rate > 90.f) { if (!h->flick) { h->flick = 1; h->acc[0] = h->acc[1] = 0.f; } h->acc[0] += d0; h->acc[1] += d1; }
    else if (h->flick && rate < 30.f) {
        h->flick = 0;
        float mag = hb_abs(h->acc[0]) + hb_abs(h->acc[1]);
        if (mag > 8.f && hb_u() < (fight || mag > 25.f ? 0.8f : 0.5f)) {
            float A = hb_clamp(mag * (0.06f + 0.12f * hb_u()) + 0.4f + hb_u(), 0.8f, 7.f);
            float k = 1.9f * A * 11.f / mag;
            h->v[0] += h->acc[0] * k * 0.5f; h->v[1] += h->acc[1] * k;
            h->os_t = now; hb_stat[0]++;
        }
    }
    const float w0 = 11.f, z = 0.45f;
    for (int i = 0; i < 2; i++) {
        h->v[i] += (-w0 * w0 * h->o[i] - 2.f * z * w0 * h->v[i]) * dt;
        h->o[i] += h->v[i] * dt;
        h->o[i] = hb_clamp(h->o[i], -10.f, 10.f);
    }
    float sprayed = firing && h->fire_start ? (float)(now - h->fire_start) * 0.001f : 0.f;
    float amp = sprayed > 0.35f ? hb_clamp((sprayed - 0.35f) * 1.2f, 0.f, 1.8f) : 0.f;
    for (int i = 0; i < 2; i++) {
        h->dv[i] += (hb_n() * 6.f * amp - 3.f * h->dv[i] - 4.f * h->d[i]) * dt;
        h->d[i] += h->dv[i] * dt;
        if (amp == 0.f) h->d[i] *= 0.85f;
    }
    if (amp > 0.f) h->d[0] -= 0.6f * amp * dt;
    h->d[0] = hb_clamp(h->d[0], -3.f, 2.f); h->d[1] = hb_clamp(h->d[1], -2.5f, 2.5f);
    float tremor = fight ? 0.08f : 0.f;
    float p = raw[0] + h->o[0] + h->d[0] + hb_n() * tremor, y = raw[1] + h->o[1] + h->d[1] + hb_n() * tremor;
    p = hb_clamp(p, -85.f, 85.f);
    ang[0] = hb_enc(p); ang[1] = hb_enc(y);
    if (hb_logs < 6 && hb_abs(h->o[1]) > 2.f) { hb_logs++; fprintf(stderr, "[lab] hb overshoot bot %d: view %.1f %.1f, offset %.2f %.2f, drift %.2f%s\n", id, raw[0], raw[1], h->o[0], h->o[1], h->d[1], firing ? ", firing" : ""); fflush(stderr); }
}
/* rt.c hook 0x21efd58 (bot user command builder, x0 = server client, x1 = usercmd): the game's command first, then the layer */
int lab_hb_hook(Ctx *c) {
    static __thread int in = 0;
    if (in || !hb_cfg_v(0)) return 0;
    uint64_t client = c->x[0], cmd = c->x[1];
    in = 1; rt_call(c, IMG(0x21efd58)); in = 0;
    if (client && cmd) { BrSave s; br_save(c, &s); hb_apply(c, client, (uint8_t *)(uintptr_t)cmd); br_load(c, &s); }
    return 1;
}
/* the staging area (pre-match / Resurgence respawn holding spot: Rebirth x -13000..-14000 at sea, z -1400..-1700;
 * Verdansk x 36000..39000): off the map, i.e. outside the path nodes' box by 2000, or under its lowest node by 800.
 * Not "far from any node": Verdansk has open stretches with no node for 2500+ units. */
static int brd_staging(const float *p) {
    static uint64_t ka; static int kn; static float bb[6];
    int n; uint64_t a = brd_nodes(&n); if (!a) return 1;
    if (a != ka || n != kn) {
        float b0[6] = { 3.4e38f, 3.4e38f, 3.4e38f, -3.4e38f, -3.4e38f, -3.4e38f };
        for (int i = 0; i < n; i++) { float *q = brd_node(a, i); if (q[0] == 0.f && q[1] == 0.f) continue;
            for (int j = 0; j < 3; j++) { if (q[j] < b0[j]) b0[j] = q[j]; if (q[j] > b0[3 + j]) b0[3 + j] = q[j]; } }
        memcpy(bb, b0, sizeof bb); ka = a; kn = n;
        fprintf(stderr, "[lab] br nodes: %d, box x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f\n", n, bb[0], bb[3], bb[1], bb[4], bb[2], bb[5]); fflush(stderr);
    }
    const float m = 2000.f;
    return p[0] < bb[0] - m || p[0] > bb[3] + m || p[1] < bb[1] - m || p[1] > bb[4] + m || p[2] < bb[2] - 800.f;
}
static int brd_goal(Ctx *c, uint64_t bot, float *p, float radius, int type) {
    c->x[0] = bot; c->x[1] = (uint64_t)(uintptr_t)p; c->x[2] = (uint64_t)type; c->x[3] = 0; c->x[4] = 0;
    c->v[0].f[0] = radius; c->v[1].f[0] = -1.f; c->x[30] = 0;
    rt_call(c, IMG(0x2210f9c));
    return (int)(c->x[0] & 1);
}
static void brd_clear(Ctx *c, uint64_t bot) { lab_call(c, 0x21e9e14, bot, 0, 0, 0); }
/* a node for a drop: next to a living squad mate, else a free node inside the circle (spread from other drops) */
static int brd_pick_drop(int id, unsigned team, float *out) {
    int n; uint64_t a = brd_nodes(&n); if (!a) return 0;
    for (int j = 0, mc = brd_maxc(); j < mc; j++) {   /* squad mate */
        if (j == id || !brb[j].deployed) continue;
        uint64_t ps; if (!brd_alive(j, &ps)) continue;
        if (*(uint8_t *)(uintptr_t)(ps + 0x7bfc) != team || *(uint8_t *)(uintptr_t)(ps + 0x8824)) continue;
        if (!brb[j].deploy_t) continue;   /* not dropped yet: still riding the plane (bots sit there with pm 0) */
        float *mp = (float *)(uintptr_t)(ps + 0x40);
        if ((unsigned)(br_now() - brb[j].deploy_t) < 3000u) { mp = brd_spot[j]; if (mp[0] == 0.f && mp[1] == 0.f) continue; }   /* dropped this moment, maybe on another thread */
        else if (brd_staging(mp)) continue;
        int k = brd_nearest(mp, NULL); if (k < 0) continue;
        if (mp[2] - brd_node(a, k)[2] > 600.f) {   /* in the air (parachute): the ground under his jump ([droppath]) */
            if (brd_spot[j][0] == 0.f && brd_spot[j][1] == 0.f) continue;
            k = brd_nearest(brd_spot[j], NULL); if (k < 0) continue;
        }
        float *q = brd_node(a, k); int s = id % 4;
        out[0] = q[0] + (s & 1 ? 60.f : -60.f); out[1] = q[1] + (s & 2 ? 60.f : -60.f); out[2] = q[2] + 40.f;
        return 1;
    }
    int cand[512], nc = 0;
    for (int pass = 0; pass < 5 && !nc; pass++)   /* [droppath] passes 0-1 only near the aircraft's flight line */
        for (int i = 0; i < n && nc < 512; i++) {
            float *q = brd_node(a, i); if (q[0] == 0.f && q[1] == 0.f) continue;
            if (pass < 2 && brd_path_n >= 2 && brd_path_d2(q) > (pass ? 5000.f * 5000.f : 3000.f * 3000.f)) continue;
            if (pass < 2 && brd_path_n < 2) continue;   /* no line known: straight to the old passes */
            if (pass < 4 && !brd_inside(q, 0.7f)) continue;
            int close_by = 0;
            if (pass == 0 || pass == 2) for (int u = 0; u < brd_nused; u++) if (brd_d2(brd_node(a, brd_used[u]), q) < 1500.f * 1500.f) { close_by = 1; break; }
            if (!close_by) cand[nc++] = i;
        }
    if (!nc) return 0;
    int k = cand[brd_rand() % nc];
    if (brd_nused < 64) brd_used[brd_nused++] = k; else brd_used[brd_rand() % 64] = k;
    float *q = brd_node(a, k); int s = id % 4;
    out[0] = q[0] + (s & 1 ? 60.f : -60.f); out[1] = q[1] + (s & 2 ? 60.f : -60.f); out[2] = q[2] + 40.f;
    return 1;
}
static void brd_cfg_mark(int id, const float *p) { for (int j = 0; j < 3; j++) brd_spot[id][j] = p[j]; brb[id].deployed = 1; brb[id].dead = 0; brb[id].deploy_t = br_now(); }
static void brd_deploy(Ctx *c, int id, uint64_t ent, uint64_t ps, const char *why, int sky) {   /* sky: skydive from 4500 above */
    unsigned team = *(uint8_t *)(uintptr_t)(ps + 0x7bfc);
    float p[3]; brd_lock(); int got = brd_pick_drop(id, team, p);
    if (got) brd_cfg_mark(id, p);
    brd_unlock(); if (!got) return;
    float ang[3] = { 0, *(float *)(uintptr_t)(ps + 0x2d0), 0 };
    float ground = p[2];
    if (sky) p[2] += 4500.f;   /* a skydive down (brd_spot keeps the ground point for the squad) */
    br_teleport(c, ent, p, ang);
    for (int j = 0; j < 3; j++) *(float *)(uintptr_t)(ps + 0x4c + 4 * j) = 0;
    BrBot *b = &brb[id]; int now = br_now();
    if (b->mode) { uint64_t bs = brd_bot(id); if (bs) brd_clear(c, bs); }   /* our old zone / hunt / roam goal is void now */
    b->deployed = 1; b->dead = 0; b->deploy_t = now; b->stage_t = 0; b->stg = 0; b->stg_t = now; b->mode = 0; b->next_t = now + 3000 + id * 97;
    b->last_move_t = now; for (int j = 0; j < 3; j++) b->last[j] = p[j]; b->last[2] = ground;
    br_cfg[16 + id * 8] = 3;   /* "landed" for the starter gun / fists swap */
    static int nlog; if (nlog++ < 160) { fprintf(stderr, "[lab] br deploy client %d (%s, squad %u) at %.0f %.0f %.0f\n", id, why, team, p[0], p[1], p[2]); fflush(stderr); }
}
/* ---- BR bot death drop (2026-12-07): a dead bot only left the game's loot bag, empty and not usable (bots get their guns
 * natively, never into the game's BR inventory). Its guns now fall to the ground as real weapon pickups, like the engine's
 * weapon drop (Drop_Weapon 0x40ae340, placement as sv_place_drop: the engine's placement call is an empty stub).
 * The firearms of every living bot are copied about once a second (the inventory may already be gone in the frame the
 * death shows), a death queues them with the position, and the bot think hook 0x4070928 spawns them: the same place the
 * bot guns are granted. Not in the per-client frame 0x40789c0: that runs on the server's worker threads, and a new
 * weapon handle there stops the server ("Trying to acquire weapon handle while processing weapon map workers"). [debug] br_bot_drops=0 turns it off. */
static int br_firearm(Ctx *c, uint64_t w); static uint64_t br_inv(uint64_t entries, unsigned h);
static int brdd_on(void) { static int on = -1; if (on < 0) { extern const char *rt_setting(const char *, const char *, const char *); const char *v = rt_setting("debug", "br_bot_drops", "1"); on = !(v && atoi(v) == 0); } return on; }
static uint8_t brdd_desc[BR_MAXC][3][0x60]; static uint8_t brdd_n[BR_MAXC]; static int32_t brdd_t[BR_MAXC];
typedef struct { int16_t id; uint8_t n; float pos[3]; uint8_t desc[3][0x60]; } BrDrop;
static BrDrop brdd_q[32]; static int brdd_qn; static volatile long brdd_lock;
/* the dropped-item spawner 0x40adf88 raises DEV ERROR 1128 (0x468, server disconnect) for a weapon without a world model
 * (weapon def table *(img+0x56579c8), model at def+0x38): seen 2026-12-07 with weapon 121, a hidden weapon every bot carries */
static int brdd_model(unsigned wid) { uint64_t t = BR_RD64(IMG(0x56579c8)); if (!t || !wid) return 0; uint64_t d = BR_RD64(t + (uint64_t)wid * 8); return d && BR_RD64(d + 0x38) != 0; }
static void brdd_snap(Ctx *c, int id, uint64_t ps, int now) {
    if (brdd_t[id] && now - brdd_t[id] < 1000 && now >= brdd_t[id]) return;
    brdd_t[id] = now ? now : 1;
    uint64_t map = lab_call(c, 0x3f97164, 0, 0, 0, 0); if (!map) return;
    uint64_t entries = BR_RD64(map + 8); if (!entries) return;
    uint16_t lim = BR_RDU16(BR_RD64(IMG(0x5657ea8))); int n = 0;
    for (int i = 0; i < 15 && n < 3; i++) {
        uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h || h >= lim) continue;
        uint64_t o = br_inv(entries, h); if (!br_firearm(c, o) || !brdd_model(BR_RDU16(o))) continue;
        memset(brdd_desc[id][n], 0, 0x60); memcpy(brdd_desc[id][n], (void *)(uintptr_t)o, 0x5e); n++;
    }
    brdd_n[id] = (uint8_t)n;
}
static void brdd_died(int id, const float *pos) {
    if (!brdd_n[id]) { static int n0; if (n0++ < 20) { fprintf(stderr, "[lab] br bot %d died with no droppable gun\n", id); fflush(stderr); } return; }
    while (__atomic_exchange_n(&brdd_lock, 1, __ATOMIC_ACQUIRE)) { while (brdd_lock) cpu_relax(); }
    if (brdd_qn < 32) { BrDrop *d = &brdd_q[brdd_qn++]; d->id = (int16_t)id; d->n = brdd_n[id];
        for (int j = 0; j < 3; j++) d->pos[j] = pos[j]; memcpy(d->desc, brdd_desc[id], sizeof d->desc); }
    brdd_n[id] = 0; brdd_t[id] = 0;
    __atomic_store_n(&brdd_lock, 0, __ATOMIC_RELEASE);
}
static void brdd_run(Ctx *c) {   /* bot think (0x4070928): spawn the queued drops */
    if (!brdd_qn) return;
    BrDrop q[32]; int n;
    while (__atomic_exchange_n(&brdd_lock, 1, __ATOMIC_ACQUIRE)) { while (brdd_lock) cpu_relax(); }
    n = brdd_qn; memcpy(q, brdd_q, sizeof(BrDrop) * n); brdd_qn = 0;
    __atomic_store_n(&brdd_lock, 0, __ATOMIC_RELEASE);
    for (int k = 0; k < n; k++) {
        uint64_t ent = brd_ent(q[k].id); if (!ent) continue;
        int got = 0;
        for (int j = 0; j < q[k].n; j++) {
            static uint8_t w[0x60]; memcpy(w, q[k].desc[j], 0x60);
            if (!brdd_model(*(uint16_t *)w)) continue;
            uint64_t item = lab_call6(c, 0x40ae340, ent, (uint64_t)(uintptr_t)w, 0, 0, 0, 0);
            if (!item) item = lab_call(c, 0x40adf88, ent, (uint64_t)(uintptr_t)w, 0, 0);
            if (!item) continue;
            if (BR_RD32(item + 0x14) != 4) {
                static float o[3]; float a = (float)j * 2.094f + (float)q[k].id;
                o[0] = q[k].pos[0] + 28.f * cosf(a); o[1] = q[k].pos[1] + 28.f * sinf(a); o[2] = q[k].pos[2] + 20.f;
                lab_call(c, 0x3fcb1a8, item, (uint64_t)(uintptr_t)o, 1, 0);
                *(volatile int32_t *)(uintptr_t)(item + 0x18) = br_now();
            }
            got++;
            static int nl2; if (nl2++ < 120) { fprintf(stderr, "[lab] br bot %d died: weapon %u dropped (item %#llx)\n", q[k].id, (unsigned)*(uint16_t *)w, (unsigned long long)item); fflush(stderr); }
        }
        if (!got) { static int nf; if (nf++ < 20) { fprintf(stderr, "[lab] br bot %d died: drop failed (%d guns)\n", q[k].id, q[k].n); fflush(stderr); } }
    }
}
/* [droppath] the bots of a human's squad that the game ejected in the same moment (dropped < 3 s ago, before the human's
 * jump was handled): next to the ground point under the human's jump, as squads jump together */
static void brd_regroup(Ctx *c, int id, unsigned team) {
    float *hs = brd_spot[id]; if (hs[0] == 0.f && hs[1] == 0.f) return;
    int now = br_now();
    for (int j = 0, mc = brd_maxc(); j < mc; j++) {
        if (j == id || !brd_is_bot(j)) continue;
        BrBot *o = &brb[j]; if (!o->jumped || !o->deploy_t || (unsigned)(now - o->deploy_t) > 3000u) continue;
        uint64_t ps; if (!brd_alive(j, &ps)) continue;
        if (*(uint8_t *)(uintptr_t)(ps + 0x7bfc) != team) continue;
        uint64_t e = brd_ent(j); if (!e) continue;
        int s = j % 4; float p[3] = { hs[0] + (s & 1 ? 60.f : -60.f), hs[1] + (s & 2 ? 60.f : -60.f), hs[2] + 40.f };
        float ang[3] = { 0, *(float *)(uintptr_t)(ps + 0x2d0), 0 };
        brd_lock(); brd_cfg_mark(j, p); brd_unlock();
        br_teleport(c, e, p, ang); for (int k = 0; k < 3; k++) *(float *)(uintptr_t)(ps + 0x4c + 4 * k) = 0;
        for (int k = 0; k < 3; k++) o->last[k] = p[k];
        fprintf(stderr, "[lab] br regroup client %d next to its squad's human %d at %.0f %.0f %.0f\n", j, id, p[0], p[1], p[2]); fflush(stderr);
    }
}
/* per client, server frame (0x40789c0) */
int brd_rumble;   /* [rumble] set by the BR start line (area field) */
static void brd_client(Ctx *c, uint64_t ent) {
    int id = *(int16_t *)(uintptr_t)ent; if (id < 0 || id >= BR_MAXC || id >= brd_maxc()) return;
    brd_srv_ms = lab_now_ms();
    uint64_t ps = BR_RD64(ent + 0x168); if (!ps) return;
    BrBot *b = &brb[id]; int now = br_now();
    if (now + 5000 < brd_last_eject) brd_reset();   /* new match: the level clock went back */
    int pm = BR_RD32(ps + 0x10), hp = BR_RD32(ent + 0x1d0), bot = brd_is_bot(id);
    float *pos = (float *)(uintptr_t)(ps + 0x40);
    if (hp <= 0) { if (b->deployed && !b->dead && bot && brdd_on()) brdd_died(id, pos); if (b->deployed) b->dead = 1; b->prev_pm = pm; b->stage_t = 0; return; }
    if (bot && brdd_on() && b->deployed) brdd_snap(c, id, ps, now);
    int prev = b->prev_pm; b->prev_pm = pm;
    if (pm == 1 && !b->jumped) {   /* [droppath] riding the aircraft: its flight line */
        if (!brd_path_n) { brd_path[0] = pos[0]; brd_path[1] = pos[1]; brd_path_n = 1; }
        else { brd_path[2] = pos[0]; brd_path[3] = pos[1]; brd_path_n = 2; }
    }
    if (pm != 0) return;
    if (*(uint8_t *)(uintptr_t)(ps + 0x8824)) return;   /* downed */
    int nn; brd_nodes(&nn); if (!nn) return;
    if (prev == 1) {   /* left the plane */
        if (brd_last_eject < now) brd_last_eject = now;
        if (brd_rumble) {   /* [rumble] the game spawns everyone above its area (skydive + chute); a teleport here left the bots
            * stuck in the skydive state (standing, frozen). Only mark them deployed for the director's hunt / roam. */
            b->jumped = 1; b->deployed = 1; b->dead = 0; b->deploy_t = now; b->stage_t = 0; b->stg = 0; b->stg_t = now; b->mode = 0;
            b->next_t = now + 6000 + id * 97; b->last_move_t = now; for (int j = 0; j < 3; j++) b->last[j] = pos[j];
            br_cfg[16 + id * 8] = 3;
            return;
        }
        if (!b->jumped && !bot && brd_offmap(pos)) {   /* [droppath] auto-ejected at the end of the flight line, past the
            * map edge (Rebirth: over the open sea, where you fall through and die): skydive above the map's nearest point */
            b->jumped = 1;
            int k = brd_nearest2d(pos);
            if (k >= 0) {
                int na; uint64_t a = brd_nodes(&na); float *q = brd_node(a, k), p[3] = { q[0], q[1], q[2] + 4500.f };
                float ang[3] = { 0, *(float *)(uintptr_t)(ps + 0x2d0), 0 };
                brd_lock(); brd_cfg_mark(id, q); brd_unlock();
                br_teleport(c, ent, p, ang); for (int j = 0; j < 3; j++) *(float *)(uintptr_t)(ps + 0x4c + 4 * j) = 0;
                b->deployed = 1; b->dead = 0; b->deploy_t = now; b->stage_t = 0; b->stg = 0; b->stg_t = now; b->mode = 0; b->next_t = now + 3000 + id * 97;
                b->last_move_t = now; for (int j = 0; j < 3; j++) b->last[j] = p[j]; b->last[2] = q[2];
                br_cfg[16 + id * 8] = 3;
                brd_regroup(c, id, (unsigned)*(uint8_t *)(uintptr_t)(ps + 0x7bfc));
                static int no; if (no++ < 40) { fprintf(stderr, "[lab] br jump client %d past the map edge at %.0f %.0f: skydive above the nearest map point %.0f %.0f %.0f\n", id, pos[0], pos[1], p[0], p[1], p[2]); fflush(stderr); }
                return;
            }
        }
        if (!b->jumped && !bot) {   /* [droppath] a human: the game's own jump, where the aircraft was (no teleport) */
            b->jumped = 1;
            int k = brd_nearest2d(pos); if (k >= 0) { int na; uint64_t a = brd_nodes(&na); float *q = brd_node(a, k); brd_lock(); brd_cfg_mark(id, q); brd_unlock(); }
            b->deployed = 1; b->dead = 0; b->deploy_t = now; b->stage_t = 0; b->stg = 0; b->stg_t = now; b->mode = 0; b->next_t = now + 3000 + id * 97;
            b->last_move_t = now; for (int j = 0; j < 3; j++) b->last[j] = pos[j];
            br_cfg[16 + id * 8] = 3;
            brd_regroup(c, id, (unsigned)*(uint8_t *)(uintptr_t)(ps + 0x7bfc));
            static int nh; if (nh++ < 40) { fprintf(stderr, "[lab] br jump client %d (where the aircraft was, squad %u) at %.0f %.0f %.0f\n", id, (unsigned)*(uint8_t *)(uintptr_t)(ps + 0x7bfc), pos[0], pos[1], pos[2]); fflush(stderr); }
            return;
        }
        if (!b->jumped) { b->jumped = 1; brd_deploy(c, id, ent, ps, "drop", 0); return; }   /* the first drop (bots) */
        /* a later plane exit: the game's Resurgence redeploy (a skydive from high above the map) - its own */
        b->deployed = 1; b->dead = 0; b->deploy_t = now; b->mode = 0; b->next_t = now + 3000 + id * 97; b->last_move_t = now;
        for (int j = 0; j < 3; j++) { brd_spot[id][j] = 0; b->last[j] = pos[j]; }
        br_cfg[16 + id * 8] = 3;
        static int nr; if (nr++ < 160) { fprintf(stderr, "[lab] br redeploy client %d (the game's, squad %u) at %.0f %.0f %.0f\n", id, (unsigned)*(uint8_t *)(uintptr_t)(ps + 0x7bfc), pos[0], pos[1], pos[2]); fflush(stderr); }
        return;
    }
    if (now - b->stg_t >= 500 || now < b->stg_t) { b->stg = brd_staging(pos); b->stg_t = now; }   /* cached: a nodes scan */
    if (b->stg) return;   /* the staging area is the gulag (a game mechanic: the winners are redeployed by the game) */
    b->stage_t = 0;
    b->stage_t = 0;
    if (brd_last_eject < 0) return;   /* pre-match / still in the plane: the game's own behaviour */
    if (!b->deployed) { b->deployed = 1; b->deploy_t = now; for (int j = 0; j < 3; j++) brd_spot[id][j] = 0; br_cfg[16 + id * 8] = 3; }
    if (bot && brd_elite() && (!b->skill_t || now - b->skill_t > 20000 || now < b->skill_t)) {   /* ELITE skill */
        uint64_t bs0 = brd_bot(id); if (bs0) { BrSave sv0; br_save(c, &sv0); brd_apply_skill(c, id, bs0); br_load(c, &sv0); } b->skill_t = now ? now : 1; }
    if (!bot || now < b->next_t) return;
    b->next_t = now + 2500;
    uint64_t bs = brd_bot(id); if (!bs) return;
    /* stuck: no progress for 30 s although the goal is away -> next node (only out of the humans' sight range) */
    if (brd_d2(pos, b->last) > 120.f * 120.f) { b->last_move_t = now; for (int j = 0; j < 3; j++) b->last[j] = pos[j]; }
    float *g = (float *)(uintptr_t)(bs + 0x2a0); int gtype = *(volatile int32_t *)(uintptr_t)(bs + 0x2d4);
    if (now - b->last_move_t > 30000 && gtype > 0 && brd_d2(pos, g) > 500.f * 500.f) {
        int seen = 0;
        for (int j = 0, mc = brd_maxc(); j < mc && !seen; j++) { uint64_t hp2; if (j == id || brd_is_bot(j) || !brd_alive(j, &hp2)) continue;
            if (brd_d2((float *)(uintptr_t)(hp2 + 0x40), pos) < 3000.f * 3000.f) seen = 1; }
        if (!seen) {
            int n; uint64_t a = brd_nodes(&n); int k = -1, cand[512], nc = 0;   /* a random node 600..3000 away (not the nearest: they piled up) */
            for (int i = 0; i < n && nc < 512; i++) { float *q = brd_node(a, i); float d = brd_d2(q, pos); if (d > 600.f * 600.f && d < 3000.f * 3000.f && brd_inside(q, 0.9f)) cand[nc++] = i; }
            if (nc) k = cand[brd_rand() % nc];
            if (k >= 0) { float *q = brd_node(a, k); float p[3] = { q[0], q[1], q[2] + 40.f }, ang[3] = { 0, 0, 0 };
                br_teleport(c, ent, p, ang); b->last_move_t = now; for (int j = 0; j < 3; j++) b->last[j] = p[j];
                static int ns; if (ns++ < 40) { fprintf(stderr, "[lab] br bot %d stuck at %.0f %.0f %.0f: moved to node %d\n", id, pos[0], pos[1], pos[2], k); fflush(stderr); } }
        }
    }
    float cx, cy, r; int haveC = brd_circle(&cx, &cy, &r);
    int n; uint64_t a = brd_nodes(&n);
    if (haveC && !brd_inside(pos, 0.9f)) {   /* outside the next circle: a node inside it, the nearest one */
        float best = 3.4e38f; int k = -1;
        for (int i = 0; i < n; i++) { float *q = brd_node(a, i); if (!brd_inside(q, 0.6f)) continue; float d = brd_d2(q, pos); if (d < best) { best = d; k = i; } }
        if (k >= 0 && (b->mode != 1 || brd_d2(brd_node(a, k), b->goal) > 1.f)) {
            float *q = brd_node(a, k); for (int j = 0; j < 3; j++) b->goal[j] = q[j];
            int ok = brd_goal(c, bs, b->goal, 256.f, 5); b->mode = 1;
            static int nz; if (nz++ < 80) { fprintf(stderr, "[lab] br bot %d out of the zone at %.0f %.0f -> node %.0f %.0f (%s)\n", id, pos[0], pos[1], q[0], q[1], ok ? "ok" : "refused"); fflush(stderr); }
        }
        return;
    }
    if (b->mode == 1) { brd_clear(c, bs); b->mode = 0; }
    if (b->mode && (now > b->mode_until || brd_d2(pos, b->goal) < 300.f * 300.f)) { brd_clear(c, bs); b->mode = 0; }
    if (b->mode) return;
    gtype = *(volatile int32_t *)(uintptr_t)(bs + 0x2d4);
    unsigned team = *(uint8_t *)(uintptr_t)(ps + 0x7bfc);
    if (brd_last_eject >= 0 && (brd_rand() % (brd_elite() ? 2 : 4)) == 0) {   /* hunt (ELITE: every other check, 5000 away): the nearest enemy inside the circle, within 3500 */
        float hr = brd_elite() ? 5000.f : 3500.f, best = hr * hr; int k = -1;
        for (int j = 0, mc = brd_maxc(); j < mc; j++) { uint64_t p2; if (j == id || !brd_alive(j, &p2)) continue;
            if (*(uint8_t *)(uintptr_t)(p2 + 0x7bfc) == team) continue;
            float *q = (float *)(uintptr_t)(p2 + 0x40); if (brd_staging(q) || !brd_inside(q, 0.9f)) continue;
            float d = brd_d2(q, pos); if (d < best) { best = d; k = j; } }
        if (k >= 0) {
            uint64_t p2; brd_alive(k, &p2); float *q = (float *)(uintptr_t)(p2 + 0x40); int kn = brd_nearest(q, NULL);
            float *t = brd_d2(brd_node(a, kn), q) < 800.f * 800.f ? brd_node(a, kn) : q;
            for (int j = 0; j < 3; j++) b->goal[j] = t[j];
            if (brd_goal(c, bs, b->goal, 300.f, 4)) { b->mode = 2; b->mode_until = now + 25000;
                static int nh; if (nh++ < 60) { fprintf(stderr, "[lab] br bot %d hunts client %d (%.0f units)\n", id, k, __builtin_sqrtf(best)); fflush(stderr); } }
            return;
        }
    }
    if (gtype <= 1 && haveC && (gtype == 0 || !brd_inside(g, 0.9f))) {   /* the game's goal is outside the circle (or none): roam inside */
        int cand[512], nc = 0;
        for (int i = 0; i < n && nc < 512; i++) { float *q = brd_node(a, i); if (brd_inside(q, 0.8f) && brd_d2(q, pos) < 4000.f * 4000.f) cand[nc++] = i; }
        if (!nc) for (int i = 0; i < n && nc < 512; i++) if (brd_inside(brd_node(a, i), 0.8f)) cand[nc++] = i;
        if (nc) { float *q = brd_node(a, cand[brd_rand() % nc]); for (int j = 0; j < 3; j++) b->goal[j] = q[j];
            if (brd_goal(c, bs, b->goal, 256.f, 4)) { b->mode = 3; b->mode_until = now + 45000; } }
    }
}
/* ---- [poispawn] Verdansk POI multiplayer maps without spawns of their own in 3.10 (2026-12-10). The map script
 * (2d2d6b1cd35470e5) knows locale 11 / 12 / 13 = scrapyard / tvstation / supercenter, but only Boneyard (11) and TV Station
 * (12) still have their TDM spawns; 13 (Superstore) falls back to spawns all over the map. For such areas every
 * (re)spawn is moved here to a path node inside the area, away from the enemies, and a player who leaves the area for
 * 3 s is put back. Areas: Superstore (locale 13: the box of the game's own submap minimap corners, poi_b.gsc), and
 * Storage Town (Lab locale 101, our own; the game's locale stays 0) = the box around the BR-TDM / rumble storage circle. */
typedef struct { int id; float x0, y0, x1, y1, cx, cy, sr, z0, z1; const char *name; } PoiArea;   /* box, spawn circle, spawn heights */
static const PoiArea poi_areas[] = {
    { 13, -17723.f, 3721.f, -8060.f, 13495.f, -12996.f, 7554.f, 2600.f, -700.f, -150.f, "Superstore" },   /* ground -384; not the roofs (-48, ~180) */
    { 101, -29900.f, 3700.f, -21400.f, 12100.f, -25639.f, 7915.f, 3000.f, -420.f, -260.f, "Storage Town" },
    { 102, 35200.f, -31000.f, 40000.f, -26200.f, 37600.f, -28600.f, 2000.f, -650.f, -350.f, "Vacant" },   /* Port of Verdansk (MW2019 Vacant = the Port GW map's C flag); located by aerial survey 2026-12-10 */   /* ground -312; not the unit roofs (-160..-220) */
};
static const PoiArea *poi_cur;
static struct { int8_t alive; int out_t, spawn_t, goal_t; } poi_st[BR_MAXC];
static uint32_t poi_seed = 12345;
static unsigned poi_rand(void) { poi_seed = poi_seed * 1103515245u + 12345u; return poi_seed >> 8; }
void poi_area_set(const char *map, int mp, int id) {
    poi_cur = NULL; memset(poi_st, 0, sizeof poi_st);
    if (mp && map && strstr(map, "verdansk"))
        for (unsigned i = 0; i < sizeof poi_areas / sizeof *poi_areas; i++) if (poi_areas[i].id == id) poi_cur = &poi_areas[i];
    if (poi_cur) { fprintf(stderr, "[poi] custom spawns: %s (locale %d)\n", poi_cur->name, id); fflush(stderr); }
}
static int poi_inside(const float *p, float m) {
    const PoiArea *a = poi_cur; return p[0] > a->x0 - m && p[0] < a->x1 + m && p[1] > a->y0 - m && p[1] < a->y1 + m;
}
static int poi_pick(int self, unsigned team, float *out) {   /* a node in the spawn circle, far from the enemies */
    int n; uint64_t a = brd_nodes(&n); if (!a || n <= 0) return 0;
    const PoiArea *ar = poi_cur; float best = -1.f; int bi = -1;
    int cand[512], nc = 0;   /* every node of the circle (a small area has only a few dozen); local: several server threads */
    for (int i = 0; i < n && nc < 512; i++) { float *q = brd_node(a, i);
        float dx = q[0] - ar->cx, dy = q[1] - ar->cy; if (dx * dx + dy * dy > ar->sr * ar->sr || q[2] < ar->z0 || q[2] > ar->z1) continue;
        cand[nc++] = i; }
    if (!nc) return 0;
    for (int t = 0; t < 48; t++) {
        int i = cand[poi_rand() % (unsigned)nc]; float *q = brd_node(a, i);
        float md = 9.0e6f;
        for (int j = 0, mc = brd_maxc(); j < mc; j++) { uint64_t p2; if (j == self || !brd_alive(j, &p2)) continue;
            float *e = (float *)(uintptr_t)(p2 + 0x40); if (!poi_inside(e, 2000.f)) continue;
            float d = brd_d2(e, q); if (*(uint8_t *)(uintptr_t)(p2 + 0x7bfc) == team) { if (d < 160.f * 160.f) d = 0.f; else continue; }
            if (d < md) md = d; }
        md += (float)(poi_rand() % 1000) * 400.f;   /* some randomness among the good ones */
        if (md > best) { best = md; bi = i; }
    }
    if (bi < 0) return 0;
    float *q = brd_node(a, bi); out[0] = q[0]; out[1] = q[1]; out[2] = q[2] + 8.f; return 1;
}
static void poi_client(Ctx *c, uint64_t ent) {
    int id = *(int16_t *)(uintptr_t)ent; if (id < 0 || id >= BR_MAXC) return;
    uint64_t ps = BR_RD64(ent + 0x168); if (!ps) return;
    int alive = BR_RD32(ent + 0x1d0) > 0 && BR_RD32(ps + 0x10) == 0, now = br_now();
    float *pos = (float *)(uintptr_t)(ps + 0x40); unsigned team = *(uint8_t *)(uintptr_t)(ps + 0x7bfc);
    int why = 0;
    if (!alive) { poi_st[id].alive = 0; return; }
    if (!poi_st[id].alive) { poi_st[id].alive = 1; poi_st[id].out_t = 0; why = 1; }   /* (re)spawned */
    else if (!poi_inside(pos, 0.f)) { if (!poi_st[id].out_t) poi_st[id].out_t = now; else if (now - poi_st[id].out_t > 3000) why = 2; }
    else poi_st[id].out_t = 0;
    float band = 0.25f * ((poi_cur->x1 - poi_cur->x0) < (poi_cur->y1 - poi_cur->y0) ? (poi_cur->x1 - poi_cur->x0) : (poi_cur->y1 - poi_cur->y0)) * 0.5f;
    if (band > 1200.f) band = 1200.f;
    if (!why && poi_inside(pos, 0.f) && !poi_inside(pos, -band) && now - poi_st[id].goal_t > 6000) {   /* a bot near the edge (inside): a goal back inside */
        uint64_t bs = brd_bot(id);
        if (bs) { float g[3]; poi_st[id].goal_t = now;
            if (poi_pick(id, team, g)) { int ok = brd_goal(c, bs, g, 256.f, 4);
                if (!ok) { brd_clear(c, bs); ok = 2 * brd_goal(c, bs, g, 256.f, 4); }   /* the game's own goal refused it: clear, then again */
                static int ng; if (ng++ < 30) { fprintf(stderr, "[poi] bot %d near the edge (%.0f %.0f): goal %.0f %.0f (%d)\n", id, pos[0], pos[1], g[0], g[1], ok); fflush(stderr); } } }
    }
    if (!why) return;
    float p[3]; if (!poi_pick(id, team, p)) { static int nf; if (nf++ < 5) { int n; uint64_t a = brd_nodes(&n); fprintf(stderr, "[poi] client %d: no spawn node (%d path nodes at %#llx)\n", id, n, (unsigned long long)a); fflush(stderr); } return; }
    br_teleport(c, ent, p, (float *)(uintptr_t)(ps + 0x2cc));
    for (int j = 0; j < 3; j++) *(float *)(uintptr_t)(ps + 0x4c + 4 * j) = 0;
    poi_st[id].out_t = 0; poi_st[id].spawn_t = now;
    static int nl; if (nl++ < 80) { fprintf(stderr, "[poi] client %d (team %u) %s at %.0f %.0f %.0f\n", id, team, why == 1 ? "spawns" : "left the area: back", p[0], p[1], p[2]); fflush(stderr); }
}
/* 0x40789c0 entry: the Lab's CModule on_enter, line by line */
static void br_place(Ctx *c, uint64_t ent) {
    uint32_t *cfg = br_cfg;
    int id = *(int16_t *)(uintptr_t)ent;
    if (id >= 0 && id <= 1) {   /* trace the host and the first bot: pm_type / health / position changes */
        static int lastpm[2] = { -9, -9 }, lasthp[2] = { -9, -9 }, nlog = 0;
        uint64_t ps0 = BR_RD64(ent + 0x168);
        if (ps0) {
            int pm0 = BR_RD32(ps0 + 0x10), hp0 = BR_RD32(ent + 0x1d0);
            if ((pm0 != lastpm[id] || (hp0 <= 0) != (lasthp[id] <= 0)) && nlog++ < 60) {
                fprintf(stderr, "[lab] br trace client %d: pm %d health %d at %.0f %.0f %.0f (t %d)\n", id, pm0, hp0,
                        *(float *)(uintptr_t)(ps0 + 0x40), *(float *)(uintptr_t)(ps0 + 0x44), *(float *)(uintptr_t)(ps0 + 0x48), br_now());
                fflush(stderr);
            }
            lastpm[id] = pm0; lasthp[id] = hp0;
        }
    }
    if (id == 0) {   /* [debug] client_dump=1: every 10 s, pm / health / position / speed of clients 0..9 (Rumble bot diagnosis) */
        static int on = -1, last; if (on < 0) { extern const char *rt_setting(const char *, const char *, const char *); const char *v = rt_setting("debug", "client_dump", "0"); on = v && atoi(v) == 1; }
        int nw = br_now();
        if (on && (nw - last > 10000 || nw < last)) { last = nw; char line[1200]; int o = snprintf(line, sizeof line, "[clients] t %d:", nw);
            for (int j = 0; j < 10 && o < (int)sizeof line - 120; j++) { uint64_t e = brd_ent(j); if (!e) continue; uint64_t p = BR_RD64(e + 0x168); if (!p) continue;
                float *q = (float *)(uintptr_t)(p + 0x40), *v = (float *)(uintptr_t)(p + 0x4c);
                o += snprintf(line + o, sizeof line - o, " %d:pm%d hp%d t%u %.0f,%.0f,%.0f v%.0f%s", j, BR_RD32(p + 0x10), BR_RD32(e + 0x1d0), *(uint8_t *)(uintptr_t)(p + 0x7bfc),
                              q[0], q[1], q[2], __builtin_sqrtf(v[0] * v[0] + v[1] * v[1]), brd_is_bot(j) ? "b" : ""); }
            fprintf(stderr, "%s\n", line); fflush(stderr); }
    }
    if (id == 0) {   /* [debug] [game] tp_file=1: wzm_tp.txt "x y z [pitch yaw]" next to wzm.exe teleports the host (map surveys) */
        static int on = -1, last; if (on < 0) { extern const char *rt_setting(const char *, const char *, const char *); const char *v = rt_setting("debug", "tp_file", "0"); on = v && atoi(v) == 1; }
        int nw = br_now();
        if (on && (nw - last > 300 || nw < last)) { last = nw;
            FILE *f = fopen("wzm_tp.txt", "rb");
            if (f) { float v[5] = { 0, 0, 0, 0, 0 }; int k = fscanf(f, "%f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4]); fclose(f); remove("wzm_tp.txt");
                uint64_t ps0 = BR_RD64(ent + 0x168);
                if (k >= 3 && ps0) { float ang[3] = { v[3], v[4], 0 }; if (k < 5) { ang[0] = *(float *)(uintptr_t)(ps0 + 0x2cc); ang[1] = *(float *)(uintptr_t)(ps0 + 0x2d0); }
                    br_teleport(c, ent, v, ang); for (int j = 0; j < 3; j++) *(float *)(uintptr_t)(ps0 + 0x4c + 4 * j) = 0;
                    fprintf(stderr, "[tp] host to %.0f %.0f %.0f (pitch %.0f yaw %.0f)\n", v[0], v[1], v[2], ang[0], ang[1]); fflush(stderr); } } }
    }
    if (poi_cur) poi_client(c, ent);   /* [poispawn] (multiplayer only: set by the MP start lines; br_cfg[0] is on for any Verdansk match) */
    if (brd_on()) { brd_client(c, ent); return; }   /* the BR bot director replaces the Lab grid below */
    if (id < (br_host_too ? 0 : 1) || id > 63) return;
    uint64_t ps = BR_RD64(ent + 0x168); if (!ps) return;
    uint32_t *row = cfg + 16 + id * 8; int pm = BR_RD32(ps + 0x10);
    if (pm == 1) { if (!row[0]) row[0] = 1; return; }
    if (pm != 0 || BR_RD32(ent + 0x1d0) <= 0) return;
    int now = br_now(); float *saved = (float *)(row + 3);
    float floor_z = cfg[2] ? -2000.f : 0.f;
    if (row[0] == 2) {
        float z = *(float *)(uintptr_t)(ps + 0x48), vz = *(float *)(uintptr_t)(ps + 0x54);
        float dx = *(float *)(uintptr_t)(ps + 0x40) - saved[0], dy = *(float *)(uintptr_t)(ps + 0x44) - saved[1];
        if (z < floor_z || dx * dx + dy * dy > 250000.f) { row[0] = 4; return; }
        if (*(uint8_t *)(uintptr_t)(ps + 0x8824) || (now - (int)row[6] > 500 && z < saved[2] - 10 && vz > -1 && vz < 1)) { row[0] = 3; saved[2] = z; return; }
        if (now - (int)row[6] > 25000) { row[0] = 4; return; }
        float p[3] = { saved[0], saved[1], z - 1 };
        br_teleport(c, ent, p, (float *)(uintptr_t)(ps + 0x2cc));
        *(float *)(uintptr_t)(ps + 0x4c) = 0; *(float *)(uintptr_t)(ps + 0x50) = 0; *(float *)(uintptr_t)(ps + 0x54) = vz;
        return;
    }
    if (row[0] != 1) return;
    unsigned team = *(uint8_t *)(uintptr_t)(ps + 0x7bfc); if (team < 1 || team > cfg[1]) return;
    unsigned slot = cfg[600 + team]++;
    unsigned spots = cfg[1] < 16 ? cfg[1] : 16;   /* 16 spots; more squads than that share a spot, shifted */
    unsigned grp = (team - 1) % spots, layer = (team - 1) / spots;
    int index = spots > 1 ? (int)((grp * 15 + (spots - 1) / 2) / (spots - 1)) : 0;
    float off = (float)layer * 400.f;
    float p[3] = { (float)((index % 2) * 3000 - 1500 + (int)(slot % 2) * 90) + off, (float)((index / 2) * 3000 - 9000 + (int)(slot / 2) * 90), 2200.f };
    if (index == 15) { p[0] = -4500.f + (float)((slot % 2) * 90) + off; p[1] = (float)((slot / 2) * 90); }
    if (cfg[2]) { p[0] = (float)((index % 4) * 10000 - 15000 + (int)(slot % 2) * 90) + off; p[1] = (float)((index / 4) * 10000 - 15000 + (int)(slot / 2) * 90); p[2] = 4000.f; }
    if (!cfg[2] && (p[0] < -5000 || p[0] > 5000 || p[1] < -12000 || p[1] > 15000)) { row[0] = 4; return; }
    float ang[3] = { 0, 0, 0 }; row[0] = 2; row[1] = team; row[2] = slot; row[6] = (uint32_t)now;
    for (int j = 0; j < 3; j++) saved[j] = p[j];
    br_teleport(c, ent, p, ang);
    for (int j = 0; j < 3; j++) *(float *)(uintptr_t)(ps + 0x4c + 4 * j) = 0;
    static int n = 0; if (n++ < 64) { fprintf(stderr, "[lab] br drop: client %d squad %u slot %u at %.0f %.0f %.0f\n", id, team, slot, p[0], p[1], p[2]); fflush(stderr); }
}
/* starter guns (installBattleRoyaleBotWeapons) */
static int br_weapon_class(Ctx *c, uint64_t w) { return (int)lab_call(c, 0x46c5720, w, 0, 0, 0); }
static int br_firearm(Ctx *c, uint64_t w) {
    uint16_t id = BR_RDU16(w); uint32_t lim = *(volatile uint32_t *)(uintptr_t)IMG(0xe0aabd0);
    if (!id || id > lim) return 0;
    int k = br_weapon_class(c, w); return k >= 1 && k <= 6;
}
static uint64_t br_inv(uint64_t entries, unsigned h) { return entries + (uint64_t)h * 96 + 2; }
static void br_load_guns(Ctx *c) {
    static const char *refs[] = { "iw9_pi_golf18_mp", "iw9_pi_swhiskey_mp", "iw9_pi_papa220_mp", "iw9_pi_decho_mp",
                                  "iw9_ar_mike4_mp", "iw9_ar_golf3_mp", "iw9_sm_beta_mp", "iw9_sm_mpapa5_mp", "iw9_sm_alpha57_mp" };
    if (br_guns_done) return;
    uint64_t resolver = BR_RD64(IMG(0x566a038)); if (!resolver) return;
    static uint8_t w[0x60]; static const char pistol[] = "iw9_pi_golf17_mp";
    if (lab_call(c, 0x3cf84c4, (uint64_t)(uintptr_t)pistol, (uint64_t)(uintptr_t)w, resolver, 0) & 0xffffffffu) br_pistol = *(uint16_t *)w;
    for (unsigned i = 0; i < sizeof refs / sizeof *refs && br_nguns < 16; i++) {
        memset(w, 0, sizeof w);
        if (!(lab_call(c, 0x3cf84c4, (uint64_t)(uintptr_t)refs[i], (uint64_t)(uintptr_t)w, resolver, 0) & 0xffffffffu)) continue;
        if (!br_firearm(c, (uint64_t)(uintptr_t)w)) continue;
        br_guns[br_nguns].id = *(uint16_t *)w; memcpy(br_guns[br_nguns].desc, w, 0x5e); br_guns[br_nguns].ref = refs[i]; br_nguns++;
    }
    br_guns_done = 1;
    fprintf(stderr, "[lab] br bot guns: %d of %d resolved\n", br_nguns, (int)(sizeof refs / sizeof *refs)); fflush(stderr);
}
static void br_arm(Ctx *c, int id) {
    if (id < 1 || id >= BR_MAXC || br_settled[id]) return;
    int now = br_now();
    if (now < br_last_clock) br_clear();
    br_last_clock = now;
    uint64_t all = BR_RD64(BR_RD64(IMG(0x56579d0))); if (!all) return;
    uint64_t ent = all + (uint64_t)id * 0x6d8, ps = BR_RD64(ent + 0x168);
    uint64_t clients = BR_RD64(IMG(0x5657e70)), client = clients ? BR_RD64(clients + (uint64_t)id * 8) : 0;
    uint32_t placement = br_cfg[16 + id * 8];
    if (placement != 3 || !ps || !client || *(uint8_t *)(uintptr_t)(client + 8) < 6 || BR_RD32(ent + 0x1d0) <= 0 ||
        BR_RD32(ps + 0x10) != 0 || *(uint8_t *)(uintptr_t)(ps + 0x8824)) { br_grounded[id] = -1; return; }
    if (br_grounded[id] < 0) br_grounded[id] = now;
    if (now - br_grounded[id] < 15000) return;
    uint64_t map = lab_call(c, 0x3f97164, 0, 0, 0, 0); if (!map) return;
    uint64_t entries = BR_RD64(map + 8); if (!entries) return;
    br_load_guns(c); if (!br_nguns) return;
    uint16_t lim = BR_RDU16(BR_RD64(IMG(0x5657ea8)));
    for (int i = 0; i < 15; i++) {   /* already has a gun (not the starter pistol)? */
        uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h || h >= lim) continue;
        uint64_t owned = br_inv(entries, h);
        if (BR_RDU16(owned) != br_pistol && br_firearm(c, owned)) { br_settled[id] = 1; return; }
    }
    static uint8_t w[0x60];
    int pick = rand() % br_nguns; memset(w, 0, sizeof w); memcpy(w, br_guns[pick].desc, 0x5e);
    br_settled[id] = 1;
    uint64_t wp = (uint64_t)(uintptr_t)w;
    if (!(lab_call6(c, 0x40ee7c0, ps, 0, wp, 0, 0, 0) & 0xffffffffu) || (int32_t)lab_call(c, 0x45a3d08, map, ps, wp, 0) < 0) {
        fprintf(stderr, "[lab] br bot %d: starter %s rejected\n", id, br_guns[pick].ref); fflush(stderr); return;
    }
    lab_call(c, 0x40ab14c, ps, wp, 0, 0);
    uint64_t handler = lab_call(c, 0x3ee98fc, 0, 0, 0, 0);
    lab_call(c, 0x45a4bfc, map, ps, wp, handler);
    static int n = 0; if (n++ < 64) { fprintf(stderr, "[lab] br bot %d: starter %s\n", id, br_guns[pick].ref); fflush(stderr); }
}
/* director: one better weapon some time after landing (offline the bots cannot loot); MW3 / MWII primaries, unresolved
 * names are skipped. Same grant path as the starter gun. */
static struct { uint8_t desc[0x5e]; const char *ref; } br_up[32]; static int br_nup, br_up_done;
static void br_upgrade(Ctx *c, int id) {
    if (!brd_on() || id < 1 || id >= BR_MAXC || !br_settled[id] || brb[id].upgraded || !brb[id].deployed) return;
    int now = br_now(); if (now - brb[id].deploy_t < (brd_elite() ? 20000 + (id % 12) * 2500 : 60000 + (id % 12) * 4000)) return;
    uint64_t ent = brd_ent(id), ps; if (!ent || !brd_alive(id, &ps) || *(uint8_t *)(uintptr_t)(ps + 0x8824)) return;
    if (brd_staging((float *)(uintptr_t)(ps + 0x40))) return;
    brb[id].upgraded = 1;
    uint64_t map = lab_call(c, 0x3f97164, 0, 0, 0, 0); if (!map) return;
    if (!br_up_done) {
        static const char *refs[] = { "jup_jp01_ar_golf36_mp", "jup_jp02_ar_bromeo805_mp", "jup_jp19_ar_acharlie_mp", "jup_jp34_ar_balpha27_mp",
            "jup_jp44_ar_stango44_mp", "jup_jp02_sm_scharlie3_mp", "jup_jp04_sm_umike45_mp", "jup_jp07_sm_uzulup_mp", "jup_jp41_sm_kpappa50_mp",
            "jup_cp01_sm_pcharlie9_mp", "jup_jp01_lm_mgolf36_mp", "jup_jp03_br_aromeo200_mp", "jup_jp19_br_acharlie450_mp", "jup_cp08_br_xmike5_mp",
            "jup_jp19_dm_acharlied_mp", "jup_jp37_dm_kappa98_mp", "jup_jp13_sn_svictor_mp", "jup_jp17_sn_hsierra_mp", "jup_jp16_sh_recho870_mp",
            "iw9_ar_mike4_mp", "iw9_ar_golf3_mp", "iw9_sm_mpapa5_mp", "iw9_sm_alpha57_mp", "iw9_sm_beta_mp" };
        uint64_t resolver = BR_RD64(IMG(0x566a038)); if (!resolver) { brb[id].upgraded = 0; return; }
        static uint8_t w[0x60];
        for (unsigned i = 0; i < sizeof refs / sizeof *refs && br_nup < 32; i++) {
            memset(w, 0, sizeof w);
            if (!(lab_call(c, 0x3cf84c4, (uint64_t)(uintptr_t)refs[i], (uint64_t)(uintptr_t)w, resolver, 0) & 0xffffffffu)) continue;
            if (!br_firearm(c, (uint64_t)(uintptr_t)w)) continue;
            memcpy(br_up[br_nup].desc, w, 0x5e); br_up[br_nup].ref = refs[i]; br_nup++;
        }
        br_up_done = 1;
        fprintf(stderr, "[lab] br bot upgrade guns: %d of %d resolved\n", br_nup, (int)(sizeof refs / sizeof *refs)); fflush(stderr);
    }
    if (!br_nup) return;
    static uint8_t w[0x60]; int pick = rand() % br_nup; memset(w, 0, sizeof w); memcpy(w, br_up[pick].desc, 0x5e);
    uint64_t wp = (uint64_t)(uintptr_t)w;
    if (!(lab_call6(c, 0x40ee7c0, ps, 0, wp, 0, 0, 0) & 0xffffffffu) || (int32_t)lab_call(c, 0x45a3d08, map, ps, wp, 0) < 0) {
        static int nr; if (nr++ < 20) { fprintf(stderr, "[lab] br bot %d: upgrade %s rejected\n", id, br_up[pick].ref); fflush(stderr); } return;
    }
    lab_call(c, 0x40ab14c, ps, wp, 0, 0);
    uint64_t handler = lab_call(c, 0x3ee98fc, 0, 0, 0, 0);
    lab_call(c, 0x45a4bfc, map, ps, wp, handler);
    static int n = 0; if (n++ < 64) { fprintf(stderr, "[lab] br bot %d: upgrade %s\n", id, br_up[pick].ref); fflush(stderr); }
}
/* 0x4070b64 entry (ent, command): a fists request becomes the bot's gun; returns the command to use (or 0) */
static uint64_t br_command(Ctx *c, uint64_t ent, uint64_t cmd) {
    int id = *(int16_t *)(uintptr_t)ent;
    if (id < 1 || id >= BR_MAXC || !br_settled[id] || br_cfg[16 + id * 8] != 3) return 0;
    uint64_t ps = BR_RD64(ent + 0x168);
    if (!ps || BR_RD32(ent + 0x1d0) <= 0 || BR_RD32(ps + 0x10) != 0 || *(uint8_t *)(uintptr_t)(ps + 0x8824)) return 0;
    uint64_t req = cmd + 0x38; uint16_t rid = BR_RDU16(req);
    if (rid && (rid > *(volatile uint32_t *)(uintptr_t)IMG(0xe0aabd0) || br_weapon_class(c, req) != 15)) return 0;
    uint64_t map = lab_call(c, 0x3f97164, 0, 0, 0, 0); if (!map) return 0;
    uint64_t entries = BR_RD64(map + 8); if (!entries) return 0;
    uint16_t lim = BR_RDU16(BR_RD64(IMG(0x5657ea8)));
    uint64_t gun = 0, fallback = 0;
    for (int i = 0; i < 15 && !gun; i++) {
        uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h || h >= lim) continue;
        uint64_t owned = br_inv(entries, h);
        if (!br_firearm(c, owned) || (int32_t)lab_call(c, 0x45b9f58, map, ps, owned, 0) <= 0) continue;
        if (BR_RDU16(owned) != br_pistol) gun = owned; else fallback = owned;
    }
    if (!gun) gun = fallback;
    if (!gun) return 0;
    memcpy(br_cmd[id], (void *)(uintptr_t)cmd, 0x258);
    memcpy(br_cmd[id] + 0x38, (void *)(uintptr_t)gun, 0x5e);
    return (uint64_t)(uintptr_t)br_cmd[id];
}
/* ---- [survival] Survival mode, native half (recomp_lab/wzmSurvival.lua is the wave logic) ----
 * Bots cannot be added or removed in a running match (survival/FINDINGS.md), so a Survival match starts with all its
 * enemy bots and the server side here "parks" the ones a wave does not use: a parked bot is held under the map (put back
 * on its spot every server frame, velocity 0) and damage to and from it is dropped; when a wave releases it, it is put
 * back where it was parked (its spawn point when it was parked right after spawning). The Lua sends commands as
 * "surv:..." lines of the graphics tick (lab_gfx_tick) and gets the counters back in the cfg table (surv={...}).
 *   per client, server frame (hook 0x40789c0, also the BR placement hook): team, alive / dead transitions, parking,
 *        deaths of humans, kills of enemy bots credited to a human who hit them in the last 5 s; client 0 runs the
 *        give queue (weapon / ammo / health), i.e. on the server thread, like the BR bot guns.
 *   damage (hook 0x40a4a90 = G_Damage(targ x0, inflictor x1, attacker x2, dir, point, damage w5, ...)): dropped for
 *        parked bots and during intermission, else scaled per wave (bots -> humans, humans -> bots).
 * Humans = the team of client 0 (the host). LAN guests count as humans; their own shop cannot give (not the server). */
static struct {
    volatile int armed, on, phase, cap, mul_pl, mul_bot;      /* phase 0 wave, 1 rest (all parked); mul in percent */
    int kills, kills_host, deaths, deaths_host, human_team, last_clock;
    uint8_t team[64], alive[64], parked[64], seen[64];
    float park[64][3];
    int last_att[64], last_t[64];
    int bots, active, nparked;
    volatile int lock, want_reset, humans, dev_weapons;   /* dev_weapons: "surv:devweapons=1" allows the untested weapon path */   /* humans: clients 0..humans-1 are players (host + LAN guests), the rest bots */   /* want_reset: the counters are cleared by the server thread (sv_client), not the UI thread */
    char q[8][96]; int nq;
    char res[8][96]; int nres, seq_done;
    /* [survival v3] drop_ttl: ms after which a weapon dropped by a purchase is removed (0 = only the engine's count limit);
     * pistol_spawn: every human spawns with one random pistol, loadout guns are taken in the first seconds after a spawn */
    volatile int drop_ttl, pistol_spawn;
    struct { int16_t num; int32_t stime, t; } drops[16]; int ndrops;
    int32_t spawn_t[64]; uint8_t spawn_step[64]; uint16_t allow[64][6];
    uint16_t loaded[96]; uint8_t loaded_cls[96]; int nloaded; int32_t loaded_t;   /* weapons some client carries now */
    uint8_t pdesc[16][0x60]; int npdesc; uint16_t hidden[8]; int nhidden, hidden_done, pool_waited;   /* hidden: pistols every player carries unusable */
    uint8_t ldesc[96][0x60];                                                      /* the carried descriptor per loaded weapon */                                          /* carried pistols (spawn pool) */
    float hpos[5]; char map[48]; char pistols[8][40]; int npistols; char last_pistol[40];
} sv = { .mul_pl = 100, .mul_bot = 100, .humans = 1, .drop_ttl = 0,
         .pistols = { "iw9_pi_golf17_mp", "iw9_pi_golf18_mp", "iw9_pi_swhiskey_mp", "iw9_pi_papa220_mp", "iw9_pi_decho_mp" }, .npistols = 5 };
static void sv_lock(void) { while (__atomic_exchange_n(&sv.lock, 1, __ATOMIC_ACQUIRE)) { } }
static void sv_unlock(void) { __atomic_store_n(&sv.lock, 0, __ATOMIC_RELEASE); }
static void sv_reset(void) {
    sv.want_reset = 0;
    sv.kills = sv.kills_host = sv.deaths = sv.deaths_host = 0; sv.human_team = 0; sv.last_clock = -1;
    memset(sv.team, 0, sizeof sv.team); memset(sv.alive, 0, sizeof sv.alive); memset(sv.parked, 0, sizeof sv.parked);
    memset(sv.seen, 0, sizeof sv.seen); memset(sv.last_att, -1, sizeof sv.last_att); sv.bots = sv.active = sv.nparked = 0;
    sv.ndrops = 0; memset(sv.spawn_step, 0, sizeof sv.spawn_step); memset(sv.allow, 0, sizeof sv.allow); sv.last_pistol[0] = 0;
    sv.nloaded = 0; sv.npdesc = 0; sv.loaded_t = 0; sv.nhidden = 0; sv.hidden_done = 0; sv.pool_waited = 0;
}
static void sv_result(int seq, const char *st, const char *msg) {
    sv_lock();
    if (sv.nres == 8) { memmove(sv.res[0], sv.res[1], sizeof sv.res[0] * 7); sv.nres = 7; }
    snprintf(sv.res[sv.nres++], sizeof sv.res[0], "%d:%s:%s", seq, st, msg);
    sv_unlock();
    fprintf(stderr, "[surv] give #%d %s %s\n", seq, st, msg); fflush(stderr);
}
/* a new match or Lua state: queued gives and old results go at once (the Lua numbers its gives anew), the counters are
 * cleared on the server thread's next frame (review items 3 and 6) */
static void sv_restart(void) {
    sv_lock(); sv.nq = 0; sv.nres = 0; sv_unlock();
    sv.kills = sv.kills_host = sv.deaths = sv.deaths_host = 0; sv.bots = sv.active = sv.nparked = 0; sv.human_team = 0;   /* what the Lua reads */
    sv.want_reset = 1;
}
/* switched off: nothing is parked or scaled any more (review item 2) */
static void sv_off(const char *why) {
    if (sv.on) { fprintf(stderr, "[surv] off (%s)\n", why); fflush(stderr); }
    sv.on = 0; sv.phase = 0; sv.cap = 0; sv.mul_pl = sv.mul_bot = 100; sv_restart();
}
/* "surv:" lines from the Lua: armed=0|1 on=0|1 reset phase=N cap=N mul=P,B give=<seq> <kind> <arg> */
static void surv_cmd(const char *s) {
    if (!strncmp(s, "armed=", 6)) { sv.armed = atoi(s + 6); if (!sv.armed) sv_off("disarmed"); fprintf(stderr, "[surv] armed=%d\n", sv.armed); fflush(stderr); }
    else if (!strncmp(s, "on=", 3)) {
        int v = atoi(s + 3);
        if (v) { sv_off("restart"); sv.phase = 1; sv.on = 1; }   /* a new Survival match always starts clean, all bots parked */
        else sv_off("lua");
        fprintf(stderr, "[surv] on=%d\n", v); fflush(stderr);
    }
    else if (!strcmp(s, "reset")) sv_restart();
    else if (!strncmp(s, "devweapons=", 11)) { sv.dev_weapons = atoi(s + 11); fprintf(stderr, "[surv] dev weapons %d\n", sv.dev_weapons); fflush(stderr); }
    else if (!strncmp(s, "dropttl=", 8)) { sv.drop_ttl = atoi(s + 8) * 1000; }
    else if (!strncmp(s, "pistolspawn=", 12)) { sv.pistol_spawn = atoi(s + 12); }
    else if (!strncmp(s, "pistols=", 8)) {   /* comma separated weapon names (the spawn pistol pool) */
        int n = 0; const char *q = s + 8;
        while (*q && n < 8) { const char *e = strchr(q, ','); size_t l = e ? (size_t)(e - q) : strlen(q); if (l > 0 && l < 40) { memcpy(sv.pistols[n], q, l); sv.pistols[n][l] = 0; n++; } if (!e) break; q = e + 1; }
        if (n) sv.npistols = n;
    }
    else if (!strncmp(s, "humans=", 7)) { int h = atoi(s + 7); sv.humans = h < 1 ? 1 : h > 32 ? 32 : h; }
    else if (!strncmp(s, "phase=", 6)) sv.phase = atoi(s + 6);
    else if (!strncmp(s, "cap=", 4)) sv.cap = atoi(s + 4);
    else if (!strncmp(s, "mul=", 4)) { int a = 100, b = 100; sscanf(s + 4, "%d,%d", &a, &b); sv.mul_pl = a; sv.mul_bot = b; }
    else if (!strncmp(s, "give=", 5)) {
        sv_lock();
        if (sv.nq < 8) { snprintf(sv.q[sv.nq++], sizeof sv.q[0], "%s", s + 5); sv_unlock(); }
        else { sv_unlock(); sv_result(atoi(s + 5), "err", "queue full"); }
    }
    if (strncmp(s, "give=", 5) && strncmp(s, "cap=", 4) && strncmp(s, "mul=", 4)) { fprintf(stderr, "[surv] cmd %s\n", s); fflush(stderr); }
}
/* appends surv={...}, before the closing brace of the cfg table */
static void lab_surv_cfg(char *cfg, size_t cap) {
    size_t l = strlen(cfg); if (!l || cfg[l - 1] != '}') return;
    l--;
    char tm[200]; int tl = 0; tm[0] = 0;   /* per client seen: team (p = parked, d = dead), for the dev console */
    for (int i = 0; i < 64 && tl < 180; i++) if (sv.seen[i]) tl += snprintf(tm + tl, sizeof tm - tl, "%d:%d%s ", i, sv.team[i], sv.parked[i] ? "p" : sv.alive[i] ? "" : "d");
    int o = snprintf(cfg + l, cap - l, "%ssurv={armed=%d,on=%d,k=%d,kh=%d,d=%d,dh=%d,bots=%d,act=%d,pk=%d,ht=%d,tm='%s',pos={%.0f,%.0f,%.0f,%.1f,%.1f},al=%d,map='%s',pistol='%s',drops=%d,res={",
                     (l > 1 && cfg[l - 1] != '{' && cfg[l - 1] != ',') ? "," : "", sv.armed, sv.on, sv.kills, sv.kills_host,
                     sv.deaths, sv.deaths_host, sv.bots, sv.active, sv.nparked, sv.human_team, tm,
                     sv.hpos[0], sv.hpos[1], sv.hpos[2], sv.hpos[3], sv.hpos[4], (int)sv.alive[0], sv.map, sv.last_pistol, sv.ndrops);
    if (o < 0 || (size_t)o >= cap - l - 4) { cfg[l] = '}'; cfg[l + 1] = 0; return; }
    l += (size_t)o;
    sv_lock();
    for (int i = 0; i < sv.nres; i++) { o = snprintf(cfg + l, cap - l, "'%s',", sv.res[i]); if (o < 0 || (size_t)o >= cap - l - 4) break; l += (size_t)o; }
    sv_unlock();
    o = snprintf(cfg + l, cap - l, "},loaded='"); if (o > 0 && (size_t)o < cap - l - 8) l += (size_t)o;
    for (int i = 0; i < sv.nloaded; i++) { o = snprintf(cfg + l, cap - l, "%u:%u,", (unsigned)sv.loaded[i], (unsigned)sv.loaded_cls[i]); if (o < 0 || (size_t)o >= cap - l - 8) break; l += (size_t)o; }
    snprintf(cfg + l, cap - l, "'}}");
}
static int sv_ent_team(uint64_t ent) { uint64_t ps = BR_RD64(ent + 0x168); return ps ? *(uint8_t *)(uintptr_t)(ps + 0x7bfc) : 0; }
static int sv_is_client(uint64_t ent) { if (!ent) return 0; int id = *(int16_t *)(uintptr_t)ent; return id >= 0 && id < 64 && BR_RD64(ent + 0x168) != 0; }

/* [survival v3] weapons: take / dropped-item lifetime / spawn pistol (survival/FINDINGS-weapons.md) */
static uint64_t sv_gents(void) { uint64_t p = BR_RD64(IMG(0x56579d0)); return p ? BR_RD64(p) : 0; }
static int sv_gun_class(int k) { return (k >= 1 && k <= 6) || k == 8; }
/* the engine's drop placement (game interface vtable +0x30 at *(img+0xe7c5a18)) is an empty stub in this build, so a
 * dropped weapon starts at the world origin and falls out of the map. It is put in front of the player's feet instead:
 * G_SetOrigin 0x3fcb1a8(ent, origin, link, 0) (trBase +0x20, currentOrigin +0x148, trTime +0x18 cleared), then trTime =
 * now so the item's gravity trajectory starts there and it settles on the ground */
static void sv_place_drop(Ctx *c, uint64_t ent, uint64_t item) {
    uint64_t ps = BR_RD64(ent + 0x168); if (!ps || !item) return;
    float *pp = (float *)(uintptr_t)(ps + 0x40), yaw = *(float *)(uintptr_t)(ps + 0x2d0) * 3.14159265f / 180.f;
    static float o[3]; o[0] = pp[0] + 40.f * cosf(yaw); o[1] = pp[1] + 40.f * sinf(yaw); o[2] = pp[2] + 16.f;
    int tr = BR_RD32(item + 0x14);
    if (tr == 4) { fprintf(stderr, "[surv] drop: trajectory type 4 (encoded), not placed\n"); fflush(stderr); return; }
    lab_call(c, 0x3fcb1a8, item, (uint64_t)(uintptr_t)o, 1, 0);
    *(volatile int32_t *)(uintptr_t)(item + 0x18) = br_now();
    fprintf(stderr, "[surv] drop placed at %.0f %.0f %.0f (trType %d)\n", o[0], o[1], o[2], tr); fflush(stderr);
}
static void sv_track_drop(uint64_t item) {
    uint64_t all = sv_gents(); if (!item || !all || item < all) return;
    uint64_t num = (item - all) / 0x6d8; if (num >= 2048 || (item - all) % 0x6d8) return;
    if (sv.ndrops == 16) { memmove(&sv.drops[0], &sv.drops[1], sizeof sv.drops[0] * 15); sv.ndrops = 15; }
    sv.drops[sv.ndrops].num = (int16_t)num; sv.drops[sv.ndrops].stime = BR_RD32(item + 0x4a0); sv.drops[sv.ndrops].t = br_now(); sv.ndrops++;
    fprintf(stderr, "[surv] drop tracked: entity %d (t0 %d, ttl %d ms)\n", (int)num, (int)BR_RD32(item + 0x4a0), sv.drop_ttl); fflush(stderr);
}
/* the oldest tracked drop past its time is freed exactly as the engine frees a recycled drop (0x40ff118): the game
 * interface's free call (vtable +0x30) on the entity, then the ring slot (level+0xfb80, u16 entity+1 per 4 bytes) cleared */
static void sv_expire_drops(Ctx *c) {
    if (!sv.ndrops || sv.drop_ttl <= 0) return;
    if (br_now() - sv.drops[0].t < sv.drop_ttl) return;
    int num = sv.drops[0].num, stime = sv.drops[0].stime;
    memmove(&sv.drops[0], &sv.drops[1], sizeof sv.drops[0] * 15); sv.ndrops--;
    uint64_t all = sv_gents(), lv = BR_RD64(IMG(0x5657e08)); if (!all || !lv) return;
    uint64_t item = all + (uint64_t)num * 0x6d8, ring = lv + 0xfb80;
    uint64_t pa = BR_RD64(IMG(0x566b730)), pb = BR_RD64(IMG(0x566b738));
    int n = pa ? BR_RD32(pa) : 0, nb = pb ? BR_RD32(pb) : 0; if (nb > n) n = nb; if (n > 256) n = 256;
    for (int i = 0; i < n; i++) if (BR_RDU16(ring + 4 * i) == num + 1) {
        if (BR_RD32(item + 0x4a0) != stime) { fprintf(stderr, "[surv] drop %d: slot reused, left alone\n", num); fflush(stderr); return; }
        uint64_t gp = BR_RD64(IMG(0x5658050)), obj = gp ? BR_RD64(gp) : 0, vt = obj ? BR_RD64(obj) : 0, fn = vt ? BR_RD64(vt + 0x30) : 0;
        if (!fn) return;
        c->x[0] = obj; c->x[1] = item; c->x[30] = 0; rt_call(c, fn);
        lab_call(c, 0x4024830, ring + 4 * (uint64_t)i, 0, 0, 0);
        fprintf(stderr, "[surv] drop %d removed after %d s (ring slot %d of %d)\n", num, sv.drop_ttl / 1000, i, n); fflush(stderr);
        return;
    }
    fprintf(stderr, "[surv] drop %d: no longer in the ring (picked up or recycled by the engine)\n", num); fflush(stderr);
}

/* [survival v3] weapons whose assets are surely loaded on this map = the ones some client (host, bots) carries now.
 * Granting a weapon that is not loaded (e.g. the BR pistols iw9_pi_* or the GS45 on Meat) makes the server drop
 * (Com_Error longjmp, then "Server Disconnected" / access violation): every grant checks this list first. */
#ifdef _WIN32
static int sv_readable(uint64_t a, size_t n) {
    MEMORY_BASIC_INFORMATION mi; if (!a || !VirtualQuery((void *)(uintptr_t)a, &mi, sizeof mi)) return 0;
    if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !(mi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY))) return 0;
    return a + n <= (uint64_t)(uintptr_t)mi.BaseAddress + mi.RegionSize;
}
#else
static int sv_readable(uint64_t a, size_t n) { (void)a; (void)n; return 0; }
#endif
/* [debug] the weapon's internal name, found as a string pointer in its definition (*(img+0x56579c8))[id]; "" if none */
static const char *sv_weapon_name(uint16_t wid) {
    static char nm[48]; nm[0] = 0;
    uint64_t tab = BR_RD64(IMG(0x56579c8)); if (!sv_readable(tab + 8ull * wid, 8)) return nm;
    uint64_t d = BR_RD64(tab + 8ull * wid); if (!sv_readable(d, 0x100)) return nm;
    for (int o = 0; o < 0x100; o += 8) { uint64_t q = BR_RD64(d + o); if (!sv_readable(q, 48)) continue;
        const char *t = (const char *)(uintptr_t)q; int k = 0, ok = 1;
        for (; k < 47 && t[k]; k++) if (!((t[k] >= 'a' && t[k] <= 'z') || (t[k] >= '0' && t[k] <= '9') || t[k] == '_')) { ok = 0; break; }
        if (ok && k >= 6 && k < 47 && !strcmp(t + k - 3, "_mp")) { memcpy(nm, t, k); nm[k] = 0; return nm; } }
    return nm;
}
static int sv_is_loaded(uint16_t wid) { for (int i = 0; i < sv.nloaded; i++) if (sv.loaded[i] == wid) return 1; return 0; }
static void sv_scan_loaded(Ctx *c) {
    int now = br_now(); if (sv.nloaded && now - sv.loaded_t < 2000 && now >= sv.loaded_t) return;
    sv.loaded_t = now;
    uint64_t all = sv_gents(); if (!all) return;
    uint64_t map = lab_call(c, 0x3f97164, 0, 0, 0, 0), entries = map ? BR_RD64(map + 8) : 0; if (!entries) return;
    uint16_t lim = BR_RDU16(BR_RD64(IMG(0x5657ea8)));
    for (int id = 0; id < 64; id++) {
        uint64_t e = all + (uint64_t)id * 0x6d8, ps = BR_RD64(e + 0x168); if (!ps) continue;
        for (int i = 0; i < 15; i++) {
            uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h || h >= lim) continue;
            uint64_t o = br_inv(entries, h); uint16_t wid = BR_RDU16(o); if (!wid || sv_is_loaded(wid)) continue;
            int k = br_weapon_class(c, o); if (!sv_gun_class(k)) continue;
            /* the players' own pistol (id 104 on Meat) is a hidden third weapon that cannot be held (granted alone the
             * player ends up with the knife): pistols count only when a bot carries them */
            if (k == 6 && id < sv.humans) continue;
            { int hid = 0; for (int q = 0; q < sv.nhidden; q++) if (sv.hidden[q] == wid) hid = 1; if (hid) continue; }
            if (sv.nloaded < 96) { sv.loaded[sv.nloaded] = wid; sv.loaded_cls[sv.nloaded] = (uint8_t)k; memset(sv.ldesc[sv.nloaded], 0, 0x60); memcpy(sv.ldesc[sv.nloaded], (void *)(uintptr_t)o, 0x5e); sv.nloaded++; }
            if (k == 6 && sv.npdesc < 16) { memset(sv.pdesc[sv.npdesc], 0, 0x60); memcpy(sv.pdesc[sv.npdesc], (void *)(uintptr_t)o, 0x5e); sv.npdesc++; }
            fprintf(stderr, "[surv] loaded weapon %u (class %d, %s) carried by client %d\n", (unsigned)wid, k, sv_weapon_name(wid), id); fflush(stderr);
        }
    }
}
/* takes every firearm / launcher not in keep[] (n ids); returns how many were taken */
static int sv_take_guns(Ctx *c, uint64_t ps, const uint16_t *keep, int nkeep) {
    int taken = 0;
    for (int pass = 0; pass < 15; pass++) {
        uint64_t map = lab_call(c, 0x3f97164, 0, 0, 0, 0), entries = map ? BR_RD64(map + 8) : 0; if (!entries) return taken;
        uint16_t lim = BR_RDU16(BR_RD64(IMG(0x5657ea8))); int found = 0;
        for (int i = 0; i < 15 && !found; i++) {
            uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h || h >= lim) continue;
            uint64_t o = br_inv(entries, h); uint16_t wid = BR_RDU16(o); if (!wid) continue;
            int k = br_weapon_class(c, o); if (!sv_gun_class(k)) continue;
            int kept = 0; for (int j = 0; j < nkeep; j++) if (keep[j] && keep[j] == wid) kept = 1;
            if (kept) continue;
            static uint8_t tw[0x60]; memset(tw, 0, sizeof tw); memcpy(tw, (void *)(uintptr_t)o, 0x5e);
            lab_call(c, 0x40aafe4, ps, (uint64_t)(uintptr_t)tw, 0, 0); taken++; found = 1;
        }
        if (!found) break;
    }
    return taken;
}
/* resolve + grant + ammo + switch; 0 on failure */
static uint16_t sv_grant(Ctx *c, uint64_t ps, const char *name, const uint8_t *desc) {
    static uint8_t w[0x60]; memset(w, 0, sizeof w);
    if (desc) memcpy(w, desc, 0x5e);
    else {
        uint64_t resolver = BR_RD64(IMG(0x566a038)); if (!resolver) return 0;
        if (!(lab_call(c, 0x3cf84c4, (uint64_t)(uintptr_t)name, (uint64_t)(uintptr_t)w, resolver, 0) & 0xffffffffu) || !*(uint16_t *)w) return 0;
    }
    if (!sv_is_loaded(*(uint16_t *)w)) { fprintf(stderr, "[surv] grant %s: weapon %u not loaded on this map, skipped\n", name ? name : "(desc)", (unsigned)*(uint16_t *)w); fflush(stderr); return 0; }
    uint64_t map = lab_call(c, 0x3f97164, 0, 0, 0, 0); if (!map) return 0;
    uint64_t wp = (uint64_t)(uintptr_t)w;
    if (!(lab_call6(c, 0x40ee7c0, ps, 0, wp, 0, 0, 0) & 0xffffffffu) || (int32_t)lab_call(c, 0x45a3d08, map, ps, wp, 0) < 0) return 0;
    lab_call(c, 0x40ab14c, ps, wp, 0, 0);
    uint64_t handler = lab_call(c, 0x3ee98fc, 0, 0, 0, 0); lab_call(c, 0x45a4bfc, map, ps, wp, handler);
    return *(uint16_t *)w;
}
/* switch to the first firearm / launcher carried; 1 if one was found */
static int sv_switch_any(Ctx *c, uint64_t ps) {
    uint64_t map = lab_call(c, 0x3f97164, 0, 0, 0, 0), entries = map ? BR_RD64(map + 8) : 0; if (!entries) return 0;
    uint16_t lim = BR_RDU16(BR_RD64(IMG(0x5657ea8)));
    for (int i = 0; i < 15; i++) { uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h || h >= lim) continue;
        uint64_t o = br_inv(entries, h); if (!sv_gun_class(br_weapon_class(c, o))) continue;
        static uint8_t sw[0x60]; memset(sw, 0, sizeof sw); memcpy(sw, (void *)(uintptr_t)o, 0x5e);
        uint64_t handler = lab_call(c, 0x3ee98fc, 0, 0, 0, 0); lab_call(c, 0x45a4bfc, map, ps, (uint64_t)(uintptr_t)sw, handler); return 1; }
    return 0;
}
static void sv_allow(int id, uint16_t wid) {
    if (id < 0 || id > 63 || !wid) return;
    for (int j = 0; j < 6; j++) if (sv.allow[id][j] == wid) return;
    for (int j = 0; j < 6; j++) if (!sv.allow[id][j]) { sv.allow[id][j] = wid; return; }
    memmove(&sv.allow[id][1], &sv.allow[id][2], sizeof sv.allow[id][0] * 4); sv.allow[id][5] = wid;
}
/* a human just spawned (step 0 after 0.5 s): loadout guns taken, one random pistol granted; steps 1..10 (every 0.5 s,
 * the first ~5 s of a life): guns that were not granted here or bought (the game's loadout / class change) are taken */
static void sv_spawn_weapons(Ctx *c, uint64_t ent, int id) {
    uint64_t ps = BR_RD64(ent + 0x168); if (!ps) return;
    int step = sv.spawn_step[id];
    if (step == 0) {
        memset(sv.allow[id], 0, sizeof sv.allow[id]);
        if (!sv.hidden_done) {   /* the pistol(s) of the FIRST spawn loadout of the match (the hidden one, id 104 on Meat,
             * every client carries it but it cannot be held): never a spawn pistol or a shop item. Only the first spawn:
             * later spawns can still hold the pistol granted in the previous life */
            uint64_t map0 = lab_call(c, 0x3f97164, 0, 0, 0, 0), en0 = map0 ? BR_RD64(map0 + 8) : 0; uint16_t lim0 = BR_RDU16(BR_RD64(IMG(0x5657ea8)));
            for (int i = 0; i < 15 && en0; i++) { uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h || h >= lim0) continue;
                uint64_t o = br_inv(en0, h); uint16_t wid = BR_RDU16(o); if (br_weapon_class(c, o) != 6) continue;
                int dup = 0; for (int q = 0; q < sv.nhidden; q++) if (sv.hidden[q] == wid) dup = 1;
                if (!dup && sv.nhidden < 8) { sv.hidden[sv.nhidden++] = wid; fprintf(stderr, "[surv] spawn-loadout pistol %u excluded\n", (unsigned)wid); fflush(stderr);
                    /* drop it from the lists if a bot's copy got there first */
                    for (int q = 0; q < sv.nloaded; q++) if (sv.loaded[q] == wid) { sv.nloaded--; sv.loaded[q] = sv.loaded[sv.nloaded]; sv.loaded_cls[q] = sv.loaded_cls[sv.nloaded]; memcpy(sv.ldesc[q], sv.ldesc[sv.nloaded], 0x60); q--; }
                    for (int q = 0; q < sv.npdesc; q++) if (*(uint16_t *)sv.pdesc[q] == wid) { sv.npdesc--; memcpy(sv.pdesc[q], sv.pdesc[sv.npdesc], 0x60); q--; } }
            }
        }
        sv_scan_loaded(c);
        /* the pool: named pistols that are loaded here, and the pistols clients carry (by descriptor); random pick */
        uint64_t resolver = BR_RD64(IMG(0x566a038)); static uint8_t pool[24][0x60]; char pname[24][40]; int np = 0;
        for (int j = 0; j < sv.npistols && np < 24 && resolver; j++) { memset(pool[np], 0, 0x60);
            if ((lab_call(c, 0x3cf84c4, (uint64_t)(uintptr_t)sv.pistols[j], (uint64_t)(uintptr_t)pool[np], resolver, 0) & 0xffffffffu) && *(uint16_t *)pool[np] && sv_is_loaded(*(uint16_t *)pool[np])) {
                snprintf(pname[np], 40, "%s", sv.pistols[j]); np++; } }
        for (int j = 0; j < sv.npdesc && np < 24; j++) { int dup = 0; for (int q = 0; q < np; q++) if (*(uint16_t *)pool[q] == *(uint16_t *)sv.pdesc[j]) dup = 1;
            if (!dup) { memcpy(pool[np], sv.pdesc[j], 0x60); snprintf(pname[np], 40, "weapon %u", (unsigned)*(uint16_t *)sv.pdesc[j]); np++; } }
        sv.hidden_done = 1;
        if (!np) {   /* the bots have not spawned yet: wait (the loadout stays until a pistol can be given) */
            if (!sv.pool_waited && br_now() - sv.spawn_t[id] < 12000) return;   /* only the match's first spawn waits */
            sv.pool_waited = 1;
            /* no bot carries a pistol in this match (Hardhat 2026-12-02): the smallest gun a bot carries instead, SMG first,
             * then shotgun (a carried descriptor, so it is loaded); none at all -> the loadout stays */
            for (int want = 4; want <= 5 && !np; want++)
                for (int q = 0; q < sv.nloaded && np < 24; q++) if (sv.loaded_cls[q] == want) {
                    memcpy(pool[np], sv.ldesc[q], 0x60); snprintf(pname[np], 40, "weapon %u (no bot pistol: class %d)", (unsigned)sv.loaded[q], want); np++; }
            if (!np) { fprintf(stderr, "[surv] client %d: no bot pistol / SMG / shotgun on this map, loadout kept\n", id); fflush(stderr); sv.spawn_step[id] = 99; return; }
        }
        int t = sv_take_guns(c, ps, NULL, 0);
        uint16_t got = 0; int start = np ? rand() % np : 0;
        for (int j = 0; j < np && !got; j++) { int q = (start + j) % np; got = sv_grant(c, ps, pname[q], pool[q]); if (got) snprintf(sv.last_pistol, sizeof sv.last_pistol, "%s", pname[q]); }
        sv_allow(id, got);
        fprintf(stderr, "[surv] client %d spawned: %d loadout guns taken, pistol %s\n", id, t, got ? sv.last_pistol : "(none granted)"); fflush(stderr);
        if (!got) { sv.spawn_step[id] = 99; return; }
    } else {
        int t = sv_take_guns(c, ps, sv.allow[id], 6);
        if (t) {
            fprintf(stderr, "[surv] client %d: %d loadout gun(s) taken again (step %d)\n", id, t, step); fflush(stderr);
            uint64_t map = lab_call(c, 0x3f97164, 0, 0, 0, 0); uint64_t entries = map ? BR_RD64(map + 8) : 0;
            uint16_t cur = BR_RDU16(ps + 0xcb8), lim = BR_RDU16(BR_RD64(IMG(0x5657ea8)));
            if (entries && (!cur || cur >= lim || !sv_gun_class(br_weapon_class(c, br_inv(entries, cur))))) {
                for (int i = 0; i < 15; i++) { uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h || h >= lim) continue;
                    uint64_t o = br_inv(entries, h); if (BR_RDU16(o) != sv.allow[id][0]) continue;
                    static uint8_t sw[0x60]; memset(sw, 0, sizeof sw); memcpy(sw, (void *)(uintptr_t)o, 0x5e);
                    uint64_t handler = lab_call(c, 0x3ee98fc, 0, 0, 0, 0); lab_call(c, 0x45a4bfc, map, ps, (uint64_t)(uintptr_t)sw, handler); break; }
            }
        }
    }
    sv.spawn_step[id] = (uint8_t)(step + 1);
}
/* the give queue, on client 0's server frame */
static void sv_give(Ctx *c, uint64_t ent, char *cmd) {
    int seq = atoi(cmd); char kind[32] = "", arg[64] = ""; sscanf(cmd, "%*d %31s %63s", kind, arg);
    /* [debug] "<item>:a:b" passes a / b as the 3rd / 4th argument of the ammo call (equipment charge tests) */
    uint64_t xa = 0, xb = 0; { char *q = strchr(arg, ':'); if (q) { *q = 0; xa = (uint64_t)strtoull(q + 1, &q, 0); if (*q == ':') xb = (uint64_t)strtoull(q + 1, NULL, 0); } }
    uint64_t ps = BR_RD64(ent + 0x168);
    if (!ps || BR_RD32(ent + 0x1d0) <= 0 || BR_RD32(ps + 0x10) != 0) { sv_result(seq, "err", "not alive"); return; }
    if (!strcmp(kind, "health")) {
        int hp = atoi(arg); if (hp < 1) hp = 100; if (hp > 1000) hp = 1000;
        *(volatile int32_t *)(uintptr_t)(ent + 0x1d0) = hp; sv_result(seq, "ok", "health"); return;
    }
    uint64_t map = lab_call(c, 0x3f97164, 0, 0, 0, 0); uint64_t entries = map ? BR_RD64(map + 8) : 0;
    if (!entries) { sv_result(seq, "err", "no weapon map"); return; }
    if (!strcmp(kind, "ammo")) {
        uint16_t lim = BR_RDU16(BR_RD64(IMG(0x5657ea8))); int n = 0;
        for (int i = 0; i < 15; i++) {
            uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h || h >= lim) continue;
            uint64_t owned = br_inv(entries, h); if (!br_firearm(c, owned)) continue;
            static uint8_t w[0x60]; memset(w, 0, sizeof w); memcpy(w, (void *)(uintptr_t)owned, 0x5e);
            lab_call(c, 0x40ab14c, ps, (uint64_t)(uintptr_t)w, 0, 0); n++;
        }
        char m[32]; snprintf(m, sizeof m, "ammo %d weapons", n); sv_result(seq, n ? "ok" : "err", m); return;
    }
    if (!strcmp(kind, "dropheld") && sv.dev_weapons) {   /* [debug] Drop_Weapon on the held weapon only */
        uint16_t lim = BR_RDU16(BR_RD64(IMG(0x5657ea8))), cur = BR_RDU16(ps + 0xcb8);
        if (!cur || cur >= lim) { sv_result(seq, "err", "no held weapon"); return; }
        static uint8_t cw[0x60]; memset(cw, 0, sizeof cw); memcpy(cw, (void *)(uintptr_t)br_inv(entries, cur), 0x5e);
        uint64_t d = lab_call6(c, 0x40ae340, ent, (uint64_t)(uintptr_t)cw, 0, 0, 0, 0);
        sv_place_drop(c, ent, d); sv_track_drop(d); sv_switch_any(c, ps);
        char m[96]; snprintf(m, sizeof m, "dropped %u -> %#llx", (unsigned)*(uint16_t *)cw, (unsigned long long)d); sv_result(seq, "ok", m); return;
    }
    if (!strcmp(kind, "inv") && sv.dev_weapons) {   /* [debug] inventory and tracked drops to the log */
        uint16_t lim = BR_RDU16(BR_RD64(IMG(0x5657ea8)));
        fprintf(stderr, "[surv] inv: cur %u alt %u lim %u\n", (unsigned)BR_RDU16(ps + 0xcb8), (unsigned)BR_RDU16(ps + 0xcba), (unsigned)lim);
        for (int i = 0; i < 15; i++) { uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h) continue;
            uint64_t o = h < lim ? br_inv(entries, h) : 0;
            char hx[0x34 * 2 + 1]; for (int b2 = 0; b2 < 0x34; b2++) snprintf(hx + 2 * b2, 3, "%02x", *(uint8_t *)(uintptr_t)(ps + 0x984 + 0x34 * i + b2));
            fprintf(stderr, "[surv] inv slot %d: handle %u id %u class %d state %s\n", i, (unsigned)h, o ? (unsigned)BR_RDU16(o) : 0, o ? br_weapon_class(c, o) : -1, hx); }
        uint64_t all = sv_gents();
        for (int i = 0; i < sv.ndrops && all; i++) { uint64_t it = all + (uint64_t)sv.drops[i].num * 0x6d8;
            fprintf(stderr, "[surv] drop %d at %.0f %.0f %.0f (t0 %d now %d)\n", sv.drops[i].num, *(float *)(uintptr_t)(it + 0x148), *(float *)(uintptr_t)(it + 0x14c), *(float *)(uintptr_t)(it + 0x150), (int)BR_RD32(it + 0x4a0), br_now()); }
        { float *pf = (float *)(uintptr_t)(ps + 0x40); fprintf(stderr, "[surv] inv: ps pos %.1f %.1f %.1f\n", pf[0], pf[1], pf[2]);
          /* entity offsets holding the player's position (to find the origin fields) */
          for (int o = 0; o + 12 <= 0x6d8; o += 4) { float *e = (float *)(uintptr_t)(ent + o);
              if (e[0] > pf[0] - 2 && e[0] < pf[0] + 2 && e[1] > pf[1] - 2 && e[1] < pf[1] + 2) fprintf(stderr, "[surv] inv: player ent +%#x = %.1f %.1f %.1f\n", o, e[0], e[1], e[2]); } }
        if (sv.ndrops && all) { uint64_t it = all + (uint64_t)sv.drops[sv.ndrops - 1].num * 0x6d8; char line[1200]; int l = 0;
            for (int o = 0; o < 0x300 && l < 1100; o += 4) { float f = *(float *)(uintptr_t)(it + o); if (f != 0 && f > -1e6 && f < 1e6 && (f > 1 || f < -1)) l += snprintf(line + l, sizeof line - l, "%x:%.0f ", o, f); }
            fprintf(stderr, "[surv] inv: last drop floats %s\n", line); }
        { uint64_t o2 = BR_RD64(IMG(0xe7c5a18)), vt2 = o2 ? BR_RD64(o2) : 0;
          if (vt2) fprintf(stderr, "[surv] inv: drop iface vt+0x18 %#llx +0x20 %#llx +0x30 %#llx\n", (unsigned long long)(BR_RD64(vt2 + 0x18) - rt_img_base), (unsigned long long)(BR_RD64(vt2 + 0x20) - rt_img_base), (unsigned long long)(BR_RD64(vt2 + 0x30) - rt_img_base)); }
        fflush(stderr); sv_result(seq, "ok", "inv logged"); return;
    }
    if (!strcmp(kind, "tp") && sv.dev_weapons) {   /* [debug] teleport the host: "<seq> tp x,y,z" */
        float p[3] = { 0, 0, 0 }; if (sscanf(arg, "%f,%f,%f", &p[0], &p[1], &p[2]) != 3) { sv_result(seq, "err", "tp x,y,z"); return; }
        br_teleport(c, ent, p, (float *)(uintptr_t)(ps + 0x2cc)); sv_result(seq, "ok", "teleported"); return;
    }
    if ((!strcmp(kind, "snap") || !strcmp(kind, "diff")) && sv.dev_weapons) {   /* [debug] playerstate snapshot / changed bytes since (charge field search) */
        static uint8_t snap[0x8900]; static int have = 0;
        if (!strcmp(kind, "snap")) { memcpy(snap, (void *)(uintptr_t)ps, sizeof snap); have = 1; sv_result(seq, "ok", "snap"); return; }
        if (!have) { sv_result(seq, "err", "no snap"); return; }
        int n = 0; for (int o = 0; o < (int)sizeof snap && n < 120; o++) { uint8_t v = *(uint8_t *)(uintptr_t)(ps + o); if (v != snap[o]) { fprintf(stderr, "[surv] diff ps+%#x: %u -> %u\n", o, snap[o], v); n++; } }
        fflush(stderr); char m[64]; snprintf(m, sizeof m, "%d bytes changed", n); sv_result(seq, "ok", m); return;
    }
    if (!strcmp(kind, "switchgun") && sv.dev_weapons) {   /* [debug] switch to the first firearm carried */
        if (sv_switch_any(c, ps)) sv_result(seq, "ok", "switched"); else sv_result(seq, "err", "no gun"); return;
    }
    if (!strcmp(kind, "spawnpistol") && sv.dev_weapons) {   /* [debug] run the spawn routine now */
        int id0 = *(int16_t *)(uintptr_t)ent; sv.spawn_step[id0] = 0; sv_spawn_weapons(c, ent, id0);
        char m[96]; snprintf(m, sizeof m, "pistol %s", sv.last_pistol); sv_result(seq, "ok", m); return;
    }
    if (!strcmp(kind, "weapon") || !strcmp(kind, "weaponid") || !strcmp(kind, "equipment") || !strcmp(kind, "resolve")) {
        static uint8_t w[0x60]; memset(w, 0, sizeof w);
        /* weaponid <id>: the exact descriptor (weapon + attachments) a client carries on this map. Granting the resolved
         * base weapon by name crashed the server even for a weapon the bots carry (2026-12-02: WSP Swarm 208 by name ->
         * Com_Error in 0x40ee7c0 -> 0x46d55c0, "Server Disconnected", access violation 0x25f656c), while granting a
         * carried descriptor works (spawn pistols): only the carried variant's assets are loaded. */
        int byid = !strcmp(kind, "weaponid");
        if (byid) {
            sv_scan_loaded(c); unsigned want = (unsigned)strtoul(arg, NULL, 10); int f = -1;
            for (int i = 0; i < sv.nloaded; i++) if (sv.loaded[i] == want) f = i;
            if (f < 0) { char m[96]; snprintf(m, sizeof m, "weapon %u not carried on this map", want); sv_result(seq, "err", m); return; }
            memcpy(w, sv.ldesc[f], 0x5e); strcpy(kind, "weapon");
        } else {
            uint64_t resolver = BR_RD64(IMG(0x566a038)); if (!resolver) { sv_result(seq, "err", "no resolver"); return; }
            if (!(lab_call(c, 0x3cf84c4, (uint64_t)(uintptr_t)arg, (uint64_t)(uintptr_t)w, resolver, 0) & 0xffffffffu) || !*(uint16_t *)w) {
                char m[96]; snprintf(m, sizeof m, "unknown %s", arg); sv_result(seq, "err", m); return; }
        }
        int cls = br_weapon_class(c, (uint64_t)(uintptr_t)w);
        if (!strcmp(kind, "resolve")) { sv_scan_loaded(c); char m[96]; snprintf(m, sizeof m, "%s class %d id %u", arg, cls, (unsigned)*(uint16_t *)w); sv_result(seq, "ok", m); return; }
        if (!strcmp(kind, "weapon")) { sv_scan_loaded(c); if (!sv_is_loaded(*(uint16_t *)w)) { char m[96]; snprintf(m, sizeof m, "not loaded on this map %s", arg); sv_result(seq, "err", m); return; } }
        /* equipment: no new grant (granting into full slots killed the server, 2026-12-02 test); an item the player
         * already carries gets its charges refilled */
        if (!strcmp(kind, "equipment")) {
            uint16_t want = *(uint16_t *)w, lim = BR_RDU16(BR_RD64(IMG(0x5657ea8)));
            for (int i = 0; i < 15; i++) {
                uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h || h >= lim || h != want) continue;
                uint64_t owned = br_inv(entries, h); if (!owned) continue;
                static uint8_t ow[0x60]; memset(ow, 0, sizeof ow); memcpy(ow, (void *)(uintptr_t)owned, 0x5e);
                lab_call(c, 0x40ab14c, ps, (uint64_t)(uintptr_t)ow, 0, 0);
                char m[96]; snprintf(m, sizeof m, "%s refilled", arg); sv_result(seq, "ok", m); return;
            }
            /* offhands are not in that list: the ammo call on the resolved item (the Lua only sends items the player carries
             * and checks the charges afterwards) */
            uint64_t rv = lab_call(c, 0x40ab14c, ps, (uint64_t)(uintptr_t)w, xa, xb);
            char m[96]; snprintf(m, sizeof m, "%s ammo call (%llu,%llu) -> %#llx", arg, (unsigned long long)xa, (unsigned long long)xb, (unsigned long long)rv); sv_result(seq, "ok", m); return;
        }
        /* weapon: granting a third weapon (both slots full, as in every MP loadout) crashed the server thread
         * ("Server Disconnected", access violation) in the 2026-12-02 test: refused until a take-weapon path is known */
        if (!strcmp(kind, "weapon") && !byid && !sv.dev_weapons) { sv_result(seq, "err", "unsupported (by name: dev only)"); return; }
        if (!strcmp(kind, "weapon")) {
            /* [survival, UNTESTED] like the engine's weapon pickup with full slots (0x40abdc8): the held firearm is dropped
             * as a world pickup with Drop_Weapon 0x40ae340(ent, weapon, 0, 0, 0) (spawns the item 0x40adf88, takes the
             * weapon 0x40aafe4; the engine recycles old drops by count, ring at level+0xfb80), then the grant, ammo and
             * switch as the Lab BR bot code. survival/FINDINGS-weapons.md */
            uint16_t lim = BR_RDU16(BR_RD64(IMG(0x5657ea8))); int nfire = 0;
            for (int i = 0; i < 15; i++) { uint16_t h = BR_RDU16(ps + 0x964 + 2 * i); if (!h || h >= lim) continue;
                uint64_t o = br_inv(entries, h); int k = br_weapon_class(c, o); if ((k >= 1 && k <= 6) || k == 8) nfire++;
                if (BR_RDU16(o) == *(uint16_t *)w) { char m[96]; snprintf(m, sizeof m, "already carried %s", arg); sv_result(seq, "err", m); return; } }
            uint64_t dropped = 0;
            if (nfire >= 2) {
                uint16_t cur = BR_RDU16(ps + 0xcb8); uint64_t co = (cur && cur < lim) ? br_inv(entries, cur) : 0; int ck = co ? br_weapon_class(c, co) : 0;
                if (!co || !((ck >= 1 && ck <= 6) || ck == 8)) { sv_result(seq, "err", "hold a gun to swap"); return; }
                static uint8_t cw[0x60]; memset(cw, 0, sizeof cw); memcpy(cw, (void *)(uintptr_t)co, 0x5e);
                dropped = lab_call6(c, 0x40ae340, ent, (uint64_t)(uintptr_t)cw, 0, 0, 0, 0);
                fprintf(stderr, "[surv] dropped held weapon %u -> item entity %#llx\n", (unsigned)*(uint16_t *)cw, (unsigned long long)dropped); fflush(stderr);
                sv_place_drop(c, ent, dropped); sv_track_drop(dropped);
                map = lab_call(c, 0x3f97164, 0, 0, 0, 0); entries = map ? BR_RD64(map + 8) : 0;
                if (!entries) { sv_result(seq, "err", "no weapon map after drop"); return; }
            }
        }
        uint64_t wp = (uint64_t)(uintptr_t)w;
        if (!(lab_call6(c, 0x40ee7c0, ps, 0, wp, 0, 0, 0) & 0xffffffffu) || (int32_t)lab_call(c, 0x45a3d08, map, ps, wp, 0) < 0) {
            char m[96]; snprintf(m, sizeof m, "rejected %s", arg); sv_result(seq, "err", m); return; }
        lab_call(c, 0x40ab14c, ps, wp, 0, 0);
        if (!strcmp(kind, "weapon")) { uint64_t handler = lab_call(c, 0x3ee98fc, 0, 0, 0, 0); lab_call(c, 0x45a4bfc, map, ps, wp, handler);
            sv_allow(*(int16_t *)(uintptr_t)ent, *(uint16_t *)w); }
        char m[96]; snprintf(m, sizeof m, "%s class %d", arg, cls); sv_result(seq, "ok", m); return;
    }
    sv_result(seq, "err", "unsupported");
}
static void sv_client(Ctx *c, uint64_t ent) {
    int id = *(int16_t *)(uintptr_t)ent; if (id < 0 || id > 63) return;
    uint64_t ps = BR_RD64(ent + 0x168); if (!ps) return;
    int now = br_now();
    if (sv.want_reset || now < sv.last_clock) sv_reset();   /* requested, or a new map */
    sv.last_clock = now;
    int team = *(uint8_t *)(uintptr_t)(ps + 0x7bfc), hp = BR_RD32(ent + 0x1d0), pm = BR_RD32(ps + 0x10);
    /* the engine puts the host on team 1 or 2 at random, so a Survival match has bots on BOTH teams (defaultLua.lua):
     * the enemies are the bots on the other team, the bots on the host's team are held parked for the whole match.
     * (Moving the host by writing ps+0x7bfc was tried: the game's scripts / HUD still treated the bots as team mates.) */
    int alive = hp > 0 && pm == 0;
    if (id == 0) sv.human_team = team;
    sv.team[id] = (uint8_t)team; sv.seen[id] = 1;
    int human = sv.human_team && team == sv.human_team && id < sv.humans;
    int allybot = sv.human_team && team == sv.human_team && id >= sv.humans;
    /* died = health went to 0 (a pm_type change alone, e.g. the loadout menu / spectating at the start, is no death) */
    if (sv.alive[id] && hp <= 0) {
        if (human) { sv.deaths++; if (id == 0) sv.deaths_host++; }
        else if (allybot) { }
        else if (sv.last_att[id] >= 0 && sv.last_att[id] < sv.humans && now - sv.last_t[id] < 5000 && sv.human_team && sv.team[sv.last_att[id]] == sv.human_team) {
            sv.kills++; if (sv.last_att[id] == 0) sv.kills_host++;
        }
        sv.last_att[id] = -1;
    }
    if (human && alive && !sv.alive[id]) { sv.spawn_t[id] = now; sv.spawn_step[id] = 0; }
    if (human && alive && sv.pistol_spawn && sv.spawn_step[id] <= 10 && now - sv.spawn_t[id] >= 500 + 500 * sv.spawn_step[id]) sv_spawn_weapons(c, ent, id);
    sv.alive[id] = (uint8_t)alive;
    if (id == 0) {
        for (int j = 0; j < 3; j++) sv.hpos[j] = *(float *)(uintptr_t)(ps + 0x40 + 4 * j);
        sv.hpos[3] = *(float *)(uintptr_t)(ps + 0x2cc); sv.hpos[4] = *(float *)(uintptr_t)(ps + 0x2d0);
        sv_expire_drops(c);
        if (alive) sv_scan_loaded(c);
    }
    if (id == 0 && sv.nq) {   /* one give per server frame */
        char cmd[96]; sv_lock(); snprintf(cmd, sizeof cmd, "%s", sv.q[0]); memmove(sv.q[0], sv.q[1], sizeof sv.q[0] * 7); sv.nq--; sv_unlock();
        sv_give(c, ent, cmd);
    }
    if (id == 0) {   /* totals over the enemy bots, once per frame */
        int b = 0, a = 0, p = 0;
        for (int i = 1; i < 64; i++) if (sv.seen[i] && sv.team[i] && sv.team[i] != sv.human_team) { b++; if (sv.parked[i]) p++; else if (sv.alive[i]) a++; }
        sv.bots = b; sv.active = a; sv.nparked = p;
    }
    if (human || !sv.human_team || !team) { sv.parked[id] = 0; return; }
    if (!alive) return;
    float *pos = (float *)(uintptr_t)(ps + 0x40);
    if (allybot && !sv.parked[id]) {
        sv.parked[id] = 1; for (int j = 0; j < 3; j++) sv.park[id][j] = pos[j];
        static int n = 0; if (n++ < 50) { fprintf(stderr, "[surv] ally bot %d parked for the match (spawn %.0f %.0f %.0f)\n", id, pos[0], pos[1], pos[2]); fflush(stderr); }
    }
    if (sv.parked[id]) {
        if (!allybot && sv.phase == 0 && sv.active < sv.cap) {   /* released: back where it was parked */
            sv.parked[id] = 0; sv.active++; sv.nparked--;
            br_teleport(c, ent, sv.park[id], (float *)(uintptr_t)(ps + 0x2cc));
            for (int j = 0; j < 3; j++) *(float *)(uintptr_t)(ps + 0x4c + 4 * j) = 0;
            static int n = 0; if (n++ < 200) { fprintf(stderr, "[surv] bot %d released at %.0f %.0f %.0f\n", id, sv.park[id][0], sv.park[id][1], sv.park[id][2]); fflush(stderr); }
            return;
        }
        float p[3] = { sv.park[id][0], sv.park[id][1], sv.park[id][2] - 6000.f };
        br_teleport(c, ent, p, (float *)(uintptr_t)(ps + 0x2cc));
        for (int j = 0; j < 3; j++) *(float *)(uintptr_t)(ps + 0x4c + 4 * j) = 0;
        return;
    }
    if (sv.phase != 0 || sv.active > sv.cap) {   /* park it */
        sv.parked[id] = 1; sv.active--; sv.nparked++;
        for (int j = 0; j < 3; j++) sv.park[id][j] = pos[j];
        static int n = 0; if (n++ < 200) { fprintf(stderr, "[surv] bot %d parked from %.0f %.0f %.0f\n", id, pos[0], pos[1], pos[2]); fflush(stderr); }
    }
}
/* damage hook: 1 = drop the hit */
static int sv_damage(Ctx *c) {
    uint64_t targ = c->x[0], att = c->x[2];
    if (!sv_is_client(targ)) return 0;
    int tid = *(int16_t *)(uintptr_t)targ, tteam = sv_ent_team(targ);
    int aid = sv_is_client(att) ? *(int16_t *)(uintptr_t)att : -1, ateam = aid >= 0 ? sv_ent_team(att) : 0;
    int thuman = sv.human_team && tteam == sv.human_team, ahuman = aid >= 0 && sv.human_team && ateam == sv.human_team;
    if (tid < 64 && sv.parked[tid]) return 1;
    if (aid >= 0 && aid < 64 && sv.parked[aid]) return 1;
    if (aid >= sv.humans && ahuman) return 1;   /* an ally bot (held parked anyway) */
    if (sv.phase != 0 && aid >= 0 && thuman != ahuman) return 1;   /* rest between waves: no fighting */
    int32_t dmg = (int32_t)c->x[5];
    if (thuman && aid >= 0 && !ahuman) dmg = (int32_t)((int64_t)dmg * sv.mul_pl / 100);
    else if (!thuman && ahuman) { dmg = (int32_t)((int64_t)dmg * sv.mul_bot / 100); sv.last_att[tid] = aid; sv.last_t[tid] = br_now(); }
    else return 0;
    if (dmg < 1) dmg = 1;
    c->x[5] = (c->x[5] & ~0xffffffffull) | (uint32_t)dmg;
    return 0;
}
/* [svtime] server timing (2026-12-11, "Warzone feels like high ping with bots"): the per-client hook 0x40789c0 runs on the
 * server thread inside each server frame; a new level time = a new frame. Every 30 s (with [debug] svtime != 0, default on
 * in dev builds) one line: frames, server speed (level ms per real ms), how far frames were late against real time (spread of
 * real - level time in the window), the longest gap between two frames and how many gaps were over 75 ms. A gap of
 * 100+ ms means the client got no snapshot for that long: felt as lag / rubber-banding. */
static double sv_cpu_ms(void) {   /* CPU time of the calling (server) thread */
#ifdef _WIN32
    FILETIME a, b, k, u; if (!GetThreadTimes(GetCurrentThread(), &a, &b, &k, &u)) return 0;
    return (double)(((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 1e4;
#else
    struct timespec ts; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts); return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
#endif
}
static double sv_wall_ms(void) { struct timespec ts; timespec_get(&ts, TIME_UTC); return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6; }
static void sv_timing(void) {
    static int on = -1, last = -1, lt0, nfr, nlate, nlog; static double w0, wlast, wwin, lagmin, lagmax, gapmax, cpu0; static int gh[7], sh[4];
    if (on < 0) { extern const char *rt_setting(const char *, const char *, const char *); const char *v = rt_setting("debug", "svtime", WZM_DEV ? "1" : "0"); on = v && atoi(v) != 0; }
    if (!on) return;
    int lt = br_now(); if (lt == last) return;
    double w = sv_wall_ms();
    if (last < 0 || lt < last || lt - last > 5000) { last = lt; lt0 = lt; w0 = w; wlast = w; wwin = w; lagmin = 1e9; lagmax = -1e9; gapmax = 0; nfr = 0; nlate = 0; cpu0 = sv_cpu_ms(); return; }
    double gap = w - wlast, lag = (w - w0) - (double)(lt - lt0);
    if (gap > gapmax) gapmax = gap; if (gap > 75.0) nlate++;
    gh[gap < 30 ? 0 : gap < 45 ? 1 : gap < 60 ? 2 : gap < 75 ? 3 : gap < 100 ? 4 : gap < 150 ? 5 : 6]++;
    { int st = lt - last; sh[st <= 34 ? 0 : st <= 50 ? 1 : st <= 100 ? 2 : 3]++; }
    if (lag < lagmin) lagmin = lag; if (lag > lagmax) lagmax = lag;
    nfr++; last = lt; wlast = w;
    if (w - wwin >= 30000.0) {
        double sp = (double)(lt - lt0) / (w - w0) * 100.0, cpu = sv_cpu_ms(), busy = (cpu - cpu0) / (w - wwin) * 100.0; cpu0 = cpu;
        if (nlog++ < 400) { fprintf(stderr, "[svtime] last 30 s: %d frames, server speed %.0f%%, frames late by up to %.0f ms (spread), longest gap %.0f ms, gaps over 75 ms %d; gaps ms <30/45/60/75/100/150/more %d/%d/%d/%d/%d/%d/%d; level steps <=34/50/100/more %d/%d/%d/%d\n",
            nfr, sp, lagmax - lagmin, gapmax, nlate, gh[0], gh[1], gh[2], gh[3], gh[4], gh[5], gh[6], sh[0], sh[1], sh[2], sh[3]); (void)busy; fflush(stderr); }
        lt0 = lt; w0 = w; wwin = w; lagmin = 1e9; lagmax = -1e9; gapmax = 0; nfr = 0; nlate = 0; memset(gh, 0, sizeof gh); memset(sh, 0, sizeof sh);
    }
}
int lab_br_hook(Ctx *c, uint64_t off) {
    if (sv.on) {   /* [survival] */
        if (off == 0x40a4a90) { if (c->x[0] && sv_damage(c)) { c->x[0] = 0; return 1; } }
        else if (off == 0x40789c0) { BrSave s0; br_save(c, &s0); sv_client(c, s0.x[0]); br_load(c, &s0); }
    }
    if (off == 0x40a4a90) {   /* damage(victim, ?, attacker ent, ...): drop hits on a downed player by clients 1..63 */
        if (!br_enabled() || !c->x[0] || !c->x[2]) return 0;
        uint16_t att = BR_RDU16(c->x[2]); if (att < 1 || att >= BR_MAXC) return 0;
        uint64_t vc = BR_RD64(c->x[0] + 0x168); if (!vc) return 0;
        if (!*(uint8_t *)(uintptr_t)(vc + 0x8824)) return 0;
        /* only a human victim: a downed BOT whose finishing hits were dropped lay there for good with full health
         * (the "bots with infinite health", 2026-12-06; downed = ps+0x8824, also ps+0x866c bit 3 / ent+0xc bit 4) */
        { int vid = *(int16_t *)(uintptr_t)c->x[0]; if (vid >= 0 && vid < brd_maxc() && brd_is_bot(vid)) return 0; }
        static int n = 0; if (n++ < 8) { fprintf(stderr, "[lab] br: hit on a downed player by client %u dropped\n", att); fflush(stderr); }
        c->x[0] = 0; return 1;
    }
    if (off == 0x40789c0) sv_timing();   /* [svtime] */
    if (!br_cfg[0]) return 0;
    BrSave s; br_save(c, &s);
    if (off == 0x40789c0) { br_place(c, s.x[0]); br_load(c, &s); return 0; }
    if (off == 0x4070928) { if (brdd_on()) { brdd_run(c); br_load(c, &s); } br_arm(c, (int)(int32_t)s.x[0]); br_load(c, &s); br_upgrade(c, (int)(int32_t)s.x[0]); br_load(c, &s); return 0; }
    if (off == 0x4070b64) { uint64_t nc = br_command(c, s.x[0], s.x[1]); br_load(c, &s); if (nc) c->x[1] = nc; return 0; }
    br_load(c, &s); return 0;
}

static void lab_create_match(Ctx *c, const char *map, int squad) {
    snprintf(sv.map, sizeof sv.map, "%s", map);   /* [survival] buy-station table key */
    { extern void rt_set_cur_map(const char *); rt_set_cur_map(map); }   /* device tier: Verdansk keeps the game's own (rt.c 0x2a340a4) */
    uint64_t saved[32]; memcpy(saved, c->x, sizeof saved);
    lab_call(c, 0x20e5690, 0, 0, 0, 0);
    uint64_t flags = lab_call(c, 0x145c3ac, 0, 0, 0, 0) & 0xffffffffu;
    uint64_t p1 = *(volatile uint64_t *)(uintptr_t)IMG(0x5658b98), p2 = p1 ? *(volatile uint64_t *)(uintptr_t)p1 : 0;
    int32_t max_players = p2 ? *(volatile int32_t *)(uintptr_t)(p2 + 0x28) : 18;
    uint64_t party = lab_call(c, 0x118ca08, 0, 0, 0, 0);
    if (!party) { fprintf(stderr, "[lab] create match: no party object, not created\n"); memcpy(c->x, saved, sizeof saved); return; }
    lab_call(c, 0x119e908, party, 0, 1, 0);
    lab_call6(c, 0x145c9f0, party, 0, 0, flags, (uint64_t)(uint32_t)max_players, 0);
    fprintf(stderr, "[lab] local match lobby created: map %s, squad %d, max players %d, flags %#llx\n", map, squad, max_players, (unsigned long long)flags);
    lab_br_reset(map, squad, max_players);
    fflush(stderr);
    memcpy(c->x, saved, sizeof saved);
}

/* Handle the one-line result the injected Lua returns each tick: log transitions, act on match creation.
 * ("equipment-save:" goes to the equipment store above.) */
/* Frontend session state [0xba14c08]. The frame loop (0x1447348 / 0x144914c / 0x144c160 via 0x1f6d9ac / 0x1f6d8ac)
 * restarts the frontend 3D scene whenever it is not 5 (or 6); online the UI scripts move it to 5 after sign-in
 * through 0x111ee0c ("enter frontend session": setter 0x1f6d9fc -> 0x1f6d320(5), 0x20a9a78, an event post). Offline nothing does,
 * so the scene looped 1 -> 2 -> 5 -> 1, registering a new stream each time, until the 14-slot stream table was
 * full (DEV ERROR 7215, fatal). Call that routine once the scene has started. WZM_SESSION_FIX=0 off. */
static void lab_session_fix(Ctx *c) {
    static int on = -1, done = 0, tries = 0;
    if (on < 0) { const char *e = getenv("WZM_SESSION_FIX"); on = !(e && !strcmp(e, "0")); }
    if (!on || done) return;
    int sess = *(volatile int32_t *)(uintptr_t)IMG(0xba14c08), scene = *(volatile int32_t *)(uintptr_t)IMG(0xba11cb8);
    if (sess == 5 || sess == 6) { done = 1; return; }
    if (scene < 1) return;
    uint64_t saved[32]; memcpy(saved, c->x, sizeof saved);
    lab_call(c, 0x1f6d9fc, 0, 0, 0, 0);   /* the setter only: 0x111ee0c also posts a synchronous event (0x144224c) that
                                           * waits for the main loop, which deadlocked here inside the Lua tick */
    memcpy(c->x, saved, sizeof saved);
    int now = *(volatile int32_t *)(uintptr_t)IMG(0xba14c08);
    fprintf(stderr, "[lab] frontend session %d -> %d (entered offline; scene state %d)\n", sess, now, scene); fflush(stderr);
    if (now == 5 || now == 6 || ++tries >= 5) done = 1;
}

/* ---- Equipment persistence (what the Lab script's labSaveEquipment / labSavedEquipmentLua do, lab_script.js L5-37) ----
 * defaultLua tracks the profile writes of loadouts, weapons (Gunsmith), operators and customization and hands them over
 * as "equipment-save:[{"group":..,"mode":..,"path":[..],"value":..},..]". Each record is kept by its group / mode / path
 * (a newer value replaces the older one and moves to the end), saved to wzm_equipment.json next to wzm_settings.ini
 * (written to .tmp, then swapped in; the previous file stays as .bak), and given back to every new UI Lua state as
 * ProjectWZMSavedEquipment = {records} in front of defaultLua, which applies them in order at start-up
 * ("persistence-probe:restored=N"). WZM_EQUIP_SAVE=0 off. */
#define EQ_FILE "wzm_equipment.json"
#define EQ_MAX  50000
typedef struct { char *key, *obj; } EqRec;
static EqRec *eq_recs; static int eq_n, eq_cap, eq_loaded, eq_dirty_src = 1;
static char *eq_src;                       /* restore prefix + defaultLua */
typedef struct { char *p; size_t n, cap; } EqBuf;
static void eqb_put(EqBuf *b, const char *s, size_t n) {
    if (b->n + n + 1 > b->cap) { size_t c = b->cap ? b->cap : 4096; while (c < b->n + n + 1) c *= 2; b->p = realloc(b->p, c); b->cap = c; }
    memcpy(b->p + b->n, s, n); b->n += n; b->p[b->n] = 0;
}
static void eqb_str(EqBuf *b, const char *s) { eqb_put(b, s, strlen(s)); }
static int eq_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("WZM_EQUIP_SAVE"); on = !(e && !strcmp(e, "0")); } return on; }
/* one JSON string (s points at the opening quote) -> a Lua string literal; returns the position after the closing quote */
static const char *eq_jstr(const char *s, const char *end, EqBuf *b) {
    eqb_str(b, "\"");
    for (s++; s < end && *s != '"'; s++) {
        unsigned cp; char tmp[8];
        if (*s == '\\' && s + 1 < end) {
            s++;
            switch (*s) {
            case 'n': cp = '\n'; break; case 't': cp = '\t'; break; case 'r': cp = '\r'; break;
            case 'b': cp = '\b'; break; case 'f': cp = '\f'; break;
            case 'u': { cp = 0; for (int i = 1; i <= 4 && s + i < end; i++) { char h = s[i]; cp = cp * 16 + (unsigned)(h >= 'a' ? h - 'a' + 10 : h >= 'A' ? h - 'A' + 10 : h - '0'); } s += 4; break; }
            default: cp = (unsigned char)*s; break;   /* \" \\ \/ */
            }
        } else cp = (unsigned char)*s;
        unsigned char u[4]; int k = 0;
        if (cp < 0x80 || (unsigned char)*s >= 0x80) u[k++] = (unsigned char)cp;   /* raw UTF-8 bytes pass through */
        else if (cp < 0x800) { u[k++] = (unsigned char)(0xc0 | cp >> 6); u[k++] = (unsigned char)(0x80 | (cp & 63)); }
        else { u[k++] = (unsigned char)(0xe0 | cp >> 12); u[k++] = (unsigned char)(0x80 | ((cp >> 6) & 63)); u[k++] = (unsigned char)(0x80 | (cp & 63)); }
        for (int i = 0; i < k; i++) {
            unsigned char ch = u[i];
            if (ch == '"' || ch == '\\') { tmp[0] = '\\'; tmp[1] = (char)ch; eqb_put(b, tmp, 2); }
            else if (ch < 32 || ch == 127) { snprintf(tmp, sizeof tmp, "\\%03u", ch); eqb_str(b, tmp); }
            else eqb_put(b, (const char *)&ch, 1);
        }
    }
    eqb_str(b, "\"");
    return s < end ? s + 1 : end;
}
/* one JSON value (objects / arrays / strings / numbers / true / false / null) -> a Lua table constructor expression */
static int eq_json_lua(const char *s, size_t n, EqBuf *b) {
    const char *end = s + n; char st[40]; int d = 0, key = 0;
    while (s < end) {
        char ch = *s;
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == ':') { s++; continue; }
        if (ch == '{' || ch == '[') { if (d >= 39) return -1; st[d++] = ch; key = ch == '{'; eqb_str(b, "{"); s++; continue; }
        if (ch == '}' || ch == ']') { if (d > 0) d--; key = 0; eqb_str(b, "}"); s++; continue; }
        if (ch == ',') { eqb_str(b, ","); key = d > 0 && st[d - 1] == '{'; s++; continue; }
        if (ch == '"') {
            if (key) { eqb_str(b, "["); s = eq_jstr(s, end, b); eqb_str(b, "]="); key = 0; }
            else s = eq_jstr(s, end, b);
            continue;
        }
        if (!strncmp(s, "null", 4)) { eqb_str(b, "nil"); s += 4; continue; }
        if (!strncmp(s, "true", 4)) { eqb_str(b, "true"); s += 4; continue; }
        if (!strncmp(s, "false", 5)) { eqb_str(b, "false"); s += 5; continue; }
        if ((ch >= '0' && ch <= '9') || ch == '-') { const char *t = s; while (t < end && strchr("0123456789+-.eE", *t)) t++; eqb_put(b, s, (size_t)(t - s)); s = t; continue; }
        return -1;
    }
    return 0;
}
/* add / replace one record object; 1 = changed */
static int eq_put(const char *obj, size_t n) {
    if (n < 12 || strncmp(obj, "{\"group\":", 9) || obj[n - 1] != '}') return 0;
    char *o = malloc(n + 1); memcpy(o, obj, n); o[n] = 0;
    char *v = strstr(o, ",\"value\":"); if (!v) { free(o); return 0; }
    size_t kn = (size_t)(v - o); char *k = malloc(kn + 1); memcpy(k, o, kn); k[kn] = 0;
    for (int i = 0; i < eq_n; i++) if (!strcmp(eq_recs[i].key, k)) {
        if (!strcmp(eq_recs[i].obj, o)) { free(o); free(k); return 0; }
        free(eq_recs[i].key); free(eq_recs[i].obj);
        memmove(eq_recs + i, eq_recs + i + 1, (size_t)(eq_n - i - 1) * sizeof *eq_recs); eq_n--;
        break;
    }
    if (eq_n >= EQ_MAX) { free(o); free(k); return 0; }
    if (eq_n == eq_cap) { eq_cap = eq_cap ? eq_cap * 2 : 256; eq_recs = realloc(eq_recs, (size_t)eq_cap * sizeof *eq_recs); }
    eq_recs[eq_n].key = k; eq_recs[eq_n].obj = o; eq_n++;
    return 1;
}
/* every top-level object of a JSON array; returns how many changed */
static int eq_put_all(const char *s, size_t n) {
    int d = 0, str = 0, changed = 0; const char *start = NULL;
    for (size_t i = 0; i < n; i++) {
        char ch = s[i];
        if (str) { if (ch == '\\') i++; else if (ch == '"') str = 0; continue; }
        if (ch == '"') str = 1;
        else if (ch == '{' || ch == '[') { if (ch == '{' && d == 1) start = s + i; d++; }
        else if (ch == '}' || ch == ']') { d--; if (ch == '}' && d == 1 && start) { changed += eq_put(start, (size_t)(s + i + 1 - start)); start = NULL; } }
    }
    return changed;
}
static void eq_load(void) {
    if (eq_loaded) return;
    eq_loaded = 1;
    const char *names[2] = { EQ_FILE, EQ_FILE ".bak" };
    for (int t = 0; t < 2 && eq_n == 0; t++) {
        FILE *f = fopen(names[t], "rb"); if (!f) continue;
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        char *s = malloc((size_t)(n > 0 ? n : 0) + 1); size_t got = n > 0 ? fread(s, 1, (size_t)n, f) : 0; s[got] = 0; fclose(f);
        eq_put_all(s, got); free(s);
        fprintf(stderr, "[lab] equipment store: %d fields from %s\n", eq_n, names[t]); fflush(stderr);
    }
}
static void eq_save(void) {
    EqBuf b = {0};
    eqb_str(&b, "[");
    for (int i = 0; i < eq_n; i++) { if (i) eqb_str(&b, ",\n"); eqb_str(&b, eq_recs[i].obj); }
    eqb_str(&b, "]\n");
    FILE *f = fopen(EQ_FILE ".tmp", "wb"); int ok = 0;
    if (f) { ok = fwrite(b.p, 1, b.n, f) == b.n; ok = (fclose(f) == 0) && ok; }
    if (ok) { remove(EQ_FILE ".bak"); rename(EQ_FILE, EQ_FILE ".bak"); ok = rename(EQ_FILE ".tmp", EQ_FILE) == 0; }
    if (!ok) { fprintf(stderr, "[lab] equipment save FAILED (%s)\n", EQ_FILE); fflush(stderr); }
    free(b.p);
}
/* [nktown] 1 while the match being started is Nuketown: the start line names Hardhat with Lab locale 201. rt.c (zone open)
 * then loads mp_mgl_nuketown.ff in place of mp_mgl_hardhat.ff, and the map counts as a converted one. */
volatile int lab_nk_live;
#if WZM_OLDMAPS
/* [oldmap] maps converted from 2.11.3 (not in the 3.10 manifest): offered in the Multiplayer map list only when their zone
 * is installed in files/zone. defaultLua appends the ones named in ProjectWZMOldMapsFound to ProjectWZMMPMaps. */
static const char *oldmaps_prefix(void) {
    static char buf[512]; static int done;
    if (done) return buf;
    done = 1;
    static const char *refs[] = { "mp_mgl_catedral", "mp_mgl_luxury", "mp_scrapyard_mobile", "mp_mgl_shipment_iw9", "mp_shoothouse2_mobile" };
    extern const char *rt_host_path(const char *g, char *out, size_t n);
    size_t o = (size_t)snprintf(buf, sizeof buf, "rawset(_G,\"ProjectWZMOldMapsFound\",{");
    int n = 0;
    for (size_t i = 0; i < sizeof refs / sizeof *refs; i++) {
        char g[256], hp[2048]; int ok = 1;
        static const char *parts[] = { "%s.ff", "srv_%s.ff", "%s.xpak" };
        for (int k = 0; k < 3 && ok; k++) {
            char nm[96]; snprintf(nm, sizeof nm, parts[k], refs[i]);
            snprintf(g, sizeof g, "/storage/emulated/0/Android/data/com.activision.callofduty.wzm310x/files/zone/%s", nm);
            rt_host_path(g, hp, sizeof hp);
            FILE *f = fopen(hp, "rb"); if (f) fclose(f); else ok = 0;
        }
        if (ok && o + 40 < sizeof buf) { o += (size_t)snprintf(buf + o, sizeof buf - o, "%s\"%s\"", n ? "," : "", refs[i]); n++; }
    }
    {   /* [nktown] Nuketown (4.0.0 zone converted onto Hardhat, development): one zone file + a stream pack that the game
         * opens next to Hardhat's own streams. It is started as Hardhat with Lab locale 201 (see lab_nk_live). */
        static const char *nk[] = { "mp_mgl_nuketown.ff", "ww_mp_mgl_hardhat.xpak", "ww_mp_mgl_hardhat-00000.xsub" }; int ok = 1;
        for (int k = 0; k < 3 && ok; k++) { char g[256], hp[2048];
            snprintf(g, sizeof g, "/storage/emulated/0/Android/data/com.activision.callofduty.wzm310x/files/zone/%s", nk[k]);
            rt_host_path(g, hp, sizeof hp); FILE *f = fopen(hp, "rb"); if (f) fclose(f); else ok = 0; }
        if (ok && o + 40 < sizeof buf) { o += (size_t)snprintf(buf + o, sizeof buf - o, "%s\"mp_mgl_nuketown\"", n ? "," : ""); n++; }
    }
    snprintf(buf + o, sizeof buf - o, "})\n");
    fprintf(stderr, "[oldmap] %d converted map(s) installed for the Multiplayer list\n", n); fflush(stderr);
    return buf;
}
#endif /* WZM_OLDMAPS */
/* the source handed to loadstring: the restore table (if anything is saved) in front of defaultLua */
static const char *eq_source(void) {
#if WZM_OLDMAPS
    if (!eq_on()) {
        static char *src;
        if (!src) { const char *pre = oldmaps_prefix(); size_t a = strlen(pre), l = strlen((const char *)lab_default_lua);
                    src = malloc(a + l + 1); if (!src) return (const char *)lab_default_lua; memcpy(src, pre, a); memcpy(src + a, lab_default_lua, l + 1); }
        return src;
    }
#else
    if (!eq_on()) return (const char *)lab_default_lua;
#endif /* WZM_OLDMAPS */
    eq_load();
    if (eq_dirty_src || !eq_src) {
        EqBuf b = {0};
#if WZM_OLDMAPS
        eqb_str(&b, oldmaps_prefix());
#endif /* WZM_OLDMAPS */
        if (eq_n > 0) {
            eqb_str(&b, "if not rawget(_G,\"ProjectWZMSavedEquipment\") then rawset(_G,\"ProjectWZMSavedEquipment\",{");
            for (int i = 0; i < eq_n; i++) {
                size_t mark = b.n;
                if (eq_json_lua(eq_recs[i].obj, strlen(eq_recs[i].obj), &b) != 0) { b.n = mark; b.p[mark] = 0; continue; }
                eqb_str(&b, ",");
            }
            eqb_str(&b, "}) end\n");
        }
        eqb_str(&b, (const char *)lab_default_lua);
        free(eq_src); eq_src = b.p; eq_dirty_src = 0;
    }
    return eq_src;
}
static void eq_from_lua(const char *json) {
    if (!eq_on()) return;
    eq_load();
    int changed = eq_put_all(json, strlen(json));
    if (changed) {
        eq_save(); eq_dirty_src = 1;
        fprintf(stderr, "[lab] equipment saved: %d change(s), %d fields\n", changed, eq_n); fflush(stderr);
    }
}

static void lab_dispatch(Ctx *c, const char *result) {
    lab_session_fix(c);
    static char last[256] = {0};
    if (strncmp(last, result, sizeof last - 1) != 0) {
        snprintf(last, sizeof last, "%s", result);
        fprintf(stderr, "[lab] %s\n", result);
        fflush(stderr);
    }
    static const char eqp[] = "equipment-save:";
    if (!strncmp(result, eqp, sizeof eqp - 1)) eq_from_lua(result + sizeof eqp - 1);
    static const char pfx[] = "local-create-match-lobby:";
    if (!strncmp(result, pfx, sizeof pfx - 1)) {
        char map[64] = ""; int squad = 2; const char *m = result + sizeof pfx - 1, *colon = strchr(m, ':');
        size_t n = colon ? (size_t)(colon - m) : strlen(m); if (n >= sizeof map) n = sizeof map - 1;
        memcpy(map, m, n); map[n] = 0; if (colon) squad = atoi(colon + 1);
        { const char *c2 = colon ? strchr(colon + 1, ':') : NULL; extern int brd_diff; brd_diff = c2 ? atoi(c2 + 1) : 4;   /* BR bot difficulty 0..4 */
          const char *c3 = c2 ? strchr(c2 + 1, ':') : NULL; hb_real_parse(c3 ? c3 + 1 : NULL);   /* [realistic] */
          { char ra[32] = ""; if (c3 && ((c3[1] >= 'a' && c3[1] <= 'z') || (c3[1] >= 'A' && c3[1] <= 'Z'))) {   /* [rumble] BR line map:squad:diff:area */
                int k = 0; for (const char *q = c3 + 1; *q && *q != ':' && k < 31; q++) ra[k++] = *q; ra[k] = 0; }
            extern void rt_rumble_set(const char *); rt_rumble_set(ra[0] ? ra : NULL); brd_rumble = ra[0] != 0; } }
        { extern void rt_infil_map(const char *); rt_infil_map(map); }   /* [infil] Verdansk: the plane */
        { int nc = 0; const char *q5 = NULL; for (const char *q = m; *q; q++) if (*q == ':' && ++nc == 5) q5 = q + 1;   /* [locale] multiplayer lines:
           * map:squad:0:r1:r2[:locale] (BR: map:squad:diff) */
          int lid = q5 ? atoi(q5) : 0; poi_area_set(map, nc >= 4, lid);   /* [poispawn] Lab areas >= 100: the game's locale stays 0 */
          { extern volatile int lab_nk_live; int nk = nc >= 4 && lid == 201 && !strcmp(map, "mp_mgl_hardhat");   /* [nktown] */
            if (nk != lab_nk_live) { lab_nk_live = nk; fprintf(stderr, "[nktown] %s\n", nk ? "Nuketown start: the Hardhat map zone is replaced by mp_mgl_nuketown" : "stock Hardhat again"); fflush(stderr); } }
          extern void rt_locale_set(const char *, int, int); rt_locale_set(map, nc >= 4, lid >= 100 ? 0 : lid); }
        lab_create_match(c, map, squad);
    }
    /* Online (hosted lobby with guests): "local-play:lan-lobby-start:<members>[:<map>:<squad>:<diff>]" (BR only has the
     * map part). The match starts on the lobby we already host (no new local lobby), so only the BR setup that
     * lab_create_match does is run here: bot difficulty, squad placement / bot director state for the map. (2026-12-07) */
    static const char lps[] = "local-play:lan-lobby-start:";
    static char lps_last[160] = "";
    if (!strncmp(result, lps, sizeof lps - 1) && strcmp(lps_last, result)) {
        snprintf(lps_last, sizeof lps_last, "%s", result);
        const char *m = strchr(result + sizeof lps - 1, ':');
        if (m && !strncmp(m, ":mp", 3)) { hb_real_parse(m[3] == ':' ? m + 4 : NULL);   /* [realistic] online multiplayer start */
            const char *q = m[3] == ':' ? strchr(m + 4, ':') : NULL; q = q ? strchr(q + 1, ':') : NULL;   /* [locale] :mp:t1:t2:locale (the map: sv.map / lobby dvar) */
            { int lid = q ? atoi(q + 1) : 0; poi_area_set(q ? "mp_mgl_verdansk" : NULL, 1, lid);   /* [poispawn] */
            { extern volatile int lab_nk_live; lab_nk_live = 0; }   /* [nktown] hosted lobbies: stock Hardhat for everyone (guests have no way to know) */
            extern void rt_locale_set(const char *, int, int); rt_locale_set(q ? "mp_mgl_verdansk" : NULL, 1, lid >= 100 ? 0 : lid); }
            m = NULL; }
        else if (!m) hb_real_parse(NULL);
        if (m) {
            char map[64] = ""; int squad = 2, diff = 4; m++;
            const char *colon = strchr(m, ':'); size_t n = colon ? (size_t)(colon - m) : strlen(m); if (n >= sizeof map) n = sizeof map - 1;
            memcpy(map, m, n); map[n] = 0;
            if (colon) { squad = atoi(colon + 1); const char *c2 = strchr(colon + 1, ':'); if (c2) diff = atoi(c2 + 1); }
            snprintf(sv.map, sizeof sv.map, "%s", map);
            { extern void rt_set_cur_map(const char *); rt_set_cur_map(map); }
            { extern void rt_infil_map(const char *); rt_infil_map(map); }   /* [infil] Verdansk: the plane */
            { extern int brd_diff; brd_diff = diff; }
            uint64_t p1 = *(volatile uint64_t *)(uintptr_t)IMG(0x5658b98), p2 = p1 ? *(volatile uint64_t *)(uintptr_t)p1 : 0;
            int32_t max_players = p2 ? *(volatile int32_t *)(uintptr_t)(p2 + 0x28) : 18;
            fprintf(stderr, "[lab] online BR start: map %s, squad %d, bot difficulty %d, max players %d\n", map, squad, diff, max_players);
            /* Player limit: the hosted lobby was made by xstartlobby with the limit of that moment (16), and the bots are
             * lobby members too, so only ~14 bots fitted. The Lua set the limit dvar to bots + host (whole squads) just
             * before this line; raise the lobby's own limit to it with the game's setter 0x119a7e0(party, max) (what
             * 0x145cae4 calls when it creates a lobby: party+0x51ec0 = max, +0x51ec4 = its bit count). Only up. */
            uint64_t saved[32]; memcpy(saved, c->x, sizeof saved);
            uint64_t party = lab_call(c, 0x118ca08, 0, 0, 0, 0);
            if (party && max_players > 0 && max_players <= 100) {
                int32_t before = *(volatile int32_t *)(uintptr_t)(party + 0x51ec0);
                if (max_players > before) lab_call(c, 0x119a7e0, party, (uint64_t)(uint32_t)max_players, 0, 0);
                fprintf(stderr, "[lab] online lobby player limit %d -> %d\n", before, *(volatile int32_t *)(uintptr_t)(party + 0x51ec0));
            }
            memcpy(c->x, saved, sizeof saved);
            lab_br_reset(map, squad, max_players);
            fflush(stderr);
        }
    }
    if (!strncmp(result, "local-play:phase=", 17)) lps_last[0] = 0;   /* next start may repeat the same line */
}

/* Inject defaultLua into the live lua_State L, read the result, restore the stack (stack-neutral). */
/* (2026-12-07, stutter) The Lab script (saved equipment + defaultLua.lua, ~60 KB) used to be compiled again every 1.5 s
 * on the game's main thread: 10-50 ms each time in matches, a hitch every 1.5 s. Now it is compiled once per Lua state
 * and source version (wrapped as a function, kept in _G.__wzmInjFn with the source's hash in _G.__wzmInjKey); the
 * other injections only call it (a tiny chunk). Same code runs, same result. */
static uint32_t inj_hash(const char *s) { uint32_t h = 2166136261u; for (; *s; s++) { h ^= (uint8_t)*s; h *= 16777619u; } return h; }
static int lab_run_chunk(Ctx *c, uint64_t L, const char *src, char *out, size_t n);
static void lab_inject(Ctx *c, uint64_t L) {
    static const char loader[] = "loadstring";
    uint64_t top = lab_call(c, LUA_GETTOP, L, 0, 0, 0);
    lab_call(c, LUA_GETFIELD, L, (uint64_t)(int64_t)LUA_GLOBALSINDEX, (uint64_t)(uintptr_t)loader, 0);
    static int probe = -1; if (probe < 0) { const char *e = getenv("WZM_LAB_PROBE"); probe = (e && strcmp(e, "0")) ? 1 : 0; }
    const char *src = probe ? lab_probe_lua : eq_source();
    static char fast[200]; static char *wrapped; static uint32_t wkey; static long long nfull, nfast;
    int use_fast = 0;
    if (!probe) {
        /* the saved-equipment part (guarded by "if not rawget(_G,'ProjectWZMSavedEquipment')") only acts once per Lua
         * state: run it only while that global is missing, so an equipment save does not force a recompile */
        const char *dl = (const char *)lab_default_lua;
        size_t tot = strlen(src), dlen = strlen(dl);
        if (tot > dlen && !strcmp(src + tot - dlen, dl)) {
            char have[16];
            if (lab_run_chunk(c, L, "return tostring(rawget(_G,'ProjectWZMSavedEquipment')~=nil)", have, sizeof have) == 0 && strcmp(have, "true")) {
                char *eqp = malloc(tot - dlen + 1);
                if (eqp) { memcpy(eqp, src, tot - dlen); eqp[tot - dlen] = 0; char er[256]; int es = lab_run_chunk(c, L, eqp, er, sizeof er); free(eqp);
                           fprintf(stderr, "[lab] saved equipment applied (%zu bytes)%s%s\n", tot - dlen, es ? ": ERROR " : "", es ? er : ""); fflush(stderr); }
            }
        }
        if (!wrapped) {   /* defaultLua is constant: wrap it once */
            uint32_t k = inj_hash(dl); size_t need = dlen + 200;
            wrapped = malloc(need);
            if (wrapped) snprintf(wrapped, need, "rawset(_G,'__wzmInjFn',function(...) %s\nend) rawset(_G,'__wzmInjKey',%u) return __wzmInjFn(...)", dl, k);
            wkey = k;
        }
        if (wrapped) {
            snprintf(fast, sizeof fast, "local f=rawget(_G,'__wzmInjFn') if f and rawget(_G,'__wzmInjKey')==%u then return f() end return '\001miss'", wkey);
            use_fast = 1;
        }
    }
    if (use_fast) {   /* try the compiled one first */
        lab_call(c, LUA_PUSHSTRING, L, (uint64_t)(uintptr_t)fast, 0, 0);
        uint64_t st0 = lab_call(c, LUA_PCALL, L, 1, 1, 0);
        if ((int)st0 == 0) st0 = lab_call(c, LUA_PCALL, L, 0, 1, 0);
        uint64_t rp0 = lab_call(c, LUA_TOLSTRING, L, (uint64_t)(int64_t)(-1), 0, 0);
        const char *r0 = rp0 ? (const char *)HP(rp0) : NULL;
        if ((int)st0 == 0 && !(r0 && r0[0] == 1 && !strcmp(r0, "\001miss"))) {
            nfast++;
            if (r0) lab_dispatch(c, r0);
            lab_call(c, LUA_SETTOP, L, top, 0, 0);
            return;
        }
        if ((int)st0 != 0) { static int n0; if (n0++ < 10) { fprintf(stderr, "[lab] lua error (cached Lab script): %s\n", r0 ? r0 : "(no message)"); fflush(stderr); } }
        lab_call(c, LUA_SETTOP, L, top, 0, 0);
        lab_call(c, LUA_GETFIELD, L, (uint64_t)(int64_t)LUA_GLOBALSINDEX, (uint64_t)(uintptr_t)loader, 0);
        src = wrapped;
        if (nfull++ < 20) { fprintf(stderr, "[lab] Lab script compiled (%zu bytes; %lld calls of the compiled one since the last compile)\n", strlen(wrapped), nfast); fflush(stderr); }
    }
    lab_call(c, LUA_PUSHSTRING, L, (uint64_t)(uintptr_t)src, 0, 0);
    uint64_t status = lab_call(c, LUA_PCALL, L, 1, 1, 0);           /* loadstring(src) -> chunk */
    if ((int)status == 0)
        status = lab_call(c, LUA_PCALL, L, 0, 1, 0);               /* chunk() -> result */
    uint64_t rp = lab_call(c, LUA_TOLSTRING, L, (uint64_t)(int64_t)(-1), 0, 0);
    if ((int)status == 0) {
        if (rp) lab_dispatch(c, (const char *)HP(rp));
    } else {
        static int n = 0;
        if (n++ < 20) { fprintf(stderr, "[lab] lua error: %s\n", rp ? (const char *)HP(rp) : "(no message)"); fflush(stderr); }
    }
    lab_call(c, LUA_SETTOP, L, top, 0, 0);
}


/* ---- ADVANCED GRAPHICS menu (recomp_lab/wzmGraphics.lua, runtime/gfx_settings.c) ----
 * About 5 times a second: once the menu's Lua table (ProjectWZMGfx) exists only a small call is compiled,
 * "return ProjectWZMGfx.tick(<current values>, <F10 pressed>)"; otherwise the whole script runs with those two values
 * as locals. The result holds "set:key=value" lines (handed to rt_gfx_command) and "log:..." lines. */
static int lab_run_chunk(Ctx *c, uint64_t L, const char *src, char *out, size_t n) {   /* stack-neutral; 0 = ok */
    static const char loader[] = "loadstring";
    uint64_t top = lab_call(c, LUA_GETTOP, L, 0, 0, 0);
    lab_call(c, LUA_GETFIELD, L, (uint64_t)(int64_t)LUA_GLOBALSINDEX, (uint64_t)(uintptr_t)loader, 0);
    lab_call(c, LUA_PUSHSTRING, L, (uint64_t)(uintptr_t)src, 0, 0);
    uint64_t status = lab_call(c, LUA_PCALL, L, 1, 1, 0);
    if ((int)status == 0) status = lab_call(c, LUA_PCALL, L, 0, 1, 0);
    uint64_t rp = lab_call(c, LUA_TOLSTRING, L, (uint64_t)(int64_t)(-1), 0, 0);
    snprintf(out, n, "%s", rp ? (const char *)HP(rp) : "");
    lab_call(c, LUA_SETTOP, L, top, 0, 0);
    return (int)status;
}
/* Live Lua console for development (WZM_LUA_EXEC=1): when wzm_exec.lua appears next to wzm.exe it is run once in the
 * frontend Lua state and its result (tostring of the first return value, or the error) goes to wzm_exec_out.txt. */
#if WZM_DEV
static void lab_exec_file(Ctx *c, uint64_t L) {
    static int on = -1; if (on < 0) { const char *e = getenv("WZM_LUA_EXEC"); on = e && !strcmp(e, "1"); }
    if (!on) return;
    FILE *f = fopen("wzm_exec.lua", "rb"); if (!f) return;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *src = malloc((size_t)(n > 0 ? n : 0) + 1); size_t got = n > 0 ? fread(src, 1, (size_t)n, f) : 0; src[got] = 0; fclose(f);
    remove("wzm_exec.lua");
    static const char loader[] = "loadstring";
    uint64_t top = lab_call(c, LUA_GETTOP, L, 0, 0, 0);
    lab_call(c, LUA_GETFIELD, L, (uint64_t)(int64_t)LUA_GLOBALSINDEX, (uint64_t)(uintptr_t)loader, 0);
    lab_call(c, LUA_PUSHSTRING, L, (uint64_t)(uintptr_t)src, 0, 0);
    uint64_t status = lab_call(c, LUA_PCALL, L, 1, 1, 0);
    if ((int)status == 0) status = lab_call(c, LUA_PCALL, L, 0, 1, 0);
    size_t len = 0;
    uint64_t rp = lab_call(c, LUA_TOLSTRING, L, (uint64_t)(int64_t)(-1), (uint64_t)(uintptr_t)&len, 0);
    FILE *o = fopen("wzm_exec_out.tmp", "wb");
    if (o) {
        if ((int)status != 0) fputs("ERROR: ", o);
        if (rp) fwrite(HP(rp), 1, len, o); else fputs("(no string result)", o);
        fclose(o); remove("wzm_exec_out.txt"); rename("wzm_exec_out.tmp", "wzm_exec_out.txt");
    }
    lab_call(c, LUA_SETTOP, L, top, 0, 0);
    fprintf(stderr, "[gfx] wzm_exec.lua ran (%ld bytes): status %d, %zu bytes out\n", n, (int)status, len); fflush(stderr);
    free(src);
}
#else
static void lab_exec_file(Ctx *c, uint64_t L) { (void)c; (void)L; }
#endif
/* ---- LAN play (System Link), driven by the LAN PLAY page of wzmGraphics.lua. The game's own LAN code is intact but its
 * server browser menu (MPSystemLinkMenu) is missing from the mobile build, so the page calls the browser's natives:
 *   search: what the browser's refresh does (0x17a7760): clear the list, then broadcast "getinfo" to UDP ports
 *           26016..26025 (0x14c6b14(controller, {0, 0, port 26016, count 10})); hosts answer "inforesponse".
 *   list:   found hosts at [[0x5657880]+0x75c] (count, 0xf45f04), info string per entry (0xf45f6c(index, out, size)).
 *   join:   what the browser's join does (0x17a797c): copy the entry's host record (0xf45f1c(index, out)), leave a
 *           party we are in (0x1244370 / 0x12443c0 / 0x12445cc), then join the host's party (0x14c76f8(controller, rec)).
 * The host's party then takes us into its match when it starts. */
#define LAN_COUNT   0xf45f04
#define LAN_INFO    0xf45f6c
#define LAN_ENTRY   0xf45f1c
#define LAN_CLEAR   0xf464e0
#define LAN_RESET   0xf45d64
#define LAN_SEARCH  0x14c6b14
#define LAN_JOIN    0x14c76f8
#define LAN_MAX     12
static char lan_info[LAN_MAX][320]; static int lan_n = 0, lan_gen = 0;
volatile int rt_lan_poll_want = 0;   /* set while the LAN PLAY page is open: the found-games list is read each tick */
/* ---- [side] keep our lobby slot on the side picked on the main menu (SPECGRU = team 2 / KORTAC = team 1) ----
 * Player report 2026-12-07 (RC40, ROG Ally): SPECGRU picked, spawned on KORTAC. The Lua's party_requestTeam is not
 * enough: in the local lobby phase the game puts slot 0's team back to 0 a few times a second (a periodic copy from the
 * second party 0x5d38d68), and the match then balances the host onto the team with fewer players. Same fix as Android
 * (wzm_android.js sideKeep, 2026-12-05): every frame on the main thread (entry of 0x209f6f0 from 0x1449cec), while
 * wzmGraphics.lua G.sideKeepTick says so (front end, we host, slot 0 is us, a team mode: "set:side_keep=1|2", refreshed
 * every second; dropped after 15 s without a refresh), the party's own setter 0x1246bf0(party, slot 0, team) runs on
 * both parties that are active (+0x51ec9), hold our player in slot 0 (member id at +0x2100 = the lobby party's) and have
 * team 0, 1 or 2 there (+0x22e0) different from the side's. WZM_SIDE_KEEP=0 turns it off. */
static volatile int side_keep_want;
static volatile uint64_t side_keep_at;
static int side_keep_sets, side_keep_logged_want = -1;
void lab_side_keep_set(int w) {
    if (w != 1 && w != 2) w = 0;
    if (w != side_keep_want || w != side_keep_logged_want) {
        if (!w && side_keep_sets) fprintf(stderr, "[side] keep off (lobby team set %d time(s) since the last change)\n", side_keep_sets);
        else if (w) fprintf(stderr, "[side] keep our lobby slot on team %d (%s)\n", w, w == 1 ? "KORTAC" : "SPECGRU");
        fflush(stderr);
        side_keep_logged_want = w; side_keep_sets = 0;
    }
    side_keep_want = w; side_keep_at = lab_now_ms();
}
void lab_side_keep_frame(Ctx *c) {
    static int on = -1; if (on < 0) { const char *e = getenv("WZM_SIDE_KEEP"); on = !(e && !strcmp(e, "0")); }
    int w = side_keep_want;
    if (!on || (w != 1 && w != 2)) return;
    if (lab_now_ms() - side_keep_at > 15000) { side_keep_want = 0; fprintf(stderr, "[side] keep dropped (no refresh for 15 s; lobby team set %d time(s))\n", side_keep_sets); fflush(stderr); side_keep_sets = 0; side_keep_logged_want = 0; return; }
    static const uint64_t parts[2] = { 0x5da2db8, 0x5d38d68 };
    uint64_t me = ld64(IMG(0x5da2db8) + 0x2100);
    int need = 0, team[2] = {0, 0};
    for (int i = 0; i < 2; i++) {
        uint64_t P = IMG(parts[i]);
        if (!*(volatile uint8_t *)HP(P + 0x51ec9) || ld64(P + 0x2100) != me) continue;
        int t = (int)(int32_t)ld32(P + 0x22e0); team[i] = t;
        if (t != w && (t == 0 || t == 1 || t == 2)) need |= 1 << i;
    }
    if (!need) return;
    static __thread Ctx *sv; if (!sv) { sv = malloc(sizeof *sv); if (!sv) return; }
    *sv = *c;
    for (int i = 0; i < 2; i++) if (need & (1 << i)) {
        uint64_t P = IMG(parts[i]);
        uint64_t ret = lab_call(c, 0x1246bf0, P, 0, (uint64_t)w, 0);
        side_keep_sets++;
        static int nlog = 0; static int lastkey[2] = { -1, -1 };
        int key = team[i] * 4 + w;
        if (key != lastkey[i] && nlog < 60) { nlog++; lastkey[i] = key;
            fprintf(stderr, "[side] party %llx slot 0 team %d -> %d (ret %llu, now %d, sets %d)\n", (unsigned long long)parts[i], team[i], w,
                    (unsigned long long)(ret & 0xff), (int)(int32_t)ld32(P + 0x22e0), side_keep_sets); fflush(stderr); }
    }
    *c = *sv;
}

static void lab_lan_cmd(Ctx *c, const char *cmd) {
    if (!strcmp(cmd, "search") || !strcmp(cmd, "lobby_poll")) {   /* lobby_poll: [lobby] a guest asks the host for its settings (quiet) */
        lab_call(c, LAN_CLEAR, (uint64_t)-1, 1, 0, 0);
        lab_call(c, LAN_RESET, 0, 0, 0, 0);
        static uint32_t params[6]; memset(params, 0, sizeof params); params[4] = 26016; params[5] = 10;
        lab_call(c, LAN_SEARCH, 0, (uint64_t)params, 0, 0);
        if (cmd[0] == 'l') return;
        /* the game's list is empty now: so is ours, with a new generation, so wzmGraphics.lua G.laTick never joins from the
         * list of an earlier search (join by IP after the host restarted its lobby took an empty record, error 41) */
        lan_n = 0; memset(lan_info, 0, sizeof lan_info); lan_gen++;
        fprintf(stderr, "[lan] search: getinfo broadcast to UDP 26016..26025\n"); fflush(stderr);
    } else if (!strcmp(cmd, "lobby_leave")) {   /* [lobby] LEAVE LOBBY of a guest: leave the host's lobby party the way the game's own
         * leave command (handler 0x20ee400) does: lobby party 0x118ca08() = img+0x5da2db8, active (+0x51ec9) and not its host
         * (+0x51ec8) -> member ref = 0x118ee8c(party, controller 0), reason = 0x2893508(&err, &0, 0x17), then 0x12467d0 =
         * 0x1246174(party, &ref, show_error 0, &err). The host is told (its member list drops us), ours is a fresh solo one. */
        uint64_t P = IMG(0x5da2db8);
        uint8_t act = *(uint8_t *)HP(P + 0x51ec9), host = *(uint8_t *)HP(P + 0x51ec8);
        if (act && !host) {
            static uint64_t ref[2], err[8], z;
            ref[0] = lab_call(c, 0x118ee8c, P, 0, 0, 0); ref[1] = 0; memset(err, 0, sizeof err); z = 0;
            lab_call(c, 0x2893508, (uint64_t)err, (uint64_t)&z, 0x17, 0);
            lab_call(c, 0x1246174, P, (uint64_t)ref, 0, (uint64_t)err);
            fprintf(stderr, "[lobby] left the host's lobby (party now active %d, members %u)\n", *(uint8_t *)HP(P + 0x51ec9), *(uint32_t *)HP(P + 0x20200));
        } else fprintf(stderr, "[lobby] leave: not a guest in a lobby (active %d, host %d)\n", act, host);
        fflush(stderr);
    } else if (!strncmp(cmd, "lobby_kick=", 11)) {   /* [kick] (2026-12-10) the lobby host removes a player: lan:lobby_kick=<slot>:<xuid>
         * (wzmGraphics.lua: KICK on ONLINE, MAX PLAYERS). The game's own party kick 0x1457d00(party, slot, &reason), as its
         * kick-by-id 0x17ad564 calls it: lobby party 0x118ca08() = img+0x5da2db8, active (+0x51ec9) and ours (+0x51ec8);
         * the member's id at +slot*0x240+0x22f8 must give the same slot back (0x119561c) and match the id from the Lua
         * (a double there: compared with a small tolerance); reason = 0x2893380(&err, &0x7fb884c72fcb9707, 0x13). The host
         * sends ipa_kick_player to the member (0x1247994) and drops it from both parties; the guest gets the game's drop. */
        int slot = -1; double want = 0; sscanf(cmd + 11, "%d:%lf", &slot, &want);
        uint64_t P = IMG(0x5da2db8);
        uint8_t act = *(uint8_t *)HP(P + 0x51ec9), host = *(uint8_t *)HP(P + 0x51ec8);
        uint64_t x = (slot >= 1 && slot < 18) ? ld64(P + (uint64_t)slot * 0x240 + 0x22f8) : 0;
        int s2 = x ? (int)(int32_t)lab_call(c, 0x119561c, P, x, 0, 0) : -1;
        double d = (double)x - want; if (d < 0) d = -d;
        int same = want <= 0 || d <= want * 1e-12 + 1.0;
        unsigned before = *(uint32_t *)HP(P + 0x20200);
        if (act && host && x && s2 == slot && same) {
            static uint64_t err[8], h; memset(err, 0, sizeof err); h = 0x7fb884c72fcb9707ull;
            lab_call(c, 0x2893380, (uint64_t)err, (uint64_t)&h, 0x13, 0);
            lab_call(c, 0x1457d00, P, (uint64_t)slot, (uint64_t)err, 0);
            fprintf(stderr, "[lobby] kicked slot %d (id %llx): members %u -> %u\n", slot, (unsigned long long)x, before, *(uint32_t *)HP(P + 0x20200));
        } else fprintf(stderr, "[lobby] kick slot %d refused (active %d, host %d, id %llx, slot of id %d, id matches %d)\n", slot, act, host, (unsigned long long)x, s2, same);
        fflush(stderr);
    } else if (!strncmp(cmd, "lobby_", 6)) {   /* [lobby] host settings for the guests / Lua note (lab_lobby_cmd, below) */
        extern void lab_lobby_cmd_x(const char *); lab_lobby_cmd_x(cmd);
    } else if (!strncmp(cmd, "online=", 7)) {   /* ONLINE: internet players may be answered (shims_io.c) */
        extern volatile int rt_net_online; rt_net_online = atoi(cmd + 7) != 0;
        fprintf(stderr, "[lan] online play %s\n", rt_net_online ? "on" : "off"); fflush(stderr);
    } else if (!strncmp(cmd, "p2p_peer=", 9)) {   /* online (virtual LAN, wzmnet.c), phase 1: a player's real address to call */
        extern void wzmnet_add_peer(const char *); wzmnet_add_peer(cmd + 9);
    } else if (!strncmp(cmd, "net_", 4)) {   /* internet server browser (wzmnet.c): net_host=, net_join=, net_cancel, net_p2p= */
        extern void wzmnet_cmd(const char *); wzmnet_cmd(cmd);
    } else if (!strncmp(cmd, "ip=", 3)) {   /* JOIN BY IP: the next searches also ask that address (shims_io.c imp_sendto) */
        extern volatile uint32_t rt_lan_direct_ip;
        extern int rt_setting_set(const char *, const char *, const char *); extern int rt_settings_save(void);
        unsigned a, b, cc, d; char tail = 0;
        if (sscanf(cmd + 3, "%u.%u.%u.%u%c", &a, &b, &cc, &d, &tail) == 4 && a < 256 && b < 256 && cc < 256 && d < 256) {
            rt_lan_direct_ip = (a << 24) | (b << 16) | (cc << 8) | d;
            char t[24]; snprintf(t, sizeof t, "%u.%u.%u.%u", a, b, cc, d);
            rt_setting_set("lan", "last_ip", t); rt_settings_save();
            fprintf(stderr, "[lan] join by ip: %s\n", t);
        } else { rt_lan_direct_ip = 0; fprintf(stderr, "[lan] join by ip: off ('%s')\n", cmd + 3); }
        fflush(stderr);
    } else if (!strncmp(cmd, "join=", 5)) {
        int i = atoi(cmd + 5);
        static unsigned char rec[0x400]; memset(rec, 0, sizeof rec);
        if (!(lab_call(c, LAN_ENTRY, (uint64_t)i, (uint64_t)rec, 0, 0) & 1)) { fprintf(stderr, "[lan] join %d: no such entry\n", i); fflush(stderr); return; }
        { char hx[0x54 * 3 + 64]; int o = 0; for (int k = 0; k < 0x54; k++) o += snprintf(hx + o, sizeof hx - o, "%02x%s", rec[k], (k & 3) == 3 ? " " : "");
          fprintf(stderr, "[lan] join %d host record: %s name '%.40s'\n", i, hx, (const char *)rec + 0x54); fflush(stderr); }
        { int z = 1; for (int k = 0; k < 0x54 && z; k++) if (rec[k]) z = 0;
          if (z) { fprintf(stderr, "[lan] join %d: empty host record (the list was cleared by a new search): not joined\n", i); fflush(stderr); return; } }
        uint64_t me = lab_call(c, 0x1196d68, 0, 0, 0, 0);
        uint64_t party = *(uint64_t *)HP(IMG(0x5658320));
        if (lab_call(c, 0x1244370, party, me, 0, 0) & 1) {
            if (lab_call(c, 0x12443c0, party, (uint64_t)rec, 0, 0) & 1) { fprintf(stderr, "[lan] join %d: already in that party\n", i); fflush(stderr); return; }
            static uint64_t tmp[4], v; memset(tmp, 0, sizeof tmp); v = *(uint64_t *)HP(IMG(0x567b5c8));
            lab_call(c, 0x2893508, (uint64_t)tmp, (uint64_t)&v, 0x1e, 0);
            lab_call(c, 0x12445cc, party, (uint64_t)tmp, 0, 0);
        }
        lab_call(c, LAN_JOIN, 0, (uint64_t)rec, 0, 0);
        fprintf(stderr, "[lan] join %d: %s\n", i, i >= 0 && i < lan_n ? lan_info[i] : "?"); fflush(stderr);
    }
}
static void lab_lan_poll(Ctx *c) {
    int n = (int)lab_call(c, LAN_COUNT, 0, 0, 0, 0); if (n < 0) n = 0; if (n > LAN_MAX) n = LAN_MAX;
    static char buf[0x400]; int changed = n != lan_n;
    for (int i = 0; i < n; i++) {
        buf[0] = 0; lab_call(c, LAN_INFO, (uint64_t)i, (uint64_t)buf, sizeof buf, 0);
        char t[320]; size_t k = 0;
        for (const char *p = buf; *p && k + 2 < sizeof t; p++) { unsigned char ch = (unsigned char)*p; t[k++] = (ch == '\'' || ch < 32 || ch > 126) ? ' ' : ch == '\\' ? '|' : ch == '|' ? '/' : (char)ch; }
        t[k] = 0;
        if (strcmp(t, lan_info[i])) { changed = 1; snprintf(lan_info[i], sizeof lan_info[i], "%s", t); }
    }
    if (changed) { lan_gen++; static int nl = 0; if (nl++ < 50) { fprintf(stderr, "[lan] %d game(s) found%s%s\n", n, n ? ": " : "", n ? lan_info[0] : ""); fflush(stderr); } }
    lan_n = n;
}
/* appends lan_gen=..,lan_list={'..',..}, before the closing brace of the cfg table */
static void lab_lan_cfg(char *cfg, size_t cap) {
    size_t l = strlen(cfg); if (!l || cfg[l - 1] != '}') return;
    extern const char *rt_setting(const char *, const char *, const char *);   /* the launcher's player name, for the PC main menu */
    const char *pn = rt_setting("game", "player_name", ""); char q[64]; size_t k = 0;
    for (; pn && *pn && k + 1 < sizeof q; pn++) if ((unsigned char)*pn >= 32 && *pn != '\'' && *pn != '\\') q[k++] = *pn;
    q[k] = 0;
    extern const char *rt_lan_my_ip(void);
    char last[24]; size_t j = 0;   /* LAN GAME: this PC's address (HOST) and the address typed last time (JOIN BY IP) */
    for (const char *p = rt_setting("lan", "last_ip", ""); p && *p && j + 1 < sizeof last; p++) if ((*p >= '0' && *p <= '9') || *p == '.') last[j++] = *p;
    last[j] = 0;
    l--; int o = snprintf(cfg + l, cap - l, "%splayer_name='%s',lan_my_ip='%s',lan_last_ip='%s',lan_gen=%d,lan_list={", (l > 1 && cfg[l - 1] != '{' && cfg[l - 1] != ',') ? "," : "", q, rt_lan_my_ip(), last, lan_gen);
    if (o < 0 || (size_t)o >= cap - l) { cfg[l] = '}'; return; }
    l += (size_t)o;
    for (int i = 0; i < lan_n; i++) { o = snprintf(cfg + l, cap - l, "'%s',", lan_info[i]); if (o < 0 || (size_t)o >= cap - l - 3) break; l += (size_t)o; }
    /* internet server browser (wzmnet.c): net_p2p, net_games, net_join, ... */
    { extern void wzmnet_cfg(char *, size_t); static char net[4096]; wzmnet_cfg(net, sizeof net);
      if (net[0] && strlen(net) + 5 < cap - l) { o = snprintf(cfg + l, cap - l, "},%s}", net); if (o > 0 && (size_t)o < cap - l) return; } }
    snprintf(cfg + l, cap - l, "}}");
}
/* ---- [lobby] (2026-12-05, wzmGraphics.lua G.lobby*): the lobby host's match settings for its guests, and a note of the Lua
 * kept across Lua resets. Channel = the game's own LAN answer: the host appends \wzm\<settings> to the text of its
 * "inforesponse" (getinfo handler 0x14c6670 -> NET_OutOfBandPrint 0x24491cc(sock, adr, text)); a guest in a lobby
 * searches every ~2 s (lan:search) and its inforesponse handler 0x14c6de4 reads the info string (its first
 * Info_ValueForKey 0x13c6444(info, "rejected" 0x4dd356)). Hooks: tools/hooks.txt 24491cc + 13c6444, rt.c rt_fn_hook.
 * The same on Android (tools/android/wzm_android.js [lobby]), so PC and phone hosts / guests mix, on the LAN path and
 * over internet play (the search goes through the virtual LAN there). Lua -> native: lan:lobby_set=<payload> ('' = off),
 * lan:lobby_mem=<note>. Native -> Lua: cfg lobby_infos={'<age s>|<hostname>|<payload>',..}, lobby_mem='<note>'. */
#define LOBBY_MAX 6
static char lobby_set[400], lobby_mem[300];
static volatile int lobby_hosting;   /* [lobbykeep] lan:lobby_hosting (wzmGraphics.lua G.lanHost / G.lanStop) */
static volatile int lobby_drops = 0, lobby_drop_why = 0;   /* party left with an error / lobby error (rt.c hooks): count, last reason */
void lab_lobby_drop(int kind, int reason) {
    lobby_drop_why = kind * 1000 + (reason & 0x3ff); __atomic_add_fetch(&lobby_drops, 1, __ATOMIC_SEQ_CST);
    fprintf(stderr, "[lobby] dropped from the party (kind %d, reason %d)\n", kind, reason); fflush(stderr);
}
static struct { char host[48]; char pay[400]; uint64_t at; } lobby_inf[LOBBY_MAX];
static volatile int lobby_lk = 0;
static void lobby_lock(void) { while (__atomic_exchange_n(&lobby_lk, 1, __ATOMIC_ACQUIRE)) { } }
static void lobby_unlock(void) { __atomic_store_n(&lobby_lk, 0, __ATOMIC_RELEASE); }
static void lobby_clean(char *d, size_t cap, const char *p, size_t n) {   /* printable ASCII, no quote / backslash */
    size_t k = 0;
    for (size_t i = 0; i < n && p[i] && k + 1 < cap; i++) { unsigned char ch = (unsigned char)p[i]; d[k++] = (ch < 32 || ch > 126 || ch == '\'' || ch == '\\' || ch == '"') ? ' ' : (char)ch; }
    d[k] = 0;
}
void lab_lobby_cmd_x(const char *cmd) {
    if (!strncmp(cmd, "lobby_set=", 10)) {
        char t[sizeof lobby_set]; lobby_clean(t, sizeof t, cmd + 10, strlen(cmd + 10));
        lobby_lock(); int ch = strcmp(t, lobby_set) != 0; if (ch) snprintf(lobby_set, sizeof lobby_set, "%s", t); lobby_unlock();
        static int nl = 0; if (ch && nl++ < 200) { fprintf(stderr, "[lobby] host settings %s%s\n", t[0] ? "for the guests: " : "off", t); fflush(stderr); }
    } else if (!strncmp(cmd, "lobby_mem=", 10)) {
        lobby_lock(); lobby_clean(lobby_mem, sizeof lobby_mem, cmd + 10, strlen(cmd + 10)); lobby_unlock();
    } else if (!strncmp(cmd, "lobby_hosting=", 14)) {   /* [lobbykeep] "we host": kept across the Lua state of each match */
        int h = cmd[14] == '1';
        if (h != lobby_hosting) { fprintf(stderr, "[lobby] hosting %s\n", h ? "on" : "off"); fflush(stderr); }
        lobby_hosting = h;
    } else if (!strncmp(cmd, "lobby_guest_stats=", 18)) {
        /* [gueststats] (2026-12-10) a guest keeps its own operator, skins and loadouts in the host's match. The stats source
         * (0x1ffdcc0: per-controller override at [img+0xbacf760 + c*16 + 0x180] flag / +0x184 value, else onlinegame 1 ->
         * 0 online, else systemlink & 1) went to 0 = the online profile when joining, never loaded offline: no player data
         * in the match, and the host's server got the defaults. As a guest: override = 1 (offline) for controller 0. */
        extern uint64_t rt_img_base; int on = cmd[18] == '1'; static int mine;
        if (rt_img_base) {
            volatile uint8_t *f = (volatile uint8_t *)(uintptr_t)(rt_img_base + 0xbacf760 + 0x180);
            volatile int32_t *v = (volatile int32_t *)(uintptr_t)(rt_img_base + 0xbacf760 + 0x184);
            if (on) { *v = 1; *f = 1; mine = 1; } else if (mine) { *f = 0; mine = 0; }
            fprintf(stderr, "[lobby] stats source: %s\n", on ? "offline profile kept (guest)" : "normal"); fflush(stderr);
        }
    }
}
/* rt_fn_hook 0x24491cc: NET_OutOfBandPrint(sock w0, adr x1, text x2): the host's inforesponse gets \wzm\<settings> */
int lab_lobby_oob_hook(Ctx *c) {
    const char *t = (const char *)HP(c->x[2]);
    if (!t || strncmp(t, "inforesponse\n", 13)) return 0;
    char p[sizeof lobby_set]; lobby_lock(); memcpy(p, lobby_set, sizeof p); lobby_unlock();
    if (!p[0]) return 0;
    static __thread char buf[2048];
    size_t n = strlen(t), m = strlen(p);
    static int nl = 0;
    if (n + m + 8 > 1000) { if (nl++ < 5) { fprintf(stderr, "[lobby] inforesponse too long for the settings (%zu + %zu)\n", n, m); fflush(stderr); } return 0; }
    memcpy(buf, t, n); memcpy(buf + n, "\\wzm\\", 5); memcpy(buf + n + 5, p, m + 1);
    c->x[2] = (uint64_t)(uintptr_t)buf;
    if (nl++ < 20) { fprintf(stderr, "[lobby] inforesponse with the host settings (%zu bytes)\n", n + m + 5); fflush(stderr); }
    return 0;
}
static const char *lobby_val(const char *info, const char *key, size_t *len) {   /* Info string "\k\v\k\v": value of key */
    size_t kl = strlen(key);
    for (const char *p = info; (p = strchr(p, '\\')) != NULL; ) {
        p++; const char *e = strchr(p, '\\'); if (!e) return NULL;
        if ((size_t)(e - p) == kl && !strncmp(p, key, kl)) { const char *v = e + 1, *ve = strchr(v, '\\'); *len = ve ? (size_t)(ve - v) : strlen(v); return v; }
        p = strchr(e + 1, '\\'); if (!p) return NULL;
    }
    return NULL;
}
/* rt_fn_hook 0x13c6444: Info_ValueForKey(info x0, key x1); key "rejected" (0x4dd356) = the client's inforesponse handler */
int lab_lobby_info_hook(Ctx *c) {
    if (c->x[1] != IMG(0x4dd356) || !c->x[0]) return 0;
    const char *info = (const char *)HP(c->x[0]);
    size_t pl = 0, hl = 0; const char *pv = lobby_val(info, "wzm", &pl);
    if (!pv || !pl) return 0;
    const char *hv = lobby_val(info, "hostname", &hl);
    char host[48], pay[400]; lobby_clean(host, sizeof host, hv ? hv : "", hv ? hl : 0); lobby_clean(pay, sizeof pay, pv, pl);
    uint64_t now = lab_now_ms(); int slot = -1, old = 0;
    lobby_lock();
    for (int i = 0; i < LOBBY_MAX; i++) if (!strcmp(lobby_inf[i].host, host)) { slot = i; break; }
    if (slot < 0) { for (int i = 1; i < LOBBY_MAX; i++) if (lobby_inf[i].at < lobby_inf[old].at) old = i; slot = old; }   /* else the oldest (or an empty) slot */
    int ch = strcmp(lobby_inf[slot].pay, pay) != 0;
    snprintf(lobby_inf[slot].host, sizeof lobby_inf[slot].host, "%s", host); snprintf(lobby_inf[slot].pay, sizeof lobby_inf[slot].pay, "%s", pay); lobby_inf[slot].at = now;
    lobby_unlock();
    static int nl = 0; if (ch && nl++ < 200) { fprintf(stderr, "[lobby] host settings from '%s': %s\n", host, pay); fflush(stderr); }
    return 0;
}
/* appends lobby_infos={..},lobby_mem='..' before the closing brace of the cfg table */
static void lab_lobby_cfg(char *cfg, size_t cap) {
    size_t l = strlen(cfg); if (!l || cfg[l - 1] != '}') return;
    l--;
    uint64_t now = lab_now_ms();
    lobby_lock();
    int lp = -1, pp = -1, lh = -1;   /* lobby party active / the private party (*[img+0x5657960] + 8) active: LEAVE LOBBY / STOP HOSTING */
    { uint64_t P = IMG(0x5da2db8); lp = *(uint8_t *)HP(P + 0x51ec9); lh = *(uint8_t *)HP(P + 0x51ec8);
      uint64_t q = *(uint64_t *)HP(IMG(0x5657960)); if (q) pp = *(uint8_t *)HP(q + 8 + 0x51ec9); }
    int o = snprintf(cfg + l, cap - l, "%slobby_drops=%d,lobby_drop_why=%d,lobby_act=%d,lobby_priv=%d,lobby_host=%d,lobby_hosting=%d,lobby_mem='%s',lobby_infos={", (l > 1 && cfg[l - 1] != '{' && cfg[l - 1] != ',') ? "," : "",
                     lobby_drops, lobby_drop_why, lp, pp, lh, lobby_hosting, lobby_mem);
    if (o < 0 || (size_t)o >= cap - l - 4) { lobby_unlock(); cfg[l] = '}'; cfg[l + 1] = 0; return; }
    l += (size_t)o;
    for (int i = 0; i < LOBBY_MAX; i++) if (lobby_inf[i].at && now - lobby_inf[i].at < 60000) {
        o = snprintf(cfg + l, cap - l, "'%u|%s|%s',", (unsigned)((now - lobby_inf[i].at) / 1000), lobby_inf[i].host, lobby_inf[i].pay);
        if (o < 0 || (size_t)o >= cap - l - 4) break; l += (size_t)o;
    }
    lobby_unlock();
    snprintf(cfg + l, cap - l, "}}");
}
#if WZM_OLDMAPS
/* [nktown] Nuketown is Hardhat with another map zone, and the game loads a map's zones as soon as the map is picked in
 * the lobby (the lobby map dvar 3ef237da69bb64ef6), long before the start line. So the pick is watched here, on the main
 * thread every 200 ms, in the front end only: when the Lab's selected map changes between NUKETOWN and anything else,
 * lab_nk_live follows and the lobby map is cleared and set again 0.8 s later, which makes the game load the map's zones
 * afresh (tested 2026-12-13: an empty or unknown name and then the map again -> a second "[zone] load"). */
static void lab_nk_tick(Ctx *c, uint64_t L) {
    static int have = -1; if (have < 0) have = strstr(oldmaps_prefix(), "\"mp_mgl_nuketown\"") != NULL;
    if (!have) return;
    static int phase; static uint64_t t_back; char res[128];
    static const char setmap[] =
        "local l=rawget(_G,'ProjectWZMLocalCustomization') local r=rawget(_G,'ProjectWZMRealMap') "
        "local v=(l and r) and (r(l.selectedMap)) or nil if type(v)~='string' then return 'none' end "
        "for k,f in pairs(Dvar) do if tostring(k):find('e3cb005036e0c0f',1,true) then f('#x3ef237da69bb64ef6',v) end end return v";
    if (phase == 1) {
        if (lab_now_ms() < t_back) return;
        phase = 0; res[0] = 0; lab_run_chunk(c, L, setmap, res, sizeof res);
        fprintf(stderr, "[nktown] lobby map set again: %s\n", res); fflush(stderr); return;
    }
    static const char q[] =
        "local l=rawget(_G,'ProjectWZMLocalCustomization') local m=rawget(_G,'ProjectWZMMatchStart') local g=rawget(_G,'CONDITIONS') "
        "if not l or type(l.selectedMap)~='string' or not m or m.phase~='idle' or not g or not g.InGame or g.InGame() then return '-' end "
        "return l.selectedMap";
    res[0] = 0;
    if (lab_run_chunk(c, L, q, res, sizeof res) != 0 || !res[0] || res[0] == '-') return;
    int want = !strcmp(res, "mp_mgl_nuketown");
    if (want == lab_nk_live) return;
    lab_nk_live = want;
    lab_run_chunk(c, L, "for k,f in pairs(Dvar) do if tostring(k):find('e3cb005036e0c0f',1,true) then f('#x3ef237da69bb64ef6','') end end return 'cleared'", res, sizeof res);
    phase = 1; t_back = lab_now_ms() + 800;
    fprintf(stderr, "[nktown] map pick: %s; lobby map cleared for a fresh load\n", want ? "Nuketown (the Hardhat map zone will be mp_mgl_nuketown)" : "not Nuketown (stock Hardhat zone)"); fflush(stderr);
}
#endif /* WZM_OLDMAPS */
static void lab_gfx_tick(Ctx *c, uint64_t L) {
    br_circle_tick(c);   /* BR bot director: the safe circle */
    lab_exec_file(c, L);
    extern int rt_gfx_cfg_lua(char *, size_t); extern void rt_gfx_command(const char *); extern volatile int rt_gfx_toggle_request;
    static int on = -1; if (on < 0) { const char *e = getenv("WZM_GFX_MENU"); on = !(e && !strcmp(e, "0")); }
    if (!on) return;
    char cfg[16384]; rt_gfx_cfg_lua(cfg, sizeof cfg);
    { static int lan_poll = 0; if (lan_poll) lab_lan_poll(c); lab_lan_cfg(cfg, sizeof cfg); lab_surv_cfg(cfg, sizeof cfg);   /* [survival] */
      lab_lobby_cfg(cfg, sizeof cfg);   /* [lobby] */
      extern volatile int rt_lan_poll_want; lan_poll = rt_lan_poll_want; }
    int toggle = __atomic_exchange_n(&rt_gfx_toggle_request, 0, __ATOMIC_SEQ_CST) ? 1 : 0;
    static char *src; static size_t cap;
    size_t need = wzm_gfx_lua_len + sizeof cfg + 128;
    if (cap < need) { free(src); src = malloc(need); cap = need; }
    static char res[32768];
    static int probe = -1; if (probe < 0) { const char *e = getenv("WZM_GFX_PROBE"); probe = e && !strcmp(e, "1"); }
    snprintf(src, cap, "local G=rawget(_G,'ProjectWZMGfx') if not G or G.v~=2 then return '\001reload' end return G.tick(%s,%d,%d)", cfg, toggle, probe);
    struct timespec gt0, gt1; clock_gettime(CLOCK_MONOTONIC, &gt0);
    int st = lab_run_chunk(c, L, src, res, sizeof res);
    clock_gettime(CLOCK_MONOTONIC, &gt1);
    {   /* [hitch] the menu Lua's tick runs on the game's main thread every 200 ms: a slow one is a visible hitch */
        double ms = (gt1.tv_sec - gt0.tv_sec) * 1e3 + (gt1.tv_nsec - gt0.tv_nsec) / 1e6;
        static int nslow; static double sum, mx; static long long n; static time_t last;
        n++; sum += ms; if (ms > mx) mx = ms;
        if (ms >= 8 && nslow < 400) { nslow++; fprintf(stderr, "[gfxtick] %.1f ms (chunk %zu bytes)\n", ms, strlen(src)); fflush(stderr); }
        time_t now = time(NULL); if (!last) last = now;
        if (now - last >= 60) { fprintf(stderr, "[gfxtick] last 60 s: %lld ticks, avg %.2f ms, max %.1f ms\n", n, n ? sum / n : 0, mx); fflush(stderr); n = 0; sum = mx = 0; last = now; }
    }
    if (st == 0 && !strcmp(res, "\001reload")) {
        /* [survival] a new Lua state: wzmSurvival.lua, then wzmShop.lua (if built in), before wzmGraphics.lua. The
         * native side is switched off: only the new state's Lua switches it on again (a Survival match) */
        sv_off("new lua state");
        { extern void rt_kbm_command(const char *, const char *); rt_kbm_command("touch_block", "0"); }   /* the shop of the old state is gone */
        static const char *const surv_src[2] = { (const char *)wzm_surv_lua, (const char *)wzm_shop_lua };
        for (int k = 0; k < 2; k++) if (surv_src[k][0]) {
            char sres[512]; int ss = lab_run_chunk(c, L, surv_src[k], sres, sizeof sres);
            fprintf(stderr, "[surv] %s loaded: %s%s\n", k ? "wzmShop.lua" : "wzmSurvival.lua", ss ? "ERROR " : "", sres); fflush(stderr);
        }
        snprintf(src, cap, "local WZM_CFG=%s local WZM_TOGGLE=%d local WZM_PROBE=%d %s", cfg, toggle, probe, (const char *)wzm_gfx_lua);
        st = lab_run_chunk(c, L, src, res, sizeof res);
    }
    if (st != 0) { static int n = 0; if (n++ < 20) { fprintf(stderr, "[gfx] menu lua error: %s\n", res); fflush(stderr); } return; }
    for (char *p = res; *p; ) {
        char *e = strchr(p, '\n'); if (e) *e = 0;
        if (!strncmp(p, "set:", 4)) rt_gfx_command(p + 4);
        else if (!strncmp(p, "lan:", 4)) { extern volatile int rt_lan_poll_want; if (!strcmp(p + 4, "poll=1")) rt_lan_poll_want = 1; else if (!strcmp(p + 4, "poll=0")) rt_lan_poll_want = 0; else lab_lan_cmd(c, p + 4); }
        else if (!strncmp(p, "surv:", 5)) surv_cmd(p + 5);   /* [survival] */
        else if (!strncmp(p, "log:", 4)) { fprintf(stderr, "[gfx] %s\n", p + 4); fflush(stderr);
            if (strstr(p, "menu=MainMenuMobile")) { extern void rt_prefetch_boot_done(void); rt_prefetch_boot_done(); } }
        else if (!strncmp(p, "dump:", 5)) {   /* WZM_GFX_PROBE=1: what the game's settings menus are made of */
            static FILE *pf; if (!pf) pf = fopen("gfx_probe.txt", "wb");
            if (pf) { fputs(p + 5, pf); fputc('\n', pf); fflush(pf); }
        }
        if (!e) break; p = e + 1;
    }
}

/* ---- Forced common/frontend zone load (offline port): the CDNi state machine never mounts the
 * non-on-disc scenarios (root, frontend), so nothing ever requests their zones. The shards are
 * installed into files/zone/ (output/WZM/install_zones.py); here we ask the engine's own
 * DB_LoadXAssets (0xfc37f0) to load them, the same call the CDNi driver uses for the bootstrap zones.
 * XZoneInfo = { const char *name; uint32 allocFlags; uint32 freeFlags; int32 0xffff } (0x18 bytes).
 * WZM_LAB_ZONES="name:hexflags,..." gives the list (1 = the default list); unset or 0 = off (the default). */
#define DB_LOADXASSETS    0xfc37f0    /* void DB_LoadXAssets(XZoneInfo *zones, uint count, int mode) */
#define DB_ZONE_STATUS    0xfc3e24    /* int  zone status by name (0..4) — diagnostic only */
typedef struct { uint64_t name; uint32_t alloc; uint32_t freef; int32_t tail; int32_t pad; } lab_xzone;
static char      lab_zone_names[16][64];
static lab_xzone lab_zones[16];
static int       lab_nzones = 0;

static void lab_zone_status(Ctx *c, const char *why) {
    char buf[512]; int o = 0;
    for (int i = 0; i < lab_nzones && o < (int)sizeof buf - 80; i++)
        o += snprintf(buf + o, sizeof buf - o, " %s=%d", lab_zone_names[i],
                      (int)lab_call(c, DB_ZONE_STATUS, (uint64_t)(uintptr_t)lab_zone_names[i], 0, 0, 0));
    fprintf(stderr, "[lab] zones(%s):%s\n", why, buf); fflush(stderr);
}

static void lab_force_zones(Ctx *c) {
    static int done = 0;
    if (done) return;
    done = 1;
    /* OFF unless WZM_LAB_ZONES names zones. With the content complete in shard_cache the game's own installer
     * (CDNi) reaches EnterFrontEnd and loads these zones itself; forcing them earlier deadlocks it: CDNi pauses the
     * shard FS for GarbageCollection / ExitInstallStage and waits for the Database thread, which is then stuck in
     * the forced load waiting for a paused read. Kept only as a diagnostic tool. */
    const char *spec = getenv("WZM_LAB_ZONES");
    if (!spec || !*spec || !strcmp(spec, "0")) return;
    if (!strcmp(spec, "1"))
        spec = "global:4,ingame:4,frontend_ui_boot:400000,frontend_ui:400000,mp_frontend_mgl:400000";
    const char *p = spec;
    while (*p && lab_nzones < 16) {
        const char *e = strchr(p, ','); size_t n = e ? (size_t)(e - p) : strlen(p);
        char item[96]; if (n >= sizeof item) n = sizeof item - 1; memcpy(item, p, n); item[n] = 0;
        char *colon = strchr(item, ':'); uint32_t fl = 4;
        if (colon) { *colon = 0; fl = (uint32_t)strtoul(colon + 1, NULL, 16); }
        if (item[0]) {
            snprintf(lab_zone_names[lab_nzones], 64, "%s", item);
            lab_zones[lab_nzones].name  = (uint64_t)(uintptr_t)lab_zone_names[lab_nzones];
            lab_zones[lab_nzones].alloc = fl; lab_zones[lab_nzones].freef = 0;
            lab_zones[lab_nzones].tail  = 0xffff; lab_zones[lab_nzones].pad = 0;
            lab_nzones++;
        }
        p = e ? e + 1 : p + n;
    }
    if (!lab_nzones) return;
    const char *m = getenv("WZM_LAB_ZONES_MODE");
    uint64_t mode = m ? strtoul(m, NULL, 0) : 2;
    lab_zone_status(c, "before");
    fprintf(stderr, "[lab] forcing %d zone(s) via DB_LoadXAssets (mode %llu):", lab_nzones, (unsigned long long)mode);
    for (int i = 0; i < lab_nzones; i++) fprintf(stderr, " %s/0x%x", lab_zone_names[i], lab_zones[i].alloc);
    fprintf(stderr, "\n"); fflush(stderr);
    lab_call(c, DB_LOADXASSETS, (uint64_t)(uintptr_t)lab_zones, (uint64_t)lab_nzones, mode, 0);
    fprintf(stderr, "[lab] DB_LoadXAssets returned\n"); fflush(stderr);
    lab_zone_status(c, "after");
}

/* rt_fn_hook(c, 0x47ded18): the lua_pcall post-hook. Returns 1 when we handled the call. */
int lab_lua_bridge(Ctx *c) {
    /* An engine error inside the real pcall below ("error drop", e.g. leaving a match) longjmps past this frame and
     * left lab_in_bridge set for good: the Lab handler, our menus (PC main menu, LAN PLAY, F10) and the dev console
     * then stopped until a restart. Our own nested pcalls finish within a frame, so a flag older than 2 s is stale. */
    if (lab_in_bridge && lab_now_ms() - lab_bridge_since > 2000) {
        lab_in_bridge = 0; fprintf(stderr, "[lab] Lua bridge re-armed (an engine error had left it busy)\n"); fflush(stderr);
    }
    if (lab_in_bridge) return 0;                       /* our own nested pcalls run the real function */
    static int on = -1;
    if (on < 0) { const char *e = getenv("WZM_LAB_OFFLINE"); on = !(e && !strcmp(e, "0")); }
    if (!on) return 0;

    uint64_t L = c->x[0];
    uint64_t globalL = ld64(IMG(LAB_GLOBAL_STATE));
    if (!globalL || L != globalL) return 0;            /* only the engine's global state */

    static uint64_t next_ms = 0, next_gfx = 0;
    uint64_t now = lab_now_ms();
    if (now < next_ms && now < next_gfx) return 0;      /* ~1.5 s between injections, 0.2 s for the graphics menu */

    lab_in_bridge = 1; lab_bridge_since = lab_now_ms();
    rt_call(c, IMG(LUA_PCALL));                          /* run the engine's real pcall first (onLeave) */
    uint64_t ret0 = c->x[0];
    if (now >= next_gfx) { lab_gfx_tick(c, L);
#if WZM_OLDMAPS
        lab_nk_tick(c, L);   /* [nktown] */
#endif
        next_gfx = lab_now_ms() + 200; }
    if (now < next_ms) { lab_in_bridge = 0; c->x[0] = ret0; return 1; }
    { struct timespec it0, it1; clock_gettime(CLOCK_MONOTONIC, &it0);
      lab_inject(c, L);
      clock_gettime(CLOCK_MONOTONIC, &it1);
      double ms = (it1.tv_sec - it0.tv_sec) * 1e3 + (it1.tv_nsec - it0.tv_nsec) / 1e6;
      static int nslow; if (ms >= 8 && nslow < 200) { nslow++; fprintf(stderr, "[gfxtick] Lab script injection %.1f ms\n", ms); fflush(stderr); } }
    lab_force_zones(c);
    if (getenv("WZM_SHARD_LOG")) {   /* async-read pool diagnostics (0x159b87c): free request objects, ring index, active workers, in-flight */
        static char lastd[160];
        char d[160];
        {   /* shard FS instance (0xc028bf8): 256 read slots of 0x48 at +0x8008 (state byte: 0 free, 1 busy, 2 submitted),
             * pause flags at +0xc80d/+0xc80e */
            uint64_t fsb = IMG(0xc028bf8); int st[4] = {0};
            for (int i = 0; i < 256; i++) { uint8_t v = *(volatile uint8_t *)HP(fsb + 0x8008 + i * 0x48); st[v < 3 ? v : 3]++; }
            static char lasts[128]; char sd[128];
            snprintf(sd, sizeof sd, "shardfs slots free=%d busy=%d submitted=%d other=%d pause=%d/%d", st[0], st[1], st[2], st[3],
                     *(volatile uint8_t *)HP(fsb + 0xc80d), *(volatile uint8_t *)HP(fsb + 0xc80e));
            if (strcmp(sd, lasts)) { strcpy(lasts, sd); fprintf(stderr, "[lab] %s\n", sd); fflush(stderr); }
        }
        snprintf(d, sizeof d, "aio state=%d free=%d ring=%d active=%d inflight=%d",
                 (int)*(int16_t *)HP(IMG(0x6c183b0)), (int)*(int16_t *)HP(IMG(0x6c16bb0 + 0x1800)),
                 (int)*(int16_t *)HP(IMG(0x6c183f0 + 0x810)), (int)*(int16_t *)HP(IMG(0x6c19748)),
                 (int)*(uint16_t *)HP(IMG(0x5688460)));
        if (strcmp(d, lastd)) { strcpy(lastd, d); fprintf(stderr, "[lab] %s\n", d); fflush(stderr); }
    }
    if (lab_nzones) {                                    /* log the forced zones' status whenever it changes */
        static int last[16]; static int init = 0; int changed = !init;
        for (int i = 0; i < lab_nzones; i++) {
            int st = (int)lab_call(c, DB_ZONE_STATUS, (uint64_t)(uintptr_t)lab_zone_names[i], 0, 0, 0);
            if (st != last[i]) { last[i] = st; changed = 1; }
        }
        init = 1;
        if (changed) lab_zone_status(c, "changed");
    }
    next_ms = lab_now_ms() + 1500;
    lab_in_bridge = 0;

    c->x[0] = ret0;                                     /* return the engine's own result */
    return 1;
}

/* ---- diagnostics: why a match does not start (party start 0x145ef18 asks 0x1f58c8c(map name) "is the map ready") ----
 * Logs each sub-check of 0x1f58c8c and its result whenever they change. */
int lab_mapready_diag(Ctx *c) {
    static __thread int inside; if (inside) return 0;
    static char last[400];
    uint64_t map = c->x[0], lr = c->x[30];
    Ctx *sv = malloc(sizeof *sv); if (!sv) return 0; *sv = *c;
    inside = 1;
    static const uint64_t sets[5] = { 0xb8d7d28, 0xb8d7ed0, 0xb8d8078, 0xb8d8220, 0xb8d83c8 };
    int r[5]; for (int i = 0; i < 5; i++) r[i] = (int)(lab_call(c, 0x2b794a4, IMG(sets[i]), 0, 0, 0) & 1);
    int inset = (int)(lab_call(c, 0x2b7808c, IMG(0xb8d83c8), map, 0, 0) & 1);
    int zone = (int)(lab_call(c, 0xfc3508, map, 0, 0, 0) & 1);
    int r2054 = (int)(lab_call(c, 0x2054164, 0, 0, 0, 0) & 1);
    *c = *sv;
    rt_call(c, IMG(0x1f58c8c));
    uint64_t res = c->x[0];
    /* Base / high device tier: the map's zones are loaded under the tier's name ("mp_mgl_verdansk_base", built by
     * 0x2a340e8(tier, name, out, size) as the preload 0x1f57ebc does), but this check is asked with the plain map name
     * and never passed: the match stayed in "loading" for ever. Ask again with the tier's name. */
    static char var[64]; int used_var = 0, vzone = -1, vres = -1;
    if (!(res & 1) && map && *(const char *)HP(map)) {
        *c = *sv; uint64_t tier = lab_call(c, 0x2a340a4, 0, 0, 0, 0) & 0xffffffffu;
        if (tier >= 1 && tier <= 2) {
            *c = *sv; var[0] = 0;
            if (lab_call(c, 0x2a340e8, tier, map, (uint64_t)(uintptr_t)var, sizeof var) & 1) {
                *c = *sv; vzone = (int)(lab_call(c, 0xfc3508, (uint64_t)(uintptr_t)var, 0, 0, 0) & 1);
                *c = *sv; c->x[0] = (uint64_t)(uintptr_t)var; rt_call(c, IMG(0x1f58c8c));
                vres = (int)(c->x[0] & 1);
                if (c->x[0] & 1) { res = c->x[0]; used_var = 1; }
            }
        }
    }
    *c = *sv; c->x[0] = res; c->x[30] = lr;
    inside = 0; free(sv);
    char d[400]; unsigned char st[5][2];
    for (int i = 0; i < 5; i++) { st[i][0] = *(volatile unsigned char *)HP(IMG(sets[i]) + 0x1c); st[i][1] = *(volatile unsigned char *)HP(IMG(sets[i]) + 0x1d); }
    snprintf(d, sizeof d, "caller %#llx tier name: zone loaded %d result %d; map '%.40s'%s: result %d; zone sets ready %d%d%d%d%d (state/flag %u/%u %u/%u %u/%u %u/%u %u/%u), map in set5 %d, zone loaded %d, check 0x2054164 %d, byte c91 %u",
             (unsigned long long)(lr - rt_img_base), vzone, vres, map ? (const char *)HP(map) : "(null)", used_var ? " (ready under the tier's zone name)" : "", (int)(res & 1), r[0], r[1], r[2], r[3], r[4],
             st[0][0], st[0][1], st[1][0], st[1][1], st[2][0], st[2][1], st[3][0], st[3][1], st[4][0], st[4][1], inset, zone, r2054,
             *(volatile unsigned char *)HP(IMG(0xba11c91)));
    {   /* one line per caller whenever its picture changes */
        static uint64_t who[16]; static char lastc[16][400]; static int nw; int k = 0;
        for (; k < nw; k++) if (who[k] == lr) break;
        if (k == nw && nw < 16) { who[nw++] = lr; lastc[k][0] = 0; }
        if (k < nw && strcmp(d, lastc[k])) { snprintf(lastc[k], sizeof lastc[k], "%s", d); fprintf(stderr, "[mapready] %s\n", d); fflush(stderr); }
    }
    (void)last;
    return 1;
}
#if WZM_OLDMAPS

/* ---- maps added from older game versions (2.11.3 zones converted for 3.10, _side_work/oldver) ----
 * 0x1580c00(path, need_installed) looks a file ("zone/<map>.ff") up in the CDN manifest's file list. The map preload
 * 0x1f57f80 (bl at 0x1f58288) asks it for the selected map and, with no entry, loads nothing: the match start stays in
 * "loading" for ever. A converted map has its zones in files/zone but no file entry in the 3.10 manifest. For that one
 * caller only: when the manifest has no entry and the file is in files/zone, answer with an entry of our own (name,
 * installed flag +0x50 = 1). The zone loader opens such files from files/zone by itself. WZM_LOCAL_MAP_ENTRY=0 off. */
int lab_local_map_entry(Ctx *c) {
    static __thread int inside; if (inside) return 0;
    static int on = -1; if (on < 0) { const char *e = getenv("WZM_LOCAL_MAP_ENTRY"); on = !(e && !strcmp(e, "0")); }
    if (!on || !c->x[0]) return 0;
    /* zone aliases for every caller: a converted map's techsets zone is a copy of a 3.10 map's (crash2), so it is
     * answered with that zone's manifest entry (checksum, shader set index, shards). Without an entry the zone loads
     * from files/zone but its shaders are never streamed and the in-game PSO compile stops at 536/835 (the client
     * waits at load state 3 for ever). WZM_ZONE_ALIAS="from=to,..." (zone names without zone/ and .ff) adds more. */
    {
        static char als[16][2][72]; static int nal = -1;
        if (nal < 0) {
            nal = 0; char buf[1024];
            const char *e = getenv("WZM_ZONE_ALIAS");
            snprintf(buf, sizeof buf, "%s", e ? e : "");   /* (the Shipment techsets alias did not help: off by default) */
            for (char *tok = strtok(buf, ","); tok && nal < 16; tok = strtok(NULL, ",")) {
                char *eq = strchr(tok, '='); if (!eq) continue; *eq = 0;
                snprintf(als[nal][0], 72, "zone/%s.ff", tok); snprintf(als[nal][1], 72, "zone/%s.ff", eq + 1); nal++;
            }
        }
        const char *nm0 = (const char *)HP(c->x[0]);
        for (int i = 0; i < nal; i++) if (!strcmp(nm0, als[i][0])) {
            static volatile long n = 0;
            if (InterlockedIncrement(&n) <= 10) { fprintf(stderr, "[oldmap] manifest entry of %s answered with %s's (caller %#llx)\n", als[i][0], als[i][1], (unsigned long long)(c->x[30] - rt_img_base)); fflush(stderr); }
            c->x[0] = (uint64_t)(uintptr_t)als[i][1];
            return 0;   /* the original runs with the alias name */
        }
    }
    if (c->x[30] != IMG(0x1f5828c)) return 0;
    {   /* the map preload asks for the match's map: is it a converted one? (main.c turns Umbra culling off for those) */
        extern volatile int rt_oldmap_live;
        static const char *conv[] = { "mp_mgl_catedral", "mp_mgl_luxury", "mp_scrapyard_mobile", "mp_mgl_shipment_iw9", "mp_shoothouse2_mobile" };
        const char *nm = (const char *)HP(c->x[0]); int live = 0;
        for (size_t i = 0; i < sizeof conv / sizeof *conv; i++) { char z[96]; snprintf(z, sizeof z, "zone/%s.ff", conv[i]); if (!strcmp(nm, z)) live = 1; }
        {   /* development (Nuketown converter tests): WZM_OLDMAP_EXTRA="name,name" = more zone names handled as converted maps */
            static char ex[8][72]; static int nex = -1;
            if (nex < 0) { nex = 0; char eb[600]; const char *e = getenv("WZM_OLDMAP_EXTRA"); snprintf(eb, sizeof eb, "%s", e ? e : "");
                for (char *tok = strtok(eb, ","); tok && nex < 8; tok = strtok(NULL, ",")) snprintf(ex[nex++], 72, "zone/%s.ff", tok); }
            for (int i = 0; i < nex; i++) if (!strcmp(nm, ex[i])) live = 1;
        }
        { extern volatile int lab_nk_live; if (lab_nk_live && !strcmp(nm, "zone/mp_mgl_hardhat.ff")) live = 1; }   /* [nktown] */
        if (live != rt_oldmap_live) { rt_oldmap_live = live; fprintf(stderr, "[oldmap] map preload %s: %s\n", nm, live ? "converted map" : "stock map"); fflush(stderr); }
    }
    uint64_t name = c->x[0], lr = c->x[30];
    Ctx *sv = malloc(sizeof *sv); if (!sv) return 0; *sv = *c;
    inside = 1; rt_call(c, IMG(0x1580c00)); inside = 0;
    uint64_t res = c->x[0];
    *c = *sv; free(sv); c->x[30] = lr;
    if (!res) {
        const char *nm = (const char *)HP(name);
        size_t len = strnlen(nm, 0x50);
        if (!strncmp(nm, "zone/", 5) && len > 8 && len < 0x50 && !strstr(nm, "..")) {
            extern const char *rt_host_path(const char *g, char *out, size_t n);
            char g[256], hp[2048];
            snprintf(g, sizeof g, "/storage/emulated/0/Android/data/com.activision.callofduty.wzm310x/files/%s", nm);
            rt_host_path(g, hp, sizeof hp);
            FILE *f = fopen(hp, "rb");
            if (f) {
                fclose(f);
                static uint8_t ents[32][0x80]; static int nents;
                int k = 0;
                for (; k < nents; k++) if (!strcmp((const char *)ents[k], nm)) break;
                if (k == nents && nents < 32) {
                    memset(ents[k], 0, sizeof ents[k]); memcpy(ents[k], nm, len); ents[k][0x50] = 1; nents++;
                    char b[300]; snprintf(b, sizeof b, "%s: not in the 3.10 manifest, found in files/zone -> loaded from there (map from an older version)", nm);
                    fprintf(stderr, "[oldmap] %s\n", b); fflush(stderr);
                }
                if (k < nents) res = (uint64_t)(uintptr_t)ents[k];
            }
        }
    }
    c->x[0] = res; return 1;
}

/* 0x194c58c(asset): decalvolumematerial post-load. It reads the six image pointers at +0x08..+0x30 and their +0x10
 * (image index) without a check. A decal volume of a converted older-version map (2.11.3 Shipment) came with one of them
 * null and the Database thread crashed while the map loaded. Log such an asset once and fill the null pointer with
 * another image of the same decal (or skip the post-load if it has none), so the map loads. WZM_DECAL_GUARD=0 off. */
int lab_decalvol_guard(Ctx *c) {
    static int on = -1; if (on < 0) { const char *e = getenv("WZM_DECAL_GUARD"); on = !(e && !strcmp(e, "0")); }
    uint64_t a = c->x[0]; if (!on || !a) return 0;
    uint64_t *f = (uint64_t *)HP(a + 8), good = 0; int bad = 0;
    for (int i = 0; i < 6; i++) { if (f[i]) { if (!good) good = f[i]; } else bad |= 1 << i; }
    if (!bad) return 0;
    static volatile long n = 0;
    if (InterlockedIncrement(&n) <= 40) {
        char b[400]; snprintf(b, sizeof b, "decal volume material %016llx (asset %#llx): null image field(s) mask %#x; fields %llx %llx %llx %llx %llx %llx -> %s",
            (unsigned long long)*(uint64_t *)HP(a), (unsigned long long)a, bad, (unsigned long long)f[0], (unsigned long long)f[1], (unsigned long long)f[2],
            (unsigned long long)f[3], (unsigned long long)f[4], (unsigned long long)f[5], good ? "filled with the decal's first image" : "post-load skipped");
        fprintf(stderr, "[oldmap] %s\n", b); fflush(stderr);
    }
    if (!good) { c->x[0] = 0; return 1; }
    for (int i = 0; i < 6; i++) if (bad & (1 << i)) f[i] = good;
    return 0;
}

/* 0xfc1420(material): its index in the material pool ((ptr - pool base) / element size). On the converted 2.11.3
 * Shipment a worker thread (model streaming, 0x10951c0) passed a pointer that is no material and the index read far
 * outside its tables (crash). A pointer outside the pool, or not on an element boundary, is logged (with the caller's
 * object) and answered with index 0. WZM_MATIDX_GUARD=0 off. */
int lab_matidx_guard(Ctx *c) {
    static int on = -1; if (on < 0) { const char *e = getenv("WZM_MATIDX_GUARD"); on = !(e && !strcmp(e, "0")); }
    if (!on) return 0;
    uint64_t m = c->x[0], d = IMG(0xbee2f00 + 0xc0 * 10);
    uint64_t base = *(volatile uint64_t *)HP(d); uint32_t sz = *(volatile uint32_t *)HP(d + 0x14);
    if (!base || !sz) return 0;
    if (m >= base && (m - base) % sz == 0 && (m - base) / sz < 65536) return 0;
    static volatile long n = 0;
    if (InterlockedIncrement(&n) <= 30) {
        uint64_t o = c->x[19]; char b[700]; int k = snprintf(b, sizeof b, "material index of %#llx (not a pooled material; pool %#llx, size %u) from %#llx, caller object %#llx:",
            (unsigned long long)m, (unsigned long long)base, sz, (unsigned long long)(c->x[30] - rt_img_base), (unsigned long long)o);
        if (o > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)o, 0x48)) for (int i = 0; i < 9 && k < (int)sizeof b - 20; i++) k += snprintf(b + k, sizeof b - k, " %llx", (unsigned long long)((uint64_t *)HP(o))[i]);
        if (m > 0x10000 && !IsBadReadPtr((void *)(uintptr_t)m, 16)) k += snprintf(b + k, sizeof b - k, "; pointer holds %llx %llx", (unsigned long long)((uint64_t *)HP(m))[0], (unsigned long long)((uint64_t *)HP(m))[1]);
        fprintf(stderr, "[oldmap] %s\n", b); fflush(stderr);
    }
    c->x[0] = 0; return 1;
}
#endif /* WZM_OLDMAPS */

/* 0x2a34214(name): "does <name>.ff exist" for a device-tier zone name. The port's content is in shards, the plain file
 * check says no, and callers then fall back to the low-tier name while the content code loads the base one. */
int lab_variant_exists(Ctx *c) {
    extern int rt_setting_int(const char *, const char *, int);
    const char *nm = c->x[0] ? (const char *)HP(c->x[0]) : "";
    int force = rt_setting_int("debug", "variant_exists", 0) && strstr(nm, "mp_mgl_verdansk_base") != NULL;
    static char seen[16][64]; static int ns; int k = 0;
    for (; k < ns; k++) if (!strcmp(seen[k], nm)) break;
    if (k == ns && ns < 16) { snprintf(seen[ns++], 64, "%s", nm);
        fprintf(stderr, "[variant] exists? '%s' (caller %#llx)%s\n", nm, (unsigned long long)(c->x[30] - rt_img_base), force ? " -> yes (forced)" : ""); fflush(stderr); }
    if (force) { c->x[0] = 1; return 1; }
    return 0;
}
