#include "sword.h"

#define NV 140
#define NT 200
#define ROWS 5
static struct { float l, e, n, nl, ne, nn, u, v; u8 mat; } sv[NV];        // along the blade, towards the edge, across; normal; texture; 0 steel, 1 leather, 2 iron
static u16 ix[NT * 3], si[(ROWS - 1) * 18]; static int nv, nt;
static DynVert vx[NV] __attribute__((aligned(64))), sh[ROWS * 4];

static int vert(float l, float e, float n, float nl, float ne, float nn, float u, float v, int mat)
{
    const float k = 1 / fm_sqrt(nl * nl + ne * ne + nn * nn);
    sv[nv].l = l; sv[nv].e = e; sv[nv].n = n; sv[nv].nl = nl * k; sv[nv].ne = ne * k; sv[nv].nn = nn * k; sv[nv].mat = mat;
    sv[nv].u = mat == 0 ? 0.01f + 0.98f * u : (mat == 1 ? 0.02f : 0.52f) + 0.46f * u; sv[nv].v = mat == 0 ? 0.02f + 0.46f * v : 0.52f + 0.46f * v; return nv++;
}
static void face(int a, int b, int c) { ix[nt * 3] = a; ix[nt * 3 + 1] = b; ix[nt * 3 + 2] = c; nt++; }

// A closed body around an axis: rings of (place along it, half width, half thickness). along: 0 = the axis is the blade's, 1 = the edge's (the guard).
static void body(const float (*r)[3], int n, int seg, int along, float at, int mat)
{
    const int first = nv;
    for (int i = 0; i < n; i++) for (int k = 0; k <= seg; k++) {
        const int a = i ? i - 1 : 0, b = i + 1 < n ? i + 1 : i; const float t = 2 * PI_F * k / seg, c = fm_cos(t), s = fm_sin(t), dl = r[b][0] - r[a][0], dw = (r[b][1] - r[a][1]);
        const float x = c * r[i][1], y = s * r[i][2], nx = c / fm_max(r[i][1], 1e-3f) * 0.01f * dl, ny = s / fm_max(r[i][2], 1e-3f) * 0.01f * dl, na = -dw * 0.5f - (i == 0) * 0.003f + (i == n - 1) * 0.003f, u = k / (float)seg, v = i / (float)(n - 1);
        if (along) vert(at + x, r[i][0], y, nx, na, ny, v, u, mat); else vert(at + r[i][0], x, y, na, nx, ny, u, v, mat);
    }
    for (int i = 0; i + 1 < n; i++) for (int k = 0; k < seg; k++) {
        const int p = first + i * (seg + 1) + k, q = p + seg + 1;
        if (along) { face(p, p + 1, q); face(p + 1, q + 1, q); } else { face(p, q, p + 1); face(p + 1, q, q + 1); }
    }
}
static void build(void)
{
    // the blade: four flat facets from the edges to the ridge, narrowing towards the point
    static const float B[6][3] = { { 0.060f, 0.0270f, 0.0070f }, { 0.25f, 0.0255f, 0.0066f }, { 0.45f, 0.0240f, 0.0060f }, { 0.65f, 0.0222f, 0.0054f }, { 0.83f, 0.0195f, 0.0044f }, { SWORD_TIP, 0.0008f, 0.0008f } };
    for (int f = 0; f < 4; f++) {
        const float se = f == 0 || f == 3 ? 1 : -1, sn = f < 2 ? 1 : -1; const int first = nv;
        for (int i = 0; i < 6; i++) { const float u = (B[i][0] - 0.06f) / (SWORD_TIP - 0.06f); vert(B[i][0], se * B[i][1], 0, 0, se * 0.42f, sn, u, 0, 0); vert(B[i][0], 0, sn * B[i][2], 0, se * 0.20f, sn, u, 1, 0); }
        for (int i = 0; i < 5; i++) { const int a = first + i * 2; if (se * sn > 0) { face(a, a + 2, a + 1); face(a + 1, a + 2, a + 3); } else { face(a, a + 1, a + 2); face(a + 1, a + 3, a + 2); } }
    }
    static const float GUARD[5][3] = { { -0.098f, 0.0060f, 0.0060f }, { -0.090f, 0.0120f, 0.0110f }, { 0, 0.0095f, 0.0130f }, { 0.090f, 0.0120f, 0.0110f }, { 0.098f, 0.0060f, 0.0060f } },
        GRIP[3][3] = { { -0.054f, 0.0140f, 0.0115f }, { -0.005f, 0.0165f, 0.0135f }, { 0.050f, 0.0145f, 0.0120f } }, POMMEL[4][3] = { { -0.090f, 0.0060f, 0.0060f }, { -0.085f, 0.0180f, 0.0155f }, { -0.067f, 0.0205f, 0.0175f }, { -0.053f, 0.0120f, 0.0105f } };
    body(GUARD, 5, 6, 1, 0.056f, 2); body(GRIP, 3, 6, 0, 0, 1); body(POMMEL, 4, 6, 0, 0, 2);
    for (int i = 0, n = 0; i + 1 < ROWS; i++) for (int k = 0; k < 3; k++) { const u16 a = i * 4 + k, t[6] = { a, a + 4, a + 1, a + 1, a + 4, a + 5 }; memcpy(si + n, t, 12); n += 6; }
}

