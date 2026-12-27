/* gfx_settings.c - version-agnostic PC graphics settings and INI command routing.
 *
 * Settings are validated against KEYS[], stored via rt_setting_set(), saved to wzm_settings.ini,
 * and forwarded to target-specific callbacks declared in runtime/rt.h:
 *   render_scale   [graphics] 0 (native/default) or 25..100 % (also accepts 0.25..1.0 fraction)
 *   upscaler       [graphics] fsr1 | linear                                  live (shims_vulkan.c)
 *   fsr_sharpness  [graphics] 0..2 (RCAS stops, 0 = sharpest)                live (shims_vulkan.c)
 *   fps_limit      [graphics] 0 (target default) or 20..1000                 live (rt_target_fps_apply)
 *   vsync          [graphics] 1 FIFO | 0 mailbox/immediate                   next swapchain
 *   anisotropy     [graphics] 0 | 2 | 4 | 8 | 16 (default 16)                vkCreateSampler
 *   overlay        [overlay]  enabled 0 | 1                                  live
 *   hud_style      [game]     console | mobile (default console)             live in-match HUD
 * Values shown to Lua menus come from rt_gfx_cfg_lua(). */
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

/* Every graphics option of the port. kind: 0 int, 1 number, 2 word;
 * def = value when the ini has none (must match the code that reads it);
 * clear = a negative value removes the key (returning to the target's default). */
