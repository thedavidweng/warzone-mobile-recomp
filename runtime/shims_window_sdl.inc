/* shims_window_sdl.inc - the Linux game window, keyboard, mouse and controllers (SDL2). Included by shims_window.c
 * (only when not _WIN32), so it shares the input queue (tq_*), the keyboard + mouse virtual controller (kbm_*), the
 * controller pointer and the key table (vk_to_android) with the Windows build.
 * One thread owns SDL: it creates the window (SDL_WINDOW_VULKAN), pumps events and snapshots the controllers. Other
 * threads talk to it with SDL user events (mouse capture changes, pointer warps), which SDL_PushEvent allows.
 * Not on Linux: the telemetry overlay (use MangoHud), the scene / network diagnostics sampler. */
extern const char *rt_setting(const char *, const char *, const char *);
static SDL_Window *lx_win;
static Uint32 lx_ev_kbm = (Uint32)-1, lx_ev_warp = (Uint32)-1;
static volatile unsigned char lx_keys[256];          /* virtual keys held (both the generic and the left / right code) */
static volatile int lx_last_wx = -100000, lx_last_wy = -100000;
static short GetAsyncKeyState(int vk) { return (vk > 0 && vk < 256 && lx_keys[vk]) ? (short)0x8000 : 0; }
static void lx_post_kbm_update(void) {
    if (!lx_win || lx_ev_kbm == (Uint32)-1) return;
    SDL_Event e; SDL_zero(e); e.type = lx_ev_kbm; SDL_PushEvent(&e);
}
static void lx_win_to_drawable(float *x, float *y) {
    if (!lx_win) return;
    int lw = 0, lh = 0;
    SDL_GetWindowSize(lx_win, &lw, &lh);
    if (lw > 0 && lh > 0 && cl_w > 0 && cl_h > 0) {
        *x = (*x) * ((float)cl_w / (float)lw);
        *y = (*y) * ((float)cl_h / (float)lh);
    }
}
static void lx_drawable_to_win(int *x, int *y) {
    if (!lx_win) return;
    int lw = 0, lh = 0;
    SDL_GetWindowSize(lx_win, &lw, &lh);
    if (lw > 0 && lh > 0 && cl_w > 0 && cl_h > 0) {
        *x = (int)((float)(*x) * ((float)lw / (float)cl_w) + 0.5f);
        *y = (int)((float)(*y) * ((float)lh / (float)cl_h) + 0.5f);
    }
}
static int lx_mouse_follow(float *cx, float *cy, float W, float H) {   /* main thread: did the real mouse move? */
    if (!lx_win || SDL_GetMouseFocus() != lx_win) return 0;
    int rx, ry; SDL_GetMouseState(&rx, &ry);
    float fx = (float)rx, fy = (float)ry;
    lx_win_to_drawable(&fx, &fy);
    int x = (int)(fx + 0.5f), y = (int)(fy + 0.5f);
    if (abs(x - lx_last_wx) <= 2 && abs(y - lx_last_wy) <= 2) return 0;
    lx_last_wx = x; lx_last_wy = y;
    if (x >= 0 && y >= 0 && x < W && y < H) { *cx = (float)x; *cy = (float)y; }
    return 1;
}
static void lx_pointer_to(float cx, float cy) {
    if (!lx_win || lx_ev_warp == (Uint32)-1) return;
    static int sx = -1, sy = -1; int x = (int)cx, y = (int)cy;
    if (x == sx && y == sy) return;
    sx = x; sy = y; lx_last_wx = x; lx_last_wy = y;   /* our own move: not taken as the user's */
    SDL_Event e; SDL_zero(e); e.type = lx_ev_warp; e.user.code = 0; e.user.data1 = (void *)(intptr_t)x; e.user.data2 = (void *)(intptr_t)y;
    SDL_PushEvent(&e);
}
void rt_overlay_enable(int on) { rt_overlay_vk_set_perf(on); }

