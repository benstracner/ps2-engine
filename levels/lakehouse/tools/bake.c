// Path tracer for the lakehouse level (offline, host only): one light for the room, the cabin and the shore.
//   bake in.bin out.bin quality(1|2)          input written by tools/build_scene.py, layout: see main()
// Lit things:
//   faces    parallelograms with lightmap charts (room, cabin, jetty); they also act as textured light bouncers
//   samples  arbitrary points (shore lightmap texels, vertices, foliage)
//   rays     radiance along a ray (far-away window cards)
//   probes   SH L1 irradiance in free space + sun visibility
// Light: soft low sun, its reflection off the lake, analytic golden-hour sky, embers / candles / lantern (area
// sampled), sky and landscape through the window and door openings (portal sampled), three bounces.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <omp.h>
#define PAGE 128
#define PAD 2
#define PI 3.14159265f

typedef struct { float x, y, z; } V3;
static inline V3 v(float x, float y, float z) { V3 r = { x, y, z }; return r; }
static inline V3 add(V3 a, V3 b) { return v(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline V3 sub(V3 a, V3 b) { return v(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 mul(V3 a, float s) { return v(a.x * s, a.y * s, a.z * s); }
static inline V3 mulv(V3 a, V3 b) { return v(a.x * b.x, a.y * b.y, a.z * b.z); }
static inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 cross(V3 a, V3 b) { return v(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline V3 norm(V3 a) { float l = sqrtf(dot(a, a)); return l > 0 ? mul(a, 1.0f / l) : a; }

typedef struct { V3 a, e1, e2, n, alb; int32_t face, obj; uint32_t flags; } Tri;       // flags bit0: tree cone (lets a little light through)
typedef struct { V3 o, u, v, n, alb, emit; uint32_t zone; float lu2, lv2; int tile0, nt; } Face;
typedef struct { uint32_t face, s0, s1, t0, t1, nu, nv, page, pxy; } Tile;
typedef struct { V3 o, u, v, n; } Portal;
typedef struct { V3 p, n; int32_t obj; uint32_t kind; } Sample;       // kind bit0 foliage (two-sided), bit1 skip bounce, bit2 dense conifer
typedef struct { V3 p; uint32_t zone; } Probe;
static uint32_t H_[10];
#define ntri ((int)H_[0])
#define nface ((int)H_[1])
#define ntile ((int)H_[2])
#define nportal ((int)H_[3])
#define npage ((int)H_[4])
#define nsmp ((int)H_[5])
#define nray ((int)H_[6])
#define nprobe ((int)H_[7])
static float params[9]; static V3 sun, sun_w, sun_col; static float sun_e, sky_scale, water_f;
static Tri *tris; static Face *faces; static Tile *tiles; static Portal *portals; static Sample *smp; static float *rays; static Probe *probes;
static int *tile_by_face, *emitters, nemit;

// ------------------------------------------------------------------ BVH (median split)
typedef struct { V3 lo, hi; int left, count; } Node;
static Node *nodes; static int nnodes; static int *idx; static float *cen; static int sort_axis;
static int cmp_axis(const void *a, const void *b)
{
    float x = cen[*(const int *)a * 3 + sort_axis], y = cen[*(const int *)b * 3 + sort_axis];
    return x < y ? -1 : (x > y ? 1 : *(const int *)a - *(const int *)b);
}
static int build(int first, int count)
{
    int ni = nnodes++; Node *n = &nodes[ni];
    V3 lo = v(1e30f, 1e30f, 1e30f), hi = v(-1e30f, -1e30f, -1e30f), cl = lo, ch = hi;
    for (int i = first; i < first + count; i++) {
        const Tri *t = &tris[idx[i]]; V3 p[3] = { t->a, add(t->a, t->e1), add(t->a, t->e2) };
        for (int k = 0; k < 3; k++) {
            lo.x = fminf(lo.x, p[k].x); lo.y = fminf(lo.y, p[k].y); lo.z = fminf(lo.z, p[k].z);
            hi.x = fmaxf(hi.x, p[k].x); hi.y = fmaxf(hi.y, p[k].y); hi.z = fmaxf(hi.z, p[k].z);
        }
        const float *c = &cen[idx[i] * 3];
        cl.x = fminf(cl.x, c[0]); cl.y = fminf(cl.y, c[1]); cl.z = fminf(cl.z, c[2]); ch.x = fmaxf(ch.x, c[0]); ch.y = fmaxf(ch.y, c[1]); ch.z = fmaxf(ch.z, c[2]);
    }
    n->lo = lo; n->hi = hi;
    if (count <= 4) { n->left = first; n->count = count; return ni; }
    V3 e = sub(ch, cl); int ax = e.x > e.y ? (e.x > e.z ? 0 : 2) : (e.y > e.z ? 1 : 2);
    sort_axis = ax; qsort(idx + first, count, sizeof(int), cmp_axis);
    int half = count / 2;
    if (count > 32) {          // move the split to the centroid middle when that is not too lopsided (tighter boxes)
        float mid = ax == 0 ? (cl.x + ch.x) / 2 : ax == 1 ? (cl.y + ch.y) / 2 : (cl.z + ch.z) / 2; int k = 0;
        while (k < count && cen[idx[first + k] * 3 + ax] < mid) k++;
        if (k > count / 12 && k < count - count / 12) half = k;
    }
    build(first, half); int r = build(first + half, count - half);
    nodes[ni].left = r; nodes[ni].count = 0; return ni;
}
static inline int aabb(const Node *n, V3 o, V3 inv, float tmax)
{
    float a = (n->lo.x - o.x) * inv.x, b = (n->hi.x - o.x) * inv.x, t0 = fmaxf(0, fminf(a, b)), t1 = fminf(tmax, fmaxf(a, b));
    a = (n->lo.y - o.y) * inv.y; b = (n->hi.y - o.y) * inv.y; t0 = fmaxf(t0, fminf(a, b)); t1 = fminf(t1, fmaxf(a, b));
    a = (n->lo.z - o.z) * inv.z; b = (n->hi.z - o.z) * inv.z; t0 = fmaxf(t0, fminf(a, b)); t1 = fminf(t1, fmaxf(a, b));
    return t0 <= t1;
}
// skip: object whose own cone is ignored; thru: this ray passes through tree cones
static float trace(V3 o, V3 d, float tmax, int *hit, int any, int skip, int thru)
{
    V3 inv = v(1.0f / (fabsf(d.x) > 1e-12f ? d.x : 1e-12f), 1.0f / (fabsf(d.y) > 1e-12f ? d.y : 1e-12f), 1.0f / (fabsf(d.z) > 1e-12f ? d.z : 1e-12f));
    int stack[96], sp = 0; stack[sp++] = 0; float best = tmax; *hit = -1;
    while (sp) {
        int ni = stack[--sp]; const Node *n = &nodes[ni];
        if (!aabb(n, o, inv, best)) continue;
        if (!n->count) { stack[sp++] = ni + 1; stack[sp++] = n->left; continue; }
        for (int i = n->left; i < n->left + n->count; i++) {
            const Tri *t = &tris[idx[i]];
            if ((t->flags & 1) && (thru || (skip >= 0 && t->obj == skip))) continue;
            V3 p = cross(d, t->e2); float det = dot(t->e1, p); if (fabsf(det) < 1e-12f) continue;
            float id = 1.0f / det; V3 s = sub(o, t->a);
            float uu = dot(s, p) * id; if (uu < 0 || uu > 1) continue;
            V3 q = cross(s, t->e1); float vv = dot(d, q) * id; if (vv < 0 || uu + vv > 1) continue;
            float tt = dot(t->e2, q) * id;
            if (tt > 1e-4f && tt < best) { best = tt; *hit = idx[i]; if (any) return best; }
        }
    }
    return best;
}
static inline float rnd(uint32_t *s) { *s ^= *s << 13; *s ^= *s >> 17; *s ^= *s << 5; return (*s & 0xFFFFFF) / 16777216.0f; }
static void basis(V3 n, V3 *t, V3 *b) { V3 a = fabsf(n.x) > 0.9f ? v(0, 1, 0) : v(1, 0, 0); *t = norm(cross(a, n)); *b = cross(n, *t); }
#define THRU(rs) (rnd(rs) < 0.10f)

// ------------------------------------------------------------------ golden-hour sky (twin of sky_rgb in tools/common.py)
static V3 sky_up(V3 d)
{
    V3 sh = norm(v(sun.x, 0, sun.z)), dh = norm(v(d.x, 0, d.z));
    float az = 0.5f + 0.5f * dot(sh, dh); az *= az;
    V3 hor = add(mul(v(1.00f, 0.60f, 0.36f), az), mul(v(0.52f, 0.52f, 0.70f), 1 - az)), zen = v(0.16f, 0.30f, 0.62f);
    float t = powf(fmaxf(d.y, 0), 0.42f), cs = dot(d, sun);
    V3 c = add(mul(hor, 1 - t), mul(zen, t));
    c = add(c, mul(v(1.0f, 0.62f, 0.30f), expf((cs - 1) * 10.0f) * 1.6f + expf((cs - 1) * 180.0f) * 6.0f));
    return mul(c, sky_scale);
}
static V3 water(V3 d)           // radiance of the lake seen along the downward direction d (sun glitter handled apart)
{
    float m = 1 - fminf(1, -d.y), m2 = m * m, F = 0.02f + 0.98f * m2 * m2 * m;
    return add(mul(sky_up(v(d.x, -d.y, d.z)), F * 0.9f), mul(v(0.012f, 0.025f, 0.028f), 1 - F));
}
static V3 escape(V3 d) { return d.y >= 0 ? sky_up(d) : water(d); }

static int sun_visible(V3 o, V3 dir, float rad, uint32_t *rs, int skip)
{
    V3 t, b; basis(dir, &t, &b);
    float a = rnd(rs) * 2 * PI, r = sqrtf(rnd(rs)) * rad;
    int h; trace(o, norm(add(dir, add(mul(t, cosf(a) * r), mul(b, sinf(a) * r)))), 1e9f, &h, 1, skip, THRU(rs));
    return h < 0;
}
// the sun mirrored in the (slightly rippled) lake: light arriving from below the horizon
static int glint_visible(V3 o, uint32_t *rs, int skip)
{
    V3 d = sun_w; d.y *= 1.0f + 1.1f * (rnd(rs) - 0.5f); d.x += 0.03f * (rnd(rs) - 0.5f); d = norm(d);
    if (o.y < 0.02f || d.y > -0.01f) return 0;
    float t = o.y / -d.y; int h; trace(o, d, t, &h, 1, skip, THRU(rs)); if (h >= 0) return 0;
    V3 w = add(o, mul(d, t)); w.y = 0.02f;
    if ((w.x / 195) * (w.x / 195) + ((w.z - 45) / 135) * ((w.z - 45) / 135) > 1.02f) return 0;       // outside the lake
    trace(w, sun, 1e9f, &h, 1, skip, THRU(rs)); return h < 0;
}

// ------------------------------------------------------------------ lightmap lookup
static float *E_prev, *E_sun, *E_loc, *E_ind; static uint8_t *mask;
static int texel_of(int fi, V3 q)
{
    const Face *f = &faces[fi]; V3 r = sub(q, f->o);
    // u and v need not be perpendicular: solve the 2x2 system
    float uv = dot(f->u, f->v), a = dot(r, f->u), b = dot(r, f->v), det = f->lu2 * f->lv2 - uv * uv;
    float s = (a * f->lv2 - b * uv) / det, t = (b * f->lu2 - a * uv) / det;
    s = fminf(fmaxf(s, 0), 0.99999f); t = fminf(fmaxf(t, 0), 0.99999f);
    for (int k = 0; k < f->nt; k++) {
        const Tile *tl = &tiles[tile_by_face[f->tile0 + k]]; int si = (int)(s * tl->nu), ti = (int)(t * tl->nv);
        if (si >= (int)tl->s0 && si < (int)tl->s1 && ti >= (int)tl->t0 && ti < (int)tl->t1)
            return (tl->page * PAGE + (tl->pxy >> 16) + ti - tl->t0) * PAGE + (tl->pxy & 0xFFFF) + si - tl->s0;
    }
    return -1;
}

#define ZONE_OUT 0
#define ZONE_IN 1
// radiance leaving a hit surface towards the ray origin
static V3 shade_hit(int h, V3 q, V3 d, uint32_t *rs, int emit)
{
    const Tri *tr = &tris[h];
    if (tr->face >= 0) {
        const Face *f = &faces[tr->face];
        if (dot(d, f->n) > 0) return v(0, 0, 0);
        V3 em = emit || f->emit.x <= 1 ? f->emit : v(0, 0, 0);          // strong emitters are sampled directly (emitter_light)
        int ti = texel_of(tr->face, q); if (ti < 0) return em;
        return add(mulv(f->alb, mul(v(E_prev[ti * 3], E_prev[ti * 3 + 1], E_prev[ti * 3 + 2]), 1 / PI)), em);
    }
    V3 nq = tr->n; if (dot(nq, d) > 0) nq = mul(nq, -1.0f);
    float c2 = dot(nq, sun); V3 Eq = v(0, 0, 0); V3 qo = add(q, mul(nq, 0.03f));
    if (c2 > 0 && sun_visible(qo, sun, 0.008f, rs, tr->obj)) Eq = mul(sun_col, sun_e * c2);
    Eq = add(Eq, mul(v(0.32f, 0.36f, 0.52f), sky_scale * 1.6f * (0.5f + 0.5f * nq.y)));      // rough sky term at the hit
    return mul(mulv(tr->alb, Eq), 1 / PI);
}
// radiance along a ray in the open; *t_hit gets the distance
static V3 radiance_out(V3 o, V3 d, uint32_t *rs, int skip, int bounce)
{
    int h; float t = trace(o, d, 1e9f, &h, 0, skip, THRU(rs));
    if (o.y > 0 && d.y < 0) { float tw = o.y / -d.y; if (h < 0 || tw < t) return water(d); }
    if (h < 0) return escape(d);
    if (!bounce) return v(0, 0, 0);
    return shade_hit(h, add(o, mul(d, t)), d, rs, bounce == 2);
}

// ------------------------------------------------------------------ light terms at a point
static V3 sun_light(V3 p, V3 n, float eps, uint32_t *rs, int skip, int ns, int foliage, float trans)
{
    V3 E = v(0, 0, 0);
    for (int pass = 0; pass < 2; pass++) {
        V3 dir = pass ? sun_w : sun; float cs = dot(n, dir), sg = 1;
        if (cs <= 0) { if (!foliage) continue; cs = -cs * trans; sg = -1; }
        V3 o = add(p, mul(n, eps * sg)); int vis = 0, m = pass ? ns * 3 : ns;
        for (int i = 0; i < m; i++) vis += pass ? glint_visible(o, rs, skip) : sun_visible(o, dir, 0.008f, rs, skip);
        float rip = 1;
        if (pass) {     // the moving water breaks the reflected light into soft bright bands
            float a = fabsf(sinf(5.3f * p.x + 1.7f * p.z + 1.9f * sinf(6.1f * p.y + 1.3f * p.x))), b = fabsf(sinf(8.7f * p.y + 1.1f * p.z + 1.6f * sinf(4.3f * p.x - 2.0f * p.y)));
            rip = 0.62f + 2.9f * (1 - a) * (1 - b);
        }
        E = add(E, mul(sun_col, rip * sun_e * (pass ? water_f : 1) * cs * vis / (float)m));
    }
    return E;
}
static V3 emitter_light(V3 o, V3 n, uint32_t *rs)
{
    V3 E = v(0, 0, 0);
    for (int e = 0; e < nemit; e++) {
        const Face *f = &faces[emitters[e]]; V3 c = add(f->o, mul(add(f->u, f->v), 0.5f)), dc = sub(c, o); float d2 = dot(dc, dc), A = sqrtf(f->lu2 * f->lv2);
        if (d2 > 144 || dot(dc, f->n) > 0.5f) continue;
        int G = A > 0.004f ? 3 : 1;
        for (int a = 0; a < G; a++) for (int b = 0; b < G; b++) {
            V3 x = add(f->o, add(mul(f->u, (a + rnd(rs)) / G), mul(f->v, (b + rnd(rs)) / G))), d = sub(x, o);
            float dist = sqrtf(dot(d, d)); d = mul(d, 1 / dist);
            float cn = dot(n, d), ce = -dot(d, f->n); if (cn <= 0 || ce <= 0) continue;
            int h; trace(o, d, dist - 3e-3f, &h, 1, -1, 0);
            if (h >= 0 && tris[h].face != emitters[e]) continue;
            float g = A / (dist * dist + 0.0015f) / (G * G); E = add(E, mul(f->emit, cn * ce * g));
        }
    }
    return E;
}
static V3 portal_light(V3 o, V3 n, uint32_t *rs, int G)
{
    V3 E = v(0, 0, 0);
    for (int pi = 0; pi < nportal; pi++) {
        const Portal *P = &portals[pi]; int any = 0;
        V3 cr[4] = { P->o, add(P->o, P->u), add(P->o, P->v), add(add(P->o, P->u), P->v) };
        for (int k = 0; k < 4; k++) if (dot(sub(cr[k], o), n) > 0) any = 1;
        if (!any) continue;
        V3 c = cross(P->u, P->v); float A = sqrtf(dot(c, c));
        for (int a = 0; a < G; a++) for (int b = 0; b < G; b++) {
            V3 x = add(P->o, add(mul(P->u, (a + rnd(rs)) / G), mul(P->v, (b + rnd(rs)) / G))), d = sub(x, o);
            float dist = sqrtf(dot(d, d)); d = mul(d, 1 / dist);
            float cn = dot(n, d), cp = dot(d, P->n); if (cn <= 0 || cp <= 0.001f) continue;
            int h; trace(o, d, dist - 1e-3f, &h, 1, -1, 0); if (h >= 0) continue;
            float g = cn * cp * A / fmaxf(dist * dist, A * 0.02f) / (G * G);
            E = add(E, mul(radiance_out(add(x, mul(d, 1e-3f)), d, rs, -1, 1), g));
        }
    }
    return E;
}
static V3 gather(V3 o, V3 n, uint32_t *rs, int sq, int zone, int skip, int bounce)
{
    V3 t, b; basis(n, &t, &b); V3 acc = v(0, 0, 0);
    for (int i = 0; i < sq; i++) for (int j = 0; j < sq; j++) {
        float u1 = (i + rnd(rs)) / sq, a = 2 * PI * (j + rnd(rs)) / sq, r = sqrtf(u1);
        V3 d = add(add(mul(t, r * cosf(a)), mul(b, r * sinf(a))), mul(n, sqrtf(1 - u1)));
        if (zone == ZONE_IN) {           // what lies beyond the openings comes from portal_light, emitters from emitter_light
            int h; float th = trace(o, d, 1e9f, &h, 0, -1, 0);
            if (h < 0 || tris[h].face < 0 || faces[tris[h].face].zone != ZONE_IN) continue;
            acc = add(acc, shade_hit(h, add(o, mul(d, th)), d, rs, 0));
        } else {
            V3 L = radiance_out(o, d, rs, skip, bounce);
            acc = add(acc, v(fminf(L.x, 12), fminf(L.y, 12), fminf(L.z, 12)));
        }
    }
    return mul(acc, PI / (sq * sq));
}

typedef struct { V3 p, n; int zone, idx, face; } Texel;
static void blur(float *E, int R, float sigma)
{
    float *tmp = malloc((size_t)npage * PAGE * PAGE * 12);
    for (int pass = 0; pass < 2; pass++) {
        float *src = pass ? tmp : E, *dst = pass ? E : tmp;
        #pragma omp parallel for schedule(dynamic, 8)
        for (int ti = 0; ti < ntile; ti++) {
            const Tile *tl = &tiles[ti]; int w = tl->s1 - tl->s0 + 2 * PAD, h = tl->t1 - tl->t0 + 2 * PAD, x0 = (tl->pxy & 0xFFFF) - PAD, y0 = (tl->pxy >> 16) - PAD;
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
                float acc[3] = { 0, 0, 0 }, ws = 0;
                for (int k = -R; k <= R; k++) {
                    int ii = pass ? i : i + k, jj = pass ? j + k : j; if (ii < 0 || jj < 0 || ii >= w || jj >= h) continue;
                    size_t q = ((size_t)(tl->page * PAGE + y0 + jj) * PAGE + x0 + ii); if (!mask[q]) continue;
                    float wt = expf(-(k * k) / (2 * sigma * sigma));
                    acc[0] += src[q * 3] * wt; acc[1] += src[q * 3 + 1] * wt; acc[2] += src[q * 3 + 2] * wt; ws += wt;
                }
                size_t q = ((size_t)(tl->page * PAGE + y0 + j) * PAGE + x0 + i); for (int k = 0; k < 3; k++) dst[q * 3 + k] = ws > 0 ? acc[k] / ws : 0;
            }
        }
    }
    free(tmp);
}
static void rd(void *p, size_t s, size_t n, FILE *f) { if (n && fread(p, s, n, f) != n) { fprintf(stderr, "short input\n"); exit(1); } }
#define SEED(i, k) uint32_t rs = (0x9E3779B9u * (k)) ^ (uint32_t)((uint32_t)(i) * 2654435761u); if (!rs) rs = 1; rnd(&rs); rnd(&rs)

int main(int argc, char **argv)
{
    int quality = argc > 3 ? atoi(argv[3]) : 2;
    FILE *f = fopen(argv[1], "rb"); if (!f) { perror(argv[1]); return 1; }
    char mg[4]; rd(mg, 4, 1, f); if (memcmp(mg, "LHB1", 4)) return 1;
    rd(H_, 4, 10, f); rd(params, 4, 9, f);
    sun = norm(v(params[0], params[1], params[2])); sun_w = v(sun.x, -sun.y, sun.z); sun_col = v(params[3], params[4], params[5]); sun_e = params[6]; sky_scale = params[7]; water_f = params[8];
    tris = calloc(ntri, sizeof(Tri)); faces = calloc(nface, sizeof(Face)); tiles = calloc(ntile, sizeof(Tile)); portals = calloc(nportal, sizeof(Portal));
    smp = calloc(nsmp, sizeof(Sample)); rays = calloc(nray, 24); probes = calloc(nprobe, sizeof(Probe));
    for (int i = 0; i < ntri; i++) { V3 t[4]; rd(t, 12, 4, f); rd(&tris[i].face, 4, 3, f); tris[i].a = t[0]; tris[i].e1 = sub(t[1], t[0]); tris[i].e2 = sub(t[2], t[0]); tris[i].alb = t[3]; tris[i].n = norm(cross(tris[i].e1, tris[i].e2)); }
    emitters = malloc(4 * (nface + 1));
    for (int i = 0; i < nface; i++) { Face *q = &faces[i]; rd(q, 12, 6, f); rd(&q->zone, 4, 1, f); q->lu2 = dot(q->u, q->u); q->lv2 = dot(q->v, q->v); if (q->emit.x > 1) emitters[nemit++] = i; }
    rd(tiles, 36, ntile, f); rd(portals, 48, nportal, f); rd(smp, sizeof(Sample), nsmp, f); rd(rays, 24, nray, f); rd(probes, 16, nprobe, f); fclose(f);
    tile_by_face = malloc(4 * (ntile + 1)); { int *cnt = calloc(nface + 1, 4); for (int t = 0; t < ntile; t++) cnt[tiles[t].face + 1]++; for (int i = 0; i < nface; i++) cnt[i + 1] += cnt[i];
        for (int i = 0; i < nface; i++) { faces[i].tile0 = cnt[i]; faces[i].nt = cnt[i + 1] - cnt[i]; } int *k = malloc(4 * nface); memcpy(k, cnt, 4 * nface); for (int t = 0; t < ntile; t++) tile_by_face[k[tiles[t].face]++] = t; free(k); free(cnt); }
    idx = malloc(4 * ntri); cen = malloc(12 * ntri); nodes = malloc(sizeof(Node) * ntri * 2 + 64);
    for (int i = 0; i < ntri; i++) { idx[i] = i; V3 c = add(tris[i].a, mul(add(tris[i].e1, tris[i].e2), 1 / 3.0f)); cen[i * 3] = c.x; cen[i * 3 + 1] = c.y; cen[i * 3 + 2] = c.z; }
    build(0, ntri);
    size_t np = (size_t)npage * PAGE * PAGE;
    E_prev = calloc(np * 3, 4); E_sun = calloc(np * 3, 4); E_loc = calloc(np * 3, 4); E_ind = calloc(np * 3, 4); mask = calloc(np + 1, 1);
    Texel *tx = malloc(sizeof(Texel) * np); int ntx = 0;
    for (int ti = 0; ti < ntile; ti++) {
        const Tile *tl = &tiles[ti]; const Face *q = &faces[tl->face]; int w = tl->s1 - tl->s0, h = tl->t1 - tl->t0, px = tl->pxy & 0xFFFF, py = tl->pxy >> 16;
        for (int j = -PAD; j < h + PAD; j++) for (int i = -PAD; i < w + PAD; i++) {
            float sm = 0.5f / tl->nu, tm = 0.5f / tl->nv, s = fminf(fmaxf((tl->s0 + i + 0.5f) / tl->nu, sm), 1 - sm), t = fminf(fmaxf((tl->t0 + j + 0.5f) / tl->nv, tm), 1 - tm);
            Texel *x = &tx[ntx++]; x->p = add(q->o, add(mul(q->u, s), mul(q->v, t))); x->n = q->n; x->face = tl->face; x->zone = q->zone; x->idx = (tl->page * PAGE + py + j) * PAGE + px + i;
            mask[x->idx] = (i >= 0 && j >= 0 && i < w && j < h) ? 2 : 1;
        }
    }
    int hq = quality >= 2, nsun = hq ? 32 : 6, G = hq ? 8 : 3, nb = 3;
    fprintf(stderr, "bake q%d: %d tris, %d faces (%d emitters), %d tiles, %d pages (%d texels), %d samples, %d rays, %d probes, %d threads\n", quality, ntri, nface, nemit, ntile, npage, ntx, nsmp, nray, nprobe, omp_get_max_threads());
    double t0 = omp_get_wtime();
    #pragma omp parallel for schedule(dynamic, 256)
    for (int i = 0; i < ntx; i++) {
        SEED(i, 1); const Texel *x = &tx[i]; V3 o = add(x->p, mul(x->n, 0.002f)); size_t k = (size_t)x->idx * 3;
        V3 s = sun_light(x->p, x->n, 0.002f, &rs, -1, nsun, 0, 0), l = emitter_light(o, x->n, &rs);
        if (x->zone == ZONE_IN) l = add(l, portal_light(o, x->n, &rs, G));
        E_sun[k] = s.x; E_sun[k + 1] = s.y; E_sun[k + 2] = s.z; E_loc[k] = l.x; E_loc[k + 1] = l.y; E_loc[k + 2] = l.z;
    }
    if (!hq) blur(E_sun, 1, 0.8f);
    blur(E_loc, hq ? 2 : 3, hq ? 1.0f : 1.6f);
    fprintf(stderr, "  direct %.1fs\n", omp_get_wtime() - t0);
    for (size_t q = 0; q < np * 3; q++) E_prev[q] = E_sun[q] + E_loc[q];
    for (int b = 0; b < nb; b++) {
        int sq = b == nb - 1 ? (hq ? 14 : 6) : (hq ? 8 : 4);
        #pragma omp parallel for schedule(dynamic, 256)
        for (int i = 0; i < ntx; i++) {
            SEED(i, 11 + b); const Texel *x = &tx[i]; size_t k = (size_t)x->idx * 3;
            V3 g = gather(add(x->p, mul(x->n, 0.002f)), x->n, &rs, sq, x->zone, -1, 1); E_ind[k] = g.x; E_ind[k + 1] = g.y; E_ind[k + 2] = g.z;
        }
        blur(E_ind, hq ? 3 : 4, hq ? 1.5f : 2.2f);
        for (size_t q = 0; q < np * 3; q++) E_prev[q] = E_sun[q] + E_loc[q] + E_ind[q];
        fprintf(stderr, "  bounce %d %.1fs\n", b + 1, omp_get_wtime() - t0);
    }
    float *Es = calloc((size_t)nsmp * 6 + 6, 4), *Er = calloc((size_t)nray * 3 + 3, 4), *Ep = calloc((size_t)nprobe * 14 + 14, 4);
    #pragma omp parallel for schedule(dynamic, 256)
    for (int i = 0; i < nsmp; i++) {
        SEED(i, 21); const Sample *s = &smp[i]; int fol = s->kind & 1; float tr = (s->kind & 4) ? 0.12f : 0.55f; V3 n = norm(s->n), o = add(s->p, mul(n, 0.03f));
        V3 a = sun_light(s->p, n, 0.03f, &rs, s->obj, hq ? 20 : 5, fol, tr), b = add(gather(o, n, &rs, hq ? 11 : 5, ZONE_OUT, s->obj, !(s->kind & 2)), emitter_light(o, n, &rs));
        float *e = &Es[(size_t)i * 6]; e[0] = a.x; e[1] = a.y; e[2] = a.z; e[3] = b.x; e[4] = b.y; e[5] = b.z;
    }
    fprintf(stderr, "  samples %.1fs\n", omp_get_wtime() - t0);
    #pragma omp parallel for schedule(dynamic, 64)
    for (int i = 0; i < nray; i++) {
        SEED(i, 31); V3 o = v(rays[i * 6], rays[i * 6 + 1], rays[i * 6 + 2]), d = norm(v(rays[i * 6 + 3], rays[i * 6 + 4], rays[i * 6 + 5])), acc = v(0, 0, 0); int N = hq ? 16 : 4;
        for (int k = 0; k < N; k++) { V3 dd = norm(add(d, mul(v(rnd(&rs) - 0.5f, rnd(&rs) - 0.5f, rnd(&rs) - 0.5f), 0.04f))); V3 L = radiance_out(o, dd, &rs, -1, 2); acc = add(acc, v(fminf(L.x, 8), fminf(L.y, 8), fminf(L.z, 8))); }
        Er[i * 3] = acc.x / N; Er[i * 3 + 1] = acc.y / N; Er[i * 3 + 2] = acc.z / N;
    }
    #pragma omp parallel for schedule(dynamic, 4)
    for (int i = 0; i < nprobe; i++) {
        SEED(i, 41); V3 o = probes[i].p; int N = hq ? 40 : 16, back = 0, vis = 0; double c[3][4] = { { 0 } };
        for (int a = 0; a < N; a++) for (int b = 0; b < N; b++) {
            float y = 1 - 2 * (a + rnd(&rs)) / N, ph = 2 * PI * (b + rnd(&rs)) / N, r = sqrtf(fmaxf(0, 1 - y * y)); V3 d = v(r * cosf(ph), y, r * sinf(ph));
            int h; float t = trace(o, d, 1e9f, &h, 0, -1, THRU(&rs)); V3 L;
            float tw = d.y < 0 && o.y > 0 ? o.y / -d.y : 1e9f;
            if (h < 0 || tw < t) L = d.y < 0 ? water(d) : escape(d);
            else {
                if ((tris[h].face >= 0 && dot(d, faces[tris[h].face].n) > 0) || (tris[h].face < 0 && !(tris[h].flags & 1) && dot(d, tris[h].n) > 0)) back++;
                L = shade_hit(h, add(o, mul(d, t)), d, &rs, 1);
            }
            float q[3] = { fminf(L.x, 14), fminf(L.y, 14), fminf(L.z, 14) }, w[4] = { 1, d.x, d.y, d.z };
            for (int k = 0; k < 3; k++) for (int m = 0; m < 4; m++) c[k][m] += q[k] * w[m];
        }
        int NS = 64, gl = 0; for (int k = 0; k < NS; k++) { vis += sun_visible(o, sun, 0.012f, &rs, -1); gl += glint_visible(o, &rs, -1); }
        float g = sun_e * water_f * gl / NS, *e = &Ep[i * 14], sc[3] = { sun_col.x, sun_col.y, sun_col.z }, w[4] = { 0.25f, 0.5f * sun_w.x, 0.5f * sun_w.y, 0.5f * sun_w.z };
        for (int k = 0; k < 3; k++) for (int m = 0; m < 4; m++) e[k * 4 + m] = (float)(c[k][m] / (N * N)) * (m ? 2 * PI : PI) + g * sc[k] * w[m];
        e[12] = vis / (float)NS; e[13] = back / (float)(N * N);
    }
    fprintf(stderr, "  probes %.1fs\n", omp_get_wtime() - t0);
    char tmp[1024]; snprintf(tmp, sizeof tmp, "%s.tmp", argv[2]); f = fopen(tmp, "wb"); if (!f) { perror(tmp); return 1; }
    fwrite("LHO1", 1, 4, f); fwrite(H_, 4, 10, f); fwrite(E_prev, 12, np, f); fwrite(E_sun, 12, np, f); fwrite(mask, 1, np, f);
    fwrite(Es, 24, nsmp, f); fwrite(Er, 12, nray, f); fwrite(Ep, 56, nprobe, f); fclose(f); rename(tmp, argv[2]);
    fprintf(stderr, "done %.1fs\n", omp_get_wtime() - t0);
    return 0;
}
