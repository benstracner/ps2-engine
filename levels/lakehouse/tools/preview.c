// Reference picture of the level straight from build/scene.npz + level.json (via tools/preview.py), no engine needed.
//   preview shot  scene.raw views.txt outdir [post]   one PPM + one statistics line per view
//   preview vis   scene.raw views.txt out.bin         per triangle: most pixels ever seen in main / in the lake mirror
// Mimics the GS: Gouraud colours affine in screen space, perspective texturing, modulate, alpha test, blend modes.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <omp.h>
typedef struct { float x, y, z; } V3;
enum { BLEND = 1, CUT = 2, TWO = 4, ADD = 8, MUL = 16, WATER = 32, FLOOR = 64, SCW = 128, SCC = 256, SCM = 512, FLICK = 1024 };
enum { PMAIN = 1, PLAKE = 2, PFLOOR = 4 };
typedef struct { int32_t tex; uint32_t flags; int32_t zone, passes, order; float mind, maxd; int32_t cls; } Mat; static float *TO;
static uint32_t H[8]; static float *P, *UV; static uint8_t *C, *TEX, *TMIP; static int32_t *T, *TM; static Mat *M; static float floor_y, room[6]; static float (*PO)[15];
static float *mip[1024][6]; static char clsname[64][24]; static int ncls;
#define NV H[0]
#define NT H[1]
#define NM H[2]
#define NX H[3]
#define NP H[4]
static float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void rd(void *p, size_t s, size_t n, FILE *f) { if (n && fread(p, s, n, f) != n) { fprintf(stderr, "short read\n"); exit(1); } }