/* ---------------- keys ---------------- */
static int lx_sc_to_vk(SDL_Scancode s) {
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return 'A' + (s - SDL_SCANCODE_A);
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) return '1' + (s - SDL_SCANCODE_1);
    if (s == SDL_SCANCODE_0) return '0';
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F12) return VK_F1 + (s - SDL_SCANCODE_F1);
    if (s >= SDL_SCANCODE_KP_1 && s <= SDL_SCANCODE_KP_9) return VK_NUMPAD0 + 1 + (s - SDL_SCANCODE_KP_1);
    switch (s) {
    case SDL_SCANCODE_KP_0: return VK_NUMPAD0;
    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: return VK_RETURN;
    case SDL_SCANCODE_ESCAPE: return VK_ESCAPE; case SDL_SCANCODE_BACKSPACE: return VK_BACK; case SDL_SCANCODE_TAB: return VK_TAB;
    case SDL_SCANCODE_SPACE: return VK_SPACE; case SDL_SCANCODE_MINUS: return VK_OEM_MINUS; case SDL_SCANCODE_EQUALS: return VK_OEM_PLUS;
    case SDL_SCANCODE_LEFTBRACKET: return VK_OEM_4; case SDL_SCANCODE_RIGHTBRACKET: return VK_OEM_6; case SDL_SCANCODE_BACKSLASH: return VK_OEM_5;
    case SDL_SCANCODE_SEMICOLON: return VK_OEM_1; case SDL_SCANCODE_APOSTROPHE: return VK_OEM_7; case SDL_SCANCODE_GRAVE: return VK_OEM_3;
    case SDL_SCANCODE_COMMA: return VK_OEM_COMMA; case SDL_SCANCODE_PERIOD: return VK_OEM_PERIOD; case SDL_SCANCODE_SLASH: return VK_OEM_2;
    case SDL_SCANCODE_NONUSBACKSLASH: return VK_OEM_102;
    case SDL_SCANCODE_CAPSLOCK: return VK_CAPITAL; case SDL_SCANCODE_PRINTSCREEN: return VK_SNAPSHOT; case SDL_SCANCODE_SCROLLLOCK: return VK_SCROLL;
    case SDL_SCANCODE_PAUSE: return VK_PAUSE; case SDL_SCANCODE_INSERT: return VK_INSERT; case SDL_SCANCODE_HOME: return VK_HOME;
    case SDL_SCANCODE_PAGEUP: return VK_PRIOR; case SDL_SCANCODE_DELETE: return VK_DELETE; case SDL_SCANCODE_END: return VK_END;
    case SDL_SCANCODE_PAGEDOWN: return VK_NEXT; case SDL_SCANCODE_RIGHT: return VK_RIGHT; case SDL_SCANCODE_LEFT: return VK_LEFT;
    case SDL_SCANCODE_DOWN: return VK_DOWN; case SDL_SCANCODE_UP: return VK_UP; case SDL_SCANCODE_NUMLOCKCLEAR: return VK_NUMLOCK;
    case SDL_SCANCODE_KP_DIVIDE: return VK_DIVIDE; case SDL_SCANCODE_KP_MULTIPLY: return VK_MULTIPLY; case SDL_SCANCODE_KP_MINUS: return VK_SUBTRACT;
    case SDL_SCANCODE_KP_PLUS: return VK_ADD; case SDL_SCANCODE_KP_PERIOD: return VK_DECIMAL;
    case SDL_SCANCODE_LCTRL: return VK_LCONTROL; case SDL_SCANCODE_RCTRL: return VK_RCONTROL;
    case SDL_SCANCODE_LSHIFT: return VK_LSHIFT; case SDL_SCANCODE_RSHIFT: return VK_RSHIFT;
    case SDL_SCANCODE_LALT: return VK_LMENU; case SDL_SCANCODE_RALT: return VK_RMENU;
    case SDL_SCANCODE_LGUI: return VK_LWIN; case SDL_SCANCODE_RGUI: return VK_RWIN;
    default: return 0;
    }
}
static int lx_generic_vk(int vk) {   /* what Windows reports in WM_KEYDOWN: one code for both Shift / Ctrl / Alt keys */
    if (vk == VK_LSHIFT || vk == VK_RSHIFT) return VK_SHIFT;
    if (vk == VK_LCONTROL || vk == VK_RCONTROL) return VK_CONTROL;
    if (vk == VK_LMENU || vk == VK_RMENU) return VK_MENU;
    return vk;
}
static int android_meta(void) {
    SDL_Keymod k = SDL_GetModState(); int m = 0;
    if (k & KMOD_LSHIFT) m |= 0x41; if (k & KMOD_RSHIFT) m |= 0x81;
    if (k & KMOD_LCTRL) m |= 0x3000; if (k & KMOD_RCTRL) m |= 0x5000;
    if (k & KMOD_LALT) m |= 0x12; if (k & KMOD_RALT) m |= 0x22;
    if (k & KMOD_CAPS) m |= 0x100000;
    return m;
}
static int lx_key_char(int vk) {   /* the typed character (US layout; the game's text fields are rare on PC) */
    SDL_Keymod k = SDL_GetModState(); int sh = (k & KMOD_SHIFT) != 0, caps = (k & KMOD_CAPS) != 0;
    if (vk >= 'A' && vk <= 'Z') return (sh ^ caps) ? vk : vk + 32;
    if (vk >= '0' && vk <= '9') return sh ? ")!@#$%^&*("[vk - '0'] : vk;
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return '0' + (vk - VK_NUMPAD0);
    switch (vk) {
    case VK_SPACE: return ' ';
    case VK_OEM_MINUS: return sh ? '_' : '-'; case VK_OEM_PLUS: return sh ? '+' : '='; case VK_OEM_4: return sh ? '{' : '[';
    case VK_OEM_6: return sh ? '}' : ']'; case VK_OEM_5: return sh ? '|' : '\\'; case VK_OEM_1: return sh ? ':' : ';';
    case VK_OEM_7: return sh ? '"' : '\''; case VK_OEM_3: return sh ? '~' : '`'; case VK_OEM_COMMA: return sh ? '<' : ',';
    case VK_OEM_PERIOD: return sh ? '>' : '.'; case VK_OEM_2: return sh ? '?' : '/';
    case VK_ADD: return '+'; case VK_SUBTRACT: return '-'; case VK_MULTIPLY: return '*'; case VK_DIVIDE: return '/'; case VK_DECIMAL: return '.';
    }
    return 0;
}
/* l: bits 16..23 scan code, bit 30 = was already down (key repeat), like the Windows message */
static void key_event(int down, WPARAM vk, LPARAM l) {
    int code = vk_to_android(vk); if (!code) return;
    /* A release only for a press the game got: keys pressed while the mouse is captured drive the virtual controller,
     * and a lone Android BACK release closes the pause menu that Start has just opened. */
    static unsigned char held[256]; if (!down && !held[code & 255]) return; held[code & 255] = (unsigned char)down;
    RtInputEv e = { 0 }; e.type = RT_IN_KEY; e.action = down ? 0 : 1; e.id = code; e.meta = android_meta();
    e.scan = (int)((l >> 16) & 0xff); e.t_ms = e.due_ms = now_ms_();
    static int rep[256]; int was_down = (l >> 30) & 1;
    if (down) rep[code & 255] = was_down ? rep[code & 255] + 1 : 0; e.repeat = down ? rep[code & 255] : 0;
    if (down) e.uni = lx_key_char((int)vk);
    { static int nk = 0; if (nk < 30 && !e.repeat) { nk++; fprintf(stderr, "[window] key %s vk %#llx -> keycode %d%s%c\n", down ? "down" : "up",
          (unsigned long long)vk, code, e.uni ? " char " : "", e.uni ? (char)e.uni : ' '); } }
    tq_add(&e);
}

