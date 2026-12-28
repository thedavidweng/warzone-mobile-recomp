/* shims_window.c - the game window. On Windows a normal top-level window runs its own message loop on a
 * host thread; Vulkan presents into it through VK_KHR_win32_surface. Closing it ends the game.
 * Size: WZM_WIDTH x WZM_HEIGHT (default 1600 x 900). On Linux the window, keyboard, mouse and controllers come from
 * SDL2 (shims_window_sdl.inc) and Vulkan presents through SDL_Vulkan_CreateSurface. */
#include "rt.h"
#ifndef _WIN32
#include "linux_compat.h"   /* the few Win32 calls used outside the _WIN32 blocks (native Linux build) */
#endif
#include "rt_dev.h"
#include "overlay_vk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <setupapi.h>
#include <math.h>
#endif

static int win_w = 1600, win_h = 900;
static void *win_hwnd;
int rt_window_width(void) { return win_w; }
int rt_window_height(void) { return win_h; }
void *rt_window_hwnd(void) { return win_hwnd; }
/* F11 fullscreen (2026-12-13): the game keeps the window size it was told at start (win_w x win_h, never changed
 * afterwards); only the real window changes. shims_vulkan.c scales the game's frames into the real window with the
 * same shape (black bars when the shapes differ) and the touches made in it are mapped back here (tq_touch). */
static volatile int cl_w, cl_h;              /* the real client area (0 before the window exists) */
static volatile int win_resize_gen;          /* +1 at every F11 switch */
static volatile int fs_prev_w, fs_prev_h;    /* the client area just before the last switch */
void rt_window_client_size(int *w, int *h) { *w = cl_w > 0 ? cl_w : win_w; *h = cl_h > 0 ? cl_h : win_h; }
int rt_window_resize_gen(void) { return win_resize_gen; }
void rt_window_prev_size(int *w, int *h) { *w = fs_prev_w; *h = fs_prev_h; }
static float cl_W(void) { return (float)(cl_w > 0 ? cl_w : win_w); }
static float cl_H(void) { return (float)(cl_h > 0 ? cl_h : win_h); }
/* real-window pixels -> the game's window pixels (identity while the two are the same size) */
static void fs_map(float *x, float *y) {
    float cw = cl_W(), ch = cl_H(), lw = (float)win_w, lh = (float)win_h;
    if ((int)cw == win_w && (int)ch == win_h) return;
    float s = cw / lw < ch / lh ? cw / lw : ch / lh; if (s <= 0) return;
    float dw = (float)(int)(lw * s + 0.5f), dh = (float)(int)(lh * s + 0.5f);
    float ox = (float)(((int)cw - (int)dw) / 2), oy = (float)(((int)ch - (int)dh) / 2);
    if (dw >= cw - 2 && dh >= ch - 2) { ox = oy = 0; dw = cw; dh = ch; }
    float gx = (*x - ox) * lw / dw, gy = (*y - oy) * lh / dh;
    *x = gx < 0 ? 0 : gx > lw - 1 ? lw - 1 : gx; *y = gy < 0 ? 0 : gy > lh - 1 ? lh - 1 : gy;
}
#ifndef _WIN32
/* Linux: the shared keyboard / mouse / controller code below is written against a few Win32 names; these map them to
 * pthreads and to the SDL window (shims_window_sdl.inc). Virtual-key codes keep their Windows values, so key bindings
 * in wzm_settings.ini mean the same on both systems. */
#include <math.h>
#include <pthread.h>
#include <unistd.h>
#include <SDL.h>
#include <SDL_vulkan.h>
typedef void *HWND; typedef uintptr_t WPARAM; typedef intptr_t LPARAM; typedef unsigned int UINT;
typedef unsigned char BYTE; typedef uint16_t WORD; typedef int16_t SHORT; typedef int32_t LONG;
typedef struct { long left, top, right, bottom; } RECT;
typedef struct { long x, y; } POINT;
typedef pthread_mutex_t CRITICAL_SECTION;
#define InitializeCriticalSection(c) pthread_mutex_init((c), NULL)
#define EnterCriticalSection(c) pthread_mutex_lock(c)
#define LeaveCriticalSection(c) pthread_mutex_unlock(c)
#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_MBUTTON 0x04
#define VK_XBUTTON1 0x05
#define VK_XBUTTON2 0x06
#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_PAUSE 0x13
#define VK_CAPITAL 0x14
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_SNAPSHOT 0x2C
#define VK_INSERT 0x2D
#define VK_DELETE 0x2E
#define VK_LWIN 0x5B
#define VK_RWIN 0x5C
#define VK_NUMPAD0 0x60
#define VK_NUMPAD9 0x69
#define VK_MULTIPLY 0x6A
#define VK_ADD 0x6B
#define VK_SUBTRACT 0x6D
#define VK_DECIMAL 0x6E
#define VK_DIVIDE 0x6F
#define VK_F1 0x70
#define VK_F10 0x79
#define VK_F11 0x7A
#define VK_F12 0x7B
#define VK_NUMLOCK 0x90
#define VK_SCROLL 0x91
#define VK_LSHIFT 0xA0
#define VK_RSHIFT 0xA1
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3
#define VK_LMENU 0xA4
#define VK_RMENU 0xA5
#define VK_OEM_1 0xBA
#define VK_OEM_PLUS 0xBB
#define VK_OEM_COMMA 0xBC
#define VK_OEM_MINUS 0xBD
#define VK_OEM_PERIOD 0xBE
#define VK_OEM_2 0xBF
#define VK_OEM_3 0xC0
#define VK_OEM_4 0xDB
#define VK_OEM_5 0xDC
#define VK_OEM_6 0xDD
#define VK_OEM_7 0xDE
#define VK_OEM_102 0xE2
#define WM_APP 0x8000
#include <strings.h>
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
static short GetAsyncKeyState(int vk);                   /* keys / mouse buttons held (SDL events, window thread) */
static void lx_post_kbm_update(void);                    /* ask the window thread to apply the wanted mouse capture */
#define PostMessageA(h, m, w, l) lx_post_kbm_update()
static int GetClientRect(HWND h, RECT *r) { (void)h; r->left = r->top = 0; r->right = cl_w > 0 ? cl_w : win_w; r->bottom = cl_h > 0 ? cl_h : win_h; return 1; }
static int lx_mouse_follow(float *cx, float *cy, float W, float H);   /* controller pointer: the real mouse moved */
static void lx_pointer_to(float cx, float cy);                         /* controller pointer: move the mouse there */
#endif

/* ---------------- mouse / keyboard -> touchscreen / keys ----------------
 * Left mouse button = finger 0, right mouse button = finger 1 (two-finger gestures), wheel = finger 2 swipes at the
 * cursor (wheel_scroll), keyboard = Android key events (Esc = BACK). Coordinates are window client pixels (= surface pixels: the
 * window has a fixed size equal to the size the game was given). Events are queued here (window thread) and
 * delivered by the main loop (main.c) as GameActivity.onTouchEventNative / onKeyDownNative / onKeyUpNative. */
#include <time.h>
#include "rt_input.h"
#define TQN 512
static RtInputEv tq[TQN]; static int tq_head, tq_len;
static CRITICAL_SECTION tq_cs; static int tq_init;
static int64_t now_ms_(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000; }
static void tq_add(const RtInputEv *ev) {
    if (!tq_init) return;
    EnterCriticalSection(&tq_cs);
    RtInputEv *last = tq_len ? &tq[(tq_head + tq_len - 1) % TQN] : NULL;
    if (ev->type == RT_IN_TOUCH && ev->action == 2 && last && last->type == RT_IN_TOUCH && last->action == 2 && last->id == ev->id &&
        last->due_ms <= last->t_ms) { last->x = ev->x; last->y = ev->y; last->t_ms = ev->t_ms; }    /* coalesce moves of one finger */
    else if (tq_len < TQN) { tq[(tq_head + tq_len) % TQN] = *ev; tq_len++; }
    LeaveCriticalSection(&tq_cs);
    extern void rt_io_signal(void); rt_io_signal();                                        /* wake the main loop */
}
static void tq_touch_g(int action, int finger, float x, float y, int64_t due) {   /* x, y in the game's window pixels */
    { static int np = 0; if (np < 20 && action != 2) { np++; fprintf(stderr, "[window] finger %d %s at %.0f,%.0f\n", finger,
          action == 0 ? "down" : action == 1 ? "up" : "cancel", x, y); } }
    extern int rt_target_touch(int action, int finger, float nx, float ny) __attribute__((weak));
    if (rt_target_touch && win_w > 0 && win_h > 0 && action != 2 &&
        rt_target_touch(action, finger, x / (float)win_w, y / (float)win_h)) return;
    RtInputEv e = { 0 }; e.type = RT_IN_TOUCH; e.action = action; e.id = finger; e.x = x; e.y = y; e.t_ms = now_ms_(); e.due_ms = due ? due : e.t_ms;
    tq_add(&e);
}
static void tq_touch(int action, int finger, float x, float y, int64_t due) {     /* x, y in real-window pixels */
    fs_map(&x, &y); tq_touch_g(action, finger, x, y, due);
}
/* ---------------- keyboard + mouse in a match ----------------
 * main.c announces a physical keyboard and mouse to the game (Paddleboat onKeyboardConnected / onMouseConnected) and
 * asks for the mouse in a match (rt_kbm_capture). Captured: the cursor is hidden and kept in the window, movement comes
 * from raw input (rt_mouse_deltas) and buttons / wheel are queued as mouse events, not touches. The mouse is let go
 * while the window is not in front or while Alt is held (so the in-match touch menus can be clicked).
 * Linux: the same code; SDL relative mouse mode replaces ClipCursor + raw input (shims_window_sdl.inc). */
#define KC_MOUSE 0x101   /* key-binding codes beyond VK: Mouse1..5 = 0x101..0x105, wheel 0x110 / 0x111 */
#define KC_WHEEL_UP 0x110
#define KC_WHEEL_DOWN 0x111
static volatile LONG kbm_want, kbm_cap, kbm_raw_on; static int kbm_buttons;
static CRITICAL_SECTION md_cs; static int md_init; static float md_x, md_y, pd_x, pd_y;
static double dl_x, dl_y;   /* mouse counts not yet given to the view-angle hook (rt_kbm_look_take, [input] mouse_aim = direct) */
static volatile unsigned char kbm_keys[256]; static volatile LONG kbm_ever;   /* keys held (window messages, so scripted keys count too) */
static int kbm_fake = -1;   /* [debug] fake_kbm: scripted input from wzm_kbm.txt (also counts the window as in front) */
int rt_kbm_captured(void) { return kbm_cap != 0; }
void rt_mouse_deltas(float *dx, float *dy) {
    if (!md_init) { *dx = *dy = 0; return; }
    EnterCriticalSection(&md_cs); *dx = md_x; *dy = md_y; md_x = md_y = 0; LeaveCriticalSection(&md_cs);
}
static void md_add(float dx, float dy) {
    if (!md_init) { InitializeCriticalSection(&md_cs); md_init = 1; }
    EnterCriticalSection(&md_cs); md_x += dx; md_y += dy; pd_x += dx; pd_y += dy; dl_x += dx; dl_y += dy; LeaveCriticalSection(&md_cs);
    extern void rt_io_signal(void); rt_io_signal();
}
extern volatile LONG rt_kbm_wheel;
static void mouse_button_(int bit, int down) {   /* bit: Android BUTTON_PRIMARY 1, SECONDARY 2, TERTIARY 4, BACK 8, FORWARD 16 */
    if (down == ((kbm_buttons & bit) != 0)) return;
    if (down) kbm_buttons |= bit; else kbm_buttons &= ~bit;
    int idx = 0; while ((1 << idx) != bit && idx < 5) idx++;
    RtInputEv e = { 0 }; e.type = RT_IN_MOUSE; e.action = down ? 11 : 12; e.id = 500 + idx; e.meta = kbm_buttons; e.scan = bit;
    e.t_ms = e.due_ms = now_ms_(); tq_add(&e);
}
static void mouse_wheel_(int notches) {
    InterlockedExchange(&rt_kbm_wheel, notches);
    RtInputEv e = { 0 }; e.type = RT_IN_MOUSE; e.action = 8; e.id = 499; e.meta = kbm_buttons; e.repeat = notches;
    e.t_ms = e.due_ms = now_ms_(); tq_add(&e);
}
void rt_kbm_capture(int want) {
    kbm_ever = 1;
    if (kbm_want == want) return;
    InterlockedExchange(&kbm_want, want);
    if (win_hwnd) PostMessageA((HWND)win_hwnd, WM_APP + 7, 0, 0);
}
static void kbm_release_buttons_(void) { for (int b = 1; b <= 16; b <<= 1) if (kbm_buttons & b) mouse_button_(b, 0); }
static int kbm_free_held(void); static int kbm_try_capture(int code);
#ifdef _WIN32
static void kbm_update_(HWND h) {   /* window thread: apply the wanted capture state */
    if (!kbm_raw_on) { RAWINPUTDEVICE rid = { 0x01, 0x02, 0, h }; if (RegisterRawInputDevices(&rid, 1, sizeof rid)) kbm_raw_on = 1;
                       else fprintf(stderr, "[kbm] raw mouse input unavailable (%lu)\n", GetLastError()); }
    int front = GetForegroundWindow() == h || kbm_fake > 0, alt = kbm_free_held();
    extern int rt_kbm_menu_is_open(void);
    int cap = kbm_want && front && !alt && !IsIconic(h) && !rt_kbm_menu_is_open();
    if (cap == kbm_cap) { if (cap) { RECT r; GetClientRect(h, &r); POINT a = { r.left, r.top }, b = { r.right, r.bottom }; ClientToScreen(h, &a); ClientToScreen(h, &b);
                                     RECT cr = { a.x, a.y, b.x, b.y }; ClipCursor(&cr); } return; }
    InterlockedExchange(&kbm_cap, cap);
    if (cap) {
        extern void rt_pad_cursor_hide(void); rt_pad_cursor_hide();
        RECT r; GetClientRect(h, &r); POINT a = { r.left, r.top }, b = { r.right, r.bottom }; ClientToScreen(h, &a); ClientToScreen(h, &b);
        RECT cr = { a.x, a.y, b.x, b.y }; ClipCursor(&cr); SetCursorPos((a.x + b.x) / 2, (a.y + b.y) / 2); SetCursor(NULL);
    } else { ClipCursor(NULL); kbm_release_buttons_(); memset((void *)kbm_keys, 0, sizeof kbm_keys); SetCursor(LoadCursor(NULL, IDC_ARROW));
             { int guard = 0; while (ShowCursor(TRUE) < 0 && guard++ < 64) {} }    /* undo any hide count left by others */
             { CURSORINFO ci = { sizeof ci }; if (GetCursorInfo(&ci)) fprintf(stderr, "[kbm] cursor %s (flags %#lx)\n", (ci.flags & CURSOR_SHOWING) ? "showing" : "hidden", (unsigned long)ci.flags); } }
    fprintf(stderr, "[kbm] mouse %s\n", cap ? "captured: it aims (Alt frees it)" : "free: clicks are touches"); fflush(stderr);
}
static void kbm_raw_(HWND h, LPARAM l) {
    RAWINPUT ri; UINT sz = sizeof ri;
    if (GetRawInputData((HRAWINPUT)l, RID_INPUT, &ri, &sz, sizeof(RAWINPUTHEADER)) == (UINT)-1 || ri.header.dwType != RIM_TYPEMOUSE) return;
    if (!kbm_cap) return;
    RAWMOUSE *rm = &ri.data.mouse;
    if (!(rm->usFlags & MOUSE_MOVE_ABSOLUTE) && (rm->lLastX || rm->lLastY)) md_add((float)rm->lLastX, (float)rm->lLastY);
    USHORT f = rm->usButtonFlags;
    { int cc = (f & RI_MOUSE_LEFT_BUTTON_DOWN) ? KC_MOUSE : (f & RI_MOUSE_RIGHT_BUTTON_DOWN) ? KC_MOUSE + 1 : (f & RI_MOUSE_MIDDLE_BUTTON_DOWN) ? KC_MOUSE + 2 :
               (f & RI_MOUSE_BUTTON_4_DOWN) ? KC_MOUSE + 3 : (f & RI_MOUSE_BUTTON_5_DOWN) ? KC_MOUSE + 4 :
               (f & RI_MOUSE_WHEEL) ? ((short)rm->usButtonData > 0 ? KC_WHEEL_UP : KC_WHEEL_DOWN) : 0;
      if (cc && kbm_try_capture(cc)) return; }
    if (f & RI_MOUSE_LEFT_BUTTON_DOWN) mouse_button_(1, 1);   if (f & RI_MOUSE_LEFT_BUTTON_UP) mouse_button_(1, 0);
    if (f & RI_MOUSE_RIGHT_BUTTON_DOWN) mouse_button_(2, 1);  if (f & RI_MOUSE_RIGHT_BUTTON_UP) mouse_button_(2, 0);
    if (f & RI_MOUSE_MIDDLE_BUTTON_DOWN) mouse_button_(4, 1); if (f & RI_MOUSE_MIDDLE_BUTTON_UP) mouse_button_(4, 0);
    if (f & RI_MOUSE_BUTTON_4_DOWN) mouse_button_(8, 1);      if (f & RI_MOUSE_BUTTON_4_UP) mouse_button_(8, 0);
    if (f & RI_MOUSE_BUTTON_5_DOWN) mouse_button_(16, 1);     if (f & RI_MOUSE_BUTTON_5_UP) mouse_button_(16, 0);
    if (f & RI_MOUSE_WHEEL) { int d = (short)rm->usButtonData / WHEEL_DELTA; if (!d) d = (short)rm->usButtonData > 0 ? 1 : -1; mouse_wheel_(d); }
    (void)h;
}
#endif
volatile LONG rt_kbm_wheel;
/* Virtual controller from keyboard + mouse (a match has no keyboard / mouse controls of its own, the controller works):
 * main.c reads it as controller slot 4. Every action can be bound in [keybinds] of wzm_settings.ini (also the launcher's
 * Controls tab): up to five keys / buttons per action, comma separated, e.g. "jump=Space,Mouse4". Names: letters,
 * digits, F1-F12, Space, Shift, Ctrl, Alt, Tab, Escape, Enter, Backspace, CapsLock, Up, Down, Left, Right, Insert,
 * Delete, Home, End, PageUp, PageDown, Num0-Num9, symbols ; = , - . / ` [ \ ] ', Mouse1-Mouse5, WheelUp, WheelDown.
 * Mouse movement = right stick: speed -> deflection, [input] mouse_sensitivity (1.0), mouse_sensitivity_y (multiplier
 * for vertical, 1.0), invert_y (0), mouse_smoothing (ms, 25), mouse_deadzone (stick floor past the game's dead zone,
 * 0.16), mouse_curve (exponent of the speed curve, 0.5 = sqrt). [input] aim_toggle=1: the aim key toggles. Live. */
