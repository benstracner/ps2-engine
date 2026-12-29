// level.bin and the world queries of level_api.h: ground, collision, sphere cast, light probes. Platform independent.
#include "level.h"
#include <math.h>
#include <string.h>

static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

int level_init(Level *l, const void *blob)
{
    const LevelHdr *h = (const LevelHdr *)blob; const u8 *b = (const u8 *)blob;
    if (memcmp(h->magic, "LVL1", 4) || h->version != 3) return 0;
    memset(l, 0, sizeof(*l));
    l->h = h;
#define S(field, count, id) do { l->field = (const void *)(b + h->s[id].ofs); l->count = h->s[id].n; } while (0)
    l->mat = (const Material *)(b + h->s[S_MAT].ofs); l->grp = (const Group *)(b + h->s[S_GROUP].ofs); l->bat = (const VBatch *)(b + h->s[S_BATCH].ofs);
    for (int i = 0; i < PASS_COUNT; i++) S(list[i], nlist[i], S_LIST0 + i);
    S(tex, ntex, S_TEX); S(portal, nportal, S_PORTAL); S(zbox, nzbox, S_ZONEBOX); S(floor, nfloor, S_FLOOR); S(box, nbox, S_BOX); S(cyl, ncyl, S_CYL);
    S(grid, ngrid, S_GRID); S(shaft, nshaft, S_SHAFT); S(fire, nfire, S_FIRE); S(view, nview, S_VIEW); S(prop, nprop, S_PROP);
#undef S
    l->probe = (const float *)(b + h->s[S_PROBE].ofs); l->hf = (const float *)(b + h->s[S_HF].ofs);
    l->vif = (const QW *)(b + h->s[S_VIF].ofs); l->texdata = b + h->s[S_TEXDATA].ofs;
    l->sun = v3(h->sun_dir[0], h->sun_dir[1], h->sun_dir[2]);
    return 1;
}

int level_props(const Level *l, const Prop **out) { *out = l->prop; return (int)l->nprop; }

int level_find_tex(const Level *l, const char *name)
{
    for (u32 i = 0; i < l->ntex; i++) if (!strncmp(l->tex[i].name, name, 15)) return (int)i;
    return -1;
}

Vec3 level_spawn(const Level *l, float *yaw) { if (yaw) *yaw = l->h->spawn_yaw; return v3(l->h->spawn[0], l->h->spawn[1], l->h->spawn[2]); }

// Distance from p to the nearest inside box, negative inside.
static float zone_dist(const Level *l, Vec3 p)
{
    float best = 1e9f;
    for (u32 i = 0; i < l->nzbox; i++) {
        const BoxF *b = &l->zbox[i];
        const float dx = fmaxf(b->x0 - p.x, p.x - b->x1), dy = fmaxf(b->y0 - p.y, p.y - b->y1), dz = fmaxf(b->z0 - p.z, p.z - b->z1);
        const float d = fmaxf(dx, fmaxf(dy, dz)); if (d < best) best = d;
    }
    return best;
}
int level_zone(const Level *l, Vec3 p) { return zone_dist(l, p) <= 0 ? ZONE_IN : ZONE_OUT; }

float level_height(const Level *l, float x, float z)
{
    const LevelHdr *h = l->h;
    const float fx = (x - h->hf_x0) / h->hf_cell, fz = (z - h->hf_z0) / h->hf_cell; const int nx = (int)h->hf_nx, nz = (int)h->hf_nz;
    int i = fx > 0 ? (int)fx : 0, j = fz > 0 ? (int)fz : 0;
    if (i > nx - 2) i = nx - 2;
    if (j > nz - 2) j = nz - 2;
    const float u = clampf(fx - i, 0, 1), v = clampf(fz - j, 0, 1), *a = l->hf + i * nz + j, *b = a + nz;
    return (a[0] * (1 - u) + b[0] * u) * (1 - v) + (a[1] * (1 - u) + b[1] * u) * v;
}

