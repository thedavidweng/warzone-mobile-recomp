/* main.c - entry point of the recompiled game.
 * Boot stages:
 *   1. map libgame image, apply relocations          (done)
 *   2. run static constructors (.init_array)          (done)
 *   3. JNI_OnLoad with an emulated JavaVM             (done)
 *   4. play the Java side of the Activity: MainActivity setup, GameActivity.initializeNativeCode
 *      (starts the game's own main thread, android_main), then start/resume/surface/focus
 */
#include "rt.h"
#include "rt_dev.h"
#include "rt_input.h"
#include <signal.h>
#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <math.h>

uint64_t rt_load_image(const char *path, uint64_t *init_array, size_t *init_count, size_t init_max);

Ctx *rt_new_thread_ctx(void);

/* ---------------- stage 4 ---------------- */
extern uint64_t rt_jni_env;
uint64_t rt_find_native(const char *cls, const char *name);
const char *rt_find_native_sig(const char *cls, const char *name);
uint64_t rt_jni_new_string(const char *s);
uint64_t rt_jni_new_object(const char *cls);
void *rt_looper_prepare(void);
int rt_looper_pump(Ctx *c, int timeout_ms);
void *rt_native_window(void);
#ifdef WZM_TARGET_452
#define PKG "com.activision.callofduty.warzone"
#else
#define PKG "com.activision.callofduty.wzm310x"   /* package of this build (the Lab script uses the same paths) */
#endif
#define GA "com/google/androidgamesdk/GameActivity"
#define MA "com/activision/game/MainActivity"
static uint64_t g_activity;

/* call a registered Java native: x0 = JNIEnv*, x1 = this, then up to 6 integer args */
static int call_native(Ctx *c, const char *cls, const char *name, int n, const uint64_t *args, uint64_t *ret) {
    uint64_t fn = rt_find_native(cls, name);
    if (!fn) { fprintf(stderr, "[boot] %s.%s is not registered: skipped\n", cls, name); return 0; }
    fprintf(stderr, "[boot] -> %s.%s\n", strrchr(cls, '/') + 1, name);
    c->x[0] = rt_jni_env; c->x[1] = g_activity;
    for (int i = 0; i < n && i < 6; i++) c->x[2 + i] = args[i];
    c->x[30] = 0;
    rt_call(c, fn);
    if (ret) *ret = c->x[0];
    fprintf(stderr, "[boot] <- %s.%s returned 0x%llx\n", strrchr(cls, '/') + 1, name, (unsigned long long)c->x[0]);
    return 1;
}

/* WZM_DUMP_INDEX: read a shard_cache ENCRYPT_COMPRESS blob and decode it with the game's OWN decode
 * primitive (0x158b328: decrypt+decompress), then dump the plaintext so we can map code_reloadable -> its
 * shard. The game decodes shard/manifest.json the same way early in boot, so the cipher context is live. */
static void rt_dump_decoded(Ctx *c, const char *gpath, const char *outname) {
    extern const char *rt_host_path(const char *, char *, size_t);
    char hp[2048]; rt_host_path(gpath, hp, sizeof hp);
    FILE *f = fopen(hp, "rb");
    if (!f) { fprintf(stderr, "[idx] cannot open %s\n", hp); return; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 16) { fclose(f); fprintf(stderr, "[idx] %s too small (%ld)\n", outname, n); return; }
    unsigned char *host = (unsigned char *)malloc(n);
    if (!host || fread(host, 1, n, f) != (size_t)n) { fclose(f); free(host); return; }
    fclose(f);
    fprintf(stderr, "[idx] %s: %ld bytes tag='%.16s'\n", outname, n, (char *)host);
    unsigned char *gbuf = (unsigned char *)rt_galloc(n + 16, 16); memcpy(gbuf, host, n);
    uint64_t *slot = (uint64_t *)rt_galloc(16, 8); slot[0] = 0x1000000;
    /* The CDNi ENCRYPT_COMPRESS decode allocates its output via a function pointer at guest [0x6c19840]
     * (free at [0x6c19848]), registered only during CDNi init, which never runs in our port. Plug in the
     * game's malloc/free import PLT stubs (imp_malloc = rt_galloc, committed memory) so the decode can run. */
    /* GOT entries hold the recomp's resolved import thunk addresses (blr-callable), unlike the .plt stubs. */
    *(volatile uint64_t *)(uintptr_t)(rt_img_base + 0x6c19840) = *(volatile uint64_t *)(uintptr_t)(rt_img_base + 0x56787e0); /* malloc thunk */
    *(volatile uint64_t *)(uintptr_t)(rt_img_base + 0x6c19848) = *(volatile uint64_t *)(uintptr_t)(rt_img_base + 0x56787e8); /* free thunk */
    fprintf(stderr, "[idx] alloc thunk=%#llx free thunk=%#llx\n",
            (unsigned long long)*(volatile uint64_t *)(uintptr_t)(rt_img_base + 0x56787e0),
            (unsigned long long)*(volatile uint64_t *)(uintptr_t)(rt_img_base + 0x56787e8));
    uint64_t saved_sp = c->sp, saved_lr = c->x[30];
    c->x[0] = (uint64_t)(uintptr_t)(gbuf + 16);
    c->x[1] = (uint64_t)(n - 16);
    c->x[2] = (uint64_t)(uintptr_t)slot;
    c->x[30] = 0;
    rt_call(c, rt_img_base + 0x158b328);
    uint64_t rbuf = c->x[0], rlen = slot[0];
    c->sp = saved_sp; c->x[30] = saved_lr;
    fprintf(stderr, "[idx] %s decoded -> buf=%#llx len=%llu\n", outname,
            (unsigned long long)rbuf, (unsigned long long)rlen);
    if (rbuf && rlen && rlen < (1u << 28)) {
        char op[600]; snprintf(op, sizeof op, "%s.decoded", outname);
        FILE *o = fopen(op, "wb");
        if (o) { fwrite((void *)(uintptr_t)rbuf, 1, (size_t)rlen, o); fclose(o);
                 fprintf(stderr, "[idx] wrote %s (%llu bytes)\n", op, (unsigned long long)rlen); }
        fprintf(stderr, "[idx] %s head: ", outname);
        for (unsigned i = 0; i < 300 && i < rlen; i++) {
            int ch = ((unsigned char *)(uintptr_t)rbuf)[i];
            fputc((ch >= 32 && ch < 127) ? ch : '.', stderr);
        }
        fputc('\n', stderr);
    }
    free(host);
}
/* Known-answer test of the game's own OpenSSL SHA-1 / SHA-256 block functions (both the dispatcher, which picks
 * the Armv8 crypto-extension path from OPENSSL_armcap_P, and the crypto-extension code itself). Certificate lookup
 * uses SHA-1 name hashes, so a wrong digest here means TLS to the content CDN cannot verify. Message: "abc". */
void rt_crypto_selftest(Ctx *c) {
    extern void *rt_galloc(size_t, size_t);
    static const uint32_t h1[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    static const uint32_t e1[5] = { 0xa9993e36, 0x4706816a, 0xba3e2571, 0x7850c26c, 0x9cd0d89d };
    static const uint32_t h2[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    static const uint32_t e2[8] = { 0xba7816bf, 0x8f01cfea, 0x414140de, 0x5dae2223, 0xb00361a3, 0x96177a9c, 0xb410ff61, 0xf20015ad };
    static const struct { uint64_t off; int words; const char *name; } t[] = {
        { 0x4966c80, 5, "sha1_block_data_order" }, { 0x4967c80, 5, "sha1_block_armv8" },
        { 0x4968540, 8, "sha256_block_data_order" }, { 0x4969540, 8, "sha256_block_armv8" } };
    uint8_t *blk = rt_galloc(64, 16); uint32_t *st = rt_galloc(64, 16);
    uint64_t saved_sp = c->sp, saved_lr = c->x[30];
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        memset(blk, 0, 64); blk[0] = 'a'; blk[1] = 'b'; blk[2] = 'c'; blk[3] = 0x80; blk[63] = 24;   /* padded, length 24 bits */
        memcpy(st, t[i].words == 5 ? h1 : h2, t[i].words * 4);
        c->x[0] = (uint64_t)(uintptr_t)st; c->x[1] = (uint64_t)(uintptr_t)blk; c->x[2] = 1; c->x[30] = 0;
        rt_call(c, rt_img_base + t[i].off);
        c->sp = saved_sp; c->x[30] = saved_lr;
        int ok = !memcmp(st, t[i].words == 5 ? e1 : e2, t[i].words * 4);
        fprintf(stderr, "[selftest] %-24s %s", t[i].name, ok ? "ok\n" : "WRONG:");
        if (!ok) { for (int k = 0; k < t[i].words; k++) fprintf(stderr, " %08x", st[k]); fprintf(stderr, "\n"); }
    }
}

/* ", mem: private 1234 MB, commit 20/48 GB, threads 41" for the periodic status line */
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#ifdef __APPLE__
#include <mach/mach.h>
#endif
#endif
/* process CPU use since this consumer's last call (k = 0 [perf] line, 1 log status line), in % of one core (400% = four cores busy) */
double rt_cpu_percent(int k, int *ncores) {
#ifdef _WIN32
    static ULONGLONG last_cpu[3], last_wall[3];
    FILETIME cr, ex, kt, ut, now; GetProcessTimes(GetCurrentProcess(), &cr, &ex, &kt, &ut); GetSystemTimeAsFileTime(&now);
    ULONGLONG cpu = ((ULONGLONG)kt.dwHighDateTime << 32 | kt.dwLowDateTime) + ((ULONGLONG)ut.dwHighDateTime << 32 | ut.dwLowDateTime);
    ULONGLONG wall = (ULONGLONG)now.dwHighDateTime << 32 | now.dwLowDateTime;
    double pct = last_wall[k] && wall > last_wall[k] ? 100.0 * (double)(cpu - last_cpu[k]) / (double)(wall - last_wall[k]) : 0;
    last_cpu[k] = cpu; last_wall[k] = wall;
    SYSTEM_INFO si; GetSystemInfo(&si); if (ncores) *ncores = (int)si.dwNumberOfProcessors;
    return pct;
#else
    static double last_cpu[3], last_wall[3];
    struct rusage ru; struct timespec ts;
    getrusage(RUSAGE_SELF, &ru);
    clock_gettime(CLOCK_MONOTONIC, &ts);
    double cpu = (double)ru.ru_utime.tv_sec + ru.ru_utime.tv_usec * 1e-6 +
                 (double)ru.ru_stime.tv_sec + ru.ru_stime.tv_usec * 1e-6;
    double wall = (double)ts.tv_sec + ts.tv_nsec * 1e-9;
    int idx = (k >= 0 && k < 3) ? k : 0;
    double pct = (last_wall[idx] > 0 && wall > last_wall[idx]) ? 100.0 * (cpu - last_cpu[idx]) / (wall - last_wall[idx]) : 0.0;
    last_cpu[idx] = cpu; last_wall[idx] = wall;
    long nc = sysconf(_SC_NPROCESSORS_ONLN);
    if (ncores) *ncores = (nc > 0) ? (int)nc : 1;
    return pct;
#endif
}
/* Several controllers (a handheld's built-in one and a second one beside it): the game gets the one that is used. pad_other
 * says which one takes over from slot cur: another one was used for 0.15 s and cur was not. The wait is there because one
 * controller can show up twice, by a remapper or Steam: those two always act together. Empty slots are asked once a second
 * only, that call is slow. */
static int pad_used(uint16_t b, const float *ax) { return b || fabsf(ax[0]) > 0.5f || fabsf(ax[1]) > 0.5f || fabsf(ax[2]) > 0.5f || fabsf(ax[3]) > 0.5f || ax[4] > 0.5f || ax[5] > 0.5f; }
static int pad_other(int cur, int cur_used, double t) {
    static int there[4], cand = -1; static double look, since; int scan = t >= look; if (scan) look = t + 1.0; there[cur] = 1;
    int now = -1; uint16_t b; float ax[6];
    for (int s = 0; s < 4; s++) { if (s == cur || (!there[s] && !scan)) continue;
        there[s] = rt_pad_read(s, &b, ax); if (there[s] && now < 0 && pad_used(b, ax)) now = s; }
    if (cur_used || now < 0) { cand = -1; return -1; }
    if (now != cand) { cand = now; since = t; return -1; }
    if (t - since < 0.15) return -1;
    cand = -1; return now;
}
void rt_mem_numbers(double *priv_mb, double *ws_mb) {
    *priv_mb = *ws_mb = 0;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pm; memset(&pm, 0, sizeof pm); pm.cb = sizeof pm;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pm, sizeof pm)) { *priv_mb = pm.PrivateUsage / 1048576.0; *ws_mb = pm.WorkingSetSize / 1048576.0; }
#elif defined(__APPLE__)
    mach_task_basic_info_data_t info; mach_msg_type_number_t cnt = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &cnt) == KERN_SUCCESS) {
        *ws_mb = (double)info.resident_size / 1048576.0;
        *priv_mb = (double)info.resident_size_max / 1048576.0;
    }
#endif
}
void rt_mem_line(char *b, size_t n) {
    b[0] = 0;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pm; memset(&pm, 0, sizeof pm); pm.cb = sizeof pm;
    MEMORYSTATUSEX ms; memset(&ms, 0, sizeof ms); ms.dwLength = sizeof ms;
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pm, sizeof pm) && GlobalMemoryStatusEx(&ms))
        snprintf(b, n, " | mem: private %llu MB, working set %llu MB, system commit %.1f/%.1f GB",
                 (unsigned long long)(pm.PrivateUsage >> 20), (unsigned long long)(pm.WorkingSetSize >> 20),
                 (double)(ms.ullTotalPageFile - ms.ullAvailPageFile) / 1073741824.0, (double)ms.ullTotalPageFile / 1073741824.0);
#elif defined(__APPLE__)
    double priv = 0, ws = 0; rt_mem_numbers(&priv, &ws);
    if (ws > 0) snprintf(b, n, " | mem: rss %.0f MB (peak %.0f MB)", ws, priv);
#else
    (void)n;
