/* overlay_vk.c - Cross-platform Vulkan 2D overlay (Performance HUD + Interactive F10 Menu).
 *
 * Self-contained software RGBA framebuffer with embedded 8x8 ASCII bitmap font, alpha-blended panels,
 * tabs (Graphics, Play / Match Hub, LAN), pickers, buttons, and frametime sparkline, composited onto
 * the real swapchain image right before vkQueuePresentKHR via a tiny embedded SPIR-V graphics pass.
 *
 * 100% version-agnostic: talks to game targets only through runtime/gfx_settings.c (rt_gfx_command)
 * and the weak callbacks declared in runtime/rt.h (rt_target_overlay_action, rt_target_overlay_status). */
#include "rt.h"
#include "overlay_vk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <time.h>

#ifdef __APPLE__
#include <mach/mach.h>
#include <sys/resource.h>
#elif !defined(_WIN32)
#include <sys/resource.h>
#include <unistd.h>
#else
#include <windows.h>
#include <psapi.h>
#endif

extern const char *rt_setting(const char *sec, const char *key, const char *def);
extern int         rt_setting_int(const char *sec, const char *key, int def);
extern double      rt_setting_num(const char *sec, const char *key, double def);
extern void        rt_gfx_command(const char *cmd);
extern int         rt_gfx_render_scale(void);
extern int         rt_gfx_fps_limit(void);
extern void        rt_vk_frame_stats2(double *fps, double *avg, double *mx);
extern int         rt_vk_frame_times(float *out, int n);
extern void        rt_vk_render_size(int *w, int *h);
extern void        rt_vk_scene_size(int *w, int *h);

/* ---------------- Embedded SPIR-V shaders (fullscreen triangle + RGBA texture blend) ---------------- */
static const uint32_t ov_vert_spv[229] = {
    0x07230203u, 0x00010000u, 0x000d000bu, 0x0000002fu, 0x00000000u, 0x00020011u, 0x00000001u, 0x0006000bu,
    0x00000001u, 0x4c534c47u, 0x6474732eu, 0x3035342eu, 0x00000000u, 0x0003000eu, 0x00000000u, 0x00000001u,
    0x0008000fu, 0x00000000u, 0x00000004u, 0x6e69616du, 0x00000000u, 0x0000000cu, 0x00000018u, 0x00000020u,
    0x00040047u, 0x0000000cu, 0x0000000bu, 0x0000002au, 0x00040047u, 0x00000018u, 0x0000001eu, 0x00000000u,
    0x00030047u, 0x0000001eu, 0x00000002u, 0x00050048u, 0x0000001eu, 0x00000000u, 0x0000000bu, 0x00000000u,
    0x00050048u, 0x0000001eu, 0x00000001u, 0x0000000bu, 0x00000001u, 0x00050048u, 0x0000001eu, 0x00000002u,
    0x0000000bu, 0x00000003u, 0x00050048u, 0x0000001eu, 0x00000003u, 0x0000000bu, 0x00000004u, 0x00020013u,
    0x00000002u, 0x00030021u, 0x00000003u, 0x00000002u, 0x00030016u, 0x00000006u, 0x00000020u, 0x00040017u,
    0x00000007u, 0x00000006u, 0x00000002u, 0x00040015u, 0x0000000au, 0x00000020u, 0x00000001u, 0x00040020u,
    0x0000000bu, 0x00000001u, 0x0000000au, 0x0004003bu, 0x0000000bu, 0x0000000cu, 0x00000001u, 0x0004002bu,
    0x0000000au, 0x0000000eu, 0x00000001u, 0x0004002bu, 0x0000000au, 0x00000010u, 0x00000002u, 0x00040020u,
    0x00000017u, 0x00000003u, 0x00000007u, 0x0004003bu, 0x00000017u, 0x00000018u, 0x00000003u, 0x00040017u,
    0x0000001au, 0x00000006u, 0x00000004u, 0x00040015u, 0x0000001bu, 0x00000020u, 0x00000000u, 0x0004002bu,
    0x0000001bu, 0x0000001cu, 0x00000001u, 0x0004001cu, 0x0000001du, 0x00000006u, 0x0000001cu, 0x0006001eu,
    0x0000001eu, 0x0000001au, 0x00000006u, 0x0000001du, 0x0000001du, 0x00040020u, 0x0000001fu, 0x00000003u,
    0x0000001eu, 0x0004003bu, 0x0000001fu, 0x00000020u, 0x00000003u, 0x0004002bu, 0x0000000au, 0x00000021u,
    0x00000000u, 0x0004002bu, 0x00000006u, 0x00000023u, 0x40000000u, 0x0004002bu, 0x00000006u, 0x00000025u,
    0x3f800000u, 0x0004002bu, 0x00000006u, 0x00000028u, 0x00000000u, 0x00040020u, 0x0000002cu, 0x00000003u,
    0x0000001au, 0x0005002cu, 0x00000007u, 0x0000002eu, 0x00000025u, 0x00000025u, 0x00050036u, 0x00000002u,
    0x00000004u, 0x00000000u, 0x00000003u, 0x000200f8u, 0x00000005u, 0x0004003du, 0x0000000au, 0x0000000du,
    0x0000000cu, 0x000500c4u, 0x0000000au, 0x0000000fu, 0x0000000du, 0x0000000eu, 0x000500c7u, 0x0000000au,
    0x00000011u, 0x0000000fu, 0x00000010u, 0x0004006fu, 0x00000006u, 0x00000012u, 0x00000011u, 0x000500c7u,
    0x0000000au, 0x00000014u, 0x0000000du, 0x00000010u, 0x0004006fu, 0x00000006u, 0x00000015u, 0x00000014u,
    0x00050050u, 0x00000007u, 0x00000016u, 0x00000012u, 0x00000015u, 0x0003003eu, 0x00000018u, 0x00000016u,
    0x0005008eu, 0x00000007u, 0x00000024u, 0x00000016u, 0x00000023u, 0x00050083u, 0x00000007u, 0x00000027u,
    0x00000024u, 0x0000002eu, 0x00050051u, 0x00000006u, 0x00000029u, 0x00000027u, 0x00000000u, 0x00050051u,
    0x00000006u, 0x0000002au, 0x00000027u, 0x00000001u, 0x00070050u, 0x0000001au, 0x0000002bu, 0x00000029u,
    0x0000002au, 0x00000028u, 0x00000025u, 0x00050041u, 0x0000002cu, 0x0000002du, 0x00000020u, 0x00000021u,
    0x0003003eu, 0x0000002du, 0x0000002bu, 0x000100fdu, 0x00010038u,
};
static const uint32_t ov_frag_spv[147] = {
    0x07230203u, 0x00010000u, 0x000d000bu, 0x00000021u, 0x00000000u, 0x00020011u, 0x00000001u, 0x0006000bu,
    0x00000001u, 0x4c534c47u, 0x6474732eu, 0x3035342eu, 0x00000000u, 0x0003000eu, 0x00000000u, 0x00000001u,
    0x0007000fu, 0x00000004u, 0x00000004u, 0x6e69616du, 0x00000000u, 0x00000011u, 0x00000020u, 0x00030010u,
    0x00000004u, 0x00000007u, 0x00040047u, 0x0000000du, 0x00000021u, 0x00000000u, 0x00040047u, 0x0000000du,
    0x00000022u, 0x00000000u, 0x00040047u, 0x00000011u, 0x0000001eu, 0x00000000u, 0x00040047u, 0x00000020u,
    0x0000001eu, 0x00000000u, 0x00020013u, 0x00000002u, 0x00030021u, 0x00000003u, 0x00000002u, 0x00030016u,
    0x00000006u, 0x00000020u, 0x00040017u, 0x00000007u, 0x00000006u, 0x00000004u, 0x00090019u, 0x0000000au,
    0x00000006u, 0x00000001u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000001u, 0x00000000u, 0x0003001bu,
    0x0000000bu, 0x0000000au, 0x00040020u, 0x0000000cu, 0x00000000u, 0x0000000bu, 0x0004003bu, 0x0000000cu,
    0x0000000du, 0x00000000u, 0x00040017u, 0x0000000fu, 0x00000006u, 0x00000002u, 0x00040020u, 0x00000010u,
    0x00000001u, 0x0000000fu, 0x0004003bu, 0x00000010u, 0x00000011u, 0x00000001u, 0x0004002bu, 0x00000006u,
    0x00000019u, 0x3b83126fu, 0x00020014u, 0x0000001au, 0x00040020u, 0x0000001fu, 0x00000003u, 0x00000007u,
    0x0004003bu, 0x0000001fu, 0x00000020u, 0x00000003u, 0x00050036u, 0x00000002u, 0x00000004u, 0x00000000u,
    0x00000003u, 0x000200f8u, 0x00000005u, 0x0004003du, 0x0000000bu, 0x0000000eu, 0x0000000du, 0x0004003du,
    0x0000000fu, 0x00000012u, 0x00000011u, 0x00050057u, 0x00000007u, 0x00000013u, 0x0000000eu, 0x00000012u,
    0x00050051u, 0x00000006u, 0x00000018u, 0x00000013u, 0x00000003u, 0x000500b8u, 0x0000001au, 0x0000001bu,
    0x00000018u, 0x00000019u, 0x000300f7u, 0x0000001du, 0x00000000u, 0x000400fau, 0x0000001bu, 0x0000001cu,
    0x0000001du, 0x000200f8u, 0x0000001cu, 0x000100fcu, 0x000200f8u, 0x0000001du, 0x0003003eu, 0x00000020u,
    0x00000013u, 0x000100fdu, 0x00010038u,
};