typedef struct { const char *key, *sec, *ini; int kind; double lo, hi; const char *words, *def; int clear; } GfxKey;
static const GfxKey KEYS[] = {
    /* display */
    { "preset",        "graphics", "preset",        2, 0, 0, "native60 balanced ultra", "balanced", 0 },
    { "render_scale",  "graphics", "render_scale",  1, 0, 100, NULL, "0", 0 },
    { "upscaler",      "graphics", "upscaler",      2, 0, 0, "fsr1 linear", "fsr1", 0 },
    { "fsr_upscale",   "graphics", "fsr_upscale",   2, 0, 0, "auto 0 1", "auto", 0 },
    { "fsr_sharpness", "graphics", "fsr_sharpness", 1, 0, 2, NULL, "0.25", 0 },
    { "fps_limit",     "graphics", "fps_limit",     0, 0, 1000, NULL, "0", 0 },
    { "fov",           "graphics", "fov",           0, 60, 120, NULL, "90", 0 },
    { "frame_gen",     "graphics", "frame_gen",     0, 0, 1, NULL, "0", 0 },
    { "asr_quality",   "graphics", "asr_quality",   0, 1, 2, NULL, "1", 0 },
    { "vsync",         "graphics", "vsync",         0, 0, 1, NULL, "1", 0 },
    { "frame_pacing",  "graphics", "frame_pacing",  0, 0, 1, NULL, "0", 0 },
    { "overlay",       "overlay",  "enabled",       0, 0, 1, NULL, "1", 0 },
    { "skip_game_graphics", "game", "skip_game_graphics", 0, 0, 1, NULL, "1", 0 },
    { "menu_style",    "game",     "menu_style",    2, 0, 0, "pc mobile", "pc", 0 },
    { "hud_style",     "game",     "hud_style",     2, 0, 0, "console mobile", "console", 0 },
    { "cam3p",         "game",     "cam3p",         0, 0, 1, NULL, "0", 0 },
    /* the game's own Graphics page (-1 = target default) */
    { "game_visual_quality",  "game_graphics", "visual_quality",  0, -1, 5, NULL, "-1", 0 },
    { "game_shadow_quality",  "game_graphics", "shadow_quality",  0, -1, 2, NULL, "-1", 0 },
    { "game_fps_target",      "game_graphics", "fps_target",      0, -1, 3, NULL, "-1", 0 },
    { "game_resolution_mode", "game_graphics", "resolution_mode", 0, -1, 2, NULL, "-1", 0 },
    { "game_upscaling",       "game_graphics", "upscaling",       0, -1, 1, NULL, "-1", 0 },
    { "game_aa",              "game_graphics", "anti_aliasing",   0, -1, 1, NULL, "-1", 0 },
    { "game_fov",             "game_graphics", "fov",             0, -1, 120, NULL, "-1", 0 },
    /* bot count / difficulty / profile */
    { "lab_bots_mp",          "game",          "bots_mp",         0, -1, 11, NULL, "-1", 0 },
    { "lab_bots_allies",      "game",          "bots_allies",     0, -1, 11, NULL, "-1", 0 },
    { "lab_bots_enemies",     "game",          "bots_enemies",    0, -1, 40, NULL, "-1", 0 },
    { "lab_bots_diff",        "game",          "bots_diff",       0, -1, 3, NULL, "-1", 0 },
    { "lab_bots_diff_allies", "game",          "bots_diff_allies", 0, -1, 3, NULL, "-1", 0 },
    { "lab_bots_diff_enemies", "game",         "bots_diff_enemies", 0, -1, 3, NULL, "-1", 0 },
    { "calling_card",         "game",          "calling_card",    0, -1, 100000, NULL, "-1", 0 },
    { "emblem",               "game",          "emblem",          0, -1, 100000, NULL, "-1", 0 },
    /* menu background */
    { "menu_bg",              "ui",            "menu_bg",         0, 0, 1, NULL, "1", 0 },
    { "menu_bg_live",         "ui",            "menu_bg_live",    0, 0, 1, NULL, "0", 0 },
    { "menu_bg_depth",        "ui",            "menu_bg_depth",   1, -1, 1, NULL, "0.01", 0 },
    { "menu_bg_gain",         "ui",            "menu_bg_gain",    1, 0, 16, NULL, "3.5", 0 },
    { "menu_bg_which",        "ui",            "menu_bg_which",   0, 0, 16, NULL, "0", 0 },
    { "menu_bg_mode",         "ui",            "menu_bg_mode",    0, 0, 1, NULL, "1", 0 },
    { "menu_bg_debug",        "ui",            "menu_bg_debug",   0, 0, 2, NULL, "0", 0 },
    { "menu_bg_zk",           "ui",            "menu_bg_zk",      0, 0, 100000, NULL, "10", 0 },
    { "menu_bg_exact",        "ui",            "menu_bg_exact",   0, 0, 1, NULL, "1", 0 },
    { "menu_bg_exact_gain",   "ui",            "menu_bg_exact_gain", 1, 0, 4, NULL, "1.0", 0 },
    /* combat record */
    { "stat_matches",         "stats",         "matches",         0, 0, 2000000000, NULL, "0", 0 },
    { "stat_wins",            "stats",         "wins",            0, 0, 2000000000, NULL, "0", 0 },
    { "stat_losses",          "stats",         "losses",          0, 0, 2000000000, NULL, "0", 0 },
    { "stat_kills",           "stats",         "kills",           0, 0, 2000000000, NULL, "0", 0 },
    { "stat_deaths",          "stats",         "deaths",          0, 0, 2000000000, NULL, "0", 0 },
    { "stat_assists",         "stats",         "assists",         0, 0, 2000000000, NULL, "0", 0 },
    { "stat_score",           "stats",         "score",           0, 0, 2000000000, NULL, "0", 0 },
    { "stat_time",            "stats",         "time",            0, 0, 2000000000, NULL, "0", 0 },
    { "stat_best",            "stats",         "best_kills",      0, 0, 2000000000, NULL, "0", 0 },
    /* match rules */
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
    { "lab_bots_verdansk",    "game",          "bots_verdansk",   0, -1, 40, NULL, "-1", 0 },
    { "lab_bots_rebirth",     "game",          "bots_rebirth",    0, -1, 64, NULL, "-1", 0 },
    { "team_side",            "game",          "team_side",       0, 0, 1, NULL, "0", 0 },
    /* keyboard + mouse / controllers */
    { "keyboard_mouse",      "input", "keyboard_mouse",      0, 0, 1, NULL, "1", 0 },
    { "mouse_aim",           "input", "mouse_aim",           2, 0, 0, "direct stick native", "direct", 0 },
    { "mouse_sensitivity",   "input", "mouse_sensitivity",   1, 0.1, 10, NULL, "1.0", 0 },
    { "mouse_sensitivity_y", "input", "mouse_sensitivity_y", 1, 0.25, 4, NULL, "1.0", 0 },
    { "mouse_smoothing",     "input", "mouse_smoothing",     0, 0, 200, NULL, "25", 0 },
    { "invert_y",            "input", "invert_y",            0, 0, 1, NULL, "0", 0 },
    { "aim_toggle",          "input", "aim_toggle",          0, 0, 1, NULL, "0", 0 },
    { "kbm_prompts",         "input", "kbm_prompts",         0, 0, 1, NULL, "1", 0 },
    { "switch_layout",       "input", "switch_layout",       2, 0, 0, "label position", "label", 0 },
    { "pad_pointer",         "input", "pad_pointer",         0, 0, 1, NULL, "0", 0 },
    /* engine dvars (FNV-1a64 dvar name hashes, target-interpreted) */
    { "texture_quality", "game",     "texture_quality",   0, 0, 2, NULL, "2", 0 },
    { "texture_dl",      "network",  "texture_dl",        0, 0, 1, NULL, "1", 0 },
    { "tex_quality",     "dvars",    "791caebb225b800d",  0, -1, 6, NULL, "-1", 1 },
    { "shader_quality",  "dvars",    "b96259c923b7ac85",  0, -1, 2, NULL, "-1", 1 },
    { "lighting",        "dvars",    "e3f56fe404e467cb",  0, -1, 7, NULL, "-1", 1 },
    { "shadow_cascades", "dvars",    "6d194d6c7f21172e",  0, -1, 3, NULL, "-1", 1 },
    { "texture_filter",  "dvars",    "c89d1f42b13d341c",  0, -1, 5, NULL, "-1", 1 },
    { "anisotropy",      "graphics", "anisotropy",        0, 0, 16, NULL, "16", 0 },
    { "aa_mode",         "dvars",    "d2a2a59552643885",  0, -1, 3, NULL, "-1", 1 },
    { "smaa_quality",    "dvars",    "7b374f8d8b8f7d8e",  0, -1, 1, NULL, "-1", 1 },
    { "temporal_aa",     "dvars",    "5cd1f66da730bbca",  0, -1, 2, NULL, "-1", 1 },
    { "engine_upscaler", "dvars",    "fa96a2168c519506",  0, -1, 5, NULL, "-1", 1 },
    { "upscale_quality", "dvars",    "19e76c718fbb7351",  0, -1, 6, NULL, "-1", 1 },
    { "sharpen",         "dvars",    "c56180de91339fec",  1, 0, 1, NULL, "0.80", 0 },
    { "upscaler_ml",     "graphics", "upscaler_ml",       0, 0, 1, NULL, "0", 0 },
    { "ao_mode",         "dvars",    "a2745f0302a0d8df",  0, -1, 3, NULL, "-1", 1 },
    { "ao_quality",      "dvars",    "aea2a028c757852f",  0, -1, 3, NULL, "-1", 1 },
    { "reflections",     "dvars",    "96831d6a7b80c1e0",  0, -1, 2, NULL, "-1", 1 },
    { "colorblind",      "dvars",    "3e3a6b203eb7c47a",  0, -1, 3, NULL, "-1", 1 },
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
    /* experimental */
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

/* ---- render scale: [graphics] render_scale, WZM_RENDER_SCALE wins.
 * Accepts either integer percentage (25..100, 0 = target default/native)
 * or fractional float (0.25..1.0 -> 25..100%). ---- */
static int parse_render_scale_val(double d) {
    if (d <= 0.0) return 0;
    if (d <= 1.0) d = d * 100.0;
    int pct = (int)(d + 0.5);
    if (pct > 100) pct = 100;
    if (pct < 25) pct = 25;
    return pct;
}

int rt_gfx_render_scale(void) {
    const char *e = getenv("WZM_RENDER_SCALE");
    double raw = e ? atof(e) : rt_setting_num("graphics", "render_scale", 0.0);
    return parse_render_scale_val(raw);
}

/* ---- frame-rate limit ---- */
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

int rt_gfx_fps_hook(Ctx *c) {
    return rt_target_fps_apply(c, rt_gfx_fps_limit());
}

/* ---- commands from menus / overlay / Lua ---- */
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
    if (!strcmp(k->key, "render_scale")) {
        snprintf(out, n, "%d", parse_render_scale_val(d));
        return 1;
    }
    if (k->kind == 0) snprintf(out, n, "%d", (int)d); else snprintf(out, n, "%.2f", d);
    return 1;
}

