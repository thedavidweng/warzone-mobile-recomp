/* gfx_settings.c - the PC graphics settings behind the in-game ADVANCED GRAPHICS menu (recomp_lab/wzmGraphics.lua).
 *
 * The menu sends "key=value" commands (lab_offline.c picks them up from the Lua side); each one is checked against
 * the table below, stored with rt_setting_set, written to wzm_settings.ini and applied:
 *   render_scale   [graphics] 0 (the game's own choice) or 25..100 % of the window   live: asks the engine for a resize
 *   upscaler       [graphics] fsr1 | linear                                           live (shims_vulkan.c, at present)
 *   fsr_sharpness  [graphics] 0..2 (RCAS stops, 0 = sharpest)                         live (shims_vulkan.c)
 *   fps_limit      [graphics] 0 (the game's own 30 menu / 60 match) or 30..1000       live (hook 0x209f6f0, below)
 *   vsync          [graphics] 1 FIFO | 0 mailbox/immediate                            next swapchain (resolution change or restart)
 *   anisotropy     [graphics] 0 | 2 | 4 | 8 | 16                                      samplers created after the change (restart)
 *   overlay        [overlay] enabled 0 | 1                                            live
 * Values the menu shows come from rt_gfx_cfg_lua(). */
#include "rt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

extern const char *rt_setting(const char *sec, const char *key, const char *def);
extern int rt_setting_int(const char *sec, const char *key, int def);
extern double rt_setting_num(const char *sec, const char *key, double def);
extern int rt_setting_set(const char *sec, const char *key, const char *val);
extern int rt_settings_save(void);
extern int rt_settings_gen(void);
extern void rt_overlay_enable(int on);

/* Every graphics option of the port (also in the launcher, tools/launcher/wzm_launcher.c). kind 0 int, 1 number, 2 word;
 * def = value when the ini has none (must match the code that reads it); clear = a negative value removes the key
 * (the game's own value; [dvars] overrides stay applied until the next start). */
