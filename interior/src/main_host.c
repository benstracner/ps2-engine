// Host reference renderer for the interior: runs the engine and rasterises the GS packet stream like the GS
// (Gouraud, STQ perspective texturing with bilinear filtering, MODULATE, 24-bit Z GEQUAL, vertex-alpha blend,
// additive blend without depth write).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "config.h"
#include "world.h"
#include "render.h"
#include "room.h"
#include "textures.h"

static u32 *zbuf; static float *fbuf;
static TextureSet texset;
static float *texrgb[TEX_MAX];

static void decode_textures(void)
{
    for (u32 t = 0; t < texset.count; t++) {
        float *o = malloc(sizeof(float) * 4 * TEX_SIZE * TEX_SIZE);
        for (int i = 0; i < TEX_SIZE * TEX_SIZE; i++) {
            u32 c = texset.tex[t].clut[clut_index(texset.tex[t].level[0][i])];
            o[i * 4] = c & 255; o[i * 4 + 1] = (c >> 8) & 255; o[i * 4 + 2] = (c >> 16) & 255; o[i * 4 + 3] = c >> 24;
        }
        texrgb[t] = o;
    }
}

static void sample(int t, float u, float v, float *out)
{
    const int s = TEX_SIZE;
    u = u * s - 0.5f; v = v * s - 0.5f;
    int x0 = (int)floorf(u), y0 = (int)floorf(v);
    float fx = u - x0, fy = v - y0;
    for (int k = 0; k < 4; k++) out[k] = 0;
    for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
        int x = ((x0 + i) % s + s) % s, y = ((y0 + j) % s + s) % s;
        float w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
        const float *p = &texrgb[t][(y * s + x) * 4];
        for (int k = 0; k < 4; k++) out[k] += p[k] * w;
    }
}

typedef struct { float x, y, z, r, g, b, a, s, t, q; } RV;

static void unpack(const Batch *b, u32 i, RV *o)
{
    if (b->textured) {
        const GsTVert *v = (const GsTVert *)(b->first + 2 * i);
        o->x = v->x / 16.0f - GS_OFX; o->y = v->y / 16.0f - GS_OFY; o->z = (float)(v->zf & 0xFFFFFF);
        o->s = v->s; o->t = v->t; o->q = v->q;
        o->r = v->rgba & 255; o->g = (v->rgba >> 8) & 255; o->b = (v->rgba >> 16) & 255; o->a = (v->rgba >> 24) & 255;
    } else {
        const GsVert *v = (const GsVert *)(b->first + i);
        o->x = v->x / 16.0f - GS_OFX; o->y = v->y / 16.0f - GS_OFY; o->z = (float)v->z;
        o->s = o->t = 0; o->q = 1;
        o->r = v->rgba & 255; o->g = (v->rgba >> 8) & 255; o->b = (v->rgba >> 16) & 255; o->a = (v->rgba >> 24) & 255;
    }
}

static void raster_tri(const Batch *bt, const RV *a, const RV *b, const RV *c)
{
    float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    if (fabsf(area) < 1e-6f) return;
    int minx = (int)floorf(fminf(a->x, fminf(b->x, c->x))), maxx = (int)ceilf(fmaxf(a->x, fmaxf(b->x, c->x)));
    int miny = (int)floorf(fminf(a->y, fminf(b->y, c->y))), maxy = (int)ceilf(fmaxf(a->y, fmaxf(b->y, c->y)));
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx > SCREEN_W - 1) maxx = SCREEN_W - 1;
    if (maxy > SCREEN_H - 1) maxy = SCREEN_H - 1;
    float inv = 1.0f / area;
    for (int y = miny; y <= maxy; y++) for (int x = minx; x <= maxx; x++) {
        float px = x + 0.5f, py = y + 0.5f;
        float w0 = ((b->x - px) * (c->y - py) - (c->x - px) * (b->y - py)) * inv;
        float w1 = ((c->x - px) * (a->y - py) - (a->x - px) * (c->y - py)) * inv;
        float w2 = 1.0f - w0 - w1;
        if (w0 < 0 || w1 < 0 || w2 < 0) continue;
#define I(f) (a->f * w0 + b->f * w1 + c->f * w2)
        u32 z = (u32)I(z);
        size_t o = (size_t)y * SCREEN_W + x;
        if (z < zbuf[o]) continue;
        float col[3] = { I(r), I(g), I(b) }, al = I(a);
        if (bt->textured) {
            float q = I(q), t4[4];
            sample(bt->tex, I(s) / q, I(t) / q, t4);
            for (int k = 0; k < 3; k++) { col[k] = t4[k] * col[k] / 128.0f; if (col[k] > 255) col[k] = 255; }
        }
        float *p = &fbuf[o * 3];
        if (bt->amode == AMODE_VERTEX) { float A = al / 128.0f; for (int k = 0; k < 3; k++) col[k] = (col[k] - p[k]) * A + p[k]; }
        else if (bt->amode == AMODE_ADD) { float A = al / 128.0f; for (int k = 0; k < 3; k++) { col[k] = p[k] + col[k] * A; if (col[k] > 255) col[k] = 255; } }
        if (bt->amode != AMODE_ADD) zbuf[o] = z;
        p[0] = col[0]; p[1] = col[1]; p[2] = col[2];
#undef I
    }
}

