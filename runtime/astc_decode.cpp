// astc_decode.cpp - ASTC -> RGBA8 for GPUs without ASTC support (desktop GPUs).
// Uses Arm's reference codec (astc/, Apache-2.0, built decompress-only). One context per block size and colour
// profile, each used by one thread at a time.
#include "astc/astcenc.h"
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <mutex>
#include <vector>

namespace {
// One root context per block size + profile (owns the big read-only tables), and a child context per thread that
// shares them: decoding is then lock-free and runs in parallel on as many threads as call in.
struct Root { int bw = 0, bh = 0, srgb = 0; astcenc_context *ctx = nullptr; astcenc_config cfg; };
Root g_roots[32]; std::mutex g_mu;
Root *get_root(int bw, int bh, int srgb) {
    std::lock_guard<std::mutex> lk(g_mu);
    for (auto &r : g_roots) if (r.ctx && r.bw == bw && r.bh == bh && r.srgb == srgb) return &r;
    for (auto &r : g_roots) if (!r.ctx) {
        astcenc_error e = astcenc_config_init(srgb ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR, (unsigned)bw, (unsigned)bh, 1, ASTCENC_PRE_FASTEST,
                                             ASTCENC_FLG_DECOMPRESS_ONLY, &r.cfg);
        if (e != ASTCENC_SUCCESS) { fprintf(stderr, "[astc] config %dx%d: %s\n", bw, bh, astcenc_get_error_string(e)); return nullptr; }
        astcenc_context *ctx = nullptr;
        e = astcenc_context_alloc(&r.cfg, 1, &ctx, nullptr);
        if (e != ASTCENC_SUCCESS) { fprintf(stderr, "[astc] context %dx%d: %s\n", bw, bh, astcenc_get_error_string(e)); return nullptr; }
        r.bw = bw; r.bh = bh; r.srgb = srgb; r.ctx = ctx; return &r;
    }
    return nullptr;
}
struct Child { Root *root = nullptr; astcenc_context *ctx = nullptr; };
thread_local Child t_children[32];
astcenc_context *get_ctx(int bw, int bh, int srgb) {
    Root *r = get_root(bw, bh, srgb); if (!r) return nullptr;
    for (auto &c : t_children) if (c.root == r) return c.ctx;
    for (auto &c : t_children) if (!c.root) {
        astcenc_context *ctx = nullptr;
        if (astcenc_context_alloc(nullptr, 1, &ctx, r->ctx) != ASTCENC_SUCCESS) return nullptr;
        c.root = r; c.ctx = ctx; return ctx;
    }
    return nullptr;
}
}

// Decode a w x h texel region of ASTC blocks (bw x bh) to tightly packed RGBA8 at dst.
// src_row_blocks: blocks per source row (>= ceil(w/bw)); the region's first block is at src.
extern "C" int rt_astc_decode(const uint8_t *src, unsigned src_row_blocks, int bw, int bh, unsigned w, unsigned h, int srgb, uint8_t *dst) {
    if (!w || !h) return 0;
    astcenc_context *ctx = get_ctx(bw, bh, srgb);
    if (!ctx) return -1;
    unsigned bx = (w + bw - 1) / bw, by = (h + bh - 1) / bh;
    const uint8_t *data = src; std::vector<uint8_t> packed;
    if (src_row_blocks != bx) {                       // repack rows so the blocks are contiguous
        packed.resize((size_t)bx * by * 16);
        for (unsigned y = 0; y < by; y++) memcpy(&packed[(size_t)y * bx * 16], src + (size_t)y * src_row_blocks * 16, (size_t)bx * 16);
        data = packed.data();
    }
    astcenc_image img; memset(&img, 0, sizeof img); void *slices[1] = { dst };
    img.dim_x = w; img.dim_y = h; img.dim_z = 1; img.data_type = ASTCENC_TYPE_U8; img.data = slices; img.row_stride = 0;
    astcenc_swizzle sw = { ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, ASTCENC_SWZ_A };
    astcenc_error e = astcenc_decompress_image(ctx, data, (size_t)bx * by * 16, &img, &sw, 0);
    astcenc_decompress_reset(ctx);
    if (e != ASTCENC_SUCCESS) {
        static int n = 0; if (n++ < 10) fprintf(stderr, "[astc] decode %ux%u (%dx%d): %s\n", w, h, bw, bh, astcenc_get_error_string(e));
        if (e != ASTCENC_ERR_BAD_BLOCK) return -1;
        // Invalid blocks (seen in small mips of some textures) decode to the codec's error colour, opaque magenta,
        // which shows as pink specks on distant surfaces. Replace those texels with the average of the region's good
        // texels, or a neutral value when none decoded (grey for colour, a flat normal for linear data).
        size_t nt = (size_t)w * h; uint64_t sum[4] = {0, 0, 0, 0}, good = 0;
        for (size_t i = 0; i < nt; i++) { const uint8_t *p = dst + i * 4; if (!(p[0] == 255 && p[1] == 0 && p[2] == 255 && p[3] == 255)) { for (int c = 0; c < 4; c++) sum[c] += p[c]; good++; } }
        uint8_t fill[4];
        if (good) for (int c = 0; c < 4; c++) fill[c] = (uint8_t)(sum[c] / good);
        else { fill[0] = 128; fill[1] = 128; fill[2] = srgb ? 128 : 255; fill[3] = 255; }
        for (size_t i = 0; i < nt; i++) { uint8_t *p = dst + i * 4; if (p[0] == 255 && p[1] == 0 && p[2] == 255 && p[3] == 255) memcpy(p, fill, 4); }
        return -1;   // still counted as failed in the report
    }
    return 0;
}