typedef struct { const char *key, *sec, *ini; int kind; double lo, hi; const char *words, *def; int clear; } GfxKey;
static const GfxKey KEYS[] = {
    /* display */
    { "render_scale",  "graphics", "render_scale",  0, 0, 100, NULL, "0", 0 },
    { "upscaler",      "graphics", "upscaler",      2, 0, 0, "fsr1 linear", "fsr1", 0 },
    { "fsr_sharpness", "graphics", "fsr_sharpness", 1, 0, 2, NULL, "0.25", 0 },
    { "fps_limit",     "graphics", "fps_limit",     0, 0, 1000, NULL, "0", 0 },
    { "frame_gen",     "graphics", "frame_gen",     0, 0, 1, NULL, "0", 0 },   /* frame generation: Android wzm_android.js [framegen]; PC shims_vulkan.c [pcfg] (AMD FSR frame generation) */
    { "asr_quality",   "graphics", "asr_quality",   0, 1, 2, NULL, "1", 0 },   /* Android only: ARM ASR shader quality (3 = PERFORMANCE dropped: stripes on Mali, +2 fps) (wzm_android.js [asr]) */
    { "vsync",         "graphics", "vsync",         0, 0, 1, NULL, "1", 0 },
    { "frame_pacing",  "graphics", "frame_pacing",  0, 0, 1, NULL, "0", 0 },
    { "overlay",       "overlay",  "enabled",       0, 0, 1, NULL, "1", 0 },
    { "skip_game_graphics", "game", "skip_game_graphics", 0, 0, 1, NULL, "1", 0 },   /* Graphics in the game's settings opens ADVANCED GRAPHICS directly */
    { "menu_style",    "game",     "menu_style",    2, 0, 0, "pc mobile", "pc", 0 },
    { "hud_style",     "game",     "hud_style",     2, 0, 0, "console mobile", "console", 0 },   /* in-match HUD: the game's console HUD (wzmGraphics.lua G.hudTick) or the touch HUD */   /* main menu layout: PC-style (wzmGraphics.lua G.pcHub) or the game's mobile hub */
    /* the game's own Graphics page (unlocked by wzmGraphics.lua), -1 = the game's own value; re-applied at start-up */
    { "game_visual_quality",  "game_graphics", "visual_quality",  0, -1, 5, NULL, "-1", 0 },
    { "game_shadow_quality",  "game_graphics", "shadow_quality",  0, -1, 2, NULL, "-1", 0 },
    { "game_fps_target",      "game_graphics", "fps_target",      0, -1, 3, NULL, "-1", 0 },
    { "game_resolution_mode", "game_graphics", "resolution_mode", 0, -1, 2, NULL, "-1", 0 },
    { "game_upscaling",       "game_graphics", "upscaling",       0, -1, 1, NULL, "-1", 0 },
    { "game_aa",              "game_graphics", "anti_aliasing",   0, -1, 1, NULL, "-1", 0 },   /* master switch; -1 = on (rt_gfx_cfg_lua) */
    { "game_fov",             "game_graphics", "fov",             0, -1, 120, NULL, "-1", 0 },   /* field of view 60..120, applied by the menu's Lua (FOVMobile) */
    /* bot count picked on the main menu's mode card (defaultLua.lua; synced by wzmGraphics.lua), -1 = default
     * (MP 11; BR 31). BR lobby limits: Verdansk 100 players, Rebirth 48 (whole squads). */
    { "lab_bots_mp",          "game",          "bots_mp",         0, -1, 11, NULL, "-1", 0 },
    /* per-team bots / difficulty from the BOTS page (Multiplayer; your side / the other side), -1 = not set. Kept here
     * because the Lua table holding them is rebuilt with every new Lua state (after a match, at start): 0 + 0 bots came
     * back as the 1-bot total of bots_mp (2026-12-05). */
    { "lab_bots_allies",      "game",          "bots_allies",     0, -1, 5, NULL, "-1", 0 },
    { "lab_bots_opponents",   "game",          "bots_opponents",  0, -1, 6, NULL, "-1", 0 },
    { "lab_bot_diff_allies",  "game",          "bot_diff_allies", 0, -1, 5, NULL, "-1", 0 },
    { "lab_bot_diff_opponents", "game",        "bot_diff_opponents", 0, -1, 5, NULL, "-1", 0 },
    { "lab_br_difficulty",    "game",          "br_difficulty",   0, -1, 4, NULL, "-1", 0 },   /* BR bots: 0..3 the game's, 4 ELITE */
    { "lab_br_resurgence",    "game",          "br_resurgence",   0, -1, 2, NULL, "-1", 0 },   /* BR mode: 1 Resurgence (default), 0 classic, 2 Rumble (Verdansk) */
    { "lobby_max_players",    "lan",           "max_players",     0, 2, 12, NULL, "12", 0 },   /* [kick] the lobby host's player limit (wzmGraphics.lua ONLINE: extra players are removed) */
    { "lab_section",          "game",          "section",         0, 0, 2, NULL, "0", 0 },     /* start screen: 0 not picked, 1 Warzone, 2 Multiplayer */
    { "lab_section_boot",     "game",          "section_boot",    0, 0, 999999, NULL, "0", 0 }, /* the start (boot_id) it was picked in */
    /* equipped calling card of the offline profile (playercard index; the game keeps it online only), -1 = none (wzmGraphics.lua / defaultLua.lua) */
    { "calling_card",         "game",          "calling_card",    0, -1, 100000, NULL, "-1", 0 },
    { "emblem",               "game",          "emblem",          0, -1, 100000, NULL, "-1", 0 },
    /* the PC main menu's background picture (ui/menu_bg.rgba, swapped into a game texture by shims_vulkan.c): 1 = shown, 0 = the 3D scene */
    { "menu_bg",              "ui",            "menu_bg",         0, 0, 1, NULL, "1", 0 },   /* 1 = the picture (shipped: runtime/menu_bg/menu_bg.rgba) */
    { "menu_bg_live",         "ui",            "menu_bg_live",    0, 0, 1, NULL, "0", 0 },
    { "menu_bg_depth",        "ui",            "menu_bg_depth",   1, -1, 1, NULL, "0.01", 0 },
    { "menu_bg_gain",         "ui",            "menu_bg_gain",    1, 0, 16, NULL, "3.5", 0 },
    { "menu_bg_which",        "ui",            "menu_bg_which",   0, 0, 16, NULL, "0", 0 },
    { "menu_bg_mode",         "ui",            "menu_bg_mode",    0, 0, 1, NULL, "1", 0 },
    { "menu_bg_debug",        "ui",            "menu_bg_debug",   0, 0, 2, NULL, "0", 0 },
    { "menu_bg_zk",           "ui",            "menu_bg_zk",      0, 0, 100000, NULL, "10", 0 },   /* picture depth in 1/100000 (0.0001): 0.01 let it through gear at lower render scales */
    { "menu_bg_exact",        "ui",            "menu_bg_exact",   0, 0, 1, NULL, "1", 0 },   /* 1 the picture's own pixels over the tonemapped image */
    { "menu_bg_exact_gain",   "ui",            "menu_bg_exact_gain", 1, 0, 4, NULL, "1.0", 0 },   /* 1 picture drawn first in the scene pass, 0 after it */   /* set by wzmGraphics.lua: picture drawn behind the 3D scene (shims_vulkan.c) */
    /* BARRACKS combat record, counted by wzmGraphics.lua from the scoreboard of offline / LAN matches (the game keeps it online) */
    { "stat_matches",         "stats",         "matches",         0, 0, 2000000000, NULL, "0", 0 },
    { "stat_wins",            "stats",         "wins",            0, 0, 2000000000, NULL, "0", 0 },
    { "stat_losses",          "stats",         "losses",          0, 0, 2000000000, NULL, "0", 0 },
    { "stat_kills",           "stats",         "kills",           0, 0, 2000000000, NULL, "0", 0 },
    { "stat_deaths",          "stats",         "deaths",          0, 0, 2000000000, NULL, "0", 0 },
    { "stat_assists",         "stats",         "assists",         0, 0, 2000000000, NULL, "0", 0 },
    { "stat_score",           "stats",         "score",           0, 0, 2000000000, NULL, "0", 0 },
    { "stat_time",            "stats",         "time",            0, 0, 2000000000, NULL, "0", 0 },
    { "stat_best",            "stats",         "best_kills",      0, 0, 2000000000, NULL, "0", 0 },
    /* match rules for multiplayer modes (PC main menu > RULES, wzmGraphics.lua; applied at match start by defaultLua.lua).
     * -1 = the mode's own value (the key is removed); booleans 0 / 1 */
    { "rule_time", "rules", "time_limit", 0, -1, 100000, NULL, "-1", 1 },
    { "rule_score", "rules", "score_limit", 0, -1, 100000, NULL, "-1", 1 },
    { "rule_wins", "rules", "rounds_to_win", 0, -1, 100, NULL, "-1", 1 },
    { "rule_lives", "rules", "lives", 0, -1, 100, NULL, "-1", 1 },
    { "rule_health", "rules", "max_health", 0, -1, 10000, NULL, "-1", 1 },
    { "rule_respawn", "rules", "respawn_delay", 0, -1, 600, NULL, "-1", 1 },
    { "rule_ff", "rules", "friendly_fire", 0, -1, 3, NULL, "-1", 1 },
    { "rule_hardcore", "rules", "hardcore", 0, -1, 1, NULL, "-1", 1 },
    { "rule_headshots", "rules", "headshots_only", 0, -1, 1, NULL, "-1", 1 },
    { "rule_killstreaks", "rules", "killstreaks", 0, -1, 1, NULL, "-1", 1 },
    { "rule_perks", "rules", "perks", 0, -1, 1, NULL, "-1", 1 },
    { "rule_killcam", "rules", "killcam", 0, -1, 1, NULL, "-1", 1 },
    { "rule_radar", "rules", "radar_always_on", 0, -1, 1, NULL, "-1", 1 },
    { "lab_bots_verdansk",    "game",          "bots_verdansk",   0, -1, 31, NULL, "-1", 0 },
    { "lab_bots_rebirth",     "game",          "bots_rebirth",    0, -1, 64, NULL, "-1", 0 },
    /* [side] the side played: 0 SpecGru (allies, team 2), 1 KorTac (axis, team 1); PC main menu SIDE card / X / T (wzmGraphics.lua G.sideSet) */
    { "team_side",            "game",          "team_side",       0, 0, 1, NULL, "0", 0 },
    /* keyboard + mouse / controllers (runtime/shims_window.c reads them live) */
    { "keyboard_mouse",      "input", "keyboard_mouse",      0, 0, 1, NULL, "1", 0 },
    { "mouse_aim",           "input", "mouse_aim",           2, 0, 0, "direct stick native", "direct", 0 },
    { "mouse_sensitivity",   "input", "mouse_sensitivity",   1, 0.1, 10, NULL, "1.0", 0 },
    { "mouse_sensitivity_y", "input", "mouse_sensitivity_y", 1, 0.25, 4, NULL, "1.0", 0 },
    { "mouse_smoothing",     "input", "mouse_smoothing",     0, 0, 200, NULL, "25", 0 },
    { "invert_y",            "input", "invert_y",            0, 0, 1, NULL, "0", 0 },
    { "aim_toggle",          "input", "aim_toggle",          0, 0, 1, NULL, "0", 0 },
    { "kbm_prompts",         "input", "kbm_prompts",         0, 0, 1, NULL, "1", 0 },   /* 1 = button prompts show the bound keys while keyboard + mouse are in use */
    { "switch_layout",       "input", "switch_layout",       2, 0, 0, "label position", "label", 0 },
    { "pad_pointer",         "input", "pad_pointer",         0, 0, 1, NULL, "0", 0 },   /* 1 = the controller pointer in the game's menus (0: focus navigation, wzmGraphics.lua) */
    /* engine */
    { "texture_quality", "game",     "texture_quality",   0, 0, 2, NULL, "2", 0 },
    { "texture_dl",      "network",  "texture_dl",        0, 0, 1, NULL, "1", 0 },   /* streamed texture / model download (shims_io.c texture_dl_on, launcher, content_setup.py) */
    { "shader_quality",  "dvars",    "b96259c923b7ac85",  0, -1, 2, NULL, "-1", 1 },
    { "lighting",        "dvars",    "e3f56fe404e467cb",  0, -1, 7, NULL, "-1", 1 },
    { "shadow_cascades", "dvars",    "6d194d6c7f21172e",  0, -1, 2, NULL, "-1", 1 },
    { "texture_filter",  "dvars",    "c89d1f42b13d341c",  0, -1, 5, NULL, "-1", 1 },
    { "anisotropy",      "graphics", "anisotropy",        0, 0, 16, NULL, "0", 0 },
    { "aa_mode",         "dvars",    "d2a2a59552643885",  0, -1, 3, NULL, "-1", 1 },   /* None / SMAA 1x / SMAA T2x / Filmic SMAA T2x */
    { "smaa_quality",    "dvars",    "7b374f8d8b8f7d8e",  0, -1, 1, NULL, "-1", 1 },
    { "engine_upscaler", "dvars",    "fa96a2168c519506",  0, -1, 5, NULL, "-1", 1 },   /* Off / (CAS upscaling) / CAS sharpening / FSR 1 / FSR 2 / (Android: 5 = ARM ASR, see wzm_android.js [asr]) */
    { "upscale_quality", "dvars",    "19e76c718fbb7351",  0, -1, 6, NULL, "-1", 1 },
    { "upscaler_ml",     "graphics", "upscaler_ml",       0, 0, 1, NULL, "0", 0 },   /* [fsr4] 1 = FSR 4 / 3.1 (runtime/fsr4.c, shims_vulkan.c fx_*) replaces the engine's FSR 1 (ENGINE UPSCALER = FSR 4) */
    { "ao_mode",         "dvars",    "a2745f0302a0d8df",  0, -1, 3, NULL, "-1", 1 },   /* Off / GTAO / MDAO / both */
    { "ao_quality",      "dvars",    "aea2a028c757852f",  0, -1, 3, NULL, "-1", 1 },
    { "reflections",     "dvars",    "96831d6a7b80c1e0",  0, -1, 2, NULL, "-1", 1 },   /* water: off / depth / depth + SSR */
    { "colorblind",      "dvars",    "3e3a6b203eb7c47a",  0, -1, 3, NULL, "-1", 1 },   /* None / Protanope / Deuteranope / Tritanope */
    /* fixes of the port (on by default) */
    { "vt_decode",           "graphics", "vt_decode",           0, 0, 1, NULL, "1", 0 },
    { "subgroup_size",       "graphics", "subgroup_size",       0, 0, 64, NULL, "1", 0 },
    { "load_sync",           "graphics", "load_sync",           0, 0, 1, NULL, "1", 0 },
    { "image1d_transition",  "graphics", "image1d_transition",  0, 0, 1, NULL, "1", 0 },
    { "invariant_position",  "graphics", "invariant_position",  0, 0, 1, NULL, "1", 0 },
    { "static_shading_rate", "graphics", "static_shading_rate", 0, 0, 1, NULL, "1", 0 },
    { "pipeline_cache",      "graphics", "pipeline_cache",      0, 0, 1, NULL, "1", 0 },
    { "astc_gpu",            "graphics", "astc_gpu",            0, 0, 1, NULL, "1", 0 },
    { "half_float_shaders",  "graphics", "half_float_shaders",  0, 0, 1, NULL, "1", 0 },
    { "depth_clamp_fix",     "graphics", "depth_clamp_fix",     0, 0, 1, NULL, "1", 0 },
    { "queue_order",         "graphics", "queue_order",         0, 0, 1, NULL, "1", 0 },
    /* experimental (earlier tests; off by default) */
    { "shadow_compare_fix",  "graphics", "shadow_compare_fix",  0, 0, 1, NULL, "0", 0 },
    { "shadow_compare_bias", "graphics", "shadow_compare_bias", 1, 0, 1e7, NULL, "1", 0 },
    { "linear_depth32",      "graphics", "linear_depth32",      0, 0, 1, NULL, "0", 0 },
    { "depth24_emulation",   "graphics", "depth24_emulation",   0, 0, 1, NULL, "0", 0 },
    { "ftou_floor",          "graphics", "ftou_floor",          0, 0, 1, NULL, "0", 0 },
    { "single_queue",        "graphics", "single_queue",        0, 0, 1, NULL, "0", 0 },
    { "depth_bias_live",     "graphics", "depth_bias_live",     0, 0, 1, NULL, "0", 0 },
    { "depth_match_bias",    "graphics", "depth_match_bias",    1, 0, 64, NULL, "0", 0 },
    { "depth_bias_scale",    "graphics", "depth_bias_scale",    1, 0, 8, NULL, "1", 0 },
    { "depth_slope_scale",   "graphics", "depth_slope_scale",   1, 0, 8, NULL, "1", 0 },
    { "depth_bias_add",      "graphics", "depth_bias_add",      1, -64, 64, NULL, "0", 0 },
    { "device_spec",         "game",     "device_spec",         0, -1, 2, NULL, "-1", 0 },
};

