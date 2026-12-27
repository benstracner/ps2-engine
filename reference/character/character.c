#include "character.h"
#include <math.h>
#include <string.h>

enum { B_PELVIS, B_SPINE, B_HEAD, B_LTHIGH, B_LSHIN, B_LFOOT, B_RTHIGH, B_RSHIN, B_RFOOT,
       B_LUARM, B_LFARM, B_LHAND, B_RUARM, B_RFARM, B_RHAND, B_CLOAK, B_COUNT };

// joint (head) positions in the bind pose, model space: +y up, +z forward, +x = character's left
static const float HEADS[B_COUNT][3] = {
    { 0, 0.95f, 0 }, { 0, 1.02f, 0 }, { 0, 1.52f, 0 },
    { 0.095f, 0.92f, 0 }, { 0.10f, 0.52f, 0.005f }, { 0.10f, 0.09f, 0 },
    { -0.095f, 0.92f, 0 }, { -0.10f, 0.52f, 0.005f }, { -0.10f, 0.09f, 0 },
    { 0.205f, 1.43f, 0 }, { 0.215f, 1.15f, 0 }, { 0.22f, 0.88f, 0.01f },
    { -0.205f, 1.43f, 0 }, { -0.215f, 1.15f, 0 }, { -0.22f, 0.88f, 0.01f },
    { 0, 1.46f, -0.11f },
};
static const signed char PARENT[B_COUNT] = { -1, B_PELVIS, B_SPINE, B_PELVIS, B_LTHIGH, B_LSHIN, B_PELVIS, B_RTHIGH, B_RSHIN,
                                    B_SPINE, B_LUARM, B_LFARM, B_SPINE, B_RUARM, B_RFARM, B_SPINE };

// colours (sRGB)
static const float C_SKIN[3] = { 0.80f, 0.60f, 0.48f }, C_HAIR[3] = { 0.26f, 0.15f, 0.08f };
static const float C_TUNIC[3] = { 0.15f, 0.34f, 0.24f }, C_TROUSER[3] = { 0.33f, 0.26f, 0.18f };
static const float C_BOOT[3] = { 0.16f, 0.11f, 0.08f }, C_BELT[3] = { 0.22f, 0.13f, 0.07f };
static const float C_CLOAK[3] = { 0.55f, 0.11f, 0.10f }, C_CLOAK_IN[3] = { 0.36f, 0.08f, 0.07f };

static float s2l(float c) { return powf(c, 2.2f); }

// ------------------------------------------------------------------ mesh building helpers
typedef struct { float x, y, z, rx, rz; u8 b0, b1; float w1; const float *col; } Ring;
#define RING_N 10

static int add_vert(Character *c, Vec3 p, u8 b0, u8 b1, float w1, const float *col)
{
    if (c->nv >= CHR_MAX_VERTS) return CHR_MAX_VERTS - 1;     // safety: never write past the arrays
    int i = c->nv++;
    c->bpos[i] = p; c->bnrm[i] = v3(0, 0, 0);
    c->bone0[i] = b0; c->bone1[i] = b1; c->w1[i] = w1;
    for (int k = 0; k < 3; k++) c->alb[i][k] = s2l(col[k]);
    return i;
}

static void add_tri(Character *c, int a, int b, int d);
// adds a triangle wound so that its normal points along `out` (CCW = right-hand outward, like the world)
static void add_tri_out(Character *c, int a, int b, int d, Vec3 out)
{
    Vec3 n = v3cross(v3sub(c->bpos[b], c->bpos[a]), v3sub(c->bpos[d], c->bpos[a]));
    if (v3dot(n, out) < 0) add_tri(c, a, d, b); else add_tri(c, a, b, d);
}