enum { KB_BTN, KB_LXN, KB_LXP, KB_LYN, KB_LYP, KB_LT, KB_RT, KB_FREE };
typedef struct { const char *name, *def; int kind; uint16_t bit; } KbmAct;
static const KbmAct KBM_ACT[] = {
    { "move_forward", "W,Up", KB_LYN, 0 }, { "move_back", "S,Down", KB_LYP, 0 }, { "move_left", "A,Left", KB_LXN, 0 }, { "move_right", "D,Right", KB_LXP, 0 },
    { "fire", "Mouse1", KB_RT, 0 }, { "aim", "Mouse2", KB_LT, 0 },
    { "jump", "Space", KB_BTN, 0x1000 }, { "crouch", "C,Ctrl", KB_BTN, 0x2000 }, { "sprint", "Shift", KB_BTN, 0x0040 },
    { "reload", "R", KB_BTN, 0x4000 }, { "switch_weapon", "E,1,2,WheelUp,WheelDown", KB_BTN, 0x8000 },
    { "tactical", "Q,Mouse4", KB_BTN, 0x0100 }, { "lethal", "G,Mouse5", KB_BTN, 0x0200 }, { "melee", "V,F,Mouse3", KB_BTN, 0x0080 },
    { "menu", "Escape", KB_BTN, 0x0010 }, { "map", "Tab,M", KB_BTN, 0x0020 },
    { "dpad_up", "T", KB_BTN, 0x0001 }, { "dpad_down", "B", KB_BTN, 0x0002 }, { "dpad_left", "Z", KB_BTN, 0x0004 }, { "dpad_right", "X", KB_BTN, 0x0008 },
    { "free_mouse", "Alt", KB_FREE, 0 },
};
#define KBM_NACT (int)(sizeof KBM_ACT / sizeof KBM_ACT[0])
#define KBM_MAX_KEYS 5   /* keys / buttons per action: switch_weapon's defaults are five */
static int kbm_bind[KBM_NACT][KBM_MAX_KEYS];
static int kbm_key_code(const char *s) {   /* key name -> code (VK, KC_MOUSE+n, KC_WHEEL_*), 0 = unknown */
    while (*s == ' ') s++;
    char n[24]; int i = 0; while (s[i] && s[i] != ',' && i < 23) { n[i] = s[i]; i++; } while (i > 0 && n[i - 1] == ' ') i--; n[i] = 0;
    if (!n[0]) return 0;
    if (!n[1]) { char ch = n[0]; if (ch >= 'a' && ch <= 'z') ch -= 32; if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) return ch;
        switch (ch) { case ';': return VK_OEM_1; case '=': return VK_OEM_PLUS; case ',': return VK_OEM_COMMA; case '-': return VK_OEM_MINUS; case '.': return VK_OEM_PERIOD;
                      case '/': return VK_OEM_2; case '`': return VK_OEM_3; case '[': return VK_OEM_4; case '\\': return VK_OEM_5; case ']': return VK_OEM_6; case '\'': return VK_OEM_7; } return 0; }
    static const struct { const char *n; int vk; } T[] = {
        { "space", VK_SPACE }, { "shift", VK_SHIFT }, { "lshift", VK_SHIFT }, { "rshift", VK_SHIFT }, { "ctrl", VK_CONTROL }, { "control", VK_CONTROL },
        { "lctrl", VK_CONTROL }, { "rctrl", VK_CONTROL }, { "alt", VK_MENU }, { "lalt", VK_MENU }, { "ralt", VK_MENU }, { "tab", VK_TAB },
        { "escape", VK_ESCAPE }, { "esc", VK_ESCAPE }, { "enter", VK_RETURN }, { "return", VK_RETURN }, { "backspace", VK_BACK }, { "capslock", VK_CAPITAL },
        { "up", VK_UP }, { "down", VK_DOWN }, { "left", VK_LEFT }, { "right", VK_RIGHT }, { "insert", VK_INSERT }, { "delete", VK_DELETE }, { "del", VK_DELETE },
        { "home", VK_HOME }, { "end", VK_END }, { "pageup", VK_PRIOR }, { "pagedown", VK_NEXT },
        { "mouse1", KC_MOUSE }, { "mouse2", KC_MOUSE + 1 }, { "mouse3", KC_MOUSE + 2 }, { "mouse4", KC_MOUSE + 3 }, { "mouse5", KC_MOUSE + 4 },
        { "wheelup", KC_WHEEL_UP }, { "wheeldown", KC_WHEEL_DOWN } };
    for (unsigned k = 0; k < sizeof T / sizeof T[0]; k++) if (!_stricmp(n, T[k].n)) return T[k].vk;
    if ((n[0] == 'F' || n[0] == 'f') && n[1] >= '1' && n[1] <= '9') { int f = atoi(n + 1); if (f >= 1 && f <= 12) return VK_F1 + f - 1; }
    if (!_strnicmp(n, "num", 3) && n[3] >= '0' && n[3] <= '9' && !n[4]) return VK_NUMPAD0 + (n[3] - '0');
    return 0;
}
static void kbm_load_binds(void) {
    extern const char *rt_setting(const char *, const char *, const char *);
    for (int a = 0; a < KBM_NACT; a++) {
        const char *v = rt_setting("keybinds", KBM_ACT[a].name, KBM_ACT[a].def); int n = 0;
        memset(kbm_bind[a], 0, sizeof kbm_bind[a]);
        for (const char *p = v; *p && n < KBM_MAX_KEYS; ) { int k = kbm_key_code(p); if (k) kbm_bind[a][n++] = k;
            else { char bad[24]; int i = 0; while (p[i] && p[i] != ',' && i < 23) { bad[i] = p[i]; i++; } bad[i] = 0;
                   if (bad[0] && strcmp(bad, "none")) fprintf(stderr, "[kbm] keybind %s: unknown key \"%s\" ignored\n", KBM_ACT[a].name, bad); }
            while (*p && *p != ',') p++; if (*p == ',') p++; }
    }
}
static double kbm_wheel_up_until, kbm_wheel_dn_until;
static int kbm_code_down(int k, double t) {
    if (k >= KC_MOUSE && k < KC_MOUSE + 5) return (kbm_buttons & (1 << (k - KC_MOUSE))) != 0;
    if (k == KC_WHEEL_UP) return t < kbm_wheel_up_until;
    if (k == KC_WHEEL_DOWN) return t < kbm_wheel_dn_until;
    return k > 0 && k < 256 && kbm_keys[k] != 0;
}
static int kbm_act_down(int a, double t) { for (int i = 0; i < KBM_MAX_KEYS && kbm_bind[a][i]; i++) if (kbm_code_down(kbm_bind[a][i], t)) return 1; return 0; }
static int kbm_binds_gen = -1;
static void kbm_binds_fresh(void) { extern int rt_settings_gen(void); int g = rt_settings_gen(); if (g != kbm_binds_gen) { kbm_binds_gen = g; kbm_load_binds(); } }
static int kbm_free_held(void) {   /* the free-mouse key(s), read straight from the keyboard (they matter while not captured too) */
    kbm_binds_fresh();
    for (int a = 0; a < KBM_NACT; a++) if (KBM_ACT[a].kind == KB_FREE)
        for (int i = 0; i < KBM_MAX_KEYS && kbm_bind[a][i]; i++) { int k = kbm_bind[a][i];
            if (k >= KC_MOUSE && k < KC_MOUSE + 5) { static const int vb[5] = { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2 }; if (GetAsyncKeyState(vb[k - KC_MOUSE]) < 0) return 1; }
            else if (k > 0 && k < 256 && GetAsyncKeyState(k) < 0) return 1; }
    return 0;
}
/* ---- key bindings from the in-game menu (ADVANCED GRAPHICS > KEYS, recomp_lab/wzmGraphics.lua) ----
 * The menu sends kb_capture=<action> / kb_add=<action> / kb_reset=<action> / kb_resetall / kb_cancel through
 * gfx_settings.c; the next key, mouse button or wheel step pressed in the game window (not passed to the game) becomes
 * the binding and is saved in [keybinds]. menu_open=1 (a menu is on top in a match, or this page): the mouse is let go. */
static volatile int kbm_capreq = -1, kbm_capadd, kbm_menu_open; static volatile LONG kbm_ui_gen = 1;
/* controller navigation in the port's own menu screens (wzmGraphics.lua sends pad_nav=1 while one is shown): instead of
 * the pointer, presses become letters for the Lua side (U D < > A B L R S Y X, l r = LT RT), read through the menu config as
 * pad_nav_seq (number of the last press) and pad_nav_ev (the last 24 presses, oldest first). */
static volatile int pad_nav_on; static volatile LONG pad_nav_seq; static char pad_nav_ring[32];
static void pad_nav_push(char k) { LONG s = InterlockedIncrement(&pad_nav_seq); pad_nav_ring[s & 31] = k; }
/* wheel_nav=1 (wzmGraphics.lua, while one of our list pages has the controller: OPERATORS, Gunsmith, pickers): a mouse wheel
 * notch is a pad_nav letter, w = up / back, W = down / on, instead of a short swipe (the swipe hit our buttons like a tap:
 * fast wheel scrolling on the OPERATORS page equipped operators and could close the page) */
static volatile int wheel_nav_on;
static void kbm_code_name(int k, char *o) {
    o[0] = 0;
    if ((k >= 'A' && k <= 'Z') || (k >= '0' && k <= '9')) { o[0] = (char)k; o[1] = 0; return; }
    if (k >= VK_F1 && k <= VK_F12) { sprintf(o, "F%d", k - VK_F1 + 1); return; }
    if (k >= VK_NUMPAD0 && k <= VK_NUMPAD9) { sprintf(o, "Num%d", k - VK_NUMPAD0); return; }
    if (k >= KC_MOUSE && k < KC_MOUSE + 5) { sprintf(o, "Mouse%d", k - KC_MOUSE + 1); return; }
    static const struct { int k; const char *n; } T[] = { { VK_SPACE, "Space" }, { VK_SHIFT, "Shift" }, { VK_CONTROL, "Ctrl" }, { VK_MENU, "Alt" },
        { VK_TAB, "Tab" }, { VK_ESCAPE, "Escape" }, { VK_RETURN, "Enter" }, { VK_BACK, "Backspace" }, { VK_CAPITAL, "CapsLock" }, { VK_UP, "Up" },
        { VK_DOWN, "Down" }, { VK_LEFT, "Left" }, { VK_RIGHT, "Right" }, { VK_INSERT, "Insert" }, { VK_DELETE, "Delete" }, { VK_HOME, "Home" },
        { VK_END, "End" }, { VK_PRIOR, "PageUp" }, { VK_NEXT, "PageDown" }, { VK_OEM_1, ";" }, { VK_OEM_PLUS, "=" }, { VK_OEM_COMMA, "," },
        { VK_OEM_MINUS, "-" }, { VK_OEM_PERIOD, "." }, { VK_OEM_2, "/" }, { VK_OEM_3, "`" }, { VK_OEM_4, "[" }, { VK_OEM_5, "\\" },
        { VK_OEM_6, "]" }, { VK_OEM_7, "'" }, { KC_WHEEL_UP, "WheelUp" }, { KC_WHEEL_DOWN, "WheelDown" } };
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) if (T[i].k == k) { strcpy(o, T[i].n); return; }
}
static int kbm_act_index(const char *name) { for (int a = 0; a < KBM_NACT; a++) if (!strcmp(KBM_ACT[a].name, name)) return a; return -1; }
static void kbm_set_binding(int a, const char *v) {
    extern int rt_setting_set(const char *, const char *, const char *); extern int rt_settings_save(void);
    rt_setting_set("keybinds", KBM_ACT[a].name, v); rt_settings_save();
    fprintf(stderr, "[kbm] keybind %s = %s\n", KBM_ACT[a].name, v); fflush(stderr);
}
static int kbm_try_capture(int code) {   /* window thread: 1 = this input was the new binding (not for the game) */
    int a = kbm_capreq; if (a < 0 || a >= KBM_NACT) return 0;
    if (code == VK_ESCAPE) { kbm_capreq = -1; InterlockedIncrement(&kbm_ui_gen); return 1; }
    char nm[16]; kbm_code_name(code, nm); if (!nm[0]) return 1;
    extern const char *rt_setting(const char *, const char *, const char *);
    char cur[128]; snprintf(cur, sizeof cur, "%s", rt_setting("keybinds", KBM_ACT[a].name, KBM_ACT[a].def));
    char out[160];
    if (kbm_capadd && cur[0] && strcmp(cur, "none")) {
        int n = 1, dup = 0; char tmp[128]; snprintf(tmp, sizeof tmp, "%s", cur);
        for (char *p = tmp; *p; p++) if (*p == ',') n++;
        for (char *t = tmp; t && *t; ) { char *e = strchr(t, ','); if (e) *e = 0; if (!_stricmp(t, nm)) dup = 1; t = e ? e + 1 : NULL; }
        if (dup || n >= KBM_MAX_KEYS) snprintf(out, sizeof out, "%s", cur); else snprintf(out, sizeof out, "%s,%s", cur, nm);
    } else snprintf(out, sizeof out, "%s", nm);
    kbm_set_binding(a, out);
    kbm_capreq = -1; InterlockedIncrement(&kbm_ui_gen);
    return 1;
}
/* [survival] touch_block=1 (the Survival shop is open in a match): mouse clicks do not become touches (the game's touch
 * HUD under the page would fire / aim); each left click is reported to the Lua instead (click_seq / click_x / click_y as
 * 0..1 of the client area, click_ar = width / height), which hit-tests its own buttons (LUI gets no input there) */
static volatile int kbm_touch_block; static volatile LONG kbm_click_seq; static float kbm_click_x, kbm_click_y, kbm_click_ar = 16.f / 9.f;
void rt_kbm_command(const char *key, const char *val) {
    if (!strcmp(key, "menu_open")) { kbm_menu_open = atoi(val) != 0; return; }
    if (!strcmp(key, "touch_block")) { int on = atoi(val) != 0; if (on != kbm_touch_block) { kbm_touch_block = on; fprintf(stderr, "[kbm] touches %s\n", on ? "blocked: clicks go to the Survival shop" : "back on"); fflush(stderr); } return; }
    if (!strcmp(key, "wheel_nav")) { wheel_nav_on = atoi(val) != 0; return; }
    if (!strcmp(key, "pad_nav")) { int on = atoi(val); if (on < 0 || on > 2) on = 1; if (on != pad_nav_on) { pad_nav_on = on;   /* 2 = also in a match (rt_pad_nav_match) */ fprintf(stderr, "[pad] %s\n", on ? "menu navigation: the menu takes the controller (d-pad / stick, A, B, LB / RB)" : "menu navigation off: pointer"); fflush(stderr); } return; }
    if (!strcmp(key, "pad_touch")) {   /* controller navigation in the game's own menus (wzmGraphics.lua): a synthetic touch at
                                        * an element: "tap,x,y" or "drag,x1,y1,x2,y2", positions as 0..1 of the game window */
        char kind[8] = ""; float p[4] = { 0, 0, 0, 0 };
        int n = sscanf(val, "%7[a-z],%f,%f,%f,%f", kind, &p[0], &p[1], &p[2], &p[3]);
        float W = (float)win_w, H = (float)win_h;   /* the game's window (F11 fullscreen: not the real window) */
        int64_t t = now_ms_();
        if (n >= 3 && !strcmp(kind, "tap")) { tq_touch_g(0, 0, p[0] * W, p[1] * H, t); tq_touch_g(1, 0, p[0] * W, p[1] * H, t + 70); }
        else if (n >= 5 && !strcmp(kind, "drag")) {
            tq_touch_g(0, 0, p[0] * W, p[1] * H, t);
            for (int i = 1; i <= 8; i++) { float f = i / 8.0f; tq_touch_g(2, 0, (p[0] + (p[2] - p[0]) * f) * W, (p[1] + (p[3] - p[1]) * f) * H, t + 30 + i * 20); }
            tq_touch_g(1, 0, p[2] * W, p[3] * H, t + 220);
        } else { fprintf(stderr, "[pad] bad pad_touch '%s'\n", val); fflush(stderr); }
        return;
    }
    if (!strcmp(key, "kb_cancel")) { kbm_capreq = -1; InterlockedIncrement(&kbm_ui_gen); return; }
    if (!strcmp(key, "kb_resetall")) { for (int a = 0; a < KBM_NACT; a++) kbm_set_binding(a, KBM_ACT[a].def); kbm_capreq = -1; InterlockedIncrement(&kbm_ui_gen); return; }
    int a = kbm_act_index(val); if (a < 0) { fprintf(stderr, "[kbm] unknown action '%s' (%s)\n", val, key); return; }
    if (!strcmp(key, "kb_capture") || !strcmp(key, "kb_add")) { kbm_capadd = !strcmp(key, "kb_add"); kbm_capreq = a; }
    else if (!strcmp(key, "kb_reset")) { kbm_set_binding(a, KBM_ACT[a].def); kbm_capreq = -1; }
    InterlockedIncrement(&kbm_ui_gen);
}
int rt_pad_nav_match(void) { return pad_nav_on == 2; }   /* main.c: the controller goes to the menu navigation although a match runs */
int rt_kbm_menu_is_open(void) { return kbm_menu_open || kbm_capreq >= 0 || rt_overlay_vk_menu_open(); }
int rt_kbm_cfg_lua(char *buf, size_t n) {   /* kb_<action>="...", kb_capture="<action>", kb_capture_add=0|1, kb_gen=N, (no braces) */
    extern const char *rt_setting(const char *, const char *, const char *);
    int o = 0;
    for (int a = 0; a < KBM_NACT && o < (int)n - 120; a++) {
        const char *v = rt_setting("keybinds", KBM_ACT[a].name, KBM_ACT[a].def);
        o += snprintf(buf + o, n - o, "kb_%s=\"", KBM_ACT[a].name);
        for (const char *p = v; *p && o < (int)n - 8; p++) { if (*p == '"' || *p == '\\') buf[o++] = '\\'; if ((unsigned char)*p >= 0x20) buf[o++] = *p; }
        o += snprintf(buf + o, n - o, "\",");
    }
    int c = kbm_capreq;
    o += snprintf(buf + o, n - o, "kb_capture=\"%s\",kb_capture_add=%d,kb_gen=%ld,", c >= 0 && c < KBM_NACT ? KBM_ACT[c].name : "", kbm_capadd, (long)kbm_ui_gen);
    { static int boost = -1; if (boost < 0) { boost = atoi(rt_setting("input", "aim_look_sensitivity", "4")); if (boost < 0) boost = 0; }
      extern int rt_kbm_direct_active(void);
      o += snprintf(buf + o, n - o, "kbm_look_sens=%d,", rt_kbm_direct_active() ? boost : 0); }
    { LONG sq = pad_nav_seq; int k = sq > 24 ? 24 : (int)sq; char ev[32]; for (int i = 0; i < k; i++) ev[i] = pad_nav_ring[(sq - k + 1 + i) & 31]; ev[k] = 0;
      o += snprintf(buf + o, n - o, "pad_nav_seq=%ld,pad_nav_ev=\"%s\",", (long)sq, ev); }
    { extern volatile long rt_dpad_down_seq;   /* [survival] d-pad down / keyboard B presses in a match (main.c): opens the shop */
      o += snprintf(buf + o, n - o, "dpad_down_seq=%ld,click_seq=%ld,click_x=%.4f,click_y=%.4f,click_ar=%.4f,", (long)rt_dpad_down_seq,
                    (long)kbm_click_seq, kbm_click_x, kbm_click_y, kbm_click_ar); }
    return o;
}
/* ---- [input] mouse_aim = direct: 1:1 mouse aim ----
 * The game has no mouse look in a match (its mouse handler 0x20608f8 is a stub) and keeps the look angles where they
 * cannot be written, so the mouse sets a TARGET view angle (degrees per count, like a PC shooter) and the right stick is
 * steered every poll to bring the camera there. Feedback: the view angles the game renders with (image +0xb82081c
 * pitch, +0xb820820 yaw; WZM 3.10). The stick -> turn-rate curve of the game is learned while playing (per axis, hip /
 * aiming), starting from a measured default; no acceleration or dead zone reaches the player. */