/* ---------------- mouse capture (a match) ---------------- */
static void lx_kbm_update(void) {   /* window thread: apply the wanted capture state */
    if (!lx_win) return;
    Uint32 fl = SDL_GetWindowFlags(lx_win);
    int front = (fl & SDL_WINDOW_INPUT_FOCUS) != 0, alt = kbm_free_held();
    extern int rt_kbm_menu_is_open(void);
    int cap = kbm_want && front && !alt && !(fl & SDL_WINDOW_MINIMIZED) && !rt_kbm_menu_is_open();
    if (cap == kbm_cap) return;
    InterlockedExchange(&kbm_cap, cap);
    if (cap) {
        rt_pad_cursor_hide();
        if (SDL_SetRelativeMouseMode(SDL_TRUE) != 0) fprintf(stderr, "[kbm] relative mouse mode unavailable: %s\n", SDL_GetError());
    } else {
        SDL_SetRelativeMouseMode(SDL_FALSE); kbm_release_buttons_(); memset((void *)kbm_keys, 0, sizeof kbm_keys);
        SDL_ShowCursor(SDL_ENABLE);
    }
    fprintf(stderr, "[kbm] mouse %s\n", cap ? "captured: it aims (Alt frees it)" : "free: clicks are touches"); fflush(stderr);
}

/* ---------------- controllers ----------------
 * SDL's game-controller layer: Xbox, PlayStation, Switch Pro and most others, mapped to the XInput button bits main.c
 * expects (slots 0..3). [input] switch_layout = label (default: A is the button printed A) | position (the bottom
 * button is A, like an Xbox pad). */
typedef struct { int on; uint16_t b; float ax[6]; } LxPad;
static SDL_GameController *lx_gc[4];
static LxPad lx_pad[4];
static pthread_mutex_t lx_pad_mx = PTHREAD_MUTEX_INITIALIZER;
/* The F10 menu takes the controllers while it is open (menu_pad.h). */
static void lx_menu_pads(LxPad p[4]) {
    static MenuPad mp[4];
    int hide[4];
    for (int i = 0; i < 4; i++) {
        int vk; hide[i] = menu_pad_step(&mp[i], p[i].b, p[i].ax[0], p[i].ax[1], SDL_GetTicks() / 1000.0, rt_overlay_vk_menu_open(), &vk);
        if (vk == VK_F10) rt_overlay_vk_toggle_menu(); else if (vk) rt_overlay_vk_key(vk, 1, 0);
        if (vk) lx_kbm_update();
    }
    for (int i = 0; i < 4; i++) {
        if (hide[i] || rt_overlay_vk_menu_open()) { p[i].b = 0; memset(p[i].ax, 0, sizeof p[i].ax); }
    }
}
static void lx_pads_snapshot(void) {
    static const struct { int sdl; uint16_t bit; } BM[] = {
        { SDL_CONTROLLER_BUTTON_DPAD_UP, 0x0001 }, { SDL_CONTROLLER_BUTTON_DPAD_DOWN, 0x0002 }, { SDL_CONTROLLER_BUTTON_DPAD_LEFT, 0x0004 },
        { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, 0x0008 }, { SDL_CONTROLLER_BUTTON_START, 0x0010 }, { SDL_CONTROLLER_BUTTON_BACK, 0x0020 },
        { SDL_CONTROLLER_BUTTON_LEFTSTICK, 0x0040 }, { SDL_CONTROLLER_BUTTON_RIGHTSTICK, 0x0080 }, { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, 0x0100 },
        { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, 0x0200 }, { SDL_CONTROLLER_BUTTON_A, 0x1000 }, { SDL_CONTROLLER_BUTTON_B, 0x2000 },
        { SDL_CONTROLLER_BUTTON_X, 0x4000 }, { SDL_CONTROLLER_BUTTON_Y, 0x8000 } };
    LxPad p[4]; memset(p, 0, sizeof p);
    /* another program is in front: the controller belongs to it (as pad_front_ in shims_window.c) */
    static int bg = -1, seen; if (bg < 0) bg = atoi(rt_setting("input", "pad_background", "0")) != 0;
    int front = lx_win && (SDL_GetWindowFlags(lx_win) & SDL_WINDOW_INPUT_FOCUS); seen |= front; if (bg || !seen) front = 1;
    for (int i = 0; i < 4; i++) {
        SDL_GameController *g = lx_gc[i]; if (!g) continue;
        p[i].on = 1; if (!front) continue;
        for (unsigned k = 0; k < sizeof BM / sizeof BM[0]; k++) if (SDL_GameControllerGetButton(g, (SDL_GameControllerButton)BM[k].sdl)) p[i].b |= BM[k].bit;
        float lx = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f, ly = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTY) / 32767.0f;
        float rx = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_RIGHTX) / 32767.0f, ry = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_RIGHTY) / 32767.0f;
        pad_deadzone_(&lx, &ly, 7849.0f / 32767.0f); pad_deadzone_(&rx, &ry, 8689.0f / 32767.0f);   /* same zones as XInput */
        int tl = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_TRIGGERLEFT), tr = SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
        p[i].ax[0] = lx; p[i].ax[1] = ly; p[i].ax[2] = rx; p[i].ax[3] = ry;   /* SDL: down / right positive, like Android */
        p[i].ax[4] = tl > 3855 ? (tl - 3855) / 28912.0f : 0; p[i].ax[5] = tr > 3855 ? (tr - 3855) / 28912.0f : 0;
        if (p[i].ax[4] > 1) p[i].ax[4] = 1; if (p[i].ax[5] > 1) p[i].ax[5] = 1;
    }
    lx_menu_pads(p);
    pthread_mutex_lock(&lx_pad_mx); memcpy(lx_pad, p, sizeof p); pthread_mutex_unlock(&lx_pad_mx);
}
static void lx_pad_added(int dev) {
    if (!SDL_IsGameController(dev)) return;
    SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(dev);
    for (int i = 0; i < 4; i++) if (lx_gc[i] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(lx_gc[i])) == id) return;
    for (int i = 0; i < 4; i++) if (!lx_gc[i]) {
        lx_gc[i] = SDL_GameControllerOpen(dev);
        if (lx_gc[i]) { fprintf(stderr, "[pad] controller %d connected: %s\n", i, SDL_GameControllerName(lx_gc[i]) ? SDL_GameControllerName(lx_gc[i]) : "?"); fflush(stderr); }
        return;
    }
}
static void lx_pad_removed(SDL_JoystickID id) {
    for (int i = 0; i < 4; i++) if (lx_gc[i] && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(lx_gc[i])) == id) {
        SDL_GameControllerClose(lx_gc[i]); lx_gc[i] = NULL; fprintf(stderr, "[pad] controller %d disconnected\n", i); fflush(stderr);
    }
}
int rt_pad_read(int slot, uint16_t *buttons, float axes[6]) {
    if (slot == 4) { extern int rt_kbm_pad(uint16_t *, float *); return rt_kbm_pad(buttons, axes); }   /* keyboard + mouse */
    if (slot < 0 || slot > 3) return 0;                                                                 /* 5: Switch Pro is a normal SDL pad here */
    pthread_mutex_lock(&lx_pad_mx); LxPad p = lx_pad[slot]; pthread_mutex_unlock(&lx_pad_mx);
    if (!p.on) return 0;
    *buttons = p.b; memcpy(axes, p.ax, sizeof p.ax);
    return 1;
}

