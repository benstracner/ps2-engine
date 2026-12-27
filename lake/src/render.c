// Platform-independent renderer: transforms, culls, clips and lights geometry on the EE and
// writes a ready-to-DMA stream of GS packets.
#include "render.h"
#include "config.h"
#include <math.h>
#include <string.h>

const float FOG_RGB[3] = { 168.0f, 194.0f, 228.0f };       // haze colour == sky at the horizon (also GS FOGCOL)
#define ZMAX 16777000.0f                                     // 24-bit depth range (XYZF2 carries 24-bit Z)

// ------------------------------------------------------------------ view setup
void rdr_begin(Renderer *r, const Camera *cam, QW *buf, u32 cap)
{
    float cp = cosf(cam->pitch), sp = sinf(cam->pitch), cy = cosf(cam->yaw), sy = sinf(cam->yaw);
    r->pos = cam->pos;
    r->fwd = v3(sy * cp, sp, cy * cp);
    float l = sqrtf(r->fwd.z * r->fwd.z + r->fwd.x * r->fwd.x);
    r->right = v3(-r->fwd.z / l, 0, r->fwd.x / l);
    r->up = v3cross(r->right, r->fwd);
    r->fy = (SCREEN_H * 0.5f) / tanf(FOV_Y_DEG * 0.5f * 3.14159265f / 180.0f);
    r->fx = r->fy * (((float)SCREEN_W / SCREEN_H) / (4.0f / 3.0f));   // 4:3 TV with 640x448 pixels
    r->cx = SCREEN_W * 0.5f; r->cy = SCREEN_H * 0.5f;
    r->invfar = 1.0f / FAR_PLANE;
    r->zscale = ZMAX / (1.0f / NEAR_PLANE - r->invfar);
    r->buf = buf; r->cur = buf; r->limit = buf + cap; r->nbatch = 0; r->overflow = 0; r->mirror = 0; r->flicker = 1.0f;
    r->time = 0; r->water_alpha_scale = 1.0f;
    r->st_tris_in = r->st_tris_out = r->st_chunks = r->st_clipped = r->st_detail_chunks = 0;
}

static inline Batch *cur_batch(Renderer *r) { return r->nbatch ? &r->batches[r->nbatch - 1] : 0; }

static void close_batch(Renderer *r)
{
    Batch *b = cur_batch(r);
    if (b) b->nverts = (u32)(r->cur - b->first) / (b->textured ? 2 : 1);
}

static void new_batch(Renderer *r, u32 prim, int tex, int amode)
{
    close_batch(r);
    if (r->nbatch >= RDR_MAX_BATCHES || r->cur + BATCH_HDR_QW + 6 > r->limit) { r->overflow = 1; return; }
    Batch *b = &r->batches[r->nbatch++];
    b->hdr = r->cur; b->first = r->cur + BATCH_HDR_QW; b->nverts = 0;
    b->prim = (u16)prim; b->tex = (s16)tex; b->amode = (u8)amode; b->textured = (prim & 0x10) != 0;
    r->cur += BATCH_HDR_QW;
}

void rdr_state(Renderer *r, u32 prim, int tex, int amode)
{
    Batch *b = cur_batch(r);
    if (b && b->prim == prim && b->tex == tex && b->amode == amode) return;
    if (b && r->cur == b->first) {            // empty batch: just retarget it
        b->prim = (u16)prim; b->tex = (s16)tex; b->amode = (u8)amode; b->textured = (prim & 0x10) != 0;
        return;
    }
    new_batch(r, prim, tex, amode);
}

void rdr_end(Renderer *r) { close_batch(r); }

u32 rdr_total_verts(const Renderer *r)
{
    u32 n = 0;
    for (int i = 0; i < r->nbatch; i++) n += r->batches[i].nverts;
    return n;
}

static inline int room_for_tri(Renderer *r)
{
    Batch *b = cur_batch(r);
    if (r->overflow || !b) return 0;
    u32 per = b->textured ? 2 : 1;
    if ((u32)(r->cur - b->first) / per + 3 > RDR_BATCH_VERTS) {
        new_batch(r, b->prim, b->tex, b->amode);
        if (r->overflow) return 0;
    }
    if (r->cur + 3 * per > r->limit) { r->overflow = 1; return 0; }
    return 1;
}

