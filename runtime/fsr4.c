/* FSR 4 (ML upscaler) and FSR 3.1 through AMD's FSR SDK 2.4 ("Redstone", Vulkan), Windows only.
 *
 * The SDK is used as AMD ships it: the signed DLLs amd_fidelityfx_loader_vk.dll + amd_fidelityfx_upscaler_vk.dll
 * (runtime/ffx_sdk/signedbin, copied next to wzm.exe by build.py; headers in runtime/ffx_sdk, AMD's license in
 * runtime/ffx_sdk/LICENSE-AMD-FSR-SDK.md; the full SDK 2.4.0 download is in third_party/ffx_sdk_2.4). The upscaler DLL picks
 * the FSR version itself: FSR 4 FP8 on RDNA 4, FSR 4 INT8 on Radeon RX 7000 / RX 6000, "FSR 4 Lite" INT8 on the
 * Ryzen APUs AMD lists (Strix Point / Z2, Steam-Deck-class Van Gogh, Strix Halo), FSR 3.1 everywhere else (any GPU).
 *
 * RDNA 2 / RDNA 3 integrated GPUs that AMD does not list (Phoenix / Hawk Point = ROG Ally Z1 / Z1 Extreme, 780M,
 * 760M, 740M; Rembrandt 680M / 660M; Raphael and Mendocino) get the INT8 "Lite" model too: the DLL reads the GPU's
 * family and revision from the AMD driver (D3DKMTQueryAdapterInfo, KMTQAITYPE_UMDRIVERPRIVATE) and checks them in
 * three functions (2026-12-11, SDK 2.4.0 upscaler_vk: RVAs 0xad90 Lite = family 150 rev 1..63 / family 144 rev 1..127,
 * 0xc7c0 INT8 = family 145 / Strix Halo, 0xd1c0 INT8 Navi 2 = family 143 rev 0x28..0x4f). Here the DLL's own import
 * of GetProcAddress is pointed at ours, and its D3DKMTQueryAdapterInfo answer is changed in memory only: RDNA 3
 * iGPUs (family 148) are reported as Strix Point (150, rev 1), RDNA 2 iGPUs (146, 149, 151) as Van Gogh (144, rev 1).
 * The DLL file is not modified ([graphics] fsr4_igpu = 0 turns this off).
 *
 * This file: loading, the iGPU enablement, a start-up probe that logs which upscaler the SDK picks on this GPU
 * ([graphics] upscaler = fsr4 or [debug] fsr4_probe = 1), and the context / dispatch wrappers used by the renderer
 * hook (shims_vulkan.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifndef _WIN32
#define __declspec(x)   /* the SDK header marks its exports for MSVC */
#endif
#include <stdbool.h>
#include "ffx_sdk/upscalers/include/ffx_upscale.h"
#include "ffx_sdk/framegeneration/include/ffx_framegeneration.h"   /* [pcfg] frame generation */

extern const char *rt_setting(const char *, const char *, const char *);

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

/* Vulkan backend descriptor (ffx_api_vk.h without vulkan.h) */
#define FFX_BACKEND_VK_DESC 0x01000003u   /* FFX_API_MAKE_BACKEND_SUB_ID(FFX_API_BACKEND_ID_VK, 0x03) */
typedef struct { ffxCreateContextDescHeader header; void *vkDevice, *vkPhysicalDevice, *vkDeviceProcAddr; } FsrBackendVk;
typedef struct { void *vkDevice, *vkPhysicalDevice, *vkDeviceProcAddr; } FsrVkDeviceContext;

static HMODULE fsr_loader, fsr_upscaler, fsr_framegen;
static PfnFfxCreateContext fx_create; static PfnFfxDestroyContext fx_destroy; static PfnFfxConfigure fx_configure;
static PfnFfxQuery fx_query; static PfnFfxDispatch fx_dispatch;
static int fsr_spoofed, fsr_spoof_from, fsr_spoof_to;

