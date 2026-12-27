// Walkable shore camera and the sun glitter on the water.
#include "lake.h"
#include "config.h"
#include <math.h>
#include <string.h>

static inline u32 hash32(u32 x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; }
static inline float hf01(u32 x) { return (hash32(x) & 0xFFFFFF) / 16777216.0f; }

void lake_init(Lake *l, const World *w, int tex_sparkle, int tex_glow)
{
    memset(l, 0, sizeof(*l));
    l->w = w; l->tex_sparkle = tex_sparkle; l->tex_glow = tex_glow; l->sun_vis = 1;
    l->pos = w->spawn;
    // face the low sun across the water, slightly off-axis so the jetty leads the eye
    l->yaw = atan2f(w->sun.x, w->sun.z) + 0.05f; l->pitch = 0.02f;
    l->eye = world_ground(w, l->pos.x, l->pos.z) + EYE_HEIGHT;
}

void lake_update(Lake *l, const Input *in, float dt)
{
    const World *w = l->w;
    l->time += dt;
    l->yaw -= in->rx * 1.7f * dt;
    l->pitch += in->ry * 1.2f * dt;
    if (l->pitch > 1.0f) l->pitch = 1.0f;
    if (l->pitch < -1.0f) l->pitch = -1.0f;
    float sy = sinf(l->yaw), cy = cosf(l->yaw);
    Vec3 fwd = v3(sy, 0, cy), right = v3(-cy, 0, sy);
    float target = in->run ? 5.0f : 1.6f;
    float mag = sqrtf(in->lx * in->lx + in->ly * in->ly); if (mag > 1) mag = 1;
    l->speed += (mag * target - l->speed) * (1.0f - expf(-6.0f * dt));
    if (mag > 0.01f) {
        Vec3 d = v3add(v3scale(right, in->lx), v3scale(fwd, in->ly));
        float len = sqrtf(d.x * d.x + d.z * d.z);
        float nx = l->pos.x + d.x / len * l->speed * dt, nz = l->pos.z + d.z / len * l->speed * dt;
        // stay on dry land (or the jetty) inside the walkable shore
        if (world_ground(w, nx, nz) > -0.25f && nx > -96 && nx < 96 && nz > -196 && nz < -60) { l->pos.x = nx; l->pos.z = nz; }
    }
    world_collide(w, &l->pos.x, &l->pos.z, 0.35f);
    float g = world_ground(w, l->pos.x, l->pos.z) + EYE_HEIGHT;
    l->eye += (g - l->eye) * (1.0f - expf(-10.0f * dt));
    l->bob += l->speed * dt * 5.5f;
    float bob = sinf(l->bob) * 0.02f * (l->speed > 2 ? 1.0f : l->speed / 2);
    l->cam.pos = v3(l->pos.x, l->eye + bob, l->pos.z);
    l->cam.yaw = l->yaw; l->cam.pitch = l->pitch;
}

// Sun glitter: sparkles scattered on the water along the sun's reflection path; each lives on a jittered grid cell
// whose slope "facet" catches the sun for a moment (hashed by cell and time).
void lake_draw_glints(Lake *l, Renderer *rd, int mirror)
{
    if (mirror) return;
    const World *w = l->w;
    Vec3 cam = rd->pos;
    float shx = w->sun.x, shz = w->sun.z, hl = sqrtf(shx * shx + shz * shz); shx /= hl; shz /= hl;
    float px = -shz, pz = shx;
    int n = 0;
    float t = l->time;
    for (int i = 0; i < 64 && n < GLINT_MAX; i++) {
        float along = 6.0f * powf(1.075f, (float)i);                 // denser near the viewer, sparse far out
        if (along > 600) break;
        float width = 0.5f + along * 0.10f;
        int lanes = 5;
        for (int k = 0; k < lanes && n < GLINT_MAX; k++) {
            u32 cell = (u32)(i * 131 + k * 7);
            float slot = floorf(t * (2.5f + hf01(cell * 3 + 1) * 2.0f) + hf01(cell));
            u32 hs = hash32(cell * 9781u + (u32)slot * 6271u);
            float a = (hf01(hs) - 0.5f) * 2.0f, b = hf01(hs + 1) - 0.5f;
            float x = cam.x + shx * (along + b * along * 0.08f) + px * a * width;
            float z = cam.z + shz * (along + b * along * 0.08f) + pz * a * width;
            if (world_height(w, x, z) > -0.15f) continue;            // only over open water
            float ph = t * (2.5f + hf01(cell * 3 + 1) * 2.0f) + hf01(cell) - slot;   // 0..1 within its life
            float life = sinf(ph * 3.14159f);
            float edge = 1.0f - fabsf(a); edge = edge * edge;
            float al = 128.0f * life * edge * (0.35f + 0.65f * hf01(hs + 2));
            if (al < 6) continue;
            float s = 0.05f + along * 0.0045f;                        // roughly constant screen size
            Vec3 R = rd->right, U = v3(0, 1, 0);
            Vec3 p = v3(x, 0.02f, z);
            Vec3 c[4] = { v3sub(v3sub(p, v3scale(R, s * 1.8f)), v3scale(U, s)), v3sub(v3add(p, v3scale(R, s * 1.8f)), v3scale(U, s)),
                          v3add(v3add(p, v3scale(R, s * 1.8f)), v3scale(U, s)), v3add(v3sub(p, v3scale(R, s * 1.8f)), v3scale(U, s)) };
            static const float uv[8] = { 0, 1, 1, 1, 1, 0, 0, 0 };
            for (int q = 0; q < 4; q++) {
                WVert *gv = &l->gv[n * 4 + q];
                gv->x = c[q].x; gv->y = c[q].y; gv->z = c[q].z; gv->r = 255; gv->g = 214; gv->b = 160; gv->a = (u8)al;
                l->guv[n * 8 + q * 2] = uv[q * 2]; l->guv[n * 8 + q * 2 + 1] = uv[q * 2 + 1];
            }
            u16 *gi = &l->gi[n * 6];
            gi[0] = n * 4; gi[1] = n * 4 + 1; gi[2] = n * 4 + 2; gi[3] = n * 4; gi[4] = n * 4 + 2; gi[5] = n * 4 + 3;
            n++;
        }
    }
    if (!n) return;
    rdr_state(rd, PRIM_TRI_TEX_A, l->tex_sparkle, AMODE_ADD);
    rdr_tmesh(rd, l->gv, l->guv, n * 4, l->gi, n * 2);
}