// ------------------------------------------------------------------ helpers
static inline u32 clamp255(float v) { int i = (int)v; return (u32)(i < 0 ? 0 : (i > 255 ? 255 : i)); }
static inline u32 pack_rgba(float r, float g, float b, u32 a)
{ return clamp255(r) | (clamp255(g) << 8) | (clamp255(b) << 16) | (a << 24); }

static inline u32 zvalue(const Renderer *r, float invz)
{
    float z = (invz - r->invfar) * r->zscale;
    if (z < 0) z = 0;
    if (z > ZMAX) z = ZMAX;
    return (u32)z;
}

static inline float fog_amount(float d)          // 0 = clear .. ~0.85 = far haze
{
    float f = (d - FOG_NEAR) * (1.0f / (FOG_FAR - FOG_NEAR));
    if (f <= 0) return 0;
    if (f > 1) f = 1;
    return f * (1.6f - 0.75f * f);
}

static inline u16 gsx(float sx) { return (u16)(int)((sx + (float)GS_OFX) * 16.0f + 0.5f); }
static inline u16 gsy(float sy) { return (u16)(int)((sy + (float)GS_OFY) * 16.0f + 0.5f); }

static inline void put_vert(Renderer *r, float sx, float sy, u32 z, u32 rgba)
{
    GsVert *v = (GsVert *)r->cur++;
    v->rgba = rgba; v->q = 0x3F800000u; v->x = gsx(sx); v->y = gsy(sy); v->z = z;
}

static inline void put_tvert(Renderer *r, float sx, float sy, float q, float u, float v, u32 z, u32 fog, u32 rgba)
{
    GsTVert *t = (GsTVert *)r->cur; r->cur += 2;
    t->s = u * q; t->t = v * q; t->rgba = rgba; t->q = q;
    t->x = gsx(sx); t->y = gsy(sy); t->zf = z | (fog << 24); t->pad = 0;
}

// ------------------------------------------------------------------ clipping (near plane + guard band)
typedef struct { float x, y, z, r, g, b, a, u, v, f; } CV;

static int clip_poly(const CV *in, int n, CV *out, float a, float b, float c, float d)   // keep a*x+b*y+c*z+d >= 0
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        const CV *p = &in[i], *q = &in[(i + 1) % n];
        float dp = a * p->x + b * p->y + c * p->z + d, dq = a * q->x + b * q->y + c * q->z + d;
        if (dp >= 0) out[m++] = *p;
        if ((dp >= 0) != (dq >= 0)) {
            float t = dp / (dp - dq);
            CV *o = &out[m++];
            const float *pa = &p->x, *qa = &q->x; float *oa = &o->x;
            for (int k = 0; k < 10; k++) oa[k] = pa[k] + (qa[k] - pa[k]) * t;
        }
    }
    return m;
}

static int clip_all(const Renderer *r, CV *p0, CV *p1)      // returns vertex count, result in p1
{
    const float G = GUARD_PX;
    int n = clip_poly(p0, 3, p1, 0, 0, 1.0f, -NEAR_PLANE); if (n < 3) return 0;
    n = clip_poly(p1, n, p0, r->fx, 0, G, 0); if (n < 3) return 0;     // |fx*x/z| <= G
    n = clip_poly(p0, n, p1, -r->fx, 0, G, 0); if (n < 3) return 0;
    n = clip_poly(p1, n, p0, 0, -r->fy, G, 0); if (n < 3) return 0;
    n = clip_poly(p0, n, p1, 0, r->fy, G, 0); if (n < 3) return 0;
    if (r->mirror) {        // reflection: keep only what lies below the water plane (mirrored y <= 0)
        n = clip_poly(p1, n, p0, -r->right.y, -r->up.y, -r->fwd.y, -r->pos.y); if (n < 3) return 0;
        memcpy(p1, p0, sizeof(CV) * n);
    }
    return n;
}

// ------------------------------------------------------------------ transformed vertex cache
#define TV_MAX 16384
typedef struct { float x, y, z, r, g, b, a, u, v, f; float sx, sy, q; u32 zz, oc, rgba, fog; } TV;
static TV tv[TV_MAX];