/* ---- the iGPU enablement ---- */
typedef LONG (APIENTRY *PFN_QAI)(void *);
typedef FARPROC (WINAPI *PFN_GPA)(HMODULE, LPCSTR);
static PFN_QAI real_qai; static PFN_GPA real_gpa;
typedef struct { uint32_t hAdapter, type; void *data; uint32_t size; } KmtQai;
static LONG APIENTRY my_qai(void *p) {
    LONG r = real_qai(p);
    KmtQai *q = (KmtQai *)p;
    if (r >= 0 && q && q->type == 0 && q->data && q->size >= 0x960 + 0x3a00) {   /* AMD's driver-private adapter info */
        uint8_t *b = (uint8_t *)q->data; uint32_t n = *(uint32_t *)(b + 8); if (n > 4) n = 4;
        if ((uint64_t)q->size < 0x960ull + 0x3a00ull * (n ? n : 1)) return r;
        for (uint32_t i = 0; i < n; i++) {
            uint16_t vendor = *(uint16_t *)(b + 0xc + 2 * i);
            uint32_t *fam = (uint32_t *)(b + 0x1364 + 0x3a00 * i), *rev = (uint32_t *)(b + 0x1368 + 0x3a00 * i);
            if (vendor != 0x1002) continue;
            uint32_t to = 0;
            if (*fam == 148) to = 150;                                      /* RDNA 3 iGPU (Phoenix, Hawk Point) -> Strix Point */
            else if (*fam == 146 || *fam == 149 || *fam == 151) to = 144;   /* RDNA 2 iGPU (Rembrandt, Raphael, Mendocino) -> Van Gogh */
            if (!to) continue;
            if (!fsr_spoofed) { fsr_spoofed = 1; fsr_spoof_from = (int)*fam; fsr_spoof_to = (int)to; }
            *fam = to; *rev = 1;
        }
    }
    return r;
}
static FARPROC WINAPI my_gpa(HMODULE m, LPCSTR name) {
    FARPROC f = real_gpa(m, name);
    if (f && (uintptr_t)name > 0xffff && !strcmp(name, "D3DKMTQueryAdapterInfo")) { real_qai = (PFN_QAI)(void *)f; return (FARPROC)(void *)my_qai; }
    return f;
}
static int iat_patch(HMODULE mod, const char *dll, const char *fn, void *ours, void **orig) {   /* the module's own import slot */
    uint8_t *base = (uint8_t *)mod; IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(base + dos->e_lfanew);
    IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dd.VirtualAddress) return 0;
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dd.VirtualAddress); d->Name; d++) {
        if (_stricmp((const char *)(base + d->Name), dll)) continue;
        IMAGE_THUNK_DATA64 *names = (IMAGE_THUNK_DATA64 *)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        IMAGE_THUNK_DATA64 *slots = (IMAGE_THUNK_DATA64 *)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, slots++) {
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
            if (strcmp((const char *)ibn->Name, fn)) continue;
            DWORD old; if (!VirtualProtect(&slots->u1.Function, 8, PAGE_READWRITE, &old)) return 0;
            *orig = (void *)(uintptr_t)slots->u1.Function; slots->u1.Function = (ULONGLONG)(uintptr_t)ours;
            VirtualProtect(&slots->u1.Function, 8, old, &old); return 1;
        }
    }
    return 0;
}

static void exe_dir_file(wchar_t *out, size_t cap, const wchar_t *name) {
    DWORD n = GetModuleFileNameW(NULL, out, (DWORD)cap); wchar_t *s = out + n;
    while (s > out && s[-1] != L'\\' && s[-1] != L'/') s--;
    *s = 0; wcsncat(out, name, cap - wcslen(out) - 1);
}
/* 1 = the SDK is loaded (once; also when it fails, the result is kept) */
int rt_fsr4_load(void) {
    static int state = -1; if (state >= 0) return state; state = 0;
    wchar_t p[MAX_PATH * 2];
    exe_dir_file(p, MAX_PATH * 2, L"amd_fidelityfx_upscaler_vk.dll");
    fsr_upscaler = LoadLibraryW(p);   /* loaded first, so the loader's own LoadLibrary gets this module */
    if (!fsr_upscaler) { fprintf(stderr, "[fsr4] amd_fidelityfx_upscaler_vk.dll not found next to wzm.exe (error %lu): no FSR 4 / 3.1\n", GetLastError()); return 0; }
    if (atoi(rt_setting("graphics", "fsr4_igpu", "1"))) {
        if (!iat_patch(fsr_upscaler, "KERNEL32.dll", "GetProcAddress", (void *)my_gpa, (void **)&real_gpa))
            fprintf(stderr, "[fsr4] iGPU enablement: GetProcAddress import not found (SDK changed?), AMD's own GPU list applies\n");
    }
    exe_dir_file(p, MAX_PATH * 2, L"amd_fidelityfx_framegeneration_vk.dll");   /* [pcfg] optional: frame generation */
    fsr_framegen = LoadLibraryW(p);
    if (!fsr_framegen) fprintf(stderr, "[fsr4] amd_fidelityfx_framegeneration_vk.dll not found next to wzm.exe (error %lu): no frame generation\n", GetLastError());
    exe_dir_file(p, MAX_PATH * 2, L"amd_fidelityfx_loader_vk.dll");
    fsr_loader = LoadLibraryW(p);
    if (!fsr_loader) { fprintf(stderr, "[fsr4] amd_fidelityfx_loader_vk.dll not found next to wzm.exe (error %lu)\n", GetLastError()); return 0; }
    fx_create = (PfnFfxCreateContext)(void *)GetProcAddress(fsr_loader, "ffxCreateContext");
    fx_destroy = (PfnFfxDestroyContext)(void *)GetProcAddress(fsr_loader, "ffxDestroyContext");
    fx_configure = (PfnFfxConfigure)(void *)GetProcAddress(fsr_loader, "ffxConfigure");
    fx_query = (PfnFfxQuery)(void *)GetProcAddress(fsr_loader, "ffxQuery");
    fx_dispatch = (PfnFfxDispatch)(void *)GetProcAddress(fsr_loader, "ffxDispatch");
    if (!fx_create || !fx_destroy || !fx_query || !fx_dispatch) { fprintf(stderr, "[fsr4] loader DLL without the ffx* exports\n"); return 0; }
    state = 1; return 1;
}