static void add_tri(Character *c, int a, int b, int d)
{
    // accumulate face normal (area weighted) into the vertex normals
    Vec3 n = v3cross(v3sub(c->bpos[b], c->bpos[a]), v3sub(c->bpos[d], c->bpos[a]));
    c->bnrm[a] = v3add(c->bnrm[a], n); c->bnrm[b] = v3add(c->bnrm[b], n); c->bnrm[d] = v3add(c->bnrm[d], n);
    if (c->ntri >= CHR_MAX_TRIS) return;
    u16 *ix = &c->idx[c->ntri++ * 3]; ix[0] = (u16)a; ix[1] = (u16)b; ix[2] = (u16)d;
}

// A tube through rings (rings lie in the xz plane at height y), optional end caps.
// Winding: outward-facing for a tube that goes downwards in y (pass `up` = 1 if rings go upwards).
static void tube(Character *c, const Ring *r, int n, int cap0, int cap1, int up, float zfwd_bias)
{
    int base[16];
    for (int i = 0; i < n; i++) {
        base[i] = c->nv;
        for (int k = 0; k < RING_N; k++) {
            float a = 2.0f * 3.14159265f * k / RING_N;
            float sx = sinf(a), cz = cosf(a);
            float rz = r[i].rz * (cz > 0 ? 1.0f + zfwd_bias : 1.0f);
            add_vert(c, v3(r[i].x + sx * r[i].rx, r[i].y, r[i].z + cz * rz), r[i].b0, r[i].b1, r[i].w1, r[i].col);
        }
    }
    (void)up;
    for (int i = 0; i + 1 < n; i++)
        for (int k = 0; k < RING_N; k++) {
            int a = base[i] + k, b = base[i] + (k + 1) % RING_N, d = base[i + 1] + (k + 1) % RING_N, e = base[i + 1] + k;
            Vec3 axis = v3scale(v3add(v3(r[i].x, r[i].y, r[i].z), v3(r[i + 1].x, r[i + 1].y, r[i + 1].z)), 0.5f);
            Vec3 cen = v3scale(v3add(v3add(c->bpos[a], c->bpos[b]), v3add(c->bpos[d], c->bpos[e])), 0.25f);
            Vec3 out = v3sub(cen, axis); out.y = 0;
            add_tri_out(c, a, b, d, out); add_tri_out(c, a, d, e, out);
        }
    for (int cap = 0; cap < 2; cap++) {
        if (!(cap ? cap1 : cap0)) continue;
        const Ring *q = cap ? &r[n - 1] : &r[0];
        int ring = cap ? base[n - 1] : base[0];
        const Ring *nb = cap ? &r[n - 2] : &r[1];           // the cap bulges away from the neighbouring ring
        Vec3 dir = v3sub(v3(q->x, q->y, q->z), v3(nb->x, nb->y, nb->z));
        float dl = sqrtf(v3dot(dir, dir)); dir = v3scale(dir, 1.0f / dl);
        float bulge = 0.6f * (q->rx < q->rz ? q->rx : q->rz);
        int ctr = add_vert(c, v3add(v3(q->x, q->y, q->z), v3scale(dir, bulge)), q->b0, q->b1, q->w1, q->col);
        for (int k = 0; k < RING_N; k++) add_tri_out(c, ctr, ring + k, ring + (k + 1) % RING_N, dir);
    }
}

static Ring R(float x, float y, float z, float rx, float rz, int b0, int b1, float w1, const float *col)
{ Ring r = { x, y, z, rx, rz, (u8)b0, (u8)b1, w1, col }; return r; }