/* ---------------- Embedded 8x8 ASCII bitmap font (32..126, MSB = left pixel) ---------------- */
static const uint8_t FONT8X8[95][8] = {
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* ' ' */
    {0x18,0x3c,0x3c,0x18,0x18,0x00,0x18,0x00}, /* ! */
    {0x6c,0x6c,0x24,0x00,0x00,0x00,0x00,0x00}, /* " */
    {0x6c,0x6c,0xfe,0x6c,0xfe,0x6c,0x6c,0x00}, /* # */
    {0x18,0x7e,0xc0,0x7c,0x06,0xfc,0x18,0x00}, /* $ */
    {0x00,0xc6,0xcc,0x18,0x30,0x66,0xc6,0x00}, /* % */
    {0x38,0x6c,0x38,0x76,0xdc,0xcc,0x76,0x00}, /* & */
    {0x18,0x18,0x30,0x00,0x00,0x00,0x00,0x00}, /* ' */
    {0x0c,0x18,0x30,0x30,0x30,0x18,0x0c,0x00}, /* ( */
    {0x30,0x18,0x0c,0x0c,0x0c,0x18,0x30,0x00}, /* ) */
    {0x00,0x66,0x3c,0xff,0x3c,0x66,0x00,0x00}, /* * */
    {0x00,0x18,0x18,0x7e,0x18,0x18,0x00,0x00}, /* + */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x30}, /* , */
    {0x00,0x00,0x00,0x7e,0x00,0x00,0x00,0x00}, /* - */
    {0x00,0x00,0x00,0x00,0x00,0x18,0x18,0x00}, /* . */
    {0x06,0x0c,0x18,0x30,0x60,0xc0,0x80,0x00}, /* / */
    {0x7c,0xc6,0xce,0xde,0xf6,0xe6,0x7c,0x00}, /* 0 */
    {0x18,0x38,0x78,0x18,0x18,0x18,0x7e,0x00}, /* 1 */
    {0x7c,0xc6,0x06,0x1c,0x30,0x66,0xfe,0x00}, /* 2 */
    {0x7c,0xc6,0x06,0x3c,0x06,0xc6,0x7c,0x00}, /* 3 */
    {0x1c,0x3c,0x6c,0xcc,0xfe,0x0c,0x1e,0x00}, /* 4 */
    {0xfe,0xc0,0xfc,0x06,0x06,0xc6,0x7c,0x00}, /* 5 */
    {0x38,0x60,0xc0,0xfc,0xc6,0xc6,0x7c,0x00}, /* 6 */
    {0xfe,0xc6,0x0c,0x18,0x30,0x30,0x30,0x00}, /* 7 */
    {0x7c,0xc6,0xc6,0x7c,0xc6,0xc6,0x7c,0x00}, /* 8 */
    {0x7c,0xc6,0xc6,0x7e,0x06,0x0c,0x78,0x00}, /* 9 */
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x00}, /* : */
    {0x00,0x18,0x18,0x00,0x00,0x18,0x18,0x30}, /* ; */
    {0x0c,0x18,0x30,0x60,0x30,0x18,0x0c,0x00}, /* < */
    {0x00,0x00,0x7e,0x00,0x00,0x7e,0x00,0x00}, /* = */
    {0x60,0x30,0x18,0x0c,0x18,0x30,0x60,0x00}, /* > */
    {0x7c,0xc6,0x0c,0x18,0x18,0x00,0x18,0x00}, /* ? */
    {0x7c,0xc6,0xde,0xde,0xde,0xc0,0x78,0x00}, /* @ */
    {0x38,0x6c,0xc6,0xfe,0xc6,0xc6,0xc6,0x00}, /* A */
    {0xfc,0x66,0x66,0x7c,0x66,0x66,0xfc,0x00}, /* B */
    {0x3c,0x66,0xc0,0xc0,0xc0,0x66,0x3c,0x00}, /* C */
    {0xf8,0x6c,0x66,0x66,0x66,0x6c,0xf8,0x00}, /* D */
    {0xfe,0x62,0x68,0x78,0x68,0x62,0xfe,0x00}, /* E */
    {0xfe,0x62,0x68,0x78,0x68,0x60,0xf0,0x00}, /* F */
    {0x3c,0x66,0xc0,0xc0,0xce,0x66,0x3e,0x00}, /* G */
    {0xc6,0xc6,0xc6,0xfe,0xc6,0xc6,0xc6,0x00}, /* H */
    {0x3c,0x18,0x18,0x18,0x18,0x18,0x3c,0x00}, /* I */
    {0x1e,0x0c,0x0c,0x0c,0xcc,0xcc,0x78,0x00}, /* J */
    {0xe6,0x66,0x6c,0x78,0x6c,0x66,0xe6,0x00}, /* K */
    {0xf0,0x60,0x60,0x60,0x62,0x66,0xfe,0x00}, /* L */
    {0xc6,0xee,0xfe,0xd6,0xc6,0xc6,0xc6,0x00}, /* M */
    {0xc6,0xe6,0xf6,0xde,0xce,0xc6,0xc6,0x00}, /* N */
    {0x7c,0xc6,0xc6,0xc6,0xc6,0xc6,0x7c,0x00}, /* O */
    {0xfc,0x66,0x66,0x7c,0x60,0x60,0xf0,0x00}, /* P */
    {0x7c,0xc6,0xc6,0xc6,0xd6,0xde,0x7c,0x0e}, /* Q */
    {0xfc,0x66,0x66,0x7c,0x6c,0x66,0xe6,0x00}, /* R */
    {0x7c,0xc6,0x60,0x38,0x0c,0xc6,0x7c,0x00}, /* S */
    {0x7e,0x7e,0x5a,0x18,0x18,0x18,0x3c,0x00}, /* T */
    {0xc6,0xc6,0xc6,0xc6,0xc6,0xc6,0x7c,0x00}, /* U */
    {0xc6,0xc6,0xc6,0xc6,0x6c,0x38,0x10,0x00}, /* V */
    {0xc6,0xc6,0xc6,0xd6,0xfe,0xee,0xc6,0x00}, /* W */
    {0xc6,0xc6,0x6c,0x38,0x6c,0xc6,0xc6,0x00}, /* X */
    {0x66,0x66,0x66,0x3c,0x18,0x18,0x3c,0x00}, /* Y */
    {0xfe,0xc6,0x8c,0x18,0x32,0x66,0xfe,0x00}, /* Z */
    {0x3c,0x30,0x30,0x30,0x30,0x30,0x3c,0x00}, /* [ */
    {0xc0,0x60,0x30,0x18,0x0c,0x06,0x02,0x00}, /* \ */
    {0x3c,0x0c,0x0c,0x0c,0x0c,0x0c,0x3c,0x00}, /* ] */
    {0x10,0x38,0x6c,0xc6,0x00,0x00,0x00,0x00}, /* ^ */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xff}, /* _ */
    {0x30,0x18,0x0c,0x00,0x00,0x00,0x00,0x00}, /* ` */
    {0x00,0x00,0x78,0x0c,0x7c,0xcc,0x76,0x00}, /* a */
    {0xe0,0x60,0x7c,0x66,0x66,0x66,0xdc,0x00}, /* b */
    {0x00,0x00,0x7c,0xc6,0xc0,0xc6,0x7c,0x00}, /* c */
    {0x1c,0x0c,0x7c,0xcc,0xcc,0xcc,0x76,0x00}, /* d */
    {0x00,0x00,0x7c,0xc6,0xfe,0xc0,0x7c,0x00}, /* e */
    {0x3c,0x66,0x60,0xf8,0x60,0x60,0xf0,0x00}, /* f */
    {0x00,0x00,0x76,0xcc,0xcc,0x7c,0x0c,0xf8}, /* g */
    {0xe0,0x60,0x6c,0x76,0x66,0x66,0xe6,0x00}, /* h */
    {0x18,0x00,0x38,0x18,0x18,0x18,0x3c,0x00}, /* i */
    {0x06,0x00,0x0e,0x06,0x06,0x66,0x66,0x3c}, /* j */
    {0xe0,0x60,0x66,0x6c,0x78,0x6c,0xe6,0x00}, /* k */
    {0x38,0x18,0x18,0x18,0x18,0x18,0x3c,0x00}, /* l */
    {0x00,0x00,0xec,0xfe,0xd6,0xd6,0xc6,0x00}, /* m */
    {0x00,0x00,0xdc,0x66,0x66,0x66,0x66,0x00}, /* n */
    {0x00,0x00,0x7c,0xc6,0xc6,0xc6,0x7c,0x00}, /* o */
    {0x00,0x00,0xdc,0x66,0x66,0x7c,0x60,0xf0}, /* p */
    {0x00,0x00,0x76,0xcc,0xcc,0x7c,0x0c,0x1e}, /* q */
    {0x00,0x00,0xdc,0x76,0x60,0x60,0xf0,0x00}, /* r */
    {0x00,0x00,0x7c,0xc0,0x7c,0x06,0xfc,0x00}, /* s */
    {0x10,0x30,0xfc,0x30,0x30,0x36,0x1c,0x00}, /* t */
    {0x00,0x00,0xcc,0xcc,0xcc,0xcc,0x76,0x00}, /* u */
    {0x00,0x00,0xc6,0xc6,0xc6,0x6c,0x38,0x00}, /* v */
    {0x00,0x00,0xc6,0xd6,0xd6,0xfe,0x6c,0x00}, /* w */
    {0x00,0x00,0xc6,0x6c,0x38,0x6c,0xc6,0x00}, /* x */
    {0x00,0x00,0xc6,0xc6,0xc6,0x7e,0x06,0xfc}, /* y */
    {0x00,0x00,0xfe,0x8c,0x18,0x32,0xfe,0x00}, /* z */
    {0x0e,0x18,0x18,0x70,0x18,0x18,0x0e,0x00}, /* { */
    {0x18,0x18,0x18,0x00,0x18,0x18,0x18,0x00}, /* | */
    {0x70,0x18,0x18,0x0e,0x18,0x18,0x70,0x00}, /* } */
    {0x76,0xdc,0x00,0x00,0x00,0x00,0x00,0x00}, /* ~ */
};

/* ---------------- Overlay UI state & options ---------------- */
static pthread_mutex_t g_ov_mu = PTHREAD_MUTEX_INITIALIZER;
static volatile int g_perf_on;
static volatile int g_menu_open;
static int g_tab;          /* 0=Graphics, 1=Play, 2=LAN */
static int g_sel_row;      /* selected row for keyboard nav */
enum { ROW_LOBBY = 8 };    /* Play tab: "Return to lobby", after the settings */
static int g_mx, g_my;     /* pointer position in overlay canvas coords */
static int g_win_w = 1440, g_win_h = 840; /* last swapchain drawable size */
static int g_ov_w = 1440, g_ov_h = 840;   /* current logical overlay buffer size */
static char g_toast[160];
static double g_toast_until;

/* Play tab selections */
static const char *const MAPS_ID[7]   = { "nuketown", "crash", "shipment", "hardhat", "downtown", "rebirth", "verdansk" };
static const char *const MAPS_NM[7]   = { "NUKETOWN", "CRASH", "SHIPMENT", "HARDHAT", "DOWNTOWN", "REBIRTH ISLAND", "VERDANSK" };
static const char *const MODES_ID[]   = { "tdm", "domination", "hardpoint", "kc", "sd", "frontline", "survival", "br", "resurgence", "mini", "buyback", "plunder", "arms_race" };
static const char *const MODES_NM[]   = { "TEAM DEATHMATCH", "DOMINATION", "HARDPOINT", "KILL CONFIRMED", "SEARCH & DESTROY", "FRONTLINE", "SURVIVAL (WAVES)", "BATTLE ROYALE", "RESURGENCE", "MINI ROYALE", "BUYBACK", "PLUNDER", "ARMS RACE" };
enum { N_MODES = sizeof MODES_ID / sizeof MODES_ID[0], MODE_SURVIVAL = 6, MODE_BR_FIRST = 7 };
static const char *const DIFF_NM[4]   = { "RECRUIT", "REGULAR", "HARDENED", "VETERAN" };
static const char *const SIDE_NM[2]   = { "SPECGRU", "KORTAC" };
static const int         TIME_VALS[5] = { -1, 5, 10, 15, 0 };
static const char *const TIME_NM[5]   = { "DEFAULT", "5 MIN", "10 MIN", "15 MIN", "UNLIMITED" };
static const int         SCORE_VALS[6]= { -1, 50, 75, 100, 150, 0 };
static const char *const SCORE_NM[6]  = { "DEFAULT", "50", "75", "100", "150", "UNLIMITED" };

static int g_play_map = 0;
static int g_play_mode = 0;
static int g_play_enemies = 5;
static int g_play_allies = 2;
static int g_play_diff = 1;
static int g_play_time_idx = 0;
static int g_play_score_idx = 0;
static int g_play_side = 0;

/* LAN tab state */
static char g_lan_ip[48] = "127.0.0.1";
static int  g_lan_port = 28960;
static int  g_lan_edit_ip = 0;
static char g_lan_last[128] = "Idle (UDP 28960-28999)";

/* Graphics tab option descriptors */
typedef struct {
    const char *label;
    const char *key;
    const char *sec;
    const char *ini;
    int         n_opts;
    const char *vals[10];
    const char *names[10];
} GfxRow;