typedef struct { float x, y, z, u, v, c[4]; } CV;       // view space
typedef struct { int W, Hh; float fx, fy, cx, cy; float pos[3], r[3], up[3], f[3]; float *rgb, *zb; int32_t *id; } View;
static void setup(View *v, int W, int Hh, float fov, const float *cam)
{
    v->W = W; v->Hh = Hh; float cp = cosf(cam[4]), sp = sinf(cam[4]), cy = cosf(cam[3]), sy = sinf(cam[3]);
    memcpy(v->pos, cam, 12); v->f[0] = sy * cp; v->f[1] = sp; v->f[2] = cy * cp; float l = hypotf(v->f[0], v->f[2]);
    v->r[0] = -v->f[2] / l; v->r[1] = 0; v->r[2] = v->f[0] / l;
    v->up[0] = v->r[1] * v->f[2] - v->r[2] * v->f[1]; v->up[1] = v->r[2] * v->f[0] - v->r[0] * v->f[2]; v->up[2] = v->r[0] * v->f[1] - v->r[1] * v->f[0];
    v->fy = Hh * 0.5f / tanf(fov * 0.5f * 3.14159265f / 180); v->fx = v->fy; v->cx = W * 0.5f; v->cy = Hh * 0.5f;
}
static void sample1(int t, int l, float u, float v, float *o)
{
    int s = 128 >> l; u = u * s - 0.5f; v = v * s - 0.5f; int x0 = (int)floorf(u), y0 = (int)floorf(v); float fx = u - x0, fy = v - y0; const float *im = mip[t][l];
    int xa = x0 & (s - 1), xb = (x0 + 1) & (s - 1), ya = y0 & (s - 1), yb = (y0 + 1) & (s - 1);
    for (int k = 0; k < 4; k++) o[k] = (im[(ya * s + xa) * 4 + k] * (1 - fx) + im[(ya * s + xb) * 4 + k] * fx) * (1 - fy) + (im[(yb * s + xa) * 4 + k] * (1 - fx) + im[(yb * s + xb) * 4 + k] * fx) * fy;
}
static void sample(int t, float u, float v, float lod, float *o)
{
    if (!TMIP[t] || lod <= 0) { sample1(t, 0, u, v, o); return; }
    if (lod > 4) lod = 4;
    int a = (int)lod; float f = lod - a, q[4]; sample1(t, a, u, v, o); if (f > 0 && a < 4) { sample1(t, a + 1, u, v, q); for (int k = 0; k < 4; k++) o[k] += (q[k] - o[k]) * f; }
}
static int clip(const CV *in, int n, CV *out, float zn)
{
    int m = 0; for (int i = 0; i < n; i++) {
        const CV *a = &in[i], *b = &in[(i + 1) % n]; float da = a->z - zn, db = b->z - zn;
        if (da >= 0) out[m++] = *a;
        if ((da >= 0) != (db >= 0)) { float t = da / (da - db); const float *p = &a->x, *q = &b->x; float *o = &out[m++].x; for (int k = 0; k < 9; k++) o[k] = p[k] + (q[k] - p[k]) * t; }
    } return m;
}
typedef struct { long px; long drawn; } Cnt;
// mirror: reflected in y = mirror_y when mirror != 0. mode 0 shade, 1 id buffer
static long tri(View *V, int ti, int mirror, float my, int mode, const float *under, float time)
{
    const Mat *m = &M[TM[ti]]; CV a[8], b[8]; float w[3][3]; int fl = m->flags;
    for (int k = 0; k < 3; k++) {
        int vi = T[ti * 3 + (mirror ? 2 - k : k)]; const float *p = &P[vi * 3]; float d[3] = { p[0] - V->pos[0], (mirror ? 2 * my - p[1] : p[1]) - V->pos[1], p[2] - V->pos[2] };
        w[k][0] = p[0]; w[k][1] = p[1]; w[k][2] = p[2];
        a[k].x = dot3(d, V->r); a[k].y = dot3(d, V->up); a[k].z = dot3(d, V->f); a[k].u = UV[vi * 2]; a[k].v = UV[vi * 2 + 1];
        for (int c = 0; c < 4; c++) a[k].c[c] = C[vi * 4 + c];
        if (fl & (WATER | FLOOR)) {
            float cs = fabsf(d[1]) / sqrtf(dot3(d, d) + 1e-6f), q = 1 - cs, q2 = q * q, r = (fl & WATER) ? 0.02f + 0.98f * q2 * q2 * q : 0.05f + 0.45f * q2 * q2 * q + 0.05f * q; a[k].c[3] = (1 - r) * 128; }
        if (fl & SCC) { a[k].u += time * 0.0016f; a[k].v += time * 0.0007f; }
        if (fl & SCM) { a[k].u += time * 0.004f; a[k].v += time * 0.0013f; }
        if (fl & SCW) { a[k].u += time * 0.011f; a[k].v += time * 0.007f; }
    }
    float ex = a[1].x - a[0].x, ey = a[1].y - a[0].y, ez = a[1].z - a[0].z, gx = a[2].x - a[0].x, gy = a[2].y - a[0].y, gz = a[2].z - a[0].z;
    float nx = ey * gz - ez * gy, ny = ez * gx - ex * gz, nz = ex * gy - ey * gx;
    // front faces are counter-clockwise; right-handed view (right, up, forward) flips the sign of z
    if (!(fl & TWO) && nx * a[0].x + ny * a[0].y + nz * a[0].z <= 0) return 0;
    int n = clip(a, 3, b, 0.10f); if (n < 3) return 0;
    float uva = fabsf((a[1].u - a[0].u) * (a[2].v - a[0].v) - (a[2].u - a[0].u) * (a[1].v - a[0].v)) * 16384, wa = sqrtf(nx * nx + ny * ny + nz * nz), dens = sqrtf(uva / (wa + 1e-12f)) / V->fy;
    long px = 0; float sx[8], sy[8], iz[8];
    for (int i = 0; i < n; i++) { iz[i] = 1 / b[i].z; sx[i] = V->cx + V->fx * b[i].x * iz[i]; sy[i] = V->cy - V->fy * b[i].y * iz[i]; }
    for (int i = 1; i + 1 < n; i++) {
        int I[3] = { 0, i, i + 1 }; float x0 = sx[0], y0 = sy[0], x1 = sx[i], y1 = sy[i], x2 = sx[i + 1], y2 = sy[i + 1];
        float ar = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0); if (fabsf(ar) < 1e-7f) continue; float inv = 1 / ar;
        int xa = (int)ceilf(fminf(x0, fminf(x1, x2)) - 0.5f), xb = (int)floorf(fmaxf(x0, fmaxf(x1, x2)) - 0.5f), ya = (int)ceilf(fminf(y0, fminf(y1, y2)) - 0.5f), yb = (int)floorf(fmaxf(y0, fmaxf(y1, y2)) - 0.5f);
        if (xa < 0) xa = 0; if (ya < 0) ya = 0; if (xb > V->W - 1) xb = V->W - 1; if (yb > V->Hh - 1) yb = V->Hh - 1;
        for (int y = ya; y <= yb; y++) for (int x = xa; x <= xb; x++) {
            float qx = x + 0.5f, qy = y + 0.5f, w0 = ((x1 - qx) * (y2 - qy) - (x2 - qx) * (y1 - qy)) * inv, w1 = ((x2 - qx) * (y0 - qy) - (x0 - qx) * (y2 - qy)) * inv, w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;
            float q = iz[I[0]] * w0 + iz[I[1]] * w1 + iz[I[2]] * w2; size_t o = (size_t)y * V->W + x;
            if (q < V->zb[o]) continue;
            float t[4] = { 255, 255, 255, 128 };
            if (mode == 0 || (fl & CUT)) {
                float u = (b[I[0]].u * iz[I[0]] * w0 + b[I[1]].u * iz[I[1]] * w1 + b[I[2]].u * iz[I[2]] * w2) / q, vv = (b[I[0]].v * iz[I[0]] * w0 + b[I[1]].v * iz[I[1]] * w1 + b[I[2]].v * iz[I[2]] * w2) / q;
                sample(m->tex, u, vv, dens > 0 ? log2f(dens / q) : 0, t);
            }
            if ((fl & CUT) && t[3] < 64) continue;
            px++;
            if (mode == 1) { V->zb[o] = q; V->id[o] = ti; continue; }
            float col[3], al = (b[I[0]].c[3] * w0 + b[I[1]].c[3] * w1 + b[I[2]].c[3] * w2) * t[3] / 128; if (al > 255) al = 255;
            for (int k = 0; k < 3; k++) { col[k] = (b[I[0]].c[k] * w0 + b[I[1]].c[k] * w1 + b[I[2]].c[k] * w2) * t[k] / 128; if (col[k] > 255) col[k] = 255; }
            float A = al / 128, *p = &V->rgb[o * 3];
            if ((fl & FLOOR) && under) { for (int k = 0; k < 3; k++) p[k] = under[o * 3 + k] + (col[k] - under[o * 3 + k]) * A; }
            else if (fl & MUL) for (int k = 0; k < 3; k++) p[k] *= A;
            else if (fl & ADD) for (int k = 0; k < 3; k++) p[k] += col[k] * A;
            else if (fl & BLEND) for (int k = 0; k < 3; k++) p[k] += (col[k] - p[k]) * A;
            else for (int k = 0; k < 3; k++) p[k] = col[k];
            for (int k = 0; k < 3; k++) if (p[k] > 255) p[k] = 255;
            if (!(fl & (ADD | MUL))) V->zb[o] = q;
        }
    }
    (void)w; return px;
}
static int lod_ok(const View *V, int ti)
{
    const Mat *m = &M[TM[ti]];
    if (m->zone && hypotf(V->pos[0] - (room[0] + room[3]) / 2, V->pos[2] - (room[2] + room[5]) / 2) > 17.0f) return 0;
    if (m->mind <= 0 && m->maxd <= 0) return 1;
    float d = hypotf(TO[ti * 2] - V->pos[0], TO[ti * 2 + 1] - V->pos[2]); return !(m->maxd > 0 && d >= m->maxd) && !(m->mind > 0 && d < m->mind);
}
// projected rectangle of the triangle; 0 when outside the frustum
static int bbox(const View *V, const float *p3, int n, int mirror, float my, float *r)
{
    float x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9; int front = 0, behind = 0;
    for (int k = 0; k < n; k++) { const float *p = p3 + k * 3; float d[3] = { p[0] - V->pos[0], (mirror ? 2 * my - p[1] : p[1]) - V->pos[1], p[2] - V->pos[2] }, z = dot3(d, V->f), x = dot3(d, V->r), y = dot3(d, V->up);
        if (z > 0.1f) { front = 1; x = V->cx + V->fx * x / z; y = V->cy - V->fy * y / z; x0 = fminf(x0, x); x1 = fmaxf(x1, x); y0 = fminf(y0, y); y1 = fmaxf(y1, y); }
        else { behind = 1; if (x < 0) x0 = -1e9; else x1 = 1e9; if (y > 0) y0 = -1e9; else y1 = 1e9; } }
    if (!front) return 0;
    (void)behind; r[0] = x0; r[1] = y0; r[2] = x1; r[3] = y1; return x1 >= 0 && x0 <= V->W && y1 >= 0 && y0 <= V->Hh;
}
static void gettri(int ti, float *q) { for (int k = 0; k < 3; k++) memcpy(q + k * 3, &P[T[ti * 3 + k] * 3], 12); }
static int faces_cam(const View *V, int ti, int mirror, float my)
{
    if (M[TM[ti]].flags & TWO) return 1;
    const float *a = &P[T[ti * 3] * 3], *b = &P[T[ti * 3 + 1] * 3], *c = &P[T[ti * 3 + 2] * 3]; float e[3], g[3], d[3];
    for (int k = 0; k < 3; k++) { e[k] = b[k] - a[k]; g[k] = c[k] - a[k]; d[k] = V->pos[k] - a[k]; } if (mirror) d[1] = 2 * my - V->pos[1] - a[1];
    return (e[1] * g[2] - e[2] * g[1]) * d[0] + (e[2] * g[0] - e[0] * g[2]) * d[1] + (e[0] * g[1] - e[1] * g[0]) * d[2] > 0;
}
static int cmp_order(const void *a, const void *b) { int x = *(const int *)a, y = *(const int *)b, d = M[TM[x]].order - M[TM[y]].order; return d ? d : x - y; }
static void clear(View *V, float z) { for (int i = 0; i < V->W * V->Hh; i++) V->zb[i] = z; }

