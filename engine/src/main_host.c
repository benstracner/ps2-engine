// PC renderer. It interprets the same DMA chain the PS2 gets: DMA tags, VIF codes, a C version of the VU1 programs, GIF
// packets and a software GS (STQ and UV texturing, trilinear mips, alpha test, blending, depth, rendering to texture).
// Good for quick looks, for checking packets, and for counting fill. It is still not proof that the ELF works.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "app.h"

u8 *host_arena;
static App app;
static void die(const char *m) { fprintf(stderr, "chain error: %s\n", m); exit(1); }

// ------------------------------------------------------------------ GS
#define PAGES 512
static u32 *target_mem[PAGES]; static float *zmem;            // colour targets by frame page (512 wide), depth
typedef struct { const u8 *data; u32 w, h, psm; } Xfer;
static Xfer xfer[16384];                                       // last upload by block address
static u64 reg[256];
typedef struct { float x, y, z, r, g, b, a, s, t, q, u, v; } GV;
static GV vq[3]; static int vn; 
static struct { u64 pix, tex, tri, blend, shown; } fill;       // pixels tested, textured, blended (these cost a read as well), depth-passed
static float *texf[16384];                                     // decoded RGBA by base block, reset on upload

static u32 *target(u32 page) { if (!target_mem[page]) target_mem[page] = calloc(512 * 512, 4); return target_mem[page]; }

static const float *tex_level(u32 tbp, u32 cbp, int size)
{
    if (texf[tbp]) return texf[tbp];
    const Xfer *x = &xfer[tbp], *c = &xfer[cbp];
    if (!x->data || !c->data || (int)x->w != size || x->psm != PSMT8 || c->w != 16) die("texture used before its upload");
    float *o = malloc(sizeof(float) * 4 * size * size);
    for (int i = 0; i < size * size; i++) { const int k = x->data[i]; const u8 *p = c->data + 4 * ((k & 0xE7) | ((k & 8) << 1) | ((k & 16) >> 1)); for (int j = 0; j < 4; j++) o[i * 4 + j] = p[j]; }
    return texf[tbp] = o;
}

static void bilerp(const float *im, int s, float u, float v, float *o)
{
    u = u * s - 0.5f; v = v * s - 0.5f;
    const int x0 = (int)floorf(u), y0 = (int)floorf(v); const float fx = u - x0, fy = v - y0;
    memset(o, 0, 16);
    for (int k = 0; k < 4; k++) {
        const float w = (k & 1 ? fx : 1 - fx) * (k & 2 ? fy : 1 - fy); const float *p = im + 4 * ((((y0 + (k >> 1)) & (s - 1)) * s) + ((x0 + (k & 1)) & (s - 1)));
        for (int j = 0; j < 4; j++) o[j] += p[j] * w;
    }
}