static void WINAPI_msg(uint32_t type, const wchar_t *m) { fprintf(stderr, "[fsr4] sdk %s: %ls\n", type == 0 ? "error" : "warning", m); }
static void fsr_msg(uint32_t type, const wchar_t *m) { WINAPI_msg(type, m); }

/* ---- context ---- */
typedef struct { ffxContext ctx; FsrBackendVk be; FsrVkDeviceContext dc; struct ffxCreateContextDescUpscaleVersion ver;
                 struct ffxCreateContextDescUpscale cd; char name[64]; uint64_t version_id; } FsrCtx;

/* creates an upscaler context on the game's device; flags = FfxApiCreateContextUpscaleFlags. NULL on failure. */
void *rt_fsr4_create(void *phys, void *dev, void *gdpa, uint32_t rw, uint32_t rh, uint32_t ow, uint32_t oh, uint32_t flags) {
    if (!rt_fsr4_load()) return NULL;
    FsrCtx *c = calloc(1, sizeof *c); if (!c) return NULL;
    c->dc.vkDevice = dev; c->dc.vkPhysicalDevice = phys; c->dc.vkDeviceProcAddr = gdpa;
    c->be.header.type = FFX_BACKEND_VK_DESC; c->be.vkDevice = dev; c->be.vkPhysicalDevice = phys; c->be.vkDeviceProcAddr = gdpa;
    c->ver.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION; c->ver.version = FFX_UPSCALER_VERSION;
    c->cd.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; c->cd.flags = flags;
    c->cd.maxRenderSize.width = rw; c->cd.maxRenderSize.height = rh; c->cd.maxUpscaleSize.width = ow; c->cd.maxUpscaleSize.height = oh;
    c->cd.fpMessage = fsr_msg;
    c->cd.header.pNext = &c->be.header; c->be.header.pNext = &c->ver.header;
    ffxReturnCode_t r = fx_create(&c->ctx, &c->cd.header, NULL);
    if (r != FFX_API_RETURN_OK) { fprintf(stderr, "[fsr4] context %ux%u -> %ux%u: ffxCreateContext failed (%u)\n", rw, rh, ow, oh, r); free(c); return NULL; }
    struct ffxQueryGetProviderVersion pv; memset(&pv, 0, sizeof pv); pv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    if (fx_query(&c->ctx, &pv.header) == FFX_API_RETURN_OK && pv.versionName) { snprintf(c->name, sizeof c->name, "%s", pv.versionName); c->version_id = pv.versionId; }
    else snprintf(c->name, sizeof c->name, "?");
    return c;
}
const char *rt_fsr4_name(void *ctx) { return ctx ? ((FsrCtx *)ctx)->name : ""; }
void rt_fsr4_destroy(void *ctx) { FsrCtx *c = ctx; if (!c) return; fx_destroy(&c->ctx, NULL); free(c); }
int rt_fsr4_dispatch(void *ctx, struct ffxDispatchDescUpscale *d) {
    FsrCtx *c = ctx; if (!c) return -1; d->header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE; d->header.pNext = NULL;
    return (int)fx_dispatch(&c->ctx, &d->header);
}
/* jitter (pixels, render resolution) for frame index i; phases from the SDK for this scale */
void rt_fsr4_jitter(void *ctx, uint32_t rw, uint32_t ow, int i, float *x, float *y) {
    FsrCtx *c = ctx; *x = *y = 0.f; if (!c) return;
    int32_t ph = 0; struct ffxQueryDescUpscaleGetJitterPhaseCount q; memset(&q, 0, sizeof q);
    q.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTERPHASECOUNT; q.renderWidth = rw; q.displayWidth = ow; q.pOutPhaseCount = &ph;
    if (fx_query(&c->ctx, &q.header) != FFX_API_RETURN_OK || ph <= 0) return;
    struct ffxQueryDescUpscaleGetJitterOffset j; memset(&j, 0, sizeof j);
    j.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTEROFFSET; j.index = i % ph; j.phaseCount = ph; j.pOutX = x; j.pOutY = y;
    fx_query(&c->ctx, &j.header);
}