#define DA_PITCH 0xb82081cULL
#define DA_YAW   0xb820820ULL
#define DA_BINS 21
static float da_rate[2][2][DA_BINS]; static int da_on; static volatile double da_last_use;
int rt_kbm_direct_active(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return da_on && kbm_cap && ts.tv_sec + ts.tv_nsec * 1e-9 - da_last_use < 1.0; }   /* [aiming][axis 0 yaw, 1 pitch][stick 0, 0.05 .. 1] -> deg/s */
static void da_defaults(void) {   /* measured on the dev PC at the raised look sensitivity (4, the most the game allows), hip fire; aiming starts at half */
    static const float Y[DA_BINS] = { 0, 0, 2, 8, 20, 37, 68, 104, 161, 233, 323, 422, 556, 699, 835, 952, 1084, 1215, 1291, 1362, 1380 };
    static const float PI_[DA_BINS] = { 0, 0, 1, 3, 7, 13, 23, 36, 55, 81, 108, 146, 193, 240, 300, 353, 414, 440, 460, 475, 485 };
    for (int a = 0; a < 2; a++) for (int i = 0; i < DA_BINS; i++) { da_rate[a][0][i] = Y[i] * (a ? 0.5f : 1.0f); da_rate[a][1][i] = PI_[i] * (a ? 0.5f : 1.0f); }
}
static float da_inv(int aim, int axis, float r) {   /* stick that turns at r deg/s (r >= 0); starts at the dead zone's edge */
    const float *t = da_rate[aim][axis]; if (r <= 0) return 0;
    int z = 0; while (z < DA_BINS - 1 && t[z + 1] <= 0.01f) z++;
    for (int i = z + 1; i < DA_BINS; i++) if (t[i] >= r) { float lo = t[i - 1], hi = t[i], f = hi > lo ? (r - lo) / (hi - lo) : 1; if (f < 0) f = 0; return (i - 1 + f) / 20.0f; }
    return 1;
}
static float da_wrap(float d) { while (d > 180) d -= 360; while (d < -180) d += 360; return d; }
#if WZM_DEV
volatile int rt_calib_on; volatile float rt_calib_ax[2];   /* calibration (main.c, wzm_calib.flag) drives the test pad's right stick */
#endif
/* [input] mouse_aim = native: the mouse movement goes into the game's own look-delta input (the gyro / touch-look
 * source 0x28926d0, rt.c), added to the controller look by the game itself: no stick curve, dead zone or follow loop.
 * Units of that input: see [input] native_scale (degrees per mouse count at sensitivity 1.0 = 0.1). */
static CRITICAL_SECTION gy_cs; static int gy_init; static float gy_p, gy_y; static volatile int gy_mode;
static float gy_k = 1.0f, gy_ky = 1.0f;
int rt_kbm_gyro_take(float *pitch, float *yaw) {
    if (!gy_init || !gy_mode) return 0;
    EnterCriticalSection(&gy_cs); *pitch = gy_p; *yaw = gy_y; gy_p = gy_y = 0; LeaveCriticalSection(&gy_cs);
    return 1;
}
/* ---- [input] mouse_aim = direct (2026-12-13): the mouse turns the view angles themselves ----
 * rt.c hooks the game's per-command gamepad look update 0x20e2924 (WZM 3.10) and, right after it, adds the mouse counts
 * collected since the last command to the client's (encrypted) view angles: rt_kbm_look_take gives them in degrees.
 * Every count arrives (no stick, no dead zone, no turn-rate cap, no smoothing), so small and fast moves both go 1:1.
 * Sensitivity: degrees per count = mouse_degrees (0.022) x 4.5 x mouse_sensitivity (1.0 -> 0.099), x mouse_ads_scale
 * (0.6) while the aim key is held, x mouse_sensitivity_y for vertical, invert_y. If the hook has not run for 0.5 s
 * (it should always run in a match) the old stick-following loop below takes over. */
static volatile double dl_seen; static volatile int kbm_aiming, dl_mode = 1;
static float dl_k = 0.099f, dl_ads = 0.6f, dl_ky = 1.0f; static int dl_inv;
static double kbm_now_(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec + ts.tv_nsec * 1e-9; }
void rt_kbm_look_seen(void) { dl_seen = kbm_now_(); }
static int dl_hook_live(double t) { return dl_seen > 0 && t - dl_seen < 0.5; }
int rt_kbm_look_take(float *dpitch, float *dyaw) {
    *dpitch = *dyaw = 0;
    if (!md_init) return 0;
    double x, y; EnterCriticalSection(&md_cs); x = dl_x; y = dl_y; dl_x = dl_y = 0; LeaveCriticalSection(&md_cs);
    if (!dl_mode || !kbm_cap) return 0;
    float k = dl_k * (kbm_aiming ? dl_ads : 1.0f);
    *dyaw = (float)(-x * k); *dpitch = (float)(y * k * dl_ky * (dl_inv ? -1 : 1));
    return 1;
}
/* ---- HUD prompts while keyboard + mouse are in use ----
 * The game only ever sees a controller, so its prompts show controller buttons ("[{+frag}]" -> LB). rt.c hooks the
 * key -> prompt text function 0x1f6e05c(controller, keynum): while keyboard + mouse were used last (not the real pad),
 * a controller button answers with the first key bound to the action that presses that button, as plain text ("[Q]",
 * "[LMB]", "[SPACE]"; the game's own keyboard key names draw nothing on mobile). The game resolves a prompt once per
 * text, so on a switch rt.c has it resolve all of them again (rt_kbm_prompt_state). [input] kbm_prompts (1). */
static volatile double kbm_last_in, pad_last_in;
void rt_pad_real_activity(void) {
    pad_last_in = kbm_now_();
#ifdef _WIN32
    /* for Windows a controller is no sign of life: without this the screen goes dark in the middle of a match. (SDL does it on Linux) */
    static double awake; if (pad_last_in - awake > 20) { awake = pad_last_in; SetThreadExecutionState(ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED); }
#endif
}
int rt_kbm_prompt_state(void) {   /* 1 = prompts should show keys (keyboard + mouse used last), 0 = controller buttons */
    static int on = -1, gen = -1; extern int rt_settings_gen(void); extern const char *rt_setting(const char *, const char *, const char *);
    { int g = rt_settings_gen(); if (g != gen) { gen = g; on = atoi(rt_setting("input", "kbm_prompts", "1")) != 0; } }
    return on && kbm_ever && kbm_last_in > 0 && kbm_last_in >= pad_last_in;
}
const char *rt_kbm_prompt_text(int keynum) {   /* NULL = leave the prompt as it is; else "[Q]", "[LMB]", "[SPACE]" */
    static char txt[20][24]; static int tgen = -1;
    if (!rt_kbm_prompt_state()) return NULL;
    uint16_t bit = 0; int kind = KB_BTN, slot;
    switch (keynum) {
    case 1: bit = 0x1000; break; case 2: bit = 0x2000; break; case 3: bit = 0x4000; break; case 4: bit = 0x8000; break;
    case 5: bit = 0x0100; break; case 6: bit = 0x0200; break; case 7: bit = 0x0010; break; case 8: bit = 0x0020; break;
    case 11: bit = 0x0040; break; case 12: bit = 0x0080; break;
    case 14: kind = KB_LT; break; case 15: kind = KB_RT; break;
    case 16: bit = 0x0001; break; case 17: bit = 0x0002; break; case 18: bit = 0x0004; break; case 19: bit = 0x0008; break;
    default: return NULL; }
    slot = keynum < 20 ? keynum : 0;
    kbm_binds_fresh();
    if (tgen != kbm_binds_gen) { tgen = kbm_binds_gen; memset(txt, 0, sizeof txt); }
    if (txt[slot][0]) return txt[slot];
    for (int a = 0; a < KBM_NACT; a++) {
        if (KBM_ACT[a].kind != kind || (kind == KB_BTN && KBM_ACT[a].bit != bit)) continue;
        int k = kbm_bind[a][0]; if (!k) continue;
        char n[20]; kbm_code_name(k, n);
        static const struct { const char *a, *b; } R[] = { { "Mouse1", "LMB" }, { "Mouse2", "RMB" }, { "Mouse3", "MMB" }, { "Mouse4", "MOUSE 4" },
            { "Mouse5", "MOUSE 5" }, { "WheelUp", "WHEEL UP" }, { "WheelDown", "WHEEL DOWN" }, { "PageUp", "PG UP" }, { "PageDown", "PG DN" }, { "CapsLock", "CAPS" } };
        for (unsigned i = 0; i < sizeof R / sizeof R[0]; i++) if (!strcmp(n, R[i].a)) { strcpy(n, R[i].b); break; }
        for (char *q = n; *q; q++) if (*q >= 'a' && *q <= 'z') *q -= 32;
        if (!n[0]) continue;
        snprintf(txt[slot], sizeof txt[slot], "[%s]", n);
#if WZM_DEV
        fprintf(stderr, "[kbm] prompt: controller key %d shows %s\n", keynum, txt[slot]); fflush(stderr);
#endif
        return txt[slot];
    }
    return NULL;
}
int rt_kbm_pad(uint16_t *buttons, float axes[6]) {
    if (!kbm_ever) return 0;
    uint16_t b = 0; float ax[6] = { 0 };
    static double last_t; static float vx, vy; static int aim_on, aim_was;
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); double t = ts.tv_sec + ts.tv_nsec * 1e-9, dt = last_t ? t - last_t : 0.016; last_t = t;
    if (dt <= 0) dt = 0.001; if (dt > 0.1) dt = 0.1;
    kbm_binds_fresh();
    extern const char *rt_setting(const char *, const char *, const char *);
    static int sgen = -1; static float sens = 1, sens_y = 1, smooth = 0.025f, floor_ = 0.16f, curve = 0.5f; static int inv_y, aim_toggle;
    static int da_mode; static float da_deg = 0.022f, da_ads = 0.6f, da_tau = 0.035f;
    static int touch_look, tl_down; static float tl_scale = 1, tl_ax = 0.62f, tl_ay = 0.38f, tl_x, tl_y;
    { extern int rt_settings_gen(void); int g = rt_settings_gen(); if (g != sgen) { sgen = g;
        sens = (float)atof(rt_setting("input", "mouse_sensitivity", "1.0")); if (sens <= 0) sens = 1;
        sens_y = (float)atof(rt_setting("input", "mouse_sensitivity_y", "1.0")); if (sens_y <= 0) sens_y = 1;
        smooth = (float)atof(rt_setting("input", "mouse_smoothing", "25")) / 1000.0f; if (smooth < 0) smooth = 0; if (smooth > 0.2f) smooth = 0.2f;
        floor_ = (float)atof(rt_setting("input", "mouse_deadzone", "0.16")); if (floor_ < 0) floor_ = 0; if (floor_ > 0.5f) floor_ = 0.5f;
        curve = (float)atof(rt_setting("input", "mouse_curve", "0.5")); if (curve < 0.2f) curve = 0.2f; if (curve > 2) curve = 2;
        inv_y = atoi(rt_setting("input", "invert_y", "0")) != 0; aim_toggle = atoi(rt_setting("input", "aim_toggle", "0")) != 0;
        touch_look = !strcmp(rt_setting("input", "mouse_look", "stick"), "touch");
        da_mode = !strcmp(rt_setting("input", "mouse_aim", "direct"), "direct") && !touch_look; da_defaults();
        gy_mode = !strcmp(rt_setting("input", "mouse_aim", "direct"), "native") && !touch_look;
        if (!gy_init) { InitializeCriticalSection(&gy_cs); gy_init = 1; }
        gy_k = (float)atof(rt_setting("input", "native_scale", "1.0")); if (gy_k <= 0) gy_k = 1.0f;
        da_deg = (float)atof(rt_setting("input", "mouse_degrees", "0.022")); if (da_deg <= 0) da_deg = 0.022f;
        da_ads = (float)atof(rt_setting("input", "mouse_ads_scale", "0.6")); if (da_ads <= 0) da_ads = 0.6f;
        da_tau = (float)atof(rt_setting("input", "aim_follow_ms", "35")) / 1000.0f; if (da_tau < 0.008f) da_tau = 0.008f; if (da_tau > 0.2f) da_tau = 0.2f;
        dl_mode = da_mode; dl_k = da_deg * sens * 4.5f; dl_ads = da_ads; dl_ky = sens_y; dl_inv = inv_y;
        tl_scale = (float)atof(rt_setting("input", "touch_look_scale", "1.0")); if (tl_scale <= 0) tl_scale = 1;
        tl_ax = (float)atof(rt_setting("input", "touch_look_x", "0.62")); tl_ay = (float)atof(rt_setting("input", "touch_look_y", "0.38"));
        if (tl_ax < 0.05f || tl_ax > 0.95f) tl_ax = 0.62f; if (tl_ay < 0.05f || tl_ay > 0.95f) tl_ay = 0.38f;
        fprintf(stderr, "[kbm] mouse look: %s\n", touch_look ? "touch (virtual finger in the look area)" : "right stick"); fflush(stderr); } }
    float dx = 0, dy = 0; if (md_init) { EnterCriticalSection(&md_cs); dx = pd_x; dy = pd_y; pd_x = pd_y = 0;
        if (!dl_hook_live(t) || !kbm_cap) dl_x = dl_y = 0;   /* nobody takes them: no jump when the hook starts again */
        LeaveCriticalSection(&md_cs); }
    { LONG w = InterlockedExchange(&rt_kbm_wheel, 0); if (w > 0) kbm_wheel_up_until = t + 0.12; else if (w < 0) kbm_wheel_dn_until = t + 0.12; }
    if (kbm_cap) {
        float lx = 0, ly = 0, lt = 0, rt = 0;
        for (int a = 0; a < KBM_NACT; a++) {
            if (KBM_ACT[a].kind == KB_FREE || !kbm_act_down(a, t)) continue;
            switch (KBM_ACT[a].kind) {
            case KB_BTN: b |= KBM_ACT[a].bit; break;
            case KB_LXN: lx -= 1; break; case KB_LXP: lx += 1; break; case KB_LYN: ly -= 1; break; case KB_LYP: ly += 1; break;
            case KB_LT: lt = 1; break; case KB_RT: rt = 1; break; }
        }
        if (lx > 1) lx = 1; if (lx < -1) lx = -1; if (ly > 1) ly = 1; if (ly < -1) ly = -1;
        if (lx && ly) { lx *= 0.7071f; ly *= 0.7071f; }
        if (aim_toggle) { int now = lt > 0; if (now && !aim_was) aim_on = !aim_on; aim_was = now; lt = aim_on ? 1.0f : 0.0f; } else aim_on = 0;
        ax[0] = lx; ax[1] = ly; ax[4] = lt; ax[5] = rt;
        kbm_aiming = lt > 0;
        if (b || lx || ly || lt || rt || dx || dy) kbm_last_in = t;
        if (inv_y) dy = -dy;
        /* [input] mouse_look = touch: the mouse drags a virtual finger in the touch-look area (1:1 like a finger on
         * the phone, no stick acceleration); it is lifted and put back near the anchor when it strays too far.
         * stick: mouse speed -> right stick (below). */
        if (touch_look) {
            float W = (float)win_w, H = (float)win_h;   /* the game's window pixels (tq_touch_g) */
            float axr = W * tl_ax, ayr = H * tl_ay, rad = H * 0.30f, k = sens * tl_scale;
            if (dx || dy) {
                if (!tl_down) { tl_x = axr; tl_y = ayr; tq_touch_g(0, 3, tl_x, tl_y, 0); tl_down = 1; }
                tl_x += dx * k; tl_y += dy * k * sens_y;
                if (fabsf(tl_x - axr) > rad || fabsf(tl_y - ayr) > rad) { tq_touch_g(1, 3, tl_x, tl_y, 0); tl_x = axr; tl_y = ayr; tq_touch_g(0, 3, tl_x, tl_y, 0); }
                else tq_touch_g(2, 3, tl_x, tl_y, 0);
            }
            vx = vy = 0; dx = dy = 0;
        }
        /* mouse speed (window pixels / s, smoothed) -> right stick; the floor gets past the game's dead zone */
        float k = smooth > 0 ? (float)(dt / (dt + smooth)) : 1.0f; vx += (float)(dx / dt - vx) * k; vy += (float)(dy * sens_y / dt - vy) * k;
        if (!dx && !dy) { vx *= 0.5f; vy *= 0.5f; }
        float full = 2400.0f / sens;
        for (int i = 0; i < 2; i++) { float v = i ? vy : vx, m = fabsf(v) / full; float o = 0;
            if (m > 0.004f) { o = floor_ + (1.0f - floor_) * powf(m > 1 ? 1 : m, curve); if (o > 1) o = 1; }
            ax[2 + i] = v < 0 ? -o : o; }
        if (gy_mode) {   /* native: counts -> the game's look-delta input (consumed by the hook on 0x28926d0) */
            int aiming = lt > 0; float k = sens * (aiming ? da_ads : 1.0f) * gy_k;
            EnterCriticalSection(&gy_cs); gy_y += -dx * k; gy_p += dy * k * sens_y; LeaveCriticalSection(&gy_cs);
            ax[2] = ax[3] = 0; da_last_use = t; da_on = 1;
        } else
        if (da_mode && dl_hook_live(t)) {   /* direct: the view-angle hook turns the view, not the stick */
            ax[2] = ax[3] = 0; da_on = 0;
        }
#ifndef WZM_TARGET_452
        else if (da_mode && rt_img_base) {   /* fallback (hook not running): mouse counts -> target angles, the stick follows */
            static float ty, tp, yprev, pprev, sx1, sy1, sx2, sy2; static double sat_since;
            float yaw = *(volatile float *)(uintptr_t)(rt_img_base + DA_YAW), pit = *(volatile float *)(uintptr_t)(rt_img_base + DA_PITCH);
            if (yaw == yaw && pit == pit && fabsf(yaw) < 1000 && fabsf(pit) < 100) {
                int aiming = lt > 0;
                float mx = dx, my = dy;                         /* counts (dy already inverted when invert_y is on) */
                float k = da_deg * sens * 4.5f * (aiming ? da_ads : 1.0f);   /* 4.5: sensitivity 1.0 = 0.1 deg per count */
                if (!da_on) { ty = yaw; tp = pit; yprev = yaw; pprev = pit; sx1 = sy1 = sx2 = sy2 = 0; da_on = 1; }
                /* learn the game's curve from what the last steady stick did */
                if (dt > 0.0005) {
                    float oy = da_wrap(yaw - yprev) / (float)dt, op = (pit - pprev) / (float)dt;
                    if (fabsf(sx1) > 0.04f && fabsf(sx1 - sx2) < 0.03f && -oy * sx1 > 0) { int b = (int)(fabsf(sx1) * 20 + 0.5f); if (b > 0 && b < DA_BINS) da_rate[aiming][0][b] += 0.01f * (fabsf(oy) - da_rate[aiming][0][b]); }
                    if (fabsf(sy1) > 0.04f && fabsf(sy1 - sy2) < 0.03f && op * sy1 > 0) { int b = (int)(fabsf(sy1) * 20 + 0.5f); if (b > 0 && b < DA_BINS) da_rate[aiming][1][b] += 0.01f * (fabsf(op) - da_rate[aiming][1][b]); }
                    for (int a2 = 0; a2 < 2; a2++) for (int i = 1; i < DA_BINS; i++) if (da_rate[aiming][a2][i] < da_rate[aiming][a2][i - 1]) da_rate[aiming][a2][i] = da_rate[aiming][a2][i - 1];
                }
                ty = da_wrap(ty - mx * k); tp += my * k * sens_y;
                if (tp > 84.5f) tp = 84.5f; if (tp < -84.5f) tp = -84.5f;
                float ey = da_wrap(ty - yaw), ep = tp - pit;
                /* the game moved the view by itself (respawn, kill cam, vehicle seat): start again from where it is */
                { float jy = fabsf(da_wrap(yaw - yprev)), jp = fabsf(pit - pprev), j = jy > jp ? jy : jp;
                  if (j > 60 || (j > 15 && fabsf(sx1) < 0.05f && fabsf(sy1) < 0.05f)) { ty = yaw; tp = pit; ey = ep = 0; } }
                float sx = ey ? -copysignf(da_inv(aiming, 0, fabsf(ey) / da_tau), ey) : 0, sy = ep ? copysignf(da_inv(aiming, 1, fabsf(ep) / da_tau), ep) : 0;
                if (fabsf(ey) < 0.01f) sx = 0; if (fabsf(ep) < 0.01f) sy = 0;
                /* the view does not follow (a menu, a cut scene, frozen at the end of a match): no progress for 0.4 s */
                { static float best; float e = fabsf(ey) + fabsf(ep);
                  if (e < 1.0f || !sat_since || e < best - 2.0f) { sat_since = t; best = e; }
                  else if (t - sat_since > 0.4) { ty = yaw; tp = pit; sx = sy = 0; sat_since = t; best = 0; } }
#if WZM_DEV
                { static FILE *tf; static int on = -1; if (on < 0) on = atoi(rt_setting("debug", "aim_trace", "0")) != 0;   /* [debug] aim_trace=1 */
                  if (on) { if (!tf) tf = fopen("aim_trace.txt", "w");
                    if (tf) fprintf(tf, "%.4f %.1f %.1f %.3f %.3f %.3f %.3f %.3f %.3f %d\n", t, mx, my, ty, yaw, sx, tp, pit, sy, aiming); } }
#endif
                sx2 = sx1; sy2 = sy1; sx1 = sx; sy1 = sy; yprev = yaw; pprev = pit; da_last_use = t;
                ax[2] = sx; ax[3] = sy;
            }
        }
#endif
    } else { vx = vy = 0; aim_on = aim_was = 0; da_on = 0; }
    if (tl_down && (!kbm_cap || !touch_look)) { tq_touch_g(1, 3, tl_x, tl_y, 0); tl_down = 0; }
    *buttons = b; memcpy(axes, ax, sizeof ax);
    return 1;
}
#if WZM_DEV && defined(_WIN32)
/* [debug] fake_kbm=1: a file wzm_kbm.txt in the game folder is played once and renamed wzm_kbm.done. One command per
 * line: "k <key> <ms>" holds a key (a letter / digit, or a hex virtual-key code like 0x20), "m <dx> <dy> <steps> <ms>"
 * moves the mouse in steps over ms, "b <button bit> <ms>" holds a mouse button, "w <notches>", "p <ms>" waits,
 * "c <x> <y> <ms>" taps the screen (free mouse / touch) at window pixel x,y. */