#endif
}
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void pump(Ctx *c, int ms) {
    double end = now_s() + ms / 1000.0;
    do { rt_looper_pump(c, 10); } while (now_s() < end);
}
static void stage4(Ctx *c) {
    int run_s = getenv("WZM_RUN_SECONDS") ? atoi(getenv("WZM_RUN_SECONDS")) : 60;
    extern void rt_prepare_procfs(void); rt_prepare_procfs();
    rt_looper_prepare();                                   /* the Java main thread has a looper */
    { extern void rt_guest_mkdirs(const char *);            /* the app's data folders exist on a phone from install time */
      rt_guest_mkdirs("/data/user/0/" PKG "/files"); rt_guest_mkdirs("/data/user/0/" PKG "/cache");
      rt_guest_mkdirs("/storage/emulated/0/Android/data/" PKG "/files"); }
    g_activity = rt_jni_new_object(MA);
    /* MainActivity.onCreate, before super.onCreate */
    call_native(c, MA, "initializeJni", 0, NULL, NULL);
    call_native(c, MA, "nativeInitEventDispatcher", 0, NULL, NULL);
    { uint64_t a = rt_jni_new_string("en"); call_native(c, MA, "nativeSetSystemLanguage", 1, &a, NULL); }
    { uint64_t a = rt_jni_new_string("US"); call_native(c, MA, "nativeSetSystemCountry", 1, &a, NULL); }
    /* GameActivity.onCreate -> initializeNativeCode(internalDataDir, obbDir, externalDataDir, assetMgr, savedState, config) */
    uint64_t args[6] = {
        rt_jni_new_string("/data/user/0/" PKG "/files"),
        rt_jni_new_string("/storage/emulated/0/Android/obb/" PKG),
        rt_jni_new_string("/storage/emulated/0/Android/data/" PKG "/files"),
        rt_jni_new_object("android/content/res/AssetManager"),
        0,
        rt_jni_new_object("android/content/res/Configuration") };
    uint64_t handle = 0;
    if (!call_native(c, GA, "initializeNativeCode", 6, args, &handle) || !handle) {
        fprintf(stderr, "[boot] stage 4 stopped: initializeNativeCode gave no handle\n"); return;
    }
    fprintf(stderr, "[boot] stage 4: native activity created (handle 0x%llx); android_main should be running now\n", (unsigned long long)handle);
    pump(c, 200);
    call_native(c, GA, "onStartNative", 1, &handle, NULL);   pump(c, 100);
    call_native(c, GA, "onResumeNative", 1, &handle, NULL);  pump(c, 100);
    /* MainActivity's Java side reports these once its startup checks finish; android_main waits for the first one
     * (it spins until nativeBootstrapPermissionsResult stores 1 = granted / 2 = denied) */
    { uint64_t a = 1; call_native(c, MA, "nativeBootstrapPermissionsResult", 1, &a, NULL); }
    { uint64_t a = 1; call_native(c, MA, "nativePhoneCapabilitiesResult", 1, &a, NULL); }
    /* NetworkStateManager reports connectivity at startup. The CDNi content installer subscribes to this
     * network-state-change event and will not begin content work (fetch/reassemble code_reloadable and the
     * bootstrap zones) until it sees the network come up. On Android this is fired by Java during onResume;
     * our port stubs that, so deliver it here. WZM_NO_NETUP=1 disables for A/B testing. */
    if (!(getenv("WZM_NO_NETUP") && !strcmp(getenv("WZM_NO_NETUP"), "1")))
    { uint64_t a[4] = { 1, 1, 0, 0 }; call_native(c, "com/activision/game/NetworkStateManager", "nativeWifiStateChanged", 4, a, NULL); }
    /* the window first, so the game is told its real client size (a requested size that doesn't fit the screen is
     * shrunk by Windows; the game then laid out and mapped touches for a size it never got) */
    extern void rt_window_open(void); extern int rt_window_width(void), rt_window_height(void);
    extern void rt_native_window_size(int, int);
    rt_window_open();
    int W = rt_window_width(), H = rt_window_height();
    { uint64_t a[2] = { (uint64_t)W, (uint64_t)H }; call_native(c, MA, "nativeSetWindowSize", 2, a, NULL); }
    pump(c, 100);
    rt_native_window_size(W, H);
    uint64_t surface = rt_jni_new_object("android/view/Surface");
    { uint64_t a[2] = { handle, surface }; call_native(c, GA, "onSurfaceCreatedNative", 2, a, NULL); } pump(c, 100);
    { uint64_t a[5] = { handle, surface, 1 /* RGBA_8888 */, (uint64_t)W, (uint64_t)H }; call_native(c, GA, "onSurfaceChangedNative", 5, a, NULL); } pump(c, 100);
    { uint64_t a[2] = { handle, 1 }; call_native(c, GA, "onWindowFocusChangedNative", 2, a, NULL); }
    fprintf(stderr, "[boot] stage 4 complete: lifecycle delivered; running for %d s (WZM_RUN_SECONDS)\n", run_s);
    /* WZM_DUMP_INDEX=1: decode the content index (and two other shard-cache blobs) with the game's own decoder.
     * WZM_DUMP_INDEX=exit: only the content index, then quit - the launcher's content setup (tools/content_setup.py)
     * uses this to learn which shards and streamed files exist. */
    if (getenv("WZM_DUMP_INDEX") && (!strcmp(getenv("WZM_DUMP_INDEX"), "1") || !strcmp(getenv("WZM_DUMP_INDEX"), "exit"))) {
        int quit = !strcmp(getenv("WZM_DUMP_INDEX"), "exit");
        pump(c, 2500);   /* let the engine finish crypto init (it decodes manifest.json early) */
        rt_dump_decoded(c, "/storage/emulated/0/Android/data/" PKG "/files/shard_cache/abb52c86314bfe23h09d1370ab70f589d1682ec5", "abb52c86");
        if (quit) { fprintf(stderr, "[idx] content index decoded: exiting (WZM_DUMP_INDEX=exit)\n"); fflush(stderr); fflush(stdout); _exit(0); }
        rt_dump_decoded(c, "/storage/emulated/0/Android/data/" PKG "/files/shard_cache/d73d6e22ebd735e1fe674740ff4ce01211b26h85", "d73d6e22");
        rt_dump_decoded(c, "/storage/emulated/0/Android/data/" PKG "/files/shard_cache/015c5b1b7378a16dc36cg3ed51afe938ee8f7507", "015c5b1b");
    }
    else {   /* [cdnagg] the list of content packages (cdn_agg.h) is normally written by the content setup */
        struct stat ist; char ip[2048]; extern const char *rt_host_path(const char *, char *, size_t);
        rt_host_path("/storage/emulated/0/Android/data/" PKG "/files/shard_cache/abb52c86314bfe23h09d1370ab70f589d1682ec5", ip, sizeof ip);
        if (stat("abb52c86.decoded", &ist) != 0 && stat(ip, &ist) == 0) { pump(c, 2500); rt_dump_decoded(c, "/storage/emulated/0/Android/data/" PKG "/files/shard_cache/abb52c86314bfe23h09d1370ab70f589d1682ec5", "abb52c86"); }
    }
    double t0 = now_s(), next = t0 + 10;
    /* The Lab mod's start page (assets/bootstrap/index.html, shown in a WebView on Android) drives the pre-login
     * stage through JsBridge: one second after loading it posts "sysReady" and "passPreloginFence", then polls the
     * "tos" query interface and posts "closeWebView" once isCDNIFinished. No WebView runs here, so do the same posts
     * from native code (WZM_BOOTSTRAP=0 turns this off). */
    const char *bs_env = getenv("WZM_BOOTSTRAP"); int bootstrap = !(bs_env && !strcmp(bs_env, "0"));
    int bs_step = 0; double bs_next = t0 + 1.0;
    /* The mod's index.html only sends closeWebView after isCDNIFinished, which never completes in the
     * port, so the frontend stays on the connecting screen forever. The mod is a WIP whose page also has
     * a manual "Continue local startup" button that sends passPreloginFence+closeWebView. Simulate that
     * button: also post closeWebView, so the game proceeds to the main menu (WZM_CLOSE_WEBVIEW=0 disables). */
    int bs_close = !(getenv("WZM_CLOSE_WEBVIEW") && !strcmp(getenv("WZM_CLOSE_WEBVIEW"), "0"));
    /* mouse / keyboard -> touchscreen / keys: deliver queued window events (shims_window.c, rt_input.h) as
     * GameActivity.onTouchEventNative / onKeyDownNative / onKeyUpNative with synthetic MotionEvent / KeyEvent (jni.c) */
    uint64_t touch_fn = rt_find_native(GA, "onTouchEventNative");
    const char *touch_sig = rt_find_native_sig(GA, "onTouchEventNative");
    int touch_v2 = (touch_sig && strstr(touch_sig, "MotionEvent;IIIII") != NULL);
    if (touch_v2) fprintf(stderr, "[touch] GameActivity v2 onTouchEventNative ABI detected (%s)\n", touch_sig);
    uint64_t keydn_fn = rt_find_native(GA, "onKeyDownNative"), keyup_fn = rt_find_native(GA, "onKeyUpNative");
    uint64_t motion_ev = rt_jni_new_object("android/view/MotionEvent"), key_ev = rt_jni_new_object("android/view/KeyEvent");
    if (!touch_fn) fprintf(stderr, "[touch] GameActivity.onTouchEventNative is not registered: mouse input disabled\n");
    else fprintf(stderr, "[touch] left mouse button = finger 0, right button = finger 1, wheel = swipe\n");
    if (keydn_fn && keyup_fn) fprintf(stderr, "[key] keyboard -> Android key events (Esc = BACK)\n");
    /* Helper macro to invoke GameActivity.onTouchEventNative for both v1 (2 Java args) and v2 (17 Java args). */
    #define CALL_TOUCH_NATIVE(nptrs_, dev_, src_, act_, ev_ms_, dn_ms_, abtn_, btns_) do { \
        c->x[0] = rt_jni_env; c->x[1] = g_activity; c->x[2] = handle; c->x[3] = motion_ev; c->x[30] = 0; \
        if (touch_v2) { \
            uint64_t sv_sp_ = c->sp; \
            c->sp = (sv_sp_ - 0x60) & ~15ull; \
            c->x[4] = (uint64_t)(uint32_t)(nptrs_); \
            c->x[5] = 0; /* historySize */ \
            c->x[6] = (uint64_t)(uint32_t)(dev_); \
            c->x[7] = (uint64_t)(uint32_t)(src_); \
            c->v[0] = vS(1.0f); c->v[1] = vS(1.0f); \
            st64(c->sp + 0x00, (uint64_t)(uint32_t)(act_)); \
            st64(c->sp + 0x08, (uint64_t)((int64_t)(ev_ms_) * 1000000ll)); \
            st64(c->sp + 0x10, (uint64_t)((int64_t)(dn_ms_) * 1000000ll)); \
            st64(c->sp + 0x18, 0); /* flags */ \
            st64(c->sp + 0x20, 0); /* metaState */ \
            st64(c->sp + 0x28, (uint64_t)(uint32_t)(abtn_)); \
            st64(c->sp + 0x30, (uint64_t)(uint32_t)(btns_)); \
            st64(c->sp + 0x38, 0); /* classification */ \
            st64(c->sp + 0x40, 0); /* edgeFlags */ \
            rt_call(c, touch_fn); \
            c->sp = sv_sp_; \
        } else { \
            rt_call(c, touch_fn); \
        } \
    } while (0)
    static int kbm_ready = 0; const int kbm_mouse_dev = 19, kbm_kbd_dev = 3;   /* keyboard + mouse announced (block below) */
    while (now_s() - t0 < run_s) {
        rt_looper_pump(c, 15);
        {
            /* Pointer table (Android keeps pointers ordered by index; ids are our finger numbers). A press must stay
             * down for a few frames -- the game samples input once per frame, so a press and release delivered back to
             * back (an instant click / key tap) would never be seen -- so a release waits until >= 80 ms after its press
             * was delivered (the queue waits behind it, keeping the order). */
            static int nptr = 0, pid[RT_MAX_PTR]; static float px[RT_MAX_PTR], py[RT_MAX_PTR];
            static double fdown_at[8], kdown_at[512]; static int64_t gesture_down_ms;
            static long long fdown_frame[8], kdown_frame[512]; extern long long rt_vk_frames_total(void);
            static int have_held = 0; static RtInputEv held; static int ntl = 0, nkl = 0;
            for (;;) {
                struct timespec ts_; clock_gettime(CLOCK_MONOTONIC, &ts_); int64_t now_ms = (int64_t)ts_.tv_sec * 1000 + ts_.tv_nsec / 1000000;
                RtInputEv e;
                if (have_held) { e = held; have_held = 0; }
                else if (!rt_input_next(&e, now_ms)) break;
                int is_release = (e.type == RT_IN_TOUCH && (e.action == 1 || e.action == 3)) || (e.type == RT_IN_KEY && e.action == 1) || (e.type == RT_IN_MOUSE && e.action == 12);
                double since = e.type == RT_IN_TOUCH ? now_s() - fdown_at[e.id & 7] : now_s() - kdown_at[e.id & 511];
                long long frames = rt_vk_frames_total() - (e.type == RT_IN_TOUCH ? fdown_frame[e.id & 7] : kdown_frame[e.id & 511]);
                /* the press must be seen by the game: >= 80 ms AND >= 2 presented frames since it was delivered (at low
                 * frame rates 80 ms is less than one frame), but never held for more than a second */
                if (is_release && since < 1.0 && (since < 0.08 || frames < 2)) { held = e; have_held = 1; break; }     /* deliver on a later pass */
                if (e.type == RT_IN_KEY) {
                    if (!keydn_fn || !keyup_fn) continue;
                    if (e.action == 0 && !e.repeat) { kdown_at[e.id & 511] = now_s(); kdown_frame[e.id & 511] = rt_vk_frames_total(); rt_key.down_ms = now_ms; }
                    rt_key.action = e.action; rt_key.code = e.id; rt_key.uni = e.uni; rt_key.meta = e.meta; rt_key.scan = e.scan;
                    rt_key.repeat = e.repeat; rt_key.ev_ms = now_ms;
                    c->x[0] = rt_jni_env; c->x[1] = g_activity; c->x[2] = handle; c->x[3] = key_ev; c->x[30] = 0;
                    rt_call(c, e.action == 0 ? keydn_fn : keyup_fn);
                    if (nkl < 40 && !e.repeat) { nkl++; fprintf(stderr, "[key] %s keycode %d -> handled %d\n", e.action == 0 ? "down" : "up", e.id, (int)(c->x[0] & 1)); }
                    continue;
                }
                if (e.type == RT_IN_MOUSE) {                             /* captured mouse: button / wheel as a mouse event */
                    /* off by default: the game does nothing with mouse events in a match, but each one switches its HUD
                     * to the touch layout (and the next controller input back). The buttons reach the game through the
                     * virtual controller. [input] mouse_events=1 sends them anyway (tests). */
                    static int mouse_ev = -1; if (mouse_ev < 0) { extern const char *rt_setting(const char *, const char *, const char *); mouse_ev = atoi(rt_setting("input", "mouse_events", "0")) != 0; }
                    if (!touch_fn || !kbm_ready || !mouse_ev) continue;
                    if (e.action == 11) { kdown_at[e.id & 511] = now_s(); kdown_frame[e.id & 511] = rt_vk_frames_total(); rt_mouse.down_ms = now_ms; }
                    rt_mouse.action = e.action; rt_mouse.abtn = e.action == 8 ? 0 : e.scan; rt_mouse.buttons = e.meta;
                    rt_mouse.vs = e.action == 8 ? (float)e.repeat : 0.0f; rt_mouse.hs = 0; rt_mouse.ev_ms = now_ms; rt_mouse.dev = kbm_mouse_dev; rt_mouse.active = 1;
                    CALL_TOUCH_NATIVE(1, kbm_mouse_dev, 0x2002, rt_mouse.action, rt_mouse.ev_ms, rt_mouse.down_ms, rt_mouse.abtn, rt_mouse.buttons);
                    rt_mouse.active = 0; rt_mouse.vs = 0;
                    if (ntl < 40) { ntl++; fprintf(stderr, "[kbm] mouse %s %d (buttons %#x) -> handled %d\n", e.action == 11 ? "press" : e.action == 12 ? "release" : "wheel",
                        e.action == 8 ? e.repeat : e.scan, e.meta, (int)(c->x[0] & 1)); }
                    continue;
                }
                if (!touch_fn) continue;
                { extern void rt_vk_touch_scale(float *, float *); float sx, sy; rt_vk_touch_scale(&sx, &sy); e.x *= sx; e.y *= sy; }   /* window -> render pixels */
                int idx = -1; for (int i = 0; i < nptr; i++) if (pid[i] == e.id) idx = i;
                int act;
                if (e.action == 0) {                                     /* finger down */
                    if (idx >= 0 || nptr >= RT_MAX_PTR) continue;
                    idx = nptr; while (idx > 0 && pid[idx - 1] > e.id) { pid[idx] = pid[idx - 1]; px[idx] = px[idx - 1]; py[idx] = py[idx - 1]; idx--; }
                    pid[idx] = e.id; px[idx] = e.x; py[idx] = e.y; nptr++;
                    act = nptr == 1 ? 0 : 5;                             /* ACTION_DOWN / ACTION_POINTER_DOWN */
                    fdown_at[e.id & 7] = now_s(); fdown_frame[e.id & 7] = rt_vk_frames_total(); if (nptr == 1) gesture_down_ms = now_ms;
                } else if (e.action == 2) {                              /* move */
                    if (idx < 0) continue; px[idx] = e.x; py[idx] = e.y; act = 2; idx = 0;
                } else {                                                 /* up / cancel */
                    if (idx < 0) continue; px[idx] = e.x; py[idx] = e.y;
                    act = e.action == 3 && (nptr == 1 || e.id != 2) ? 3 : nptr == 1 ? 1 : 6;   /* ACTION_CANCEL (of every finger: not for the wheel's, 2) / ACTION_UP / ACTION_POINTER_UP */
                    if (act == 3) idx = 0;
                }
                rt_touch.action = act; rt_touch.idx = idx; rt_touch.nptr = nptr;
                for (int i = 0; i < nptr; i++) { rt_touch.ids[i] = pid[i]; rt_touch.xs[i] = px[i]; rt_touch.ys[i] = py[i]; }
                rt_touch.down_ms = gesture_down_ms; rt_touch.ev_ms = now_ms;
                CALL_TOUCH_NATIVE(nptr, 1, 0x1002, (idx << 8) | act, now_ms, gesture_down_ms, 0, 0);
                if (ntl < 40 && act != 2) { ntl++; static const char *const an[] = { "down", "up", "move", "cancel", "?", "pointer-down", "pointer-up" };
                    fprintf(stderr, "[touch] %s finger %d at %.0f,%.0f (%d down) -> handled %d\n", an[act], e.id, e.x, e.y, nptr, (int)(c->x[0] & 1)); }
                if (act == 3) nptr = 0;
                else if (act == 1 || act == 6) { for (int i = idx; i + 1 < nptr; i++) { pid[i] = pid[i + 1]; px[i] = px[i + 1]; py[i] = py[i + 1]; } nptr--; }
            }
        }
        {   /* Gamepad (XInput) -> the game's controller library (Paddleboat, class GameControllerManager): announce an
             * Android Xbox controller with onControllerConnected, then send its buttons as gamepad key events and sticks,
             * triggers and d-pad as joystick motion events through GameActivity, as an Android phone does.
             * [input] controller=0 turns this off. */
            static int pad_on = -1, slot = -1, nlog = 0; static double next_scan, bdown_at[16]; static long long bdown_frame[16];
            static uint16_t sent; static float sent_ax[RT_PAD_AXES]; static uint64_t f_conn, f_disc;
            extern long long rt_vk_frames_total(void); extern const char *rt_setting(const char *, const char *, const char *);
            extern uint64_t rt_jni_new_array(const char *, const void *, size_t, size_t);
            const int dev = 17;
            if (pad_on < 0) pad_on = atoi(rt_setting("input", "controller", "1"));
            if (pad_on && !f_conn && now_s() >= next_scan) {   /* the library registers its natives some seconds into the boot */
                f_conn = rt_find_native("?", "onControllerConnected"); f_disc = rt_find_native("?", "onControllerDisconnected");
                if (f_conn) fprintf(stderr, "[pad] controller library ready\n"); else next_scan = now_s() + 1.0; }
            static const struct { uint16_t xb; int key; } BM[] = { { 0x1000, 96 }, { 0x2000, 97 }, { 0x4000, 99 }, { 0x8000, 100 },     /* A B X Y */
                { 0x0100, 102 }, { 0x0200, 103 }, { 0x0040, 106 }, { 0x0080, 107 }, { 0x0010, 108 }, { 0x0020, 109 } };       /* L1 R1 L3 R3 START SELECT */
            if (pad_on && f_conn && touch_fn && keydn_fn && keyup_fn) {
                uint16_t b = 0; float ax[6] = { 0 }; int ok = 0;
                if (slot == 4 && now_s() >= next_scan) {                 /* a real controller showed up: it takes over */
                    next_scan = now_s() + 1.0; uint16_t b2; float a2[6];
                    static const int real[] = { 0, 1, 2, 3, 5 };
                    for (int k2 = 0; k2 < 5; k2++) if (rt_pad_read(real[k2], &b2, a2)) { slot = real[k2]; fprintf(stderr, "[pad] %s takes over from keyboard + mouse\n", slot == 5 ? "Switch Pro Controller" : "XInput controller"); break; }
                }
                uint16_t kb_b = 0;    /* the keyboard's own buttons */
                uint16_t breal = 0;   /* the real controller's own buttons (View hold), without keyboard + mouse */
                if (slot >= 0) {
                    ok = rt_pad_read(slot, &b, ax);
                    if (ok && slot < 4) { int o = pad_other(slot, pad_used(b, ax), now_s());
                        if (o >= 0) { fprintf(stderr, "[pad] controller %d is used now (was %d)\n", o, slot); fflush(stderr); slot = o; ok = rt_pad_read(slot, &b, ax); } }
                    breal = b;
                    if (ok && slot != 4) { extern void rt_pad_real_activity(void);   /* the real pad was used: prompts show its buttons again */
                        if (breal || fabsf(ax[0]) > 0.3f || fabsf(ax[1]) > 0.3f || fabsf(ax[2]) > 0.3f || fabsf(ax[3]) > 0.3f || ax[4] > 0.3f || ax[5] > 0.3f) rt_pad_real_activity(); }
                    /* keyboard + mouse and a real controller (the Ally's built-in one, a Switch Pro, ...) act as ONE controller:
                     * the game only ever sees the controller, so its HUD stays the controller HUD and neither input is lost */
                    if (ok && slot != 4) { uint16_t kb = 0; float ka[6] = { 0 };
                        if (rt_pad_read(4, &kb, ka)) { b |= kb; kb_b = kb; for (int a2 = 0; a2 < 6; a2++) if (fabsf(ka[a2]) > fabsf(ax[a2])) ax[a2] = ka[a2]; } }
                    if (!ok) { fprintf(stderr, "[pad] controller %d disconnected\n", slot);
                        if (f_disc) { c->x[0] = rt_jni_env; c->x[1] = g_activity; c->x[2] = (uint64_t)dev; c->x[30] = 0; rt_call(c, f_disc); }
                        slot = -1; sent = 0; memset(sent_ax, 0, sizeof sent_ax); next_scan = now_s() + 1.0; }
                } else if (now_s() >= next_scan) {
                    next_scan = now_s() + 1.0;
                    static const int order[] = { 0, 1, 2, 3, 5, 4 };   /* XInput pads, Switch Pro (5), then keyboard + mouse (4) */
                    for (int k2 = 0; k2 < 6 && !ok; k2++) if (rt_pad_read(order[k2], &b, ax)) { ok = 1; slot = order[k2]; }
                    if (ok) {
                        /* Paddleboat's GameControllerDeviceInfo: { deviceId, vendorId, productId, axis bits 0-31, axis bits 32-63,
                         * controller number, flags } and min / max / flat / fuzz for 48 axes. Xbox Wireless Controller over
                         * Bluetooth as Android reports it: X Y Z RZ HAT_X HAT_Y LTRIGGER RTRIGGER GAS BRAKE. */
                        static const int axes_used[] = { 0, 1, 11, 14, 15, 16, 17, 18, 22, 23 };
                        int32_t info[7] = { dev, 0x045e, 0x0b13, 0, 0, 1, 0 }; float mn[48] = { 0 }, mx[48] = { 0 }, fl[48] = { 0 }, fz[48] = { 0 };
                        for (unsigned i = 0; i < sizeof axes_used / sizeof axes_used[0]; i++) { int a = axes_used[i]; info[3] |= 1 << a;
                            int trig = a == 17 || a == 18 || a == 22 || a == 23; mn[a] = trig ? 0.0f : -1.0f; mx[a] = 1.0f; fz[a] = 0.0f; fl[a] = 0.0f; }
                        c->x[0] = rt_jni_env; c->x[1] = g_activity;
                        c->x[2] = rt_jni_new_array("[I", info, 4, 7); c->x[3] = rt_jni_new_array("[F", mn, 4, 48); c->x[4] = rt_jni_new_array("[F", mx, 4, 48);
                        c->x[5] = rt_jni_new_array("[F", fl, 4, 48); c->x[6] = rt_jni_new_array("[F", fz, 4, 48); c->x[30] = 0;
                        rt_call(c, f_conn);
                        fprintf(stderr, "[pad] %s %d connected: announced to the game as an Android Xbox Wireless Controller (device %d)\n", slot == 4 ? "keyboard + mouse as controller, slot" : slot == 5 ? "Switch Pro Controller, slot" : "XInput controller", slot, dev); fflush(stderr);
                        sent = 0; memset(sent_ax, 0, sizeof sent_ax);
                    }
                }
                if (ok) {
                    struct timespec ts_; clock_gettime(CLOCK_MONOTONIC, &ts_); int64_t now_ms = (int64_t)ts_.tv_sec * 1000 + ts_.tv_nsec / 1000000;
                    /* menus: the controller drives a pointer (rt_pad_cursor); in a match it is the game's controller.
                     * Holding View (Back) for 0.6 s in a match switches the pointer on / off for in-match menus. */
                    extern int rt_in_frontend(void); extern void rt_pad_cursor(uint16_t, const float *, double);
                    static double last_t, view_since; static int forced, view_used, last_mode = -1;
                    double tnow = now_s(), dt = last_t ? tnow - last_t : 0; last_t = tnow;
                    int menu = rt_in_frontend();
                    if (breal & 0x20) { if (!view_since) { view_since = tnow; view_used = 0; } else if (!view_used && tnow - view_since > 0.6 && !menu && slot != 4) { forced = !forced; view_used = 1;
                                        fprintf(stderr, "[pad] pointer %s (View held)\n", forced ? "on" : "off"); } }
                    else view_since = 0;
                    if (menu) forced = 0;
                    extern int rt_pad_nav_match(void);
                    int cursor = menu || forced || rt_pad_nav_match();   /* (squad out: SPECTATE / MAIN MENU) */
                    if (cursor != last_mode) { extern void rt_pad_cursor_hide(void); if (!cursor) rt_pad_cursor_hide(); last_mode = cursor; fprintf(stderr, "[pad] %s\n", cursor ? "menu mode: controller moves the pointer (A tap, B back, right stick scroll)" : "match mode: controller goes to the game"); fflush(stderr); }
                    if (slot != 4) { extern uint16_t rt_pad_held(uint16_t, int); b &= (uint16_t)~(rt_pad_held(breal, cursor) & ~kb_b); }   /* still down from the page before */
                    { extern volatile long rt_dpad_down_seq; static uint16_t dpad_prev; if (!cursor && (b & 0x2) && !(dpad_prev & 0x2)) __atomic_add_fetch(&rt_dpad_down_seq, 1, __ATOMIC_SEQ_CST); dpad_prev = b; }   /* [survival] shop key */
                    if (cursor) { if (slot != 4) rt_pad_cursor(b, ax, dt); b = 0; memset(ax, 0, sizeof ax); }   /* release whatever the game still holds */
                    /* buttons: a press stays down for >= 2 presented frames / 60 ms, so a quick tap is still seen */
                    for (unsigned i = 0; i < sizeof BM / sizeof BM[0]; i++) {
                        int want = (b & BM[i].xb) != 0, was = (sent & BM[i].xb) != 0;
                        if (want == was) continue;
                        if (!want && now_s() - bdown_at[i] < 1.0 && (now_s() - bdown_at[i] < 0.06 || rt_vk_frames_total() - bdown_frame[i] < 2)) continue;
                        if (want) { bdown_at[i] = now_s(); bdown_frame[i] = rt_vk_frames_total(); rt_key.down_ms = now_ms; sent |= BM[i].xb; } else sent &= (uint16_t)~BM[i].xb;
                        rt_key.action = want ? 0 : 1; rt_key.code = BM[i].key; rt_key.uni = 0; rt_key.meta = 0; rt_key.scan = 0; rt_key.repeat = 0; rt_key.ev_ms = now_ms;
                        rt_key.src = 0x401; rt_key.dev = dev;                                            /* SOURCE_GAMEPAD | SOURCE_KEYBOARD */
                        c->x[0] = rt_jni_env; c->x[1] = g_activity; c->x[2] = handle; c->x[3] = key_ev; c->x[30] = 0;
                        rt_call(c, want ? keydn_fn : keyup_fn);
                        if (nlog < 40) { nlog++; fprintf(stderr, "[pad] button %s keycode %d -> handled %d\n", want ? "down" : "up", BM[i].key, (int)(c->x[0] & 1)); }
                        rt_key.src = 0; rt_key.dev = 0;
                    }
                    /* sticks, triggers, d-pad (hat) -> one joystick motion event when anything changed */
                    float na[RT_PAD_AXES]; memset(na, 0, sizeof na);
                    na[0] = ax[0]; na[1] = ax[1]; na[11] = ax[2]; na[14] = ax[3];
                    na[17] = na[23] = ax[4]; na[18] = na[22] = ax[5];
                    na[15] = (b & 0x8) ? 1.0f : (b & 0x4) ? -1.0f : 0.0f; na[16] = (b & 0x2) ? 1.0f : (b & 0x1) ? -1.0f : 0.0f;
                    int changed = 0; for (int a = 0; a < RT_PAD_AXES; a++) if (fabsf(na[a] - sent_ax[a]) > 0.003f) changed = 1;
                    if (changed) {
                        memcpy(sent_ax, na, sizeof na); memcpy(rt_pad.axis, na, sizeof na); rt_pad.dev = dev; rt_pad.ev_ms = now_ms; rt_pad.active = 1;
                        CALL_TOUCH_NATIVE(1, dev, 0x01000010, 2, now_ms, now_ms, 0, 0);
                        rt_pad.active = 0;
                        if (nlog < 40) { nlog++; fprintf(stderr, "[pad] axes L %.2f,%.2f R %.2f,%.2f T %.2f/%.2f hat %.0f,%.0f -> handled %d\n", na[0], na[1], na[11], na[14], na[17], na[18], na[15], na[16], (int)(c->x[0] & 1)); }
                    }
                }
            }
        }
        {   /* Keyboard + mouse: announce a physical keyboard (device 3, the device our key events report) and mouse
             * (device 19) to the controller library (Paddleboat onKeyboardConnected / onMouseConnected). In a match the
             * mouse is captured (shims_window.c) and its movement goes to the game as mouse motion events: an absolute
             * position that keeps adding the raw movement times [input] mouse_scale. Menus keep mouse = touch.
             * [input] keyboard_mouse=0 turns this off. */
            static int on = -1, nml = 0; static double next_k; static float scale = 1.0f;
            extern const char *rt_setting(const char *, const char *, const char *); extern int rt_in_frontend(void);
            if (on < 0) { on = atoi(rt_setting("input", "keyboard_mouse", "1")); scale = (float)atof(rt_setting("input", "mouse_scale", "1.0")); if (scale <= 0) scale = 1.0f; }
            if (on && !kbm_ready && touch_fn && now_s() >= next_k) {
                uint64_t f_kb = rt_find_native("?", "onKeyboardConnected"), f_ms = rt_find_native("?", "onMouseConnected");
                if (f_kb && f_ms) {
                    c->x[0] = rt_jni_env; c->x[1] = g_activity; c->x[2] = (uint64_t)kbm_kbd_dev; c->x[30] = 0; rt_call(c, f_kb);
                    c->x[0] = rt_jni_env; c->x[1] = g_activity; c->x[2] = (uint64_t)kbm_mouse_dev; c->x[30] = 0; rt_call(c, f_ms);
                    extern int rt_window_width(void), rt_window_height(void);
                    rt_mouse.x = rt_window_width() / 2.0f; rt_mouse.y = rt_window_height() / 2.0f; kbm_ready = 1;
                    fprintf(stderr, "[kbm] keyboard (device %d) and mouse (device %d) announced to the game\n", kbm_kbd_dev, kbm_mouse_dev); fflush(stderr);
                } else next_k = now_s() + 1.0;
            }
            if (kbm_ready) {
                rt_kbm_capture(!rt_in_frontend());
                float dx, dy; rt_mouse_deltas(&dx, &dy);
                static int mouse_ev = -1; if (mouse_ev < 0) mouse_ev = atoi(rt_setting("input", "mouse_events", "0")) != 0;
                if (mouse_ev && rt_kbm_captured() && (dx != 0 || dy != 0)) {
                    struct timespec ts_; clock_gettime(CLOCK_MONOTONIC, &ts_); int64_t now_ms = (int64_t)ts_.tv_sec * 1000 + ts_.tv_nsec / 1000000;
                    rt_mouse.x += dx * scale; rt_mouse.y += dy * scale;
                    rt_mouse.action = rt_mouse.buttons ? 2 : 7; rt_mouse.abtn = 0; rt_mouse.vs = rt_mouse.hs = 0;   /* ACTION_MOVE while a button is held, else HOVER_MOVE */
                    rt_mouse.ev_ms = now_ms; rt_mouse.dev = kbm_mouse_dev; rt_mouse.active = 1;
                    CALL_TOUCH_NATIVE(1, kbm_mouse_dev, 0x2002, rt_mouse.action, rt_mouse.ev_ms, rt_mouse.down_ms, rt_mouse.abtn, rt_mouse.buttons);
                    rt_mouse.active = 0;
                    if (nml < 20) { nml++; fprintf(stderr, "[kbm] mouse move %+.0f,%+.0f -> %.0f,%.0f -> handled %d\n", dx, dy, rt_mouse.x, rt_mouse.y, (int)(c->x[0] & 1)); }
                }
            }
        }
        if (bootstrap && bs_step < (bs_close ? 3 : 2) && now_s() >= bs_next) {
            static const char *const posts[3] = { "sysReady", "passPreloginFence", "closeWebView" };
            uint64_t a[2] = { rt_jni_new_string(posts[bs_step]), 0 };
            call_native(c, "com/activision/game/JsBridge", "nativePost", 2, a, NULL);
            bs_step++;
            fprintf(stderr, "[boot] bootstrap posted %s\n", posts[bs_step-1]);
            bs_next = now_s() + (bs_step == 2 ? 3.0 : 0.5);   /* wait a little before closeWebView so prelogin settles */
        }
        /* The mod's bootstrap WebView (assets/bootstrap/index.html) also polls the CDNi 'tos' query interface
         * every ~2 s via jsBridge.query('tos', <field>, cb). That polling is how the page tracks the content
         * install; our port only posts sysReady/passPreloginFence, so replicate the polling too (it may be what
         * drives the CDNi install forward). WZM_TOS_POLL=0 disables. */
        static double tos_next = 0; if (tos_next == 0) tos_next = t0 + 1.4;
        int tos_on = !(getenv("WZM_TOS_POLL") && !strcmp(getenv("WZM_TOS_POLL"), "0"));
        if (bootstrap && tos_on && bs_step >= 2 && now_s() >= tos_next) {
            static const char *const qf[] = { "isPreloginFencePassed", "isCDNIFinished", "CDNIStateEnum",
                "CDNIStateString", "GetTotalSizeToDownload", "GetDownloadedSizeInBytes" };
            for (unsigned i = 0; i < sizeof(qf)/sizeof(qf[0]); i++) {
                uint64_t a[3] = { rt_jni_new_string("tos"), rt_jni_new_string(qf[i]), rt_jni_new_string("labcb") };
                call_native(c, "com/activision/game/JsBridge", "nativeQuery", 3, a, NULL);
            }
            tos_next = now_s() + 2.0;
        }
#ifndef _WIN32   /* on Windows the live console owns these stats and prints its own [perf] line (console.c) */
        static double perf_next = 0;
        if (now_s() >= perf_next) {
            extern void rt_vk_frame_stats(int, double *, double *, double *, long long *); double fps, avg, mx; long long tot;
            rt_vk_frame_stats(0, &fps, &avg, &mx, &tot);
            int ncores; double cpu = rt_cpu_percent(0, &ncores);
            if (tot) fprintf(stderr, "[perf] %.1f fps (frame %.1f ms avg, %.0f ms worst) | %lld frames | CPU %.0f%% of %d00%%\n", fps, avg, mx, tot, cpu, ncores);
            perf_next = now_s() + 5.0;
        }
#endif
        if (now_s() >= next) {
            { char mem[200]; rt_mem_line(mem, sizeof mem);
              extern void rt_vk_frame_stats(int, double *, double *, double *, long long *); double fps, avg, mx; long long tot;
              rt_vk_frame_stats(1, &fps, &avg, &mx, &tot);
              int ncores; double cpu = rt_cpu_percent(1, &ncores);
              fprintf(stderr, "[boot] still running after %.0f s | %.1f fps (frame %.1f ms avg, %.0f ms worst, %lld frames) | CPU %.0f%% of %d00%%%s\n",
                      now_s() - t0, fps, avg, mx, tot, cpu, ncores, mem); }
            rt_target_boot_status();
            fflush(stderr);
            { extern void rt_net_report(void); rt_net_report(); }
            if ((int)(now_s() - t0 + 0.5) % 30 == 0) { extern void rt_io_report(void); rt_io_report(); extern void rt_sleep_report(void); rt_sleep_report(); extern void rt_vk_report(void); rt_vk_report();
                extern void rt_pcache_report(char *, size_t); char pc[400]; rt_pcache_report(pc, sizeof pc); fprintf(stderr, "[pcache] %s\n", pc); }
            if ((int)(now_s() - t0 + 0.5) % 60 == 0) { extern void rt_bg_minute(void); rt_bg_minute(); }   /* cache save + PGO flush on their own thread: this loop delivers input
            /* thread dump + 1 s sampling profile (blocks this loop, i.e. input and the looper, for a second): WZM_PROFILE=1 */
            static int prof = -1; if (prof < 0) { const char *e = getenv("WZM_PROFILE"); prof = WZM_DEV && e && *e && strcmp(e, "0"); }
            if (prof && (int)(now_s() - t0 + 0.5) % 30 == 10) { extern void rt_bg_profile(void); rt_bg_profile(); }   /* at 10 s, 40 s, 70 s, ... (own thread: it used to stop input for ~1 s) */
            next += 10;
        }
    }
    fprintf(stderr, "[boot] time limit reached\n");
    { extern void rt_pgo_flush(const char *); rt_pgo_flush("time limit"); }
    rt_dump_threads();
    fflush(NULL);
    _Exit(0);
}