/* ---- [pcfg] frame generation (AMD FSR frame generation 4.0 / 3.1, amd_fidelityfx_framegeneration_vk.dll) ----
 * Used without AMD's swapchain replacement: the runtime presents the generated frame itself (shims_vulkan.c pcfg_*),
 * so the context runs with FFX_FRAMEGENERATION_FLAG_NO_SWAPCHAIN_CONTEXT_NOTIFY. */
typedef struct { ffxContext ctx; FsrBackendVk be; struct ffxCreateContextDescFrameGenerationVersion ver;
                 struct ffxCreateContextDescFrameGeneration cd; char name[64]; } FgCtx;
void *rt_fg_create(void *phys, void *dev, void *gdpa, uint32_t dw, uint32_t dh, uint32_t mrw, uint32_t mrh, uint32_t ffmt, uint32_t flags) {
    if (!rt_fsr4_load() || !fsr_framegen) return NULL;
    FgCtx *c = calloc(1, sizeof *c); if (!c) return NULL;
    c->be.header.type = FFX_BACKEND_VK_DESC; c->be.vkDevice = dev; c->be.vkPhysicalDevice = phys; c->be.vkDeviceProcAddr = gdpa;
    c->ver.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION; c->ver.version = FFX_FRAMEGENERATION_VERSION;
    c->cd.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION; c->cd.flags = flags;
    c->cd.displaySize.width = dw; c->cd.displaySize.height = dh; c->cd.maxRenderSize.width = mrw; c->cd.maxRenderSize.height = mrh; c->cd.backBufferFormat = ffmt;
    c->cd.header.pNext = &c->be.header; c->be.header.pNext = &c->ver.header;
    ffxReturnCode_t r = fx_create(&c->ctx, &c->cd.header, NULL);
    if (r != FFX_API_RETURN_OK) { fprintf(stderr, "[pcfg] frame generation context %ux%u: ffxCreateContext failed (%u)\n", dw, dh, r); free(c); return NULL; }
    struct ffxQueryGetProviderVersion pv; memset(&pv, 0, sizeof pv); pv.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    if (fx_query(&c->ctx, &pv.header) == FFX_API_RETURN_OK && pv.versionName) snprintf(c->name, sizeof c->name, "%s", pv.versionName); else snprintf(c->name, sizeof c->name, "?");
    return c;
}
const char *rt_fg_name(void *ctx) { return ctx ? ((FgCtx *)ctx)->name : ""; }
void rt_fg_destroy(void *ctx) { FgCtx *c = ctx; if (!c) return; fx_destroy(&c->ctx, NULL); free(c); }
int rt_fg_configure(void *ctx, int enabled, uint32_t flags, uint64_t frame_id, uint32_t w, uint32_t h) {
    FgCtx *c = ctx; if (!c || !fx_configure) return -1;
    struct ffxConfigureDescFrameGeneration d; memset(&d, 0, sizeof d);
    d.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION; d.frameGenerationEnabled = enabled != 0; d.flags = flags; d.frameID = frame_id;
    d.generationRect.left = 0; d.generationRect.top = 0; d.generationRect.width = (int32_t)w; d.generationRect.height = (int32_t)h;
    return (int)fx_configure(&c->ctx, &d.header);
}
int rt_fg_prepare(void *ctx, struct ffxDispatchDescFrameGenerationPrepareV2 *d) {
    FgCtx *c = ctx; if (!c) return -1; d->header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2; d->header.pNext = NULL;
    return (int)fx_dispatch(&c->ctx, &d->header);
}
int rt_fg_dispatch(void *ctx, struct ffxDispatchDescFrameGeneration *d) {
    FgCtx *c = ctx; if (!c) return -1; d->header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION; d->header.pNext = NULL;
    return (int)fx_dispatch(&c->ctx, &d->header);
}

