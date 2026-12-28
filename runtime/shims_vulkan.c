/* shims_vulkan.c - Vulkan for the recompiled game, answered by the host's Vulkan loader
 * (vulkan-1.dll on Windows, libvulkan.so.1 on Linux).
 *
 * Why this can be thin: Vulkan structures have the same layout on Android/arm64 and Windows/x64
 * (fixed-size integers, 64-bit pointers and handles, no `long`), and guest addresses are host addresses.
 * So structures pass through untouched; only the calling convention differs.
 *
 * Every function the game obtains (dlsym on libvulkan.so, vkGetInstanceProcAddr, vkGetDeviceProcAddr)
 * becomes a thunk that moves the AArch64 arguments (x0-x7, then the stack) into a host call. Calls with
 * float arguments get dedicated thunks. A few functions are wrapped:
 *  - vkCreateInstance / vkEnumerateInstanceExtensionProperties: VK_KHR_android_surface <-> VK_KHR_win32_surface,
 *    unsupported extensions and layers are dropped, debug-callback structures are taken out of pNext
 *  - vkCreateDevice: unsupported extensions are dropped and requested features are masked with what the
 *    GPU has (mobile games ask for things desktop GPUs lack, e.g. ASTC)
 *  - vkCreateAndroidSurfaceKHR: creates a Win32 surface for the game window (Linux: SDL_Vulkan_CreateSurface)
 *  - debug messengers / report callbacks: accepted but not created (the driver must never call guest code)
 *  - allocation callbacks (guest functions) are replaced by NULL everywhere. */
#include "rt.h"
#ifndef _WIN32
#include "linux_compat.h"   /* the few Win32 calls used outside the _WIN32 blocks (native Linux build) */
#endif
#include "rt_dev.h"
#include "overlay_vk.h"
#include "pso_async.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <pthread.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#define A(i) (c->x[i])
#define P(i) ((void *)(uintptr_t)c->x[i])
#define RET(v) (c->x[0] = (uint64_t)(int64_t)(v))
const char *rt_setting(const char *sec, const char *key, const char *def);   /* settings.c */

uint64_t rt_register_thunk_user(const char *name, void (*fn)(Ctx *), void *user);
void *rt_current_thunk_user(void);
void *rt_window_hwnd(void);

typedef int32_t VkResult;
typedef void *(*PFN_GIPA)(void *instance, const char *name);
typedef uint64_t (*G16)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t,
                        uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

/* structure types used here */
#define ST_INSTANCE_CREATE_INFO 1
#define ST_DEVICE_CREATE_INFO 3
#define ST_WIN32_SURFACE_CREATE_INFO 1000009000
#define ST_DEBUG_REPORT_CALLBACK_CREATE_INFO 1000011000
#define ST_DEBUG_UTILS_MESSENGER_CREATE_INFO 1000128004
#define ST_PHYSICAL_DEVICE_FEATURES_2 1000059000
#define VK_ERROR_INITIALIZATION_FAILED (-3)
#define VK_ERROR_EXTENSION_NOT_PRESENT (-7)

static void *vk_lib;
static PFN_GIPA host_gipa;
static int vk_log_calls;

static void *get_export(const char *name) {
#ifdef _WIN32
    return vk_lib ? (void *)GetProcAddress((HMODULE)vk_lib, name) : NULL;
#else
    return vk_lib ? dlsym(vk_lib, name) : NULL;
#endif
}
int rt_vk_init(void) {
    static int tried, ok;
    if (tried) return ok;
    tried = 1;
#if defined(_WIN32) && WZM_DEV
    {   /* [debug] renderdoc=1 (or WZM_RENDERDOC=1): load the RenderDoc capture layer of the portable RenderDoc in
         * _toolchain (what WZM-RDoc.bat does with environment variables); capture a frame with wzm_rdoc.flag */
        extern const char *rt_setting(const char *, const char *, const char *); const char *e = getenv("WZM_RENDERDOC");
        if (e ? atoi(e) : atoi(rt_setting("debug", "renderdoc", "0"))) {
            char exe[MAX_PATH], dir[MAX_PATH + 64]; DWORD n = GetModuleFileNameA(NULL, exe, sizeof exe);
            if (n && n < sizeof exe) { for (int up = 0; up < 3; up++) { char *sl = strrchr(exe, '\\'); if (sl) *sl = 0; }   /* ...\output\WZM\wzm.exe -> project folder */
                snprintf(dir, sizeof dir, "%s\\_toolchain\\renderdoc\\RenderDoc_1.45_64", exe);
                SetEnvironmentVariableA("VK_ADD_IMPLICIT_LAYER_PATH", dir); SetEnvironmentVariableA("ENABLE_VULKAN_RENDERDOC_CAPTURE", "1");
                fprintf(stderr, "[vk] RenderDoc capture layer requested from %s\n", dir); }
        }
    }
#endif
#ifdef _WIN32
    vk_lib = (void *)LoadLibraryA("vulkan-1.dll");
#elif defined(__APPLE__)
    /* MoltenVK reads NSProcessInfo environment snapshotted at process launch, so runtime
     * MVK_CONFIG_* tuning is passed via VK_EXT_layer_settings in h_create_instance(). */
    /* WZM_VULKAN_LIB names the library of a build made with --libs, whose computer may have no Homebrew. */
    const char *own = getenv("WZM_VULKAN_LIB");
    vk_lib = dlopen(own ? own : "libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL);
    if (!vk_lib) vk_lib = dlopen("/opt/homebrew/opt/vulkan-loader/lib/libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL);
    if (!vk_lib) vk_lib = dlopen("libMoltenVK.dylib", RTLD_NOW | RTLD_LOCAL);
    if (!vk_lib) vk_lib = dlopen("/opt/homebrew/opt/molten-vk/lib/libMoltenVK.dylib", RTLD_NOW | RTLD_LOCAL);
#else
    vk_lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
#endif
    if (vk_lib) host_gipa = (PFN_GIPA)get_export("vkGetInstanceProcAddr");
    ok = host_gipa != NULL;
    vk_log_calls = getenv("WZM_VK_LOG") != NULL;
    fprintf(stderr, "[vk] host Vulkan loader %s\n", ok ? "loaded" : "NOT FOUND (install a GPU driver with Vulkan support)");
    return ok;
}

/* Boot-time GPU memory probe (2026-12-05). /proc/meminfo is written (shims_io.c) before the game creates its Vulkan
 * device, and the game reads it once at boot to size its stream page pool. A player's PC with 1792 MB VRAM + 2773 MB
 * shared memory was told "11000 MB available"; on the second match load every 32 MB GPU block failed in every heap and
 * back in the front end the game stopped with DEV ERROR 12158. A throwaway instance reads the heaps of physical device
 * 0 (the game takes the first one: nothing here reorders them). vkCreateDevice later logs a warning if the game picked
 * another GPU. Returns 0 if there is no Vulkan. */
static uint32_t probe_vendor, probe_devid; static int probe_done;
/* Which GPU the game gets (2026-12-05). The game is made for phones (one GPU). Its Vulkan start-up (libgame 0x2e0d338)
 * reads the GPU list into room for one entry and then takes entry 0. On laptops with a built-in and a dedicated GPU
 * (Intel UHD + RTX 3050, …) the game stopped right there with "[guest] stack protector failure", and even otherwise
 * entry 0 is usually the weak built-in GPU. vkEnumeratePhysicalDevices (h_enum_phys) now hands the game exactly ONE
 * GPU, picked here: a dedicated GPU over a built-in one over anything else, then the most device-local memory.
 * [dozen] (#0095, 2026-12-16) Windows' "OpenCL, OpenGL, and Vulkan Compatibility Pack" adds the same GPU a second time as
 * "Microsoft Direct3D12 (<GPU name>)", a Vulkan layer on Direct3D 12 (Mesa Dozen). It reports all shared memory as its
 * own, so it won over the real driver of a built-in GPU, and the game crashed at start (its swapchain fails). It (and the
 * software "Microsoft Basic Render Driver") is taken only when there is no other GPU, or when the setting names it.
 * [vulkan] gpu = auto (default) | <index from the [vk] GPU list> | <part of the name, e.g. nvidia>; WZM_GPU overrides. */
static int gpu_pick(void **devs, uint32_t n, int log) {
    void (*gp)(void *, void *) = (void (*)(void *, void *))get_export("vkGetPhysicalDeviceProperties");
    void (*gmp)(void *, void *) = (void (*)(void *, void *))get_export("vkGetPhysicalDeviceMemoryProperties");
    if (!gp || !gmp || n == 0) return 0;
    static const int type_score[5] = { 1, 3, 4, 2, 0 };   /* other, integrated, discrete, virtual, cpu */
    static const char *type_name[5] = { "other", "built-in", "dedicated", "virtual", "software" };
    const char *e = getenv("WZM_GPU"); const char *want = e && *e ? e : rt_setting("vulkan", "gpu", "auto");
    int by_index = want[0] >= '0' && want[0] <= '9', idx = by_index ? atoi(want) : -1, by_name = !by_index && strcmp(want, "auto") && want[0];
    int best = 0; long long best_score = -1; char names[16][256]; uint32_t types[16];
    if (n > 16) n = 16;
    for (uint32_t i = 0; i < n; i++) {
        static uint8_t props[1024], mp[520];   /* deviceType @16, deviceName @20; heaps @264 {size, flags} */
        gp(devs[i], props); gmp(devs[i], mp);
        uint32_t t = *(uint32_t *)(props + 16); types[i] = t < 5 ? t : 0;
        snprintf(names[i], sizeof names[i], "%s", (const char *)props + 20);
        uint64_t local = 0; uint32_t nh = *(uint32_t *)(mp + 260);
        for (uint32_t h = 0; h < nh && h < 16; h++) if (*(uint32_t *)(mp + 272 + 16 * h) & 1) local += *(uint64_t *)(mp + 264 + 16 * h) >> 20;
        int ms = !strncmp(names[i], "Microsoft Direct3D12", 20) || !strncmp(names[i], "Microsoft Basic Render", 22);
        long long score = ms ? 0 : (1ll << 48 | (long long)type_score[types[i]] << 40 | (long long)local);
        if (by_index && (int)i == idx) score = 1ll << 50;
        if (by_name) { char a[256], b[256]; size_t k;
            for (k = 0; names[i][k] && k < 255; k++) { a[k] = (char)tolower((unsigned char)names[i][k]); }
            a[k] = 0;
            for (k = 0; want[k] && k < 255; k++) { b[k] = (char)tolower((unsigned char)want[k]); }
            b[k] = 0;
            if (strstr(a, b)) score = 1ll << 50; }
        if (score > best_score) { best_score = score; best = (int)i; }
        if (log) fprintf(stderr, "[vk] GPU %u: %s (%s, %llu MB device local)%s\n", i, names[i], type_name[types[i]], (unsigned long long)local, ms ? ": Direct3D 12 layer / software, only used when there is no other GPU" : "");
    }
    if (log) fprintf(stderr, "[vk] the game gets GPU %d only: %s (%s%s)\n", best, names[best], (by_index || by_name) ? "[vulkan] gpu = " : "the dedicated one first; [vulkan] gpu = <index or name> to choose",
                     (by_index || by_name) ? want : "");
    return best;
}
static int host_has_instance_ext(const char *n);
int rt_vk_probe_memory(uint64_t *devlocal_mb, uint64_t *usable_mb, char *name, size_t nn) {
    *devlocal_mb = *usable_mb = 0; if (nn) name[0] = 0;
    if (!rt_vk_init()) return 0;
    typedef int32_t (*PFN_CI)(const void *, const void *, void **);
    typedef int32_t (*PFN_EPD)(void *, uint32_t *, void **);
    typedef void (*PFN_GP)(void *, void *);
    typedef void (*PFN_DI)(void *, const void *);
    PFN_CI ci = (PFN_CI)get_export("vkCreateInstance"); PFN_EPD epd = (PFN_EPD)get_export("vkEnumeratePhysicalDevices");
    PFN_GP gp = (PFN_GP)get_export("vkGetPhysicalDeviceProperties"), gmp = (PFN_GP)get_export("vkGetPhysicalDeviceMemoryProperties");
    PFN_DI di = (PFN_DI)get_export("vkDestroyInstance");
    if (!ci || !epd || !gp || !gmp || !di) return 0;
    uint8_t ici[64]; memset(ici, 0, sizeof ici); *(int32_t *)ici = 1;   /* VkInstanceCreateInfo: no app info, layers or extensions */
#ifdef __APPLE__
    static const char *const apple_pe = "VK_KHR_portability_enumeration";
    if (host_has_instance_ext(apple_pe)) {   /* the Vulkan loader needs it, MoltenVK on its own does not know it */
        *(uint32_t *)(ici + 16) = 1u; /* VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR */
        *(uint32_t *)(ici + 48) = 1u;
        *(const char *const **)(ici + 56) = &apple_pe;
    }
#endif
    void *inst = NULL; if (ci(ici, NULL, &inst) != 0 || !inst) return 0;
    uint32_t n = 0; void *pd[16]; int ok = 0;
    if (epd(inst, &n, NULL) == 0 && n) { if (n > 16) n = 16; if (epd(inst, &n, pd) >= 0 && n) ok = 1; }
    if (ok) {
        static uint8_t props[1024], mp[520];   /* VkPhysicalDeviceProperties: vendorID 8, deviceID 12, deviceName 20 */
        int pick = gpu_pick(pd, n, 1);         /* the same GPU h_enum_phys will hand the game */
        gp(pd[pick], props); gmp(pd[pick], mp);
        probe_vendor = *(uint32_t *)(props + 8); probe_devid = *(uint32_t *)(props + 12); probe_done = 1;
        snprintf(name, nn, "%s", (const char *)props + 20);
        /* VkPhysicalDeviceMemoryProperties: typeCount 0, types[32] {flags, heap} 4, heapCount 260, heaps[16] {size, flags} 264 */
        uint32_t nt = *(uint32_t *)mp, nh = *(uint32_t *)(mp + 260), heaps_used = 0;
        for (uint32_t t = 0; t < nt && t < 32; t++) { uint32_t h = *(uint32_t *)(mp + 8 + 8 * t); if (h < 32) heaps_used |= 1u << h; }
        for (uint32_t h = 0; h < nh && h < 16; h++) {
            if (!(heaps_used >> h & 1)) continue;
            uint64_t mb = *(uint64_t *)(mp + 264 + 16 * h) >> 20;
            *usable_mb += mb; if (*(uint32_t *)(mp + 272 + 16 * h) & 1) *devlocal_mb += mb;
        }
    }
    di(inst, NULL);
    return ok;
}

/* ---------------- thunk table ---------------- */
enum { K_GENERIC, K_LINEWIDTH, K_DEPTHBIAS, K_DEPTHBOUNDS, K_SPECIAL };
typedef struct VkEnt { char *name; void *host; int kind, alloc_idx; void (*handler)(Ctx *); uint64_t thunk; struct VkEnt *next; long long calls; } VkEnt;
#define VK_HASH 4096
static VkEnt *vk_tab[VK_HASH];
static pthread_mutex_t vk_mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned vk_hash(const char *s, void *h) { unsigned x = 2166136261u; for (; *s; s++) x = (x ^ (uint8_t)*s) * 16777619u; return (x ^ (unsigned)((uintptr_t)h >> 4)) % VK_HASH; }

/* Allocation-callback argument position for every create/destroy/allocate/free function the game uses
 * (from the Vulkan API signatures). Only these are touched: a wrong guess would null a real argument. */
static const struct { const char *n; int i; } ALLOC_ARG[] = {
    {"vkCreateInstance", 1}, {"vkDestroyInstance", 1}, {"vkCreateDevice", 2}, {"vkDestroyDevice", 1},
    {"vkAllocateMemory", 2}, {"vkFreeMemory", 2},
    {"vkCreateBuffer", 2}, {"vkDestroyBuffer", 2}, {"vkCreateBufferView", 2}, {"vkDestroyBufferView", 2},
    {"vkCreateCommandPool", 2}, {"vkDestroyCommandPool", 2}, {"vkCreateComputePipelines", 4}, {"vkCreateGraphicsPipelines", 4},
    {"vkDestroyPipeline", 2}, {"vkCreateDescriptorPool", 2}, {"vkDestroyDescriptorPool", 2},
    {"vkCreateDescriptorSetLayout", 2}, {"vkDestroyDescriptorSetLayout", 2},
    {"vkCreateDescriptorUpdateTemplateKHR", 2}, {"vkDestroyDescriptorUpdateTemplateKHR", 2},
    {"vkCreateDescriptorUpdateTemplate", 2}, {"vkDestroyDescriptorUpdateTemplate", 2},
    {"vkCreateEvent", 2}, {"vkDestroyEvent", 2}, {"vkCreateFence", 2}, {"vkDestroyFence", 2},
    {"vkCreateFramebuffer", 2}, {"vkDestroyFramebuffer", 2}, {"vkCreateImage", 2}, {"vkDestroyImage", 2},
    {"vkCreateImageView", 2}, {"vkDestroyImageView", 2}, {"vkCreatePipelineCache", 2}, {"vkDestroyPipelineCache", 2},
    {"vkCreatePipelineLayout", 2}, {"vkDestroyPipelineLayout", 2}, {"vkCreateQueryPool", 2}, {"vkDestroyQueryPool", 2},
    {"vkCreateRenderPass", 2}, {"vkCreateRenderPass2KHR", 2}, {"vkCreateRenderPass2", 2}, {"vkDestroyRenderPass", 2},
    {"vkCreateSampler", 2}, {"vkDestroySampler", 2}, {"vkCreateSemaphore", 2}, {"vkDestroySemaphore", 2},
    {"vkCreateShaderModule", 2}, {"vkDestroyShaderModule", 2}, {"vkCreateSwapchainKHR", 2}, {"vkDestroySwapchainKHR", 2},
    {"vkDestroySurfaceKHR", 2}, {"vkCreateSamplerYcbcrConversion", 2}, {"vkDestroySamplerYcbcrConversion", 2},
    {"vkCreateSamplerYcbcrConversionKHR", 2}, {"vkDestroySamplerYcbcrConversionKHR", 2},
    {NULL, 0} };
static int alloc_index(const char *n) { for (int i = 0; ALLOC_ARG[i].n; i++) if (!strcmp(ALLOC_ARG[i].n, n)) return ALLOC_ARG[i].i; return -1; }

static void h_generic(Ctx *c);
static void h_linewidth(Ctx *c);
static void h_depthbias(Ctx *c);
static void h_bind_pipeline(Ctx *c);
static void h_create_render_pass(Ctx *c);
static void h_draw(Ctx *c);
static void h_begin_rp(Ctx *c);
static void h_begin_rendering(Ctx *c);
static void h_end_rp(Ctx *c);
static void mbg_rp_note(uint64_t rp, uint64_t ci, int v2); static int mbg_live_now(void); static void mbg_ldr_note(uint64_t rp, uint64_t ci, int v2);
static void mbg_view_note(uint64_t view, uint64_t image, uint32_t fmt); static void h_create_framebuffer(Ctx *c);
typedef struct MbgRp MbgRp; static MbgRp *mbg_pre_begin(uint64_t cmd, uint64_t rp, uint32_t w, uint32_t contents); static void mbg_in_pass(uint64_t cmd, MbgRp *r, const uint32_t *area);
static void mbg_ldr_begin(uint64_t cmd, uint64_t rp, const uint32_t *area); static volatile int mbg_pend; static void mbg_barrier_note(uint64_t img, uint32_t layout); static void mbg_barrier_note2(uint64_t img, uint32_t from, uint32_t to, int v2); static void h_pipeline_barrier2(Ctx *c); static void mbg_after_end(uint64_t cmd); static void trk_graphics_pipe(uint64_t cmd, uint64_t pipe);
static void trk_graphics_sets(uint64_t cmd, uint64_t layout, uint32_t first, uint32_t n, const void *sets, uint32_t nd, const void *dyn); static void trkg_clear(uint64_t cmd);
static void h_set_viewport(Ctx *c); static void h_set_scissor(Ctx *c);
static void fx_rp_note(uint64_t rp, uint64_t ci, int v2); static void fx_begin(uint64_t cmd, uint64_t rp, uint64_t fb, const uint32_t *area); static void fx_end(uint64_t cmd);   /* [fsr4] */
static void pcfg_swapchain(uint32_t *u, const uint32_t *caps, uint32_t game_w, uint32_t game_h); static void pcfg_swapchain_made(uint32_t gw, uint32_t gh, uint32_t fmt, uint32_t pmode);   /* [pcfg] */
static void fx_barrier_note(uint64_t img, uint32_t from, uint32_t to); static void fx_img_note(uint64_t img, uint32_t fmt, uint32_t usage, uint32_t w, uint32_t h); static void fx_pipe_note(uint64_t pipe, const char *name); static void h_fx_dispatch(Ctx *c); static void fx_bind_note(uint64_t cmd, uint64_t pipe);
static void fx_forget_image(uint64_t img); static void fx_forget_view(uint64_t view); static void mbg_forget_image(uint64_t img); static void mbg_forget_view(uint64_t view);   /* [fsr4live] the game destroyed it: drop what we keep for it */
static void h_fsr(Ctx *c);
static void h_depthbounds(Ctx *c);
static void h_gipa(Ctx *c);
static void h_gdpa(Ctx *c);
static void h_create_instance(Ctx *c);
static void h_enum_inst_ext(Ctx *c);
static void h_create_device(Ctx *c);
static void h_enum_phys(Ctx *c);
static void h_android_surface(Ctx *c);
static void h_fake_create(Ctx *c);
static void h_noop(Ctx *c);
static void h_create_swapchain(Ctx *c);
static void h_fmt_props(Ctx *c);
static void h_img_fmt_props(Ctx *c);
static void h_create_image(Ctx *c);
static void h_alloc_memory(Ctx *c);
static void h_create_sampler(Ctx *c);
static volatile int dref_op;
static void (*astc_handler(const char *name))(Ctx *);

/* guest-callable address for `name` backed by host function `host` (NULL only for functions we answer ourselves) */
static uint64_t thunk_for(const char *name, void *host) {
    void (*h)(Ctx *) = h_generic; int kind = K_GENERIC;
    if (!strcmp(name, "vkCreateAndroidSurfaceKHR")) { h = h_android_surface; kind = K_SPECIAL; host = NULL; }
    else if (!strcmp(name, "vkCreateDebugUtilsMessengerEXT") || !strcmp(name, "vkCreateDebugReportCallbackEXT")) { h = h_fake_create; kind = K_SPECIAL; host = NULL; }
    else if (!strcmp(name, "vkDestroyDebugUtilsMessengerEXT") || !strcmp(name, "vkDestroyDebugReportCallbackEXT") ||
             !strcmp(name, "vkDebugReportMessageEXT") || !strcmp(name, "vkSubmitDebugUtilsMessageEXT")) { h = h_noop; kind = K_SPECIAL; host = NULL; }
    else {
        if (!host) return 0;
        if (!strcmp(name, "vkGetInstanceProcAddr")) { h = h_gipa; kind = K_SPECIAL; }
        else if (!strcmp(name, "vkGetDeviceProcAddr")) { h = h_gdpa; kind = K_SPECIAL; }
        else if (!strcmp(name, "vkCreateInstance")) { h = h_create_instance; kind = K_SPECIAL; }
        else if (!strcmp(name, "vkEnumerateInstanceExtensionProperties")) { h = h_enum_inst_ext; kind = K_SPECIAL; }
        else if (!strcmp(name, "vkCreateDevice")) { h = h_create_device; kind = K_SPECIAL; }
        else if (!strcmp(name, "vkEnumeratePhysicalDevices")) { h = h_enum_phys; kind = K_SPECIAL; }
        else if (!strcmp(name, "vkCreateSwapchainKHR")) { h = h_create_swapchain; kind = K_SPECIAL; }
        else if (astc_handler(name)) { h = astc_handler(name); kind = K_SPECIAL; }
        else if (!strcmp(name, "vkGetPhysicalDeviceFormatProperties")) { h = h_fmt_props; kind = K_SPECIAL; }
        else if (!strcmp(name, "vkGetPhysicalDeviceImageFormatProperties")) h = h_img_fmt_props;
        else if (!strcmp(name, "vkCreateImage")) { h = h_create_image; kind = K_SPECIAL; }
        else if (!strcmp(name, "vkAllocateMemory")) { h = h_alloc_memory; kind = K_SPECIAL; }
        else if (!strcmp(name, "vkCreateSampler")) { h = h_create_sampler; kind = K_SPECIAL; }
        else if (!strcmp(name, "vkCmdBindPipeline")) { h = h_bind_pipeline; kind = K_SPECIAL; }
        else if (!strcmp(name, "vkCreateRenderPass") || !strcmp(name, "vkCreateRenderPass2") || !strcmp(name, "vkCreateRenderPass2KHR")) h = h_create_render_pass;
        else if (!strncmp(name, "vkCmdDraw", 9)) h = h_draw;
        else if (!strcmp(name, "vkCmdBeginRenderPass") || !strcmp(name, "vkCmdBeginRenderPass2") || !strcmp(name, "vkCmdBeginRenderPass2KHR")) h = h_begin_rp;
        else if (!strcmp(name, "vkCmdBeginRendering") || !strcmp(name, "vkCmdBeginRenderingKHR")) h = h_begin_rendering;
        else if (!strcmp(name, "vkCmdEndRenderPass") || !strcmp(name, "vkCmdEndRenderPass2") || !strcmp(name, "vkCmdEndRenderPass2KHR") || !strcmp(name, "vkCmdEndRendering") || !strcmp(name, "vkCmdEndRenderingKHR")) h = h_end_rp;
        else if (!strcmp(name, "vkCmdSetLineWidth")) { h = h_linewidth; kind = K_LINEWIDTH; }
        else if (!strcmp(name, "vkCmdSetDepthBias")) { h = h_depthbias; kind = K_DEPTHBIAS; }
        else if (!strcmp(name, "vkCmdSetDepthBounds")) { h = h_depthbounds; kind = K_DEPTHBOUNDS; }
        else if (!strcmp(name, "vkCmdSetFragmentShadingRateKHR")) h = h_fsr;
    }
    pthread_mutex_lock(&vk_mu);
    unsigned k = vk_hash(name, host);
    for (VkEnt *e = vk_tab[k]; e; e = e->next)
        if (e->host == host && !strcmp(e->name, name)) { pthread_mutex_unlock(&vk_mu); return e->thunk; }
    VkEnt *e = calloc(1, sizeof *e);
    e->name = strdup(name); e->host = host; e->kind = kind; e->handler = h; e->alloc_idx = alloc_index(name);
    e->thunk = rt_register_thunk_user(e->name, h, e);
    e->next = vk_tab[k]; vk_tab[k] = e;
    pthread_mutex_unlock(&vk_mu);
    return e->thunk;
}
uint64_t rt_vk_dlsym(const char *name) {          /* dlsym(dlopen("libvulkan.so"), name) */
    if (!rt_vk_init() || strncmp(name, "vk", 2)) return 0;
    return thunk_for(name, get_export(name));
}

/* ---------------- calls ---------------- */
static VkEnt *ENT(void) { return (VkEnt *)rt_current_thunk_user(); }
static void strip_allocator(VkEnt *e, uint64_t *a) {
    if (e->alloc_idx >= 0 && a[e->alloc_idx]) {
        static int said; if (said++ < 5) fprintf(stderr, "[vk] %s: guest allocation callbacks replaced by the driver's own\n", e->name);
        a[e->alloc_idx] = 0;
    }
}
/* [dev] WZM_DISPTRACE=<text>: compute pipelines whose entry point name contains <text> are remembered, and their
 * dispatches log the group counts and the guest call chain (frame records x29 -> {prev, lr}); first 60 distinct chains,
 * then every 500th dispatch. For finding the CPU code that feeds a GPU pass (Luxury visible-surface list). */
static uint64_t trk_cpipe(uint64_t cmd);
static const char *dt_sub(void) { static int i; static const char *s; if (!i) { s = getenv("WZM_DISPTRACE"); if (s && !*s) s = NULL; i = 1; } return s; }
static uint64_t dt_pipes[64]; static volatile int dt_np; static int dt_names;
static void dt_note_pipe(uint64_t pipe, const char *name) {
    if (!dt_sub() || !name || !pipe) return;
    if (dt_names < 12) { dt_names++; fprintf(stderr, "[disptrace] compute entry point \"%.80s\"\n", name); }
    if (strstr(name, dt_sub()) && dt_np < 64) { dt_pipes[dt_np] = pipe; dt_np++; fprintf(stderr, "[disptrace] pipeline %#llx = %.80s\n", (unsigned long long)pipe, name); fflush(stderr); }
}
static void dt_dispatch(Ctx *c, const char *nm, const uint64_t *a) {
    uint64_t p = trk_cpipe(a[0]); int hit = 0; for (int i = 0; i < dt_np; i++) if (dt_pipes[i] == p) hit = 1;
    if (!hit) return;
    extern uint64_t rt_img_base; extern uint64_t rt_img_size_get(void); uint64_t isz = rt_img_size_get(); char chain[400]; int o = 0; uint64_t fp = c->x[29], hh = 1469598103934665603ull;
    o += snprintf(chain + o, sizeof chain - o, " lr 0x%llx", (unsigned long long)(c->x[30] - rt_img_base)); hh = (hh ^ c->x[30]) * 1099511628211ull;
    for (int k = 0; k < 14 && fp && !(fp & 7); k++) {
        if (IsBadReadPtr((void *)(uintptr_t)fp, 16)) break;
        uint64_t lr = ((uint64_t *)(uintptr_t)fp)[1], nfp = ((uint64_t *)(uintptr_t)fp)[0];
        if (lr >= rt_img_base && lr < rt_img_base + isz && o < (int)sizeof chain - 24) { o += snprintf(chain + o, sizeof chain - o, " <- 0x%llx", (unsigned long long)(lr - rt_img_base)); hh = (hh ^ lr) * 1099511628211ull; }
        if (nfp <= fp) break; fp = nfp;
    }
    static uint64_t seen[64]; static int nseen; static long long tot; int nw = 1;
    for (int i = 0; i < nseen; i++) if (seen[i] == hh) nw = 0;
    if (nw && nseen < 64) seen[nseen++] = hh;
    tot++;
    if ((nw && nseen <= 60) || tot % 500 == 0) { fprintf(stderr, "[disptrace] #%lld %s(%llu, %llu, %llu) pipe %#llx x19..x22 %#llx %#llx %#llx %#llx;%s\n", tot, nm, (unsigned long long)a[1], (unsigned long long)a[2], (unsigned long long)a[3], (unsigned long long)p,
        (unsigned long long)c->x[19], (unsigned long long)c->x[20], (unsigned long long)c->x[21], (unsigned long long)c->x[22], chain); fflush(stderr); }
}
static void h_generic(Ctx *c) {
    VkEnt *e = ENT();
    uint64_t a[16];
    for (int i = 0; i < 8; i++) a[i] = c->x[i];
    for (int i = 0; i < 8; i++) a[8 + i] = ld64(c->sp + 8 * (uint64_t)i);   /* arguments 9.. are on the guest stack, 8 bytes each */
    strip_allocator(e, a);
    e->calls++;                                     /* diagnostics only (wzm_dynstate.flag); races are harmless */
    if (vk_log_calls) fprintf(stderr, "[vk] %s(%#llx, %#llx, %#llx, %#llx)\n", e->name, (unsigned long long)a[0], (unsigned long long)a[1], (unsigned long long)a[2], (unsigned long long)a[3]);
    if (dt_np && e->name[5] == 'D' && e->name[6] == 'i' && e->name[7] == 's') dt_dispatch(c, e->name, a);
    c->x[0] = ((G16)e->host)(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11], a[12], a[13], a[14], a[15]);
}
static void h_linewidth(Ctx *c)   { ENT()->calls++; ((void (*)(uint64_t, float))ENT()->host)(c->x[0], c->v[0].f[0]); }
/* Depth bias. Phones render with a 24-bit fixed-point depth buffer; desktop AMD GPUs have none with stencil, so the game
 * uses D32_SFLOAT_S8. The constant depth bias is counted in units of the format's resolution: 2^-24 for D24, but
 * 2^(e-23) for a float depth near 2^e, i.e. far smaller for the small reversed-Z depths of nearby objects. Overlay
 * layers (skin detail, dirt, gear decals) offset by a bias tuned for D24 then fight with the surface under them:
 * shifting black/beige patches on operators. [graphics] depth_bias_scale multiplies the constant factor (live).
 * Shadow maps are D16 (unaffected by the float issue) but share the scale for now. */
static float bias_scale(void) {
    static int gen = -1; static float sc = 1.0f;
    extern int rt_settings_gen(void); extern const char *rt_setting(const char *, const char *, const char *);
    int g = rt_settings_gen();
    if (g != gen) { gen = g; const char *e = getenv("WZM_DEPTH_BIAS_SCALE"); if (!e) e = rt_setting("graphics", "depth_bias_scale", "1"); sc = (float)atof(e); if (!(sc > 0)) sc = 1.0f; }
    return sc;
}
/* Live depth bias ([graphics] depth_bias_live=1, WZM_DEPTH_BIAS_LIVE=1; a tuning aid). Pipelines with a static depth
 * bias get it as dynamic state instead, and every vkCmdBindPipeline of one is followed by vkCmdSetDepthBias with the
 * pipeline's own values adjusted by the live settings:
 *   constant' = constant * depth_bias_scale + depth_bias_add * sign,  slope' = slope * depth_slope_scale
 * (sign = the sign of the slope factor, or of the constant when the slope is 0). */
typedef struct { uint64_t pipe; float c, cl, s; int on; uint32_t flags; } BiasEnt;                /* on: 1 live bias, 2 live depth-match tolerance */   /* on: live bias; flags: PF_* (draw filter) */
#define BIAS_TAB (1u << 15)
static BiasEnt bias_tab[BIAS_TAB]; static pthread_mutex_t bias_tab_mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned bias_slot(uint64_t p) { return (unsigned)((p * 0x9e3779b97f4a7c15ull) >> 49) & (BIAS_TAB - 1); }
/* Pipeline classes for the draw filter (a diagnosis aid): [debug] skip_flags = mask of PF_* bits skips every draw of
 * a pipeline having one of them; [debug] skip_cmp = depth compare op + 1 (0 = off) skips pipelines testing with it.
 * Both are live (wzm_setting.flag). wzm_dynstate.flag lists the classes. */
enum { PF_A2C = 1, PF_BLEND = 2, PF_BIAS = 4, PF_CMP_SHIFT = 3, PF_DTEST = 64, PF_DWRITE = 128, PF_STENCIL = 256, PF_NOCOLOR = 512, PF_MSAA = 1024, PF_CULLNONE = 2048, PF_KNOWN = 4096 };
static uint32_t pipe_flags(const uint8_t *ci) {
    uint32_t f = PF_KNOWN;
    const uint8_t *r = (const uint8_t *)(uintptr_t)*(const uint64_t *)(ci + 64), *ms = (const uint8_t *)(uintptr_t)*(const uint64_t *)(ci + 72);
    const uint8_t *dsx = (const uint8_t *)(uintptr_t)*(const uint64_t *)(ci + 80), *cb = (const uint8_t *)(uintptr_t)*(const uint64_t *)(ci + 88);
    if (r) { if (*(const uint32_t *)(r + 40)) f |= PF_BIAS; if (!*(const uint32_t *)(r + 32)) f |= PF_CULLNONE; }
    if (ms) { if (*(const uint32_t *)(ms + 40)) f |= PF_A2C; if (*(const uint32_t *)(ms + 20) > 1) f |= PF_MSAA; }
    if (dsx) { if (*(const uint32_t *)(dsx + 20)) f |= PF_DTEST | ((*(const uint32_t *)(dsx + 28) & 7) << PF_CMP_SHIFT); if (*(const uint32_t *)(dsx + 24)) f |= PF_DWRITE; if (*(const uint32_t *)(dsx + 36)) f |= PF_STENCIL; }
    int color = 0;
    if (cb) { uint32_t na = *(const uint32_t *)(cb + 28); const uint8_t *at = (const uint8_t *)(uintptr_t)*(const uint64_t *)(cb + 32);
              for (uint32_t i = 0; at && i < na; i++) { if (*(const uint32_t *)(at + 32ull * i)) f |= PF_BLEND; if (*(const uint32_t *)(at + 32ull * i + 28)) color = 1; } }
    if (!color) f |= PF_NOCOLOR;
    return f;
}
static struct { uint32_t f, zfmt; long long n; } pf_hist[160]; static int pf_nhist;
/* render pass -> its depth attachment format (which depth buffer a pipeline class draws into: shadow map or scene) */
static struct { uint64_t rp; uint32_t zfmt; } rp_tab[16384]; static int rp_n; static pthread_mutex_t rp_mu = PTHREAD_MUTEX_INITIALIZER;
static uint32_t rp_zfmt(uint64_t rp) { uint32_t f = 0; pthread_mutex_lock(&rp_mu); for (int i = rp_n - 1; i >= 0; i--) if (rp_tab[i].rp == rp) { f = rp_tab[i].zfmt; break; } pthread_mutex_unlock(&rp_mu); return f; }
static uint32_t d24_fmt(uint32_t f); static int r32_on(void);
static void h_create_render_pass(Ctx *c) {   /* (device, pCreateInfo, pAllocator, pRenderPass); sType 38 = v1, 1000109004 = v2 */
    uint64_t ci0 = A(1), out0 = A(3);
    int v2 = ld32(ci0) != 38; uint32_t na = ld32(ci0 + 20), zf = 0; uint64_t at = ld64(ci0 + 24);
    uint64_t patched[8]; uint32_t pold[8]; int np = 0;     /* attachments created in another format (125 -> 126, 76 -> 100) */
    for (uint32_t i = 0; at && i < na && np < 8; i++) { uint64_t fa = v2 ? at + 56ull * i + 20 : at + 36ull * i + 4; uint32_t f0 = ld32(fa), f1 = f0;
        if (f0 == 125 && d24_fmt(125) != 125) f1 = d24_fmt(125); else if (f0 == 76 && r32_on()) f1 = 100;
        if (f1 != f0) { st32(fa, f1); pold[np] = f0; patched[np++] = fa; } }
    /* main menu picture (mbg_after_end): the scene shading pass (depth loaded from the depth pre-pass) writes the depth of
     * the operator's gear and weapon itself but does not keep it (store op none); our pass tests against it afterwards, so
     * that pass keeps its depth. The game creates these render passes once at start-up, before the menu says whether the
     * picture is on, so this does not depend on [ui] menu_bg_live (storing one depth buffer a frame costs next to nothing). */
    if (at && na == 2) {
        uint32_t f0 = v2 ? ld32(at + 20) : ld32(at + 4), f1 = v2 ? ld32(at + 56 + 20) : ld32(at + 36 + 4);
        if ((f0 == 122 && (f1 == 129 || f1 == 130)) || (f1 == 122 && (f0 == 129 || f0 == 130)))
            for (uint32_t i = 0; i < 2 && np < 6; i++) { uint64_t a = v2 ? at + 56ull * i : at + 36ull * i;
                uint32_t f = ld32(a + (v2 ? 20 : 4)); if (f == 122 || ld32(a + (v2 ? 28 : 12)) != 0) continue;   /* depth loaded (LOAD) only */
                uint64_t so[2] = { a + (v2 ? 32 : 16), a + (v2 ? 40 : 24) };
                static int nlog; if (nlog < 6) { nlog++; fprintf(stderr, "[menubg] scene pass depth: load %u store %u, stencil load %u store %u -> store\n", ld32(a + (v2 ? 28 : 12)), ld32(so[0]), ld32(a + (v2 ? 36 : 20)), ld32(so[1])); fflush(stderr); }
                for (int k = 0; k < 2; k++) { uint32_t o = ld32(so[k]); if (o != 0) { st32(so[k], 0); pold[np] = o; patched[np++] = so[k]; } } }
    }
    h_generic(c);
    for (int i = 0; i < np; i++) st32(patched[i], pold[i]);
    if (c->x[0] != 0) return;
    c->x[1] = ci0; c->x[3] = out0;
    for (uint32_t i = 0; at && i < na; i++) { uint32_t f = v2 ? ld32(at + 56ull * i + 20) : ld32(at + 36ull * i + 4); if (f >= 124 && f <= 130) zf = f; }
    pthread_mutex_lock(&rp_mu);
    { uint64_t rp = ld64(A(3)); int k = 0; while (k < rp_n && rp_tab[k].rp != rp) k++;   /* the driver gives handles of destroyed ones again: the same place */
      if (k < 16384) { rp_tab[k].rp = rp; rp_tab[k].zfmt = zf; if (k == rp_n) rp_n++; } }
    pthread_mutex_unlock(&rp_mu);
    mbg_rp_note(ld64(A(3)), ci0, v2); mbg_ldr_note(ld64(A(3)), ci0, v2); fx_rp_note(ld64(A(3)), ci0, v2);
}
static __thread uint64_t tl_cmd; static __thread uint32_t tl_pflags;      /* pipeline class last bound on this thread's command buffer */
static int rp_index; static __thread uint64_t tl_rp_cmd; static __thread int tl_rp_idx = -1; static int skip_rp_v = -1;
static uint32_t skip_flags_v, skip_exact_v, skip_all_v; static int skip_cmp_v; static long long skipped_draws;
static void skip_tune(void) {
    if (!WZM_DEV) return;   /* draw-skip test switches: development only */
    static int gen = -1; extern int rt_settings_gen(void); extern const char *rt_setting(const char *, const char *, const char *);
    int g = rt_settings_gen();
    if (g != gen) { gen = g; skip_flags_v = (uint32_t)strtoul(rt_setting("debug", "skip_flags", "0"), NULL, 0); skip_cmp_v = atoi(rt_setting("debug", "skip_cmp", "0"));
                    skip_exact_v = (uint32_t)strtoul(rt_setting("debug", "skip_exact", "0xffffffff"), NULL, 0);     /* one class exactly, as listed by wzm_dynstate.flag */
                    skip_all_v = (uint32_t)strtoul(rt_setting("debug", "skip_all", "0"), NULL, 0);
                    skip_rp_v = atoi(rt_setting("debug", "skip_rp", "-1")); }                /* classes having all these bits */
}
/* One-frame trace (wzm_trace.flag -> wzm_trace.txt): render pass begins (depth format, area) and runs of draws per
 * pipeline class, in the order they were recorded, with the command buffer of each. */
typedef struct { uint64_t cmd, a; uint32_t type, f, n, w, h; unsigned long long sum; } TrEv;   /* type 1 begin, 2 draws, 3 end */
volatile int rt_trace_request; static volatile int trace_on;
static TrEv *tr_ev; static int tr_n; enum { TR_MAX = 60000 }; static pthread_mutex_t tr_mu = PTHREAD_MUTEX_INITIALIZER;
static void tr_add(uint64_t cmd, uint32_t type, uint64_t a, uint32_t f, uint32_t w, uint32_t h, unsigned long long cnt) {
    pthread_mutex_lock(&tr_mu);
    if (!tr_ev) tr_ev = calloc(TR_MAX, sizeof *tr_ev);
    if (type == 2) for (int i = tr_n - 1; i >= 0 && i > tr_n - 64; i--) if (tr_ev[i].cmd == cmd) {      /* extend this buffer's run */
        if (tr_ev[i].type == 2 && tr_ev[i].f == f && tr_ev[i].a == a) { tr_ev[i].n++; tr_ev[i].sum += cnt; pthread_mutex_unlock(&tr_mu); return; }
        break; }
    if (tr_n < TR_MAX) { TrEv *e = &tr_ev[tr_n++]; e->cmd = cmd; e->type = type; e->a = a; e->f = f; e->n = 1; e->w = w; e->h = h; e->sum = cnt; }
    pthread_mutex_unlock(&tr_mu);
}
static void tr_frame(void) {   /* called at every present */
    __atomic_store_n(&rp_index, 0, __ATOMIC_RELAXED);
    if (trace_on) {
        trace_on = 0; pthread_mutex_lock(&tr_mu);
        FILE *f = fopen("wzm_trace.txt", "w");
        if (f) { fprintf(f, "# %d events; render passes known %d\n", tr_n, rp_n);
            for (int i = 0; i < tr_n; i++) { TrEv *e = &tr_ev[i];
                if (e->type == 1) fprintf(f, "cmd %llx BEGIN #%u rp %llx depth %u area %ux%u\n", (unsigned long long)e->cmd, e->f >> 16, (unsigned long long)e->a, e->f & 0xffff, e->w, e->h);
                else if (e->type == 2) fprintf(f, "cmd %llx   class %#x pipe %llx draws %u elems %llu\n", (unsigned long long)e->cmd, e->f & ~PF_KNOWN, (unsigned long long)e->a, e->n, e->sum);
                else fprintf(f, "cmd %llx END\n", (unsigned long long)e->cmd); }
            fclose(f); }
        tr_n = 0; pthread_mutex_unlock(&tr_mu); fprintf(stderr, "[trace] frame written to wzm_trace.txt\n");
    } else if (rt_trace_request) { rt_trace_request = 0; pthread_mutex_lock(&tr_mu); tr_n = 0; pthread_mutex_unlock(&tr_mu); trace_on = 1; }
}
static __thread uint64_t tl_pipe;
#ifdef __APPLE__
static __thread int tl_records;   /* this thread records render passes: it must not wait for a compiler */
static int pso_bind(uint64_t cmd, uint64_t *pipe); static int pso_skip_draw(uint64_t cmd);
#endif
/* [debug] skip_rp = n (live): the draws of the n-th render pass begun in a frame are skipped (n as listed by the
 * trace; -1 = off). Its target then keeps its old content. */
static __thread uint64_t tl_mbg_cmd, tl_mbg_rp, tl_mbg_fb; static __thread uint32_t tl_mbg_area[4];
static void h_begin_rp(Ctx *c) {
#ifdef __APPLE__
    tl_records = 1;
#endif
    tl_mbg_cmd = c->x[0]; tl_mbg_rp = ld64(A(1) + 16); tl_mbg_fb = ld64(A(1) + 24); memcpy(tl_mbg_area, (const void *)(uintptr_t)(A(1) + 32), 16);
    tl_rp_cmd = c->x[0]; tl_rp_idx = __atomic_fetch_add(&rp_index, 1, __ATOMIC_RELAXED);   /* vkCmdBeginRenderPass / 2 (cmd, VkRenderPassBeginInfo: renderPass 16, framebuffer 24, renderArea 32) */
    if (trace_on) { uint64_t rp = ld64(A(1) + 16); tr_add(c->x[0], 1, rp, rp_zfmt(rp) | ((uint32_t)tl_rp_idx << 16), ld32(A(1) + 40), ld32(A(1) + 44), 0); }
    uint64_t cmd = c->x[0]; const char *nm = ENT()->name; int v2 = nm[strlen(nm) - 1] == '2' || strstr(nm, "2KHR") != NULL;
    uint32_t contents = v2 ? (A(2) ? ld32(A(2) + 16) : 0) : (uint32_t)A(2);
    MbgRp *mr = mbg_pre_begin(cmd, tl_mbg_rp, tl_mbg_area[2], contents);
    if (!mr && mbg_pend == 1) mbg_ldr_begin(cmd, tl_mbg_rp, tl_mbg_area);
    uint32_t area[4]; memcpy(area, tl_mbg_area, 16);
    fx_begin(cmd, tl_mbg_rp, tl_mbg_fb, area);   /* [fsr4] which pass this is (notes only) */
    h_generic(c);
    if (mr) mbg_in_pass(cmd, mr, area);
}
static void h_begin_rendering(Ctx *c) {   /* vkCmdBeginRendering (cmd, VkRenderingInfo: renderArea 20, pDepthAttachment 56) */
    if (trace_on) tr_add(c->x[0], 1, 0, ld64(A(1) + 56) ? 999 : 0, ld32(A(1) + 28), ld32(A(1) + 32), 0);
    h_generic(c);
}
static void h_end_rp(Ctx *c) { uint64_t cmd = c->x[0]; if (trace_on) tr_add(cmd, 3, 0, 0, 0, 0, 0); h_generic(c); mbg_after_end(cmd); fx_end(cmd); }   /* (h_generic leaves the return value in x0) */
static void h_draw(Ctx *c) {   /* vkCmdDraw*, first argument = command buffer */
#ifdef __APPLE__
    if (pso_skip_draw(c->x[0])) return;
#endif
    if (trace_on) { const char *nm = ENT()->name; int ind = strstr(nm, "Indirect") != NULL;
                    tr_add(c->x[0], 2, tl_cmd == c->x[0] ? tl_pipe : 0, tl_cmd == c->x[0] ? tl_pflags : 0, 0, 0, ind ? 0 : (uint32_t)c->x[1] * (unsigned long long)(uint32_t)c->x[2]); }
    skip_tune();
    if (skip_rp_v >= 0 && tl_rp_cmd == c->x[0] && tl_rp_idx == skip_rp_v) { skipped_draws++; return; }
    if ((skip_flags_v || skip_cmp_v || skip_all_v || skip_exact_v != 0xffffffffu) && tl_cmd == c->x[0] && (tl_pflags & PF_KNOWN)) {
        if ((tl_pflags & skip_flags_v) || (tl_pflags & ~PF_KNOWN) == skip_exact_v || (skip_all_v && (tl_pflags & skip_all_v) == skip_all_v) || (skip_cmp_v && (tl_pflags & PF_DTEST) && (int)((tl_pflags >> PF_CMP_SHIFT) & 7) == skip_cmp_v - 1)) { skipped_draws++; return; }
    }
    h_generic(c);
}
static void bias_tab_put(uint64_t pipe, int on, float c, float cl, float s) {
    if (!pipe) return;
    pthread_mutex_lock(&bias_tab_mu);
    unsigned i = bias_slot(pipe), n = 0;
    while (bias_tab[i].pipe && bias_tab[i].pipe != pipe && n++ < BIAS_TAB) i = (i + 1) & (BIAS_TAB - 1);
    if (n < BIAS_TAB) {
        if (bias_tab[i].pipe == pipe) { bias_tab[i].on = 0; if (on) { bias_tab[i].c = c; bias_tab[i].cl = cl; bias_tab[i].s = s; bias_tab[i].on = on; } }
        else if (on) { bias_tab[i].c = c; bias_tab[i].cl = cl; bias_tab[i].s = s; bias_tab[i].on = on; __atomic_store_n(&bias_tab[i].pipe, pipe, __ATOMIC_RELEASE); }
    }
    pthread_mutex_unlock(&bias_tab_mu);
}
static void pipe_tab_flags(uint64_t pipe, uint32_t flags, uint32_t zfmt) {   /* every graphics pipeline gets an entry with its class */
    if (!pipe) return;
    pthread_mutex_lock(&bias_tab_mu);
    unsigned i = bias_slot(pipe), n = 0;
    while (bias_tab[i].pipe && bias_tab[i].pipe != pipe && n++ < BIAS_TAB) i = (i + 1) & (BIAS_TAB - 1);
    if (n < BIAS_TAB) { bias_tab[i].flags = flags; if (bias_tab[i].pipe != pipe) { bias_tab[i].on = 0; __atomic_store_n(&bias_tab[i].pipe, pipe, __ATOMIC_RELEASE); } }
    int j = 0; while (j < pf_nhist && (pf_hist[j].f != flags || pf_hist[j].zfmt != zfmt)) j++;
    if (j == pf_nhist && j < 160) { pf_hist[j].f = flags; pf_hist[j].zfmt = zfmt; pf_nhist++; }
    if (j < 160) pf_hist[j].n++;
    pthread_mutex_unlock(&bias_tab_mu);
}
static const BiasEnt *bias_tab_get(uint64_t pipe) {
    unsigned i = bias_slot(pipe);
    for (unsigned n = 0; n < BIAS_TAB; n++, i = (i + 1) & (BIAS_TAB - 1)) {
        uint64_t k = __atomic_load_n(&bias_tab[i].pipe, __ATOMIC_ACQUIRE);
        if (!k) return NULL;
        if (k == pipe) return &bias_tab[i];
    }
    return NULL;
}
static int bias_live(void) {
    static int on = -1;
    if (on < 0) { extern int rt_setting_int(const char *, const char *, int); const char *e = getenv("WZM_DEPTH_BIAS_LIVE");
                  on = e ? atoi(e) != 0 : rt_setting_int("graphics", "depth_bias_live", 0) != 0;
                  if (on) fprintf(stderr, "[vk] live depth bias: static pipeline biases are set per bind (depth_bias_scale, depth_bias_add, depth_slope_scale)\n"); }
    return on;
}
/* Depth-match tolerance. The game draws a depth prepass and then shades with depth test EQUAL (and marks stencil with
 * GREATER_OR_EQUAL, no depth write) using other shaders for the same geometry. Their depths differ by a few float
 * rounding steps. On phones the depth buffer is 24-bit fixed point, which absorbs that; desktop AMD GPUs have no
 * 24-bit depth format, the game falls back to D32_SFLOAT_S8, and the test then fails in patches: black/beige blotches
 * on operators. Pipelines that test EQUAL or GREATER_OR_EQUAL without writing depth (and have no bias of their own)
 * therefore test GREATER_OR_EQUAL with a constant depth bias of [graphics] depth_match_bias units towards the camera
 * (reversed Z; default 16 float steps at the fragment's depth, 0 = off, WZM_DEPTH_MATCH_BIAS). */
static float match_bias(void) {
    static int gen = -1; static float v = 16.0f;
    extern int rt_settings_gen(void); extern const char *rt_setting(const char *, const char *, const char *);
    int g = rt_settings_gen();
    if (g != gen) { gen = g; const char *e = getenv("WZM_DEPTH_MATCH_BIAS"); if (!e) e = rt_setting("graphics", "depth_match_bias", "0"); v = (float)atof(e); if (v != v) v = 0.0f; }
    return v;
}
static long long pl_match;
static float bias_add_v = 0, slope_scale_v = 1; static int clamp_fix_v = 1;
static void bias_tune(void) {
    static int gen = -1; extern int rt_settings_gen(void); extern const char *rt_setting(const char *, const char *, const char *);
    int g = rt_settings_gen();
    if (g != gen) { gen = g; bias_add_v = (float)atof(rt_setting("graphics", "depth_bias_add", "0")); slope_scale_v = (float)atof(rt_setting("graphics", "depth_slope_scale", "1"));
                    const char *e = getenv("WZM_DEPTH_CLAMP_FIX"); clamp_fix_v = atoi(e ? e : rt_setting("graphics", "depth_clamp_fix", "1")) != 0; }
}
/* The game passes depthBiasClamp = -0.0 with its negative slope biases. By the specification a clamp of zero means
 * "no clamp"; a driver that looks at the sign bit instead clamps a negative bias to max(bias, -0) = 0, i.e. removes
 * it. A zero clamp is therefore passed as +0.0 ([graphics] depth_clamp_fix=0 / WZM_DEPTH_CLAMP_FIX=0 keeps -0.0). */
static float clamp_fix(float cl) { return clamp_fix_v && cl == 0.0f ? 0.0f : cl; }
static long long bias_binds;
static void trk_compute_pipe(uint64_t cmd, uint64_t pipe);
static void h_bind_pipeline(Ctx *c) {   /* (commandBuffer, pipelineBindPoint, pipeline) */
#ifdef __APPLE__
    if ((uint32_t)c->x[1] == 0 && !pso_bind(c->x[0], &c->x[2])) return;
#endif
    ((void (*)(uint64_t, uint32_t, uint64_t))ENT()->host)(c->x[0], (uint32_t)c->x[1], c->x[2]);
    if ((uint32_t)c->x[1] == 1) trk_compute_pipe(c->x[0], c->x[2]);
    if ((uint32_t)c->x[1] == 1) fx_bind_note(c->x[0], c->x[2]);   /* [fsr4] */
    if ((uint32_t)c->x[1] != 0) return;
    trk_graphics_pipe(c->x[0], c->x[2]);
    const BiasEnt *e = bias_tab_get(c->x[2]);
    tl_cmd = c->x[0]; tl_pflags = e ? e->flags : 0; tl_pipe = c->x[2];
    if (!e || !e->on || !bias_live()) return;
    static void (*setb)(uint64_t, float, float, float);
    if (!setb) setb = (void (*)(uint64_t, float, float, float))get_export("vkCmdSetDepthBias");
    if (e->on == 2) { setb(c->x[0], match_bias(), 0.0f, 0.0f); bias_binds++; return; }
    bias_tune();
    float sg = e->s < 0 ? -1.0f : e->s > 0 ? 1.0f : e->c < 0 ? -1.0f : 1.0f;
    setb(c->x[0], e->c * bias_scale() + bias_add_v * sg, clamp_fix(e->cl), e->s * slope_scale_v);
    bias_binds++;
}
static float sbias_min = 1e30f, sbias_max = -1e30f, sslope_min = 1e30f, sslope_max = -1e30f;   /* static pipeline biases */
static struct { float c, cl, s; long long n; } bias_kinds[16]; static int nbias_kinds;
static long long bias_calls, fsr_calls; static float bias_min = 1e30f, bias_max = -1e30f, slope_min = 1e30f, slope_max = -1e30f;
static void h_depthbias(Ctx *c)   {
    float k = c->v[0].f[0], cl = c->v[1].f[0], sl = c->v[2].f[0];
    if (bias_calls++ < 20) fprintf(stderr, "[vk] vkCmdSetDepthBias(constant %g, clamp %g, slope %g)\n", k, cl, sl);
    if (k < bias_min) bias_min = k; if (k > bias_max) bias_max = k; if (sl < slope_min) slope_min = sl; if (sl > slope_max) slope_max = sl;
    ((void (*)(uint64_t, float, float, float))ENT()->host)(c->x[0], k * bias_scale(), cl, sl);
}
static void h_fsr(Ctx *c) { fsr_calls++; h_generic(c); }
static void h_depthbounds(Ctx *c) { ENT()->calls++; ((void (*)(uint64_t, float, float))ENT()->host)(c->x[0], c->v[0].f[0], c->v[1].f[0]); }

static void h_gipa(Ctx *c) {   /* vkGetInstanceProcAddr(instance, name) */
    const char *name = P(1);
    void *host = ((PFN_GIPA)ENT()->host)(P(0), name);
    c->x[0] = thunk_for(name, host);
    if (vk_log_calls || !c->x[0]) fprintf(stderr, "[vk] vkGetInstanceProcAddr(%s) -> %s\n", name, c->x[0] ? "ok" : "not available");
}
static void h_gdpa(Ctx *c) {   /* vkGetDeviceProcAddr(device, name) */
    const char *name = P(1);
    void *host = ((PFN_GIPA)ENT()->host)(P(0), name);
    c->x[0] = thunk_for(name, host);
    if (vk_log_calls || !c->x[0]) fprintf(stderr, "[vk] vkGetDeviceProcAddr(%s) -> %s\n", name, c->x[0] ? "ok" : "not available");
}
static void h_noop(Ctx *c) { (void)c; }
static void h_fake_create(Ctx *c) {   /* (instance, pCreateInfo, pAllocator, pHandle): hand out a unique dummy handle */
    static uint64_t next = 0x5752445547ull;
    st64(A(3), __atomic_add_fetch(&next, 1, __ATOMIC_RELAXED));
    RET(0);
}

/* ---------------- pNext chain editing (undone after the call) ---------------- */
typedef struct { uint64_t addr, old; } Patch;
typedef struct { Patch p[64]; int n; } Patches;
static void patch64(Patches *ps, uint64_t addr, uint64_t v) { if (ps->n < 64) { ps->p[ps->n].addr = addr; ps->p[ps->n].old = ld64(addr); ps->n++; } st64(addr, v); }
static void undo(Patches *ps) { while (ps->n > 0) { ps->n--; st64(ps->p[ps->n].addr, ps->p[ps->n].old); } }
/* unlink every node with one of the given sTypes from the chain that starts at *(field) */
static void unlink_stypes(Patches *ps, uint64_t field, const int32_t *types, int nt) {
    uint64_t prev = field;
    for (uint64_t node = ld64(field); node; ) {
        int32_t st = (int32_t)ld32(node); uint64_t nx = ld64(node + 8); int drop = 0;
        for (int i = 0; i < nt; i++) if (st == types[i]) drop = 1;
        if (drop) { fprintf(stderr, "[vk] removed structure type %d from pNext (guest callback)\n", st); patch64(ps, prev, nx); }
        else prev = node + 8;
        node = nx;
    }
}

/* ---------------- instance ---------------- */
typedef VkResult (*PFN_EnumExt)(const char *layer, uint32_t *count, void *props);
typedef VkResult (*PFN_EnumLayers)(uint32_t *count, void *props);
#define EXT_PROPS_SIZE 260      /* VkExtensionProperties: char[256] + uint32 */
#define LAYER_PROPS_SIZE 520    /* VkLayerProperties: char[256] + 2 x uint32 + char[256] */
static char *host_instance_exts; static uint32_t n_host_instance_exts;
static int host_has_instance_ext(const char *n) {
    if (!host_instance_exts) {
        PFN_EnumExt f = (PFN_EnumExt)host_gipa(NULL, "vkEnumerateInstanceExtensionProperties");
        uint32_t cnt = 0; f(NULL, &cnt, NULL);
        host_instance_exts = calloc(cnt ? cnt : 1, EXT_PROPS_SIZE); f(NULL, &cnt, host_instance_exts); n_host_instance_exts = cnt;
    }
    for (uint32_t i = 0; i < n_host_instance_exts; i++) if (!strcmp(host_instance_exts + i * EXT_PROPS_SIZE, n)) return 1;
    return 0;
}
static int host_has_layer(const char *n) {
    PFN_EnumLayers f = (PFN_EnumLayers)host_gipa(NULL, "vkEnumerateInstanceLayerProperties");
    uint32_t cnt = 0; if (!f || f(&cnt, NULL) < 0) return 0;
    char *b = calloc(cnt ? cnt : 1, LAYER_PROPS_SIZE); f(&cnt, b);
    int r = 0; for (uint32_t i = 0; i < cnt; i++) if (!strcmp(b + i * LAYER_PROPS_SIZE, n)) r = 1;
    free(b); return r;
}
#ifdef _WIN32
#define HOST_SURFACE_EXT "VK_KHR_win32_surface"
#else
/* Linux: the window system's surface extension, as SDL names it for the game window (VK_KHR_xlib_surface,
 * VK_KHR_wayland_surface, ...); the game asks for VK_KHR_android_surface and gets this one */
static const char *lx_surface_ext(void) {
    static const char *ext;
    if (!ext) { extern int rt_window_vk_instance_exts(const char **, int); const char *n[8]; int k = rt_window_vk_instance_exts(n, 8);
                for (int i = 0; i < k; i++) if (strcmp(n[i], "VK_KHR_surface")) { ext = n[i]; break; }
                fprintf(stderr, "[vk] window surface extension: %s\n", ext ? ext : "(none: no window)"); }
    return ext ? ext : "VK_KHR_xlib_surface";
}
#define HOST_SURFACE_EXT lx_surface_ext()
#endif
static void h_enum_inst_ext(Ctx *c) {   /* report the host's window surface extension under its Android name */
    VkResult r = ((PFN_EnumExt)ENT()->host)(P(0), P(1), P(2));
    if (r >= 0 && A(2)) {
        uint32_t n = ld32(A(1));
        for (uint32_t i = 0; i < n; i++) {
            char *nm = (char *)P(2) + (size_t)i * EXT_PROPS_SIZE;
            if (!strcmp(nm, HOST_SURFACE_EXT)) { memset(nm, 0, 256); strcpy(nm, "VK_KHR_android_surface"); }
        }
    }
    RET(r);
}
/* VkInstanceCreateInfo: sType 0, pNext 8, flags 16, pApplicationInfo 24, enabledLayerCount 32,
 * ppEnabledLayerNames 40, enabledExtensionCount 48, ppEnabledExtensionNames 56 (64 bytes) */
#ifdef __APPLE__
#define ST_LAYER_SETTINGS_CREATE_INFO_EXT 1000496000
#define VK_LAYER_SETTING_TYPE_BOOL32_EXT  0
#define VK_LAYER_SETTING_TYPE_INT32_EXT   1
typedef struct {
    const char *pLayerName;
    const char *pSettingName;
    int32_t     type;
    uint32_t    valueCount;
    const void *pValues;
} MvkLayerSetting;
typedef struct {
    int32_t                sType;
    const void            *pNext;
    uint32_t               settingCount;
    const MvkLayerSetting *pSettings;
} MvkLayerSettingsCI;
static int env_int_def(const char *name, int def) {
    const char *v = getenv(name);
    return (v && *v) ? atoi(v) : def;
}
static int env_int_mvk(const char *wzm_name, const char *mvk_name, int def) {
    const char *v = getenv(wzm_name);
    if (!v || !*v) v = getenv(mvk_name);
    if (!v || !*v) return def;
    if (tolower((unsigned char)v[0]) == 't') return 1;
    if (tolower((unsigned char)v[0]) == 'f') return 0;
    return atoi(v);
}
#endif
static void h_create_instance(Ctx *c) {
    uint8_t ci[64]; memcpy(ci, P(0), 64);
    uint32_t nl = *(uint32_t *)(ci + 32), ne = *(uint32_t *)(ci + 48);
    const char **ln = *(const char ***)(ci + 40), **en = *(const char ***)(ci + 56);
    const char **nl2 = calloc(nl + 1, sizeof *nl2), **ne2 = calloc(ne + 3, sizeof *ne2);
    uint32_t kl = 0, ke = 0;
    for (uint32_t i = 0; i < nl; i++) { if (host_has_layer(ln[i])) nl2[kl++] = ln[i]; else fprintf(stderr, "[vk] instance layer %s not available: skipped\n", ln[i]); }
    for (uint32_t i = 0; i < ne; i++) {
        const char *n = en[i];
        if (!strcmp(n, "VK_KHR_android_surface")) n = HOST_SURFACE_EXT;
        if (host_has_instance_ext(n)) ne2[ke++] = n; else fprintf(stderr, "[vk] instance extension %s not available: skipped\n", en[i]);
    }
#ifdef __APPLE__
    if (host_has_instance_ext("VK_KHR_portability_enumeration")) {
        int has_pe = 0; for (uint32_t i = 0; i < ke; i++) if (!strcmp(ne2[i], "VK_KHR_portability_enumeration")) has_pe = 1;
        if (!has_pe) ne2[ke++] = "VK_KHR_portability_enumeration";
        *(uint32_t *)(ci + 16) |= 1u; /* VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR */
    }
    uint32_t mvk_sync_submits = (uint32_t)(env_int_mvk("WZM_MVK_SYNC_SUBMITS",    "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS",              0) != 0);
    uint32_t mvk_max_compile  = (uint32_t)(env_int_mvk("WZM_MVK_MAX_COMPILE",     "MVK_CONFIG_SHOULD_MAXIMIZE_CONCURRENT_COMPILATION", 1) != 0);
    int32_t  mvk_fast_math    = (int32_t)env_int_mvk  ("WZM_MVK_FAST_MATH",       "MVK_CONFIG_FAST_MATH_ENABLED",                      1);
    uint32_t mvk_arg_buffers  = (uint32_t)(env_int_mvk("WZM_MVK_ARG_BUFFERS",     "MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS",             1) != 0);
    int32_t  mvk_sem_style    = (int32_t)env_int_mvk  ("WZM_MVK_SEMAPHORE_STYLE", "MVK_CONFIG_VK_SEMAPHORE_SUPPORT_STYLE",             1);
    int32_t  mvk_prefill      = (int32_t)env_int_mvk  ("WZM_MVK_PREFILL",         "MVK_CONFIG_PREFILL_METAL_COMMAND_BUFFERS",          0);
    uint32_t mvk_tex1d_as_2d  = (uint32_t)(env_int_mvk("WZM_MVK_TEX1D_AS_2D",     "MVK_CONFIG_TEXTURE_1D_AS_2D",                       1) != 0);
    int32_t  mvk_compress     = 3;   /* LZ4: the pipeline cache holds the Metal source of every shader, uncompressed it reaches 500 MB */
    MvkLayerSetting mvk_settings[8] = {
        { "MoltenVK", "MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS",               VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &mvk_sync_submits },
        { "MoltenVK", "MVK_CONFIG_SHOULD_MAXIMIZE_CONCURRENT_COMPILATION",  VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &mvk_max_compile  },
        { "MoltenVK", "MVK_CONFIG_FAST_MATH_ENABLED",                       VK_LAYER_SETTING_TYPE_INT32_EXT,  1, &mvk_fast_math    },
        { "MoltenVK", "MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS",              VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &mvk_arg_buffers  },
        { "MoltenVK", "MVK_CONFIG_VK_SEMAPHORE_SUPPORT_STYLE",              VK_LAYER_SETTING_TYPE_INT32_EXT,  1, &mvk_sem_style    },
        { "MoltenVK", "MVK_CONFIG_PREFILL_METAL_COMMAND_BUFFERS",           VK_LAYER_SETTING_TYPE_INT32_EXT,  1, &mvk_prefill      },
        { "MoltenVK", "MVK_CONFIG_TEXTURE_1D_AS_2D",                        VK_LAYER_SETTING_TYPE_BOOL32_EXT, 1, &mvk_tex1d_as_2d  },
        { "MoltenVK", "MVK_CONFIG_SHADER_COMPRESSION_ALGORITHM",            VK_LAYER_SETTING_TYPE_INT32_EXT,  1, &mvk_compress     },
    };
    MvkLayerSettingsCI mvk_lsci = { ST_LAYER_SETTINGS_CREATE_INFO_EXT, NULL, 8, mvk_settings };
    int use_mvk_ls = env_int_def("WZM_MVK_LAYER_SETTINGS", 1) && host_has_instance_ext("VK_EXT_layer_settings");
    if (use_mvk_ls) {
        int has_ls = 0; for (uint32_t i = 0; i < ke; i++) if (!strcmp(ne2[i], "VK_EXT_layer_settings")) has_ls = 1;
        if (!has_ls) ne2[ke++] = "VK_EXT_layer_settings";
    }
#endif
    *(uint32_t *)(ci + 32) = kl; *(const char ***)(ci + 40) = nl2;
    *(uint32_t *)(ci + 48) = ke; *(const char ***)(ci + 56) = ne2;
    Patches ps = {0};
    static const int32_t dbg[] = { ST_DEBUG_REPORT_CALLBACK_CREATE_INFO, ST_DEBUG_UTILS_MESSENGER_CREATE_INFO };
    unlink_stypes(&ps, (uint64_t)(uintptr_t)(ci + 8), dbg, 2);   /* first link lives in our copy */
#ifdef __APPLE__
    if (use_mvk_ls) {
        mvk_lsci.pNext = *(const void **)(ci + 8);
        *(const void **)(ci + 8) = &mvk_lsci;
        fprintf(stderr, "[vk] MoltenVK VK_EXT_layer_settings: sync_submits=%u max_concurrent_compile=%u fast_math=%d arg_buffers=%u sem_style=%d prefill=%d\n",
                mvk_sync_submits, mvk_max_compile, mvk_fast_math, mvk_arg_buffers, mvk_sem_style, mvk_prefill);
    }
#endif
    if (A(1)) fprintf(stderr, "[vk] vkCreateInstance: guest allocation callbacks replaced by the driver's own\n");
    VkResult r = ((VkResult (*)(void *, void *, void *))ENT()->host)(ci, NULL, P(2));
    undo(&ps); free(nl2); free(ne2);
    fprintf(stderr, "[vk] vkCreateInstance -> %d (%u extensions, %u layers)\n", r, ke, kl);
    RET(r);
}

/* ---------------- device ---------------- */
/* VkDeviceCreateInfo: sType 0, pNext 8, flags 16, queueCreateInfoCount 20, pQueueCreateInfos 24, enabledLayerCount 32,
 * ppEnabledLayerNames 40, enabledExtensionCount 48, ppEnabledExtensionNames 56, pEnabledFeatures 64 (72 bytes) */
#define FEATURES_SIZE 220          /* VkPhysicalDeviceFeatures: 55 x VkBool32 */
typedef void (*PFN_Feat)(void *phys, void *out);
typedef VkResult (*PFN_EnumDevExt)(void *phys, const char *layer, uint32_t *count, void *props);
/* AND the guest's requested booleans with what the GPU supports. For feature structures in pNext the
 * size is found by letting the driver fill a 0xAA-patterned copy: it writes 0/1 into each of its fields. */
static void mask_bools(Patches *ps, uint64_t guest, const uint32_t *have, int n, const char *what, int32_t st) {
    for (int i = 0; i < n; i++) {
        uint64_t a = guest + 4 * (uint64_t)i; uint32_t want = ld32(a);
        if (want && !have[i]) {
            fprintf(stderr, "[vk] %s (type %d) field %d requested but not supported by this GPU: turned off\n", what, st, i);
            if (ps->n < 64) { ps->p[ps->n].addr = a & ~7ull; ps->p[ps->n].old = ld64(a & ~7ull); ps->n++; }
            st32(a, 0);
        }
    }
}
#ifdef __APPLE__
static void pso_init(void *dev);
#endif
static void *last_phys;      /* physical device of the device the game created (it makes one) */
static int dev_aniso_ok;     /* samplerAnisotropy enabled on the device */
/* vkCreateSampler: [graphics] anisotropy = 2..16 turns anisotropic filtering on for the game's filtered samplers
 * (linear minification, normalized coordinates, no depth compare), keeping a higher value the game set itself.
 * VkSamplerCreateInfo: minFilter 24, anisotropyEnable 48, maxAnisotropy 52, compareEnable 56, unnormalizedCoordinates 76. */
static void h_create_sampler(Ctx *c) {   /* (device, pCreateInfo, pAllocator, pSampler) */
    static int af = -1, af_gen = -1; static long long nset, nall;
    extern int rt_settings_gen(void);
    int g = rt_settings_gen();
    if (af < 0 || g != af_gen) {
        extern int rt_setting_int(const char *, const char *, int);
        const char *e = getenv("WZM_ANISOTROPY");
        if (e && *e) {
            af = atoi(e);
        } else if (rt_setting("graphics", "anisotropy", NULL)) {
            af = rt_setting_int("graphics", "anisotropy", 16);
        } else {
            const char *pe = getenv("WZM_GFX_PRESET");
            const char *pr = (pe && *pe) ? pe : rt_setting("graphics", "preset", "balanced");
            af = !strcmp(pr, "native60") ? 4 : !strcmp(pr, "balanced") ? 8 : 16;
        }
        if (af > 16) af = 16; if (af < 2) af = 0; af_gen = g;
    }
    uint8_t si[80]; memcpy(si, P(1), 80);
    nall++;
    if (*(uint32_t *)(si + 56)) {   /* comparison sampler: compareOp 60 */
        static int seen[8]; uint32_t cop = *(uint32_t *)(si + 60) & 7;
        if (!seen[cop]++) fprintf(stderr, "[vk] comparison sampler: compare op %u, filters %u/%u\n", cop, *(uint32_t *)(si + 20), *(uint32_t *)(si + 24));
        dref_op = (int)cop;
    }
    if (af && dev_aniso_ok && *(uint32_t *)(si + 24) == 1 && !*(uint32_t *)(si + 56) && !*(uint32_t *)(si + 76)) {
        float cur = *(uint32_t *)(si + 48) ? *(float *)(si + 52) : 1.0f;
        if ((float)af > cur) { *(uint32_t *)(si + 48) = 1; *(float *)(si + 52) = (float)af; nset++; }
    }
    if (A(2)) { static int said; if (said++ < 1) fprintf(stderr, "[vk] vkCreateSampler: guest allocation callbacks replaced by the driver's own\n"); }
    VkResult r = ((VkResult (*)(void *, void *, void *, void *))ENT()->host)(P(0), si, NULL, P(3));
    if (af && (nall == 1 || nall == 100 || nall % 1000 == 0)) fprintf(stderr, "[vk] anisotropic filtering %dx: %lld of %lld samplers%s\n", af, nset, nall, dev_aniso_ok ? "" : " (device feature missing)");
    RET(r);
}
static void *last_device;
static uint64_t plain_sc; static void *plain_dev; static uint32_t plain_fmt, plain_w, plain_h; static int plain_src;   /* the last swapchain (frame capture) */
static uint64_t dev_queues[32]; static uint32_t dev_queue_fam[32]; static int ndev_queues;   /* queue handle -> family */
/* vkEnumeratePhysicalDevices(instance, pCount, pDevices): exactly one GPU, see gpu_pick */
static void h_enum_phys(Ctx *c) {
    typedef int32_t (*PFN_EPD_)(void *, uint32_t *, void **);
    PFN_EPD_ host = (PFN_EPD_)ENT()->host; uint32_t *pc = (uint32_t *)P(1);
    uint32_t n = 0; int32_t r = host(P(0), &n, NULL);
    if (r < 0 || n == 0) { if (pc) *pc = 0; RET(r < 0 ? r : 0); return; }
    void **d = calloc(n, sizeof *d); r = host(P(0), &n, d);
    if (r < 0 || n == 0) { free(d); if (pc) *pc = 0; RET(r < 0 ? r : 0); return; }
    static int nlog; int k = gpu_pick(d, n, n > 1 && nlog++ < 2);
    if (!P(2)) { *pc = 1; RET(0); }
    else if (*pc == 0) RET(5);                         /* VK_INCOMPLETE */
    else { ((void **)P(2))[0] = d[k]; *pc = 1; RET(0); }
    free(d);
}
static void h_create_device(Ctx *c) {
    void *phys = P(0);
    uint8_t ci[72]; memcpy(ci, P(1), 72);
    PFN_EnumDevExt enumx = (PFN_EnumDevExt)get_export("vkEnumerateDeviceExtensionProperties");
    PFN_Feat feat1 = (PFN_Feat)get_export("vkGetPhysicalDeviceFeatures");
    PFN_Feat feat2 = (PFN_Feat)get_export("vkGetPhysicalDeviceFeatures2");
    /* extensions */
    uint32_t cnt = 0; enumx(phys, NULL, &cnt, NULL);
    char *have = calloc(cnt ? cnt : 1, EXT_PROPS_SIZE); enumx(phys, NULL, &cnt, have);
    uint32_t ne = *(uint32_t *)(ci + 48), ke = 0; const char **en = *(const char ***)(ci + 56), **ne2 = calloc(ne + 3, sizeof *ne2);
    for (uint32_t i = 0; i < ne; i++) {
        int ok = 0; for (uint32_t j = 0; j < cnt; j++) if (!strcmp(have + j * EXT_PROPS_SIZE, en[i])) ok = 1;
        if (ok) ne2[ke++] = en[i]; else fprintf(stderr, "[vk] device extension %s not supported by this GPU: skipped\n", en[i]);
    }
#ifdef __APPLE__
    { int has_ps = 0, req_ps = 0, has_cc = 0;
      for (uint32_t j = 0; j < cnt; j++) { if (!strcmp(have + j * EXT_PROPS_SIZE, "VK_KHR_portability_subset")) has_ps = 1; if (!strcmp(have + j * EXT_PROPS_SIZE, "VK_EXT_pipeline_creation_cache_control")) has_cc = 1; }
      for (uint32_t i = 0; i < ke; i++) if (!strcmp(ne2[i], "VK_KHR_portability_subset")) req_ps = 1;
      if (has_ps && !req_ps) ne2[ke++] = "VK_KHR_portability_subset";
      if (!has_cc) { fprintf(stderr, "[vk] this MoltenVK is too old: it has no VK_EXT_pipeline_creation_cache_control. Update it with: brew upgrade molten-vk\n"); extern void rt_log_flush(void); rt_log_flush(); _exit(1); }
      ne2[ke++] = "VK_EXT_pipeline_creation_cache_control"; }
#endif
    { int dbc = 0; for (uint32_t j = 0; j < cnt; j++) if (!strcmp(have + j * EXT_PROPS_SIZE, "VK_EXT_depth_bias_control")) dbc = 1;
      fprintf(stderr, "[vk] GPU %s VK_EXT_depth_bias_control\n", dbc ? "has" : "does not have"); }
    free(have);
    *(uint32_t *)(ci + 48) = ke; *(const char ***)(ci + 56) = ne2;
    *(uint32_t *)(ci + 32) = 0; *(const char ***)(ci + 40) = NULL;   /* device layers are deprecated and ignored */
    Patches ps = {0};
    uint32_t hf[64]; memset(hf, 0, sizeof hf); feat1(phys, hf);
    uint8_t fcopy[FEATURES_SIZE];
    if (*(uint64_t *)(ci + 64)) {
        memcpy(fcopy, (void *)(uintptr_t)*(uint64_t *)(ci + 64), FEATURES_SIZE);
        for (int i = 0; i < 55; i++) if (((uint32_t *)fcopy)[i] && !hf[i]) { fprintf(stderr, "[vk] device feature %d requested but not supported by this GPU: turned off\n", i); ((uint32_t *)fcopy)[i] = 0; }
        *(uint64_t *)(ci + 64) = (uint64_t)(uintptr_t)fcopy;
    }
    if (feat2) {   /* diagnostics: 16-bit shader features of this GPU */
        static const struct { int32_t st; int n; const char *name; } Q[] = { {1000083000, 4, "16-bit storage (buffer, uniform+buffer, push constant, input/output)"}, {1000082000, 2, "shader float16, int8"} };
        for (int q = 0; q < 2; q++) {
            uint32_t pr[8] = {0}; *(int32_t *)pr = Q[q].st; uint8_t f2[16 + FEATURES_SIZE + 4]; memset(f2, 0, sizeof f2);
            uint8_t node[48]; memset(node, 0, sizeof node); *(int32_t *)node = Q[q].st;
            *(int32_t *)f2 = ST_PHYSICAL_DEVICE_FEATURES_2; *(uint64_t *)(f2 + 8) = (uint64_t)(uintptr_t)node; feat2(phys, f2);
            fprintf(stderr, "[vk] GPU %s:", Q[q].name); for (int i = 0; i < Q[q].n; i++) fprintf(stderr, " %u", *(uint32_t *)(node + 16 + 4 * i)); fprintf(stderr, "\n");
        }
    }
    uint64_t prev = (uint64_t)(uintptr_t)(ci + 8);
    for (uint64_t node = ld64(prev); node; node = ld64(node + 8)) {
        int32_t st = (int32_t)ld32(node);
        { fprintf(stderr, "[vk] game enables feature structure %d:", st); for (int i = 0; i < 8; i++) fprintf(stderr, " %u", ld32(node + 16 + 4 * i)); fprintf(stderr, " ...\n"); }
        if (st == ST_PHYSICAL_DEVICE_FEATURES_2) { mask_bools(&ps, node + 16, hf, 55, "VkPhysicalDeviceFeatures2", st); prev = node + 8; continue; }
        if (!feat2) { prev = node + 8; continue; }
        uint8_t probe[1024]; memset(probe, 0xAA, sizeof probe);
        *(int32_t *)probe = st; *(uint64_t *)(probe + 8) = 0;
        uint8_t f2[16 + FEATURES_SIZE + 4]; memset(f2, 0, sizeof f2);
        *(int32_t *)f2 = ST_PHYSICAL_DEVICE_FEATURES_2; *(uint64_t *)(f2 + 8) = (uint64_t)(uintptr_t)probe;
        feat2(phys, f2);
        int n = 0; while (16 + 4 * n + 4 <= (int)sizeof probe && *(uint32_t *)(probe + 16 + 4 * n) != 0xAAAAAAAAu) n++;
        if (n == 0) {
            fprintf(stderr, "[vk] device pNext structure type %d is unknown to this driver: removed\n", st);
            patch64(&ps, prev, ld64(node + 8));       /* prev stays: the next node now hangs from it */
            continue;
        }
        mask_bools(&ps, node + 16, (uint32_t *)(probe + 16), n, "feature structure", st);
        prev = node + 8;
    }
    /* samplerAnisotropy (feature 19) for [graphics] anisotropy: on whenever the GPU has it (costs nothing unused) */
    if (hf[19]) {
        int done = 0;
        if (*(uint64_t *)(ci + 64)) { ((uint32_t *)fcopy)[19] = 1; done = 1; }
        else for (uint64_t node = ld64((uint64_t)(uintptr_t)(ci + 8)); node && !done; node = ld64(node + 8))
            if ((int32_t)ld32(node) == ST_PHYSICAL_DEVICE_FEATURES_2) {
                uint64_t a = node + 16 + 4 * 19;
                if (!ld32(a)) { uint64_t q = ld64(a & ~7ull); uint32_t sh = (uint32_t)((a & 7) * 8); patch64(&ps, a & ~7ull, (q & ~(0xffffffffull << sh)) | (1ull << sh)); }
                done = 1;
            }
        if (!done) { memset(fcopy, 0, sizeof fcopy); ((uint32_t *)fcopy)[19] = 1; *(uint64_t *)(ci + 64) = (uint64_t)(uintptr_t)fcopy; }
        dev_aniso_ok = 1;
    }
#ifdef __APPLE__
    struct { int32_t st; uint64_t next; uint32_t on; } cache_control = { 1000297000, *(uint64_t *)(ci + 8), 1 };   /* VkPhysicalDevicePipelineCreationCacheControlFeatures, for build_pipelines */
    *(uint64_t *)(ci + 8) = (uint64_t)(uintptr_t)&cache_control;
#endif
    if (A(2)) fprintf(stderr, "[vk] vkCreateDevice: guest allocation callbacks replaced by the driver's own\n");
    VkResult r = ((VkResult (*)(void *, void *, void *, void *))ENT()->host)(phys, ci, NULL, P(3));
    if (r == 0) {
        last_phys = phys; last_device = (void *)(uintptr_t)ld64(A(3));
#ifdef __APPLE__
        pso_init(last_device);
#endif
        if (probe_done) {   /* the boot memory probe assumed physical device 0 */
            static uint8_t pp[1024]; ((void (*)(void *, void *))get_export("vkGetPhysicalDeviceProperties"))(phys, pp);
            if (*(uint32_t *)(pp + 8) != probe_vendor || *(uint32_t *)(pp + 12) != probe_devid)
                fprintf(stderr, "[mem] note: the game uses \"%s\", not the GPU the memory size was checked on\n", (const char *)pp + 20);
        }
        /* every queue the device has, with its family (the GPU texture decode records for the family of the queue the
         * game submits on; the game's own vkGetDeviceQueue calls do not always come through us) */
        uint32_t nqci = *(uint32_t *)(ci + 20); const uint8_t *qci = (const uint8_t *)(uintptr_t)*(uint64_t *)(ci + 24);
        void (*gq)(void *, uint32_t, uint32_t, uint64_t *) = (void (*)(void *, uint32_t, uint32_t, uint64_t *))get_export("vkGetDeviceQueue");
        ndev_queues = 0;
        for (uint32_t k = 0; qci && gq && k < nqci; k++) {
            const uint8_t *q = qci + 40ull * k;
            if (*(const uint32_t *)(q + 16)) continue;   /* protected queues are not fetched with vkGetDeviceQueue */
            uint32_t fam = *(const uint32_t *)(q + 20), cnt = *(const uint32_t *)(q + 24);
            for (uint32_t i = 0; i < cnt && ndev_queues < 32; i++) { uint64_t h = 0; gq(last_device, fam, i, &h); if (h) { dev_queues[ndev_queues] = h; dev_queue_fam[ndev_queues++] = fam; } }
        }
        fprintf(stderr, "[vk] device queues: %d\n", ndev_queues);
        { extern void rt_fsr4_probe(void *, void *, void *); rt_fsr4_probe(phys, last_device, get_export("vkGetDeviceProcAddr")); }   /* [fsr4] which upscaler AMD's SDK picks here (log; [graphics] upscaler = fsr4 or [debug] fsr4_probe = 1) */
    }
    undo(&ps); free(ne2);
    fprintf(stderr, "[vk] vkCreateDevice -> %d (%u extensions)\n", r, ke);
    RET(r);
}

/* The engine can skip a present after it already acquired the image (a changed graphics setting while a level loads) and then never uses
 * that image again: one image less for good, and a later acquire waits for ever. An image acquired before one that has been presented since
 * is such a lost one. The next acquire gets it again; it never went back to the driver, so nobody signals the semaphore of that acquire and
 * the submit that waits for it must not get it. */
static pthread_mutex_t img_mu = PTHREAD_MUTEX_INITIALIZER; static uint64_t img_sc; static uint32_t sc_most;   /* most images a swapchain of this session had */
static struct { int out; unsigned no; } img_st[8]; static unsigned img_no, img_last; static uint64_t img_sem[16]; static int img_nsem;
static void img_new_swapchain(uint64_t sc) { pthread_mutex_lock(&img_mu); img_sc = sc; memset(img_st, 0, sizeof img_st); img_no = img_last = 0; pthread_mutex_unlock(&img_mu); }
static int img_sem_take(uint64_t sem) {   /* img_mu held; 1: nobody signals this one */
    for (int i = 0; i < img_nsem; i++) if (img_sem[i] == sem) { img_sem[i] = img_sem[--img_nsem]; return 1; }
    return 0;
}
static void img_presented(const uint8_t *pi) {   /* the game's VkPresentInfoKHR */
    pthread_mutex_lock(&img_mu);
    for (uint32_t s = 0; s < *(const uint32_t *)(pi + 32); s++) { uint32_t i = (*(const uint32_t *const *)(pi + 48))[s];
        if ((*(const uint64_t *const *)(pi + 40))[s] == img_sc && i < 8 && img_st[i].out) { img_st[i].out = 0; if (img_st[i].no > img_last) img_last = img_st[i].no; } }
    pthread_mutex_unlock(&img_mu);
}
static int img_give_back(uint64_t sc, uint64_t sem, uint64_t fence) {   /* the index of a lost image, else -1 */
    int r = -1; unsigned no = 0;
    pthread_mutex_lock(&img_mu);
    if (sc == img_sc && sem && !fence && img_nsem < 16)
        for (int i = 0; i < 8; i++) if (img_st[i].out && img_st[i].no < img_last) { no = img_st[i].no; img_st[i].no = ++img_no; img_sem[img_nsem++] = sem; r = i; break; }
    pthread_mutex_unlock(&img_mu);
    if (r >= 0) { fprintf(stderr, "[vk] image %d was acquired (#%u of this swapchain) and never presented: the game gets it again\n", r, no); fflush(stderr); }
    return r;
}
static int astc_enabled(void);
static void h_acquire(Ctx *c) {   /* (device, swapchain, timeout, semaphore, fence, pImageIndex) */
    uint64_t sc = A(1), sem = A(3), out = A(5); int back = astc_enabled() ? img_give_back(sc, sem, A(4)) : -1;   /* without h_queue_submit the submit would wait for ever */
    if (back >= 0) { st32(out, (uint32_t)back); RET(0); return; }
    h_generic(c);
    int32_t r = (int32_t)c->x[0]; if (r != 0 && r != 1000001003) return;   /* SUBOPTIMAL_KHR: an image too */
    pthread_mutex_lock(&img_mu); img_sem_take(sem); uint32_t i = ld32(out);
    if (sc == img_sc && i < 8) { img_st[i].out = 1; img_st[i].no = ++img_no; }
    pthread_mutex_unlock(&img_mu);
}
static void h_destroy_semaphore(Ctx *c) { pthread_mutex_lock(&img_mu); img_sem_take(A(1)); pthread_mutex_unlock(&img_mu); h_generic(c); }   /* (device, semaphore, pAllocator) */
/* the engine's submit (one VkSubmitInfo without pNext) without the waits nobody signals; cp, ws, st: room for the changed copy */
static const void *img_submit(uint32_t ns, uint64_t si, uint8_t *cp, uint64_t *ws, uint32_t *st) {
    if (!__atomic_load_n(&img_nsem, __ATOMIC_ACQUIRE) || ns != 1 || ld64(si + 8) || ld32(si + 16) > 16) return (const void *)(uintptr_t)si;
    uint32_t nw = ld32(si + 16), k = 0;
    pthread_mutex_lock(&img_mu);
    for (uint32_t i = 0; i < nw; i++) { uint64_t s = ld64(ld64(si + 24) + 8ull * i); if (img_sem_take(s)) continue; ws[k] = s; st[k++] = ld32(ld64(si + 32) + 4ull * i); }
    pthread_mutex_unlock(&img_mu);
    memcpy(cp, (const void *)(uintptr_t)si, 72); *(uint32_t *)(cp + 16) = k; *(uint64_t *)(cp + 24) = (uint64_t)(uintptr_t)ws; *(uint64_t *)(cp + 32) = (uint64_t)(uintptr_t)st;
    return cp;
}
/* ---------------- surface ---------------- */
static void h_android_surface(Ctx *c) {   /* (instance, pCreateInfo, pAllocator, pSurface) */
#ifdef _WIN32
    typedef VkResult (*PFN_W32)(void *, void *, void *, void *);
    PFN_W32 f = (PFN_W32)host_gipa(P(0), "vkCreateWin32SurfaceKHR");
    void *hwnd = rt_window_hwnd();
    if (!f || !hwnd) { fprintf(stderr, "[vk] cannot create a window surface (%s)\n", f ? "no window" : "VK_KHR_win32_surface missing"); RET(VK_ERROR_INITIALIZATION_FAILED); return; }
    struct { int32_t sType; uint32_t pad0; void *pNext; uint32_t flags; uint32_t pad1; void *hinstance; void *hwnd; } wi;
    memset(&wi, 0, sizeof wi);
    wi.sType = ST_WIN32_SURFACE_CREATE_INFO; wi.hinstance = (void *)GetModuleHandleA(NULL); wi.hwnd = hwnd;
    VkResult r = f(P(0), &wi, NULL, P(3));
    fprintf(stderr, "[vk] window surface created -> %d\n", r);
    RET(r);
#else
    extern int rt_window_vk_surface(void *, uint64_t *); uint64_t s = 0;
    if (!rt_window_vk_surface(P(0), &s)) { fprintf(stderr, "[vk] cannot create a window surface\n"); RET(VK_ERROR_INITIALIZATION_FAILED); return; }
    *(uint64_t *)P(3) = s;
    fprintf(stderr, "[vk] window surface created (SDL2)\n");
    RET(0);   /* VK_SUCCESS */
#endif
}

/* ---------------- swapchain ----------------
 * VkSwapchainCreateInfoKHR: sType 0, pNext 8, flags 16, surface 24, minImageCount 32, imageFormat 36, imageColorSpace 40,
 * imageExtent 44, imageArrayLayers 52, imageUsage 56, imageSharingMode 60, queueFamilyIndexCount 64, pQueueFamilyIndices 72,
 * preTransform 80, compositeAlpha 84, presentMode 88, clipped 92, oldSwapchain 96 (104 bytes)
 * VkSurfaceCapabilitiesKHR: minImageCount 0, maxImageCount 4, currentExtent 8, minImageExtent 16, maxImageExtent 24,
 * maxImageArrayLayers 32, supportedTransforms 36, currentTransform 40, supportedCompositeAlpha 44, supportedUsageFlags 48
 * Android settings a desktop surface may not offer are replaced by supported ones (each change is logged). */
static void sc_setup(void *dev, uint64_t sc, uint32_t gw, uint32_t gh, uint32_t ww, uint32_t wh, uint32_t fmt, uint32_t real_fmt, uint32_t usage);
static int scale_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("WZM_SCALE"); on = !(e && !strcmp(e, "0")); } return on; }
static void h_create_swapchain(Ctx *c) {   /* (device, pCreateInfo, pAllocator, pSwapchain) */
    uint8_t ci[104]; memcpy(ci, P(1), 104);
    uint32_t game_w = ((uint32_t *)ci)[11], game_h = ((uint32_t *)ci)[12], game_usage = ((uint32_t *)ci)[14];
    uint32_t game_fmt = ((uint32_t *)ci)[9];
    {   /* who decides the size: guest call chain (frame records x29 -> {prev, lr}), for the render-resolution work */
        extern uint64_t rt_img_base; extern uint64_t rt_img_size_get(void); uint64_t rt_img_size = rt_img_size_get(); char chain[300]; int o = 0; uint64_t fp = c->x[29];
        o += snprintf(chain + o, sizeof chain - o, " lr 0x%llx", (unsigned long long)(c->x[30] - rt_img_base));
        for (int k = 0; k < 10 && fp && !(fp & 7); k++) {
            if (IsBadReadPtr((void *)(uintptr_t)fp, 16)) break;
            uint64_t lr = ((uint64_t *)(uintptr_t)fp)[1], nfp = ((uint64_t *)(uintptr_t)fp)[0];
            if (lr >= rt_img_base && lr < rt_img_base + rt_img_size && o < (int)sizeof chain - 24) o += snprintf(chain + o, sizeof chain - o, " <- 0x%llx", (unsigned long long)(lr - rt_img_base));
            if (nfp <= fp) break; fp = nfp;
        }
        fprintf(stderr, "[vk] game requests a %ux%u swapchain;%s\n", game_w, game_h, chain);
    }
    uint64_t surface = *(uint64_t *)(ci + 24);
    typedef VkResult (*PFN_Caps)(void *, uint64_t, void *);
    typedef VkResult (*PFN_List)(void *, uint64_t, uint32_t *, void *);
    PFN_Caps caps_f = (PFN_Caps)get_export("vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    PFN_List modes_f = (PFN_List)get_export("vkGetPhysicalDeviceSurfacePresentModesKHR");
    PFN_List fmts_f = (PFN_List)get_export("vkGetPhysicalDeviceSurfaceFormatsKHR");
    uint32_t caps[13]; memset(caps, 0, sizeof caps);
    /* A minimized window has a 0x0 surface (currentExtent and maxImageExtent 0): no swapchain can be made for it, the
     * game's vkCreateSwapchainKHR failed (-1) and the engine stopped with its fatal error (access violation 0x13 in
     * 0x25f656c). Player screenshot 2026-12-08: "vkCreateSwapchainKHR 0x0 ... -> -1" 9 s after start (the window was
     * minimized while the game loaded); the same at a minimize during play (fix-list "crashes when minimized").
     * Wait here (the window has its own message thread) until it has a size again; the first time, restore it. */
    if (last_phys && caps_f && caps_f(last_phys, surface, caps) == 0 && caps[2] != 0xFFFFFFFFu && (!caps[2] || !caps[3])) {
        fprintf(stderr, "[vk] swapchain: the window has no size (minimized?): waiting until it is shown again\n"); fflush(stderr);
#ifdef _WIN32
        { extern void *rt_window_hwnd(void); HWND hw = (HWND)rt_window_hwnd(); if (hw && IsIconic(hw)) ShowWindow(hw, SW_RESTORE); }
#endif
        int waited = 0;
        while (waited < 3600 * 10) {
            Sleep(100); waited++;
            memset(caps, 0, sizeof caps);
            if (caps_f(last_phys, surface, caps) != 0) break;
            if (caps[2] == 0xFFFFFFFFu || (caps[2] && caps[3])) break;
        }
        fprintf(stderr, "[vk] swapchain: window size %ux%u after %d.%d s\n", caps[2], caps[3], waited / 10, waited % 10); fflush(stderr);
    }
    memset(caps, 0, sizeof caps);
    if (last_phys && caps_f && caps_f(last_phys, surface, caps) == 0) {
        uint32_t *u = (uint32_t *)ci;
        uint32_t minc = caps[0], maxc = caps[1];
        if (u[8] < minc) { fprintf(stderr, "[vk] swapchain: image count %u -> %u\n", u[8], minc); u[8] = minc; }
        if (maxc && u[8] > maxc) { fprintf(stderr, "[vk] swapchain: image count %u -> %u\n", u[8], maxc); u[8] = maxc; }
        pcfg_swapchain(u, caps, game_w, game_h);   /* [pcfg] frame generation: one image more, read / write usage */
        /* Never fewer images than the swapchain before: the game keeps its place in the per-image semaphore list
         * (0x2e14f60) when it makes a new swapchain. Frame generation on = 4 images; switched off in game, the next one (F11) had 3:
         * place 3 was a destroyed semaphore, crash in the driver. */
        if (sc_most > u[8] && (!maxc || sc_most <= maxc)) { fprintf(stderr, "[vk] swapchain: image count %u -> %u (as many as before)\n", u[8], sc_most); u[8] = sc_most; }
        if (caps[2] != 0xFFFFFFFFu && caps[2] && caps[3]) { extern void rt_vk_note_swapchain(uint32_t, uint32_t, uint32_t, uint32_t); rt_vk_note_swapchain(game_w, game_h, caps[2], caps[3]); }
        if (caps[2] != 0xFFFFFFFFu && (u[11] != caps[2] || u[12] != caps[3])) {
            fprintf(stderr, "[vk] swapchain: size %ux%u -> %ux%u (window)\n", u[11], u[12], caps[2], caps[3]); u[11] = caps[2]; u[12] = caps[3];
        }
        if (!(caps[9] & u[20])) { fprintf(stderr, "[vk] swapchain: transform %#x -> %#x\n", u[20], caps[10]); u[20] = caps[10]; }
        if (!(caps[11] & u[21])) {
            uint32_t ca = (caps[11] & 1) ? 1 : (caps[11] & (0u - caps[11]));   /* opaque if possible, else the lowest supported bit */
            fprintf(stderr, "[vk] swapchain: composite alpha %#x -> %#x\n", u[21], ca); u[21] = ca;
        }
#ifdef __APPLE__
        /* Force OPAQUE on macOS CAMetalLayer so frames with alpha=0 are never composited as transparent black. */
        if ((caps[11] & 1) && u[21] != 1) {
            fprintf(stderr, "[vk] swapchain: composite alpha %#x -> 0x1 (opaque CAMetalLayer)\n", u[21]);
            u[21] = 1;
        }
#endif
        if ((u[14] & ~caps[12]) != 0) { fprintf(stderr, "[vk] swapchain: image usage %#x -> %#x\n", u[14], u[14] & caps[12]); u[14] &= caps[12]; }
        if (scale_on() && (u[11] != game_w || u[12] != game_h) && (caps[12] & 2)) u[14] |= 2;   /* TRANSFER_DST: we blit the game's frame in */
        if (caps[12] & 1) u[14] |= 1;                                                          /* TRANSFER_SRC: frame capture (wzm_shot.flag) */
        if (modes_f) {
            uint32_t n = 16, m[16]; int ok = 0;
            if (modes_f(last_phys, surface, &n, m) >= 0) for (uint32_t i = 0; i < n; i++) if (m[i] == u[22]) ok = 1;
            if (!ok) { fprintf(stderr, "[vk] swapchain: present mode %u -> FIFO\n", u[22]); u[22] = 2; }
            /* [graphics] vsync = 1: FIFO (waits for the display); 0: MAILBOX (no tearing, no wait) or else IMMEDIATE;
             * unset: the game's own choice. WZM_VSYNC wins. Applies to the next swapchain (restart or resolution change). */
            extern int rt_setting_int(const char *, const char *, int); const char *ve = getenv("WZM_VSYNC");
            int vs = ve ? atoi(ve) : rt_setting_int("graphics", "vsync", -1);
            if (vs >= 0) {
                int has_mb = 0, has_im = 0; for (uint32_t i = 0; i < n; i++) { if (m[i] == 1) has_mb = 1; if (m[i] == 0) has_im = 1; }
                uint32_t want = vs ? 2 : has_mb ? 1 : has_im ? 0 : 2;
                if (want != u[22]) fprintf(stderr, "[vk] swapchain: present mode %u -> %u (vsync %s)\n", u[22], want, vs ? "on" : "off");
                u[22] = want;
            }
        }
        if (fmts_f) {
            uint32_t n = 0; fmts_f(last_phys, surface, &n, NULL);
            uint32_t *f = calloc(n ? n : 1, 8); fmts_f(last_phys, surface, &n, f); int ok = 0;
            for (uint32_t i = 0; i < n; i++) if (f[2 * i] == u[9] && f[2 * i + 1] == u[10]) ok = 1;
#ifdef __APPLE__
            if (!ok && (u[9] == 37 || u[9] == 43)) {
                uint32_t alt = (u[9] == 37) ? 44 : 50; /* BGRA8_UNORM / BGRA8_SRGB */
                for (uint32_t i = 0; i < n; i++) if (f[2 * i] == alt && f[2 * i + 1] == u[10]) {
                    fprintf(stderr, "[vk] swapchain: format %u -> %u (virtual RGBA8 -> BGRA8 hardware blit)\n", u[9], alt);
                    u[9] = alt;
                    if (caps[12] & 2) u[14] |= 2; /* TRANSFER_DST for hardware swizzle blit */
                    ok = 1;
                    break;
                }
            }
#endif
            if (!ok) fprintf(stderr, "[vk] swapchain: format %u / colour space %u is not offered by this window surface\n", u[9], u[10]);
            free(f);
        }
    } else fprintf(stderr, "[vk] swapchain: surface capabilities unavailable, creating as requested\n");
    {   /* still no size (the game asked for 0x0 and the driver leaves the size to the swapchain): the window's size */
        uint32_t *u = (uint32_t *)ci;
        if (!u[11] || !u[12]) { extern void rt_display_config(int *, int *); int w = 0, h = 0; rt_display_config(&w, &h);
            if (w > 0 && h > 0) { fprintf(stderr, "[vk] swapchain: size %ux%u -> %dx%d (window size)\n", u[11], u[12], w, h); u[11] = (uint32_t)w; u[12] = (uint32_t)h; } }
        if (!game_w) game_w = u[11];
        if (!game_h) game_h = u[12];
    }
    VkResult r = ((VkResult (*)(void *, void *, void *, void *))ENT()->host)(P(0), ci, NULL, P(3));
    fprintf(stderr, "[vk] vkCreateSwapchainKHR %ux%u format %u, %u images -> %d\n", ((uint32_t *)ci)[11], ((uint32_t *)ci)[12], ((uint32_t *)ci)[9], ((uint32_t *)ci)[8], r);
    if (r == 0) { uint32_t cnt = 0; PFN_List list = (PFN_List)get_export("vkGetSwapchainImagesKHR");
        if (list && list(P(0), ld64(A(3)), &cnt, NULL) == 0 && cnt > sc_most) sc_most = cnt;
        img_new_swapchain(ld64(A(3))); }
    uint32_t *u2 = (uint32_t *)ci;
    int need_vswap = scale_on() && (u2[11] != game_w || u2[12] != game_h || u2[9] != game_fmt) && (u2[14] & 2);
    if (r == 0) { extern void rt_vk_set_render_size(uint32_t, uint32_t); rt_vk_set_render_size(game_w, game_h);
        plain_sc = ld64(A(3)); plain_dev = P(0); plain_fmt = u2[9]; plain_w = u2[11]; plain_h = u2[12]; plain_src = (u2[14] & 1) != 0;
        pcfg_swapchain_made(need_vswap ? game_w : u2[11], need_vswap ? game_h : u2[12], need_vswap ? game_fmt : u2[9], u2[22]); }   /* [pcfg] */
    if (r == 0 && need_vswap)
        sc_setup(P(0), ld64(A(3)), game_w, game_h, u2[11], u2[12], game_fmt, u2[9], game_usage);
    RET(r);
}

/* ---------------- texture formats (diagnostics) ----------------
 * Which formats the game asks about and which images it creates: mobile content is usually ASTC/ETC2-compressed,
 * which desktop GPUs cannot sample. Summarised by rt_vk_report() with the periodic status line. */
typedef struct { uint32_t fmt; uint32_t optimal; int asked; long long created, failed, mips_px; } FmtStat;
static FmtStat fstat_[256]; static int nfstat; static pthread_mutex_t fs_mu = PTHREAD_MUTEX_INITIALIZER;
static FmtStat *fstat_get(uint32_t f) {
    for (int i = 0; i < nfstat; i++) if (fstat_[i].fmt == f) return &fstat_[i];
    if (nfstat < 256) { fstat_[nfstat].fmt = f; return &fstat_[nfstat++]; }
    return &fstat_[255];
}
/* 24-bit depth emulation. Phones have X8_D24_UNORM_PACK32 (125) and the game prefers it (shadow maps); desktop AMD GPUs
 * do not, and the game then falls back to D16, 256 times coarser: shadow acne in patches on operators. Format 125 is
 * therefore reported with the capabilities of D32_SFLOAT (126) and created as 126 (image, view, render pass).
 * [graphics] depth24_emulation=0 / WZM_D24=0 turns it off. */
static int d24_on(void) {
    static int on = -1;
    if (on < 0) { extern int rt_setting_int(const char *, const char *, int); const char *e = getenv("WZM_D24"); on = e ? atoi(e) != 0 : rt_setting_int("graphics", "depth24_emulation", 0) != 0; }
    return on;
}
/* Linear-depth precision. The game resolves scene depth into an R16_SFLOAT colour target (with mips) that its
 * deferred light/shadow passes read. Half floats have 11 significant bits: millimetres of error at a few metres,
 * enough for the per-pixel shadow masks to self-shadow in patches (black blotches on operators). R16_SFLOAT images
 * created as colour attachments are therefore made R32_SFLOAT (image, its views, render-pass attachments).
 * [graphics] linear_depth32=0 / WZM_LINEAR_DEPTH32=0 turns it off. */
static int r32_on(void) {
    static int on = -1;
    if (on < 0) { extern int rt_setting_int(const char *, const char *, int); const char *e = getenv("WZM_LINEAR_DEPTH32"); on = e ? atoi(e) != 0 : rt_setting_int("graphics", "linear_depth32", 0) != 0; }
    return on;
}
static uint64_t r32_imgs[512]; static int r32_n; static pthread_mutex_t r32_mu = PTHREAD_MUTEX_INITIALIZER;
static void r32_add(uint64_t img) { pthread_mutex_lock(&r32_mu); if (r32_n < 512) r32_imgs[r32_n++] = img; pthread_mutex_unlock(&r32_mu); }
static int r32_has(uint64_t img, int del) {
    int r = 0; pthread_mutex_lock(&r32_mu);
    for (int i = 0; i < r32_n; i++) if (r32_imgs[i] == img) { r = 1; if (del) r32_imgs[i] = r32_imgs[--r32_n]; break; }
    pthread_mutex_unlock(&r32_mu); return r;
}
static int d24_emul;      /* 1 once format 125 was found unsupported and answered as 126 */
static uint32_t d24_fmt(uint32_t f) { return f == 125 && d24_emul ? 126 : f; }
static void h_img_fmt_props(Ctx *c) { c->x[1] = d24_fmt((uint32_t)c->x[1]); h_generic(c); }   /* vkGetPhysicalDeviceImageFormatProperties(phys, format, ...) */
static int rb10_mode(void);   /* [rb10] below */
static void h_fmt_props(Ctx *c) {   /* (physicalDevice, format, VkFormatProperties*) */
    ((void (*)(void *, uint32_t, void *))ENT()->host)(P(0), (uint32_t)A(1), P(2));
    if ((uint32_t)A(1) == 62 && rb10_mode() == 2) { st32(A(2), 0); st32(A(2) + 4, 0); }   /* [rb10] test: answer like the Intel UHD 730 (no format 62 images) */
    if ((uint32_t)A(1) == 125 && d24_on() && !ld32(A(2) + 4)) {
        ((void (*)(void *, uint32_t, void *))ENT()->host)(P(0), 126, P(2));
        if (!d24_emul) { d24_emul = 1; fprintf(stderr, "[vk] X8_D24 depth is not supported by this GPU: emulated with D32_SFLOAT\n"); }
        pthread_mutex_lock(&fs_mu); FmtStat *f = fstat_get(125); f->asked++; f->optimal = ld32(A(2) + 4); pthread_mutex_unlock(&fs_mu);
        return;
    }
    pthread_mutex_lock(&fs_mu); FmtStat *f = fstat_get((uint32_t)A(1)); f->asked++; f->optimal = ld32(A(2) + 4); pthread_mutex_unlock(&fs_mu);
}
/* VkImageCreateInfo: sType 0, pNext 8, flags 16, imageType 20, format 24, extent 28 (w,h,d), mipLevels 40, arrayLayers 44,
 * samples 48, tiling 52, usage 56, sharingMode 60, ... initialLayout 80 (88 bytes) */
void rt_vk_mem_report(const char *why);
void rt_vk_report(void) {
    pthread_mutex_lock(&fs_mu);
    char b[3000]; int o = 0;
    for (int i = 0; i < nfstat && o < (int)sizeof b - 120; i++) {
        FmtStat *f = &fstat_[i];
        if (!f->created && !f->failed && f->optimal) continue;    /* asked and supported, never used */
        o += snprintf(b + o, sizeof b - o, " %u%s:%lld%s", f->fmt, f->asked && !f->optimal ? "(unsupported)" : "", f->created,
                      f->failed ? "+fail" : "");
    }
    int unsup = 0; for (int i = 0; i < nfstat; i++) if (fstat_[i].asked && !fstat_[i].optimal) unsup++;
    pthread_mutex_unlock(&fs_mu);
    if (o) fprintf(stderr, "[vk] images by format (format:count):%s | %d asked-about formats unsupported\n", b, unsup);
    { extern void rt_astc_report(char *, size_t); char a[256]; rt_astc_report(a, sizeof a); fprintf(stderr, "[astc] %s\n", a); }
    rt_vk_mem_report(NULL);
}

/* ======================= ASTC emulation =======================
 * Mobile content ships its textures ASTC-compressed (here mostly 8x8 sRGB). Desktop GPUs cannot sample ASTC: the
 * driver accepts the images, but they read back as garbage/black -- the missing pictures and grey materials.
 * So, for every ASTC image the GPU cannot sample:
 *  - vkCreateImage makes it RGBA8 (UNORM or SRGB, same size and mips; MUTABLE_FORMAT so either view format works);
 *    vkCreateImageView maps ASTC view formats the same way;
 *  - vkCmdCopyBufferToImage into such an image records the copy from our own host-visible buffer instead, sized for
 *    the decoded RGBA texels, and remembers where the game's ASTC blocks are (its buffer + offset);
 *  - vkQueueSubmit decodes those blocks (Arm's reference decoder, astc_decode.cpp) into our buffer right before the
 *    command buffer goes to the GPU. Decoding at submit (not at record) is correct even if the game fills its staging
 *    buffer after recording, which Vulkan allows.
 *  - our upload buffers belong to the command buffer and are recycled when it is begun/reset/freed again (Vulkan
 *    guarantees the GPU is done with it then).
 * vkCmdCopyImage between two converted images is clipped to texel sizes (block-rounded extents would overrun).
 * WZM_ASTC=0 turns all of this off. */
int rt_astc_decode(const uint8_t *src, unsigned src_row_blocks, int bw, int bh, unsigned w, unsigned h, int srgb, uint8_t *dst);

/* --- small u64 -> pointer hash map (open addressing, tombstones), guarded by astc_mu --- */
typedef struct { uint64_t k; void *v; } HEnt;
typedef struct { HEnt *e; size_t cap, used; } HMap;
#define HM_TOMB ((void *)1)
static size_t hm_slot(uint64_t k, size_t cap) { k ^= k >> 33; k *= 0xff51afd7ed558ccdull; k ^= k >> 33; return (size_t)k & (cap - 1); }
static void *hm_get(HMap *m, uint64_t k) {
    if (!m->cap || !k) return NULL;
    for (size_t i = hm_slot(k, m->cap), n = 0; n < m->cap; i = (i + 1) & (m->cap - 1), n++) {
        if (!m->e[i].k && !m->e[i].v) return NULL;
        if (m->e[i].k == k && m->e[i].v != HM_TOMB) return m->e[i].v;
    }
    return NULL;
}
static void hm_put(HMap *m, uint64_t k, void *v);
static void hm_grow(HMap *m) {
    HMap n = { calloc(m->cap ? m->cap * 2 : 1024, sizeof(HEnt)), m->cap ? m->cap * 2 : 1024, 0 };
    for (size_t i = 0; i < m->cap; i++) if (m->e[i].k && m->e[i].v && m->e[i].v != HM_TOMB) hm_put(&n, m->e[i].k, m->e[i].v);
    free(m->e); *m = n;
}
static void hm_put(HMap *m, uint64_t k, void *v) {
    if (!k) return;
    if ((m->used + 1) * 2 > m->cap) hm_grow(m);
    size_t i = hm_slot(k, m->cap), tomb = (size_t)-1;
    for (size_t n = 0; n < m->cap; i = (i + 1) & (m->cap - 1), n++) {
        if (m->e[i].k == k && m->e[i].v != HM_TOMB) { m->e[i].v = v; return; }
        if (m->e[i].v == HM_TOMB) { if (tomb == (size_t)-1) tomb = i; continue; }
        if (!m->e[i].k && !m->e[i].v) break;
    }
    if (tomb != (size_t)-1) i = tomb; else m->used++;
    m->e[i].k = k; m->e[i].v = v;
}
static void *hm_del(HMap *m, uint64_t k) {
    if (!m->cap || !k) return NULL;
    for (size_t i = hm_slot(k, m->cap), n = 0; n < m->cap; i = (i + 1) & (m->cap - 1), n++) {
        if (!m->e[i].k && !m->e[i].v) return NULL;
        if (m->e[i].k == k && m->e[i].v != HM_TOMB) { void *v = m->e[i].v; m->e[i].v = HM_TOMB; return v; }
    }
    return NULL;
}

static pthread_mutex_t astc_mu = PTHREAD_MUTEX_INITIALIZER;
static int astc_on = -1;
static HMap m_img, m_buf, m_mem, m_cmd, m_pool;
static HMap m_queue_family;                     /* queue -> family index + 1 */
typedef struct { uint32_t orig, fmt, w, h, mips, layers; int bw, bh; uint64_t own_mem; int bc7; } ConvImg;   /* bc7: kept as BC7, not RGBA8 */
typedef struct { uint64_t mem, off; } BufBind;
typedef struct { uint8_t *base; } MemMap;          /* host address of memory offset 0 while the game has it mapped */
typedef struct { uint64_t buf, mem; uint8_t *ptr; uint64_t size, used; } Block;   /* one upload buffer */
typedef struct {                                   /* one region to decode at submit time */
    uint64_t src_buf, src_off; uint32_t bpr, rows_per_layer, layers, w, h; int bw, bh, srgb; uint8_t *dst;
    uint64_t dst_buf, dst_off;                     /* the same place as dst: our upload buffer and the offset in it */
    int bc7; uint8_t *enc; uint64_t enc_buf, enc_off;   /* BC7 image: dst is a temporary RGBA area, enc the BC7 blocks the game's copy reads */
} Job;
typedef struct CmdState {
    uint64_t pool; Job *jobs; int njobs, capjobs; Block **blocks; int nblocks, capblocks;
    uint64_t *secondaries; int nsec, capsec;
    struct VtChk { const uint8_t *p, *out; uint32_t n, fmt, bx, by, w, h; int bw, bh, srgb; } *vt; int nvt, capvt;   /* [debug] vt_check: GPU-encoded blocks to validate */
    struct ViaBuf { uint64_t buf, off; Block *blk; uint64_t blk_off, layer; uint32_t rl, ih, w, h, layers; int bc7, bw, bh; } *via; int nvia, capvia;   /* emulated image -> game buffer copies, see h_copy_img_to_buf */
} CmdState;
static Block **free_blocks; static int nfree_blocks, capfree_blocks;
static long long astc_stat_images, astc_stat_regions, astc_stat_bytes, astc_stat_us, astc_stat_fail, astc_stat_gpu, astc_stat_bc7;

static int is_astc(uint32_t f) { return f >= 157 && f <= 184; }
static void astc_block_dims(uint32_t f, int *bw, int *bh) {
    static const uint8_t d[14][2] = { {4,4},{5,4},{5,5},{6,5},{6,6},{8,5},{8,6},{8,8},{10,5},{10,6},{10,8},{10,10},{12,10},{12,12} };
    int i = (int)(f - 157) / 2; *bw = d[i][0]; *bh = d[i][1];
}
static int astc_srgb(uint32_t f) { return ((f - 157) & 1) != 0; }
static int astc_enabled(void) {
    if (astc_on < 0) { const char *e = getenv("WZM_ASTC"); astc_on = !(e && !strcmp(e, "0")); }
    return astc_on;
}
static int gpu_samples(uint32_t fmt) {             /* can the GPU sample this format with optimal tiling? */
    static int8_t known[32]; int i = (int)fmt - 157;
    if (i < 0 || i >= 28) return 1;
    if (!known[i]) {
        uint32_t props[3] = { 0, 0, 0 };
        void (*f)(void *, uint32_t, void *) = (void (*)(void *, uint32_t, void *))get_export("vkGetPhysicalDeviceFormatProperties");
        if (f && last_phys) f(last_phys, fmt, props);
        known[i] = (props[1] & 1) ? 1 : 2;
        if (known[i] == 2) fprintf(stderr, "[astc] GPU cannot sample format %u (ASTC %s): emulating it as RGBA8\n", fmt, astc_srgb(fmt) ? "sRGB" : "UNORM");
    }
    return known[i] == 1;
}

/* diagnostics (operators black: the 1-D light profile table read by the deferred shadow compute is all zero, 2026-11-26):
 * every 1-D image is tracked and each command that could fill it is logged. [debug] img1d=0 turns the log off. */
/* BC7 instead of RGBA8 (2026-12-05). Almost every game texture is ASTC 8x8: 2 bits per texel on the phone, 32 as
 * RGBA8 here, so a PC with a 2 GB GPU ran out of GPU memory after two matches (DEV ERROR 12158). BC7 (8 bits per
 * texel) is sampled by every desktop GPU: the ASTC blocks are decoded as before into a temporary RGBA area of our
 * upload buffer, then encoded to BC7 (mode 6) next to it -- on the GPU by runtime/astc_gpu/bc7_encode.comp right after
 * the decode, or on the CPU by runtime/bc7_encode.c when the decode runs there -- and the game's copy reads the BC7
 * blocks. Only for 2D images whose ASTC blocks are a multiple of 4 texels other than 4x4 (8x8, 12x12: every upload
 * offset then falls on a BC7 block; the 4x4 terrain caches stay RGBA8 for the virtual-texture copies) and that the
 * game only copies into and samples.
 * [graphics] texture_compress: auto (default) = on when the GPU has less than 8 GB in all its memory heaps, less than
 * 4 GB of device-local memory, or is a built-in GPU, 1 = always, 0 = never (RGBA8 as before). WZM_BC7=0/1 overrides.
 * Read once, at the first texture. [igpu] 2026-12-15, ticket #0077: a Ryzen 5 7430U (Radeon iGPU, 512 MB device local
 * from the BIOS carve-out + 7.6 GB shared) counted 8111 MB "in all heaps", stayed on RGBA8 and ran both device-local
 * heaps 3-4x over budget (955 / 243 MB); the player saw no UI at all. Built-in GPUs share system RAM bandwidth too,
 * so BC7 helps them even with a big carve-out. */
void rt_bc7_encode(const uint8_t *rgba, uint32_t w, uint32_t h, uint8_t *out);
static int bc7_on(void) {
    static int on = -1; if (on >= 0) return on;
    on = 0; if (!last_phys) return 0;
    const char *e = getenv("WZM_BC7"); const char *v = e ? e : rt_setting("graphics", "texture_compress", "auto");
    int mode = !strcmp(v, "1") || !strcmp(v, "on") ? 1 : !strcmp(v, "0") || !strcmp(v, "off") ? 0 : -1;
    uint8_t mp[520]; ((void (*)(void *, void *))get_export("vkGetPhysicalDeviceMemoryProperties"))(last_phys, mp);
    uint32_t nt = *(uint32_t *)mp, nh = *(uint32_t *)(mp + 260), used = 0; uint64_t total = 0;
    for (uint32_t t = 0; t < nt && t < 32; t++) { uint32_t h = *(uint32_t *)(mp + 8 + 8 * t); if (h < 32) used |= 1u << h; }
    uint64_t local = 0;   /* [igpu] device-local heaps only */
    for (uint32_t h = 0; h < nh && h < 16; h++) if (used >> h & 1) {
        uint64_t mb = *(uint64_t *)(mp + 264 + 16 * h) >> 20; total += mb;
        if (*(uint32_t *)(mp + 272 + 16 * h) & 1) local += mb;
    }
    uint32_t dtype = 0;   /* [igpu] VkPhysicalDeviceType @16: 1 = integrated */
    { static uint8_t pp[1024]; void (*gp)(void *, void *) = (void (*)(void *, void *))get_export("vkGetPhysicalDeviceProperties");
      if (gp) { gp(last_phys, pp); dtype = *(uint32_t *)(pp + 16); } }
    uint32_t props[3] = { 0, 0, 0 }, props2[3] = { 0, 0, 0 };
    void (*f)(void *, uint32_t, void *) = (void (*)(void *, uint32_t, void *))get_export("vkGetPhysicalDeviceFormatProperties");
    if (f) { f(last_phys, 145, props); f(last_phys, 146, props2); }   /* BC7_UNORM / BC7_SRGB */
    int can = (props[1] & 1) && (props2[1] & 1);                        /* optimal tiling: SAMPLED_IMAGE */
    on = can && (mode == 1 || (mode < 0 && (total < 8000 || local < 4000 || dtype == 1)));
    fprintf(stderr, "[astc] textures kept as %s (texture_compress %s, GPU memory %llu MB in all heaps, %llu MB device local%s%s)\n", on ? "BC7, 8 bits per texel" : "RGBA8",
            mode == 1 ? "on" : mode == 0 ? "off" : "auto", (unsigned long long)total, (unsigned long long)local, dtype == 1 ? ", built-in GPU" : "",
            can ? "" : ", GPU cannot sample BC7");
    return on;
}
static int bc7_for(uint32_t fmt, const uint8_t *ci) {   /* this new emulated image as BC7? (VkImageCreateInfo) */
    int bw, bh; astc_block_dims(fmt, &bw, &bh);
    if (bw % 4 || bh % 4 || (bw == 4 && bh == 4)) return 0;
    if (*(const uint32_t *)(ci + 20) != 1) return 0;                     /* 2D only */
    if (*(const uint32_t *)(ci + 56) & ~0x7u) return 0;                   /* usage: TRANSFER_SRC / TRANSFER_DST / SAMPLED only */
    return bc7_on();
}
/* the game's 1-D images, in every build: h_copy_buf_to_img adds the transition they miss (the list once was only filled
 * together with the development log below, so release builds never had it) */
#define IMG1D_MAX 1024
static uint64_t img1d_h[IMG1D_MAX]; static uint32_t img1d_w[IMG1D_MAX], img1d_f[IMG1D_MAX]; static int img1d_n, img1d_open; static uint8_t img1d_tr[IMG1D_MAX];   /* tr: has left UNDEFINED; open: how many have not */
static pthread_mutex_t img1d_mu = PTHREAD_MUTEX_INITIALIZER;
static int img1d_find(uint64_t h) { if (h) for (int i = 0; i < img1d_n; i++) if (img1d_h[i] == h) return i + 1; return 0; }   /* img1d_mu held */
static int img1d_is(uint64_t h) { if (!__atomic_load_n(&img1d_n, __ATOMIC_RELAXED)) return 0; pthread_mutex_lock(&img1d_mu); int k = img1d_find(h); pthread_mutex_unlock(&img1d_mu); return k; }
static int img1d_add(uint64_t h, uint32_t w, uint32_t f) {
    pthread_mutex_lock(&img1d_mu);
    int k = 0; while (k < img1d_n && img1d_h[k]) k++;                    /* the place of a destroyed one, else a new one */
    if (k == IMG1D_MAX) { pthread_mutex_unlock(&img1d_mu); static int said; if (!said++) fprintf(stderr, "[vk] more than %d 1-D images: the rest keep the game's missing transition\n", IMG1D_MAX); return 0; }
    img1d_h[k] = h; img1d_w[k] = w; img1d_f[k] = f; img1d_tr[k] = 0; img1d_open++; if (k == img1d_n) __atomic_store_n(&img1d_n, k + 1, __ATOMIC_RELAXED);
    pthread_mutex_unlock(&img1d_mu); return k + 1;
}
static int img1d_moved(uint64_t h) {   /* it leaves UNDEFINED now: 1 = it was still there */
    pthread_mutex_lock(&img1d_mu); int k = img1d_find(h), was = k && !img1d_tr[k - 1]; if (was) { img1d_tr[k - 1] = 1; img1d_open--; } pthread_mutex_unlock(&img1d_mu); return was;
}
static void img1d_forget(uint64_t h) {   /* destroyed: the driver may give the same handle to another image */
    if (!__atomic_load_n(&img1d_n, __ATOMIC_RELAXED)) return;
    pthread_mutex_lock(&img1d_mu); int k = img1d_find(h); if (k) { if (!img1d_tr[k - 1]) img1d_open--; img1d_h[k - 1] = 0; } pthread_mutex_unlock(&img1d_mu);
}
static int img1d_log(void) { static int on = -1; if (on < 0) on = WZM_DEV && atoi(rt_setting("debug", "img1d", "1")); return on; }

/* vkAllocateMemory with a fallback. The game is made for phones, where all memory is one pool the GPU can use. On PCs
 * with an integrated GPU (ROG Ally, Steam Deck-class APUs, laptops) the "device local" heap is only the slice of RAM the
 * firmware reserves for the GPU (often 512 MB - 4 GB), and the game's large host-visible device-local blocks do not fit:
 * the allocation fails and the game stops with DEV ERROR 12160. On such a failure we retry in another heap with the
 * same host access (system RAM; on an APU that is the same physical memory). [vulkan] memory_fallback=0 turns it off.
 * The heap layout and every failure are logged ("[vk] memory ..."). */
static void vk_log_heaps(const uint8_t *mp) {
    uint32_t nt = *(const uint32_t *)mp, nh = *(const uint32_t *)(mp + 4 + 32 * 8);
    for (uint32_t h = 0; h < nh && h < 16; h++) {
        const uint8_t *hp = mp + 8 + 32 * 8 + 16 * h;
        fprintf(stderr, "[vk] memory heap %u: %llu MB%s\n", h, (unsigned long long)(*(const uint64_t *)hp >> 20), (*(const uint32_t *)(hp + 8) & 1) ? " (device local)" : "");
    }
    for (uint32_t t = 0; t < nt && t < 32; t++)
        fprintf(stderr, "[vk] memory type %u: heap %u, flags %#x\n", t, *(const uint32_t *)(mp + 8 + 8 * t), *(const uint32_t *)(mp + 4 + 8 * t));
}
static double mono(void);
/* Per-heap GPU memory use from VK_EXT_memory_budget (VkPhysicalDeviceMemoryBudgetPropertiesEXT via
 * vkGetPhysicalDeviceMemoryProperties2). Returns the heap count, 0 when the driver doesn't have it. */
static int vk_has_budget(void) {
    static int has = -1; if (has >= 0 || !last_phys) return has > 0;
    has = 0;
    VkResult (*en)(void *, const char *, uint32_t *, void *) = (VkResult (*)(void *, const char *, uint32_t *, void *))get_export("vkEnumerateDeviceExtensionProperties");
    uint32_t cnt = 0; if (en) en(last_phys, NULL, &cnt, NULL);
    char *ext = calloc(cnt ? cnt : 1, EXT_PROPS_SIZE); if (en) en(last_phys, NULL, &cnt, ext);
    for (uint32_t i = 0; i < cnt; i++) if (!strcmp(ext + i * EXT_PROPS_SIZE, "VK_EXT_memory_budget")) has = 1;
    free(ext); return has;
}
static int vk_heap_budget(uint64_t size[16], uint64_t used[16], uint64_t budget[16], uint32_t flags[16]) {
    if (!vk_has_budget()) return 0;
    void (*mp2)(void *, void *) = (void (*)(void *, void *))get_export("vkGetPhysicalDeviceMemoryProperties2");
    if (!mp2) return 0;
    /* VkPhysicalDeviceMemoryBudgetPropertiesEXT: sType, pNext, heapBudget[16] @16, heapUsage[16] @144 (272 bytes)
     * VkPhysicalDeviceMemoryProperties2: sType, pNext, memoryProperties (520 bytes) @16 */
    uint8_t bud[272]; memset(bud, 0, sizeof bud); *(int32_t *)bud = 1000237000;
    uint8_t mp[16 + 520]; memset(mp, 0, sizeof mp); *(int32_t *)mp = 1000059006; *(uint64_t *)(mp + 8) = (uint64_t)(uintptr_t)bud;
    mp2(last_phys, mp);
    const uint8_t *m = mp + 16; uint32_t nh = *(const uint32_t *)(m + 260); if (nh > 16) nh = 16;
    for (uint32_t h = 0; h < nh; h++) {
        size[h] = *(const uint64_t *)(m + 264 + 16 * h); flags[h] = *(const uint32_t *)(m + 272 + 16 * h);
        budget[h] = *(const uint64_t *)(bud + 16 + 8 * h); used[h] = *(const uint64_t *)(bud + 144 + 8 * h);
    }
    return (int)nh;
}
/* "[vk] GPU memory (used / budget): heap 0 1650 / 1750 MB (device local), ..." -- with the 30 s report and on failures */
void rt_vk_mem_report(const char *why) {
    uint64_t sz[16], us[16], bu[16]; uint32_t fl[16]; int nh = vk_heap_budget(sz, us, bu, fl);
    if (!nh) { static int said; if (!said++ && last_phys) fprintf(stderr, "[vk] GPU memory use unknown (no VK_EXT_memory_budget)\n"); return; }
    char b[700]; int o = 0;
    for (int h = 0; h < nh && o < (int)sizeof b - 80; h++)
        o += snprintf(b + o, sizeof b - o, "%s heap %d %llu / %llu MB (of %llu%s)", h ? "," : "", h, (unsigned long long)(us[h] >> 20),
                      (unsigned long long)(bu[h] >> 20), (unsigned long long)(sz[h] >> 20), (fl[h] & 1) ? ", device local" : "");
    fprintf(stderr, "[vk] GPU memory%s%s (used / budget):%s\n", why ? " " : "", why ? why : "", b);
}
static HMap m_vtset; static uint64_t vt_dpool, vt_spare[512]; static int vt_nspare;   /* upload buffer -> its descriptor set for terrain tiles (vt_set_for); sets of buffers that are gone */
/* All of the ASTC emulation's idle upload buffers (16 MB each, kept for reuse) are given back to the driver. Used when
 * the game's own allocation fails everywhere: it matters more than our reuse. Returns the bytes freed. */
static uint64_t astc_trim_free_blocks(void) {
    void *dev = last_device; if (!dev) return 0;
    void (*db)(void *, uint64_t, const void *) = (void (*)(void *, uint64_t, const void *))get_export("vkDestroyBuffer");
    void (*fm)(void *, uint64_t, const void *) = (void (*)(void *, uint64_t, const void *))get_export("vkFreeMemory");
    if (!db || !fm) return 0;
    uint64_t freed = 0;
    pthread_mutex_lock(&astc_mu);
    for (int i = 0; i < nfree_blocks; i++) { Block *b = free_blocks[i];
        uint64_t *set = hm_del(&m_vtset, b->buf); if (set && vt_nspare < 512) vt_spare[vt_nspare++] = *set; free(set);   /* else a new buffer with the same handle gets a set of the old one, and after 512 buffers no terrain tile is converted any more */
        db(dev, b->buf, NULL); fm(dev, b->mem, NULL); freed += b->size; free(b); }
    nfree_blocks = 0;
    pthread_mutex_unlock(&astc_mu);
    return freed;
}
static void h_alloc_memory(Ctx *c) {   /* (device, pAllocateInfo, pAllocator, pMemory) */
    VkEnt *e = ENT(); e->calls++;
    typedef int32_t (*PFN_AM_)(uint64_t, const void *, const void *, uint64_t *);
    const uint8_t *ai = (const uint8_t *)P(1); uint64_t *pmem = (uint64_t *)P(3);
    int32_t r = ((PFN_AM_)e->host)(c->x[0], ai, NULL, pmem);
    if (r >= 0 || !ai || !last_phys) { c->x[0] = (uint64_t)(int64_t)r; return; }
    static uint8_t mp[520]; static int have, on = -1;
    if (!have) { ((void (*)(void *, void *))get_export("vkGetPhysicalDeviceMemoryProperties"))(last_phys, mp); have = 1; vk_log_heaps(mp); }
    if (on < 0) on = atoi(rt_setting("vulkan", "memory_fallback", "1")) != 0;
    uint32_t nt = *(uint32_t *)mp, want = *(const uint32_t *)(ai + 24); uint64_t size = *(const uint64_t *)(ai + 16);
    uint32_t wf = want < nt ? *(uint32_t *)(mp + 4 + 8 * want) : 0, wh = want < nt ? *(uint32_t *)(mp + 8 + 8 * want) : 99;
    uint32_t need = wf & 0x6;   /* keep HOST_VISIBLE / HOST_COHERENT: the game maps what it asked to map */
    int best = -1, best_score = -1;
    if (on) for (uint32_t t = 0; t < nt && t < 32; t++) {
        uint32_t f = *(uint32_t *)(mp + 4 + 8 * t), h = *(uint32_t *)(mp + 8 + 8 * t);
        if (t == want || h == wh || (f & need) != need || (f & 0x30)) continue;   /* other heap, same host access, not lazy / protected */
        int score = ((f & 4) ? 4 : 0) + ((f & 8) ? 0 : 2) + ((f & 2) ? 1 : 0);   /* prefer coherent, uncached (write-combined uploads) */
        if (score > best_score) { best_score = score; best = (int)t; }
    }
    static int nlog;
    if (best >= 0) {
        uint8_t ai2[32]; memcpy(ai2, ai, 32); *(uint32_t *)(ai2 + 24) = (uint32_t)best;
        int32_t r2 = ((PFN_AM_)e->host)(c->x[0], ai2, NULL, pmem);
        if (nlog++ < 40) fprintf(stderr, "[vk] memory: %llu MB from type %u (heap %u, flags %#x) failed (%d): fallback type %d -> %d\n",
            (unsigned long long)(size >> 20), want, wh, wf, r, best, r2);
        r = r2;
    } else if (nlog++ < 40) fprintf(stderr, "[vk] memory: %llu MB from type %u (heap %u, flags %#x) failed (%d), no fallback\n", (unsigned long long)(size >> 20), want, wh, wf, r);
    if (r < 0 && on) {   /* still nothing: give back our idle upload buffers and try once more */
        uint64_t fr = astc_trim_free_blocks();
        if (fr) {
            r = ((PFN_AM_)e->host)(c->x[0], ai, NULL, pmem);
            if (r < 0 && best >= 0) { uint8_t ai2[32]; memcpy(ai2, ai, 32); *(uint32_t *)(ai2 + 24) = (uint32_t)best; r = ((PFN_AM_)e->host)(c->x[0], ai2, NULL, pmem); }
            static int ntrim; if (ntrim++ < 20) fprintf(stderr, "[vk] memory: freed %llu MB of idle texture upload buffers, retry -> %d\n", (unsigned long long)(fr >> 20), r);
        }
    }
    if (r < 0) {   /* how full the GPU was (first failures, then at most every 30 s) */
        static double last_rep = -1e9; static int nrep; double now = mono();
        if (nrep < 3 || now - last_rep > 30) { nrep++; last_rep = now; rt_vk_mem_report("at a failed allocation"); }
    }
    c->x[0] = (uint64_t)(int64_t)r;
}
/* [rb10] (2026-12-11, ticket #0049: Intel UHD Graphics 730) the game makes a few A2R10G10B10_UINT_PACK32 (62) images
 * (1x1, transfer + sampled). That format is optional in Vulkan; Intel's Windows driver does not offer it and vkCreateImage
 * fails (-1) -> DEV ERROR 12157 -> the game closes before the menu. A2B10G10R10_UINT_PACK32 (68) is mandatory and holds
 * the same 32 bits with red and blue in each other's place: such images are made as 68, their views read R and B swapped,
 * clears get R and B swapped; copies stay bit-exact. Only for images without colour-attachment / storage usage. Used when
 * the GPU lacks SAMPLED for 62 or the create fails. WZM_RB10=0 off, WZM_RB10=2 forces it (test). */
static uint64_t rb10_imgs[256]; static int rb10_n; static pthread_mutex_t rb10_mu = PTHREAD_MUTEX_INITIALIZER;
static void rb10_add(uint64_t img) { pthread_mutex_lock(&rb10_mu); if (rb10_n < 256) rb10_imgs[rb10_n++] = img; pthread_mutex_unlock(&rb10_mu); }
static int rb10_has(uint64_t img, int del) {
    int r = 0; if (!rb10_n) return 0; pthread_mutex_lock(&rb10_mu);
    for (int i = 0; i < rb10_n; i++) if (rb10_imgs[i] == img) { r = 1; if (del) rb10_imgs[i] = rb10_imgs[--rb10_n]; break; }
    pthread_mutex_unlock(&rb10_mu); return r;
}
static int rb10_mode(void) { static int m = -1; if (m < 0) { const char *e = getenv("WZM_RB10"); m = e ? atoi(e) : 1; } return m; }
static int rb10_need(void) {   /* 1: the GPU cannot sample format 62 (optimal tiling) */
    static int need = -1;
    if (need < 0 && last_phys) {
        uint32_t fp[3] = {0}; ((void (*)(void *, uint32_t, void *))get_export("vkGetPhysicalDeviceFormatProperties"))(last_phys, 62, fp);
        need = !(fp[1] & 1);
        if (need) { fprintf(stderr, "[vk] this GPU has no A2R10G10B10_UINT images (format 62, optimal features %#x): they are made as A2B10G10R10_UINT (68), red / blue swapped in their views\n", fp[1]); fflush(stderr); }
    }
    return need > 0;
}
static void h_create_image(Ctx *c) {   /* (device, pCreateInfo, pAllocator, pImage) */
    uint8_t ci[88]; memcpy(ci, P(1), 88);
    uint32_t fmt = *(uint32_t *)(ci + 24), w = *(uint32_t *)(ci + 28), hgt = *(uint32_t *)(ci + 32);
    if (fmt >= 124 && fmt <= 130) {   /* depth formats in use (D16 124, X8_D24 125, D32F 126, S8 127, D16_S8 128, D24_S8 129, D32F_S8 130) */
        static long long seen[7]; if (seen[fmt - 124]++ < 2) fprintf(stderr, "[vk] depth image format %u, %ux%u, samples %u, usage %#x\n", fmt, w, hgt, *(uint32_t *)(ci + 48), *(uint32_t *)(ci + 56));
    }
    {   /* Audit 3D scene color/depth render-target vkCreateImage dimensions */
        uint32_t uflags = *(uint32_t *)(ci + 56);
        if ((uflags & 0x30u) && w >= 512 && hgt >= 256 && w > hgt && *(uint32_t *)(ci + 40) <= 2) {
            extern void rt_vk_note_scene_rt(uint32_t w, uint32_t h, uint32_t fmt, uint32_t usage);
            rt_vk_note_scene_rt(w, hgt, fmt, uflags);
        }
    }
    int conv = astc_enabled() && is_astc(fmt) && !gpu_samples(fmt);
    *(uint32_t *)(ci + 24) = d24_fmt(fmt);
    int r32 = fmt == 76 && (*(uint32_t *)(ci + 56) & 0x10) && r32_on();      /* R16_SFLOAT colour attachment -> R32_SFLOAT */
    if (r32) { *(uint32_t *)(ci + 24) = 100; static int said; if (!said++) fprintf(stderr, "[vk] R16_SFLOAT colour targets (linear depth) are created as R32_SFLOAT\n"); }
    Patches ps = {0}; int bc7 = conv && bc7_for(fmt, ci);
    if (conv) {
        *(uint32_t *)(ci + 24) = bc7 ? (astc_srgb(fmt) ? 146 : 145) : astc_srgb(fmt) ? 43 : 37;   /* BC7_SRGB / _UNORM, else R8G8B8A8_SRGB / _UNORM */
        *(uint32_t *)(ci + 16) = (*(uint32_t *)(ci + 16) & ~0x80u) | 0x8u; /* - BLOCK_TEXEL_VIEW_COMPATIBLE, + MUTABLE_FORMAT */
        static const int32_t fl[] = { 1000147000 };                         /* VkImageFormatListCreateInfo: lists ASTC */
        unlink_stypes(&ps, (uint64_t)(uintptr_t)(ci + 8), fl, 1);
    }
    int rb = fmt == 62 && rb10_mode() && !(*(uint32_t *)(ci + 56) & 0x18) && (rb10_mode() == 2 || rb10_need());   /* [rb10] */
    if (rb) { static const int32_t fl[] = { 1000147000 }; *(uint32_t *)(ci + 24) = 68; unlink_stypes(&ps, (uint64_t)(uintptr_t)(ci + 8), fl, 1); }
    VkResult r = ((VkResult (*)(void *, void *, void *, void *))ENT()->host)(P(0), ci, NULL, P(3));
    if (r != 0 && fmt == 62 && !rb && rb10_mode() && !(*(uint32_t *)(ci + 56) & 0x18)) {   /* [rb10] refused anyway: once more as 68 */
        static const int32_t fl[] = { 1000147000 }; *(uint32_t *)(ci + 24) = 68; unlink_stypes(&ps, (uint64_t)(uintptr_t)(ci + 8), fl, 1);
        VkResult r2 = ((VkResult (*)(void *, void *, void *, void *))ENT()->host)(P(0), ci, NULL, P(3));
        fprintf(stderr, "[vk] vkCreateImage format 62 %ux%u -> %d; as A2B10G10R10_UINT (68) -> %d\n", w, hgt, r, r2); fflush(stderr);
        if (r2 == 0) { r = 0; rb = 1; }
    }
    if (rb && r == 0) { static int nl; if (nl++ < 4) { fprintf(stderr, "[vk] format 62 image %ux%u made as 68 (red / blue swapped in its views)\n", w, hgt); fflush(stderr); } rb10_add(ld64(A(3))); }
    undo(&ps);
    if (r == 0 && r32) r32_add(ld64(A(3)));
    if (r == 0) fx_img_note(ld64(A(3)), *(uint32_t *)(ci + 24), *(uint32_t *)(ci + 56), w, hgt);   /* [fsr4] */
    pthread_mutex_lock(&fs_mu); FmtStat *f = fstat_get(fmt);
    if (r == 0) { f->created++; f->mips_px += (long long)w * hgt; } else f->failed++;
    pthread_mutex_unlock(&fs_mu);
    if (r == 0 && conv) {
        ConvImg *ci2 = calloc(1, sizeof *ci2);
        ci2->orig = fmt; ci2->fmt = *(uint32_t *)(ci + 24); ci2->w = w; ci2->h = hgt; ci2->mips = *(uint32_t *)(ci + 40); ci2->layers = *(uint32_t *)(ci + 44);
        astc_block_dims(fmt, &ci2->bw, &ci2->bh); ci2->bc7 = bc7;
        pthread_mutex_lock(&astc_mu); hm_put(&m_img, ld64(A(3)), ci2); astc_stat_images++; if (bc7) astc_stat_bc7++; pthread_mutex_unlock(&astc_mu);
    }
    if (r != 0) { static int nf = 0; if (nf < 30) { nf++; fprintf(stderr, "[vk] vkCreateImage format %u %ux%u usage %#x -> %d\n", fmt, w, hgt, ld32(A(1) + 56), r); } }
    if (r == 0 && *(uint32_t *)(ci + 20) == 0) {              /* VK_IMAGE_TYPE_1D */
        int k1 = img1d_add(ld64(A(3)), w, fmt);
        if (img1d_log()) fprintf(stderr, "[img1d] #%d create %#llx: format %u, %ux%ux%u, %u mips, %u layers, usage %#x, flags %#x, tiling %u\n", k1, (unsigned long long)ld64(A(3)),
                fmt, w, hgt, *(uint32_t *)(ci + 36), *(uint32_t *)(ci + 40), *(uint32_t *)(ci + 44), *(uint32_t *)(ci + 56), *(uint32_t *)(ci + 16), *(uint32_t *)(ci + 52));
    }
    RET(r);
}
static void h_destroy_image(Ctx *c) {   /* (device, image, pAllocator) */
    pthread_mutex_lock(&astc_mu); ConvImg *ci = hm_del(&m_img, A(1)); pthread_mutex_unlock(&astc_mu);
    r32_has(A(1), 1); rb10_has(A(1), 1);   /* [rb10] */
    img1d_forget(A(1));
    fx_forget_image(A(1)); mbg_forget_image(A(1));   /* [fsr4live] [mbglive] */
    ((void (*)(void *, uint64_t, void *))ENT()->host)(P(0), A(1), NULL);
    if (ci && ci->own_mem) ((void (*)(void *, uint64_t, void *))get_export("vkFreeMemory"))(P(0), ci->own_mem, NULL);
    free(ci);
}
static void h_destroy_image_view(Ctx *c) {   /* (device, view, pAllocator) [fsr4live] our framebuffers on the game's view go with it */
    fx_forget_view(A(1)); mbg_forget_view(A(1));
    ((void (*)(void *, uint64_t, void *))ENT()->host)(P(0), A(1), NULL);
}
/* Converted (ASTC -> RGBA8) images can get memory of their own. Suspected: the game sub-allocates its textures from big blocks and
 * places them by its own ASTC sizes; the RGBA8 image is up to 16x larger, so bound at the game's offset it ran over the
 * next textures in the block, and those writes showed up as patches of other textures (black / beige blotches on
 * operator skin, hair and gear). The game only reaches these images through copies and views, never through the
 * memory itself, so where the memory lives is invisible to it. Measured: the game uses the RGBA8 sizes we report, 0 of
 * 39k binds overlap, so this is off by default (it doubled the memory); WZM_ASTC_OWN_MEMORY=1 turns it on. */
static uint64_t conv_own_memory(void *dev, uint64_t img) {   /* 0 = could not: bind as the game asked */
    static int on = -1; if (on < 0) { const char *e = getenv("WZM_ASTC_OWN_MEMORY"); on = e && !strcmp(e, "1"); }   /* off: the game places them correctly (0 overlaps measured) */
    if (!on) return 0;
    uint64_t rq[3]; ((void (*)(void *, uint64_t, void *))get_export("vkGetImageMemoryRequirements"))(dev, img, rq);
    static uint8_t mp[520]; static int have; if (!have) { ((void (*)(void *, void *))get_export("vkGetPhysicalDeviceMemoryProperties"))(last_phys, mp); have = 1; }
    uint32_t n = *(uint32_t *)mp; int type = -1;
    for (uint32_t i = 0; i < n && i < 32; i++) if ((rq[2] >> i & 1) && (*(uint32_t *)(mp + 4 + 8 * i) & 1)) { type = (int)i; break; }   /* device-local */
    if (type < 0) for (uint32_t i = 0; i < n && i < 32; i++) if (rq[2] >> i & 1) { type = (int)i; break; }
    if (type < 0) return 0;
    uint8_t ai[32]; memset(ai, 0, sizeof ai); *(int32_t *)ai = 5; *(uint64_t *)(ai + 16) = rq[0]; *(uint32_t *)(ai + 24) = (uint32_t)type;
    uint64_t mem = 0;
    if (((VkResult (*)(void *, void *, void *, uint64_t *))get_export("vkAllocateMemory"))(dev, ai, NULL, &mem) != 0) {
        static int nw = 0; if (nw++ < 5) fprintf(stderr, "[astc] no memory of its own for a converted image (%llu bytes): bound as the game asked\n", (unsigned long long)rq[0]);
        return 0;
    }
    return mem;
}
/* diagnostics: would the converted image, at the game's offset, run into the next converted image bound in that memory? */
static long long conv_binds, conv_overlaps;
static void conv_bind_check(void *dev, uint64_t img, uint64_t mem, uint64_t off) {
    static uint64_t lmem[64], loff[64], lend[64]; static int nl;
    uint64_t rq[3]; ((void (*)(void *, uint64_t, void *))get_export("vkGetImageMemoryRequirements"))(dev, img, rq);
    pthread_mutex_lock(&astc_mu);
    conv_binds++;
    int k = -1; for (int i = 0; i < nl; i++) if (lmem[i] == mem) { k = i; break; }
    if (k >= 0 && off > loff[k] && off < lend[k]) { conv_overlaps++; if (conv_overlaps <= 10) fprintf(stderr, "[astc] game binds a converted image at offset %llu of a block where the previous one (offset %llu) needs up to %llu: they overlap\n", (unsigned long long)off, (unsigned long long)loff[k], (unsigned long long)lend[k]); }
    if (k < 0) { k = nl < 64 ? nl++ : (int)(conv_binds % 64); lmem[k] = mem; }
    loff[k] = off; lend[k] = off + rq[0];
    pthread_mutex_unlock(&astc_mu);
}
static void h_bind_image_memory(Ctx *c) {   /* (device, image, memory, memoryOffset) */
    pthread_mutex_lock(&astc_mu); ConvImg *ci = hm_get(&m_img, A(1)); pthread_mutex_unlock(&astc_mu);
    if (ci) conv_bind_check(P(0), A(1), A(2), A(3));
    uint64_t own = ci && !ci->own_mem ? conv_own_memory(P(0), A(1)) : 0;
    if (own) {
        VkResult r = ((VkResult (*)(void *, uint64_t, uint64_t, uint64_t))ENT()->host)(P(0), A(1), own, 0);
        if (r == 0) { pthread_mutex_lock(&astc_mu); ConvImg *c2 = hm_get(&m_img, A(1)); if (c2) c2->own_mem = own; pthread_mutex_unlock(&astc_mu);
            static long long nb = 0; if (++nb == 1) fprintf(stderr, "[astc] converted images get memory of their own (not the game's ASTC-sized slots)\n"); RET(0); return; }
        ((void (*)(void *, uint64_t, void *))get_export("vkFreeMemory"))(P(0), own, NULL);
    }
    RET(((VkResult (*)(void *, uint64_t, uint64_t, uint64_t))ENT()->host)(P(0), A(1), A(2), A(3)));
}
static void h_bind_image_memory2(Ctx *c) {   /* (device, count, VkBindImageMemoryInfo*: image 16, memory 24, offset 32; 40 bytes) */
    uint32_t n = (uint32_t)A(1);
    uint8_t *bi = malloc(40ull * (n ? n : 1)); memcpy(bi, P(2), 40ull * n);
    uint64_t *own = calloc(n ? n : 1, 8);
    for (uint32_t i = 0; i < n; i++) {
        uint64_t img = *(uint64_t *)(bi + 40ull * i + 16);
        pthread_mutex_lock(&astc_mu); ConvImg *ci = hm_get(&m_img, img); pthread_mutex_unlock(&astc_mu);
        if (ci) conv_bind_check(P(0), img, *(uint64_t *)(bi + 40ull * i + 24), *(uint64_t *)(bi + 40ull * i + 32));
        if (ci && !ci->own_mem && (own[i] = conv_own_memory(P(0), img)) != 0) { *(uint64_t *)(bi + 40ull * i + 24) = own[i]; *(uint64_t *)(bi + 40ull * i + 32) = 0; }
    }
    VkResult r = ((VkResult (*)(void *, uint32_t, void *))ENT()->host)(P(0), n, bi);
    for (uint32_t i = 0; i < n; i++) if (own[i]) {
        if (r == 0) { pthread_mutex_lock(&astc_mu); ConvImg *c2 = hm_get(&m_img, *(uint64_t *)(bi + 40ull * i + 16)); if (c2) c2->own_mem = own[i]; pthread_mutex_unlock(&astc_mu); }
        else ((void (*)(void *, uint64_t, void *))get_export("vkFreeMemory"))(P(0), own[i], NULL);
    }
    free(bi); free(own);
    RET(r);
}
/* VkImageViewCreateInfo: sType 0, pNext 8, flags 16, image 24, viewType 32, format 36, components 40, subresourceRange 56 (80) */
static void h_create_image_view(Ctx *c) {   /* (device, pCreateInfo, pAllocator, pView) */
    uint8_t vi[80]; memcpy(vi, P(1), 80);
    uint32_t fmt = *(uint32_t *)(vi + 36);
    *(uint32_t *)(vi + 36) = d24_fmt(fmt);
    if (fmt == 76 && r32_has(*(uint64_t *)(vi + 24), 0)) *(uint32_t *)(vi + 36) = 100;
    if (fmt == 62 && rb10_has(*(uint64_t *)(vi + 24), 0)) {   /* [rb10] made as 68: read R where 68 has B and B where it has R */
        *(uint32_t *)(vi + 36) = 68;
        for (int k = 0; k < 4; k++) { uint32_t *cs = (uint32_t *)(vi + 40) + k; uint32_t v = *cs ? *cs : 3u + (uint32_t)k; *cs = v == 3 ? 5 : v == 5 ? 3 : v; }   /* identity resolved, R <-> B */
    }
    if (is_astc(fmt)) {
        pthread_mutex_lock(&astc_mu); ConvImg *ci = hm_get(&m_img, *(uint64_t *)(vi + 24)); pthread_mutex_unlock(&astc_mu);
        if (ci) *(uint32_t *)(vi + 36) = ci->bc7 ? (astc_srgb(fmt) ? 146 : 145) : astc_srgb(fmt) ? 43 : 37;
    }
    { int k = img1d_is(*(uint64_t *)(vi + 24));
      if (k && img1d_log()) fprintf(stderr, "[img1d] #%d view: type %u, format %u, mips %u+%u, layers %u+%u\n", k, *(uint32_t *)(vi + 32), fmt, *(uint32_t *)(vi + 60), *(uint32_t *)(vi + 64), *(uint32_t *)(vi + 68), *(uint32_t *)(vi + 72)); }
    VkResult vr = ((VkResult (*)(void *, void *, void *, void *))ENT()->host)(P(0), vi, NULL, P(3));
    if (vr == 0) mbg_view_note(ld64(A(3)), *(uint64_t *)(vi + 24), fmt);   /* menu picture: which image a framebuffer's view shows */
    RET(vr);
}
/* --- where buffer contents live on the host --- */
static void bind_buf(uint64_t buf, uint64_t mem, uint64_t off) {
    BufBind *b = malloc(sizeof *b); b->mem = mem; b->off = off;
    pthread_mutex_lock(&astc_mu); free(hm_del(&m_buf, buf)); hm_put(&m_buf, buf, b); pthread_mutex_unlock(&astc_mu);
}
static void h_bind_buffer_memory(Ctx *c) {   /* (device, buffer, memory, memoryOffset) */
    VkResult r = ((VkResult (*)(void *, uint64_t, uint64_t, uint64_t))ENT()->host)(P(0), A(1), A(2), A(3));
    if (r == 0) bind_buf(A(1), A(2), A(3));
    RET(r);
}
static void h_bind_buffer_memory2(Ctx *c) {   /* (device, count, VkBindBufferMemoryInfo*: buffer 16, memory 24, offset 32; 40 bytes) */
    VkResult r = ((VkResult (*)(void *, uint32_t, void *))ENT()->host)(P(0), (uint32_t)A(1), P(2));
    if (r == 0) for (uint32_t i = 0; i < (uint32_t)A(1); i++) { uint64_t e = A(2) + 40ull * i; bind_buf(ld64(e + 16), ld64(e + 24), ld64(e + 32)); }
    RET(r);
}
static void h_destroy_buffer(Ctx *c) {   /* (device, buffer, pAllocator) */
    pthread_mutex_lock(&astc_mu); free(hm_del(&m_buf, A(1))); pthread_mutex_unlock(&astc_mu);
    ((void (*)(void *, uint64_t, void *))ENT()->host)(P(0), A(1), NULL);
}
/* development: every mapped block's host address, for rt_vk_memfind (wzm_memfind.flag in main.c) */
static uint8_t *mf_base[4096]; static int mf_n;
/* Scan the mapped GPU memory for an array of static-model instance records as the LOD pick shader
 * (smodel_surf_gen_pass_compacted) reads them: 8 bytes, w0 = model index | resident-LOD bits << 16,
 * w1 = first LOD | LOD count << 8 | 8 << 16. Prints runs of >= 64 such records to memfind_out.txt. */
void rt_vk_memfind(void) {
    FILE *o = fopen("memfind_out.txt", "ab"); if (!o) return;
    int n = mf_n; fprintf(o, "== scan of %d mapped blocks\n", n);
    for (int b = 0; b < n; b++) {
        uint8_t *p = mf_base[b]; MEMORY_BASIC_INFORMATION mi;
        if (!p || !VirtualQuery(p, &mi, sizeof mi) || mi.State != MEM_COMMIT) continue;
        uint8_t *end = (uint8_t *)mi.BaseAddress + mi.RegionSize; const uint32_t *w = (const uint32_t *)p;
        size_t nw = (size_t)(end - p) / 4, run = 0, first = 0;
        for (size_t i = 0; i + 1 < nw; i += 2) {
            uint32_t w0 = w[i], w1 = w[i + 1];
            uint32_t st = w1 & 255, cnt = (w1 >> 8) & 255, mask = (w0 >> 16) & 255;
            int ok = ((w1 >> 16) & 255) == 8 && (w1 >> 24) == 0 && cnt >= 1 && cnt <= 6 && st < 8 && (mask & (1u << st));
            if (ok) { if (!run) first = i; run++; }
            if (!ok || i + 3 >= nw) { if (run >= 64) fprintf(o, "run of %zu records at %p (block %d base %p, region %zu bytes); first w0 %08x w1 %08x\n",
                                                 run, (void *)(w + first), b, (void *)p, (size_t)mi.RegionSize, w[first], w[first + 1]);
                                       run = 0; }
        }
    }
    fclose(o);
}
static void h_map_memory(Ctx *c) {   /* (device, memory, offset, size, flags, ppData) */
    VkResult r = ((VkResult (*)(void *, uint64_t, uint64_t, uint64_t, uint32_t, void *))ENT()->host)(P(0), A(1), A(2), A(3), (uint32_t)A(4), P(5));
    if (r == 0 && A(5)) { pthread_mutex_lock(&astc_mu); if (mf_n < 4096) mf_base[mf_n++] = (uint8_t *)(uintptr_t)ld64(A(5)); pthread_mutex_unlock(&astc_mu); }
    if (r == 0 && A(5)) {
        MemMap *m = malloc(sizeof *m); m->base = (uint8_t *)(uintptr_t)ld64(A(5)) - A(2);
        pthread_mutex_lock(&astc_mu); free(hm_del(&m_mem, A(1))); hm_put(&m_mem, A(1), m); pthread_mutex_unlock(&astc_mu);
    }
    RET(r);
}
static void h_unmap_memory(Ctx *c) {   /* (device, memory) */
    pthread_mutex_lock(&astc_mu); free(hm_del(&m_mem, A(1))); pthread_mutex_unlock(&astc_mu);
    ((void (*)(void *, uint64_t))ENT()->host)(P(0), A(1));
}
static void h_free_memory(Ctx *c) {   /* (device, memory, pAllocator) */
    pthread_mutex_lock(&astc_mu); free(hm_del(&m_mem, A(1))); pthread_mutex_unlock(&astc_mu);
    ((void (*)(void *, uint64_t, void *))ENT()->host)(P(0), A(1), NULL);
}

/* --- per command buffer state --- */
static CmdState *cmd_state(uint64_t cmd, int create) {   /* astc_mu held */
    CmdState *s = hm_get(&m_cmd, cmd);
    if (!s && create) { s = calloc(1, sizeof *s); hm_put(&m_cmd, cmd, s); }
    return s;
}
static void vt_check_run(CmdState *s);
static void cmd_release(CmdState *s) {   /* astc_mu held: the GPU is done with this command buffer */
    if (s->nvt) vt_check_run(s);
    for (int i = 0; i < s->nblocks; i++) {
        s->blocks[i]->used = 0;
        if (nfree_blocks == capfree_blocks) { capfree_blocks = capfree_blocks ? capfree_blocks * 2 : 64; free_blocks = realloc(free_blocks, capfree_blocks * sizeof *free_blocks); }
        free_blocks[nfree_blocks++] = s->blocks[i];
    }
    s->nblocks = 0; s->njobs = 0; s->nsec = 0; s->nvia = 0;
}
static void cmd_forget(uint64_t cmd) {   /* astc_mu held */
    CmdState *s = hm_del(&m_cmd, cmd);
    if (s) { cmd_release(s); free(s->jobs); free(s->blocks); free(s->secondaries); free(s->vt); free(s->via); free(s); }
}
static void h_allocate_cmd(Ctx *c) {   /* (device, VkCommandBufferAllocateInfo*: pool 16, level 24, count 28, pCmds) */
    VkResult r = ((VkResult (*)(void *, void *, void *))ENT()->host)(P(0), P(1), P(2));
    if (r == 0) {
        uint64_t pool = ld64(A(1) + 16); uint32_t n = ld32(A(1) + 28);
        pthread_mutex_lock(&astc_mu);
        for (uint32_t i = 0; i < n; i++) { uint64_t cmd = ld64(A(2) + 8ull * i); cmd_forget(cmd); cmd_state(cmd, 1)->pool = pool; }
        pthread_mutex_unlock(&astc_mu);
    }
    RET(r);
}
static void h_free_cmds(Ctx *c) {   /* (device, pool, count, pCmds) */
    pthread_mutex_lock(&astc_mu);
    for (uint32_t i = 0; i < (uint32_t)A(2); i++) cmd_forget(ld64(A(3) + 8ull * i));
    pthread_mutex_unlock(&astc_mu);
    ((void (*)(void *, uint64_t, uint32_t, void *))ENT()->host)(P(0), A(1), (uint32_t)A(2), P(3));
}
static void pool_release(uint64_t pool, int forget) {   /* astc_mu held */
    for (size_t i = 0; i < m_cmd.cap; i++) {
        HEnt *e = &m_cmd.e[i]; if (!e->k || !e->v || e->v == HM_TOMB) continue;
        CmdState *s = e->v; if (s->pool != pool) continue;
        if (forget) cmd_forget(e->k); else cmd_release(s);
    }
}
static void h_reset_pool(Ctx *c) {   /* (device, pool, flags) */
    pthread_mutex_lock(&astc_mu); pool_release(A(1), 0); pthread_mutex_unlock(&astc_mu);
    RET(((VkResult (*)(void *, uint64_t, uint32_t))ENT()->host)(P(0), A(1), (uint32_t)A(2)));
}
static void h_destroy_pool(Ctx *c) {   /* (device, pool, pAllocator) */
    pthread_mutex_lock(&astc_mu); pool_release(A(1), 1); pthread_mutex_unlock(&astc_mu);
    ((void (*)(void *, uint64_t, void *))ENT()->host)(P(0), A(1), NULL);
}
static void trk_clear(uint64_t cmd);
static void h_begin_cmd(Ctx *c) {   /* (cmd, pBeginInfo) */
    trk_clear(A(0));
    pthread_mutex_lock(&astc_mu); CmdState *s = cmd_state(A(0), 0); if (s) cmd_release(s); pthread_mutex_unlock(&astc_mu);
    RET(((VkResult (*)(uint64_t, void *))ENT()->host)(A(0), P(1)));
}
static void h_reset_cmd(Ctx *c) {   /* (cmd, flags) */
    trk_clear(A(0));
    pthread_mutex_lock(&astc_mu); CmdState *s = cmd_state(A(0), 0); if (s) cmd_release(s); pthread_mutex_unlock(&astc_mu);
    RET(((VkResult (*)(uint64_t, uint32_t))ENT()->host)(A(0), (uint32_t)A(1)));
}
static void h_exec_cmds(Ctx *c) {   /* (primary, count, pSecondaries) */
    pthread_mutex_lock(&astc_mu);
    CmdState *s = cmd_state(A(0), 1);
    for (uint32_t i = 0; i < (uint32_t)A(1); i++) {
        if (s->nsec == s->capsec) { s->capsec = s->capsec ? s->capsec * 2 : 8; s->secondaries = realloc(s->secondaries, s->capsec * sizeof *s->secondaries); }
        s->secondaries[s->nsec++] = ld64(A(2) + 8ull * i);
    }
    pthread_mutex_unlock(&astc_mu);
    ((void (*)(uint64_t, uint32_t, void *))ENT()->host)(A(0), (uint32_t)A(1), P(2));
}

/* --- our upload buffers --- */
static Block *block_new(uint64_t need) {   /* astc_mu held */
    void *dev = last_device; if (!dev) return NULL;
    uint64_t size = need > (16ull << 20) ? need : (16ull << 20);
    typedef VkResult (*PFN_CB)(void *, void *, void *, uint64_t *);
    typedef void (*PFN_REQ)(void *, uint64_t, void *);
    typedef VkResult (*PFN_AM)(void *, void *, void *, uint64_t *);
    typedef VkResult (*PFN_BBM)(void *, uint64_t, uint64_t, uint64_t);
    typedef VkResult (*PFN_MM)(void *, uint64_t, uint64_t, uint64_t, uint32_t, void **);
    typedef void (*PFN_MP)(void *, void *);
    PFN_CB cb = (PFN_CB)get_export("vkCreateBuffer"); PFN_REQ req = (PFN_REQ)get_export("vkGetBufferMemoryRequirements");
    PFN_AM am = (PFN_AM)get_export("vkAllocateMemory"); PFN_BBM bbm = (PFN_BBM)get_export("vkBindBufferMemory");
    PFN_MM mm = (PFN_MM)get_export("vkMapMemory"); PFN_MP mp = (PFN_MP)get_export("vkGetPhysicalDeviceMemoryProperties");
    /* VkBufferCreateInfo: sType 12, pNext, flags, size 24, usage 32 (TRANSFER_SRC 1), sharingMode 36 ... (56 bytes) */
    uint8_t bi[56]; memset(bi, 0, sizeof bi); *(int32_t *)bi = 12; *(uint64_t *)(bi + 24) = size; *(uint32_t *)(bi + 32) = 1 | 2 | 0x20;   /* TRANSFER_SRC | TRANSFER_DST (virtual texture copies) | STORAGE_BUFFER (GPU decode) */
    uint64_t buf = 0; if (cb(dev, bi, NULL, &buf) != 0) return NULL;
    uint64_t rq[3]; req(dev, buf, rq);                     /* size, alignment, memoryTypeBits */
    static uint8_t mprops[520]; static int have_mp; if (!have_mp) { mp(last_phys, mprops); have_mp = 1; }
    uint32_t ntypes = *(uint32_t *)mprops; int type = -1;
    for (uint32_t i = 0; i < ntypes && i < 32; i++) {
        uint32_t fl = *(uint32_t *)(mprops + 4 + 8 * i);
        if ((rq[2] >> i & 1) && (fl & 6) == 6) { type = (int)i; if (!(fl & 1)) break; }   /* host-visible+coherent; prefer not device-local */
    }
    uint64_t mem = 0; void *ptr = NULL;
    if (type < 0) goto failed;
    /* VkMemoryAllocateInfo: sType 5, pNext, allocationSize 16, memoryTypeIndex 24 (32 bytes) */
    uint8_t ai[32]; memset(ai, 0, sizeof ai); *(int32_t *)ai = 5; *(uint64_t *)(ai + 16) = rq[0]; *(uint32_t *)(ai + 24) = (uint32_t)type;
    if (am(dev, ai, NULL, &mem) != 0) { mem = 0; goto failed; }
    if (bbm(dev, buf, mem, 0) != 0) goto failed;
    if (mm(dev, mem, 0, ~0ull, 0, &ptr) != 0 || !ptr) goto failed;
    Block *b = calloc(1, sizeof *b); b->buf = buf; b->mem = mem; b->ptr = ptr; b->size = size;
    static int nb = 0; nb++; if (nb <= 8 || nb % 16 == 0) fprintf(stderr, "[astc] upload buffer #%d: %llu MB\n", nb, (unsigned long long)(size >> 20));
    return b;
failed:   /* graphics memory is full: keep nothing of it (this comes again with every texture) */
    ((void (*)(void *, uint64_t, void *))get_export("vkDestroyBuffer"))(dev, buf, NULL);
    if (mem) ((void (*)(void *, uint64_t, void *))get_export("vkFreeMemory"))(dev, mem, NULL);
    return NULL;
}
/* space for `need` bytes in one of cmd's upload buffers: returns the block, offset in *off (astc_mu held) */
static Block *cmd_alloc(CmdState *s, uint64_t need, uint64_t *off) {
    need = (need + 15) & ~15ull;
    if (s->nblocks) { Block *b = s->blocks[s->nblocks - 1]; if (b->size - b->used >= need) { *off = b->used; b->used += need; return b; } }
    Block *b = NULL;
    for (int i = 0; i < nfree_blocks; i++) if (free_blocks[i]->size >= need) { b = free_blocks[i]; free_blocks[i] = free_blocks[--nfree_blocks]; break; }
    if (!b) b = block_new(need);
    if (!b) return NULL;
    if (s->nblocks == s->capblocks) { s->capblocks = s->capblocks ? s->capblocks * 2 : 4; s->blocks = realloc(s->blocks, s->capblocks * sizeof *s->blocks); }
    s->blocks[s->nblocks++] = b; b->used = need; *off = 0;
    return b;
}

/* VkBufferImageCopy (56 bytes): bufferOffset 0, bufferRowLength 8, bufferImageHeight 12, imageSubresource 16 (aspect,
 * mipLevel 20, baseArrayLayer 24, layerCount 28), imageOffset 32 (x,y,z), imageExtent 44 (w,h,d) */
static uint8_t *buf_host_ptr(uint64_t buf, uint64_t off, uint64_t *mapped_mem);
/* Loading sync. While a map loads, the game on this PC sometimes ends up with wrong sky/ambient light for the whole
 * match (Verdansk: everything in shadow saturated blue). Letting the GPU finish every submit during the load prevents
 * it; what exactly races is not known yet. "Loading" is recognised by the upload rate: [graphics] load_sync_rate
 * (default 40) image uploads within one second switch the wait on, it stays on until 3 s after the rate dropped.
 * [graphics] load_sync=0 turns it off. No waiting during normal play. */
static double load_sync_until, load_sync_win; static int load_sync_n, load_sync_state;
static double mono(void);
extern volatile long long rt_hc_wait_us, rt_hc_uploads, rt_hc_astc_us, rt_hc_submits;   /* [hitch] per-frame counters (rt.c) */
extern void rt_hitch_frame(void);
static void wait_idle_timed(uint64_t q) { double a = mono(); ((VkResult (*)(uint64_t))get_export("vkQueueWaitIdle"))(q); __atomic_add_fetch(&rt_hc_wait_us, (long long)((mono() - a) * 1e6), __ATOMIC_RELAXED); }
/* (2026-12-10, stutter after a map loads) The upload rate alone also switched the wait on DURING PLAY: textures keep
 * streaming for minutes after a map comes up (landing, turning, new areas), and every burst of >= 40 uploads/s made
 * each submit wait for the GPU for 3 s - frames of 40-60 ms instead of ~9 ms, again and again in the first minutes of a
 * match (Rebirth: loading sync on/off 10 times; >33 ms frames 4 -> 94 per minute). The race it prevents happens during
 * the map load (progress-2026-11-26-verdansk-blue: waiting "only from Play until in-game" was clean), so the rate now
 * counts only while the front end / loading screen is up (frontend scene state != 0) and for [graphics]
 * load_sync_tail seconds (default 20) after the map's world took over (state 0). */
static int load_sync_phase(double now) {
    extern uint64_t rt_img_base; extern int rt_in_frontend(void);
    static double t0 = -1; static int tail = -1, told;
    if (tail < 0) tail = atoi(rt_setting("graphics", "load_sync_tail", "20"));
    if (!rt_img_base) return 1;
    if (rt_in_frontend()) { t0 = -1; told = 0; return 1; }
    if (t0 < 0) t0 = now;
    if (now - t0 < tail) return 1;
    if (!told) { told = 1; fprintf(stderr, "[vk] loading sync: map is up (%d s), no more waits for upload bursts in this match\n", tail); fflush(stderr); }
    return 0;
}
static void load_sync_upload(void) {   /* astc_mu held */
    static int rate = -1; if (rate < 0) rate = atoi(rt_setting("graphics", "load_sync_rate", "40"));
    double now = mono();
    if (now - load_sync_win > 1.0) { load_sync_win = now; load_sync_n = 0; }
    __atomic_add_fetch(&rt_hc_uploads, 1, __ATOMIC_RELAXED);
    if (++load_sync_n >= rate && load_sync_phase(now)) load_sync_until = now + 3.0;
}
/* A match is being created (lab_offline.c): keep the loading sync on for the first part of the map load whatever the
 * upload rate is. Verdansk with the base content started its uploads late and came up with the blue shadows again. */
void rt_load_sync_hold(double seconds) {
    pthread_mutex_lock(&astc_mu); double t = mono() + seconds; if (t > load_sync_until) load_sync_until = t; pthread_mutex_unlock(&astc_mu);
}
static int load_sync_now(void) {
    static int on = -1; if (on < 0) on = atoi(rt_setting("graphics", "load_sync", "1"));
    if (!on) return 0;
    pthread_mutex_lock(&astc_mu); int act = mono() < load_sync_until;
    if (act != load_sync_state) { static int shown; load_sync_state = act; if (shown < 60) { shown++; fprintf(stderr, "[vk] loading sync %s\n", act ? "on (many uploads)" : "off"); fflush(stderr); } }
    pthread_mutex_unlock(&astc_mu); return act;
}
/* Test: [debug] upload_check=1. For uploads into images we do not emulate, hash the start of the source bytes when the
 * copy is recorded, at submit, and after the GPU has finished that submit. A change during the last interval means the
 * game rewrote staging memory the GPU was still reading (or may have been). */
typedef struct { uint64_t cmd, buf, off, img; uint32_t w, h, d, mip; uint64_t h0, h1; } UpChk;
static UpChk upchk[4096]; static int nupchk; static pthread_mutex_t upchk_mu = PTHREAD_MUTEX_INITIALIZER;
static int upchk_on(void) { static int on = -1; if (on < 0) on = WZM_DEV && atoi(rt_setting("debug", "upload_check", "0")); return on; }
static uint64_t upchk_hash(uint64_t buf, uint64_t off, uint32_t n) {
    uint64_t mm = 0, hsh = 1469598103934665603ull; const uint8_t *p = buf_host_ptr(buf, off, &mm);   /* astc_mu held */
    if (!p) return 0;
    for (uint32_t i = 0; i < n; i++) { hsh ^= p[i]; hsh *= 1099511628211ull; }
    if (mm) ((void (*)(void *, uint64_t))get_export("vkUnmapMemory"))(last_device, mm);
    return hsh | 1;
}
static uint32_t upchk_len(const UpChk *u) { uint64_t n = (uint64_t)u->w * u->h * u->d; return n > 2048 ? 2048 : (uint32_t)(n ? n : 1); }
static void upchk_record(uint64_t cmd, uint64_t buf, uint64_t img, const uint8_t *r) {
    pthread_mutex_lock(&upchk_mu);
    if (nupchk < 4096) { UpChk *u = &upchk[nupchk++]; u->cmd = cmd; u->buf = buf; u->off = *(const uint64_t *)r; u->img = img; u->mip = *(const uint32_t *)(r + 20);
        u->w = *(const uint32_t *)(r + 44); u->h = *(const uint32_t *)(r + 48); u->d = *(const uint32_t *)(r + 52); u->h0 = upchk_hash(buf, u->off, upchk_len(u)); u->h1 = 0; }
    pthread_mutex_unlock(&upchk_mu);
}
static void upchk_submit(uint64_t cmd, int phase) {   /* phase 0: just before the submit; 1: after the GPU finished it */
    static long long tot, pre, post; static int shown;
    pthread_mutex_lock(&astc_mu); pthread_mutex_lock(&upchk_mu);
    for (int i = 0; i < nupchk; i++) { UpChk *u = &upchk[i]; if (u->cmd != cmd) continue;
        uint64_t hn = upchk_hash(u->buf, u->off, upchk_len(u));
        if (!phase) { u->h1 = hn; tot++; if (u->h0 && hn != u->h0) pre++; }
        else { if (u->h1 && hn != u->h1) { post++; if (shown < 200) { shown++; fprintf(stderr, "[upchk] source changed while the GPU was copying: image %llx mip %u extent %ux%ux%u, buffer %llx offset %llu (uploads %lld, changed before submit %lld, during %lld)\n",
                        (unsigned long long)u->img, u->mip, u->w, u->h, u->d, (unsigned long long)u->buf, (unsigned long long)u->off, tot, pre, post); fflush(stderr); } }
               upchk[i--] = upchk[--nupchk]; }
    }
    if (phase && tot && (tot % 2000) < 3 ) { static long long last; if (tot / 2000 != last) { last = tot / 2000; fprintf(stderr, "[upchk] uploads %lld, changed before submit %lld, during GPU copy %lld\n", tot, pre, post); fflush(stderr); } }
    pthread_mutex_unlock(&upchk_mu); pthread_mutex_unlock(&astc_mu);
}
/* Emulated ASTC image -> buffer -> emulated ASTC image. When a streamed picture grows by one size step, the game copies the
 * smaller mips from the previous image; mips whose sizes do not match (height or width rounded up to one block: a 512x64
 * picture has a 16x8 step, but mip 1 of the 32x8 step is 16x4) go through a staging buffer: vkCmdCopyImageToBuffer, a
 * barrier, vkCmdCopyBufferToImage (libgame 0x1887158 -> 0x18879c8). Without this hook
 *  - the upload half was decoded at submit, before the GPU had written the buffer: the small mips became whatever was in
 *    that memory (Winter Nuketown lamp posts blue from far away, on every start another colour), and
 *  - the GPU wrote BC7 / RGBA8 texels into room meant for ASTC blocks (4 to 16 times as much for 8x8 blocks), over the
 *    neighbouring data of the game's staging ring.
 * Now the first half goes to one of our own upload buffers and the second half copies from there, nothing is decoded.
 * [graphics] astc_via_buffer=0 / WZM_ASTC_VIA_BUFFER=0: the old behaviour, for comparisons. */
static long via_n_out, via_n_in;
static void h_copy_img_to_buf(Ctx *c) {   /* (cmd, srcImage, srcLayout, dstBuffer, regionCount, pRegions) */
    typedef void (*PFN)(uint64_t, uint64_t, uint32_t, uint64_t, uint32_t, const void *);
    static int on = -1;
    if (on < 0) { const char *e = getenv("WZM_ASTC_VIA_BUFFER"); int v = e ? strcmp(e, "0") != 0 : atoi(rt_setting("graphics", "astc_via_buffer", "1")) != 0;
        fprintf(stderr, "[astc] image copies through a buffer: %s\n", v ? "handled" : "NOT handled (switched off)"); fflush(stderr); on = v; }
    pthread_mutex_lock(&astc_mu);
    ConvImg *ip = hm_get(&m_img, A(1)), ci; if (ip) ci = *ip;
    if (!ip || !on) { pthread_mutex_unlock(&astc_mu); ((PFN)ENT()->host)(A(0), A(1), (uint32_t)A(2), A(3), (uint32_t)A(4), P(5)); return; }
    uint32_t n = (uint32_t)A(4); CmdState *s = cmd_state(A(0), 1);
    for (uint32_t i = 0; i < n; i++) {
        uint8_t r[56]; memcpy(r, (const void *)(uintptr_t)(A(5) + 56ull * i), 56);
        uint32_t mip = *(uint32_t *)(r + 20), layers = *(uint32_t *)(r + 28);
        int32_t ox = *(int32_t *)(r + 32), oy = *(int32_t *)(r + 36);
        uint32_t ew = *(uint32_t *)(r + 44), eh = *(uint32_t *)(r + 48), ed = *(uint32_t *)(r + 52); if (!ed) ed = 1;
        uint32_t mw = ci.w >> mip ? ci.w >> mip : 1, mh = ci.h >> mip ? ci.h >> mip : 1;
        if ((uint32_t)ox >= mw || (uint32_t)oy >= mh) continue;
        if (ew > mw - (uint32_t)ox) ew = mw - (uint32_t)ox;
        if (eh > mh - (uint32_t)oy) eh = mh - (uint32_t)oy;
        if (!ew || !eh || !layers) continue;
        uint32_t rl = (ew + 3) & ~3u, ih = (eh + 3) & ~3u; uint64_t layer = ci.bc7 ? (uint64_t)(rl / 4) * (ih / 4) * 16 : (uint64_t)rl * ih * 4, off = 0;
        Block *blk = cmd_alloc(s, layer * layers * ed, &off);
        if (!blk) { static int nw = 0; if (nw++ < 5) fprintf(stderr, "[astc] no upload buffer for an image copy through a buffer: skipped\n"); continue; }
        if (s->nvia == s->capvia) { s->capvia = s->capvia ? s->capvia * 2 : 16; s->via = realloc(s->via, s->capvia * sizeof *s->via); }
        struct ViaBuf *v = &s->via[s->nvia++];
        v->buf = A(3); v->off = *(uint64_t *)r; v->blk = blk; v->blk_off = off; v->layer = layer; v->rl = rl; v->ih = ih; v->w = ew; v->h = eh; v->layers = layers * ed; v->bc7 = ci.bc7; v->bw = ci.bw; v->bh = ci.bh;
        *(uint64_t *)r = off; *(uint32_t *)(r + 8) = rl; *(uint32_t *)(r + 12) = ih; *(uint32_t *)(r + 44) = ew; *(uint32_t *)(r + 48) = eh; *(uint32_t *)(r + 52) = ed;
        ((PFN)ENT()->host)(A(0), A(1), (uint32_t)A(2), blk->buf, 1, r);
        if (++via_n_out == 1 || via_n_out % 1000 == 0) { fprintf(stderr, "[astc] image copies through a buffer: %ld out, %ld in (this one: mip %u, %ux%u, %s)\n", via_n_out, via_n_in, mip, ew, eh, ci.bc7 ? "BC7" : "RGBA8"); fflush(stderr); }
    }
    pthread_mutex_unlock(&astc_mu);
}
/* the buffer half: is this upload's source something h_copy_img_to_buf put into one of our buffers? (astc_mu held; newest first) */
static struct ViaBuf *via_find(CmdState *s, uint64_t buf, uint64_t off, const ConvImg *ci, uint32_t slices) {
    for (int k = s->nvia - 1; k >= 0; k--) { struct ViaBuf *v = &s->via[k];
        if (v->buf == buf && v->off == off) return v->bc7 == ci->bc7 && v->bw == ci->bw && v->bh == ci->bh && v->layers >= slices ? v : NULL; }
    return NULL;
}
static void h_copy_buf_to_img(Ctx *c) {   /* (cmd, srcBuffer, dstImage, dstLayout, regionCount, pRegions) */
    typedef void (*PFN)(uint64_t, uint64_t, uint64_t, uint32_t, uint32_t, void *);
    pthread_mutex_lock(&astc_mu);
    load_sync_upload();
    ConvImg *ci = hm_get(&m_img, A(2));
    if (!ci) {
        if (upchk_on()) for (uint32_t i = 0; i < (uint32_t)A(4); i++) upchk_record(A(0), A(1), A(2), (const uint8_t *)(uintptr_t)(A(5) + 56ull * i));
        int k1 = img1d_is(A(2));
        /* The game never moves its 1-D images (light profile tables, 1x1 defaults) out of VK_IMAGE_LAYOUT_UNDEFINED: it
         * copies into them and samples them as GENERAL without any barrier. Phone drivers do not care; here the contents
         * are formally undefined (RenderDoc replays them as zero, which made every dynamic light black in captures).
         * The missing transition is added before the first upload. [graphics] image1d_transition=0 off. */
        if (k1 && img1d_moved(A(2))) {
            static int on = -1; if (on < 0) on = atoi(rt_setting("graphics", "image1d_transition", "1"));
            if (on) {
                uint8_t b[72]; memset(b, 0, sizeof b); *(int32_t *)b = 45; *(uint32_t *)(b + 20) = 0x1000 /* TRANSFER_WRITE */; *(uint32_t *)(b + 24) = 0; *(uint32_t *)(b + 28) = (uint32_t)A(3);
                *(uint32_t *)(b + 32) = ~0u; *(uint32_t *)(b + 36) = ~0u; *(uint64_t *)(b + 40) = A(2);
                *(uint32_t *)(b + 48) = 1; *(uint32_t *)(b + 56) = ~0u; *(uint32_t *)(b + 64) = ~0u;
                ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))get_export("vkCmdPipelineBarrier"))(A(0), 0x1, 0x1000, 0, 0, NULL, 0, NULL, 1, b);
                if (img1d_log()) fprintf(stderr, "[img1d] #%d: missing transition UNDEFINED -> %u added before the first upload\n", k1, (uint32_t)A(3));
            }
        }
        if (k1 && img1d_log()) {
            for (uint32_t i = 0; i < (uint32_t)A(4); i++) {
                const uint8_t *r = (const uint8_t *)(uintptr_t)(A(5) + 56ull * i); uint64_t mm = 0;
                uint32_t ew = *(const uint32_t *)(r + 44); const uint8_t *src = buf_host_ptr(A(1), *(const uint64_t *)r, &mm);
                { static int force = -1; if (force < 0) force = WZM_DEV && atoi(rt_setting("debug", "lut_force", "0"));     /* test: light profile table all white */
                  if (force && src && img1d_f[k1 - 1] == 9 && ew >= 2) memset((void *)src, 255, ew < 4096 ? ew : 4096); }
                unsigned mn = 255, mx = 0, nz = 0; if (src) for (uint32_t q = 0; q < ew && q < 4096; q++) { if (src[q] < mn) mn = src[q]; if (src[q] > mx) mx = src[q]; nz += src[q] != 0; }
                fprintf(stderr, "[img1d] #%d vkCmdCopyBufferToImage region %u/%u: layout %u, buffer off %llu rowlen %u imgh %u, aspect %#x mip %u layer %u+%u, offset %d,%d,%d extent %ux%ux%u; source bytes now: %s min %u max %u nonzero %u (first %u %u %u %u)\n",
                        k1, i, (uint32_t)A(4), (uint32_t)A(3), (unsigned long long)*(const uint64_t *)r, *(const uint32_t *)(r + 8), *(const uint32_t *)(r + 12), *(const uint32_t *)(r + 16), *(const uint32_t *)(r + 20),
                        *(const uint32_t *)(r + 24), *(const uint32_t *)(r + 28), *(const int32_t *)(r + 32), *(const int32_t *)(r + 36), *(const int32_t *)(r + 40), ew, *(const uint32_t *)(r + 48), *(const uint32_t *)(r + 52),
                        src ? "readable," : "not readable,", mn, mx, nz, src ? src[0] : 0, src ? src[1] : 0, src ? src[2] : 0, src ? src[3] : 0);
                if (mm) ((void (*)(void *, uint64_t))get_export("vkUnmapMemory"))(last_device, mm);
            }
            fflush(stderr);
        }
        pthread_mutex_unlock(&astc_mu); ((PFN)ENT()->host)(A(0), A(1), A(2), (uint32_t)A(3), (uint32_t)A(4), P(5)); return;
    }
    uint32_t n = (uint32_t)A(4);
    CmdState *s = cmd_state(A(0), 1);
    uint8_t *nr = calloc(n ? n : 1, 56); uint64_t *ub = calloc(n ? n : 1, 8); int ok = 1;
    for (uint32_t i = 0; i < n && ok; i++) {
        const uint8_t *r = (const uint8_t *)(uintptr_t)(A(5) + 56ull * i); uint8_t *o = nr + 56ull * i;
        memcpy(o, r, 56);
        uint64_t boff = *(const uint64_t *)r; uint32_t rl = *(const uint32_t *)(r + 8), ih = *(const uint32_t *)(r + 12);
        uint32_t mip = *(const uint32_t *)(r + 20), layers = *(const uint32_t *)(r + 28);
        int32_t ox = *(const int32_t *)(r + 32), oy = *(const int32_t *)(r + 36);
        uint32_t ew = *(const uint32_t *)(r + 44), eh = *(const uint32_t *)(r + 48), ed = *(const uint32_t *)(r + 52);
        uint32_t mw = ci->w >> mip ? ci->w >> mip : 1, mh = ci->h >> mip ? ci->h >> mip : 1;
        uint32_t cw = (uint32_t)ox < mw ? (ew < mw - (uint32_t)ox ? ew : mw - (uint32_t)ox) : 0;
        uint32_t chh = (uint32_t)oy < mh ? (eh < mh - (uint32_t)oy ? eh : mh - (uint32_t)oy) : 0;
        if (!cw || !chh || !layers) continue;                       /* nothing to copy: dropped below */
        /* 3D images (light volumes of the base / high content): every depth slice is its own set of 2D blocks, laid
         * out one after the other like array layers (imageHeight rows apart). Before, only slice 0 was decoded and
         * copied: Verdansk with the base content got wrong ambient light (everything in shade blue / purple). */
        if (!ed) ed = 1;
        if (ed > 1) { static int said; if (said++ < 5) fprintf(stderr, "[astc] 3D ASTC upload: %ux%ux%u (mip %u, format %u): all %u slices decoded\n", ew, eh, ed, mip, ci->orig, ed); }
        uint32_t slices = layers * ed;
        uint32_t rlx = rl ? rl : ew, ihx = ih ? ih : eh;
        struct ViaBuf *via = s->nvia ? via_find(s, A(1), boff, ci, slices) : NULL;
        if (via) {   /* the GPU fills this buffer in the same command buffer: take the texels from our copy, nothing to decode */
            uint32_t vw = via->bc7 ? via->rl : via->w, vhh = via->bc7 ? via->ih : via->h;   /* BC7: whole blocks were copied; RGBA8: no more than the picture has, the rest is what was in the buffer before */
            if (cw > vw) cw = vw;
            if (chh > vhh) chh = vhh;
            ub[i] = via->blk->buf; *(uint64_t *)o = via->blk_off; *(uint32_t *)(o + 8) = via->rl; *(uint32_t *)(o + 12) = via->ih;
            *(uint32_t *)(o + 44) = cw; *(uint32_t *)(o + 48) = chh; *(uint32_t *)(o + 52) = ed; via_n_in++; via->buf = 0;
            continue;
        }
        uint64_t off = 0, eoff = 0;
        Block *blk = cmd_alloc(s, (uint64_t)cw * chh * 4 * slices, &off), *eblk = NULL;
        if (!blk) { ok = 0; break; }
        if (ci->bc7) { eblk = cmd_alloc(s, (uint64_t)((cw + 3) / 4) * ((chh + 3) / 4) * 16 * slices, &eoff); if (!eblk) { ok = 0; break; } }
        ub[i] = eblk ? eblk->buf : blk->buf;
        *(uint64_t *)o = eblk ? eoff : off; *(uint32_t *)(o + 8) = 0; *(uint32_t *)(o + 12) = 0;   /* tightly packed RGBA / BC7 blocks */
        *(uint32_t *)(o + 44) = cw; *(uint32_t *)(o + 48) = chh; *(uint32_t *)(o + 52) = ed;
        if (s->njobs == s->capjobs) { s->capjobs = s->capjobs ? s->capjobs * 2 : 16; s->jobs = realloc(s->jobs, s->capjobs * sizeof *s->jobs); }
        Job *j = &s->jobs[s->njobs++];
        j->src_buf = A(1); j->src_off = boff; j->bpr = (rlx + ci->bw - 1) / ci->bw; j->rows_per_layer = (ihx + ci->bh - 1) / ci->bh;
        j->layers = slices; j->w = cw; j->h = chh; j->bw = ci->bw; j->bh = ci->bh; j->srgb = astc_srgb(ci->orig); j->dst = blk->ptr + off;
        j->dst_buf = blk->buf; j->dst_off = off;
        j->bc7 = eblk != NULL; j->enc = eblk ? eblk->ptr + eoff : NULL; j->enc_buf = eblk ? eblk->buf : 0; j->enc_off = eoff;
        astc_stat_regions++;
    }
    pthread_mutex_unlock(&astc_mu);
    if (!ok) { static int nw = 0; if (nw++ < 5) fprintf(stderr, "[astc] could not create an upload buffer: texture left undecoded\n"); }
    for (uint32_t i = 0; i < n; i++) if (ub[i]) ((PFN)ENT()->host)(A(0), ub[i], A(2), (uint32_t)A(3), 1, nr + 56ull * i);   /* one copy per region */
    free(nr); free(ub);
}
static int vt_copy_decode(uint64_t cmd, uint64_t src, uint32_t sl, uint64_t dst, uint32_t dl, const ConvImg *d, uint32_t n, const uint8_t *regs);
/* VkImageCopy (68 bytes): srcSubresource 0 (mip 4), srcOffset 16, dstSubresource 28 (mip 32), dstOffset 44, extent 56 */
static void h_copy_img(Ctx *c) {   /* (cmd, srcImage, srcLayout, dstImage, dstLayout, regionCount, pRegions) */
    typedef void (*PFN)(uint64_t, uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, void *);
    pthread_mutex_lock(&astc_mu); ConvImg *si = hm_get(&m_img, A(1)), *di = hm_get(&m_img, A(3)); ConvImg s0, d0;
    if (si) s0 = *si; if (di) d0 = *di;
    pthread_mutex_unlock(&astc_mu);
    if ((img1d_is(A(1)) || img1d_is(A(3))) && img1d_log()) { fprintf(stderr, "[img1d] vkCmdCopyImage src #%d dst #%d, %u regions (emulated: src %d dst %d)\n", img1d_is(A(1)), img1d_is(A(3)), (uint32_t)A(5), si != NULL, di != NULL); fflush(stderr); }
    if (!si && !di) { ((PFN)ENT()->host)(A(0), A(1), (uint32_t)A(2), A(3), (uint32_t)A(4), (uint32_t)A(5), P(6)); return; }
    if (!si && di && vt_copy_decode(A(0), A(1), (uint32_t)A(2), A(3), (uint32_t)A(4), &d0, (uint32_t)A(5), (const uint8_t *)P(6))) return;
    if (!si || !di) {
        static long nw = 0; long k = __atomic_add_fetch(&nw, 1, __ATOMIC_RELAXED);
        if (k <= 40 || k % 1000 == 0) {   /* diagnostics: which images (terrain holes on Verdansk, 2026-11-26) */
            const ConvImg *e = si ? &s0 : &d0; const uint8_t *r = (const uint8_t *)P(6);
            fprintf(stderr, "[astc] vkCmdCopyImage #%ld between an emulated ASTC image (fmt %u, %ux%u, %u mips, %u layers, block %dx%d, %s) and a non-ASTC %s image %#llx: skipped (%u regions; first: src mip %u layer %u off %d,%d -> dst mip %u layer %u off %d,%d extent %ux%ux%u; layouts %u -> %u)\n",
                    k, e->orig, e->w, e->h, e->mips, e->layers, e->bw, e->bh, si ? "source" : "destination", si ? "destination" : "source",
                    (unsigned long long)(si ? A(3) : A(1)), (uint32_t)A(5),
                    *(const uint32_t *)(r + 4), *(const uint32_t *)(r + 8), *(const int32_t *)(r + 16), *(const int32_t *)(r + 20),
                    *(const uint32_t *)(r + 32), *(const uint32_t *)(r + 36), *(const int32_t *)(r + 44), *(const int32_t *)(r + 48),
                    *(const uint32_t *)(r + 56), *(const uint32_t *)(r + 60), *(const uint32_t *)(r + 64), (uint32_t)A(2), (uint32_t)A(4));
            fflush(stderr);
        }
        return;
    }
    if (s0.bc7 != d0.bc7) {   /* not size-compatible formats: skipped (not seen so far) */
        static int nw = 0; if (nw++ < 10) fprintf(stderr, "[astc] vkCmdCopyImage between a BC7 and an RGBA8 emulated image (formats %u -> %u): skipped\n", s0.orig, d0.orig);
        return;
    }
    uint32_t n = (uint32_t)A(5); uint8_t *nr = malloc(n ? 68ull * n : 68);
    memcpy(nr, P(6), 68ull * n);
    for (uint32_t i = 0; i < n; i++) {
        uint8_t *r = nr + 68ull * i;
        uint32_t sm = *(uint32_t *)(r + 4), dm = *(uint32_t *)(r + 32);
        uint32_t sw = s0.w >> sm ? s0.w >> sm : 1, sh = s0.h >> sm ? s0.h >> sm : 1, dw = d0.w >> dm ? d0.w >> dm : 1, dh = d0.h >> dm ? d0.h >> dm : 1;
        int32_t sx = *(int32_t *)(r + 16), sy = *(int32_t *)(r + 20), dx = *(int32_t *)(r + 44), dy = *(int32_t *)(r + 48);
        uint32_t ew = *(uint32_t *)(r + 56), eh = *(uint32_t *)(r + 60);
        if ((uint32_t)sx + ew > sw) ew = sw > (uint32_t)sx ? sw - (uint32_t)sx : 0;
        if ((uint32_t)dx + ew > dw) ew = dw > (uint32_t)dx ? dw - (uint32_t)dx : 0;
        if ((uint32_t)sy + eh > sh) eh = sh > (uint32_t)sy ? sh - (uint32_t)sy : 0;
        if ((uint32_t)dy + eh > dh) eh = dh > (uint32_t)dy ? dh - (uint32_t)dy : 0;
        *(uint32_t *)(r + 56) = ew; *(uint32_t *)(r + 60) = eh;
    }
    ((PFN)ENT()->host)(A(0), A(1), (uint32_t)A(2), A(3), (uint32_t)A(4), n, nr);
    free(nr);
}
static void h_pipeline_barrier(Ctx *c) {   /* (cmd, srcStage, dstStage, depFlags, memCount, pMem, bufCount, pBuf, imgCount, pImg): logging only */
    uint64_t a8 = ld64(c->sp), a9 = ld64(c->sp + 8);
    { static long ncall, nimg, nbad; long k = __atomic_add_fetch(&ncall, 1, __ATOMIC_RELAXED); __atomic_add_fetch(&nimg, (long)(uint32_t)a8, __ATOMIC_RELAXED);
      for (uint32_t i = 0; i < (uint32_t)a8; i++) { const uint8_t *b = (const uint8_t *)(uintptr_t)(a9 + 72ull * i);
          if (!*(const uint32_t *)(b + 56) || !*(const uint32_t *)(b + 64) || !*(const uint32_t *)(b + 48)) { long nb = __atomic_add_fetch(&nbad, 1, __ATOMIC_RELAXED);
              if (nb <= 10) fprintf(stderr, "[vk] image barrier with an empty range: image %#llx layout %u -> %u aspect %#x mips %u+%u layers %u+%u\n", (unsigned long long)*(const uint64_t *)(b + 40), *(const uint32_t *)(b + 24), *(const uint32_t *)(b + 28), *(const uint32_t *)(b + 48), *(const uint32_t *)(b + 52), *(const uint32_t *)(b + 56), *(const uint32_t *)(b + 60), *(const uint32_t *)(b + 64)); } }
      if (k <= 3) { const uint8_t *b = (const uint8_t *)(uintptr_t)a9;
          fprintf(stderr, "[vk] vkCmdPipelineBarrier call %ld: %u memory, %u buffer, %u image barriers (image barriers so far %ld, empty ranges %ld)", k, (uint32_t)A(4), (uint32_t)A(6), (uint32_t)a8, nimg, nbad);
          if (a8) fprintf(stderr, "; first: image %#llx layout %u -> %u mips %u+%u layers %u+%u", (unsigned long long)*(const uint64_t *)(b + 40), *(const uint32_t *)(b + 24), *(const uint32_t *)(b + 28), *(const uint32_t *)(b + 52), *(const uint32_t *)(b + 56), *(const uint32_t *)(b + 60), *(const uint32_t *)(b + 64));
          fprintf(stderr, "\n"); fflush(stderr); } }
    if (__atomic_load_n(&img1d_open, __ATOMIC_RELAXED) > 0)             /* one the game moves itself needs nothing from us */
        for (uint32_t i = 0; i < (uint32_t)a8; i++) img1d_moved(*(const uint64_t *)(uintptr_t)(a9 + 72ull * i + 40));
    if (img1d_n && img1d_log()) {
        for (uint32_t i = 0; i < (uint32_t)a8; i++) {      /* VkImageMemoryBarrier, 72 bytes: old 24, new 28, image 40, aspect 48, mips 52+56, layers 60+64 */
            const uint8_t *b = (const uint8_t *)(uintptr_t)(a9 + 72ull * i); int k = img1d_is(*(const uint64_t *)(b + 40));
            static long nl; if (k && nl < 200) { nl++; fprintf(stderr, "[img1d] #%d barrier: layout %u -> %u, access %#x -> %#x, aspect %#x, mips %u+%u, layers %u+%u, stages %#x -> %#x\n", k, *(const uint32_t *)(b + 24), *(const uint32_t *)(b + 28),
                *(const uint32_t *)(b + 16), *(const uint32_t *)(b + 20), *(const uint32_t *)(b + 48), *(const uint32_t *)(b + 52), *(const uint32_t *)(b + 56), *(const uint32_t *)(b + 60), *(const uint32_t *)(b + 64), (uint32_t)A(1), (uint32_t)A(2)); fflush(stderr); }
        }
    }
    for (uint32_t i = 0; i < (uint32_t)a8; i++) { const uint8_t *b = (const uint8_t *)(uintptr_t)(a9 + 72ull * i); mbg_barrier_note2(*(const uint64_t *)(b + 40), *(const uint32_t *)(b + 24), *(const uint32_t *)(b + 28), 0); }
    ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))ENT()->host)(A(0), (uint32_t)A(1), (uint32_t)A(2), (uint32_t)A(3), (uint32_t)A(4), P(5), (uint32_t)A(6), P(7), (uint32_t)a8, (void *)(uintptr_t)a9);
}
static void h_blit_img(Ctx *c) {   /* (cmd, src, srcLayout, dst, dstLayout, regionCount, pRegions, filter) */
    if ((img1d_is(A(1)) || img1d_is(A(3))) && img1d_log()) { const int32_t *r = (const int32_t *)P(6);   /* VkImageBlit: srcSub 0 (mip 4), srcOffsets 16, dstSub 40 (mip 44), dstOffsets 56 */
        fprintf(stderr, "[img1d] vkCmdBlitImage src #%d dst #%d, %u regions; first: src mip %d (%d,%d,%d)-(%d,%d,%d) -> dst mip %d (%d,%d,%d)-(%d,%d,%d)\n", img1d_is(A(1)), img1d_is(A(3)), (uint32_t)A(5),
                r[1], r[4], r[5], r[6], r[7], r[8], r[9], r[11], r[14], r[15], r[16], r[17], r[18], r[19]); fflush(stderr); }
    ((void (*)(uint64_t, uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, void *, uint32_t))ENT()->host)(A(0), A(1), (uint32_t)A(2), A(3), (uint32_t)A(4), (uint32_t)A(5), P(6), (uint32_t)A(7));
}
static void h_clear_color_img(Ctx *c) {   /* (cmd, image, layout, pColor, rangeCount, pRanges) */
    if (img1d_is(A(1)) && img1d_log()) { const float *f = (const float *)P(3); fprintf(stderr, "[img1d] #%d vkCmdClearColorImage (%g, %g, %g, %g), %u ranges\n", img1d_is(A(1)), f[0], f[1], f[2], f[3], (uint32_t)A(4)); fflush(stderr); }
    if (rb10_has(A(1), 0) && P(3)) {   /* [rb10] made as 68: red and blue change places */
        uint32_t cv[4]; memcpy(cv, P(3), 16); uint32_t t = cv[0]; cv[0] = cv[2]; cv[2] = t;
        ((void (*)(uint64_t, uint64_t, uint32_t, void *, uint32_t, void *))ENT()->host)(A(0), A(1), (uint32_t)A(2), cv, (uint32_t)A(4), P(5)); return;
    }
    ((void (*)(uint64_t, uint64_t, uint32_t, void *, uint32_t, void *))ENT()->host)(A(0), A(1), (uint32_t)A(2), P(3), (uint32_t)A(4), P(5));
}
static void h_copy_buf_to_img2(Ctx *c) {   /* not used by the game so far: report if it starts to */
    static int nw = 0; if (nw++ < 3) fprintf(stderr, "[astc] note: the game uses vkCmdCopyBufferToImage2 (not emulated yet)\n");
    ((void (*)(uint64_t, void *))ENT()->host)(A(0), P(1));
}

/* --- submit: decode the ASTC blocks of every command buffer about to run --- */
static struct { uint64_t mem; uint8_t *base; } *own_maps; static int nown, capown;   /* memory that we have mapped ourselves for this submit */
static uint8_t *buf_host_ptr(uint64_t buf, uint64_t off, uint64_t *mapped_mem) {   /* astc_mu held */
    BufBind *b = hm_get(&m_buf, buf); if (!b) return NULL;
    MemMap *m = hm_get(&m_mem, b->mem);
    if (m) return m->base + b->off + off;
    for (int i = 0; i < nown; i++) if (own_maps[i].mem == b->mem) return own_maps[i].base + b->off + off;   /* [maponce] mapping it twice is not allowed */
    /* not mapped by the game right now: map it ourselves for the decode */
    void *p = NULL; typedef VkResult (*PFN_MM)(void *, uint64_t, uint64_t, uint64_t, uint32_t, void **);
    if (((PFN_MM)get_export("vkMapMemory"))(last_device, b->mem, 0, ~0ull, 0, &p) != 0 || !p) return NULL;
    *mapped_mem = b->mem; return (uint8_t *)p + b->off + off;
}
/* --- parallel decode: all regions of one submit are decoded by a small worker pool plus the submitting thread --- */
typedef struct { const uint8_t *src; Job j; } Task;
static Task *tasks; static int ntasks, captasks;
static pthread_mutex_t pool_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t pool_cv = PTHREAD_COND_INITIALIZER, done_cv = PTHREAD_COND_INITIALIZER;
static volatile int pool_next, pool_left; static unsigned pool_gen; static int pool_n = -1;
static uint64_t bc7_layer(const Job *j) { return (uint64_t)((j->w + 3) / 4) * ((j->h + 3) / 4) * 16; }
static void run_task(Task *t) {
    uint64_t layer_src = (uint64_t)t->j.bpr * t->j.rows_per_layer * 16, layer_dst = (uint64_t)t->j.w * t->j.h * 4;
    for (uint32_t l = 0; l < t->j.layers; l++) {
        if (rt_astc_decode(t->src + l * layer_src, t->j.bpr, t->j.bw, t->j.bh, t->j.w, t->j.h, t->j.srgb, t->j.dst + l * layer_dst)) __atomic_add_fetch(&astc_stat_fail, 1, __ATOMIC_RELAXED);
        if (t->j.bc7) rt_bc7_encode(t->j.dst + l * layer_dst, t->j.w, t->j.h, t->j.enc + l * bc7_layer(&t->j));
    }
    __atomic_add_fetch(&astc_stat_bytes, (long long)(layer_dst * t->j.layers), __ATOMIC_RELAXED);
}
static void drain(void) {   /* take tasks until none are left */
    for (;;) {
        int i = __atomic_fetch_add(&pool_next, 1, __ATOMIC_ACQ_REL);
        if (i >= ntasks) return;
        run_task(&tasks[i]);
        if (__atomic_sub_fetch(&pool_left, 1, __ATOMIC_ACQ_REL) == 0) { pthread_mutex_lock(&pool_mu); pthread_cond_broadcast(&done_cv); pthread_mutex_unlock(&pool_mu); }
    }
}
static void *pool_worker(void *arg) {
    (void)arg; unsigned seen = 0;
    for (;;) {
        pthread_mutex_lock(&pool_mu);
        while (pool_gen == seen) pthread_cond_wait(&pool_cv, &pool_mu);
        seen = pool_gen; pthread_mutex_unlock(&pool_mu);
        drain();
    }
    return NULL;
}
static void decode_all(void) {   /* astc_mu held by the caller; tasks[] filled */
    if (!ntasks) return;
    if (pool_n < 0) {
        int cores = 4;
#ifdef _WIN32
        SYSTEM_INFO si; GetSystemInfo(&si); cores = (int)si.dwNumberOfProcessors;
#endif
        pool_n = cores - 1; if (pool_n > 8) pool_n = 8; if (pool_n < 0) pool_n = 0;
        for (int i = 0; i < pool_n; i++) { pthread_t t; if (pthread_create(&t, NULL, pool_worker, NULL)) { pool_n = i; break; } pthread_detach(t); }
        fprintf(stderr, "[astc] decoding on %d threads\n", pool_n + 1);
    }
    pool_next = 0; pool_left = ntasks;
    if (pool_n && ntasks > 1) { pthread_mutex_lock(&pool_mu); pool_gen++; pthread_cond_broadcast(&pool_cv); pthread_mutex_unlock(&pool_mu); }
    drain();
    pthread_mutex_lock(&pool_mu); while (pool_left > 0) pthread_cond_wait(&done_cv, &pool_mu); pthread_mutex_unlock(&pool_mu);
}
typedef struct { const uint8_t *src; Job j; } RJob;   /* one region queued for this submit, with its source blocks */
static RJob *rjobs; static int nrjobs, caprjobs;
static void collect_jobs(CmdState *s, int depth) {   /* astc_mu held */
    for (int i = 0; i < s->njobs; i++) {
        if (nrjobs == caprjobs) { caprjobs = caprjobs ? caprjobs * 2 : 256; rjobs = realloc(rjobs, caprjobs * sizeof *rjobs); }
        rjobs[nrjobs].src = NULL; rjobs[nrjobs].j = s->jobs[i]; nrjobs++;
    }
    if (depth < 4) for (int k = 0; k < s->nsec; k++) { CmdState *ss = cmd_state(s->secondaries[k], 0); if (ss) collect_jobs(ss, depth + 1); }
}
static void decode_for(uint64_t cmd) {   /* astc_mu held: queue this command buffer's regions */
    CmdState *s = cmd_state(cmd, 0);
    if (s && (s->njobs || s->nsec)) collect_jobs(s, 0);
}
/* CPU path: regions are cut into tasks of about 1024 blocks (strips of block rows, one layer each), so every decode
 * thread works on a big texture. One task per region kept one thread busy for 50-300 ms while the submit waited. */
static void split_tasks(void) {
    for (int r = 0; r < nrjobs; r++) {
        const Job *j = &rjobs[r].j; uint64_t own = 0;
        const uint8_t *src = buf_host_ptr(j->src_buf, j->src_off, &own);
        if (!src) { astc_stat_fail++; static int nw = 0; if (nw++ < 10) fprintf(stderr, "[astc] staging buffer %#llx not found: texture left black\n", (unsigned long long)j->src_buf);
            memset(j->dst, 0, (size_t)j->w * j->h * 4 * j->layers); if (j->bc7) memset(j->enc, 0, (size_t)bc7_layer(j) * j->layers); continue; }   /* else it shows what was in the upload buffer before */
        if (own) { if (nown == capown) { capown = capown ? capown * 2 : 16; own_maps = realloc(own_maps, capown * sizeof *own_maps); } own_maps[nown].mem = own; own_maps[nown++].base = (uint8_t *)src - j->src_off - ((BufBind *)hm_get(&m_buf, j->src_buf))->off; }
        uint32_t bpr_used = (j->w + j->bw - 1) / j->bw, brows = (j->h + j->bh - 1) / j->bh;
        uint32_t strip = bpr_used * brows > 1024 ? 1024 / bpr_used : brows; if (strip < 1) strip = 1;
        uint64_t layer_src = (uint64_t)j->bpr * j->rows_per_layer * 16, layer_dst = (uint64_t)j->w * j->h * 4;
        for (uint32_t l = 0; l < j->layers; l++)
            for (uint32_t y0 = 0; y0 < brows; y0 += strip) {
                if (ntasks == captasks) { captasks = captasks ? captasks * 2 : 256; tasks = realloc(tasks, captasks * sizeof *tasks); }
                Task *t = &tasks[ntasks++]; t->j = *j; t->j.layers = 1;
                uint32_t th = (y0 + strip) * (uint32_t)j->bh < j->h ? strip * (uint32_t)j->bh : j->h - y0 * (uint32_t)j->bh;
                t->src = src + l * layer_src + (uint64_t)y0 * j->bpr * 16; t->j.h = th;
                t->j.dst = j->dst + l * layer_dst + (uint64_t)y0 * j->bh * j->w * 4;
                if (j->bc7) t->j.enc = j->enc + l * bc7_layer(j) + (uint64_t)(y0 * (uint32_t)j->bh / 4) * ((j->w + 3) / 4) * 16;   /* bh is a multiple of 4 */
            }
    }
}

/* ---- GPU decode: runtime/astc_gpu/astc_decode.comp (bit-exact with astcenc's 8-bit decode, tested on 71 M texels of
 * every 2D block size against astcenc: tools/astc_gpu_test). At submit, the queued regions' ASTC blocks are copied
 * (1/16 of the RGBA size) into our input buffer, and our own command buffer, submitted on the same queue right before
 * the game's, decodes them into the upload buffers the game's copies read; a memory barrier at its end orders it
 * before those copies. Nothing waits on the CPU any more. Invalid blocks decode to a neutral value instead of magenta.
 * WZM_ASTC_GPU=0 keeps the CPU decoder; any setup or submit failure falls back to it for that submit. --- */
#include "astc_gpu/astc_spv.h"
#include "astc_gpu/bc7_spv.h"
#define GSLOTS 6
typedef struct { uint32_t family; uint64_t pool, cmd, fence, dpool, inbuf, inmem; uint8_t *inptr; uint64_t incap; int ready; } GSlot;
static GSlot gslots[GSLOTS]; static int gslot_next;
static uint64_t g_dsl, g_playout, g_pipe; static int g_state;   /* 0 not tried, 1 ready, -1 unavailable */
static uint64_t g_bc7_pipe;                                      /* bc7_encode.comp, same layout; 0 = BC7 regions go to the CPU */
static uint8_t g_fam_compute[16];                               /* queue family: 0 unknown, 1 compute, 2 no compute */
typedef VkResult (*PFN_GCreate)(void *, void *, void *, uint64_t *);
#define GVK(name) get_export(name)
static int gpu_wanted(void) { static int on = -1; if (on < 0) { const char *e = getenv("WZM_ASTC_GPU"); on = e ? strcmp(e, "0") != 0 : atoi(rt_setting("graphics", "astc_gpu", "1")) != 0; } return on; }
static int g_family_has_compute(uint32_t fam) {
    if (fam >= 16) return 0;
    if (!g_fam_compute[fam]) {
        uint32_t n = 0; void (*qf)(void *, uint32_t *, void *) = (void (*)(void *, uint32_t *, void *))GVK("vkGetPhysicalDeviceQueueFamilyProperties");
        qf(last_phys, &n, NULL); if (n > 16) n = 16;
        uint8_t props[16 * 24]; qf(last_phys, &n, props);
        for (uint32_t i = 0; i < n; i++) g_fam_compute[i] = (*(uint32_t *)(props + 24 * i) & 2) ? 1 : 2;   /* VK_QUEUE_COMPUTE_BIT */
        for (uint32_t i = n; i < 16; i++) g_fam_compute[i] = 2;
    }
    return g_fam_compute[fam] == 1;
}
static int g_init(void *dev) {   /* descriptor set layout, pipeline layout, pipeline (once) */
    if (g_state) return g_state > 0;
    g_state = -1;
    uint8_t b[2][24]; memset(b, 0, sizeof b);   /* bindings 0 (ASTC blocks) and 1 (RGBA8 output): storage buffers, compute */
    for (int k = 0; k < 2; k++) { *(uint32_t *)b[k] = (uint32_t)k; *(uint32_t *)(b[k] + 4) = 7; *(uint32_t *)(b[k] + 8) = 1; *(uint32_t *)(b[k] + 12) = 0x20; }
    uint8_t li[32]; memset(li, 0, sizeof li); *(int32_t *)li = 32; *(uint32_t *)(li + 20) = 2; *(uint64_t *)(li + 24) = (uint64_t)(uintptr_t)b;
    if (((PFN_GCreate)GVK("vkCreateDescriptorSetLayout"))(dev, li, NULL, &g_dsl) != 0) return 0;
    uint8_t pc[12]; *(uint32_t *)pc = 0x20; *(uint32_t *)(pc + 4) = 0; *(uint32_t *)(pc + 8) = 32;
    uint8_t pli[48]; memset(pli, 0, sizeof pli); *(int32_t *)pli = 30; *(uint32_t *)(pli + 20) = 1; *(uint64_t *)(pli + 24) = (uint64_t)(uintptr_t)&g_dsl;
    *(uint32_t *)(pli + 32) = 1; *(uint64_t *)(pli + 40) = (uint64_t)(uintptr_t)pc;
    if (((PFN_GCreate)GVK("vkCreatePipelineLayout"))(dev, pli, NULL, &g_playout) != 0) return 0;
    uint64_t mod = 0;
    uint8_t mi[40]; memset(mi, 0, sizeof mi); *(int32_t *)mi = 16; *(uint64_t *)(mi + 24) = sizeof astc_decode_spv; *(uint64_t *)(mi + 32) = (uint64_t)(uintptr_t)astc_decode_spv;
    if (((PFN_GCreate)GVK("vkCreateShaderModule"))(dev, mi, NULL, &mod) != 0) return 0;
    uint8_t ci[96]; memset(ci, 0, sizeof ci);   /* VkComputePipelineCreateInfo with its stage at +24 */
    *(int32_t *)ci = 29; *(int32_t *)(ci + 24) = 18; *(uint32_t *)(ci + 44) = 0x20; *(uint64_t *)(ci + 48) = mod;
    *(uint64_t *)(ci + 56) = (uint64_t)(uintptr_t)"main"; *(uint64_t *)(ci + 72) = g_playout; *(int32_t *)(ci + 88) = -1;
    VkResult r = ((VkResult (*)(void *, uint64_t, uint32_t, void *, void *, uint64_t *))GVK("vkCreateComputePipelines"))(dev, 0, 1, ci, NULL, &g_pipe);
    ((void (*)(void *, uint64_t, void *))GVK("vkDestroyShaderModule"))(dev, mod, NULL);
    if (r != 0) return 0;
    *(uint64_t *)(mi + 24) = sizeof bc7_encode_spv; *(uint64_t *)(mi + 32) = (uint64_t)(uintptr_t)bc7_encode_spv; mod = 0;
    if (((PFN_GCreate)GVK("vkCreateShaderModule"))(dev, mi, NULL, &mod) == 0) {
        *(uint64_t *)(ci + 48) = mod;
        if (((VkResult (*)(void *, uint64_t, uint32_t, void *, void *, uint64_t *))GVK("vkCreateComputePipelines"))(dev, 0, 1, ci, NULL, &g_bc7_pipe) != 0) g_bc7_pipe = 0;
        ((void (*)(void *, uint64_t, void *))GVK("vkDestroyShaderModule"))(dev, mod, NULL);
    }
    if (!g_bc7_pipe) fprintf(stderr, "[astc] GPU BC7 encoder not available: BC7 textures are encoded on the CPU\n");
    g_state = 1;
    fprintf(stderr, "[astc] GPU decoder ready (compute shader, %u bytes of SPIR-V)\n", (unsigned)sizeof astc_decode_spv);
    return 1;
}
static int g_slot_prepare(void *dev, GSlot *g, uint32_t family) {   /* command pool + buffer, fence, descriptor pool */
    if (g->ready && g->family == family) return 1;
    if (g->ready) return 0;   /* slot belongs to another queue family */
    uint8_t pi[24]; memset(pi, 0, sizeof pi); *(int32_t *)pi = 39; *(uint32_t *)(pi + 16) = 2; *(uint32_t *)(pi + 20) = family;
    if (((PFN_GCreate)GVK("vkCreateCommandPool"))(dev, pi, NULL, &g->pool) != 0) return 0;
    uint8_t ca[32]; memset(ca, 0, sizeof ca); *(int32_t *)ca = 40; *(uint64_t *)(ca + 16) = g->pool; *(uint32_t *)(ca + 28) = 1;
    if (((VkResult (*)(void *, void *, uint64_t *))GVK("vkAllocateCommandBuffers"))(dev, ca, &g->cmd) != 0) return 0;
    uint8_t fi[24]; memset(fi, 0, sizeof fi); *(int32_t *)fi = 8; *(uint32_t *)(fi + 16) = 1;   /* signaled */
    if (((PFN_GCreate)GVK("vkCreateFence"))(dev, fi, NULL, &g->fence) != 0) return 0;
    uint8_t ps[8]; *(uint32_t *)ps = 7; *(uint32_t *)(ps + 4) = 256;
    uint8_t dpi[40]; memset(dpi, 0, sizeof dpi); *(int32_t *)dpi = 33; *(uint32_t *)(dpi + 20) = 128; *(uint32_t *)(dpi + 24) = 1; *(uint64_t *)(dpi + 32) = (uint64_t)(uintptr_t)ps;
    if (((PFN_GCreate)GVK("vkCreateDescriptorPool"))(dev, dpi, NULL, &g->dpool) != 0) return 0;
    g->family = family; g->ready = 1;
    return 1;
}
static int g_input_reserve(void *dev, GSlot *g, uint64_t need) {   /* device-local storage buffer for the ASTC blocks */
    if (g->incap >= need) return 1;
    if (g->inbuf) { ((void (*)(void *, uint64_t, void *))GVK("vkDestroyBuffer"))(dev, g->inbuf, NULL); ((void (*)(void *, uint64_t, void *))GVK("vkFreeMemory"))(dev, g->inmem, NULL); g->inbuf = 0; g->inmem = 0; g->incap = 0; }
    uint64_t size = 4ull << 20; while (size < need) size *= 2;
    uint8_t bi[56]; memset(bi, 0, sizeof bi); *(int32_t *)bi = 12; *(uint64_t *)(bi + 24) = size; *(uint32_t *)(bi + 32) = 0x20 | 0x2;   /* STORAGE | TRANSFER_DST */
    if (((PFN_GCreate)GVK("vkCreateBuffer"))(dev, bi, NULL, &g->inbuf) != 0) { g->inbuf = 0; return 0; }
    uint64_t rq[3]; ((void (*)(void *, uint64_t, void *))GVK("vkGetBufferMemoryRequirements"))(dev, g->inbuf, rq);
    static uint8_t mprops[520]; static int have_mp; if (!have_mp) { ((void (*)(void *, void *))GVK("vkGetPhysicalDeviceMemoryProperties"))(last_phys, mprops); have_mp = 1; }
    uint32_t ntypes = *(uint32_t *)mprops; int type = -1;
    for (uint32_t i = 0; i < ntypes && i < 32; i++) {   /* device-local, else anything the buffer allows */
        uint32_t fl = *(uint32_t *)(mprops + 4 + 8 * i);
        if (rq[2] >> i & 1) { if (fl & 1) { type = (int)i; break; } if (type < 0) type = (int)i; }
    }
    uint8_t ai[32]; memset(ai, 0, sizeof ai); *(int32_t *)ai = 5; *(uint64_t *)(ai + 16) = rq[0]; *(uint32_t *)(ai + 24) = (uint32_t)type;
    void *ptr = (void *)1;
    if (type < 0 || ((PFN_GCreate)GVK("vkAllocateMemory"))(dev, ai, NULL, &g->inmem) != 0 ||
        ((VkResult (*)(void *, uint64_t, uint64_t, uint64_t))GVK("vkBindBufferMemory"))(dev, g->inbuf, g->inmem, 0) != 0) {
        ((void (*)(void *, uint64_t, void *))GVK("vkDestroyBuffer"))(dev, g->inbuf, NULL); g->inbuf = 0;
        if (g->inmem) ((void (*)(void *, uint64_t, void *))GVK("vkFreeMemory"))(dev, g->inmem, NULL); g->inmem = 0;
        return 0;
    }
    (void)ptr; g->inptr = NULL; g->incap = size;
    return 1;
}
/* decode rjobs[] on the GPU before the game's submit on `queue`; 0 = not possible, use the CPU (astc_mu held) */
static int gpu_decode(uint64_t queue) {
    void *dev = last_device;
    if (!nrjobs) return 0;
    if (!gpu_wanted() || !dev) { static int said = 0; if (!said++) fprintf(stderr, "[astc] GPU decode %s: CPU decode\n", dev ? "off (WZM_ASTC_GPU=0)" : "without a device"); return 0; }
    uintptr_t fam1 = (uintptr_t)hm_get(&m_queue_family, queue);
    if (!fam1) for (int k = 0; k < ndev_queues; k++) if (dev_queues[k] == queue) { fam1 = dev_queue_fam[k] + 1; break; }
    static int said_q, said_c, said_i;
    if (!fam1) { if (!said_q++) fprintf(stderr, "[astc] GPU decode: submit on a queue of unknown family %#llx: CPU decode\n", (unsigned long long)queue); return 0; }
    if (!g_family_has_compute((uint32_t)(fam1 - 1))) { if (!said_c++) fprintf(stderr, "[astc] GPU decode: queue family %u has no compute: CPU decode\n", (unsigned)(fam1 - 1)); return 0; }
    if (!g_init(dev)) { if (!said_i++) fprintf(stderr, "[astc] GPU decode: could not create the decode pipeline: CPU decode\n"); return 0; }
    if (!g_bc7_pipe) for (int r = 0; r < nrjobs; r++) if (rjobs[r].j.bc7) return 0;   /* no GPU encoder: this submit decodes + encodes on the CPU */
    uint32_t family = (uint32_t)(fam1 - 1);
    /* a slot of this family whose previous batch is done (normally the next one: batches finish long before reuse) */
    GSlot *g = NULL;
    for (int tries = 0; tries < GSLOTS && !g; tries++) {
        GSlot *c2 = &gslots[gslot_next]; gslot_next = (gslot_next + 1) % GSLOTS;
        if (!c2->ready || c2->family == family) g = c2;
    }
    if (!g || !g_slot_prepare(dev, g, family)) { static int nw = 0; if (nw++ < 3) fprintf(stderr, "[astc] GPU decode: no command slot for queue family %u: CPU decode\n", family); return 0; }
    typedef VkResult (*PFN_Wait)(void *, uint32_t, const uint64_t *, uint32_t, uint64_t);
    if (((PFN_Wait)GVK("vkWaitForFences"))(dev, 1, &g->fence, 1, 5000000000ull) != 0) return 0;
    /* the ASTC blocks of every region and layer, rows packed (ceil(w/bw) blocks each) */
    uint64_t need = 0;
    for (int r = 0; r < nrjobs; r++) { const Job *j = &rjobs[r].j; need += (uint64_t)((j->w + j->bw - 1) / j->bw) * ((j->h + j->bh - 1) / j->bh) * 16 * j->layers; }
    if (!g_input_reserve(dev, g, need)) { static int nw = 0; if (nw++ < 3) fprintf(stderr, "[astc] GPU decode: no input buffer of %llu bytes: CPU decode\n", (unsigned long long)need); return 0; }
    ((VkResult (*)(void *, uint64_t, uint32_t))GVK("vkResetDescriptorPool"))(dev, g->dpool, 0);
    void *cmd = (void *)(uintptr_t)g->cmd;
    uint8_t cbi[32]; memset(cbi, 0, sizeof cbi); *(int32_t *)cbi = 42; *(uint32_t *)(cbi + 16) = 1;   /* ONE_TIME_SUBMIT */
    if (((VkResult (*)(void *, void *))GVK("vkBeginCommandBuffer"))(cmd, cbi) != 0) return 0;
    typedef void (*PFN_Bind)(void *, uint32_t, uint64_t);
    typedef void (*PFN_Sets)(void *, uint32_t, uint64_t, uint32_t, uint32_t, const uint64_t *, uint32_t, const uint32_t *);
    typedef void (*PFN_Push)(void *, uint64_t, uint32_t, uint32_t, uint32_t, const void *);
    typedef void (*PFN_Disp)(void *, uint32_t, uint32_t, uint32_t);
    PFN_Sets bind_sets = (PFN_Sets)GVK("vkCmdBindDescriptorSets"); PFN_Push push = (PFN_Push)GVK("vkCmdPushConstants"); PFN_Disp disp = (PFN_Disp)GVK("vkCmdDispatch");
    /* the game's ASTC blocks (its staging buffers, filled before this submit) into our input buffer, rows packed */
    typedef void (*PFN_CopyBuf)(void *, uint64_t, uint64_t, uint32_t, const void *);
    PFN_CopyBuf copybuf = (PFN_CopyBuf)GVK("vkCmdCopyBuffer");
    uint64_t in_pos = 0;
    for (int r = 0; r < nrjobs; r++) {
        const Job *j = &rjobs[r].j;
        uint32_t bx = (j->w + j->bw - 1) / j->bw, by = (j->h + j->bh - 1) / j->bh;
        uint64_t layer_src = (uint64_t)j->bpr * j->rows_per_layer * 16;
        if (j->bpr == bx) {   /* rows already packed: one copy per layer */
            for (uint32_t l = 0; l < j->layers; l++) {
                uint64_t reg[3] = { j->src_off + l * layer_src, in_pos, (uint64_t)bx * by * 16 };
                copybuf(cmd, j->src_buf, g->inbuf, 1, reg); in_pos += reg[2];
            }
        } else {               /* padded rows: one copy per block row */
            uint64_t (*regs)[3] = malloc(sizeof *regs * (by ? by : 1));
            if (!regs) { ((VkResult (*)(void *))GVK("vkEndCommandBuffer"))(cmd); return 0; }
            for (uint32_t l = 0; l < j->layers; l++) {
                for (uint32_t y = 0; y < by; y++) { regs[y][0] = j->src_off + l * layer_src + (uint64_t)y * j->bpr * 16; regs[y][1] = in_pos + (uint64_t)y * bx * 16; regs[y][2] = (uint64_t)bx * 16; }
                copybuf(cmd, j->src_buf, g->inbuf, by, regs); in_pos += (uint64_t)bx * by * 16;
            }
            free(regs);
        }
    }
    { uint8_t mb0[24]; memset(mb0, 0, sizeof mb0); *(int32_t *)mb0 = 46; *(uint32_t *)(mb0 + 16) = 0x1000 /* TRANSFER_WRITE */; *(uint32_t *)(mb0 + 20) = 0x20 /* SHADER_READ */;
      ((void (*)(void *, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))GVK("vkCmdPipelineBarrier"))
          (cmd, 0x1000 /* TRANSFER */, 0x800 /* COMPUTE_SHADER */, 0, 1, mb0, 0, NULL, 0, NULL); }
    ((PFN_Bind)GVK("vkCmdBindPipeline"))(cmd, 1, g_pipe);
    /* one descriptor set per (input, output) buffer pair in this batch: (our ASTC input, upload buffer) for the
     * decode, (upload buffer, upload buffer) for the BC7 encode */
    uint64_t set_b0[128], set_b1[128], sets[128]; int nsets = 0; uint64_t bound = 0; int ok = 1, nbc7 = 0; in_pos = 0;
#define G_SET(B0, B1, OUT) do { int _si = -1; for (int k = 0; k < nsets; k++) if (set_b0[k] == (B0) && set_b1[k] == (B1)) { _si = k; break; } \
        if (_si < 0) { \
            if (nsets == 128) { ok = 0; break; } \
            uint8_t dai[40]; memset(dai, 0, sizeof dai); *(int32_t *)dai = 34; *(uint64_t *)(dai + 16) = g->dpool; *(uint32_t *)(dai + 24) = 1; *(uint64_t *)(dai + 32) = (uint64_t)(uintptr_t)&g_dsl; \
            if (((VkResult (*)(void *, void *, uint64_t *))GVK("vkAllocateDescriptorSets"))(dev, dai, &sets[nsets]) != 0) { ok = 0; break; } \
            uint8_t bi2[2][24]; memset(bi2, 0, sizeof bi2); \
            *(uint64_t *)bi2[0] = (B0); *(uint64_t *)(bi2[0] + 16) = ~0ull; *(uint64_t *)bi2[1] = (B1); *(uint64_t *)(bi2[1] + 16) = ~0ull; \
            uint8_t w[2][64]; memset(w, 0, sizeof w); \
            for (int k = 0; k < 2; k++) { \
                *(int32_t *)w[k] = 35; *(uint64_t *)(w[k] + 16) = sets[nsets]; *(uint32_t *)(w[k] + 24) = (uint32_t)k; *(uint32_t *)(w[k] + 32) = 1; \
                *(uint32_t *)(w[k] + 36) = 7; *(uint64_t *)(w[k] + 48) = (uint64_t)(uintptr_t)bi2[k]; \
            } \
            ((void (*)(void *, uint32_t, void *, uint32_t, void *))GVK("vkUpdateDescriptorSets"))(dev, 2, w, 0, NULL); \
            set_b0[nsets] = (B0); set_b1[nsets] = (B1); _si = nsets++; \
        } \
        (OUT) = _si; } while (0)
    for (int r = 0; r < nrjobs && ok; r++) {
        const Job *j = &rjobs[r].j;
        uint32_t bx = (j->w + j->bw - 1) / j->bw, by = (j->h + j->bh - 1) / j->bh;
        uint64_t layer_dst = (uint64_t)j->w * j->h * 4;
        int si = -1; G_SET(g->inbuf, j->dst_buf, si); if (si < 0) break;
        if (j->bc7) nbc7++;
        if (bound != sets[si]) { bind_sets(cmd, 1, g_playout, 0, 1, &sets[si], 0, NULL); bound = sets[si]; }
        for (uint32_t l = 0; l < j->layers; l++) {
            uint32_t pcv[8] = { (uint32_t)(in_pos / 4), (uint32_t)((j->dst_off + l * layer_dst) / 4), bx, bx, by, j->w, j->h,
                                (uint32_t)j->bw | ((uint32_t)j->bh << 4) | ((uint32_t)(j->srgb ? 1 : 0) << 8) | (1u << 9) /* neutral errors */ };
            push(cmd, g_playout, 0x20, 0, 32, pcv);
            disp(cmd, (bx * by + 63) / 64, 1, 1);
            in_pos += (uint64_t)bx * by * 16;
            __atomic_add_fetch(&astc_stat_bytes, (long long)layer_dst, __ATOMIC_RELAXED);
        }
    }
    if (ok && nbc7) {   /* BC7 images: the decoded RGBA (temporary area) -> BC7 blocks the game's copy reads */
        uint8_t mb1[24]; memset(mb1, 0, sizeof mb1); *(int32_t *)mb1 = 46; *(uint32_t *)(mb1 + 16) = 0x40 /* SHADER_WRITE */; *(uint32_t *)(mb1 + 20) = 0x20 /* SHADER_READ */;
        ((void (*)(void *, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))GVK("vkCmdPipelineBarrier"))
            (cmd, 0x800 /* COMPUTE_SHADER */, 0x800, 0, 1, mb1, 0, NULL, 0, NULL);
        ((PFN_Bind)GVK("vkCmdBindPipeline"))(cmd, 1, g_bc7_pipe); bound = 0;
        for (int r = 0; r < nrjobs && ok; r++) {
            const Job *j = &rjobs[r].j; if (!j->bc7) continue;
            int si = -1; G_SET(j->dst_buf, j->enc_buf, si); if (si < 0) break;
            if (bound != sets[si]) { bind_sets(cmd, 1, g_playout, 0, 1, &sets[si], 0, NULL); bound = sets[si]; }
            uint32_t cx = (j->w + 3) / 4, cy = (j->h + 3) / 4; uint64_t layer_dst = (uint64_t)j->w * j->h * 4, layer_enc = bc7_layer(j);
            for (uint32_t l = 0; l < j->layers; l++) {
                uint32_t pcv[8] = { (uint32_t)((j->dst_off + l * layer_dst) / 4), (uint32_t)((j->enc_off + l * layer_enc) / 4), 0, cx, cy, j->w, j->h, 0 };
                push(cmd, g_playout, 0x20, 0, 32, pcv);
                disp(cmd, (cx * cy + 63) / 64, 1, 1);
            }
        }
    }
#undef G_SET
    /* the shader's writes before the game's copies (later in submission order on this queue) read them */
    uint8_t mb[24]; memset(mb, 0, sizeof mb); *(int32_t *)mb = 46; *(uint32_t *)(mb + 16) = 0x40 /* SHADER_WRITE */; *(uint32_t *)(mb + 20) = 0x800 /* TRANSFER_READ */;
    ((void (*)(void *, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))GVK("vkCmdPipelineBarrier"))
        (cmd, 0x800 /* COMPUTE_SHADER */, 0x1000 /* TRANSFER */, 0, 1, mb, 0, NULL, 0, NULL);
    if (((VkResult (*)(void *))GVK("vkEndCommandBuffer"))(cmd) != 0 || !ok) return 0;   /* the CPU path redoes everything */
    if (((VkResult (*)(void *, uint32_t, const uint64_t *))GVK("vkResetFences"))(dev, 1, &g->fence) != 0) return 0;
    uint8_t sub[72]; memset(sub, 0, sizeof sub); *(int32_t *)sub = 4; *(uint32_t *)(sub + 40) = 1; *(uint64_t *)(sub + 48) = (uint64_t)(uintptr_t)&g->cmd;
    if (((VkResult (*)(uint64_t, uint32_t, void *, uint64_t))GVK("vkQueueSubmit"))(queue, 1, sub, g->fence) != 0) {
        static int nw = 0; if (nw++ < 5) fprintf(stderr, "[astc] GPU decode submit failed: decoding on the CPU\n");
        /* the fence is unsignaled now and nothing will signal it: replace the slot's fence */
        ((void (*)(void *, uint64_t, void *))GVK("vkDestroyFence"))(dev, g->fence, NULL);
        uint8_t fi[24]; memset(fi, 0, sizeof fi); *(int32_t *)fi = 8; *(uint32_t *)(fi + 16) = 1;
        if (((PFN_GCreate)GVK("vkCreateFence"))(dev, fi, NULL, &g->fence) != 0) { g->fence = 0; g->ready = 0; }
        return 0;
    }
    static long long nsub = 0; if (++nsub == 1) fprintf(stderr, "[astc] decoding on the GPU (first batch: %d regions)\n", nrjobs);
    return 1;
}
/* ---- Virtual-texture tiles (Verdansk terrain, 2026-11-26). The game encodes terrain tiles to ASTC 4x4 on the GPU into
 * a 128-bit-per-texel image (one texel = one block) and vkCmdCopyImage's them into its ASTC tile caches (3328x3328, 2 mips).
 * Those caches are emulated as RGBA8 here, so the copy used to be skipped: black / stale ground tiles. Now, inside the
 * game's command buffer at the copy: the blocks go to one of our upload buffers (vkCmdCopyImageToBuffer), the GPU decoder
 * turns them into RGBA8 and that is copied into the emulated image. The decoder binds a compute pipeline, a descriptor set
 * and push constants, so the game's compute pipeline / descriptor sets and recent push constants are tracked per command
 * buffer and put back afterwards. WZM_VT_DECODE=0 off (copies skipped as before). ---- */
typedef struct { uint64_t layout; uint32_t first, count, ndyn; uint64_t sets[8]; uint32_t dyn[16]; } TrkSets;
/* push constants: a shadow of bytes 0..31 (what our 32-byte push overwrites) with, per 4-byte word, the layout and stage
 * flags of the call that wrote it last. (A history of the last N calls was wrong: a block pushed once at the start of a
 * command buffer dropped out of it and stayed overwritten -> wrong shader constants, seen as blue/purple terrain.) */
typedef struct { uint64_t cpipe; TrkSets sb[8]; int nsb; uint8_t pcd[32]; uint64_t pcl[8]; uint32_t pcs[8]; uint8_t pcv; } Trk;
static HMap m_trk; static pthread_mutex_t trk_mu = PTHREAD_MUTEX_INITIALIZER;
static __thread uint64_t tl_trk_cmd; static __thread Trk *tl_trk;
static Trk *trk_get(uint64_t cmd) {   /* Trk records are never freed (command buffer handles get reused; begin clears) */
    if (tl_trk && tl_trk_cmd == cmd) return tl_trk;
    pthread_mutex_lock(&trk_mu); Trk *t = hm_get(&m_trk, cmd); if (!t) { t = calloc(1, sizeof *t); if (t) hm_put(&m_trk, cmd, t); } pthread_mutex_unlock(&trk_mu);
    if (t) { tl_trk_cmd = cmd; tl_trk = t; }
    return t;
}
static void trk_clear(uint64_t cmd) { Trk *t = trk_get(cmd); if (t) memset(t, 0, sizeof *t); trkg_clear(cmd); }
static void trk_compute_pipe(uint64_t cmd, uint64_t pipe) { Trk *t = trk_get(cmd); if (t) t->cpipe = pipe; }
static uint64_t trk_cpipe(uint64_t cmd) { Trk *t = trk_get(cmd); return t ? t->cpipe : 0; }
static void h_bind_desc_sets(Ctx *c) {   /* (cmd, bindPoint, layout, firstSet, setCount, pSets, dynCount, pDyn) */
    ((void (*)(uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, const void *, uint32_t, const void *))ENT()->host)
        (A(0), (uint32_t)A(1), A(2), (uint32_t)A(3), (uint32_t)A(4), P(5), (uint32_t)A(6), P(7));
    if ((uint32_t)A(1) == 0) { trk_graphics_sets(A(0), A(2), (uint32_t)A(3), (uint32_t)A(4), P(5), (uint32_t)A(6), P(7)); return; }   /* graphics: for the menu picture */
    if ((uint32_t)A(1) != 1) return;                                    /* compute only (graphics is not disturbed) */
    uint32_t n = (uint32_t)A(4), nd = (uint32_t)A(6), first = (uint32_t)A(3);
    Trk *t = trk_get(A(0)); if (!t || n > 8 || nd > 16) return;
    for (int i = 0; i < t->nsb; ) { if (t->sb[i].first == first) { memmove(&t->sb[i], &t->sb[i + 1], (size_t)(t->nsb - i - 1) * sizeof *t->sb); t->nsb--; } else i++; }
    if (t->nsb == 8) { memmove(&t->sb[0], &t->sb[1], 7 * sizeof *t->sb); t->nsb = 7; }
    TrkSets *e = &t->sb[t->nsb++]; e->layout = A(2); e->first = first; e->count = n; e->ndyn = nd;
    if (n) memcpy(e->sets, P(5), 8ull * n); if (nd) memcpy(e->dyn, P(7), 4ull * nd);
}
static void h_push_consts(Ctx *c) {   /* (cmd, layout, stageFlags, offset, size, pValues) */
    ((void (*)(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, const void *))ENT()->host)(A(0), A(1), (uint32_t)A(2), (uint32_t)A(3), (uint32_t)A(4), P(5));
    uint32_t off = (uint32_t)A(3), sz = (uint32_t)A(4);
    if (off >= 32 || !sz) return;                                       /* only what our 32-byte push can overwrite */
    Trk *t = trk_get(A(0)); if (!t) return;
    uint32_t end = off + sz < 32 ? off + sz : 32; const uint8_t *src = (const uint8_t *)P(5);
    memcpy(t->pcd + off, src, end - off);
    for (uint32_t w = off / 4; w < (end + 3) / 4; w++) { t->pcl[w] = A(1); t->pcs[w] = (uint32_t)A(2); t->pcv |= (uint8_t)(1u << w); }
}
static void trk_restore(uint64_t cmd) {
    Trk *t = trk_get(cmd); if (!t) return;
    if (t->cpipe) ((void (*)(uint64_t, uint32_t, uint64_t))get_export("vkCmdBindPipeline"))(cmd, 1, t->cpipe);
    for (int i = 0; i < t->nsb; i++) { TrkSets *e = &t->sb[i];
        ((void (*)(uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, const void *, uint32_t, const void *))get_export("vkCmdBindDescriptorSets"))
            (cmd, 1, e->layout, e->first, e->count, e->sets, e->ndyn, e->dyn); }
    for (int w = 0; w < 8; ) {                                          /* runs of words with the same last writer */
        if (!(t->pcv >> w & 1)) { w++; continue; }
        int e = w + 1; while (e < 8 && (t->pcv >> e & 1) && t->pcl[e] == t->pcl[w] && t->pcs[e] == t->pcs[w]) e++;
        ((void (*)(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, const void *))get_export("vkCmdPushConstants"))(cmd, t->pcl[w], t->pcs[w], (uint32_t)w * 4, (uint32_t)(e - w) * 4, t->pcd + w * 4);
        w = e;
    }
}
/* ======================= main menu picture behind the 3D operator =======================
 * [ui] menu_bg_live=1 (set by the PC main menu while it shows the picture, wzmGraphics.lua): right after the game's
 * scene shading pass (a render pass with exactly a B10G11R11 colour + D32S8 depth attachment, at least 1280 wide; on
 * the main menu that is the frontend scene: operator + room), a render pass of ours on the same framebuffer draws a
 * full-screen triangle with the picture (ui/menu_bg.rgba) at depth [ui] menu_bg_depth (reversed Z) with depth test
 * GREATER and no depth write: the picture covers whatever is further away than that depth (the room, which is at 0)
 * and the operator (about 0.04) stays in front of it. The colour goes into the HDR target before tonemapping:
 * [ui] menu_bg_gain scales it. The game's graphics pipeline, descriptor sets, viewport / scissor and push constants
 * are put back afterwards. Shaders: runtime/menu_bg/bg.vert, bg.frag (mbg_spv.h). */
#include "menu_bg/mbg_spv.h"
struct MbgRp { uint64_t rp, ours, pipe, pipe2; uint32_t na, fmt[2], samples[2], fin[2]; int ci, di; };   /* one per attachment signature */
static MbgRp mbg_rps[8]; static int mbg_nrp; static pthread_mutex_t mbg_mu = PTHREAD_MUTEX_INITIALIZER;
static struct { uint64_t rp; int sig; } mbg_cand[1024]; static int mbg_ncand; static long long mbg_nnote;   /* the game creates these passes over and over: last 1024 handles */
static void mbg_rp_note(uint64_t rp, uint64_t ci, int v2) {   /* at vkCreateRenderPass: remember scene-shading-like passes */
    pthread_mutex_lock(&mbg_mu); for (int i = 0; i < 1024 && i < mbg_ncand; i++) if (mbg_cand[i].rp == rp) mbg_cand[i].rp = 0; pthread_mutex_unlock(&mbg_mu);   /* [oldhandle] a pass that is gone had this handle: the new one can be any */
    uint32_t na = ld32(ci + 20); uint64_t at = ld64(ci + 24); if (na != 2 || !at) return;
    MbgRp r; memset(&r, 0, sizeof r); r.rp = rp; r.na = 2; r.ci = -1; r.di = -1;
    for (uint32_t i = 0; i < 2; i++) {
        uint64_t a = v2 ? at + 56ull * i : at + 36ull * i;
        r.fmt[i] = ld32(a + (v2 ? 20 : 4)); r.samples[i] = ld32(a + (v2 ? 24 : 8)); r.fin[i] = ld32(a + (v2 ? 48 : 32));
        if (r.fmt[i] == 122) r.ci = (int)i; else if (r.fmt[i] == 129 || r.fmt[i] == 130 || r.fmt[i] == 126) r.di = (int)i;
    }
    if (r.ci < 0 || r.di < 0 || r.samples[0] != 1 || r.samples[1] != 1) return;
    int sig = -1;
    pthread_mutex_lock(&mbg_mu);
    for (int i = 0; i < mbg_nrp; i++) if (!memcmp(mbg_rps[i].fmt, r.fmt, 8) && !memcmp(mbg_rps[i].fin, r.fin, 8) && mbg_rps[i].ci == r.ci) sig = i;
    if (sig < 0 && mbg_nrp < 8) { sig = mbg_nrp; mbg_rps[mbg_nrp++] = r; }
    if (sig >= 0) { int k = -1; for (int j = 1; j <= 1024 && j <= mbg_ncand; j++) { int i = (mbg_ncand - j) % 1024; if (!mbg_cand[i].rp) { k = i; break; } }
                    if (k < 0) { k = mbg_ncand % 1024; mbg_ncand++; } mbg_cand[k].rp = rp; mbg_cand[k].sig = sig; }
    pthread_mutex_unlock(&mbg_mu);
    if (mbg_nnote++ < 4) fprintf(stderr, "[menubg] scene pass candidate: render pass %llx (colour %u, depth %u, final layouts %u / %u)\n", (unsigned long long)rp, r.fmt[r.ci], r.fmt[r.di], r.fin[r.ci], r.fin[r.di]); fflush(stderr);
}
static int mbg_live_gen = -1, mbg_live, mbg_which, mbg_mode = 1; static int mbg_exact = 1; static float mbg_exact_gain = 1.0f; static float mbg_z = 0.01f, mbg_gain = 3.5f;
static void mbg_settings(void) {
    extern int rt_settings_gen(void); int g = rt_settings_gen(); if (g == mbg_live_gen) return; mbg_live_gen = g;
    mbg_live = atoi(rt_setting("ui", "menu_bg_live", "0")) != 0;
    mbg_which = atoi(rt_setting("ui", "menu_bg_which", "0"));
    mbg_mode = atoi(rt_setting("ui", "menu_bg_mode", "1"));
    mbg_exact = atoi(rt_setting("ui", "menu_bg_exact", "1")); mbg_exact_gain = (float)atof(rt_setting("ui", "menu_bg_exact_gain", "1.0"));     /* 1 at the start of the scene pass (writes depth), 0 after it */   /* debug: 0 every scene pass, n only the n-th of a frame */
    mbg_z = (float)atof(rt_setting("ui", "menu_bg_depth", "0.01"));
    { int zk = atoi(rt_setting("ui", "menu_bg_zk", "10")); if (zk > 0) mbg_z = (float)zk / 100000.0f; }   /* finer: depth in 1/100000 */ mbg_gain = (float)atof(rt_setting("ui", "menu_bg_gain", "3.5"));
}
static int mbg_live_now(void) { mbg_settings(); return mbg_live; }
static uint8_t *mbg_pic; static uint32_t mbg_pw, mbg_ph; static int mbg_pic_tried;
static int mbg_load_pic(void) {
    if (mbg_pic) return 1; if (mbg_pic_tried) return 0; mbg_pic_tried = 1;
    const char *fn = rt_setting("ui", "menu_bg_file", "ui/menu_bg.rgba");
    FILE *f = fopen(fn, "rb"); char hd[8]; uint32_t wh[2];
    if (!f) { fn = "../../runtime/menu_bg/menu_bg.rgba"; f = fopen(fn, "rb"); }   /* the picture shipped with the release (the game runs in output\WZM) */
    if (f && fread(hd, 1, 8, f) == 8 && !memcmp(hd, "WZMBGRA1", 8) && fread(wh, 4, 2, f) == 2 && wh[0] && wh[1] && wh[0] <= 8192 && wh[1] <= 8192) {
        size_t n = (size_t)wh[0] * wh[1] * 4; mbg_pic = malloc(n);
        if (mbg_pic && fread(mbg_pic, 1, n, f) == n) { mbg_pw = wh[0]; mbg_ph = wh[1]; } else { free(mbg_pic); mbg_pic = NULL; }
    }
    if (f) fclose(f);
    fprintf(stderr, "[menubg] scene picture %s: %s (%ux%u)\n", fn, mbg_pic ? "loaded" : "not loaded", mbg_pw, mbg_ph); fflush(stderr);
    return mbg_pic != NULL;
}
static int mbg_state;   /* 0 not tried, 1 ready, -1 failed */
static uint64_t mbg_img, mbg_imem, mbg_view, mbg_samp, mbg_sbuf, mbg_smem, mbg_dsl, mbg_dpool, mbg_set, mbg_pl, mbg_vs, mbg_fs; static int mbg_uploaded;
static int mbg_memtype(uint32_t bits, uint32_t want) {
    static uint8_t mp[520]; static int have; if (!have) { ((void (*)(void *, void *))GVK("vkGetPhysicalDeviceMemoryProperties"))(last_phys, mp); have = 1; }
    uint32_t n = *(uint32_t *)mp;
    for (uint32_t i = 0; i < n && i < 32; i++) if ((bits >> i & 1) && (*(uint32_t *)(mp + 4 + 8 * i) & want) == want) return (int)i;
    return -1;
}
static int mbg_init(void) {
    if (mbg_state) return mbg_state > 0;
    mbg_state = -1; void *dev = last_device; if (!dev || !last_phys || !mbg_load_pic()) return 0;
    #define FAIL(w) do { fprintf(stderr, "[menubg] scene picture: %s failed\n", w); fflush(stderr); return 0; } while (0)
    uint8_t ic[88]; memset(ic, 0, sizeof ic); *(int32_t *)ic = 14; *(uint32_t *)(ic + 20) = 1; *(uint32_t *)(ic + 24) = 43;   /* 2D, R8G8B8A8_SRGB */
    *(uint32_t *)(ic + 28) = mbg_pw; *(uint32_t *)(ic + 32) = mbg_ph; *(uint32_t *)(ic + 36) = 1; *(uint32_t *)(ic + 40) = 1; *(uint32_t *)(ic + 44) = 1;
    *(uint32_t *)(ic + 48) = 1; *(uint32_t *)(ic + 56) = 0x2 | 0x4;                                                   /* TRANSFER_DST | SAMPLED */
    if (((PFN_GCreate)GVK("vkCreateImage"))(dev, ic, NULL, &mbg_img) != 0) FAIL("image");
    uint64_t rq[3]; ((void (*)(void *, uint64_t, void *))GVK("vkGetImageMemoryRequirements"))(dev, mbg_img, rq);
    uint8_t ai[32]; memset(ai, 0, sizeof ai); *(int32_t *)ai = 5; *(uint64_t *)(ai + 16) = rq[0]; int t = mbg_memtype((uint32_t)rq[2], 1); if (t < 0) t = mbg_memtype((uint32_t)rq[2], 0);
    *(uint32_t *)(ai + 24) = (uint32_t)t;
    if (t < 0 || ((PFN_GCreate)GVK("vkAllocateMemory"))(dev, ai, NULL, &mbg_imem) != 0) FAIL("image memory");
    if (((VkResult (*)(void *, uint64_t, uint64_t, uint64_t))GVK("vkBindImageMemory"))(dev, mbg_img, mbg_imem, 0) != 0) FAIL("bind image");
    uint8_t vc[80]; memset(vc, 0, sizeof vc); *(int32_t *)vc = 15; *(uint64_t *)(vc + 24) = mbg_img; *(uint32_t *)(vc + 32) = 1; *(uint32_t *)(vc + 36) = 43;
    *(uint32_t *)(vc + 56) = 1; *(uint32_t *)(vc + 64) = 1; *(uint32_t *)(vc + 72) = 1;
    if (((PFN_GCreate)GVK("vkCreateImageView"))(dev, vc, NULL, &mbg_view) != 0) FAIL("image view");
    uint8_t sc[80]; memset(sc, 0, sizeof sc); *(int32_t *)sc = 31; *(uint32_t *)(sc + 20) = 1; *(uint32_t *)(sc + 24) = 1;
    *(uint32_t *)(sc + 32) = 2; *(uint32_t *)(sc + 36) = 2; *(uint32_t *)(sc + 40) = 2; *(float *)(sc + 52) = 1.0f; *(float *)(sc + 68) = 0.25f;
    if (((PFN_GCreate)GVK("vkCreateSampler"))(dev, sc, NULL, &mbg_samp) != 0) FAIL("sampler");
    uint64_t sz = (uint64_t)mbg_pw * mbg_ph * 4;
    uint8_t bi[56]; memset(bi, 0, sizeof bi); *(int32_t *)bi = 12; *(uint64_t *)(bi + 24) = sz; *(uint32_t *)(bi + 32) = 0x1;   /* TRANSFER_SRC */
    if (((PFN_GCreate)GVK("vkCreateBuffer"))(dev, bi, NULL, &mbg_sbuf) != 0) FAIL("staging buffer");
    ((void (*)(void *, uint64_t, void *))GVK("vkGetBufferMemoryRequirements"))(dev, mbg_sbuf, rq);
    memset(ai, 0, sizeof ai); *(int32_t *)ai = 5; *(uint64_t *)(ai + 16) = rq[0]; t = mbg_memtype((uint32_t)rq[2], 0x2 | 0x4); *(uint32_t *)(ai + 24) = (uint32_t)t;
    if (t < 0 || ((PFN_GCreate)GVK("vkAllocateMemory"))(dev, ai, NULL, &mbg_smem) != 0) FAIL("staging memory");
    if (((VkResult (*)(void *, uint64_t, uint64_t, uint64_t))GVK("vkBindBufferMemory"))(dev, mbg_sbuf, mbg_smem, 0) != 0) FAIL("bind staging");
    void *p = NULL; if (((VkResult (*)(void *, uint64_t, uint64_t, uint64_t, uint32_t, void **))GVK("vkMapMemory"))(dev, mbg_smem, 0, ~0ull, 0, &p) != 0 || !p) FAIL("map staging");
    memcpy(p, mbg_pic, sz); ((void (*)(void *, uint64_t))GVK("vkUnmapMemory"))(dev, mbg_smem);
    uint8_t b0[24]; memset(b0, 0, sizeof b0); *(uint32_t *)(b0 + 4) = 1; *(uint32_t *)(b0 + 8) = 1; *(uint32_t *)(b0 + 12) = 0x10;   /* combined image sampler, fragment */
    uint8_t li[32]; memset(li, 0, sizeof li); *(int32_t *)li = 32; *(uint32_t *)(li + 20) = 1; *(uint64_t *)(li + 24) = (uint64_t)(uintptr_t)b0;
    if (((PFN_GCreate)GVK("vkCreateDescriptorSetLayout"))(dev, li, NULL, &mbg_dsl) != 0) FAIL("set layout");
    uint8_t ps[8]; *(uint32_t *)ps = 1; *(uint32_t *)(ps + 4) = 1;
    uint8_t dpi[40]; memset(dpi, 0, sizeof dpi); *(int32_t *)dpi = 33; *(uint32_t *)(dpi + 20) = 1; *(uint32_t *)(dpi + 24) = 1; *(uint64_t *)(dpi + 32) = (uint64_t)(uintptr_t)ps;
    if (((PFN_GCreate)GVK("vkCreateDescriptorPool"))(dev, dpi, NULL, &mbg_dpool) != 0) FAIL("descriptor pool");
    uint8_t asi[40]; memset(asi, 0, sizeof asi); *(int32_t *)asi = 34; *(uint64_t *)(asi + 16) = mbg_dpool; *(uint32_t *)(asi + 24) = 1; *(uint64_t *)(asi + 32) = (uint64_t)(uintptr_t)&mbg_dsl;
    if (((VkResult (*)(void *, void *, uint64_t *))GVK("vkAllocateDescriptorSets"))(dev, asi, &mbg_set) != 0) FAIL("descriptor set");
    uint8_t dii[24]; *(uint64_t *)dii = mbg_samp; *(uint64_t *)(dii + 8) = mbg_view; *(uint32_t *)(dii + 16) = 5;   /* SHADER_READ_ONLY_OPTIMAL */
    uint8_t wr[64]; memset(wr, 0, sizeof wr); *(int32_t *)wr = 35; *(uint64_t *)(wr + 16) = mbg_set; *(uint32_t *)(wr + 32) = 1; *(uint32_t *)(wr + 36) = 1; *(uint64_t *)(wr + 40) = (uint64_t)(uintptr_t)dii;
    ((void (*)(void *, uint32_t, void *, uint32_t, void *))GVK("vkUpdateDescriptorSets"))(dev, 1, wr, 0, NULL);
    uint8_t pc[12]; *(uint32_t *)pc = 0x1 | 0x10; *(uint32_t *)(pc + 4) = 0; *(uint32_t *)(pc + 8) = 16;
    uint8_t pli[48]; memset(pli, 0, sizeof pli); *(int32_t *)pli = 30; *(uint32_t *)(pli + 20) = 1; *(uint64_t *)(pli + 24) = (uint64_t)(uintptr_t)&mbg_dsl;
    *(uint32_t *)(pli + 32) = 1; *(uint64_t *)(pli + 40) = (uint64_t)(uintptr_t)pc;
    if (((PFN_GCreate)GVK("vkCreatePipelineLayout"))(dev, pli, NULL, &mbg_pl) != 0) FAIL("pipeline layout");
    uint8_t mi[40]; memset(mi, 0, sizeof mi); *(int32_t *)mi = 16; *(uint64_t *)(mi + 24) = sizeof mbg_vert_spv; *(uint64_t *)(mi + 32) = (uint64_t)(uintptr_t)mbg_vert_spv;
    if (((PFN_GCreate)GVK("vkCreateShaderModule"))(dev, mi, NULL, &mbg_vs) != 0) FAIL("vertex shader");
    *(uint64_t *)(mi + 24) = sizeof mbg_frag_spv; *(uint64_t *)(mi + 32) = (uint64_t)(uintptr_t)mbg_frag_spv;
    if (((PFN_GCreate)GVK("vkCreateShaderModule"))(dev, mi, NULL, &mbg_fs) != 0) FAIL("fragment shader");
    mbg_state = 1; fprintf(stderr, "[menubg] scene picture ready (%ux%u)\n", mbg_pw, mbg_ph); fflush(stderr);
    return 1;
    #undef FAIL
}
static int mbg_rp_ready(MbgRp *r) {   /* our render pass (compatible with the game's, everything loaded) + pipeline */
    if (r->pipe) return 1; if (r->ours == 1) return 0;
    void *dev = last_device;
    uint8_t at[2][36]; memset(at, 0, sizeof at);
    for (int i = 0; i < 2; i++) { *(uint32_t *)(at[i] + 4) = r->fmt[i]; *(uint32_t *)(at[i] + 8) = 1; *(uint32_t *)(at[i] + 12) = 0; *(uint32_t *)(at[i] + 16) = 0;   /* LOAD, STORE */
        *(uint32_t *)(at[i] + 20) = 0; *(uint32_t *)(at[i] + 24) = 0; *(uint32_t *)(at[i] + 28) = r->fin[i]; *(uint32_t *)(at[i] + 32) = r->fin[i]; }
    uint8_t cref[8], dref[8]; *(uint32_t *)cref = (uint32_t)r->ci; *(uint32_t *)(cref + 4) = 2; *(uint32_t *)dref = (uint32_t)r->di; *(uint32_t *)(dref + 4) = 3;
    uint8_t sp[72]; memset(sp, 0, sizeof sp); *(uint32_t *)(sp + 24) = 1; *(uint64_t *)(sp + 32) = (uint64_t)(uintptr_t)cref; *(uint64_t *)(sp + 48) = (uint64_t)(uintptr_t)dref;
    uint8_t dep[2][28]; memset(dep, 0, sizeof dep);
    *(uint32_t *)dep[0] = ~0u; *(uint32_t *)(dep[0] + 4) = 0; *(uint32_t *)(dep[0] + 8) = 0x400 | 0x100 | 0x200 | 0x800 | 0x80; *(uint32_t *)(dep[0] + 12) = 0x400 | 0x100 | 0x200 | 0x80;
    *(uint32_t *)(dep[0] + 16) = 0x100 | 0x400 | 0x20; *(uint32_t *)(dep[0] + 20) = 0x80 | 0x100 | 0x200 | 0x20;
    *(uint32_t *)dep[1] = 0; *(uint32_t *)(dep[1] + 4) = ~0u; *(uint32_t *)(dep[1] + 8) = 0x400; *(uint32_t *)(dep[1] + 12) = 0x800 | 0x80 | 0x1000;
    *(uint32_t *)(dep[1] + 16) = 0x100; *(uint32_t *)(dep[1] + 20) = 0x20 | 0x80 | 0x800;
    uint8_t rc[64]; memset(rc, 0, sizeof rc); *(int32_t *)rc = 38; *(uint32_t *)(rc + 20) = 2; *(uint64_t *)(rc + 24) = (uint64_t)(uintptr_t)at;
    *(uint32_t *)(rc + 32) = 1; *(uint64_t *)(rc + 40) = (uint64_t)(uintptr_t)sp; *(uint32_t *)(rc + 48) = 2; *(uint64_t *)(rc + 56) = (uint64_t)(uintptr_t)dep;
    uint64_t ours = 0;
    if (((PFN_GCreate)GVK("vkCreateRenderPass"))(dev, rc, NULL, &ours) != 0) { r->ours = 1; fprintf(stderr, "[menubg] render pass failed\n"); return 0; }
    uint8_t st[2][48]; memset(st, 0, sizeof st);
    *(int32_t *)st[0] = 18; *(uint32_t *)(st[0] + 20) = 0x1; *(uint64_t *)(st[0] + 24) = mbg_vs; *(uint64_t *)(st[0] + 32) = (uint64_t)(uintptr_t)"main";
    *(int32_t *)st[1] = 18; *(uint32_t *)(st[1] + 20) = 0x10; *(uint64_t *)(st[1] + 24) = mbg_fs; *(uint64_t *)(st[1] + 32) = (uint64_t)(uintptr_t)"main";
    uint8_t vi[48]; memset(vi, 0, sizeof vi); *(int32_t *)vi = 19;
    uint8_t ia[32]; memset(ia, 0, sizeof ia); *(int32_t *)ia = 20; *(uint32_t *)(ia + 20) = 3;
    uint8_t vp[48]; memset(vp, 0, sizeof vp); *(int32_t *)vp = 22; *(uint32_t *)(vp + 20) = 1; *(uint32_t *)(vp + 32) = 1;
    uint8_t rs[64]; memset(rs, 0, sizeof rs); *(int32_t *)rs = 23; *(float *)(rs + 56) = 1.0f;
    uint8_t ms[48]; memset(ms, 0, sizeof ms); *(int32_t *)ms = 24; *(uint32_t *)(ms + 20) = 1;
    uint8_t ds[104]; memset(ds, 0, sizeof ds); *(int32_t *)ds = 25; *(uint32_t *)(ds + 20) = 1; *(uint32_t *)(ds + 24) = 0; *(uint32_t *)(ds + 28) = 4; *(float *)(ds + 100) = 1.0f;   /* test GREATER, no write */
    uint8_t cba[32]; memset(cba, 0, sizeof cba); *(uint32_t *)(cba + 28) = 0xF;
    uint8_t cb[56]; memset(cb, 0, sizeof cb); *(int32_t *)cb = 26; *(uint32_t *)(cb + 28) = 1; *(uint64_t *)(cb + 32) = (uint64_t)(uintptr_t)cba;
    uint32_t dyn[2] = { 0, 1 };
    uint8_t dy[32]; memset(dy, 0, sizeof dy); *(int32_t *)dy = 27; *(uint32_t *)(dy + 20) = 2; *(uint64_t *)(dy + 24) = (uint64_t)(uintptr_t)dyn;
    uint8_t gp[144]; memset(gp, 0, sizeof gp); *(int32_t *)gp = 28; *(uint32_t *)(gp + 20) = 2; *(uint64_t *)(gp + 24) = (uint64_t)(uintptr_t)st;
    *(uint64_t *)(gp + 32) = (uint64_t)(uintptr_t)vi; *(uint64_t *)(gp + 40) = (uint64_t)(uintptr_t)ia; *(uint64_t *)(gp + 56) = (uint64_t)(uintptr_t)vp;
    *(uint64_t *)(gp + 64) = (uint64_t)(uintptr_t)rs; *(uint64_t *)(gp + 72) = (uint64_t)(uintptr_t)ms; *(uint64_t *)(gp + 80) = (uint64_t)(uintptr_t)ds;
    *(uint64_t *)(gp + 88) = (uint64_t)(uintptr_t)cb; *(uint64_t *)(gp + 96) = (uint64_t)(uintptr_t)dy; *(uint64_t *)(gp + 104) = mbg_pl; *(uint64_t *)(gp + 112) = ours; *(int32_t *)(gp + 136) = -1;
    uint64_t pipe = 0;
    if (((VkResult (*)(void *, uint64_t, uint32_t, void *, void *, uint64_t *))GVK("vkCreateGraphicsPipelines"))(dev, 0, 1, gp, NULL, &pipe) != 0) { r->ours = 1; fprintf(stderr, "[menubg] pipeline failed\n"); return 0; }
    *(uint32_t *)(ds + 24) = 1;   /* the same with depth write: drawn first inside the game's pass, the room behind then fails the test */
    uint64_t pipe2 = 0;
    if (((VkResult (*)(void *, uint64_t, uint32_t, void *, void *, uint64_t *))GVK("vkCreateGraphicsPipelines"))(dev, 0, 1, gp, NULL, &pipe2) != 0) pipe2 = 0;
    r->ours = ours; r->pipe = pipe; r->pipe2 = pipe2;
    fprintf(stderr, "[menubg] scene composite ready (colour %u, depth %u)\n", r->fmt[r->ci], r->fmt[r->di]); fflush(stderr);
    return 1;
}
static long long mbg_draws;
static void trk_restore_gfx(uint64_t cmd);
static void mbg_upload(uint64_t cmd) {   /* the picture into its image, once (outside any render pass) */
    if (mbg_uploaded) return;
    uint8_t b[72]; memset(b, 0, sizeof b); *(int32_t *)b = 45; *(uint32_t *)(b + 20) = 0x1000; *(uint32_t *)(b + 24) = 0; *(uint32_t *)(b + 28) = 7;
    *(uint32_t *)(b + 32) = ~0u; *(uint32_t *)(b + 36) = ~0u; *(uint64_t *)(b + 40) = mbg_img; *(uint32_t *)(b + 48) = 1; *(uint32_t *)(b + 56) = 1; *(uint32_t *)(b + 64) = 1;
    ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))GVK("vkCmdPipelineBarrier"))(cmd, 0x1, 0x1000, 0, 0, NULL, 0, NULL, 1, b);
    uint8_t rg[56]; memset(rg, 0, sizeof rg); *(uint32_t *)(rg + 16) = 1; *(uint32_t *)(rg + 28) = 1; *(uint32_t *)(rg + 44) = mbg_pw; *(uint32_t *)(rg + 48) = mbg_ph; *(uint32_t *)(rg + 52) = 1;
    ((void (*)(uint64_t, uint64_t, uint64_t, uint32_t, uint32_t, void *))GVK("vkCmdCopyBufferToImage"))(cmd, mbg_sbuf, mbg_img, 7, 1, rg);
    *(uint32_t *)(b + 16) = 0x1000; *(uint32_t *)(b + 20) = 0x20; *(uint32_t *)(b + 24) = 7; *(uint32_t *)(b + 28) = 5;
    ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))GVK("vkCmdPipelineBarrier"))(cmd, 0x1000, 0x80, 0, 0, NULL, 0, NULL, 1, b);
    mbg_uploaded = 1;
}
static void mbg_draw(uint64_t cmd, uint64_t pipe, const uint32_t *area) {   /* inside a render pass compatible with ours */
    ((void (*)(uint64_t, uint32_t, uint64_t))GVK("vkCmdBindPipeline"))(cmd, 0, pipe);
    ((void (*)(uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, const uint64_t *, uint32_t, const uint32_t *))GVK("vkCmdBindDescriptorSets"))(cmd, 0, mbg_pl, 0, 1, &mbg_set, 0, NULL);
    float v[6] = { (float)(int32_t)area[0], (float)(int32_t)area[1], (float)area[2], (float)area[3], 0.0f, 1.0f };
    ((void (*)(uint64_t, uint32_t, uint32_t, const void *))GVK("vkCmdSetViewport"))(cmd, 0, 1, v);
    ((void (*)(uint64_t, uint32_t, uint32_t, const void *))GVK("vkCmdSetScissor"))(cmd, 0, 1, area);
    float pcv[4] = { mbg_z, mbg_gain, 0.0f, 0.0f };
    ((void (*)(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, const void *))GVK("vkCmdPushConstants"))(cmd, mbg_pl, 0x11, 0, 16, pcv);
    ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t))GVK("vkCmdDraw"))(cmd, 3, 1, 0, 0);
}
/* at the game's vkCmdBeginRenderPass of the scene pass ([ui] menu_bg_mode=1): before it, the upload and our objects;
 * after it, the picture is the pass's first draw, with depth write, so the room drawn behind it fails the depth test and
 * gear drawn without depth write (see-through parts) still lands on top. Returns the signature, or NULL. */
static MbgRp *mbg_pre_begin(uint64_t cmd, uint64_t rp, uint32_t w, uint32_t contents) {
    mbg_settings(); if (!mbg_live || mbg_mode != 1 || w < 640 || contents != 0) return NULL;
    MbgRp *r = NULL; pthread_mutex_lock(&mbg_mu); for (int j = 1; j <= 1024 && j <= mbg_ncand; j++) { int i = (mbg_ncand - j) % 1024; if (mbg_cand[i].rp == rp) { r = &mbg_rps[mbg_cand[i].sig]; break; } } pthread_mutex_unlock(&mbg_mu);
    if (!r || !mbg_init() || !mbg_rp_ready(r) || !r->pipe2) return NULL;
    mbg_upload(cmd);
    return r;
}
static void mbg_in_pass(uint64_t cmd, MbgRp *r, const uint32_t *area) {
    mbg_draw(cmd, r->pipe2, area);
    trk_restore_gfx(cmd); trk_restore(cmd);
    if (mbg_draws++ < 3) { fprintf(stderr, "[menubg] picture drawn first in the scene pass (depth %g, gain %g, area %ux%u)\n", mbg_z, mbg_gain, area[2], area[3]); fflush(stderr); }
}
/* ---- the picture again after the game's tonemapping ([ui] menu_bg_exact=1): same brightness as the file ----
 * The scene pass (HDR) goes through the game's exposure / tonemapping, which changes the picture's brightness and
 * depends on the whole scene. So, at the end of the scene pass, its depth (D32S8, layout DEPTH_STENCIL_ATTACHMENT) is
 * copied into an image of ours; at the end of the next single-attachment RGBA8 pass of the same size (the tonemap pass),
 * a render pass of ours on {its colour target, our depth copy} draws the picture's own pixels where the depth is the
 * background (GEQUAL against menu_bg_depth, which the scene pass draw wrote), the operator (nearer) keeps the game's
 * pixels. Needs the views behind framebuffers (vkCreateFramebuffer / vkCreateImageView notes). */
typedef struct { uint64_t view, image; uint32_t fmt; } MbgView;
static int mbg_nview;
typedef struct { uint64_t fb; uint64_t v[4]; uint32_t n, w, h; } MbgFb;
static MbgFb mbg_fbs[1024]; static int mbg_nfb;
static HMap m_mbgview;   /* every image view -> its image and format (views are created once; a ring lost the early ones) */
static void mbg_view_note(uint64_t view, uint64_t image, uint32_t fmt) {
    MbgView *v = malloc(sizeof *v); if (!v) return; v->view = view; v->image = image; v->fmt = fmt;
    pthread_mutex_lock(&mbg_mu); free(hm_del(&m_mbgview, view)); hm_put(&m_mbgview, view, v); mbg_nview++; pthread_mutex_unlock(&mbg_mu);
}
static int mbg_view_find(uint64_t view, uint64_t *image, uint32_t *fmt) {
    int ok = 0; pthread_mutex_lock(&mbg_mu);
    MbgView *v = hm_get(&m_mbgview, view); if (v) { *image = v->image; *fmt = v->fmt; ok = 1; }
    pthread_mutex_unlock(&mbg_mu); return ok;
}
static int mbg_fb_find(uint64_t fb, MbgFb *out) {
    int ok = 0; pthread_mutex_lock(&mbg_mu);
    for (int j = 1; j <= 1024 && j <= mbg_nfb; j++) { int i = (mbg_nfb - j) % 1024; if (mbg_fbs[i].fb == fb) { *out = mbg_fbs[i]; ok = 1; break; } }   /* newest first: handles get reused */
    pthread_mutex_unlock(&mbg_mu); return ok;
}
static void h_create_framebuffer(Ctx *c) {   /* (device, VkFramebufferCreateInfo: flags 16, renderPass 24, count 32, pAttachments 40, width 48, height 52) */
    h_generic(c);
    if (c->x[0] != 0) return;
    uint64_t ci = A(1); uint32_t fl = ld32(ci + 16), n = ld32(ci + 32); uint64_t at = ld64(ci + 40);
    if ((fl & 1) || n == 0 || n > 4 || !at) return;
    MbgFb f; memset(&f, 0, sizeof f); f.fb = ld64(A(3)); f.n = n; f.w = ld32(ci + 48); f.h = ld32(ci + 52);
    for (uint32_t i = 0; i < n; i++) f.v[i] = ld64(at + 8ull * i);
    pthread_mutex_lock(&mbg_mu); mbg_fbs[mbg_nfb % 1024] = f; mbg_nfb++; pthread_mutex_unlock(&mbg_mu);
}
typedef struct { uint32_t fmt, fin; uint64_t ours, pipe; } MbgLdr;     /* tonemap-like passes by signature */
static MbgLdr mbg_ldrs[8]; static int mbg_nldr;
static struct { uint64_t rp; int sig; } mbg_lcand[1024]; static int mbg_nlcand;
static struct { uint64_t rp; uint32_t na, f[3]; } mbg_allrp[4096]; static int mbg_nall;   /* diagnostics */
static void mbg_ldr_note(uint64_t rp, uint64_t ci, int v2) {
    uint32_t na = ld32(ci + 20); uint64_t at = ld64(ci + 24);
    { pthread_mutex_lock(&mbg_mu); int k = mbg_nall % 4096; mbg_nall++; mbg_allrp[k].rp = rp; mbg_allrp[k].na = na;
      for (uint32_t i = 0; i < 3; i++) mbg_allrp[k].f[i] = (at && i < na) ? ld32(at + (v2 ? 56ull * i + 20 : 36ull * i + 4)) : 0; pthread_mutex_unlock(&mbg_mu); }
    pthread_mutex_lock(&mbg_mu); for (int i = 0; i < 1024 && i < mbg_nlcand; i++) if (mbg_lcand[i].rp == rp) mbg_lcand[i].rp = 0; pthread_mutex_unlock(&mbg_mu);   /* [oldhandle] */
    if (na < 1 || na > 2 || !at) return;   /* the tonemap pass: RGBA8 colour (+ an R8 side output), no depth */
    uint32_t f = ld32(at + (v2 ? 20 : 4)), s = ld32(at + (v2 ? 24 : 8)), fin = ld32(at + (v2 ? 48 : 32));
    if (s != 1 || (f != 37 && f != 43 && f != 44 && f != 50)) return;
    if (na == 2) { uint32_t f1 = ld32(at + (v2 ? 56 + 20 : 36 + 4)); if (f1 >= 124 && f1 <= 130) return; }
    pthread_mutex_lock(&mbg_mu);
    int sig = -1; for (int i = 0; i < mbg_nldr; i++) if (mbg_ldrs[i].fmt == f && mbg_ldrs[i].fin == fin) sig = i;
    if (sig < 0 && mbg_nldr < 8) { sig = mbg_nldr++; memset(&mbg_ldrs[sig], 0, sizeof mbg_ldrs[sig]); mbg_ldrs[sig].fmt = f; mbg_ldrs[sig].fin = fin;
        fprintf(stderr, "[menubg] tonemap pass candidate: format %u, final layout %u\n", f, fin); fflush(stderr); }
    if (sig >= 0) { int k = -1; for (int i = 0; i < 1024 && i < mbg_nlcand; i++) if (!mbg_lcand[i].rp) k = i;
                    if (k < 0) { k = mbg_nlcand % 1024; mbg_nlcand++; } mbg_lcand[k].rp = rp; mbg_lcand[k].sig = sig; }
    pthread_mutex_unlock(&mbg_mu);
}
static uint32_t mbg_hw, mbg_hh, mbg_hfmt; static int mbg_hstate;   /* the scene colour image, read in place (no copy) */
static uint64_t mbg_dsl2, mbg_pool2, mbg_pl2, mbg_fs2;
static struct { uint64_t img, view, set; uint32_t lay; } mbg_hsets[16]; static int mbg_nhsets;
static uint32_t mbg_pw2, mbg_ph2;
static volatile uint64_t mbg_hsrc; static volatile uint32_t mbg_hlay;   /* the game's scene colour image and its layout (from the game's barriers) */
static struct { uint64_t cview, fb; uint32_t sig; } mbg_lfbs[16]; static int mbg_nlfb;
static void mbg_barrier(uint64_t cmd, uint64_t img, uint32_t aspect, uint32_t from, uint32_t to, uint32_t sa, uint32_t da, uint32_t ss, uint32_t ds) {
    uint8_t b[72]; memset(b, 0, sizeof b); *(int32_t *)b = 45; *(uint32_t *)(b + 16) = sa; *(uint32_t *)(b + 20) = da; *(uint32_t *)(b + 24) = from; *(uint32_t *)(b + 28) = to;
    *(uint32_t *)(b + 32) = ~0u; *(uint32_t *)(b + 36) = ~0u; *(uint64_t *)(b + 40) = img; *(uint32_t *)(b + 48) = aspect; *(uint32_t *)(b + 56) = 1; *(uint32_t *)(b + 64) = 1;
    ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))GVK("vkCmdPipelineBarrier"))(cmd, ss, ds, 0, 0, NULL, 0, NULL, 1, b);
}
/* The game's scene colour image is sampled by our shader in the layout the tonemap pass reads it in. Copying it
 * (vkCmdCopyImage) needed TRANSFER_SRC, which the game does not ask for: on some AMD GPUs (ROG Ally) the copy read
 * compressed data and the picture showed through the operator in speckles. */
static int mbg_hdr_copy_ready(uint32_t w, uint32_t h, uint32_t fmt) {
    if (mbg_hstate > 0) { mbg_hw = w; mbg_hh = h; mbg_hfmt = fmt; return 1; }
    if (mbg_hstate < 0) return 0;
    void *dev = last_device; mbg_hstate = -1;
    #define HFAIL(x) do { fprintf(stderr, "[menubg] tonemap-side objects: %s failed\n", x); fflush(stderr); return 0; } while (0)
    uint8_t b0[2][24]; memset(b0, 0, sizeof b0);
    for (int i = 0; i < 2; i++) { *(uint32_t *)b0[i] = (uint32_t)i; *(uint32_t *)(b0[i] + 4) = 1; *(uint32_t *)(b0[i] + 8) = 1; *(uint32_t *)(b0[i] + 12) = 0x10; }
    uint8_t li[32]; memset(li, 0, sizeof li); *(int32_t *)li = 32; *(uint32_t *)(li + 20) = 2; *(uint64_t *)(li + 24) = (uint64_t)(uintptr_t)b0;
    if (((PFN_GCreate)GVK("vkCreateDescriptorSetLayout"))(dev, li, NULL, &mbg_dsl2) != 0) HFAIL("set layout");
    uint8_t ps[8]; *(uint32_t *)ps = 1; *(uint32_t *)(ps + 4) = 32;
    uint8_t dpi[40]; memset(dpi, 0, sizeof dpi); *(int32_t *)dpi = 33; *(uint32_t *)(dpi + 20) = 16; *(uint32_t *)(dpi + 24) = 1; *(uint64_t *)(dpi + 32) = (uint64_t)(uintptr_t)ps;
    if (((PFN_GCreate)GVK("vkCreateDescriptorPool"))(dev, dpi, NULL, &mbg_pool2) != 0) HFAIL("pool");
    uint8_t pc[12]; *(uint32_t *)pc = 0x1 | 0x10; *(uint32_t *)(pc + 4) = 0; *(uint32_t *)(pc + 8) = 16;
    uint8_t pli[48]; memset(pli, 0, sizeof pli); *(int32_t *)pli = 30; *(uint32_t *)(pli + 20) = 1; *(uint64_t *)(pli + 24) = (uint64_t)(uintptr_t)&mbg_dsl2;
    *(uint32_t *)(pli + 32) = 1; *(uint64_t *)(pli + 40) = (uint64_t)(uintptr_t)pc;
    if (((PFN_GCreate)GVK("vkCreatePipelineLayout"))(dev, pli, NULL, &mbg_pl2) != 0) HFAIL("pipeline layout");
    uint8_t mi[40]; memset(mi, 0, sizeof mi); *(int32_t *)mi = 16; *(uint64_t *)(mi + 24) = sizeof mbg_ldr_spv; *(uint64_t *)(mi + 32) = (uint64_t)(uintptr_t)mbg_ldr_spv;
    if (((PFN_GCreate)GVK("vkCreateShaderModule"))(dev, mi, NULL, &mbg_fs2) != 0) HFAIL("shader");
    #undef HFAIL
    mbg_hw = w; mbg_hh = h; mbg_hfmt = fmt; mbg_hstate = 1;
    fprintf(stderr, "[menubg] tonemap-side objects ready (scene colour %ux%u, format %u, read in place)\n", w, h, fmt); fflush(stderr);
    return 1;
}
/* [mbglive] The two caches below are keyed by the game's handles, and handles are reused (see [fsr4live]): every match and
 * every return to the menu makes new render targets. A stale entry was our framebuffer on a destroyed view (vkCmdBeginRenderPass
 * crashed in the driver while a match loaded, Backend thread, guest 0xec6ed0) or our view of a destroyed scene colour image. The
 * lists also ran full after 16 images (about 8 matches): no picture any more. The game destroys an image / view only once the GPU
 * is done with it, and our use of it is in the same command buffers, so ours go with it; a freed descriptor set is written again. */
static pthread_mutex_t mbg_cache_mu = PTHREAD_MUTEX_INITIALIZER;
static void mbg_forgot(const char *what, uint64_t h, int n) {   /* dev builds: proof in the log that the clean-up ran */
    static int nlog; if (!WZM_DEV || !n || nlog >= 200) return;
    nlog++; fprintf(stderr, "[mbglive] the game destroyed %s %llx: %d of ours dropped\n", what, (unsigned long long)h, n); fflush(stderr);
}
static void mbg_forget_image(uint64_t img) {
    if (!img || !last_device) return;
    int n = 0; pthread_mutex_lock(&mbg_cache_mu);
    for (int i = 0; i < mbg_nhsets; i++) if (mbg_hsets[i].img == img) {
        if (mbg_hsets[i].view) ((void (*)(void *, uint64_t, void *))GVK("vkDestroyImageView"))(last_device, mbg_hsets[i].view, NULL);
        mbg_hsets[i].img = 0; mbg_hsets[i].view = 0; n++; }
    if (mbg_hsrc == img) { mbg_hsrc = 0; mbg_pend = 0; }
    mbg_forgot("image", img, n); pthread_mutex_unlock(&mbg_cache_mu);
}
static void mbg_forget_view(uint64_t view) {
    if (!view || !last_device) return;
    int n = 0; pthread_mutex_lock(&mbg_cache_mu);
    for (int i = 0; i < mbg_nlfb; i++) if (mbg_lfbs[i].cview == view) {
        ((void (*)(void *, uint64_t, void *))GVK("vkDestroyFramebuffer"))(last_device, mbg_lfbs[i].fb, NULL); mbg_lfbs[i].cview = 0; mbg_lfbs[i].fb = 0; n++; }
    mbg_forgot("view", view, n); pthread_mutex_unlock(&mbg_cache_mu);
}
/* a descriptor set {picture, view of the game's scene colour image in layout lay}, one per image / layout (mbg_cache_mu held) */
static uint64_t mbg_set_for(uint64_t img, uint32_t lay) {
    int slot = -1; if (!img) return 0;
    for (int i = 0; i < mbg_nhsets; i++) { if (mbg_hsets[i].img == img && mbg_hsets[i].lay == lay) return mbg_hsets[i].set; if (!mbg_hsets[i].img && slot < 0) slot = i; }
    if (slot < 0 && mbg_nhsets >= 16) return 0;
    void *dev = last_device; uint64_t view = 0, set = 0;
    uint8_t vc[80]; memset(vc, 0, sizeof vc); *(int32_t *)vc = 15; *(uint64_t *)(vc + 24) = img; *(uint32_t *)(vc + 32) = 1; *(uint32_t *)(vc + 36) = mbg_hfmt;
    *(uint32_t *)(vc + 56) = 1; *(uint32_t *)(vc + 64) = 1; *(uint32_t *)(vc + 72) = 1;
    if (((PFN_GCreate)GVK("vkCreateImageView"))(dev, vc, NULL, &view) != 0) { fprintf(stderr, "[menubg] view of the scene colour failed\n"); return 0; }
    uint8_t asi[40]; memset(asi, 0, sizeof asi); *(int32_t *)asi = 34; *(uint64_t *)(asi + 16) = mbg_pool2; *(uint32_t *)(asi + 24) = 1; *(uint64_t *)(asi + 32) = (uint64_t)(uintptr_t)&mbg_dsl2;
    if (slot >= 0) set = mbg_hsets[slot].set;   /* [mbglive] */
    else if (((VkResult (*)(void *, void *, uint64_t *))GVK("vkAllocateDescriptorSets"))(dev, asi, &set) != 0) { fprintf(stderr, "[menubg] descriptor set failed\n"); ((void (*)(void *, uint64_t, void *))GVK("vkDestroyImageView"))(dev, view, NULL); return 0; }
    uint8_t dii[2][24]; *(uint64_t *)dii[0] = mbg_samp; *(uint64_t *)(dii[0] + 8) = mbg_view; *(uint32_t *)(dii[0] + 16) = 5;
    *(uint64_t *)dii[1] = mbg_samp; *(uint64_t *)(dii[1] + 8) = view; *(uint32_t *)(dii[1] + 16) = lay;
    uint8_t wr[2][64]; memset(wr, 0, sizeof wr);
    for (int i = 0; i < 2; i++) { *(int32_t *)wr[i] = 35; *(uint64_t *)(wr[i] + 16) = set; *(uint32_t *)(wr[i] + 24) = (uint32_t)i; *(uint32_t *)(wr[i] + 32) = 1; *(uint32_t *)(wr[i] + 36) = 1; *(uint64_t *)(wr[i] + 40) = (uint64_t)(uintptr_t)dii[i]; }
    ((void (*)(void *, uint32_t, void *, uint32_t, void *))GVK("vkUpdateDescriptorSets"))(dev, 2, wr, 0, NULL);
    if (slot < 0) slot = mbg_nhsets++;
    mbg_hsets[slot].img = img; mbg_hsets[slot].view = view; mbg_hsets[slot].set = set; mbg_hsets[slot].lay = lay;
    fprintf(stderr, "[menubg] scene colour image %llx read in layout %u\n", (unsigned long long)img, lay); fflush(stderr);
    return set;
}
/* at the end of the scene pass (outside it): its HDR colour into our copy (which pixels are still just the picture) */
static void mbg_scene_end(uint64_t cmd, MbgRp *r, uint64_t fb) {
    mbg_pend = 0;
    if (!mbg_exact) return;
    MbgFb f; uint64_t cimg; uint32_t cfmt;
    int okf = mbg_fb_find(fb, &f);
    if (!okf || (uint32_t)r->ci >= f.n || !mbg_view_find(f.v[r->ci], &cimg, &cfmt)) { static int n; if (n++ < 3) { fprintf(stderr, "[menubg] scene colour image not found (fb %llx: %s)\n", (unsigned long long)fb, okf ? "view unknown" : "framebuffer unknown"); fflush(stderr); } return; }
    if (cfmt != r->fmt[r->ci]) return;
    if (!mbg_hdr_copy_ready(f.w, f.h, cfmt)) return;
    mbg_hsrc = cimg; mbg_hlay = r->fin[r->ci];
    if (WZM_DEV) { static int n; if (n++ < 20) { fprintf(stderr, "[menubg] scene end: colour image %llx layout %u\n", (unsigned long long)cimg, r->fin[r->ci]); fflush(stderr); } }   /* compute work after the pass still draws into it (see-through gear): copied just before the tonemap pass */
    mbg_pw2 = f.w; mbg_ph2 = f.h; mbg_pend = 1;
}
static int mbg_ldr_ready(MbgLdr *l) {
    if (l->pipe) return 1; if (l->ours == 1) return 0;
    void *dev = last_device; l->ours = 1;
    uint8_t at[36]; memset(at, 0, sizeof at);
    *(uint32_t *)(at + 4) = l->fmt; *(uint32_t *)(at + 8) = 1; *(uint32_t *)(at + 20) = 2; *(uint32_t *)(at + 24) = 1; *(uint32_t *)(at + 28) = l->fin; *(uint32_t *)(at + 32) = l->fin;
    uint8_t cref[8]; *(uint32_t *)cref = 0; *(uint32_t *)(cref + 4) = 2;
    uint8_t sp[72]; memset(sp, 0, sizeof sp); *(uint32_t *)(sp + 24) = 1; *(uint64_t *)(sp + 32) = (uint64_t)(uintptr_t)cref;
    uint8_t dep[2][28]; memset(dep, 0, sizeof dep);
    *(uint32_t *)dep[0] = ~0u; *(uint32_t *)(dep[0] + 4) = 0; *(uint32_t *)(dep[0] + 8) = 0x400 | 0x80 | 0x800 | 0x1000; *(uint32_t *)(dep[0] + 12) = 0x400 | 0x80;
    *(uint32_t *)(dep[0] + 16) = 0x100 | 0x20 | 0x800 | 0x1000; *(uint32_t *)(dep[0] + 20) = 0x80 | 0x100 | 0x20;
    *(uint32_t *)dep[1] = 0; *(uint32_t *)(dep[1] + 4) = ~0u; *(uint32_t *)(dep[1] + 8) = 0x400; *(uint32_t *)(dep[1] + 12) = 0x80 | 0x800 | 0x1000 | 0x400;
    *(uint32_t *)(dep[1] + 16) = 0x100; *(uint32_t *)(dep[1] + 20) = 0x20 | 0x800 | 0x80 | 0x100;
    uint8_t rc[64]; memset(rc, 0, sizeof rc); *(int32_t *)rc = 38; *(uint32_t *)(rc + 20) = 1; *(uint64_t *)(rc + 24) = (uint64_t)(uintptr_t)at;
    *(uint32_t *)(rc + 32) = 1; *(uint64_t *)(rc + 40) = (uint64_t)(uintptr_t)sp; *(uint32_t *)(rc + 48) = 2; *(uint64_t *)(rc + 56) = (uint64_t)(uintptr_t)dep;
    uint64_t ours = 0;
    if (((PFN_GCreate)GVK("vkCreateRenderPass"))(dev, rc, NULL, &ours) != 0) { fprintf(stderr, "[menubg] tonemap-side render pass failed\n"); return 0; }
    uint8_t st[2][48]; memset(st, 0, sizeof st);
    *(int32_t *)st[0] = 18; *(uint32_t *)(st[0] + 20) = 0x1; *(uint64_t *)(st[0] + 24) = mbg_vs; *(uint64_t *)(st[0] + 32) = (uint64_t)(uintptr_t)"main";
    *(int32_t *)st[1] = 18; *(uint32_t *)(st[1] + 20) = 0x10; *(uint64_t *)(st[1] + 24) = mbg_fs2; *(uint64_t *)(st[1] + 32) = (uint64_t)(uintptr_t)"main";
    uint8_t vi[48]; memset(vi, 0, sizeof vi); *(int32_t *)vi = 19;
    uint8_t ia[32]; memset(ia, 0, sizeof ia); *(int32_t *)ia = 20; *(uint32_t *)(ia + 20) = 3;
    uint8_t vp[48]; memset(vp, 0, sizeof vp); *(int32_t *)vp = 22; *(uint32_t *)(vp + 20) = 1; *(uint32_t *)(vp + 32) = 1;
    uint8_t rs[64]; memset(rs, 0, sizeof rs); *(int32_t *)rs = 23; *(float *)(rs + 56) = 1.0f;
    uint8_t ms[48]; memset(ms, 0, sizeof ms); *(int32_t *)ms = 24; *(uint32_t *)(ms + 20) = 1;
    uint8_t cba[32]; memset(cba, 0, sizeof cba); *(uint32_t *)(cba + 28) = 0xF;
    uint8_t cb[56]; memset(cb, 0, sizeof cb); *(int32_t *)cb = 26; *(uint32_t *)(cb + 28) = 1; *(uint64_t *)(cb + 32) = (uint64_t)(uintptr_t)cba;
    uint32_t dyn[2] = { 0, 1 };
    uint8_t dy[32]; memset(dy, 0, sizeof dy); *(int32_t *)dy = 27; *(uint32_t *)(dy + 20) = 2; *(uint64_t *)(dy + 24) = (uint64_t)(uintptr_t)dyn;
    uint8_t gp[144]; memset(gp, 0, sizeof gp); *(int32_t *)gp = 28; *(uint32_t *)(gp + 20) = 2; *(uint64_t *)(gp + 24) = (uint64_t)(uintptr_t)st;
    *(uint64_t *)(gp + 32) = (uint64_t)(uintptr_t)vi; *(uint64_t *)(gp + 40) = (uint64_t)(uintptr_t)ia; *(uint64_t *)(gp + 56) = (uint64_t)(uintptr_t)vp;
    *(uint64_t *)(gp + 64) = (uint64_t)(uintptr_t)rs; *(uint64_t *)(gp + 72) = (uint64_t)(uintptr_t)ms;
    *(uint64_t *)(gp + 88) = (uint64_t)(uintptr_t)cb; *(uint64_t *)(gp + 96) = (uint64_t)(uintptr_t)dy; *(uint64_t *)(gp + 104) = mbg_pl2; *(uint64_t *)(gp + 112) = ours; *(int32_t *)(gp + 136) = -1;
    uint64_t pipe = 0;
    if (((VkResult (*)(void *, uint64_t, uint32_t, void *, void *, uint64_t *))GVK("vkCreateGraphicsPipelines"))(dev, 0, 1, gp, NULL, &pipe) != 0) { fprintf(stderr, "[menubg] tonemap-side pipeline failed\n"); return 0; }
    l->ours = ours; l->pipe = pipe;
    fprintf(stderr, "[menubg] tonemap-side composite ready (format %u, final layout %u)\n", l->fmt, l->fin); fflush(stderr);
    return 1;
}
/* at the game's vkCmdBeginRenderPass of the tonemap pass (outside a render pass): the scene colour as the tonemap reads it */
static int mbg_ldr_sig(uint64_t rp);
static void mbg_ldr_begin(uint64_t cmd, uint64_t rp, const uint32_t *area) {
    if (!mbg_pend || !mbg_exact || !mbg_hsrc || mbg_hstate <= 0 || area[2] != mbg_pw2 || area[3] != mbg_ph2 || mbg_ldr_sig(rp) < 0) return;
    (void)cmd;
    mbg_pend = 2;   /* the tonemap pass end draws (reading the scene colour in the layout the tonemap reads it in) */
}
static long long mbg_ldraws;
static void mbg_barrier_note2(uint64_t img, uint32_t from, uint32_t to, int v2) {
    fx_barrier_note(img, from, to);   /* [fsr4] the motion-vector image after its pass */
    if (!img || img != mbg_hsrc) return;
    if (WZM_DEV) { static int n; if (n++ < 60) { fprintf(stderr, "[menubg] scene colour barrier%s: %u -> %u (tracked %u, pend %d)\n", v2 ? "2" : "", from, to, mbg_hlay, mbg_pend); fflush(stderr); } }
    mbg_hlay = to;
}
static void mbg_barrier_note(uint64_t img, uint32_t layout) { mbg_barrier_note2(img, ~0u, layout, 0); }
static void h_pipeline_barrier2(Ctx *c) {   /* (cmd, VkDependencyInfo*: imageMemoryBarrierCount 48, pImageMemoryBarriers 56; VkImageMemoryBarrier2 96 bytes: old 48, new 52, image 64) */
    uint64_t di = A(1);
    if (di) { uint32_t n = ld32(di + 48); uint64_t b = ld64(di + 56);
        for (uint32_t i = 0; b && i < n; i++) { mbg_barrier_note2(ld64(b + 96ull * i + 64), ld32(b + 96ull * i + 48), ld32(b + 96ull * i + 52), 1);
            if (__atomic_load_n(&img1d_open, __ATOMIC_RELAXED) > 0) img1d_moved(ld64(b + 96ull * i + 64)); } }
    h_generic(c);
}
/* at the end of a single RGBA8 pass: if it follows the scene pass and has its size, the picture's own pixels */
static int mbg_ldr_sig(uint64_t rp) {
    int sig = -1; pthread_mutex_lock(&mbg_mu);
    for (int j = 1; j <= 1024 && j <= mbg_nlcand; j++) { int i = (mbg_nlcand - j) % 1024; if (mbg_lcand[i].rp == rp) { sig = mbg_lcand[i].sig; break; } }
    pthread_mutex_unlock(&mbg_mu); return sig;
}
static void mbg_ldr_end(uint64_t cmd, uint64_t rp, uint64_t fb, const uint32_t *area) {
    if (mbg_pend != 2 || !mbg_exact) return;
    int sig = -1; pthread_mutex_lock(&mbg_mu); for (int j = 1; j <= 1024 && j <= mbg_nlcand; j++) { int i = (mbg_nlcand - j) % 1024; if (mbg_lcand[i].rp == rp) { sig = mbg_lcand[i].sig; break; } } pthread_mutex_unlock(&mbg_mu);
    static int nlog;
    if (sig < 0) { if (WZM_DEV && nlog < 12) { nlog++; uint32_t na = 99, f0 = 0, f1 = 0, f2 = 0;
        pthread_mutex_lock(&mbg_mu); for (int i = 0; i < 4096 && i < mbg_nall; i++) if (mbg_allrp[i].rp == rp) { na = mbg_allrp[i].na; f0 = mbg_allrp[i].f[0]; f1 = mbg_allrp[i].f[1]; f2 = mbg_allrp[i].f[2]; } pthread_mutex_unlock(&mbg_mu);
        fprintf(stderr, "[menubg] after scene: pass %llx (%ux%u, %u attachments: %u %u %u) is not a tonemap candidate\n", (unsigned long long)rp, area[2], area[3], na, f0, f1, f2); fflush(stderr); } return; }
    MbgFb f; int okf = mbg_fb_find(fb, &f);
    if (!okf || f.n > 2 || f.w != mbg_pw2 || f.h != mbg_ph2) { if (nlog < 12) { nlog++; fprintf(stderr, "[menubg] after scene: tonemap candidate skipped (fb %s, %u attachments, %ux%u)\n", okf ? "known" : "unknown", okf ? f.n : 0, okf ? f.w : 0, okf ? f.h : 0); fflush(stderr); } return; }
    mbg_pend = 0;
    MbgLdr *l = &mbg_ldrs[sig]; if (!mbg_ldr_ready(l)) return;
    uint64_t hsrc = mbg_hsrc; if (!hsrc) return;   /* [mbglive] one copy: mbg_forget_image may clear it on another thread (the barrier below must not get a NULL image) */
    uint32_t hl = mbg_hlay;
    if (hl != 5 && hl != 1 && hl != 1000314000) { static int n; if (n++ < 3) { fprintf(stderr, "[menubg] scene colour in layout %u at the tonemap pass: not drawn\n", hl); fflush(stderr); } return; }
    pthread_mutex_lock(&mbg_cache_mu); uint64_t hset = mbg_set_for(hsrc, hl); if (!hset) { pthread_mutex_unlock(&mbg_cache_mu); return; }
    uint64_t ofb = 0; int slot = -1;
    for (int i = 0; i < mbg_nlfb; i++) { if (mbg_lfbs[i].fb && mbg_lfbs[i].cview == f.v[0] && mbg_lfbs[i].sig == (uint32_t)sig) ofb = mbg_lfbs[i].fb; if (!mbg_lfbs[i].fb && slot < 0) slot = i; }
    if (!ofb) {
        if (slot < 0 && mbg_nlfb < 16) slot = mbg_nlfb++;
        if (slot < 0) { pthread_mutex_unlock(&mbg_cache_mu); return; }   /* (a framebuffer per frame before) */
        uint64_t views[1] = { f.v[0] };
        uint8_t fc[64]; memset(fc, 0, sizeof fc); *(int32_t *)fc = 37; *(uint64_t *)(fc + 24) = l->ours; *(uint32_t *)(fc + 32) = 1; *(uint64_t *)(fc + 40) = (uint64_t)(uintptr_t)views;
        *(uint32_t *)(fc + 48) = f.w; *(uint32_t *)(fc + 52) = f.h; *(uint32_t *)(fc + 56) = 1;
        if (((PFN_GCreate)GVK("vkCreateFramebuffer"))(last_device, fc, NULL, &ofb) != 0) { pthread_mutex_unlock(&mbg_cache_mu); return; }
        mbg_lfbs[slot].cview = f.v[0]; mbg_lfbs[slot].fb = ofb; mbg_lfbs[slot].sig = (uint32_t)sig;
    }
    pthread_mutex_unlock(&mbg_cache_mu);
    uint32_t ar[4] = { 0, 0, f.w, f.h };
    uint8_t bi[64]; memset(bi, 0, sizeof bi); *(int32_t *)bi = 43; *(uint64_t *)(bi + 16) = l->ours; *(uint64_t *)(bi + 24) = ofb; memcpy(bi + 32, ar, 16);
    ((void (*)(uint64_t, void *, uint32_t))GVK("vkCmdBeginRenderPass"))(cmd, bi, 0);
    ((void (*)(uint64_t, uint32_t, uint64_t))GVK("vkCmdBindPipeline"))(cmd, 0, l->pipe);
    ((void (*)(uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, const uint64_t *, uint32_t, const uint32_t *))GVK("vkCmdBindDescriptorSets"))(cmd, 0, mbg_pl2, 0, 1, &hset, 0, NULL);
    float v[6] = { 0, 0, (float)f.w, (float)f.h, 0.0f, 1.0f };
    ((void (*)(uint64_t, uint32_t, uint32_t, const void *))GVK("vkCmdSetViewport"))(cmd, 0, 1, v);
    ((void (*)(uint64_t, uint32_t, uint32_t, const void *))GVK("vkCmdSetScissor"))(cmd, 0, 1, ar);
    float pcv[4] = { WZM_DEV ? (float)atoi(rt_setting("ui", "menu_bg_debug", "0")) : 0.0f, mbg_gain, (l->fmt == 43 || l->fmt == 50) ? 0.0f : 1.0f, mbg_exact_gain };   /* debug 1: show the HDR read, 2: the mask */   /* gain: what the scene draw wrote; UNORM target: sRGB-encoded */
    ((void (*)(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, const void *))GVK("vkCmdPushConstants"))(cmd, mbg_pl2, 0x11, 0, 16, pcv);
    ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t))GVK("vkCmdDraw"))(cmd, 3, 1, 0, 0);
    ((void (*)(uint64_t))GVK("vkCmdEndRenderPass"))(cmd);
    /* the game's next barrier on its scene colour only waits for its own readers (compute / the tonemap pass): make
     * everything after this wait for our fragment-shader reads, or the next frame's scene pass overwrites it while we
     * still read it (the picture showed through the operator in speckles) */
    mbg_barrier(cmd, hsrc, 0x1, hl, hl, 0x20, 0, 0x80, 0x10000);
    trk_restore_gfx(cmd); trk_restore(cmd);
    if (mbg_ldraws++ < 3) { fprintf(stderr, "[menubg] picture drawn over the tonemapped image (%ux%u, format %u)\n", f.w, f.h, l->fmt); fflush(stderr); }
}
static void mbg_after_end(uint64_t cmd) {   /* right after the game's vkCmdEndRenderPass */
    static long long why[6]; static long long tot;
    if (WZM_DEV && ++tot % 20000 == 0) { fprintf(stderr, "[menubg] ends %lld: other cmd %lld, not live %lld, small %lld, not a scene pass %lld, not ready %lld, drawn %lld\n", tot, why[0], why[1], why[2], why[3], why[4], mbg_draws); fflush(stderr); }
    if (tl_mbg_cmd != cmd || !tl_mbg_rp) { why[0]++; return; }
    uint64_t rp = tl_mbg_rp, fb = tl_mbg_fb; tl_mbg_rp = 0;
    mbg_settings(); if (!mbg_live) { why[1]++; return; }
    if (tl_mbg_area[2] < 640) { why[2]++; if (WZM_DEV && mbg_pend) { static int ns; if (ns < 20) { ns++; fprintf(stderr, "[menubg] between scene and tonemap: small pass %ux%u\n", tl_mbg_area[2], tl_mbg_area[3]); fflush(stderr); } } return; }
    MbgRp *r = NULL; pthread_mutex_lock(&mbg_mu); for (int j = 1; j <= 1024 && j <= mbg_ncand; j++) { int i = (mbg_ncand - j) % 1024; if (mbg_cand[i].rp == rp) { r = &mbg_rps[mbg_cand[i].sig]; break; } } pthread_mutex_unlock(&mbg_mu);
    if (!r) { why[3]++;
        if (WZM_DEV && mbg_pend) { static int nl; if (nl < 40) { nl++; uint32_t na = 99, f0 = 0, f1 = 0, f2 = 0;
            pthread_mutex_lock(&mbg_mu); for (int i = 0; i < 4096 && i < mbg_nall; i++) if (mbg_allrp[i].rp == rp) { na = mbg_allrp[i].na; f0 = mbg_allrp[i].f[0]; f1 = mbg_allrp[i].f[1]; f2 = mbg_allrp[i].f[2]; } pthread_mutex_unlock(&mbg_mu);
            fprintf(stderr, "[menubg] between scene and tonemap: pass %llx %ux%u, %u attachments: %u %u %u\n", (unsigned long long)rp, tl_mbg_area[2], tl_mbg_area[3], na, f0, f1, f2); fflush(stderr); } }
        if (mbg_init()) mbg_ldr_end(cmd, rp, fb, tl_mbg_area); return; }
    if (!mbg_init() || !mbg_rp_ready(r)) { why[4]++; return; }
    if (mbg_mode == 1) { mbg_scene_end(cmd, r, fb); return; }
    { extern long long rt_vk_frames_total(void); static long long fr = -1; static int nth; static int logged;
      long long f = rt_vk_frames_total(); if (f != fr) { if (WZM_DEV && logged < 6 && fr >= 0) { fprintf(stderr, "[menubg] frame %lld: %d scene passes\n", fr, nth); fflush(stderr); logged++; } fr = f; nth = 0; }
      nth++; if (WZM_DEV && logged < 6) { fprintf(stderr, "[menubg]   pass %d: fb %llx cmd %llx\n", nth, (unsigned long long)fb, (unsigned long long)cmd); fflush(stderr); }
      if (mbg_which > 0 && nth != mbg_which) return; }
    mbg_upload(cmd);
    if (0) {
        uint8_t b[72]; memset(b, 0, sizeof b); *(int32_t *)b = 45; *(uint32_t *)(b + 20) = 0x1000; *(uint32_t *)(b + 24) = 0; *(uint32_t *)(b + 28) = 7;
        *(uint32_t *)(b + 32) = ~0u; *(uint32_t *)(b + 36) = ~0u; *(uint64_t *)(b + 40) = mbg_img; *(uint32_t *)(b + 48) = 1; *(uint32_t *)(b + 56) = 1; *(uint32_t *)(b + 64) = 1;
        ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))GVK("vkCmdPipelineBarrier"))(cmd, 0x1, 0x1000, 0, 0, NULL, 0, NULL, 1, b);
        uint8_t rg[56]; memset(rg, 0, sizeof rg); *(uint32_t *)(rg + 16) = 1; *(uint32_t *)(rg + 28) = 1; *(uint32_t *)(rg + 44) = mbg_pw; *(uint32_t *)(rg + 48) = mbg_ph; *(uint32_t *)(rg + 52) = 1;
        ((void (*)(uint64_t, uint64_t, uint64_t, uint32_t, uint32_t, void *))GVK("vkCmdCopyBufferToImage"))(cmd, mbg_sbuf, mbg_img, 7, 1, rg);
        *(uint32_t *)(b + 16) = 0x1000; *(uint32_t *)(b + 20) = 0x20; *(uint32_t *)(b + 24) = 7; *(uint32_t *)(b + 28) = 5;
        ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))GVK("vkCmdPipelineBarrier"))(cmd, 0x1000, 0x80, 0, 0, NULL, 0, NULL, 1, b);
        mbg_uploaded = 1;
    }
    uint8_t bi[64]; memset(bi, 0, sizeof bi); *(int32_t *)bi = 43; *(uint64_t *)(bi + 16) = r->ours; *(uint64_t *)(bi + 24) = fb;
    memcpy(bi + 32, tl_mbg_area, 16);
    ((void (*)(uint64_t, void *, uint32_t))GVK("vkCmdBeginRenderPass"))(cmd, bi, 0);
    ((void (*)(uint64_t, uint32_t, uint64_t))GVK("vkCmdBindPipeline"))(cmd, 0, r->pipe);
    ((void (*)(uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, const uint64_t *, uint32_t, const uint32_t *))GVK("vkCmdBindDescriptorSets"))(cmd, 0, mbg_pl, 0, 1, &mbg_set, 0, NULL);
    float v[6] = { (float)(int32_t)tl_mbg_area[0], (float)(int32_t)tl_mbg_area[1], (float)tl_mbg_area[2], (float)tl_mbg_area[3], 0.0f, 1.0f };
    ((void (*)(uint64_t, uint32_t, uint32_t, const void *))GVK("vkCmdSetViewport"))(cmd, 0, 1, v);
    ((void (*)(uint64_t, uint32_t, uint32_t, const void *))GVK("vkCmdSetScissor"))(cmd, 0, 1, tl_mbg_area);
    float pcv[4] = { mbg_z, mbg_gain, 0.0f, 0.0f };
    ((void (*)(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, const void *))GVK("vkCmdPushConstants"))(cmd, mbg_pl, 0x11, 0, 16, pcv);
    ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t))GVK("vkCmdDraw"))(cmd, 3, 1, 0, 0);
    ((void (*)(uint64_t))GVK("vkCmdEndRenderPass"))(cmd);
    trk_restore_gfx(cmd); trk_restore(cmd);
    mbg_scene_end(cmd, r, fb);
    if (mbg_draws++ < 3) { fprintf(stderr, "[menubg] picture drawn behind the scene (depth %g, gain %g, area %ux%u)\n", mbg_z, mbg_gain, tl_mbg_area[2], tl_mbg_area[3]); fflush(stderr); }
}
/* graphics state of the game's command buffer, put back after our draw */
typedef struct { uint64_t gpipe; TrkSets gsb[8]; int ngsb; float vp[6]; int has_vp; uint32_t sc[4]; int has_sc; int pso_pending; } TrkG;
static HMap m_trkg;
static TrkG *trkg_get(uint64_t cmd) {
    static __thread uint64_t lc; static __thread TrkG *lt;
    if (lt && lc == cmd) return lt;
    pthread_mutex_lock(&trk_mu); TrkG *t = hm_get(&m_trkg, cmd); if (!t) { t = calloc(1, sizeof *t); if (t) hm_put(&m_trkg, cmd, t); } pthread_mutex_unlock(&trk_mu);
    if (t) { lc = cmd; lt = t; }
    return t;
}
static void trk_graphics_pipe(uint64_t cmd, uint64_t pipe) { TrkG *t = trkg_get(cmd); if (t) t->gpipe = pipe; }
static void trk_graphics_sets(uint64_t cmd, uint64_t layout, uint32_t first, uint32_t n, const void *sets, uint32_t nd, const void *dyn) {
    TrkG *t = trkg_get(cmd); if (!t || n > 8 || nd > 16) return;
    for (int i = 0; i < t->ngsb; ) { if (t->gsb[i].first == first) { memmove(&t->gsb[i], &t->gsb[i + 1], (size_t)(t->ngsb - i - 1) * sizeof *t->gsb); t->ngsb--; } else i++; }
    if (t->ngsb == 8) { memmove(&t->gsb[0], &t->gsb[1], 7 * sizeof *t->gsb); t->ngsb = 7; }
    TrkSets *e = &t->gsb[t->ngsb++]; e->layout = layout; e->first = first; e->count = n; e->ndyn = nd;
    if (n) memcpy(e->sets, sets, 8ull * n); if (nd) memcpy(e->dyn, dyn, 4ull * nd);
}
static void trkg_clear(uint64_t cmd) { TrkG *t = trkg_get(cmd); if (t) memset(t, 0, sizeof *t); }
static void h_set_viewport(Ctx *c) {   /* (cmd, first, count, pViewports) */
    ((void (*)(uint64_t, uint32_t, uint32_t, const void *))ENT()->host)(A(0), (uint32_t)A(1), (uint32_t)A(2), P(3));
    if ((uint32_t)A(1) == 0 && (uint32_t)A(2) >= 1) { TrkG *t = trkg_get(A(0)); if (t) { memcpy(t->vp, P(3), 24); t->has_vp = 1; } }
}
static void h_set_scissor(Ctx *c) {   /* (cmd, first, count, pScissors) */
    ((void (*)(uint64_t, uint32_t, uint32_t, const void *))ENT()->host)(A(0), (uint32_t)A(1), (uint32_t)A(2), P(3));
    if ((uint32_t)A(1) == 0 && (uint32_t)A(2) >= 1) { TrkG *t = trkg_get(A(0)); if (t) { memcpy(t->sc, P(3), 16); t->has_sc = 1; } }
}
static void trk_restore_gfx(uint64_t cmd) {
    TrkG *t = trkg_get(cmd); if (!t) return;
    if (t->gpipe) ((void (*)(uint64_t, uint32_t, uint64_t))GVK("vkCmdBindPipeline"))(cmd, 0, t->gpipe);
    for (int i = 0; i < t->ngsb; i++) { TrkSets *e = &t->gsb[i];
        ((void (*)(uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, const void *, uint32_t, const void *))GVK("vkCmdBindDescriptorSets"))(cmd, 0, e->layout, e->first, e->count, e->sets, e->ndyn, e->dyn); }
    if (t->has_vp) ((void (*)(uint64_t, uint32_t, uint32_t, const void *))GVK("vkCmdSetViewport"))(cmd, 0, 1, t->vp);
    if (t->has_sc) ((void (*)(uint64_t, uint32_t, uint32_t, const void *))GVK("vkCmdSetScissor"))(cmd, 0, 1, t->sc);
}
static long long vt_stat_regions, vt_stat_fail;
/* [debug] vt_check=1: after the GPU has run a command buffer, the ASTC blocks the game's encoder produced (they sit in our
 * host-visible buffer) are validated one by one with the CPU decoder; blocks it rejects are logged in hex (first 60) with
 * totals, to see which encodings the game's GPU encoder emits that the strict decoder treats as errors. */
static void vt_check_run(CmdState *s) {
    static long long tot, bad; static int logged; uint8_t tmp[12 * 12 * 4];
    for (int i = 0; i < s->nvt; i++) {
        struct VtChk *v = &s->vt[i];
        for (uint32_t b = 0; b < v->n; b++) {
            const uint8_t *blk = v->p + 16ull * b; tot++;
            if (rt_astc_decode(blk, 1, v->bw, v->bh, (uint32_t)v->bw, (uint32_t)v->bh, v->srgb, tmp)) {
                bad++;
                if (logged < 60) { logged++; char hx[40]; for (int k = 0; k < 16; k++) sprintf(hx + 2 * k, "%02x", blk[15 - k]);
                    fprintf(stderr, "[vtchk] rejected block (fmt %u, msb first) %s\n", v->fmt, hx); }
            }
        }
    }
    /* and the GPU decoder's output (in the same buffer) against the CPU decoder, texel by texel */
    static long long ctex, cbad; static int clog;
    for (int i = 0; i < s->nvt; i++) {
        struct VtChk *v = &s->vt[i]; if (!v->out || !v->w || !v->h) continue;
        size_t nt = (size_t)v->w * v->h;
        {   /* [debug] vt_dump=N: the first N tiles of each cache format as raw RGBA (vt_<fmt>_<n>_<w>x<h>.rgba) */
            static int dumpn = -1; if (dumpn < 0) dumpn = atoi(rt_setting("debug", "vt_dump", "0"));
            static int nd[256]; uint32_t f = v->fmt & 255;
            if (dumpn > 0 && nd[f] < dumpn) { char fn[96]; snprintf(fn, sizeof fn, "vt_%u_%03d_%ux%u.rgba", v->fmt, nd[f]++, v->w, v->h);
                FILE *df = fopen(fn, "wb"); if (df) { fwrite(v->out, 4, nt, df); fclose(df); } }
        }
        uint8_t *cpu = malloc(nt * 4); if (!cpu) continue;
        if (rt_astc_decode(v->p, v->bx, v->bw, v->bh, v->w, v->h, v->srgb, cpu) == 0) {
            for (uint32_t y = 0; y < v->h; y++) for (uint32_t x = 0; x < v->w; x++) {
                const uint8_t *a = cpu + ((size_t)y * v->w + x) * 4, *g = v->out + ((size_t)y * v->w + x) * 4; ctex++;
                int d = 0; for (int k = 0; k < 4; k++) { int e = a[k] - g[k]; if (e < 0) e = -e; if (e > d) d = e; }
                if (d > 3) { cbad++;
                    if (clog < 40) { clog++; uint32_t bi = (y / v->bh) * v->bx + x / v->bw; const uint8_t *blk = v->p + 16ull * bi; char hx[40];
                        for (int k = 0; k < 16; k++) sprintf(hx + 2 * k, "%02x", blk[15 - k]);
                        fprintf(stderr, "[vtchk] GPU decode differs (fmt %u) at %u,%u: cpu %u %u %u %u gpu %u %u %u %u; block (msb first) %s\n",
                                v->fmt, x, y, a[0], a[1], a[2], a[3], g[0], g[1], g[2], g[3], hx); }
                }
            }
        }
        free(cpu);
    }
    { static long long lastc; if (ctex - lastc >= 2000000) { lastc = ctex; fprintf(stderr, "[vtchk] GPU vs CPU decode: %lld texels compared, %lld differ\n", ctex, cbad); fflush(stderr); } }
    s->nvt = 0;
    static long long last; if (tot - last >= 200000) { last = tot; fprintf(stderr, "[vtchk] %lld GPU-encoded blocks checked, %lld rejected by the strict decoder\n", tot, bad); fflush(stderr); }
}
static uint64_t vt_set_for(void *dev, uint64_t buf) {   /* astc_mu held: descriptor set (both bindings = this buffer) */
    uint64_t *have = hm_get(&m_vtset, buf); if (have) return *have;
    if (!vt_dpool) {
        uint8_t ps[8]; *(uint32_t *)ps = 7; *(uint32_t *)(ps + 4) = 1024;
        uint8_t pi[40]; memset(pi, 0, sizeof pi); *(int32_t *)pi = 33; *(uint32_t *)(pi + 20) = 512; *(uint32_t *)(pi + 24) = 1; *(uint64_t *)(pi + 32) = (uint64_t)(uintptr_t)ps;
        if (((PFN_GCreate)GVK("vkCreateDescriptorPool"))(dev, pi, NULL, &vt_dpool) != 0) { vt_dpool = 0; return 0; }
    }
    uint64_t set = 0;
    uint8_t dai[40]; memset(dai, 0, sizeof dai); *(int32_t *)dai = 34; *(uint64_t *)(dai + 16) = vt_dpool; *(uint32_t *)(dai + 24) = 1; *(uint64_t *)(dai + 32) = (uint64_t)(uintptr_t)&g_dsl;
    if (vt_nspare) set = vt_spare[--vt_nspare];   /* of an upload buffer that is gone (astc_trim_free_blocks) */
    else if (((VkResult (*)(void *, void *, uint64_t *))GVK("vkAllocateDescriptorSets"))(dev, dai, &set) != 0) return 0;
    uint8_t bi[24]; memset(bi, 0, sizeof bi); *(uint64_t *)bi = buf; *(uint64_t *)(bi + 16) = ~0ull;
    uint8_t w[2][64]; memset(w, 0, sizeof w);
    for (int k = 0; k < 2; k++) { *(int32_t *)w[k] = 35; *(uint64_t *)(w[k] + 16) = set; *(uint32_t *)(w[k] + 24) = (uint32_t)k; *(uint32_t *)(w[k] + 32) = 1;
                                  *(uint32_t *)(w[k] + 36) = 7; *(uint64_t *)(w[k] + 48) = (uint64_t)(uintptr_t)bi; }
    ((void (*)(void *, uint32_t, void *, uint32_t, void *))GVK("vkUpdateDescriptorSets"))(dev, 2, w, 0, NULL);
    uint64_t *v = malloc(8); if (!v) return 0; *v = set; hm_put(&m_vtset, buf, v);
    return set;
}
static int vt_copy_decode(uint64_t cmd, uint64_t src, uint32_t sl, uint64_t dst, uint32_t dl, const ConvImg *d, uint32_t n, const uint8_t *regs) {
    static int on = -1; if (on < 0) { const char *e = getenv("WZM_VT_DECODE"); on = !(e && !strcmp(e, "0")); }
    if (on && !atoi(rt_setting("graphics", "vt_decode", "1"))) return 0;   /* live switch (wzm_setting.flag): 0 = copies skipped as before the fix */
    void *dev = last_device; if (!on || !dev || !n || d->bc7) return 0;   /* BC7 images are never 4x4 tile caches */
    pthread_mutex_lock(&astc_mu);
    if (!g_init(dev)) { pthread_mutex_unlock(&astc_mu); return 0; }
    CmdState *s = cmd_state(cmd, 1);
    typedef void (*PFN_I2B)(uint64_t, uint64_t, uint32_t, uint64_t, uint32_t, const void *);
    typedef void (*PFN_B2I)(uint64_t, uint64_t, uint64_t, uint32_t, uint32_t, const void *);
    typedef void (*PFN_Bar)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, const void *, uint32_t, const void *, uint32_t, const void *);
    PFN_I2B i2b = (PFN_I2B)GVK("vkCmdCopyImageToBuffer"); PFN_B2I b2i = (PFN_B2I)GVK("vkCmdCopyBufferToImage"); PFN_Bar bar = (PFN_Bar)GVK("vkCmdPipelineBarrier");
    int done = 0, touched = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *r = regs + 68ull * i;
        uint32_t s_aspect = *(const uint32_t *)r, s_mip = *(const uint32_t *)(r + 4), s_layer = *(const uint32_t *)(r + 8), layers = *(const uint32_t *)(r + 12);
        int32_t sx = *(const int32_t *)(r + 16), sy = *(const int32_t *)(r + 20);
        uint32_t d_mip = *(const uint32_t *)(r + 32), d_layer = *(const uint32_t *)(r + 36);
        int32_t dx = *(const int32_t *)(r + 44), dy = *(const int32_t *)(r + 48);
        uint32_t bx = *(const uint32_t *)(r + 56), by = *(const uint32_t *)(r + 60);
        if (layers == 0xffffffffu) layers = 1;
        uint32_t mw = d->w >> d_mip ? d->w >> d_mip : 1, mh = d->h >> d_mip ? d->h >> d_mip : 1;
        {   /* each distinct tile cache once: what the game copies into it */
            static uint64_t seen[16]; static int ns; int k = 0; for (; k < ns; k++) if (seen[k] == dst) break;
            if (k == ns && ns < 16) { seen[ns++] = dst;
                fprintf(stderr, "[vt] tile cache %#llx: format %u (%dx%d blocks), %ux%u, %u mips, %u layers; first copy: %ux%u source texels at %d,%d mip %u -> %d,%d mip %u, %u layer(s), aspect %#x, source depth %u\n",
                        (unsigned long long)dst, d->orig, d->bw, d->bh, d->w, d->h, d->mips, d->layers, bx, by, sx, sy, s_mip, dx, dy, d_mip, layers, s_aspect, *(const uint32_t *)(r + 64)); fflush(stderr); } }
        if (!bx || !by || !layers || dx < 0 || dy < 0 || (uint32_t)dx >= mw || (uint32_t)dy >= mh) continue;
        uint32_t w = bx * (uint32_t)d->bw, h = by * (uint32_t)d->bh;
        if (w > mw - (uint32_t)dx) w = mw - (uint32_t)dx; if (h > mh - (uint32_t)dy) h = mh - (uint32_t)dy;
        uint64_t insz = (uint64_t)bx * by * 16 * layers, outsz = (((uint64_t)w * h * 4 * layers) + 15) & ~15ull, off = 0;
        Block *blk = cmd_alloc(s, insz + outsz, &off); if (!blk) { vt_stat_fail++; break; }
        uint64_t set = vt_set_for(dev, blk->buf); if (!set) { vt_stat_fail++; break; }
        /* the encoded blocks -> our buffer (the game's barrier before its copy already covers this transfer read) */
        uint8_t bic[56]; memset(bic, 0, sizeof bic);
        *(uint64_t *)bic = off; *(uint32_t *)(bic + 16) = s_aspect; *(uint32_t *)(bic + 20) = s_mip; *(uint32_t *)(bic + 24) = s_layer; *(uint32_t *)(bic + 28) = layers;
        *(int32_t *)(bic + 32) = sx; *(int32_t *)(bic + 36) = sy; *(int32_t *)(bic + 40) = *(const int32_t *)(r + 24);
        *(uint32_t *)(bic + 44) = bx; *(uint32_t *)(bic + 48) = by; *(uint32_t *)(bic + 52) = 1;
        i2b(cmd, src, sl, blk->buf, 1, bic);
        uint8_t mb[24]; memset(mb, 0, sizeof mb); *(int32_t *)mb = 46; *(uint32_t *)(mb + 16) = 0x1000; *(uint32_t *)(mb + 20) = 0x20;   /* TRANSFER_WRITE -> SHADER_READ */
        bar(cmd, 0x1000, 0x800, 0, 1, mb, 0, NULL, 0, NULL);
        ((void (*)(uint64_t, uint32_t, uint64_t))GVK("vkCmdBindPipeline"))(cmd, 1, g_pipe);
        ((void (*)(uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, const uint64_t *, uint32_t, const uint32_t *))GVK("vkCmdBindDescriptorSets"))(cmd, 1, g_playout, 0, 1, &set, 0, NULL);
        touched = 1;
        for (uint32_t l = 0; l < layers; l++) {
            uint32_t pcv[8] = { (uint32_t)((off + (uint64_t)l * bx * by * 16) / 4), (uint32_t)((off + insz + (uint64_t)l * w * h * 4) / 4), bx, bx, by, w, h,
                                (uint32_t)d->bw | ((uint32_t)d->bh << 4) | ((uint32_t)(astc_srgb(d->orig) ? 1 : 0) << 8) | (1u << 9) };
            ((void (*)(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, const void *))GVK("vkCmdPushConstants"))(cmd, g_playout, 0x20, 0, 32, pcv);
            ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t))GVK("vkCmdDispatch"))(cmd, (bx * by + 63) / 64, 1, 1);
        }
        memset(mb, 0, sizeof mb); *(int32_t *)mb = 46; *(uint32_t *)(mb + 16) = 0x40; *(uint32_t *)(mb + 20) = 0x800;   /* SHADER_WRITE -> TRANSFER_READ */
        bar(cmd, 0x800, 0x1000, 0, 1, mb, 0, NULL, 0, NULL);
        uint8_t bic2[56]; memset(bic2, 0, sizeof bic2);
        *(uint64_t *)bic2 = off + insz; *(uint32_t *)(bic2 + 16) = 1; *(uint32_t *)(bic2 + 20) = d_mip; *(uint32_t *)(bic2 + 24) = d_layer; *(uint32_t *)(bic2 + 28) = layers;
        *(int32_t *)(bic2 + 32) = dx; *(int32_t *)(bic2 + 36) = dy; *(uint32_t *)(bic2 + 44) = w; *(uint32_t *)(bic2 + 48) = h; *(uint32_t *)(bic2 + 52) = 1;
        b2i(cmd, blk->buf, dst, dl, 1, bic2);
        { static int chk = -1; if (chk < 0) chk = WZM_DEV && atoi(rt_setting("debug", "vt_check", "0"));
          if (chk) { if (s->nvt == s->capvt) { s->capvt = s->capvt ? s->capvt * 2 : 16; s->vt = realloc(s->vt, (size_t)s->capvt * sizeof *s->vt); }
                     struct VtChk *v = &s->vt[s->nvt++]; v->p = blk->ptr + off; v->n = bx * by * layers; v->fmt = d->orig; v->bw = d->bw; v->bh = d->bh; v->srgb = astc_srgb(d->orig);
                     v->out = layers == 1 ? blk->ptr + off + insz : NULL; v->bx = bx; v->by = by; v->w = w; v->h = h; } }
        vt_stat_regions++; done = 1;
    }
    pthread_mutex_unlock(&astc_mu);
    if (touched) trk_restore(cmd);
    static int said = 0; if (done && !said++) { fprintf(stderr, "[astc] GPU-encoded ASTC tiles copied into an emulated image: decoded on the GPU in the game's command buffer (virtual texture)\n"); fflush(stderr); }
    return done;
}
/* ---- custom menu background ([ui] menu_bg_*): the PC main menu shows the game's material loading_mp_generic_bg
 * full screen; its texture is swapped for a picture of the user's (ui/menu_bg.rgba: "WZMBGRA1", width, height, RGBA8).
 * The texture is found by a hash of its first ASTC blocks (FNV-1a over up to 4 KB of the region's source): [ui]
 * menu_bg_hash = comma separated hex hashes. Matching regions are not decoded: our picture, resampled to the region's
 * size, goes straight into the upload buffer the game's copy reads. [ui] menu_bg_probe=1 logs every large region's
 * hash ("[menubg] ..."), to find a texture's hash. --- */
static int mbg_gen = -1, mbg_probe, mbg_nh; static uint64_t mbg_hash[16];
static uint8_t *mbg_px; static uint32_t mbg_w, mbg_h; static int mbg_tried;
static void mbg_config(void) {
    extern int rt_settings_gen(void); int g = rt_settings_gen(); if (g == mbg_gen) return; mbg_gen = g;
    mbg_probe = atoi(rt_setting("ui", "menu_bg_probe", "0")) != 0;
    mbg_nh = 0; const char *s = rt_setting("ui", "menu_bg_hash", "");
    while (s && *s && mbg_nh < 16) { char *e; unsigned long long v = strtoull(s, &e, 16); if (e == s) break; if (v) mbg_hash[mbg_nh++] = v; s = e; while (*s == ',' || *s == ' ') s++; }
    if (mbg_nh && !mbg_px && !mbg_tried) {
        mbg_tried = 1; const char *fn = rt_setting("ui", "menu_bg_file", "ui/menu_bg.rgba");
        FILE *f = fopen(fn, "rb"); char hd[8]; uint32_t wh[2];
        if (f && fread(hd, 1, 8, f) == 8 && !memcmp(hd, "WZMBGRA1", 8) && fread(wh, 4, 2, f) == 2 && wh[0] && wh[1] && wh[0] <= 8192 && wh[1] <= 8192) {
            size_t n = (size_t)wh[0] * wh[1] * 4; mbg_px = malloc(n);
            if (mbg_px && fread(mbg_px, 1, n, f) == n) { mbg_w = wh[0]; mbg_h = wh[1]; } else { free(mbg_px); mbg_px = NULL; }
        }
        if (f) fclose(f);
        fprintf(stderr, "[menubg] picture %s: %s (%ux%u), %d hash(es)\n", fn, mbg_px ? "loaded" : "not loaded", mbg_w, mbg_h, mbg_nh); fflush(stderr);
    }
}
static uint32_t mbg_hw, mbg_hh;   /* size of the texture once it was found: only regions of that size are hashed */
static void menubg_apply(void) {   /* astc_mu held, rjobs[] filled */
    mbg_config(); if (!mbg_probe && !(mbg_nh && mbg_px)) return;
    /* (2026-12-07, stutter) the hash reads the game's mapped staging memory (uncached on most GPUs: ~1 ms per region)
     * with astc_mu held on the submitting thread. Done for every large region of every submit, also in matches, it was
     * the main cause of the 40-600 ms hitches while textures streamed in. Now: only in the menus, and once the
     * picture's texture was found, only for regions of its size. */
    if (!mbg_probe) { extern int rt_in_frontend(void); if (!rt_in_frontend()) return; }
    static int nlog;
    for (int r = 0; r < nrjobs; r++) {
        Job *j = &rjobs[r].j; if (j->w < 256 || j->h < 128) continue;
        if (!mbg_probe && mbg_hw && (j->w != mbg_hw || j->h != mbg_hh)) continue;
        uint64_t own = 0; const uint8_t *src = buf_host_ptr(j->src_buf, j->src_off, &own); if (!src) continue;
        if (own) { if (nown == capown) { capown = capown ? capown * 2 : 16; own_maps = realloc(own_maps, capown * sizeof *own_maps); } own_maps[nown].mem = own; own_maps[nown++].base = (uint8_t *)src - j->src_off - ((BufBind *)hm_get(&m_buf, j->src_buf))->off; }
        uint64_t sz = (uint64_t)j->bpr * j->rows_per_layer * 16; if (sz > 4096) sz = 4096;
        uint64_t hv = 1469598103934665603ull; for (uint64_t i = 0; i < sz; i++) { hv ^= src[i]; hv *= 1099511628211ull; }
        if (mbg_probe && nlog < 600) { nlog++; fprintf(stderr, "[menubg] region %ux%u blocks %dx%d layers %u hash %016llx\n", j->w, j->h, j->bw, j->bh, j->layers, (unsigned long long)hv); fflush(stderr); }
        int hit = 0; for (int k = 0; k < mbg_nh; k++) if (mbg_hash[k] == hv) hit = 1;
        if (!hit || !mbg_px || !j->dst) continue;
        mbg_hw = j->w; mbg_hh = j->h;
        for (uint32_t l = 0; l < j->layers; l++) {   /* bilinear resample of our picture into the region */
            uint8_t *d = j->dst + (uint64_t)l * j->w * j->h * 4;
            for (uint32_t y = 0; y < j->h; y++) {
                float fy = ((y + 0.5f) * mbg_h / j->h) - 0.5f; if (fy < 0) fy = 0; uint32_t y0 = (uint32_t)fy, y1 = y0 + 1 < mbg_h ? y0 + 1 : y0; float ty = fy - y0;
                for (uint32_t x = 0; x < j->w; x++) {
                    float fx = ((x + 0.5f) * mbg_w / j->w) - 0.5f; if (fx < 0) fx = 0; uint32_t x0 = (uint32_t)fx, x1 = x0 + 1 < mbg_w ? x0 + 1 : x0; float tx = fx - x0;
                    const uint8_t *a = mbg_px + ((size_t)y0 * mbg_w + x0) * 4, *b = mbg_px + ((size_t)y0 * mbg_w + x1) * 4, *c2 = mbg_px + ((size_t)y1 * mbg_w + x0) * 4, *e = mbg_px + ((size_t)y1 * mbg_w + x1) * 4;
                    for (int ch = 0; ch < 4; ch++) d[((size_t)y * j->w + x) * 4 + ch] = (uint8_t)((a[ch] * (1 - tx) + b[ch] * tx) * (1 - ty) + (c2[ch] * (1 - tx) + e[ch] * tx) * ty + 0.5f);
                }
            }
        }
        if (j->bc7) for (uint32_t l = 0; l < j->layers; l++) rt_bc7_encode(j->dst + (uint64_t)l * j->w * j->h * 4, j->w, j->h, j->enc + l * bc7_layer(j));
        static int nrep; if (nrep++ < 20) { fprintf(stderr, "[menubg] texture %016llx (%ux%u) replaced by the menu picture\n", (unsigned long long)hv, j->w, j->h); fflush(stderr); }
        rjobs[r] = rjobs[--nrjobs]; r--;
    }
}
static void decode_flush(uint64_t queue) {   /* astc_mu held: decode everything queued (GPU, else CPU threads) */
    menubg_apply();
    if (!nrjobs) { for (int i = 0; i < nown; i++) ((void (*)(void *, uint64_t))get_export("vkUnmapMemory"))(last_device, own_maps[i].mem); nown = 0; return; }
    struct timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a);
    int nr = nrjobs, on_gpu = gpu_decode(queue);
    if (!on_gpu) { split_tasks(); decode_all(); ntasks = 0; }
    for (int i = 0; i < nown; i++) ((void (*)(void *, uint64_t))get_export("vkUnmapMemory"))(last_device, own_maps[i].mem);
    nrjobs = 0; nown = 0;
    clock_gettime(CLOCK_MONOTONIC, &b);
    long long us = (b.tv_sec - a.tv_sec) * 1000000ll + (b.tv_nsec - a.tv_nsec) / 1000;
    astc_stat_us += us; if (on_gpu) astc_stat_gpu++;
    __atomic_add_fetch(&rt_hc_astc_us, us, __ATOMIC_RELAXED);
    /* a submit held back long enough to be felt as a hitch (stutter / late textures): log it */
    static int nlog = 0; if (us >= 8000 && nlog < 300) { nlog++; fprintf(stderr, "[astc] a queue submit waited %lld ms %s %d regions\n", us / 1000, on_gpu ? "preparing the GPU decode of" : "decoding", nr); }
}
static int dbg_submit_wait(void) {   /* test switch, live: [debug] submit_wait=1 lets the GPU finish each submit before the CPU goes on */
    if (!WZM_DEV) return 0;
    static int on = 0, gen = -1; extern int rt_settings_gen(void); extern const char *rt_setting(const char *, const char *, const char *);
    int g = rt_settings_gen();
    if (g != gen) { int was = on; gen = g; const char *e = getenv("WZM_SUBMIT_WAIT"); on = e ? atoi(e) != 0 : atoi(rt_setting("debug", "submit_wait", "0")) != 0;
                    if (on != was) { fprintf(stderr, "[vk] debug: waiting for the GPU after every submit: %s\n", on ? "on" : "off"); fflush(stderr); } }
    return on;
}
static void h_queue_submit(Ctx *c) {   /* (queue, submitCount, pSubmits: VkSubmitInfo 72 bytes, cmd count 40, pCmds 48, fence) */
    if (m_img.used) {
        pthread_mutex_lock(&astc_mu);
        for (uint32_t i = 0; i < (uint32_t)A(1); i++) {
            uint64_t si = A(2) + 72ull * i; uint32_t nc = ld32(si + 40); uint64_t pc = ld64(si + 48);
            for (uint32_t k = 0; k < nc; k++) decode_for(ld64(pc + 8ull * k));
        }
        decode_flush(A(0));
        pthread_mutex_unlock(&astc_mu);
    }
    { uint64_t q = A(0); uint32_t ns = (uint32_t)A(1); uint64_t subs = A(2); int uc = upchk_on();
      if (uc) for (uint32_t i = 0; i < ns; i++) { uint64_t si = subs + 72ull * i; uint32_t nc = ld32(si + 40); uint64_t pc = ld64(si + 48); for (uint32_t k = 0; k < nc; k++) upchk_submit(ld64(pc + 8ull * k), 0); }
      uint8_t cp[72]; uint64_t ws[16]; uint32_t st[16];
      RET(((VkResult (*)(uint64_t, uint32_t, const void *, uint64_t))ENT()->host)(q, ns, img_submit(ns, subs, cp, ws, st), A(3)));
      /* Work sent to the second queue family (family 1) is not ordered against the main queue by the game. Let it
       * finish before the submitting thread goes on. [graphics] queue_order=0 turns this off. */
      int side = 0;
      { static int qo = -1; static long long nmain, nside; if (qo < 0) qo = atoi(rt_setting("graphics", "queue_order", "1"));
        pthread_mutex_lock(&astc_mu); uintptr_t fam = (uintptr_t)hm_get(&m_queue_family, q); pthread_mutex_unlock(&astc_mu);
        if (fam > 1) { side = qo; long long n = __atomic_add_fetch(&nside, 1, __ATOMIC_RELAXED); if (n <= 5 || n % 500 == 0) { fprintf(stderr, "[vk] submit on queue family %u (#%lld; main-queue submits so far %lld)\n", (unsigned)(fam - 1), n, nmain); fflush(stderr); } }
        else __atomic_add_fetch(&nmain, 1, __ATOMIC_RELAXED); }
      __atomic_add_fetch(&rt_hc_submits, 1, __ATOMIC_RELAXED);
      if (dbg_submit_wait() || uc || side || load_sync_now()) wait_idle_timed(q);
      if (uc) for (uint32_t i = 0; i < ns; i++) { uint64_t si = subs + 72ull * i; uint32_t nc = ld32(si + 40); uint64_t pc = ld64(si + 48); for (uint32_t k = 0; k < nc; k++) upchk_submit(ld64(pc + 8ull * k), 1); } }
}
static void h_queue_submit2(Ctx *c) {   /* (queue, count, VkSubmitInfo2 (64 bytes): cmd info count 32, pCmdInfos 40 (32 bytes, cmd at 16), fence) */
    if (m_img.used) {
        pthread_mutex_lock(&astc_mu);
        for (uint32_t i = 0; i < (uint32_t)A(1); i++) {
            uint64_t si = A(2) + 64ull * i; uint32_t nc = ld32(si + 32); uint64_t pc = ld64(si + 40);
            for (uint32_t k = 0; k < nc; k++) decode_for(ld64(pc + 32ull * k + 16));
        }
        decode_flush(A(0));
        pthread_mutex_unlock(&astc_mu);
    }
    { uint64_t q = A(0);
      RET(((VkResult (*)(uint64_t, uint32_t, void *, uint64_t))ENT()->host)(q, (uint32_t)A(1), P(2), A(3)));
      __atomic_add_fetch(&rt_hc_submits, 1, __ATOMIC_RELAXED);
      if (dbg_submit_wait() || load_sync_now()) wait_idle_timed(q); }
}
void rt_astc_report(char *b, size_t n) {
    pthread_mutex_lock(&astc_mu);
    snprintf(b, n, "%lld images emulated (%lld as BC7), %lld regions decoded (%lld MB RGBA, %lld ms at submit, %lld GPU batches), %lld failed on the CPU; game placement: %lld of %lld binds would overlap",
             astc_stat_images, astc_stat_bc7, astc_stat_regions, astc_stat_bytes >> 20, astc_stat_us / 1000, astc_stat_gpu, astc_stat_fail, conv_overlaps, conv_binds);
    pthread_mutex_unlock(&astc_mu);
}
static void h_get_swapchain_images(Ctx *c); static void h_destroy_swapchain(Ctx *c); static void h_get_device_queue(Ctx *c);
static void h_get_device_queue2(Ctx *c); static void h_queue_present(Ctx *c); static void h_acquire(Ctx *c); static void h_destroy_semaphore(Ctx *c);
static void h_create_pipeline_cache(Ctx *c); static void h_destroy_pipeline_cache(Ctx *c); static void h_create_pipelines(Ctx *c);
#ifdef __APPLE__
static void h_pipeline_cache_data(Ctx *c); static void h_destroy_pipeline(Ctx *c); static void h_destroy_pso_input(Ctx *c);
#endif
/* ======================= invariant vertex positions =======================
 * The game draws characters in passes that must land on exactly the same depth (a depth-only pass, then material and
 * overlay passes testing EQUAL / LESS_OR_EQUAL against it). Each pass has its own vertex shader; phone compilers happen
 * to compute gl_Position bit-identically in all of them, desktop compilers need not (fused multiply-adds, reordering),
 * so later passes failed the depth test in blotches: black / beige patches on operator skin, hair and gear that moved
 * with the model. Decorating gl_Position Invariant in every vertex shader makes the compiler compute it the same way
 * wherever the expression is the same (DXVK does the same for D3D games). WZM_INVARIANT_POSITION=0 turns it off. */
static uint32_t *spv_position_invariant(const uint32_t *code, size_t words, size_t *outwords) {
    if (words < 5 || code[0] != 0x07230203u) return NULL;
    int vertex = 0;
    for (size_t i = 5; i < words;) {
        uint32_t n = code[i] >> 16, op = code[i] & 0xffff; if (!n || i + n > words) return NULL;
        if (op == 15 && n >= 2 && code[i + 1] == 0) vertex = 1;   /* OpEntryPoint Vertex */
        i += n;
    }
    if (!vertex) return NULL;
    size_t cap = words + 64, o = 0; uint32_t *out = malloc(cap * 4); if (!out) return NULL;
    memcpy(out, code, 5 * 4); o = 5;
    int added = 0;
    for (size_t i = 5; i < words;) {
        uint32_t n = code[i] >> 16, op = code[i] & 0xffff;
        if (o + n + 4 > cap) { cap = cap * 2 + n + 8; uint32_t *nb = realloc(out, cap * 4); if (!nb) { free(out); return NULL; } out = nb; }
        memcpy(out + o, code + i, n * 4); o += n;
        if (op == 71 && n == 4 && code[i + 2] == 11 && code[i + 3] == 0) {            /* OpDecorate %v BuiltIn Position */
            int have = 0;
            for (size_t j = 5; j < words;) { uint32_t n2 = code[j] >> 16, op2 = code[j] & 0xffff; if (!n2) break;
                if (op2 == 71 && n2 >= 3 && code[j + 1] == code[i + 1] && code[j + 2] == 18) have = 1; j += n2; }
            if (!have) { out[o++] = (3u << 16) | 71; out[o++] = code[i + 1]; out[o++] = 18; added++; }   /* OpDecorate %v Invariant */
        } else if (op == 72 && n == 5 && code[i + 3] == 11 && code[i + 4] == 0) {     /* OpMemberDecorate %s m BuiltIn Position */
            int have = 0;
            for (size_t j = 5; j < words;) { uint32_t n2 = code[j] >> 16, op2 = code[j] & 0xffff; if (!n2) break;
                if (op2 == 72 && n2 >= 4 && code[j + 1] == code[i + 1] && code[j + 2] == code[i + 2] && code[j + 3] == 18) have = 1; j += n2; }
            if (!have) { out[o++] = (4u << 16) | 72; out[o++] = code[i + 1]; out[o++] = code[i + 2]; out[o++] = 18; added++; }   /* OpMemberDecorate %s m Invariant */
        }
        i += n;
    }
    if (!added) { free(out); return NULL; }
    *outwords = o; return out;
}
static long long spv_modules, spv_patched;
/* SPIR-V capabilities the game's shader modules declare (diagnostics, wzm_dynstate.flag): a capability the device
 * was not created with (16-bit shader inputs/outputs, ...) makes those shaders undefined on this GPU. */
static struct { uint32_t cap; long long n; } spv_caps[48]; static int spv_ncaps;
static void spv_cap_tally(const uint32_t *w, size_t n) {
    if (!w || n < 5 || w[0] != 0x07230203u) return;
    for (size_t i = 5; i < n; ) {
        uint32_t op = w[i] & 0xffff, wc = w[i] >> 16; if (!wc || i + wc > n) break;
        if (op != 17) { if (op != 3 && op != 4 && op != 10 && op != 11) break; i += wc; continue; }   /* capabilities come first */
        uint32_t cap = w[i + 1]; int j = 0;
        pthread_mutex_lock(&vk_mu);
        while (j < spv_ncaps && spv_caps[j].cap != cap) j++;
        if (j == spv_ncaps && j < 48) { spv_caps[j].cap = cap; spv_ncaps++; }
        if (j < 48) spv_caps[j].n++;
        pthread_mutex_unlock(&vk_mu);
        i += wc;
    }
}
/* Depth-compare sampling of a colour texture. The game's deferred shadow pass (a compute shader) copies its D16 shadow
 * maps into an R16_UNORM array and samples that with OpImageSampleDrefExplicitLod and a comparison sampler. Comparing
 * against a texture without a depth format is undefined in Vulkan: phone GPUs compare the red channel, desktop AMD
 * returns something else, and the per-pixel shadow masks come out wrong in patches (black blotches on operators).
 * In compute shaders every such instruction is replaced by an ordinary sample of the texture, the comparison done in
 * the shader with the sampler's compare op, and a 1.0 / 0.0 result. [graphics] shadow_compare_fix=0 (WZM_SHADOW_COMPARE_FIX=0) off. */
static volatile int dref_op = 6;          /* compare op of the game's comparison samplers (GREATER_OR_EQUAL: reversed Z) */
static long long dref_mods, dref_ops;
static uint32_t *spv_dref_manual(const uint32_t *w, size_t n, size_t *on) {
    static int enabled = -1;
    if (enabled < 0) { extern int rt_setting_int(const char *, const char *, int); const char *e = getenv("WZM_SHADOW_COMPARE_FIX"); enabled = e ? atoi(e) != 0 : rt_setting_int("graphics", "shadow_compare_fix", 0) != 0; }
    if (!enabled || !w || n < 5 || w[0] != 0x07230203u) return NULL;
    int compute = 0, ndref = 0, nft = 0, nrt = 0; uint32_t f32 = 0, v4 = 0, tbool = 0; size_t first_fn = 0;
    uint32_t ft_id[8], ft_w[8], rt[4];
    for (size_t i = 5; i < n; ) {
        uint32_t op = w[i] & 0xffff, wc = w[i] >> 16; if (!wc || i + wc > n) return NULL;
        if (op == 15 && w[i + 1] == 5) compute = 1;                                        /* OpEntryPoint GLCompute */
        else if (op == 22) { if (nft < 8) { ft_id[nft] = w[i + 1]; ft_w[nft++] = w[i + 2]; } if (w[i + 2] == 32) f32 = w[i + 1]; }
        else if (op == 23 && f32 && w[i + 2] == f32 && w[i + 3] == 4) v4 = w[i + 1];        /* OpTypeVector float 4 */
        else if (op == 20) tbool = w[i + 1];
        else if (op == 54 && !first_fn) first_fn = i;
        else if (op == 90 && wc >= 7) { ndref++; int k = 0; while (k < nrt && rt[k] != w[i + 1]) k++; if (k == nrt) { if (nrt == 4) return NULL; rt[nrt++] = w[i + 1]; } }
        i += wc;
    }
    if (!compute || !ndref || !f32 || !first_fn) return NULL;
    uint32_t *o = malloc((n + 40 + (size_t)ndref * 24) * 4), bound = w[3]; size_t m = 0;
    memcpy(o, w, first_fn * 4); m = first_fn;
    if (!v4) { v4 = bound++; o[m++] = 4u << 16 | 23; o[m++] = v4; o[m++] = f32; o[m++] = 4; }
    if (!tbool) { tbool = bound++; o[m++] = 2u << 16 | 20; o[m++] = tbool; }
    uint32_t one[4], zero[4];
    for (int k = 0; k < nrt; k++) {
        uint32_t width = 32; for (int j = 0; j < nft; j++) if (ft_id[j] == rt[k]) width = ft_w[j];
        if (width != 32 && width != 16) { free(o); return NULL; }
        one[k] = bound++; o[m++] = 4u << 16 | 43; o[m++] = rt[k]; o[m++] = one[k]; o[m++] = width == 16 ? 0x3C00u : 0x3F800000u;
        zero[k] = bound++; o[m++] = 4u << 16 | 43; o[m++] = rt[k]; o[m++] = zero[k]; o[m++] = 0;
    }
    /* The receiver depth gets [graphics] shadow_compare_bias 16-bit depth steps (default 1) towards "lit": the stored
     * 16-bit occluder depth of the same surface can be up to one step off (rounding to nearest instead of down). */
    float steps; { extern const char *rt_setting(const char *, const char *, const char *); const char *e = getenv("WZM_SHADOW_COMPARE_BIAS"); steps = (float)atof(e ? e : rt_setting("graphics", "shadow_compare_bias", "1")); }
    int towards_greater = dref_op == 4 || dref_op == 6;                  /* lit when Dref > / >= texel */
    float epsf = (towards_greater ? steps : -steps) / 65535.0f; uint32_t epsw; memcpy(&epsw, &epsf, 4);
    uint32_t eps = bound++; o[m++] = 4u << 16 | 43; o[m++] = f32; o[m++] = eps; o[m++] = epsw;
    static const uint32_t cmp[8] = { 190, 184, 180, 188, 186, 182, 190, 190 };   /* FOrd LessThan/Equal/LessThanEqual/GreaterThan/NotEqual/GreaterThanEqual */
    uint32_t cop = cmp[dref_op & 7];
    for (size_t i = first_fn; i < n; ) {
        uint32_t op = w[i] & 0xffff, wc = w[i] >> 16;
        if (op == 90 && wc >= 7) {                                    /* OpImageSampleDrefExplicitLod */
            uint32_t rtype = w[i + 1], rid = w[i + 2], simg = w[i + 3], coord = w[i + 4], dref = w[i + 5], k = wc - 6;
            int ti = 0; while (rt[ti] != rtype) ti++;
            uint32_t A = bound++, B = bound++, C = bound++, D = bound++;
            o[m++] = (5 + k) << 16 | 88; o[m++] = v4; o[m++] = A; o[m++] = simg; o[m++] = coord; memcpy(o + m, w + i + 6, k * 4); m += k;   /* OpImageSampleExplicitLod */
            o[m++] = 5u << 16 | 81; o[m++] = f32; o[m++] = B; o[m++] = A; o[m++] = 0;                                                      /* OpCompositeExtract .x */
            o[m++] = 5u << 16 | 129; o[m++] = f32; o[m++] = D; o[m++] = dref; o[m++] = eps;                                                /* OpFAdd: biased Dref */
            o[m++] = 5u << 16 | cop; o[m++] = tbool; o[m++] = C; o[m++] = D; o[m++] = B;                                                   /* Dref OP texel */
            o[m++] = 6u << 16 | 169; o[m++] = rtype; o[m++] = rid; o[m++] = C; o[m++] = one[ti]; o[m++] = zero[ti];                        /* OpSelect */
        } else { memcpy(o + m, w + i, wc * 4); m += wc; }
        i += wc;
    }
    o[3] = bound; *on = m;
    __atomic_add_fetch(&dref_mods, 1, __ATOMIC_RELAXED); __atomic_add_fetch(&dref_ops, ndref, __ATOMIC_RELAXED);
    return o;
}
/* Float -> unsigned conversion in compute shaders. The skinning compute shader re-packs each vertex's tangent frame as
 * a "smallest three" quaternion and derives the index of the dropped component as ConvertFToU(select(...) * 0.5), i.e.
 * it relies on 0.5 / 1.5 / 2.5 truncating to 0 / 1 / 2 as SPIR-V requires. If the driver rounds instead, the index is
 * wrong for the vertices whose largest component is negative and their normals point elsewhere: patches of black or
 * oddly lit surface on skinned models. Every OpConvertFToU in a compute shader therefore gets floor() applied to its
 * operand first (identical for the non-negative values the conversion is defined for).
 * [graphics] ftou_floor=0 / WZM_FTOU_FLOOR=0 turns it off. Not combined with shadow_compare_fix in one module. */
static long long ftou_mods, ftou_ops;
static uint32_t *spv_ftou_floor(const uint32_t *w, size_t n, size_t *on) {
    static int enabled = -1;
    if (enabled < 0) { extern int rt_setting_int(const char *, const char *, int); const char *e = getenv("WZM_FTOU_FLOOR"); enabled = e ? atoi(e) != 0 : rt_setting_int("graphics", "ftou_floor", 0) != 0; }
    if (!enabled || !w || n < 5 || w[0] != 0x07230203u || w[3] > 200000) return NULL;
    int compute = 0, nconv = 0; uint32_t glsl = 0, bound0 = w[3]; size_t first_fn = 0;
    uint32_t *tyof = calloc(bound0 + 1, 4);                 /* result id -> type id (value instructions inside functions) */
    for (size_t i = 5; i < n; ) {
        uint32_t op = w[i] & 0xffff, wc = w[i] >> 16; if (!wc || i + wc > n) { free(tyof); return NULL; }
        if (op == 15 && w[i + 1] == 5) compute = 1;
        else if (op == 11 && wc >= 5 && !memcmp(w + i + 2, "GLSL.std.450", 12)) glsl = w[i + 1];
        else if (op == 54 && !first_fn) first_fn = i;
        if (first_fn && wc >= 3 && (op == 12 || op == 57 || op == 61 || (op >= 77 && op <= 84) || (op >= 109 && op <= 152) || op == 169 || (op >= 194 && op <= 205) || op == 245) && w[i + 2] <= bound0) tyof[w[i + 2]] = w[i + 1];
        if (op == 55 && wc >= 3 && w[i + 2] <= bound0) tyof[w[i + 2]] = w[i + 1];      /* OpFunctionParameter */
        if (op == 109 && wc == 4) nconv++;
        i += wc;
    }
    if (!compute || !nconv || !glsl || !first_fn) { free(tyof); return NULL; }
    uint32_t *o = malloc((n + (size_t)nconv * 6) * 4), bound = bound0; size_t m = 5; int done = 0;
    memcpy(o, w, 5 * 4);
    for (size_t i = 5; i < n; ) {
        uint32_t op = w[i] & 0xffff, wc = w[i] >> 16;
        uint32_t x = op == 109 && wc == 4 ? w[i + 3] : 0, xt = x && x <= bound0 ? tyof[x] : 0;
        if (xt) {
            uint32_t F = bound++;
            o[m++] = 6u << 16 | 12; o[m++] = xt; o[m++] = F; o[m++] = glsl; o[m++] = 8; o[m++] = x;      /* OpExtInst Floor */
            o[m++] = w[i]; o[m++] = w[i + 1]; o[m++] = w[i + 2]; o[m++] = F; done++;
        } else { memcpy(o + m, w + i, wc * 4); m += wc; }
        i += wc;
    }
    free(tyof);
    if (!done) { free(o); return NULL; }
    o[3] = bound; *on = m;
    __atomic_add_fetch(&ftou_mods, 1, __ATOMIC_RELAXED); __atomic_add_fetch(&ftou_ops, done, __ATOMIC_RELAXED);
    return o;
}
/* Subgroup ("wave") properties. Some compute shaders exist in a "_waveops64" form that is only correct when one
 * 8x8 work group is exactly one 64-lane subgroup running in lock step (true on the phone's GPU). On the desktop
 * driver that form of vis_buffer_prepass marks wrong triangles as visible: holes and hard-edged patches on
 * operators. [graphics] subgroup_size (WZM_SUBGROUP_SIZE): 0 = report what the driver says, 1 = report "no
 * subgroup operations" so the game picks its plain form, N = report subgroup size N. */
static int subgroup_override(void) {
    static int ov = -2;
    if (ov == -2) { extern const char *rt_setting(const char *, const char *, const char *); const char *e = getenv("WZM_SUBGROUP_SIZE"); ov = e ? atoi(e) : atoi(rt_setting("graphics", "subgroup_size", "1")); }
    return ov;
}
#ifdef __APPLE__
/* Apple Silicon Metal Tier 2 Argument Buffers support 500,000+ sampled images and buffers, matching
 * MoltenVK's VkPhysicalDeviceDescriptorIndexingProperties (maxDescriptorSetUpdateAfterBindSampledImages = 1,000,000).
 * However MoltenVK's legacy VkPhysicalDeviceLimits reports conservative pre-argument-buffer caps
 * (maxDescriptorSetSampledImages = 1280), which makes the game disable its bindless descriptor set layout
 * while still binding shaders compiled for the bindless layout (missing bindings -> SPIRV-Cross argument buffer
 * errors, misaligned descriptor slots, dark/broken UI, and VK_ERROR_DEVICE_LOST). Expose Tier 2 caps when
 * Metal Argument Buffers are active (WZM_MVK_LIMITS=0 disables). */
static void mvk_patch_phys_limits(uint8_t *props) {
    if (!props) return;
    static int on = -1;
    if (on < 0) { const char *e = getenv("WZM_MVK_LIMITS"); on = (e && !strcmp(e, "0")) ? 0 : 1; }
    if (!on) return;
    /* Offsets in VkPhysicalDeviceProperties (limits starts at +292):
     * +372 maxPerStageDescriptorStorageBuffers, +376 maxPerStageDescriptorSampledImages,
     * +380 maxPerStageDescriptorStorageImages,  +388 maxPerStageResources,
     * +404 maxDescriptorSetStorageBuffers,      +412 maxDescriptorSetSampledImages,
     * +416 maxDescriptorSetStorageImages */
    static const size_t offs[] = { 372, 376, 380, 388, 404, 412, 416 };
    const uint32_t min_lim = 500000u;
    int raised = 0;
    uint32_t old_si = *(uint32_t *)(props + 412);
    for (size_t i = 0; i < sizeof(offs) / sizeof(offs[0]); i++) {
        uint32_t *p = (uint32_t *)(props + offs[i]);
        if (*p < min_lim) { *p = min_lim; raised = 1; }
    }
    static int logged = 0;
    if (raised && !logged) {
        logged = 1;
        fprintf(stderr, "[vk] Apple Silicon Metal Argument Buffers: raised legacy descriptor limits (maxDescriptorSetSampledImages %u -> %u)\n",
                old_si, *(uint32_t *)(props + 412));
        fflush(stderr);
    }
}
static void h_get_phys_props(Ctx *c) {   /* (physicalDevice, VkPhysicalDeviceProperties*) */
    ((void (*)(void *, void *))ENT()->host)(P(0), P(1));
    mvk_patch_phys_limits((uint8_t *)P(1));
}
/* macOS CAMetalLayer only exposes BGRA8_UNORM (44) / BGRA8_SRGB (50), whereas Android surfaces expose
 * RGBA8_UNORM (37) / RGBA8_SRGB (43). Advertise RGBA8 formats ahead of BGRA8 so the game renders in its
 * native RGBA8 channel order, and h_create_swapchain hardware-blits RGBA8 -> BGRA8 at present. */
static void h_get_surface_formats(Ctx *c) {   /* (physicalDevice, surface, pCount, pSurfaceFormats) */
    typedef VkResult (*Fn)(void *, uint64_t, uint32_t *, void *);
    Fn host = (Fn)ENT()->host;
    uint32_t *pcnt = (uint32_t *)P(2);
    uint32_t *out = (uint32_t *)P(3);
    if (!pcnt) { RET(host(P(0), A(1), pcnt, out)); return; }
    uint32_t hn = 0;
    VkResult r = host(P(0), A(1), &hn, NULL);
    if (r < 0) { RET(r); return; }
    uint32_t *hf = (uint32_t *)calloc(hn ? hn : 1, 8);
    if (!hf) { RET(host(P(0), A(1), pcnt, out)); return; }
    if (hn) r = host(P(0), A(1), &hn, hf);
    if (r < 0) { free(hf); RET(r); return; }
    int has37 = 0, has44 = 0, has43 = 0, has50 = 0;
    for (uint32_t i = 0; i < hn; i++) {
        if (hf[2 * i + 1] != 0) continue;
        if (hf[2 * i] == 37) has37 = 1;
        else if (hf[2 * i] == 44) has44 = 1;
        else if (hf[2 * i] == 43) has43 = 1;
        else if (hf[2 * i] == 50) has50 = 1;
    }
    uint32_t extra_f[2]; uint32_t nextra = 0;
    if (has44 && !has37) extra_f[nextra++] = 37;
    if (has50 && !has43) extra_f[nextra++] = 43;
    uint32_t total = hn + nextra;
    if (!out) { *pcnt = total; free(hf); RET(0); return; }
    uint32_t cap = *pcnt, written = 0;
    for (uint32_t i = 0; i < nextra && written < cap; i++, written++) {
        out[2 * written] = extra_f[i]; out[2 * written + 1] = 0;
    }
    for (uint32_t i = 0; i < hn && written < cap; i++, written++) {
        out[2 * written] = hf[2 * i]; out[2 * written + 1] = hf[2 * i + 1];
    }
    *pcnt = written;
    free(hf);
    RET(written < total ? 5 /* VK_INCOMPLETE */ : 0);
}
#endif
static void h_get_phys_props2(Ctx *c) {   /* (physicalDevice, VkPhysicalDeviceProperties2*) */
    ((void (*)(void *, void *))ENT()->host)(P(0), P(1));
#ifdef __APPLE__
    if (P(1)) mvk_patch_phys_limits((uint8_t *)P(1) + 16);
#endif
    int ov = subgroup_override(); static int logged = 0;
    for (uint8_t *s = (uint8_t *)P(1); s; s = *(uint8_t **)(s + 8)) {
        int32_t st = *(int32_t *)s; uint32_t *q = NULL, *z = NULL;
        if (st == 1000094000) q = (uint32_t *)(s + 16); else if (st == 50) q = (uint32_t *)(s + 0x50);
        if (st == 1000225000 || st == 53) z = (uint32_t *)(s + 16);
        if (q) { if (logged < 6) { logged++; fprintf(stderr, "[vk] subgroup properties (structure %d): size %u, stages 0x%x, operations 0x%x, quad-all-stages %u; override %d\n", st, q[0], q[1], q[2], q[3], ov); fflush(stderr); }
                 if (ov > 0) { q[0] = (uint32_t)ov; if (ov == 1) { q[1] = 0; q[2] = 0; q[3] = 0; } } }
        if (z) { if (logged < 6) { logged++; fprintf(stderr, "[vk] subgroup size control (structure %d): min %u, max %u, max work-group subgroups %u, required-size stages 0x%x; override %d\n", st, z[0], z[1], z[2], z[3], ov); fflush(stderr); }
                 if (ov > 0) { z[0] = z[1] = (uint32_t)ov; if (ov == 1) z[3] = 0; } }
    }
}
static void spv_log_wave_entry(const uint32_t *w, size_t n) {   /* name the shaders that come in a wave-ops form */
    static int shown = 0;
    for (size_t i = 5; i < n; ) { uint32_t op = w[i] & 0xffff, wc = w[i] >> 16; if (!wc) break;
        if (op == 15 && wc > 3) { const char *nm = (const char *)(w + i + 3);
            if (strstr(nm, "waveops") && shown < 80) { shown++; fprintf(stderr, "[vk] wave-ops shader: %s\n", nm); fflush(stderr); } }
        if (op == 54) break;   /* OpFunction: entry points come before */
        i += wc; }
}
/* ======================= full-precision vertex shaders =======================
 * The game's shaders mark most math RelaxedPrecision (GLSL mediump). Phone GPUs run vertex shaders at 32-bit anyway;
 * a desktop driver may really compute them at 16 bit. World geometry is placed with large coordinates, so 16-bit
 * vertex math snaps the vertices to a coarse grid: walls and roofs come out crumpled and spiky ("low-poly" maps).
 * The RelaxedPrecision decorations are removed from every vertex shader. [graphics] vertex_highp / WZM_VERTEX_HIGHP=0 off. */
static long long vhp_mods, vhp_decos, vhp_f16;
#if WZM_OLDMAPS
/* Bindless index clamp (default on; WZM_CLAMP_BINDLESS=0 turns it off): every index into the game's bindless image array
 * (Binding 294, 208,896 entries) becomes umin(index & 0x3ffff, 208895). Maps converted from 2.11.3 (Catedral, Shoot House)
 * have material texture entries whose index points past the array; the GPU then read a descriptor outside the pool and
 * faulted (VK_ERROR_DEVICE_LOST, page fault in the driver's descriptor range). Stock maps never index past it, so for
 * them this changes nothing. */
static long long clamp_mods;
static uint32_t *spv_clamp_bindless(const uint32_t *code, size_t words, size_t *outwords) {
    if (words < 5 || code[0] != 0x07230203u) return NULL;
    uint32_t var = 0, tuint = 0, glsl = 0, bound = code[3]; size_t first_fn = 0, after_deco = 0; int nac = 0;
    for (size_t i = 5; i < words;) { uint32_t n = code[i] >> 16, op = code[i] & 0xffff; if (!n || i + n > words) return NULL;
        if (op == 71 && n >= 4 && code[i + 2] == 33 && code[i + 3] == 294) var = code[i + 1];
        if (op == 71 || op == 72) after_deco = i + n;
        if (op == 21 && n == 4 && code[i + 2] == 32 && code[i + 3] == 0 && !tuint) tuint = code[i + 1];
        if (op == 11 && n >= 3 && !strcmp((const char *)&code[i + 2], "GLSL.std.450")) glsl = code[i + 1];
        if (op == 54 && !first_fn) first_fn = i;
        i += n; }
    if (!var || !tuint || !glsl || !first_fn || !after_deco) return NULL;
    for (size_t i = 5; i < words;) { uint32_t n = code[i] >> 16, op = code[i] & 0xffff; if ((op == 65 || op == 66) && n >= 5 && code[i + 3] == var) nac++; i += n; }
    if (!nac) return NULL;
    size_t cap = words + 16 + (size_t)nac * 20, o = 0; uint32_t *out = malloc(cap * 4); if (!out) return NULL;
    uint32_t c_mask = bound++, c_max = bound++;
    uint32_t *ids = malloc(sizeof(uint32_t) * 2 * nac); int k = 0; for (int j = 0; j < nac; j++) { ids[2 * j] = bound++; ids[2 * j + 1] = bound++; }
    memcpy(out, code, 5 * 4); o = 5;
    for (size_t i = 5; i < words;) { uint32_t n = code[i] >> 16, op = code[i] & 0xffff;
        if (i == after_deco) for (int j = 0; j < nac; j++) { out[o++] = (3u << 16) | 71; out[o++] = ids[2 * j]; out[o++] = 5300; out[o++] = (3u << 16) | 71; out[o++] = ids[2 * j + 1]; out[o++] = 5300; }
        if (i == first_fn) { out[o++] = (4u << 16) | 43; out[o++] = tuint; out[o++] = c_mask; out[o++] = 0x3ffff; out[o++] = (4u << 16) | 43; out[o++] = tuint; out[o++] = c_max; out[o++] = 208895; }
        if ((op == 65 || op == 66) && n >= 5 && code[i + 3] == var) {
            uint32_t t1 = ids[2 * k], t2 = ids[2 * k + 1]; k++;
            out[o++] = (5u << 16) | 199; out[o++] = tuint; out[o++] = t1; out[o++] = code[i + 4]; out[o++] = c_mask;            /* OpBitwiseAnd */
            out[o++] = (7u << 16) | 12; out[o++] = tuint; out[o++] = t2; out[o++] = glsl; out[o++] = 38; out[o++] = t1; out[o++] = c_max;   /* UMin */
            memcpy(out + o, code + i, n * 4); out[o + 4] = t2; o += n; i += n; continue; }
        memcpy(out + o, code + i, n * 4); o += n; i += n; }
    if (after_deco == words) { free(out); free(ids); return NULL; }
    free(ids); out[3] = bound; *outwords = o; __atomic_add_fetch(&clamp_mods, 1, __ATOMIC_RELAXED); return out;
}
#endif /* WZM_OLDMAPS */
static uint32_t *spv_vertex_highp(const uint32_t *code, size_t words, size_t *outwords) {
    if (words < 5 || code[0] != 0x07230203u) return NULL;
    int vertex = 0, f16 = 0; size_t drop = 0;
    for (size_t i = 5; i < words;) {
        uint32_t n = code[i] >> 16, op = code[i] & 0xffff; if (!n || i + n > words) return NULL;
        if (op == 17 && n >= 2 && code[i + 1] == 9) f16 = 1;                      /* OpCapability Float16 */
        if (op == 15 && n >= 2 && code[i + 1] == 0) vertex = 1;                   /* OpEntryPoint Vertex */
        if ((op == 71 && n == 3 && code[i + 2] == 0) || (op == 72 && n == 4 && code[i + 3] == 0)) drop++;   /* RelaxedPrecision */
        i += n;
    }
    if (!vertex) return NULL;
    __atomic_add_fetch(&vhp_mods, 1, __ATOMIC_RELAXED); __atomic_add_fetch(&vhp_decos, (long long)drop, __ATOMIC_RELAXED);
    if (f16) __atomic_add_fetch(&vhp_f16, 1, __ATOMIC_RELAXED);
    if (vhp_mods == 1 || vhp_mods == 100 || vhp_mods == 1000 || vhp_mods == 4000) {
        fprintf(stderr, "[vk] full-precision vertex shaders: %lld modules, %lld RelaxedPrecision decorations removed, %lld use 16-bit float types\n", vhp_mods, vhp_decos, vhp_f16); fflush(stderr); }
    if (!drop) return NULL;
    uint32_t *out = malloc(words * 4); if (!out) return NULL;
    memcpy(out, code, 5 * 4); size_t o = 5;
    for (size_t i = 5; i < words;) {
        uint32_t n = code[i] >> 16, op = code[i] & 0xffff;
        if (!((op == 71 && n == 3 && code[i + 2] == 0) || (op == 72 && n == 4 && code[i + 3] == 0))) { memcpy(out + o, code + i, n * 4); o += n; }
        i += n;
    }
    *outwords = o; return out;
}
#ifdef __APPLE__
/* MoltenVK 1.4.x never calls SPIRV-Cross set_argument_buffer_device_address_space(), so any top-level
 * descriptor OpTypeRuntimeArray fails SPIR-V -> MSL conversion with
 * "Runtime sized variables must be in device storage argument buffers."
 * Record large descriptor array counts from vkCreateDescriptorSetLayout (indexed by binding number) and
 * replace non-struct OpTypeRuntimeArray (descriptor arrays; leaves SSBO flexible array members untouched)
 * with a bounded OpTypeArray matching the exact descriptorCount declared in the layout (WZM_MVK_RTARRAY_N=0 disables). */
static uint32_t mvk_bind_cnt[1024];
static long long rtarr_mods, rtarr_ops;
static uint32_t *spv_bound_runtime_desc_arrays(const uint32_t *code, size_t words, size_t *outwords) {
    static int env_n = -2;
    if (env_n == -2) { const char *e = getenv("WZM_MVK_RTARRAY_N"); env_n = e ? atoi(e) : -1; }
    if (env_n == 0 || !code || words < 5 || code[0] != 0x07230203u) return NULL;
    uint32_t bound = code[3];
    if (bound == 0 || bound > (1u << 22)) return NULL;
    /* Pass 1: find all OpTypeRuntimeArray IDs and OpTypeInt 32 0. */
    uint32_t rt_ids[64]; int nrt = 0; size_t first_rt = 0;
    uint32_t tuint = 0;
    for (size_t i = 5; i < words; ) {
        uint32_t n = code[i] >> 16, op = code[i] & 0xffff; if (!n || i + n > words) return NULL;
        if (op == 21 && n == 4 && code[i + 2] == 32 && code[i + 3] == 0 && !tuint) tuint = code[i + 1]; /* OpTypeInt 32 0 */
        else if (op == 29 && n == 3) {
            if (!first_rt) first_rt = i;
            if (nrt < 64) rt_ids[nrt++] = code[i + 1];
        }
        i += n;
    }
    if (!nrt) return NULL;
    /* Pass 2: mark OpTypeRuntimeArray IDs used inside OpTypeStruct (SSBO flexible arrays) and resolve
     * OpTypePointer -> OpVariable -> OpDecorate Binding so each runtime array gets its exact layout count. */
    uint8_t in_struct[64]; memset(in_struct, 0, sizeof in_struct);
    uint32_t ptr_ids[64]; int ptr_rt[64]; int nptr = 0;
    uint32_t var_ids[64]; int var_rt[64]; int nvar = 0;
    uint32_t rt_bind[64]; uint32_t rt_len[64];
    for (int k = 0; k < nrt; k++) { rt_bind[k] = ~0u; rt_len[k] = 0; }
    for (size_t i = 5; i < words; ) {
        uint32_t n = code[i] >> 16, op = code[i] & 0xffff;
        if (op == 30 && n >= 3) { /* OpTypeStruct */
            for (uint32_t m = 2; m < n; m++) {
                uint32_t mid = code[i + m];
                for (int k = 0; k < nrt; k++) if (rt_ids[k] == mid) in_struct[k] = 1;
            }
        } else if (op == 32 && n == 4) { /* OpTypePointer res sc pointee */
            for (int k = 0; k < nrt; k++) {
                if (rt_ids[k] == code[i + 3] && nptr < 64) { ptr_ids[nptr] = code[i + 1]; ptr_rt[nptr++] = k; break; }
            }
        } else if (op == 59 && n >= 4) { /* OpVariable ptr_type res sc */
            for (int p = 0; p < nptr; p++) {
                if (ptr_ids[p] == code[i + 1] && nvar < 64) { var_ids[nvar] = code[i + 2]; var_rt[nvar++] = ptr_rt[p]; break; }
            }
        }
        i += n;
    }
    if (nvar > 0) {
        for (size_t i = 5; i < words; ) {
            uint32_t n = code[i] >> 16, op = code[i] & 0xffff;
            if (op == 71 && n >= 4 && code[i + 2] == 33) { /* OpDecorate var Binding B */
                uint32_t vid = code[i + 1], b = code[i + 3];
                for (int v = 0; v < nvar; v++) if (var_ids[v] == vid) rt_bind[var_rt[v]] = b;
            }
            i += n;
        }
    }
    int nrep = 0;
    for (int k = 0; k < nrt; k++) {
        if (in_struct[k]) continue;
        uint32_t len = 0;
        if (env_n > 0) len = (uint32_t)env_n;
        else if (rt_bind[k] < 1024) len = __atomic_load_n(&mvk_bind_cnt[rt_bind[k]], __ATOMIC_RELAXED);
        if (!len) len = 137216u;
        rt_len[k] = len;
        nrep++;
    }
    if (!nrep) return NULL;

    size_t extra = (tuint ? 0 : 4) + (size_t)nrep * 5;
    uint32_t *out = (uint32_t *)malloc((words + extra) * 4);
    if (!out) return NULL;
    size_t o = 0;
    memcpy(out, code, 5 * 4); o = 5;
    int need_u32 = (tuint == 0);
    if (need_u32) tuint = bound++;
    uint32_t c_len[64]; memset(c_len, 0, sizeof c_len);
    for (int k = 0; k < nrt; k++) if (!in_struct[k]) c_len[k] = bound++;
    int inserted = 0;
    for (size_t i = 5; i < words; ) {
        uint32_t n = code[i] >> 16, op = code[i] & 0xffff;
        if (!inserted && i == first_rt) {
            if (need_u32) { out[o++] = (4u << 16) | 21; out[o++] = tuint; out[o++] = 32; out[o++] = 0; }
            for (int k = 0; k < nrt; k++) if (!in_struct[k]) {
                out[o++] = (4u << 16) | 43; out[o++] = tuint; out[o++] = c_len[k]; out[o++] = rt_len[k];
            }
            inserted = 1;
        }
        if (op == 29 && n == 3) {
            int k_hit = -1;
            for (int k = 0; k < nrt; k++) if (rt_ids[k] == code[i + 1] && !in_struct[k]) { k_hit = k; break; }
            if (k_hit >= 0) {
                out[o++] = (4u << 16) | 28; /* OpTypeArray */
                out[o++] = code[i + 1];
                out[o++] = code[i + 2];
                out[o++] = c_len[k_hit];
                i += n;
                continue;
            }
        }
        memcpy(out + o, code + i, n * 4); o += n;
        i += n;
    }
    out[3] = bound;
    *outwords = o;
    long long mc = __atomic_add_fetch(&rtarr_mods, 1, __ATOMIC_RELAXED);
    long long oc = __atomic_add_fetch(&rtarr_ops, nrep, __ATOMIC_RELAXED);
    if (mc == 1 || mc == 100 || (mc % 1000) == 0) {
        int k0 = 0; while (k0 < nrt && in_struct[k0]) k0++;
        fprintf(stderr, "[vk] MoltenVK bindless fix: bounded OpTypeRuntimeArray (b=%u -> OpTypeArray[%u]) (%lld modules, %lld arrays)\n",
                k0 < nrt ? rt_bind[k0] : 0u, k0 < nrt ? rt_len[k0] : 0u, mc, oc);
        fflush(stderr);
    }
    return out;
}
static void h_create_descriptor_set_layout(Ctx *c) {
    /* VkDescriptorSetLayoutCreateInfo (32 bytes): +0 sType, +8 pNext, +16 flags, +20 bindingCount, +24 pBindings.
     * VkDescriptorSetLayoutBinding (24 bytes): +0 binding, +4 descriptorType, +8 descriptorCount, +12 stageFlags, +16 pImmutableSamplers. */
    typedef VkResult (*Fn)(void *, const void *, const void *, void *);
    Fn host = (Fn)ENT()->host;
    const uint8_t *in_ci = (const uint8_t *)P(1);
    uint32_t nb = in_ci ? *(const uint32_t *)(in_ci + 20) : 0;
    const uint8_t *in_b = (in_ci && nb) ? (const uint8_t *)(uintptr_t)*(const uint64_t *)(in_ci + 24) : NULL;
    if (in_b) {
        for (uint32_t i = 0; i < nb; i++) {
            const uint8_t *b = in_b + (size_t)i * 24;
            uint32_t bind = *(const uint32_t *)(b + 0);
            uint32_t cnt = *(const uint32_t *)(b + 8);
            if (bind < 1024 && cnt >= 1024) {
                uint32_t prev = __atomic_exchange_n(&mvk_bind_cnt[bind], cnt, __ATOMIC_RELAXED);
                if (prev != cnt) {
                    fprintf(stderr, "[vk] descriptor set layout: bindless array binding=%u count=%u (nb=%u)\n", bind, cnt, nb);
                    fflush(stderr);
                }
            }
        }
    }
    RET(host(P(0), in_ci, NULL, P(3)));
}
#endif
static void h_create_shader_module(Ctx *c) {   /* (device, VkShaderModuleCreateInfo*: codeSize 24, pCode 32; pAllocator, pModule) */
    static int on = -1; if (on < 0) { const char *e = getenv("WZM_INVARIANT_POSITION"); on = e ? strcmp(e, "0") != 0 : atoi(rt_setting("graphics", "invariant_position", "1")) != 0; }
    uint8_t ci[40]; memcpy(ci, P(1), 40);
    spv_cap_tally((const uint32_t *)(uintptr_t)*(uint64_t *)(ci + 32), (size_t)(*(uint64_t *)(ci + 24) / 4));
    spv_log_wave_entry((const uint32_t *)(uintptr_t)*(uint64_t *)(ci + 32), (size_t)(*(uint64_t *)(ci + 24) / 4));
    uint32_t *patched = NULL; size_t ow = 0;
    if (on) patched = spv_position_invariant((const uint32_t *)(uintptr_t)*(uint64_t *)(ci + 32), (size_t)(*(uint64_t *)(ci + 24) / 4), &ow);
    int was_dref = 0;
    if (!patched) { size_t dw = 0; patched = spv_dref_manual((const uint32_t *)(uintptr_t)*(uint64_t *)(ci + 32), (size_t)(*(uint64_t *)(ci + 24) / 4), &dw);
                    if (patched) { ow = dw; was_dref = 1; if (dref_mods == 1) fprintf(stderr, "[vk] compute shaders: depth-compare sampling is done in the shader (compare op %d)\n", dref_op); } }
    if (!patched) { size_t fw = 0; patched = spv_ftou_floor((const uint32_t *)(uintptr_t)*(uint64_t *)(ci + 32), (size_t)(*(uint64_t *)(ci + 24) / 4), &fw);
                    if (patched) { ow = fw; was_dref = 1; if (ftou_mods == 1) fprintf(stderr, "[vk] compute shaders: float-to-unsigned conversions get floor() first\n"); } }
    if (patched) { *(uint64_t *)(ci + 24) = ow * 4; *(uint64_t *)(ci + 32) = (uint64_t)(uintptr_t)patched; }
    { static int hp = -1; if (hp < 0) { const char *e = getenv("WZM_VERTEX_HIGHP"); hp = e ? strcmp(e, "0") != 0 : atoi(rt_setting("graphics", "vertex_highp", "1")) != 0; }
      if (hp) { size_t hw = 0; uint32_t *h2 = spv_vertex_highp((const uint32_t *)(uintptr_t)*(uint64_t *)(ci + 32), (size_t)(*(uint64_t *)(ci + 24) / 4), &hw);
                if (h2) { free(patched); patched = h2; ow = hw; *(uint64_t *)(ci + 24) = ow * 4; *(uint64_t *)(ci + 32) = (uint64_t)(uintptr_t)patched; } } }
#ifdef __APPLE__
    { size_t rw = 0; uint32_t *r2 = spv_bound_runtime_desc_arrays((const uint32_t *)(uintptr_t)*(uint64_t *)(ci + 32), (size_t)(*(uint64_t *)(ci + 24) / 4), &rw);
      if (r2) { free(patched); patched = r2; ow = rw; *(uint64_t *)(ci + 24) = ow * 4; *(uint64_t *)(ci + 32) = (uint64_t)(uintptr_t)patched; } }
#endif
#if WZM_OLDMAPS
    { static int cb = -1; if (cb < 0) { const char *e = getenv("WZM_CLAMP_BINDLESS"); cb = !(e && !strcmp(e, "0")); }
      if (cb) { size_t cw = 0; uint32_t *c2 = spv_clamp_bindless((const uint32_t *)(uintptr_t)*(uint64_t *)(ci + 32), (size_t)(*(uint64_t *)(ci + 24) / 4), &cw);
                if (c2) { free(patched); patched = c2; ow = cw; *(uint64_t *)(ci + 24) = ow * 4; *(uint64_t *)(ci + 32) = (uint64_t)(uintptr_t)patched;
                          if (clamp_mods == 1) fprintf(stderr, "[vk] bindless image index clamped in shaders (WZM_CLAMP_BINDLESS=0 turns it off)\n"); } } }
#endif /* WZM_OLDMAPS */
    VkResult r = ((VkResult (*)(void *, void *, void *, void *))ENT()->host)(P(0), ci, NULL, P(3));
    if (patched && r != 0) {   /* never worse than before: retry with the game's own code */
        static int nw = 0; if (nw++ < 5) fprintf(stderr, "[vk] shader module with invariant position rejected (%d): using the original\n", r);
        r = ((VkResult (*)(void *, void *, void *, void *))ENT()->host)(P(0), P(1), NULL, P(3)); free(patched); patched = NULL;
    }
    free(patched);
    __atomic_add_fetch(&spv_modules, 1, __ATOMIC_RELAXED); if (ow && r == 0 && !was_dref) __atomic_add_fetch(&spv_patched, 1, __ATOMIC_RELAXED);
    if (spv_patched == 1 && ow) fprintf(stderr, "[vk] vertex shaders get an invariant gl_Position (identical depth in every pass)\n");
    RET(r);
}
static void (*astc_handler(const char *name))(Ctx *) {
    static const struct { const char *n; void (*h)(Ctx *); } T[] = {
        {"vkDestroyImage", h_destroy_image}, {"vkCreateImageView", h_create_image_view}, {"vkDestroyImageView", h_destroy_image_view},
        {"vkBindImageMemory", h_bind_image_memory}, {"vkBindImageMemory2", h_bind_image_memory2}, {"vkBindImageMemory2KHR", h_bind_image_memory2},
        {"vkBindBufferMemory", h_bind_buffer_memory}, {"vkBindBufferMemory2", h_bind_buffer_memory2}, {"vkBindBufferMemory2KHR", h_bind_buffer_memory2},
        {"vkDestroyBuffer", h_destroy_buffer}, {"vkMapMemory", h_map_memory}, {"vkUnmapMemory", h_unmap_memory}, {"vkFreeMemory", h_free_memory},
        {"vkAllocateCommandBuffers", h_allocate_cmd}, {"vkFreeCommandBuffers", h_free_cmds}, {"vkResetCommandPool", h_reset_pool},
        {"vkDestroyCommandPool", h_destroy_pool}, {"vkBeginCommandBuffer", h_begin_cmd}, {"vkResetCommandBuffer", h_reset_cmd},
        {"vkCmdExecuteCommands", h_exec_cmds}, {"vkCmdBindDescriptorSets", h_bind_desc_sets}, {"vkCmdPushConstants", h_push_consts}, {"vkCmdCopyBufferToImage", h_copy_buf_to_img}, {"vkCmdCopyImageToBuffer", h_copy_img_to_buf}, {"vkCmdCopyImage", h_copy_img},
        {"vkCmdBlitImage", h_blit_img}, {"vkCmdClearColorImage", h_clear_color_img}, {"vkCmdPipelineBarrier", h_pipeline_barrier},
        {"vkCmdCopyBufferToImage2", h_copy_buf_to_img2}, {"vkCmdCopyBufferToImage2KHR", h_copy_buf_to_img2},
        {"vkQueueSubmit", h_queue_submit}, {"vkQueueSubmit2", h_queue_submit2}, {"vkQueueSubmit2KHR", h_queue_submit2},
        {NULL, NULL} };
    static const struct { const char *n; void (*h)(Ctx *); } P2[] = {      /* presentation (scaling, frame counter) */
        {"vkGetSwapchainImagesKHR", h_get_swapchain_images}, {"vkDestroySwapchainKHR", h_destroy_swapchain},
        {"vkGetDeviceQueue", h_get_device_queue}, {"vkGetDeviceQueue2", h_get_device_queue2}, {"vkQueuePresentKHR", h_queue_present},
        {"vkAcquireNextImageKHR", h_acquire}, {"vkDestroySemaphore", h_destroy_semaphore},
        {"vkCreateShaderModule", h_create_shader_module},
#ifdef __APPLE__
        {"vkCreateDescriptorSetLayout", h_create_descriptor_set_layout},
        {"vkGetPhysicalDeviceProperties", h_get_phys_props},
        {"vkGetPhysicalDeviceSurfaceFormatsKHR", h_get_surface_formats},
#endif
        {"vkCmdSetViewport", h_set_viewport}, {"vkCmdSetScissor", h_set_scissor}, {"vkCreateFramebuffer", h_create_framebuffer},
        {"vkCmdPipelineBarrier2", h_pipeline_barrier2}, {"vkCmdPipelineBarrier2KHR", h_pipeline_barrier2},
        {"vkGetPhysicalDeviceProperties2", h_get_phys_props2}, {"vkGetPhysicalDeviceProperties2KHR", h_get_phys_props2},
        {"vkCreatePipelineCache", h_create_pipeline_cache}, {"vkDestroyPipelineCache", h_destroy_pipeline_cache},
        {"vkCreateGraphicsPipelines", h_create_pipelines}, {"vkCreateComputePipelines", h_create_pipelines},
#ifdef __APPLE__
        {"vkGetPipelineCacheData", h_pipeline_cache_data}, {"vkDestroyPipeline", h_destroy_pipeline},
        {"vkDestroyShaderModule", h_destroy_pso_input}, {"vkDestroyPipelineLayout", h_destroy_pso_input}, {"vkDestroyRenderPass", h_destroy_pso_input},
#endif
        {"vkCmdDispatch", h_fx_dispatch},   /* [fsr4] */
        {NULL, NULL} };
    for (int i = 0; P2[i].n; i++) if (!strcmp(P2[i].n, name)) return P2[i].h;
    if (!astc_enabled()) return NULL;
    for (int i = 0; T[i].n; i++) if (!strcmp(T[i].n, name)) return T[i].h;
    return NULL;
}

/* ======================= scaled presentation + frame counter =======================
 * The game picks its own render size (it caps at 768 lines: 1376x768 in a 1600x900 window), but a Windows surface's
 * swapchain must match the window. Before, the frame landed in the top-left corner with black borders. Now the game
 * gets "virtual" swapchain images of its size; at vkQueuePresentKHR each one is scaled (linear blit) onto the real
 * window-sized swapchain image. Touch coordinates are scaled back by the same factor (rt_vk_touch_scale).
 * WZM_SCALE=0 turns this off. vkQueuePresentKHR also counts frames for the FPS display (rt_vk_frame_stats). */
#define SC_MAX 8
typedef struct {
    uint64_t sc; void *dev; uint32_t gw, gh, ww, wh, fmt, real_fmt, n;
    uint64_t real[SC_MAX], virt[SC_MAX], vmem[SC_MAX];
    uint64_t pool; void *cmd[SC_MAX]; uint64_t sem[SC_MAX], fence[SC_MAX]; uint32_t family; int ready;
    /* FSR 1 upscaling (EASU + RCAS compute passes) instead of the linear blit */
    int fsr; uint64_t sampler, vview[SC_MAX], mid[2], midmem[2], midview[2], dsl, playout, pipe_easu, pipe_rcas, dpool, ds_easu[SC_MAX], ds_rcas;
    uint32_t easu_c[16], rcas_c[4];
    int gen;                                    /* settings generation last applied (gfx_live) */
    uint8_t busy[SC_MAX];                       /* fence[i] belongs to a submit the driver took: only then somebody signals it */
} VSwap;
static VSwap *vswaps[8]; static int nvswaps;
static volatile float touch_sx = 1.0f, touch_sy = 1.0f;
/* Touch pixel space. The game sizes its first swapchain from the window with its own pixel cap (1920x1080 window ->
 * 1664x928; 1600x900 -> 1376x768): that is its UI/display size, and touches are read in it. After loading the graphics
 * settings it recreates the swapchain at the 3D render size (1376x768 for a 1920x1080 window), but the UI keeps the
 * first size: scaling touches to the recreated swapchain made clicks land left/up of the cursor (to hit PLAY the user
 * had to click at the window's right edge). As on Android, touches are in window pixels: the game sizes its
 * swapchain as a percentage of the window (0x188631c / 0x188a710) and converts touches itself. Default = 2.
 * WZM_TOUCH_MODE / Shift+F11: 0 = latest swapchain, 1 = first swapchain, 2 = window pixels unscaled (default). */
static volatile float first_sx, first_sy; static volatile uint32_t first_ww, first_wh; static volatile int touch_mode = -1;
int rt_vk_touch_mode(void) { if (touch_mode < 0) { const char *e = getenv("WZM_TOUCH_MODE"); touch_mode = e ? atoi(e) % 3 : 2; } return touch_mode; }
int rt_vk_touch_mode_cycle(void) { rt_vk_touch_mode(); touch_mode = (touch_mode + 1) % 3; return touch_mode; }
void rt_vk_note_swapchain(uint32_t gw, uint32_t gh, uint32_t ww, uint32_t wh) {   /* every swapchain the game asks for */
    if (first_sx > 0 && first_ww == ww && first_wh == wh) return;              /* same window: the UI size stays */
    first_sx = (float)gw / (float)ww; first_sy = (float)gh / (float)wh; first_ww = ww; first_wh = wh;
    fprintf(stderr, "[input] touch space: the game's UI size %ux%u in a %ux%u window\n", gw, gh, ww, wh);
}
void rt_vk_touch_scale(float *sx, float *sy) {
    int m = rt_vk_touch_mode();
    if (m == 1 && first_sx > 0) { *sx = first_sx; *sy = first_sy; }
    else if (m == 2) { *sx = 1.0f; *sy = 1.0f; }
    else { *sx = touch_sx; *sy = touch_sy; }
}
static volatile uint32_t render_w, render_h;
static volatile uint32_t scene_rt_w, scene_rt_h;
void rt_vk_render_size(int *w, int *h) { *w = (int)render_w; *h = (int)render_h; }
void rt_vk_scene_size(int *w, int *h) { *w = (int)(scene_rt_w ? scene_rt_w : render_w); *h = (int)(scene_rt_h ? scene_rt_h : render_h); }
void rt_vk_note_scene_rt(uint32_t w, uint32_t h, uint32_t fmt, uint32_t usage) {
    static uint32_t last_w, last_h;
    static int nlog;
    if (w != last_w || h != last_h) {
        if ((uint64_t)w * h >= (uint64_t)scene_rt_w * scene_rt_h) {
            scene_rt_w = w; scene_rt_h = h;
        }
        if ((w != last_w || h != last_h) && nlog < 24) {
            last_w = w; last_h = h; nlog++;
            fprintf(stderr, "[vk] 3d scene render target image: %ux%u fmt=%u usage=%#x\n", w, h, fmt, usage);
            fflush(stderr);
        }
    }
}
static VSwap *vswap_find(uint64_t sc) { for (int i = 0; i < nvswaps; i++) if (vswaps[i] && vswaps[i]->sc == sc) return vswaps[i]; return NULL; }
/* F11 fullscreen (shims_window.c): the game keeps the window size it was told at start. Its frame goes into the real
 * window at that shape, centred (black bars when the shapes differ); shims_window.c maps touches back the same way.
 * o = x0, y0, x1, y1 in the ww x wh image; returns 1 when there are bars (the rest of the image must be cleared). */
static int lb_rect(uint32_t ww, uint32_t wh, int32_t *o) {
    extern int rt_window_width(void), rt_window_height(void);
    float lw = (float)rt_window_width(), lh = (float)rt_window_height(), cw = (float)ww, ch = (float)wh;
    o[0] = 0; o[1] = 0; o[2] = (int32_t)ww; o[3] = (int32_t)wh;
    if (lw <= 0 || lh <= 0 || !ww || !wh) return 0;
    float s = cw / lw < ch / lh ? cw / lw : ch / lh;
    int32_t dw = (int32_t)(lw * s + 0.5f), dh = (int32_t)(lh * s + 0.5f);
    if (dw >= (int32_t)ww - 2 && dh >= (int32_t)wh - 2) return 0;
    o[0] = ((int32_t)ww - dw) / 2; o[1] = ((int32_t)wh - dh) / 2; o[2] = o[0] + dw; o[3] = o[1] + dh;
    return 1;
}
#define VKF(name) ((void *)get_export(name))
static int mem_type(uint32_t bits, uint32_t want) {
    uint8_t mp[520]; ((void (*)(void *, void *))VKF("vkGetPhysicalDeviceMemoryProperties"))(last_phys, mp);
    uint32_t n = *(uint32_t *)mp;
    for (uint32_t i = 0; i < n && i < 32; i++) if ((bits >> i & 1) && (*(uint32_t *)(mp + 4 + 8 * i) & want) == want) return (int)i;
    return -1;
}
/* ---------- FSR 1 (AMD FidelityFX FSR 1, MIT: runtime/fsr/) for the scaled present ----------
 * [graphics] upscaler = fsr1 (default) | linear; fsr_sharpness = RCAS strength in stops, 0 = sharpest (default 0.25).
 * The game frame is upscaled by EASU into a 16-bit float image at window size, sharpened by RCAS into a second one,
 * then copied 1:1 onto the swapchain image. Any setup failure falls back to the linear blit. */
#include "fsr/fsr_spv.h"
extern void rt_fsr_easu_consts(uint32_t c[16], uint32_t in_w, uint32_t in_h, uint32_t out_w, uint32_t out_h);
extern void rt_fsr_rcas_consts(uint32_t c[4], float sharpness_stops);
static int fsr_wanted(void) {   /* read each time: the ADVANCED GRAPHICS menu switches it live (see gfx_live) */
    extern const char *rt_setting(const char *, const char *, const char *); const char *e = getenv("WZM_UPSCALER");
    if (!e) e = rt_setting("graphics", "upscaler", "fsr1");
    return !strcmp(e, "fsr1") || !strcmp(e, "fsr");
}
static int fsr_should_run(uint32_t gw, uint32_t gh, uint32_t ww, uint32_t wh) {
    if (!fsr_wanted() || (ww <= gw && wh <= gh)) return 0;
    const char *e = getenv("WZM_FSR_UPSCALE");
    if (!e || !*e) e = rt_setting("graphics", "fsr_upscale", "auto");
    if (!strcmp(e, "0") || !strcmp(e, "off")) return 0;
    if (!strcmp(e, "1") || !strcmp(e, "on") || !strcmp(e, "force")) return 1;
    /* auto: bypass redundant 2-pass RGBA16F EASU+RCAS when render_scale is native (>=95% or 0=native)
     * or when the game's present image is already within 1.10x of the swapchain (e.g. 2720x1536 -> 2876x1616). */
    extern int rt_gfx_render_scale(void);
    int rs = rt_gfx_render_scale();
    if (rs == 0 || rs >= 95) return 0;
    if ((uint64_t)ww * 10ull <= (uint64_t)gw * 11ull &&
        (uint64_t)wh * 10ull <= (uint64_t)gh * 11ull) return 0;
    return 1;
}
static float fsr_sharpness(void) {
    extern const char *rt_setting(const char *, const char *, const char *);
    const char *e = getenv("WZM_FSR_SHARPNESS"); if (!e) e = rt_setting("graphics", "fsr_sharpness", "0.25");
    float f = (float)atof(e); return f < 0 ? 0 : f > 2 ? 2 : f;
}
typedef VkResult (*PFN_Create)(void *, void *, void *, uint64_t *);
static void barrier(void *cmd, uint64_t img, uint32_t src_acc, uint32_t dst_acc, uint32_t oldl, uint32_t newl, uint32_t src_stage, uint32_t dst_stage);
static int fsr_image(VSwap *v, int k) {   /* window-sized RGBA16F, storage + sampled + transfer src */
    void *dev = v->dev;
    uint8_t ii[88]; memset(ii, 0, sizeof ii);
    *(int32_t *)ii = 14; *(uint32_t *)(ii + 20) = 1; *(uint32_t *)(ii + 24) = 97 /* R16G16B16A16_SFLOAT */;
    *(uint32_t *)(ii + 28) = v->ww; *(uint32_t *)(ii + 32) = v->wh; *(uint32_t *)(ii + 36) = 1; *(uint32_t *)(ii + 40) = 1; *(uint32_t *)(ii + 44) = 1;
    *(uint32_t *)(ii + 48) = 1; *(uint32_t *)(ii + 52) = 0; *(uint32_t *)(ii + 56) = 8 | 4 | 1;
    if (((PFN_Create)VKF("vkCreateImage"))(dev, ii, NULL, &v->mid[k]) != 0) return 0;
    uint64_t rq[3]; ((void (*)(void *, uint64_t, void *))VKF("vkGetImageMemoryRequirements"))(dev, v->mid[k], rq);
    int t = mem_type((uint32_t)rq[2], 1); if (t < 0) t = mem_type((uint32_t)rq[2], 0);
    uint8_t ai[32]; memset(ai, 0, sizeof ai); *(int32_t *)ai = 5; *(uint64_t *)(ai + 16) = rq[0]; *(uint32_t *)(ai + 24) = (uint32_t)t;
    if (((PFN_Create)VKF("vkAllocateMemory"))(dev, ai, NULL, &v->midmem[k]) != 0) return 0;
    if (((VkResult (*)(void *, uint64_t, uint64_t, uint64_t))VKF("vkBindImageMemory"))(dev, v->mid[k], v->midmem[k], 0) != 0) return 0;
    return 1;
}
static int fsr_view(VSwap *v, uint64_t img, uint32_t fmt, uint64_t *out) {
    uint8_t vi[80]; memset(vi, 0, sizeof vi);   /* VkImageViewCreateInfo */
    *(int32_t *)vi = 15; *(uint64_t *)(vi + 24) = img; *(uint32_t *)(vi + 32) = 1 /* 2D */; *(uint32_t *)(vi + 36) = fmt;
    *(uint32_t *)(vi + 56) = 1; *(uint32_t *)(vi + 64) = 1; *(uint32_t *)(vi + 72) = 1;   /* color, 1 mip, 1 layer */
    return ((PFN_Create)VKF("vkCreateImageView"))(v->dev, vi, NULL, out) == 0;
}
static uint64_t fsr_pipeline(VSwap *v, const uint32_t *code, size_t bytes) {
    void *dev = v->dev; uint64_t mod = 0, pipe = 0;
    uint8_t mi[40]; memset(mi, 0, sizeof mi); *(int32_t *)mi = 16; *(uint64_t *)(mi + 24) = bytes; *(uint64_t *)(mi + 32) = (uint64_t)(uintptr_t)code;
    if (((PFN_Create)VKF("vkCreateShaderModule"))(dev, mi, NULL, &mod) != 0) return 0;
    uint8_t ci[96]; memset(ci, 0, sizeof ci);   /* VkComputePipelineCreateInfo with its stage at +24 */
    *(int32_t *)ci = 29; *(int32_t *)(ci + 24) = 18; *(uint32_t *)(ci + 44) = 0x20 /* COMPUTE */; *(uint64_t *)(ci + 48) = mod;
    *(uint64_t *)(ci + 56) = (uint64_t)(uintptr_t)"main"; *(uint64_t *)(ci + 72) = v->playout; *(int32_t *)(ci + 88) = -1;
    VkResult r = ((VkResult (*)(void *, uint64_t, uint32_t, void *, void *, uint64_t *))VKF("vkCreateComputePipelines"))(dev, 0, 1, ci, NULL, &pipe);
    ((void (*)(void *, uint64_t, void *))VKF("vkDestroyShaderModule"))(dev, mod, NULL);
    return r == 0 ? pipe : 0;
}
static void fsr_write(VSwap *v, uint64_t set, uint64_t sampled_view, uint64_t storage_view) {
    uint8_t ii[2][24]; memset(ii, 0, sizeof ii);
    *(uint64_t *)ii[0] = v->sampler; *(uint64_t *)(ii[0] + 8) = sampled_view; *(uint32_t *)(ii[0] + 16) = 5;   /* SHADER_READ_ONLY_OPTIMAL */
    *(uint64_t *)(ii[1] + 8) = storage_view; *(uint32_t *)(ii[1] + 16) = 1;                                     /* GENERAL */
    uint8_t w[2][64]; memset(w, 0, sizeof w);
    for (int k = 0; k < 2; k++) {
        *(int32_t *)w[k] = 35; *(uint64_t *)(w[k] + 16) = set; *(uint32_t *)(w[k] + 24) = (uint32_t)k; *(uint32_t *)(w[k] + 32) = 1;
        *(uint32_t *)(w[k] + 36) = k ? 3 /* STORAGE_IMAGE */ : 1 /* COMBINED_IMAGE_SAMPLER */; *(uint64_t *)(w[k] + 40) = (uint64_t)(uintptr_t)ii[k];
    }
    ((void (*)(void *, uint32_t, void *, uint32_t, void *))VKF("vkUpdateDescriptorSets"))(v->dev, 2, w, 0, NULL);
}
static void fsr_destroy(VSwap *v) {   /* device idle */
    void *dev = v->dev;
    #define DESTROY(fn, h) do { if (h) ((void (*)(void *, uint64_t, void *))VKF(fn))(dev, h, NULL); h = 0; } while (0)
    for (uint32_t i = 0; i < v->n; i++) DESTROY("vkDestroyImageView", v->vview[i]);
    for (int k = 0; k < 2; k++) { DESTROY("vkDestroyImageView", v->midview[k]); DESTROY("vkDestroyImage", v->mid[k]); DESTROY("vkFreeMemory", v->midmem[k]); }
    DESTROY("vkDestroyPipeline", v->pipe_easu); DESTROY("vkDestroyPipeline", v->pipe_rcas); DESTROY("vkDestroyPipelineLayout", v->playout);
    DESTROY("vkDestroyDescriptorPool", v->dpool); DESTROY("vkDestroyDescriptorSetLayout", v->dsl); DESTROY("vkDestroySampler", v->sampler);
    #undef DESTROY
    v->fsr = 0;
}
static int fsr_setup(VSwap *v) {
    void *dev = v->dev;
    uint8_t si[80]; memset(si, 0, sizeof si);   /* VkSamplerCreateInfo: linear, clamp to edge */
    *(int32_t *)si = 31; *(uint32_t *)(si + 20) = 1; *(uint32_t *)(si + 24) = 1; *(uint32_t *)(si + 32) = 2; *(uint32_t *)(si + 36) = 2; *(uint32_t *)(si + 40) = 2;
    *(float *)(si + 52) = 1.0f; *(float *)(si + 68) = 0.25f;
    if (((PFN_Create)VKF("vkCreateSampler"))(dev, si, NULL, &v->sampler) != 0) return 0;
    for (uint32_t i = 0; i < v->n; i++) if (!fsr_view(v, v->virt[i], v->fmt, &v->vview[i])) return 0;
    for (int k = 0; k < 2; k++) if (!fsr_image(v, k) || !fsr_view(v, v->mid[k], 97, &v->midview[k])) return 0;
    uint8_t b[2][24]; memset(b, 0, sizeof b);   /* bindings: 0 sampled frame, 1 storage output */
    *(uint32_t *)b[0] = 0; *(uint32_t *)(b[0] + 4) = 1; *(uint32_t *)(b[0] + 8) = 1; *(uint32_t *)(b[0] + 12) = 0x20;
    *(uint32_t *)b[1] = 1; *(uint32_t *)(b[1] + 4) = 3; *(uint32_t *)(b[1] + 8) = 1; *(uint32_t *)(b[1] + 12) = 0x20;
    uint8_t li[32]; memset(li, 0, sizeof li); *(int32_t *)li = 32; *(uint32_t *)(li + 20) = 2; *(uint64_t *)(li + 24) = (uint64_t)(uintptr_t)b;
    if (((PFN_Create)VKF("vkCreateDescriptorSetLayout"))(dev, li, NULL, &v->dsl) != 0) return 0;
    uint8_t pc[12]; *(uint32_t *)pc = 0x20; *(uint32_t *)(pc + 4) = 0; *(uint32_t *)(pc + 8) = 64;
    uint8_t pli[48]; memset(pli, 0, sizeof pli); *(int32_t *)pli = 30; *(uint32_t *)(pli + 20) = 1; *(uint64_t *)(pli + 24) = (uint64_t)(uintptr_t)&v->dsl;
    *(uint32_t *)(pli + 32) = 1; *(uint64_t *)(pli + 40) = (uint64_t)(uintptr_t)pc;
    if (((PFN_Create)VKF("vkCreatePipelineLayout"))(dev, pli, NULL, &v->playout) != 0) return 0;
    if (!(v->pipe_easu = fsr_pipeline(v, fsr_easu_spv, sizeof fsr_easu_spv)) || !(v->pipe_rcas = fsr_pipeline(v, fsr_rcas_spv, sizeof fsr_rcas_spv))) return 0;
    uint8_t ps[2][8]; *(uint32_t *)ps[0] = 1; *(uint32_t *)(ps[0] + 4) = v->n + 1; *(uint32_t *)ps[1] = 3; *(uint32_t *)(ps[1] + 4) = v->n + 1;
    uint8_t dpi[40]; memset(dpi, 0, sizeof dpi); *(int32_t *)dpi = 33; *(uint32_t *)(dpi + 20) = v->n + 1; *(uint32_t *)(dpi + 24) = 2; *(uint64_t *)(dpi + 32) = (uint64_t)(uintptr_t)ps;
    if (((PFN_Create)VKF("vkCreateDescriptorPool"))(dev, dpi, NULL, &v->dpool) != 0) return 0;
    uint64_t layouts[SC_MAX + 1], sets[SC_MAX + 1]; for (uint32_t i = 0; i <= v->n; i++) layouts[i] = v->dsl;
    uint8_t dai[40]; memset(dai, 0, sizeof dai); *(int32_t *)dai = 34; *(uint64_t *)(dai + 16) = v->dpool; *(uint32_t *)(dai + 24) = v->n + 1; *(uint64_t *)(dai + 32) = (uint64_t)(uintptr_t)layouts;
    if (((VkResult (*)(void *, void *, uint64_t *))VKF("vkAllocateDescriptorSets"))(dev, dai, sets) != 0) return 0;
    for (uint32_t i = 0; i < v->n; i++) { v->ds_easu[i] = sets[i]; fsr_write(v, sets[i], v->vview[i], v->midview[0]); }
    v->ds_rcas = sets[v->n]; fsr_write(v, v->ds_rcas, v->midview[0], v->midview[1]);
    rt_fsr_easu_consts(v->easu_c, v->gw, v->gh, v->ww, v->wh);
    rt_fsr_rcas_consts(v->rcas_c, fsr_sharpness());
    v->fsr = 1; return 1;
}
/* record EASU -> RCAS -> copy onto the swapchain image (replaces the blit) */
static void fsr_record(VSwap *v, void *cmd, uint32_t i) {
    typedef void (*PFN_Bind)(void *, uint32_t, uint64_t);
    typedef void (*PFN_Sets)(void *, uint32_t, uint64_t, uint32_t, uint32_t, const uint64_t *, uint32_t, const uint32_t *);
    typedef void (*PFN_Push)(void *, uint64_t, uint32_t, uint32_t, uint32_t, const void *);
    typedef void (*PFN_Disp)(void *, uint32_t, uint32_t, uint32_t);
    uint32_t gx = (v->ww + 7) / 8, gy = (v->wh + 7) / 8, zero[16] = { 0 };
    barrier(cmd, v->virt[i], 0x100, 0x20, 1000001002, 5, 0x10000, 0x800);          /* game frame: PRESENT_SRC -> sampled */
    barrier(cmd, v->mid[0], 0, 0x40, 0, 1, 0x10000, 0x800);                        /* EASU target: -> GENERAL (contents discarded) */
    ((PFN_Bind)VKF("vkCmdBindPipeline"))(cmd, 1, v->pipe_easu);
    ((PFN_Sets)VKF("vkCmdBindDescriptorSets"))(cmd, 1, v->playout, 0, 1, &v->ds_easu[i], 0, NULL);
    ((PFN_Push)VKF("vkCmdPushConstants"))(cmd, v->playout, 0x20, 0, 64, v->easu_c);
    ((PFN_Disp)VKF("vkCmdDispatch"))(cmd, gx, gy, 1);
    barrier(cmd, v->mid[0], 0x40, 0x20, 1, 5, 0x800, 0x800);                       /* EASU result -> sampled by RCAS */
    barrier(cmd, v->mid[1], 0, 0x40, 0, 1, 0x10000, 0x800);
    memcpy(zero, v->rcas_c, sizeof v->rcas_c);
    ((PFN_Bind)VKF("vkCmdBindPipeline"))(cmd, 1, v->pipe_rcas);
    ((PFN_Sets)VKF("vkCmdBindDescriptorSets"))(cmd, 1, v->playout, 0, 1, &v->ds_rcas, 0, NULL);
    ((PFN_Push)VKF("vkCmdPushConstants"))(cmd, v->playout, 0x20, 0, 64, zero);
    ((PFN_Disp)VKF("vkCmdDispatch"))(cmd, gx, gy, 1);
    barrier(cmd, v->mid[1], 0x40, 0x800, 1, 6, 0x800, 0x1000);                     /* RCAS result -> transfer source */
    barrier(cmd, v->real[i], 0, 0x1000, 0, 7, 0x1000, 0x1000);                    /* swapchain image -> transfer destination */
    uint8_t r[80]; memset(r, 0, sizeof r);
    *(uint32_t *)r = 1; *(uint32_t *)(r + 12) = 1; *(int32_t *)(r + 28) = (int32_t)v->ww; *(int32_t *)(r + 32) = (int32_t)v->wh; *(int32_t *)(r + 36) = 1;
    *(uint32_t *)(r + 40) = 1; *(uint32_t *)(r + 52) = 1; *(int32_t *)(r + 68) = (int32_t)v->ww; *(int32_t *)(r + 72) = (int32_t)v->wh; *(int32_t *)(r + 76) = 1;
    ((void (*)(void *, uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, void *, uint32_t))VKF("vkCmdBlitImage"))(cmd, v->mid[1], 6, v->real[i], 7, 1, r, 0 /* NEAREST: same size */);
    barrier(cmd, v->virt[i], 0x20, 0, 5, 1000001002, 0x800, 0x2000);              /* game frame back to PRESENT_SRC for the game */
    barrier(cmd, v->real[i], 0x1000, 0, 7, 1000001002, 0x1000, 0x2000);           /* TRANSFER_DST -> PRESENT_SRC */
}
static void sc_setup(void *dev, uint64_t sc, uint32_t gw, uint32_t gh, uint32_t ww, uint32_t wh, uint32_t fmt, uint32_t real_fmt, uint32_t usage) {
    if (!ww || !wh || !gw || !gh) return;              /* minimised window: nothing to scale */
    VSwap *v = calloc(1, sizeof *v);
    v->sc = sc; v->dev = dev; v->gw = gw; v->gh = gh; v->ww = ww; v->wh = wh; v->fmt = fmt; v->real_fmt = real_fmt;
    typedef VkResult (*PFN_GSI)(void *, uint64_t, uint32_t *, uint64_t *);
    uint32_t n = SC_MAX; if (((PFN_GSI)VKF("vkGetSwapchainImagesKHR"))(dev, sc, &n, v->real) < 0 || !n) { free(v); return; }
    v->n = n;
    for (uint32_t i = 0; i < n; i++) {
        /* VkImageCreateInfo (88 bytes) */
        uint8_t ii[88]; memset(ii, 0, sizeof ii);
        *(int32_t *)ii = 14; *(uint32_t *)(ii + 20) = 1; *(uint32_t *)(ii + 24) = fmt;
        *(uint32_t *)(ii + 28) = gw; *(uint32_t *)(ii + 32) = gh; *(uint32_t *)(ii + 36) = 1; *(uint32_t *)(ii + 40) = 1; *(uint32_t *)(ii + 44) = 1;
        *(uint32_t *)(ii + 48) = 1; *(uint32_t *)(ii + 52) = 0; *(uint32_t *)(ii + 56) = usage | 1 | 4;   /* + TRANSFER_SRC + SAMPLED (FSR, which can be switched on live) */
        if (((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreateImage"))(dev, ii, NULL, &v->virt[i]) != 0) { fprintf(stderr, "[vk] scaled present: image failed\n"); free(v); return; }
        uint64_t rq[3]; ((void (*)(void *, uint64_t, void *))VKF("vkGetImageMemoryRequirements"))(dev, v->virt[i], rq);
        int t = mem_type((uint32_t)rq[2], 1); if (t < 0) t = mem_type((uint32_t)rq[2], 0);
        uint8_t ai[32]; memset(ai, 0, sizeof ai); *(int32_t *)ai = 5; *(uint64_t *)(ai + 16) = rq[0]; *(uint32_t *)(ai + 24) = (uint32_t)t;
        if (((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkAllocateMemory"))(dev, ai, NULL, &v->vmem[i]) != 0 ||
            ((VkResult (*)(void *, uint64_t, uint64_t, uint64_t))VKF("vkBindImageMemory"))(dev, v->virt[i], v->vmem[i], 0) != 0) {
            fprintf(stderr, "[vk] scaled present: memory failed\n"); free(v); return; }
    }
    if (fsr_wanted() && (ww > gw || wh > gh)) {
        if (!fsr_should_run(gw, gh, ww, wh)) {
            fprintf(stderr, "[vk] upscaler: bypassing redundant FSR 1 at %ux%u -> %ux%u (hardware linear blit; [graphics] fsr_upscale=1 to force)\n", gw, gh, ww, wh);
        } else if (fsr_setup(v)) {
            fprintf(stderr, "[vk] upscaler: FSR 1 (EASU + RCAS, sharpness %.2f) %ux%u -> %ux%u\n", fsr_sharpness(), gw, gh, ww, wh);
        } else {
            fprintf(stderr, "[vk] upscaler: FSR 1 setup failed, using the linear blit\n");
            ((VkResult (*)(void *))VKF("vkDeviceWaitIdle"))(dev); fsr_destroy(v);
        }
    }
    pthread_mutex_lock(&vk_mu);
    int slot = -1; for (int i = 0; i < nvswaps; i++) if (!vswaps[i]) slot = i;
    if (slot < 0 && nvswaps < 8) slot = nvswaps++;
    if (slot >= 0) vswaps[slot] = v;
    pthread_mutex_unlock(&vk_mu);
    touch_sx = (float)gw / (float)ww; touch_sy = (float)gh / (float)wh;
    fprintf(stderr, "[vk] scaled present: the game renders %ux%u, shown scaled to the %ux%u window (%u images)\n", gw, gh, ww, wh, n);
}
static void sc_destroy(VSwap *v) {
    void *dev = v->dev;
    ((VkResult (*)(void *))VKF("vkDeviceWaitIdle"))(dev);
    for (uint32_t i = 0; i < v->n; i++) {
        ((void (*)(void *, uint64_t, void *))VKF("vkDestroyImage"))(dev, v->virt[i], NULL);
        ((void (*)(void *, uint64_t, void *))VKF("vkFreeMemory"))(dev, v->vmem[i], NULL);
        if (v->sem[i]) ((void (*)(void *, uint64_t, void *))VKF("vkDestroySemaphore"))(dev, v->sem[i], NULL);
        if (v->fence[i]) ((void (*)(void *, uint64_t, void *))VKF("vkDestroyFence"))(dev, v->fence[i], NULL);
    }
    fsr_destroy(v);
    if (v->pool) ((void (*)(void *, uint64_t, void *))VKF("vkDestroyCommandPool"))(dev, v->pool, NULL);
    free(v);
}
static void h_get_swapchain_images(Ctx *c) {   /* (device, swapchain, pCount, pImages) */
    pthread_mutex_lock(&vk_mu); VSwap *v = vswap_find(A(1)); pthread_mutex_unlock(&vk_mu);
    if (!v) { RET(((VkResult (*)(void *, uint64_t, void *, void *))ENT()->host)(P(0), A(1), P(2), P(3))); return; }
    uint32_t want = ld32(A(2));
    if (!A(3)) { st32(A(2), v->n); RET(0); return; }
    uint32_t k = want < v->n ? want : v->n;
    for (uint32_t i = 0; i < k; i++) st64(A(3) + 8ull * i, v->virt[i]);
    st32(A(2), k); RET(k < v->n ? 5 /* VK_INCOMPLETE */ : 0);
}
static void h_destroy_swapchain(Ctx *c) {   /* (device, swapchain, pAllocator) */
    pthread_mutex_lock(&vk_mu);
    rt_overlay_vk_destroy();
    VSwap *v = NULL;
    for (int i = 0; i < nvswaps; i++) if (vswaps[i] && vswaps[i]->sc == A(1)) { v = vswaps[i]; vswaps[i] = NULL; }
    pthread_mutex_unlock(&vk_mu);
    if (v) sc_destroy(v);
    ((void (*)(void *, uint64_t, void *))ENT()->host)(P(0), A(1), NULL);
}
static void h_get_device_queue(Ctx *c) {   /* (device, family, index, pQueue) */
    /* The game asks for several queues of one family and submits to them without ordering them against each other
     * (no semaphores). The phone driver runs one family's queues in submit order; a desktop driver runs them side by
     * side, so a pass could read data another queue had not finished writing (blue shadows on Verdansk).
     * [graphics] single_queue=1 hands out queue 0 of the family for every index (not proven to help; default 0 = the game's own queues). */
    static int one = -1; if (one < 0) one = atoi(rt_setting("graphics", "single_queue", "0"));
    uint32_t qi = one ? 0 : (uint32_t)A(2);
    ((void (*)(void *, uint32_t, uint32_t, void *))ENT()->host)(P(0), (uint32_t)A(1), qi, P(3));
    { static int shown; if (shown < 40) { shown++; fprintf(stderr, "[vk] vkGetDeviceQueue family %u index %u -> index %u, queue %llx\n", (uint32_t)A(1), (uint32_t)A(2), qi, (unsigned long long)ld64(A(3))); fflush(stderr); } }
    pthread_mutex_lock(&astc_mu); hm_put(&m_queue_family, ld64(A(3)), (void *)(uintptr_t)(A(1) + 1)); pthread_mutex_unlock(&astc_mu);
}
static void h_get_device_queue2(Ctx *c) {   /* (device, VkDeviceQueueInfo2*: family 20, pQueue) */
    ((void (*)(void *, void *, void *))ENT()->host)(P(0), P(1), P(2));
    pthread_mutex_lock(&astc_mu); hm_put(&m_queue_family, ld64(A(2)), (void *)(uintptr_t)(ld32(A(1) + 20) + 1ull)); pthread_mutex_unlock(&astc_mu);
}
static void barrier(void *cmd, uint64_t img, uint32_t src_acc, uint32_t dst_acc, uint32_t oldl, uint32_t newl, uint32_t src_stage, uint32_t dst_stage) {
    uint8_t b[72]; memset(b, 0, sizeof b);
    *(int32_t *)b = 45; *(uint32_t *)(b + 16) = src_acc; *(uint32_t *)(b + 20) = dst_acc; *(uint32_t *)(b + 24) = oldl; *(uint32_t *)(b + 28) = newl;
    *(uint32_t *)(b + 32) = ~0u; *(uint32_t *)(b + 36) = ~0u; *(uint64_t *)(b + 40) = img;
    *(uint32_t *)(b + 48) = 1; *(uint32_t *)(b + 56) = 1; *(uint32_t *)(b + 64) = 1;   /* color aspect, 1 mip, 1 layer */
    ((void (*)(void *, uint32_t, uint32_t, uint32_t, uint32_t, void *, uint32_t, void *, uint32_t, void *))VKF("vkCmdPipelineBarrier"))
        (cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, b);
}
static int vswap_prepare(VSwap *v, uint32_t family) {   /* per-image command buffers, semaphores and fences */
    if (v->ready) return v->ready > 0;
    void *dev = v->dev; v->family = family; v->ready = -1;
    uint8_t pi[24]; memset(pi, 0, sizeof pi); *(int32_t *)pi = 39; *(uint32_t *)(pi + 16) = 2; *(uint32_t *)(pi + 20) = family;   /* RESET_COMMAND_BUFFER */
    if (((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreateCommandPool"))(dev, pi, NULL, &v->pool) != 0) return 0;
    uint8_t ca[32]; memset(ca, 0, sizeof ca); *(int32_t *)ca = 40; *(uint64_t *)(ca + 16) = v->pool; *(uint32_t *)(ca + 24) = 0; *(uint32_t *)(ca + 28) = v->n;
    if (((VkResult (*)(void *, void *, void *))VKF("vkAllocateCommandBuffers"))(dev, ca, v->cmd) != 0) return 0;
    for (uint32_t i = 0; i < v->n; i++) {
        uint8_t si[24]; memset(si, 0, sizeof si); *(int32_t *)si = 9;
        uint8_t fi[24]; memset(fi, 0, sizeof fi); *(int32_t *)fi = 8; *(uint32_t *)(fi + 16) = 1;   /* signaled */
        if (((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreateSemaphore"))(dev, si, NULL, &v->sem[i]) != 0) return 0;
        if (((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreateFence"))(dev, fi, NULL, &v->fence[i]) != 0) return 0;
    }
    v->ready = 1; return 1;
}
/* frame statistics */
static pthread_mutex_t fr_mu = PTHREAD_MUTEX_INITIALIZER;
static float fr_ring[256]; static unsigned fr_ring_pos;
/* the last n frame times in ms, oldest first (for the overlay graph); returns how many */
int rt_vk_frame_times(float *out, int n) {
    pthread_mutex_lock(&fr_mu);
    int have = fr_ring_pos < 256 ? (int)fr_ring_pos : 256; if (n > have) n = have;
    for (int i = 0; i < n; i++) out[i] = fr_ring[(fr_ring_pos - (unsigned)n + (unsigned)i) & 255];
    pthread_mutex_unlock(&fr_mu); return n;
}
static long long fr_total, fr_win[3]; static double fr_t0[3], fr_last, fr_max_dt[3], fr_sum_dt[3];
static double mono(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
/* frames since this consumer's last call (k = 0 [perf] line, 1 log status line) */
void rt_vk_frame_stats(int k, double *fps, double *avg_ms, double *max_ms, long long *total) {
    pthread_mutex_lock(&fr_mu);
    double now = mono(), span = fr_t0[k] ? now - fr_t0[k] : 0;
    *fps = span > 0 ? fr_win[k] / span : 0; *avg_ms = fr_win[k] ? fr_sum_dt[k] / fr_win[k] * 1000 : 0; *max_ms = fr_max_dt[k] * 1000; *total = fr_total;
    fr_t0[k] = now; fr_win[k] = 0; fr_sum_dt[k] = 0; fr_max_dt[k] = 0;
    pthread_mutex_unlock(&fr_mu);
}
/* VkPresentInfoKHR: sType 0, pNext 8, waitSemaphoreCount 16, pWaitSemaphores 24, swapchainCount 32, pSwapchains 40, pImageIndices 48, pResults 56 */
/* Settings changed in the ADVANCED GRAPHICS menu (rt_settings_gen moved): switch FSR on/off and take a new sharpness.
 * Only our own present command buffers use the FSR objects, so waiting for their fences is enough before
 * creating / destroying them (vk_mu held). */
static void gfx_live(VSwap *v) {
    extern int rt_settings_gen(void);
    int g = rt_settings_gen(); if (v->gen == g) return; v->gen = g;
    int want = fsr_should_run(v->gw, v->gh, v->ww, v->wh);
    if (want != v->fsr) {
        for (uint32_t i = 0; i < v->n; i++) if (v->busy[i]) ((VkResult (*)(void *, uint32_t, uint64_t *, uint32_t, uint64_t))VKF("vkWaitForFences"))(v->dev, 1, &v->fence[i], 1, 2000000000ull);
        if (want) {
            if (fsr_setup(v)) fprintf(stderr, "[vk] upscaler: FSR 1 on (sharpness %.2f) %ux%u -> %ux%u\n", fsr_sharpness(), v->gw, v->gh, v->ww, v->wh);
            else { fprintf(stderr, "[vk] upscaler: FSR 1 setup failed, staying on the linear blit\n"); fsr_destroy(v); }
        } else { fsr_destroy(v); fprintf(stderr, "[vk] upscaler: linear blit\n"); }
    }
    if (v->fsr) rt_fsr_rcas_consts(v->rcas_c, fsr_sharpness());
}
/* Frame capture for debugging (wzm_shot.flag next to wzm.exe, see main.c): the game's next presented frame, at its render
 * size, is copied into a host-visible buffer and written to shot_<n>.bmp. Only 8-bit RGBA/BGRA swapchains. */
volatile int rt_shot_request;
static void *shot_dev; static uint64_t shot_fence;
static uint64_t shot_buf, shot_mem; static void *shot_ptr; static uint32_t shot_w, shot_h, shot_fmt; static int shot_pending;
static int shot_record(VSwap *v, void *cmd, uint32_t i) {   /* vk_mu held; 1 = copy recorded */
    void *dev = v->dev;
    if (!(v->fmt == 37 || v->fmt == 43 || v->fmt == 44 || v->fmt == 50)) { fprintf(stderr, "[shot] swapchain format %u not supported\n", v->fmt); return 0; }
    uint64_t size = (uint64_t)v->gw * v->gh * 4;
    uint8_t bi[56]; memset(bi, 0, sizeof bi); *(int32_t *)bi = 12; *(uint64_t *)(bi + 24) = size; *(uint32_t *)(bi + 32) = 2;   /* TRANSFER_DST */
    if (((PFN_Create)VKF("vkCreateBuffer"))(dev, bi, NULL, &shot_buf) != 0) return 0;
    uint64_t rq[3]; ((void (*)(void *, uint64_t, void *))VKF("vkGetBufferMemoryRequirements"))(dev, shot_buf, rq);
    int t = mem_type((uint32_t)rq[2], 2 | 4 | 8); if (t < 0) t = mem_type((uint32_t)rq[2], 2 | 4);   /* host-visible, coherent (cached if possible) */
    uint8_t ai[32]; memset(ai, 0, sizeof ai); *(int32_t *)ai = 5; *(uint64_t *)(ai + 16) = rq[0]; *(uint32_t *)(ai + 24) = (uint32_t)t;
    if (t < 0 || ((PFN_Create)VKF("vkAllocateMemory"))(dev, ai, NULL, &shot_mem) != 0) { ((void (*)(void *, uint64_t, void *))VKF("vkDestroyBuffer"))(dev, shot_buf, NULL); shot_buf = 0; return 0; }
    ((VkResult (*)(void *, uint64_t, uint64_t, uint64_t))VKF("vkBindBufferMemory"))(dev, shot_buf, shot_mem, 0);
    ((VkResult (*)(void *, uint64_t, uint64_t, uint64_t, uint32_t, void **))VKF("vkMapMemory"))(dev, shot_mem, 0, ~0ull, 0, &shot_ptr);
    barrier(cmd, v->virt[i], 0x100, 0x800, 1000001002, 6, 0x10000, 0x1000);   /* PRESENT_SRC -> TRANSFER_SRC */
    uint8_t r[56]; memset(r, 0, sizeof r);
    *(uint32_t *)(r + 16) = 1; *(uint32_t *)(r + 28) = 1; *(uint32_t *)(r + 44) = v->gw; *(uint32_t *)(r + 48) = v->gh; *(uint32_t *)(r + 52) = 1;
    ((void (*)(void *, uint64_t, uint32_t, uint64_t, uint32_t, void *))VKF("vkCmdCopyImageToBuffer"))(cmd, v->virt[i], 6, shot_buf, 1, r);
    barrier(cmd, v->virt[i], 0x800, 0x100, 6, 1000001002, 0x1000, 0x1000);    /* back to PRESENT_SRC */
    shot_w = v->gw; shot_h = v->gh; shot_fmt = v->fmt;
    return 1;
}
static void shot_write(void *dev, uint64_t fence);
/* frame capture when the game presents its own swapchain image (no scaling): our command buffer copies the image after
 * the game's rendering (it waits for the present's semaphores) and the present then waits for it */
static uint64_t pshot_pool, pshot_fence, pshot_sem; static void *pshot_cmd; static uint32_t pshot_family = ~0u;
static int plain_shot(uint64_t queue, uint8_t *pi, uint64_t *sem_out) {   /* 1 = recorded and submitted; pi gets our semaphore */
    void *dev = plain_dev; uint32_t nsc = *(uint32_t *)(pi + 32);
    const uint64_t *scs = (const uint64_t *)(uintptr_t)*(uint64_t *)(pi + 40); const uint32_t *idx = (const uint32_t *)(uintptr_t)*(uint64_t *)(pi + 48);
    if (!dev || !plain_src || nsc < 1 || scs[0] != plain_sc) { fprintf(stderr, "[shot] this swapchain cannot be captured\n"); return 0; }
    if (!(plain_fmt == 37 || plain_fmt == 43 || plain_fmt == 44 || plain_fmt == 50)) { fprintf(stderr, "[shot] swapchain format %u not supported\n", plain_fmt); return 0; }
    uint32_t fam = 0; for (int k = 0; k < ndev_queues; k++) if (dev_queues[k] == queue) fam = dev_queue_fam[k];
    if (pshot_family != fam) {
        uint8_t pci[24]; memset(pci, 0, sizeof pci); *(int32_t *)pci = 39; *(uint32_t *)(pci + 16) = 2; *(uint32_t *)(pci + 20) = fam;
        if (((PFN_Create)VKF("vkCreateCommandPool"))(dev, pci, NULL, &pshot_pool) != 0) return 0;
        uint8_t ca[32]; memset(ca, 0, sizeof ca); *(int32_t *)ca = 40; *(uint64_t *)(ca + 16) = pshot_pool; *(uint32_t *)(ca + 28) = 1;
        if (((VkResult (*)(void *, void *, void **))VKF("vkAllocateCommandBuffers"))(dev, ca, &pshot_cmd) != 0) return 0;
        uint8_t fi[24]; memset(fi, 0, sizeof fi); *(int32_t *)fi = 8;
        uint8_t si[24]; memset(si, 0, sizeof si); *(int32_t *)si = 9;
        if (((PFN_Create)VKF("vkCreateFence"))(dev, fi, NULL, &pshot_fence) != 0 || ((PFN_Create)VKF("vkCreateSemaphore"))(dev, si, NULL, &pshot_sem) != 0) return 0;
        pshot_family = fam;
    }
    uint32_t n = 0; ((VkResult (*)(void *, uint64_t, uint32_t *, uint64_t *))VKF("vkGetSwapchainImagesKHR"))(dev, plain_sc, &n, NULL);
    uint64_t imgs[16]; if (n > 16) n = 16; ((VkResult (*)(void *, uint64_t, uint32_t *, uint64_t *))VKF("vkGetSwapchainImagesKHR"))(dev, plain_sc, &n, imgs);
    if (idx[0] >= n) return 0;
    VSwap tmp; memset(&tmp, 0, sizeof tmp); tmp.dev = dev; tmp.gw = plain_w; tmp.gh = plain_h; tmp.fmt = plain_fmt; tmp.virt[0] = imgs[idx[0]];
    ((VkResult (*)(void *, uint32_t))VKF("vkResetCommandBuffer"))(pshot_cmd, 0);
    uint8_t bi[32]; memset(bi, 0, sizeof bi); *(int32_t *)bi = 42; *(uint32_t *)(bi + 16) = 1;
    ((VkResult (*)(void *, void *))VKF("vkBeginCommandBuffer"))(pshot_cmd, bi);
    if (!shot_record(&tmp, pshot_cmd, 0)) { ((VkResult (*)(void *))VKF("vkEndCommandBuffer"))(pshot_cmd); return 0; }
    ((VkResult (*)(void *))VKF("vkEndCommandBuffer"))(pshot_cmd);
    uint32_t nw = *(uint32_t *)(pi + 16); uint32_t *stages = calloc(nw ? nw : 1, 4);
    for (uint32_t k = 0; k < nw; k++) stages[k] = 0x1000;
    uint8_t sub[72]; memset(sub, 0, sizeof sub);
    *(int32_t *)sub = 4; *(uint32_t *)(sub + 16) = nw; *(uint64_t *)(sub + 24) = *(uint64_t *)(pi + 24); *(uint64_t *)(sub + 32) = (uint64_t)(uintptr_t)stages;
    *(uint32_t *)(sub + 40) = 1; *(uint64_t *)(sub + 48) = (uint64_t)(uintptr_t)&pshot_cmd; *(uint32_t *)(sub + 56) = 1; *(uint64_t *)(sub + 64) = (uint64_t)(uintptr_t)&pshot_sem;
    VkResult sr = ((VkResult (*)(uint64_t, uint32_t, void *, uint64_t))VKF("vkQueueSubmit"))(queue, 1, sub, pshot_fence);
    free(stages);
    if (sr != 0) { fprintf(stderr, "[shot] submit failed (%d)\n", sr); return 0; }
    *sem_out = pshot_sem; *(uint32_t *)(pi + 16) = 1; *(uint64_t *)(pi + 24) = (uint64_t)(uintptr_t)sem_out;
    shot_write(dev, pshot_fence);
    ((VkResult (*)(void *, uint32_t, uint64_t *))VKF("vkResetFences"))(dev, 1, &pshot_fence);
    return 1;
}
static void shot_write(void *dev, uint64_t fence) {   /* after the submit: wait, write the BMP, free */
    ((VkResult (*)(void *, uint32_t, uint64_t *, uint32_t, uint64_t))VKF("vkWaitForFences"))(dev, 1, &fence, 1, 5000000000ull);
    static int n = 0; char name[64]; snprintf(name, sizeof name, "shot_%d.bmp", n++);
    FILE *f = fopen(name, "wb");
    if (f && shot_ptr) {
        uint32_t w = shot_w, h = shot_h, row = w * 3, pad = (4 - row % 4) % 4, img = (row + pad) * h;
        uint8_t hd[54]; memset(hd, 0, sizeof hd); hd[0] = 'B'; hd[1] = 'M'; *(uint32_t *)(hd + 2) = 54 + img; *(uint32_t *)(hd + 10) = 54;
        *(uint32_t *)(hd + 14) = 40; *(int32_t *)(hd + 18) = (int32_t)w; *(int32_t *)(hd + 22) = -(int32_t)h; *(uint16_t *)(hd + 26) = 1; *(uint16_t *)(hd + 28) = 24; *(uint32_t *)(hd + 34) = img;
        fwrite(hd, 1, 54, f);
        int bgra = shot_fmt == 44 || shot_fmt == 50; uint8_t *line = malloc(row + pad + 4); memset(line, 0, row + pad + 4);
        for (uint32_t y = 0; y < h; y++) {
            const uint8_t *p = (const uint8_t *)shot_ptr + (size_t)y * w * 4;
            for (uint32_t x = 0; x < w; x++) { uint8_t r0 = p[4 * x], g0 = p[4 * x + 1], b0 = p[4 * x + 2];
                if (bgra) { line[3 * x] = r0; line[3 * x + 1] = g0; line[3 * x + 2] = b0; } else { line[3 * x] = b0; line[3 * x + 1] = g0; line[3 * x + 2] = r0; } }
            fwrite(line, 1, row + pad, f);
        }
        free(line);
        fprintf(stderr, "[shot] %s written (%ux%u)\n", name, w, h);
    }
    if (f) fclose(f);
    ((void (*)(void *, uint64_t))VKF("vkUnmapMemory"))(dev, shot_mem);
    ((void (*)(void *, uint64_t, void *))VKF("vkDestroyBuffer"))(dev, shot_buf, NULL); ((void (*)(void *, uint64_t, void *))VKF("vkFreeMemory"))(dev, shot_mem, NULL);
    shot_buf = 0; shot_mem = 0; shot_ptr = NULL;
}
static void pcfg_present(uint64_t queue, uint8_t *pi, VkResult (*host_present)(uint64_t, void *));   /* [pcfg] */
static void lb_clear(void *cmd, uint64_t img) {   /* img in TRANSFER_DST layout: black, then ready for the blit */
    uint32_t col[4] = { 0, 0, 0, 0 }, rng[5] = { 1, 0, 1, 0, 1 };   /* VkClearColorValue; VkImageSubresourceRange: color, mip 0 (1), layer 0 (1) */
    ((void (*)(void *, uint64_t, uint32_t, const void *, uint32_t, const void *))VKF("vkCmdClearColorImage"))(cmd, img, 7, col, 1, rng);
    barrier(cmd, img, 0x1000, 0x1000, 7, 7, 0x1000, 0x1000);
}
static void h_queue_present(Ctx *c) {   /* (queue, pPresentInfo) */
    img_presented(P(1));
    tr_frame();
    rt_hitch_frame();
    { pthread_mutex_lock(&fr_mu); double now = mono();
      if (fr_last) { fr_ring[fr_ring_pos++ & 255] = (float)((now - fr_last) * 1000.0); }
      for (int k = 0; k < 3; k++) { if (fr_last) { double dt = now - fr_last; fr_sum_dt[k] += dt; if (dt > fr_max_dt[k]) fr_max_dt[k] = dt; }
          if (!fr_t0[k]) fr_t0[k] = now; fr_win[k]++; }
      fr_last = now; fr_total++; pthread_mutex_unlock(&fr_mu); }
    uint8_t pi[64]; memcpy(pi, P(1), 64);
    pcfg_present(A(0), pi, (VkResult (*)(uint64_t, void *))ENT()->host);   /* [pcfg] the generated frame first */
    uint32_t nsc = *(uint32_t *)(pi + 32);
    const uint64_t *scs = (const uint64_t *)(uintptr_t)*(uint64_t *)(pi + 40); const uint32_t *idx = (const uint32_t *)(uintptr_t)*(uint64_t *)(pi + 48);
    void *cmds[8]; int ncmd = 0; uint64_t signal = 0, fence = 0; uint8_t *busy = NULL; uint32_t rw0 = 0, rh0 = 0;
    pthread_mutex_lock(&vk_mu);
    if (nsc && scs[0] == plain_sc) { rw0 = plain_w; rh0 = plain_h; }
    for (uint32_t s = 0; s < nsc && ncmd < 8; s++) {
        VSwap *v = vswap_find(scs[s]); if (!v) continue;
        pthread_mutex_lock(&astc_mu); uintptr_t fam = (uintptr_t)hm_get(&m_queue_family, A(0)); pthread_mutex_unlock(&astc_mu);
        if (!vswap_prepare(v, fam ? (uint32_t)(fam - 1) : 0)) continue;
        uint32_t i = idx[s]; if (i >= v->n) continue;
        gfx_live(v);
        void *dev = v->dev;
        if (v->busy[i]) ((VkResult (*)(void *, uint32_t, uint64_t *, uint32_t, uint64_t))VKF("vkWaitForFences"))(dev, 1, &v->fence[i], 1, ~0ull);   /* after a submit that failed (memory full) this waited for ever */
        v->busy[i] = 0;
        ((VkResult (*)(void *, uint32_t, uint64_t *))VKF("vkResetFences"))(dev, 1, &v->fence[i]);
        void *cmd = v->cmd[i];
        ((VkResult (*)(void *, uint32_t))VKF("vkResetCommandBuffer"))(cmd, 0);
        uint8_t bi[32]; memset(bi, 0, sizeof bi); *(int32_t *)bi = 42; *(uint32_t *)(bi + 16) = 1;   /* ONE_TIME_SUBMIT */
        ((VkResult (*)(void *, void *))VKF("vkBeginCommandBuffer"))(cmd, bi);
        if (rt_shot_request && !shot_pending && shot_record(v, cmd, i)) { shot_pending = 1; rt_shot_request = 0; shot_dev = dev; shot_fence = v->fence[i]; }
        int32_t lb[4]; int bars = lb_rect(v->ww, v->wh, lb);                         /* F11: the game's shape in the real window */
        if (s == 0) { rw0 = v->ww; rh0 = v->wh; }
        if (v->fsr && !bars) { fsr_record(v, cmd, i); goto recorded; }
        barrier(cmd, v->virt[i], 0x100, 0x800, 1000001002, 6, 0x10000, 0x1000);    /* PRESENT_SRC -> TRANSFER_SRC */
        barrier(cmd, v->real[i], 0, 0x1000, 0, 7, 0x1000, 0x1000);                 /* UNDEFINED -> TRANSFER_DST */
        if (bars) lb_clear(cmd, v->real[i]);
        /* VkImageBlit: srcSubresource 0, srcOffsets[2] 16, dstSubresource 40, dstOffsets[2] 56 (80 bytes) */
        uint8_t r[80]; memset(r, 0, sizeof r);
        *(uint32_t *)r = 1; *(uint32_t *)(r + 12) = 1; *(int32_t *)(r + 28) = (int32_t)v->gw; *(int32_t *)(r + 32) = (int32_t)v->gh; *(int32_t *)(r + 36) = 1;
        *(uint32_t *)(r + 40) = 1; *(uint32_t *)(r + 52) = 1; *(int32_t *)(r + 56) = lb[0]; *(int32_t *)(r + 60) = lb[1];
        *(int32_t *)(r + 68) = lb[2]; *(int32_t *)(r + 72) = lb[3]; *(int32_t *)(r + 76) = 1;
        ((void (*)(void *, uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, void *, uint32_t))VKF("vkCmdBlitImage"))(cmd, v->virt[i], 6, v->real[i], 7, 1, r, 1 /* LINEAR */);
        barrier(cmd, v->virt[i], 0x800, 0, 6, 1000001002, 0x1000, 0x2000);         /* back to PRESENT_SRC for the game */
        barrier(cmd, v->real[i], 0x1000, 0, 7, 1000001002, 0x1000, 0x2000);        /* TRANSFER_DST -> PRESENT_SRC */
    recorded:
        if (s == 0 && rt_overlay_vk_visible()) {
            OvVkFns ovf = { get_export, mem_type };
            rt_overlay_vk_record(&ovf, dev, v->sc, v->real, v->n, i, v->ww, v->wh, v->real_fmt ? v->real_fmt : v->fmt, cmd);
        }
        ((VkResult (*)(void *))VKF("vkEndCommandBuffer"))(cmd);
        cmds[ncmd++] = cmd; if (!signal) { signal = v->sem[i]; fence = v->fence[i]; busy = &v->busy[i]; *busy = 1; }
    }
    pthread_mutex_unlock(&vk_mu);
    void *shot_dev_now = NULL; uint64_t shot_fence_now = 0;
    if (shot_pending == 1) { shot_pending = 2; shot_dev_now = shot_dev; shot_fence_now = shot_fence; }
    if (ncmd) {
        /* our blits wait for the game's rendering (its present semaphores); the present waits for our blits */
        uint32_t nw = *(uint32_t *)(pi + 16); uint32_t *stages = calloc(nw ? nw : 1, 4);
        for (uint32_t k = 0; k < nw; k++) stages[k] = 0x1000 | 0x800;              /* TRANSFER + COMPUTE (FSR) */
        uint8_t si[72]; memset(si, 0, sizeof si);
        *(int32_t *)si = 4; *(uint32_t *)(si + 16) = nw; *(uint64_t *)(si + 24) = *(uint64_t *)(pi + 24); *(uint64_t *)(si + 32) = (uint64_t)(uintptr_t)stages;
        *(uint32_t *)(si + 40) = (uint32_t)ncmd; *(uint64_t *)(si + 48) = (uint64_t)(uintptr_t)cmds; *(uint32_t *)(si + 56) = 1; *(uint64_t *)(si + 64) = (uint64_t)(uintptr_t)&signal;
        VkResult sr = ((VkResult (*)(uint64_t, uint32_t, void *, uint64_t))VKF("vkQueueSubmit"))(A(0), 1, si, fence);
        free(stages);
        if (sr != 0) { *busy = 0; static int nw2 = 0; if (nw2++ < 5) fprintf(stderr, "[vk] scaled present: submit failed (%d)\n", sr); }
        else { *(uint32_t *)(pi + 16) = 1; *(uint64_t *)(pi + 24) = (uint64_t)(uintptr_t)&signal; }
    }
    if (shot_dev_now) { if (ncmd) shot_write(shot_dev_now, shot_fence_now); shot_pending = 0; }
    static uint64_t pshot_wait;
    if (rt_shot_request && !ncmd) { rt_shot_request = 0; pthread_mutex_lock(&vk_mu); plain_shot(A(0), pi, &pshot_wait); pthread_mutex_unlock(&vk_mu); }
    /* Plain-swapchain overlay compositing when VSwap is not active (e.g. unscaled RGBA8 on Linux/Windows) */
    static uint64_t pov_pool, pov_fence, pov_sem, pov_wait;
    static void *pov_cmd;
    static uint32_t pov_family = ~0u;
    if (!ncmd && rt_overlay_vk_visible() && plain_dev && nsc >= 1 && scs[0] == plain_sc) {
        pthread_mutex_lock(&vk_mu);
        uint32_t fam = 0; for (int k = 0; k < ndev_queues; k++) if (dev_queues[k] == A(0)) fam = dev_queue_fam[k];
        if (pov_family != fam) {
            uint8_t pci[24]; memset(pci, 0, sizeof pci); *(int32_t *)pci = 39; *(uint32_t *)(pci + 16) = 2; *(uint32_t *)(pci + 20) = fam;
            if (((PFN_Create)VKF("vkCreateCommandPool"))(plain_dev, pci, NULL, &pov_pool) == 0) {
                uint8_t ca[32]; memset(ca, 0, sizeof ca); *(int32_t *)ca = 40; *(uint64_t *)(ca + 16) = pov_pool; *(uint32_t *)(ca + 28) = 1;
                uint8_t fi[24]; memset(fi, 0, sizeof fi); *(int32_t *)fi = 8; *(uint32_t *)(fi + 16) = 1; /* SIGNALED */
                uint8_t si2[24]; memset(si2, 0, sizeof si2); *(int32_t *)si2 = 9;
                if (((VkResult (*)(void *, void *, void **))VKF("vkAllocateCommandBuffers"))(plain_dev, ca, &pov_cmd) == 0 &&
                    ((PFN_Create)VKF("vkCreateFence"))(plain_dev, fi, NULL, &pov_fence) == 0 &&
                    ((PFN_Create)VKF("vkCreateSemaphore"))(plain_dev, si2, NULL, &pov_sem) == 0) {
                    pov_family = fam;
                }
            }
        }
        if (pov_family == fam && pov_cmd) {
            uint32_t ni = 0; ((VkResult (*)(void *, uint64_t, uint32_t *, uint64_t *))VKF("vkGetSwapchainImagesKHR"))(plain_dev, plain_sc, &ni, NULL);
            uint64_t imgs[16]; if (ni > 16) ni = 16;
            ((VkResult (*)(void *, uint64_t, uint32_t *, uint64_t *))VKF("vkGetSwapchainImagesKHR"))(plain_dev, plain_sc, &ni, imgs);
            if (idx[0] < ni) {
                ((VkResult (*)(void *, uint32_t, uint64_t *, uint32_t, uint64_t))VKF("vkWaitForFences"))(plain_dev, 1, &pov_fence, 1, ~0ull);
                ((VkResult (*)(void *, uint32_t, uint64_t *))VKF("vkResetFences"))(plain_dev, 1, &pov_fence);
                ((VkResult (*)(void *, uint32_t))VKF("vkResetCommandBuffer"))(pov_cmd, 0);
                uint8_t bi[32]; memset(bi, 0, sizeof bi); *(int32_t *)bi = 42; *(uint32_t *)(bi + 16) = 1;
                ((VkResult (*)(void *, void *))VKF("vkBeginCommandBuffer"))(pov_cmd, bi);
                OvVkFns ovf = { get_export, mem_type };
                int ok = rt_overlay_vk_record(&ovf, plain_dev, plain_sc, imgs, ni, idx[0], plain_w, plain_h, plain_fmt, pov_cmd);
                ((VkResult (*)(void *))VKF("vkEndCommandBuffer"))(pov_cmd);
                if (ok) {
                    uint32_t nw = *(uint32_t *)(pi + 16); uint32_t *st = calloc(nw ? nw : 1, 4);
                    for (uint32_t k = 0; k < nw; k++) st[k] = 0x1000 | 0x400;
                    uint8_t sub[72]; memset(sub, 0, sizeof sub);
                    *(int32_t *)sub = 4; *(uint32_t *)(sub + 16) = nw; *(uint64_t *)(sub + 24) = *(uint64_t *)(pi + 24); *(uint64_t *)(sub + 32) = (uint64_t)(uintptr_t)st;
                    *(uint32_t *)(sub + 40) = 1; *(uint64_t *)(sub + 48) = (uint64_t)(uintptr_t)&pov_cmd; *(uint32_t *)(sub + 56) = 1; *(uint64_t *)(sub + 64) = (uint64_t)(uintptr_t)&pov_sem;
                    VkResult sr = ((VkResult (*)(uint64_t, uint32_t, void *, uint64_t))VKF("vkQueueSubmit"))(A(0), 1, sub, pov_fence);
                    free(st);
                    if (sr == 0) { pov_wait = pov_sem; *(uint32_t *)(pi + 16) = 1; *(uint64_t *)(pi + 24) = (uint64_t)(uintptr_t)&pov_wait; }
                }
            }
        }
        pthread_mutex_unlock(&vk_mu);
    }
    VkResult pr = ((VkResult (*)(uint64_t, void *))ENT()->host)(A(0), pi);
    {   /* Window resized or F11 fullscreen toggled: if the swapchain still has the old size, report OUT_OF_DATE
         * so the game recreates the swapchain and VSwap scales to the new client area. */
        extern int rt_window_resize_gen(void); extern void rt_window_client_size(int *, int *);
        static int seen_gen, last_cw, last_ch, forced; int g = rt_window_resize_gen();
        int cw = 0, ch = 0; rt_window_client_size(&cw, &ch);
        if (g != seen_gen || cw != last_cw || ch != last_ch) { seen_gen = g; last_cw = cw; last_ch = ch; forced = 0; }
        if (g && (pr == 0 || pr == 1000001003) && rw0 && forced < 60) {
            if (cw > 0 && ch > 0 && ((int)rw0 != cw || (int)rh0 != ch)) {
                if (!forced) { fprintf(stderr, "[vk] window now %dx%d, swapchain %ux%u: out of date, the game makes a new one\n", cw, ch, rw0, rh0); fflush(stderr); }
                forced++; pr = (VkResult)-1000001004;   /* VK_ERROR_OUT_OF_DATE_KHR */
            }
        }
    }
    RET(pr);
}

/* ======================= pipeline cache on disk =======================
 * The game compiles hundreds of pipelines at start-up ("Compiling shaders to optimize performance"). All pipeline
 * creation without a cache (the game passes none for some) goes through one cache of ours, whose contents are saved to pipeline_cache.bin next to wzm.exe and given back to the driver on the next start
 * (drivers check the header -- GPU, driver version -- and ignore data that does not fit). WZM_PIPELINE_CACHE=0 off. */
static uint64_t g_pcache; static void *g_pcache_dev;
static uint64_t game_caches[16]; static void *game_cache_devs[16]; static int ngame_caches;
static long long pl_count; static double pl_secs; static size_t pc_loaded, game_pc_loaded;
static int pcache_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("WZM_PIPELINE_CACHE"); on = e ? strcmp(e, "0") != 0 : atoi(rt_setting("graphics", "pipeline_cache", "1")) != 0; } return on; }
#ifdef __APPLE__
static void pso_init(void *dev) {
    PsoDriver d = { VKF("vkCreatePipelineCache"), VKF("vkMergePipelineCaches"), VKF("vkCreateGraphicsPipelines"), VKF("vkCreateComputePipelines"), VKF("vkDestroyPipelineCache"), VKF("vkDestroyPipeline") };
    rt_pso_init(dev, &d);
}
#define CACHE_FLAGS PSO_CACHE_MERGE_SYNC
#else
#define CACHE_FLAGS 0u
#endif
static uint64_t pcache_get(void *dev) {   /* vk_mu held */
    if (g_pcache || !pcache_on() || !dev) return g_pcache;
    FILE *f = fopen("pipeline_cache.bin", "rb"); void *data = NULL; size_t n = 0;
    if (f) { fseek(f, 0, SEEK_END); long L = ftell(f); fseek(f, 0, SEEK_SET); if (L > 0) { data = malloc((size_t)L); n = fread(data, 1, (size_t)L, f); } fclose(f); }
    /* VkPipelineCacheCreateInfo: sType 17, pNext, flags 16, initialDataSize 24, pInitialData 32 (40 bytes) */
    uint8_t ci[40]; memset(ci, 0, sizeof ci); *(int32_t *)ci = 17; *(uint32_t *)(ci + 16) = CACHE_FLAGS; *(uint64_t *)(ci + 24) = n; *(uint64_t *)(ci + 32) = (uint64_t)(uintptr_t)data;
    VkResult r = ((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreatePipelineCache"))(dev, ci, NULL, &g_pcache);
    if (r != 0 && n) {
        fprintf(stderr, "[pcache] vkCreatePipelineCache with %zu KB from pipeline_cache.bin failed (%d), retrying empty\n", n >> 10, (int)r);
        *(uint64_t *)(ci + 24) = 0; *(uint64_t *)(ci + 32) = 0; r = ((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreatePipelineCache"))(dev, ci, NULL, &g_pcache); n = 0; }
    free(data);
    if (r != 0) {
        static int nfail;   /* every later pipeline creation tries again */
        if (nfail < 25) { nfail++; fprintf(stderr, "[pcache] vkCreatePipelineCache with an empty cache failed (%d), pipelines are built without one\n", (int)r); }
        g_pcache = 0; return 0; }
    g_pcache_dev = dev; pc_loaded = n;
    fprintf(stderr, "[pcache] pipeline cache %s (%zu KB from pipeline_cache.bin)\n", n ? "loaded" : "started empty", n >> 10);
    return g_pcache;
}
static pthread_mutex_t pc_save_mu = PTHREAD_MUTEX_INITIALIZER;   /* one save at a time, and none of a cache that is being destroyed. Not vk_mu: reading the whole cache back takes long and the render thread needs that one */
static void *pcache_read(void *dev, uint64_t cache, size_t *n) {   /* the whole cache, or NULL; the caller frees it */
    VkResult (*get)(void *, uint64_t, size_t *, void *) = (VkResult (*)(void *, uint64_t, size_t *, void *))VKF("vkGetPipelineCacheData");
    void *data = NULL; VkResult r;
    do {
        free(data); data = NULL;
        if ((r = get(dev, cache, n, NULL)) == 0) { data = malloc(*n); r = get(dev, cache, n, data); }
    } while (r == 5);   /* VK_INCOMPLETE: it grew between the two calls */
    if (r) { free(data); data = NULL; }
    return data;
}
static void pl_refresh(void) {   /* fr_mu held; deferred builds finish outside h_create_pipelines */
#ifdef __APPLE__
    pl_count = rt_pso_built(&pl_secs);
#endif
}
static void pcache_save(void) {
    if (!pcache_on()) return;
    pthread_mutex_lock(&fr_mu); pl_refresh(); pthread_mutex_unlock(&fr_mu);
    static long long saved_pl = -1; if (pl_count == saved_pl) return;   /* nothing new since the last save */
#ifdef __APPLE__
    if (rt_pso_loading()) return;   /* the file has more in it than the cache so far */
#endif
    pthread_mutex_lock(&vk_mu);
    uint64_t target = ngame_caches ? game_caches[0] : g_pcache;
    void *target_dev = ngame_caches ? game_cache_devs[0] : g_pcache_dev;
    pthread_mutex_unlock(&vk_mu);
    if (!target) return;
    long long cur_pl = pl_count;
#ifdef __APPLE__
    rt_pso_collect(target);
#endif
    size_t n = 0; void *data = pcache_read(target_dev, target, &n);
    if (!data) return;
    static size_t last_saved;
    int persisted = 1;
    if (n && n != last_saved) {
        persisted = 0;
        FILE *f = fopen("pipeline_cache.bin.part", "wb");
        if (f) {
            size_t w = fwrite(data, 1, n, f);
            int c_ok = (fclose(f) == 0);
            if (w == n && c_ok) {
#ifdef _WIN32
                remove("pipeline_cache.bin");
#endif
                if (rename("pipeline_cache.bin.part", "pipeline_cache.bin") == 0) {
                    last_saved = n;
                    persisted = 1;
                    fprintf(stderr, "[pcache] saved %zu KB (%lld pipelines built this run, %.1f s spent building)\n",
                            n >> 10, cur_pl, pl_secs);
                }
            }
            if (!persisted) remove("pipeline_cache.bin.part");
        }
    }
    free(data);
    if (persisted) saved_pl = cur_pl;
}
void rt_pcache_save(void) { pthread_mutex_lock(&pc_save_mu); pcache_save(); pthread_mutex_unlock(&pc_save_mu); }
static const char *game_pc_state = "not requested";
const char *rt_pcache_game_state(void) { return __atomic_load_n(&game_pc_state, __ATOMIC_ACQUIRE); }
/* A cache file or the game's own copy is only useful if this driver wrote it (VkPipelineCacheHeaderVersionOne). */
static int pcache_fits(const uint8_t *d, size_t n) {
    static uint8_t pp[1024];   /* VkPhysicalDeviceProperties: vendorID 8, deviceID 12, pipelineCacheUUID 276 */
    ((void (*)(void *, void *))get_export("vkGetPhysicalDeviceProperties"))(last_phys, pp);
    return n > 32 && !memcmp(d + 8, pp + 8, 8) && !memcmp(d + 16, pp + 276, 16);
}
/* The game writes its own copy (pipeline_cache.psob) rarely, so pipeline_cache.bin usually knows more: the larger one
 * of those that fit is used. */
static void h_create_pipeline_cache(Ctx *c) {   /* (device, pCreateInfo, pAllocator, pCache) */
    uint8_t ci[40]; memcpy(ci, P(1), 40); *(uint32_t *)(ci + 16) |= CACHE_FLAGS;
    size_t own = *(uint64_t *)(ci + 24), n = 0; const uint8_t *own_data = *(const uint8_t **)(ci + 32);
    __atomic_store_n(&game_pc_state, "in vkCreatePipelineCache", __ATOMIC_RELEASE);
    fprintf(stderr, "[pcache] the game creates a pipeline cache (%zu bytes of its own data)\n", own);
    if (own && !pcache_fits(own_data, own)) { fprintf(stderr, "[pcache] the game's data is from another driver or system version: not used\n"); own = 0; }
    uint8_t *data = NULL;
    FILE *f = pcache_on() ? fopen("pipeline_cache.bin", "rb") : NULL;
    if (f) {
        fseek(f, 0, SEEK_END); long L = ftell(f); fseek(f, 0, SEEK_SET);
        if (L > 0) { data = malloc((size_t)L); n = fread(data, 1, (size_t)L, f); }
        fclose(f);
        if (!pcache_fits(data, n)) { fprintf(stderr, "[pcache] pipeline_cache.bin is from another driver or system version: not used\n"); n = 0; }
    }
    if (n > own) game_pc_loaded = 0, pc_loaded = n;
    else { game_pc_loaded = own; free(data); data = NULL; if (own) { data = malloc(own); memcpy(data, own_data, own); } n = own; }
#ifdef __APPLE__
    *(uint64_t *)(ci + 24) = 0; *(uint64_t *)(ci + 32) = 0;   /* filled in the background by rt_pso_load */
#else
    *(uint64_t *)(ci + 24) = n; *(uint64_t *)(ci + 32) = (uint64_t)(uintptr_t)data;
#endif
    VkResult r = ((VkResult (*)(void *, void *, void *, void *))ENT()->host)(P(0), ci, NULL, P(3));
    if (r != 0) fprintf(stderr, "[pcache] vkCreatePipelineCache failed (%d) with %zu KB\n", (int)r, n >> 10);
    __atomic_store_n(&game_pc_state, r == 0 ? "created" : "failed", __ATOMIC_RELEASE);
#ifdef __APPLE__
    if (r == 0 && n) { rt_pso_load(ld64(A(3)), data, n); data = NULL; }
#endif
    free(data);
    if (r == 0) {
        pthread_mutex_lock(&vk_mu);
        if (ngame_caches < 16) { game_caches[ngame_caches] = ld64(A(3)); game_cache_devs[ngame_caches] = P(0); ngame_caches++; }
        pthread_mutex_unlock(&vk_mu);
        if (n) fprintf(stderr, "[pcache] %zu KB of cached shaders from %s\n", n >> 10, game_pc_loaded ? "the game's own file" : "pipeline_cache.bin");
    }
    RET(r);
}
static void h_destroy_pipeline_cache(Ctx *c) {   /* (device, cache, pAllocator) */
#ifdef __APPLE__
    rt_pso_drain();
#endif
    pthread_mutex_lock(&pc_save_mu);
    pcache_save();                               /* while the cache still exists */
    pthread_mutex_lock(&vk_mu);
    for (int i = 0; i < ngame_caches; i++) if (game_caches[i] == A(1)) {
        game_caches[i] = game_caches[--ngame_caches];
        game_cache_devs[i] = game_cache_devs[ngame_caches];
        break;
    }
    pthread_mutex_unlock(&vk_mu);
    ((void (*)(void *, uint64_t, void *))ENT()->host)(P(0), A(1), NULL);
    pthread_mutex_unlock(&pc_save_mu);
}
/* diagnostics: vertex attribute formats the GPU cannot fetch from vertex buffers (mobile drivers accept some packed /
 * 3-component formats that desktop GPUs do not: such attributes read garbage) */
static void vtx_formats_check(const uint8_t *ci_arr, uint32_t n) {
    static uint32_t seen[64]; static int nseen; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    void (*fp)(void *, uint32_t, void *) = (void (*)(void *, uint32_t, void *))get_export("vkGetPhysicalDeviceFormatProperties");
    if (!ci_arr || !n || *(const int32_t *)ci_arr != 28) return;      /* only VkGraphicsPipelineCreateInfo arrays (144-byte stride) */
    for (uint32_t k = 0; k < n; k++) {
        const uint8_t *ci = ci_arr + 144ull * k;
        if (*(const int32_t *)ci != 28) continue;
        const uint8_t *vi = (const uint8_t *)(uintptr_t)*(const uint64_t *)(ci + 32); if (!vi) continue;
        uint32_t na = *(const uint32_t *)(vi + 32); const uint8_t *at = (const uint8_t *)(uintptr_t)*(const uint64_t *)(vi + 40);
        for (uint32_t a = 0; at && a < na; a++) {
            uint32_t f = *(const uint32_t *)(at + 16 * a + 8);
            pthread_mutex_lock(&mu);
            int known = 0; for (int i = 0; i < nseen; i++) if (seen[i] == f) known = 1;
            if (!known && nseen < 64) seen[nseen++] = f;
            pthread_mutex_unlock(&mu);
            if (known || !fp || !last_phys) continue;
            uint32_t props[3] = { 0, 0, 0 }; fp(last_phys, f, props);
            fprintf(stderr, "[vk] vertex attribute format %u: %s\n", f, (props[2] & 0x40) ? "supported" : "NOT SUPPORTED for vertex buffers on this GPU");
        }
    }
}
static long long pl_bias_static, pl_bias_dynamic;
/* Dynamic states declared by graphics pipelines vs the vkCmdSet* calls the game makes: a state that is declared dynamic
 * but never set has undefined values (the depth bias was one). wzm_dynstate.flag writes the tally to the log. */
static struct { uint32_t st; long long n; } dyn_hist[64]; static int dyn_nhist; static long long dyn_pipes;
static void dyn_tally(const uint8_t *cis, uint32_t n) {
    pthread_mutex_lock(&fr_mu);
    for (uint32_t k = 0; k < n; k++) {
        const uint8_t *ds = (const uint8_t *)(uintptr_t)*(const uint64_t *)(cis + 144ull * k + 96); dyn_pipes++;
        if (!ds) continue;
        uint32_t nd = *(const uint32_t *)(ds + 20); const uint32_t *d = (const uint32_t *)(uintptr_t)*(const uint64_t *)(ds + 24);
        for (uint32_t i = 0; d && i < nd; i++) {
            int j = 0; while (j < dyn_nhist && dyn_hist[j].st != d[i]) j++;
            if (j == dyn_nhist) { if (j == 64) continue; dyn_hist[j].st = d[i]; dyn_nhist++; }
            dyn_hist[j].n++;
        }
    }
    pthread_mutex_unlock(&fr_mu);
}
void rt_dynstate_report(void) {
    pthread_mutex_lock(&fr_mu);
    fprintf(stderr, "[dynstate] %lld graphics pipelines; declared dynamic states (state: pipelines):", dyn_pipes);
    for (int j = 0; j < dyn_nhist; j++) fprintf(stderr, " %u:%lld", dyn_hist[j].st, dyn_hist[j].n);
    fprintf(stderr, "\n");
    fprintf(stderr, "[dynstate] static depth biases (constant/clamp/slope: pipelines):");
    for (int j = 0; j < nbias_kinds; j++) fprintf(stderr, " %g/%g/%g:%lld", bias_kinds[j].c, bias_kinds[j].cl, bias_kinds[j].s, bias_kinds[j].n);
    fprintf(stderr, "; scale %g; depth-match tolerance %g on %lld pipelines\n", bias_scale(), match_bias(), pl_match);
    fprintf(stderr, "[dynstate] pipeline classes (flags: pipelines; 1 a2c, 2 blend, 4 bias, 8*cmp op, 64 depth test, 128 depth write, 256 stencil, 512 no colour, 1024 msaa, 2048 cull none):");
    for (int j = 0; j < pf_nhist; j++) fprintf(stderr, " %#x@%u:%lld", pf_hist[j].f & ~PF_KNOWN, pf_hist[j].zfmt, pf_hist[j].n);
    fprintf(stderr, "; skipped draws %lld\n", skipped_draws);
    pthread_mutex_unlock(&fr_mu);
    pthread_mutex_lock(&vk_mu);
    fprintf(stderr, "[dynstate] SPIR-V capabilities (capability: modules):");
    for (int j = 0; j < spv_ncaps; j++) fprintf(stderr, " %u:%lld", spv_caps[j].cap, spv_caps[j].n);
    fprintf(stderr, "\n");
    for (int k = 0; k < VK_HASH; k++) for (VkEnt *e = vk_tab[k]; e; e = e->next)
        if (!strncmp(e->name, "vkCmdSet", 8)) fprintf(stderr, "[dynstate] %s: %lld calls\n", e->name, e->kind == K_DEPTHBIAS ? bias_calls : e->calls);
    pthread_mutex_unlock(&vk_mu); fflush(stderr);
}

typedef struct { uint32_t flags, zfmt; int on; float c, cl, s; } PipeNote;   /* what the tables above keep of a graphics pipeline */
static PipeNote pipe_note_of(const uint8_t *ci, const BiasEnt *li) {
    uint64_t rp = *(const uint64_t *)(ci + 112); uint32_t zf = rp ? rp_zfmt(rp) : 0;
    if (!rp) for (uint64_t nd = *(const uint64_t *)(ci + 8); nd; nd = ld64(nd + 8)) if (ld32(nd) == 1000044002u) { zf = ld32(nd + 32); break; }   /* VkPipelineRenderingCreateInfo */
    PipeNote pn = { pipe_flags(ci), zf, 0, 0, 0, 0 };
    if (li) { pn.on = li->on; pn.c = li->c; pn.cl = li->cl; pn.s = li->s; }
    return pn;
}
static void pipe_note(uint64_t pipe, const void *note) {   /* a reused handle must not keep an old pipeline's bias */
    const PipeNote *pn = note;
    pipe_tab_flags(pipe, pn->flags, pn->zfmt); bias_tab_put(pipe, pn->on, pn->c, pn->cl, pn->s);
}
#ifdef __APPLE__
static long long pl_deferred, pl_late_draws; static double pl_rec_secs, pl_rec_max;
/* Which pipelines may appear late: those of scene geometry (depth test or depth write). A full-screen pass has neither,
 * and leaving it out would lose the whole picture. */
static int pso_may_wait(const PipeNote *pn) { return tl_records && (pn->flags & (PF_DTEST | PF_DWRITE)); }
/* The recording thread waits for quick builds up to 8 ms per frame. */
static double pso_wait_left(double spent) {
    extern long long rt_vk_frames_total(void);
    static __thread long long frame = -1; static __thread double left; long long f = rt_vk_frames_total();
    if (f != frame) { frame = f; left = 0.008; }
    left -= spent; return left;
}
static int pso_bind(uint64_t cmd, uint64_t *pipe) {   /* 0 = not built yet: the draws that follow are left out */
    TrkG *t = trkg_get(cmd); uint64_t real = rt_pso_resolve(*pipe);
    t->pso_pending = !real; *pipe = real;
    return real != 0;
}
static int pso_skip_draw(uint64_t cmd) {
    if (!pl_deferred || !trkg_get(cmd)->pso_pending) return 0;
    __atomic_fetch_add(&pl_late_draws, 1, __ATOMIC_RELAXED); return 1;
}
static void h_destroy_pipeline(Ctx *c) { rt_pso_destroy(A(1)); }
static void h_destroy_pso_input(Ctx *c) { PsoDestroyFn fn = (PsoDestroyFn)ENT()->host; if (!rt_pso_hold(fn, A(1))) fn(P(0), A(1), NULL); }
/* (device, cache, pDataSize, pData): the game asks for the size, then for the data. Both answers come from one copy:
 * the cache may grow in between, and MoltenVK crashes when it loads a file that was cut off. */
static void h_pipeline_cache_data(Ctx *c) {
    static void *copy; static size_t copy_n; static uint64_t copy_of; size_t *n = P(2); VkResult r;
    pthread_mutex_lock(&pc_save_mu);
    if (!A(3)) {
        rt_pso_collect(A(1)); free(copy); copy = pcache_read(P(0), A(1), &copy_n); copy_of = A(1);
        *n = copy ? copy_n : 0; r = copy ? 0 : -1;   /* VK_ERROR_OUT_OF_HOST_MEMORY */
    } else if (copy && copy_of == A(1) && *n >= copy_n) {
        memcpy(P(3), copy, copy_n); *n = copy_n; free(copy); copy = NULL; r = 0;
    } else r = ((VkResult (*)(void *, uint64_t, void *, void *))ENT()->host)(P(0), A(1), n, P(3));
    pthread_mutex_unlock(&pc_save_mu);
    RET(r);
}
#endif
static void h_create_pipelines(Ctx *c) {   /* (device, cache, count, pCreateInfos, pAllocator, pPipelines) */
    vtx_formats_check((const uint8_t *)P(3), (uint32_t)A(2));
    /* Depth bias of graphics pipelines: the game's biases are static pipeline state (VK_DYNAMIC_STATE_DEPTH_BIAS = 3 is
     * never declared; an earlier version of this code mistook BLEND_CONSTANTS = 4 for it). The constant factor is scaled
     * by [graphics] depth_bias_scale in a copy of the rasterization state (see h_depthbias for why).
     * Fragment shading rate: every pipeline declares it dynamic (VK_DYNAMIC_STATE_FRAGMENT_SHADING_RATE_KHR) but the
     * game never calls vkCmdSetFragmentShadingRateKHR, so the rate is undefined. Dropping it from the dynamic list
     * gives the pipeline default of 1x1 (WZM_STATIC_SHADING_RATE=0 keeps it dynamic). */
    static int fsr_on = -1; if (fsr_on < 0) { const char *e = getenv("WZM_STATIC_SHADING_RATE"); fsr_on = e ? strcmp(e, "0") != 0 : atoi(rt_setting("graphics", "static_shading_rate", "1")) != 0; }
    uint32_t npl = (uint32_t)A(2); uint8_t *cis = NULL, *rs = NULL, *dss = NULL, *zss = NULL; uint32_t *dyn_lists = NULL;
    int live = bias_live(), gfx = npl && *(const int32_t *)P(3) == 28;
    BiasEnt *li = live && gfx ? calloc(npl, sizeof *li) : NULL;
    float mb = match_bias(); int mb_on = mb != 0;   /* [brpolish] not "|| live": with tolerance 0 the EQUAL colour passes stay EQUAL, else alpha-cut foliage (Verdansk grass) is shaded as whole cards */
    if (npl && *(const int32_t *)P(3) == 28) dyn_tally((const uint8_t *)P(3), npl);
    if (npl && *(const int32_t *)P(3) == 28) {
        float sc = bias_scale();
        for (uint32_t k = 0; k < npl; k++) {
            const uint8_t *ci = (const uint8_t *)P(3) + 144ull * k;
            const uint8_t *r = (const uint8_t *)(uintptr_t)*(const uint64_t *)(ci + 64);
            const uint8_t *ds = (const uint8_t *)(uintptr_t)*(const uint64_t *)(ci + 96);
            uint32_t nd = 0; const uint32_t *d = NULL; int dyn = 0, dfsr = 0;
            if (ds) { nd = *(const uint32_t *)(ds + 20); d = (const uint32_t *)(uintptr_t)*(const uint64_t *)(ds + 24);
                for (uint32_t i = 0; d && i < nd; i++) { if (d[i] == 3) dyn = 1; if (d[i] == 1000226000u) dfsr = 1; } }   /* DEPTH_BIAS, FRAGMENT_SHADING_RATE_KHR */
            int has_bias = r && *(const uint32_t *)(r + 40);                       /* depthBiasEnable */
            if (has_bias) {
                float bc = *(const float *)(r + 44), bs = *(const float *)(r + 52);
                pthread_mutex_lock(&fr_mu);
                if (dyn) pl_bias_dynamic++; else { pl_bias_static++; if (bc < sbias_min) sbias_min = bc; if (bc > sbias_max) sbias_max = bc; if (bs < sslope_min) sslope_min = bs; if (bs > sslope_max) sslope_max = bs; }
                int j = 0; while (j < nbias_kinds && (bias_kinds[j].c != bc || bias_kinds[j].s != bs)) j++;
                if (j == nbias_kinds && j < 16 && !dyn) { bias_kinds[j].c = bc; bias_kinds[j].s = bs; bias_kinds[j].cl = *(const float *)(r + 48); nbias_kinds++; }
                if (j < 16 && !dyn) bias_kinds[j].n++;
                pthread_mutex_unlock(&fr_mu);
            }
            int strip_fsr = dfsr && fsr_on && fsr_calls == 0;
            const uint8_t *zs = (const uint8_t *)(uintptr_t)*(const uint64_t *)(ci + 80);
            int match = mb_on && r && zs && !has_bias && !dyn && *(const uint32_t *)(zs + 20) && !*(const uint32_t *)(zs + 24) &&
                        (*(const uint32_t *)(zs + 28) == 2 || *(const uint32_t *)(zs + 28) == 6);   /* depth test on, no write, EQUAL or GREATER_OR_EQUAL */
            int mk_dyn = li && ((has_bias && !dyn) || match);
            if (mk_dyn && !match) { li[k].on = 1; li[k].c = *(const float *)(r + 44); li[k].cl = *(const float *)(r + 48); li[k].s = *(const float *)(r + 52); }
            if (mk_dyn && match) li[k].on = 2;
            int scale = has_bias && !dyn && sc != 1.0f && !mk_dyn;
            if (!strip_fsr && !scale && !mk_dyn && !match) continue;
            if (!cis) { cis = malloc(144ull * npl); memcpy(cis, P(3), 144ull * npl); rs = malloc(64ull * npl); dss = malloc(32ull * npl); zss = malloc(104ull * npl); dyn_lists = malloc(64ull * 4 * npl); }
            if (scale) {
                memcpy(rs + 64ull * k, r, 64); *(float *)(rs + 64ull * k + 44) *= sc;
                *(uint64_t *)(cis + 144ull * k + 64) = (uint64_t)(uintptr_t)(rs + 64ull * k);
            }
            if (match) {
                memcpy(rs + 64ull * k, r, 64); *(uint32_t *)(rs + 64ull * k + 40) = 1; *(float *)(rs + 64ull * k + 44) = mb; *(float *)(rs + 64ull * k + 48) = 0; *(float *)(rs + 64ull * k + 52) = 0;
                *(uint64_t *)(cis + 144ull * k + 64) = (uint64_t)(uintptr_t)(rs + 64ull * k);
                memcpy(zss + 104ull * k, zs, 104); *(uint32_t *)(zss + 104ull * k + 28) = 6;      /* VK_COMPARE_OP_GREATER_OR_EQUAL */
                *(uint64_t *)(cis + 144ull * k + 80) = (uint64_t)(uintptr_t)(zss + 104ull * k);
                pthread_mutex_lock(&fr_mu); if (!pl_match++) fprintf(stderr, "[vk] depth-match tolerance: EQUAL / GREATER_OR_EQUAL tests without depth write get a bias of %g steps\n", mb); pthread_mutex_unlock(&fr_mu);
            }
            if (strip_fsr || mk_dyn) {
                uint32_t *nl = dyn_lists + 64ull * k, m = 0;
                for (uint32_t i = 0; i < nd && m < 62; i++) if (!(strip_fsr && d[i] == 1000226000u)) nl[m++] = d[i];
                if (mk_dyn) nl[m++] = 3;                                           /* VK_DYNAMIC_STATE_DEPTH_BIAS */
                if (ds) memcpy(dss + 32ull * k, ds, 32); else { memset(dss + 32ull * k, 0, 32); *(int32_t *)(dss + 32ull * k) = 27; }   /* VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO */ *(uint32_t *)(dss + 32ull * k + 20) = m; *(uint64_t *)(dss + 32ull * k + 24) = (uint64_t)(uintptr_t)nl;
                *(uint64_t *)(cis + 144ull * k + 96) = (uint64_t)(uintptr_t)(dss + 32ull * k);
                static int said2; if (strip_fsr && !said2++) fprintf(stderr, "[vk] pipelines with a never-set dynamic fragment shading rate get the static rate 1x1\n");
            }
        }
    }
    uint64_t cache = A(1);
    if (!cache) { pthread_mutex_lock(&vk_mu); cache = ngame_caches ? game_caches[0] : pcache_get(P(0)); pthread_mutex_unlock(&vk_mu); }
    double t0 = mono();
    const uint8_t *cip = cis ? cis : (const uint8_t *)P(3);
#ifdef __APPLE__
    VkResult r = 0;
    for (uint32_t k = 0; k < npl; k++) {
        uint64_t *out = (uint64_t *)P(5) + k; *out = 0;
        if (gfx) {
            PipeNote pn = pipe_note_of((const uint8_t *)P(3) + 144ull * k, li ? &li[k] : NULL); uint8_t note[PSO_NOTE_SIZE] = {0}; memcpy(note, &pn, sizeof pn);
            if (pso_may_wait(&pn)) { double w0 = mono(); *out = rt_pso_defer(cache, cip + 144ull * k, pso_wait_left(0), pipe_note, note); pso_wait_left(mono() - w0); }
            if (*out) { __atomic_fetch_add(&pl_deferred, 1, __ATOMIC_RELAXED); continue; }
        }
        VkResult r1 = rt_pso_build(cache, gfx, 1, cip + (gfx ? 144ull : 96ull) * k, out, tl_records ? 2 : 0); if (r1) r = r1;
    }
    if (tl_records) { double w = mono() - t0; pthread_mutex_lock(&fr_mu); pl_rec_secs += w; if (w > pl_rec_max) pl_rec_max = w; pthread_mutex_unlock(&fr_mu); }
#else
    VkResult r = ((VkResult (*)(void *, uint64_t, uint32_t, const void *, void *, void *))ENT()->host)(P(0), cache, npl, cip, NULL, P(5));
    double dt = mono() - t0;
#endif
    if (r == 0 && npl && *(const int32_t *)P(3) == 29) for (uint32_t k = 0; k < npl; k++) fx_pipe_note(ld64(A(5) + 8ull * k), *(const char *const *)((const uint8_t *)P(3) + 96ull * k + 56));   /* [fsr4] */
    if (r == 0 && npl && dt_sub() && *(const int32_t *)P(3) == 29) for (uint32_t k = 0; k < npl; k++) dt_note_pipe(ld64(A(5) + 8ull * k), *(const char *const *)((const uint8_t *)P(3) + 96ull * k + 56));
    if (r != 0) {
        static int nfail;
        int fi = __atomic_fetch_add(&nfail, 1, __ATOMIC_RELAXED);
        if (fi < 25) {
            fprintf(stderr, "[vk] vkCreate%sPipelines(%u) FAILED -> %d\n", gfx ? "Graphics" : "Compute", npl, (int)r);
            fflush(stderr);
        }
    }
    if (gfx && r == 0) for (uint32_t k = 0; k < npl; k++) {
        uint64_t h = ld64(A(5) + 8ull * k); if (rt_pso_is_deferred(h)) continue;   /* noted when it is built */
        PipeNote pn = pipe_note_of((const uint8_t *)P(3) + 144ull * k, li ? &li[k] : NULL); pipe_note(h, &pn);
    }
    free(li); free(cis); free(rs); free(dss); free(zss); free(dyn_lists);
    pthread_mutex_lock(&fr_mu);
#ifndef __APPLE__
    pl_count += npl; pl_secs += dt;
#endif
    pthread_mutex_unlock(&fr_mu);
    RET(r);
}
void rt_pcache_report(char *b, size_t n) {
    pthread_mutex_lock(&fr_mu); pl_refresh();
    size_t loaded_kb = (game_pc_loaded ? game_pc_loaded : pc_loaded) >> 10;
    const char *cache_kind = game_pc_loaded ? "game-psob" : (pc_loaded ? "loaded" : "new");
    int o = 0;
#ifdef __APPLE__
    o = snprintf(b, n, "%lld deferred, %lld draws left out, frame threads waited %.1f s (worst since the last report %.0f ms); ", pl_deferred, pl_late_draws, pl_rec_secs, pl_rec_max * 1e3); pl_rec_max = 0;
#endif
    snprintf(b + o, n - (size_t)o, "%lld pipelines built (%.1f s), cache %s %zu KB; %lld of %lld shader modules with invariant position; depth bias: %lld static / %lld dynamic pipelines, %lld vkCmdSetDepthBias (constant %g..%g, slope %g..%g), scale %g",
        pl_count, pl_secs, cache_kind, loaded_kb, spv_patched, spv_modules, pl_bias_static, pl_bias_dynamic, bias_calls, bias_calls ? bias_min : 0, bias_calls ? bias_max : 0, bias_calls ? slope_min : 0, bias_calls ? slope_max : 0, bias_scale());
    pthread_mutex_unlock(&fr_mu);
}

void rt_vk_set_render_size(uint32_t w, uint32_t h) { render_w = w; render_h = h; }

void rt_vk_frame_stats2(double *fps, double *avg, double *mx) { long long t; rt_vk_frame_stats(2, fps, avg, mx, &t); }   /* overlay */
void rt_astc_numbers(long long *imgs, long long *mb) { pthread_mutex_lock(&astc_mu); *imgs = astc_stat_images; *mb = astc_stat_bytes >> 20; pthread_mutex_unlock(&astc_mu); }

/* ======================= GPU info for the overlay =======================
 * name from vkGetPhysicalDeviceProperties; VRAM used / budget of the device-local heaps from VK_EXT_memory_budget
 * (VkPhysicalDeviceMemoryBudgetPropertiesEXT, filled by vkGetPhysicalDeviceMemoryProperties2 when the driver has it). */
void rt_vk_gpu_info(char *name, size_t nn, double *used_mb, double *budget_mb) {
    *used_mb = *budget_mb = 0; if (nn) name[0] = 0;
    if (!last_phys) return;
    static char gname[256]; static int have_name;
    if (!have_name) {
        static uint8_t props[1024];   /* VkPhysicalDeviceProperties: deviceName at offset 20 */
        void (*gp)(void *, void *) = (void (*)(void *, void *))get_export("vkGetPhysicalDeviceProperties");
        if (gp) { gp(last_phys, props); snprintf(gname, sizeof gname, "%s", (const char *)props + 20); }
        have_name = 1;
    }
    snprintf(name, nn, "%s", gname);
    uint64_t sz[16], us[16], bu[16]; uint32_t fl[16]; int nh = vk_heap_budget(sz, us, bu, fl);
    for (int h = 0; h < nh; h++) if (fl[h] & 1) { *budget_mb += bu[h] / 1048576.0; *used_mb += us[h] / 1048576.0; }   /* device-local heaps */
}

long long rt_vk_frames_total(void) { return __atomic_load_n(&fr_total, __ATOMIC_RELAXED); }


/* ======================= [fsr4] FSR 4 / 3.1 inside the game's frame =======================
 * [graphics] upscaler_ml = 1 (ADVANCED GRAPHICS > IMAGE > ENGINE UPSCALER = FSR 4; the engine itself then runs its FSR 1
 * path with SMAA T2X, so it renders at [graphics] render_scale and has motion vectors). AMD's FSR SDK (runtime/fsr4.c)
 * replaces the engine's EASU upscale: FSR 4 on the GPUs AMD's DLL offers it for (RDNA 2 / 3 iGPUs enabled there too),
 * FSR 3.1 on every other GPU. The frame (RenderDoc 2026-12-11, output/WZM/rdoc/fsr):
 *   scene shading pass   B10G11R11 + D32S8 at the render size        -> at its end: depth -> our R32F (fx_depth.comp)
 *   tonemap pass         R8G8B8A8_UNORM + R8_UNORM at the render size -> the upscaler's colour input (before SMAA)
 *   motion vectors       cs_motion_vectors_static_prepass writes a half-size R32F (packed, see fx_mv.comp); found by
 *                        the dispatch with that pipeline and the image barrier that follows it
 *   engine EASU pass     one R8G8B8A8_UNORM attachment at the output size -> at its end: FSR, then our pass draws the
 *                        FSR output onto that attachment (the game's images have no transfer usage: no copies)
 * The game's RCAS and UI passes follow unchanged. Jitter: [graphics] fsr4_jitter (see fx_jitter). */
#ifndef _WIN32
#define __declspec(x)
#endif
#include "ffx_sdk/upscalers/include/ffx_upscale.h"
#include "ffx_sdk/framegeneration/include/ffx_framegeneration.h"   /* [pcfg] */
extern void *rt_fg_create(void *phys, void *dev, void *gdpa, uint32_t dw, uint32_t dh, uint32_t mrw, uint32_t mrh, uint32_t ffmt, uint32_t flags);
extern const char *rt_fg_name(void *ctx); extern void rt_fg_destroy(void *ctx); extern int rt_fg_configure(void *ctx, int enabled, uint32_t flags, uint64_t frame_id, uint32_t w, uint32_t h);
extern int rt_fg_prepare(void *ctx, struct ffxDispatchDescFrameGenerationPrepareV2 *d); extern int rt_fg_dispatch(void *ctx, struct ffxDispatchDescFrameGeneration *d);
#include "fsr4/fx_spv.h"
extern void *rt_fsr4_create(void *phys, void *dev, void *gdpa, uint32_t rw, uint32_t rh, uint32_t ow, uint32_t oh, uint32_t flags);
extern void rt_fsr4_destroy(void *ctx); extern const char *rt_fsr4_name(void *ctx);
extern int rt_fsr4_dispatch(void *ctx, struct ffxDispatchDescUpscale *d);
typedef struct { uint64_t rp; uint32_t na, fmt[3], fin[3]; } FxRp;
static FxRp fx_rps[4096]; static int fx_nrp; static pthread_mutex_t fx_mu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t fx_mvpipe[8]; static int fx_nmvpipe;
static struct { uint64_t img; uint32_t w, h; } fx_r32[64]; static int fx_nr32;
static int fx_diag(void) { extern int rt_settings_gen(void); extern const char *rt_setting(const char *, const char *, const char *); static int gen = -1, v; int g = rt_settings_gen(); if (g != gen) { gen = g; v = atoi(rt_setting("debug", "fsr4_diag", "0")); } return v; }
static volatile long fx_d_disp, fx_d_mvdisp, fx_d_bar, fx_d_bar_img; static volatile uint64_t fx_d_lastimg; static volatile uint32_t fx_d_lastfmt;
static __thread int tl_fx_mvdisp; static __thread uint64_t tl_fx_cmd; static __thread int tl_fx_kind, tl_fx_kind_cur;
static uint32_t pcfg_dw, pcfg_dh; static void pcfg_prepare(uint64_t cmd, uint32_t rw, uint32_t rh);   /* [pcfg] */
static __thread uint64_t tl_fx_img, tl_fx_view; static __thread uint32_t tl_fx_fin, tl_fx_fmt, tl_fx_w, tl_fx_h;
static volatile uint64_t fx_mv_img, fx_ldr_img; static volatile uint32_t fx_mv_w, fx_mv_h, fx_mv_lay, fx_ldr_lay, fx_rw, fx_rh;
static volatile long long fx_f_depth = -1, fx_f_ldr = -1, fx_f_mv = -1;
static int fx_state;   /* 0 not set up, 1 ready, -1 failed (logged) */
static int fx_imgs;    /* the depth / motion-vector images exist (fx_sized) */
static void *fx_ctx; static uint32_t fx_cw, fx_ch, fx_cow, fx_coh; static int fx_reset = 1; static long long fx_count; static double fx_tlast;
static uint64_t fx_samp, fx_dslA, fx_plA, fx_pipeD, fx_pipeM, fx_dslB, fx_plB, fx_vs, fx_fs, fx_pool;
static uint64_t fx_dimg, fx_dmem, fx_dview, fx_mimg, fx_mmem, fx_mview, fx_oimg, fx_omem, fx_oview, fx_oset;
static uint32_t fx_dlay, fx_mlay, fx_olay;
static struct { uint64_t img, view, set; uint32_t lay; } fx_dsets[16], fx_msets[16]; static int fx_ndset, fx_nmset, fx_dnext, fx_mnext;   /* rings: the game makes new depth / MV images per match (2026-12-11: a 4-entry list ran full in a match and stopped frame generation) */
static struct { uint32_t fmt, fin; uint64_t rp, pipe; } fx_gp[4]; static int fx_ngp;
static struct { uint64_t view, rp, fb; } fx_fbs[8]; static int fx_nfb;
/* [fsr4live] (2026-12-13) Vulkan handles are reused: when the game destroys an image or view and makes a new one (new match,
 * new render targets), the new one can get the old handle. The caches above are keyed by the game's handles, so a stale entry
 * meant our view of a destroyed depth / motion-vector image, or our framebuffer on a destroyed view of the upscale target:
 * vkCmdBeginRenderPass on such a framebuffer crashed in the driver (Backend thread, guest 0xec6ecc = the game's
 * vkCmdEndRenderPass whose hook records our pass; 1-5 s into a match, dev builds since 2026-12-11). The game destroys an
 * image / view only once the GPU is done with it, and our use of it is in the same command buffers, so ours go with it. */
static pthread_mutex_t fx_cache_mu = PTHREAD_MUTEX_INITIALIZER; static volatile long fx_forgot;
static void fx_forget_image(uint64_t img) {
    if (!img || !last_device) return;
    void (*dv)(void *, uint64_t, void *) = (void (*)(void *, uint64_t, void *))VKF("vkDestroyImageView"); int n = 0;
    pthread_mutex_lock(&fx_cache_mu);
    for (int i = 0; i < fx_ndset; i++) if (fx_dsets[i].img == img) { if (fx_dsets[i].view) dv(last_device, fx_dsets[i].view, NULL); fx_dsets[i].img = 0; fx_dsets[i].view = 0; n++; }
    for (int i = 0; i < fx_nmset; i++) if (fx_msets[i].img == img) { if (fx_msets[i].view) dv(last_device, fx_msets[i].view, NULL); fx_msets[i].img = 0; fx_msets[i].view = 0; n++; }
    if (fx_mv_img == img) { fx_mv_img = 0; n++; }
    if (fx_ldr_img == img) { fx_ldr_img = 0; fx_f_ldr = -1; n++; }
    pthread_mutex_unlock(&fx_cache_mu);
    if (n) fx_forgot++;
}
static void fx_forget_view(uint64_t view) {
    if (!view || !last_device) return;
    int n = 0; pthread_mutex_lock(&fx_cache_mu);
    for (int i = 0; i < fx_nfb; i++) if (fx_fbs[i].view == view) {
        ((void (*)(void *, uint64_t, void *))VKF("vkDestroyFramebuffer"))(last_device, fx_fbs[i].fb, NULL); fx_fbs[i].view = 0; fx_fbs[i].fb = 0; n++; }
    pthread_mutex_unlock(&fx_cache_mu);
    if (n) fx_forgot++;
}
extern int rt_settings_gen(void); extern long long rt_vk_frames_total(void);
static int fx_up(void) {   /* [fsr4] FSR 4 replaces the engine's upscale pass */
    static int gen = -1, v; int g = rt_settings_gen();
    if (g != gen) { gen = g; v = atoi(rt_setting("graphics", "upscaler_ml", "0")); }
    return v == 1;
}
static int pcfg_on(void);   /* [pcfg] frame generation (needs the same motion vectors / depth) */
static int fx_on(void) { return fx_up() || pcfg_on(); }
static void fx_rp_note(uint64_t rp, uint64_t ci, int v2) {   /* every render pass: attachment formats + final layouts */
    uint32_t na = ld32(ci + 20); uint64_t at = ld64(ci + 24); if (!at || na == 0 || na > 3) return;
    FxRp r; memset(&r, 0, sizeof r); r.rp = rp; r.na = na;
    for (uint32_t i = 0; i < na; i++) { uint64_t a = v2 ? at + 56ull * i : at + 36ull * i; r.fmt[i] = ld32(a + (v2 ? 20 : 4)); r.fin[i] = ld32(a + (v2 ? 48 : 32)); }
    pthread_mutex_lock(&fx_mu); fx_rps[fx_nrp % 4096] = r; fx_nrp++; pthread_mutex_unlock(&fx_mu);
}
static int fx_rp_get(uint64_t rp, FxRp *o) {
    int ok = 0; pthread_mutex_lock(&fx_mu);
    for (int j = 1; j <= 4096 && j <= fx_nrp; j++) { int i = (fx_nrp - j) % 4096; if (fx_rps[i].rp == rp) { *o = fx_rps[i]; ok = 1; break; } }
    pthread_mutex_unlock(&fx_mu); return ok;
}
static struct { uint64_t p; char n[56]; } fx_cnames[2048]; static int fx_ncn; static volatile long long fx_dump_fr = -1;
static const char *fx_cname(uint64_t p) { for (int i = 0; i < fx_ncn && i < 2048; i++) if (fx_cnames[i].p == p) return fx_cnames[i].n; return "?"; }
static void fx_pipe_note(uint64_t pipe, const char *name) {
    if (pipe && name) { pthread_mutex_lock(&fx_mu); int k = fx_ncn % 2048; fx_cnames[k].p = pipe; snprintf(fx_cnames[k].n, sizeof fx_cnames[k].n, "%s", name); fx_ncn++; pthread_mutex_unlock(&fx_mu);
        if (strstr(name, "motion") || strstr(name, "velocity")) { static int nm; if (nm < 16) { nm++; fprintf(stderr, "[fsr4] compute pipeline %llx \"%s\"\n", (unsigned long long)pipe, name); fflush(stderr); } } }
    if (!pipe || !name || strcmp(name, "cs_motion_vectors_static_prepass")) return;
    pthread_mutex_lock(&fx_mu); if (fx_nmvpipe < 8) fx_mvpipe[fx_nmvpipe++] = pipe; pthread_mutex_unlock(&fx_mu);
    fprintf(stderr, "[fsr4] motion-vector pass pipeline %llx\n", (unsigned long long)pipe); fflush(stderr);
}
static void fx_img_note(uint64_t img, uint32_t fmt, uint32_t usage, uint32_t w, uint32_t h) {
    if (fmt != 100 || !(usage & 8) || w < 128) return;   /* (small R32 images are transient: they would push the motion vectors out of the list) */   /* R32_SFLOAT storage images: the packed motion vectors are one */
    pthread_mutex_lock(&fx_mu); int k = fx_nr32 % 64; fx_r32[k].img = img; fx_r32[k].w = w; fx_r32[k].h = h; fx_nr32++; pthread_mutex_unlock(&fx_mu);
    if (fx_diag()) { static int n; if (n < 24) { n++; fprintf(stderr, "[fsr4] storage image fmt %u %ux%u usage %#x: %llx\n", fmt, w, h, usage, (unsigned long long)img); fflush(stderr); } }
}
static __thread uint64_t tl_fx_bcmd, tl_fx_bpipe; static volatile long fx_d_cbind;
static void fx_bind_note(uint64_t cmd, uint64_t pipe) { tl_fx_bcmd = cmd; tl_fx_bpipe = pipe; fx_d_cbind++; }
static void h_fx_dispatch(Ctx *c) {   /* vkCmdDispatch (cmd, x, y, z) */
    uint64_t cmd = c->x[0], gx = c->x[1], gy = c->x[2];   /* (h_generic puts the return value into x0) */
    h_generic(c); fx_d_disp++;
    if (!fx_nmvpipe) return;
    uint64_t p = tl_fx_bcmd == cmd ? tl_fx_bpipe : trk_cpipe(cmd);
    if (fx_dump_fr >= 0 && rt_vk_frames_total() == fx_dump_fr) { static uint64_t seen[128]; static int ns; int nw = 1; for (int i = 0; i < ns; i++) if (seen[i] == p) nw = 0;
        if (nw && ns < 128) { seen[ns++] = p; fprintf(stderr, "[fsr4] dispatch frame %lld: pipe %llx \"%s\" (%llu x %llu)\n", fx_dump_fr, (unsigned long long)p, fx_cname(p), (unsigned long long)gx, (unsigned long long)gy); fflush(stderr); } }
    for (int i = 0; i < fx_nmvpipe; i++) if (fx_mvpipe[i] == p) { tl_fx_mvdisp = 1; fx_d_mvdisp++; break; }
}
static void fx_barrier_note(uint64_t img, uint32_t from, uint32_t to) {
    if (!tl_fx_mvdisp) return;
    fx_d_bar++; fx_d_lastimg = img;
    pthread_mutex_lock(&fx_mu); int hit = -1;
    for (int i = 0; i < 64 && i < fx_nr32; i++) if (fx_r32[i].img == img) hit = i;
    if (hit >= 0) { fx_mv_img = img; fx_mv_w = fx_r32[hit].w; fx_mv_h = fx_r32[hit].h; fx_mv_lay = to; fx_f_mv = rt_vk_frames_total(); tl_fx_mvdisp = 0;
        static int said; if (said < 3) { said++; fprintf(stderr, "[fsr4] motion vectors: image %llx %ux%u, layout %u -> %u\n", (unsigned long long)img, fx_mv_w, fx_mv_h, from, to); fflush(stderr); } }
    pthread_mutex_unlock(&fx_mu);
}
static void fx_begin(uint64_t cmd, uint64_t rp, uint64_t fb, const uint32_t *area) {
    tl_fx_kind = 0; if (!fx_on() || fx_state < 0) return;
    FxRp r; MbgFb f; if (!fx_rp_get(rp, &r) || !mbg_fb_find(fb, &f) || f.n != r.na) return;
    { static int dumps; static long long dfr = -1; long long fr0 = rt_vk_frames_total();   /* diagnostics: every pass of a few frames */
      if (fx_diag() && dfr < 0 && dumps < 3 && (fx_d_mvdisp > 0 || fr0 > 8000) && fr0 % 1200 == 600) { dfr = fr0; dumps++; fx_dump_fr = fr0 + 1; }
      if (dfr >= 0 && fr0 == dfr) { fprintf(stderr, "[fsr4] pass frame %lld: %u att fmt %u/%u/%u fin %u/%u/%u area %ux%u (mv-pass dispatches %ld, barriers after it %ld, ldr frame %lld)\n", fr0, r.na, r.fmt[0], r.na > 1 ? r.fmt[1] : 0, r.na > 2 ? r.fmt[2] : 0, r.fin[0], r.na > 1 ? r.fin[1] : 0, r.na > 2 ? r.fin[2] : 0, area[2], area[3], fx_d_mvdisp, fx_d_bar, fx_f_ldr); fflush(stderr); }
      else if (dfr >= 0 && fr0 > dfr) dfr = -1; }
    uint64_t img; uint32_t vf;
    if (r.na == 2 && area[2] >= 640) {
        int di = (r.fmt[0] == 122 && (r.fmt[1] == 130 || r.fmt[1] == 129)) ? 1 : (r.fmt[1] == 122 && (r.fmt[0] == 130 || r.fmt[0] == 129)) ? 0 : -1;
        if (di >= 0 && mbg_view_find(f.v[di], &img, &vf)) { tl_fx_kind = 1; tl_fx_cmd = cmd; tl_fx_img = img; tl_fx_fmt = r.fmt[di]; tl_fx_fin = r.fin[di]; tl_fx_w = area[2]; tl_fx_h = area[3]; return; }
        if (r.fmt[0] == 37 && r.fmt[1] == 9 && mbg_view_find(f.v[0], &img, &vf)) {   /* tonemap: LDR colour before SMAA */
            fx_ldr_img = img; fx_ldr_lay = r.fin[0]; fx_rw = area[2]; fx_rh = area[3]; fx_f_ldr = rt_vk_frames_total();
            if (!fx_up()) { tl_fx_kind = 2; tl_fx_cmd = cmd; }   /* [pcfg] frame generation alone: its inputs after the tonemap */
            return; }
    }
    if (r.na == 1 && r.fmt[0] == 37 && fx_f_ldr == rt_vk_frames_total() && (area[2] > fx_rw || area[3] > fx_rh || (area[2] >= fx_rw && area[3] >= fx_rh)) && area[2] < 3 * fx_rw + 8) {
        static long long last = -1; long long fr = rt_vk_frames_total(); if (fr == last) return;
        static uint32_t bw, bh; static long long bfr = -1000;   /* the biggest such pass of the last 120 frames: an equal-size pass at render size is not the upscale */
        if (area[2] >= bw && area[3] >= bh) { bw = area[2]; bh = area[3]; bfr = fr; } else if (fr - bfr < 120) return; else { bw = area[2]; bh = area[3]; bfr = fr; }
        last = fr;   /* the first such pass after the tonemap: the engine's EASU */
        tl_fx_kind = 3; tl_fx_cmd = cmd; tl_fx_view = f.v[0]; tl_fx_fmt = r.fmt[0]; tl_fx_fin = r.fin[0]; tl_fx_w = area[2]; tl_fx_h = area[3];
    }
}
/* ---- objects ---- */
static int fx_image(uint32_t fmt, uint32_t w, uint32_t h, uint64_t *img, uint64_t *mem, uint64_t *view) {
    void *dev = last_device; uint8_t ii[88]; memset(ii, 0, sizeof ii);
    *(int32_t *)ii = 14; *(uint32_t *)(ii + 20) = 1; *(uint32_t *)(ii + 24) = fmt; *(uint32_t *)(ii + 28) = w; *(uint32_t *)(ii + 32) = h; *(uint32_t *)(ii + 36) = 1;
    *(uint32_t *)(ii + 40) = 1; *(uint32_t *)(ii + 44) = 1; *(uint32_t *)(ii + 48) = 1; *(uint32_t *)(ii + 56) = 8 | 4;
    if (((PFN_Create)VKF("vkCreateImage"))(dev, ii, NULL, img) != 0) return 0;
    uint64_t rq[3]; ((void (*)(void *, uint64_t, void *))VKF("vkGetImageMemoryRequirements"))(dev, *img, rq);
    int t = mem_type((uint32_t)rq[2], 1); if (t < 0) t = mem_type((uint32_t)rq[2], 0);
    uint8_t ai[32]; memset(ai, 0, sizeof ai); *(int32_t *)ai = 5; *(uint64_t *)(ai + 16) = rq[0]; *(uint32_t *)(ai + 24) = (uint32_t)t;
    if (((PFN_Create)VKF("vkAllocateMemory"))(dev, ai, NULL, mem) != 0) return 0;
    if (((VkResult (*)(void *, uint64_t, uint64_t, uint64_t))VKF("vkBindImageMemory"))(dev, *img, *mem, 0) != 0) return 0;
    uint8_t vi[80]; memset(vi, 0, sizeof vi); *(int32_t *)vi = 15; *(uint64_t *)(vi + 24) = *img; *(uint32_t *)(vi + 32) = 1; *(uint32_t *)(vi + 36) = fmt;
    *(uint32_t *)(vi + 56) = 1; *(uint32_t *)(vi + 64) = 1; *(uint32_t *)(vi + 72) = 1;
    return ((PFN_Create)VKF("vkCreateImageView"))(dev, vi, NULL, view) == 0;
}
static uint64_t fx_view_of(uint64_t img, uint32_t fmt, uint32_t aspect) {
    uint8_t vi[80]; memset(vi, 0, sizeof vi); *(int32_t *)vi = 15; *(uint64_t *)(vi + 24) = img; *(uint32_t *)(vi + 32) = 1; *(uint32_t *)(vi + 36) = fmt;
    *(uint32_t *)(vi + 56) = aspect; *(uint32_t *)(vi + 64) = 1; *(uint32_t *)(vi + 72) = 1; uint64_t v = 0;
    return ((PFN_Create)VKF("vkCreateImageView"))(last_device, vi, NULL, &v) == 0 ? v : 0;
}
static uint64_t fx_dsl(int compute) {
    uint8_t b[2][24]; memset(b, 0, sizeof b); uint32_t st = compute ? 0x20 : 0x10;
    *(uint32_t *)b[0] = 0; *(uint32_t *)(b[0] + 4) = 1; *(uint32_t *)(b[0] + 8) = 1; *(uint32_t *)(b[0] + 12) = st;
    *(uint32_t *)b[1] = 1; *(uint32_t *)(b[1] + 4) = 3; *(uint32_t *)(b[1] + 8) = 1; *(uint32_t *)(b[1] + 12) = st;
    uint8_t li[32]; memset(li, 0, sizeof li); *(int32_t *)li = 32; *(uint32_t *)(li + 20) = compute ? 2 : 1; *(uint64_t *)(li + 24) = (uint64_t)(uintptr_t)b;
    uint64_t d = 0; return ((PFN_Create)VKF("vkCreateDescriptorSetLayout"))(last_device, li, NULL, &d) == 0 ? d : 0;
}
static uint64_t fx_pl(uint64_t *dsl, uint32_t push) {
    uint8_t pc[12]; *(uint32_t *)pc = 0x20; *(uint32_t *)(pc + 4) = 0; *(uint32_t *)(pc + 8) = push;
    uint8_t pli[48]; memset(pli, 0, sizeof pli); *(int32_t *)pli = 30; *(uint32_t *)(pli + 20) = 1; *(uint64_t *)(pli + 24) = (uint64_t)(uintptr_t)dsl;
    if (push) { *(uint32_t *)(pli + 32) = 1; *(uint64_t *)(pli + 40) = (uint64_t)(uintptr_t)pc; }
    uint64_t l = 0; return ((PFN_Create)VKF("vkCreatePipelineLayout"))(last_device, pli, NULL, &l) == 0 ? l : 0;
}
static uint64_t fx_module(const uint32_t *code, size_t bytes) {
    uint8_t mi[40]; memset(mi, 0, sizeof mi); *(int32_t *)mi = 16; *(uint64_t *)(mi + 24) = bytes; *(uint64_t *)(mi + 32) = (uint64_t)(uintptr_t)code;
    uint64_t m = 0; return ((PFN_Create)VKF("vkCreateShaderModule"))(last_device, mi, NULL, &m) == 0 ? m : 0;
}
static uint64_t fx_cpipe(const uint32_t *code, size_t bytes, uint64_t layout) {
    uint64_t mod = fx_module(code, bytes), pipe = 0; if (!mod) return 0;
    uint8_t ci[96]; memset(ci, 0, sizeof ci); *(int32_t *)ci = 29; *(int32_t *)(ci + 24) = 18; *(uint32_t *)(ci + 44) = 0x20; *(uint64_t *)(ci + 48) = mod;
    *(uint64_t *)(ci + 56) = (uint64_t)(uintptr_t)"main"; *(uint64_t *)(ci + 72) = layout; *(int32_t *)(ci + 88) = -1;
    VkResult r = ((VkResult (*)(void *, uint64_t, uint32_t, void *, void *, uint64_t *))VKF("vkCreateComputePipelines"))(last_device, 0, 1, ci, NULL, &pipe);
    ((void (*)(void *, uint64_t, void *))VKF("vkDestroyShaderModule"))(last_device, mod, NULL);
    return r == 0 ? pipe : 0;
}
static uint64_t fx_alloc_set(uint64_t dsl) {
    uint8_t dai[40]; memset(dai, 0, sizeof dai); *(int32_t *)dai = 34; *(uint64_t *)(dai + 16) = fx_pool; *(uint32_t *)(dai + 24) = 1; *(uint64_t *)(dai + 32) = (uint64_t)(uintptr_t)&dsl;
    uint64_t s = 0; return ((VkResult (*)(void *, void *, uint64_t *))VKF("vkAllocateDescriptorSets"))(last_device, dai, &s) == 0 ? s : 0;
}
static void fx_write(uint64_t set, uint64_t sview, uint32_t slay, uint64_t wview) {   /* binding 0 sampled (layout slay), 1 storage (GENERAL) */
    uint8_t ii[2][24]; memset(ii, 0, sizeof ii);
    *(uint64_t *)ii[0] = fx_samp; *(uint64_t *)(ii[0] + 8) = sview; *(uint32_t *)(ii[0] + 16) = slay;
    *(uint64_t *)(ii[1] + 8) = wview; *(uint32_t *)(ii[1] + 16) = 1;
    uint8_t w[2][64]; memset(w, 0, sizeof w); int n = wview ? 2 : 1;
    for (int k = 0; k < n; k++) { *(int32_t *)w[k] = 35; *(uint64_t *)(w[k] + 16) = set; *(uint32_t *)(w[k] + 24) = (uint32_t)k; *(uint32_t *)(w[k] + 32) = 1;
        *(uint32_t *)(w[k] + 36) = k ? 3 : 1; *(uint64_t *)(w[k] + 40) = (uint64_t)(uintptr_t)ii[k]; }
    ((void (*)(void *, uint32_t, void *, uint32_t, void *))VKF("vkUpdateDescriptorSets"))(last_device, (uint32_t)n, w, 0, NULL);
}
static int fx_setup(void) {   /* size-independent objects, once */
    if (fx_state) return fx_state > 0;
    fx_state = -1;
    #define FXF(x) do { fprintf(stderr, "[fsr4] setup: %s failed\n", x); fflush(stderr); return 0; } while (0)
    uint8_t si[80]; memset(si, 0, sizeof si); *(int32_t *)si = 31; *(uint32_t *)(si + 32) = 2; *(uint32_t *)(si + 36) = 2; *(uint32_t *)(si + 40) = 2; *(float *)(si + 68) = 0.25f;
    if (((PFN_Create)VKF("vkCreateSampler"))(last_device, si, NULL, &fx_samp) != 0) FXF("sampler");
    if (!(fx_dslA = fx_dsl(1)) || !(fx_plA = fx_pl(&fx_dslA, 16))) FXF("compute layout");
    if (!(fx_pipeD = fx_cpipe(fx_depth_spv, sizeof fx_depth_spv, fx_plA)) || !(fx_pipeM = fx_cpipe(fx_mv_spv, sizeof fx_mv_spv, fx_plA))) FXF("compute pipelines");
    if (!(fx_dslB = fx_dsl(0)) || !(fx_plB = fx_pl(&fx_dslB, 0))) FXF("blit layout");
    if (!(fx_vs = fx_module(fx_blit_vert_spv, sizeof fx_blit_vert_spv)) || !(fx_fs = fx_module(fx_blit_frag_spv, sizeof fx_blit_frag_spv))) FXF("blit shaders");
    uint8_t ps[2][8]; *(uint32_t *)ps[0] = 1; *(uint32_t *)(ps[0] + 4) = 64; *(uint32_t *)ps[1] = 3; *(uint32_t *)(ps[1] + 4) = 64;
    uint8_t dpi[40]; memset(dpi, 0, sizeof dpi); *(int32_t *)dpi = 33; *(uint32_t *)(dpi + 20) = 64; *(uint32_t *)(dpi + 24) = 2; *(uint64_t *)(dpi + 32) = (uint64_t)(uintptr_t)ps;
    if (((PFN_Create)VKF("vkCreateDescriptorPool"))(last_device, dpi, NULL, &fx_pool) != 0) FXF("descriptor pool");
    #undef FXF
    fx_state = 1; return 1;
}
static int fx_sized(uint32_t rw, uint32_t rh, uint32_t ow, uint32_t oh) {   /* images + FSR context for this output size (old ones are left: window resizes are rare) */
    /* The context and the depth / motion-vector images are made for the largest render size (= the output size); the frame's
     * own render size goes with each dispatch. (Loading screens switch between e.g. 1056 and 1088 wide: a new context each
     * time cost ~60 ms and leaked the old one.) */
    /* (with only frame generation on, the images are made the same way and no upscaler context) */
    static int imgs_ok, ctx_tried;
    if (rw > ow || rh > oh) return 0;
    if (fx_cow != ow || fx_coh != oh) {
        fx_cw = ow; fx_ch = oh; fx_cow = ow; fx_coh = oh; fx_ctx = NULL; ctx_tried = 0; imgs_ok = 0; fx_ndset = fx_nmset = 0;
        if (!fx_image(100, ow, oh, &fx_dimg, &fx_dmem, &fx_dview) || !fx_image(83, ow, oh, &fx_mimg, &fx_mmem, &fx_mview) || !fx_image(37, ow, oh, &fx_oimg, &fx_omem, &fx_oview)) {
            fprintf(stderr, "[fsr4] images %ux%u failed\n", ow, oh); fflush(stderr); return 0; }
        fx_dlay = fx_mlay = fx_olay = 0;
        if (!(fx_oset = fx_alloc_set(fx_dslB))) return 0;
        fx_write(fx_oset, fx_oview, 5, 0);
        imgs_ok = 1;
    }
    fx_imgs = imgs_ok;
    if (!imgs_ok) return 0;
    if (!fx_up()) return 1;
    if (ctx_tried) return fx_ctx != NULL;
    ctx_tried = 1; rw = ow; rh = oh;
    fx_ctx = rt_fsr4_create(last_phys, last_device, get_export("vkGetDeviceProcAddr"), rw, rh, ow, oh,
                            FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_DEPTH_INFINITE | FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE);
    fprintf(stderr, "[fsr4] upscaler in the game's frame: %s, render size up to %ux%u -> %ux%u\n", fx_ctx ? rt_fsr4_name(fx_ctx) : "FAILED (engine FSR 1 stays)", rw, rh, ow, oh); fflush(stderr);
    fx_reset = 1; return fx_ctx != NULL;
}
static void fx_ib(uint64_t cmd, uint64_t img, uint32_t aspect, uint32_t from, uint32_t to, uint32_t sa, uint32_t da, uint32_t ss, uint32_t ds) { mbg_barrier(cmd, img, aspect, from, to, sa, da, ss, ds); }
static void fx_depth(uint64_t cmd) {   /* end of the scene shading pass: its depth -> fx_dimg (R32F, left in SHADER_READ_ONLY) */
    if (!fx_setup()) return;
    uint32_t w = tl_fx_w, h = tl_fx_h;
    if (!fx_imgs || w > fx_cw || h > fx_ch) return;   /* sized at the EASU pass (needs the output size); first frames skip */
    int k = -1; pthread_mutex_lock(&fx_cache_mu);
    for (int i = 0; i < fx_ndset; i++) if (fx_dsets[i].img == tl_fx_img) k = i;
    if (k < 0) { uint64_t v = fx_view_of(tl_fx_img, tl_fx_fmt, 2); if (!v) { pthread_mutex_unlock(&fx_cache_mu); return; }
        for (int i = 0; i < fx_ndset; i++) if (!fx_dsets[i].img) { k = i; break; }   /* [fsr4live] a slot freed by fx_forget_image */
        if (k >= 0) {}
        else if (fx_ndset < 16) { uint64_t s = fx_alloc_set(fx_dslA); if (!s) { ((void (*)(void *, uint64_t, void *))VKF("vkDestroyImageView"))(last_device, v, NULL); pthread_mutex_unlock(&fx_cache_mu); return; } k = fx_ndset++; fx_dsets[k].set = s; }
        else { k = fx_dnext; fx_dnext = (fx_dnext + 1) % 16;   /* the oldest entry (16 images ago: long done on the GPU) */
               ((void (*)(void *, uint64_t, void *))VKF("vkDestroyImageView"))(last_device, fx_dsets[k].view, NULL); }
        fx_dsets[k].img = tl_fx_img; fx_dsets[k].view = v; fx_write(fx_dsets[k].set, v, 4, fx_dview); }
    uint64_t dset = fx_dsets[k].set; pthread_mutex_unlock(&fx_cache_mu);
    uint32_t L = tl_fx_fin ? tl_fx_fin : 3;
    fx_ib(cmd, tl_fx_img, 6, L, 4, 0x400, 0x20, 0x100 | 0x200, 0x800);                     /* depth: attachment -> read-only */
    fx_ib(cmd, fx_dimg, 1, fx_dlay == 5 ? 5 : 0, 1, 0x20, 0x40, 0x800 | 0x80, 0x800);
    ((void (*)(uint64_t, uint32_t, uint64_t))GVK("vkCmdBindPipeline"))(cmd, 1, fx_pipeD);
    ((void (*)(uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, const void *, uint32_t, const void *))GVK("vkCmdBindDescriptorSets"))(cmd, 1, fx_plA, 0, 1, &dset, 0, NULL);
    ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t))GVK("vkCmdDispatch"))(cmd, (w + 7) / 8, (h + 7) / 8, 1);
    fx_ib(cmd, fx_dimg, 1, 1, 5, 0x40, 0x20, 0x800, 0x800 | 0x80); fx_dlay = 5;
    fx_ib(cmd, tl_fx_img, 6, 4, L, 0x20, 0x400 | 0x200, 0x800, 0x100 | 0x200);              /* back for the game */
    trk_restore(cmd);
    fx_f_depth = rt_vk_frames_total();
}
static uint64_t fx_blit_pipe(uint32_t fmt, uint32_t fin, uint64_t *rp_out) {
    for (int i = 0; i < fx_ngp; i++) if (fx_gp[i].fmt == fmt && fx_gp[i].fin == fin) { *rp_out = fx_gp[i].rp; return fx_gp[i].pipe; }
    if (fx_ngp >= 4) return 0;
    uint8_t at[36]; memset(at, 0, sizeof at); *(uint32_t *)(at + 4) = fmt; *(uint32_t *)(at + 8) = 1; *(uint32_t *)(at + 12) = 2; *(uint32_t *)(at + 16) = 0;   /* DONT_CARE, STORE */
    *(uint32_t *)(at + 20) = 2; *(uint32_t *)(at + 24) = 1; *(uint32_t *)(at + 28) = fin; *(uint32_t *)(at + 32) = fin;
    uint8_t cref[8]; *(uint32_t *)cref = 0; *(uint32_t *)(cref + 4) = 2;
    uint8_t sp[72]; memset(sp, 0, sizeof sp); *(uint32_t *)(sp + 24) = 1; *(uint64_t *)(sp + 32) = (uint64_t)(uintptr_t)cref;
    uint8_t dep[2][28]; memset(dep, 0, sizeof dep);
    *(uint32_t *)dep[0] = ~0u; *(uint32_t *)(dep[0] + 4) = 0; *(uint32_t *)(dep[0] + 8) = 0x400 | 0x800 | 0x80; *(uint32_t *)(dep[0] + 12) = 0x400 | 0x80;
    *(uint32_t *)(dep[0] + 16) = 0x100 | 0x40; *(uint32_t *)(dep[0] + 20) = 0x100 | 0x20;
    *(uint32_t *)dep[1] = 0; *(uint32_t *)(dep[1] + 4) = ~0u; *(uint32_t *)(dep[1] + 8) = 0x400; *(uint32_t *)(dep[1] + 12) = 0x80 | 0x800 | 0x400;
    *(uint32_t *)(dep[1] + 16) = 0x100; *(uint32_t *)(dep[1] + 20) = 0x20 | 0x100;
    uint8_t rc[64]; memset(rc, 0, sizeof rc); *(int32_t *)rc = 38; *(uint32_t *)(rc + 20) = 1; *(uint64_t *)(rc + 24) = (uint64_t)(uintptr_t)at;
    *(uint32_t *)(rc + 32) = 1; *(uint64_t *)(rc + 40) = (uint64_t)(uintptr_t)sp; *(uint32_t *)(rc + 48) = 2; *(uint64_t *)(rc + 56) = (uint64_t)(uintptr_t)dep;
    uint64_t rp = 0; if (((PFN_Create)VKF("vkCreateRenderPass"))(last_device, rc, NULL, &rp) != 0) return 0;
    uint8_t st[2][48]; memset(st, 0, sizeof st);
    *(int32_t *)st[0] = 18; *(uint32_t *)(st[0] + 20) = 0x1; *(uint64_t *)(st[0] + 24) = fx_vs; *(uint64_t *)(st[0] + 32) = (uint64_t)(uintptr_t)"main";
    *(int32_t *)st[1] = 18; *(uint32_t *)(st[1] + 20) = 0x10; *(uint64_t *)(st[1] + 24) = fx_fs; *(uint64_t *)(st[1] + 32) = (uint64_t)(uintptr_t)"main";
    uint8_t vi[48]; memset(vi, 0, sizeof vi); *(int32_t *)vi = 19;
    uint8_t ia[32]; memset(ia, 0, sizeof ia); *(int32_t *)ia = 20; *(uint32_t *)(ia + 20) = 3;
    uint8_t vp[48]; memset(vp, 0, sizeof vp); *(int32_t *)vp = 22; *(uint32_t *)(vp + 20) = 1; *(uint32_t *)(vp + 32) = 1;
    uint8_t rs[64]; memset(rs, 0, sizeof rs); *(int32_t *)rs = 23; *(float *)(rs + 56) = 1.0f;
    uint8_t ms[48]; memset(ms, 0, sizeof ms); *(int32_t *)ms = 24; *(uint32_t *)(ms + 20) = 1;
    uint8_t cba[32]; memset(cba, 0, sizeof cba); *(uint32_t *)(cba + 28) = 0xF;
    uint8_t cb[56]; memset(cb, 0, sizeof cb); *(int32_t *)cb = 26; *(uint32_t *)(cb + 28) = 1; *(uint64_t *)(cb + 32) = (uint64_t)(uintptr_t)cba;
    uint32_t dyn[2] = { 0, 1 }; uint8_t dy[32]; memset(dy, 0, sizeof dy); *(int32_t *)dy = 27; *(uint32_t *)(dy + 20) = 2; *(uint64_t *)(dy + 24) = (uint64_t)(uintptr_t)dyn;
    uint8_t gp[144]; memset(gp, 0, sizeof gp); *(int32_t *)gp = 28; *(uint32_t *)(gp + 20) = 2; *(uint64_t *)(gp + 24) = (uint64_t)(uintptr_t)st;
    *(uint64_t *)(gp + 32) = (uint64_t)(uintptr_t)vi; *(uint64_t *)(gp + 40) = (uint64_t)(uintptr_t)ia; *(uint64_t *)(gp + 56) = (uint64_t)(uintptr_t)vp;
    *(uint64_t *)(gp + 64) = (uint64_t)(uintptr_t)rs; *(uint64_t *)(gp + 72) = (uint64_t)(uintptr_t)ms; *(uint64_t *)(gp + 88) = (uint64_t)(uintptr_t)cb;
    *(uint64_t *)(gp + 96) = (uint64_t)(uintptr_t)dy; *(uint64_t *)(gp + 104) = fx_plB; *(uint64_t *)(gp + 112) = rp; *(int32_t *)(gp + 136) = -1;
    uint64_t pipe = 0;
    if (((VkResult (*)(void *, uint64_t, uint32_t, void *, void *, uint64_t *))VKF("vkCreateGraphicsPipelines"))(last_device, 0, 1, gp, NULL, &pipe) != 0) return 0;
    fx_gp[fx_ngp].fmt = fmt; fx_gp[fx_ngp].fin = fin; fx_gp[fx_ngp].rp = rp; fx_gp[fx_ngp].pipe = pipe; fx_ngp++;
    *rp_out = rp; return pipe;
}
static uint32_t fx_state_of(uint32_t lay) { return lay == 1 ? FFX_API_RESOURCE_STATE_UNORDERED_ACCESS : FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ; }
static struct FfxApiResource fx_res(uint64_t img, uint32_t ffmt, uint32_t w, uint32_t h, uint32_t usage, uint32_t state) {
    struct FfxApiResource r; memset(&r, 0, sizeof r);
    r.resource = (void *)(uintptr_t)img; r.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D; r.description.format = ffmt;
    r.description.width = w; r.description.height = h; r.description.depth = 1; r.description.mipCount = 1; r.description.usage = usage; r.state = state;
    return r;
}
/* Jitter. The game's view setup (0x1acc770..0x1acc994) takes the SMAA T2X sub-pixel offset from small tables indexed by
 * its frame counter: img+0x4a1ab0 (-0.25 0.25 | 0.25 -0.25), img+0x49ff80 (2 pairs), img+0x567500 (4 pairs), scaled
 * afterwards (0x10d143c, a dvar). [graphics] fsr4_jitter = 0 (default): FSR is told 0 and the game's own +-0.25 pixel
 * T2X jitter stays in the picture. 1 (EXPERIMENT, not verified): every table entry gets this frame's Halton(2,3) offset
 * (pixels, render size) for the next frame and FSR is told the value written one frame earlier; fsr4_jitter_flip bit 0 /
 * bit 1 negate x / y of what FSR is told. */
static float fx_halton(int i, int b) { float f = 1.f, r = 0.f; while (i > 0) { f /= (float)b; r += f * (float)(i % b); i /= b; } return r; }
static void fx_jitter(float *x, float *y) {
    static float px, py; static int idx;
    *x = 0.f; *y = 0.f;
    if (atoi(rt_setting("graphics", "fsr4_jitter", "0")) != 1) return;
    int flip = atoi(rt_setting("graphics", "fsr4_jitter_flip", "0"));
    *x = (flip & 1) ? -px : px; *y = (flip & 2) ? -py : py;   /* what the game used for this frame */
    int phases = (int)(8.0f * ((float)fx_cow / (float)(fx_rw ? fx_rw : 1)) * ((float)fx_cow / (float)(fx_rw ? fx_rw : 1)) + 0.5f); if (phases < 8) phases = 8;
    idx = idx % phases + 1;
    px = fx_halton(idx, 2) - 0.5f; py = fx_halton(idx, 3) - 0.5f;
    static const uint32_t tabs[3][2] = { { 0x4a1ab0, 2 }, { 0x49ff80, 2 }, { 0x567500, 4 } };
    for (int t = 0; t < 3; t++) for (uint32_t k = 0; k < tabs[t][1]; k++) { float *e = (float *)(uintptr_t)(rt_img_base + tabs[t][0] + 8ull * k); e[0] = px; e[1] = py; }
}
static void fx_upscale(uint64_t cmd) {   /* end of the engine's EASU pass */
    long long fr = rt_vk_frames_total();
    uint32_t rw = fx_rw, rh = fx_rh, ow = tl_fx_w, oh = tl_fx_h;
    static int why_log; const char *why = NULL;
    if (!fx_setup()) return;
    if (tl_fx_kind_cur == 2) { ow = pcfg_dw; oh = pcfg_dh; if (!ow || !oh) return; }   /* [pcfg] alone: sized for the frame shown */
    if (!fx_sized(rw, rh, ow, oh)) why = fx_up() ? "no upscaler context" : "no images";
    else if (fx_f_depth != fr) why = "no depth this frame";
    else if (!fx_mv_img || fx_f_mv < fr - 1) why = "no motion vectors";
    if (why) { if (why_log < 10 || (fx_diag() && fr % 600 == 0)) { why_log++; fprintf(stderr, "[fsr4] frame %lld: engine EASU kept (%s) [dispatches %ld, mv-pass dispatches %ld, barriers after it %ld (last image %llx), r32 storage images %d, compute binds %ld]\n", fr, why, fx_d_disp, fx_d_mvdisp, fx_d_bar, (unsigned long long)fx_d_lastimg, fx_nr32, fx_d_cbind); fflush(stderr); } return; }
    pthread_mutex_lock(&fx_cache_mu);
    uint64_t mvimg = fx_mv_img, ldrimg = fx_ldr_img; uint32_t mvl = fx_mv_lay == 1 ? 1 : 5;
    if (!mvimg || !ldrimg) { pthread_mutex_unlock(&fx_cache_mu); return; }   /* [fsr4live] destroyed since it was noted */
    int k = -1; for (int i = 0; i < fx_nmset; i++) if (fx_msets[i].img == mvimg && fx_msets[i].lay == mvl) k = i;
    if (k < 0) { uint64_t v = fx_view_of(mvimg, 100, 1); if (!v) { pthread_mutex_unlock(&fx_cache_mu); return; }
        for (int i = 0; i < fx_nmset; i++) if (!fx_msets[i].img) { k = i; break; }   /* [fsr4live] a slot freed by fx_forget_image */
        if (k >= 0) {}
        else if (fx_nmset < 16) { uint64_t s = fx_alloc_set(fx_dslA); if (!s) { ((void (*)(void *, uint64_t, void *))VKF("vkDestroyImageView"))(last_device, v, NULL); pthread_mutex_unlock(&fx_cache_mu); return; } k = fx_nmset++; fx_msets[k].set = s; }
        else { k = fx_mnext; fx_mnext = (fx_mnext + 1) % 16; ((void (*)(void *, uint64_t, void *))VKF("vkDestroyImageView"))(last_device, fx_msets[k].view, NULL); }
        fx_msets[k].img = mvimg; fx_msets[k].view = v; fx_msets[k].lay = mvl; fx_write(fx_msets[k].set, v, mvl, fx_mview); }
    uint64_t mset = fx_msets[k].set; pthread_mutex_unlock(&fx_cache_mu);
    /* 1. motion vectors -> RG16F at the render size */
    fx_ib(cmd, fx_mimg, 1, fx_mlay == 5 ? 5 : 0, 1, 0x20, 0x40, 0x800 | 0x80, 0x800);
    ((void (*)(uint64_t, uint32_t, uint64_t))GVK("vkCmdBindPipeline"))(cmd, 1, fx_pipeM);
    ((void (*)(uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, const void *, uint32_t, const void *))GVK("vkCmdBindDescriptorSets"))(cmd, 1, fx_plA, 0, 1, &mset, 0, NULL);
    float pc[4] = { (float)rw, (float)rh, (float)fx_mv_w, (float)fx_mv_h };
    ((void (*)(uint64_t, uint64_t, uint32_t, uint32_t, uint32_t, const void *))GVK("vkCmdPushConstants"))(cmd, fx_plA, 0x20, 0, 16, pc);
    ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t))GVK("vkCmdDispatch"))(cmd, (rw + 7) / 8, (rh + 7) / 8, 1);
    fx_ib(cmd, fx_mimg, 1, 1, 5, 0x40, 0x20, 0x800, 0x800); fx_mlay = 5;
    if (pcfg_on()) pcfg_prepare(cmd, rw, rh);   /* [pcfg] */
    if (!fx_up()) { trk_restore(cmd); return; }
    fx_ib(cmd, fx_oimg, 1, fx_olay == 5 ? 5 : 0, 1, 0x20, 0x40 | 0x20, 0x80 | 0x800, 0x800); fx_olay = 1;
    /* 2. FSR */
    struct ffxDispatchDescUpscale d; memset(&d, 0, sizeof d);
    d.commandList = (void *)(uintptr_t)cmd;
    d.color = fx_res(ldrimg, FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM, rw, rh, FFX_API_RESOURCE_USAGE_READ_ONLY, fx_state_of(fx_ldr_lay));
    d.depth = fx_res(fx_dimg, FFX_API_SURFACE_FORMAT_R32_FLOAT, fx_cw, fx_ch, FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
    d.motionVectors = fx_res(fx_mimg, FFX_API_SURFACE_FORMAT_R16G16_FLOAT, fx_cw, fx_ch, FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
    d.output = fx_res(fx_oimg, FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM, ow, oh, FFX_API_RESOURCE_USAGE_UAV, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    fx_jitter(&d.jitterOffset.x, &d.jitterOffset.y);
    d.motionVectorScale.x = (float)rw; d.motionVectorScale.y = (float)rh;
    d.renderSize.width = rw; d.renderSize.height = rh; d.upscaleSize.width = ow; d.upscaleSize.height = oh;
    double now = mono(); d.frameTimeDelta = fx_tlast > 0 ? (float)((now - fx_tlast) * 1000.0) : 16.6f; if (d.frameTimeDelta > 100.f) d.frameTimeDelta = 100.f; fx_tlast = now;
    { static uint32_t prw, prh; if (rw != prw || rh != prh) { prw = rw; prh = rh; fx_reset = 1; } }   /* new render size: start the history again */
    d.preExposure = 1.0f; d.reset = fx_reset; fx_reset = 0;
    d.cameraNear = 4.0f; d.cameraFar = 100000.0f; d.cameraFovAngleVertical = 1.0f; d.viewSpaceToMetersFactor = 0.0254f;
    d.flags = FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB;
    int rr = rt_fsr4_dispatch(fx_ctx, &d);
    if (rr != 0) { static int nf; if (nf++ < 5) { fprintf(stderr, "[fsr4] dispatch failed (%d)\n", rr); fflush(stderr); } trk_restore(cmd); return; }
    fx_ib(cmd, fx_oimg, 1, 1, 5, 0x40, 0x20, 0x800, 0x80); fx_olay = 5;
    /* 3. onto the engine's upscale target (its own pass has just written it; RCAS reads it next) */
    uint64_t rp = 0, pipe = fx_blit_pipe(tl_fx_fmt, tl_fx_fin ? tl_fx_fin : 5, &rp);
    uint64_t fb = 0; pthread_mutex_lock(&fx_cache_mu);
    for (int i = 0; i < fx_nfb; i++) if (fx_fbs[i].fb && fx_fbs[i].view == tl_fx_view && fx_fbs[i].rp == rp) fb = fx_fbs[i].fb;
    if (pipe && !fb) {
        uint8_t fc[64]; memset(fc, 0, sizeof fc); *(int32_t *)fc = 37; *(uint64_t *)(fc + 24) = rp; *(uint32_t *)(fc + 32) = 1; *(uint64_t *)(fc + 40) = (uint64_t)(uintptr_t)&tl_fx_view;
        *(uint32_t *)(fc + 48) = ow; *(uint32_t *)(fc + 52) = oh; *(uint32_t *)(fc + 56) = 1;
        if (((PFN_Create)VKF("vkCreateFramebuffer"))(last_device, fc, NULL, &fb) != 0) fb = 0;
        else { int s = -1; for (int i = 0; i < fx_nfb; i++) if (!fx_fbs[i].fb) { s = i; break; }   /* [fsr4live] a slot freed by fx_forget_view */
               if (s < 0) s = fx_nfb < 8 ? fx_nfb++ : 0;   /* (full: slot 0's framebuffer is left, as before; its view is still alive) */
               fx_fbs[s].view = tl_fx_view; fx_fbs[s].rp = rp; fx_fbs[s].fb = fb; }
    }
    pthread_mutex_unlock(&fx_cache_mu);
    if (pipe && fb) {
        uint8_t bi[64]; memset(bi, 0, sizeof bi); *(int32_t *)bi = 43; *(uint64_t *)(bi + 16) = rp; *(uint64_t *)(bi + 24) = fb; *(uint32_t *)(bi + 40) = ow; *(uint32_t *)(bi + 44) = oh;
        ((void (*)(uint64_t, void *, uint32_t))GVK("vkCmdBeginRenderPass"))(cmd, bi, 0);
        ((void (*)(uint64_t, uint32_t, uint64_t))GVK("vkCmdBindPipeline"))(cmd, 0, pipe);
        float vp[6] = { 0, 0, (float)ow, (float)oh, 0, 1 }; uint32_t sc[4] = { 0, 0, ow, oh };
        ((void (*)(uint64_t, uint32_t, uint32_t, const void *))GVK("vkCmdSetViewport"))(cmd, 0, 1, vp);
        ((void (*)(uint64_t, uint32_t, uint32_t, const void *))GVK("vkCmdSetScissor"))(cmd, 0, 1, sc);
        ((void (*)(uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, const void *, uint32_t, const void *))GVK("vkCmdBindDescriptorSets"))(cmd, 0, fx_plB, 0, 1, &fx_oset, 0, NULL);
        ((void (*)(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t))GVK("vkCmdDraw"))(cmd, 3, 1, 0, 0);
        ((void (*)(uint64_t))GVK("vkCmdEndRenderPass"))(cmd);
    } else { static int nb; if (nb++ < 5) { fprintf(stderr, "[fsr4] blit onto the upscale target failed (format %u, layout %u)\n", tl_fx_fmt, tl_fx_fin); fflush(stderr); } }
    trk_restore_gfx(cmd); trk_restore(cmd);
    if (fx_count++ < 3 || fx_count % 3000 == 0) { fprintf(stderr, "[fsr4] frame %lld upscaled (%lld so far), %ux%u -> %ux%u, cache entries dropped for destroyed game images / views: %ld\n", fr, fx_count, rw, rh, ow, oh, fx_forgot); fflush(stderr); }
}
static void fx_end(uint64_t cmd) {
    if (!tl_fx_kind || tl_fx_cmd != cmd) { tl_fx_kind = 0; return; }
    int kind = tl_fx_kind; tl_fx_kind = 0;
    if (kind == 1) fx_depth(cmd); else if (kind == 3 || kind == 2) { tl_fx_kind_cur = kind; fx_upscale(cmd); tl_fx_kind_cur = 0; }
}

/* ======================= [pcfg] frame generation on PC (2026-12-11) =======================
 * User: "add framegen with motion vectors to the pc version". AMD FSR frame generation (FidelityFX SDK 2.4,
 * amd_fidelityfx_framegeneration_vk.dll, runtime/fsr4.c rt_fg_*), any GPU vendor. Its inputs are the game's own motion
 * vectors and depth, the same ones FSR 4 uses (fx_* above: fx_mimg RG16F UV motion, fx_dimg R32F depth, at the render
 * size); "prepare" is recorded into the game's frame right after the motion vectors are decoded (pcfg_prepare). At
 * vkQueuePresentKHR (pcfg_present) the frame the game shows goes in as presentColor, AMD's interpolation makes the frame
 * half way between it and the previous one, and that frame is presented first, on an extra image of the window's
 * swapchain, then the game's own. AMD's swapchain replacement is not used (the runtime presents itself:
 * FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY).
 * [graphics] frame_gen = 1 (SETTINGS > DISPLAY > FRAME GENERATION; the swapchain gets its extra image at the next
 * start / resolution change). With V-Sync (FIFO) the display paces the two frames; without it the runtime waits half a
 * frame between them. The HUD is part of the interpolated picture (moving HUD parts can smear a little). */
static int pcfg_on(void) {
    static int gen = -1, v; int g = rt_settings_gen();
    if (g != gen) { gen = g; v = atoi(rt_setting("graphics", "frame_gen", "0")); }
    return v == 1;
}
static uint32_t pcfg_fmt, pcfg_pmode; static int pcfg_extra;   /* the swapchain: format, present mode, extra image added */
static void *pcfg_ctx; static int pcfg_tried; static pthread_mutex_t pcfg_mu = PTHREAD_MUTEX_INITIALIZER;
static volatile uint64_t pcfg_id, pcfg_prep_id; static uint64_t pcfg_done; static double pcfg_tprep; static int pcfg_reset = 1;
static long long pcfg_made, pcfg_skipped;
static uint32_t pcfg_ffmt(uint32_t vk) {
    switch (vk) { case 37: return FFX_API_SURFACE_FORMAT_R8G8B8A8_UNORM; case 44: return FFX_API_SURFACE_FORMAT_B8G8R8A8_UNORM;
                  case 64: return FFX_API_SURFACE_FORMAT_R10G10B10A2_UNORM; default: return 0; }
}
/* h_create_swapchain: one image more and the usages frame generation needs (read the game's frame, write ours) */
static void pcfg_swapchain(uint32_t *u, const uint32_t *caps, uint32_t game_w, uint32_t game_h) {
    pcfg_extra = 0;
    if (!pcfg_on()) return;
    uint32_t maxc = caps[1];
    if (!maxc || u[8] + 1 <= maxc) { u[8] += 1; pcfg_extra = 1; }
    if (caps[12] & 2) u[14] |= 2; if (caps[12] & 4) u[14] |= 4;   /* TRANSFER_DST (our frame in), SAMPLED (the game's frame read) */
    fprintf(stderr, "[pcfg] frame generation: swapchain %u images%s, game frame %ux%u\n", u[8], pcfg_extra ? " (one extra)" : " (no extra image possible)", game_w, game_h); fflush(stderr);
}
static void pcfg_swapchain_made(uint32_t gw, uint32_t gh, uint32_t fmt, uint32_t pmode) {
    if (pcfg_dw != gw || pcfg_dh != gh || pcfg_fmt != fmt) {   /* new size / format: new context */
        pthread_mutex_lock(&pcfg_mu);
        if (pcfg_ctx) { ((VkResult (*)(void *))VKF("vkDeviceWaitIdle"))(last_device); rt_fg_destroy(pcfg_ctx); pcfg_ctx = NULL; }
        pcfg_tried = 0; pcfg_reset = 1; pthread_mutex_unlock(&pcfg_mu);
    }
    pcfg_dw = gw; pcfg_dh = gh; pcfg_fmt = fmt; pcfg_pmode = pmode;
}
static int pcfg_ready(void) {   /* pcfg_mu held */
    if (pcfg_ctx) return 1;
    if (pcfg_tried || !pcfg_dw || !last_device) return 0;
    pcfg_tried = 1;
    uint32_t ff = pcfg_ffmt(pcfg_fmt);
    if (!ff) { fprintf(stderr, "[pcfg] frame generation: swapchain format %u not supported\n", pcfg_fmt); fflush(stderr); return 0; }
    pcfg_ctx = rt_fg_create(last_phys, last_device, get_export("vkGetDeviceProcAddr"), pcfg_dw, pcfg_dh, pcfg_dw, pcfg_dh, ff,
                            FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED | FFX_FRAMEGENERATION_ENABLE_DEPTH_INFINITE);
    fprintf(stderr, "[pcfg] frame generation: %s, %ux%u, swapchain format %u%s\n", pcfg_ctx ? rt_fg_name(pcfg_ctx) : "FAILED", pcfg_dw, pcfg_dh, pcfg_fmt,
            pcfg_extra ? "" : " (no extra swapchain image: restart the game for smooth output)"); fflush(stderr);
    pcfg_reset = 1;
    return pcfg_ctx != NULL;
}
/* fx_upscale, right after the motion vectors are decoded (game's command buffer) */
static void pcfg_prepare(uint64_t cmd, uint32_t rw, uint32_t rh) {
    pthread_mutex_lock(&pcfg_mu);
    if (!pcfg_ready()) { pthread_mutex_unlock(&pcfg_mu); return; }
    uint64_t id = pcfg_id + 1;
    rt_fg_configure(pcfg_ctx, 1, FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY, id, pcfg_dw, pcfg_dh);
    struct ffxDispatchDescFrameGenerationPrepareV2 d; memset(&d, 0, sizeof d);
    d.frameID = id; d.flags = FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY; d.commandList = (void *)(uintptr_t)cmd;
    d.renderSize.width = rw; d.renderSize.height = rh; d.motionVectorScale.x = (float)rw; d.motionVectorScale.y = (float)rh;
    double now = mono(); d.frameTimeDelta = pcfg_tprep > 0 ? (float)((now - pcfg_tprep) * 1000.0) : 16.6f; if (d.frameTimeDelta > 100.f) d.frameTimeDelta = 100.f; pcfg_tprep = now;
    d.reset = pcfg_reset; d.cameraNear = 4.0f; d.cameraFar = 100000.0f; d.cameraFovAngleVertical = 1.0f; d.viewSpaceToMetersFactor = 0.0254f;
    d.depth = fx_res(fx_dimg, FFX_API_SURFACE_FORMAT_R32_FLOAT, fx_cw, fx_ch, FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
    d.motionVectors = fx_res(fx_mimg, FFX_API_SURFACE_FORMAT_R16G16_FLOAT, fx_cw, fx_ch, FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
    int r = rt_fg_prepare(pcfg_ctx, &d);
    if (r == 0) { pcfg_id = id; pcfg_prep_id = id; }
    else { static int nf; if (nf++ < 5) { fprintf(stderr, "[pcfg] prepare failed (%d)\n", r); fflush(stderr); } }
    pthread_mutex_unlock(&pcfg_mu);
}
/* ---- present side ---- */
typedef struct { uint64_t sc; uint32_t n; uint64_t img[SC_MAX]; } PcfgImgs;
static PcfgImgs pcfg_si;
static uint64_t pcfg_pool, pcfg_out, pcfg_outmem, pcfg_sem_x[2], pcfg_sem_a[2], pcfg_sem_p[2], pcfg_fence[2]; static void *pcfg_cmd[4];
static uint32_t pcfg_out_w, pcfg_out_h, pcfg_out_fmt, pcfg_out_lay; static int pcfg_slot, pcfg_fam = -1;
static int pcfg_sent[2];   /* [fgfence] pcfg_fence[i] belongs to a submit the driver took. After one that failed, every second frame waited a whole second for it */
static int pcfg_objects(void *dev, uint32_t fam) {
    if (pcfg_pool && (int)fam == pcfg_fam) return 1;
    if (pcfg_pool) return 0;   /* another queue family: not handled */
    uint8_t pc[24]; memset(pc, 0, sizeof pc); *(int32_t *)pc = 39; *(uint32_t *)(pc + 16) = 2; *(uint32_t *)(pc + 20) = fam;   /* RESET_COMMAND_BUFFER */
    if (((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreateCommandPool"))(dev, pc, NULL, &pcfg_pool) != 0) return 0;
    uint8_t ai[32]; memset(ai, 0, sizeof ai); *(int32_t *)ai = 40; *(uint64_t *)(ai + 16) = pcfg_pool; *(uint32_t *)(ai + 28) = 4;
    if (((VkResult (*)(void *, void *, void **))VKF("vkAllocateCommandBuffers"))(dev, ai, pcfg_cmd) != 0) return 0;
    for (int i = 0; i < 2; i++) {
        uint8_t si[24]; memset(si, 0, sizeof si); *(int32_t *)si = 9;
        uint8_t fi[24]; memset(fi, 0, sizeof fi); *(int32_t *)fi = 8; *(uint32_t *)(fi + 16) = 1;   /* signalled */
        if (((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreateSemaphore"))(dev, si, NULL, &pcfg_sem_x[i]) != 0 ||
            ((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreateSemaphore"))(dev, si, NULL, &pcfg_sem_a[i]) != 0 ||
            ((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreateSemaphore"))(dev, si, NULL, &pcfg_sem_p[i]) != 0 ||
            ((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreateFence"))(dev, fi, NULL, &pcfg_fence[i]) != 0) return 0;
    }
    pcfg_fam = (int)fam; return 1;
}
static int pcfg_out_image(void *dev, uint32_t w, uint32_t h, uint32_t fmt) {
    if (pcfg_out && pcfg_out_w == w && pcfg_out_h == h && pcfg_out_fmt == fmt) return 1;
    if (pcfg_out) { ((VkResult (*)(void *))VKF("vkDeviceWaitIdle"))(dev); ((void (*)(void *, uint64_t, void *))VKF("vkDestroyImage"))(dev, pcfg_out, NULL);
        ((void (*)(void *, uint64_t, void *))VKF("vkFreeMemory"))(dev, pcfg_outmem, NULL); pcfg_out = 0; }
    uint8_t ii[88]; memset(ii, 0, sizeof ii);
    *(int32_t *)ii = 14; *(uint32_t *)(ii + 20) = 1; *(uint32_t *)(ii + 24) = fmt; *(uint32_t *)(ii + 28) = w; *(uint32_t *)(ii + 32) = h; *(uint32_t *)(ii + 36) = 1;
    *(uint32_t *)(ii + 40) = 1; *(uint32_t *)(ii + 44) = 1; *(uint32_t *)(ii + 48) = 1; *(uint32_t *)(ii + 56) = 8 | 4 | 1 | 2;   /* STORAGE, SAMPLED, TRANSFER_SRC/DST */
    if (((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkCreateImage"))(dev, ii, NULL, &pcfg_out) != 0) { pcfg_out = 0; return 0; }
    uint64_t rq[3]; ((void (*)(void *, uint64_t, void *))VKF("vkGetImageMemoryRequirements"))(dev, pcfg_out, rq);
    int t = mem_type((uint32_t)rq[2], 1); if (t < 0) t = mem_type((uint32_t)rq[2], 0);
    uint8_t ai[32]; memset(ai, 0, sizeof ai); *(int32_t *)ai = 5; *(uint64_t *)(ai + 16) = rq[0]; *(uint32_t *)(ai + 24) = (uint32_t)t;
    if (((VkResult (*)(void *, void *, void *, uint64_t *))VKF("vkAllocateMemory"))(dev, ai, NULL, &pcfg_outmem) != 0 ||
        ((VkResult (*)(void *, uint64_t, uint64_t, uint64_t))VKF("vkBindImageMemory"))(dev, pcfg_out, pcfg_outmem, 0) != 0) {
        ((void (*)(void *, uint64_t, void *))VKF("vkDestroyImage"))(dev, pcfg_out, NULL); pcfg_out = 0; return 0; }
    pcfg_out_w = w; pcfg_out_h = h; pcfg_out_fmt = fmt; pcfg_out_lay = 0; return 1;
}
/* h_queue_present, before the game's frame is shown. pi = the game's VkPresentInfoKHR (copy); its wait semaphores are
 * taken over (our work waits for them) and replaced by ours. host_present = the driver's vkQueuePresentKHR. */
static void pcfg_present(uint64_t queue, uint8_t *pi, VkResult (*host_present)(uint64_t, void *)) {
    if (!pcfg_on() || !pcfg_ctx) return;
    uint64_t prep = pcfg_prep_id; if (!prep || prep == pcfg_done) return;   /* no new game frame prepared since the last present */
    if (*(uint32_t *)(pi + 32) != 1) return;
    uint64_t sc = *(uint64_t *)(uintptr_t)*(uint64_t *)(pi + 40); uint32_t i = *(const uint32_t *)(uintptr_t)*(uint64_t *)(pi + 48);
    pthread_mutex_lock(&vk_mu);
    VSwap *v = vswap_find(sc); void *dev = v ? v->dev : plain_dev;
    uint64_t src = 0, dst_imgs[SC_MAX]; uint32_t ndst = 0, dw, dh;
    if (v) { src = i < v->n ? v->virt[i] : 0; ndst = v->n; memcpy(dst_imgs, v->real, sizeof dst_imgs); dw = v->ww; dh = v->wh; }
    else {
        if (sc != plain_sc || !dev) { pthread_mutex_unlock(&vk_mu); return; }
        if (pcfg_si.sc != sc) { pcfg_si.sc = sc; pcfg_si.n = SC_MAX; if (((VkResult (*)(void *, uint64_t, uint32_t *, uint64_t *))VKF("vkGetSwapchainImagesKHR"))(dev, sc, &pcfg_si.n, pcfg_si.img) < 0) pcfg_si.n = 0; }
        ndst = pcfg_si.n; memcpy(dst_imgs, pcfg_si.img, sizeof dst_imgs); src = i < ndst ? dst_imgs[i] : 0; dw = plain_w; dh = plain_h;
    }
    pthread_mutex_lock(&astc_mu); uintptr_t fam = (uintptr_t)hm_get(&m_queue_family, queue); pthread_mutex_unlock(&astc_mu);
    uint32_t sw = pcfg_dw, shh = pcfg_dh, fmt = v ? v->fmt : plain_fmt;
    if (!src || !pcfg_objects(dev, fam ? (uint32_t)(fam - 1) : 0) || !pcfg_out_image(dev, sw, shh, fmt)) { pthread_mutex_unlock(&vk_mu); pcfg_skipped++; return; }
    pcfg_done = prep;
    int s = pcfg_slot; pcfg_slot ^= 1;
    if (pcfg_sent[s]) ((VkResult (*)(void *, uint32_t, uint64_t *, uint32_t, uint64_t))VKF("vkWaitForFences"))(dev, 1, &pcfg_fence[s], 1, 1000000000ull);
    pcfg_sent[s] = 0;
    ((VkResult (*)(void *, uint32_t, uint64_t *))VKF("vkResetFences"))(dev, 1, &pcfg_fence[s]);
    uint32_t j = 0; int have = 0;
    /* 1. generate (waits for the game's frame) */
    void *c1 = pcfg_cmd[2 * s], *c2 = pcfg_cmd[2 * s + 1];
    uint8_t bi[32]; memset(bi, 0, sizeof bi); *(int32_t *)bi = 42; *(uint32_t *)(bi + 16) = 1;
    ((VkResult (*)(void *, uint32_t))VKF("vkResetCommandBuffer"))(c1, 0);
    ((VkResult (*)(void *, void *))VKF("vkBeginCommandBuffer"))(c1, bi);
    barrier(c1, src, 0, 0x20, 1000001002, 5, 0x10000, 0x800);                                 /* the game's frame: PRESENT_SRC -> SHADER_READ */
    barrier(c1, pcfg_out, 0x1000 | 0x800, 0x40 | 0x20, pcfg_out_lay, 1, 0x1000 | 0x800, 0x800); /* ours -> GENERAL */
    pthread_mutex_lock(&pcfg_mu);
    struct ffxDispatchDescFrameGeneration d; memset(&d, 0, sizeof d);
    d.commandList = c1; d.numGeneratedFrames = 1; d.reset = pcfg_reset; pcfg_reset = 0; d.frameID = prep;
    d.backbufferTransferFunction = FFX_API_BACKBUFFER_TRANSFER_FUNCTION_SRGB;
    d.presentColor = fx_res(src, pcfg_ffmt(fmt), sw, shh, FFX_API_RESOURCE_USAGE_READ_ONLY, FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ);
    d.outputs[0] = fx_res(pcfg_out, pcfg_ffmt(fmt), sw, shh, FFX_API_RESOURCE_USAGE_UAV, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    d.generationRect.width = (int32_t)sw; d.generationRect.height = (int32_t)shh;
    int gr = rt_fg_dispatch(pcfg_ctx, &d);
    pthread_mutex_unlock(&pcfg_mu);
    if (gr == 0) {   /* an image of the window's swapchain for our frame (2 ms at most: none free = no generated frame this time) */
        VkResult ar = ((VkResult (*)(void *, uint64_t, uint64_t, uint64_t, uint64_t, uint32_t *))VKF("vkAcquireNextImageKHR"))(dev, sc, 2000000ull, pcfg_sem_a[s], 0, &j);
        have = (ar == 0 || ar == 1000001003) && j < ndst;
        if (!have && ar != 2 && ar != 1) { static int nf; if (nf++ < 5) fprintf(stderr, "[pcfg] extra swapchain image: %d\n", ar); }
    }
    barrier(c1, src, 0x20, 0, 5, 1000001002, 0x800, 0x2000);                                  /* back for the game's present */
    barrier(c1, pcfg_out, 0x40, 0x800, 1, 6, 0x800, 0x1000); pcfg_out_lay = 6;                 /* -> TRANSFER_SRC */
    ((VkResult (*)(void *))VKF("vkEndCommandBuffer"))(c1);
    uint32_t nw = *(uint32_t *)(pi + 16); uint32_t stg[16]; for (uint32_t k = 0; k < 16; k++) stg[k] = 0x10000;   /* ALL_COMMANDS */
    if (nw > 16) nw = 16;
    uint8_t s1[72]; memset(s1, 0, sizeof s1);
    *(int32_t *)s1 = 4; *(uint32_t *)(s1 + 16) = nw; *(uint64_t *)(s1 + 24) = *(uint64_t *)(pi + 24); *(uint64_t *)(s1 + 32) = (uint64_t)(uintptr_t)stg;
    *(uint32_t *)(s1 + 40) = 1; *(uint64_t *)(s1 + 48) = (uint64_t)(uintptr_t)&c1; *(uint32_t *)(s1 + 56) = 1; *(uint64_t *)(s1 + 64) = (uint64_t)(uintptr_t)&pcfg_sem_x[s];
    VkResult r1 = ((VkResult (*)(uint64_t, uint32_t, void *, uint64_t))VKF("vkQueueSubmit"))(queue, 1, s1, have ? 0 : pcfg_fence[s]);
    if (r1 != 0) { pthread_mutex_unlock(&vk_mu); static int nf; if (nf++ < 5) fprintf(stderr, "[pcfg] submit failed (%d)\n", r1); pcfg_skipped++; return; }
    pcfg_sent[s] = !have;
    *(uint32_t *)(pi + 16) = 1; *(uint64_t *)(pi + 24) = (uint64_t)(uintptr_t)&pcfg_sem_x[s];   /* the game's present / scaled blit waits for us */
    if (have) {
        /* 2. our frame onto the acquired image, 3. present it */
        ((VkResult (*)(void *, uint32_t))VKF("vkResetCommandBuffer"))(c2, 0);
        ((VkResult (*)(void *, void *))VKF("vkBeginCommandBuffer"))(c2, bi);
        barrier(c2, dst_imgs[j], 0, 0x1000, 0, 7, 0x1000, 0x1000);
        int32_t lb[4] = { 0, 0, (int32_t)dw, (int32_t)dh }; if (v && lb_rect(dw, dh, lb)) lb_clear(c2, dst_imgs[j]);              /* F11: same placement as the game's frame */
        uint8_t rg[80]; memset(rg, 0, sizeof rg);
        *(uint32_t *)rg = 1; *(uint32_t *)(rg + 12) = 1; *(int32_t *)(rg + 28) = (int32_t)sw; *(int32_t *)(rg + 32) = (int32_t)shh; *(int32_t *)(rg + 36) = 1;
        *(uint32_t *)(rg + 40) = 1; *(uint32_t *)(rg + 52) = 1; *(int32_t *)(rg + 56) = lb[0]; *(int32_t *)(rg + 60) = lb[1];
        *(int32_t *)(rg + 68) = lb[2]; *(int32_t *)(rg + 72) = lb[3]; *(int32_t *)(rg + 76) = 1;
        ((void (*)(void *, uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, void *, uint32_t))VKF("vkCmdBlitImage"))(c2, pcfg_out, 6, dst_imgs[j], 7, 1, rg, 1);
        barrier(c2, dst_imgs[j], 0x1000, 0, 7, 1000001002, 0x1000, 0x2000);
        { static int gen = -1, dbg; int g = rt_settings_gen(); if (g != gen) { gen = g; dbg = atoi(rt_setting("debug", "pcfg_show_gen", "0")); }
          if (dbg && src != dst_imgs[j]) {   /* [debug] pcfg_show_gen=1: the generated frame also over the game's own (screenshots show it) */
            barrier(c2, src, 0, 0x1000, 1000001002, 7, 0x1000, 0x1000);
            uint8_t r3[80]; memset(r3, 0, sizeof r3);
            *(uint32_t *)r3 = 1; *(uint32_t *)(r3 + 12) = 1; *(int32_t *)(r3 + 28) = (int32_t)sw; *(int32_t *)(r3 + 32) = (int32_t)shh; *(int32_t *)(r3 + 36) = 1;
            *(uint32_t *)(r3 + 40) = 1; *(uint32_t *)(r3 + 52) = 1; *(int32_t *)(r3 + 68) = (int32_t)sw; *(int32_t *)(r3 + 72) = (int32_t)shh; *(int32_t *)(r3 + 76) = 1;
            ((void (*)(void *, uint64_t, uint32_t, uint64_t, uint32_t, uint32_t, void *, uint32_t))VKF("vkCmdBlitImage"))(c2, pcfg_out, 6, src, 7, 1, r3, 0);
            barrier(c2, src, 0x1000, 0, 7, 1000001002, 0x1000, 0x2000); } }
        ((VkResult (*)(void *))VKF("vkEndCommandBuffer"))(c2);
        uint32_t st2 = 0x1000;
        uint8_t s2[72]; memset(s2, 0, sizeof s2);
        *(int32_t *)s2 = 4; *(uint32_t *)(s2 + 16) = 1; *(uint64_t *)(s2 + 24) = (uint64_t)(uintptr_t)&pcfg_sem_a[s]; *(uint64_t *)(s2 + 32) = (uint64_t)(uintptr_t)&st2;
        *(uint32_t *)(s2 + 40) = 1; *(uint64_t *)(s2 + 48) = (uint64_t)(uintptr_t)&c2; *(uint32_t *)(s2 + 56) = 1; *(uint64_t *)(s2 + 64) = (uint64_t)(uintptr_t)&pcfg_sem_p[s];
        VkResult r2 = ((VkResult (*)(uint64_t, uint32_t, void *, uint64_t))VKF("vkQueueSubmit"))(queue, 1, s2, pcfg_fence[s]);
        pcfg_sent[s] = r2 == 0; if (r2 != 0) ((VkResult (*)(uint64_t))VKF("vkQueueWaitIdle"))(queue);   /* c1 went out without a fence */
        pthread_mutex_unlock(&vk_mu);
        if (r2 == 0) {
            uint8_t pp[64]; memset(pp, 0, sizeof pp);
            *(int32_t *)pp = 1000001001; *(uint32_t *)(pp + 16) = 1; *(uint64_t *)(pp + 24) = (uint64_t)(uintptr_t)&pcfg_sem_p[s];
            *(uint32_t *)(pp + 32) = 1; *(uint64_t *)(pp + 40) = (uint64_t)(uintptr_t)&sc; *(uint64_t *)(pp + 48) = (uint64_t)(uintptr_t)&j;
            host_present(queue, pp); pcfg_made++;
            if (pcfg_pmode != 2) {   /* no V-Sync: show ours for about half a frame before the game's */
                pthread_mutex_lock(&fr_mu); double a = 0; int n = 0; for (int k = 1; k <= 8; k++) { float f = fr_ring[(fr_ring_pos - k) & 255]; if (f > 0) { a += f; n++; } } pthread_mutex_unlock(&fr_mu);
                double half = n ? a / n / 2.0 : 0; if (half > 25) half = 25;
                if (half > 0.5) { double t_end = mono() + half / 1000.0; while (mono() < t_end) { if (t_end - mono() > 0.002) Sleep(1); else Sleep(0); } }
            }
        } else { static int nf; if (nf++ < 5) fprintf(stderr, "[pcfg] submit 2 failed (%d)\n", r2); }
    } else {
        pthread_mutex_unlock(&vk_mu);
        if (gr != 0) { static int nf; if (nf++ < 5) fprintf(stderr, "[pcfg] generation failed (%d)\n", gr); }
        pcfg_skipped++;
    }
    if ((pcfg_made + pcfg_skipped) % 3000 == 1) { fprintf(stderr, "[pcfg] frames generated %lld, skipped %lld\n", pcfg_made, pcfg_skipped); fflush(stderr); }
}
