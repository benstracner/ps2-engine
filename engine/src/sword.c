#include "sword.h"

#define NV 240                                           // exactly what build() makes, or a little more: vert() and face() stop at the end
#define NT 300
#define ROWS 5
enum { BLADE, LEATHER, WIRE, STEEL, DISC, NMAT };                          // DISC: the flat of the pommel, its rings are in the texture
static struct { float l, e, n, nl, ne, nn, u, v; u8 mat, same; } sv[NV];        // along the blade, towards the edge, across; normal; texture; an earlier vertex that looks the same, or itself
static u16 ix[NT * 3], si[(ROWS - 1) * 18]; static int nv, nt;
static DynVert vx[NV] __attribute__((aligned(64))), sh[ROWS * 4];

static int vert(float l, float e, float n, float nl, float ne, float nn, float u, float v, int mat)
{
    static const float RECT[NMAT][4] = { { 0.01f, 0.02f, 0.98f, 0.46f }, { 0.02f, 0.52f, 0.46f, 0.46f }, { 0.52f, 0.52f, 0.46f, 0.21f }, { 0.52f, 0.77f, 0.21f, 0.21f }, { 0.77f, 0.77f, 0.21f, 0.21f } };      // u, v, width, height
    if (nv >= NV) return NV - 1;
    const float k = 1 / fm_sqrt(nl * nl + ne * ne + nn * nn), *r = RECT[mat];
    sv[nv].l = l; sv[nv].e = e; sv[nv].n = n; sv[nv].nl = nl * k; sv[nv].ne = ne * k; sv[nv].nn = nn * k; sv[nv].mat = mat; sv[nv].u = r[0] + r[2] * u; sv[nv].v = r[1] + r[3] * v; return nv++;
}
static void face(int a, int b, int c) { if (nt >= NT) return; ix[nt * 3] = a; ix[nt * 3 + 1] = b; ix[nt * 3 + 2] = c; nt++; }