static inline void xform(const Renderer *r, TV *t, float wx, float wy, float wz)
{
    float dx = wx - r->pos.x, dy = wy - r->pos.y, dz = wz - r->pos.z;
    t->x = dx * r->right.x + dy * r->right.y + dz * r->right.z;
    t->y = dx * r->up.x + dy * r->up.y + dz * r->up.z;
    t->z = dx * r->fwd.x + dy * r->fwd.y + dz * r->fwd.z;
    t->f = 0;
    if (t->z > NEAR_PLANE) {
        const float G = GUARD_PX;
        float iz = 1.0f / t->z;
        t->q = iz;
        t->sx = r->cx + r->fx * t->x * iz; t->sy = r->cy - r->fy * t->y * iz;
        t->zz = zvalue(r, iz);
        u32 oc = 0;
        if (t->sx < r->cx - G) oc |= 2; else if (t->sx > r->cx + G) oc |= 4;
        if (t->sy < r->cy - G) oc |= 8; else if (t->sy > r->cy + G) oc |= 16;
        t->oc = oc;
    } else t->oc = 1;
}

static inline int backfacing(const TV *a, const TV *b, const TV *c)
{
    float ux = b->x - a->x, uy = b->y - a->y, uz = b->z - a->z;
    float vx = c->x - a->x, vy = c->y - a->y, vz = c->z - a->z;
    float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    return nx * a->x + ny * a->y + nz * a->z <= 0.0f;
}

static void tri_slow(Renderer *r, const TV *a, const TV *b, const TV *c, int textured)
{
    CV p0[12], p1[12];
    memcpy(&p0[0], a, sizeof(CV)); memcpy(&p0[1], b, sizeof(CV)); memcpy(&p0[2], c, sizeof(CV));
    int n = clip_all(r, p0, p1);
    if (!n) return;
    float sx[12], sy[12], q[12]; u32 zz[12], col[12], fg[12];
    for (int i = 0; i < n; i++) {
        float z = p1[i].z < NEAR_PLANE ? NEAR_PLANE : p1[i].z;
        float iz = 1.0f / z;
        q[i] = iz; sx[i] = r->cx + r->fx * p1[i].x * iz; sy[i] = r->cy - r->fy * p1[i].y * iz;
        zz[i] = zvalue(r, iz);
        if (textured) {
            col[i] = pack_rgba(p1[i].r, p1[i].g, p1[i].b, clamp255(p1[i].a));
            fg[i] = clamp255((1.0f - p1[i].f) * 255.0f + 0.5f);
        } else {
            float f = p1[i].f;
            col[i] = pack_rgba(p1[i].r + (FOG_RGB[0] - p1[i].r) * f, p1[i].g + (FOG_RGB[1] - p1[i].g) * f,
                               p1[i].b + (FOG_RGB[2] - p1[i].b) * f, clamp255(p1[i].a));
        }
    }
    for (int i = 1; i + 1 < n; i++) {
        if (!room_for_tri(r)) return;
        int k[3] = { 0, i, i + 1 };
        for (int j = 0; j < 3; j++) {
            int v = k[j];
            if (textured) put_tvert(r, sx[v], sy[v], q[v], p1[v].u, p1[v].v, zz[v], fg[v], col[v]);
            else put_vert(r, sx[v], sy[v], zz[v], col[v]);
        }
        r->st_tris_out++;
    }
    r->st_clipped++;
}

static void emit_tris(Renderer *r, const u16 *idx, u32 ntri, int textured, int twosided)
{
    r->st_tris_in += ntri;
    const int i1 = r->mirror ? 2 : 1, i2 = r->mirror ? 1 : 2;      // mirroring flips the winding
    for (u32 k = 0; k < ntri; k++) {
        const TV *a = &tv[idx[k * 3]], *b = &tv[idx[k * 3 + i1]], *c = &tv[idx[k * 3 + i2]];
        if (a->oc & b->oc & c->oc) continue;
        if (!twosided && backfacing(a, b, c)) continue;
        if ((a->oc | b->oc | c->oc) == 0) {
            if (!room_for_tri(r)) return;
            if (textured) {
                put_tvert(r, a->sx, a->sy, a->q, a->u, a->v, a->zz, a->fog, a->rgba);
                put_tvert(r, b->sx, b->sy, b->q, b->u, b->v, b->zz, b->fog, b->rgba);
                put_tvert(r, c->sx, c->sy, c->q, c->u, c->v, c->zz, c->fog, c->rgba);
            } else {
                put_vert(r, a->sx, a->sy, a->zz, a->rgba);
                put_vert(r, b->sx, b->sy, b->zz, b->rgba);
                put_vert(r, c->sx, c->sy, c->zz, c->rgba);
            }
            r->st_tris_out++;
        } else tri_slow(r, a, b, c, textured);
    }
}