#ifndef _WIN32   /* Linux: the Win32 names the code below uses */
#include "linux_compat.h"
#include <pthread.h>
typedef int32_t LONG;
typedef pthread_mutex_t CRITICAL_SECTION;
#define InitializeCriticalSection(c) pthread_mutex_init((c), NULL)
#define EnterCriticalSection(c) pthread_mutex_lock(c)
#define LeaveCriticalSection(c) pthread_mutex_unlock(c)
#define DeleteFileA(p) unlink(p)
#endif
/* Remote quit: a file named wzm_quit.flag next to wzm.exe ends the process within half a second (own thread, so it
 * also works while the game is hung). Used by tooling that cannot reach the window. The flag is removed first. */
/* Dvar registry dump: a file wzm_dvardump.flag (its first line = a tag, e.g. "vq0") makes the game write every dvar to
 * dvars_<tag>.txt: "<hash> <type> <flags> <0x80 raw bytes of the struct>". The registry is the hash table Dvar_FindVar
 * (0x1437964) walks: 0x36fc buckets at img+0x626ccd8, nodes chained at +8, name hash at +0, type byte at +0x15, current
 * value at +0x28. For finding what the graphics presets change (diff two dumps). */
static void dvar_dump(void) {
    extern uint64_t rt_img_base;
    char tag[64] = "dump"; FILE *t = fopen("wzm_dvardump.flag", "rb");
    if (t) { if (fgets(tag, sizeof tag, t)) { char *e = tag + strlen(tag); while (e > tag && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0; } fclose(t); }
    DeleteFileA("wzm_dvardump.flag");
    for (char *q = tag; *q; q++) if (!((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9') || *q == '_' || *q == '-')) *q = '_';
    if (!tag[0]) strcpy(tag, "dump");
    char name[100]; snprintf(name, sizeof name, "dvars_%s.txt", tag);
    FILE *f = fopen(name, "wb"); if (!f) return;
    const uint64_t *buckets = (const uint64_t *)(uintptr_t)(rt_img_base + 0x626ccd8);
    int n = 0;
    for (int b = 0; b < 0x36fc; b++) {
        uint64_t p = buckets[b]; int guard = 0;
        while (p && guard++ < 1000) {
            if (IsBadReadPtr((void *)(uintptr_t)p, 0x80)) break;
            const uint8_t *d = (const uint8_t *)(uintptr_t)p;
            fprintf(f, "%016llx %u %08x ", (unsigned long long)*(const uint64_t *)d, d[0x15], *(const uint32_t *)(d + 0x10));
            for (int i = 0; i < 0x80; i++) fprintf(f, "%02x", d[i]);
            /* readable extras: enum value names (type 9: count +0x18, name array +0x20), string values (type 10: +0x28) */
            if (d[0x15] == 9) {
                uint32_t cnt = *(const uint32_t *)(d + 0x18); uint64_t names = *(const uint64_t *)(d + 0x20);
                if (cnt && cnt <= 64 && names && !IsBadReadPtr((void *)(uintptr_t)names, cnt * 8)) {
                    fputs(" enum=", f);
                    for (uint32_t k = 0; k < cnt; k++) {
                        uint64_t sp = ((const uint64_t *)(uintptr_t)names)[k];
                        if (!sp || IsBadReadPtr((void *)(uintptr_t)sp, 1)) { fputs(k ? ",?" : "?", f); continue; }
                        char nb[48]; int m = 0; const char *q = (const char *)(uintptr_t)sp;
                        while (m < 47 && !IsBadReadPtr((void *)(q + m), 1) && q[m] >= 0x20 && q[m] < 0x7f && q[m] != ',') { nb[m] = q[m]; m++; }
                        nb[m] = 0; fprintf(f, "%s%s", k ? "," : "", nb);
                    }
                }
            } else if (d[0x15] == 10) {
                uint64_t sp = *(const uint64_t *)(d + 0x28);
                if (sp && !IsBadReadPtr((void *)(uintptr_t)sp, 1)) {
                    char nb[128]; int m = 0; const char *q = (const char *)(uintptr_t)sp;
                    while (m < 127 && !IsBadReadPtr((void *)(q + m), 1) && q[m] >= 0x20 && q[m] < 0x7f) { nb[m] = q[m]; m++; }
                    nb[m] = 0; fprintf(f, " str=\"%s\"", nb);
                }
            }
            fputc('\n', f); n++;
            p = *(const uint64_t *)(d + 8);
        }
    }
    fclose(f);
    fprintf(stderr, "[dvar] %d dvars written to %s\n", n, name); fflush(stderr);
}
/* Direct dvar writes in the registry (hash table at img+0x626ccd8, 0x36fc buckets, 0x58-byte nodes: +0 hash, +8 next,
 * +0x15 type, +0x28 current value, +0x38 latched value). Plain value types only: 0 bool, 1 float, 5 int, 9 enum.
 * The latched copy is written too when no change was pending, so values read at a restart agree. */
static uint8_t *dvar_node(uint64_t h) {
    extern uint64_t rt_img_base;
    if (!rt_img_base) return NULL;   /* quit_watch starts before the game image is mapped: a slow start (cold disk) crashed here */
    const uint64_t *buckets = (const uint64_t *)(uintptr_t)(rt_img_base + 0x626ccd8);
    for (int b = 0; b < 0x36fc; b++) {
        uint64_t p = buckets[b]; int guard = 0;
        while (p && guard++ < 1000) {
            if (IsBadReadPtr((void *)(uintptr_t)p, 0x58)) break;
            if (*(const uint64_t *)(uintptr_t)p == h) return (uint8_t *)(uintptr_t)p;
            p = *(const uint64_t *)(uintptr_t)(p + 8);
        }
    }
    return NULL;
}
/* returns 1 written, 0 already that value, -1 not registered (yet), -2 type not supported; msg gets "old -> new" */
static int dvar_write(uint8_t *d, const char *val, char *msg, size_t mn) {
    if (!d) { snprintf(msg, mn, "not registered"); return -1; }
    int ty = d[0x15]; char old[48] = "", now[48] = "";
    volatile uint32_t *cur = (volatile uint32_t *)(d + 0x28), *lat = (volatile uint32_t *)(d + 0x38);
    uint32_t before = *cur, nv;
    if (ty == 1) { float f = (float)atof(val), of; memcpy(&of, &before, 4); memcpy(&nv, &f, 4); snprintf(old, sizeof old, "%g", of); snprintf(now, sizeof now, "%g", f); }
    else if (ty == 0) { nv = atoi(val) ? 1 : 0; before &= 0xff; snprintf(old, sizeof old, "%u", before); snprintf(now, sizeof now, "%u", nv); }
    else if (ty == 5 || ty == 9) {
        nv = (uint32_t)atoi(val);
        if (ty == 9) { uint32_t cnt = *(const uint32_t *)(d + 0x18); if (nv >= cnt) { snprintf(msg, mn, "enum value %u out of range (0..%u)", nv, cnt ? cnt - 1 : 0); return -2; } }
        else { int32_t lo = *(const int32_t *)(d + 0x18), hi = *(const int32_t *)(d + 0x1c); if ((int32_t)nv < lo || (int32_t)nv > hi) { snprintf(msg, mn, "int %d out of range (%d..%d)", (int)nv, lo, hi); return -2; } }
        snprintf(old, sizeof old, "%d", (int)before); snprintf(now, sizeof now, "%d", (int)nv);
    }
    else { snprintf(msg, mn, "type %d not supported", ty); return -2; }
    if (before == nv) { snprintf(msg, mn, "type %d: already %s", ty, now); return 0; }
    if (ty == 0) { volatile uint8_t *c8 = (volatile uint8_t *)(d + 0x28), *l8 = (volatile uint8_t *)(d + 0x38); if (*l8 == *c8) *l8 = (uint8_t)nv; *c8 = (uint8_t)nv; }
    else { if (*lat == *cur) *lat = nv; *cur = nv; }
    snprintf(msg, mn, "type %d: %s -> %s", ty, old, now);
    return 1;
}
#if WZM_OLDMAPS
/* [oldmap] Umbra portal culling (r_umbra, enum, hash a4a924fe160f08c6) off while a converted older-version map is the
 * current map: their Umbra tomes come unchanged from 2.11.3 and cull wrongly in 3.10 (Luxury: from some spots and
 * view directions whole rooms / the map vanish, see-through). The GPU occlusion culling still runs. lab_offline.c sets
 * rt_oldmap_live at the map preload; the previous value comes back when a stock map is loaded. WZM_OLDMAP_UMBRA=1 keeps it. */
volatile int rt_oldmap_live;
static void oldmap_umbra(void) {
    static int forced, keep = -1; static char saved[16];
    if (keep < 0) { const char *e = getenv("WZM_OLDMAP_UMBRA"); keep = e && !strcmp(e, "1"); }
    if (keep) return;
    uint8_t *d = dvar_node(0xa4a924fe160f08c6ull); if (!d) return;
    char msg[128];
    if (rt_oldmap_live) {
        uint32_t cur = *(volatile uint32_t *)(d + 0x28);
        if (!forced) { snprintf(saved, sizeof saved, "%u", cur); forced = 1; }
        if (cur != 0 && dvar_write(d, "0", msg, sizeof msg) > 0) { fprintf(stderr, "[oldmap] Umbra portal culling off for the converted map (r_umbra %s)\n", msg); fflush(stderr); }
    } else if (forced) {
        forced = 0;
        if (dvar_write(d, saved, msg, sizeof msg) > 0) { fprintf(stderr, "[oldmap] Umbra portal culling restored (r_umbra %s)\n", msg); fflush(stderr); }
    }
}
#endif /* WZM_OLDMAPS */
/* development: wzm_dvarset.flag holds lines "<16-hex-digit hash> <value>"; results go to dvarset_out.txt */
static void dvar_set_file(void) {
    FILE *t = fopen("wzm_dvarset.flag", "rb"); if (!t) return;
    char line[256], out[8192]; size_t o = 0; out[0] = 0;
    while (fgets(line, sizeof line, t)) {
        unsigned long long h = 0; char val[64] = "", msg[128];
        if (sscanf(line, "%llx %63s", &h, val) != 2) continue;
        dvar_write(dvar_node(h), val, msg, sizeof msg);
        o += snprintf(out + o, sizeof out - o, "%016llx %s\n", h, msg); if (o >= sizeof out) o = sizeof out - 1;
    }
    fclose(t); DeleteFileA("wzm_dvarset.flag");
    FILE *f = fopen("dvarset_out.txt", "wb"); if (f) { fputs(out, f); fclose(f); }
    fprintf(stderr, "[dvar] dvarset: %s", out[0] ? out : "nothing\n"); fflush(stderr);
}
/* [dvars] in wzm_settings.ini: "<16-hex-digit hash>=<value>" lines (written by the launcher's engine-settings page).
 * Kept applied: checked every 0.5 s, because a match load or a preset change in the game's menu sets them again. */
static void dvar_overrides_locked(void);
static CRITICAL_SECTION dvar_ov_cs; static volatile LONG dvar_ov_init;
static void dvar_overrides(void) {
    if (InterlockedCompareExchange(&dvar_ov_init, 1, 0) == 0) { InitializeCriticalSection(&dvar_ov_cs); dvar_ov_init = 2; }
    while (dvar_ov_init != 2) Sleep(0);
    EnterCriticalSection(&dvar_ov_cs); dvar_overrides_locked(); LeaveCriticalSection(&dvar_ov_cs);
}
/* Called by engine hooks that are about to read settings the [dvars] overrides should already cover (rt.c: the shader
 * variant choice at boot), so the result does not depend on the 0.5 s timer. */
void rt_dvar_overrides_now(void) { dvar_overrides(); }
static void dvar_overrides_locked(void) {
    extern int rt_settings_entry(const char *, int, char *, size_t, char *, size_t); extern int rt_settings_gen(void);
    enum { MAXO = 64 };
    static struct { uint64_t h; char val[48]; uint8_t *node; int writes, bad; } ov[MAXO];
    static int nov, gen = -1;
    int g = rt_settings_gen();
    if (g != gen) {
        gen = g; nov = 0;
        char key[64], val[128];
        for (int i = 0; nov < MAXO && rt_settings_entry("dvars", i, key, sizeof key, val, sizeof val); i++) {
            char *end = NULL; unsigned long long h = strtoull(key, &end, 16);
            if (!h || !end || *end) continue;
            ov[nov].h = h; snprintf(ov[nov].val, sizeof ov[nov].val, "%s", val); ov[nov].node = NULL; ov[nov].writes = 0; ov[nov].bad = 0; nov++;
        }
        if (nov) { fprintf(stderr, "[dvar] %d engine setting override(s) in [dvars]\n", nov); fflush(stderr); }
    }
    for (int i = 0; i < nov; i++) {
        if (ov[i].bad) continue;
        if (!ov[i].node) ov[i].node = dvar_node(ov[i].h);
        if (!ov[i].node) continue;   /* not registered yet */
        char msg[128]; int r = dvar_write(ov[i].node, ov[i].val, msg, sizeof msg);
        if (r == -2) { ov[i].bad = 1; fprintf(stderr, "[dvar] override %016llx=%s ignored: %s\n", (unsigned long long)ov[i].h, ov[i].val, msg); fflush(stderr); }
        else if (r == 1 && ov[i].writes++ < 20) { fprintf(stderr, "[dvar] override %016llx applied (%s)\n", (unsigned long long)ov[i].h, msg); fflush(stderr); }
    }
}
volatile long rt_dpad_down_seq;   /* [survival] rising edges of D-PAD DOWN (controller or keyboard B) in a match; shims_window.c reports it to the Lua */
#if WZM_DEV && defined(_WIN32)
#include <tlhelp32.h>
/* development: wzm_watch.flag "<hex image offset or absolute address> <seconds>" - a hardware write breakpoint (DR1,
 * 4 bytes) on every thread; each distinct writer (host pc -> translated guest function) and its guest call stack go
 * to watch_out.txt. For finding the code that writes a game variable (the view angles for mouse aim). */
static volatile uint64_t w_addr; static volatile LONG w_n; static uint64_t w_pcs[48]; static volatile LONG w_npc;
static FILE *w_out;
static LONG WINAPI watch_veh(EXCEPTION_POINTERS *ep) {
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !(ep->ContextRecord->Dr6 & 2)) return EXCEPTION_CONTINUE_SEARCH;
    ep->ContextRecord->Dr6 &= ~(DWORD64)2;
    uint64_t pc = ep->ContextRecord->Rip; InterlockedIncrement(&w_n);
    LONG k = w_npc; for (LONG i = 0; i < k; i++) if (w_pcs[i] == pc) return EXCEPTION_CONTINUE_EXECUTION;
    if (k >= 48) return EXCEPTION_CONTINUE_EXECUTION;
    w_pcs[k] = pc; InterlockedIncrement(&w_npc);
    extern const char *rt_locate_pub(uint64_t);
    if (w_out) { float v = *(volatile float *)(uintptr_t)w_addr;
        fprintf(w_out, "writer #%ld: host %#llx = %s, value now %g\n", k, (unsigned long long)pc, rt_locate_pub(pc), v);
        void *fr[40]; USHORT nf = RtlCaptureStackBackTrace(0, 40, fr, NULL);
        for (USHORT i = 0; i < nf; i++) { const char *g = rt_locate_pub((uint64_t)(uintptr_t)fr[i]); fprintf(w_out, "    [%d] %s\n", i, g); }
        fflush(w_out); }
    return EXCEPTION_CONTINUE_EXECUTION;
}
static int w_rw;
static void watch_set_all(uint64_t addr) {
    DWORD me = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE sn = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0); THREADENTRY32 te; te.dwSize = sizeof te; int n = 0;
    if (sn == INVALID_HANDLE_VALUE) return;
    for (BOOL ok = Thread32First(sn, &te); ok; ok = Thread32Next(sn, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == me) continue;
        HANDLE t = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID); if (!t) continue;
        if (SuspendThread(t) != (DWORD)-1) {
            CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            if (GetThreadContext(t, &c)) {
                c.Dr1 = addr; c.Dr7 &= ~((DWORD64)0xf << 20) & ~((DWORD64)1 << 2);
                if (addr) c.Dr7 |= ((DWORD64)1 << 2) | ((DWORD64)(w_rw ? 3 : 1) << 20) | ((DWORD64)3 << 22);   /* L1, RW1 = write (or read/write), LEN1 = 4 bytes */
                c.ContextFlags = CONTEXT_DEBUG_REGISTERS; if (SetThreadContext(t, &c)) n++;
            }
            ResumeThread(t);
        }
        CloseHandle(t);
    }
    CloseHandle(sn);
    if (w_out) { fprintf(w_out, "%s on %d threads\n", addr ? "armed" : "cleared", n); fflush(w_out); }
}
static void watch_file(void) {
    FILE *t = fopen("wzm_watch.flag", "rb"); unsigned long long a = 0; int secs = 5; char mode[8] = "w"; int absolute = 0;
    if (t) { int ch = fgetc(t); if (ch == '@') absolute = 1; else ungetc(ch, t);   /* "@<hex>" = absolute address (heap) */
             if (fscanf(t, "%llx %d %7s", &a, &secs, mode) < 1) a = 0; fclose(t); }
    w_rw = mode[0] == 'r';
    DeleteFileA("wzm_watch.flag");
    if (!a) return;
    if (!absolute && a < rt_img_base) a += rt_img_base;
    static int veh; if (!veh) { veh = 1; AddVectoredExceptionHandler(1, watch_veh); }
    w_out = fopen("watch_out.txt", "ab"); if (!w_out) return;
    fprintf(w_out, "== watch %#llx (image +%#llx) for %d s\n", a, (unsigned long long)(a - rt_img_base), secs);
    w_npc = 0; w_n = 0; w_addr = a;
    watch_set_all(a); Sleep((DWORD)secs * 1000); watch_set_all(0);
    fprintf(w_out, "== %ld writes, %ld distinct writers\n", (long)w_n, (long)w_npc); fclose(w_out); w_out = NULL;
}
#endif
#if WZM_DEV && defined(_WIN32)
/* development: wzm_calib.flag - measure the game's right stick -> turn rate (needs [debug] fake_pad=1, in a match):
 * for each stick value the view is turned for 0.3 s and the rate of the rendered view angles is sampled every 1 ms.
 * Line "aim" in the flag: the left trigger is held (aiming). Output calib_out.txt. */
static void calib_file(void) {
    extern volatile int rt_calib_on; extern volatile float rt_calib_ax[2];
    char l[64] = ""; FILE *t = fopen("wzm_calib.flag", "rb"); if (t) { if (!fgets(l, sizeof l, t)) l[0] = 0; fclose(t); } DeleteFileA("wzm_calib.flag");
    FILE *o = fopen("calib_out.txt", "ab"); if (!o) return;
    volatile float *yaw = (volatile float *)(uintptr_t)(rt_img_base + 0xb820820), *pit = (volatile float *)(uintptr_t)(rt_img_base + 0xb82081c);
    fprintf(o, "== calibration %s\n", l);
    for (int axis = 0; axis < 2; axis++) {
        fprintf(o, "%s:", axis ? "pitch" : "yaw");
        for (int i = 1; i <= 20; i++) {
            float st = i / 20.0f, total = 0; int dir = (i & 1) ? 1 : -1;
            rt_calib_ax[0] = axis ? 0 : st * dir; rt_calib_ax[1] = axis ? st * dir : 0; rt_calib_on = 1;
            Sleep(axis ? 60 : 120);
            LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
            float prev = axis ? *pit : *yaw;
            for (int k = 0; k < (axis ? 120 : 250); k++) { Sleep(1); float v = axis ? *pit : *yaw; float d = v - prev; while (d > 180) d -= 360; while (d < -180) d += 360; total += d; prev = v;
                if (axis && fabsf(v) > 84.0f) break; }
            QueryPerformanceCounter(&b); double sec = (double)(b.QuadPart - a.QuadPart) / f.QuadPart;
            rt_calib_on = 1; rt_calib_ax[0] = rt_calib_ax[1] = 0; Sleep(80);
            fprintf(o, " %.0f", fabs(total / sec)); fflush(o);
            if (axis) { rt_calib_ax[1] = -st * dir; Sleep(60 + 120); rt_calib_ax[1] = 0; Sleep(60); }   /* back towards level */
        }
        fprintf(o, "\n");
    }
    rt_calib_on = 0; fclose(o);
}
#endif
/* [plates] Offline defaults for script dvars that only the online playlists set (2026-12-10). BR armor: the armor script
 * (scripts/cp_mp/armor.gsc) reads the plate count of the vest, script dvar 734001c752ad4a12, in several places with
 * DIFFERENT defaults: 3 for the respawn and the HUD (3 armor segments), 2 for the landing armor and the plate-insert limit.
 * Offline nobody registers it, so you land with 2 of 3 plates and can only insert plates up to 2. Registering it with 3
 * makes every read agree. The node is a copy of a script int dvar node (de39bef0e704c70b as the match scripts register it)
 * with the hash and values changed, linked at the head of its Dvar_FindVar bucket (0x36fc buckets at img+0x626ccd8, chain
 * at +8, values at +0x28 current / +0x38 latched / +0x48 reset). A playlist/script that registers it later finds this node.
 * [game] br_vest_plates (default 3; 0 = leave the dvar alone).
 * [noapache] 2026-12-12 (bug #0045 / #0056, DEV ERROR 1244 "veh_apache_plunder_mp"): the Plunder extraction sites
 * (helipads you use to call in an extraction helicopter; the player saw a "blue box") call in the Plunder Apache, a vehicle
 * no WZM map loads -> DEV ERROR 1244 ends the match. br_plunder.gsc (6aff3948cf4cca03) isplunderextractionenabled() also
 * needs script dvar 98ad200418c78f99 != 0 (default 1; read nowhere else). Registered offline with 0: the sites are hidden
 * and removed at match start; cash, buy stations and buybacks stay (they need br_plunder_enabled, d541be8ce632eac6).
 * [game] br_plunder_extract (default 0 = sites off; 1 = leave the dvar alone). */
static uint8_t *dvar_bucket_find(uint64_t h) {   /* Dvar_FindVar's own walk: only the hash's bucket */
    extern uint64_t rt_img_base;
    uint64_t p = ((const volatile uint64_t *)(uintptr_t)(rt_img_base + 0x626ccd8))[h % 0x36fc];
    for (int g = 0; p && g < 256; g++) {
        if (IsBadReadPtr((void *)(uintptr_t)p, 0x58)) return NULL;
        if (*(const volatile uint64_t *)(uintptr_t)p == h) return (uint8_t *)(uintptr_t)p;
        p = *(const volatile uint64_t *)(uintptr_t)(p + 8);
    }
    return NULL;
}
static void script_dvar_defaults(void) {
    extern uint64_t rt_img_base;
    enum { ND = 2, NODE = 0x58 };
    static const uint64_t hs[ND] = { 0x734001c752ad4a12ull, 0x98ad200418c78f99ull };
    static const char *const what[ND] = { "[plates] script dvar %016llx (vest plates) registered offline = %d\n",
                                          "[noapache] script dvar %016llx (Plunder extraction sites, the Apache) registered offline = %d: sites off\n" };
    static int val[ND] = { -1, -1 }, on[ND], done[ND];
    static uint8_t node[ND][NODE] __attribute__((aligned(16)));
    static int cfg = 0;
    if (!cfg) {
        extern const char *rt_setting(const char *, const char *, const char *);
        const char *e = getenv("WZM_BR_VEST_PLATES"); const char *v = e ? e : rt_setting("game", "br_vest_plates", "3");
        val[0] = v ? atoi(v) : 3; if (val[0] < 0 || val[0] > 10) val[0] = 3; on[0] = val[0] > 0;
        e = getenv("WZM_BR_PLUNDER_EXTRACT"); v = e ? e : rt_setting("game", "br_plunder_extract", "0");
        val[1] = 0; on[1] = !(v && atoi(v) != 0);   /* [noapache] */
        cfg = 1;
    }
    if (!rt_img_base) return;
    for (int i = 0; i < ND; i++) {
        if (done[i] || !on[i]) continue;
        if (dvar_bucket_find(hs[i])) { done[i] = 1; fprintf(stderr, "[%s] script dvar %016llx is already registered: left alone\n", i ? "noapache" : "plates", (unsigned long long)hs[i]); fflush(stderr); continue; }
        /* registered before the first match so the first spawn already reads it: once the engine's own dvars exist
         * (r_umbra), from a fixed copy of a script int dvar node (de39bef0e704c70b as the 3.10 match scripts register it) */
        static const uint8_t tpl[NODE] = {
            0x0b,0xc7,0x04,0xe7,0xf0,0xbe,0x39,0xde, 0,0,0,0,0,0,0,0, 0x00,0x01,0x08,0x00, 0x02,0x05,0x00,0x00,
            0x00,0x00,0x00,0x80, 0xff,0xff,0xff,0x7f, 0xda,0xbb,0x01,0x00,0x00,0x00,0x00,0x00,
            0x02,0,0,0,0,0,0,0, 0x00,0x01,0x08,0x00,0,0,0,0, 0x02,0,0,0,0,0,0,0, 0x00,0x01,0x08,0x00,0,0,0,0,
            0x02,0,0,0,0,0,0,0, 0x00,0x01,0x08,0x00,0,0,0,0 };
        if (!dvar_bucket_find(0xa4a924fe160f08c6ull)) return;   /* dvar registry not filled yet */
        uint8_t *n = node[i];
        memcpy(n, tpl, NODE);
        *(uint64_t *)n = hs[i]; *(uint64_t *)(n + 8) = 0;
        *(int32_t *)(n + 0x28) = val[i]; *(int32_t *)(n + 0x38) = val[i]; *(int32_t *)(n + 0x48) = val[i];
        volatile uint64_t *bucket = (volatile uint64_t *)(uintptr_t)(rt_img_base + 0x626ccd8) + (hs[i] % 0x36fc);
        *(volatile uint64_t *)(n + 8) = *bucket;
        __sync_synchronize();
        *bucket = (uint64_t)(uintptr_t)n;
        done[i] = 1;
        fprintf(stderr, what[i], (unsigned long long)hs[i], val[i]); fflush(stderr);
    }
}
/* links a script dvar node (0x58 bytes, static) into the engine's table, as in script_dvar_defaults / _strings: sv = NULL
 * int dvar (type 5), else string dvar (type 10, sv must stay valid). 1 = registered, 0 = registry not filled yet,
 * -1 = the game has its own */
static int script_dvar_link(uint8_t *node, uint64_t h, int iv, const char *sv) {
    extern uint64_t rt_img_base;
    if (!rt_img_base || !dvar_bucket_find(0xa4a924fe160f08c6ull)) return 0;
    if (dvar_bucket_find(h)) return -1;
    memset(node, 0, 0x58);
    *(uint64_t *)node = h;
    node[0x11] = 0x01; node[0x12] = 0x08; node[0x14] = 0x02; node[0x15] = sv ? 0x0a : 0x05;   /* flags 0x00080100 */
    if (!sv) { *(uint32_t *)(node + 0x18) = 0x80000000u; *(uint32_t *)(node + 0x1c) = 0x7fffffffu; node[0x20] = 0xda; node[0x21] = 0xbb; node[0x22] = 0x01; }
    for (int o = 0x28; o <= 0x48; o += 0x10) {
        if (sv) *(const char **)(node + o) = sv;
        else { *(int32_t *)(node + o) = iv; node[o + 9] = 0x01; node[o + 10] = 0x08; }
    }
    volatile uint64_t *bucket = (volatile uint64_t *)(uintptr_t)(rt_img_base + 0x626ccd8) + (h % 0x36fc);
    *(volatile uint64_t *)(node + 8) = *bucket;
    __sync_synchronize();
    *bucket = (uint64_t)(uintptr_t)node;
    return 1;
}
/* [brsplash] The black screen after the own squad is out (Battle Royale, until the match ended): the end screen widget
 * (mobilebrbink.lua PlayVideo) asks int dvar dd208e4b059eae0f. Set = the "squad eliminated" / placement splash
 * (EndGameTakeoverScreen), which closes itself and goes on to the match summary. Missing = the older black exfil screen,
 * which nothing ever closes. Online the playlist set it; offline nobody registers it. The only script that reads it is
 * br.gsc (1e4a61db11011446) at the match end: with 1 it leaves out its own 2 s fade to black.
 * [game] br_end_splash = 0 leaves the dvar alone. */
static void script_dvar_end_splash(void) {
    extern const char *rt_setting(const char *, const char *, const char *);
    static uint8_t node[0x58] __attribute__((aligned(16)));
    static int done;
    if (done) return;
    const char *v = rt_setting("game", "br_end_splash", "1");
    if (v && atoi(v) == 0) { done = 1; return; }
    int r = script_dvar_link(node, 0xdd208e4b059eae0full, 1, NULL);
    if (!r) return;
    done = 1;
    fprintf(stderr, "[brsplash] dvar dd208e4b059eae0f (end splash instead of the black exfil screen) %s\n", r > 0 ? "= 1" : "is already registered: left alone"); fflush(stderr);
}
/* [infil] The Warzone intro type, script string dvar 2f5821f46995d1e2 (br_infils_common.gsc, decompiled 2026-12-10): ""
 * means "ac130" = br_infils_ac130.gsc, the console cargo-plane scene whose models / anims WZM does not ship (black screen
 * with the hands, then a white fade). "chopper" = br_infils_mi8.gsc, the Mi-8 squad scene (all its models / anims are in
 * the Rebirth and Verdansk map zones); "ac130_v0" = the C130 redux scene. Online the playlist set it; offline nobody
 * registers it, so it is registered here like the vest plates above, from a copy of a script string dvar node
 * (type 10 at +0x15, string pointers at +0x28 / +0x38 / +0x48). [game] br_infil: "auto" (default) = the C130 redux scene
 * ("ac130_v0", the plane; its model is in mp_mgl_verdansk_base) on Verdansk and the Mi-8 on every other map (Rebirth has
 * no C130 model), switched per match by rt_infil_map() from the match start (lab_offline.c); a fixed value is used on
 * every map; "default" = leave the dvar alone. (User 2026-12-10: "verdansk should use a plane".) */
static uint8_t infil_node[0x58] __attribute__((aligned(16)));
/* [infil] br_infils_legacy.gsc runs the whole infil itself (C130 intro video, the C130 redux squad scene, its own orbit
 * cams) when script int dvar 0c4a4576c5ca4960 is 1 (WZM 2.x Verdansk); the newer "ac130_v0" scene of br_infils_common
 * plays the same cargo-hold scene but its orbit cam comes out upside down here. Registered with 0 next to the string
 * dvar and set to 1 per match on Verdansk by rt_infil_map (br_infil = auto; WZM_BR_INFIL_VD=ac130_v0 picks the newer one). */
static uint8_t infil_legacy_node[0x58] __attribute__((aligned(16)));
static int infil_auto;
static void script_dvar_strings(void) {
    extern uint64_t rt_img_base;
    enum { NODE = 0x58 };
    static const uint64_t h = 0x2f5821f46995d1e2ull;
    static int done; static char val[32];
    uint8_t *node = infil_node;
    if (done || !rt_img_base) return;
    if (!val[0]) {
        extern const char *rt_setting(const char *, const char *, const char *);
        const char *e = getenv("WZM_BR_INFIL"); const char *v = e ? e : rt_setting("game", "br_infil", "auto");
        snprintf(val, sizeof val, "%s", v && *v ? v : "auto");
        if (!strcmp(val, "default")) { done = 1; return; }
        if (!strcmp(val, "auto")) { infil_auto = 1; snprintf(val, sizeof val, "chopper"); }
    }
    if (!dvar_bucket_find(0xa4a924fe160f08c6ull)) return;   /* dvar registry not filled yet */
    if (dvar_bucket_find(h)) { done = 1; fprintf(stderr, "[infil] script dvar %016llx is already registered: left alone\n", (unsigned long long)h); fflush(stderr); return; }
    memset(node, 0, NODE);
    *(uint64_t *)node = h;
    node[0x11] = 0x01; node[0x12] = 0x08; node[0x14] = 0x02; node[0x15] = 0x0a;   /* flags 0x00080100, script string dvar */
    *(const char **)(node + 0x28) = val; *(const char **)(node + 0x38) = val; *(const char **)(node + 0x48) = val;
    volatile uint64_t *bucket = (volatile uint64_t *)(uintptr_t)(rt_img_base + 0x626ccd8) + (h % 0x36fc);
    *(volatile uint64_t *)(node + 8) = *bucket;
    __sync_synchronize();
    *bucket = (uint64_t)(uintptr_t)node;
    if (infil_auto && !dvar_bucket_find(0x0c4a4576c5ca4960ull)) {   /* the legacy switch: a script int dvar node, 0 */
        static const uint8_t tpl[0x58] = {
            0x0b,0xc7,0x04,0xe7,0xf0,0xbe,0x39,0xde, 0,0,0,0,0,0,0,0, 0x00,0x01,0x08,0x00, 0x02,0x05,0x00,0x00,
            0x00,0x00,0x00,0x80, 0xff,0xff,0xff,0x7f, 0xda,0xbb,0x01,0x00,0x00,0x00,0x00,0x00,
            0x02,0,0,0,0,0,0,0, 0x00,0x01,0x08,0x00,0,0,0,0, 0x02,0,0,0,0,0,0,0, 0x00,0x01,0x08,0x00,0,0,0,0,
            0x02,0,0,0,0,0,0,0, 0x00,0x01,0x08,0x00,0,0,0,0 };
        uint8_t *n = infil_legacy_node; const uint64_t hl = 0x0c4a4576c5ca4960ull;
        memcpy(n, tpl, sizeof tpl);
        *(uint64_t *)n = hl; *(int32_t *)(n + 0x28) = 0; *(int32_t *)(n + 0x38) = 0; *(int32_t *)(n + 0x48) = 0;
        volatile uint64_t *b2 = (volatile uint64_t *)(uintptr_t)(rt_img_base + 0x626ccd8) + (hl % 0x36fc);
        *(volatile uint64_t *)(n + 8) = *b2;
        __sync_synchronize();
        *b2 = (uint64_t)(uintptr_t)n;
    }
    done = 1;
    fprintf(stderr, "[infil] script dvar %016llx (Warzone intro type) registered offline = \"%s\"%s\n", (unsigned long long)h, val, infil_auto ? " (auto: per map)" : ""); fflush(stderr);
}
/* [locale] The playable area of a big map for the multiplayer modes: script dvar 06beec004cdf37c0 (getlocaleid(),
 * scripts/cp_mp/utility/game_utility.gsc): getdvarint N > 0 = "locale_N" (spawns, out-of-bounds and objectives of that
 * area only), 0 = none (whole map). Online the playlist set it (the Verdansk POI maps: locale 11 = Boneyard). Offline it
 * is registered on the first match that asks for a locale (the Lab's POI map entries, start line field "locale") and set
 * per match by rt_locale_set(); other matches get "" (the game's own unregistered value reads the same). A STRING dvar
 * node (type 10): some reader takes it as a string; an int node with 11 crashed (the value used as a char *).
 * [game] mp_locale (dev) overrides it for Verdansk multiplayer matches. (2026-12-10) */
static uint8_t locale_node[0x58] __attribute__((aligned(16)));
static char locale_val[4][12];
static uint8_t *volatile locale_np;   /* the node in use (ours, or the game's own) */
void rt_locale_set(const char *map, int mp, int id) {
    extern uint64_t rt_img_base;
    const uint64_t h = 0x06beec004cdf37c0ull;
    extern const char *rt_setting(const char *, const char *, const char *);
    const char *dv = rt_setting("game", "mp_locale", "0"); int od = dv ? atoi(dv) : 0;
    if (od > 0 && mp && map && strstr(map, "verdansk")) id = od;
    if (!mp) id = 0;
    if (!locale_np) {
        if (id <= 0) return;   /* never asked for: leave the dvar unregistered */
        if (!rt_img_base || !dvar_bucket_find(0xa4a924fe160f08c6ull)) return;
        uint8_t *g = dvar_bucket_find(h);
        if (g) {   /* the game registered it itself (scripts set it on the first multiplayer load): adopt its node */
            uint8_t t = g[0x15];
            fprintf(stderr, "[locale] script dvar %016llx already registered by the game (type %u, value %s): adopted\n", (unsigned long long)h, t,
                    t == 0x0a && *(const char **)(g + 0x28) ? *(const char **)(g + 0x28) : "-"); fflush(stderr);
            if (t != 0x0a && t != 0x05) return;
            locale_np = g;
        } else {
        uint8_t *n = locale_node; memset(n, 0, 0x58);
        n[0x11] = 0x01; n[0x12] = 0x08; n[0x14] = 0x02; n[0x15] = 0x0a;   /* flags 0x00080100, script string dvar */
        snprintf(locale_val[0], sizeof locale_val[0], "%d", id);
        *(const char **)(n + 0x28) = locale_val[0]; *(const char **)(n + 0x38) = locale_val[0]; *(const char **)(n + 0x48) = locale_val[0];
        *(uint64_t *)n = h;
        volatile uint64_t *b = (volatile uint64_t *)(uintptr_t)(rt_img_base + 0x626ccd8) + (h % 0x36fc);
        *(volatile uint64_t *)(n + 8) = *b;
        __sync_synchronize();
        *b = (uint64_t)(uintptr_t)n;
        fprintf(stderr, "[locale] script dvar %016llx (multiplayer locale) registered offline; %s: locale %d\n", (unsigned long long)h, map ? map : "?", id); fflush(stderr);
        locale_np = n;
        return;
        }
    }
    if (!locale_np) return;
    if (locale_np[0x15] == 0x05) {   /* an int node (the game's own registration) */
        *(volatile int32_t *)(locale_np + 0x28) = id > 0 ? id : 0;
        fprintf(stderr, "[locale] %s: locale %d (int)\n", map ? map : "?", id); fflush(stderr);
        return;
    }
    static int slot; slot = (slot + 1) % 4;   /* a fresh buffer: readers may still hold the old one */
    if (id > 0) snprintf(locale_val[slot], sizeof locale_val[slot], "%d", id); else locale_val[slot][0] = 0;
    const char *sv = locale_val[slot];
    *(const char *volatile *)(locale_np + 0x28) = sv;   /* current value only: latched / reset stay as registered */
    fprintf(stderr, "[locale] %s: locale %d\n", map ? map : "?", id); fflush(stderr);
}
/* [rumble] Rumble on Verdansk (BR sub-mode "rumble_mgl", br_gametype_rumble_mgl.gsc 070b5255e06b3968): two teams with
 * respawns inside one area's circle. The script picks the area itself only when level.mapname is mp_don3_mobile /
 * mp_mgl_verdansk (offline it falls back to "default": center (300, -800), r 6000), so the area's circle is handed over
 * in the two dvars the "default" location reads: vector 839699cbb2161bef (center, a string "x y z") and int
 * cbc36a93cb715198 (radius). Registered as script string dvars on the first Rumble match (or the game's own nodes
 * adopted), set per match from the BR start line's 4th field (area name or "random"); other BR matches put the script's
 * defaults back. (2026-12-10) */
static uint8_t rumble_node[2][0x58] __attribute__((aligned(16)));
static uint8_t *volatile rumble_np[2];
static char rumble_val[2][4][40];
static void rumble_dvar(int k, uint64_t h, const char *v) {
    extern uint64_t rt_img_base;
    if (!rumble_np[k]) {
        uint8_t *g = dvar_bucket_find(h);
        if (g) {
            fprintf(stderr, "[rumble] script dvar %016llx already registered by the game (type %u): adopted\n", (unsigned long long)h, g[0x15]); fflush(stderr);
            if (g[0x15] != 0x0a) return;
            rumble_np[k] = g;
        } else {
            uint8_t *n = rumble_node[k]; memset(n, 0, 0x58);
            n[0x11] = 0x01; n[0x12] = 0x08; n[0x14] = 0x02; n[0x15] = 0x0a;   /* flags 0x00080100, script string dvar */
            snprintf(rumble_val[k][0], sizeof rumble_val[k][0], "%s", v);
            *(const char **)(n + 0x28) = rumble_val[k][0]; *(const char **)(n + 0x38) = rumble_val[k][0]; *(const char **)(n + 0x48) = rumble_val[k][0];
            *(uint64_t *)n = h;
            volatile uint64_t *b = (volatile uint64_t *)(uintptr_t)(rt_img_base + 0x626ccd8) + (h % 0x36fc);
            *(volatile uint64_t *)(n + 8) = *b;
            __sync_synchronize();
            *b = (uint64_t)(uintptr_t)n;
            rumble_np[k] = n;
            return;
        }
    }
    static int slot[2]; slot[k] = (slot[k] + 1) % 4;
    snprintf(rumble_val[k][slot[k]], sizeof rumble_val[k][0], "%s", v);
    *(const char *volatile *)(rumble_np[k] + 0x28) = rumble_val[k][slot[k]];
}
void rt_rumble_set(const char *area) {   /* area: NULL = not a Rumble match */
    extern uint64_t rt_img_base;
    static const struct { const char *name; float x, y, z; int r; } A[] = {
        { "don3_storage", -25639.f, 7915.f, 0.f, 6500 }, { "don3_port", 35537.f, -27378.f, -100.f, 6800 },
        { "don3_quarry", 32144.39f, 39857.07f, 840.f, 6500 }, { "don3_lumber", 51038.12f, 4310.12f, 110.01f, 6000 },
        { "don3_boneyard", -26702.f, -11100.f, 859.58f, 6700 }, { "don3_farm", 47179.25f, -11917.13f, 727.4f, 6500 },
        { "don3_downtown", 24565.11f, -14769.64f, 957.91f, 6500 }, { "don3_promeast", -5339.72f, -21986.91f, 124.43f, 6500 },
    };
    const uint64_t hc = 0x839699cbb2161befull, hr = 0xcbc36a93cb715198ull;
    if (!area || !*area) {   /* back to the script's own defaults (only if we touched them) */
        if (rumble_np[0]) rumble_dvar(0, hc, "300 -800 0");
        if (rumble_np[1]) rumble_dvar(1, hr, "6000");
        return;
    }
    if (!rt_img_base || !dvar_bucket_find(0xa4a924fe160f08c6ull)) return;
    int n = (int)(sizeof A / sizeof *A), i = -1;
    for (int j = 0; j < n; j++) if (!strcmp(area, A[j].name) || !strcmp(area, A[j].name + 5)) i = j;
    if (i < 0) i = (int)((unsigned)time(NULL) * 2654435761u >> 16) % n;   /* "random" */
    char c[40], r[16];
    snprintf(c, sizeof c, "%.2f %.2f %.2f", A[i].x, A[i].y, A[i].z); snprintf(r, sizeof r, "%d", A[i].r);
    rumble_dvar(0, hc, c); rumble_dvar(1, hr, r);
    fprintf(stderr, "[rumble] area %s (asked \"%s\"): center %s, radius %s\n", A[i].name, area, c, r); fflush(stderr);
}
/* [infil] per match (lab_offline.c, local and online BR starts): with br_infil = auto, Verdansk gets the C130 plane */
void rt_infil_map(const char *map) {
    static const char plane[] = "ac130_v0", heli[] = "chopper";
    if (!infil_auto || !*(volatile uint64_t *)infil_node || !map) return;
    const char *v = strstr(map, "verdansk") ? plane : heli;
    const char *vd = getenv("WZM_BR_INFIL_VD"); int legacy = strstr(map, "verdansk") && !(vd && !strcmp(vd, "ac130_v0"));
    if (*(volatile uint64_t *)infil_legacy_node) { volatile int32_t *li = (volatile int32_t *)(infil_legacy_node + 0x28); li[0] = legacy; li[4] = legacy; li[8] = legacy; }
    *(const char *volatile *)(infil_node + 0x28) = v; *(const char *volatile *)(infil_node + 0x38) = v; *(const char *volatile *)(infil_node + 0x48) = v;
    fprintf(stderr, "[infil] intro for %s: %s%s\n", map, v, legacy ? " (legacy C130 sequence)" : ""); fflush(stderr);
}
#ifdef _WIN32
static DWORD WINAPI quit_watch(LPVOID unused) {
    (void)unused;
    for (;;) {
        Sleep(500);
        dvar_overrides();
        script_dvar_defaults();
        script_dvar_strings();
        script_dvar_end_splash();   /* [brsplash] */
#if WZM_OLDMAPS
        oldmap_umbra();
#endif /* WZM_OLDMAPS */
#if WZM_DEV
        if (GetFileAttributesA("wzm_dvardump.flag") != INVALID_FILE_ATTRIBUTES) dvar_dump();
        if (GetFileAttributesA("wzm_dvarset.flag") != INVALID_FILE_ATTRIBUTES) dvar_set_file();
        /* development: wzm_setting.flag lines "<section> <key> <value>" change settings in memory (not saved), live */
        if (GetFileAttributesA("wzm_setting.flag") != INVALID_FILE_ATTRIBUTES) {
            extern int rt_setting_set(const char *, const char *, const char *);
            FILE *t = fopen("wzm_setting.flag", "rb"); char l[300], sec[64], key[64], val[128];
            if (t) { while (fgets(l, sizeof l, t)) if (sscanf(l, "%63s %63s %127s", sec, key, val) == 3) { rt_setting_set(sec, key, val); fprintf(stderr, "[settings] %s.%s = %s (live, not saved)\n", sec, key, val); } fclose(t); }
            DeleteFileA("wzm_setting.flag");
        }
        { extern volatile int rt_shot_request; if (GetFileAttributesA("wzm_shot.flag") != INVALID_FILE_ATTRIBUTES) { DeleteFileA("wzm_shot.flag"); rt_shot_request = 1; } }
        if (GetFileAttributesA("wzm_rdoc.flag") != INVALID_FILE_ATTRIBUTES) {   /* RenderDoc frame capture (game started by WZM-RDoc.bat) */
            DeleteFileA("wzm_rdoc.flag");
            HMODULE rm = GetModuleHandleA("renderdoc.dll"); void **api = NULL;
            int (*getapi)(int, void **) = rm ? (int (*)(int, void **))(void *)GetProcAddress(rm, "RENDERDOC_GetAPI") : NULL;
            if (!getapi || getapi(10000, (void **)&api) != 1 || !api) fprintf(stderr, "[rdoc] RenderDoc is not loaded in this process (start the game with WZM-RDoc.bat)\n");
            else { CreateDirectoryA("rdoc", NULL); ((void (*)(const char *))api[11])("rdoc/wzm"); ((void (*)(void))api[15])();   /* SetCaptureFilePathTemplate, TriggerCapture */
                   fprintf(stderr, "[rdoc] capture of the next frame requested (rdoc\\wzm_*.rdc)\n"); }
            fflush(stderr);
        }
        if (GetFileAttributesA("wzm_trace.flag") != INVALID_FILE_ATTRIBUTES) { DeleteFileA("wzm_trace.flag"); extern volatile int rt_trace_request; rt_trace_request = 1; }
        if (GetFileAttributesA("wzm_dynstate.flag") != INVALID_FILE_ATTRIBUTES) { DeleteFileA("wzm_dynstate.flag"); extern void rt_dynstate_report(void); rt_dynstate_report(); }
        /* development: wzm_peek.flag lines "<guest hex address> <dword count>" print guest memory as 32-bit words
         * to peek_out.txt (appended, with a timestamp), for watching game globals during a run */
        /* development: wzm_poke.flag lines "<@absolute hex | image offset hex> <float>" write a float (aim experiments) */
        if (GetFileAttributesA("wzm_poke.flag") != INVALID_FILE_ATTRIBUTES) {
            FILE *t = fopen("wzm_poke.flag", "rb"); char ln[120];
            while (t && fgets(ln, sizeof ln, t)) { int ab = ln[0] == '@'; unsigned long long pa = 0; float pv = 0;
                if (sscanf(ln + ab, "%llx %f", &pa, &pv) == 2 && pa) { if (!ab && pa < rt_img_base) pa += rt_img_base;
                    if (!IsBadWritePtr((void *)(uintptr_t)pa, 4)) { *(volatile float *)(uintptr_t)pa = pv; fprintf(stderr, "[dev] poke %#llx = %g\n", pa, pv); } } }
            if (t) fclose(t); DeleteFileA("wzm_poke.flag");
        }
        if (GetFileAttributesA("wzm_memfind.flag") != INVALID_FILE_ATTRIBUTES) { DeleteFileA("wzm_memfind.flag"); extern void rt_vk_memfind(void); rt_vk_memfind(); }
        if (GetFileAttributesA("wzm_peek.flag") != INVALID_FILE_ATTRIBUTES) {
            FILE *t = fopen("wzm_peek.flag", "rb"), *o = fopen("peek_out.txt", "ab"); char l[200]; unsigned long long a; unsigned n;
            if (t && o) { fprintf(o, "== %lu ms\n", (unsigned long)GetTickCount());
                while (fgets(l, sizeof l, t)) if (sscanf(l, "%llx %u", &a, &n) == 2) {
                    if (n > 64) n = 64; fprintf(o, "%llx:", a);
                    for (unsigned i = 0; i < n; i++) { uint32_t w = 0; { uint64_t ad = a >= rt_img_base ? a + 4 * i : IMG(a + 4 * i); SIZE_T got = 0; ReadProcessMemory(GetCurrentProcess(), (void *)(uintptr_t)ad, &w, 4, &got); } fprintf(o, " %08x", w); }
                    fprintf(o, "\n"); } }
            if (t) fclose(t); if (o) fclose(o);
            DeleteFileA("wzm_peek.flag");
        }
        /* development: wzm_scan.flag - find a float in the image's writable data by how it changes (the view angles for
         * mouse aim). Lines: "reset" (every aligned float with |v| <= 400 is a candidate; snapshot), "diff <min> <max> <mode>"
         * (change d since the last snapshot, wrapped to +-180: mode 0 keep |d| <= min (unchanged), 2 any min<=|d|<=max,
         * 1 d > 0, -1 d < 0, 3 same sign as the last kept change, 4 opposite sign; then a new snapshot), "list <n>" and
         * "add <hex image offset> <float>" (adds to the float). Output: scan_out.txt. */
        if (GetFileAttributesA("wzm_scan.flag") != INVALID_FILE_ATTRIBUTES) {
            static float *snap; static int8_t *cand; static uint64_t lo, n;   /* n floats from image offset lo */
            FILE *t = fopen("wzm_scan.flag", "rb"), *o = fopen("scan_out.txt", "ab"); char l[200];
            if (!lo) { const uint8_t *b = (const uint8_t *)(uintptr_t)rt_img_base; uint64_t phoff = *(const uint64_t *)(b + 0x20); uint16_t phnum = *(const uint16_t *)(b + 0x38);
                       uint64_t w = ~0ull; for (int i = 0; i < phnum; i++) { const uint8_t *ph = b + phoff + 56 * i; uint32_t ty = *(const uint32_t *)ph, fl = *(const uint32_t *)(ph + 4); uint64_t va = *(const uint64_t *)(ph + 16);
                           if (ty == 1 && (fl & 2) && va < w) w = va; }
                       lo = w & ~0xfffull; { extern uint64_t rt_img_size_get(void); n = (rt_img_size_get() - lo) / 4; } }
            while (t && o && fgets(l, sizeof l, t)) {
                volatile float *m = (volatile float *)(uintptr_t)(rt_img_base + lo); float a, b2; int mode; unsigned cnt; unsigned long long off;
                if (!strncmp(l, "reset", 5)) {
                    if (!snap) { snap = (float *)VirtualAlloc(NULL, n * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); cand = (int8_t *)VirtualAlloc(NULL, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }
                    uint64_t k = 0; for (uint64_t i = 0; i < n; i++) { float v = m[i]; snap[i] = v; cand[i] = (v == v && fabsf(v) <= 400.0f && v != 0.0f) ? 1 : 0; k += cand[i] != 0; }
                    fprintf(o, "reset: image +%llx, %llu floats, %llu candidates\n", (unsigned long long)lo, (unsigned long long)n, (unsigned long long)k);
                } else if (snap && sscanf(l, "diff %f %f %d", &a, &b2, &mode) == 3) {
                    uint64_t k = 0;
                    for (uint64_t i = 0; i < n; i++) { if (!cand[i]) continue; float v = m[i], d = v - snap[i]; snap[i] = v;
                        if (!(v == v) || fabsf(v) > 400.0f) { cand[i] = 0; continue; }
                        while (d > 180) d -= 360; while (d < -180) d += 360; float ad = fabsf(d); int keep;
                        switch (mode) { case 0: keep = ad <= a; break; case 1: keep = ad >= a && ad <= b2 && d > 0; break; case -1: keep = ad >= a && ad <= b2 && d < 0; break;
                            case 3: keep = ad >= a && ad <= b2 && (cand[i] == 1 || (cand[i] == 2) == (d > 0)); break;
                            case 4: keep = ad >= a && ad <= b2 && (cand[i] == 1 || (cand[i] == 2) == (d < 0)); break;
                            default: keep = ad >= a && ad <= b2; }
                        if (!keep) { cand[i] = 0; continue; }
                        if (mode != 0) cand[i] = d > 0 ? 2 : 3;
                        k++; }
                    fprintf(o, "diff %g %g %d: %llu left\n", a, b2, mode, (unsigned long long)k);
                } else if (snap && sscanf(l, "list %u", &cnt) == 1) {
                    unsigned c = 0; for (uint64_t i = 0; i < n && c < cnt; i++) if (cand[i]) { fprintf(o, "  +%llx = %g (%c)\n", (unsigned long long)(lo + 4 * i), m[i], cand[i] == 2 ? '+' : cand[i] == 3 ? '-' : '?'); c++; }
                } else if (sscanf(l, "add %llx %f", &off, &a) == 2) {
                    float old = 0, nv; SIZE_T got = 0; void *ad = (void *)(uintptr_t)(rt_img_base + off);
                    if (ReadProcessMemory(GetCurrentProcess(), ad, &old, 4, &got) && got == 4) { nv = old + a; WriteProcessMemory(GetCurrentProcess(), ad, &nv, 4, &got); fprintf(o, "add +%llx: %g -> %g\n", off, old, nv); }
                }
            }
            if (o) { fflush(o); fclose(o); } if (t) fclose(t);
            DeleteFileA("wzm_scan.flag");
        }
        /* development: wzm_hscan.flag - the same over all committed read-write memory (heap too), by value range:
         * "hnew <lo> <hi>" collects every aligned float in [lo, hi] (ReadProcessMemory, so freed pages are skipped),
         * "hkeep <lo> <hi>" keeps the candidates now in [lo, hi], "hlist <n>" writes them (absolute and image-relative). */
        if (GetFileAttributesA("wzm_hscan.flag") != INVALID_FILE_ATTRIBUTES) {
            static uint64_t *hc; static size_t hn, hcap = (size_t)40 << 20; static float *buf;
            FILE *t = fopen("wzm_hscan.flag", "rb"), *o = fopen("scan_out.txt", "ab"); char l[200]; float a, b2; unsigned cnt;
            if (!hc) { hc = (uint64_t *)VirtualAlloc(NULL, hcap * 8, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); buf = (float *)VirtualAlloc(NULL, 1 << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }
            while (t && o && hc && buf && fgets(l, sizeof l, t)) {
                if (sscanf(l, "hnew %f %f", &a, &b2) == 2) {
                    hn = 0; uint64_t bytes = 0; MEMORY_BASIC_INFORMATION mi; uint8_t *p = NULL;
                    while (VirtualQuery(p, &mi, sizeof mi) == sizeof mi) {
                        uint8_t *rb = (uint8_t *)mi.BaseAddress; SIZE_T rs = mi.RegionSize;
                        if (mi.State == MEM_COMMIT && (mi.Type == MEM_PRIVATE) && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) && !(mi.Protect & PAGE_GUARD)
                            && !(rb <= (uint8_t *)hc && (uint8_t *)hc < rb + rs) && !(rb <= (uint8_t *)buf && (uint8_t *)buf < rb + rs)) {
                            for (SIZE_T off = 0; off < rs; off += 1 << 20) {
                                SIZE_T want = rs - off < (1 << 20) ? rs - off : (1 << 20), got = 0;
                                if (!ReadProcessMemory(GetCurrentProcess(), rb + off, buf, want, &got)) continue;
                                bytes += got;
                                for (SIZE_T i = 0; i < got / 4 && hn < hcap; i++) { float v = buf[i]; if (v >= a && v <= b2) hc[hn++] = (uint64_t)(uintptr_t)(rb + off) + 4 * i; }
                            }
                        }
                        p = rb + rs; if ((uint64_t)(uintptr_t)p >= 0x7ffffffff000ull) break;
                    }
                    fprintf(o, "hnew %g %g: %llu MB scanned, %llu candidates%s\n", a, b2, (unsigned long long)(bytes >> 20), (unsigned long long)hn, hn >= hcap ? " (FULL)" : "");
                } else if (sscanf(l, "hkeep %f %f", &a, &b2) == 2) {
                    size_t k = 0; for (size_t i = 0; i < hn; i++) { float v; SIZE_T got = 0;
                        if (ReadProcessMemory(GetCurrentProcess(), (void *)(uintptr_t)hc[i], &v, 4, &got) && got == 4 && v >= a && v <= b2) hc[k++] = hc[i]; }
                    hn = k; fprintf(o, "hkeep %g %g: %llu left\n", a, b2, (unsigned long long)hn);
                } else if (sscanf(l, "hadd %llx %f", &(unsigned long long){0}, &a) == 2) {
                    unsigned long long ad = 0; sscanf(l, "hadd %llx", &ad); float old = 0, nv; SIZE_T got = 0;
                    if (ReadProcessMemory(GetCurrentProcess(), (void *)(uintptr_t)ad, &old, 4, &got) && got == 4) { nv = old + a; WriteProcessMemory(GetCurrentProcess(), (void *)(uintptr_t)ad, &nv, 4, &got); fprintf(o, "hadd %llx: %g -> %g\n", ad, old, nv); }
                    else fprintf(o, "hadd %llx: not readable\n", ad);
                } else if (sscanf(l, "hlist %u", &cnt) == 1) {
                    for (size_t i = 0; i < hn && i < cnt; i++) { float v = 0; SIZE_T got = 0; ReadProcessMemory(GetCurrentProcess(), (void *)(uintptr_t)hc[i], &v, 4, &got);
                        long long rel = (long long)(hc[i] - rt_img_base); fprintf(o, "  %llx (img %s%llx) = %g\n", (unsigned long long)hc[i], rel < 0 ? "-" : "+", (unsigned long long)(rel < 0 ? -rel : rel), v); }
                }
            }
            if (o) { fflush(o); fclose(o); } if (t) fclose(t);
            DeleteFileA("wzm_hscan.flag");
        }
        if (GetFileAttributesA("wzm_watch.flag") != INVALID_FILE_ATTRIBUTES) watch_file();
        if (GetFileAttributesA("wzm_calib.flag") != INVALID_FILE_ATTRIBUTES) calib_file();
        if (GetFileAttributesA("wzm_quit.flag") != INVALID_FILE_ATTRIBUTES) {
            DeleteFileA("wzm_quit.flag");
            fprintf(stderr, "[boot] wzm_quit.flag found: exiting\n"); fflush(stderr);
            { extern void rt_pgo_flush(const char *); rt_pgo_flush("quit flag"); }
            TerminateProcess(GetCurrentProcess(), 0);
        }
#endif
    }
    return 0;
}
#else   /* Linux: the same 0.5 s loop for the [dvars] overrides (and the development flag files) */
static void *quit_watch(void *unused) {
    (void)unused;
    for (;;) {
        usleep(500000);
        dvar_overrides();
        script_dvar_defaults();
        script_dvar_strings();
        script_dvar_end_splash();   /* [brsplash] */
#if WZM_OLDMAPS
        oldmap_umbra();
#endif /* WZM_OLDMAPS */
#if WZM_DEV
        if (access("wzm_dvardump.flag", F_OK) == 0) dvar_dump();
        if (access("wzm_dvarset.flag", F_OK) == 0) dvar_set_file();
        if (access("wzm_quit.flag", F_OK) == 0) {
            unlink("wzm_quit.flag");
            fprintf(stderr, "[boot] wzm_quit.flag found: exiting\n"); fflush(stderr);
            { extern void rt_pgo_flush(const char *); rt_pgo_flush("quit flag"); }
            _exit(0);
        }
#endif
    }
    return NULL;
}
#endif
/* Periodic heavy work off the main loop (which pumps the looper and delivers keyboard / mouse / controller input):
 * the profiler's 1 s sampling and the pipeline-cache save used to freeze input for a second or more. */
#ifdef _WIN32
static volatile LONG bg_busy_min, bg_busy_prof;
static DWORD WINAPI bg_minute_thread(LPVOID a) { (void)a; extern void rt_pcache_save(void); extern void rt_pgo_flush(const char *);
    rt_pcache_save(); rt_pgo_flush("every minute"); InterlockedExchange(&bg_busy_min, 0); return 0; }
static DWORD WINAPI bg_prof_thread(LPVOID a) { (void)a; rt_dump_threads(); rt_sample_threads(1000); extern void rt_imp_prof_report(void); rt_imp_prof_report();
    InterlockedExchange(&bg_busy_prof, 0); return 0; }
void rt_bg_minute(void) { if (InterlockedExchange(&bg_busy_min, 1) == 0) { HANDLE t = CreateThread(NULL, 0, bg_minute_thread, NULL, 0, NULL); if (t) CloseHandle(t); else bg_busy_min = 0; } }
void rt_bg_profile(void) { if (InterlockedExchange(&bg_busy_prof, 1) == 0) { HANDLE t = CreateThread(NULL, 0, bg_prof_thread, NULL, 0, NULL); if (t) CloseHandle(t); else bg_busy_prof = 0; } }
#else
static void *bg_minute_thread(void *a) { extern void rt_pcache_save(void); extern void rt_pgo_flush(const char *); rt_pcache_save(); rt_pgo_flush("every minute"); return a; }
void rt_bg_minute(void) { pthread_t t; if (pthread_create(&t, NULL, bg_minute_thread, NULL) == 0) pthread_detach(t); }
/* SIGTERM (kill, logout, Ctrl+C in the terminal as SIGINT): keep the shaders compiled since the last save */
static int term_pipe[2];
static void on_term(int sig) { (void)sig; (void)!write(term_pipe[1], "", 1); }
static void *term_thread(void *a) {
    extern void rt_pcache_save(void); extern void rt_pgo_flush(const char *); extern void rt_log_flush(void);
    char b; while (read(term_pipe[0], &b, 1) != 1) ;
    fprintf(stderr, "[boot] terminated: exiting\n"); rt_pcache_save(); rt_pgo_flush("terminated"); rt_log_flush(); _exit(0);
    return a;
}
void rt_save_on_term(void) {
    pthread_t t; if (pipe(term_pipe) || pthread_create(&t, NULL, term_thread, NULL)) return;
    pthread_detach(t); signal(SIGTERM, on_term); signal(SIGINT, on_term);
}
void rt_bg_profile(void) { rt_dump_threads(); rt_sample_threads(1000); }
#endif
/* [device] lines at the top of wzm_log.txt (2026-12-05): what the PC is, so a bug report shows the CPU, GPU, RAM,
 * Windows version, screen and disk without asking. Only reads: registry, CPUID, DXGI (dxgi.dll loaded at run time),
 * display settings, disk and power status. */
#ifdef _WIN32
#include <cpuid.h>
#define COBJMACROS
#include <dxgi.h>
static void dev_reg_str(HKEY root, const char *key, const char *name, char *out, DWORD n) {
    out[0] = 0; DWORD sz = n - 1, type = 0;
    if (RegGetValueA(root, key, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, &type, out, &sz) != ERROR_SUCCESS) out[0] = 0;
    out[n - 1] = 0;
}
static DWORD dev_reg_dword(HKEY root, const char *key, const char *name) {
    DWORD v = 0, sz = sizeof v; if (RegGetValueA(root, key, name, RRF_RT_REG_DWORD, NULL, &v, &sz) != ERROR_SUCCESS) v = 0; return v;
}
static void dev_trim(char *s) {   /* CPUID brand strings are padded with spaces */
    char *p = s; while (*p == ' ') p++; if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s); while (n && (s[n - 1] == ' ' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = 0;
    for (char *q = s; *q; q++) while (q[0] == ' ' && q[1] == ' ') memmove(q, q + 1, strlen(q));
}
static void rt_log_device(void) {
    char a[256], b[256], c2[128];
    /* the port's version (output\WZM\wzm.exe -> ..\..\version.txt) */
    { char p[MAX_PATH + 32]; DWORD n = GetModuleFileNameA(NULL, p, MAX_PATH); char *s = n ? strrchr(p, '\\') : NULL; a[0] = 0;
      if (s) { strcpy(s, "\\..\\..\\version.txt"); FILE *f = fopen(p, "rb"); if (f) { if (!fgets(a, sizeof a, f)) a[0] = 0; fclose(f); } }
      dev_trim(a); fprintf(stderr, "[device] WZM port %s%s\n", a[0] ? a : "(no version.txt)",
#ifdef WZM_RELEASE
              ", release build"
#else
              ", development build"
#endif
              ); }
    /* Windows (or Wine / Proton) */
    { const char *nt = "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
      dev_reg_str(HKEY_LOCAL_MACHINE, nt, "ProductName", a, sizeof a); dev_reg_str(HKEY_LOCAL_MACHINE, nt, "DisplayVersion", b, sizeof b);
      DWORD ubr = dev_reg_dword(HKEY_LOCAL_MACHINE, nt, "UBR");
      typedef LONG (WINAPI *RtlGetVersion_t)(OSVERSIONINFOW *); HMODULE ntdll = GetModuleHandleA("ntdll.dll");
      OSVERSIONINFOW v; memset(&v, 0, sizeof v); v.dwOSVersionInfoSize = sizeof v;
      RtlGetVersion_t gv = ntdll ? (RtlGetVersion_t)(void *)GetProcAddress(ntdll, "RtlGetVersion") : NULL; if (gv) gv(&v);
      /* the registry still says "Windows 10" on Windows 11: build 22000 and up is 11 */
      if (v.dwBuildNumber >= 22000 && !strncmp(a, "Windows 10", 10)) a[8] = '1', a[9] = '1';
      fprintf(stderr, "[device] OS: %s %s (build %lu.%lu)", a[0] ? a : "Windows", b, (unsigned long)v.dwBuildNumber, (unsigned long)ubr);
      typedef const char *(*wine_ver_t)(void); wine_ver_t wv = ntdll ? (wine_ver_t)(void *)GetProcAddress(ntdll, "wine_get_version") : NULL;
      if (wv) fprintf(stderr, ", Wine %s", wv());
      fprintf(stderr, "\n"); }
    /* the machine (handhelds and laptops show their model here) */
    { const char *bios = "HARDWARE\\DESCRIPTION\\System\\BIOS";
      dev_reg_str(HKEY_LOCAL_MACHINE, bios, "SystemManufacturer", a, sizeof a); dev_reg_str(HKEY_LOCAL_MACHINE, bios, "SystemProductName", b, sizeof b);
      dev_reg_str(HKEY_LOCAL_MACHINE, bios, "BIOSVersion", c2, sizeof c2);
      char bm[128], bp[128]; dev_reg_str(HKEY_LOCAL_MACHINE, bios, "BaseBoardManufacturer", bm, sizeof bm); dev_reg_str(HKEY_LOCAL_MACHINE, bios, "BaseBoardProduct", bp, sizeof bp);
      dev_trim(a); dev_trim(b); dev_trim(c2); dev_trim(bm); dev_trim(bp);
      fprintf(stderr, "[device] machine: %s %s%s%s%s%s%s%s%s\n", a[0] ? a : "?", b[0] ? b : "?", bp[0] ? " (board " : "", bm, bp[0] && bm[0] ? " " : "", bp,
              bp[0] ? ")" : "", c2[0] ? ", BIOS " : "", c2); }
    /* CPU: brand string, cores / threads, top speed, the vector extensions the code paths care about */
    { unsigned r[12] = {0}, eax, ebx, ecx, edx; char brand[49] = "";
      if (__get_cpuid(0x80000000, &eax, &ebx, &ecx, &edx) && eax >= 0x80000004) {
          for (unsigned i = 0; i < 3; i++) __get_cpuid(0x80000002 + i, &r[i * 4], &r[i * 4 + 1], &r[i * 4 + 2], &r[i * 4 + 3]);
          memcpy(brand, r, 48); brand[48] = 0; dev_trim(brand); }
      DWORD threads = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS), cores = 0, len = 0;
      GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len);
      if (len) { char *buf = malloc(len);
          if (buf && GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf, &len))
              for (DWORD o = 0; o < len; ) { PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX e = (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf + o); cores++; if (!e->Size) break; o += e->Size; }
          free(buf); }
      int avx2 = 0, avx512 = 0;   /* CPUID leaf 7 (EBX bit 5 / 16), checked directly */
      if (__get_cpuid_count(7, 0, &eax, &ebx, &ecx, &edx)) { avx2 = (ebx >> 5) & 1; avx512 = (ebx >> 16) & 1; }
      DWORD mhz = dev_reg_dword(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", "~MHz");
      fprintf(stderr, "[device] CPU: %s, %lu cores / %lu threads, %lu MHz; AVX2 %s, AVX-512 %s\n", brand[0] ? brand : "?",
              (unsigned long)cores, (unsigned long)threads, (unsigned long)mhz,
              avx2 ? "yes" : "no", avx512 ? "yes" : "no"); }
    /* RAM and the page file */
    { MEMORYSTATUSEX m; memset(&m, 0, sizeof m); m.dwLength = sizeof m;
      if (GlobalMemoryStatusEx(&m))
          fprintf(stderr, "[device] RAM: %llu MB, %llu MB free now (%lu%% in use); commit limit %llu MB (RAM + page file)\n",
                  (unsigned long long)(m.ullTotalPhys >> 20), (unsigned long long)(m.ullAvailPhys >> 20), (unsigned long)m.dwMemoryLoad,
                  (unsigned long long)(m.ullTotalPageFile >> 20)); }
    /* GPUs (DXGI: name, IDs, dedicated / shared memory, driver version) */
    { HMODULE dx = LoadLibraryA("dxgi.dll");
      typedef HRESULT (WINAPI *cf_t)(REFIID, void **); cf_t cf = dx ? (cf_t)(void *)GetProcAddress(dx, "CreateDXGIFactory1") : NULL;
      static const GUID iid_factory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
      static const GUID iid_device = {0x54ec77fa, 0x1377, 0x44e6, {0x8c, 0x32, 0x88, 0xfd, 0x5f, 0x44, 0xc8, 0x4c}};
      IDXGIFactory1 *fac = NULL; int n = 0; char seen[8][192]; int nseen = 0;
      if (cf && SUCCEEDED(cf(&iid_factory1, (void **)&fac)) && fac) {
          IDXGIAdapter1 *ad = NULL;
          for (UINT i = 0; i < 8 && IDXGIFactory1_EnumAdapters1(fac, i, &ad) == S_OK; i++) {
              DXGI_ADAPTER_DESC1 d; memset(&d, 0, sizeof d);
              if (SUCCEEDED(IDXGIAdapter1_GetDesc1(ad, &d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                  char name[128]; if (!WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name, sizeof name, NULL, NULL)) strcpy(name, "?");
                  char key[192]; snprintf(key, sizeof key, "%s|%04x|%04x|%llu", name, (unsigned)d.VendorId, (unsigned)d.DeviceId, (unsigned long long)d.DedicatedVideoMemory);
                  int dup = 0; for (int k = 0; k < nseen; k++) if (!strcmp(seen[k], key)) dup = 1;
                  if (dup) { IDXGIAdapter1_Release(ad); ad = NULL; continue; }
                  if (nseen < 8) strcpy(seen[nseen++], key);
                  LARGE_INTEGER umd; char drv[48] = "?";
                  if (SUCCEEDED(IDXGIAdapter1_CheckInterfaceSupport(ad, &iid_device, &umd)))
                      snprintf(drv, sizeof drv, "%u.%u.%u.%u", (unsigned)(umd.HighPart >> 16), (unsigned)(umd.HighPart & 0xffff),
                               (unsigned)((unsigned long)umd.LowPart >> 16), (unsigned)(umd.LowPart & 0xffff));
                  fprintf(stderr, "[device] GPU %d: %s (vendor %04x device %04x), %llu MB dedicated, %llu MB shared, driver %s\n", n, name,
                          (unsigned)d.VendorId, (unsigned)d.DeviceId, (unsigned long long)(d.DedicatedVideoMemory >> 20),
                          (unsigned long long)(d.SharedSystemMemory >> 20), drv);
                  n++;
              }
              IDXGIAdapter1_Release(ad); ad = NULL;
          }
          IDXGIFactory1_Release(fac);
      }
      if (!n) fprintf(stderr, "[device] GPU: not listed (no DXGI)\n"); }
    /* displays: resolution and refresh rate of every attached screen */
    { DISPLAY_DEVICEA dd; memset(&dd, 0, sizeof dd); dd.cb = sizeof dd;
      for (DWORD i = 0; i < 8 && EnumDisplayDevicesA(NULL, i, &dd, 0); i++, dd.cb = sizeof dd) {
          if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;
          DEVMODEA dm; memset(&dm, 0, sizeof dm); dm.dmSize = sizeof dm;
          if (EnumDisplaySettingsA(dd.DeviceName, ENUM_CURRENT_SETTINGS, &dm))
              fprintf(stderr, "[device] display %s: %lux%lu at %lu Hz%s (%s)\n", dd.DeviceName, (unsigned long)dm.dmPelsWidth, (unsigned long)dm.dmPelsHeight,
                      (unsigned long)dm.dmDisplayFrequency, (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) ? ", primary" : "", dd.DeviceString);
      }
      HDC dc = GetDC(NULL); if (dc) { fprintf(stderr, "[device] desktop scaling: %d dpi\n", GetDeviceCaps(dc, LOGPIXELSX)); ReleaseDC(NULL, dc); } }
    /* the game folder's drive, power */
    { ULARGE_INTEGER fr, tot; char cwd[MAX_PATH] = ".";
      if (!GetCurrentDirectoryA(sizeof cwd, cwd)) strcpy(cwd, ".");
      if (GetDiskFreeSpaceExA(cwd, &fr, &tot, NULL))
          fprintf(stderr, "[device] disk (%.3s): %llu GB free of %llu GB\n", cwd, (unsigned long long)(fr.QuadPart >> 30), (unsigned long long)(tot.QuadPart >> 30));
      SYSTEM_POWER_STATUS ps;
      if (GetSystemPowerStatus(&ps)) {
          if (ps.BatteryFlag == 128) fprintf(stderr, "[device] power: mains (no battery)\n");
          else fprintf(stderr, "[device] power: %s, battery %u%%%s\n", ps.ACLineStatus == 1 ? "plugged in" : ps.ACLineStatus == 0 ? "on battery" : "unknown",
                       ps.BatteryLifePercent == 255 ? 0 : ps.BatteryLifePercent, ps.SystemStatusFlag & 1 ? ", battery saver on" : "");
      } }
    fflush(stderr);
}
#else
static void rt_log_device(void) {}
#endif
#ifndef _WIN32
#include <sys/resource.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
/* Linux/macOS: recompiled frames are larger than ARM ones, so the host threads need big stacks (the Windows build links with
 * --stack 256 MB). Raise RLIMIT_STACK and re-exec when permitted. */
static void lx_big_stack(char **argv) {
#ifdef __APPLE__
    const rlim_t want = 64ull << 20; struct rlimit rl;
#else
    const rlim_t want = 256ull << 20; struct rlimit rl;
#endif
    if (getenv("WZM_STACK_SET") || getrlimit(RLIMIT_STACK, &rl) != 0) return;
    if (rl.rlim_cur == RLIM_INFINITY || rl.rlim_cur >= want) return;
    if (rl.rlim_max != RLIM_INFINITY && rl.rlim_max < want) {
        if (rl.rlim_cur < rl.rlim_max) { rl.rlim_cur = rl.rlim_max; setrlimit(RLIMIT_STACK, &rl); }
        return;
    }
    rl.rlim_cur = want;
    if (setrlimit(RLIMIT_STACK, &rl) != 0) return;
    setenv("WZM_STACK_SET", "1", 1);
#ifdef __APPLE__
    char path[4096]; uint32_t sz = sizeof path;
    if (_NSGetExecutablePath(path, &sz) == 0) execv(path, argv);
#else
    execv("/proc/self/exe", argv);   /* returns only on failure: carry on with the small stack */
#endif
}
#endif
/* [envdef] (#0089, 2026-12-16) The options the launcher sets for the game, as defaults of a release build. Started without
 * the launcher (wzm.exe itself or "Start WZM.bat") the game had none of them: it stopped at the first call into the
 * protector's run-time code ("fatal: call to unknown address", a line that is harmless with the launcher), skipped the
 * app's start tasks and ended by itself after 60 s. A variable that is already set always wins. A dev build keeps the bare
 * defaults (the test scripts choose); WZM_DEFAULTS=1 / 0 switches this on / off in any build. */
static void env_defaults(void) {
    const char *e = getenv("WZM_DEFAULTS");
    if (e && *e ? !strcmp(e, "0") : WZM_DEV) return;
    extern const char *rt_setting(const char *, const char *, const char *);
    const char *d[][2] = { { "WZM_RUN_SECONDS", "100000000" }, { "WZM_ZONE_SURVIVE", "1" }, { "WZM_NET_BLOCK", "codefusion" },
#ifdef WZM_TARGET_452
        { "WZM_APP_TASKS", "0" },
#else
        { "WZM_APP_TASKS", "1" },
#endif
        { "WZM_NO_EXIT", "1" }, { "WZM_UNKNOWN_CALL", "skip" }, { "WZM_DUMP_INDEX", "0" }, { "WZM_OFFLINE", strcmp(rt_setting("launcher", "offline", "1"), "0") ? "1" : "0" } };
    char set[256] = ""; size_t o = 0;
    for (size_t i = 0; i < sizeof d / sizeof d[0]; i++) if (!getenv(d[i][0])) {
#ifdef _WIN32
        _putenv_s(d[i][0], d[i][1]);
#else
        setenv(d[i][0], d[i][1], 1);
#endif
        o += (size_t)snprintf(set + o, sizeof set - o, " %s=%s", d[i][0] + 4, d[i][1]); if (o >= sizeof set) o = sizeof set - 1;
    }
    if (set[0]) fprintf(stderr, "[boot] started without the launcher, its options are used:%s\n", set);
}
#ifdef __APPLE__
static int wzm_boot_main(int argc, char **argv);
typedef struct { int argc; char **argv; int rc; } MacBootArg;
static void *mac_boot_thread(void *p) {
    MacBootArg *a = (MacBootArg *)p;
    a->rc = wzm_boot_main(a->argc, a->argv);
    extern void rt_macos_window_stop(void);
    rt_macos_window_stop();
    return NULL;
}
int main(int argc, char **argv) {
#ifdef __APPLE__
    setenv("MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS", "1", 0);
    setenv("MVK_CONFIG_FULL_IMAGE_VIEW_SWIZZLE", "1", 0);
    setenv("MVK_CONFIG_TEXTURE_1D_AS_2D", "1", 0);
#endif
    if (argc >= 2 && !strcmp(argv[1], "--oldmap")) { extern int rt_oldmap_tool(int, char **); return rt_oldmap_tool(argc, argv); }
    MacBootArg ba = { argc, argv, 0 };
    pthread_t th; pthread_attr_t at; pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 64ull << 20);
    if (pthread_create(&th, &at, mac_boot_thread, &ba) != 0) return wzm_boot_main(argc, argv);
    pthread_attr_destroy(&at);
    extern void rt_macos_window_main_loop(void);
    rt_macos_window_main_loop();
    pthread_join(th, NULL);
    return ba.rc;
}
static int wzm_boot_main(int argc, char **argv) {
#else
int main(int argc, char **argv) {
#ifdef __APPLE__
    setenv("MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS", "1", 0);
    setenv("MVK_CONFIG_FULL_IMAGE_VIEW_SWIZZLE", "1", 0);
    setenv("MVK_CONFIG_TEXTURE_1D_AS_2D", "1", 0);
#endif
#endif
    /* (2026-12-10) CLASSIC MAPS: the launcher builds a converted map from its recipe with "wzm.exe --oldmap <plan> <status>" (oldmap_tool.c) */
    if (argc >= 2 && !strcmp(argv[1], "--oldmap")) { extern int rt_oldmap_tool(int, char **); return rt_oldmap_tool(argc, argv); }
#if !defined(_WIN32) && !defined(__APPLE__)
    lx_big_stack(argv);
#endif
    env_defaults();
    { extern void rt_pgo_start(void); rt_pgo_start(); }
    { extern void rt_prefetch_start(void); rt_prefetch_start(); }   /* warm the content files the boot opens (shims_io.c) */
    rt_log_device();   /* [device] lines: CPU, GPU, RAM, OS, screens, disk (before the CPU check, so an old CPU is in the log too) */
#if defined(__x86_64__) || defined(_M_X64)
    /* the translated game code is built for x86-64-v3 (build.py GEN_ARCH): stop with a clear message on older CPUs
     * instead of an illegal-instruction crash. This file itself is built for the baseline. */
    __builtin_cpu_init();
    if (!(__builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma") && __builtin_cpu_supports("bmi2"))) {
        const char *msg = "This build needs a CPU with AVX2, FMA and BMI2 (Intel Haswell / AMD Excavator or newer).";
        fprintf(stderr, "[boot] %s\n", msg);
#ifdef _WIN32
        MessageBoxA(NULL, msg, "Warzone Mobile (PC)", MB_OK | MB_ICONERROR);
#endif
        return 1;
    }
#endif
#ifdef _WIN32
    DeleteFileA("wzm_quit.flag");
    CloseHandle(CreateThread(NULL, 0, quit_watch, NULL, 0, NULL));
#else
    unlink("wzm_quit.flag");
    { pthread_t qt; if (pthread_create(&qt, NULL, quit_watch, NULL) == 0) pthread_detach(qt); }
#endif
    const char *img = argc > 1 ? argv[1] : "libgame.so";
    static uint64_t ctors[8192]; size_t nctor = 0;
    extern uint64_t (*rt_resolve_data_import)(const char *); extern uint64_t rt_data_import(const char *);
    rt_resolve_data_import = rt_data_import;
    extern void rt_install_syscalls(void); rt_install_syscalls();
    rt_install_crash_reporter();
    { extern void rt_console_start(void); rt_console_start(); extern void rt_imp_prof_init(void); rt_imp_prof_init(); }
    Ctx *c = rt_new_thread_ctx();
#ifdef WZM_TARGET_452
    /* Map and initialize libc++_shared.so BEFORE libgame.so so libgame's C++ data/vtable relocations resolve. */
    {   extern uint64_t rt_load_extra(Ctx *, const char *);
        rt_load_extra(c, "libc++_shared.so"); }
#endif
    rt_load_image(img, ctors, &nctor, 8192);
    fprintf(stderr, "[boot] image mapped at %#llx, %zu constructors\n", (unsigned long long)rt_img_base, nctor);
    static char *gargv[] = { "wzm", NULL }; static char *genv[] = { NULL };
    for (size_t i = 0; i < nctor; i++) {
        c->x[0] = 1; c->x[1] = (uint64_t)(uintptr_t)gargv; c->x[2] = (uint64_t)(uintptr_t)genv;
        c->x[30] = 0;
        if (getenv("WZM_TRACE")) fprintf(stderr, "[boot] constructor %zu/%zu at 0x%llx\n", i + 1, nctor, (unsigned long long)(ctors[i] - rt_img_base));
        rt_call(c, ctors[i]);
        if ((i + 1) % 100 == 0 || i + 1 == nctor) fprintf(stderr, "[boot] constructors %zu/%zu\n", i + 1, nctor);
    }
    fprintf(stderr, "[boot] stage 2 complete: all static constructors ran\n");
    /* stage 3: JNI_OnLoad with the emulated Java VM */
    extern void rt_jni_init(void); extern uint64_t rt_java_vm; extern uint64_t rt_find_export(const char *);
    rt_jni_init();
    /* MainActivity loads libvmpc.so with System.loadLibrary("vmpc"): run its initialisers and JNI_OnLoad, which keeps
     * the JavaVM for the protected functions in libzgslppm.so (loaded later, when the game first calls one of them) */
    {   extern uint64_t rt_load_extra(Ctx *, const char *); extern uint64_t rt_module_export(int, const char *);
        if (rt_load_extra(c, "libvmpc.so")) {
            uint64_t vm_onload = rt_module_export(2, "JNI_OnLoad");
            if (vm_onload) { c->x[0] = rt_java_vm; c->x[1] = 0; c->x[30] = 0; rt_call(c, vm_onload);
                             fprintf(stderr, "[boot] libvmpc.so JNI_OnLoad returned %#x\n", (unsigned)c->x[0]); }
        } }
    uint64_t onload = rt_find_export("JNI_OnLoad");
    if (!onload) { fprintf(stderr, "[boot] JNI_OnLoad not exported?\n"); return 1; }
    c->x[0] = rt_java_vm; c->x[1] = 0; c->x[30] = 0;
    rt_call(c, onload);
    fprintf(stderr, "[boot] stage 3 complete: JNI_OnLoad returned version %#x\n", (unsigned)c->x[0]);
#ifndef WZM_TARGET_452
    { extern void rt_crypto_selftest(Ctx *); rt_crypto_selftest(c); }
#endif
    extern int rt_nnatives;
    fprintf(stderr, "[boot] %d native methods registered\n", rt_nnatives);
#ifdef WZM_TARGET_452
    { const char *e = getenv("WZM_SHARD_MANIFEST");
      if (!(e && !strcmp(e, "0"))) {
          extern int rt_asset_to_guest_file(const char *, const char *);
          rt_asset_to_guest_file("shard/meta_archive", "/storage/emulated/0/Android/data/com.activision.callofduty.warzone/files/shard/meta_archive");
      } }
#else
    /* The asset pack ships the on-disc shard manifest as assets/shard/manifest.json and cdni_build_info, while the
     * engine opens them from its data folder (files/shard/...): put copies there, as the app does on a phone
     * (WZM_SHARD_MANIFEST=0 skips this). */
    { const char *e = getenv("WZM_SHARD_MANIFEST");
      if (!(e && !strcmp(e, "0"))) {
          extern int rt_asset_to_guest_file(const char *, const char *);
          static const char *const files[] = { "shard/manifest.json", "shard/cdni_build_info" };
          for (int i = 0; i < 2; i++) {
              char g[512]; snprintf(g, sizeof g, "/storage/emulated/0/Android/data/com.activision.callofduty.wzm310x/files/%s", files[i]);
              rt_asset_to_guest_file(files[i], g);
          }
      } }
#endif
#ifndef _WIN32
    rt_save_on_term();
#endif
    stage4(c);
    { extern void rt_pcache_save(void); rt_pcache_save(); extern void rt_log_flush(void); rt_log_flush(); }
    return 0;
}