/* ---------------- events ---------------- */
static void lx_close(void) {
    fprintf(stderr, "[window] closed by the user: exiting\n");
    { extern void rt_pcache_save(void); rt_pcache_save(); }
    { extern void rt_pgo_flush(const char *); rt_pgo_flush("window closed"); }
    fflush(NULL); { extern void rt_log_flush(void); rt_log_flush(); }
    _exit(0);
}
static void lx_touch_cancel(float mx, float my) {
    for (int f = 0; f < 2; f++) if (btn_down[f]) { btn_down[f] = 0; tq_touch(3, f, mx, my, 0); }
    SDL_CaptureMouse(SDL_FALSE);
}
static int lx_mouse_code(int sdl_button) {   /* binding code of a mouse button (KC_MOUSE + 0..4) */
    switch (sdl_button) { case SDL_BUTTON_LEFT: return KC_MOUSE; case SDL_BUTTON_RIGHT: return KC_MOUSE + 1; case SDL_BUTTON_MIDDLE: return KC_MOUSE + 2;
                          case SDL_BUTTON_X1: return KC_MOUSE + 3; case SDL_BUTTON_X2: return KC_MOUSE + 4; }
    return 0;
}
static void lx_client_size(void) {   /* the real drawable size (the Vulkan surface size); a change counts like F11, also when the desktop
                                      * made it (another screen or resolution): Wayland never says by itself that the old frames are out of date */
    int dw = 0, dh = 0; SDL_Vulkan_GetDrawableSize(lx_win, &dw, &dh);
    if (dw > 0 && dh > 0 && (dw != cl_w || dh != cl_h)) { fs_prev_w = cl_w; fs_prev_h = cl_h; cl_w = dw; cl_h = dh; win_resize_gen++; fprintf(stderr, "[window] drawable area %dx%d\n", dw, dh); fflush(stderr); }
}
/* F11: SDL's desktop fullscreen <-> the normal window. The game is not told: it keeps its size, Vulkan scales its
 * frames (the game makes a new swapchain for the new window size, shims_vulkan.c). */
