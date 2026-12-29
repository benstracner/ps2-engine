// Test level for the character: flat ground, hills to the west, a ramp up to a platform, a low step, and a room of
// 7 x 5.5 x 3.1 m with a door, a table and a cabinet. Implements level_api.h. Used by test.c and ee_test.
#include "stub_level.h"
#include <math.h>
#ifdef _EE
#define MARCH 0.25f
#else
#define MARCH 0.06f                                           // finer on the host: the walk must not find gaps at the ramp's edges
#endif
struct Level { int unused; };
static const Level LV;
const Level *stub_level(void) { return &LV; }

const float STUB_BOX[STUB_NBOX][6] = {      // x0 y0 z0 x1 y1 z1
    { -3.7f, 0, -9.2f, -3.5f, 3.3f, -3.3f }, { 3.5f, 0, -9.2f, 3.7f, 3.3f, -3.3f }, { -3.7f, 0, -9.2f, 3.7f, 3.3f, -9.0f },     // west, east, back wall
    { -3.7f, 0, -3.5f, -0.5f, 3.3f, -3.3f }, { 0.5f, 0, -3.5f, 3.7f, 3.3f, -3.3f }, { -0.5f, 2.1f, -3.5f, 0.5f, 3.3f, -3.3f }, // front wall with a door
    { -3.7f, 3.1f, -9.2f, 3.7f, 3.3f, -3.3f },                                                                              // ceiling
    { 1.0f, 0, -7.2f, 2.5f, 0.76f, -6.3f }, { -3.5f, 0, -7.6f, -3.0f, 2.0f, -6.0f },                                          // table, cabinet
    { 6, 0, 10, 9, 1.5f, 14 }, { -9, 0, 4, -6, 0.2f, 8 },                                                                    // platform, low step
};
#define RX0 6.0f
#define RX1 9.0f
#define RZ0 4.0f
#define RZ1 10.0f
static float hill(float x) { float t = -14.0f - x; return t <= 0 ? 0 : t; }
float stub_terrain(float x, float z)
{ float t = hill(x); if (t > 16) t = 16; return 0.16f * t + (t > 0 ? 0.25f * (t < 3 ? t / 3 : 1) * (sinf(x * 0.7f) * cosf(z * 0.6f)) : 0); }
float stub_floor(float x, float z, float lim)               // highest walkable surface below lim, or the terrain
{
    float g = stub_terrain(x, z);
    if (x >= RX0 && x <= RX1 && z >= RZ0 && z <= RZ1) { float y = 1.5f * (z - RZ0) / (RZ1 - RZ0); if (y <= lim && y > g) g = y; }
    for (int i = 7; i < STUB_NBOX; i++) { const float *b = STUB_BOX[i]; if (x >= b[0] && x <= b[3] && z >= b[2] && z <= b[5] && b[4] <= lim && b[4] > g) g = b[4]; }
    return g;
}
Prop stub_prop[4]; int stub_nprop;
int level_props(const Level *l, const Prop **out) { *out = stub_prop; return stub_nprop; }
Vec3 level_spawn(const Level *l, float *yaw) { *yaw = 0; return v3(0, 0, 0); }
int level_zone(const Level *l, Vec3 p) { return p.x > -3.6f && p.x < 3.6f && p.z > -9.1f && p.z < -3.4f && p.y < 3.2f ? ZONE_IN : ZONE_OUT; }
float level_ground(const Level *l, float x, float z, float feet, float step) { return stub_floor(x, z, feet + step); }
void level_collide(const Level *l, Vec3 *f, float r, float h)
{
    // the part of the ramp that is too high to step on is solid: nobody walks in under it from the side
    const float ramp[6] = { RX0, 0, RZ0 + (f->y + 0.42f) * (RZ1 - RZ0) / 1.5f, RX1, 1.5f, RZ1 };
    for (int it = 0; it < 3; it++)
        for (int i = 0; i <= STUB_NBOX; i++) {
            const float *b = i < STUB_NBOX ? STUB_BOX[i] : ramp; if (b[2] >= b[5]) continue;
            if (b[4] <= f->y + 0.42f || b[1] >= f->y + h) continue;
            float cx = f->x < b[0] ? b[0] : (f->x > b[3] ? b[3] : f->x), cz = f->z < b[2] ? b[2] : (f->z > b[5] ? b[5] : f->z), dx = f->x - cx, dz = f->z - cz, d2 = dx * dx + dz * dz;
            if (d2 >= r * r) continue;
            if (d2 > 1e-8f) { float k = r / sqrtf(d2); f->x = cx + dx * k; f->z = cz + dz * k; continue; }
            float a = f->x - b[0] + r, c = b[3] + r - f->x, e = f->z - b[2] + r, g = b[5] + r - f->z;          // centre inside: nearest side
            if (a <= c && a <= e && a <= g) f->x -= a; else if (c <= e && c <= g) f->x += c; else if (e <= g) f->z -= e; else f->z += g;
        }
    if (f->x < -30) f->x = -30;
    if (f->x > 30) f->x = 30;
    if (f->z < -30) f->z = -30;
    if (f->z > 30) f->z = 30;
}
float level_raycast(const Level *l, Vec3 o, Vec3 d, float maxt, float r)
{
    float best = maxt; const float O[3] = { o.x, o.y, o.z }, D[3] = { d.x, d.y, d.z };
    for (int i = 0; i < STUB_NBOX; i++) {
        const float *b = STUB_BOX[i]; float t0 = 0, t1 = best; int hit = 1;
        for (int k = 0; k < 3 && hit; k++) {
            float lo = b[k] - r - O[k], hi = b[k + 3] + r - O[k];
            if (fabsf(D[k]) < 1e-7f) { if (lo > 0 || hi < 0) hit = 0; continue; }
            float q = 1.0f / D[k], a = lo * q, c = hi * q; if (a > c) { float t = a; a = c; c = t; }
            if (a > t0) t0 = a;
            if (c < t1) t1 = c;
            if (t0 > t1) hit = 0;
        }
        if (hit) best = t0;
    }
    // ground, terrain and ramp: march, then bisect
    float a = 0; for (float t = 0; ; t += MARCH) {
        if (t > best) t = best;
        Vec3 p = v3add(o, v3scale(d, t));
        if (p.y - r < stub_floor(p.x, p.z, o.y + 0.2f)) {
            float b = t; for (int i = 0; i < 8; i++) { float m = (a + b) * 0.5f; p = v3add(o, v3scale(d, m)); if (p.y - r < stub_floor(p.x, p.z, o.y + 0.2f)) b = m; else a = m; }
            return a;
        }
        a = t; if (t >= best) break;
    }
    return best;
}
int stub_indoor_light;
void level_light(const Level *l, Vec3 p, LightProbe *o)
{
    static const LightProbe OUT = { { { 1.05f, -0.22f, 0.42f, 0.50f }, { 0.92f, -0.12f, 0.50f, 0.30f }, { 1.02f, -0.02f, 0.66f, 0.14f } }, 1, { -0.4207f, 0.1052f, 0.9011f }, { 9.0f, 5.4f, 2.7f }, 2.4f };
    static const LightProbe IN = { { { 0.62f, 0.05f, -0.04f, 0.42f }, { 0.44f, 0.03f, -0.02f, 0.28f }, { 0.30f, 0.01f, 0.00f, 0.18f } }, 0, { -0.4207f, 0.1052f, 0.9011f }, { 9.0f, 5.4f, 2.7f }, 3.0f };
    *o = level_zone(l, p) == ZONE_IN || stub_indoor_light ? IN : OUT;
}