typedef struct { Vec3 o, b, e, n; } Axes;                // the fist and the sword's axes in the world
static Axes axes(const Chr *c)
{
    static const float J[3] = CHR_GRIP, B[3] = CHR_BLADE, E[3] = CHR_EDGE; Axes a;
    a.o = chr_point(c, B_HANDR, v3(J[0], J[1], J[2])); a.b = chr_way(c, B_HANDR, v3(B[0], B[1], B[2])); a.e = chr_way(c, B_HANDR, v3(E[0], E[1], E[2])); a.n = v3cross(a.b, a.e); return a;
}
void sword_line(const Chr *c, Vec3 *guard, Vec3 *tip) { const Axes a = axes(c); *guard = v3add(a.o, v3scale(a.b, 0.08f)); *tip = v3add(a.o, v3scale(a.b, SWORD_TIP)); }

static int shadow(const Chr *c, const Axes *a, float alpha)      // a thin strip where the sun throws the sword
{
    const LightProbe *p = &c->lp; const Vec3 L = p->sun_dir; const float hl = fm_sqrt(L.x * L.x + L.z * L.z), al = p->sun_vis * alpha; const float y0 = c->mv.pos.y;
    if (al < 0.03f || L.y < 0.03f || hl < 0.2f) return 0;
    Vec3 g[ROWS]; float s[ROWS];
    for (int i = 0; i < ROWS; i++) {
        const Vec3 q = v3add(a->o, v3scale(a->b, -0.09f + (SWORD_TIP + 0.09f) * i / (ROWS - 1))); s[i] = fm_max(q.y - y0, 0) / L.y; g[i] = v3sub(q, v3scale(L, s[i]));
        const float gy = level_ground(c->l, g[i].x, g[i].z, y0, 0.42f); if (fm_abs(gy - y0) > 1.2f) return 0;
        s[i] = fm_max(q.y - gy, 0) / L.y; g[i] = v3sub(q, v3scale(L, s[i])); g[i].y = gy + 0.018f;
    }
    if (s[2] > 11 || level_raycast(c->l, v3add(a->o, v3scale(a->b, 0.4f)), v3scale(L, -1), s[2], 0.03f) < s[2] - 0.25f) return 0;       // something else is in the way
    Vec3 d = v3sub(g[ROWS - 1], g[0]); d.y = 0; const float len = fm_sqrt(v3dot(d, d)); d = len > 0.05f ? v3scale(d, 1 / len) : v3(1, 0, 0);
    for (int i = 0; i < ROWS; i++) {
        const float pen = 0.012f + 0.010f * s[i], w = i == ROWS - 1 ? 0.004f : 0.020f, k = al * 0.62f * fm_clamp(1 - s[i] / 9.5f, 0, 1) * fm_min(1, 1.6f * w / pen);
        for (int j = 0; j < 4; j++) {
            const float o = (j < 2 ? -1 : 1) * (j == 0 || j == 3 ? w + pen : fm_max(w - pen, 0.002f)); DynVert *v = &sh[i * 4 + j]; memset(v, 0, sizeof(*v));
            v->x = g[i].x - d.z * o; v->y = g[i].y; v->z = g[i].z + d.x * o; v->a = (u8)(j == 0 || j == 3 ? 0 : fm_clamp(k, 0, 1) * 128);
        }
    }
    return 1;
}

