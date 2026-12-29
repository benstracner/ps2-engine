#include "dummy.h"

#define NV 330
#define NT 480
#define SEG 10
#define ROWS 14
#define SV (1 + 2 * SEG + ROWS * 4)
#define ST (3 * SEG + (ROWS - 1) * 6)
static DynVert vx[DUMMY_MAX * NV], sh[DUMMY_MAX * SV]; static u16 ix[DUMMY_MAX * NT * 3], si[DUMMY_MAX * ST * 3];
static int nv, nt, nsv, nst, num; static Vec3 mid;

// texture dummy.png: the upper half is wood, the lower half sacking. Mean colours as written by dummy_tex.py.
static const float ALB[2][3] = { { 0.470f, 0.390f, 0.310f }, { 0.560f, 0.455f, 0.310f } };
typedef struct { Vec3 o; float s, c; LightProbe p; } Place;

// 0.62: weathered and dusty, and folds and straps shade each other
static u32 lit(const Place *q, Vec3 n, int mat, float shade)
{
    float e[3], out[3]; const float d = fm_max(v3dot(n, q->p.sun_dir) * 0.9f + 0.1f, 0) * q->p.sun_vis * 0.8f;
    for (int k = 0; k < 3; k++) {
        const float *s = q->p.sh[k], a = ALB[mat][k]; e[k] = fm_max(s[0] + s[1] * n.x + s[2] * n.y + s[3] * n.z, 0.002f) + d * q->p.sun_color[k];
        float x = e[k] * shade * 0.62f * powf(a, 2.2f) / PI_F * q->p.exposure; x = x * (2.51f * x + 0.03f) / (x * (2.43f * x + 0.59f) + 0.14f);
        out[k] = fm_clamp(powf(fm_clamp(x, 0, 1), 1 / 2.2f) / a * 128.0f, 0, 255);
    }
    return (u32)out[0] | (u32)out[1] << 8 | (u32)out[2] << 16 | 128u << 24;
}
static Vec3 world(const Place *q, Vec3 a) { return v3(q->o.x + a.x * q->c + a.z * q->s, q->o.y + a.y, q->o.z - a.x * q->s + a.z * q->c); }
static void vert(const Place *q, Vec3 p, Vec3 n, float u, float v, int mat, float shade)
{
    DynVert *t = &vx[nv++]; const Vec3 w = world(q, p); const u32 col = lit(q, v3sub(world(q, n), q->o), mat, shade * (0.55f + 0.45f * fm_smooth(p.y * 1.6f)));
    t->x = w.x; t->y = w.y; t->z = w.z; t->u = u; t->v = (mat ? 0.53f : 0.03f) + v * 0.44f; memcpy(&t->r, &col, 4);
}
static void face(int a, int b, int c) { ix[nt * 3] = a; ix[nt * 3 + 1] = b; ix[nt * 3 + 2] = c; nt++; }

// A tube along a line, given as rings (distance along it, radius). flat squeezes it from front to back.
static void tube(const Place *q, Vec3 a, Vec3 dir, const float (*ring)[2], int n, int seg, float flat, int mat, float shade)
{
    const Vec3 up = fm_abs(dir.y) > 0.9f ? v3(0, 0, 1) : v3(0, 1, 0); Vec3 x = v3cross(up, dir); x = v3scale(x, 1 / fm_sqrt(v3dot(x, x))); const Vec3 y = v3cross(dir, x); const int first = nv;
    for (int i = 0; i < n; i++) for (int k = 0; k <= seg; k++) {
        const float t = 2 * PI_F * k / seg, c = fm_cos(t), s = fm_sin(t), r = ring[i][1]; const int i0 = i ? i - 1 : 0, i1 = i + 1 < n ? i + 1 : i;
        const float dl = ring[i1][0] - ring[i0][0], dr = ring[i1][1] - ring[i0][1], k1 = 1 / fm_sqrt(dl * dl + dr * dr + 1e-9f);
        const Vec3 rad = v3add(v3scale(x, c), v3scale(y, s * flat)); Vec3 m = v3sub(v3scale(v3add(v3scale(x, c), v3scale(y, s / flat)), dl * k1), v3scale(dir, dr * k1)); m = v3scale(m, 1 / fm_sqrt(v3dot(m, m) + 1e-9f));
        vert(q, v3add(a, v3add(v3scale(dir, ring[i][0]), v3scale(rad, r))), m, k / (float)seg * (r > 0.1f ? 2 : 1), i / (float)(n - 1), mat, shade);
    }
    for (int i = 0; i + 1 < n; i++) for (int k = 0; k < seg; k++) { const int p = first + i * (seg + 1) + k, u = p + seg + 1; face(p, p + 1, u); face(p + 1, u + 1, u); }
}