/* ---- render scale: [graphics] render_scale, WZM_RENDER_SCALE wins. 0 = the game's own resolution preset. ---- */
int rt_gfx_render_scale(void) {
    const char *e = getenv("WZM_RENDER_SCALE");
    int pct = e ? atoi(e) : rt_setting_int("graphics", "render_scale", 0);
    if (pct < 0) pct = 0; if (pct > 100) pct = 100; if (pct && pct < 25) pct = 25;
    return pct;
}
/* The engine's video-restart request word: [*(img+0x5657488) + 0xe550]. The per-frame check 0x208d60c runs the
 * resize routine 0x18866d4 whenever it is non-zero (the game's own setters 0x208d5c4 / 0x208d5e8 OR in bits 2 / 0x40);
 * that routine recomputes the render size (0x188631c -> our render-scale hook 0x188a710) and recreates the swapchain
 * when the size changed. Bit 0x40 is the plain request (the routine tests only 0x84 for a forced rebuild). */
static void request_resize(void) {
    uint64_t p = ld64(IMG(0x5657488));
    if (!p) return;
    __atomic_fetch_or((uint32_t *)HP(p + 0xe550), 0x40u, __ATOMIC_SEQ_CST);
    fprintf(stderr, "[gfx] render resolution change requested (%d%%)\n", rt_gfx_render_scale());
}