static void sample(u64 tex0, u64 tex1, float u, float v, float q, float *o)
{
    const u32 tbp = tex0 & 0x3FFF, cbp = (tex0 >> 37) & 0x3FFF, psm = (tex0 >> 20) & 63;
    if (psm == PSMCT32) {                                      // a rendered buffer; u, v in texels
        const u32 *im = target_mem[tbp / 32]; const int w = 1 << ((tex0 >> 26) & 15), h = 1 << ((tex0 >> 30) & 15);
        if (!im) die("texture from an unknown buffer");
        u -= 0.5f; v -= 0.5f; const int x0 = (int)floorf(u), y0 = (int)floorf(v); const float fx = u - x0, fy = v - y0;
        memset(o, 0, 16);
        for (int k = 0; k < 4; k++) {
            int x = x0 + (k & 1), y = y0 + (k >> 1); x = x < 0 ? 0 : x >= w ? w - 1 : x; y = y < 0 ? 0 : y >= h ? h - 1 : y;
            const float wt = (k & 1 ? fx : 1 - fx) * (k & 2 ? fy : 1 - fy); const u32 c = im[y * 512 + x];
            for (int j = 0; j < 4; j++) o[j] += ((c >> (8 * j)) & 255) * wt;
        }
        return;
    }
    const int mxl = (tex1 >> 2) & 7; int kk = (int)((tex1 >> 32) & 0xFFF); if (kk & 0x800) kk -= 0x1000;
    const float lod = log2f(1.0f / fabsf(q)) + kk / 16.0f;
    const u32 b[5] = { tbp, (u32)(reg[GS_MIPTBP1_1] & 0x3FFF), (u32)((reg[GS_MIPTBP1_1] >> 20) & 0x3FFF), (u32)((reg[GS_MIPTBP1_1] >> 40) & 0x3FFF), (u32)(reg[GS_MIPTBP2_1] & 0x3FFF) };
    if (!mxl || lod <= 0) { bilerp(tex_level(tbp, cbp, 128), 128, u, v, o); return; }
    if (lod >= mxl) { bilerp(tex_level(b[mxl], cbp, 128 >> mxl), 128 >> mxl, u, v, o); return; }
    const int l = (int)lod; const float f = lod - l; float p[4], r[4];
    bilerp(tex_level(b[l], cbp, 128 >> l), 128 >> l, u, v, p); bilerp(tex_level(b[l + 1], cbp, 128 >> (l + 1)), 128 >> (l + 1), u, v, r);
    for (int k = 0; k < 4; k++) o[k] = p[k] + (r[k] - p[k]) * f;
}

static inline float cl(float v) { return v < 0 ? 0 : v > 255 ? 255 : floorf(v); }

static void pixel(int x, int y, const GV *v)
{
    const u64 prim = reg[GS_PRIM], test = reg[GS_TEST_1], alpha = reg[GS_ALPHA_1], tex0 = reg[GS_TEX0_1]; const int o = y * 512 + x;
    fill.pix++; if (prim & PR_ABE) fill.blend++;
    if (((test >> 17) & 3) == 2 && floorf(v->z) < zmem[o]) return;
    float c[4] = { v->r, v->g, v->b, v->a };
    if (prim & PR_TME) {
        float t[4]; fill.tex++;
        if (prim & PR_FST) sample(tex0, reg[GS_TEX1_1], v->u, v->v, 1, t); else sample(tex0, reg[GS_TEX1_1], v->s / v->q, v->t / v->q, v->q, t);
        const int decal = (tex0 >> 35) & 1, tcc = (tex0 >> 34) & 1;
        for (int k = 0; k < 3; k++) c[k] = decal ? cl(t[k]) : cl(cl(t[k]) * c[k] / 128);
        if (tcc) c[3] = cl(cl(t[3]) * c[3] / 128);
    }
    if ((test & 1) && c[3] < ((test >> 4) & 255)) return;
    fill.shown++;
    u32 *fb = target(reg[GS_FRAME_1] & 511) + o;
    if (prim & PR_ABE) {
        const float d[3] = { (float)(*fb & 255), (float)((*fb >> 8) & 255), (float)((*fb >> 16) & 255) };
        const int A = alpha & 3, B = (alpha >> 2) & 3, C = (alpha >> 4) & 3, D = (alpha >> 6) & 3; const float k = C == 0 ? floorf(c[3]) : C == 2 ? (float)((alpha >> 32) & 255) : 128;
        for (int j = 0; j < 3; j++) { const float s = cl(c[j]), z[3] = { s, d[j], 0 }; c[j] = floorf((z[A] - z[B]) * k / 128) + z[D]; }
    }
    *fb = (u32)cl(c[0]) | (u32)cl(c[1]) << 8 | (u32)cl(c[2]) << 16 | (u32)cl(c[3]) << 24;
    if (!((reg[GS_ZBUF_1] >> 32) & 1)) zmem[o] = floorf(v->z);
}