static const GfxRow GFX_ROWS[] = {
    { "GRAPHICS PRESET",   "preset",          "graphics", "preset",           3,
      {"native60","balanced","ultra"}, {"NATIVE 60","BALANCED","ULTRA"} },
    { "RENDER SCALE",      "render_scale",    "graphics", "render_scale",     7,
      {"100","90","85","75","65","60","50"}, {"100% (NATIVE)","90%","85%","75%","65%","60%","50%"} },
    { "FPS LIMIT",         "fps_limit",       "graphics", "fps_limit",        8,
      {"0","30","45","60","90","120","144","240"}, {"UNLIMITED","30 FPS","45 FPS","60 FPS","90 FPS","120 FPS","144 FPS","240 FPS"} },
    { "V-SYNC",            "vsync",           "graphics", "vsync",            2,
      {"1","0"}, {"ON","OFF"} },
    { "UPSCALER",          "upscaler",        "graphics", "upscaler",         2,
      {"fsr1","linear"}, {"FSR 1","LINEAR"} },
    { "FSR 1 UPSCALE",     "fsr_upscale",     "graphics", "fsr_upscale",      3,
      {"auto","0","1"}, {"AUTO (BYPASS NATIVE)","OFF (LINEAR)","FORCE ON"} },
    { "FSR SHARPNESS",     "fsr_sharpness",   "graphics", "fsr_sharpness",    6,
      {"0.00","0.25","0.50","0.80","1.00","1.50"}, {"0.00 (MAX)","0.25","0.50","0.80","1.00","1.50"} },
    { "ANTI-ALIASING",     "aa_mode",         "dvars",    "d2a2a59552643885", 4,
      {"-1","0","1","2"}, {"PRESET DEFAULT","OFF","SMAA","SGSR 2 (TEMPORAL)"} },
    { "SHADOW QUALITY",    "shadow_cascades", "dvars",    "6d194d6c7f21172e", 4,
      {"-1","1","2","3"}, {"PRESET DEFAULT","LOW","MEDIUM","HIGH"} },
    { "SHADER QUALITY",    "shader_quality",  "dvars",    "b96259c923b7ac85", 4,
      {"-1","0","1","2"}, {"PRESET DEFAULT","LOW","MEDIUM","HIGH"} },
    { "AMBIENT OCCLUSION", "ao_mode",         "dvars",    "a2745f0302a0d8df", 3,
      {"-1","0","1"}, {"PRESET DEFAULT","OFF","GT AO"} },
    { "ANISOTROPY",        "anisotropy",      "graphics", "anisotropy",       5,
      {"16","8","4","2","0"}, {"16X","8X","4X","2X","OFF"} },
    { "FIELD OF VIEW",     "fov",             "graphics", "fov",              7,
      {"60","70","80","90","100","110","120"}, {"60","70","80","90","100","110","120"} },
    { "3RD-PERSON CAMERA", "cam3p",           "game",     "cam3p",            2,
      {"0","1"}, {"OFF","ON"} },
    { "IN-MATCH HUD",      "hud_style",       "game",     "hud_style",        2,
      {"console","mobile"}, {"CONSOLE","MOBILE (TOUCH)"} },
};
#define N_GFX_ROWS ((int)(sizeof(GFX_ROWS) / sizeof(GFX_ROWS[0])))

static double ov_mono(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void ov_toast(const char *msg) {
    snprintf(g_toast, sizeof g_toast, "%s", msg ? msg : "");
    g_toast_until = ov_mono() + 3.5;
}

/* 1 = the player left this map out of the download. Not in rt.h: every generated file includes that and would be compiled again. */
extern int rt_target_map_missing(const char *map);
/* The command that starts the chosen match, or 0 when its map is not on this computer. */
static int ov_play(char *cmd, size_t n) {
    if (rt_target_map_missing(MAPS_ID[g_play_map])) {
        char msg[sizeof g_toast];
        snprintf(msg, sizeof msg, "%s IS NOT DOWNLOADED. ADD IT IN THE LAUNCHER.", MAPS_NM[g_play_map]);
        ov_toast(msg);
        return 0;
    }
    snprintf(cmd, n, "play:%s:%s:%d:%d:%d:%d", MAPS_ID[g_play_map], MODES_ID[g_play_mode],
             g_play_enemies, g_play_allies, g_play_diff, g_play_side);
    return 1;
}

/* ---------------- CPU / RAM telemetry for Perf HUD ---------------- */
static double g_cpu_pct;
static double g_ram_mb;
static double g_sys_last_t;
static double g_sys_last_cpu;

static void ov_sample_sys(void) {
    double now = ov_mono();
    if (now - g_sys_last_t < 0.5) return;
#ifdef __APPLE__
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        double ct = (double)ru.ru_utime.tv_sec + ru.ru_utime.tv_usec * 1e-6
                  + (double)ru.ru_stime.tv_sec + ru.ru_stime.tv_usec * 1e-6;
        if (g_sys_last_t > 0.0) {
            double dt = now - g_sys_last_t;
            if (dt > 0.01) g_cpu_pct = (ct - g_sys_last_cpu) / dt * 100.0;
        }
        g_sys_last_cpu = ct;
    }
    struct mach_task_basic_info ti;
    mach_msg_type_number_t cnt = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&ti, &cnt) == KERN_SUCCESS) {
        g_ram_mb = (double)ti.resident_size / (1024.0 * 1024.0);
    }
#elif !defined(_WIN32)
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        double ct = (double)ru.ru_utime.tv_sec + ru.ru_utime.tv_usec * 1e-6
                  + (double)ru.ru_stime.tv_sec + ru.ru_stime.tv_usec * 1e-6;
        if (g_sys_last_t > 0.0) {
            double dt = now - g_sys_last_t;
            if (dt > 0.01) g_cpu_pct = (ct - g_sys_last_cpu) / dt * 100.0;
        }
        g_sys_last_cpu = ct;
    }
    FILE *f = fopen("/proc/self/statm", "r");
    if (f) {
        long tot = 0, rss = 0;
        if (fscanf(f, "%ld %ld", &tot, &rss) == 2) g_ram_mb = (double)rss * (double)sysconf(_SC_PAGESIZE) / (1024.0 * 1024.0);
        fclose(f);
    }
#else
    PROCESS_MEMORY_COUNTERS pmc;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) {
        g_ram_mb = (double)pmc.WorkingSetSize / (1024.0 * 1024.0);
    }
#endif
    g_sys_last_t = now;
}

/* ---------------- Public visibility controls ---------------- */
int  rt_overlay_vk_visible(void)   { return g_perf_on || g_menu_open; }
int  rt_overlay_vk_perf_open(void) { return g_perf_on; }
int  rt_overlay_vk_menu_open(void) { return g_menu_open; }

void rt_overlay_vk_set_perf(int on) {
    g_perf_on = on ? 1 : 0;
    fprintf(stderr, "[overlay] perf HUD %s\n", g_perf_on ? "ON" : "OFF");
    fflush(stderr);
}
void rt_overlay_vk_toggle_perf(void) { rt_overlay_vk_set_perf(!g_perf_on); }

void rt_overlay_vk_toggle_menu(void) {
    pthread_mutex_lock(&g_ov_mu);
    g_menu_open = !g_menu_open;
    g_lan_edit_ip = 0;
    if (g_menu_open) {
        int side = rt_setting_int("game", "team_side", 0);
        g_play_side = side ? 1 : 0;
    }
    int open = g_menu_open;
    pthread_mutex_unlock(&g_ov_mu);
    fprintf(stderr, "[overlay] F10 menu %s\n", open ? "OPEN" : "CLOSED");
    fflush(stderr);
}

void rt_overlay_vk_close_menu(void) {
    if (!g_menu_open) return;
    pthread_mutex_lock(&g_ov_mu);
    g_menu_open = 0;
    g_lan_edit_ip = 0;
    pthread_mutex_unlock(&g_ov_mu);
    fprintf(stderr, "[overlay] F10 menu CLOSED\n");
    fflush(stderr);
}

/* ---------------- Software RGBA drawing primitives ---------------- */
typedef struct { uint8_t *px; int w, h; } Canvas;

static inline uint32_t rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24);
}

static void draw_rect(Canvas *cv, int x, int y, int w, int h, uint32_t col) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > cv->w ? cv->w : x + w;
    int y1 = y + h > cv->h ? cv->h : y + h;
    uint8_t sr = (uint8_t)(col & 255), sg = (uint8_t)((col >> 8) & 255), sb = (uint8_t)((col >> 16) & 255), sa = (uint8_t)((col >> 24) & 255);
    if (sa == 0) return;
    for (int py = y0; py < y1; py++) {
        uint8_t *row = cv->px + ((size_t)py * (size_t)cv->w + (size_t)x0) * 4;
        if (sa == 255) {
            for (int px = x0; px < x1; px++, row += 4) { row[0] = sr; row[1] = sg; row[2] = sb; row[3] = 255; }
        } else {
            uint32_t ia = 255 - sa;
            for (int px = x0; px < x1; px++, row += 4) {
                uint32_t da = row[3];
                if (da == 0) {
                    row[0] = sr; row[1] = sg; row[2] = sb; row[3] = sa;
                } else {
                    row[0] = (uint8_t)((sr * sa + row[0] * ia) / 255);
                    row[1] = (uint8_t)((sg * sa + row[1] * ia) / 255);
                    row[2] = (uint8_t)((sb * sa + row[2] * ia) / 255);
                    uint32_t oa = sa + (da * ia) / 255;
                    row[3] = (uint8_t)(oa > 255 ? 255 : oa);
                }
            }
        }
    }
}

static void draw_border(Canvas *cv, int x, int y, int w, int h, int t, uint32_t col) {
    draw_rect(cv, x, y, w, t, col);
    draw_rect(cv, x, y + h - t, w, t, col);
    draw_rect(cv, x, y + t, t, h - 2 * t, col);
    draw_rect(cv, x + w - t, y + t, t, h - 2 * t, col);
}

static void draw_text(Canvas *cv, int x, int y, int sc, uint32_t col, const char *s) {
    if (!s || sc < 1) return;
    int cx = x;
    uint8_t sr = (uint8_t)(col & 255), sg = (uint8_t)((col >> 8) & 255), sb = (uint8_t)((col >> 16) & 255), sa = (uint8_t)((col >> 24) & 255);
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '\n') { cx = x; y += 9 * sc; continue; }
        if (ch < 32 || ch > 126) ch = '?';
        const uint8_t *glyph = FONT8X8[ch - 32];
        for (int r = 0; r < 8; r++) {
            uint8_t bits = glyph[r];
            if (!bits) continue;
            for (int c = 0; c < 8; c++) {
                if (!(bits & (0x80u >> c))) continue;
                int px0 = cx + c * sc, py0 = y + r * sc;
                for (int dy = 0; dy < sc; dy++) {
                    int py = py0 + dy;
                    if (py < 0 || py >= cv->h) continue;
                    for (int dx = 0; dx < sc; dx++) {
                        int px = px0 + dx;
                        if (px < 0 || px >= cv->w) continue;
                        uint8_t *p = cv->px + ((size_t)py * (size_t)cv->w + (size_t)px) * 4;
                        p[0] = sr; p[1] = sg; p[2] = sb; p[3] = sa;
                    }
                }
            }
        }
        cx += 8 * sc;
    }
}

/* ---------------- Interactive hitboxes ---------------- */
typedef struct {
    int x, y, w, h;
    int kind;   /* 1=tab, 2=close, 3=gfx_prev, 4=gfx_next, 5=play_prev, 6=play_next, 7=play_launch, 8=play_lobby, 9=lan_act, 10=lan_ip, 11=lan_port_dec, 12=lan_port_inc */
    int idx;
} HitRect;

static HitRect g_hits[128];
static int     g_nhits;
static HitRect g_footer;

static void hit_add(int x, int y, int w, int h, int kind, int idx) {
    if (g_nhits < (int)(sizeof(g_hits) / sizeof(g_hits[0]))) {
        g_hits[g_nhits++] = (HitRect){ x, y, w, h, kind, idx };
    }
}

static int parse_double_strict(const char *s, double *out) {
    if (!s || !*s) return 0;
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s) return 0;
    while (*end == ' ' || *end == '\t') end++;
    if (*end != '\0') return 0;
    *out = v;
    return 1;
}

static int gfx_row_cur_idx(int r) {
    const GfxRow *row = &GFX_ROWS[r];
    if (!strcmp(row->key, "render_scale")) {
        int rs = rt_gfx_render_scale();
        if (rs == 0) rs = 100;
        for (int i = 0; i < row->n_opts; i++) if (atoi(row->vals[i]) == rs) return i;
        return 0;
    }
    if (!strcmp(row->key, "fps_limit")) {
        int fl = rt_gfx_fps_limit();
        for (int i = 0; i < row->n_opts; i++) if (atoi(row->vals[i]) == fl) return i;
        return 0;
    }
    if (!strcmp(row->key, "anisotropy")) {
        const char *ae = getenv("WZM_ANISOTROPY");
        const char *av = (ae && *ae) ? ae : rt_setting(row->sec, row->ini, NULL);
        int af;
        if (av && *av) {
            af = atoi(av);
        } else {
            const char *pe = getenv("WZM_GFX_PRESET");
            const char *pr = (pe && *pe) ? pe : rt_setting("graphics", "preset", "balanced");
            af = !strcmp(pr, "native60") ? 4 : !strcmp(pr, "balanced") ? 8 : 16;
        }
        if (af > 16) af = 16;
        if (af < 2) af = 0;
        for (int i = 0; i < row->n_opts; i++) if (atoi(row->vals[i]) == af) return i;
        return 0;
    }
    const char *def = row->vals[0];
    if (!strcmp(row->key, "preset")) def = "balanced";
    else if (!strcmp(row->key, "fsr_upscale")) def = "auto";
    else if (!strcmp(row->key, "fov")) def = "90";
    else if (!strcmp(row->key, "fsr_sharpness")) def = "0.25";
    const char *cur = rt_setting(row->sec, row->ini, def);
    if (!cur || !*cur) cur = def;
    double cur_num = 0.0;
    int cur_is_num = parse_double_strict(cur, &cur_num);
    for (int i = 0; i < row->n_opts; i++) {
        if (!strcmp(cur, row->vals[i])) return i;
        double val_num = 0.0;
        if (cur_is_num && parse_double_strict(row->vals[i], &val_num)) {
            if (fabs(cur_num - val_num) < 0.01) return i;
        }
    }
    return 0;
}

