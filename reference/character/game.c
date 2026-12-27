#include "game.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI_F 3.14159265f

void game_init(Game *g, const World *w)
{
    memset(g, 0, sizeof(*g));
    g->w = w;
    g->pos = w->spawn;
    g->facing = 0.0f;                         // +z, towards the plaza
    g->cam_yaw = 0.0f; g->cam_pitch = -0.30f; g->cam_dist = 5.2f; g->cam_dist_cur = 5.2f;
    chr_build(&g->chr);
}

static float angle_diff(float a, float b)
{
    float d = fmodf(a - b + PI_F, 2 * PI_F); if (d < 0) d += 2 * PI_F; return d - PI_F;
}

void game_update(Game *g, const Input *in, float dt)
{
    const World *w = g->w;
    // ---- camera orbit
    g->cam_yaw -= in->rx * 2.4f * dt;
    g->cam_pitch += in->ry * 1.3f * dt;
    if (g->cam_pitch > 0.40f) g->cam_pitch = 0.40f;
    if (g->cam_pitch < -1.15f) g->cam_pitch = -1.15f;
    // ---- movement relative to the camera
    float sy = sinf(g->cam_yaw), cy = cosf(g->cam_yaw);
    Vec3 fwd = v3(sy, 0, cy), right = v3(-cy, 0, sy);   // matches the renderer's screen-right
    float mx = in->lx, mz = in->ly, mag = sqrtf(mx * mx + mz * mz);
    if (mag > 1.0f) { mx /= mag; mz /= mag; mag = 1.0f; }
    Vec3 dir = v3add(v3scale(right, mx), v3scale(fwd, mz));
    float target = mag * (in->run ? 5.4f : 2.3f);
    float acc = (target > g->speed ? 14.0f : 18.0f) * dt;
    if (g->speed < target) { g->speed += acc; if (g->speed > target) g->speed = target; }
    else { g->speed -= acc; if (g->speed < target) g->speed = target; }
    if (mag > 0.05f) {
        float want = atan2f(dir.x, dir.z);
        float d = angle_diff(want, g->facing), step = 11.0f * dt;
        g->facing += (d > step ? step : (d < -step ? -step : d));
    }
    if (g->speed > 0.001f) {   // keep sliding along the facing while decelerating
        g->pos.x += sinf(g->facing) * g->speed * dt;
        g->pos.z += cosf(g->facing) * g->speed * dt;
    }
    float r2 = g->pos.x * g->pos.x + g->pos.z * g->pos.z, lim = 170.0f;
    if (r2 > lim * lim) { float k = lim / sqrtf(r2); g->pos.x *= k; g->pos.z *= k; }
    world_collide(w, &g->pos.x, &g->pos.z, 0.38f);
    float gy = world_height(w, g->pos.x, g->pos.z);
    g->pos.y += (gy - g->pos.y) * (1.0f - expf(-30.0f * dt));
    g->anim += g->speed * dt * (g->speed > 3.5f ? 2.6f : 3.4f);
    g->idle += dt;
    // ---- camera placement with simple occlusion handling
    Vec3 tgt = v3(g->pos.x, g->pos.y + 1.55f, g->pos.z);
    float cp = cosf(g->cam_pitch), sp = sinf(g->cam_pitch);
    Vec3 cf = v3(sy * cp, sp, cy * cp);
    float dist = g->cam_dist;
    for (float d = 0.6f; d <= g->cam_dist; d += 0.4f) {
        Vec3 p = v3sub(tgt, v3scale(cf, d));
        if (p.y < world_height(w, p.x, p.z) + 0.45f || (p.y < g->pos.y + 14.0f && world_blocked(w, p.x, p.z, 0.25f))) {
            dist = d - 0.5f; break;
        }
    }
    if (dist < 0.8f) dist = 0.8f;
    g->cam_dist_cur += (dist - g->cam_dist_cur) * (1.0f - expf((dist < g->cam_dist_cur ? -25.0f : -4.0f) * dt));
    Vec3 cpos = v3sub(tgt, v3scale(cf, g->cam_dist_cur));
    float minh = world_height(w, cpos.x, cpos.z) + 0.5f;
    if (cpos.y < minh) cpos.y = minh;
    g->cam.pos = cpos; g->cam.yaw = g->cam_yaw;
    Vec3 to = v3sub(tgt, cpos);
    float hl = sqrtf(to.x * to.x + to.z * to.z);
    g->cam.pitch = hl > 0.3f ? atan2f(to.y, hl) : g->cam_pitch;
}