static void shade(DynVert *v, float x, float y, float z, float a) { memset(v, 0, sizeof(*v)); v->x = x; v->y = y; v->z = z; v->a = (u8)(fm_clamp(a, 0, 1) * 128); }
static void shadow(const Level *l, const Place *q)       // dark round the foot, and the long shape the low sun throws
{
    const int b = nsv; const Vec3 o = q->o; const float amb = 1 - 0.35f * q->p.sun_vis;
    shade(&sh[nsv++], o.x, o.y + 0.02f, o.z, 0.55f * amb);
    for (int r = 0; r < 2; r++) for (int k = 0; k < SEG; k++) { const float t = 2 * PI_F * k / SEG, d = r ? 0.62f : 0.30f, x = o.x + d * fm_cos(t), z = o.z + d * fm_sin(t); shade(&sh[nsv++], x, level_ground(l, x, z, o.y, 0.4f) + 0.02f, z, r ? 0 : 0.34f * amb); }
    for (int k = 0; k < SEG; k++) { const int a0 = b + 1 + k, a1 = b + 1 + (k + 1) % SEG; const u16 t[9] = { b, a1, a0, a0, a1, a0 + SEG, a1, a1 + SEG, a0 + SEG }; memcpy(si + nst * 3, t, 18); nst += 3; }
    static const float H[ROWS][2] = { { 0, 0.07f }, { 0.40f, 0.065f }, { 0.76f, 0.065f }, { 0.80f, 0.17f }, { 1.0f, 0.19f }, { 1.23f, 0.19f }, { 1.25f, 0.62f }, { 1.35f, 0.62f }, { 1.37f, 0.15f }, { 1.45f, 0.07f }, { 1.50f, 0.11f }, { 1.62f, 0.13f }, { 1.73f, 0.10f }, { 1.80f, 0.02f } };
    const Vec3 L = q->p.sun_dir; const float hl = fm_sqrt(L.x * L.x + L.z * L.z); if (hl < 0.2f || L.y < 0.03f) return;
    const Vec3 d = v3(-L.x / hl, 0, -L.z / hl), r = v3(d.z, 0, -d.x); const float tn = L.y / hl, free = level_raycast(l, v3(o.x, o.y + 0.9f, o.z), d, 12, 0.05f), arm = fm_abs(r.x * q->c - r.z * q->s); const int f = nsv;
    for (int i = 0; i < ROWS; i++) {
        const float s = fm_min(H[i][0] / tn, 11), w = i == 6 || i == 7 ? fm_max(H[i][1] * arm, 0.19f) : H[i][1], pen = 0.02f + 0.012f * s, x = o.x + d.x * s, z = o.z + d.z * s, a = s > free ? 0 : q->p.sun_vis * 0.62f * (1 - fm_smooth(s / 11));
        for (int k = 0; k < 4; k++) { const float e = (k < 2 ? -1 : 1) * (w + (k == 0 || k == 3 ? pen : -fm_min(pen, w * 0.6f))), px = x + r.x * e, pz = z + r.z * e; shade(&sh[nsv++], px, level_ground(l, px, pz, o.y, 0.5f) + 0.025f, pz, k == 0 || k == 3 ? 0 : a); }
    }
    for (int i = 0; i + 1 < ROWS; i++) for (int k = 0; k < 3; k++) { const u16 a = f + i * 4 + k, t[6] = { a, a + 4, a + 1, a + 1, a + 4, a + 5 }; memcpy(si + nst * 3, t, 12); nst += 2; }
}