static void draw(const GV *a, const GV *b, const GV *c, int sprite)
{
    const u64 sc = reg[GS_SCISSOR_1]; const int X0 = sc & 2047, X1 = (sc >> 16) & 2047, Y0 = (sc >> 32) & 2047, Y1 = (sc >> 48) & 2047;
    fill.tri++;
    if (sprite) {
        const int x0 = (int)ceilf(fmaxf(a->x, X0)), x1 = (int)ceilf(fminf(b->x, X1 + 1)) - 1, y0 = (int)ceilf(fmaxf(a->y, Y0)), y1 = (int)ceilf(fminf(b->y, Y1 + 1)) - 1;
        for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) { GV v = *b; v.u = a->u + (b->u - a->u) * (x - a->x) / (b->x - a->x); v.v = a->v + (b->v - a->v) * (y - a->y) / (b->y - a->y); pixel(x, y, &v); }
        return;
    }
    const float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    if (area == 0) return;
    const float inv = 1 / area;
    const int x0 = (int)fmaxf(X0, ceilf(fminf(a->x, fminf(b->x, c->x)))), x1 = (int)fminf(X1, floorf(fmaxf(a->x, fmaxf(b->x, c->x))));
    const int y0 = (int)fmaxf(Y0, ceilf(fminf(a->y, fminf(b->y, c->y)))), y1 = (int)fminf(Y1, floorf(fmaxf(a->y, fmaxf(b->y, c->y))));
    // top-left rule through a tiny bias on the edges that do not own their pixels
    const GV *p[3] = { b, c, a }, *q[3] = { c, a, b }; int own[3];
    for (int e = 0; e < 3; e++) { const float s = area > 0 ? 1 : -1, dx = (q[e]->x - p[e]->x) * s, dy = (q[e]->y - p[e]->y) * s; own[e] = dy < 0 || (dy == 0 && dx > 0); }
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        float w[3]; int out = 0;
        for (int e = 0; e < 3; e++) { w[e] = ((p[e]->x - x) * (q[e]->y - y) - (q[e]->x - x) * (p[e]->y - y)) * inv; if (w[e] < 0 || (w[e] == 0 && !own[e])) out = 1; }
        if (out) continue;
        GV v; const float *fa = &a->x, *fb = &b->x, *fc = &c->x; float *o = &v.x;
        for (int k = 0; k < 12; k++) o[k] = fa[k] * w[0] + fb[k] * w[1] + fc[k] * w[2];
        pixel(x, y, &v);
    }
}

static void vertex(float x, float y, float z, int adc)
{
    GV v; const u64 c = reg[GS_RGBAQ], st = reg[GS_ST], uv = reg[GS_UV]; const u64 of = reg[GS_XYOFFSET_1]; float q; u32 qb = (u32)(c >> 32); memcpy(&q, &qb, 4);
    u32 sb = (u32)st, tb = (u32)(st >> 32);
    v.x = x - (of & 0xFFFF) / 16.0f; v.y = y - ((of >> 32) & 0xFFFF) / 16.0f; v.z = z; v.r = c & 255; v.g = (c >> 8) & 255; v.b = (c >> 16) & 255; v.a = (c >> 24) & 255;
    memcpy(&v.s, &sb, 4); memcpy(&v.t, &tb, 4); v.q = q; v.u = (uv & 0x3FFF) / 16.0f; v.v = ((uv >> 16) & 0x3FFF) / 16.0f;
    const int type = reg[GS_PRIM] & 7, need = type == PRIM_SPRITE ? 2 : 3;
    if (vn == 3) { vq[0] = vq[1]; vq[1] = vq[2]; vn = 2; }
    vq[vn++] = v;
    if (vn < need) return;
    if (type == PRIM_SPRITE) { if (!adc) draw(&vq[0], &vq[1], 0, 1); vn = 0; return; }
    if (!adc) draw(&vq[0], &vq[1], &vq[2], 0);
    if (type == PRIM_TRI) vn = 0;
}