/* ---- frame-rate limit ----
 * The engine stores its target frame rate (30 in menus, 60 in a match, from the active mode object's vtable+0xd0,
 * capped by a dvar) in the int at img+0x567e3e4 once per frame (0x1449ce0: str w19, then reloads it into w19) and
 * calls 0x209f6f0 right after (return address 0x1449cec). Every reader goes through that int: the frame limiter
 * (0x1444a90 -> 0x18844f8: wait 1e6/fps us per frame), 0x1444a9c (ms per frame), the present pacing (0x2e153e0).
 * Hooking 0x209f6f0's entry for that one caller lets the engine itself carry our value: we replace the stored int and
 * w19. 0 = keep the game's value; "unlimited" is 1000. */
static int fps_cached = -1, fps_gen = -1;
int rt_gfx_fps_limit(void) {
    int g = rt_settings_gen();
    if (g != fps_gen) {
        const char *e = getenv("WZM_FPS_LIMIT");
        int v = e ? atoi(e) : rt_setting_int("graphics", "fps_limit", 0);
        if (v < 0) v = 0; if (v > 1000) v = 1000; if (v && v < 20) v = 20;
        fps_cached = v; fps_gen = g;
    }
    return fps_cached;
}
int rt_gfx_fps_hook(Ctx *c) {   /* entry of 0x209f6f0 */
    if (c->x[30] != IMG(0x1449cec)) return 0;
    int v = rt_gfx_fps_limit();
    static int last_game = -1, last_set = -1;
    int game = (int)(int32_t)ld32(IMG(0x567e3e4));
    if (game != last_game || v != last_set) {
        fprintf(stderr, "[gfx] frame-rate target: game %d -> %s%d\n", game, v ? "" : "unchanged ", v ? v : game); fflush(stderr);
        last_game = game; last_set = v;
    }
    if (v) { st32(IMG(0x567e3e4), (uint32_t)v); c->x[19] = (uint32_t)v; }
    return 0;   /* the function itself still runs */
}