void chr_build(Character *c)
{
    memset(c, 0, sizeof(*c));
    for (int side = 0; side < 2; side++) {
        float sx = side ? -1.0f : 1.0f;
        int th = side ? B_RTHIGH : B_LTHIGH, sh = side ? B_RSHIN : B_LSHIN, ft = side ? B_RFOOT : B_LFOOT;
        int ua = side ? B_RUARM : B_LUARM, fa = side ? B_RFARM : B_LFARM, hd = side ? B_RHAND : B_LHAND;
        // leg: hip -> ankle (downwards)
        Ring leg[] = {
            R(sx * 0.090f, 0.97f, 0.0f, 0.095f, 0.095f, B_PELVIS, th, 0.5f, C_TROUSER),
            R(sx * 0.095f, 0.82f, 0.0f, 0.085f, 0.088f, th, th, 0, C_TROUSER),
            R(sx * 0.100f, 0.64f, 0.0f, 0.066f, 0.070f, th, th, 0, C_TROUSER),
            R(sx * 0.100f, 0.52f, 0.008f, 0.058f, 0.060f, th, sh, 0.5f, C_TROUSER),
            R(sx * 0.100f, 0.40f, -0.005f, 0.062f, 0.066f, sh, sh, 0, C_BOOT),
            R(sx * 0.100f, 0.22f, 0.0f, 0.050f, 0.052f, sh, sh, 0, C_BOOT),
            R(sx * 0.100f, 0.10f, 0.0f, 0.052f, 0.055f, sh, ft, 0.5f, C_BOOT),
        };
        tube(c, leg, 7, 0, 0, 0, 0.0f);
        // foot: heel -> toe, rings in the xy plane are approximated by short vertical rings stepping forward
        Ring foot[] = {
            R(sx * 0.100f, 0.07f, -0.035f, 0.050f, 0.040f, ft, ft, 0, C_BOOT),
            R(sx * 0.100f, 0.05f, 0.060f, 0.052f, 0.060f, ft, ft, 0, C_BOOT),
            R(sx * 0.100f, 0.03f, 0.150f, 0.045f, 0.040f, ft, ft, 0, C_BOOT),
        };
        tube(c, foot, 3, 1, 1, 0, 0.3f);
        // arm: shoulder -> fingertips
        Ring arm[] = {
            R(sx * 0.195f, 1.45f, 0.0f, 0.062f, 0.065f, B_SPINE, ua, 0.6f, C_TUNIC),
            R(sx * 0.210f, 1.33f, 0.0f, 0.054f, 0.056f, ua, ua, 0, C_TUNIC),
            R(sx * 0.215f, 1.15f, 0.0f, 0.045f, 0.047f, ua, fa, 0.5f, C_TUNIC),
            R(sx * 0.218f, 1.01f, 0.004f, 0.043f, 0.043f, fa, fa, 0, C_TUNIC),
            R(sx * 0.220f, 0.905f, 0.008f, 0.034f, 0.034f, fa, hd, 0.4f, C_SKIN),
            R(sx * 0.222f, 0.83f, 0.012f, 0.026f, 0.044f, hd, hd, 0, C_SKIN),
            R(sx * 0.222f, 0.75f, 0.016f, 0.018f, 0.032f, hd, hd, 0, C_SKIN),
        };
        tube(c, arm, 7, 0, 1, 0, 0.0f);
    }
    // torso: hips -> neck (upwards)
    Ring torso[] = {
        R(0, 0.86f, 0.0f, 0.170f, 0.105f, B_PELVIS, B_PELVIS, 0, C_TROUSER),
        R(0, 0.96f, 0.0f, 0.168f, 0.102f, B_PELVIS, B_PELVIS, 0, C_BELT),
        R(0, 1.01f, 0.0f, 0.162f, 0.100f, B_PELVIS, B_SPINE, 0.4f, C_BELT),
        R(0, 1.04f, 0.0f, 0.160f, 0.100f, B_PELVIS, B_SPINE, 0.6f, C_TUNIC),
        R(0, 1.17f, 0.005f, 0.155f, 0.100f, B_SPINE, B_SPINE, 0, C_TUNIC),
        R(0, 1.31f, 0.010f, 0.175f, 0.112f, B_SPINE, B_SPINE, 0, C_TUNIC),
        R(0, 1.42f, 0.0f, 0.180f, 0.105f, B_SPINE, B_SPINE, 0, C_TUNIC),
        R(0, 1.48f, -0.005f, 0.130f, 0.085f, B_SPINE, B_SPINE, 0, C_TUNIC),
        R(0, 1.53f, 0.0f, 0.050f, 0.052f, B_SPINE, B_HEAD, 0.5f, C_SKIN),
    };
    tube(c, torso, 9, 1, 0, 1, 0.0f);
    // head: neck -> crown, hair coloured on the back and top
    Ring head[] = {
        R(0, 1.575f, 0.010f, 0.058f, 0.062f, B_HEAD, B_HEAD, 0, C_SKIN),
        R(0, 1.615f, 0.018f, 0.078f, 0.088f, B_HEAD, B_HEAD, 0, C_SKIN),
        R(0, 1.670f, 0.012f, 0.090f, 0.102f, B_HEAD, B_HEAD, 0, C_SKIN),
        R(0, 1.730f, 0.006f, 0.094f, 0.106f, B_HEAD, B_HEAD, 0, C_SKIN),
        R(0, 1.790f, 0.000f, 0.086f, 0.098f, B_HEAD, B_HEAD, 0, C_HAIR),
        R(0, 1.835f, -0.005f, 0.058f, 0.066f, B_HEAD, B_HEAD, 0, C_HAIR),
    };
    int hstart = c->nv;
    tube(c, head, 6, 0, 1, 1, 0.12f);
    for (int i = hstart; i < c->nv; i++) {       // hair on the back of the head, a fringe over the brow
        Vec3 p = c->bpos[i];
        int hair = (p.y > 1.75f) || (p.z < -0.01f && p.y > 1.60f) || (p.z < 0.07f && p.y > 1.70f && fabsf(p.x) > 0.06f);
        if (hair) for (int k = 0; k < 3; k++) c->alb[i][k] = s2l(C_HAIR[k]);
    }
    // nose
    {
        int a = add_vert(c, v3(0, 1.655f, 0.128f), B_HEAD, B_HEAD, 0, C_SKIN);
        int b = add_vert(c, v3(0.018f, 1.690f, 0.110f), B_HEAD, B_HEAD, 0, C_SKIN);
        int d = add_vert(c, v3(-0.018f, 1.690f, 0.110f), B_HEAD, B_HEAD, 0, C_SKIN);
        int e = add_vert(c, v3(0, 1.645f, 0.104f), B_HEAD, B_HEAD, 0, C_SKIN);
        Vec3 fw = v3(0, 0, 1);
        add_tri_out(c, a, b, d, v3(0, 1, 1)); add_tri_out(c, a, e, b, v3(1, -0.3f, 0.5f)); add_tri_out(c, a, d, e, v3(-1, -0.3f, 0.5f));
        (void)fw;
    }
    // face: eyes, brows, mouth (small quads just proud of the head surface)
    {
        static const float C_EYE[3] = { 0.10f, 0.08f, 0.07f }, C_LIP[3] = { 0.62f, 0.36f, 0.32f };
        struct { float x, y, z, hw, hh; const float *col; } f[] = {
            { 0.034f, 1.703f, 0.1205f, 0.012f, 0.0065f, C_EYE }, { -0.034f, 1.703f, 0.1205f, 0.012f, 0.0065f, C_EYE },
            { 0.035f, 1.724f, 0.1195f, 0.019f, 0.0045f, C_HAIR }, { -0.035f, 1.724f, 0.1195f, 0.019f, 0.0045f, C_HAIR },
            { 0.0f, 1.628f, 0.1115f, 0.020f, 0.0045f, C_LIP },
        };
        for (int i = 0; i < 5; i++) {
            float zc = f[i].z, dz = f[i].hw * 0.35f;      // follow the curve of the face a little
            int a0 = add_vert(c, v3(f[i].x - f[i].hw, f[i].y - f[i].hh, zc - (f[i].x < 0 ? -dz : dz) * (f[i].x != 0)), B_HEAD, B_HEAD, 0, f[i].col);
            int a1 = add_vert(c, v3(f[i].x + f[i].hw, f[i].y - f[i].hh, zc - (f[i].x > 0 ? dz : -dz) * (f[i].x != 0)), B_HEAD, B_HEAD, 0, f[i].col);
            int a2 = add_vert(c, v3(f[i].x + f[i].hw, f[i].y + f[i].hh, zc - (f[i].x > 0 ? dz : -dz) * (f[i].x != 0)), B_HEAD, B_HEAD, 0, f[i].col);
            int a3 = add_vert(c, v3(f[i].x - f[i].hw, f[i].y + f[i].hh, zc - (f[i].x < 0 ? -dz : dz) * (f[i].x != 0)), B_HEAD, B_HEAD, 0, f[i].col);
            add_tri_out(c, a0, a1, a2, v3(0, 0, 1)); add_tri_out(c, a0, a2, a3, v3(0, 0, 1));
        }
    }
    // cloak: wraps around the shoulders, pleated, two layers; lower rows follow the cloak bone
    {
        enum { COLS = 11, ROWS = 7 };
        int outer[ROWS][COLS], inner[ROWS][COLS];
        for (int j = 0; j < ROWS; j++) {
            float t = j / (float)(ROWS - 1);
            float y = 1.50f - t * 0.82f;
            float rad = 0.17f + t * 0.09f;                    // flares out towards the hem
            float wrap = 1.25f - 0.30f * t;                   // wraps around the shoulders at the top
            float w = t * t * 1.2f; if (w > 1) w = 1;
            if (j == 0) { y = 1.53f; rad = 0.12f; wrap = 1.9f; }   // collar
            for (int i = 0; i < COLS; i++) {
                float s2 = i / (float)(COLS - 1) * 2 - 1;
                float th = s2 * wrap;
                float pleat = sinf(s2 * 3.14159f * 3.0f) * 0.016f * (0.3f + t);
                float rr = rad + pleat;
                float hem = (j == ROWS - 1) ? 0.03f * sinf(s2 * 7.0f + 1.0f) : 0.0f;    // uneven hem
                Vec3 p = v3(sinf(th) * rr, y + hem, -0.03f - cosf(th) * rr * 0.62f - 0.03f * t);
                float fold = 0.86f + 0.14f * cosf(s2 * 3.14159f * 3.0f);
                float co[3] = { C_CLOAK[0] * fold, C_CLOAK[1] * fold, C_CLOAK[2] * fold };
                Vec3 inward = v3(-sinf(th) * 0.006f, 0, cosf(th) * 0.006f);
                outer[j][i] = add_vert(c, p, B_SPINE, B_CLOAK, w, co);
                inner[j][i] = add_vert(c, v3add(p, inward), B_SPINE, B_CLOAK, w, C_CLOAK_IN);
            }
        }
        for (int j = 0; j + 1 < ROWS; j++)
            for (int i = 0; i + 1 < COLS; i++) {
                Vec3 mid = c->bpos[outer[j][i]];
                Vec3 out = v3(mid.x, 0, mid.z + 0.03f);                    // away from the body axis
                int a = outer[j][i], b = outer[j][i + 1], d = outer[j + 1][i + 1], e = outer[j + 1][i];
                add_tri_out(c, a, b, d, out); add_tri_out(c, a, d, e, out);
                a = inner[j][i]; b = inner[j][i + 1]; d = inner[j + 1][i + 1]; e = inner[j + 1][i];
                Vec3 in = v3scale(out, -1);
                add_tri_out(c, a, b, d, in); add_tri_out(c, a, d, e, in);
            }
    }
    for (int i = 0; i < c->nv; i++) {
        float l = sqrtf(v3dot(c->bnrm[i], c->bnrm[i]));
        c->bnrm[i] = l > 1e-9f ? v3scale(c->bnrm[i], 1.0f / l) : v3(0, 1, 0);
    }
}