// ------------------------------------------------------------------ untextured meshes (character, shadow)
static void mesh_impl(Renderer *r, const WVert *v, u32 nv, const u16 *idx, u32 ntri, int fog, int twosided);
void rdr_mesh(Renderer *r, const WVert *v, u32 nv, const u16 *idx, u32 ntri, int fog) { mesh_impl(r, v, nv, idx, ntri, fog, 0); }
void rdr_mesh_2s(Renderer *r, const WVert *v, u32 nv, const u16 *idx, u32 ntri, int fog) { mesh_impl(r, v, nv, idx, ntri, fog, 1); }
static void mesh_impl(Renderer *r, const WVert *v, u32 nv, const u16 *idx, u32 ntri, int fog, int twosided)
{
    if (nv > TV_MAX) return;
    for (u32 i = 0; i < nv; i++) {
        TV *t = &tv[i];
        xform(r, t, v[i].x, v[i].y, v[i].z);
        if (!fog) t->f = 0;
        t->r = v[i].r; t->g = v[i].g; t->b = v[i].b; t->a = v[i].a;
        float f = t->f;
        t->rgba = pack_rgba(t->r + (FOG_RGB[0] - t->r) * f, t->g + (FOG_RGB[1] - t->g) * f, t->b + (FOG_RGB[2] - t->b) * f, v[i].a);
    }
    emit_tris(r, idx, ntri, 0, twosided);
}

// ------------------------------------------------------------------ world: per-chunk culling, per-material batches
static inline int state_for(Renderer *r, const SubMesh *sm)
{
    u16 f = sm->flags;
    if (f & SUB_MUL) { rdr_state(r, PRIM_TRI_TEX_A, sm->tex, AMODE_MUL); return 1; }
    if (f & SUB_ADD) { rdr_state(r, PRIM_TRI_TEX_A, sm->tex, AMODE_ADD); return 1; }
    if ((f & SUB_BLEND) && (f & SUB_CUTOUT)) { rdr_state(r, PRIM_TRI_TEX_A, sm->tex, AMODE_BLENDCUT); return 1; }
    if (f & (SUB_BLEND | SUB_WATER)) { rdr_state(r, PRIM_TRI_TEX_A, sm->tex, AMODE_VERTEX); return 1; }
    rdr_state(r, PRIM_TRI_TEX, sm->tex, (f & SUB_CUTOUT) ? AMODE_CUTOUT : AMODE_NONE);
    return 1;
}