static void gfx_row_step(int r, int delta) {
    if (r < 0 || r >= N_GFX_ROWS) return;
    const GfxRow *row = &GFX_ROWS[r];
    int cur = gfx_row_cur_idx(r);
    int nxt = (cur + delta + row->n_opts) % row->n_opts;
    char cmd[128];
    snprintf(cmd, sizeof cmd, "%s=%s", row->key, row->vals[nxt]);
    rt_gfx_command(cmd);
    char msg[128];
    snprintf(msg, sizeof msg, "%s -> %s", row->label, row->names[nxt]);
    ov_toast(msg);
}

static void play_row_step(int r, int delta) {
    switch (r) {
    case 0: g_play_map = (g_play_map + delta + 7) % 7; break;
    case 1:
        g_play_mode = (g_play_mode + delta + N_MODES) % N_MODES;
        if (g_play_mode >= MODE_BR_FIRST) { if (g_play_enemies < 10) g_play_enemies = 20; if (g_play_allies > 3) g_play_allies = 0; }
        else if (g_play_mode == MODE_SURVIVAL) { g_play_allies = 0; if (g_play_enemies > 6) g_play_enemies = 6; }
        else { if (g_play_enemies > 6) g_play_enemies = 5; }
        break;
    case 2: {
        int max_e = (g_play_mode >= MODE_BR_FIRST) ? 40 : 6;
        int step = (g_play_mode >= MODE_BR_FIRST) ? 5 * delta : delta;
        g_play_enemies += step;
        if (g_play_enemies < 1) g_play_enemies = max_e;
        if (g_play_enemies > max_e) g_play_enemies = 1;
        break;
    }
    case 3: {
        int max_a = (g_play_mode == MODE_SURVIVAL) ? 0 : (g_play_mode >= MODE_BR_FIRST ? 3 : 6);
        if (max_a == 0) g_play_allies = 0;
        else { g_play_allies = (g_play_allies + delta + max_a + 1) % (max_a + 1); }
        break;
    }
    case 4: g_play_diff = (g_play_diff + delta + 4) % 4; break;
    case 5: {
        g_play_time_idx = (g_play_time_idx + delta + 5) % 5;
        char c[48]; snprintf(c, sizeof c, "rule_time=%d", TIME_VALS[g_play_time_idx]);
        rt_gfx_command(c);
        break;
    }
    case 6: {
        g_play_score_idx = (g_play_score_idx + delta + 6) % 6;
        char c[48]; snprintf(c, sizeof c, "rule_score=%d", SCORE_VALS[g_play_score_idx]);
        rt_gfx_command(c);
        break;
    }
    case 7: {
        g_play_side = (g_play_side + delta + 2) % 2;
        char c[48]; snprintf(c, sizeof c, "team_side=%d", g_play_side);
        rt_gfx_command(c);
        break;
    }
    default: break;
    }
}

static void ov_dispatch_lan(int act) {
    char cmd[128];
    if (act == 0) {
        snprintf(cmd, sizeof cmd, "lan:host:%d", g_lan_port);
        snprintf(g_lan_last, sizeof g_lan_last, "Hosting on UDP :%d", g_lan_port);
    } else if (act == 1) {
        snprintf(cmd, sizeof cmd, "lan:scan:%d", g_lan_port);
        snprintf(g_lan_last, sizeof g_lan_last, "Scanning LAN UDP 28960-28999...");
    } else if (act == 2) {
        snprintf(cmd, sizeof cmd, "lan:join:%s:%d", g_lan_ip, g_lan_port);
        snprintf(g_lan_last, sizeof g_lan_last, "Joining %s:%d...", g_lan_ip, g_lan_port);
    } else {
        snprintf(cmd, sizeof cmd, "lan:leave");
        snprintf(g_lan_last, sizeof g_lan_last, "Left LAN session");
    }
    rt_target_overlay_action(cmd);
    ov_toast(g_lan_last);
}

/* ---------------- Render Performance HUD + F10 Interactive Menu ---------------- */
static void render_perf_hud(Canvas *cv) {
    ov_sample_sys();
    double fps = 0, avg = 0, mx = 0;
    rt_vk_frame_stats2(&fps, &avg, &mx);
    int rw = 0, rh = 0, sw = 0, sh = 0;
    rt_vk_render_size(&rw, &rh);
    rt_vk_scene_size(&sw, &sh);
    if (sw <= 0 || sh <= 0) { sw = rw; sh = rh; }

    int px = 14, py = 14, pw = 368, ph = 144;
    draw_rect(cv, px, py, pw, ph, rgba(10, 14, 20, 218));
    draw_border(cv, px, py, pw, ph, 2, rgba(229, 193, 88, 220));
    draw_rect(cv, px + 2, py + 2, pw - 4, 24, rgba(26, 33, 45, 235));
    draw_text(cv, px + 10, py + 7, 2, rgba(229, 193, 88, 255), "WZM PERF HUD");
    draw_text(cv, px + pw - 92, py + 10, 1, rgba(154, 165, 180, 255), "SHIFT+F12");

    char line[128];
    uint32_t fcol = fps >= 50.0 ? rgba(74, 222, 128, 255) : fps >= 28.0 ? rgba(250, 204, 21, 255) : rgba(248, 113, 113, 255);
    snprintf(line, sizeof line, "FPS %5.1f  %.1fms (MAX %.1f)", fps, avg, mx);
    draw_text(cv, px + 10, py + 32, 1, fcol, line);

    snprintf(line, sizeof line, "SWAP %dx%d  3D %dx%d", g_win_w, g_win_h, sw, sh);
    draw_text(cv, px + 10, py + 48, 1, rgba(226, 232, 240, 255), line);

    snprintf(line, sizeof line, "CPU %4.0f%%  RAM %.0f MB  SCALE %d%%", g_cpu_pct, g_ram_mb, rt_gfx_render_scale() ? rt_gfx_render_scale() : 100);
    draw_text(cv, px + 10, py + 64, 1, rgba(176, 190, 208, 255), line);

    /* Frametime sparkline graph (0..50 ms) */
    int gx = px + 10, gy = py + 82, gw = pw - 20, gh = 52;
    draw_rect(cv, gx, gy, gw, gh, rgba(6, 9, 14, 235));
    draw_border(cv, gx, gy, gw, gh, 1, rgba(50, 62, 80, 220));
    int y16 = gy + gh - (int)(16.67 / 50.0 * gh);
    int y33 = gy + gh - (int)(33.33 / 50.0 * gh);
    draw_rect(cv, gx + 1, y16, gw - 2, 1, rgba(74, 222, 128, 80));
    draw_rect(cv, gx + 1, y33, gw - 2, 1, rgba(250, 204, 21, 80));
    float ft[180];
    int n = rt_vk_frame_times(ft, 170);
    if (n > 0) {
        int bar_w = gw / 170; if (bar_w < 2) bar_w = 2;
        int x0 = gx + gw - n * bar_w;
        for (int i = 0; i < n; i++) {
            float ms = ft[i];
            if (ms < 0.5f) ms = 0.5f;
            if (ms > 50.0f) ms = 50.0f;
            int bh = (int)(ms / 50.0f * (float)(gh - 2));
            if (bh < 2) bh = 2;
            uint32_t bc = ms <= 18.0f ? rgba(74, 222, 128, 225) : ms <= 34.0f ? rgba(250, 204, 21, 225) : rgba(248, 113, 113, 235);
            draw_rect(cv, x0 + i * bar_w, gy + gh - 1 - bh, bar_w > 1 ? bar_w - 1 : 1, bh, bc);
        }
    }
}