// A body around an axis: rings of (place along it, half width, half thickness). along: 0 = the axis is the blade's, 1 = the edge's (the guard),
// 2 = across (the pommel, a wheel). Smooth within one call; two calls that share a ring meet in a sharp edge.
static void body(const float (*r)[3], int n, int seg, int along, float at, int mat)
{
    const int first = nv;
    for (int i = 0; i < n; i++) for (int k = 0; k <= seg; k++) {
        const int a = i ? i - 1 : 0, b = i + 1 < n ? i + 1 : i; const float t = 2 * PI_F * k / seg, c = fm_cos(t), s = fm_sin(t), dl = r[b][0] - r[a][0], dw = r[b][1] - r[a][1], u = k / (float)seg, v = i / (float)(n - 1);
        const float x = c * r[i][1], y = s * r[i][2], w = fm_max(r[i][1], 1e-4f), h = fm_max(r[i][2], 1e-4f), g = fm_abs(dl), z = -dw * (dl < 0 ? -1 : 1), q = w / h, nx = c * g, ny = s * g * q;
        if (along == 2) vert(at + x, y, r[i][0], nx, ny, z, u, v, mat); else if (along) vert(at + x, r[i][0], y, nx, z, ny, v, u, mat); else vert(at + r[i][0], x, y, z, nx, ny, u, v, mat);
    }
    for (int i = 0; i + 1 < n; i++) for (int k = 0; k < seg; k++) {
        const int p = first + i * (seg + 1) + k, q = p + seg + 1;
        if (along == 1) { face(p, p + 1, q); face(p + 1, q + 1, q); } else { face(p, q, p + 1); face(p + 1, q, q + 1); }
    }
}
static void build(void)
{
    // the blade: four flat facets from the edges to the ridge, narrowing all the way; the three grooves are in the texture
    static const float B[6][3] = { { 0.062f, 0.0275f, 0.0062f }, { 0.22f, 0.0252f, 0.0058f }, { 0.39f, 0.0226f, 0.0054f }, { 0.56f, 0.0196f, 0.0050f }, { 0.72f, 0.0160f, 0.0042f }, { SWORD_TIP, 0.0008f, 0.0008f } };
    for (int f = 0; f < 4; f++) {
        const float se = f == 0 || f == 3 ? 1 : -1, sn = f < 2 ? 1 : -1; const int first = nv;
        for (int i = 0; i < 6; i++) { const float u = (B[i][0] - B[0][0]) / (SWORD_TIP - B[0][0]); vert(B[i][0], se * B[i][1], 0, 0, se * 0.42f, sn, u, 0, BLADE); vert(B[i][0], 0, sn * B[i][2], 0, se * 0.20f, sn, u, 1, BLADE); }
        for (int i = 0; i < 5; i++) { const int a = first + i * 2; if (se * sn > 0) { face(a, a + 2, a + 1); face(a + 1, a + 2, a + 3); } else { face(a, a + 1, a + 2); face(a + 1, a + 3, a + 2); } }
    }
    // the hilt: a long straight guard, slim next to the middle and flaring to square ends; black leather up to a riser; wire from there; a wheel pommel
    static const float GUARD[5][3] = { { -0.112f, 0.0092f, 0.0082f }, { -0.055f, 0.0058f, 0.0064f }, { 0, 0.0098f, 0.0135f }, { 0.055f, 0.0058f, 0.0064f }, { 0.112f, 0.0092f, 0.0082f } },
        END0[2][3] = { { -0.1125f, 0, 0 }, { -0.112f, 0.0092f, 0.0082f } }, END1[2][3] = { { 0.112f, 0.0092f, 0.0082f }, { 0.1125f, 0, 0 } },
        HOLD[2][3] = { { -0.060f, 0.0178f, 0.0150f }, { 0.050f, 0.0142f, 0.0118f } }, RISER[3][3] = { { -0.069f, 0.0150f, 0.0125f }, { -0.064f, 0.0205f, 0.0175f }, { -0.058f, 0.0172f, 0.0146f } },
        WIRES[2][3] = { { -0.122f, 0.0105f, 0.0095f }, { -0.066f, 0.0160f, 0.0135f } },
        RIM[4][3] = { { -0.0135f, 0.0180f, 0.0180f }, { -0.0080f, 0.0235f, 0.0235f }, { 0.0080f, 0.0235f, 0.0235f }, { 0.0135f, 0.0180f, 0.0180f } }, FLAT0[2][3] = { { -0.0160f, 0, 0 }, { -0.0135f, 0.0180f, 0.0180f } }, FLAT1[2][3] = { { 0.0135f, 0.0180f, 0.0180f }, { 0.0160f, 0, 0 } };
    const float at = -0.141f;
    body(GUARD, 5, 6, 1, 0.056f, STEEL); body(END0, 2, 6, 1, 0.056f, STEEL); body(END1, 2, 6, 1, 0.056f, STEEL);
    body(HOLD, 2, 6, 0, 0, LEATHER); body(RISER, 3, 6, 0, 0, LEATHER); body(WIRES, 2, 6, 0, 0, WIRE);
    body(RIM, 4, 8, 2, at, STEEL); int f = nv; body(FLAT0, 2, 8, 2, at, DISC); f = nv; body(FLAT1, 2, 8, 2, at, DISC);
    for (int i = f; i < nv; i++) sv[i].v = 2 * 0.77f + 0.21f - sv[i].v;       // the middle of the disc is at the top of its piece of the texture
    for (int i = 0; i < nv; i++) for (int j = 0; j <= i; j++) {               // seams and the middles of the discs: lit once
        if (j < i && (sv[j].mat != sv[i].mat || fm_abs(sv[j].l - sv[i].l) + fm_abs(sv[j].e - sv[i].e) + fm_abs(sv[j].n - sv[i].n) > 3e-5f || sv[j].nl * sv[i].nl + sv[j].ne * sv[i].ne + sv[j].nn * sv[i].nn < 0.95f)) continue;
        sv[i].same = j; break;
    }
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
        const Vec3 q = v3add(a->o, v3scale(a->b, -0.16f + (SWORD_TIP + 0.16f) * i / (ROWS - 1))); s[i] = fm_max(q.y - y0, 0) / L.y; g[i] = v3sub(q, v3scale(L, s[i]));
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
    static const float TEX[NMAT][3] = { { 0.52f, 0.53f, 0.54f }, { 0.32f, 0.31f, 0.31f }, { 0.42f, 0.40f, 0.37f }, { 0.50f, 0.50f, 0.50f }, { 0.50f, 0.50f, 0.50f } }, MIR[NMAT] = { 0.38f, 0.012f, 0.09f, 0.27f, 0.27f }, RISE[NMAT] = { 0.36f, 0.06f, 0.15f, 0.36f, 0.36f };      // RISE: more at a grazing angle
    static const float DIF[NMAT][3] = { { 0.05f, 0.05f, 0.05f }, { 0.012f, 0.011f, 0.011f }, { 0.070f, 0.064f, 0.054f }, { 0.06f, 0.06f, 0.06f }, { 0.06f, 0.06f, 0.06f } };
    if (!nv) build();
    const Axes a = axes(c); const LightProbe *p = &c->lp; int n = 0; float inv[NMAT][3];
    if (shadow(c, &a, 1)) out[n++] = (DynMesh){ sh, si, ROWS * 4, (ROWS - 1) * 6, -1, DYN_MUL | DYN_TWOSIDED };
    if (alpha <= 0.01f) return n;
    for (int m = 0; m < NMAT; m++) for (int k = 0; k < 3; k++) inv[m][k] = 128 / TEX[m][k];
    const u32 al = (u32)(alpha * 128) << 24; const Vec3 view = v3sub(cam, a.o); const float ex = p->exposure / PI_F, sun = p->sun_vis;
    for (int i = 0; i < nv; i++) {
        if (sv[i].same < i) { vx[i] = vx[sv[i].same]; vx[i].u = sv[i].u; vx[i].v = sv[i].v; continue; }
        const Vec3 q = v3add(a.o, v3add(v3scale(a.b, sv[i].l), v3add(v3scale(a.e, sv[i].e), v3scale(a.n, sv[i].n)))), m = v3add(v3scale(a.b, sv[i].nl), v3add(v3scale(a.e, sv[i].ne), v3scale(a.n, sv[i].nn)));
        Vec3 w = v3sub(view, v3scale(a.b, sv[i].l)); w = v3scale(w, 1 / fm_sqrt(v3dot(w, w))); const float nv_ = v3dot(m, w); const Vec3 r = v3sub(v3scale(m, 2 * nv_), w);        // mirrored view
        const int t = sv[i].mat; const float nl = fm_max(v3dot(m, p->sun_dir), 0); float rl = fm_max(v3dot(r, p->sun_dir), 0), f = 1 - fm_max(nv_, 0), e[3]; f *= f; f = MIR[t] + RISE[t] * f * f;
        if (nv_ < -0.5f) {                                     // on the far side: only the floor's reflection could show it
            for (int k = 0; k < 3; k++) e[k] = fm_max(p->sh[k][0] * (f + DIF[t][k]) * ex, 0.002f);
        } else {
        rl *= rl; rl *= rl; rl *= rl; const float glint = f * (rl * 0.35f + rl * rl * rl * 3) * sun, lit = nl * sun;
        for (int k = 0; k < 3; k++) {
            const float *s = p->sh[k]; const float env = fm_max(s[0] + 1.5f * (s[1] * r.x + s[2] * r.y + s[3] * r.z), 0.15f * s[0]), dif = fm_max(s[0] + s[1] * m.x + s[2] * m.y + s[3] * m.z, 0.002f);
            e[k] = (env * f + dif * DIF[t][k] + p->sun_color[k] * (lit * DIF[t][k] + glint)) * ex; if (e[k] < 0.002f) e[k] = 0.002f;
        }
        }
        const u32 col = chr_grade(e, inv[t], al); vx[i].x = q.x; vx[i].y = q.y; vx[i].z = q.z; vx[i].u = sv[i].u; vx[i].v = sv[i].v; memcpy(&vx[i].r, &col, 4);
    }
    out[n++] = (DynMesh){ vx, ix, nv, nt, tex, alpha < 0.995f ? DYN_BLEND : 0 }; return n;
}