/* ---- start-up probe: which upscaler does the SDK offer / pick on this GPU (log only) ---- */
void rt_fsr4_probe(void *phys, void *dev, void *gdpa) {
    const char *up = rt_setting("graphics", "upscaler", "fsr1");
    if (strcmp(up, "fsr4") && !atoi(rt_setting("debug", "fsr4_probe", "0"))) return;
    if (!rt_fsr4_load()) return;
    FsrVkDeviceContext dc = { dev, phys, gdpa };
    uint64_t n = 0; struct ffxQueryDescGetVersions v; memset(&v, 0, sizeof v);
    v.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS; v.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; v.device = &dc; v.outputCount = &n;
    if (fx_query(NULL, &v.header) == FFX_API_RETURN_OK && n) {
        uint64_t ids[16]; const char *names[16]; if (n > 16) n = 16; v.versionIds = ids; v.versionNames = names;
        if (fx_query(NULL, &v.header) == FFX_API_RETURN_OK) { fprintf(stderr, "[fsr4] versions offered on this GPU:"); for (uint64_t i = 0; i < n; i++) fprintf(stderr, " %s%s", names[i], i + 1 < n ? "," : "\n"); }
    } else fprintf(stderr, "[fsr4] version query failed\n");
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    void *c = rt_fsr4_create(phys, dev, gdpa, 1280, 720, 1920, 1080, FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE);
    QueryPerformanceCounter(&t1);
    if (c) { fprintf(stderr, "[fsr4] test context 1280x720 -> 1920x1080: %s (%.0f ms)%s\n", rt_fsr4_name(c), 1000.0 * (t1.QuadPart - t0.QuadPart) / f.QuadPart,
                     fsr_spoofed ? "" : "");
             rt_fsr4_destroy(c); }
    if (fsr_spoofed) fprintf(stderr, "[fsr4] iGPU enablement: GPU family %d reported to the SDK as %d (INT8 Lite model)\n", fsr_spoof_from, fsr_spoof_to);
}
#else   /* Linux: AMD ships the FSR SDK DLLs for Windows only */
int rt_fsr4_load(void) { return 0; }
void *rt_fsr4_create(void *phys, void *dev, void *gdpa, uint32_t rw, uint32_t rh, uint32_t ow, uint32_t oh, uint32_t flags) { (void)phys; (void)dev; (void)gdpa; (void)rw; (void)rh; (void)ow; (void)oh; (void)flags; return NULL; }
const char *rt_fsr4_name(void *ctx) { (void)ctx; return ""; }
void rt_fsr4_destroy(void *ctx) { (void)ctx; }
int rt_fsr4_dispatch(void *ctx, struct ffxDispatchDescUpscale *d) { (void)ctx; (void)d; return -1; }
void rt_fsr4_jitter(void *ctx, uint32_t rw, uint32_t ow, int i, float *x, float *y) { (void)ctx; (void)rw; (void)ow; (void)i; *x = *y = 0.f; }
void rt_fsr4_probe(void *phys, void *dev, void *gdpa) { (void)phys; (void)dev; (void)gdpa; }
void *rt_fg_create(void *phys, void *dev, void *gdpa, uint32_t dw, uint32_t dh, uint32_t mrw, uint32_t mrh, uint32_t ffmt, uint32_t flags) { (void)phys; (void)dev; (void)gdpa; (void)dw; (void)dh; (void)mrw; (void)mrh; (void)ffmt; (void)flags; return NULL; }
const char *rt_fg_name(void *ctx) { (void)ctx; return ""; }
void rt_fg_destroy(void *ctx) { (void)ctx; }
int rt_fg_configure(void *ctx, int enabled, uint32_t flags, uint64_t frame_id, uint32_t w, uint32_t h) { (void)ctx; (void)enabled; (void)flags; (void)frame_id; (void)w; (void)h; return -1; }
int rt_fg_prepare(void *ctx, struct ffxDispatchDescFrameGenerationPrepareV2 *d) { (void)ctx; (void)d; return -1; }
int rt_fg_dispatch(void *ctx, struct ffxDispatchDescFrameGeneration *d) { (void)ctx; (void)d; return -1; }
#endif