void rdr_world(Renderer *r, const World *w, int mirror)
{
    r->mirror = mirror;
    float tx = (r->cx / r->fx) * 1.04f, ty = (r->cy / r->fy) * 1.04f;
    float ix = 1.0f / sqrtf(1 + tx * tx), iy = 1.0f / sqrtf(1 + ty * ty);
    const u32 skip_m = SUB_NOREFLECT | SUB_WATER;
    for (u32 i = 0; i < w->chunk_count; i++) {
        const Chunk *c = &w->chunks[i];
        if (mirror && (c->flags & skip_m) && c->nsub == 1) continue;
        if (mirror) {
            if (c->cy + c->r < 0) continue;                               // entirely under water: nothing to reflect
            // the reflection is only seen where the line of sight to the mirrored chunk crosses the lake:
            // find where the ray from the eye to the mirrored centre meets y = 0 and test the lake's bounds
            float hy = c->cy > 0 ? c->cy : 0;
            float t = r->pos.y / (r->pos.y + hy + 1e-3f);
            float qx = r->pos.x + (c->cx - r->pos.x) * t, qz = r->pos.z + (c->cz - r->pos.z) * t;
            float m = c->r * t + 25.0f;
            if (qx < w->lake_x0 - m || qx > w->lake_x1 + m || qz < w->lake_z0 - m || qz > w->lake_z1 + m) continue;
        }
        float cyw = mirror ? -c->cy : c->cy;
        float dx = c->cx - r->pos.x, dy = cyw - r->pos.y, dz = c->cz - r->pos.z;
        float vx = dx * r->right.x + dy * r->right.y + dz * r->right.z;
        float vy = dx * r->up.x + dy * r->up.y + dz * r->up.z;
        float vz = dx * r->fwd.x + dy * r->fwd.y + dz * r->fwd.z;
        float rad = c->r;
        if (mirror && (c->flags & CH_NEAR_LOD)) continue;               // reflections use the distant tree LOD
        if (c->max_dist > 0 || (c->min_dist > 0 && !(mirror && (c->flags & CH_FAR_LOD)))) {   // distance-limited detail / LOD chunk
            float d2 = dx * dx + dz * dz;
            if (c->max_dist > 0 && d2 > c->max_dist * c->max_dist) continue;
            if (c->min_dist > 0 && d2 < c->min_dist * c->min_dist) continue;
        }
        if (vz + rad < NEAR_PLANE || vz - rad > FAR_PLANE) continue;
        if ((vx + tx * vz) * ix < -rad) continue;
        if ((-vx + tx * vz) * ix < -rad) continue;
        if ((vy + ty * vz) * iy < -rad) continue;
        if ((-vy + ty * vz) * iy < -rad) continue;
        if (c->nv > TV_MAX) continue;
#ifdef HOST_STATS
        { extern u32 host_skip_mask; if (host_skip_mask & (1u << (c->pad & 15))) continue; }
#endif
        r->st_chunks++;
        if (c->max_dist > 0) r->st_detail_chunks++;
#ifdef HOST_STATS
        extern u32 host_cls_in[16], host_cls_out[16]; u32 o0 = r->st_tris_out, i0 = r->st_tris_in;
#endif
        const TVert *v = w->verts + c->vbase;
        const float ps = c->ps, us = c->us, ysg = mirror ? -1.0f : 1.0f;
        const int water = (c->flags & SUB_WATER) != 0, scroll = (c->flags & SUB_SCROLL) != 0;
        float su = 0, sv = 0;
        if (scroll) {
            if (water) { su = r->time * 0.011f; sv = r->time * 0.007f; }
            else if (c->flags & SUB_NOFOG) { su = r->time * 0.0016f; sv = r->time * 0.0007f; }   // clouds
            else { su = r->time * 0.0040f; sv = r->time * 0.0013f; }                            // mist
        }
        for (u32 k = 0; k < c->nv; k++) {
            TV *t = &tv[k];
            float wx = c->cx + v[k].x * ps, wy = (c->cy + v[k].y * ps) * ysg, wz = c->cz + v[k].z * ps;
            xform(r, t, wx, wy, wz);
            if (mirror && wy > 0.01f) t->oc |= 32;
            t->u = v[k].u * us + su; t->v = v[k].v * us + sv;
            t->r = v[k].r; t->g = v[k].g; t->b = v[k].b; t->a = v[k].a;
            if (water) {          // Schlick Fresnel for water (n = 1.33): 2% head-on, ~100% at grazing angles
                float ex = wx - r->pos.x, ey = wy - r->pos.y, ez = wz - r->pos.z;
                float cs = fabsf(ey) / sqrtf(ex * ex + ey * ey + ez * ez + 1e-6f);
                float m = 1 - cs, m2 = m * m, refl = 0.02f + 0.98f * m2 * m2 * m;
                t->a = (1.0f - refl) * 128.0f * r->water_alpha_scale;
            }
            t->rgba = (u32)v[k].r | ((u32)v[k].g << 8) | ((u32)v[k].b << 16) | ((u32)clamp255(t->a) << 24);
            t->fog = 255;
        }
        const u16 *idx = w->idx + c->ibase;
        for (u32 s = 0; s < c->nsub; s++) {
            const SubMesh *sm = &w->subs[c->sbase + s];
            if (mirror && (sm->flags & skip_m)) continue;
            state_for(r, sm);
            emit_tris(r, idx + sm->ibase, sm->ntri, 1, (sm->flags & SUB_TWOSIDED) != 0);
            if (r->overflow) return;
        }
#ifdef HOST_STATS
        host_cls_in[c->pad & 15] += r->st_tris_in - i0; host_cls_out[c->pad & 15] += r->st_tris_out - o0;
#endif
    }
    r->mirror = 0;
}