static void render_menu(Canvas *cv) {
    g_nhits = 0;
    /* Subtle full-screen dim so the panel pops cleanly over live 3D */
    draw_rect(cv, 0, 0, cv->w, cv->h, rgba(4, 6, 10, 110));

    int pw = cv->w >= 1040 ? 980 : cv->w - 40;
    int ph = cv->h >= 720 ? 670 : cv->h - 32;
    int px = (cv->w - pw) / 2;
    int py = (cv->h - ph) / 2;

    draw_rect(cv, px, py, pw, ph, rgba(12, 16, 23, 238));
    draw_border(cv, px, py, pw, ph, 2, rgba(229, 193, 88, 235));

    /* Header bar */
    draw_rect(cv, px + 2, py + 2, pw - 4, 42, rgba(20, 26, 36, 245));
    draw_text(cv, px + 18, py + 15, 2, rgba(229, 193, 88, 255), "WARZONE MOBILE // OVERLAY");
    int cx = px + pw - 44, cy = py + 8, cw = 34, ch = 28;
    int chov = (g_mx >= cx && g_mx < cx + cw && g_my >= cy && g_my < cy + ch);
    draw_rect(cv, cx, cy, cw, ch, chov ? rgba(220, 60, 60, 245) : rgba(45, 55, 72, 235));
    draw_text(cv, cx + 10, cy + 7, 2, rgba(255, 255, 255, 255), "X");
    hit_add(cx, cy, cw, ch, 2, 0);

    /* Tab bar */
    static const char *const TABS[3] = { "1. GRAPHICS", "2. PLAY / MATCH", "3. LAN" };
    int ty = py + 48, th = 36, tw = (pw - 24) / 3;
    for (int t = 0; t < 3; t++) {
        int tx = px + 12 + t * tw;
        int active = (g_tab == t);
        int hov = (g_mx >= tx && g_mx < tx + tw - 6 && g_my >= ty && g_my < ty + th);
        uint32_t bg = active ? rgba(229, 193, 88, 240) : hov ? rgba(38, 48, 64, 240) : rgba(22, 28, 38, 230);
        uint32_t fg = active ? rgba(12, 16, 23, 255) : rgba(220, 228, 238, 255);
        draw_rect(cv, tx, ty, tw - 6, th, bg);
        draw_border(cv, tx, ty, tw - 6, th, 1, active ? rgba(255, 235, 160, 255) : rgba(52, 64, 84, 220));
        draw_text(cv, tx + 14, ty + 10, 2, fg, TABS[t]);
        hit_add(tx, ty, tw - 6, th, 1, t);
    }

    int body_y = py + 92;
    int body_h = ph - 136;

    if (g_tab == 0) {
        /* GRAPHICS TAB: all 16 live INI controls + explicit SAVE INI button */
        int list_h = body_h - 44;
        int row_h = list_h / N_GFX_ROWS;
        if (row_h > 32) row_h = 32;
        if (row_h < 22) row_h = 22;
        int tscale = (row_h >= 26) ? 2 : 1;
        int th_px = tscale * 8;
        for (int r = 0; r < N_GFX_ROWS; r++) {
            int ry = body_y + r * row_h;
            int hov = (g_mx >= px + 16 && g_mx < px + pw - 16 && g_my >= ry && g_my < ry + row_h - 2);
            int sel = (g_sel_row == r);
            uint32_t bg = sel ? rgba(36, 46, 62, 235) : hov ? rgba(28, 36, 48, 225) : ((r & 1) ? rgba(17, 22, 31, 210) : rgba(14, 18, 26, 210));
            draw_rect(cv, px + 16, ry, pw - 32, row_h - 2, bg);
            draw_text(cv, px + 28, ry + (row_h - 2 - th_px) / 2, tscale, rgba(226, 232, 240, 255), GFX_ROWS[r].label);

            int vw = 370, vx = px + pw - vw - 22, vh = row_h - 4;
            int cur = gfx_row_cur_idx(r);
            draw_rect(cv, vx, ry + 1, 34, vh, rgba(38, 48, 66, 235));
            draw_text(cv, vx + 10, ry + (row_h - 2 - th_px) / 2, tscale, rgba(229, 193, 88, 255), "<");
            hit_add(vx, ry + 1, 34, vh, 3, r);

            draw_rect(cv, vx + 36, ry + 1, vw - 72, vh, rgba(22, 29, 40, 240));
            draw_text(cv, vx + 46, ry + (row_h - 2 - th_px) / 2, tscale, rgba(255, 255, 255, 255), GFX_ROWS[r].names[cur]);
            hit_add(vx + 36, ry + 1, vw - 72, vh, 4, r);

            draw_rect(cv, vx + vw - 34, ry + 1, 34, vh, rgba(38, 48, 66, 235));
            draw_text(cv, vx + vw - 24, ry + (row_h - 2 - th_px) / 2, tscale, rgba(229, 193, 88, 255), ">");
            hit_add(vx + vw - 34, ry + 1, 34, vh, 4, r);
            hit_add(px + 16, ry, pw - 32, row_h - 2, 4, r);
        }
        int sy = body_y + N_GFX_ROWS * row_h + 6;
        int sw_btn = 240, sh_btn = 34, sx = px + pw - sw_btn - 22;
        int shov = (g_mx >= sx && g_mx < sx + sw_btn && g_my >= sy && g_my < sy + sh_btn);
        draw_rect(cv, sx, sy, sw_btn, sh_btn, shov ? rgba(245, 210, 100, 250) : rgba(229, 193, 88, 240));
        draw_border(cv, sx, sy, sw_btn, sh_btn, 1, rgba(255, 240, 180, 255));
        draw_text(cv, sx + 48, sy + 9, 2, rgba(12, 16, 23, 255), "SAVE INI");
        hit_add(sx, sy, sw_btn, sh_btn, 13, 0);
        draw_text(cv, px + 24, sy + 11, 1, rgba(154, 165, 180, 255), "CHANGES APPLY LIVE & PERSIST TO wzm_settings.ini");
    } else if (g_tab == 1) {
        /* PLAY / MATCH HUB TAB */
        static const char *const LABELS[8] = {
            "MAP", "GAME MODE", "ENEMY BOTS", "ALLY BOTS",
            "BOT DIFFICULTY", "TIME LIMIT", "SCORE LIMIT", "TEAM / SIDE"
        };
        char vals[8][64];
        snprintf(vals[0], sizeof vals[0], "%s", MAPS_NM[g_play_map]);
        snprintf(vals[1], sizeof vals[1], "%s", MODES_NM[g_play_mode]);
        snprintf(vals[2], sizeof vals[2], "%d", g_play_enemies);
        snprintf(vals[3], sizeof vals[3], "%d", g_play_allies);
        snprintf(vals[4], sizeof vals[4], "%s", DIFF_NM[g_play_diff]);
        snprintf(vals[5], sizeof vals[5], "%s", TIME_NM[g_play_time_idx]);
        snprintf(vals[6], sizeof vals[6], "%s", SCORE_NM[g_play_score_idx]);
        snprintf(vals[7], sizeof vals[7], "%s", SIDE_NM[g_play_side]);

        int row_h = 44;
        for (int r = 0; r < 8; r++) {
            int ry = body_y + r * row_h;
            int hov = (g_mx >= px + 16 && g_mx < px + pw - 16 && g_my >= ry && g_my < ry + row_h - 4);
            int sel = (g_sel_row == r);
            uint32_t bg = sel ? rgba(36, 46, 62, 235) : hov ? rgba(28, 36, 48, 225) : ((r & 1) ? rgba(17, 22, 31, 210) : rgba(14, 18, 26, 210));
            draw_rect(cv, px + 16, ry, pw - 32, row_h - 4, bg);
            draw_text(cv, px + 28, ry + 12, 2, rgba(226, 232, 240, 255), LABELS[r]);

            int vx = px + pw - 390, vw = 360, vh = row_h - 10;
            draw_rect(cv, vx, ry + 3, 40, vh, rgba(38, 48, 66, 235));
            draw_text(cv, vx + 13, ry + 12, 2, rgba(229, 193, 88, 255), "<");
            hit_add(vx, ry + 3, 40, vh, 5, r);

            draw_rect(cv, vx + 42, ry + 3, vw - 84, vh, rgba(22, 29, 40, 240));
            draw_text(cv, vx + 52, ry + 12, 2, rgba(255, 255, 255, 255), vals[r]);
            hit_add(vx + 42, ry + 3, vw - 84, vh, 6, r);

            draw_rect(cv, vx + vw - 40, ry + 3, 40, vh, rgba(38, 48, 66, 235));
            draw_text(cv, vx + vw - 27, ry + 12, 2, rgba(229, 193, 88, 255), ">");
            hit_add(vx + vw - 40, ry + 3, 40, vh, 6, r);
            hit_add(px + 16, ry, pw - 32, row_h - 4, 6, r);
        }

        /* Launch & Return-to-Lobby buttons */
        int by = body_y + 8 * row_h + 16;
        int lw = 340, lh = 48;
        int lx = px + 24;
        int lhov = (g_mx >= lx && g_mx < lx + lw && g_my >= by && g_my < by + lh);
        draw_rect(cv, lx, by, lw, lh, lhov ? rgba(245, 210, 100, 250) : rgba(229, 193, 88, 240));
        draw_border(cv, lx, by, lw, lh, 2, rgba(255, 240, 180, 255));
        draw_text(cv, lx + 72, by + 16, 2, rgba(12, 16, 23, 255), "LAUNCH MATCH");
        hit_add(lx, by, lw, lh, 7, 0);

        int rx = lx + lw + 24, rw2 = 280;
        int rhov = (g_mx >= rx && g_mx < rx + rw2 && g_my >= by && g_my < by + lh);
        int rsel = (g_sel_row == ROW_LOBBY);
        draw_rect(cv, rx, by, rw2, lh, rhov ? rgba(62, 76, 98, 240) : rgba(36, 46, 62, 235));
        draw_border(cv, rx, by, rw2, lh, rsel ? 3 : 1, rsel ? rgba(255, 255, 255, 255) : rgba(100, 118, 145, 235));
        draw_text(cv, rx + 26, by + 16, 2, rgba(235, 240, 248, 255), "RETURN TO LOBBY");
        hit_add(rx, by, rw2, lh, 8, 0);
    } else {
        /* LAN TAB */
        int y = body_y + 10;
        draw_text(cv, px + 24, y, 2, rgba(229, 193, 88, 255), "LOCAL AREA NETWORK (UDP 28960-28999)");
        y += 38;

        /* Target IP box */
        draw_text(cv, px + 24, y + 10, 2, rgba(210, 220, 235, 255), "TARGET IP:");
        int ix = px + 220, iw = 320, ih = 38;
        draw_rect(cv, ix, y, iw, ih, g_lan_edit_ip ? rgba(38, 52, 74, 245) : rgba(22, 29, 40, 240));
        draw_border(cv, ix, y, iw, ih, 2, g_lan_edit_ip ? rgba(229, 193, 88, 255) : rgba(64, 78, 102, 230));
        char ipdisp[64];
        snprintf(ipdisp, sizeof ipdisp, "%s%s", g_lan_ip, g_lan_edit_ip ? "_" : "");
        draw_text(cv, ix + 12, y + 11, 2, rgba(255, 255, 255, 255), ipdisp);
        hit_add(ix, y, iw, ih, 10, 0);
        draw_text(cv, ix + iw + 16, y + 13, 1, rgba(154, 165, 180, 255), "(CLICK TO TYPE IP)");
        y += 52;

        /* UDP Port picker (28960..28999) */
        draw_text(cv, px + 24, y + 10, 2, rgba(210, 220, 235, 255), "UDP PORT:");
        draw_rect(cv, ix, y, 42, ih, rgba(38, 48, 66, 235));
        draw_text(cv, ix + 14, y + 11, 2, rgba(229, 193, 88, 255), "-");
        hit_add(ix, y, 42, ih, 11, 0);
        draw_rect(cv, ix + 44, y, 140, ih, rgba(22, 29, 40, 240));
        char pstr[16]; snprintf(pstr, sizeof pstr, "%d", g_lan_port);
        draw_text(cv, ix + 68, y + 11, 2, rgba(255, 255, 255, 255), pstr);
        draw_rect(cv, ix + 186, y, 42, ih, rgba(38, 48, 66, 235));
        draw_text(cv, ix + 200, y + 11, 2, rgba(229, 193, 88, 255), "+");
        hit_add(ix + 186, y, 42, ih, 12, 0);
        y += 62;

        /* 4 LAN action buttons: HOST, SCAN, JOIN, LEAVE */
        static const char *const LBTNS[4] = { "HOST", "SCAN", "JOIN", "LEAVE" };
        int bw = (pw - 48 - 3 * 14) / 4, bh = 46;
        for (int i = 0; i < 4; i++) {
            int bx = px + 24 + i * (bw + 14);
            int hov = (g_mx >= bx && g_mx < bx + bw && g_my >= y && g_my < y + bh);
            uint32_t bg = (i == 0) ? (hov ? rgba(245, 210, 100, 250) : rgba(229, 193, 88, 240))
                        : (i == 3) ? (hov ? rgba(190, 58, 58, 245) : rgba(135, 42, 42, 235))
                        : (hov ? rgba(58, 76, 104, 245) : rgba(36, 48, 66, 235));
            uint32_t fg = (i == 0) ? rgba(12, 16, 23, 255) : rgba(245, 248, 252, 255);
            draw_rect(cv, bx, y, bw, bh, bg);
            int sel = (g_sel_row == i);
            draw_border(cv, bx, y, bw, bh, sel ? 3 : 1, sel ? rgba(255, 255, 255, 255) : rgba(120, 138, 165, 220));
            draw_text(cv, bx + (bw - (int)strlen(LBTNS[i]) * 16) / 2, y + 15, 2, fg, LBTNS[i]);
            hit_add(bx, y, bw, bh, 9, i);
        }
        y += 68;

        /* Live Session Status Panel */
        int sh = body_y + body_h - y - 8;
        if (sh < 100) sh = 100;
        draw_rect(cv, px + 24, y, pw - 48, sh, rgba(8, 11, 16, 235));
        draw_border(cv, px + 24, y, pw - 48, sh, 1, rgba(56, 70, 92, 230));
        draw_text(cv, px + 36, y + 12, 2, rgba(229, 193, 88, 255), "SESSION STATUS");
        char status[256] = {0};
        rt_target_overlay_status(status, sizeof status);
        draw_text(cv, px + 36, y + 40, 2, rgba(74, 222, 128, 255), status[0] ? status : "OFFLINE READY");
        draw_text(cv, px + 36, y + 70, 2, rgba(176, 190, 208, 255), g_lan_last);
    }

    /* Footer bar */
    int fy = py + ph - 40;
    g_footer = (HitRect){ px + 2, fy, pw - 4, 38, 0, 0 };
    draw_rect(cv, px + 2, fy, pw - 4, 38, rgba(18, 24, 34, 245));
    if (g_toast[0] && ov_mono() < g_toast_until) {
        draw_text(cv, px + 18, fy + 11, 2, rgba(74, 222, 128, 255), g_toast);
    } else {
        char st[160] = {0};
        rt_target_overlay_status(st, sizeof st);
        draw_text(cv, px + 18, fy + 14, 1, rgba(164, 176, 194, 255),
                  st[0] ? st : "F10 / ESC: CLOSE   SHIFT+F12: PERF HUD   ARROWS / CLICK: EDIT");
    }
}

/* ---------------- Input routing ---------------- */
static void map_drawable_to_ov(int dx, int dy, int *ox, int *oy) {
    int ww = g_win_w > 0 ? g_win_w : 1;
    int wh = g_win_h > 0 ? g_win_h : 1;
    *ox = (int)((int64_t)dx * g_ov_w / ww);
    *oy = (int)((int64_t)dy * g_ov_h / wh);
}