int dummy_build(const Level *l, Target *out, int max)
{
    static const float POST[2][2] = { { 0, 0.070f }, { 1.20f, 0.060f } }, ARM[4][2] = { { 0, 0.004f }, { 0.002f, 0.040f }, { 1.238f, 0.040f }, { 1.24f, 0.004f } }, LEG[2][2] = { { 0, 0.036f }, { 0.62f, 0.030f } },
        BODY[6][2] = { { 0, 0.085f }, { 0.05f, 0.155f }, { 0.22f, 0.185f }, { 0.42f, 0.205f }, { 0.58f, 0.170f }, { 0.67f, 0.060f } }, HEAD[6][2] = { { 0, 0.050f }, { 0.06f, 0.100f }, { 0.15f, 0.126f }, { 0.25f, 0.112f }, { 0.315f, 0.060f }, { 0.33f, 0.004f } },
        ROPE[3][2] = { { 0, 0.180f }, { 0.018f, 0.202f }, { 0.036f, 0.184f } }, NECK[3][2] = { { 0, 0.060f }, { 0.016f, 0.074f }, { 0.032f, 0.062f } };
    const Prop *pr; const int n = level_props(l, &pr); nv = nt = nsv = nst = num = 0; mid = v3(0, 0, 0);
    for (int i = 0; i < n && num < max && num < DUMMY_MAX; i++) {
        if (pr[i].kind != PROP_DUMMY) continue;
        Place q; q.o = v3(pr[i].x, level_ground(l, pr[i].x, pr[i].z, pr[i].y, 0.42f), pr[i].z); q.s = sinf(pr[i].yaw); q.c = cosf(pr[i].yaw); level_light(l, v3(q.o.x, q.o.y + 1.1f, q.o.z), &q.p);
        const Vec3 up = v3(0, 1, 0);
        tube(&q, v3(0, -0.35f, 0), up, POST, 2, 8, 1, 0, 0.9f);
        for (int k = 0; k < 4; k++) { const float t = PI_F * (0.25f + 0.5f * k); const Vec3 d = v3(-cosf(t) * 0.68f, 0.733f, -sinf(t) * 0.68f); tube(&q, v3(cosf(t) * 0.44f, -0.08f, sinf(t) * 0.44f), d, LEG, 2, 6, 1, 0, 0.8f); }
        tube(&q, v3(-0.62f, 1.30f, -0.02f), v3(1, 0, 0), ARM, 4, 8, 1, 0, 1);
        tube(&q, v3(0, 0.78f, 0), up, BODY, 6, SEG, 0.82f, 1, 1); tube(&q, v3(0, 1.45f, 0.01f), up, HEAD, 6, SEG, 0.95f, 1, 1);
        tube(&q, v3(0, 0.98f, 0), up, ROPE, 3, SEG, 0.82f, 1, 0.45f); tube(&q, v3(0, 1.435f, 0.005f), up, NECK, 3, SEG, 0.95f, 1, 0.45f);
        shadow(l, &q); out[num++] = (Target){ q.o, 0.24f, 1.22f }; mid = v3add(mid, q.o);
    }
    if (num) mid = v3scale(mid, 1.0f / num);
    return num;
}

int dummy_meshes(const Camera *c, int tex, DynMesh *out)
{
    const Vec3 d = v3sub(mid, c->pos); const float far = v3dot(d, d), ahead = d.x * fm_sin(c->yaw) + d.z * fm_cos(c->yaw);
    if (!num || far > 70 * 70 || ahead < -12) return 0;
    int n = 0; if (far < 45 * 45) out[n++] = (DynMesh){ sh, si, nsv, nst, -1, DYN_MUL | DYN_TWOSIDED };
    out[n++] = (DynMesh){ vx, ix, nv, nt, tex, 0 }; return n;
}