static inline float floor_y(const FloorF *f, float x, float z)
{
    if (f->y0 == f->y1) return f->y0;
    const float t = f->axis_z ? (z - f->z0) / (f->z1 - f->z0) : (x - f->x0) / (f->x1 - f->x0);
    return f->y0 + (f->y1 - f->y0) * t;
}

float level_ground(const Level *l, float x, float z, float feet_y, float step_up)
{
    const float top = feet_y + step_up, t = level_height(l, x, z);
    float best = -1e9f;
    for (u32 i = 0; i < l->nfloor; i++) {
        const FloorF *f = &l->floor[i];
        if (x < f->x0 || x > f->x1 || z < f->z0 || z > f->z1) continue;
        const float y = floor_y(f, x, z); if (y <= top && y > best) best = y;
    }
    return best > -1e8f && (t > top || best >= t) ? best : t;
}

void level_collide(const Level *l, Vec3 *feet, float rad, float height)
{
    const LevelHdr *h = l->h;
    const float y0 = feet->y + 0.35f, y1 = feet->y + height;            // lower things are steps
    float x = feet->x, z = feet->z;
    for (int it = 0; it < 2; it++) {                                     // twice: the second pass settles corners
        for (u32 i = 0; i < l->nbox; i++) {
            const BoxF *b = &l->box[i];
            if (b->y1 < y0 || b->y0 > y1 || x < b->x0 - rad || x > b->x1 + rad || z < b->z0 - rad || z > b->z1 + rad) continue;
            const float dx = x - clampf(x, b->x0, b->x1), dz = z - clampf(z, b->z0, b->z1), d2 = dx * dx + dz * dz;
            if (d2 >= rad * rad) continue;
            if (d2 > 1e-8f) { const float d = sqrtf(d2), k = (rad - d) / d; x += dx * k; z += dz * k; continue; }
            const float a = x - b->x0, c = b->x1 - x, d = z - b->z0, e = b->z1 - z, m = fminf(fminf(a, c), fminf(d, e));   // centre inside
            if (m == a) x = b->x0 - rad; else if (m == c) x = b->x1 + rad; else if (m == d) z = b->z0 - rad; else z = b->z1 + rad;
        }
        for (u32 i = 0; i < l->ncyl; i++) {
            const CylF *c = &l->cyl[i];
            const float dx = x - c->x, dz = z - c->z, rr = rad + c->r, d2 = dx * dx + dz * dz;
            if (d2 >= rr * rr || c->y1 < y0 || c->y0 > y1) continue;
            const float d = sqrtf(d2); if (d < 1e-4f) { x += rr; continue; }
            x += dx * (rr - d) / d; z += dz * (rr - d) / d;
        }
    }
    x = clampf(x, h->bounds[0] + rad, h->bounds[2] - rad); z = clampf(z, h->bounds[1] + rad, h->bounds[3] - rad);
    for (int it = 0; it < 4; it++) {                                     // too deep: walk back up the slope of the lake bed
        const float g = level_ground(l, x, z, feet->y, 0.35f), e = 0.5f;
        if (g >= h->min_ground) break;
        const float gx = (level_height(l, x + e, z) - level_height(l, x - e, z)), gz = level_height(l, x, z + e) - level_height(l, x, z - e), n = gx * gx + gz * gz;
        if (n < 1e-6f) { x = feet->x; z = feet->z; break; }
        const float k = fminf((h->min_ground - g) / n, 0.3f / sqrtf(n)); x += gx * k; z += gz * k;
    }
    feet->x = x; feet->z = z;
}