int rt_overlay_vk_mouse_move(int x, int y) {
    if (!g_menu_open) return 0;
    pthread_mutex_lock(&g_ov_mu);
    map_drawable_to_ov(x, y, &g_mx, &g_my);
    pthread_mutex_unlock(&g_ov_mu);
    return 1;
}

int rt_overlay_vk_mouse_wheel(int dy) {
    if (!g_menu_open) return 0;
    pthread_mutex_lock(&g_ov_mu);
    int maxr = (g_tab == 0) ? N_GFX_ROWS : (g_tab == 1 ? ROW_LOBBY + 1 : 4);
    g_sel_row = (g_sel_row - (dy > 0 ? 1 : -1) + maxr) % maxr;
    pthread_mutex_unlock(&g_ov_mu);
    return 1;
}

int rt_overlay_vk_mouse_button(int button, int down, int x, int y) {
    if (!g_menu_open) return 0;
    pthread_mutex_lock(&g_ov_mu);
    map_drawable_to_ov(x, y, &g_mx, &g_my);
    if (!down || button != 1) { pthread_mutex_unlock(&g_ov_mu); return 1; }

    int hit_kind = 0, hit_idx = 0;
    int in_footer = g_mx >= g_footer.x && g_mx < g_footer.x + g_footer.w &&
                    g_my >= g_footer.y && g_my < g_footer.y + g_footer.h;
    for (int i = 0; i < g_nhits && !in_footer; i++) {
        HitRect *h = &g_hits[i];
        if (g_mx >= h->x && g_mx < h->x + h->w && g_my >= h->y && g_my < h->y + h->h) {
            hit_kind = h->kind; hit_idx = h->idx; break;
        }
    }
    if (hit_kind != 10) g_lan_edit_ip = 0;

    char action_cmd[160] = {0};
    int close_after = 0;
    switch (hit_kind) {
    case 1: g_tab = hit_idx; g_sel_row = 0; break;
    case 2: close_after = 1; break;
    case 3: g_sel_row = hit_idx; gfx_row_step(hit_idx, -1); break;
    case 4: g_sel_row = hit_idx; gfx_row_step(hit_idx, +1); break;
    case 5: g_sel_row = hit_idx; play_row_step(hit_idx, -1); break;
    case 6: g_sel_row = hit_idx; play_row_step(hit_idx, +1); break;
    case 7:
        close_after = ov_play(action_cmd, sizeof action_cmd);
        break;
    case 8:
        snprintf(action_cmd, sizeof action_cmd, "lobby");
        close_after = 1;
        break;
    case 9: ov_dispatch_lan(hit_idx); break;
    case 10: g_lan_edit_ip = 1; break;
    case 11: g_lan_port = (g_lan_port <= 28960) ? 28999 : (g_lan_port - 1); break;
    case 12: g_lan_port = (g_lan_port >= 28999) ? 28960 : (g_lan_port + 1); break;
    case 13: {
        extern void rt_settings_save(void);
        rt_settings_save();
        snprintf(g_toast, sizeof g_toast, "SAVED wzm_settings.ini");
        g_toast_until = ov_mono() + 2.5;
        fprintf(stderr, "[overlay] saved wzm_settings.ini\n");
        fflush(stderr);
        break;
    }
    default: break;
    }
    if (close_after) { g_menu_open = 0; g_lan_edit_ip = 0; }
    pthread_mutex_unlock(&g_ov_mu);

    if (action_cmd[0]) {
        fprintf(stderr, "[overlay] action: %s\n", action_cmd);
        fflush(stderr);
        rt_target_overlay_action(action_cmd);
    }
    return 1;
}

int rt_overlay_vk_key(int vk, int down, int ch) {
    if (!g_menu_open) return 0;
    if (!down) return 1; /* consume key releases while open so Esc/keys never leak to game */
    pthread_mutex_lock(&g_ov_mu);
    if (vk == 0x1B) { /* VK_ESCAPE */
        if (g_lan_edit_ip) g_lan_edit_ip = 0;
        else { g_menu_open = 0; fprintf(stderr, "[overlay] F10 menu CLOSED (Esc)\n"); fflush(stderr); }
        pthread_mutex_unlock(&g_ov_mu);
        return 1;
    }
    if (g_tab == 2 && g_lan_edit_ip) {
        size_t L = strlen(g_lan_ip);
        if (vk == 0x08 && L > 0) g_lan_ip[L - 1] = 0;
        else if (vk == 0x0D) g_lan_edit_ip = 0;
        else if (ch && (isdigit(ch) || ch == '.') && L + 1 < sizeof g_lan_ip) { g_lan_ip[L] = (char)ch; g_lan_ip[L + 1] = 0; }
        pthread_mutex_unlock(&g_ov_mu);
        return 1;
    }
    char action_cmd[160] = {0};
    int maxr = (g_tab == 0) ? N_GFX_ROWS : (g_tab == 1 ? ROW_LOBBY + 1 : 4);
    if (vk == 0x09) { g_tab = (g_tab + 1) % 3; g_sel_row = 0; }               /* Tab */
    else if (vk == 0x21 || vk == 0x22) { g_tab = (g_tab + (vk == 0x21 ? 2 : 1)) % 3; g_sel_row = 0; }   /* Page Up / Down: LB / RB */
    else if (vk == '1') { g_tab = 0; g_sel_row = 0; }
    else if (vk == '2') { g_tab = 1; g_sel_row = 0; }
    else if (vk == '3') { g_tab = 2; g_sel_row = 0; }
    else if (vk == 0x26) g_sel_row = (g_sel_row - 1 + maxr) % maxr;           /* Up */
    else if (vk == 0x28) g_sel_row = (g_sel_row + 1) % maxr;                  /* Down */
    else if (vk == 0x25) {                                                     /* Left */
        if (g_tab == 0) gfx_row_step(g_sel_row, -1);
        else if (g_tab == 1) play_row_step(g_sel_row, -1);
        else if (g_tab == 2) g_lan_port = (g_lan_port <= 28960) ? 28999 : (g_lan_port - 1);
    } else if (vk == 0x27) {                                                   /* Right */
        if (g_tab == 0) gfx_row_step(g_sel_row, +1);
        else if (g_tab == 1) play_row_step(g_sel_row, +1);
        else if (g_tab == 2) g_lan_port = (g_lan_port >= 28999) ? 28960 : (g_lan_port + 1);
    } else if (vk == 0x0D || vk == 0x20) {                                     /* Enter / Space */
        if (g_tab == 0) gfx_row_step(g_sel_row, +1);
        else if (g_tab == 1 && g_sel_row == ROW_LOBBY) {
            snprintf(action_cmd, sizeof action_cmd, "lobby");
            g_menu_open = 0;
        } else if (g_tab == 1) {
            if (ov_play(action_cmd, sizeof action_cmd)) g_menu_open = 0;
        } else if (g_tab == 2) {
            ov_dispatch_lan(g_sel_row % 4);
        }
    }
    pthread_mutex_unlock(&g_ov_mu);
    if (action_cmd[0]) {
        fprintf(stderr, "[overlay] action: %s\n", action_cmd);
        fflush(stderr);
        rt_target_overlay_action(action_cmd);
    }
    return 1;
}

/* ---------------- Vulkan overlay resources & present-time compositing ---------------- */
#define OV_MAX_SC_IMGS 16
typedef int32_t VkResult_;
typedef VkResult_ (*PFN_VkCreate)(void *, void *, void *, uint64_t *);

typedef struct {
    void    *dev;
    OvVkFns  fns;
    uint64_t sc;
    uint32_t ww, wh, fmt, n_imgs;
    uint32_t ow, oh, tex_fmt;
    uint64_t stg_buf, stg_mem;
    void    *stg_ptr;
    uint64_t tex_img, tex_mem, tex_view, sampler;
    uint64_t dsl, dpool, dset, playout, rpass, pipe;
    uint64_t sc_views[OV_MAX_SC_IMGS];
    uint64_t sc_fbs[OV_MAX_SC_IMGS];
    int      tex_inited;
    int      ready;
} OvVkState;

static OvVkState g_vk;

#define OVF(name) (g_vk.fns.get_export(name))

static void ov_vk_barrier(void *cmd, uint64_t img, uint32_t src_acc, uint32_t dst_acc,
                          uint32_t oldl, uint32_t newl, uint32_t src_stage, uint32_t dst_stage) {
    uint8_t b[72]; memset(b, 0, sizeof b);
    *(int32_t *)b = 45; /* VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER */
    *(uint32_t *)(b + 16) = src_acc; *(uint32_t *)(b + 20) = dst_acc;
    *(uint32_t *)(b + 24) = oldl;    *(uint32_t *)(b + 28) = newl;
    *(uint32_t *)(b + 32) = ~0u;     *(uint32_t *)(b + 36) = ~0u;
    *(uint64_t *)(b + 40) = img;
    *(uint32_t *)(b + 48) = 1; *(uint32_t *)(b + 56) = 1; *(uint32_t *)(b + 64) = 1;
    ((void (*)(void *, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))
     OVF("vkCmdPipelineBarrier"))(cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, b);
}

void rt_overlay_vk_destroy(void) {
    if (!g_vk.dev || !g_vk.fns.get_export) return;
    void *dev = g_vk.dev;
    void (*wait_idle)(void *) = (void (*)(void *))OVF("vkDeviceWaitIdle");
    if (wait_idle) wait_idle(dev);
    typedef void (*PFN_Des)(void *, uint64_t, void *);
    PFN_Des d_fb  = (PFN_Des)OVF("vkDestroyFramebuffer");
    PFN_Des d_iv  = (PFN_Des)OVF("vkDestroyImageView");
    PFN_Des d_pl  = (PFN_Des)OVF("vkDestroyPipeline");
    PFN_Des d_rp  = (PFN_Des)OVF("vkDestroyRenderPass");
    PFN_Des d_plo = (PFN_Des)OVF("vkDestroyPipelineLayout");
    PFN_Des d_dp  = (PFN_Des)OVF("vkDestroyDescriptorPool");
    PFN_Des d_dsl = (PFN_Des)OVF("vkDestroyDescriptorSetLayout");
    PFN_Des d_smp = (PFN_Des)OVF("vkDestroySampler");
    PFN_Des d_img = (PFN_Des)OVF("vkDestroyImage");
    PFN_Des d_buf = (PFN_Des)OVF("vkDestroyBuffer");
    PFN_Des d_mem = (PFN_Des)OVF("vkFreeMemory");
    for (uint32_t i = 0; i < g_vk.n_imgs && i < OV_MAX_SC_IMGS; i++) {
        if (g_vk.sc_fbs[i] && d_fb) d_fb(dev, g_vk.sc_fbs[i], NULL);
        if (g_vk.sc_views[i] && d_iv) d_iv(dev, g_vk.sc_views[i], NULL);
    }
    if (g_vk.pipe && d_pl) d_pl(dev, g_vk.pipe, NULL);
    if (g_vk.rpass && d_rp) d_rp(dev, g_vk.rpass, NULL);
    if (g_vk.playout && d_plo) d_plo(dev, g_vk.playout, NULL);
    if (g_vk.dpool && d_dp) d_dp(dev, g_vk.dpool, NULL);
    if (g_vk.dsl && d_dsl) d_dsl(dev, g_vk.dsl, NULL);
    if (g_vk.sampler && d_smp) d_smp(dev, g_vk.sampler, NULL);
    if (g_vk.tex_view && d_iv) d_iv(dev, g_vk.tex_view, NULL);
    if (g_vk.tex_img && d_img) d_img(dev, g_vk.tex_img, NULL);
    if (g_vk.tex_mem && d_mem) d_mem(dev, g_vk.tex_mem, NULL);
    if (g_vk.stg_ptr) ((void (*)(void *, uint64_t))OVF("vkUnmapMemory"))(dev, g_vk.stg_mem);
    if (g_vk.stg_buf && d_buf) d_buf(dev, g_vk.stg_buf, NULL);
    if (g_vk.stg_mem && d_mem) d_mem(dev, g_vk.stg_mem, NULL);
    memset(&g_vk, 0, sizeof g_vk);
}