static struct { u32 dbp, psm, w, h; } tr;
static void gs_write(u32 r, u64 v)
{
    if (r == GS_XYZ2) { vertex((v & 0xFFFF) / 16.0f, ((v >> 16) & 0xFFFF) / 16.0f, (float)(v >> 32), 0); return; }
    if (r == GS_NOP) return;
    if (r > 0x62) die("write to an unknown GS register");
    reg[r] = v;
    if (r == GS_PRIM) vn = 0;
    if (r == GS_TRXDIR) { tr.dbp = (reg[GS_BITBLTBUF] >> 32) & 0x3FFF; tr.psm = (reg[GS_BITBLTBUF] >> 56) & 63; tr.w = reg[GS_TRXREG] & 4095; tr.h = (reg[GS_TRXREG] >> 32) & 4095; }
}

// ------------------------------------------------------------------ GIF: packets may arrive in pieces on PATH2
typedef struct { u32 nloop, flg, nreg, left, eop; u64 regs; u32 image_first; } Gif;
static Gif path[3];
static void gif(Gif *g, const QW *q, u32 n)
{
    for (u32 i = 0; i < n; i++) {
        if (!g->left) {
            const u64 lo = q[i].lo;
            g->nloop = lo & 0x7FFF; g->eop = (lo >> 15) & 1; g->flg = (lo >> 58) & 3; g->nreg = (lo >> 60) & 15; if (!g->nreg) g->nreg = 16; g->regs = q[i].hi;
            if (g->nloop && g->flg == 0 && ((lo >> 46) & 1)) gs_write(GS_PRIM, (lo >> 47) & 0x7FF);
            g->left = g->flg == 0 ? g->nloop * g->nreg : g->flg == 1 ? (g->nloop * g->nreg + 1) / 2 : g->nloop; g->image_first = 1;
            continue;
        }
        if (g->flg == 0) {
            const u32 k = (g->nloop * g->nreg - g->left) % g->nreg, r = (g->regs >> (4 * k)) & 15; const u32 *w = (const u32 *)&q[i];
            if (r == 0xE) gs_write((u32)q[i].hi & 255, q[i].lo);
            else if (r == GS_ST) { reg[GS_ST] = q[i].lo; reg[GS_RGBAQ] = (reg[GS_RGBAQ] & 0xFFFFFFFFu) | ((u64)w[2] << 32); }
            else if (r == GS_RGBAQ) reg[GS_RGBAQ] = (reg[GS_RGBAQ] & ~0xFFFFFFFFull) | (w[0] & 255) | (w[1] & 255) << 8 | (w[2] & 255) << 16 | (u64)(w[3] & 255) << 24;
            else if (r == GS_XYZ2) vertex((w[0] & 0xFFFF) / 16.0f, (w[1] & 0xFFFF) / 16.0f, (float)w[2], (w[3] >> 15) & 1);
            else die("PACKED register not supported");
        } else if (g->flg == 1) {
            const u32 k = (g->nloop * g->nreg + 1) / 2 - g->left;
            for (int h = 0; h < 2; h++) gs_write((g->regs >> (4 * ((k * 2 + h) % g->nreg))) & 15, h ? q[i].hi : q[i].lo);
        } else if (g->image_first) {
            const u32 bytes = tr.w * tr.h * (tr.psm == PSMCT32 ? 4 : 1);
            if (bytes != g->nloop * 16) die("image size does not match the transfer");
            xfer[tr.dbp] = (Xfer){ (const u8 *)&q[i], tr.w, tr.h, tr.psm }; g->image_first = 0;
            for (u32 b = tr.dbp / 96 * 96; b < 16384 && b < tr.dbp + 96; b++) { free(texf[b]); texf[b] = 0; }
        }
        g->left--;
    }
}

// ------------------------------------------------------------------ VU1
static u32 vm[1024][4]; static u32 vu_top, vu_tops, vu_dbf, vu_prog;
#define VF(a) ((float *)vm[(a) & 1023])
static u64 vu_cycles;

static void kick(u32 a)
{
    static QW buf[1024]; for (u32 i = 0; i < 512; i++) memcpy(&buf[i], vm[(a + i) & 1023], 16);
    Gif *g = &path[1]; u32 i = 0;
    do { gif(g, buf + i, 1); i++; } while (g->left || !g->eop);
}