float level_raycast(const Level *l, Vec3 o, Vec3 d, float maxt, float rad)
{
    float best = maxt;
    const float ix = 1.0f / (fabsf(d.x) < 1e-7f ? 1e-7f : d.x), iy = 1.0f / (fabsf(d.y) < 1e-7f ? 1e-7f : d.y), iz = 1.0f / (fabsf(d.z) < 1e-7f ? 1e-7f : d.z);
    for (u32 i = 0; i < l->nbox; i++) {                                  // slabs of the box grown by the radius
        const BoxF *b = &l->box[i];
        const float ax = (b->x0 - rad - o.x) * ix, bx = (b->x1 + rad - o.x) * ix, ay = (b->y0 - rad - o.y) * iy, by = (b->y1 + rad - o.y) * iy;
        const float az = (b->z0 - rad - o.z) * iz, bz = (b->z1 + rad - o.z) * iz;
        const float t0 = fmaxf(fmaxf(fminf(ax, bx), fminf(ay, by)), fminf(az, bz)), t1 = fminf(fminf(fmaxf(ax, bx), fmaxf(ay, by)), fmaxf(az, bz));
        if (t1 < 0 || t0 > t1 || t0 >= best) continue;
        if (t0 <= 0) {                                                   // starts inside the grown box: only blocked when moving further in
            const float cx = clampf(o.x, b->x0, b->x1) - o.x, cy = clampf(o.y, b->y0, b->y1) - o.y, cz = clampf(o.z, b->z0, b->z1) - o.z;
            if (cx * d.x + cy * d.y + cz * d.z > 0) best = 0;
            continue;
        }
        best = t0;
    }
    for (u32 i = 0; i < l->ncyl; i++) {                                  // trunks, posts and rocks, grown the same way
        const CylF *c = &l->cyl[i];
        const float rr = c->r + rad, y0 = c->y0 - rad, y1 = c->y1 + rad, px = o.x - c->x, pz = o.z - c->z;
        const float h = px * d.x + pz * d.z, q = px * px + pz * pz - rr * rr;
        if (q > 0 && (h >= 0 || q > 2 * best * rr + best * best)) continue;      // moving away, or out of reach
        const float n = d.x * d.x + d.z * d.z, ty0 = fminf((y0 - o.y) * iy, (y1 - o.y) * iy), ty1 = fmaxf((y0 - o.y) * iy, (y1 - o.y) * iy);
        float t0 = -1e9f, t1 = 1e9f;
        if (n > 1e-10f) { const float w = h * h - n * q; if (w <= 0) continue; const float e = sqrtf(w); t0 = (-h - e) / n; t1 = (e - h) / n; }
        t0 = fmaxf(t0, ty0); t1 = fminf(t1, ty1);
        if (t1 < 0 || t0 > t1 || t0 >= best) continue;
        if (t0 <= 0) { if (h < 0 || (o.y > c->y1 && d.y < 0) || (o.y < c->y0 && d.y > 0)) best = 0; continue; }   // as for boxes
        best = t0;
    }
    for (u32 i = 0; i < l->nfloor; i++) {                                // floors block from both sides
        const FloorF *f = &l->floor[i]; const float side = o.y > floor_y(f, clampf(o.x, f->x0, f->x1), clampf(o.z, f->z0, f->z1)) ? rad : -rad;
        const float m = f->y0 == f->y1 ? 0 : f->axis_z ? (f->y1 - f->y0) / (f->z1 - f->z0) * d.z : (f->y1 - f->y0) / (f->x1 - f->x0) * d.x;
        const float v = d.y - m; if (fabsf(v) < 1e-5f) continue;         // parallel to the plane
        const float t = (floor_y(f, o.x, o.z) + side - o.y) / v, x = o.x + d.x * t, z = o.z + d.z * t;
        if (t > 0 && t < best && x > f->x0 && x < f->x1 && z > f->z0 && z < f->z1) best = t;
    }
    const float step = 0.4f;                                             // terrain: march, then bisect
    float a = 0;
    if (o.y - rad > level_height(l, o.x, o.z)) for (float t = step; ; t += step) {
        if (t > best) t = best;
        if (o.y + d.y * t - rad < level_height(l, o.x + d.x * t, o.z + d.z * t)) {
            float b = t;
            for (int k = 0; k < 6; k++) { const float m = (a + b) * 0.5f; if (o.y + d.y * m - rad < level_height(l, o.x + d.x * m, o.z + d.z * m)) b = m; else a = m; }
            return a;
        }
        a = t;
        if (t >= best) break;
    }
    return best;
}