/* ---- commands from the menu ---- */
static int valid(const GfxKey *k, const char *val, char *out, size_t n) {
    if (k->kind == 2) {
        size_t L = strlen(val); if (!L) return 0;
        for (const char *w = k->words; *w; ) {
            const char *sp = strchr(w, ' '); size_t wl = sp ? (size_t)(sp - w) : strlen(w);
            if (wl == L && !strncmp(w, val, L)) { snprintf(out, n, "%s", val); return 1; }
            w += wl; while (*w == ' ') w++;
        }
        return 0;
    }
    char *end; double d = strtod(val, &end);
    if (end == val || *end || d < k->lo || d > k->hi) return 0;
    if (k->kind == 0) snprintf(out, n, "%d", (int)d); else snprintf(out, n, "%.2f", d);
    return 1;
}
/* The map chosen on the main menu (wzmGraphics.lua sends "cur_map=<map>" when it changes; lab_offline.c sets it at
 * match creation too). Saved as [game] last_map: the device spec getter (rt.c 0x2a340a4) gives the next start base content
 * unless it is Verdansk. */
static char cur_map[64];
void rt_set_cur_map(const char *m) {
    char v[64]; size_t k = 0;
    for (; m && *m && k + 1 < sizeof v; m++) if ((unsigned char)*m > 32 && (unsigned char)*m < 127) v[k++] = *m;
    v[k] = 0;
    if (strcmp(v, cur_map)) {
        snprintf(cur_map, sizeof cur_map, "%s", v); fprintf(stderr, "[gfx] chosen map: %s\n", v); fflush(stderr);
        const char *old = rt_setting("game", "last_map", "");
        if (v[0] && strcmp(old, v)) { rt_setting_set("game", "last_map", v); rt_settings_save(); }   /* the next start's device tier */
    }
}
int rt_tier = -1;        /* the device tier this run answers with (-1 = the game's own) */
int rt_tier_base = 0;   /* set by the device spec getter (rt.c 0x2a340a4): this run has the base (phone) content */
void rt_gfx_command(const char *cmd) {
    char key[48]; const char *eq = strchr(cmd, '=');
    if (!eq || (size_t)(eq - cmd) >= sizeof key) { fprintf(stderr, "[gfx] bad command '%s'\n", cmd); return; }
    memcpy(key, cmd, (size_t)(eq - cmd)); key[eq - cmd] = 0;
    if (!strcmp(key, "cur_map")) { rt_set_cur_map(eq + 1); return; }
    if (!strcmp(key, "side_keep")) { extern void lab_side_keep_set(int); lab_side_keep_set(atoi(eq + 1)); return; }   /* [side] lab_offline.c */
    /* key bindings (KEYS tab) and "a menu is open in a match" go to the keyboard + mouse code */
    if (!strncmp(key, "kb_", 3) || !strcmp(key, "menu_open") || !strcmp(key, "pad_nav") || !strcmp(key, "pad_touch") || !strcmp(key, "touch_block") || !strcmp(key, "wheel_nav")) { extern void rt_kbm_command(const char *, const char *); rt_kbm_command(key, eq + 1); return; }
    const GfxKey *k = NULL; for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++) if (!strcmp(KEYS[i].key, key)) k = &KEYS[i];
    char v[64];
    if (!k || !valid(k, eq + 1, v, sizeof v)) { fprintf(stderr, "[gfx] rejected '%s'\n", cmd); fflush(stderr); return; }
    int clear = k->clear && atof(v) < 0;
    const char *old = rt_setting(k->sec, k->ini, NULL);
    if (clear ? !old : (old && !strcmp(old, v))) return;
    int scale_before = rt_gfx_render_scale();
    if (clear) { extern int rt_setting_del(const char *, const char *); rt_setting_del(k->sec, k->ini); }
    else rt_setting_set(k->sec, k->ini, v);
    rt_settings_save();
    if (!strcmp(key, "texture_quality")) {   /* the game reads this file at start-up (the launcher writes it too) */
        extern const char *rt_host_path(const char *, char *, size_t); char hp[1024];
#ifdef WZM_TARGET_452
        rt_host_path("/storage/emulated/0/Android/data/com.activision.callofduty.warzone/files/local-texture-quality.txt", hp, sizeof hp);
#else
        rt_host_path("/storage/emulated/0/Android/data/com.activision.callofduty.wzm310x/files/local-texture-quality.txt", hp, sizeof hp);
#endif
        FILE *f = fopen(hp, "rb"); if (f) { fclose(f); f = fopen(hp, "wb"); if (f) { fputs(v, f); fclose(f); } }
    }
    fprintf(stderr, "[gfx] %s = %s\n", key, v); fflush(stderr);
    if (!strcmp(key, "render_scale") && rt_gfx_render_scale() != scale_before) request_resize();
    else if (!strcmp(key, "overlay")) rt_overlay_enable(atoi(v));
}