void rdr_tmesh(Renderer *r, const WVert *v, const float *uv, u32 nv, const u16 *idx, u32 ntri)
{
    if (nv > TV_MAX) return;
    for (u32 i = 0; i < nv; i++) {
        TV *t = &tv[i];
        xform(r, t, v[i].x, v[i].y, v[i].z);
        t->r = v[i].r; t->g = v[i].g; t->b = v[i].b; t->a = v[i].a; t->u = uv[i * 2]; t->v = uv[i * 2 + 1];
        t->rgba = (u32)v[i].r | ((u32)v[i].g << 8) | ((u32)v[i].b << 16) | ((u32)v[i].a << 24);
        t->fog = 255;
    }
    emit_tris(r, idx, ntri, 1, 1);
}

void rdr_screen_quad(Renderer *r, float x0, float y0, float x1, float y1, u32 rgba)
{
    const u32 zt = (u32)ZMAX;
    if (!room_for_tri(r)) return;
    put_tvert(r, x0, y0, 1.0f, 0, 0, zt, 255, rgba); put_tvert(r, x1, y0, 1.0f, 1, 0, zt, 255, rgba); put_tvert(r, x1, y1, 1.0f, 1, 1, zt, 255, rgba);
    if (!room_for_tri(r)) return;
    put_tvert(r, x0, y0, 1.0f, 0, 0, zt, 255, rgba); put_tvert(r, x1, y1, 1.0f, 1, 1, zt, 255, rgba); put_tvert(r, x0, y1, 1.0f, 0, 1, zt, 255, rgba);
}

void rdr_zclear(Renderer *r)
{
    rdr_state(r, PRIM_TRI_GOURAUD_A, -1, AMODE_ZCLEAR);
    if (!room_for_tri(r)) return;
    put_vert(r, 0, 0, 0, 0); put_vert(r, SCREEN_W, 0, 0, 0); put_vert(r, SCREEN_W, SCREEN_H, 0, 0);
    if (!room_for_tri(r)) return;
    put_vert(r, 0, 0, 0, 0); put_vert(r, SCREEN_W, SCREEN_H, 0, 0); put_vert(r, 0, SCREEN_H, 0, 0);
}

// ------------------------------------------------------------------ sky gradient
static void lerp3(float *o, const float *a, const float *b, float t)
{ o[0] = a[0] + (b[0] - a[0]) * t; o[1] = a[1] + (b[1] - a[1]) * t; o[2] = a[2] + (b[2] - a[2]) * t; }

static void sky_color(float y, float yh, float fy, float *out)
{
    static const float top[3] = { 46, 96, 192 }, mid[3] = { 104, 154, 224 };
    float s = (yh - y) / fy;
    if (s <= 0) { memcpy(out, FOG_RGB, 12); return; }
    if (s < 0.55f) { lerp3(out, FOG_RGB, mid, s / 0.55f); return; }
    if (s < 1.9f) { lerp3(out, mid, top, (s - 0.55f) / 1.35f); return; }
    memcpy(out, top, 12);
}

void rdr_sky(Renderer *r)
{
    rdr_state(r, PRIM_TRI_GOURAUD, -1, AMODE_NONE);
    float f = r->fwd.y; if (f > 0.99f) f = 0.99f; if (f < -0.99f) f = -0.99f;
    float yh = r->cy + r->fy * (f / sqrtf(1.0f - f * f));
    float by[5]; int nb = 0;
    by[nb++] = 0.0f;
    float cand[3] = { yh - r->fy * 1.9f, yh - r->fy * 0.55f, yh };
    for (int i = 0; i < 3; i++) if (cand[i] > 1.0f && cand[i] < SCREEN_H - 1.0f) by[nb++] = cand[i];
    by[nb++] = (float)SCREEN_H;
    for (int i = 0; i + 1 < nb; i++) {
        float ca[3], cb[3];
        sky_color(by[i], yh, r->fy, ca); sky_color(by[i + 1], yh, r->fy, cb);
        u32 c0 = pack_rgba(ca[0], ca[1], ca[2], 0x80), c1 = pack_rgba(cb[0], cb[1], cb[2], 0x80);
        float xa = 0, xb = (float)SCREEN_W;
        if (!room_for_tri(r)) return;
        put_vert(r, xa, by[i], 0, c0); put_vert(r, xb, by[i], 0, c0); put_vert(r, xb, by[i + 1], 0, c1);
        if (!room_for_tri(r)) return;
        put_vert(r, xa, by[i], 0, c0); put_vert(r, xb, by[i + 1], 0, c1); put_vert(r, xa, by[i + 1], 0, c1);
    }
}