static int lx_fs = -1, lx_fs_x, lx_fs_y, lx_fs_w, lx_fs_h, lx_fs_saved;
static void lx_fullscreen_toggle(void) {
    if (!lx_win) return;
    if (lx_fs < 0) lx_fs = win_borderless;
    { int pw = 0, ph = 0; SDL_Vulkan_GetDrawableSize(lx_win, &pw, &ph); fs_prev_w = pw; fs_prev_h = ph; }
    int full = !lx_fs;
    if (full) {
        SDL_GetWindowPosition(lx_win, &lx_fs_x, &lx_fs_y); SDL_GetWindowSize(lx_win, &lx_fs_w, &lx_fs_h); lx_fs_saved = 1;
        if (SDL_SetWindowFullscreen(lx_win, SDL_WINDOW_FULLSCREEN_DESKTOP) != 0) { fprintf(stderr, "[window] F11: fullscreen failed: %s\n", SDL_GetError()); return; }
    } else {
        if (SDL_SetWindowFullscreen(lx_win, 0) != 0) { fprintf(stderr, "[window] F11: leaving fullscreen failed: %s\n", SDL_GetError()); return; }
        if (lx_fs_saved) { SDL_SetWindowSize(lx_win, lx_fs_w, lx_fs_h); SDL_SetWindowPosition(lx_win, lx_fs_x, lx_fs_y); }
        else {   /* started fullscreen: [display] width x height (else 1600 x 900), at most 90 % of the desktop, centred */
            extern int rt_setting_int(const char *, const char *, int);
            int sw = rt_setting_int("display", "width", 0), sh = rt_setting_int("display", "height", 0); if (sw < 320 || sh < 200) { sw = 1600; sh = 900; }
            SDL_DisplayMode dm; int di = SDL_GetWindowDisplayIndex(lx_win);
            if (SDL_GetDesktopDisplayMode(di < 0 ? 0 : di, &dm) == 0 && dm.w > 0 && dm.h > 0) {
                int aw = dm.w * 9 / 10, ah = dm.h * 9 / 10;
                if (sw > aw || sh > ah) { double k = (double)aw / sw < (double)ah / sh ? (double)aw / sw : (double)ah / sh; sw = (int)(sw * k) & ~1; sh = (int)(sh * k) & ~1; }
            }
            SDL_SetWindowSize(lx_win, sw, sh); SDL_SetWindowPosition(lx_win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        }
    }
    lx_fs = full;
    lx_client_size();
    win_resize_gen++;
    fprintf(stderr, "[window] F11: %s, %dx%d (the game keeps %dx%d, scaled to fit)\n", full ? "fullscreen" : "windowed", cl_w, cl_h, win_w, win_h); fflush(stderr);
    lx_kbm_update();
}
static void lx_event(const SDL_Event *e) {
    if (e->type == lx_ev_kbm) { lx_kbm_update(); return; }
    if (e->type == lx_ev_warp) {
        if (!kbm_cap && (SDL_GetWindowFlags(lx_win) & SDL_WINDOW_INPUT_FOCUS)) {
            int wx = (int)(intptr_t)e->user.data1, wy = (int)(intptr_t)e->user.data2;
            lx_drawable_to_win(&wx, &wy);
            SDL_WarpMouseInWindow(lx_win, wx, wy);
        }
        return;
    }
    switch (e->type) {
    case SDL_QUIT: lx_close(); break;
    case SDL_WINDOWEVENT:
        switch (e->window.event) {
        case SDL_WINDOWEVENT_CLOSE: lx_close(); break;
        case SDL_WINDOWEVENT_SIZE_CHANGED:
        case SDL_WINDOWEVENT_RESIZED: {
            int pw = cl_w, ph = cl_h;
            lx_client_size();
            if (cl_w > 0 && cl_h > 0 && (cl_w != pw || cl_h != ph)) {
                fs_prev_w = pw; fs_prev_h = ph;
                win_resize_gen++;
            }
            break;
        }
        case SDL_WINDOWEVENT_FOCUS_LOST: case SDL_WINDOWEVENT_MINIMIZED:
            memset((void *)lx_keys, 0, sizeof lx_keys); lx_touch_cancel(0, 0);
            /* fall through */
        case SDL_WINDOWEVENT_FOCUS_GAINED: case SDL_WINDOWEVENT_RESTORED: case SDL_WINDOWEVENT_SHOWN:
            lx_kbm_update(); break;
        }
        break;
    case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP: {
        int down = e->type == SDL_MOUSEBUTTONDOWN, b = e->button.button, cc = lx_mouse_code(b);
        static const int vkb[6] = { 0, VK_LBUTTON, VK_MBUTTON, VK_RBUTTON, VK_XBUTTON1, VK_XBUTTON2 };
        if (b >= 1 && b <= 5) lx_keys[vkb[b]] = (unsigned char)down;
        float fx = (float)e->button.x, fy = (float)e->button.y;
        lx_win_to_drawable(&fx, &fy);
        float mx = clampf_(fx, cl_W() - 1), my = clampf_(fy, cl_H() - 1);
        if (rt_overlay_vk_menu_open()) {
            rt_overlay_vk_mouse_button(b, down, (int)mx, (int)my);
            if (!rt_overlay_vk_menu_open()) lx_kbm_update();
            break;
        }
        if (kbm_cap) {   /* captured: buttons are mouse buttons of the virtual controller */
            if (down && cc && kbm_try_capture(cc)) break;
            static const int bit[6] = { 0, 1, 4, 2, 8, 16 };
            if (b >= 1 && b <= 5) mouse_button_(bit[b], down);
            break;
        }
        if (down && kbm_capreq >= 0 && cc && kbm_try_capture(cc)) break;   /* the in-game KEYS page waits for a key */
        if (b != SDL_BUTTON_LEFT && b != SDL_BUTTON_RIGHT) break;
        int f = b == SDL_BUTTON_RIGHT;
        if (down) {
            if (kbm_touch_block && !btn_down[0] && !btn_down[1]) {   /* [survival] shop open */
                if (!f) { float cw = (float)win_w, ch = (float)win_h, gx = mx, gy = my; fs_map(&gx, &gy);
                    kbm_click_x = gx / cw; kbm_click_y = gy / ch; kbm_click_ar = cw / ch; InterlockedIncrement(&kbm_click_seq); }
                break;
            }
            if (!btn_down[0] && !btn_down[1]) SDL_CaptureMouse(SDL_TRUE);
            if (!btn_down[f]) { btn_down[f] = 1; tq_touch(0, f, mx, my, 0); }                                  /* finger down */
        } else {
            if (btn_down[f]) { btn_down[f] = 0; tq_touch(1, f, mx, my, 0); }                                   /* finger up */
            if (!btn_down[0] && !btn_down[1]) SDL_CaptureMouse(SDL_FALSE);
        }
        break; }
    case SDL_MOUSEMOTION:
        if (rt_overlay_vk_menu_open()) {
            float fx = (float)e->motion.x, fy = (float)e->motion.y;
            lx_win_to_drawable(&fx, &fy);
            rt_overlay_vk_mouse_move((int)clampf_(fx, cl_W() - 1), (int)clampf_(fy, cl_H() - 1));
            break;
        }
        if (kbm_cap) { if (e->motion.xrel || e->motion.yrel) md_add((float)e->motion.xrel, (float)e->motion.yrel); break; }
        { float fx = (float)e->motion.x, fy = (float)e->motion.y;
          lx_win_to_drawable(&fx, &fy);
          float mx = clampf_(fx, cl_W() - 1), my = clampf_(fy, cl_H() - 1);
          if (btn_down[0] && (e->motion.state & SDL_BUTTON_LMASK)) tq_touch(2, 0, mx, my, 0);
          if (btn_down[1] && (e->motion.state & SDL_BUTTON_RMASK)) tq_touch(2, 1, mx, my, 0); }
        break;
    case SDL_MOUSEWHEEL: {
        int n = e->wheel.y, fine = n * WHEEL_ONE;   /* n = whole notches (SDL adds small steps up), fine = 1/120 of one */
#if SDL_VERSION_ATLEAST(2, 0, 18)
        if (e->wheel.preciseY != 0) fine = (int)lroundf(e->wheel.preciseY * WHEEL_ONE);
#endif
        if (e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) { n = -n; fine = -fine; }
        if (!n && (kbm_cap || kbm_capreq >= 0 || rt_overlay_vk_menu_open())) break;
        if (!fine) break;
        if (rt_overlay_vk_menu_open()) { rt_overlay_vk_mouse_wheel(n); break; }
        if (kbm_cap) { if (kbm_try_capture(n > 0 ? KC_WHEEL_UP : KC_WHEEL_DOWN)) break; mouse_wheel_(n); break; }
        if (kbm_capreq >= 0 && kbm_try_capture(n > 0 ? KC_WHEEL_UP : KC_WHEEL_DOWN)) break;
        if (btn_down[0] || btn_down[1]) break;
        if (wheel_nav_on && pad_nav_on) { int nn = wheel_whole(fine); if (nn > 3) nn = 3; if (nn < -3) nn = -3;
            for (; nn > 0; nn--) pad_nav_push('w'); for (; nn < 0; nn++) pad_nav_push('W'); break; }
        int px0, py0; SDL_GetMouseState(&px0, &py0);
        float fx0 = (float)px0, fy0 = (float)py0;
        lx_win_to_drawable(&fx0, &fy0);
        wheel_scroll(fine, clampf_(fx0, cl_W() - 1), clampf_(fy0, cl_H() - 1));
        break; }
    case SDL_KEYDOWN: case SDL_KEYUP: {
        int down = e->type == SDL_KEYDOWN, vk = lx_sc_to_vk(e->key.keysym.scancode); if (!vk) break;
        int gvk = lx_generic_vk(vk), rpt = down && e->key.repeat;
        lx_keys[vk] = (unsigned char)down; lx_keys[gvk] = (unsigned char)down;
        if (gvk != vk) { int other = vk == VK_LSHIFT ? VK_RSHIFT : vk == VK_RSHIFT ? VK_LSHIFT : vk == VK_LCONTROL ? VK_RCONTROL :
                                     vk == VK_RCONTROL ? VK_LCONTROL : vk == VK_LMENU ? VK_RMENU : VK_LMENU;
                         if (!down && lx_keys[other]) lx_keys[gvk] = 1; }
        LPARAM l = 1 | ((LPARAM)(e->key.keysym.scancode & 0xff) << 16) | (rpt ? (1u << 30) : 0) | (down ? 0 : (1u << 31));
        int shift = ((SDL_GetModState() & KMOD_SHIFT) || (e->key.keysym.mod & KMOD_SHIFT) ||
                     lx_keys[VK_SHIFT] || lx_keys[VK_LSHIFT] || lx_keys[VK_RSHIFT]) != 0;
        if (down) {
            if (kbm_capreq >= 0 && !rpt && gvk != VK_F10 && gvk != VK_F11 && gvk != VK_F12 && kbm_try_capture(gvk)) break;
            if (gvk == VK_F12 && shift) { if (!rpt) rt_overlay_vk_toggle_perf(); break; }          /* Shift+F12: Vulkan Perf HUD */
            if (gvk == VK_F10) { if (!rpt) { rt_overlay_vk_toggle_menu(); lx_kbm_update(); } break; } /* F10: Interactive Vulkan Menu */
            if (rt_overlay_vk_menu_open()) {
                if (!rpt || gvk == VK_UP || gvk == VK_DOWN || gvk == VK_LEFT || gvk == VK_RIGHT || gvk == VK_BACK) {
                    rt_overlay_vk_key(gvk, 1, lx_key_char(vk));
                    if (!rt_overlay_vk_menu_open()) lx_kbm_update();
                }
                break;
            }
            if (!rpt && rt_target_hotkey(gvk)) break;
            if (gvk == VK_F11 && !shift) { if (!rpt) lx_fullscreen_toggle(); break; }               /* F11: fullscreen on / off */
            if (gvk == VK_F11 && shift) { if (!rpt) { extern int rt_vk_touch_mode_cycle(void); int m = rt_vk_touch_mode_cycle();
                static const char *const nm[] = { "current swapchain", "first swapchain", "window pixels" }; fprintf(stderr, "[input] touch mapping mode %d: %s\n", m, nm[m]); } break; }
            kbm_keys[gvk & 255] = 1;
            if (gvk == 'T' && !rpt && !kbm_cap) pad_nav_push('T');     /* [side] SPECGRU / KORTAC on the PC main menu */
            if (!kbm_cap) key_event(1, (WPARAM)vk, l);                 /* captured: keys drive the virtual controller */
            if (gvk == VK_MENU) lx_kbm_update();                       /* Alt frees the mouse */
        } else {
            if (gvk == VK_F12 && shift) break;
            if (gvk == VK_F10 || gvk == VK_F11) break;
            if (rt_overlay_vk_menu_open()) { rt_overlay_vk_key(gvk, 0, 0); break; }
            kbm_keys[gvk & 255] = lx_keys[gvk];
            key_event(0, (WPARAM)vk, l);
            if (gvk == VK_MENU) lx_kbm_update();
        }
        break; }
    case SDL_CONTROLLERDEVICEADDED: lx_pad_added(e->cdevice.which); break;
    case SDL_CONTROLLERDEVICEREMOVED: lx_pad_removed(e->cdevice.which); break;
    }
}
static pthread_mutex_t lx_rdy_mx = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t lx_rdy_cv = PTHREAD_COND_INITIALIZER; static int lx_rdy;
#ifdef __APPLE__
static int lx_mac_req, lx_mac_quit;
static pthread_cond_t lx_mac_cv = PTHREAD_COND_INITIALIZER;
/* Main-thread surface creation handoff: Cocoa/AppKit requires NSView/CAMetalLayer creation on the main thread. */
static void *lx_surf_inst;
static VkSurfaceKHR lx_surf_out;
static int lx_surf_req, lx_surf_done, lx_surf_ok;
static pthread_cond_t lx_surf_cv = PTHREAD_COND_INITIALIZER;
#endif
static void lx_ready(void) { pthread_mutex_lock(&lx_rdy_mx); lx_rdy = 1; pthread_cond_broadcast(&lx_rdy_cv); pthread_mutex_unlock(&lx_rdy_mx); }
static void *lx_window_thread(void *arg) {
    (void)arg;
    int pos = !strcmp(rt_setting("input", "switch_layout", "label"), "position");
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, pos ? "0" : "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_MODE_WARP, "0");
    SDL_SetHint("SDL_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR", "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0) {
        fprintf(stderr, "[window] SDL_Init failed: %s\n", SDL_GetError()); lx_ready(); return NULL; }
    lx_ev_kbm = SDL_RegisterEvents(2); if (lx_ev_kbm != (Uint32)-1) lx_ev_warp = lx_ev_kbm + 1;
    Uint32 fl = SDL_WINDOW_VULKAN | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | (win_borderless ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    int init_w = win_w, init_h = win_h;
    if (!win_borderless) {
        SDL_Rect ub;
        if (SDL_GetDisplayUsableBounds(0, &ub) == 0 && ub.w > 320 && ub.h > 200) {
            int max_w = ub.w - 32, max_h = ub.h - 48;
            if (init_w > max_w || init_h > max_h) {
                double k = (double)max_w / init_w < (double)max_h / init_h ? (double)max_w / init_w : (double)max_h / init_h;
                init_w = ((int)(init_w * k)) & ~1;
                init_h = ((int)(init_h * k)) & ~1;
                fprintf(stderr, "[window] fitting %dx%d into display usable bounds %dx%d -> %dx%d\n", win_w, win_h, ub.w, ub.h, init_w, init_h);
            }
        }
    }
    SDL_Window *w = SDL_CreateWindow("Warzone Mobile (recompiled)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, init_w, init_h, fl);
    if (!w) { fprintf(stderr, "[window] SDL_CreateWindow failed: %s\n", SDL_GetError()); lx_ready(); return NULL; }
    /* SDL starts with text input on, which hands letter keys to the input method (a Pinyin IME swallows W A S D).
     * Typed characters are made from the key codes (lx_key_char), so no text events are needed. */
    SDL_StopTextInput();
    SDL_SetWindowMinimumSize(w, 640, 360);
    { int dw = 0, dh = 0, lw = 0, lh = 0;
      SDL_GetWindowSize(w, &lw, &lh);
      SDL_Vulkan_GetDrawableSize(w, &dw, &dh);
      if (dw > 0 && dh > 0) {
          float dpi = (lw > 0) ? ((float)dw / (float)lw) : 1.0f;
          fprintf(stderr, "[window] HiDPI logical %dx%d -> drawable %dx%d (scale %.2fx, requested %dx%d)\n", lw, lh, dw, dh, dpi, win_w, win_h);
          win_w = dw; win_h = dh;
      } }
    fprintf(stderr, "[window] SDL %d.%d.%d, video driver %s\n", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_PATCHLEVEL, SDL_GetCurrentVideoDriver() ? SDL_GetCurrentVideoDriver() : "?");
    lx_win = w; win_hwnd = w;
    { int dw = 0, dh = 0; SDL_Vulkan_GetDrawableSize(w, &dw, &dh); if (dw > 0 && dh > 0) { cl_w = dw; cl_h = dh; } }
    lx_ready();
    uint32_t last_tick = SDL_GetTicks();
    for (;;) {
#ifdef __APPLE__
        if (__atomic_load_n(&lx_mac_quit, __ATOMIC_ACQUIRE)) break;
        if (__atomic_load_n(&lx_surf_req, __ATOMIC_ACQUIRE)) {
            pthread_mutex_lock(&lx_rdy_mx);
            if (lx_surf_req) {
                VkSurfaceKHR s = 0;
                int ok = (lx_win && SDL_Vulkan_CreateSurface(lx_win, (VkInstance)lx_surf_inst, &s)) ? 1 : 0;
                if (!ok) fprintf(stderr, "[vk] SDL_Vulkan_CreateSurface (main thread) failed: %s\n", SDL_GetError());
                lx_surf_out = s;
                lx_surf_ok = ok;
                lx_surf_req = 0;
                lx_surf_done = 1;
                pthread_cond_broadcast(&lx_surf_cv);
            }
            pthread_mutex_unlock(&lx_rdy_mx);
        }
#endif
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 4)) { lx_event(&e); while (SDL_PollEvent(&e)) lx_event(&e); }
        lx_pads_snapshot();
        uint32_t t = SDL_GetTicks();
        if (t - last_tick >= 250) { last_tick = t; if (kbm_want || kbm_cap) lx_kbm_update(); }
    }
    return NULL;
}
#ifdef __APPLE__
void rt_macos_window_main_loop(void) {
    pthread_mutex_lock(&lx_rdy_mx);
    while (!lx_mac_req && !lx_mac_quit) pthread_cond_wait(&lx_mac_cv, &lx_rdy_mx);
    int run = lx_mac_req && !lx_mac_quit;
    pthread_mutex_unlock(&lx_rdy_mx);
    if (run) lx_window_thread(NULL);
}
void rt_macos_window_stop(void) {
    pthread_mutex_lock(&lx_rdy_mx);
    lx_mac_quit = 1;
    pthread_cond_broadcast(&lx_mac_cv);
    pthread_mutex_unlock(&lx_rdy_mx);
}
#endif
static void lx_window_open(void) {
#ifdef __APPLE__
    pthread_mutex_lock(&lx_rdy_mx);
    lx_mac_req = 1;
    pthread_cond_broadcast(&lx_mac_cv);
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 10;
    while (!lx_rdy) if (pthread_cond_timedwait(&lx_rdy_cv, &lx_rdy_mx, &ts) != 0) break;
    pthread_mutex_unlock(&lx_rdy_mx);
#else
    pthread_t th;
    if (pthread_create(&th, NULL, lx_window_thread, NULL) != 0) { fprintf(stderr, "[window] cannot start the window thread\n"); return; }
    pthread_detach(th);
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 10;
    pthread_mutex_lock(&lx_rdy_mx); while (!lx_rdy) if (pthread_cond_timedwait(&lx_rdy_cv, &lx_rdy_mx, &ts) != 0) break; pthread_mutex_unlock(&lx_rdy_mx);
#endif
}
/* borderless: the size of the desktop (SDL is started just for the question; the window thread starts it for good) */
static void lx_display_config(const char *mode, int *sw, int *sh) {
    if (strcmp(mode, "borderless")) return;
    win_borderless = 1;
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) == 0) {
        SDL_DisplayMode dm; if (SDL_GetDesktopDisplayMode(0, &dm) == 0 && dm.w > 0) { *sw = dm.w; *sh = dm.h; }
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
}
/* Vulkan (shims_vulkan.c): the instance extensions this window needs and its surface */
int rt_window_vk_instance_exts(const char **names, int max) {
    unsigned n = (unsigned)max;
    if (!lx_win || !SDL_Vulkan_GetInstanceExtensions(lx_win, &n, names)) return 0;
    return (int)n;
}
int rt_window_vk_surface(void *instance, uint64_t *surface) {
    if (!lx_win) { fprintf(stderr, "[vk] no window for a surface\n"); return 0; }
#ifdef __APPLE__
    /* On macOS, SDL_Vulkan_CreateSurface attaches an NSView/CAMetalLayer to the NSWindow,
     * which AppKit requires on the main thread so WindowServer composites it properly. */
    pthread_mutex_lock(&lx_rdy_mx);
    lx_surf_inst = instance;
    lx_surf_out = 0;
    lx_surf_ok = 0;
    lx_surf_done = 0;
    __atomic_store_n(&lx_surf_req, 1, __ATOMIC_RELEASE);
    struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec += 10;
    while (!lx_surf_done) if (pthread_cond_timedwait(&lx_surf_cv, &lx_rdy_mx, &ts) != 0) break;
    int ok = lx_surf_ok;
    VkSurfaceKHR s = lx_surf_out;
    pthread_mutex_unlock(&lx_rdy_mx);
    if (!ok) return 0;
    *surface = (uint64_t)s;
    return 1;
#else
    VkSurfaceKHR s = 0;
    if (!SDL_Vulkan_CreateSurface(lx_win, (VkInstance)instance, &s)) { fprintf(stderr, "[vk] SDL_Vulkan_CreateSurface failed: %s\n", SDL_GetError()); return 0; }
    *surface = (uint64_t)s; return 1;
#endif
}