/* Current values as a Lua table constructor, e.g. {render_scale=75,upscaler="fsr1",...} */
int rt_gfx_cfg_lua(char *buf, size_t n) {
    int o = snprintf(buf, n, "{");
    for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS && o < (int)n - 80; i++) {
        const GfxKey *k = &KEYS[i]; const char *v;
        if (!strcmp(k->key, "render_scale")) { o += snprintf(buf + o, n - o, "render_scale=%d,", rt_gfx_render_scale()); continue; }
        if (!strcmp(k->key, "fps_limit")) { o += snprintf(buf + o, n - o, "fps_limit=%d,", rt_gfx_fps_limit()); continue; }
        v = rt_setting(k->sec, k->ini, NULL);
        if (!v || !*v) v = k->def;
        /* Anti-aliasing is on unless it was switched off (0). The phone profile leaves it off; then the menu's ANTI-ALIASING
         * modes (aa_mode) do nothing and the dithered soft shadows stay grainy. aa_mode = 0 (Off) still turns it off.
         * -1 means the same as no value: the launcher writes -1 into every settings file. */
        if (!strcmp(k->key, "game_aa") && atof(v) < 0) v = "1";
        if (k->kind == 2) { char w[32]; size_t j = 0; for (; v[j] && j < sizeof w - 1 && (isalnum((unsigned char)v[j]) || v[j] == '_'); j++) w[j] = v[j]; w[j] = 0;
                            o += snprintf(buf + o, n - o, "%s=\"%s\",", k->key, w); }
        else o += snprintf(buf + o, n - o, "%s=%g,", k->key, atof(v));
    }
    { extern int rt_kbm_cfg_lua(char *, size_t); if (o < (int)n - 16) o += rt_kbm_cfg_lua(buf + o, n - o); }
    if (o < (int)n - 48) o += snprintf(buf + o, n - o, "tier_base=%d,tier=%d,", rt_tier_base, rt_tier);
    {   /* [section] a new id each start (the start screen WARZONE / MULTIPLAYER comes once per start; < 10^6: %g keeps it exact) */
        static unsigned boot = 0; if (!boot) boot = (unsigned)(time(NULL) % 999983u) + 1u;
        if (o < (int)n - 32) o += snprintf(buf + o, n - o, "boot_id=%u,", boot);
    }
    {   /* the last map chosen on the main menu: the menu starts on it again */
        const char *lm = rt_setting("game", "last_map", ""); char w[64]; size_t j = 0;
        for (; lm && lm[j] && j < sizeof w - 1 && (isalnum((unsigned char)lm[j]) || lm[j] == '_'); j++) w[j] = lm[j];
        w[j] = 0;
        if (o < (int)n - 96) o += snprintf(buf + o, n - o, "last_map=\"%s\",", w);
    }
    o += snprintf(buf + o, n - o, "}");
    return o;
}