// ------------------------------------------------------------------ light probes
static float grid_outside(const ProbeGrid *g, Vec3 p)                    // distance outside the grid's box, 0 = inside
{
    const float x = fmaxf(fmaxf(g->x0 - p.x, p.x - g->x0 - g->dx * (g->nx - 1)), 0), y = fmaxf(fmaxf(g->y0 - p.y, p.y - g->y0 - g->dy * (g->ny - 1)), 0);
    const float z = fmaxf(fmaxf(g->z0 - p.z, p.z - g->z0 - g->dz * (g->nz - 1)), 0);
    return x + y * 0.25f + z;                                            // height matters less than being in the right place
}

static int sample_zone(const Level *l, u32 zone, Vec3 p, float *out)
{
    const ProbeGrid *g = 0; float best = 1e9f;
    for (u32 i = 0; i < l->ngrid; i++) if (l->grid[i].zone == zone) {    // the first grid that contains p, else the nearest
        const float d = grid_outside(&l->grid[i], p); if (d < best - 1e-4f) { best = d; g = &l->grid[i]; }
    }
    if (!g) return 0;
    const float f[3] = { clampf((p.x - g->x0) / g->dx, 0, g->nx - 1.001f), clampf((p.y - g->y0) / g->dy, 0, g->ny - 1.001f), clampf((p.z - g->z0) / g->dz, 0, g->nz - 1.001f) };
    const int i[3] = { (int)f[0], (int)f[1], (int)f[2] };
    const u32 n[3] = { g->nx, g->ny, g->nz };
    memset(out, 0, 13 * sizeof(float));
    for (int k = 0; k < 8; k++) {
        float w = 1; u32 q[3];
        for (int a = 0; a < 3; a++) { const int hi = (k >> a) & 1; const float t = f[a] - i[a]; w *= hi ? t : 1 - t; q[a] = (u32)(i[a] + hi); if (q[a] >= n[a]) q[a] = n[a] - 1; }
        if (w <= 0) continue;
        const float *s = l->probe + 13 * (g->first + (q[0] * g->ny + q[1]) * g->nz + q[2]);
        for (int c = 0; c < 13; c++) out[c] += s[c] * w;
    }
    return 1;
}

void level_light(const Level *l, Vec3 p, LightProbe *o)
{
    const LevelHdr *h = l->h;
    float a[13] = { 0 }, b[13] = { 0 };
    const float in = l->nzbox ? clampf(0.5f - zone_dist(l, p) / 1.0f, 0, 1) : 0;    // cross-fade over a metre around the doorway
    int ha = in < 1 && sample_zone(l, ZONE_OUT, p, a), hb = in > 0 && sample_zone(l, ZONE_IN, p, b);
    if (!ha && !hb) {                                                    // no probes: neutral sky and sun
        for (int c = 0; c < 3; c++) { a[c * 4] = 0.55f; a[c * 4 + 2] = 0.25f; }
        a[12] = 1;
    }
    const float w = hb ? (ha ? in : 1) : 0;
    for (int c = 0; c < 3; c++) { for (int k = 0; k < 4; k++) o->sh[c][k] = a[c * 4 + k] * (1 - w) + b[c * 4 + k] * w; o->sun_color[c] = h->sun_color[c] * h->sun_energy; }
    o->sun_vis = a[12] * (1 - w) + b[12] * w; o->sun_dir = l->sun;
    o->exposure = h->exposure[ZONE_OUT] * (1 - in) + h->exposure[ZONE_IN] * in;
}
