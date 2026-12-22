/* bc7_encode.c - RGBA8 -> BC7 (mode 6 only), for textures the game ships as ASTC and the GPU cannot sample.
 *
 * The ASTC emulation used to keep such textures as RGBA8: 32 bits per texel where the phone uses 2 (ASTC 8x8). On
 * PCs with little GPU memory that ran out (DEV ERROR 12158, 2026-12-05). BC7 is 8 bits per texel, every desktop GPU
 * samples it, and mode 6 (one subset, 7.7.7.7 endpoints + a p-bit each, 4-bit indices) handles colour and alpha alike.
 *
 * Per 4x4 block: principal axis of the 16 texels (power iteration) -> endpoints at the extremes along it -> best
 * p-bits (a fully opaque or fully clear block keeps its alpha exact) -> best index per texel -> two least-squares refits of the endpoints to those indices, keeping whichever
 * result has the lower error. runtime/astc_gpu/bc7_encode.comp is the same algorithm on the GPU (results may differ in
 * a few low bits from float rounding; both decode correctly). Partial blocks at the right / bottom edge repeat the
 * last column / row. Output: ceil(w/4) blocks per row, ceil(h/4) rows, 16 bytes each, tightly packed. */
#include <stdint.h>
#include <string.h>
#include <math.h>

static const int BC7_W4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };

typedef struct { int q[2][4], p[2]; } Ep;   /* 7-bit endpoint values and p-bits */

/* fixa: 1 = the block is fully opaque (alpha must stay exactly 255: p-bit 1, alpha 127), 2 = fully clear (p 0, 0) */
static void quant_ep(const float e[4], int q[4], int *pbit, int fixa) {
    int best_p = 0; float best = 1e30f; int bq[2][4];
    for (int p = 0; p < 2; p++) {
        if ((fixa == 1 && p == 0) || (fixa == 2 && p == 1)) continue;
        float err = 0;
        for (int c = 0; c < 4; c++) {
            float v = e[c] < 0 ? 0 : e[c] > 255 ? 255 : e[c];
            int qq = (int)floorf((v - (float)p) * 0.5f + 0.5f); if (qq < 0) qq = 0; if (qq > 127) qq = 127;
            if (c == 3 && fixa) qq = fixa == 1 ? 127 : 0;
            bq[p][c] = qq; float d = (float)((qq << 1) | p) - v; err += d * d;
        }
        if (err < best) { best = err; best_p = p; }
    }
    memcpy(q, bq[best_p], sizeof bq[0]); *pbit = best_p;
}
/* palette from the quantised endpoints, then the best index per texel; returns the total squared error */
static int pick(const Ep *ep, const int px[16][4], int idx[16]) {
    int pal[16][4];
    for (int c = 0; c < 4; c++) {
        int a = (ep->q[0][c] << 1) | ep->p[0], b = (ep->q[1][c] << 1) | ep->p[1];
        for (int i = 0; i < 16; i++) pal[i][c] = ((64 - BC7_W4[i]) * a + BC7_W4[i] * b + 32) >> 6;
    }
    int total = 0;
    for (int t = 0; t < 16; t++) {
        int be = 1 << 30, bi = 0;
        for (int i = 0; i < 16; i++) {
            int e = 0; for (int c = 0; c < 4; c++) { int d = pal[i][c] - px[t][c]; e += d * d; }
            if (e < be) { be = e; bi = i; }
        }
        idx[t] = bi; total += be;
    }
    return total;
}
static void pack(const Ep *ep0, const int idx0[16], uint8_t out[16]) {
    Ep ep = *ep0; int idx[16]; memcpy(idx, idx0, sizeof idx);
    if (idx[0] & 8) {   /* the anchor index's top bit is implied 0: swap the endpoints and mirror the indices */
        for (int c = 0; c < 4; c++) { int t = ep.q[0][c]; ep.q[0][c] = ep.q[1][c]; ep.q[1][c] = t; }
        int t = ep.p[0]; ep.p[0] = ep.p[1]; ep.p[1] = t;
        for (int i = 0; i < 16; i++) idx[i] = 15 - idx[i];
    }
    uint64_t lo = 1u << 6, hi = 0; int pos = 7;   /* mode 6: bits 0..6 = 0000001 */
#define PUT(v, n) do { uint64_t _v = (uint64_t)(v); int _n = (n); \
        if (pos < 64) { lo |= _v << pos; if (pos + _n > 64) hi |= _v >> (64 - pos); } else hi |= _v << (pos - 64); pos += _n; } while (0)
    for (int c = 0; c < 4; c++) { PUT(ep.q[0][c], 7); PUT(ep.q[1][c], 7); }
    PUT(ep.p[0], 1); PUT(ep.p[1], 1);
    PUT(idx[0], 3);
    for (int i = 1; i < 16; i++) PUT(idx[i], 4);
