// Effects of the two demos: sun glitter, veiling glare and lens ghosts, light shafts with dust, fire glow. And the HUD.
#include "render.h"
#include <math.h>
#include <string.h>

#define GLINT_MAX 160
#define DUST_MAX  160
#define GHOSTS    5

typedef struct { u8 shaft; float a, b, t, va, vb, vt, phase, size; } Mote;
#define SPARK_MAX 48
typedef struct { Vec3 p, v; float t, life, size; } Spark;          // t: age, size: 0 = a streak, else a flash of light
struct Fx { Spark spark[SPARK_MAX]; int nspark; const Level *l; float time, flicker, sun_vis; int sun_wait, t_sparkle, t_glow, t_shaft; Mote mote[DUST_MAX]; };
static Fx F;
static DV qv[GLINT_MAX * 4];

static u32 rng = 0x12345678u;
static float frand(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return (rng & 0xFFFFFF) / 16777216.0f; }
static inline u32 hash32(u32 x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return x; }
static inline float hf01(u32 x) { return (hash32(x) & 0xFFFFFF) / 16777216.0f; }
static Vec3 lerp3(Vec3 a, Vec3 b, float t) { return v3add(a, v3scale(v3sub(b, a), t)); }
static Vec3 pt(const float *p) { return v3(p[0], p[1], p[2]); }
static Vec3 bilerp(const float (*q)[3], float a, float b) { return lerp3(lerp3(pt(q[0]), pt(q[1]), a), lerp3(pt(q[3]), pt(q[2]), a), b); }

static void spawn(Mote *m, int n)
{
    m->shaft = (u8)((int)(frand() * n) % n); m->a = frand(); m->b = frand(); m->t = frand() * 0.95f;
    m->va = (frand() - 0.5f) * 0.03f; m->vb = (frand() - 0.5f) * 0.03f; m->vt = (frand() - 0.5f) * 0.015f;
    m->phase = frand() * 6.283f; m->size = 0.0045f + frand() * 0.0045f;
}

Fx *fx_create(const Level *l)
{
    memset(&F, 0, sizeof(F));
    F.l = l; F.flicker = 1; F.sun_vis = -1;
    F.t_sparkle = level_find_tex(l, "fx_sparkle"); F.t_glow = level_find_tex(l, "fx_glow"); F.t_shaft = level_find_tex(l, "fx_shaft");
    if (l->nshaft) for (int i = 0; i < DUST_MAX; i++) spawn(&F.mote[i], (int)l->nshaft);
    return &F;
}

float fx_flicker(const Fx *f) { return f->flicker; }

void fx_update(Fx *f, float dt)
{
    const float t = f->time += dt;
    f->flicker = 0.78f + 0.12f * sinf(t * 7.3f) + 0.08f * sinf(t * 13.1f + 1.3f) + 0.06f * sinf(t * 2.9f) + 0.06f * (frand() - 0.5f);
    for (int i = 0; i < SPARK_MAX; i++) { Spark *s = &f->spark[i]; if (s->t >= s->life) continue; s->t += dt; s->p = v3add(s->p, v3scale(s->v, dt)); s->v.y -= 9.8f * dt; }
    if (f->l->nshaft) for (int i = 0; i < DUST_MAX; i++) {     // slow drift inside the sunbeams, gently rising in the warm air
        Mote *m = &f->mote[i];
        m->a += m->va * dt; m->b += (m->vb + 0.004f) * dt; m->t += m->vt * dt;
        if (m->a < 0 || m->a > 1 || m->b < 0 || m->b > 1 || m->t < 0 || m->t > 0.97f) spawn(m, (int)f->l->nshaft);
    }
}

static void add_state(Renderer *r, int tex)
{
    State s; memset(&s, 0, sizeof(s));
    s.tex = (s16)tex; s.amode = AM_ADD; s.prog = VU_ENTRY_DYN; s.twosided = 1; s.k = -1.66f;
    rdr_state(r, &s);
}