int sword_meshes(const Chr *c, Vec3 cam, float alpha, int tex, DynMesh *out)
{
    // mean colour of the texture; how much it mirrors (steel much, leather hardly) and scatters
    static const float TEX[3][3] = { { 0.52f, 0.53f, 0.54f }, { 0.30f, 0.20f, 0.13f }, { 0.34f, 0.31f, 0.28f } }, MIR[3] = { 0.40f, 0.05f, 0.20f }, DIF[3][3] = { { 0.05f, 0.05f, 0.05f }, { 0.075f, 0.034f, 0.016f }, { 0.06f, 0.05f, 0.042f } };
    if (!nv) build();
    const Axes a = axes(c); const LightProbe *p = &c->lp; int n = 0; float inv[3][3];
    if (shadow(c, &a, 1)) out[n++] = (DynMesh){ sh, si, ROWS * 4, (ROWS - 1) * 6, -1, DYN_MUL | DYN_TWOSIDED };
    if (alpha <= 0.01f) return n;
    for (int m = 0; m < 3; m++) for (int k = 0; k < 3; k++) inv[m][k] = 128 / TEX[m][k];
    const u32 al = (u32)(alpha * 128) << 24; const Vec3 view = v3sub(cam, a.o); const float ex = p->exposure / PI_F, sun = p->sun_vis;
    for (int i = 0; i < nv; i++) {
        const Vec3 q = v3add(a.o, v3add(v3scale(a.b, sv[i].l), v3add(v3scale(a.e, sv[i].e), v3scale(a.n, sv[i].n)))), m = v3add(v3scale(a.b, sv[i].nl), v3add(v3scale(a.e, sv[i].ne), v3scale(a.n, sv[i].nn)));
        Vec3 w = v3sub(view, v3scale(a.b, sv[i].l)); w = v3scale(w, 1 / fm_sqrt(v3dot(w, w))); const float nv_ = v3dot(m, w); const Vec3 r = v3sub(v3scale(m, 2 * nv_), w);        // mirrored view
        const int t = sv[i].mat; const float nl = fm_max(v3dot(m, p->sun_dir), 0); float rl = fm_max(v3dot(r, p->sun_dir), 0), f = 1 - fm_max(nv_, 0), e[3]; f *= f; f = MIR[t] + (1 - MIR[t]) * f * f * 0.6f;
        rl *= rl; rl *= rl; rl *= rl; const float glint = f * (rl * 0.35f + rl * rl * rl * 3) * sun, lit = nl * sun;
        for (int k = 0; k < 3; k++) {
            const float *s = p->sh[k]; const float env = fm_max(s[0] + 1.5f * (s[1] * r.x + s[2] * r.y + s[3] * r.z), 0.15f * s[0]), dif = fm_max(s[0] + s[1] * m.x + s[2] * m.y + s[3] * m.z, 0.002f);
            e[k] = (env * f + dif * DIF[t][k] + p->sun_color[k] * (lit * DIF[t][k] + glint)) * ex; if (e[k] < 0.002f) e[k] = 0.002f;
        }
        const u32 col = chr_grade(e, inv[t], al); vx[i].x = q.x; vx[i].y = q.y; vx[i].z = q.z; vx[i].u = sv[i].u; vx[i].v = sv[i].v; memcpy(&vx[i].r, &col, 4);
    }
    out[n++] = (DynMesh){ vx, ix, nv, nt, tex, alpha < 0.995f ? DYN_BLEND : 0 }; return n;
}