static void vu_state(void)
{
    const u32 t = vu_top; const u32 *h = vm[t]; const u32 n = h[0], d = h[1], ng = h[3];
    for (u32 i = 0; i < n; i++) memcpy(vm[(d + i) & 1023], vm[t + 1 + i], 16);
    if (n + 1 + ng > 248) die("kick packet too long");
    for (u32 i = 0; i < ng; i++) memcpy(vm[t + 248 + i], vm[t + 1 + n + i], 16);
    if (ng) kick(t + 248);
    vu_prog = h[2]; vu_cycles += 30 + 5 * n + ng * 5 / 2;
}

static void vu_draw(void)
{
    const u32 t = vu_top, n = vm[t + 1][3] & 0x7FFF, out = t + 248; const int fx = vu_prog == VU_ENTRY_FX, dyn = vu_prog == VU_ENTRY_DYN;
    if (n > VU_MAXV) die("batch too long");
    float px[2][2] = { { 0 } }; u32 clip[2] = { 0, 0 }; const float wind = VF(7)[3]; const u32 mask = vm[7][0];
    memcpy(vm[out], vm[6], 16); vm[out][0] = vm[t + 1][3];
    for (u32 i = 0; i < n; i++) {
        const s32 *ip = (s32 *)vm[t + 2 + i * 3], *iu = ip + 4; const float *fp = (const float *)ip, *fu = fp + 4; const u32 *ic = (const u32 *)ip + 8; float p[4], c[4], uv[2];
        for (int k = 0; k < 3; k++) p[k] = dyn ? fp[k] : VF(t)[k] + ip[k] * VF(t + 1)[k];
        p[3] = (dyn ? fp[3] : (float)ip[3]) * wind;
        for (int k = 0; k < 4; k++) c[k] = VF(3)[k] + VF(0)[k] * p[0] + VF(1)[k] * p[1] + VF(2)[k] * p[2];
        const u32 cf = fabsf(c[0]) > fabsf(c[3]) || fabsf(c[1]) > fabsf(c[3]) || fabsf(c[2]) > fabsf(c[3]); const float q = 1 / c[3];
        const float x = VF(5)[0] + c[0] * VF(4)[0] * q, y = VF(5)[1] + c[1] * VF(4)[1] * q, z = VF(5)[2] + VF(4)[2] * q;
        const float dx = x - px[1][0], dy = y - px[1][1], ex = px[1][0] - px[0][0], ey = px[1][1] - px[0][1], area = (ex * dy - ey * dx) * p[3];
        const u32 fl = (area == 0 ? 2 : 0) | (area < 0 ? 0x20 : 0), adc = (fl & mask) || cf || clip[0] || clip[1];
        for (int k = 0; k < 2; k++) uv[k] = dyn ? fu[k] : iu[k] * VF(t)[3] + (fx ? VF(10)[k] : 0);
        float *o = VF(out + 1 + i * 3); u32 *w = (u32 *)o;
        o[0] = uv[0] * q; o[1] = uv[1] * q; o[2] = q; memcpy(w + 4, ic, 16);
        if (fx) {
            const float e[3] = { p[0] - VF(8)[0], p[1] - VF(8)[1], p[2] - VF(8)[2] }, m = 1 - fabsf(e[1]) / sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]), m2 = m * m;
            for (int k = 0; k < 4; k++) w[4 + k] = (u32)(s32)(ic[k] * VF(11)[k] + (k == 3 ? VF(9)[0] + m2 * m2 * (VF(9)[1] + VF(9)[2] * m) : 0));
        }
        w[8] = (u32)(s32)(cf ? 0 : x * 16); w[9] = (u32)(s32)(cf ? 0 : y * 16); w[10] = (u32)(s32)(cf ? 0 : z * 16); w[11] = adc ? 0x8000 : 0;
        px[0][0] = px[1][0]; px[0][1] = px[1][1]; px[1][0] = x; px[1][1] = y; clip[0] = clip[1]; clip[1] = cf;
    }
    vu_cycles += 45 + (n + 2) * (fx ? 34 : dyn ? 19 : 20);
    kick(out);
}

