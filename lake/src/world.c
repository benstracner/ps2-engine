#include "world.h"
#include <math.h>
#include <string.h>

// On-disk header written by tools/compose.py
typedef struct {
    char magic[4]; u32 version, chunk_count, rect_count, circ_count, vert_count;
    u32 hf_n; float hf_x0, hf_z0, hf_cell;
    float spawn[3], sun[3];
    float jx0, jz0, jx1, jz1, jy;
    float lx0, lz0, lx1, lz1;
    u32 off_chunks, off_circs, off_hf, off_verts, off_idx, idx_count, off_subs, sub_count;
} WorldHeader;

int world_init(World *w, const void *blob)
{
    const u8 *b = (const u8 *)blob;
    const WorldHeader *h = (const WorldHeader *)b;
    if (memcmp(h->magic, "LAKE", 4) != 0 || h->version != 4) return 0;
    w->chunk_count = h->chunk_count; w->circ_count = h->circ_count; w->sub_count = h->sub_count;
    w->chunks = (const Chunk *)(b + h->off_chunks);
    w->subs = (const SubMesh *)(b + h->off_subs);
    w->circs = (const CircCol *)(b + h->off_circs);
    w->hf = (const float *)(b + h->off_hf); w->hf_n = h->hf_n; w->hf_x0 = h->hf_x0; w->hf_z0 = h->hf_z0; w->hf_cell = h->hf_cell;
    w->verts = (const TVert *)(b + h->off_verts);
    w->idx = (const u16 *)(b + h->off_idx);
    w->spawn = v3(h->spawn[0], h->spawn[1], h->spawn[2]);
    w->sun = v3(h->sun[0], h->sun[1], h->sun[2]);
    w->lake_x0 = h->lx0; w->lake_z0 = h->lz0; w->lake_x1 = h->lx1; w->lake_z1 = h->lz1;
    w->jx0 = h->jx0; w->jz0 = h->jz0; w->jx1 = h->jx1; w->jz1 = h->jz1; w->jy = h->jy;
    return 1;
}

static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

float world_height(const World *w, float x, float z)
{
    float fx = (x - w->hf_x0) / w->hf_cell, fz = (z - w->hf_z0) / w->hf_cell;
    int n = (int)w->hf_n;
    int i = (int)floorf(fx), j = (int)floorf(fz);
    if (i < 0) i = 0;
    if (j < 0) j = 0;
    if (i > n - 2) i = n - 2;
    if (j > n - 2) j = n - 2;
    float u = clampf(fx - i, 0, 1), v = clampf(fz - j, 0, 1);
    float a = w->hf[i * n + j], b = w->hf[(i + 1) * n + j], c = w->hf[i * n + j + 1], d = w->hf[(i + 1) * n + j + 1];
    return (a * (1 - u) + b * u) * (1 - v) + (c * (1 - u) + d * u) * v;
}

float world_ground(const World *w, float x, float z)
{
    float h = world_height(w, x, z);
    if (x > w->jx0 && x < w->jx1 && z > w->jz0 && z < w->jz1 && h < w->jy) h = w->jy;
    return h;
}

void world_collide(const World *w, float *px, float *pz, float rad)
{
    float x = *px, z = *pz;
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