#undef PUT
    for (int i = 0; i < 8; i++) { out[i] = (uint8_t)(lo >> (8 * i)); out[8 + i] = (uint8_t)(hi >> (8 * i)); }
}
static void encode_block(const int px[16][4], uint8_t out[16]) {
    float mean[4] = { 0, 0, 0, 0 }, mn[4] = { 255, 255, 255, 255 }, mx[4] = { 0, 0, 0, 0 };
    for (int t = 0; t < 16; t++) for (int c = 0; c < 4; c++) {
        float v = (float)px[t][c]; mean[c] += v; if (v < mn[c]) mn[c] = v; if (v > mx[c]) mx[c] = v;
    }
    for (int c = 0; c < 4; c++) mean[c] *= 1.0f / 16;
    float cov[4][4] = { { 0 } };
    for (int t = 0; t < 16; t++) for (int a = 0; a < 4; a++) for (int b = a; b < 4; b++) cov[a][b] += (px[t][a] - mean[a]) * (px[t][b] - mean[b]);
    for (int a = 0; a < 4; a++) for (int b = 0; b < a; b++) cov[a][b] = cov[b][a];
    float ax[4]; for (int c = 0; c < 4; c++) ax[c] = mx[c] - mn[c];
    for (int it = 0; it < 6; it++) {
        float n[4] = { 0, 0, 0, 0 };
        for (int a = 0; a < 4; a++) for (int b = 0; b < 4; b++) n[a] += cov[a][b] * ax[b];
        float l = fmaxf(fmaxf(fabsf(n[0]), fabsf(n[1])), fmaxf(fabsf(n[2]), fabsf(n[3])));
        if (l < 1e-6f) break;
        for (int c = 0; c < 4; c++) ax[c] = n[c] / l;
    }
    float len2 = ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2] + ax[3] * ax[3];
    float e0[4], e1[4];
    if (len2 < 1e-12f) { memcpy(e0, mean, sizeof e0); memcpy(e1, mean, sizeof e1); }
    else {
        float tmin = 1e30f, tmax = -1e30f;
        for (int t = 0; t < 16; t++) {
            float d = 0; for (int c = 0; c < 4; c++) d += (px[t][c] - mean[c]) * ax[c];
            if (d < tmin) tmin = d;
            if (d > tmax) tmax = d;
        }
        for (int c = 0; c < 4; c++) { e0[c] = mean[c] + ax[c] * tmin / len2; e1[c] = mean[c] + ax[c] * tmax / len2; }
    }
    int fixa = mn[3] == 255 ? 1 : mx[3] == 0 ? 2 : 0;
    Ep best, cur; int bidx[16], idx[16];
    quant_ep(e0, cur.q[0], &cur.p[0], fixa); quant_ep(e1, cur.q[1], &cur.p[1], fixa);
    int berr = pick(&cur, px, idx); best = cur; memcpy(bidx, idx, sizeof idx);
    for (int it = 0; it < 2 && berr > 0; it++) {   /* least-squares refit of both endpoints to the chosen indices */
        float a = 0, b = 0, c2 = 0, r0[4] = { 0, 0, 0, 0 }, r1[4] = { 0, 0, 0, 0 };
        for (int t = 0; t < 16; t++) {
            float w = BC7_W4[idx[t]] * (1.0f / 64), v = 1 - w;
            a += v * v; b += v * w; c2 += w * w;
            for (int c = 0; c < 4; c++) { r0[c] += v * px[t][c]; r1[c] += w * px[t][c]; }
        }
        float det = a * c2 - b * b;
        if (fabsf(det) < 1e-6f) break;
        for (int c = 0; c < 4; c++) { e0[c] = (c2 * r0[c] - b * r1[c]) / det; e1[c] = (a * r1[c] - b * r0[c]) / det; }
        quant_ep(e0, cur.q[0], &cur.p[0], fixa); quant_ep(e1, cur.q[1], &cur.p[1], fixa);
        int err = pick(&cur, px, idx);
        if (err < berr) { berr = err; best = cur; memcpy(bidx, idx, sizeof idx); } else break;
    }
    pack(&best, bidx, out);
}

void rt_bc7_encode(const uint8_t *rgba, uint32_t w, uint32_t h, uint8_t *out) {
    uint32_t bx = (w + 3) / 4, by = (h + 3) / 4;
    for (uint32_t y = 0; y < by; y++)
        for (uint32_t x = 0; x < bx; x++) {
            int px[16][4];
            for (int t = 0; t < 16; t++) {
                uint32_t sx = x * 4 + (t & 3), sy = y * 4 + (t >> 2);
                if (sx >= w) sx = w - 1;
                if (sy >= h) sy = h - 1;
                const uint8_t *p = rgba + ((size_t)sy * w + sx) * 4;
                for (int c = 0; c < 4; c++) px[t][c] = p[c];
            }
            encode_block(px, out + ((size_t)y * bx + x) * 16);
        }
}