/* F10 (shims_window.c) opens / closes the menu wherever the game is; the Lua side consumes the request. */
volatile int rt_gfx_toggle_request;

/* ---- Swappy bypass ----
 * The game presents through Android's frame-pacing library Swappy (statically linked): 0x2e153fc
 * SwappyVk_setSwapIntervalNS(device, swapchain, 1e9 / target fps), then 0x2e15408 SwappyVk_queuePresent(queue, info)
 * = 0x489594c. Swappy rounds the interval up to whole refresh periods of the display it believes in (16.7 ms here), so
 * the game never went past 60 fps whatever its target. When the player sets a frame-rate limit or turns V-Sync off we
 * present directly, as the game itself does when Swappy is off (0x2e153a4: the vkQueuePresentKHR pointer at
 * img+0xdd61460); the engine's own frame limiter (fed by fps_limit above) and the present mode do the pacing.
 * WZM_SWAPPY=1 keeps Swappy always. */
static int sw_gen = -1, sw_bypass;
int rt_gfx_swappy_hook(Ctx *c) {   /* entry of 0x489594c */
    int g = rt_settings_gen();
    if (g != sw_gen) {
        const char *e = getenv("WZM_SWAPPY");
        int vs = rt_setting_int("graphics", "vsync", 1), keep = e ? !strcmp(e, "1") : rt_setting_int("graphics", "frame_pacing", 0) == 1;
        sw_bypass = !keep && (rt_gfx_fps_limit() != 0 || vs == 0);
        sw_gen = g;
        fprintf(stderr, "[gfx] present: %s\n", sw_bypass ? "direct (Swappy frame pacing bypassed)" : "through Swappy (the game's frame pacing)"); fflush(stderr);
    }
    if (!sw_bypass) return 0;
    uint64_t fn = ld64(IMG(0xdd61460));
    if (!fn) return 0;
    uint64_t lr = c->x[30];
    rt_call(c, fn);                 /* x0 = queue, x1 = VkPresentInfoKHR, unchanged: result in x0 */
    c->x[30] = lr;
    return 1;
}