// ------------------------------------------------------------------ DMA and VIF
static void run_chain(const QW *t)
{
    static u32 *w; static QW *al; if (!w) { w = malloc(64 << 20); al = malloc(8 << 20); }
    u32 n = 0, direct = 0; u32 cl_ = 1, wl_ = 1;
    for (;; ) {
        const u32 qwc = t->lo & 0xFFFF, id = (t->lo >> 28) & 7; const QW *d = id == TAG_REF ? (const QW *)(host_arena + (u32)(t->lo >> 32)) : t + 1;
        w[n++] = (u32)t->hi; w[n++] = (u32)(t->hi >> 32); memcpy(w + n, d, qwc * 16); n += qwc * 4;
        if (id == TAG_END) break;
        t = id == TAG_REF ? t + 1 : t + 1 + qwc;
    }
    for (u32 i = 0; i < n; ) {
        const u32 c = w[i++], cmd = (c >> 24) & 0x7F, num = (c >> 16) & 255, imm = c & 0xFFFF;
        if (cmd >= 0x60) {
            const int fmt = cmd & 15; const u32 cnt = num ? num : 256; u32 a = (imm & 0x3FF) + (imm & 0x8000 ? vu_tops : 0); const int us = (imm >> 14) & 1;
            const u32 size = fmt == UNPACK_V4_32 ? 16 : fmt == UNPACK_V2_32 || fmt == UNPACK_V4_16 ? 8 : 4; const u8 *p = (const u8 *)&w[i];
            for (u32 k = 0, cy = 0; k < cnt; k++, p += size) {
                u32 *o = vm[a & 1023];
                if (fmt == UNPACK_V4_32) memcpy(o, p, 16);
                else if (fmt == UNPACK_V2_32) memcpy(o, p, 8);
                else if (fmt == UNPACK_V4_16) for (int j = 0; j < 4; j++) o[j] = us ? ((const u16 *)p)[j] : (u32)(s32)((const s16 *)p)[j];
                else if (fmt == UNPACK_V2_16) for (int j = 0; j < 2; j++) o[j] = (u32)(s32)((const s16 *)p)[j];
                else if (fmt == UNPACK_V4_8) for (int j = 0; j < 4; j++) o[j] = us ? p[j] : (u32)(s32)(s8)p[j];
                else die("UNPACK format");
                a++; if (++cy == wl_) { cy = 0; a += cl_ - wl_; }
            }
            i += (size * cnt + 3) / 4;
        } else if (cmd == 0x01) { cl_ = imm & 255; wl_ = imm >> 8; }
        else if (cmd == 0x50) { direct = imm; memcpy(al, w + i, direct * 16); if (direct == 0) die("DIRECT 0"); gif(&path[2], al, direct); i += direct * 4;
            // image data must stay valid after this call: point the upload at the flattened stream
            if (path[2].flg == 2 && !path[2].left && direct > 1) xfer[tr.dbp].data = (const u8 *)(w + i - direct * 4); }
        else if (cmd == 0x14 || cmd == 0x17) {
            vu_top = vu_tops; vu_dbf ^= 1; vu_tops = VU_BASE + (vu_dbf ? VU_OFFSET : 0);
            if (cmd == 0x14) { if (imm) die("MSCAL address"); vu_state(); } else vu_draw();
        } else if (cmd != 0 && cmd != 0x11) die("unknown VIF code");
    }
}

static void *load(const char *path_, long *size)
{
    FILE *f = fopen(path_, "rb"); if (!f) { fprintf(stderr, "missing %s\n", path_); exit(1); }
    fseek(f, 0, SEEK_END); const long n = ftell(f); fseek(f, 0, SEEK_SET);
    host_arena = aligned_alloc(4096, (n + (16 << 20) + 4095) & ~4095L); if (fread(host_arena, 1, n, f) != (size_t)n) exit(1);
    fclose(f); *size = (n + 127) & ~127L; return host_arena;
}