static void fake_key_(int vk, int down) {
    UINT sc = MapVirtualKeyA((UINT)vk, 0); LPARAM l = 1 | ((LPARAM)sc << 16) | (down ? 0 : (3u << 30));
    PostMessageA((HWND)win_hwnd, down ? WM_KEYDOWN : WM_KEYUP, (WPARAM)vk, l);
}
static DWORD WINAPI fake_kbm_thread(LPVOID arg) {
    (void)arg;
    for (;;) {
        Sleep(200);
        FILE *f = fopen("wzm_kbm.txt", "r"); if (!f) continue;
        char ln[200]; int n = 0;
        while (fgets(ln, sizeof ln, f)) {
            char cmd = 0, a[32] = { 0 }; int b = 0, c = 0, d = 0;
            if (sscanf(ln, " %c %31s %d %d %d", &cmd, a, &b, &c, &d) < 1) continue;
            n++;
            if (cmd == 'k') { int vk = (a[0] == '0' && a[1] == 'x') ? (int)strtol(a, NULL, 16) : (a[0] >= 'a' && a[0] <= 'z') ? a[0] - 32 : a[0];
                              fake_key_(vk, 1); Sleep(b > 0 ? b : 100); fake_key_(vk, 0); }
            else if (cmd == 'm') { int dx = atoi(a), steps = c > 0 ? c : 1; for (int i = 0; i < steps; i++) { if (kbm_cap) md_add((float)dx / steps, (float)b / steps); Sleep(d > 0 ? d / steps : 10); } }
            else if (cmd == 'b') { int bit = atoi(a); if (kbm_cap) { mouse_button_(bit, 1); Sleep(b > 0 ? b : 100); mouse_button_(bit, 0); } }
            else if (cmd == 'w') { if (kbm_cap) mouse_wheel_(atoi(a)); }
            else if (cmd == 'c') { float cx = (float)atof(a), cy = (float)b; tq_touch(0, 0, cx, cy, 0); Sleep(c > 0 ? c : 80); tq_touch(1, 0, cx, cy, 0); }
            else if (cmd == 'p') Sleep(atoi(a));
            Sleep(30);
        }
        fclose(f); remove("wzm_kbm.done"); rename("wzm_kbm.txt", "wzm_kbm.done");
        fprintf(stderr, "[kbm] fake input: played %d commands (captured %d)\n", n, (int)kbm_cap); fflush(stderr);
    }
    return 0;
}
#endif
/* ---------------- gamepad: XInput (Xbox and Xbox-compatible controllers) ----------------
 * main.c polls this and turns it into an Android gamepad for the game's controller library (Paddleboat).
 * axes: [0] left x, [1] left y, [2] right x, [3] right y (Android: right/down positive, dead zone applied), [4] left
 * trigger, [5] right trigger (0..1). */
typedef struct { WORD wButtons; BYTE bLeftTrigger, bRightTrigger; SHORT sThumbLX, sThumbLY, sThumbRX, sThumbRY; } XPadRaw;
typedef struct { DWORD dwPacketNumber; XPadRaw Gamepad; } XStateRaw;
static float pad_stick_(SHORT v, float dz) {   /* one axis already scaled by the radial dead zone below */
    return (float)v / 32767.0f;
}
static void pad_deadzone_(float *x, float *y, float dz) {   /* radial dead zone, rescaled so the edge of the zone is 0 */
    float m = sqrtf(*x * *x + *y * *y);
    if (m <= dz) { *x = *y = 0; return; }
    float k = (m > 1.0f ? 1.0f : m); k = (k - dz) / (1.0f - dz) / m;
    *x *= k; *y *= k; if (*x > 1) *x = 1; if (*x < -1) *x = -1; if (*y > 1) *y = 1; if (*y < -1) *y = -1;
}
#ifdef _WIN32
/* ---------------- Nintendo Switch Pro Controller (HID, USB or Bluetooth) ----------------
 * XInput does not see it, so it is read directly: a background thread finds a device 057e:2009 (also third-party pads
 * that report as one), does the USB handshake when on USB, switches it to the full report mode (0x30: 12-bit sticks)
 * and lights player LED 1. Simple-mode reports (0x3F) work too. main.c reads it as controller slot 5 and announces it
 * to the game like the Xbox pad. Sticks: centre taken at connect, range learned while playing, radial dead zone.
 * [input] switch_pro (1) turns it on / off; switch_layout = label (A is A, as printed: default) | position (the
 * bottom button is A, like an Xbox pad). */
typedef struct { ULONG Size; USHORT VendorID, ProductID, VersionNumber; } WzHidAttr;
typedef struct { USHORT Usage, UsagePage, InputReportByteLength, OutputReportByteLength, FeatureReportByteLength, Reserved[17], f[10]; } WzHidCaps;
static CRITICAL_SECTION sw_cs; static volatile LONG sw_started, sw_connected; static DWORD sw_last_err; static uint16_t sw_b; static float sw_ax[6];
static int sw_write(HANDLE h, uint8_t *buf, int len) { DWORD w = 0; return WriteFile(h, buf, (DWORD)len, &w, NULL) && w == (DWORD)len; }
static int sw_read(HANDLE h, uint8_t *buf, int len, DWORD ms) {   /* one input report or 0 after ms */
    OVERLAPPED ov; memset(&ov, 0, sizeof ov); ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL); DWORD got = 0; int r = 0;
    if (ReadFile(h, buf, (DWORD)len, &got, &ov)) r = (int)got;
    else if (GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, ms) == WAIT_OBJECT_0) r = GetOverlappedResult(h, &ov, &got, FALSE) ? (int)got : -1;
        else { CancelIo(h); if (GetOverlappedResult(h, &ov, &got, TRUE)) r = (int)got; else r = GetLastError() == ERROR_OPERATION_ABORTED ? 0 : -1; }
    } else r = -1;
    if (r < 0) sw_last_err = GetLastError();
    CloseHandle(ov.hEvent); return r;
}
static int sw_outlen = 64, sw_inlen = 64;   /* the device's output report length (HidP_GetCaps): every write must be exactly this long */
static int sw_write_ov(HANDLE h, uint8_t *src, int len) {
    uint8_t *buf = calloc(1, (size_t)(sw_outlen > len ? sw_outlen : len)); memcpy(buf, src, (size_t)len); len = sw_outlen > len ? sw_outlen : len;
    OVERLAPPED ov; memset(&ov, 0, sizeof ov); ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL); DWORD w = 0; int ok = 0;
    if (WriteFile(h, buf, (DWORD)len, &w, &ov)) ok = 1;
    else if (GetLastError() == ERROR_IO_PENDING) { if (WaitForSingleObject(ov.hEvent, 500) == WAIT_OBJECT_0 && GetOverlappedResult(h, &ov, &w, FALSE)) ok = 1; else { CancelIo(h); GetOverlappedResult(h, &ov, &w, TRUE); } }   /* (waited for: the buffer and ov go away below) */
    if (!ok) sw_last_err = GetLastError();
    CloseHandle(ov.hEvent); free(buf); return ok;
}
static void sw_subcmd(HANDLE h, int outlen, uint8_t cmd, const uint8_t *arg, int n) {
    static uint8_t cnt; uint8_t b[64]; memset(b, 0, sizeof b);
    static const uint8_t rumble[8] = { 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40 };   /* neutral */
    b[0] = 0x01; b[1] = (uint8_t)(cnt++ & 0x0f); memcpy(b + 2, rumble, 8); b[10] = cmd; if (n > 0) memcpy(b + 11, arg, (size_t)n);
    (void)outlen; sw_write_ov(h, b, 49);
    uint8_t in[512]; for (int i = 0; i < 6; i++) { int r = sw_read(h, in, sw_inlen, 60); if (r > 0 && in[0] == 0x21) break; }   /* reply */
}
static void sw_usb_cmd(HANDLE h, int outlen, uint8_t c) {
    uint8_t b[64]; memset(b, 0, sizeof b); b[0] = 0x80; b[1] = c; (void)outlen; sw_write_ov(h, b, 2);
    uint8_t in[512]; for (int i = 0; i < 6; i++) { int r = sw_read(h, in, sw_inlen, 60); if (r > 1 && in[0] == 0x81 && in[1] == c) break; }
}
static HANDLE sw_find(int *inlen, int *outlen, int *usb) {
    static HMODULE hid, sapi; static void (WINAPI *GetHidGuid)(GUID *); static BOOLEAN (WINAPI *GetAttr)(HANDLE, WzHidAttr *);
    static BOOLEAN (WINAPI *GetPre)(HANDLE, void **); static BOOLEAN (WINAPI *FreePre)(void *); static LONG (WINAPI *GetCaps)(void *, WzHidCaps *);
    static HDEVINFO (WINAPI *ClassDevs)(const GUID *, PCWSTR, HWND, DWORD); static BOOL (WINAPI *EnumIf)(HDEVINFO, void *, const GUID *, DWORD, SP_DEVICE_INTERFACE_DATA *);
    static BOOL (WINAPI *IfDetail)(HDEVINFO, SP_DEVICE_INTERFACE_DATA *, SP_DEVICE_INTERFACE_DETAIL_DATA_W *, DWORD, DWORD *, void *); static BOOL (WINAPI *Destroy)(HDEVINFO);
    if (!hid) { hid = LoadLibraryA("hid.dll"); sapi = LoadLibraryA("setupapi.dll"); if (!hid || !sapi) return INVALID_HANDLE_VALUE;
        GetHidGuid = (void *)GetProcAddress(hid, "HidD_GetHidGuid"); GetAttr = (void *)GetProcAddress(hid, "HidD_GetAttributes");
        GetPre = (void *)GetProcAddress(hid, "HidD_GetPreparsedData"); FreePre = (void *)GetProcAddress(hid, "HidD_FreePreparsedData"); GetCaps = (void *)GetProcAddress(hid, "HidP_GetCaps");
        ClassDevs = (void *)GetProcAddress(sapi, "SetupDiGetClassDevsW"); EnumIf = (void *)GetProcAddress(sapi, "SetupDiEnumDeviceInterfaces");
        IfDetail = (void *)GetProcAddress(sapi, "SetupDiGetDeviceInterfaceDetailW"); Destroy = (void *)GetProcAddress(sapi, "SetupDiDestroyDeviceInfoList"); }
    if (!GetHidGuid || !GetAttr || !GetPre || !FreePre || !GetCaps || !ClassDevs || !EnumIf || !IfDetail || !Destroy) return INVALID_HANDLE_VALUE;
    GUID g; GetHidGuid(&g);
    HDEVINFO di = ClassDevs(&g, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE); if (di == INVALID_HANDLE_VALUE) return INVALID_HANDLE_VALUE;
    HANDLE found = INVALID_HANDLE_VALUE;
    for (DWORD i = 0; found == INVALID_HANDLE_VALUE && i < 256; i++) {
        SP_DEVICE_INTERFACE_DATA ifd; memset(&ifd, 0, sizeof ifd); ifd.cbSize = sizeof ifd;
        if (!EnumIf(di, NULL, &g, i, &ifd)) break;
        DWORD need = 0; IfDetail(di, &ifd, NULL, 0, &need, NULL); if (!need || need > 4096) continue;
        SP_DEVICE_INTERFACE_DETAIL_DATA_W *dd = calloc(1, need); dd->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (IfDetail(di, &ifd, dd, need, NULL, NULL)) {
            HANDLE h = CreateFileW(dd->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                WzHidAttr at; memset(&at, 0, sizeof at); at.Size = sizeof at;
                if (GetAttr(h, &at) && at.VendorID == 0x057e && at.ProductID == 0x2009) {
                    void *pp = NULL; WzHidCaps caps; memset(&caps, 0, sizeof caps);
                    if (GetPre(h, &pp)) { GetCaps(pp, &caps); FreePre(pp); }
                    *inlen = caps.InputReportByteLength ? caps.InputReportByteLength : 64; *outlen = caps.OutputReportByteLength ? caps.OutputReportByteLength : 64;
                    *usb = wcsstr(dd->DevicePath, L"usb") || wcsstr(dd->DevicePath, L"USB");
                    found = h;
                } else CloseHandle(h);
            }
        }
        free(dd);
    }
    Destroy(di);
    return found;
}
static void sw_publish(uint16_t b, const float ax[6], int conn) {
    EnterCriticalSection(&sw_cs); sw_b = b; memcpy(sw_ax, ax, sizeof sw_ax); LeaveCriticalSection(&sw_cs); InterlockedExchange(&sw_connected, conn);
}
static DWORD WINAPI sw_thread(LPVOID arg) {
    (void)arg; float zero[6] = { 0 };
    for (;;) {
        int inlen = 64, outlen = 64, usb = 0;
        HANDLE h = sw_find(&inlen, &outlen, &usb);
        if (h == INVALID_HANDLE_VALUE) { Sleep(2000); continue; }
        sw_outlen = outlen < 2 ? 64 : outlen > 512 ? 512 : outlen; sw_inlen = inlen < 2 ? 64 : inlen > 512 ? 512 : inlen;
        if (usb) { sw_usb_cmd(h, outlen, 0x02); sw_usb_cmd(h, outlen, 0x03); sw_usb_cmd(h, outlen, 0x02); sw_usb_cmd(h, outlen, 0x04); }
        uint8_t a30 = 0x30, led = 0x01; sw_subcmd(h, outlen, 0x03, &a30, 1); sw_subcmd(h, outlen, 0x30, &led, 1);

        extern const char *rt_setting(const char *, const char *, const char *);
        int pos = !strcmp(rt_setting("input", "switch_layout", "label"), "position");
        float cx[4] = { 2048, 2048, 2048, 2048 }, rng[4] = { 1250, 1250, 1250, 1250 }; int have_c = 0, fails = 0, reports = 0;
        static int said_off;
        uint8_t in[512];
        for (;;) {
            int r = sw_read(h, in, sw_inlen, 1000);
            if (r < 0) { if (++fails > 3) break; Sleep(100); continue; }
            fails = 0; if (r == 0) continue;
            uint16_t b = 0; float ax[6] = { 0 }; int bA, bB, bX, bY, L, R, ZL, ZR, mn, pl, ls, rs, du, dd, dl, dr;
            if (in[0] == 0x30 && r >= 12) {
                uint8_t br = in[3], bs = in[4], bl = in[5];
                bY = br & 0x01; bX = br & 0x02; bB = br & 0x04; bA = br & 0x08; R = br & 0x40; ZR = br & 0x80;
                mn = bs & 0x01; pl = bs & 0x02; rs = bs & 0x04; ls = bs & 0x08;
                dd = bl & 0x01; du = bl & 0x02; dr = bl & 0x04; dl = bl & 0x08; L = bl & 0x40; ZL = bl & 0x80;
                int raw[4] = { in[6] | ((in[7] & 0x0f) << 8), (in[7] >> 4) | (in[8] << 4), in[9] | ((in[10] & 0x0f) << 8), (in[10] >> 4) | (in[11] << 4) };
                if (!have_c) { for (int k = 0; k < 4; k++) cx[k] = (raw[k] > 1400 && raw[k] < 2700) ? (float)raw[k] : 2048.0f; have_c = 1; }
                float v[4];
                for (int k = 0; k < 4; k++) { float d = raw[k] - cx[k]; if (fabsf(d) > rng[k]) rng[k] = fabsf(d); v[k] = d / rng[k]; }
                ax[0] = v[0]; ax[1] = -v[1]; ax[2] = v[2]; ax[3] = -v[3];   /* up is positive on the pad, down on Android */
            } else if (in[0] == 0x3f && r >= 12) {
                uint8_t b1 = in[1], b2 = in[2], hat = in[3];
                bB = b1 & 0x01; bA = b1 & 0x02; bY = b1 & 0x04; bX = b1 & 0x08; L = b1 & 0x10; R = b1 & 0x20; ZL = b1 & 0x40; ZR = b1 & 0x80;
                mn = b2 & 0x01; pl = b2 & 0x02; ls = b2 & 0x04; rs = b2 & 0x08;
                du = hat == 0 || hat == 1 || hat == 7; dr = hat >= 1 && hat <= 3; dd = hat >= 3 && hat <= 5; dl = hat >= 5 && hat <= 7;
                for (int k = 0; k < 4; k++) { int v = in[4 + 2 * k] | (in[5 + 2 * k] << 8); ax[k] = (v - 32768) / 32768.0f; }
            } else continue;
            pad_deadzone_(&ax[0], &ax[1], 0.12f); pad_deadzone_(&ax[2], &ax[3], 0.12f);
            ax[4] = ZL ? 1.0f : 0.0f; ax[5] = ZR ? 1.0f : 0.0f;
            if (pos) { if (bB) b |= 0x1000; if (bA) b |= 0x2000; if (bY) b |= 0x4000; if (bX) b |= 0x8000; }
            else { if (bA) b |= 0x1000; if (bB) b |= 0x2000; if (bX) b |= 0x4000; if (bY) b |= 0x8000; }
            if (L) b |= 0x0100; if (R) b |= 0x0200; if (ls) b |= 0x0040; if (rs) b |= 0x0080; if (pl) b |= 0x0010; if (mn) b |= 0x0020;
            if (du) b |= 0x0001; if (dd) b |= 0x0002; if (dl) b |= 0x0004; if (dr) b |= 0x0008;
            if (!reports++) { fprintf(stderr, "[pad] Switch Pro Controller connected (%s, %s reports)\n", usb ? "USB" : "Bluetooth", in[0] == 0x30 ? "full" : "simple"); fflush(stderr); said_off = 0; }
            sw_publish(b, ax, 1);
        }
        CloseHandle(h); sw_publish(0, zero, 0);
        if (reports) { fprintf(stderr, "[pad] Switch Pro Controller disconnected\n"); fflush(stderr); Sleep(1000); }
        else {   /* paired but switched off (Windows still lists it), or not answering: say it once, look again later */
            if (!said_off) { said_off = 1; fprintf(stderr, "[pad] Switch Pro Controller is paired (%s) but not answering (error %lu, report sizes in %d / out %d): switched off? Looking again every 5 s\n", usb ? "USB" : "Bluetooth", (unsigned long)sw_last_err, sw_inlen, sw_outlen); fflush(stderr); }
            Sleep(5000);
        }
    }
    return 0;
}
static int rt_switch_read(uint16_t *buttons, float axes[6]) {
    if (!sw_started) {
        extern const char *rt_setting(const char *, const char *, const char *);
        if (!atoi(rt_setting("input", "switch_pro", "1"))) return 0;
        if (InterlockedExchange(&sw_started, 1) == 0) { InitializeCriticalSection(&sw_cs); CreateThread(NULL, 0, sw_thread, NULL, 0, NULL); }
        return 0;
    }
    if (!sw_connected) return 0;
    EnterCriticalSection(&sw_cs); *buttons = sw_b; memcpy(axes, sw_ax, sizeof sw_ax); LeaveCriticalSection(&sw_cs);
    return 1;
}
/* another program is in front: the controller belongs to it (XInput and HID do not ask; Linux: lx_pads_snapshot).
 * Only once the game has been in front: a window that did not come up on top can still be used. [input] pad_background=1 =
 * the game always takes it */
