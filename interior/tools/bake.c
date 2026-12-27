// Lightmap path tracer for the interior (offline, host only).
//   in : build/scene.bin (tools/build_scene.py)
//   out: build/light.bin  float RGB irradiance per page texel (npages x 128 x 128 x 3), plus a coverage mask
// Lighting: soft sun (jittered cone), sky + landscape seen through the window openings (portal sampling),
// emissive embers (area sampling), and N bounces of diffuse interreflection (irradiance gathering with
// cosine-weighted rays, looked up from the previous iteration), then a cross-tile-safe blur of the
// indirect term (denoise). Build: cc -O3 -fopenmp -o build/bake tools/bake.c -lm
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <omp.h>

#define PAGE 128
#define PAD 2

typedef struct { float x, y, z; } V3;
static inline V3 v(float x, float y, float z) { V3 r = { x, y, z }; return r; }
static inline V3 add(V3 a, V3 b) { return v(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline V3 sub(V3 a, V3 b) { return v(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 mul(V3 a, float s) { return v(a.x * s, a.y * s, a.z * s); }
static inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 cross(V3 a, V3 b) { return v(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline V3 norm(V3 a) { float l = sqrtf(dot(a, a)); return l > 0 ? mul(a, 1.0f / l) : a; }

typedef struct { V3 alb, emit; } Mat;
typedef struct { V3 o, u, v, n; uint32_t mat; int tile0, ntile; float lu2, lv2; } Face;
typedef struct { V3 a, b, c; uint32_t face; V3 e1, e2; } Tri;
typedef struct { uint32_t face, s0, s1, t0, t1, nu, nv, page, pxy; } Tile;
typedef struct { V3 o, u, v, n; } Portal;

static int ntri, nface, ntile, nportal, nmat, npage;
static V3 sun;
static Mat *mats; static Face *faces; static Tri *tris; static Tile *tiles; static Portal *portals;
static int *tile_by_face;     // tiles grouped by face

// ------------------------------------------------------------------ BVH
typedef struct { V3 lo, hi; int left, count; } Node;     // leaf: left = first tri index, count > 0
static Node *nodes; static int nnodes; static int *tri_idx;

static void bounds(int first, int count, V3 *lo, V3 *hi)
{
    *lo = v(1e30f, 1e30f, 1e30f); *hi = v(-1e30f, -1e30f, -1e30f);
    for (int i = first; i < first + count; i++) {
        const Tri *t = &tris[tri_idx[i]];
        V3 p[3] = { t->a, t->b, t->c };
        for (int k = 0; k < 3; k++) {
            if (p[k].x < lo->x) lo->x = p[k].x; if (p[k].y < lo->y) lo->y = p[k].y; if (p[k].z < lo->z) lo->z = p[k].z;
            if (p[k].x > hi->x) hi->x = p[k].x; if (p[k].y > hi->y) hi->y = p[k].y; if (p[k].z > hi->z) hi->z = p[k].z;
        }
    }
}

static float centroid(int ti, int axis)
{
    const Tri *t = &tris[ti];
    float c[3] = { t->a.x + t->b.x + t->c.x, t->a.y + t->b.y + t->c.y, t->a.z + t->b.z + t->c.z };
    return c[axis];
}

static int build(int first, int count)
{
    int ni = nnodes++;
    Node *n = &nodes[ni];
    bounds(first, count, &n->lo, &n->hi);
    if (count <= 4) { n->left = first; n->count = count; return ni; }
    V3 ext = sub(n->hi, n->lo);
    int axis = ext.x > ext.y ? (ext.x > ext.z ? 0 : 2) : (ext.y > ext.z ? 1 : 2);
    // median split by centroid
    for (int i = first; i < first + count; i++)          // insertion-free nth_element via simple sort (small scenes)
        for (int j = i + 1; j < first + count; j++)
            if (centroid(tri_idx[j], axis) < centroid(tri_idx[i], axis)) { int t = tri_idx[i]; tri_idx[i] = tri_idx[j]; tri_idx[j] = t; }
    int half = count / 2;
    int l = build(first, half);
    int r = build(first + half, count - half);
    (void)l;
    nodes[ni].left = r; nodes[ni].count = 0;              // internal: left child = ni + 1, right = r
    return ni;
}

static inline int aabb(const Node *n, V3 o, V3 inv, float tmax)
{
    float t0 = 0, t1 = tmax;
    float a = (n->lo.x - o.x) * inv.x, b = (n->hi.x - o.x) * inv.x; if (a > b) { float t = a; a = b; b = t; }
    t0 = a > t0 ? a : t0; t1 = b < t1 ? b : t1;
    a = (n->lo.y - o.y) * inv.y; b = (n->hi.y - o.y) * inv.y; if (a > b) { float t = a; a = b; b = t; }
    t0 = a > t0 ? a : t0; t1 = b < t1 ? b : t1;
    a = (n->lo.z - o.z) * inv.z; b = (n->hi.z - o.z) * inv.z; if (a > b) { float t = a; a = b; b = t; }
    t0 = a > t0 ? a : t0; t1 = b < t1 ? b : t1;
    return t0 <= t1;
}

// returns hit distance (or tmax) and the triangle in *hit
static float trace(V3 o, V3 d, float tmax, int *hit)
{
    V3 inv = v(1.0f / (fabsf(d.x) > 1e-12f ? d.x : 1e-12f), 1.0f / (fabsf(d.y) > 1e-12f ? d.y : 1e-12f), 1.0f / (fabsf(d.z) > 1e-12f ? d.z : 1e-12f));
    int stack[64], sp = 0; stack[sp++] = 0;
    float best = tmax; *hit = -1;
    while (sp) {
        int ni = stack[--sp];
        const Node *n = &nodes[ni];
        if (!aabb(n, o, inv, best)) continue;
        if (n->count) {
            for (int i = n->left; i < n->left + n->count; i++) {
                const Tri *t = &tris[tri_idx[i]];
                V3 p = cross(d, t->e2);
                float det = dot(t->e1, p);
                if (fabsf(det) < 1e-10f) continue;
                float id = 1.0f / det;
                V3 s = sub(o, t->a);
                float uu = dot(s, p) * id; if (uu < 0 || uu > 1) continue;
                V3 q = cross(s, t->e1);
                float vv = dot(d, q) * id; if (vv < 0 || uu + vv > 1) continue;
                float tt = dot(t->e2, q) * id;
                if (tt > 1e-4f && tt < best) { best = tt; *hit = tri_idx[i]; }
            }
        } else { stack[sp++] = ni + 1; stack[sp++] = n->left; }
    }
    return best;
}

// ------------------------------------------------------------------ random numbers (per thread)
static inline float rnd(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return (*s & 0xFFFFFF) / 16777216.0f; }

static void basis(V3 n, V3 *t, V3 *b)
{
    V3 a = fabsf(n.x) > 0.9f ? v(0, 1, 0) : v(1, 0, 0);
    *t = norm(cross(a, n)); *b = cross(n, *t);
}

// ------------------------------------------------------------------ exterior light
static const float SUN_E = 9.0f;          // sun irradiance at normal incidence
static V3 sky(V3 d)
{
    if (d.y < -0.02f) {      // sunlit landscape below the horizon (meadow + valley), dimmer further down
        float k = 0.55f + 0.45f * fminf(1, -d.y * 3);
        return mul(v(0.30f, 0.36f, 0.18f), 1.15f / k);
    }
    float h = fmaxf(d.y, 0.0f);
    V3 zen = v(0.22f, 0.40f, 0.95f), hor = v(0.85f, 0.88f, 0.92f);
    float t = powf(h, 0.45f);
    V3 c = add(mul(hor, 1 - t), mul(zen, t));
    float cs = dot(d, sun);                                   // warm glow around the low sun
    float glow = expf((cs - 1) * 9.0f) * 1.4f + expf((cs - 1) * 120.0f) * 3.0f;
    c = add(c, mul(v(1.0f, 0.78f, 0.50f), glow));
    if (d.y < 0.08f) {        // distant mountains along the horizon (darker, bluish)
        float m = 1 - d.y / 0.08f;
        c = add(mul(c, 1 - 0.45f * m), mul(v(0.38f, 0.44f, 0.55f), 0.45f * m));
    }
    return mul(c, 0.95f);
}

// ------------------------------------------------------------------ texel lookup
static float *E_cur, *E_prev, *E_dir;     // RGB per page texel
static uint8_t *mask;

static inline int texel_of(int fi, V3 q)
{
    const Face *f = &faces[fi];
    V3 r = sub(q, f->o);
    float s = dot(r, f->u) / f->lu2, t = dot(r, f->v) / f->lv2;
    if (s < 0) s = 0; if (s > 0.99999f) s = 0.99999f; if (t < 0) t = 0; if (t > 0.99999f) t = 0.99999f;
    for (int k = 0; k < f->ntile; k++) {
        const Tile *tl = &tiles[tile_by_face[f->tile0 + k]];
        int si = (int)(s * tl->nu), ti = (int)(t * tl->nv);
        if (si >= (int)tl->s0 && si < (int)tl->s1 && ti >= (int)tl->t0 && ti < (int)tl->t1) {
            int px = (tl->pxy & 0xFFFF) + si - tl->s0, py = (tl->pxy >> 16) + ti - tl->t0;
            return (tl->page * PAGE + py) * PAGE + px;
        }
    }
    return -1;
}

typedef struct { V3 p, n; int face; int idx; } Texel;
static Texel *texels; static int ntexel;

// ------------------------------------------------------------------ lighting terms
static V3 direct_light(const Texel *tx, uint32_t *rs)
{
    V3 E = v(0, 0, 0);
    V3 o = add(tx->p, mul(tx->n, 0.002f));
    // sun: jittered cone (soft penumbra), only light that escapes the room through an opening reaches here
    float cs = dot(tx->n, sun);
    if (cs > 0) {
        V3 t, b; basis(sun, &t, &b);
        const int NS = 24; int vis = 0;
        for (int i = 0; i < NS; i++) {
            float a = rnd(rs) * 6.2831853f, r = sqrtf(rnd(rs)) * 0.012f;
            V3 d = norm(add(sun, add(mul(t, cosf(a) * r), mul(b, sinf(a) * r))));
            int h; trace(o, d, 1e9f, &h);
            if (h < 0) vis++;
        }
        E = add(E, mul(v(1.0f, 0.90f, 0.76f), SUN_E * cs * vis / (float)NS));
    }
    // sky and landscape through each window opening (area sampling on the portal)
    for (int pi = 0; pi < nportal; pi++) {
        const Portal *P = &portals[pi];
        float A = sqrtf(dot(cross(P->u, P->v), cross(P->u, P->v)));
        const int G = 6;
        for (int a = 0; a < G; a++) for (int c = 0; c < G; c++) {
            V3 x = add(P->o, add(mul(P->u, (a + rnd(rs)) / G), mul(P->v, (c + rnd(rs)) / G)));
            V3 d = sub(x, o); float dist = sqrtf(dot(d, d)); d = mul(d, 1.0f / dist);
            float cn = dot(tx->n, d), cp = dot(d, P->n);
            if (cn <= 0 || cp <= 0) continue;
            int h; float th = trace(o, d, dist - 1e-3f, &h);
            (void)th;
            if (h >= 0) continue;
            V3 L = sky(d);
            E = add(E, mul(L, cn * cp * A / (dist * dist * G * G)));
        }
    }
    // emissive faces (embers)
    for (int fi = 0; fi < nface; fi++) {
        const Face *f = &faces[fi];
        V3 Le = mats[f->mat].emit;
        if (Le.x + Le.y + Le.z <= 0) continue;
        float A = sqrtf(f->lu2 * f->lv2);
        const int G = 3;
        for (int a = 0; a < G; a++) for (int c = 0; c < G; c++) {
            V3 x = add(f->o, add(mul(f->u, (a + rnd(rs)) / G), mul(f->v, (c + rnd(rs)) / G)));
            V3 d = sub(x, o); float dist = sqrtf(dot(d, d)); d = mul(d, 1.0f / dist);
            float cn = dot(tx->n, d), ce = -dot(d, f->n);
            if (cn <= 0 || ce <= 0) continue;
            int h; trace(o, d, dist - 2e-3f, &h);
            if (h >= 0 && tris[h].face != (uint32_t)fi) continue;
            E = add(E, mul(Le, cn * ce * A / (dist * dist * G * G)));
        }
    }
    return E;
}

static V3 gather(const Texel *tx, uint32_t *rs, int nrays)
{
    V3 t, b; basis(tx->n, &t, &b);
    V3 o = add(tx->p, mul(tx->n, 0.002f));
    V3 acc = v(0, 0, 0);
    int sq = (int)sqrtf((float)nrays);
    for (int i = 0; i < sq; i++) for (int j = 0; j < sq; j++) {       // stratified cosine-weighted
        float u1 = (i + rnd(rs)) / sq, u2 = (j + rnd(rs)) / sq;
        float r = sqrtf(u1), a = 6.2831853f * u2;
        V3 d = add(add(mul(t, r * cosf(a)), mul(b, r * sinf(a))), mul(tx->n, sqrtf(1 - u1)));
        int h; float hd = trace(o, d, 1e9f, &h);
        if (h < 0) continue;                          // escaped: sky is handled by portal sampling
        const Face *f = &faces[tris[h].face];
        if (dot(d, f->n) > 0) continue;               // hit a back face (inside an object): black
        float dist = hd;
        V3 q = add(o, mul(d, dist));
        int ti = texel_of(tris[h].face, q);
        if (ti < 0) continue;
        V3 Ein = v(E_prev[ti * 3], E_prev[ti * 3 + 1], E_prev[ti * 3 + 2]);
        V3 al = mats[f->mat].alb;
        acc = add(acc, v(al.x * Ein.x, al.y * Ein.y, al.z * Ein.z));   // radiance * pi (albedo/pi * E * pi)
    }
    return mul(acc, 1.0f / (sq * sq));                // E = pi * mean(L) = mean(albedo * E_hit)
}

// ------------------------------------------------------------------ main
static void *readall(const char *path, long *sz)
{
    FILE *f = fopen(path, "rb"); if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END); *sz = ftell(f); fseek(f, 0, SEEK_SET);
    void *b = malloc(*sz); if (fread(b, 1, *sz, f) != (size_t)*sz) exit(1); fclose(f); return b;
}

int main(int argc, char **argv)
{
    const char *in = argc > 1 ? argv[1] : "build/scene.bin", *out = argc > 2 ? argv[2] : "build/light.bin";
    int quality = argc > 3 ? atoi(argv[3]) : 2;      // 1 = preview, 2 = final
    long sz; uint8_t *b = readall(in, &sz), *p = b;
    if (memcmp(p, "SCN1", 4)) { fprintf(stderr, "bad scene\n"); return 1; }
    uint32_t hdr[6]; memcpy(hdr, p + 4, 24); p += 28;
    ntri = hdr[0]; nface = hdr[1]; ntile = hdr[2]; nportal = hdr[3]; nmat = hdr[4]; npage = hdr[5];
    memcpy(&sun, p, 12); p += 12;
    mats = calloc(nmat, sizeof(Mat)); faces = calloc(nface, sizeof(Face)); tris = calloc(ntri, sizeof(Tri));
    tiles = calloc(ntile, sizeof(Tile)); portals = calloc(nportal, sizeof(Portal));
    for (int i = 0; i < nmat; i++) { memcpy(&mats[i].alb, p, 12); memcpy(&mats[i].emit, p + 12, 12); p += 24; }
    for (int i = 0; i < nface; i++) {
        memcpy(&faces[i].o, p, 12); memcpy(&faces[i].u, p + 12, 12); memcpy(&faces[i].v, p + 24, 12); memcpy(&faces[i].n, p + 36, 12);
        memcpy(&faces[i].mat, p + 48, 4); p += 52;
        faces[i].lu2 = dot(faces[i].u, faces[i].u); faces[i].lv2 = dot(faces[i].v, faces[i].v);
    }
    for (int i = 0; i < ntri; i++) {
        memcpy(&tris[i].a, p, 12); memcpy(&tris[i].b, p + 12, 12); memcpy(&tris[i].c, p + 24, 12); memcpy(&tris[i].face, p + 36, 4); p += 40;
        tris[i].e1 = sub(tris[i].b, tris[i].a); tris[i].e2 = sub(tris[i].c, tris[i].a);
    }
    for (int i = 0; i < ntile; i++) { memcpy(&tiles[i], p, 36); p += 36; }
    for (int i = 0; i < nportal; i++) { memcpy(&portals[i], p, 48); p += 48; }
    // tiles grouped by face
    tile_by_face = malloc(sizeof(int) * ntile);
    { int k = 0; for (int f = 0; f < nface; f++) { faces[f].tile0 = k; for (int t = 0; t < ntile; t++) if ((int)tiles[t].face == f) tile_by_face[k++] = t; faces[f].ntile = k - faces[f].tile0; } }
    // BVH
    tri_idx = malloc(sizeof(int) * ntri); for (int i = 0; i < ntri; i++) tri_idx[i] = i;
    nodes = malloc(sizeof(Node) * ntri * 2); nnodes = 0; build(0, ntri);
    // texels (including padding, which clamps to the face so filtering across tile edges is seamless)
    size_t ptex = (size_t)npage * PAGE * PAGE;
    E_cur = calloc(ptex * 3, sizeof(float)); E_prev = calloc(ptex * 3, sizeof(float)); E_dir = calloc(ptex * 3, sizeof(float));
    mask = calloc(ptex, 1);
    texels = malloc(sizeof(Texel) * ptex); ntexel = 0;
    for (int ti = 0; ti < ntile; ti++) {
        const Tile *tl = &tiles[ti]; const Face *f = &faces[tl->face];
        int w = tl->s1 - tl->s0, h = tl->t1 - tl->t0, px = tl->pxy & 0xFFFF, py = tl->pxy >> 16;
        for (int j = -PAD; j < h + PAD; j++) for (int i = -PAD; i < w + PAD; i++) {
            float s = (tl->s0 + i + 0.5f) / tl->nu, t = (tl->t0 + j + 0.5f) / tl->nv;
            float sm = 0.5f / tl->nu, tm = 0.5f / tl->nv;
            if (s < sm) s = sm; if (s > 1 - sm) s = 1 - sm; if (t < tm) t = tm; if (t > 1 - tm) t = 1 - tm;
            Texel *tx = &texels[ntexel++];
            tx->p = add(f->o, add(mul(f->u, s), mul(f->v, t))); tx->n = f->n; tx->face = tl->face;
            tx->idx = (tl->page * PAGE + py + j) * PAGE + px + i;
            mask[tx->idx] = (i >= 0 && j >= 0 && i < w && j < h) ? 2 : 1;
        }
    }
    fprintf(stderr, "bake: %d tris, %d faces, %d tiles, %d pages, %d texels, %d threads\n", ntri, nface, ntile, npage, ntexel, omp_get_max_threads());
    double t0 = omp_get_wtime();
    #pragma omp parallel for schedule(dynamic, 256)
    for (int i = 0; i < ntexel; i++) {
        uint32_t rs = 0x9E3779B9u ^ (uint32_t)(i * 2654435761u); if (!rs) rs = 1;
        V3 E = direct_light(&texels[i], &rs);
        int k = texels[i].idx * 3;
        E_dir[k] = E.x; E_dir[k + 1] = E.y; E_dir[k + 2] = E.z;
    }
    fprintf(stderr, "  direct %.1fs\n", omp_get_wtime() - t0);
    memcpy(E_prev, E_dir, ptex * 3 * sizeof(float));
    int bounces = 3, rays = quality >= 2 ? 144 : 36;
    float *E_ind = calloc(ptex * 3, sizeof(float));
    for (int bnc = 0; bnc < bounces; bnc++) {
        double t1 = omp_get_wtime();
        int nr = bnc == bounces - 1 ? rays : rays / 2;
        #pragma omp parallel for schedule(dynamic, 256)
        for (int i = 0; i < ntexel; i++) {
            uint32_t rs = 0x85EBCA6Bu ^ (uint32_t)((i + 7919 * (bnc + 1)) * 2246822519u); if (!rs) rs = 1;
            V3 g = gather(&texels[i], &rs, nr);
            int k = texels[i].idx * 3;
            E_ind[k] = g.x; E_ind[k + 1] = g.y; E_ind[k + 2] = g.z;
        }
        // denoise the indirect term: separable blur within each tile (padding included, tiles are planar)
        float *tmp = calloc(ptex * 3, sizeof(float));
        const int R = 3;
        for (int pass = 0; pass < 2; pass++) {
            float *src = pass ? tmp : E_ind, *dst = pass ? E_ind : tmp;
            #pragma omp parallel for
            for (int ti = 0; ti < ntile; ti++) {
                const Tile *tl = &tiles[ti];
                int w = tl->s1 - tl->s0 + 2 * PAD, h = tl->t1 - tl->t0 + 2 * PAD;
                int x0 = (tl->pxy & 0xFFFF) - PAD, y0 = (tl->pxy >> 16) - PAD;
                for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
                    float acc[3] = { 0, 0, 0 }, ws = 0;
                    for (int k = -R; k <= R; k++) {
                        int ii = pass ? i : i + k, jj = pass ? j + k : j;
                        if (ii < 0 || jj < 0 || ii >= w || jj >= h) continue;
                        float wt = expf(-(k * k) / (2.0f * 1.6f * 1.6f));
                        int q = ((tl->page * PAGE + y0 + jj) * PAGE + x0 + ii) * 3;
                        acc[0] += src[q] * wt; acc[1] += src[q + 1] * wt; acc[2] += src[q + 2] * wt; ws += wt;
                    }
                    int q = ((tl->page * PAGE + y0 + j) * PAGE + x0 + i) * 3;
                    dst[q] = acc[0] / ws; dst[q + 1] = acc[1] / ws; dst[q + 2] = acc[2] / ws;
                }
            }
        }
        free(tmp);
        for (size_t q = 0; q < ptex * 3; q++) E_prev[q] = E_dir[q] + E_ind[q];
        fprintf(stderr, "  bounce %d (%d rays) %.1fs\n", bnc + 1, nr, omp_get_wtime() - t1);
    }
    FILE *f = fopen(out, "wb");
    uint32_t h2[2] = { (uint32_t)npage, PAGE };
    fwrite("LMP1", 1, 4, f); fwrite(h2, 4, 2, f);
    fwrite(E_prev, sizeof(float), ptex * 3, f);
    fwrite(E_dir, sizeof(float), ptex * 3, f);
    fwrite(mask, 1, ptex, f);
    fclose(f);
    fprintf(stderr, "done %.1fs\n", omp_get_wtime() - t0);
    return 0;
}