static int ov_vk_init(const OvVkFns *fns, void *dev, uint64_t sc,
                      const uint64_t *real_imgs, uint32_t n_imgs,
                      uint32_t ww, uint32_t wh, uint32_t fmt) {
    if (g_vk.ready && g_vk.dev == dev && g_vk.sc == sc &&
        g_vk.ww == ww && g_vk.wh == wh && g_vk.fmt == fmt && g_vk.n_imgs == n_imgs) {
        return 1;
    }
    rt_overlay_vk_destroy();
    if (!dev || !fns || !fns->get_export || !fns->mem_type || !ww || !wh || !n_imgs) return 0;
    if (n_imgs > OV_MAX_SC_IMGS) n_imgs = OV_MAX_SC_IMGS;

    g_vk.dev = dev; g_vk.fns = *fns; g_vk.sc = sc;
    g_vk.ww = ww; g_vk.wh = wh; g_vk.fmt = fmt; g_vk.n_imgs = n_imgs;

    /* Choose logical overlay resolution: 2x crisp pixel-doubling on Retina HiDPI displays */
    uint32_t ow = (ww >= 2000 && wh >= 1100) ? (ww / 2) : ww;
    uint32_t oh = (ww >= 2000 && wh >= 1100) ? (wh / 2) : wh;
    if (ow < 640) ow = ww;
    if (oh < 360) oh = wh;
    g_vk.ow = ow; g_vk.oh = oh;
    g_vk.tex_fmt = (fmt == 43 || fmt == 50) ? 43u /* R8G8B8A8_SRGB */ : 37u /* R8G8B8A8_UNORM */;
    g_win_w = (int)ww; g_win_h = (int)wh;
    g_ov_w = (int)ow; g_ov_h = (int)oh;

    /* 1. Staging buffer (host-visible coherent) */
    uint64_t bsz = (uint64_t)ow * (uint64_t)oh * 4ull;
    uint8_t bci[56]; memset(bci, 0, sizeof bci);
    *(int32_t *)bci = 12; *(uint64_t *)(bci + 24) = bsz; *(uint32_t *)(bci + 32) = 1; /* TRANSFER_SRC */
    if (((PFN_VkCreate)OVF("vkCreateBuffer"))(dev, bci, NULL, &g_vk.stg_buf) != 0) goto fail;
    uint64_t rq[3]; ((void (*)(void *, uint64_t, void *))OVF("vkGetBufferMemoryRequirements"))(dev, g_vk.stg_buf, rq);
    int mt = fns->mem_type((uint32_t)rq[2], 2 | 4); /* HOST_VISIBLE | HOST_COHERENT */
    if (mt < 0) goto fail;
    uint8_t mai[32]; memset(mai, 0, sizeof mai);
    *(int32_t *)mai = 5; *(uint64_t *)(mai + 16) = rq[0]; *(uint32_t *)(mai + 24) = (uint32_t)mt;
    if (((PFN_VkCreate)OVF("vkAllocateMemory"))(dev, mai, NULL, &g_vk.stg_mem) != 0) goto fail;
    if (((VkResult_ (*)(void *, uint64_t, uint64_t, uint64_t))OVF("vkBindBufferMemory"))(dev, g_vk.stg_buf, g_vk.stg_mem, 0) != 0) goto fail;
    if (((VkResult_ (*)(void *, uint64_t, uint64_t, uint64_t, uint32_t, void **))OVF("vkMapMemory"))(dev, g_vk.stg_mem, 0, bsz, 0, &g_vk.stg_ptr) != 0) goto fail;

    /* 2. Overlay texture VkImage + VkImageView + VkSampler */
    uint8_t ici[88]; memset(ici, 0, sizeof ici);
    *(int32_t *)ici = 14; *(uint32_t *)(ici + 20) = 1 /* 2D */; *(uint32_t *)(ici + 24) = g_vk.tex_fmt;
    *(uint32_t *)(ici + 28) = ow; *(uint32_t *)(ici + 32) = oh; *(uint32_t *)(ici + 36) = 1;
    *(uint32_t *)(ici + 40) = 1; *(uint32_t *)(ici + 44) = 1; *(uint32_t *)(ici + 48) = 1;
    *(uint32_t *)(ici + 56) = 2 | 4; /* TRANSFER_DST | SAMPLED */
    if (((PFN_VkCreate)OVF("vkCreateImage"))(dev, ici, NULL, &g_vk.tex_img) != 0) goto fail;
    ((void (*)(void *, uint64_t, void *))OVF("vkGetImageMemoryRequirements"))(dev, g_vk.tex_img, rq);
    int dmt = fns->mem_type((uint32_t)rq[2], 1); if (dmt < 0) dmt = fns->mem_type((uint32_t)rq[2], 0);
    if (dmt < 0) goto fail;
    memset(mai, 0, sizeof mai); *(int32_t *)mai = 5; *(uint64_t *)(mai + 16) = rq[0]; *(uint32_t *)(mai + 24) = (uint32_t)dmt;
    if (((PFN_VkCreate)OVF("vkAllocateMemory"))(dev, mai, NULL, &g_vk.tex_mem) != 0) goto fail;
    if (((VkResult_ (*)(void *, uint64_t, uint64_t, uint64_t))OVF("vkBindImageMemory"))(dev, g_vk.tex_img, g_vk.tex_mem, 0) != 0) goto fail;

    uint8_t ivci[80]; memset(ivci, 0, sizeof ivci);
    *(int32_t *)ivci = 15; *(uint64_t *)(ivci + 24) = g_vk.tex_img; *(uint32_t *)(ivci + 32) = 1;
    *(uint32_t *)(ivci + 36) = g_vk.tex_fmt; *(uint32_t *)(ivci + 56) = 1; *(uint32_t *)(ivci + 64) = 1; *(uint32_t *)(ivci + 72) = 1;
    if (((PFN_VkCreate)OVF("vkCreateImageView"))(dev, ivci, NULL, &g_vk.tex_view) != 0) goto fail;

    uint8_t sci[80]; memset(sci, 0, sizeof sci);
    uint32_t filt = (ww == ow * 2 && wh == oh * 2) ? 0u /* NEAREST crisp Retina */ : 1u /* LINEAR */;
    *(int32_t *)sci = 31; *(uint32_t *)(sci + 20) = filt; *(uint32_t *)(sci + 24) = filt;
    *(uint32_t *)(sci + 32) = 2; *(uint32_t *)(sci + 36) = 2; *(uint32_t *)(sci + 40) = 2; /* CLAMP_TO_EDGE */
    if (((PFN_VkCreate)OVF("vkCreateSampler"))(dev, sci, NULL, &g_vk.sampler) != 0) goto fail;

    /* 3. Descriptor Set Layout, Pool, Set, Pipeline Layout */
    uint8_t dslb[24]; memset(dslb, 0, sizeof dslb);
    *(uint32_t *)(dslb + 0) = 0; *(uint32_t *)(dslb + 4) = 1 /* COMBINED_IMAGE_SAMPLER */;
    *(uint32_t *)(dslb + 8) = 1; *(uint32_t *)(dslb + 12) = 0x10 /* FRAGMENT_BIT */;
    uint8_t dslci[32]; memset(dslci, 0, sizeof dslci);
    *(int32_t *)dslci = 32; *(uint32_t *)(dslci + 20) = 1; *(uint64_t *)(dslci + 24) = (uint64_t)(uintptr_t)dslb;
    if (((PFN_VkCreate)OVF("vkCreateDescriptorSetLayout"))(dev, dslci, NULL, &g_vk.dsl) != 0) goto fail;

    uint8_t dps[8]; *(uint32_t *)(dps + 0) = 1; *(uint32_t *)(dps + 4) = 1;
    uint8_t dpci[40]; memset(dpci, 0, sizeof dpci);
    *(int32_t *)dpci = 33; *(uint32_t *)(dpci + 20) = 1; *(uint32_t *)(dpci + 24) = 1; *(uint64_t *)(dpci + 32) = (uint64_t)(uintptr_t)dps;
    if (((PFN_VkCreate)OVF("vkCreateDescriptorPool"))(dev, dpci, NULL, &g_vk.dpool) != 0) goto fail;

    uint8_t dsai[40]; memset(dsai, 0, sizeof dsai);
    *(int32_t *)dsai = 34; *(uint64_t *)(dsai + 16) = g_vk.dpool; *(uint32_t *)(dsai + 24) = 1; *(uint64_t *)(dsai + 32) = (uint64_t)(uintptr_t)&g_vk.dsl;
    if (((VkResult_ (*)(void *, void *, uint64_t *))OVF("vkAllocateDescriptorSets"))(dev, dsai, &g_vk.dset) != 0) goto fail;

    uint8_t dii[24]; memset(dii, 0, sizeof dii);
    *(uint64_t *)(dii + 0) = g_vk.sampler; *(uint64_t *)(dii + 8) = g_vk.tex_view; *(uint32_t *)(dii + 16) = 5 /* SHADER_READ_ONLY_OPTIMAL */;
    uint8_t wds[64]; memset(wds, 0, sizeof wds);
    *(int32_t *)wds = 35; *(uint64_t *)(wds + 16) = g_vk.dset; *(uint32_t *)(wds + 24) = 0;
    *(uint32_t *)(wds + 32) = 1; *(uint32_t *)(wds + 36) = 1; *(uint64_t *)(wds + 40) = (uint64_t)(uintptr_t)dii;
    ((void (*)(void *, uint32_t, void *, uint32_t, void *))OVF("vkUpdateDescriptorSets"))(dev, 1, wds, 0, NULL);

    uint8_t plci[48]; memset(plci, 0, sizeof plci);
    *(int32_t *)plci = 30; *(uint32_t *)(plci + 20) = 1; *(uint64_t *)(plci + 24) = (uint64_t)(uintptr_t)&g_vk.dsl;
    if (((PFN_VkCreate)OVF("vkCreatePipelineLayout"))(dev, plci, NULL, &g_vk.playout) != 0) goto fail;

    /* 4. RenderPass (LOAD_OP_LOAD, STORE_OP_STORE, COLOR_ATTACHMENT_OPTIMAL -> PRESENT_SRC_KHR) */
    uint8_t att[36]; memset(att, 0, sizeof att);
    *(uint32_t *)(att + 4)  = fmt;
    *(uint32_t *)(att + 8)  = 1; /* SAMPLE_COUNT_1 */
    *(uint32_t *)(att + 12) = 0; /* LOAD_OP_LOAD */
    *(uint32_t *)(att + 16) = 0; /* STORE_OP_STORE */
    *(uint32_t *)(att + 20) = 2; /* DONT_CARE */
    *(uint32_t *)(att + 24) = 1; /* DONT_CARE */
    *(uint32_t *)(att + 28) = 2; /* COLOR_ATTACHMENT_OPTIMAL */
    *(uint32_t *)(att + 32) = 1000001002u; /* PRESENT_SRC_KHR */

    uint8_t aref[8]; *(uint32_t *)(aref + 0) = 0; *(uint32_t *)(aref + 4) = 2; /* COLOR_ATTACHMENT_OPTIMAL */
    uint8_t sub[72]; memset(sub, 0, sizeof sub);
    *(uint32_t *)(sub + 4)  = 0; /* GRAPHICS */
    *(uint32_t *)(sub + 24) = 1;
    *(uint64_t *)(sub + 32) = (uint64_t)(uintptr_t)aref;

    uint8_t rpci[64]; memset(rpci, 0, sizeof rpci);
    *(int32_t *)rpci = 38;
    *(uint32_t *)(rpci + 20) = 1; *(uint64_t *)(rpci + 24) = (uint64_t)(uintptr_t)att;
    *(uint32_t *)(rpci + 32) = 1; *(uint64_t *)(rpci + 40) = (uint64_t)(uintptr_t)sub;
    if (((PFN_VkCreate)OVF("vkCreateRenderPass"))(dev, rpci, NULL, &g_vk.rpass) != 0) goto fail;

    /* 5. Graphics Pipeline */
    uint64_t vs_mod = 0, fs_mod = 0;
    uint8_t smci[40];
    memset(smci, 0, sizeof smci); *(int32_t *)smci = 16; *(uint64_t *)(smci + 24) = sizeof ov_vert_spv; *(uint64_t *)(smci + 32) = (uint64_t)(uintptr_t)ov_vert_spv;
    if (((PFN_VkCreate)OVF("vkCreateShaderModule"))(dev, smci, NULL, &vs_mod) != 0) goto fail;
    memset(smci, 0, sizeof smci); *(int32_t *)smci = 16; *(uint64_t *)(smci + 24) = sizeof ov_frag_spv; *(uint64_t *)(smci + 32) = (uint64_t)(uintptr_t)ov_frag_spv;
    if (((PFN_VkCreate)OVF("vkCreateShaderModule"))(dev, smci, NULL, &fs_mod) != 0) {
        ((void (*)(void *, uint64_t, void *))OVF("vkDestroyShaderModule"))(dev, vs_mod, NULL);
        goto fail;
    }

    uint8_t stages[96]; memset(stages, 0, sizeof stages);
    *(int32_t *)(stages + 0)  = 18; *(uint32_t *)(stages + 20) = 0x01 /* VERTEX */;   *(uint64_t *)(stages + 24) = vs_mod; *(uint64_t *)(stages + 32) = (uint64_t)(uintptr_t)"main";
    *(int32_t *)(stages + 48) = 18; *(uint32_t *)(stages + 68) = 0x10 /* FRAGMENT */; *(uint64_t *)(stages + 72) = fs_mod; *(uint64_t *)(stages + 80) = (uint64_t)(uintptr_t)"main";

    uint8_t vi[48]; memset(vi, 0, sizeof vi); *(int32_t *)vi = 19;
    uint8_t ia[32]; memset(ia, 0, sizeof ia); *(int32_t *)ia = 20; *(uint32_t *)(ia + 20) = 3 /* TRIANGLE_LIST */;
    uint8_t vp[48]; memset(vp, 0, sizeof vp); *(int32_t *)vp = 22; *(uint32_t *)(vp + 20) = 1; *(uint32_t *)(vp + 32) = 1;
    uint8_t rs[64]; memset(rs, 0, sizeof rs); *(int32_t *)rs = 23; *(float *)(rs + 56) = 1.0f;
    uint8_t ms[48]; memset(ms, 0, sizeof ms); *(int32_t *)ms = 24; *(uint32_t *)(ms + 20) = 1;

    uint8_t cba[32]; memset(cba, 0, sizeof cba);
    *(uint32_t *)(cba + 0)  = 1; /* blendEnable */
    *(uint32_t *)(cba + 4)  = 6; /* SRC_ALPHA */
    *(uint32_t *)(cba + 8)  = 7; /* ONE_MINUS_SRC_ALPHA */
    *(uint32_t *)(cba + 12) = 0; /* ADD */
    *(uint32_t *)(cba + 16) = 1; /* ONE */
    *(uint32_t *)(cba + 20) = 7; /* ONE_MINUS_SRC_ALPHA */
    *(uint32_t *)(cba + 24) = 0; /* ADD */
    *(uint32_t *)(cba + 28) = 0xF; /* RGBA */
    uint8_t cb[56]; memset(cb, 0, sizeof cb);
    *(int32_t *)cb = 26; *(uint32_t *)(cb + 28) = 1; *(uint64_t *)(cb + 32) = (uint64_t)(uintptr_t)cba;

    uint32_t dyn_s[2] = { 0 /* VIEWPORT */, 1 /* SCISSOR */ };
    uint8_t ds[32]; memset(ds, 0, sizeof ds);
    *(int32_t *)ds = 27; *(uint32_t *)(ds + 20) = 2; *(uint64_t *)(ds + 24) = (uint64_t)(uintptr_t)dyn_s;

    uint8_t gpci[144]; memset(gpci, 0, sizeof gpci);
    *(int32_t *)gpci = 28;
    *(uint32_t *)(gpci + 20)  = 2;
    *(uint64_t *)(gpci + 24)  = (uint64_t)(uintptr_t)stages;
    *(uint64_t *)(gpci + 32)  = (uint64_t)(uintptr_t)vi;
    *(uint64_t *)(gpci + 40)  = (uint64_t)(uintptr_t)ia;
    *(uint64_t *)(gpci + 56)  = (uint64_t)(uintptr_t)vp;
    *(uint64_t *)(gpci + 64)  = (uint64_t)(uintptr_t)rs;
    *(uint64_t *)(gpci + 72)  = (uint64_t)(uintptr_t)ms;
    *(uint64_t *)(gpci + 88)  = (uint64_t)(uintptr_t)cb;
    *(uint64_t *)(gpci + 96)  = (uint64_t)(uintptr_t)ds;
    *(uint64_t *)(gpci + 104) = g_vk.playout;
    *(uint64_t *)(gpci + 112) = g_vk.rpass;

    VkResult_ pr = ((VkResult_ (*)(void *, uint64_t, uint32_t, void *, void *, uint64_t *))
                    OVF("vkCreateGraphicsPipelines"))(dev, 0, 1, gpci, NULL, &g_vk.pipe);
    ((void (*)(void *, uint64_t, void *))OVF("vkDestroyShaderModule"))(dev, vs_mod, NULL);
    ((void (*)(void *, uint64_t, void *))OVF("vkDestroyShaderModule"))(dev, fs_mod, NULL);
    if (pr != 0) goto fail;

    /* 6. Per-swapchain ImageViews + Framebuffers */
    for (uint32_t i = 0; i < n_imgs; i++) {
        memset(ivci, 0, sizeof ivci);
        *(int32_t *)ivci = 15; *(uint64_t *)(ivci + 24) = real_imgs[i]; *(uint32_t *)(ivci + 32) = 1;
        *(uint32_t *)(ivci + 36) = fmt; *(uint32_t *)(ivci + 56) = 1; *(uint32_t *)(ivci + 64) = 1; *(uint32_t *)(ivci + 72) = 1;
        if (((PFN_VkCreate)OVF("vkCreateImageView"))(dev, ivci, NULL, &g_vk.sc_views[i]) != 0) goto fail;

        uint8_t fbci[64]; memset(fbci, 0, sizeof fbci);
        *(int32_t *)fbci = 37; *(uint64_t *)(fbci + 24) = g_vk.rpass;
        *(uint32_t *)(fbci + 32) = 1; *(uint64_t *)(fbci + 40) = (uint64_t)(uintptr_t)&g_vk.sc_views[i];
        *(uint32_t *)(fbci + 48) = ww; *(uint32_t *)(fbci + 52) = wh; *(uint32_t *)(fbci + 56) = 1;
        if (((PFN_VkCreate)OVF("vkCreateFramebuffer"))(dev, fbci, NULL, &g_vk.sc_fbs[i]) != 0) goto fail;
    }

    g_vk.tex_inited = 0;
    g_vk.ready = 1;
    fprintf(stderr, "[overlay] Vulkan overlay ready: swapchain %ux%u fmt=%u, canvas %ux%u (%s)\n",
            ww, wh, fmt, ow, oh, filt == 0 ? "Retina 2x pixel-perfect" : "linear");
    fflush(stderr);
    return 1;

fail:
    fprintf(stderr, "[overlay] Vulkan overlay init failed (ww=%u wh=%u fmt=%u)\n", ww, wh, fmt);
    fflush(stderr);
    rt_overlay_vk_destroy();
    return 0;
}