// ------------------------------------------------------------------ posing
static void rot_xyz(float m[3][3], float ax, float ay, float az)   // R = Ry * Rx * Rz
{
    float cx = cosf(ax), sx = sinf(ax), cy = cosf(ay), sy = sinf(ay), cz = cosf(az), sz = sinf(az);
    float rx[3][3] = { { 1, 0, 0 }, { 0, cx, -sx }, { 0, sx, cx } };
    float ry[3][3] = { { cy, 0, sy }, { 0, 1, 0 }, { -sy, 0, cy } };
    float rz[3][3] = { { cz, -sz, 0 }, { sz, cz, 0 }, { 0, 0, 1 } };
    float t[3][3];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) t[i][j] = rx[i][0] * rz[0][j] + rx[i][1] * rz[1][j] + rx[i][2] * rz[2][j];
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) m[i][j] = ry[i][0] * t[0][j] + ry[i][1] * t[1][j] + ry[i][2] * t[2][j];
}

static inline Vec3 mulv(const float m[3][3], Vec3 v)
{ return v3(m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z, m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z); }

static void pose(Character *c, const CharPose *p, float bob)
{
    float run = (p->speed - 2.3f) / (5.4f - 2.3f); if (run < 0) run = 0; if (run > 1) run = 1;
    float move = p->speed / 2.3f; if (move > 1) move = 1;
    float ph = p->phase, s = sinf(ph);
    float rot[B_COUNT][3]; memset(rot, 0, sizeof(rot));   // pitch (x), yaw (y), roll (z); +pitch swings a hanging limb backwards
    float A = (0.32f + 0.28f * run) * move;
    float lth = -s * A, rth = s * A;
    float lkn = (fmaxf(0, sinf(ph + 1.3f)) * (0.55f + 0.75f * run) + 0.06f) * move;
    float rkn = (fmaxf(0, sinf(ph + 3.14159f + 1.3f)) * (0.55f + 0.75f * run) + 0.06f) * move;
    rot[B_LTHIGH][0] = lth; rot[B_RTHIGH][0] = rth;
    rot[B_LSHIN][0] = lkn; rot[B_RSHIN][0] = rkn;
    rot[B_LFOOT][0] = -(lth + lkn) * 0.8f; rot[B_RFOOT][0] = -(rth + rkn) * 0.8f;
    float breathe = sinf(p->idle * 1.7f) * 0.015f * (1 - move);
    rot[B_PELVIS][1] = s * 0.10f * move;
    rot[B_SPINE][0] = 0.04f + 0.16f * run * move + breathe; rot[B_SPINE][1] = -s * 0.16f * move;
    rot[B_HEAD][0] = -rot[B_SPINE][0] * 0.7f; rot[B_HEAD][1] = s * 0.08f * move;
    float arm = (0.40f + 0.30f * run) * move;
    rot[B_LUARM][0] = -rth * 0.0f + s * arm; rot[B_RUARM][0] = -s * arm;
    rot[B_LUARM][2] = 0.07f + 0.05f * run; rot[B_RUARM][2] = -0.07f - 0.05f * run;
    rot[B_LFARM][0] = -(0.18f + 0.55f * run * move + 0.15f * fmaxf(0, -s) * move);
    rot[B_RFARM][0] = -(0.18f + 0.55f * run * move + 0.15f * fmaxf(0, s) * move);
    rot[B_LHAND][0] = -0.1f; rot[B_RHAND][0] = -0.1f;
    rot[B_CLOAK][0] = 0.06f + (0.30f + 0.45f * run) * move + sinf(ph * 2.0f) * 0.05f * move + breathe * 2;
    for (int b = 0; b < B_COUNT; b++) {
        float m[3][3]; rot_xyz(m, rot[b][0], rot[b][1], rot[b][2]);
        Vec3 h = v3(HEADS[b][0], HEADS[b][1], HEADS[b][2]);
        Xform *x = &c->bone_world[b];
        if (PARENT[b] < 0) { memcpy(x->m, m, sizeof(m)); x->t = v3add(h, v3(0, bob, 0)); continue; }
        const Xform *pp = &c->bone_world[(int)PARENT[b]];
        Vec3 ph3 = v3(HEADS[(int)PARENT[b]][0], HEADS[(int)PARENT[b]][1], HEADS[(int)PARENT[b]][2]);
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++)
            x->m[i][j] = pp->m[i][0] * m[0][j] + pp->m[i][1] * m[1][j] + pp->m[i][2] * m[2][j];
        x->t = v3add(pp->t, mulv(pp->m, v3sub(h, ph3)));
    }
}

