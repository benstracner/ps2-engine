// High-detail sculpt of the stand-in as signed distance functions (metres). The low-poly mesh is shrink-wrapped onto it
// and its folds, seams and occlusion are baked into the textures. Built for x >= 0 and mirrored by |x| (folds are not
// mirrored). Compiled and called by sculpt.py. Joint positions must agree with skeleton.py.
#include <math.h>
typedef struct { float x, y, z; } V;
#define I static inline
I V v(float x, float y, float z) { V r = { x, y, z }; return r; }
I V add(V a, V b) { return v(a.x + b.x, a.y + b.y, a.z + b.z); }
I V sub(V a, V b) { return v(a.x - b.x, a.y - b.y, a.z - b.z); }
I V mul(V a, float s) { return v(a.x * s, a.y * s, a.z * s); }
I float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
I float len(V a) { return sqrtf(dot(a, a)); }
I V nrm(V a) { return mul(a, 1 / len(a)); }
I V cross(V a, V b) { return v(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
I float mn(float a, float b) { return a < b ? a : b; }
I float mx(float a, float b) { return a > b ? a : b; }
I float cl(float x, float a, float b) { return mn(mx(x, a), b); }
I float ss(float a, float b, float x) { float t = cl((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
I float smin(float a, float b, float k) { float h = cl(0.5f + 0.5f * (b - a) / k, 0, 1); return b + (a - b) * h - k * h * (1 - h); }
I float smax(float a, float b, float k) { return -smin(-a, -b, k); }
I float gs(float x, float s) { x /= s; return x * x > 20 ? 0 : expf(-x * x); }                 // bell curve
I float cap(V p, V a, V b, float ra, float rb)                                                  // round cone
{ V ab = sub(b, a), q = sub(p, a); float t = cl(dot(q, ab) / dot(ab, ab), 0, 1); return len(sub(q, mul(ab, t))) - (ra + (rb - ra) * t); }
I float ell(V p, V c, V r)
{ V q = sub(p, c); float k0 = len(v(q.x / r.x, q.y / r.y, q.z / r.z)), k1 = len(v(q.x / (r.x * r.x), q.y / (r.y * r.y), q.z / (r.z * r.z))); return k0 * (k0 - 1) / mx(k1, 1e-6f); }
I float hash(int x, int y, int z) { unsigned h = (unsigned)(x * 73856093) ^ (unsigned)(y * 19349663) ^ (unsigned)(z * 83492791); h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15; return (h & 0xFFFF) / 65535.0f; }
static float noise(float x, float y, float z)                                                   // value noise, -1..1
{
    int i = (int)floorf(x), j = (int)floorf(y), k = (int)floorf(z); float u = x - i, w = y - j, t = z - k, r = 0;
    u = u * u * (3 - 2 * u); w = w * w * (3 - 2 * w); t = t * t * (3 - 2 * t);
    for (int a = 0; a < 8; a++) r += ((a & 1) ? u : 1 - u) * ((a & 2) ? w : 1 - w) * ((a & 4) ? t : 1 - t) * hash(i + (a & 1), j + ((a >> 1) & 1), k + (a >> 2));
    return r * 2 - 1;
}
I float ridge(float x) { x = sinf(x); return 1.25f - 2 * sqrtf(x * x + 0.05f); }                    // creased valleys, round crests
static float tab(float y, const float (*t)[5], int n, int c)
{ if (y <= t[0][0]) return t[0][c]; for (int i = 1; i < n; i++) if (y < t[i][0]) { float f = (y - t[i - 1][0]) / (t[i][0] - t[i - 1][0]); return t[i - 1][c] + f * (t[i][c] - t[i - 1][c]); } return t[n - 1][c]; }

// ---------------------------------------------------------------- frames (see skeleton.py)
static V S, A1, E, A2, W, H, HW, HN, KNEE;
static void init(void)
{
    S = v(0.174f, 1.432f, -0.015f); A1 = v(0.4695f, -0.8829f, 0); E = add(S, mul(A1, 0.290f)); A2 = nrm(v(0.395f, -0.905f, 0.120f));
    W = add(E, mul(A2, 0.258f)); H = nrm(v(0.30f, -0.94f, 0.15f)); KNEE = v(0.100f, 0.510f, 0.012f);
    V a = v(0, 0.158f, 0.987f); HW = nrm(sub(a, mul(H, dot(a, H)))); HN = nrm(cross(HW, H)); if (HN.x < 0) HN = mul(HN, -1);
}
I V hp(float l, float w, float n) { return add(add(W, mul(H, l)), add(mul(HW, w), mul(HN, n))); }

// ---------------------------------------------------------------- tunic
static const float T[16][5] = {  // y, half width, front depth, back depth, squareness
    { 0.60f, 0.216f, 0.146f, 0.148f, 2.2f }, { 0.76f, 0.202f, 0.138f, 0.145f, 2.2f }, { 0.84f, 0.191f, 0.128f, 0.140f, 2.2f }, { 0.90f, 0.181f, 0.118f, 0.132f, 2.3f },
    { 0.95f, 0.166f, 0.107f, 0.117f, 2.3f }, { 1.00f, 0.156f, 0.101f, 0.100f, 2.3f }, { 1.05f, 0.155f, 0.104f, 0.095f, 2.3f }, { 1.12f, 0.158f, 0.108f, 0.094f, 2.3f },
    { 1.20f, 0.163f, 0.117f, 0.106f, 2.4f }, { 1.28f, 0.172f, 0.124f, 0.118f, 2.5f }, { 1.34f, 0.174f, 0.120f, 0.122f, 2.5f }, { 1.40f, 0.166f, 0.102f, 0.117f, 2.4f },
    { 1.44f, 0.140f, 0.080f, 0.104f, 2.2f }, { 1.47f, 0.105f, 0.063f, 0.092f, 2.0f }, { 1.50f, 0.075f, 0.050f, 0.080f, 2.0f }, { 1.54f, 0.060f, 0.045f, 0.070f, 2.0f } };
static float torso(V p, float grow)
{
    float a = tab(p.y, T, 16, 1) + grow, d = tab(p.y, T, 16, p.z > 0 ? 2 : 3) + grow, e = tab(p.y, T, 16, 4);
    float k = powf(powf(fabsf(p.x) / a, e) + powf(fabsf(p.z) / d, e), 1 / e);
    return (k - 1) * mn(a, d) * 0.9f;
}
#define BELT0 0.975f
#define BELT1 1.022f
static float tunic(V p, float fo)
{
    V q = v(fabsf(p.x), p.y, p.z); float y = p.y;
    float d = torso(q, 0);
    d = smin(d, cap(q, v(0.045f, 1.497f, -0.035f), v(0.155f, 1.440f, -0.022f), 0.038f, 0.045f), 0.045f);       // trapezius
    d = smin(d, ell(q, v(0.075f, 1.315f, 0.060f), v(0.082f, 0.062f, 0.060f)), 0.05f);                         // chest
    d = smin(d, ell(q, v(0.080f, 1.350f, -0.075f), v(0.075f, 0.095f, 0.045f)), 0.05f);                        // shoulder blade
    float arm = smin(ell(q, add(S, v(0.006f, -0.012f, 0)), v(0.055f, 0.074f, 0.060f)), cap(q, S, E, 0.0535f, 0.0455f), 0.03f);
    arm = smin(arm, cap(q, E, add(E, mul(A2, 0.09f)), 0.046f, 0.0475f), 0.025f);
    arm = smin(arm, cap(q, add(E, mul(A2, 0.08f)), add(W, mul(A2, -0.010f)), 0.0475f, 0.037f), 0.03f);
    float s1 = dot(sub(q, S), A1), s2 = 0.29f + dot(sub(q, E), A2), s = s1 < 0.29f ? s1 : mx(s2, 0.29f);
    V c = s1 < 0.29f ? add(S, mul(A1, s1)) : add(E, mul(A2, s - 0.29f)), o = sub(q, c);
    float th = atan2f(o.z, dot(o, v(0.8829f, 0.4695f, 0)));
    if (s > 0.40f) arm = mx(arm, s - 0.545f);
    if (fo > 0 && s > -0.02f) {
        float n = noise(p.x * 9 + 3, p.y * 9, p.z * 9);
        float a = 0.0050f * gs(s - 0.275f, 0.075f) * (0.55f + 0.45f * sinf(th - 0.4f)) * ridge(s * 62 + cosf(th) * 1.3f + n * 1.4f);
        a += 0.0034f * ss(0.39f, 0.52f, s) * ridge(s * 78 + sinf(th + 1) * 1.6f + n * 1.2f);
        a += 0.0032f * gs(s - 0.08f, 0.07f) * ridge(s * 34 + sinf(th) * 1.8f + n * 2) + 0.0018f * noise(p.x * 22, p.y * 22, p.z * 22);
        if (s > 0.40f) a += 0.0030f * gs(s - 0.535f, 0.007f);
        arm -= fo * a;
    }
    d = smin(d, arm, 0.030f);
    d = smin(d, cap(p, v(0, 1.440f, -0.026f), v(0, 1.532f, -0.018f), 0.062f, 0.0640f), 0.018f);               // collar
    d = smax(d, y - (1.522f - p.z * 0.12f), 0.004f);
    if (fo > 0) {
        th = atan2f(p.x, p.z); float n = noise(p.x * 7 + 11, y * 7, p.z * 7), body = 1 - ss(0.15f, 0.20f, q.x), a = 0;
        if (y > 1.0f) a += 0.0060f * expf(-mx(y - BELT1, 0) / 0.055f) * ridge(th * 7 + n * 1.6f + y * 5) + 0.008f * gs(y - 1.055f, 0.028f);
        if (y < BELT0) a += (0.0035f + 0.0065f * ss(BELT0, 0.76f, y)) * ridge(th * 5.5f + n * 1.1f + 0.6f);     // pleats
        a += 0.0036f * body * gs(y - 1.235f, 0.085f) * ridge(q.x * 24 - (y - 1.15f) * 27 + n * 2.4f + p.x * 7 + 1.0f);           // pull lines
        a += 0.0016f * body * noise(p.x * 16 + 5, y * 9, p.z * 16) + 0.0022f * gs(y - 0.772f, 0.006f);
        d -= fo * a;
    }
    d = mn(d, mx(torso(q, 0.0125f), fabsf(y - (BELT0 + BELT1) / 2) - (BELT1 - BELT0) / 2));
    d = mn(d, mx(mx(q.x - 0.028f, fabsf(y - 0.9985f) - 0.028f), fabsf(p.z - 0.113f) - 0.007f));                  // buckle
    return mx(d, 0.762f - y);
}
// ---------------------------------------------------------------- trousers, boots
static float trousers(V p, float fo)
{
    V q = v(fabsf(p.x), p.y, p.z); float y = p.y;
    float d = cap(q, v(0.088f, 0.90f, -0.004f), v(0.096f, 0.66f, 0.004f), 0.080f, 0.0695f);
    d = smin(d, cap(q, v(0.098f, 0.68f, 0.006f), add(KNEE, v(0, 0.02f, 0)), 0.073f, 0.057f), 0.03f);
    d = smin(d, ell(q, add(KNEE, v(0, 0, 0.012f)), v(0.052f, 0.065f, 0.052f)), 0.03f);
    d = smin(d, cap(q, KNEE, v(0.102f, 0.375f, -0.012f), 0.054f, 0.060f), 0.03f);
    d = smin(d, cap(q, v(0.102f, 0.385f, -0.012f), v(0.103f, 0.20f, -0.014f), 0.060f, 0.045f), 0.03f);
    if (fo > 0) {
        float th = atan2f(q.z, q.x - 0.1f), n = noise(p.x * 8 + 31, y * 8, p.z * 8);
        float a = 0.0055f * gs(y - 0.50f, 0.055f) * (0.55f - 0.45f * sinf(th)) * ridge(y * 60 + cosf(th) * 1.2f + n * 1.3f);
        a += 0.0060f * gs(y - 0.375f, 0.05f) * ridge(y * 66 + sinf(th + 1) * 1.5f + n * 1.3f);
        a += 0.0030f * ss(0.60f, 0.74f, y) * ridge(sinf(th) * 2.5f + y * 16 + n * 1.5f) + 0.0016f * noise(p.x * 18 + 9, y * 18, p.z * 18);
        d -= fo * a;
    }
    return mx(d, y - 0.93f);
}
static float boots(V p, float fo)
{
    V q = v(fabsf(p.x), p.y, p.z); float y = p.y, top = 0.10f * (p.z + 0.01f);
    float d = cap(q, v(0.102f, 0.36f, -0.014f), v(0.103f, 0.24f, -0.016f), 0.0675f, 0.059f);
    d = smin(d, cap(q, v(0.103f, 0.24f, -0.016f), v(0.104f, 0.115f, -0.022f), 0.057f, 0.047f), 0.03f);
    d = mx(d, y - (0.352f + top));
    V w = v(1 / 1.12f, 1, 1), qs = v(q.x * w.x, q.y, q.z);
    float f = smin(ell(q, v(0.104f, 0.050f, -0.040f), v(0.037f, 0.060f, 0.047f)), cap(qs, v(0.105f * w.x, 0.098f, -0.005f), v(0.111f * w.x, 0.045f, 0.110f), 0.045f, 0.031f), 0.035f);
    f = smin(f, ell(q, v(0.111f, 0.026f, 0.135f), v(0.0495f, 0.040f, 0.070f)), 0.03f);
    d = smin(d, f, 0.03f);
    if (fo > 0) {
        float n = noise(p.x * 9 + 51, y * 9, p.z * 9), a = 0;
        if (p.z < 0.06f) a += 0.0045f * gs(y - 0.135f, 0.045f) * ridge(y * 75 + p.z * 22 + n * 1.3f);
        a += 0.0025f * gs(p.z - 0.105f, 0.022f) * ridge(p.z * 160 + n) * ss(0.03f, 0.05f, y);
        a += 0.0035f * gs(y - 0.335f - top, 0.008f) + 0.0014f * noise(p.x * 24, y * 24, p.z * 24);
        d -= fo * a;
    }
    d = smax(d, 0.018f - y, 0.004f);
    return mn(d, mx(mx(f - 0.0045f, y - 0.022f), -y));
}
// ---------------------------------------------------------------- head
static float skin(V p, float fo)
{
    V q = v(fabsf(p.x), p.y, p.z);
    float d = ell(q, v(0, 1.712f, -0.012f), v(0.0725f, 0.080f, 0.092f));                                       // cranium
    d = smin(d, ell(q, v(0, 1.700f, 0.030f), v(0.060f, 0.056f, 0.058f)), 0.03f);                               // forehead, upper face
    float jaw = smin(cap(q, v(0, 1.590f, 0.062f), v(0.043f, 1.628f, 0.004f), 0.0165f, 0.019f), ell(q, v(0, 1.642f, 0.036f), v(0.048f, 0.060f, 0.051f)), 0.03f);
    d = smin(d, jaw, 0.025f);
    d = smin(d, ell(q, v(0, 1.586f, 0.072f), v(0.017f, 0.014f, 0.013f)), 0.016f);                              // chin
    d = smin(d, ell(q, v(0.044f, 1.667f, 0.044f), v(0.017f, 0.014f, 0.024f)), 0.026f);                         // cheekbone
    d = smin(d, cap(q, v(0, 1.7035f, 0.0830f), v(0.043f, 1.7070f, 0.0640f), 0.0085f, 0.008f), 0.014f);          // brow ridge
    d = smin(d, ell(q, v(0, 1.625f, 0.074f), v(0.030f, 0.024f, 0.019f)), 0.018f);                              // muzzle
    d = smax(d, -ell(q, v(0.0315f, 1.6885f, 0.0985f), v(0.0165f, 0.0095f, 0.0195f)), 0.012f);                  // eye sockets
    d = smin(d, len(sub(q, v(0.0315f, 1.6875f, 0.0665f))) - 0.0128f, 0.003f);                                 // eyeball and lids
    d = smin(d, cap(q, v(0, 1.6980f, 0.0850f), v(0, 1.6560f, 0.1045f), 0.0062f, 0.0092f), 0.010f);             // nose
    d = smin(d, ell(q, v(0.0095f, 1.6510f, 0.0965f), v(0.0072f, 0.0068f, 0.0095f)), 0.005f);                   // nostril wings
    d = smin(d, cap(q, v(0, 1.6300f, 0.0925f), v(0.022f, 1.6262f, 0.0815f), 0.0050f, 0.0028f), 0.005f);         // lips
    d = smin(d, cap(q, v(0, 1.6195f, 0.0915f), v(0.019f, 1.6215f, 0.0815f), 0.0060f, 0.0032f), 0.004f);
    d = smax(d, -cap(q, v(0, 1.6249f, 0.0985f), v(0.026f, 1.6246f, 0.0810f), 0.0013f, 0.0010f), 0.003f);
    float n = cap(p, v(0, 1.440f, -0.036f), v(0, 1.615f, -0.014f), 0.057f, 0.048f);
    n = smin(n, cap(q, v(0.048f, 1.640f, -0.022f), v(0.016f, 1.475f, 0.016f), 0.012f, 0.011f), 0.025f);          // neck muscle
    n = smin(n, ell(p, v(0, 1.548f, 0.022f), v(0.009f, 0.015f, 0.012f)), 0.018f);
    return smin(d, n, 0.020f);
}
static float ear(V p, float fo)
{
    V q = v(fabsf(p.x) - 0.0735f, p.y - 1.682f, p.z + 0.010f);                                                 // turned out and tilted back
    float c = cosf(0.22f), s = sinf(0.22f); q = v(c * q.x - s * q.z * -1, q.y, -s * q.x + c * q.z);
    c = cosf(0.18f); s = sinf(0.18f); q = v(q.x, c * q.y - s * q.z, s * q.y + c * q.z);
    float d = ell(q, v(0, 0, 0), v(0.0070f, 0.0285f, 0.0170f));
    return smax(d, -ell(q, v(0.0085f, 0.004f, 0.003f), v(0.006f, 0.019f, 0.010f)), 0.004f);
}
static float lerpn(float x, const float *a, const float *b, int n)
{ if (x <= a[0]) return b[0]; for (int i = 1; i < n; i++) if (x < a[i]) return b[i - 1] + (b[i] - b[i - 1]) * (x - a[i - 1]) / (a[i] - a[i - 1]); return b[n - 1]; }
static float hairline(V p)                                      // > 0 where hair grows: forehead, temples, sideburns, nape
{
    static const float Z[9] = { -0.075f, -0.040f, -0.030f, -0.012f, 0.012f, 0.020f, 0.034f, 0.055f, 0.075f };
    static const float Y[9] = { 1.590f, 1.612f, 1.670f, 1.716f, 1.712f, 1.662f, 1.725f, 1.742f, 1.756f };
    float x = fabsf(p.x), l = p.z > 0.060f ? 1.756f + 0.004f * cosf(x * 120) - 0.10f * mx(x - 0.035f, 0) : lerpn(p.z, Z, Y, 9);
    return p.y - l + 0.0035f * noise(p.x * 160, p.y * 40, p.z * 160);
}
static float hair(V p, float fo)
{
    float d = ell(p, v(0, 1.7125f, -0.0165f), v(0.0805f, 0.0890f, 0.1030f));
    d = smin(d, ell(p, v(0, 1.655f, -0.052f), v(0.064f, 0.068f, 0.050f)), 0.03f);                              // back of the head
    d = smin(d, ell(p, v(0.012f, 1.757f, 0.050f), v(0.052f, 0.030f, 0.038f)), 0.025f);                         // above the forehead
    if (fo > 0) d -= fo * (0.0034f * ridge(p.x * 95 + (p.y - 1.72f) * 38 * cl((p.x - 0.022f) * 40, -1, 1) + 2.2f * noise(p.x * 14 + 2, p.y * 14, p.z * 14)) + 0.0022f * noise(p.x * 60, p.y * 22, p.z * 30));
    return smax(d, -hairline(p) * 0.8f, 0.006f);
}
// ---------------------------------------------------------------- hands
static float hands(V p, float fo)
{
    static const float F[4][3] = { { 0.028f, 0.082f, 0.0092f }, { 0.0095f, 0.092f, 0.0095f }, { -0.0095f, 0.086f, 0.0090f }, { -0.0275f, 0.066f, 0.0080f } };
    V q = v(fabsf(p.x), p.y, p.z), r = sub(q, W);
    if (len(r) > 0.40f) return len(r) - 0.30f;
    float d = cap(q, hp(-0.05f, 0, 0), hp(0.012f, 0, 0), 0.0265f, 0.0230f);
    V b = v(fabsf(dot(r, H) - 0.050f) - 0.040f, fabsf(dot(r, HW)) - 0.030f, fabsf(dot(r, HN)) - 0.006f);
    d = smin(d, len(v(mx(b.x, 0), mx(b.y, 0), mx(b.z, 0))) + mn(mx(b.x, mx(b.y, b.z)), 0) - 0.0095f, 0.018f);
    d = smin(d, cap(q, hp(0.022f, 0.022f, -0.006f), hp(0.056f, 0.030f, -0.008f), 0.015f, 0.014f), 0.015f);        // ball of the thumb
    for (int i = 0; i < 4; i++) {
        float w = F[i][0], l = F[i][1], a = F[i][2]; V m = hp(0.086f + l * 0.48f, w * 0.96f, -0.012f);
        d = smin(d, smin(cap(q, hp(0.086f, w, 0.001f), m, a, a * 0.95f), cap(q, m, hp(0.086f + l * 0.80f, w * 0.90f, -0.038f), a * 0.95f, a * 0.80f), 0.004f), 0.005f);
    }
    V t1 = hp(0.066f, 0.052f, -0.020f);
    return smin(d, smin(cap(q, hp(0.028f, 0.030f, -0.008f), t1, 0.0125f, 0.0105f), cap(q, t1, hp(0.095f, 0.053f, -0.032f), 0.0105f, 0.0085f), 0.006f), 0.008f);
}
typedef float (*Fn)(V, float);
static const Fn PART[7] = { tunic, trousers, boots, skin, ear, hair, hands };        // order = PARTS in sculpt.py
static const float BOX[7][6] = {                                                  // |x| range, y range, z range: skip far parts
    { 0, 0.48f, 0.74f, 1.56f, -0.2f, 0.2f }, { 0, 0.21f, 0.15f, 0.96f, -0.13f, 0.13f }, { 0, 0.20f, -0.01f, 0.41f, -0.12f, 0.23f }, { 0, 0.11f, 1.35f, 1.81f, -0.13f, 0.13f },
    { 0.05f, 0.11f, 1.63f, 1.73f, -0.05f, 0.03f }, { 0, 0.11f, 1.56f, 1.83f, -0.14f, 0.11f }, { 0.36f, 0.56f, 0.72f, 1.02f, -0.05f, 0.13f } };
static float part(int k, V p, float fo)
{
    const float *b = BOX[k]; float x = fabsf(p.x);
    float dx = mx(b[0] - x, x - b[1]), dy = mx(b[2] - p.y, p.y - b[3]), dz = mx(b[4] - p.z, p.z - b[5]), m = mx(dx, mx(dy, dz));
    return m > 0.06f ? m : PART[k](p, fo);                                       // a safe lower bound when far away
}
void eval(const float *P, int n, int mask, float fo, float *D, int *M)
{
    init();
    for (int i = 0; i < n; i++) {
        V p = v(P[i * 3], P[i * 3 + 1], P[i * 3 + 2]); float d = 1e9f; int m = -1;
        for (int k = 0; k < 7; k++) if (mask >> k & 1) { float e = part(k, p, fo); if (e < d) { d = e; m = k; } }
        D[i] = d; M[i] = m;
    }
}
void eval_hairline(const float *P, int n, float *D) { for (int i = 0; i < n; i++) D[i] = hairline(v(P[i * 3], P[i * 3 + 1], P[i * 3 + 2])); }