// ------------------------------------------------------------------ character (see character.c)
static void build_character(Game *g)
{
    CharPose p;
    p.phase = g->anim; p.speed = g->speed; p.idle = g->idle; p.facing = g->facing; p.pos = g->pos;
    p.lit = world_shade(g->w, g->pos.x, g->pos.z);
    chr_skin(&g->chr, &p, g->w->sun, g->cv);
    g->cnv = g->chr.nv;
}

// ------------------------------------------------------------------ dynamic shadow: the posed character's vertices
// projected along the sun onto the terrain, convex hull, drawn as a blended fan.
typedef struct { float x, z; } P2;
static float cross2(P2 o, P2 a, P2 b) { return (a.x - o.x) * (b.z - o.z) - (a.z - o.z) * (b.x - o.x); }
static int cmp_p2(const void *a, const void *b)
{
    const P2 *p = (const P2 *)a, *q = (const P2 *)b;
    if (p->x != q->x) return p->x < q->x ? -1 : 1;
    return p->z < q->z ? -1 : (p->z > q->z);
}

static void build_shadow(Game *g)
{
    const World *w = g->w;
    g->snv = g->sni = 0;
    float lit = world_shade(w, g->pos.x, g->pos.z);
    Vec3 L = w->sun;
    if (lit < 0.3f || g->cnv < 4 || L.y < 0.15f) return;      // already inside a baked shadow
    float gy = world_height(w, g->pos.x, g->pos.z);
    static P2 pts[CHR_MAX_VERTS], hull[2 * CHR_MAX_VERTS];
    int n = 0;
    for (int i = 0; i < g->cnv; i++) {
        float t = (g->cv[i].y - gy) / L.y; if (t < 0) t = 0;
        pts[n].x = g->cv[i].x - L.x * t; pts[n].z = g->cv[i].z - L.z * t; n++;
    }
    qsort(pts, n, sizeof(P2), cmp_p2);
    int k = 0;   // Andrew's monotone chain
    for (int i = 0; i < n; i++) { while (k >= 2 && cross2(hull[k - 2], hull[k - 1], pts[i]) <= 0) k--; hull[k++] = pts[i]; }
    for (int i = n - 2, t = k + 1; i >= 0; i--) { while (k >= t && cross2(hull[k - 2], hull[k - 1], pts[i]) <= 0) k--; hull[k++] = pts[i]; }
    k--;
    if (k < 3) return;
    if (k > 46) k = 46;
    float cx = 0, cz = 0;
    for (int i = 0; i < k; i++) { cx += hull[i].x; cz += hull[i].z; }
    cx /= k; cz /= k;
    const u8 sr = 6, sg = 12, sb = 34;            // cool blue-black, blended at SHADOW_ALPHA
    WVert *v = g->sv;
    v[0].x = cx; v[0].z = cz; v[0].y = world_height(w, cx, cz) + 0.05f;
    for (int i = 0; i < k; i++) {
        v[i + 1].x = hull[i].x; v[i + 1].z = hull[i].z; v[i + 1].y = world_height(w, hull[i].x, hull[i].z) + 0.05f;
    }
    int vc = k + 1;
    for (int i = 0; i < vc; i++) { v[i].r = sr; v[i].g = sg; v[i].b = sb; v[i].a = 0x80; }
    int ic = 0;
    for (int i = 1; i <= k; i++) {
        int j = i == k ? 1 : i + 1;
        u16 i0 = 0, i1 = (u16)i, i2 = (u16)j;
        // face up (+y): cross((b-a),(c-a)).y < 0 means wrong winding for the renderer's convention
        float ex = v[i1].x - v[0].x, ez = v[i1].z - v[0].z, fx = v[i2].x - v[0].x, fz = v[i2].z - v[0].z;
        if (ez * fx - ex * fz < 0) { u16 t = i1; i1 = i2; i2 = t; }
        g->si[ic++] = i0; g->si[ic++] = i1; g->si[ic++] = i2;
    }
    g->snv = vc; g->sni = ic;
}

void game_build_meshes(Game *g) { build_character(g); build_shadow(g); }
void game_draw_character(Game *g, Renderer *r)
{
    rdr_state(r, PRIM_TRI_GOURAUD, -1, AMODE_NONE);
    rdr_mesh(r, g->cv, g->cnv, g->chr.idx, g->chr.ntri, 1);
}
void game_draw_shadow(Game *g, Renderer *r)
{
    if (!g->sni) return;
    rdr_state(r, PRIM_TRI_GOURAUD_A, -1, AMODE_FIXED);
    rdr_mesh(r, g->sv, g->snv, g->si, g->sni / 3, 0);
}
