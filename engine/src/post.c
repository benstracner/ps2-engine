// Post-processing on the GS: exposure gain with vignette, then bloom (downsample, threshold, blur, add).
// All of it is 2D work sent on PATH2 after VU1 has finished.
#include "render.h"
#include <math.h>

static inline u64 xy(float x, float y) { return (u64)(u16)(int)((x + 2048 - 256) * 16.0f) | ((u64)(u16)(int)((y + 2048 - 224) * 16.0f) << 16); }
static inline u64 uv(float u, float v) { return (u64)(u16)(int)(u * 16.0f) | ((u64)(u16)(int)(v * 16.0f) << 16); }

static QW *target(QW *q, int page, int w, int h)
{
    ad(q++, GS_FRAME_1, (u64)page | ((u64)((w + 63) / 64) << 16) | ((u64)PSMCT32 << 24));
    ad(q++, GS_SCISSOR_1, ((u64)(w - 1) << 16) | ((u64)(h - 1) << 48));
    return q;
}
static QW *source(QW *q, int page, int w, int lw, int lh)          // a rendered buffer as texture, decal, bilinear
{
    ad(q++, GS_TEXFLUSH, 0);
    ad(q++, GS_TEX0_1, (u64)(page * 32) | ((u64)(w / 64) << 14) | ((u64)PSMCT32 << 20) | ((u64)lw << 26) | ((u64)lh << 30) | (1ull << 35));
    return q;
}
// A textured rectangle in columns of 32 pixels, which keeps the GS texture page cache happy.
static QW *blit(QW *q, float w, float h, float u0, float v0, float u1, float v1, u32 rgba)
{
    const float ku = (u1 - u0) / w; const int step = w > 256 ? 32 : 64;
    ad(q++, GS_RGBAQ, rgba);
    for (int x = 0; x < (int)w; x += step) {
        ad(q++, GS_UV, uv(u0 + ku * x, v0)); ad(q++, GS_XYZ2, xy(x, 0));
        ad(q++, GS_UV, uv(u0 + ku * (x + step), v1)); ad(q++, GS_XYZ2, xy(x + step, h));
    }
    return q;
}

void post_draw(Renderer *r, int back, float gain, float vig, float bloom, float thr)
{
    rdr_flush(r);
    r->cur_ok = 0;
    const int fb = back ? VP_FB1 : VP_FB0;
    QW *start = chain_direct(&r->c, 400), *q = start + 1;
    ad(q++, GS_TEST_1, TEST_Z(1)); ad(q++, GS_ZBUF_1, ZBUF(1));
    // Cd * As: the vertex alpha carries exposure gain times vignette (0x80 = 1), on a 4 x 4 grid
    {
        static const float gx[5] = { 0, 0.2f, 0.5f, 0.8f, 1 };
        ad(q++, GS_ALPHA_1, ALPHA(1, 2, 0, 2, 0));
        for (int j = 0; j < 4; j++) {
            ad(q++, GS_PRIM, PRIM_STRIP | PR_IIP | PR_ABE);
            for (int i = 0; i < 5; i++) for (int k = 0; k < 2; k++) {
                const float x = gx[i] * 2 - 1, y = gx[j + k] * 2 - 1, d = (x * x + y * y) * 0.5f, a = 128.0f * gain * (1 - d * d * vig);
                ad(q++, GS_RGBAQ, (u64)(u32)(a > 255 ? 255 : a) << 24); ad(q++, GS_XYZ2, xy(gx[i] * SCREEN_W, gx[j + k] * SCREEN_H));
            }
        }
    }
    if (bloom > 0) {
        ad(q++, GS_CLAMP_1, 5); ad(q++, GS_TEX1_1, (1ull << 5) | (1ull << 6));
        // quarter size: four bilinear taps cover the 4 x 4 pixels under each texel; running average 1, 1/2, 1/3, 1/4
        static const float tap[4][2] = { { 1, 1 }, { 3, 1 }, { 1, 3 }, { 3, 3 } }; static const u8 wt[4] = { 128, 64, 43, 32 };
        q = target(q, VP_BLOOM_A, BLOOM_W, BLOOM_H); q = source(q, fb, SCREEN_W, 9, 9);
        for (int i = 0; i < 4; i++) {
            ad(q++, GS_PRIM, PRIM_SPRITE | PR_TME | PR_FST | (i ? PR_ABE : 0)); ad(q++, GS_ALPHA_1, ALPHA(0, 1, 2, 1, wt[i]));
            // sample centres: texel x of the target sits at x, so it reads 4x + tap
            q = blit(q, BLOOM_W, BLOOM_H, tap[i][0], tap[i][1], SCREEN_W + tap[i][0], SCREEN_H + tap[i][1], 0x80808080u);
        }
        const u32 t = (u32)(thr * 255.0f);                          // keep only what is brighter than the threshold: Cd - Cs
        ad(q++, GS_PRIM, PRIM_SPRITE | PR_ABE); ad(q++, GS_ALPHA_1, ALPHA(2, 0, 2, 1, 128));
        ad(q++, GS_RGBAQ, 0x80000000u | t << 16 | t << 8 | t); ad(q++, GS_XYZ2, xy(0, 0)); ad(q++, GS_XYZ2, xy(BLOOM_W, BLOOM_H));
        for (int pass = 0; pass < 2; pass++) {                      // across, then down: four bilinear pairs, seven texels
            static const float o[4] = { 0.5f, -0.5f, 2.5f, -2.5f }; static const u8 w2[4] = { 128, 64, 43, 32 };
            static const u8 skip[4] = { 0, 1, 0, 3 };               // UVs cannot be negative: start a little further in
            q = target(q, pass ? VP_BLOOM_A : VP_BLOOM_B, BLOOM_W, BLOOM_H); q = source(q, pass ? VP_BLOOM_B : VP_BLOOM_A, BLOOM_W, 7, 7);
            for (int i = 0; i < 4; i++) {
                const float x0 = pass ? 0 : skip[i], y0 = pass ? skip[i] : 0, du = 0.5f + (pass ? 0 : o[i]), dv = 0.5f + (pass ? o[i] : 0);
                ad(q++, GS_PRIM, PRIM_SPRITE | PR_TME | PR_FST | (i ? PR_ABE : 0)); ad(q++, GS_ALPHA_1, ALPHA(0, 1, 2, 1, w2[i]));
                ad(q++, GS_RGBAQ, 0x80808080u);
                ad(q++, GS_UV, uv(x0 + du, y0 + dv)); ad(q++, GS_XYZ2, xy(x0, y0)); ad(q++, GS_UV, uv(du + BLOOM_W, dv + BLOOM_H)); ad(q++, GS_XYZ2, xy(BLOOM_W, BLOOM_H));
            }
        }
        q = target(q, fb, SCREEN_W, SCREEN_H); q = source(q, VP_BLOOM_A, BLOOM_W, 7, 7);
        ad(q++, GS_PRIM, PRIM_SPRITE | PR_TME | PR_FST | PR_ABE); ad(q++, GS_ALPHA_1, ALPHA(0, 2, 2, 1, (u32)(bloom * 128)));
        q = blit(q, SCREEN_W, SCREEN_H, 0.125f, 0.125f, BLOOM_W + 0.125f, BLOOM_H + 0.125f, 0x80808080u);
        ad(q++, GS_CLAMP_1, 0);
    }
    giftag_ad(start, (u32)(q - start) - 1, 1);
    chain_trim(&r->c, start, (u32)(q - start));
}
