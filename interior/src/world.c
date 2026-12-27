#include "world.h"
#include <math.h>
#include <string.h>

// On-disk header written by tools/gen_world.py
typedef struct {
    char magic[4]; u32 version, chunk_count, rect_count, circ_count, vert_count, hf_w, hf_h;
    float hf_x0, hf_cell; u32 pad0, sh_w, pad1; float sh_x0, sh_cell; float spawn[3], sun[3];
    u32 off_chunks, off_rects, off_circs, off_hf, off_shade, off_verts, off_idx, idx_count;
    u32 off_subs, sub_count;
} WorldHeader;

int world_init(World *w, const void *blob)
{
    const u8 *b = (const u8 *)blob;
    const WorldHeader *h = (const WorldHeader *)b;
    if (memcmp(h->magic, "ALPN", 4) != 0 || h->version != 3) return 0;
    w->chunk_count = h->chunk_count; w->rect_count = h->rect_count; w->circ_count = h->circ_count;
    w->chunks = (const Chunk *)(b + h->off_chunks);
    w->subs = (const SubMesh *)(b + h->off_subs); w->sub_count = h->sub_count;
    w->rects  = (const RectCol *)(b + h->off_rects);
    w->circs  = (const CircCol *)(b + h->off_circs);
    w->hf = (const float *)(b + h->off_hf); w->hf_n = h->hf_w; w->hf_x0 = h->hf_x0; w->hf_cell = h->hf_cell;
    w->shade = b + h->off_shade; w->sh_n = h->sh_w; w->sh_x0 = h->sh_x0; w->sh_cell = h->sh_cell;
    w->verts = (const TVert *)(b + h->off_verts);
    w->idx = (const u16 *)(b + h->off_idx);
    w->spawn = v3(h->spawn[0], h->spawn[1], h->spawn[2]);
    w->sun = v3(h->sun[0], h->sun[1], h->sun[2]);
    return 1;
}

static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

float world_height(const World *w, float x, float z)
{
    float fx = (x - w->hf_x0) / w->hf_cell, fz = (z - w->hf_x0) / w->hf_cell;
    int n = (int)w->hf_n;
    int i = (int)floorf(fx), j = (int)floorf(fz);
    if (i < 0) i = 0;
    if (j < 0) j = 0;
    if (i > n - 2) i = n - 2;
    if (j > n - 2) j = n - 2;
    float u = clampf(fx - i, 0, 1), v = clampf(fz - j, 0, 1);
    float ha = w->hf[i * n + j], hb = w->hf[(i + 1) * n + j];
    float hc = w->hf[(i + 1) * n + j + 1], hd = w->hf[i * n + j + 1];
    // same diagonal split as the render mesh (a-c)
    if (v >= u) return ha * (1 - v) + hd * (v - u) + hc * u;
    return ha * (1 - u) + hb * (u - v) + hc * v;
}

float world_shade(const World *w, float x, float z)
{
    float fx = (x - w->sh_x0) / w->sh_cell, fz = (z - w->sh_x0) / w->sh_cell;
    int n = (int)w->sh_n;
    int i = (int)fx, j = (int)fz;
    if (fx < 0 || fz < 0 || i >= n - 1 || j >= n - 1) return 1.0f;
    float u = fx - i, v = fz - j;
    float a = w->shade[i * n + j], b = w->shade[(i + 1) * n + j];
    float c = w->shade[i * n + j + 1], d = w->shade[(i + 1) * n + j + 1];
    return ((a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + d * u) * v) * (1.0f / 255.0f);
}

void world_collide(const World *w, float *px, float *pz, float rad)
{
    float x = *px, z = *pz;
    for (u32 i = 0; i < w->rect_count; i++) {
        const RectCol *r = &w->rects[i];
        float cx = clampf(x, r->x0, r->x1), cz = clampf(z, r->z0, r->z1);
        float dx = x - cx, dz = z - cz, d2 = dx * dx + dz * dz;
        if (d2 >= rad * rad) continue;
        if (d2 > 1e-8f) { float d = sqrtf(d2), k = (rad - d) / d; x += dx * k; z += dz * k; }
        else {   // centre inside the box: push out through the nearest side
            float dl = x - r->x0, dr = r->x1 - x, dt = z - r->z0, db = r->z1 - z;
            float m = dl; int s = 0;
            if (dr < m) { m = dr; s = 1; }
            if (dt < m) { m = dt; s = 2; }
            if (db < m) { s = 3; }
            if (s == 0) x = r->x0 - rad; else if (s == 1) x = r->x1 + rad;
            else if (s == 2) z = r->z0 - rad; else z = r->z1 + rad;
        }
    }
    for (u32 i = 0; i < w->circ_count; i++) {
        const CircCol *c = &w->circs[i];
        float dx = x - c->x, dz = z - c->z, rr = rad + c->r, d2 = dx * dx + dz * dz;
        if (d2 >= rr * rr) continue;
        float d = sqrtf(d2);
        if (d < 1e-4f) x += rr;
        else { float k = (rr - d) / d; x += dx * k; z += dz * k; }
    }
    *px = x; *pz = z;
}

int world_blocked(const World *w, float x, float z, float rad)
{
    for (u32 i = 0; i < w->rect_count; i++) {
        const RectCol *r = &w->rects[i];
        if (x > r->x0 - rad && x < r->x1 + rad && z > r->z0 - rad && z < r->z1 + rad) return 1;
    }
    return 0;
}