// tonemap + gamma lookup: linear 0..4 in 1024 steps -> sRGB 0..255 (same curve as the offline bake)
static u8 tone_lut[1024]; static int tone_ready = 0;
static void tone_init(void)
{
    for (int i = 0; i < 1024; i++) {
        float c = i * (4.0f / 1023.0f);
        c = powf(1.0f - expf(-c * 1.15f), 1.0f / 2.2f) * 255.0f + 0.5f;
        tone_lut[i] = (u8)(c > 255 ? 255 : c);
    }
    tone_ready = 1;
}
static inline u8 tone(float c) { int i = (int)(c * (1023.0f / 4.0f)); if (i < 0) i = 0; if (i > 1023) i = 1023; return tone_lut[i]; }

void chr_skin(Character *c, const CharPose *p, Vec3 sun, WVert *out)
{
    if (!tone_ready) tone_init();
    float bob = (p->speed > 0.1f) ? (fabsf(cosf(p->phase)) - 0.6f) * 0.045f * (p->speed / 4.0f + 0.4f) : 0.0f;
    pose(c, p, bob);
    float sf = sinf(p->facing), cf = cosf(p->facing);
    static const float SUN[3] = { 2.6f, 2.236f, 1.716f }, SKY[3] = { 0.31f, 0.4092f, 0.62f }, BNC[3] = { 0.165f, 0.187f, 0.099f };
    for (int i = 0; i < c->nv; i++) {
        const Xform *a = &c->bone_world[c->bone0[i]], *b = &c->bone_world[c->bone1[i]];
        float w = c->w1[i];
        Vec3 ha = v3(HEADS[c->bone0[i]][0], HEADS[c->bone0[i]][1], HEADS[c->bone0[i]][2]);
        Vec3 hb = v3(HEADS[c->bone1[i]][0], HEADS[c->bone1[i]][1], HEADS[c->bone1[i]][2]);
        Vec3 pa = v3add(a->t, mulv(a->m, v3sub(c->bpos[i], ha)));
        Vec3 pb = v3add(b->t, mulv(b->m, v3sub(c->bpos[i], hb)));
        Vec3 pm = v3add(v3scale(pa, 1 - w), v3scale(pb, w));
        Vec3 nm = v3add(v3scale(mulv(a->m, c->bnrm[i]), 1 - w), v3scale(mulv(b->m, c->bnrm[i]), w));
        // model -> world (rotation about y by facing)
        Vec3 pw = v3(p->pos.x + pm.x * cf + pm.z * sf, p->pos.y + pm.y, p->pos.z - pm.x * sf + pm.z * cf);
        Vec3 nw = v3(nm.x * cf + nm.z * sf, nm.y, -nm.x * sf + nm.z * cf);
        float nl = sqrtf(v3dot(nw, nw)); if (nl > 1e-6f) nw = v3scale(nw, 1.0f / nl);
        float ndl = v3dot(nw, sun); if (ndl < 0) ndl = 0;
        float t = 0.5f + 0.5f * nw.y;
        float occ = 0.75f + 0.25f * (pm.y / 1.8f);          // a little ground occlusion near the feet
        WVert *o = &out[i];
        o->x = pw.x; o->y = pw.y; o->z = pw.z;
        u8 col[3];
        for (int k = 0; k < 3; k++) {
            float light = SUN[k] * ndl * p->lit + (BNC[k] * (1 - t) + SKY[k] * t) * occ;
            col[k] = tone(c->alb[i][k] * light);
        }
        o->r = col[0]; o->g = col[1]; o->b = col[2]; o->a = 0x80;
    }
}