static char cur_map[64];
void rt_set_cur_map(const char *m) {
    char v[64]; size_t k = 0;
    for (; m && *m && k + 1 < sizeof v; m++) if ((unsigned char)*m > 32 && (unsigned char)*m < 127) v[k++] = *m;
    v[k] = 0;
    if (strcmp(v, cur_map)) {
        snprintf(cur_map, sizeof cur_map, "%s", v); fprintf(stderr, "[gfx] chosen map: %s\n", v); fflush(stderr);
        const char *old = rt_setting("game", "last_map", "");
        if (v[0] && strcmp(old, v)) { rt_setting_set("game", "last_map", v); rt_settings_save(); }
    }
}

int rt_tier = -1;
int rt_tier_base = 0;

void rt_gfx_command(const char *cmd) {
    char key[48]; const char *eq = strchr(cmd, '=');
    if (!eq || (size_t)(eq - cmd) >= sizeof key) { fprintf(stderr, "[gfx] bad command '%s'\n", cmd); return; }
    memcpy(key, cmd, (size_t)(eq - cmd)); key[eq - cmd] = 0;
    if (!strcmp(key, "cur_map")) { rt_set_cur_map(eq + 1); return; }
    if (!strcmp(key, "side_keep")) { extern void lab_side_keep_set(int); lab_side_keep_set(atoi(eq + 1)); return; }
    if (!strncmp(key, "kb_", 3) || !strcmp(key, "menu_open") || !strcmp(key, "pad_nav") || !strcmp(key, "pad_touch") || !strcmp(key, "touch_block") || !strcmp(key, "wheel_nav")) {
        extern void rt_kbm_command(const char *, const char *);
        rt_kbm_command(key, eq + 1);
        return;
    }
    const GfxKey *k = NULL;
    for (size_t i = 0; i < sizeof KEYS / sizeof *KEYS; i++) if (!strcmp(KEYS[i].key, key)) k = &KEYS[i];
    char v[64];
    if (!k || !valid(k, eq + 1, v, sizeof v)) { fprintf(stderr, "[gfx] rejected '%s'\n", cmd); fflush(stderr); return; }
    int clear = k->clear && atof(v) < 0;
    const char *old = rt_setting(k->sec, k->ini, NULL);
    if (clear ? !old : (old && !strcmp(old, v))) return;
    int scale_before = rt_gfx_render_scale();
    if (clear) { extern int rt_setting_del(const char *, const char *); rt_setting_del(k->sec, k->ini); }
    else rt_setting_set(k->sec, k->ini, v);
    rt_settings_save();
    if (!strcmp(key, "texture_quality")) {
        const char *gpath = rt_target_texture_quality_path();
        if (gpath && gpath[0]) {
            extern const char *rt_host_path(const char *, char *, size_t);
            char hp[1024];
            rt_host_path(gpath, hp, sizeof hp);
            FILE *f = fopen(hp, "rb");
            if (f) { fclose(f); f = fopen(hp, "wb"); if (f) { fputs(v, f); fclose(f); } }
        }
    }
    fprintf(stderr, "[gfx] %s = %s\n", key, v); fflush(stderr);
    if (!strcmp(key, "render_scale") && rt_gfx_render_scale() != scale_before) rt_target_request_resize();
    else if (!strcmp(key, "overlay")) rt_overlay_enable(atoi(v));
    rt_target_on_gfx_setting_changed(key, v);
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
        if (!strcmp(k->key, "game_aa") && atof(v) < 0) v = "1";
        if (k->kind == 2) {
            char w[32]; size_t j = 0;
            for (; v[j] && j < sizeof w - 1 && (isalnum((unsigned char)v[j]) || v[j] == '_'); j++) w[j] = v[j];
            w[j] = 0;
            o += snprintf(buf + o, n - o, "%s=\"%s\",", k->key, w);
        } else {
            o += snprintf(buf + o, n - o, "%s=%g,", k->key, atof(v));
        }
    }
    { extern int rt_kbm_cfg_lua(char *, size_t); if (o < (int)n - 16) o += rt_kbm_cfg_lua(buf + o, n - o); }
    if (o < (int)n - 48) o += snprintf(buf + o, n - o, "tier_base=%d,tier=%d,", rt_tier_base, rt_tier);
    {
        static unsigned boot = 0; if (!boot) boot = (unsigned)(time(NULL) % 999983u) + 1u;
        if (o < (int)n - 32) o += snprintf(buf + o, n - o, "boot_id=%u,", boot);
    }
    {
        const char *lm = rt_setting("game", "last_map", ""); char w[64]; size_t j = 0;
        for (; lm && lm[j] && j < sizeof w - 1 && (isalnum((unsigned char)lm[j]) || lm[j] == '_'); j++) w[j] = lm[j];
        w[j] = 0;
        if (o < (int)n - 96) o += snprintf(buf + o, n - o, "last_map=\"%s\",", w);
    }
    o += snprintf(buf + o, n - o, "}");
    return o;
}

volatile int rt_gfx_toggle_request;

/* ---- Swappy bypass policy (target-agnostic decision; targets execute the direct present) ---- */
static int sw_gen = -1, sw_bypass;
int rt_gfx_swappy_bypass_wanted(void) {
    int g = rt_settings_gen();
    if (g != sw_gen) {
        const char *e = getenv("WZM_SWAPPY");
        int vs = rt_setting_int("graphics", "vsync", 1);
        int keep = e ? !strcmp(e, "1") : rt_setting_int("graphics", "frame_pacing", 0) == 1;
        sw_bypass = !keep && (rt_gfx_fps_limit() != 0 || vs == 0);
        sw_gen = g;
        fprintf(stderr, "[gfx] present: %s\n", sw_bypass ? "direct (Swappy frame pacing bypassed)" : "through Swappy (the game's frame pacing)");
        fflush(stderr);
    }
    return sw_bypass;
}