// Fraction of the sun disc visible from the eye: nearby trees (collision circles scaled to their crowns) and the
// shore terrain can hide it; the mountains never do (the sun sits above the notch in the ridges).
static float sun_visibility(const World *w, Vec3 eye)
{
    float hx = w->sun.x, hz = w->sun.z, hl = sqrtf(hx * hx + hz * hz); hx /= hl; hz /= hl;
    float slope = w->sun.y / hl, vis = 1.0f;
    for (u32 i = 0; i < w->circ_count; i++) {
        const CircCol *c = &w->circs[i];
        float dx = c->x - eye.x, dz = c->z - eye.z;
        float t = dx * hx + dz * hz;
        if (t < 0.5f || t > 160.0f) continue;
        float s = c->r / 0.45f;                                   // tree scale (trunk collider = 0.45 * scale)
        float top = world_height(w, c->x, c->z) + 12.0f * s;
        float ray_y = eye.y + t * slope;
        if (ray_y > top) continue;
        float crown = 2.3f * s * (1.0f - (ray_y - (top - 12.0f * s)) / (12.0f * s)) + 0.3f;   // cone narrows upwards
        float lat = fabsf(dx * hz - dz * hx);
        float k = (lat - crown * 0.6f) / (crown * 0.6f);         // soft edge; needles let some light through
        if (k < 0) k = 0;
        if (k > 1) k = 1;
        vis *= 0.12f + 0.88f * k;
    }
    for (float t = 4; t < 120; t += 4) {
        float x = eye.x + hx * t, z = eye.z + hz * t;
        if (world_ground(w, x, z) > eye.y + t * slope) return 0;
    }
    return vis;
}

void lake_draw_sun_fx(Lake *l, Renderer *rd)
{
    Vec3 s = l->w->sun;
    float x = v3dot(s, rd->right), y = v3dot(s, rd->up), z = v3dot(s, rd->fwd);
    float target = sun_visibility(l->w, rd->pos);
    l->sun_vis += (target - l->sun_vis) * 0.25f;
    if (z < 0.2f || l->sun_vis < 0.02f) return;
    float sx = rd->cx + rd->fx * x / z, sy = rd->cy - rd->fy * y / z;
    float ex = (sx - rd->cx) / rd->cx, ey = (sy - rd->cy) / rd->cy;
    float onscreen = 1.0f - (ex * ex + ey * ey) * 0.35f;
    if (onscreen <= 0) return;
    float k = l->sun_vis * onscreen;
    rdr_state(rd, PRIM_TRI_TEX_A, l->tex_glow, AMODE_ADD);
    // veiling glare: light scattered in the lens blooms over the silhouettes around the sun
    float R = 300.0f;
    u32 a = (u32)(46.0f * k);
    rdr_screen_quad(rd, sx - R, sy - R * 0.9f, sx + R, sy + R * 0.9f, 0x0060A0E0u | (a << 24));
    R = 90.0f; a = (u32)(70.0f * k);
    rdr_screen_quad(rd, sx - R, sy - R, sx + R, sy + R, 0x0080B0F0u | (a << 24));
    // lens ghosts along the line through the image centre
    static const float gt[5] = { 0.42f, 0.78f, 1.15f, 1.55f, -0.28f }, gs[5] = { 16, 34, 22, 58, 12 };
    static const u32 gc[5] = { 0x0040A0F0u, 0x00F0C060u, 0x00D08070u, 0x0090C0A0u, 0x0060D0F0u };
    for (int i = 0; i < 5; i++) {
        float gx = sx + (rd->cx - sx) * (1 + gt[i]), gy = sy + (rd->cy - sy) * (1 + gt[i]);
        float r = gs[i] * 1.6f; u32 ga = (u32)(16.0f * k);
        rdr_screen_quad(rd, gx - r, gy - r, gx + r, gy + r, gc[i] | (ga << 24));
    }
}