static void blurbuf(float *a, int w, int h, int R) {
    float *t = malloc(sizeof(float) * w * h * 3); for (int p = 0; p < 2; p++) { float *s = p ? t : a, *d = p ? a : t;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int k = 0; k < 3; k++) { float c = 0, ws = 0; for (int i = -R; i <= R; i++) { int xx = p ? x : x + i, yy = p ? y + i : y; if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue; float g = expf(-(i * i) * 2.5f / (R * R)); c += s[(yy * w + xx) * 3 + k] * g; ws += g; } d[(y * w + x) * 3 + k] = c / ws; } }
    free(t); }

int main(int argc, char **argv)
{
    if (argc < 5) return 1;
    int vis = !strcmp(argv[1], "vis"), post = argc > 5 && !strcmp(argv[5], "post");
    FILE *f = fopen(argv[2], "rb"); if (!f) { perror(argv[2]); return 1; } rd(H, 4, 8, f);
    P = malloc(12L * NV); UV = malloc(8L * NV); C = malloc(4L * NV); T = malloc(12L * NT); TM = malloc(4L * NT); TEX = malloc(65536L * NX); TMIP = malloc(NX); TO = malloc(8L * NT); M = malloc(sizeof(Mat) * NM); PO = malloc(60L * (NP + 1));
    rd(P, 12, NV, f); rd(UV, 8, NV, f); rd(C, 4, NV, f); rd(T, 12, NT, f); rd(TM, 4, NT, f); rd(TEX, 65536, NX, f); rd(TMIP, 1, NX, f); rd(TO, 8, NT, f); rd(M, sizeof(Mat), NM, f); rd(PO, 60, NP, f); rd(&floor_y, 4, 1, f); rd(room, 4, 6, f); rd(&ncls, 4, 1, f); rd(clsname, 24, ncls, f); fclose(f);
    for (uint32_t t = 0; t < NX; t++) for (int l = 0; l < 5; l++) { int s = 128 >> l; mip[t][l] = malloc(16L * s * s); if (!l) { for (int i = 0; i < 16384 * 4; i++) mip[t][0][i] = TEX[t * 65536L + i]; continue; }
        for (int y = 0; y < s; y++) for (int x = 0; x < s; x++) for (int k = 0; k < 4; k++) { const float *q = mip[t][l - 1]; int S2 = s * 2; mip[t][l][(y * s + x) * 4 + k] = 0.25f * (q[(y * 2 * S2 + x * 2) * 4 + k] + q[(y * 2 * S2 + x * 2 + 1) * 4 + k] + q[((y * 2 + 1) * S2 + x * 2) * 4 + k] + q[((y * 2 + 1) * S2 + x * 2 + 1) * 4 + k]); } }
    static float cam[4096][5]; static char nm[4096][48]; int nc = 0; f = fopen(argv[3], "r"); while (nc < 4096 && fscanf(f, "%47s %f %f %f %f %f", nm[nc], cam[nc], cam[nc] + 1, cam[nc] + 2, cam[nc] + 3, cam[nc] + 4) == 6) nc++; fclose(f);
    int *ord = malloc(4L * NT); for (uint32_t i = 0; i < NT; i++) ord[i] = i; qsort(ord, NT, 4, cmp_order);
    uint32_t *seen = calloc(NT * 2 + 2, 4);
    const int W = vis ? 960 : 640, Hh = vis ? 672 : 448; char (*line)[1024] = calloc(nc + 1, 1024);
    #pragma omp parallel for schedule(dynamic, 1)
    for (int ci = 0; ci < nc; ci++) {
        View V; setup(&V, W, Hh, vis ? 62 : 55, cam[ci]); size_t N = (size_t)W * Hh;
        V.rgb = calloc(N * 3, 4); V.zb = calloc(N, 4); V.id = malloc(4 * N); float q[9], r[4];
        if (vis) {
            // main ids; then where is water visible; then mirror ids there
            uint32_t *cnt = calloc(NT + 1, 4); memset(V.id, 255, 4 * N); clear(&V, 0);
            for (uint32_t i = 0; i < NT; i++) { const Mat *m = &M[TM[i]]; if (!(m->passes & PMAIN) || (m->flags & (BLEND | ADD | MUL | WATER)) || !lod_ok(&V, i)) continue; gettri(i, q); if (bbox(&V, q, 3, 0, 0, r)) tri(&V, i, 0, 0, 1, 0, 0); }
            for (size_t o = 0; o < N; o++) if (V.id[o] >= 0) cnt[V.id[o]]++;
            #pragma omp critical
            for (uint32_t i = 0; i < NT; i++) if (cnt[i] > seen[i]) seen[i] = cnt[i];
            uint8_t *wat = calloc(N, 1); memset(V.id, 255, 4 * N);
            for (uint32_t i = 0; i < NT; i++) if (M[TM[i]].flags & WATER) { gettri(i, q); if (bbox(&V, q, 3, 0, 0, r)) tri(&V, i, 0, 0, 1, 0, 0); }
            int any = 0; for (size_t o = 0; o < N; o++) if (V.id[o] >= 0) { wat[o] = 1; any = 1; }
            if (any) {
                memset(V.id, 255, 4 * N); clear(&V, 0); memset(cnt, 0, 4 * NT);
                for (uint32_t i = 0; i < NT; i++) { const Mat *m = &M[TM[i]]; if (!(m->passes & PLAKE) || (m->flags & (BLEND | ADD | MUL | WATER))) continue; gettri(i, q); if (bbox(&V, q, 3, 1, 0, r)) tri(&V, i, 1, 0, 1, 0, 0); }
                for (size_t o = 0; o < N; o++) if (wat[o] && V.id[o] >= 0) cnt[V.id[o]]++;
                #pragma omp critical
                for (uint32_t i = 0; i < NT; i++) if (cnt[i] > seen[NT + i]) seen[NT + i] = cnt[i];
            }
            free(cnt); free(wat); free(V.rgb); free(V.zb); free(V.id); continue;
        }
        int inside = V.pos[0] > room[0] && V.pos[0] < room[3] && V.pos[1] > room[1] && V.pos[1] < room[4] && V.pos[2] > room[2] && V.pos[2] < room[5];
        float pr[16][4]; int npv = 0; for (uint32_t i = 0; i < NP && npv < 16; i++) { float side = (V.pos[0] - PO[i][0]) * PO[i][12] + (V.pos[1] - PO[i][1]) * PO[i][13] + (V.pos[2] - PO[i][2]) * PO[i][14]; if ((side > 0) == inside) continue; if (!inside && hypotf(V.pos[0] - (room[0] + room[3]) / 2, V.pos[2] - (room[2] + room[5]) / 2) > 17.0f) continue; if (bbox(&V, PO[i], 4, 0, 0, pr[npv])) npv++; }
        uint8_t *tu = calloc(NX, 1), *tv = calloc(NX, 1); long tm = 0, tl = 0, tf = 0, fill = 0; int cc[64] = { 0 }, cl[64] = { 0 };
        for (int k = 0; k < 3; k++) for (size_t o = 0; o < N; o++) V.rgb[o * 3 + k] = 110;
        // zone culling as the engine does it: the other zone only shows through the portals' screen rectangles
        #define VISIBLE(i, mir) ({ const Mat *m_ = &M[TM[i]]; gettri(i, q); int ok_ = bbox(&V, q, 3, (mir) > 0, (mir) == 2 ? floor_y : 0, r); if (ok_ && m_->zone != inside) { int h_ = 0; for (int p_ = 0; p_ < npv; p_++) h_ |= r[2] >= pr[p_][0] && r[0] <= pr[p_][2] && r[3] >= pr[p_][1] && r[1] <= pr[p_][3]; ok_ = h_ || (mir == 2 && !inside && npv); } ok_; })
        long wpx = 0; { View W2 = V; W2.zb = calloc(N, 4); W2.id = malloc(4 * N); memset(W2.id, 255, 4 * N); for (uint32_t i = 0; i < NT; i++) { const Mat *m = &M[TM[i]]; if (!(m->passes & PMAIN) || (m->flags & (BLEND | ADD | MUL)) ) continue; if (lod_ok(&V, i) && VISIBLE(i, 0)) tri(&W2, i, 0, 0, 1, 0, 0); }
            memset(W2.id, 255, 4 * N); for (uint32_t i = 0; i < NT; i++) if ((M[TM[i]].flags & WATER) && VISIBLE(i, 0)) wpx += tri(&W2, i, 0, 0, 1, 0, 0); free(W2.zb); free(W2.id); }
        if (wpx > 0) for (uint32_t j = 0; j < NT; j++) { int i = ord[j]; if (!(M[TM[i]].passes & PLAKE) || !lod_ok(&V, i) || !VISIBLE(i, 1)) continue; tl++; cl[M[TM[i]].cls]++; if (faces_cam(&V, i, 1, 0)) tu[M[TM[i]].tex] = 1; long p = tri(&V, i, 1, 0, 0, 0, 3.0f); fill += p; if (p > 3) tv[M[TM[i]].tex] = 1; }
        clear(&V, 0);
        float *under = calloc(N * 3, 4);
        if (inside || npv) { float *keep = V.rgb; V.rgb = under; for (uint32_t j = 0; j < NT; j++) { int i = ord[j]; if (!(M[TM[i]].passes & PFLOOR) || !lod_ok(&V, i) || !VISIBLE(i, 2)) continue; tf++; if (faces_cam(&V, i, 1, floor_y)) tu[M[TM[i]].tex] = 1; long p = tri(&V, i, 1, floor_y, 0, 0, 3.0f); if (inside) fill += p; if (p > 3) tv[M[TM[i]].tex] = 1; } V.rgb = keep; clear(&V, 0); }
        for (uint32_t j = 0; j < NT; j++) { int i = ord[j]; if (!(M[TM[i]].passes & PMAIN) || !lod_ok(&V, i) || !VISIBLE(i, 0)) continue; tm++; cc[M[TM[i]].cls]++; if (faces_cam(&V, i, 0, 0)) tu[M[TM[i]].tex] = 1; long p = tri(&V, i, 0, 0, 0, under, 3.0f); fill += p; if (p > 3) tv[M[TM[i]].tex] = 1; }
        int nu = 0, nv = 0; for (uint32_t t = 0; t < NX; t++) { nu += tu[t]; nv += tv[t]; }
        char *L = line[ci]; int n = snprintf(L, 1024, "%-22s main %6ld lake %5ld floor %4ld  tex %3d (seen %3d) fill %.1fM |", nm[ci], tm, tl, tf, nu, nv, fill / 1e6);
        for (int k = 0; k < ncls; k++) if (cc[k] + cl[k] > 60 && n < 960) n += snprintf(L + n, 1024 - n, " %s %d", clsname[k], cc[k]), n += cl[k] ? snprintf(L + n, 1024 - n, "/%d", cl[k]) : 0;
        if (getenv("TEXLIST")) { n = snprintf(L, 1024, "%s", nm[ci]); for (uint32_t t = 0; t < NX && n < 1000; t++) if (tu[t]) n += snprintf(L + n, 1024 - n, " %u%s", t, tv[t] ? "" : "-"); }
        if (post) {       // stand-in for the engine's bloom and vignette
            int w = W / 4, h = Hh / 4; float *s = calloc(w * h * 3, 4);
            for (int y = 0; y < Hh; y++) for (int x = 0; x < W; x++) for (int k = 0; k < 3; k++) { float c = V.rgb[(y * W + x) * 3 + k]; c = c > 150 ? (c - 150) * 1.6f : 0; s[((y / 4) * w + x / 4) * 3 + k] += c / 16; }
            blurbuf(s, w, h, 9);
            for (int y = 0; y < Hh; y++) for (int x = 0; x < W; x++) { float sx = fminf(fmaxf((x + 0.5f) / 4 - 0.5f, 0), w - 1.001f), sy = fminf(fmaxf((y + 0.5f) / 4 - 0.5f, 0), h - 1.001f); int a = (int)sx, b = (int)sy; float fx = sx - a, fy = sy - b, dx = (x / (float)W - 0.5f) * 2, dy = (y / (float)Hh - 0.5f) * 2, d = (dx * dx + dy * dy) * 0.5f, vg = 1 - 0.36f * d * d;
                for (int k = 0; k < 3; k++) { float g = (s[(b * w + a) * 3 + k] * (1 - fx) + s[(b * w + a + 1) * 3 + k] * fx) * (1 - fy) + (s[((b + 1) * w + a) * 3 + k] * (1 - fx) + s[((b + 1) * w + a + 1) * 3 + k] * fx) * fy; float *p = &V.rgb[(y * W + x) * 3 + k]; *p = (*p + g * 0.42f) * vg; } }
            free(s);
        }
        char path[1200]; snprintf(path, sizeof path, "%s/%s.ppm", argv[4], nm[ci]); FILE *o = fopen(path, "wb"); if (o) { fprintf(o, "P6\n%d %d\n255\n", W, Hh); uint8_t *b = malloc(N * 3); for (size_t i = 0; i < N * 3; i++) { float c = V.rgb[i]; b[i] = c < 0 ? 0 : c > 255 ? 255 : (uint8_t)(c + 0.5f); } fwrite(b, 1, N * 3, o); fclose(o); free(b); }
        free(under); free(tu); free(tv); free(V.rgb); free(V.zb); free(V.id);
    }
    if (vis) { f = fopen(argv[4], "wb"); fwrite(seen, 4, NT * 2, f); fclose(f); } else for (int i = 0; i < nc; i++) puts(line[i]);
    return 0;
}