static void *load(const char *path)
{
    FILE *f = fopen(path, "rb"); if (!f) { fprintf(stderr, "missing %s\n", path); exit(1); }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    void *blob = aligned_alloc(128, (sz + 127) & ~127L);
    if (fread(blob, 1, sz, f) != (size_t)sz) exit(1);
    fclose(f); return blob;
}

int main(int argc, char **argv)
{
    const char *out = "frame.ppm"; int override_cam = 0, no_mirror = 0; Camera oc = { { 0, 0, 0 }, 0, 0 }; float t_sim = 2.0f;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--cam") && i + 5 < argc) {
            oc.pos = v3((float)atof(argv[i + 1]), (float)atof(argv[i + 2]), (float)atof(argv[i + 3]));
            oc.yaw = (float)atof(argv[i + 4]); oc.pitch = (float)atof(argv[i + 5]); i += 5; override_cam = 1;
        } else if (!strcmp(argv[i], "--nomirror")) no_mirror = 1;
        else if (!strcmp(argv[i], "--time") && i + 1 < argc) t_sim = (float)atof(argv[++i]);
        else out = argv[i];
    }
    World w; if (!world_init(&w, load("data/room.bin"))) { fprintf(stderr, "bad room\n"); return 1; }
    if (!textures_init(&texset, load("data/tex.bin"))) { fprintf(stderr, "bad tex\n"); return 1; }
    decode_textures();
    static Room room; room_init(&room, &w, load("data/fx.bin"));
    Input in; memset(&in, 0, sizeof(in));
    for (float t = 0; t < t_sim; t += 1 / 60.0f) room_update(&room, &in, 1 / 60.0f);
    Camera cam = override_cam ? oc : room.cam;

    u32 cap = 200000;
    QW *buf = aligned_alloc(64, cap * sizeof(QW));
    static Renderer r;
    clock_t t0 = clock();
    const int reps = 10;
    for (int rep = 0; rep < reps; rep++) {
        rdr_begin(&r, &cam, buf, cap);
        r.flicker = room.flicker;
        if (!no_mirror) rdr_world(&r, &w, 1);
        rdr_world(&r, &w, 0);
        room_draw_dust(&room, &r);
        rdr_vignette(&r, 0.55f);
        rdr_end(&r);
    }
    double ms = 1000.0 * (clock() - t0) / CLOCKS_PER_SEC / reps;
    fprintf(stderr, "chunks %u  tris in %u out %u  verts %u  batches %d  qw %u%s  host %.2f ms\n",
            r.st_chunks, r.st_tris_in, r.st_tris_out, rdr_total_verts(&r), r.nbatch, (u32)(r.cur - r.buf), r.overflow ? " OVERFLOW" : "", ms);
    zbuf = calloc(SCREEN_W * SCREEN_H, 4); fbuf = calloc(SCREEN_W * SCREEN_H * 3, sizeof(float));
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) { fbuf[i * 3] = 8; fbuf[i * 3 + 1] = 7; fbuf[i * 3 + 2] = 6; }
    for (int bi = 0; bi < r.nbatch; bi++) {
        const Batch *b = &r.batches[bi];
        for (u32 i = 0; i + 2 < b->nverts; i += 3) {
            RV a, bb, c; unpack(b, i, &a); unpack(b, i + 1, &bb); unpack(b, i + 2, &c);
            raster_tri(b, &a, &bb, &c);
        }
    }
    // the GS displays 512 pixels stretched to the full 4:3 width: write the image at display aspect (640 wide)
    FILE *o = fopen(out, "wb");
    const int OW = 640;
    fprintf(o, "P6\n%d %d\n255\n", OW, SCREEN_H);
    for (int y = 0; y < SCREEN_H; y++) for (int x = 0; x < OW; x++) {
        float sx = (x + 0.5f) * SCREEN_W / OW - 0.5f; int x0 = (int)sx; float f = sx - x0; if (x0 >= SCREEN_W - 1) { x0 = SCREEN_W - 2; f = 1; }
        for (int k = 0; k < 3; k++) {
            float v = fbuf[(y * SCREEN_W + x0) * 3 + k] * (1 - f) + fbuf[(y * SCREEN_W + x0 + 1) * 3 + k] * f;
            fputc(v < 0 ? 0 : (v > 255 ? 255 : (int)(v + 0.5f)), o);
        }
    }
    fclose(o);
    return 0;
}