static int pad_front_(void) {
    extern const char *rt_setting(const char *, const char *, const char *);
    static int bg = -1, was = 1, seen; if (bg < 0) bg = atoi(rt_setting("input", "pad_background", "0")) != 0;
    if (bg || !win_hwnd) return 1;
    HWND f = GetForegroundWindow(); DWORD pid = 0;
    if (f) { GetWindowThreadProcessId(f, &pid); was = pid == GetCurrentProcessId(); seen |= was; }   /* no window at all: between two, as it was */
    return was || !seen;
}
int rt_pad_read(int slot, uint16_t *buttons, float axes[6]) {
    static DWORD (WINAPI *get)(DWORD, XStateRaw *); static int tried;
    if (!tried) { tried = 1; const char *dl[] = { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" };
        for (int i = 0; i < 3 && !get; i++) { HMODULE h = LoadLibraryA(dl[i]); if (h) get = (DWORD (WINAPI *)(DWORD, XStateRaw *))(void *)GetProcAddress(h, "XInputGetState"); }
        fprintf(stderr, "[pad] XInput %s\n", get ? "loaded" : "not available: no controller support"); }
    /* test pad (no hardware needed): [debug] fake_pad=1 adds a controller in slot 0 whose state is the first line of
     * wzm_pad.txt in the game folder: "<buttons hex, XInput bits> <lx> <ly> <rx> <ry> <lt> <rt>" (Android directions) */
#if WZM_DEV
    { static int fake = -1; extern const char *rt_setting(const char *, const char *, const char *);
      if (fake < 0) fake = atoi(rt_setting("debug", "fake_pad", "0"));
      static int fkbm = -1; if (fkbm < 0) fkbm = atoi(rt_setting("debug", "fake_kbm", "0"));   /* both: made-up pad and keyboard + mouse together */
      if (fake && !(slot == 4 && fkbm)) { if (slot != 0) return 0;
          unsigned bb = 0; float v[6] = { 0 }; FILE *f = fopen("wzm_pad.txt", "r");
          if (f) { if (fscanf(f, "%x %f %f %f %f %f %f", &bb, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) < 1) bb = 0; fclose(f); }
          if (rt_calib_on) { v[2] = rt_calib_ax[0]; v[3] = rt_calib_ax[1]; }
          *buttons = (uint16_t)bb; for (int i = 0; i < 6; i++) axes[i] = v[i]; return 1; } }
#endif
    if (slot == 4) { extern int rt_kbm_pad(uint16_t *, float *); return rt_kbm_pad(buttons, axes); }   /* keyboard + mouse */
    if (slot == 5) { int on = rt_switch_read(buttons, axes);                                           /* Switch Pro Controller (HID) */
        if (on && !pad_front_()) { *buttons = 0; memset(axes, 0, 6 * sizeof *axes); } return on; }
    if (!get || slot < 0 || slot > 3) return 0;
    XStateRaw st; memset(&st, 0, sizeof st);
    if (get((DWORD)slot, &st) != 0) return 0;
    if (!pad_front_()) memset(&st, 0, sizeof st);
    *buttons = st.Gamepad.wButtons;
    float lx = pad_stick_(st.Gamepad.sThumbLX, 0), ly = -pad_stick_(st.Gamepad.sThumbLY, 0);
    float rx = pad_stick_(st.Gamepad.sThumbRX, 0), ry = -pad_stick_(st.Gamepad.sThumbRY, 0);
    pad_deadzone_(&lx, &ly, 7849.0f / 32767.0f); pad_deadzone_(&rx, &ry, 8689.0f / 32767.0f);
    float lt = st.Gamepad.bLeftTrigger > 30 ? (st.Gamepad.bLeftTrigger - 30) / 225.0f : 0, rt = st.Gamepad.bRightTrigger > 30 ? (st.Gamepad.bRightTrigger - 30) / 225.0f : 0;
    axes[0] = lx; axes[1] = ly; axes[2] = rx; axes[3] = ry; axes[4] = lt; axes[5] = rt;
    return 1;
}
#endif
static void key_event(int down, WPARAM vk, LPARAM l);
static HWND pc_hwnd;
/* ---------------- controller cursor (menus) ----------------
 * The mobile menus are touch-only: they take no controller focus. In menus the controller drives the mouse pointer
 * instead: left stick moves it (system cursor over the game window), A = finger down / up at the pointer (hold to drag),
 * right stick = scroll (short swipes), B = Back (Esc). [input] pad_cursor_speed = window pixels per second at full tilt. */
int rt_in_frontend(void) {   /* 0 in a match, 1 in menus / boot. The map dvar keeps saying mp_frontend_mgl in local matches;
                               * the frontend 3D scene state is 8/9 in menus and 0 in a match (client state 2 = past boot) */
    extern int rt_target_in_frontend(void) __attribute__((weak));
    if (rt_target_in_frontend) return rt_target_in_frontend();
    extern uint64_t rt_img_base; if (!rt_img_base) return 1;
    int sv = *(volatile int32_t *)(uintptr_t)(rt_img_base + 0xba11cb8);
    uint8_t cl = 0; { uint8_t ci = *(volatile uint8_t *)(uintptr_t)(rt_img_base + 0xba11ca4); uint64_t tab = *(volatile uint64_t *)(uintptr_t)(rt_img_base + 0x565ee38);
                      if (tab) cl = *(volatile uint8_t *)(uintptr_t)(tab + (uint64_t)ci * 0x120 + 8); }
    return !(sv == 0 && cl == 2);
}
#ifdef _WIN32
void rt_pad_cursor_hide(void) { if (pc_hwnd) ShowWindowAsync(pc_hwnd, SW_HIDE); }
#else
void rt_pad_cursor_hide(void) {}   /* Linux: the system pointer itself is moved (no pointer window to hide) */
#endif
/* [navheld] A on LOADOUT in the pause menu opened the loadouts and, still down, also equipped the marked one: what was held while another one
 * got the controller counted as a new press. So whenever it changes hands (0 the game, 1 the pointer, 2 our page) every button that is down then belongs to the
 * page before and counts for nobody until it was let go once: opening a page (A, START, d-pad) and closing one (B did not close the next menu or crouch).
 * Returns the buttons to leave out. main.c calls it before each read of the pad; pad_who is what rt_pad_cursor goes by, so both see the same change. */
static int pad_who = -1, pad_fresh;
uint16_t rt_pad_held(uint16_t b, int cursor) {
    static uint16_t old; int who = !cursor ? 0 : pad_nav_on ? 2 : 1;
    if (who != pad_who) { if (pad_who >= 0) old = b; pad_who = who; pad_fresh = 1; }
    old &= b; return old;
}
void rt_pad_cursor(uint16_t b, const float ax[6], double dt) {
    static float cx = -1, cy = -1; static POINT last_set = { -100000, -100000 }; static int a_down, b_down, speed = -1;
    static double scroll_wait;
    extern const char *rt_setting(const char *, const char *, const char *);
    if (speed < 0) { speed = atoi(rt_setting("input", "pad_cursor_speed", "1400")); if (speed < 100) speed = 1400; }
    if (!win_hwnd) return;
    if (pad_who == 2) {   /* our screen has the controller: no pointer, presses go to the Lua side */
        static uint16_t prev; static int dir = -1; static double held, next_rep;
        if (a_down) { a_down = 0; tq_touch(1, 0, cx < 0 ? 0 : cx, cy < 0 ? 0 : cy, 0); }
        if (b_down) { b_down = 0; key_event(0, VK_ESCAPE, 0); }
        rt_pad_cursor_hide();
        if (dt > 0.1) dt = 0.1;
        static int wait; int fresh = pad_fresh; if (fresh) { pad_fresh = 0; prev = 0; dir = -1; wait = 1; }   /* [navheld] a stick or trigger still held, too: the player walks while the page opens */
        int d = -1;   /* 0 up 1 down 2 left 3 right: d-pad, else the left stick past half way (main axis) */
        if (b & 0x1) d = 0; else if (b & 0x2) d = 1; else if (b & 0x4) d = 2; else if (b & 0x8) d = 3;
        else if (fabsf(ax[0]) > 0.5f || fabsf(ax[1]) > 0.5f) d = wait ? -1 : fabsf(ax[0]) > fabsf(ax[1]) ? (ax[0] < 0 ? 2 : 3) : (ax[1] < 0 ? 0 : 1);
        else wait = 0;
        static const char DK[4] = { 'U', 'D', '<', '>' };
        if (d != dir) { dir = d; held = 0; next_rep = 0.38; if (d >= 0) pad_nav_push(DK[d]); }
        else if (d >= 0) { held += dt; if (held >= next_rep) { next_rep += 0.13; pad_nav_push(DK[d]); } }
        static const struct { uint16_t m; char k; } BK[] = { { 0x1000, 'A' }, { 0x2000, 'B' }, { 0x4000, 'X' }, { 0x8000, 'Y' }, { 0x100, 'L' }, { 0x200, 'R' }, { 0x10, 'S' } };
        for (unsigned i = 0; i < sizeof BK / sizeof BK[0]; i++) if ((b & BK[i].m) && !(prev & BK[i].m)) pad_nav_push(BK[i].k);
        prev = b;
        {   /* the triggers: LT / RT pressed past half way -> 'l' / 'r' (sub-tabs; LB / RB switch the main tabs) */
            static int lt_on, rt_on;
            int lt = ax[4] > 0.5f, rt = ax[5] > 0.5f;
            if (fresh) { lt_on = lt; rt_on = rt; }
            if (lt && !lt_on) pad_nav_push('l');
            if (rt && !rt_on) pad_nav_push('r');
            lt_on = lt; rt_on = rt;
        }
        return;
    }
    RECT cr; GetClientRect(win_hwnd, &cr); float W = (float)(cr.right > 0 ? cr.right : win_w), H = (float)(cr.bottom > 0 ? cr.bottom : win_h);
    if (cx < 0) { cx = W / 2; cy = H / 2; }
    /* the real mouse moved: continue from where it is */
#ifndef _WIN32
    (void)last_set; lx_mouse_follow(&cx, &cy, W, H);
#else
    POINT mp; if (GetCursorPos(&mp) && (abs(mp.x - last_set.x) > 2 || abs(mp.y - last_set.y) > 2)) {
        POINT q = mp; ScreenToClient(win_hwnd, &q); if (q.x >= 0 && q.y >= 0 && q.x < W && q.y < H) { cx = (float)q.x; cy = (float)q.y; } last_set = mp; }
#endif
    if (dt > 0.1) dt = 0.1;
    float lx = ax[0], ly = ax[1], m = sqrtf(lx * lx + ly * ly);
    if (m > 0.0f) {                                               /* squared response: fine control near the centre */
        float k = (float)speed * (H / 900.0f) * m * (float)dt;
        cx += lx * k; cy += ly * k;
        if (cx < 0) cx = 0; if (cy < 0) cy = 0; if (cx > W - 1) cx = W - 1; if (cy > H - 1) cy = H - 1;
        if (a_down) tq_touch(2, 0, cx, cy, 0);                    /* drag */
    }
    int a = (b & 0x1000) != 0, bb = (b & 0x2000) != 0;
#ifndef _WIN32
    if (m > 0.0f) lx_pointer_to(cx, cy);
#else
    { static double idle; static POINT shown_at = { -1, -1 }; static int vis;
      if (m > 0.0f || a || bb || fabsf(ax[3]) > 0.35f) idle = 0; else idle += dt;
      int want = pc_hwnd && idle < 4.0 && !IsIconic(win_hwnd);
      POINT sp = { (LONG)cx, (LONG)cy }; ClientToScreen(win_hwnd, &sp);
      if (want && (!vis || sp.x != shown_at.x || sp.y != shown_at.y)) {
          SetWindowPos(pc_hwnd, HWND_TOPMOST, sp.x, sp.y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_ASYNCWINDOWPOS); shown_at = sp; vis = 1; }
      else if (!want && vis) { ShowWindowAsync(pc_hwnd, SW_HIDE); vis = 0; } }
#endif
    if (a && !a_down) { a_down = 1; tq_touch(0, 0, cx, cy, 0); }
    else if (!a && a_down) { a_down = 0; tq_touch(1, 0, cx, cy, 0); }
    if (bb && !b_down) { b_down = 1; key_event(1, VK_ESCAPE, 0); } else if (!bb && b_down) { b_down = 0; key_event(0, VK_ESCAPE, 0); }
    /* right stick: scroll like the mouse wheel (finger 2 swipes at the pointer), faster with more tilt */
    scroll_wait -= dt;
    float ry = ax[3];
    if (fabsf(ry) > 0.35f && scroll_wait <= 0 && !a_down) {
        float d = (ry < 0 ? 1.0f : -1.0f) * 90.0f * (H / 900.0f), y1 = cy + d; if (y1 < 0) y1 = 0; if (y1 > H - 1) y1 = H - 1;
        int64_t t = now_ms_();
        tq_touch(0, 2, cx, cy, t);
        for (int k2 = 1; k2 <= 4; k2++) tq_touch(2, 2, cx, cy + (y1 - cy) * k2 / 4, t + 16 * k2);
        tq_touch(1, 2, cx, y1, t + 100);
        scroll_wait = 0.13 + 0.25 * (1.0 - fabsf(ry));
    }
}
/* ---- mouse wheel and touchpad in the game's own menus ----
 * One notch (delta 120) = 90 pixels of finger 2 at the cursor. The finger stays down while more comes and follows it, so fast
 * notches are one long swipe and the small steps of a touchpad or a fine wheel add up to the same way. (Before, every message was
 * a swipe of its own, 100 ms long: a touchpad scrolled for seconds after the fingers had gone, and clicks waited behind it.)
 * It goes down only for a whole notch, a shorter way could count as a tap on what is under the cursor; if the way did end up
 * short (the wheel turned back), the touch is cancelled instead of lifted. Everything under tq_cs. */
#define WHEEL_ONE 120
static struct { int rest, down; float x, y0, y, gone, want; int64_t next, moved; } wh;   /* real-window pixels; want = still to go, gone = the way so far (not 'far': a macro of the Windows headers) */
static float wheel_px(void) { static int px = -1; if (px < 0) { const char *e = getenv("WZM_WHEEL_PX"); px = e && atoi(e) > 0 ? atoi(e) : 90; } return (float)px; }
static int wheel_whole(int delta) {   /* whole notches for our own pages, small steps are added up */
    static int rest; if ((delta > 0) != (rest > 0)) rest = 0;
    rest += delta; int n = rest / WHEEL_ONE; rest -= n * WHEEL_ONE; return n;
}
static void wheel_scroll(int delta, float x, float y) {
    if (!tq_init || !delta) return;
    float px = wheel_px(), most = 10 * px;
    EnterCriticalSection(&tq_cs);
    if ((delta > 0) != (wh.rest > 0)) wh.rest = 0;
    if ((delta > 0) != (wh.want > 0)) wh.want = 0;          /* the other way: at once */
    wh.rest += delta;
    if (wh.down || wh.want || abs(wh.rest) >= WHEEL_ONE) {
        if (!wh.down && !wh.want) { wh.x = x; wh.y0 = y; }
        wh.want += px * (float)wh.rest / WHEEL_ONE; wh.rest = 0;
        if (wh.want > most) wh.want = most; if (wh.want < -most) wh.want = -most;
    }
    LeaveCriticalSection(&tq_cs);
    extern void rt_io_signal(void); rt_io_signal();
}
static int wheel_up(void) { wh.down = 0; return wh.gone < wheel_px() / 2 ? 3 : 1; }
static int wheel_next(RtInputEv *e, int64_t t, int lift) {   /* the finger's next step, 0 = nothing now; lift: another finger comes down */
    float px = wheel_px(), hi = cl_H() - 1, w = wh.want < 0 ? -wh.want : wh.want; int act;
    if (!wh.down) {
        if (w < 1 || t < wh.next || lift) return 0;
        wh.y = wh.y0;                                       /* room for at least one notch */
        if (wh.want > 0 && wh.y > hi - px) wh.y = hi - px;
        if (wh.want < 0 && wh.y < px) wh.y = px;
        if (wh.y < 0) wh.y = 0; if (wh.y > hi) wh.y = hi;
        act = 0; wh.down = 1; wh.gone = 0; wh.moved = t;
    } else if (lift) { act = wheel_up(); wh.want = 0;
    } else if (t < wh.next) { return 0;
    } else if (w >= 1) {
        float s = w / 3 > px / 4 ? w / 3 : px / 4, y; if (s > w) s = w;
        y = wh.y + (wh.want > 0 ? s : -s); if (y < 0) y = 0; if (y > hi) y = hi;
        s = y - wh.y;
        if (s > -0.5f && s < 0.5f) {   /* at the edge of the window: again from the cursor, if there is a notch left */
            act = wheel_up(); if (w < px) { wh.rest = (int)(wh.want / px * WHEEL_ONE); wh.want = 0; } }
        else { act = 2; wh.y = y; wh.want -= s; wh.gone += s < 0 ? -s : s; wh.moved = t; }
    } else if (t - wh.moved >= 60) { act = wheel_up(); wh.want = 0;
    } else return 0;
    wh.next = t + 16;
    memset(e, 0, sizeof *e); e->type = RT_IN_TOUCH; e->action = act; e->id = 2; e->x = wh.x; e->y = wh.y; fs_map(&e->x, &e->y); e->t_ms = e->due_ms = t;
    return 1;
}
int rt_input_next(RtInputEv *e, int64_t now_ms) {
    if (!tq_init) return 0;
    int got = 0;
    EnterCriticalSection(&tq_cs);
    int due = tq_len && tq[tq_head].due_ms <= now_ms;
    if (wheel_next(e, now_ms, due && tq[tq_head].type == RT_IN_TOUCH && tq[tq_head].action == 0)) got = 1;
    else if (due) { *e = tq[tq_head]; tq_head = (tq_head + 1) % TQN; tq_len--; got = 1; }
    LeaveCriticalSection(&tq_cs);
    return got;
}

#ifdef _WIN32
static HANDLE ready;
#endif
static int win_borderless; static RECT win_mon;
static int btn_down[2];                     /* left, right held (as fingers 0, 1) */
static float clampf_(float v, float hi) { return v < 0 ? 0 : v > hi ? hi : v; }
/* Windows virtual key -> Android KeyEvent keycode (0 = not mapped) */
static int vk_to_android(WPARAM vk) {
    if (vk >= 'A' && vk <= 'Z') return 29 + (int)(vk - 'A');           /* KEYCODE_A.. */
    if (vk >= '0' && vk <= '9') return 7 + (int)(vk - '0');            /* KEYCODE_0.. */
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return 144 + (int)(vk - VK_NUMPAD0);
    if (vk >= VK_F1 && vk <= VK_F12) return 131 + (int)(vk - VK_F1);
    switch (vk) {
    case VK_ESCAPE: return 4;       /* KEYCODE_BACK: how Android games go back / open the pause menu */
    case VK_SPACE: return 62; case VK_RETURN: return 66; case VK_BACK: return 67; case VK_TAB: return 61;
    case VK_LEFT: return 21; case VK_UP: return 19; case VK_RIGHT: return 22; case VK_DOWN: return 20;
    case VK_SHIFT: case VK_LSHIFT: return 59; case VK_RSHIFT: return 60;
    case VK_CONTROL: case VK_LCONTROL: return 113; case VK_RCONTROL: return 114;
    case VK_MENU: case VK_LMENU: return 57; case VK_RMENU: return 58;
    case VK_DELETE: return 112; case VK_HOME: return 122; case VK_END: return 123; case VK_PRIOR: return 92; case VK_NEXT: return 93;
    case VK_INSERT: return 124; case VK_CAPITAL: return 115;
    case VK_OEM_MINUS: return 69; case VK_OEM_PLUS: return 70; case VK_OEM_4: return 71; case VK_OEM_6: return 72;
    case VK_OEM_5: return 73; case VK_OEM_1: return 74; case VK_OEM_7: return 75; case VK_OEM_COMMA: return 55;
    case VK_OEM_PERIOD: return 56; case VK_OEM_2: return 76; case VK_OEM_3: return 68;
    case VK_ADD: return 157; case VK_SUBTRACT: return 156; case VK_MULTIPLY: return 155; case VK_DIVIDE: return 154; case VK_DECIMAL: return 158;
    }
    return 0;
}
#ifdef _WIN32
static int android_meta(void) {
    int m = 0;
    if (GetKeyState(VK_LSHIFT) < 0) m |= 0x41; if (GetKeyState(VK_RSHIFT) < 0) m |= 0x81;         /* META_SHIFT_ON | LEFT/RIGHT */
    if (GetKeyState(VK_LCONTROL) < 0) m |= 0x3000; if (GetKeyState(VK_RCONTROL) < 0) m |= 0x5000;  /* META_CTRL_ON | LEFT/RIGHT */
    if (GetKeyState(VK_LMENU) < 0) m |= 0x12; if (GetKeyState(VK_RMENU) < 0) m |= 0x22;           /* META_ALT_ON | LEFT/RIGHT */
    if (GetKeyState(VK_CAPITAL) & 1) m |= 0x100000;                                               /* META_CAPS_LOCK_ON */
    return m;
}
static void key_event(int down, WPARAM vk, LPARAM l) {
    int code = vk_to_android(vk); if (!code) return;
    /* A release only for a press the game got: keys pressed while the mouse is captured drive the virtual controller,
     * and a lone Android BACK release closes the pause menu that Start has just opened. */
    static unsigned char held[256]; if (!down && !held[code & 255]) return; held[code & 255] = (unsigned char)down;
    RtInputEv e = { 0 }; e.type = RT_IN_KEY; e.action = down ? 0 : 1; e.id = code; e.meta = android_meta();
    e.scan = (int)((l >> 16) & 0xff); e.t_ms = e.due_ms = now_ms_();
    static int rep[256]; int was_down = (l >> 30) & 1;
    if (down) rep[code & 255] = was_down ? rep[code & 255] + 1 : 0; e.repeat = down ? rep[code & 255] : 0;
    if (down) { BYTE ks[256]; WCHAR wc[4] = { 0 }; if (GetKeyboardState(ks) && ToUnicode((UINT)vk, (UINT)e.scan, ks, wc, 4, 4) == 1 && wc[0] >= 0x20) e.uni = wc[0]; }
    { static int nk = 0; if (nk < 30 && !e.repeat) { nk++; fprintf(stderr, "[window] key %s vk %#llx -> keycode %d%s%c\n", down ? "down" : "up",
          (unsigned long long)vk, code, e.uni ? " char " : "", e.uni ? (char)e.uni : ' '); } }
    tq_add(&e);
}
static HWND ov_hwnd; static int ov_on = -1; static void ov_update(HWND game);   /* overlay (below) */
/* frontend 3D scene state machine (libgame 0x1f64410, state at [0xba11cb8], states 1..9; the scene counts as
 * renderable from state 8 = DataSources.frontEnd.frontend3D.isSceneRenderable, which the Lab Lua waits for before it
 * binds Play). Logs every change with what the current state waits on. WZM_SCENE_WATCH=0 off. */
#ifdef _WIN32
static volatile LONG sampler_run;   /* 1 = the sampler thread keeps going */
static DWORD WINAPI scene_sampler(LPVOID arg) {   /* 1 ms sampling: catches transitions the 250 ms timer misses */
    (void)arg; extern uint64_t rt_img_base; int last = -1000, n = 0;
    extern int rt_net_no_internet(void); const char *be = getenv("WZM_BDNET_LOCAL"); int bdfix = rt_net_no_internet() && be && !strcmp(be, "1"), bdsaid = 0;   /* superseded by the bdNet LAN-mode hook (rt.c 0x374ccb0); kept opt-in */
    while (sampler_run) {
        /* EXPERIMENT: Demonware bdNet status [dw+0x5ba0] (dw = [img+0x5f94c08]): offline the NAT-discovery step leaves it
         * at -2 ONLINE_FAILED and the socket router never drives the local client<->server connection. Mark it 2 DONE. */
        if (bdfix && rt_img_base) {
            uint64_t dw = *(volatile uint64_t *)(uintptr_t)(rt_img_base + 0x5f94c08);
            if (dw) { volatile int32_t *st = (volatile int32_t *)(uintptr_t)(dw + 0x5ba0);
                      if (*st == -2) { *st = 2; if (bdsaid++ < 5) fprintf(stderr, "[net] bdNet status ONLINE_FAILED -> DONE (offline, local connections only)\n"); } }
        }
        { /* DIAGNOSTIC: every 3 s while the frontend scene waits in state 5 (client must reach state 9), dump the
           * local client<->server connection: client state, connection mode/netsrc, Demonware connection state,
           * its address object (loopback flag +0x3c0, address count +0x18) and the socket router status. */
          static DWORD lastd; static int nd; DWORD t = GetTickCount();
          if (rt_img_base && nd < 30 && t - lastd > 3000 && *(volatile int32_t *)(uintptr_t)(rt_img_base + 0xba11cb8) == 5) {
              lastd = t; nd++;
              #define RQ(a) ({ uint64_t v_ = 0; SIZE_T g_ = 0; if (a) ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(uintptr_t)(a), &v_, 8, &g_); v_; })
              #define RD(a) ((uint32_t)RQ(a))
              uint64_t ca = RQ(rt_img_base + 0x56579f0), cstate = RD(ca + 8);
              uint64_t carr = RQ(rt_img_base + 0x56579f8), cl = RQ(carr), conn = cl ? cl + 0x20438 : 0;
              uint64_t A = RQ(conn), bc = A ? RQ(A + 0x138) : 0, ad = bc ? RQ(bc + 0x10) : 0;
              uint64_t dw = RQ(rt_img_base + 0x5f94c08), ro = dw ? RQ(dw + 0x258) : 0;
              fprintf(stderr, "[net] local conn: client state %u; conn netsrc %u port %u mode %u; dw conn %#llx state %d; addr %#llx loopback %u count %u; router %#llx status %d; bdNet %d\n",
                  (unsigned)cstate, conn ? RD(conn + 0x10) : 0, conn ? RD(conn + 0x14) : 0, conn ? RD(conn + 0x18) : 0,
                  (unsigned long long)bc, bc ? (int)RD(bc + 0x28) : -99, (unsigned long long)ad, ad ? (unsigned)(RD(ad + 0x3c0) & 0xff) : 0, ad ? RD(ad + 0x18) : 0,
                  (unsigned long long)ro, ro ? (int)RD(ro + 0x28) : -99, dw ? (int)RD(dw + 0x5ba0) : -99);
              #undef RD
              #undef RQ
          } }
        { /* DIAGNOSTIC: script-string pool use (blocks of 26 bytes, 524288 in all; counter [img+0xc67fcb4]) whenever it
           * moved by 4096 blocks either way, with the time -- to see what is freed when a match starts. */
          static uint32_t lastu; static int nu; static DWORD t0;
          if (rt_img_base && nu < 800) { uint32_t u = *(volatile uint32_t *)(uintptr_t)(rt_img_base + 0xc67fcb4);
              if (!t0) t0 = GetTickCount();
              if ((u > lastu ? u - lastu : lastu - u) >= 4096) { nu++;
                  fprintf(stderr, "[mt] %.1f s: pool %u of 524288 blocks (%s%u)\n", (GetTickCount() - t0) / 1000.0, u, u > lastu ? "+" : "-", u > lastu ? u - lastu : lastu - u);
                  lastu = u; } } }
        { /* DIAGNOSTIC (WZM_MT_DUMP=1): 20 s after the lobby scene is first renderable, write the script-string memory
           * pool (13 MB at img+0xc6ffd60) to mt_pool.bin once, to check it for duplicated strings. */
          static int dumped = 0, want = -1; static DWORD since8;
          if (want < 0) { const char *e = getenv("WZM_MT_DUMP"); want = e && !strcmp(e, "1"); }
          if (want && !dumped && rt_img_base) {
              int sv8 = *(volatile int32_t *)(uintptr_t)(rt_img_base + 0xba11cb8);
              if (sv8 >= 8 && !since8) since8 = GetTickCount();
              if (since8 && GetTickCount() - since8 > 20000) {
                  dumped = 1; FILE *f = fopen("mt_pool.bin", "wb");
                  if (f) { fwrite((const void *)(uintptr_t)(rt_img_base + 0xc6ffd60), 1, 0xd00000, f); fclose(f); }
                  fprintf(stderr, "[mt] pool dumped to mt_pool.bin (used counter %u)\n", *(volatile uint32_t *)(uintptr_t)(rt_img_base + 0xc67fcb4));
              } }
          /* second dump right after the lobby scene is torn down for a match (state 8/9 -> below 8) */
          static int dumped2 = 0; static DWORD tdown;
          if (want && dumped && !dumped2 && rt_img_base) {
              int sv8 = *(volatile int32_t *)(uintptr_t)(rt_img_base + 0xba11cb8);
              if (sv8 < 8 && !tdown) tdown = GetTickCount();
              if (tdown && GetTickCount() - tdown > 400) {
                  dumped2 = 1; FILE *f = fopen("mt_pool_reset.bin", "wb");
                  if (f) { fwrite((const void *)(uintptr_t)(rt_img_base + 0xc6ffd60), 1, 0xd00000, f); fclose(f); }
                  fprintf(stderr, "[mt] pool dumped to mt_pool_reset.bin (used counter %u)\n", *(volatile uint32_t *)(uintptr_t)(rt_img_base + 0xc67fcb4));
              } } }
        if (n >= 400) { Sleep(1); continue; }
        if (rt_img_base) { int sv = *(volatile int32_t *)(uintptr_t)(rt_img_base + 0xba11cb8);
            if (sv != last) { if (last != -1000) {
                /* what the frame loop's restart test 0x1f6d8ac reads: session state [0xba14c08] (must be 5 or 6),
                 * client flag word & mask [0xba15f00], and the restart toggle byte [0xba11c91] */
                int sess = *(volatile int32_t *)(uintptr_t)(rt_img_base + 0xba14c08);
                uint32_t mask = *(volatile uint32_t *)(uintptr_t)(rt_img_base + 0xba15f00);
                uint8_t ci = *(volatile uint8_t *)(uintptr_t)(rt_img_base + 0xba11ca4); uint64_t tab = *(volatile uint64_t *)(uintptr_t)(rt_img_base + 0x565ee38);
                uint8_t cl = tab ? *(volatile uint8_t *)(uintptr_t)(tab + (uint64_t)ci * 0x120 + 8) : 0;
                uint32_t bits = *(volatile uint32_t *)(uintptr_t)(rt_img_base + 0x49cb30 + (uint64_t)cl * 4);
                uint8_t c91 = *(volatile uint8_t *)(uintptr_t)(rt_img_base + 0xba11c91);
                fprintf(stderr, "[scene] %d -> %d (1 ms sampler; session %d, client state %u bits %#x mask %#x, toggle %u)\n", last, sv, sess, cl, bits, mask, c91); n++; }
                last = sv; } }
        Sleep(1);
    }
    return 0;
}
#endif
static void scene_watch(void) {
    extern uint64_t rt_img_base; static int on = -1, last = -1000; static DWORD since;
    if (on < 0) { const char *e = getenv("WZM_SCENE_WATCH"); on = !(e && !strcmp(e, "0")); }
#ifdef _WIN32
    /* The sampler is a diagnostic: it wakes a CPU core 1000 times a second for the whole session, so only dev builds
     * run it (or WZM_BDNET_LOCAL=1, whose experiment lives in it). [perf] scene_sampler, [perf] timer_1ms: live. */
    { extern int rt_settings_gen(void); extern int rt_setting_int(const char *, const char *, int);
      static int gen = -1, tp; static HANDLE th; int g = rt_settings_gen();
      if (g != gen) { gen = g;
          const char *be = getenv("WZM_BDNET_LOCAL"); int bd = be && !strcmp(be, "1");
          int want = on && rt_setting_int("perf", "scene_sampler", WZM_DEV || bd), wt = rt_setting_int("perf", "timer_1ms", 1);
          if (want && !th) { sampler_run = 1; th = CreateThread(NULL, 0, scene_sampler, NULL, 0, NULL); }
          else if (!want && th) { sampler_run = 0; WaitForSingleObject(th, 1000); CloseHandle(th); th = NULL; }
          if (wt && !tp) { timeBeginPeriod(1); tp = 1; } else if (!wt && tp) { timeEndPeriod(1); tp = 0; }
      } }
#endif
    if (!on || !rt_img_base) return;
    volatile int32_t *st = (volatile int32_t *)(uintptr_t)(rt_img_base + 0xba11cb8);
    int sv = *st; DWORD now = GetTickCount();
#ifdef _WIN32
    { static DWORD awake; if (sv == 1 && now - awake > 20000) { awake = now; SetThreadExecutionState(ES_SYSTEM_REQUIRED); } }   /* the first start loads for a long time, nobody presses anything */
#endif
    uint64_t dv = *(volatile uint64_t *)(uintptr_t)(rt_img_base + 0xb8d85b0);   /* map-name dvar the state machine compares with "mp_frontend" */
    const char *map = dv ? *(const char *const *)(uintptr_t)(dv + 0x28) : NULL;
    uint8_t cl = 0; { uint8_t ci = *(volatile uint8_t *)(uintptr_t)(rt_img_base + 0xba11ca4); uint64_t tab = *(volatile uint64_t *)(uintptr_t)(rt_img_base + 0x565ee38);
                      if (tab) cl = *(volatile uint8_t *)(uintptr_t)(tab + (uint64_t)ci * 0x120 + 8); }
    uint64_t zd = *(volatile uint64_t *)(uintptr_t)(rt_img_base + 0x56579f0); int zstate = zd ? *(volatile int32_t *)(uintptr_t)(zd + 8) : -1;
    if (sv != last) {
        fprintf(stderr, "[scene] frontend scene state %d -> %d (map dvar \"%s\", client state %u, load state %d)\n", last, sv, map ? map : "(null)", cl, zstate);
        last = sv; since = now;
    } else if (now - since > 15000) {
        extern void rt_cdn_trouble(char *, size_t); char why[420] = "";
        if (sv == 1) rt_cdn_trouble(why, sizeof why);   /* [cdnwhy] the boot waits for the content installer: its state and the last failed download */
        fprintf(stderr, "[scene] still in state %d after %lu s (map dvar \"%s\", client state %u, load state %d", sv, (unsigned long)((now - since) / 1000), map ? map : "(null)", cl, zstate);
        if (sv == 1) fprintf(stderr, ", content installer state %#x%s%s", *(volatile uint32_t *)(uintptr_t)(rt_img_base + 0x6c18dc8), why[0] ? ", last failed download: " : "", why);
        fprintf(stderr, ")\n");
        since = now;
    }
}
/* F11: fullscreen (a popup over the monitor the window is on) <-> the normal window. The game is not told: it keeps
 * its size, Vulkan scales its frames (the game makes a new swapchain for the new window size, shims_vulkan.c). */
static int fs_full = -1; static WINDOWPLACEMENT fs_wp; static int fs_have_wp;
static void fs_toggle(HWND h) {
    if (fs_full < 0) fs_full = win_borderless;
    DWORD wstyle = WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
    RECT pc; GetClientRect(h, &pc); fs_prev_w = pc.right; fs_prev_h = pc.bottom;
    MONITORINFO mi; mi.cbSize = sizeof mi;
    if (!GetMonitorInfoA(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) { fprintf(stderr, "[window] F11: no monitor information\n"); return; }
    int full = !fs_full;
    if (full) {
        fs_wp.length = sizeof fs_wp; fs_have_wp = GetWindowPlacement(h, &fs_wp) != 0;
        SetWindowLongPtrA(h, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(h, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_FRAMECHANGED | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    } else {
        SetWindowLongPtrA(h, GWL_STYLE, wstyle | WS_VISIBLE);
        if (fs_have_wp) { fs_wp.showCmd = SW_SHOWNORMAL; SetWindowPlacement(h, &fs_wp);
                          SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED); }
        else {   /* started fullscreen: [display] width x height (else 1600 x 900), fitted into the work area, centred */
            extern int rt_setting_int(const char *, const char *, int);
            int sw = rt_setting_int("display", "width", 0), sh = rt_setting_int("display", "height", 0); if (sw < 320 || sh < 200) { sw = 1600; sh = 900; }
            RECT fr = { 0, 0, 0, 0 }; AdjustWindowRect(&fr, wstyle, FALSE);
            int aw = (mi.rcWork.right - mi.rcWork.left) - (fr.right - fr.left), ah = (mi.rcWork.bottom - mi.rcWork.top) - (fr.bottom - fr.top);
            if (aw > 320 && ah > 200 && (sw > aw || sh > ah)) { double k = (double)aw / sw < (double)ah / sh ? (double)aw / sw : (double)ah / sh; sw = (int)(sw * k) & ~1; sh = (int)(sh * k) & ~1; }
            RECT r = { 0, 0, sw, sh }; AdjustWindowRect(&r, wstyle, FALSE);
            int ww = r.right - r.left, wh = r.bottom - r.top;
            SetWindowPos(h, HWND_TOP, mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - ww) / 2, mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - wh) / 2, ww, wh,
                         SWP_FRAMECHANGED | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
        }
    }
    fs_full = full;
    RECT cr; if (GetClientRect(h, &cr) && cr.right > 0 && cr.bottom > 0) { cl_w = cr.right; cl_h = cr.bottom; }
    win_resize_gen++;
    fprintf(stderr, "[window] F11: %s, %dx%d (the game keeps %dx%d, scaled to fit)\n", full ? "fullscreen" : "windowed", cl_w, cl_h, win_w, win_h); fflush(stderr);
    if (kbm_want || kbm_cap) kbm_update_(h);
    if (ov_hwnd) ov_update(h);
}
/* The monitor under the window got another size, or the window came to another monitor (a dock or television plugged in
 * or out, the resolution changed in Windows, Win+Shift+arrow). Windows moves such a window but keeps its size: a
 * fullscreen picture was cut off, or covered only a part of the screen, until F11 was pressed twice. A normal window is
 * only touched when it no longer fits. Called four times a second and on WM_DISPLAYCHANGE; the same situation is tried once. */
static void fs_follow(HWND h) {
    static RECT tried_m, tried_w;
    MONITORINFO mi; mi.cbSize = sizeof mi; RECT wr;
    if (IsIconic(h) || !GetWindowRect(h, &wr) || !GetMonitorInfoA(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) return;
    int full = fs_full < 0 ? win_borderless : fs_full; RECT to = full ? mi.rcMonitor : mi.rcWork;
    int tw = to.right - to.left, th = to.bottom - to.top, ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    if (tw <= 320 || th <= 200 || (!full && GetAsyncKeyState(VK_LBUTTON) < 0 /* being dragged */)) return;
    if (full ? !memcmp(&wr, &to, sizeof wr) : (ww <= tw && wh <= th)) return;
    if (!memcmp(&tried_m, &to, sizeof to) && !memcmp(&tried_w, &wr, sizeof wr)) return;
    tried_m = to; tried_w = wr;
    RECT pc; GetClientRect(h, &pc); int x = to.left, y = to.top, nw = tw, nh = th;
    if (!full) {
        int fw = ww - pc.right, fh = wh - pc.bottom, aw = tw - fw, ah = th - fh; if (pc.right <= 0 || pc.bottom <= 0) return;
        double k = (double)aw / pc.right < (double)ah / pc.bottom ? (double)aw / pc.right : (double)ah / pc.bottom;
        nw = ((int)(pc.right * k) & ~1) + fw; nh = ((int)(pc.bottom * k) & ~1) + fh; x += (tw - nw) / 2; y += (th - nh) / 2;
    }
    if (!SetWindowPos(h, NULL, x, y, nw, nh, SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE)) return;
    RECT cr; if (GetClientRect(h, &cr) && cr.right > 0 && cr.bottom > 0) { cl_w = cr.right; cl_h = cr.bottom; }
    if (cl_w != pc.right || cl_h != pc.bottom) { fs_prev_w = pc.right; fs_prev_h = pc.bottom; win_resize_gen++; }
    fprintf(stderr, "[window] the screen is %dx%d now: %s, %dx%d (the game keeps %dx%d, scaled to fit)\n", (int)(mi.rcMonitor.right - mi.rcMonitor.left),
            (int)(mi.rcMonitor.bottom - mi.rcMonitor.top), full ? "fullscreen" : "windowed", cl_w, cl_h, win_w, win_h); fflush(stderr);
}
/* The keyboard goes to another program (Alt+Tab, Windows key): its key releases never come here. Let every held key go,
 * or the game takes it as held until it is pressed again. */
static void keys_let_go(void) { for (int k = 1; k < 256; k++) if (kbm_keys[k]) { kbm_keys[k] = 0; key_event(0, (WPARAM)k, 0); } }
static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    float mx = clampf_((float)(short)LOWORD(l), cl_W() - 1), my = clampf_((float)(short)HIWORD(l), cl_H() - 1);
    { static int nm = 0;    /* diagnostic: the first mouse / activation messages this window receives */
      if (nm < 25 && ((m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || m == WM_MOUSEACTIVATE || m == WM_ACTIVATE || m == 0x0246 || m == 0x0247 || m == WM_NCHITTEST)) {
          if (m != WM_MOUSEMOVE && m != WM_NCHITTEST) { nm++; fprintf(stderr, "[window] msg %#x wparam %#llx at %.0f,%.0f\n", m, (unsigned long long)w, mx, my); } } }
    if (kbm_cap && ((m >= WM_LBUTTONDOWN && m <= WM_MBUTTONDBLCLK) || m == WM_MOUSEWHEEL || m == WM_XBUTTONDOWN || m == WM_XBUTTONUP)) return 0;   /* captured: raw input has it */
    if (kbm_capreq >= 0) {   /* the in-game KEYS page waits for a key: this input is the binding, not for the game */
        int cc = 0;
        switch (m) {
        case WM_KEYDOWN: case WM_SYSKEYDOWN: if (w == VK_F10 || w == VK_F11 || w == VK_F12) break; cc = (int)w; if (cc == VK_LSHIFT || cc == VK_RSHIFT) cc = VK_SHIFT;
            if (cc == VK_LCONTROL || cc == VK_RCONTROL) cc = VK_CONTROL; if (cc == VK_LMENU || cc == VK_RMENU) cc = VK_MENU; break;
        case WM_LBUTTONDOWN: cc = KC_MOUSE; break; case WM_RBUTTONDOWN: cc = KC_MOUSE + 1; break; case WM_MBUTTONDOWN: cc = KC_MOUSE + 2; break;
        case WM_XBUTTONDOWN: cc = GET_XBUTTON_WPARAM(w) == XBUTTON1 ? KC_MOUSE + 3 : KC_MOUSE + 4; break;
        case WM_MOUSEWHEEL: cc = (short)HIWORD(w) > 0 ? KC_WHEEL_UP : KC_WHEEL_DOWN; break;
        }
        if (cc && kbm_try_capture(cc)) return m == WM_XBUTTONDOWN ? TRUE : 0;
    }
    switch (m) {
    case WM_INPUT: kbm_raw_(h, l); break;
    case WM_APP + 7: kbm_update_(h); return 0;
    case WM_ACTIVATE: case WM_KILLFOCUS: case WM_SETFOCUS: kbm_update_(h); break;
    case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT) { SetCursor(kbm_cap ? NULL : LoadCursor(NULL, IDC_ARROW)); return TRUE; } break;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: if (kbm_touch_block && !btn_down[0] && !btn_down[1]) {   /* [survival] shop open */
            if (m == WM_LBUTTONDOWN) { float gx = mx, gy = my, cw = (float)win_w, ch = (float)win_h; fs_map(&gx, &gy);
                kbm_click_x = gx / cw; kbm_click_y = gy / ch; kbm_click_ar = cw / ch; InterlockedIncrement(&kbm_click_seq); }
            return 0; }
      { int f = m == WM_RBUTTONDOWN; if (!btn_down[0] && !btn_down[1]) SetCapture(h);
        if (!btn_down[f]) { btn_down[f] = 1; tq_touch(0, f, mx, my, 0); } return 0; }                 /* finger down */
    case WM_MOUSEMOVE:
        if (btn_down[0] && (w & MK_LBUTTON)) tq_touch(2, 0, mx, my, 0);
        if (btn_down[1] && (w & MK_RBUTTON)) tq_touch(2, 1, mx, my, 0);
        return 0;
    case WM_LBUTTONUP: case WM_RBUTTONUP: { int f = m == WM_RBUTTONUP;
        if (btn_down[f]) { btn_down[f] = 0; tq_touch(1, f, mx, my, 0); }
        if (!btn_down[0] && !btn_down[1]) ReleaseCapture(); return 0; }                              /* finger up */
    case WM_CAPTURECHANGED:                                                                           /* lost the drag */
        for (int f = 0; f < 2; f++) if (btn_down[f]) { btn_down[f] = 0; tq_touch(3, f, mx, my, 0); }
        return 0;
    case WM_MOUSEWHEEL: {          /* a swipe at the cursor (scrolls lists like a finger would) */
        if (btn_down[0] || btn_down[1]) return 0;
        if (wheel_nav_on && pad_nav_on) { int nn = wheel_whole((short)HIWORD(w));
            if (nn > 3) nn = 3; if (nn < -3) nn = -3;
            for (; nn > 0; nn--) pad_nav_push('w'); for (; nn < 0; nn++) pad_nav_push('W'); return 0; }
        POINT pt = { (short)LOWORD(l), (short)HIWORD(l) }; ScreenToClient(h, &pt);
        wheel_scroll((short)HIWORD(w), clampf_((float)pt.x, cl_W() - 1), clampf_((float)pt.y, cl_H() - 1));
        return 0; }
    case WM_TIMER: if (w == 1) { fs_follow(h); ov_update(h); scene_watch(); if (kbm_want || kbm_cap) kbm_update_(h); } return 0;
    case WM_MOVE: case WM_SIZE: if (m == WM_SIZE && w != SIZE_MINIMIZED && LOWORD(l) > 0 && HIWORD(l) > 0) { cl_w = LOWORD(l); cl_h = HIWORD(l); }
        if (ov_hwnd) ov_update(h); break;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: ;
        extern int rt_hc_have(void);
        if (w == VK_F12 && GetKeyState(VK_SHIFT) < 0) { if (!(l & (1 << 30))) { ov_on = !ov_on; ov_update(h); } return 0; }   /* Shift+F12: overlay */
        if (w == rec_vk() && rt_hc_have()) { if (!(l & (1 << 30))) { extern void rt_hc_toggle(void); rt_hc_toggle(); } return 0; }   /* [helmetcam] F9: helmet camera video on / off */
        if (w == VK_F10) { if (!(l & (1 << 30))) { extern volatile int rt_gfx_toggle_request; rt_gfx_toggle_request = 1; } return 0; }   /* F10: ADVANCED GRAPHICS menu */
        if (!(l & (1 << 30)) && rt_target_hotkey((int)w)) return 0;
        if (w == VK_F11 && GetKeyState(VK_SHIFT) >= 0) { if (!(l & (1 << 30))) fs_toggle(h); return 0; }   /* F11: fullscreen on / off */
        if (w == VK_F11 && GetKeyState(VK_SHIFT) < 0) { if (!(l & (1 << 30))) { extern int rt_vk_touch_mode_cycle(void); int m = rt_vk_touch_mode_cycle();
            static const char *const nm[] = { "current swapchain", "first swapchain", "window pixels" }; fprintf(stderr, "[input] touch mapping mode %d: %s\n", m, nm[m]); } return 0; }   /* Shift+F11: touch mapping (diagnostic) */
        kbm_keys[w & 255] = 1;
        /* [side] T on the PC main menu switches SPECGRU / KORTAC: a pad_nav letter for the Lua (only the main menu acts on it) */
        if (w == 'T' && !(l & (1 << 30)) && !kbm_cap) pad_nav_push('T');
        if (!kbm_cap) key_event(1, w, l);          /* captured: keys drive the virtual controller instead */
        if (m == WM_SYSKEYDOWN) break;      /* Alt+F4 etc. still work */
        return 0;
    case WM_KEYUP: case WM_SYSKEYUP:
        if (w == VK_F12 && GetKeyState(VK_SHIFT) < 0) return 0;
        if (w == VK_F10 || w == VK_F11) return 0;
        kbm_keys[w & 255] = 0;
        key_event(0, w, l);
        if (m == WM_SYSKEYUP) break;
        return 0;
    case WM_CHAR: case WM_SYSCHAR: return 0;
    case WM_CLOSE:
        fprintf(stderr, "[window] closed by the user: exiting\n");
        { extern void rt_pcache_save(void); rt_pcache_save(); }
        { extern void rt_pgo_flush(const char *); rt_pgo_flush("window closed"); }
        fflush(NULL); { extern void rt_log_flush(void); rt_log_flush(); }
        ExitProcess(0);
    case WM_ERASEBKGND: return 1;              /* Vulkan draws everything */
    }
    return DefWindowProcA(h, m, w, l);
}
/* ---------------- telemetry overlay (MangoHud / RTSS style) ----------------
 * A transparent, click-through window owned by the game window, kept over its client area and redrawn 4x a second:
 * FPS, frame time + graph, CPU, memory, threads, render size, textures. Settings: [overlay] in wzm_settings.ini
 * (enabled, position = top-left|top-right|bottom-left|bottom-right, scale, opacity 0-100, and one switch per line:
 * fps frametime graph cpu ram threads resolution textures boot). Shift+F12 shows/hides it. */
extern const char *rt_setting(const char *sec, const char *key, const char *def);
extern int rt_setting_int(const char *sec, const char *key, int def);
extern double rt_setting_num(const char *sec, const char *key, double def);
static double ov_scale = 1.0; static int ov_opacity = 60, ov_corner = 0;
static int ov_item(const char *k) { return rt_setting_int("overlay", k, 1) != 0; }
/* controller pointer: a small click-through window above the game showing an arrow where the controller points
 * (the system mouse stays with the user). Created with the overlay, moved by rt_pad_cursor. */
static int pc_size = 32;
static LRESULT CALLBACK pc_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PAINT) { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r = { 0, 0, pc_size, pc_size };
        HBRUSH key = CreateSolidBrush(RGB(255, 0, 255)); FillRect(dc, &r, key); DeleteObject(key);
        DrawIconEx(dc, 0, 0, LoadCursor(NULL, IDC_ARROW), pc_size, pc_size, 0, NULL, DI_NORMAL); EndPaint(h, &ps); return 0; }
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcA(h, m, w, l);
}
static void pc_create(HWND owner) {
    WNDCLASSA wc; ZeroMemory(&wc, sizeof wc); wc.lpfnWndProc = pc_proc; wc.hInstance = GetModuleHandleA(NULL); wc.lpszClassName = "WZMPadPointer";
    RegisterClassA(&wc);
    int cs = GetSystemMetrics(SM_CXCURSOR); if (cs >= 16 && cs <= 128) pc_size = cs;
    pc_hwnd = CreateWindowExA(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, "WZMPadPointer", "", WS_POPUP,
                              0, 0, pc_size, pc_size, owner, NULL, wc.hInstance, NULL);
    if (pc_hwnd) SetLayeredWindowAttributes(pc_hwnd, RGB(255, 0, 255), 0, LWA_COLORKEY);
}
static void ov_create(HWND owner) {
    if (ov_on < 0) {
        const char *e = getenv("WZM_OVERLAY");
        ov_on = e ? strcmp(e, "0") != 0 : rt_setting_int("overlay", "enabled", 1) != 0;
        ov_scale = rt_setting_num("overlay", "scale", 1.0); if (ov_scale < 0.5) ov_scale = 0.5; if (ov_scale > 3) ov_scale = 3;
        ov_opacity = rt_setting_int("overlay", "opacity", 60); if (ov_opacity < 0) ov_opacity = 0; if (ov_opacity > 100) ov_opacity = 100;
        const char *pos = rt_setting("overlay", "position", "top-left");
        ov_corner = !strcmp(pos, "top-right") ? 1 : !strcmp(pos, "bottom-left") ? 2 : !strcmp(pos, "bottom-right") ? 3 : 0;
    }
    WNDCLASSA wc; ZeroMemory(&wc, sizeof wc); wc.lpfnWndProc = DefWindowProcA; wc.hInstance = GetModuleHandleA(NULL); wc.lpszClassName = "WZMOverlay";
    RegisterClassA(&wc);
    ov_hwnd = CreateWindowExA(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, "WZMOverlay", "", WS_POPUP,
                              0, 0, 10, 10, owner, NULL, wc.hInstance, NULL);
}
typedef struct { COLORREF col; char text[160]; } OvLine;
/* GPU load: Windows "GPU Engine" counters of this process (3D engines), summed over adapters' engines */
#include <pdh.h>
static double gpu_load(void) {
    static PDH_HQUERY q; static PDH_HCOUNTER ctr; static int state;   /* 0 not set up, 1 ok, -1 unavailable */
    if (state == 0) {
        state = -1;
        if (PdhOpenQueryA(NULL, 0, &q) != ERROR_SUCCESS) return -1;
        char path[160]; snprintf(path, sizeof path, "\\GPU Engine(pid_%lu*engtype_3D)\\Utilization Percentage", (unsigned long)GetCurrentProcessId());
        if (PdhAddEnglishCounterA(q, path, 0, &ctr) != ERROR_SUCCESS) return -1;
        PdhCollectQueryData(q); state = 1; return 0;
    }
    if (state < 0) return -1;
    if (PdhCollectQueryData(q) != ERROR_SUCCESS) return -1;
    DWORD sz = 0, n = 0; PdhGetFormattedCounterArrayA(ctr, PDH_FMT_DOUBLE, &sz, &n, NULL);
    if (!sz) return 0;
    PDH_FMT_COUNTERVALUE_ITEM_A *it = malloc(sz); double sum = 0;
    if (it && PdhGetFormattedCounterArrayA(ctr, PDH_FMT_DOUBLE, &sz, &n, it) == ERROR_SUCCESS)
        for (DWORD i = 0; i < n; i++) if (it[i].FmtValue.CStatus == 0 /* VALID_DATA */ || it[i].FmtValue.CStatus == 1 /* NEW_DATA */) sum += it[i].FmtValue.doubleValue;
    free(it); return sum > 100 ? 100 : sum;
}
void rt_overlay_enable(int on) { if (ov_on >= 0) ov_on = on ? 1 : 0; }   /* ADVANCED GRAPHICS menu; the 4 Hz timer shows / hides it */
static void ov_update(HWND game) {
    if (!ov_hwnd) return;
    if (!ov_on || IsIconic(game) || !IsWindowVisible(game)) { ShowWindow(ov_hwnd, SW_HIDE); return; }
    extern void rt_vk_frame_stats2(double *fps, double *avg, double *mx); extern int rt_vk_frame_times(float *, int);
    extern double rt_cpu_percent(int, int *); extern void rt_mem_numbers(double *priv_mb, double *ws_mb);
    extern void rt_vk_render_size(int *, int *); extern void rt_astc_numbers(long long *imgs, long long *mb);
    extern int rt_thread_info(int, int *, const char **); extern const char *rt_boot_status(void);
    static double fps_s, avg_s, max_s; static int ticks;
    double fps, avg, mx; rt_vk_frame_stats2(&fps, &avg, &mx);
    fps_s = ticks ? fps_s * 0.5 + fps * 0.5 : fps; avg_s = avg; max_s = mx; ticks++;
    int ncores; double cpu = rt_cpu_percent(2, &ncores); double priv, wset; rt_mem_numbers(&priv, &wset);
    int rw, rh; rt_vk_render_size(&rw, &rh); long long ti, tmb; rt_astc_numbers(&ti, &tmb);
    int nth = 0; for (int i = 0; i < 1100; i++) { int t; if (rt_thread_info(i, &t, NULL)) nth++; }
    OvLine L[16]; int n = 0;
    COLORREF white = RGB(235, 235, 235), green = RGB(120, 230, 120), cyan = RGB(110, 200, 255), yel = RGB(255, 210, 90), mag = RGB(230, 140, 255);
    if (ov_item("fps")) { L[n].col = fps_s >= 50 ? green : fps_s >= 25 ? yel : RGB(255, 110, 110); snprintf(L[n++].text, 160, "FPS   %5.0f", fps_s); }
    if (ov_item("frametime")) { L[n].col = white; snprintf(L[n++].text, 160, "FRAME %5.1f ms  (worst %.0f)", avg_s, max_s); }
    if (ov_item("gpu")) {
        extern void rt_vk_gpu_info(char *, size_t, double *, double *); char gn[256]; double vu, vb; rt_vk_gpu_info(gn, sizeof gn, &vu, &vb);
        static double gl = -1; static int gt; if (gt++ % 4 == 0) gl = gpu_load();   /* once a second */
        COLORREF orange = RGB(255, 160, 80);
        if (gl >= 0) { L[n].col = orange; snprintf(L[n++].text, 160, "GPU   %5.0f%%  %.40s", gl, gn); }
        else if (gn[0]) { L[n].col = orange; snprintf(L[n++].text, 160, "GPU   %.48s", gn); }
        if (vb > 0) { L[n].col = orange; snprintf(L[n++].text, 160, "VRAM  %5.1f / %.1f GB", vu / 1024, vb / 1024); }
    }
    if (ov_item("cpu")) { L[n].col = cyan; snprintf(L[n++].text, 160, "CPU   %5.0f%%  (%d cores = %d00%%)", cpu, ncores, ncores); }
    if (ov_item("ram")) { L[n].col = mag; snprintf(L[n++].text, 160, "RAM   %5.1f GB  (in use %.1f GB)", priv / 1024, wset / 1024); }
    if (ov_item("threads")) { L[n].col = white; snprintf(L[n++].text, 160, "THR   %5d", nth); }
    if (ov_item("resolution") && rw) { L[n].col = white; snprintf(L[n++].text, 160, "RES   %d x %d", rw, rh); }
    if (ov_item("textures")) { L[n].col = yel; snprintf(L[n++].text, 160, "TEX   %lld ASTC -> RGBA (%lld MB)", ti, tmb); }
    if (ov_item("boot")) { const char *b = rt_boot_status(); if (b && *b) { L[n].col = RGB(170, 170, 170); snprintf(L[n++].text, 160, "%s", b); } }
    int graph = ov_item("graph");
    int fh = (int)(15 * ov_scale + 0.5), pad = (int)(6 * ov_scale), W = (int)(300 * ov_scale), gh = graph ? (int)(46 * ov_scale) : 0;
    int H = pad * 2 + n * (fh + 2) + (graph ? gh + pad : 0);
    HDC sdc = GetDC(NULL), mdc = CreateCompatibleDC(sdc);
    BITMAPINFO bi; ZeroMemory(&bi, sizeof bi); bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    uint32_t *px = NULL; HBITMAP bmp = CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0);
    if (!bmp || !px) { if (bmp) DeleteObject(bmp); DeleteDC(mdc); ReleaseDC(NULL, sdc); return; }
    HGDIOBJ ob = SelectObject(mdc, bmp);
    memset(px, 0, (size_t)W * H * 4);
    HFONT font = CreateFontA(-fh, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, FIXED_PITCH, "Consolas");
    HGDIOBJ of = SelectObject(mdc, font); SetBkMode(mdc, TRANSPARENT);
    for (int i = 0; i < n; i++) { SetTextColor(mdc, L[i].col); TextOutA(mdc, pad, pad + i * (fh + 2), L[i].text, (int)strlen(L[i].text)); }
    if (graph) {
        float ft[256]; int m = rt_vk_frame_times(ft, 120);
        int gx = pad, gy = pad + n * (fh + 2) + pad / 2, gw = W - 2 * pad;
        HPEN grid = CreatePen(PS_SOLID, 1, RGB(90, 90, 90)), line = CreatePen(PS_SOLID, (int)(1.5 * ov_scale + 0.5), RGB(120, 230, 120));
        HGDIOBJ op = SelectObject(mdc, grid);
        int y16 = gy + gh - (int)(gh * 16.7 / 50.0); MoveToEx(mdc, gx, y16, NULL); LineTo(mdc, gx + gw, y16);   /* 60 fps line */
        int y33 = gy + gh - (int)(gh * 33.3 / 50.0); MoveToEx(mdc, gx, y33, NULL); LineTo(mdc, gx + gw, y33);   /* 30 fps line */
        SelectObject(mdc, line);
        for (int i = 0; i < m; i++) {
            float v = ft[i] > 50 ? 50 : ft[i]; int x = gx + (m > 1 ? i * gw / 119 : 0), y = gy + gh - (int)(gh * v / 50.0f);
            if (i == 0) MoveToEx(mdc, x, y, NULL); else LineTo(mdc, x, y);
        }
        SelectObject(mdc, op); DeleteObject(grid); DeleteObject(line);
    }
    GdiFlush();
    uint8_t bg = (uint8_t)(ov_opacity * 255 / 100);
    for (int i = 0; i < W * H; i++) {      /* GDI leaves alpha 0: text/graph opaque, the rest the translucent backdrop (premultiplied) */
        uint32_t c = px[i] & 0xFFFFFF; uint8_t r = c >> 16, g = c >> 8, b = c; uint8_t m = r > g ? (r > b ? r : b) : (g > b ? g : b);
        uint8_t a = m > bg ? m : bg; px[i] = (uint32_t)a << 24 | c;
    }
    RECT cr; GetClientRect(game, &cr); POINT tl = { 0, 0 }, br = { cr.right, cr.bottom }; ClientToScreen(game, &tl); ClientToScreen(game, &br);
    int m8 = (int)(10 * ov_scale);
    POINT pos = { (ov_corner & 1) ? br.x - W - m8 : tl.x + m8, (ov_corner & 2) ? br.y - H - m8 : tl.y + m8 };
    SIZE sz = { W, H }; POINT src = { 0, 0 }; BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(ov_hwnd, sdc, &pos, &sz, mdc, &src, 0, &bf, ULW_ALPHA);
    if (!IsWindowVisible(ov_hwnd)) ShowWindow(ov_hwnd, SW_SHOWNOACTIVATE);
    SelectObject(mdc, of); DeleteObject(font); SelectObject(mdc, ob); DeleteObject(bmp); DeleteDC(mdc); ReleaseDC(NULL, sdc);
}
static DWORD WINAPI window_thread(LPVOID p) {
    (void)p;
    WNDCLASSA wc; ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wndproc; wc.hInstance = GetModuleHandleA(NULL); wc.lpszClassName = "WZMRecomp";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW); wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClassA(&wc);
    HWND h;
    if (win_borderless) {      /* borderless: a popup covering the monitor */
        h = CreateWindowExA(0, "WZMRecomp", "Warzone Mobile (recompiled)", WS_POPUP, win_mon.left, win_mon.top,
                            win_mon.right - win_mon.left, win_mon.bottom - win_mon.top, NULL, NULL, wc.hInstance, NULL);
    } else {
        RECT r = { 0, 0, win_w, win_h };
        DWORD style = WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX);   /* fixed size: the game is told one size */
        AdjustWindowRect(&r, style, FALSE);
        h = CreateWindowExA(0, "WZMRecomp", "Warzone Mobile (recompiled)", style, CW_USEDEFAULT, CW_USEDEFAULT,
                            r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
    }
    win_hwnd = h;
    if (h) { RECT cr; if (GetClientRect(h, &cr) && cr.right > 0 && cr.bottom > 0 && (cr.right != win_w || cr.bottom != win_h)) {
                 fprintf(stderr, "[window] client area is %ldx%ld (asked %dx%d): the game is told the real size\n", cr.right, cr.bottom, win_w, win_h);
                 win_w = cr.right; win_h = cr.bottom; } }
    if (h) { RECT cr; if (GetClientRect(h, &cr) && cr.right > 0 && cr.bottom > 0) { cl_w = cr.right; cl_h = cr.bottom; } }
    if (h) { ShowWindow(h, SW_SHOW); UpdateWindow(h); ov_create(h); pc_create(h); SetTimer(h, 1, 250, NULL); }