// ------------------------------------------------------------------ vignette: black, alpha-blended 4x4 grid
void rdr_vignette(Renderer *r, float strength)
{
    rdr_state(r, PRIM_TRI_GOURAUD_A, -1, AMODE_VERTEX);
    const u32 zt = (u32)ZMAX;
    float xs[4] = { 0, SCREEN_W * 0.25f, SCREEN_W * 0.75f, (float)SCREEN_W }, ys[4] = { 0, SCREEN_H * 0.25f, SCREEN_H * 0.75f, (float)SCREEN_H };
    for (int j = 0; j < 3; j++) for (int i = 0; i < 3; i++) {
        float xv[4] = { xs[i], xs[i + 1], xs[i + 1], xs[i] }, yv[4] = { ys[j], ys[j], ys[j + 1], ys[j + 1] };
        u32 c[4];
        for (int k = 0; k < 4; k++) {
            float dx = (xv[k] / SCREEN_W - 0.5f) * 2, dy = (yv[k] / SCREEN_H - 0.5f) * 2;
            float d = (dx * dx + dy * dy) * 0.5f;                       // 0 centre, 1 corners
            c[k] = (u32)(d * d * strength * 128.0f) << 24;               // black with alpha
        }
        if (!room_for_tri(r)) return;
        put_vert(r, xv[0], yv[0], zt, c[0]); put_vert(r, xv[1], yv[1], zt, c[1]); put_vert(r, xv[2], yv[2], zt, c[2]);
        if (!room_for_tri(r)) return;
        put_vert(r, xv[0], yv[0], zt, c[0]); put_vert(r, xv[2], yv[2], zt, c[2]); put_vert(r, xv[3], yv[3], zt, c[3]);
    }
}

// ------------------------------------------------------------------ HUD (screen-space rectangles, always on top)
void rdr_rect(Renderer *r, float x0, float y0, float x1, float y1, u32 rgba)
{
    const u32 zt = (u32)ZMAX;
    if (!room_for_tri(r)) return;
    put_vert(r, x0, y0, zt, rgba); put_vert(r, x1, y0, zt, rgba); put_vert(r, x1, y1, zt, rgba);
    if (!room_for_tri(r)) return;
    put_vert(r, x0, y0, zt, rgba); put_vert(r, x1, y1, zt, rgba); put_vert(r, x0, y1, zt, rgba);
}

static const u8 SEG[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };   // 7-segment a..g

static void digit(Renderer *r, float x, float y, float s, int d, u32 rgba)
{
    float w = 6 * s, h = 10 * s, t = 1.4f * s;
    u8 m = SEG[d];
    if (m & 0x01) rdr_rect(r, x, y, x + w, y + t, rgba);
    if (m & 0x02) rdr_rect(r, x + w - t, y, x + w, y + h * 0.5f, rgba);
    if (m & 0x04) rdr_rect(r, x + w - t, y + h * 0.5f, x + w, y + h, rgba);
    if (m & 0x08) rdr_rect(r, x, y + h - t, x + w, y + h, rgba);
    if (m & 0x10) rdr_rect(r, x, y + h * 0.5f, x + t, y + h, rgba);
    if (m & 0x20) rdr_rect(r, x, y, x + t, y + h * 0.5f, rgba);
    if (m & 0x40) rdr_rect(r, x, y + (h - t) * 0.5f, x + w, y + (h + t) * 0.5f, rgba);
}

void rdr_number(Renderer *r, float x, float y, float s, u32 value, int min_digits, u32 rgba)
{
    char buf[12]; int n = 0;
    do { buf[n++] = (char)(value % 10); value /= 10; } while (value && n < 10);
    while (n < min_digits) buf[n++] = 0;
    for (int i = n - 1; i >= 0; i--, x += 8 * s) digit(r, x, y, s, buf[i], rgba);
}