int rt_overlay_vk_record(const OvVkFns *fns, void *dev, uint64_t sc,
                         const uint64_t *real_imgs, uint32_t n_imgs, uint32_t img_idx,
                         uint32_t ww, uint32_t wh, uint32_t fmt, void *cmd) {
    if (!rt_overlay_vk_visible() || !real_imgs || img_idx >= n_imgs) return 0;
    if (!ov_vk_init(fns, dev, sc, real_imgs, n_imgs, ww, wh, fmt)) return 0;

    /* Render software RGBA canvas into mapped staging buffer */
    pthread_mutex_lock(&g_ov_mu);
    Canvas cv = { (uint8_t *)g_vk.stg_ptr, (int)g_vk.ow, (int)g_vk.oh };
    memset(cv.px, 0, (size_t)cv.w * (size_t)cv.h * 4);
    if (g_perf_on) render_perf_hud(&cv);
    if (g_menu_open) render_menu(&cv);
    pthread_mutex_unlock(&g_ov_mu);

    /* Upload staging buffer -> overlay texture */
    ov_vk_barrier(cmd, g_vk.tex_img,
                  g_vk.tex_inited ? 0x20 /* SHADER_READ */ : 0,
                  0x1000 /* TRANSFER_WRITE */,
                  g_vk.tex_inited ? 5 /* SHADER_READ_ONLY */ : 0 /* UNDEFINED */,
                  7 /* TRANSFER_DST */,
                  g_vk.tex_inited ? 0x80 /* FRAGMENT_SHADER */ : 0x1 /* TOP_OF_PIPE */,
                  0x1000 /* TRANSFER */);
    uint8_t reg[56]; memset(reg, 0, sizeof reg);
    *(uint32_t *)(reg + 16) = 1; *(uint32_t *)(reg + 28) = 1;
    *(uint32_t *)(reg + 44) = g_vk.ow; *(uint32_t *)(reg + 48) = g_vk.oh; *(uint32_t *)(reg + 52) = 1;
    ((void (*)(void *, uint64_t, uint64_t, uint32_t, uint32_t, void *))OVF("vkCmdCopyBufferToImage"))
        (cmd, g_vk.stg_buf, g_vk.tex_img, 7, 1, reg);
    ov_vk_barrier(cmd, g_vk.tex_img,
                  0x1000, 0x20,
                  7, 5 /* SHADER_READ_ONLY */,
                  0x1000, 0x80 /* FRAGMENT_SHADER */);
    g_vk.tex_inited = 1;

    /* Transition swapchain image PRESENT_SRC_KHR -> COLOR_ATTACHMENT_OPTIMAL */
    ov_vk_barrier(cmd, real_imgs[img_idx],
                  0x1000 | 0x100, 0x180 /* COLOR_ATTACHMENT_READ|WRITE */,
                  1000001002u, 2 /* COLOR_ATTACHMENT_OPTIMAL */,
                  0x1000 | 0x400, 0x400 /* COLOR_ATTACHMENT_OUTPUT */);

    /* Begin RenderPass (automatically transitions back to PRESENT_SRC_KHR on EndRenderPass) */
    uint8_t rpbi[64]; memset(rpbi, 0, sizeof rpbi);
    *(int32_t *)rpbi = 43;
    *(uint64_t *)(rpbi + 16) = g_vk.rpass;
    *(uint64_t *)(rpbi + 24) = g_vk.sc_fbs[img_idx];
    *(uint32_t *)(rpbi + 40) = ww; *(uint32_t *)(rpbi + 44) = wh;
    ((void (*)(void *, void *, uint32_t))OVF("vkCmdBeginRenderPass"))(cmd, rpbi, 0 /* INLINE */);

    ((void (*)(void *, uint32_t, uint64_t))OVF("vkCmdBindPipeline"))(cmd, 0 /* GRAPHICS */, g_vk.pipe);
    ((void (*)(void *, uint32_t, uint64_t, uint32_t, uint32_t, uint64_t *, uint32_t, void *))OVF("vkCmdBindDescriptorSets"))
        (cmd, 0, g_vk.playout, 0, 1, &g_vk.dset, 0, NULL);

    float vport[6] = { 0.0f, 0.0f, (float)ww, (float)wh, 0.0f, 1.0f };
    int32_t scis[4] = { 0, 0, (int32_t)ww, (int32_t)wh };
    ((void (*)(void *, uint32_t, uint32_t, void *))OVF("vkCmdSetViewport"))(cmd, 0, 1, vport);
    ((void (*)(void *, uint32_t, uint32_t, void *))OVF("vkCmdSetScissor"))(cmd, 0, 1, scis);
    ((void (*)(void *, uint32_t, uint32_t, uint32_t, uint32_t))OVF("vkCmdDraw"))(cmd, 3, 1, 0, 0);

    ((void (*)(void *))OVF("vkCmdEndRenderPass"))(cmd);
    return 1;
}