#if WZM_DEV
    if (h) { extern const char *rt_setting(const char *, const char *, const char *); kbm_fake = atoi(rt_setting("debug", "fake_kbm", "0"));
             if (kbm_fake > 0) { CreateThread(NULL, 0, fake_kbm_thread, NULL, 0, NULL); fprintf(stderr, "[kbm] fake input from wzm_kbm.txt on\n"); } }
#endif
    SetEvent(ready);
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageA(&msg); }
    return 0;
}
#else
#include "shims_window_sdl.inc"
#endif

/* Display size and mode: WZM_WIDTH / WZM_HEIGHT / WZM_WINDOW_MODE, else [display] width / height / mode in
 * wzm_settings.ini (mode windowed | borderless), else 1600x900 windowed. Borderless uses the whole primary monitor.
 * Called early (main.c tells the game its window size) and again when the window opens. */
void rt_display_config(int *w, int *h) {
    static int done; if (done) { *w = win_w; *h = win_h; return; }
    done = 1;
    extern const char *rt_setting(const char *, const char *, const char *); extern int rt_setting_int(const char *, const char *, int);
#ifdef _WIN32
    { HMODULE u = GetModuleHandleA("user32.dll"); typedef BOOL (WINAPI *PFN)(HANDLE);   /* sharp pixels: no DPI bitmap stretching */
      PFN f = u ? (PFN)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL; if (f) f((HANDLE)-4 /* PER_MONITOR_AWARE_V2 */); else SetProcessDPIAware(); }
#endif
    const char *mode = getenv("WZM_WINDOW_MODE"); if (!mode) mode = rt_setting("display", "mode", "windowed");
    const char *ws = getenv("WZM_WIDTH"), *hs = getenv("WZM_HEIGHT");
    int sw = ws ? atoi(ws) : rt_setting_int("display", "width", 0), sh = hs ? atoi(hs) : rt_setting_int("display", "height", 0);
#ifdef _WIN32
    if (!strcmp(mode, "borderless")) {
        win_borderless = 1;
        HMONITOR m = MonitorFromPoint((POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY); MONITORINFO mi; mi.cbSize = sizeof mi;
        if (GetMonitorInfoA(m, &mi)) win_mon = mi.rcMonitor; else { win_mon.left = win_mon.top = 0; win_mon.right = GetSystemMetrics(SM_CXSCREEN); win_mon.bottom = GetSystemMetrics(SM_CYSCREEN); }
        sw = win_mon.right - win_mon.left; sh = win_mon.bottom - win_mon.top;
    } else if (sw > 0 && sh > 0) {   /* windowed: the client area must fit the work area, or Windows shrinks the window
                                      * and the game (told the requested size) maps touches and layout to the wrong size */
        RECT wa, fr = { 0, 0, 0, 0 };
        AdjustWindowRect(&fr, WS_OVERLAPPEDWINDOW & ~(WS_THICKFRAME | WS_MAXIMIZEBOX), FALSE);
        if (SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0)) {
            int mw = (wa.right - wa.left) - (fr.right - fr.left), mh = (wa.bottom - wa.top) - (fr.bottom - fr.top);
            if (mw > 320 && mh > 200 && (sw > mw || sh > mh)) {
                double k = (double)mw / sw < (double)mh / sh ? (double)mw / sw : (double)mh / sh;
                fprintf(stderr, "[window] %dx%d does not fit the screen's work area: using %dx%d\n", sw, sh, (int)(sw * k) & ~1, (int)(sh * k) & ~1);
                sw = (int)(sw * k) & ~1; sh = (int)(sh * k) & ~1;
            }
        }
    }
#else
    lx_display_config(mode, &sw, &sh);
#endif
    if (sw >= 320) win_w = sw;
    if (sh >= 200) win_h = sh;
    fprintf(stderr, "[window] display %dx%d, %s\n", win_w, win_h, win_borderless ? "borderless" : "windowed");
    *w = win_w; *h = win_h;
}
void rt_window_open(void) {
    { int w, h; rt_display_config(&w, &h); }
#ifdef _WIN32
    InitializeCriticalSection(&tq_cs); tq_init = 1;
    ready = CreateEventA(NULL, TRUE, FALSE, NULL);
    CreateThread(NULL, 0, window_thread, NULL, 0, NULL);
    WaitForSingleObject(ready, 10000);
    fprintf(stderr, "[window] %dx%d window %s\n", win_w, win_h, win_hwnd ? "open" : "could not be created");
#else
    InitializeCriticalSection(&tq_cs); tq_init = 1;
    lx_window_open();
    fprintf(stderr, "[window] %dx%d window %s\n", win_w, win_h, win_hwnd ? "open (SDL2)" : "could not be created");
#endif
}