int main(int argc, char **argv)
{
    const char *lvl = 0, *out = "frame.ppm", *view = 0; int cam = 0; float c[5], t_sim = 2; int walk = -1, fight = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--cam") && i + 5 < argc) { for (int k = 0; k < 5; k++) c[k] = (float)atof(argv[i + 1 + k]); i += 5; cam = 1; }
        else if (!strcmp(argv[i], "--view") && i + 1 < argc) view = argv[++i];
        else if (!strcmp(argv[i], "--time") && i + 1 < argc) t_sim = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "--walk") && i + 1 < argc) walk = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fight") && i + 1 < argc) { walk = atoi(argv[++i]); fight = 1; }          // the end of the scripted walk: at the dummies
        else if (!lvl) lvl = argv[i]; else out = argv[i];
    }
    if (!lvl) { fprintf(stderr, "host level.bin [--view name | --cam x y z yaw pitch | --walk frames | --fight frames] [--time s] out.ppm\n"); return 2; }
    long n; const void *bin = load(lvl, &n);
    if (!app_init(&app, bin)) die("bad level.bin");
    app.hud = 0; vu_tops = VU_BASE;
    if (view) {
        for (u32 i = 0; i < app.lv.nview; i++) { const StdView *v = &app.lv.view[i]; if (!strncmp(v->name, view, 16)) { app_view(&app, v3(v->x, v->y, v->z), v->yaw, v->pitch); cam = 2; } }
        if (cam != 2) { for (u32 i = 0; i < app.lv.nview; i++) fprintf(stderr, "%s ", app.lv.view[i].name); fprintf(stderr, "\n"); return 1; }
    } else if (cam) app_view(&app, v3(c[0], c[1], c[2]), c[3], c[4]);
    Input in; memset(&in, 0, sizeof(in));
    if (walk >= 0) { app_walk_start(&app); if (fight) app.wp = app.nway; for (int i = 0; i < walk && app_walk_input(&app, &in, 1 / 30.0f); i++) app_update(&app, &in, 1 / 30.0f); }
    else for (float t = 0; t < t_sim; t += 1 / 30.0f) app_update(&app, &in, 1 / 30.0f);
    zmem = calloc(512 * 512, sizeof(float));
    QW *chain = (QW *)(host_arena + n); const u32 qwc = app_draw(&app, chain, 40000, 0, 300);
    if (app.r.c.overflow) die("overflow");
    run_chain(chain);
    fprintf(stderr, "cam %.2f %.2f %.2f yaw %.3f pitch %.3f zone %d vis %d %d | tris_vu %u tris_ee %u scan %u groups %u batches %u states %u uploads %u chain %u qw | vu %.2f ms | drawn %.0fk tris, fill %.2f Mpix, textured %.2f, blended %.2f, drawn %.2f\n",
            app.cam.pos.x, app.cam.pos.y, app.cam.pos.z, app.cam.yaw, app.cam.pitch, app.r.zone, app.r.nvis[0], app.r.nvis[1], app.r.st_vu, app.r.st_ee, app.r.st_scan, app.r.st_groups, app.r.st_batches, app.r.st_state, app.r.st_up, qwc,
            vu_cycles / 294912.0, fill.tri / 1000.0, fill.pix / 1e6, fill.tex / 1e6, fill.blend / 1e6, fill.shown / 1e6);
    FILE *o = fopen(out, "wb"); const int W = 640; const u32 *fb = target(VP_FB0);
    fprintf(o, "P6\n%d %d\n255\n", W, SCREEN_H);
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < W; x++) {
        float s = (x + 0.5f) * SCREEN_W / W - 0.5f; if (s < 0) s = 0; int a = (int)s; if (a > SCREEN_W - 2) a = SCREEN_W - 2; const float f = s - a;
        for (int k = 0; k < 3; k++) fputc((int)(((fb[y * 512 + a] >> (8 * k)) & 255) * (1 - f) + ((fb[y * 512 + a + 1] >> (8 * k)) & 255) * f + 0.5f), o);
    }
    fclose(o);
    return 0;
}
