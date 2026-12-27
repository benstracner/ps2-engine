// Outdoor light baker (offline, host only): irradiance at arbitrary sample points.
//   in : build/bake_in.bin  (tools/build_lake.py): triangles + per-triangle albedo, sample points, sun, sky params
//   out: build/bake_out.bin float RGB irradiance per sample
// Per sample: soft sun (jittered cone, shadow rays), sky dome (cosine-weighted rays that escape), one bounce of
// sunlit + skylit terrain (next-event estimation at the hit), and for foliage samples light transmitted from
// behind (two-sided leaves glow when backlit). Build: cc -O3 -fopenmp -o build/bake tools/bake.c -lm
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <omp.h>

typedef struct { float x, y, z; } V3;
static inline V3 v(float x, float y, float z) { V3 r = { x, y, z }; return r; }
static inline V3 add(V3 a, V3 b) { return v(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline V3 sub(V3 a, V3 b) { return v(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 mul(V3 a, float s) { return v(a.x * s, a.y * s, a.z * s); }
static inline V3 mulv(V3 a, V3 b) { return v(a.x * b.x, a.y * b.y, a.z * b.z); }
static inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 cross(V3 a, V3 b) { return v(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline V3 norm(V3 a) { float l = sqrtf(dot(a, a)); return l > 0 ? mul(a, 1.0f / l) : a; }

typedef struct { V3 a, e1, e2, n; V3 alb; } Tri;
typedef struct { V3 p, n; uint32_t kind; } Sample;      // kind bit0: foliage (two-sided), bit1: skip bounce
static Tri *tris; static int ntri;
static Sample *smp; static int nsmp;
static V3 sun, sun_col; static float sun_e, sky_scale;

// ------------------------------------------------------------------ BVH (median split via qsort)
typedef struct { V3 lo, hi; int left, count; } Node;
static Node *nodes; static int nnodes; static int *idx; static float *cen; static int sort_axis;

static int cmp_axis(const void *a, const void *b)
{
    float ca = cen[*(const int *)a * 3 + sort_axis], cb = cen[*(const int *)b * 3 + sort_axis];
    return ca < cb ? -1 : ca > cb;
}

static int build(int first, int count)
{
    int ni = nnodes++;
    Node *n = &nodes[ni];
    V3 lo = v(1e30f, 1e30f, 1e30f), hi = v(-1e30f, -1e30f, -1e30f);
    for (int i = first; i < first + count; i++) {
        const Tri *t = &tris[idx[i]];
        V3 p[3] = { t->a, add(t->a, t->e1), add(t->a, t->e2) };
        for (int k = 0; k < 3; k++) {
            lo.x = fminf(lo.x, p[k].x); lo.y = fminf(lo.y, p[k].y); lo.z = fminf(lo.z, p[k].z);
            hi.x = fmaxf(hi.x, p[k].x); hi.y = fmaxf(hi.y, p[k].y); hi.z = fmaxf(hi.z, p[k].z);
        }
    }
    n->lo = lo; n->hi = hi;
    if (count <= 4) { n->left = first; n->count = count; return ni; }
    V3 e = sub(hi, lo);
    sort_axis = e.x > e.y ? (e.x > e.z ? 0 : 2) : (e.y > e.z ? 1 : 2);
    qsort(idx + first, count, sizeof(int), cmp_axis);
    int half = count / 2;
    build(first, half);
    int r = build(first + half, count - half);
    nodes[ni].left = r; nodes[ni].count = 0;
    return ni;
}

static inline int aabb(const Node *n, V3 o, V3 inv, float tmax)
{
    float t0 = 0, t1 = tmax, a, b;
    a = (n->lo.x - o.x) * inv.x; b = (n->hi.x - o.x) * inv.x; if (a > b) { float t = a; a = b; b = t; } t0 = fmaxf(t0, a); t1 = fminf(t1, b);
    a = (n->lo.y - o.y) * inv.y; b = (n->hi.y - o.y) * inv.y; if (a > b) { float t = a; a = b; b = t; } t0 = fmaxf(t0, a); t1 = fminf(t1, b);
    a = (n->lo.z - o.z) * inv.z; b = (n->hi.z - o.z) * inv.z; if (a > b) { float t = a; a = b; b = t; } t0 = fmaxf(t0, a); t1 = fminf(t1, b);
    return t0 <= t1;
}

static float trace(V3 o, V3 d, float tmax, int *hit, int any)
{
    V3 inv = v(1.0f / (fabsf(d.x) > 1e-12f ? d.x : 1e-12f), 1.0f / (fabsf(d.y) > 1e-12f ? d.y : 1e-12f), 1.0f / (fabsf(d.z) > 1e-12f ? d.z : 1e-12f));
    int stack[96], sp = 0; stack[sp++] = 0;
    float best = tmax; *hit = -1;
    while (sp) {
        const Node *n = &nodes[stack[--sp]];
        if (!aabb(n, o, inv, best)) continue;
        if (n->count) {
            for (int i = n->left; i < n->left + n->count; i++) {
                const Tri *t = &tris[idx[i]];
                V3 p = cross(d, t->e2);
                float det = dot(t->e1, p);
                if (fabsf(det) < 1e-12f) continue;
                float id = 1.0f / det;
                V3 s = sub(o, t->a);
                float uu = dot(s, p) * id; if (uu < 0 || uu > 1) continue;
                V3 q = cross(s, t->e1);
                float vv = dot(d, q) * id; if (vv < 0 || uu + vv > 1) continue;
                float tt = dot(t->e2, q) * id;
                if (tt > 1e-3f && tt < best) { best = tt; *hit = idx[i]; if (any) return best; }
            }
        } else { int ni = (int)(n - nodes); stack[sp++] = ni + 1; stack[sp++] = n->left; }
    }
    return best;
}

static inline float rnd(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return (*s & 0xFFFFFF) / 16777216.0f; }
static void basis(V3 n, V3 *t, V3 *b) { V3 a = fabsf(n.x) > 0.9f ? v(0, 1, 0) : v(1, 0, 0); *t = norm(cross(a, n)); *b = cross(n, *t); }

// ------------------------------------------------------------------ golden-hour sky (must match tools/sky.py)
static V3 sky(V3 d)
{
    float h = d.y;
    if (h < 0) {     // below the horizon: dim warm ground bounce / water
        return mul(v(0.10f, 0.10f, 0.11f), sky_scale);
    }
    V3 sh = norm(v(sun.x, 0, sun.z)), dh = norm(v(d.x, 0, d.z));
    float az = 0.5f + 0.5f * dot(sh, dh); az = az * az;
    V3 hor = add(mul(v(1.00f, 0.60f, 0.36f), az), mul(v(0.52f, 0.52f, 0.70f), 1 - az));
    V3 zen = v(0.16f, 0.30f, 0.62f);
    float t = powf(h, 0.42f);
    V3 c = add(mul(hor, 1 - t), mul(zen, t));
    float cs = dot(d, sun);
    c = add(c, mul(v(1.0f, 0.62f, 0.30f), expf((cs - 1) * 10.0f) * 1.6f + expf((cs - 1) * 180.0f) * 6.0f));
    return mul(c, sky_scale);
}

static int sun_visible(V3 o, uint32_t *rs)
{
    V3 t, b; basis(sun, &t, &b);
    float a = rnd(rs) * 6.2831853f, r = sqrtf(rnd(rs)) * 0.010f;
    V3 d = norm(add(sun, add(mul(t, cosf(a) * r), mul(b, sinf(a) * r))));
    int h; trace(o, d, 1e9f, &h, 1);
    return h < 0;
}

static V3 irradiance(const Sample *s, uint32_t *rs, int nsun, int ngather)
{
    V3 E = v(0, 0, 0);
    int foliage = s->kind & 1;
    V3 n = s->n;
    V3 o = add(s->p, mul(n, 0.03f));
    // sun
    float cs = dot(n, sun);
    if (foliage) cs = cs > 0 ? cs : -cs * ((s->kind & 4) ? 0.12f : 0.55f);   // grass glows when backlit; dense conifers barely
    if (cs > 0) {
        V3 oo = foliage && dot(n, sun) < 0 ? add(s->p, mul(n, -0.03f)) : o;
        int vis = 0;
        for (int i = 0; i < nsun; i++) vis += sun_visible(oo, rs);
        E = add(E, mul(sun_col, sun_e * cs * vis / (float)nsun));
    }
    // sky + one bounce (cosine-weighted gather)
    V3 t, b; basis(n, &t, &b);
    int sq = (int)sqrtf((float)ngather);
    V3 acc = v(0, 0, 0);
    for (int i = 0; i < sq; i++) for (int j = 0; j < sq; j++) {
        float u1 = (i + rnd(rs)) / sq, u2 = (j + rnd(rs)) / sq;
        float r = sqrtf(u1), a = 6.2831853f * u2;
        V3 d = add(add(mul(t, r * cosf(a)), mul(b, r * sinf(a))), mul(n, sqrtf(1 - u1)));
        int h; float dist = trace(o, d, 1e9f, &h, 0);
        if (h < 0) { acc = add(acc, mul(sky(d), 3.14159265f)); continue; }      // pi * L
        if (s->kind & 2) continue;
        const Tri *tr = &tris[h];
        V3 q = add(o, mul(d, dist));
        V3 nq = tr->n; if (dot(nq, d) > 0) nq = mul(nq, -1.0f);
        float c2 = dot(nq, sun);
        V3 Eq = v(0, 0, 0);
        if (c2 > 0 && sun_visible(add(q, mul(nq, 0.03f)), rs)) Eq = mul(sun_col, sun_e * c2);
        Eq = add(Eq, mul(v(0.32f, 0.36f, 0.52f), sky_scale * 1.6f * (0.5f + 0.5f * nq.y)));     // rough sky term at the hit
        acc = add(acc, mulv(tr->alb, Eq));        // albedo * E   (= pi * radiance)
    }
    E = add(E, mul(acc, 1.0f / (sq * sq)));       // E = pi * mean(L) over cosine-weighted directions
    return E;
}

int main(int argc, char **argv)
{
    const char *in = argc > 1 ? argv[1] : "build/bake_in.bin", *out = argc > 2 ? argv[2] : "build/bake_out.bin";
    int quality = argc > 3 ? atoi(argv[3]) : 2;
    FILE *f = fopen(in, "rb"); if (!f) { perror(in); return 1; }
    char magic[4]; uint32_t hdr[2];
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "OBK1", 4) || fread(hdr, 4, 2, f) != 2) { fprintf(stderr, "bad input\n"); return 1; }
    ntri = hdr[0]; nsmp = hdr[1];
    float params[8];
    if (fread(params, 4, 8, f) != 8) return 1;
    sun = norm(v(params[0], params[1], params[2])); sun_col = v(params[3], params[4], params[5]); sun_e = params[6]; sky_scale = params[7];
    tris = malloc(sizeof(Tri) * ntri);
    for (int i = 0; i < ntri; i++) {
        float d[12]; if (fread(d, 4, 12, f) != 12) return 1;
        V3 a = v(d[0], d[1], d[2]), b = v(d[3], d[4], d[5]), c = v(d[6], d[7], d[8]);
        tris[i].a = a; tris[i].e1 = sub(b, a); tris[i].e2 = sub(c, a); tris[i].n = norm(cross(tris[i].e1, tris[i].e2));
        tris[i].alb = v(d[9], d[10], d[11]);
    }
    smp = malloc(sizeof(Sample) * nsmp);
    for (int i = 0; i < nsmp; i++) {
        float d[6]; uint32_t k; if (fread(d, 4, 6, f) != 6 || fread(&k, 4, 1, f) != 1) return 1;
        smp[i].p = v(d[0], d[1], d[2]); smp[i].n = norm(v(d[3], d[4], d[5])); smp[i].kind = k;
    }
    fclose(f);
    idx = malloc(sizeof(int) * ntri); cen = malloc(sizeof(float) * 3 * ntri);
    for (int i = 0; i < ntri; i++) {
        idx[i] = i;
        cen[i * 3] = tris[i].a.x + (tris[i].e1.x + tris[i].e2.x) / 3; cen[i * 3 + 1] = tris[i].a.y + (tris[i].e1.y + tris[i].e2.y) / 3;
        cen[i * 3 + 2] = tris[i].a.z + (tris[i].e1.z + tris[i].e2.z) / 3;
    }
    nodes = malloc(sizeof(Node) * ntri * 2 + 16); nnodes = 0; build(0, ntri);
    fprintf(stderr, "bake: %d tris (%d nodes), %d samples, %d threads\n", ntri, nnodes, nsmp, omp_get_max_threads());
    float *E = malloc(sizeof(float) * 3 * nsmp);
    int nsun = quality >= 2 ? 16 : 6, ngather = quality >= 2 ? 100 : 25;
    double t0 = omp_get_wtime();
    #pragma omp parallel for schedule(dynamic, 512)
    for (int i = 0; i < nsmp; i++) {
        uint32_t rs = 0x9E3779B9u ^ (uint32_t)(i * 2654435761u); if (!rs) rs = 1;
        V3 e = irradiance(&smp[i], &rs, nsun, ngather);
        E[i * 3] = e.x; E[i * 3 + 1] = e.y; E[i * 3 + 2] = e.z;
    }
    fprintf(stderr, "  %.1fs\n", omp_get_wtime() - t0);
    f = fopen(out, "wb"); fwrite("OBK1", 1, 4, f); fwrite(&nsmp, 4, 1, f); fwrite(E, 4, 3 * nsmp, f); fclose(f);
    return 0;
}