static void billboard(DV *q, Vec3 p, Vec3 R, Vec3 U, u32 rgba)
{
    static const s8 k[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
    for (int i = 0; i < 4; i++) {
        const float a = k[i][0], b = k[i][1];
        q[i].x = p.x + R.x * a + U.x * b; q[i].y = p.y + R.y * a + U.y * b; q[i].z = p.z + R.z * a + U.z * b;
        q[i].u = (a + 1) * 0.5f; q[i].v = (1 - b) * 0.5f; q[i].rgba = rgba;
    }
}

// Sun glitter: sparkles scattered on the water along the sun's reflection path; each lives on a jittered grid cell whose
// slope catches the sun for a moment (hashed by cell and time).
static void glints(Fx *f, Renderer *r)
{
    const Level *l = f->l; const float *lk = l->h->lake;
    static float along_k[64]; if (!along_k[0]) for (int i = 0; i < 64; i++) along_k[i] = 6.0f * powf(1.075f, (float)i);
    const float hl = 1 / sqrtf(l->sun.x * l->sun.x + l->sun.z * l->sun.z), sx = l->sun.x * hl, sz = l->sun.z * hl;
    if (r->fwd.x * sx + r->fwd.z * sz < 0.35f) return;                         // the path lies behind the camera
    int n = 0;
    for (int i = 0; i < 62 && n < GLINT_MAX; i++) {
        const float along = along_k[i], width = 0.5f + along * 0.10f, s = 0.05f + along * 0.0045f;
        for (int k = 0; k < 5 && n < GLINT_MAX; k++) {
            const u32 cell = (u32)(i * 131 + k * 7); const float ph = f->time * (2.5f + hf01(cell * 3 + 1) * 2.0f) + hf01(cell), slot = floorf(ph);
            const u32 hs = hash32(cell * 9781u + (u32)slot * 6271u); const float a = (hf01(hs) - 0.5f) * 2.0f, b = hf01(hs + 1) - 0.5f;
            const float e = 1.0f - fabsf(a), al = 128.0f * sinf((ph - slot) * 3.14159f) * e * e * (0.35f + 0.65f * hf01(hs + 2));
            if (al < 6) continue;
            const float x = r->pos.x + sx * (along + b * along * 0.08f) - sz * a * width, z = r->pos.z + sz * (along + b * along * 0.08f) + sx * a * width;
            if (x < lk[0] || x > lk[2] || z < lk[1] || z > lk[3] || level_height(l, x, z) > -0.15f) continue;
            if (!rdr_sphere_visible(r, ZONE_OUT, v3(x, 0, z), s * 2)) continue;
            billboard(&qv[n * 4], v3(x, 0.02f, z), v3scale(r->right, s * 1.8f), v3(0, s, 0), 0x00A0D6FFu | ((u32)al << 24));
            n++;
        }
    }
    if (n) { add_state(r, f->t_sparkle); rdr_quads(r, qv, n); }
}

// Fraction of the sun seen from the eye. Tree crowns are cones over the trunk colliders.
static float sun_visibility(const Level *l, Vec3 eye)
{
    const float hl = sqrtf(l->sun.x * l->sun.x + l->sun.z * l->sun.z), hx = l->sun.x / hl, hz = l->sun.z / hl, slope = l->sun.y / hl;
    float vis = 1;
    if (level_raycast(l, eye, l->sun, 90.0f, 0.0f) < 89.0f) return 0;
    for (u32 i = 0; i < l->ncyl; i++) {
        const CylF *c = &l->cyl[i];
        const float dx = c->x - eye.x, dz = c->z - eye.z, t = dx * hx + dz * hz, tall = c->y1 - c->y0;
        if (t < 0.5f || t > 160.0f || tall < 4) continue;
        const float y = eye.y + t * slope, s = c->r / 0.45f; if (y > c->y1) continue;
        const float crown = 2.3f * s * (c->y1 - y) / tall + 0.3f, k = (fabsf(dx * hz - dz * hx) - crown * 0.6f) / (crown * 0.6f);
        vis *= 0.12f + 0.88f * (k < 0 ? 0 : k > 1 ? 1 : k);
    }
    return vis;
}

static void sun(Fx *f, Renderer *r)
{
    const Vec3 s = f->l->sun;
    const float x = v3dot(s, r->right), y = v3dot(s, r->up), z = v3dot(s, r->fwd);
    if (z < 0.2f) { f->sun_vis = -1; return; }
    const float sx = r->cx + r->fx * x / z, sy = r->cy - r->fy * y / z, ex = (sx - r->cx) / r->cx, ey = (sy - r->cy) / r->cy;
    const float on = 1.0f - (ex * ex + ey * ey) * 0.35f;
    if (on <= 0) { f->sun_vis = -1; return; }
    static float target;
    if (f->sun_vis < 0) { f->sun_vis = target = sun_visibility(f->l, r->pos); f->sun_wait = 0; }
    if (++f->sun_wait >= 4) { target = sun_visibility(f->l, r->pos); f->sun_wait = 0; }     // every 4th frame is enough
    f->sun_vis += (target - f->sun_vis) * 0.25f;
    const float k = f->sun_vis * on;
    if (k < 0.02f) return;
    State st; memset(&st, 0, sizeof(st));
    st.tex = (s16)f->t_glow; st.amode = AM_ADD; st.prog = VU_ENTRY_STD; st.k = 0;
    rdr_state(r, &st);
#define QUAD(x0, y0, rx, ry, col) do { const u32 c_ = (col); const u32 c4[4] = { c_, c_, c_, c_ }; rdr_screen_quad(r, (x0) - (rx), (y0) - (ry), (x0) + (rx), (y0) + (ry), c4, 1); } while (0)
    // veiling glare: light scattered in the lens blooms over the silhouettes around the sun
    QUAD(sx, sy, 300, 270, 0x0060A0E0u | ((u32)(46 * k) << 24));
    QUAD(sx, sy, 90, 90, 0x0080B0F0u | ((u32)(70 * k) << 24));
    static const float gt[GHOSTS] = { 0.42f, 0.78f, 1.15f, 1.55f, -0.28f }, gs[GHOSTS] = { 16, 34, 22, 58, 12 };
    static const u32 gc[GHOSTS] = { 0x0040A0F0u, 0x00F0C060u, 0x00D08070u, 0x0090C0A0u, 0x0060D0F0u };
    for (int i = 0; i < GHOSTS; i++) QUAD(sx + (r->cx - sx) * (1 + gt[i]), sy + (r->cy - sy) * (1 + gt[i]), gs[i] * 1.6f, gs[i] * 1.6f, gc[i] | ((u32)(16 * k) << 24));
}

static void shafts(Fx *f, Renderer *r)
{
    const Level *l = f->l; int n = 0;
    if (!l->h->own_shafts) {                                                   // else the level has them as geometry
        for (u32 i = 0; i < l->nshaft && n + 4 <= GLINT_MAX; i++) for (int k = 0; k < 4; k++, n++) {
            const float *c[4] = { l->shaft[i].p[k], l->shaft[i].p[(k + 1) & 3], l->shaft[i].p[4 + ((k + 1) & 3)], l->shaft[i].p[4 + k] };
            for (int j = 0; j < 4; j++) { DV *v = &qv[n * 4 + j]; v->x = c[j][0]; v->y = c[j][1]; v->z = c[j][2]; v->u = j == 1 || j == 2; v->v = j >= 2; v->rgba = 0x808080u | ((j < 2 ? 24u : 8u) << 24); }
        }
        if (n) { add_state(r, f->t_shaft); rdr_quads(r, qv, n); }
    }
    n = 0;
    for (int i = 0; i < DUST_MAX; i++) {
        const Mote *m = &f->mote[i]; const Shaft *s = &l->shaft[m->shaft];
        const Vec3 p = lerp3(bilerp(s->p, m->a, m->b), bilerp(s->p + 4, m->a, m->b), m->t), d = v3sub(p, r->pos);
        const float z = v3dot(d, r->fwd), near = (z - 0.7f) / 1.1f;            // no fat blobs at the lens
        if (near <= 0) continue;
        const float tw = 0.55f + 0.45f * sinf(m->phase + f->time * (0.8f + 0.6f * (i & 7) / 7.0f));      // motes glint as they tumble
        const float edge = 16 * m->a * (1 - m->a) * m->b * (1 - m->b), al = (24 + 100 * tw * edge) * (near < 1 ? near : 1);
        billboard(&qv[n++ * 4], p, v3scale(r->right, m->size), v3scale(r->up, m->size), 0x00C4E8FFu | ((u32)al << 24));
    }
    if (n) { add_state(r, f->t_glow); rdr_quads(r, qv, n); }                   // soft round specks
}

// A blow: a flash and a handful of sparks that fly on the way the blade went, fall and bounce off nothing.
void fx_sparks(Fx *f, Vec3 at, Vec3 way, float damage)
{
    const int n = damage > 40 ? 20 : 11;
    for (int i = 0; i <= n; i++) {
        Spark *s = &f->spark[f->nspark++ % SPARK_MAX]; s->p = at; s->t = 0;
        if (!i) { s->v = v3(0, 0, 0); s->life = 0.09f; s->size = 0.14f + damage * 0.0026f; continue; }
        const float v = 1.5f + 4.5f * frand(); s->size = 0; s->life = 0.18f + 0.30f * frand();
        s->v = v3(way.x * v + (frand() - 0.5f) * 3.4f, 0.4f + 2.8f * frand(), way.z * v + (frand() - 0.5f) * 3.4f);
    }
}
static void sparks(Fx *f, Renderer *r)
{
    int n = 0;
    for (int i = 0; i < SPARK_MAX; i++) {
        const Spark *s = &f->spark[i]; if (s->t >= s->life) continue;
        const Vec3 d = v3sub(s->p, r->pos); if (v3dot(d, r->fwd) < 0.4f) continue;
        const float left = 1 - s->t / s->life;
        if (s->size > 0) { billboard(&qv[n++ * 4], s->p, v3scale(r->right, s->size * (1.6f - left * 0.6f)), v3scale(r->up, s->size * (1.6f - left * 0.6f)), 0x0098D0FFu | ((u32)(128 * left) << 24)); continue; }
        if (n + 1 >= GLINT_MAX) break;
        // a streak as long as the way it makes in 1/50 s, at least a point
        const float len = sqrtf(v3dot(s->v, s->v)) + 1e-3f, h = 0.014f * len + 0.012f; const Vec3 a = v3scale(s->v, 1 / len); Vec3 b = v3cross(a, d); b = v3scale(b, 0.024f / (sqrtf(v3dot(b, b)) + 1e-6f));
        billboard(&qv[n++ * 4], s->p, v3scale(a, h), b, (left > 0.5f ? 0x00A8E4FFu : 0x0048A8FFu) | ((u32)(128 * (left < 0.4f ? left * 2.5f : 1)) << 24));
    }
    if (n) { add_state(r, f->t_glow); rdr_quads(r, qv, n); }
}

void fx_draw(Fx *f, Renderer *r)
{
    const Level *l = f->l;
    if (r->nvis[ZONE_OUT] && l->h->lake[2] > l->h->lake[0]) glints(f, r);
    if (l->nshaft && r->nvis[ZONE_IN]) shafts(f, r);
    int n = 0;
    for (u32 i = 0; i < l->nfire && i < 8 && !l->h->own_fires; i++) {
        const Fire *q = &l->fire[i];
        if (!rdr_sphere_visible(r, level_zone(l, v3(q->x, q->y, q->z)), v3(q->x, q->y, q->z), q->w + q->h)) continue;
        billboard(&qv[n++ * 4], v3(q->x, q->y, q->z), v3scale(r->right, q->w * 0.65f), v3scale(r->up, q->h * 0.6f), 0x00225080u | ((u32)(90 * f->flicker) << 24));
    }
    if (n) { add_state(r, f->t_glow); rdr_quads(r, qv, n); }
    sparks(f, r);
    if (r->nvis[ZONE_OUT]) sun(f, r); else f->sun_vis = -1;
}

void fx_marker(Fx *f, Renderer *r, Vec3 at)
{
    Vec3 d = v3sub(r->pos, at); const float len = sqrtf(v3dot(d, d)), s = 0.0085f * (len < 2 ? 2 : len) * (1 + 0.06f * sinf(f->time * 4));     // the same size on screen at any distance
    if (len < 0.8f) return;
    at = v3add(at, v3scale(d, 0.45f / len));                                   // in front of the body, not inside it
    billboard(&qv[0], at, v3scale(r->right, s * 3.2f), v3scale(r->up, s * 3.2f), 0x0060B8FFu | (52u << 24));
    billboard(&qv[4], at, v3scale(r->right, s), v3scale(r->up, s), 0x00E0F4FFu | (128u << 24));
    billboard(&qv[8], at, v3scale(r->right, s), v3scale(r->up, s), 0x00E0F4FFu | (128u << 24));
    add_state(r, f->t_glow); rdr_quads(r, qv, 3);
}

// ------------------------------------------------------------------ HUD: seven-segment digits
static void rect(Renderer *r, float x0, float y0, float x1, float y1, u32 c) { const u32 k[4] = { c, c, c, c }; rdr_screen_quad(r, x0, y0, x1, y1, k, 0); }
static void number(Renderer *r, float x, float y, float s, u32 value, int digits, u32 c)
{
    static const u8 SEG[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
    int d[10], n = 0;
    do { d[n++] = (int)(value % 10); value /= 10; } while (value && n < 10);
    while (n < digits) d[n++] = 0;
    const float w = 6 * s, h = 10 * s, t = 1.4f * s;
    for (int i = n - 1; i >= 0; i--, x += 8 * s) {
        const u8 m = SEG[d[i]];
        if (m & 0x01) rect(r, x, y, x + w, y + t, c);
        if (m & 0x02) rect(r, x + w - t, y, x + w, y + h * 0.5f, c);
        if (m & 0x04) rect(r, x + w - t, y + h * 0.5f, x + w, y + h, c);
        if (m & 0x08) rect(r, x, y + h - t, x + w, y + h, c);
        if (m & 0x10) rect(r, x, y + h * 0.5f, x + t, y + h, c);
        if (m & 0x20) rect(r, x, y, x + t, y + h * 0.5f, c);
        if (m & 0x40) rect(r, x, y + (h - t) * 0.5f, x + w, y + (h + t) * 0.5f, c);
    }
}

static void bar_state(Renderer *r) { State st; memset(&st, 0, sizeof(st)); st.tex = -1; st.prog = VU_ENTRY_STD; st.amode = AM_VERTEX; rdr_state(r, &st); }
void hud_health(Renderer *r, float v, float show)          // above the other bar, a little taller
{
    if (show < 0.02f) return;
    bar_state(r); const float x0 = 27, w = 170, y0 = 26, y1 = 35; const u32 a = (u32)(show * 116) << 24, b = (u32)(show * 70) << 24;
    rect(r, x0 - 2, y0 - 2, x0 + w + 2, y1 + 2, 0x00080A0Cu | b);
    if (v > 0.002f) { const u32 hi = 0x003034B0u | a, lo = 0x00181860u | a, c[4] = { hi, hi, lo, lo }; rdr_screen_quad(r, x0, y0, x0 + w * v, y1, c, 0); }
}
void hud_fade(Renderer *r, float v) { if (v > 0.004f) { bar_state(r); rect(r, 0, 0, SCREEN_W, SCREEN_H, (u32)(v * 128) << 24); } }

void hud_stamina(Renderer *r, float v, float show, int tired)
{
    if (show < 0.02f) return;
    bar_state(r);
    const float x0 = 27, w = 170, y0 = 41, y1 = 48; const u32 a = (u32)(show * 116) << 24, b = (u32)(show * 70) << 24;
    rect(r, x0 - 2, y0 - 2, x0 + w + 2, y1 + 2, 0x00080A0Cu | b);
    if (v > 0.002f) { const u32 hi = (tired ? 0x003848B0u : 0x0070B878u) | a, lo = (tired ? 0x00202C78u : 0x00407848u) | a, c[4] = { hi, hi, lo, lo }; rdr_screen_quad(r, x0, y0, x0 + w * v, y1, c, 0); }
    for (int i = 1; i < 10; i++) rect(r, x0 + w * 0.1f * i, y1 - 4, x0 + w * 0.1f * i + 1, y1, 0x00080A0Cu | (u32)(show * 44) << 24);       // one mark every 10 points
}

void hud_draw(Renderer *r, u32 fps10, u32 tris_k)
{
    State st; memset(&st, 0, sizeof(st)); st.tex = -1; st.prog = VU_ENTRY_STD; rdr_state(r, &st);
    const float s = 2.2f, d = 8 * s, x = SCREEN_W - 27 - 3 * d - 12;       // top right (the picture is SCREEN_W wide and is stretched to 640)
    rect(r, x - 6, 22, x + 3 * d + 12, 22 + 10 * s + 30, 0x80101010u);
    number(r, x, 27, s, fps10 / 10, 2, 0x8000E0FFu);
    rect(r, x + 2 * d, 27 + 10 * s - 3, x + 2 * d + 3, 27 + 10 * s, 0x8000E0FFu);
    number(r, x + 2 * d + 6, 27, s, fps10 % 10, 1, 0x8000E0FFu);
    number(r, x, 27 + 10 * s + 8, 1.2f, tris_k, 1, 0x80E0E0E0u);              // thousands of triangles
}
