#define CHR_DATA_IMPL
#include "character.h"

// ------------------------------------------------------------------ quaternions, small matrices
static inline Quat q_mul(Quat a, Quat b)
{
    return (Quat){ a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                   a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}
static inline Vec3 q_rot(Quat q, Vec3 v)
{
    Vec3 u = v3(q.x, q.y, q.z), t = v3scale(v3cross(u, v), 2);
    return v3add(v3add(v, v3scale(t, q.w)), v3cross(u, t));
}
static inline Quat q_norm(Quat q)
{ float s = 1.0f / fm_sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w); return (Quat){ q.x * s, q.y * s, q.z * s, q.w * s }; }
static inline Quat q_mix(Quat a, Quat b, float t)            // from a to b, the short way
{
    const float u = 1 - t, v = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0 ? -t : t;
    return q_norm((Quat){ a.x * u + b.x * v, a.y * u + b.y * v, a.z * u + b.z * v, a.w * u + b.w * v });
}
static inline Quat q_small(float x, float y, float z) { return q_norm((Quat){ x * 0.5f, y * 0.5f, z * 0.5f, 1 }); }      // small rotation vector
static inline Quat q_yaw(float a) { return (Quat){ 0, fm_sin(a * 0.5f), 0, fm_cos(a * 0.5f) }; }
static inline Vec3 v3norm(Vec3 a) { return v3scale(a, 1.0f / fm_sqrt(v3dot(a, a) + 1e-12f)); }

// Rotation that turns the bind limb (direction, hinge) into the posed one: R = [d h dxh] * [d0 h0 d0xh0]^T, as a quaternion.
typedef struct { Vec3 d, h, c; } Frame;
static Frame frame_of(Vec3 d, Vec3 h)
{ Frame f; f.d = v3norm(d); f.h = v3norm(v3sub(h, v3scale(f.d, v3dot(h, f.d)))); f.c = v3cross(f.d, f.h); return f; }
static Quat q_frames(const Frame *a, const Frame *b)
{
#define E3(i, j) (a->d.i * b->d.j + a->h.i * b->h.j + a->c.i * b->c.j)
    float xx = E3(x, x), yy = E3(y, y), zz = E3(z, z), t = xx + yy + zz; Quat q;
    if (t > -0.5f) q = (Quat){ E3(z, y) - E3(y, z), E3(x, z) - E3(z, x), E3(y, x) - E3(x, y), 1 + t };
    else if (xx > yy && xx > zz) q = (Quat){ 1 + xx - yy - zz, E3(x, y) + E3(y, x), E3(x, z) + E3(z, x), E3(z, y) - E3(y, z) };
    else if (yy > zz) q = (Quat){ E3(x, y) + E3(y, x), 1 + yy - xx - zz, E3(y, z) + E3(z, y), E3(x, z) - E3(z, x) };
    else q = (Quat){ E3(x, z) + E3(z, x), E3(y, z) + E3(z, y), 1 + zz - xx - yy, E3(y, x) - E3(x, y) };
#undef E3
    return q_norm(q);
}
static inline Vec3 joint(int b) { return v3(CHR_JOINT[b][0], CHR_JOINT[b][1], CHR_JOINT[b][2]); }

// ------------------------------------------------------------------ animation
static const u8 LEG[2][4] = { { B_THIGHL, B_SHINL, B_FOOTL, B_TOEL }, { B_THIGHR, B_SHINR, B_FOOTR, B_TOER } };
static Frame bind_thigh[2], bind_shin[2];
static const Vec3 HEEL = { 0, -0.095f, -0.055f }, BALL = { 0, -0.095f, 0.135f };         // contact points relative to the ankle

static void add_clip(const ChrClip *k, float t, float w, Quat *q, Vec3 *pel)              // t in frames
{
    int i = (int)t, j; float f = t - i; if (i >= k->frames) i = 0;
    j = i + 1 == k->frames ? 0 : i + 1;
    const s16 (*a)[4] = k->q + i * CHR_NBONES, (*b)[4] = k->q + j * CHR_NBONES;
    float wa = w * (1 - f) * (1 / 32767.0f), wb = w * f * (1 / 32767.0f);
    for (int n = 0; n < CHR_NBONES; n++) {
        float ax = a[n][0], ay = a[n][1], az = a[n][2], aw = a[n][3];
        float d = ax * q[n].x + ay * q[n].y + az * q[n].z + aw * q[n].w, u = d < 0 ? -wa : wa, v = d < 0 ? -wb : wb;    // same hemisphere as what is there
        q[n].x += ax * u + b[n][0] * v; q[n].y += ay * u + b[n][1] * v; q[n].z += az * u + b[n][2] * v; q[n].w += aw * u + b[n][3] * v;
    }
    wa = w * (1 - f) * 1e-4f; wb = w * f * 1e-4f;
    pel->x += k->pel[i][0] * wa + k->pel[j][0] * wb; pel->y += k->pel[i][1] * wa + k->pel[j][1] * wb; pel->z += k->pel[i][2] * wa + k->pel[j][2] * wb;
}

static void spring(float *x, float *v, float target, float k, float damp, float dt)       // damp 1 = no overshoot
{ *v += ((target - *x) * k - *v * 2 * damp * fm_sqrt(k)) * dt; *x += *v * dt; }

// Ground under a foot. More than a slope away from the body's own ground it belongs to something else (beyond a wall, below a
// ledge): the foot then stays at the body's height instead of reaching for it.
static float foot_ground(const Chr *c, float x, float z)
{
    const float y = c->mv.pos.y, g = level_ground(c->l, x, z, y, 0.42f), dx = x - c->mv.pos.x, dz = z - c->mv.pos.z;
    return fm_abs(g - y) > 0.06f + (c->clip ? 0.45f : 0.75f) * fm_sqrt(dx * dx + dz * dz) ? y : g;       // a lunge puts a foot far ahead, perhaps past a wall
}
static Vec3 ground_at(const Chr *c, float x, float z) { return v3(x, foot_ground(c, x, z), z); }

// Plants a foot at its present place: locks the contact point, its heading and the slope under it.
static void plant(Chr *c, Foot *f, Vec3 contact, Vec3 fwd)
{
    f->lock = ground_at(c, contact.x, contact.z); f->yaw = c->mv.yaw + f->dyaw;
    float a = level_ground(c->l, contact.x + fwd.x * 0.10f, contact.z + fwd.z * 0.10f, c->mv.pos.y, 0.42f);
    float b = level_ground(c->l, contact.x - fwd.x * 0.10f, contact.z - fwd.z * 0.10f, c->mv.pos.y, 0.42f);
    float s = (a - b) * 5.0f; f->slope_to = fm_abs(s) < 0.9f ? s : 0;
}

static void solve_leg(Chr *c, int s, Vec3 ankle, Quat foot, Vec3 fwd_pelvis)
{
    const u8 *b = LEG[s]; Vec3 hip = c->wp[b[0]], d = v3sub(ankle, hip), fw = q_rot(foot, v3(0, 0, 1));
    const float L0 = CHR_LEG0, L1 = CHR_LEG1, LM = (L0 + L1) * 0.9985f;
    float L = fm_sqrt(v3dot(d, d)); Vec3 dn = v3scale(d, 1.0f / (L + 1e-6f));
    // the knee's angle changes ever faster towards full stretch: slow down over the last centimetres instead of locking
    const float LS = (L0 + L1) * 0.975f; if (L > LS) L = LS + (LM - LS) * fm_ease((L - LS) / (LM - LS));
    // the knee points between the foot's and the pelvis' heading, slightly outwards
    Vec3 side = v3(fwd_pelvis.z, 0, -fwd_pelvis.x), pole = v3add(v3add(fw, fwd_pelvis), v3scale(side, s ? -0.2f : 0.2f));
    Vec3 hinge = v3norm(v3cross(pole, dn));
    float ca = fm_clamp((L0 * L0 + L * L - L1 * L1) / (2 * L0 * L), -1, 1), sa = fm_sqrt(1 - ca * ca);
    Vec3 th = v3add(v3scale(dn, ca), v3scale(v3cross(dn, hinge), sa));                    // dn turned about the hinge, knee forwards
    Vec3 knee = v3add(hip, v3scale(th, L0)), ank = v3add(hip, v3scale(dn, L));
    Frame ft = frame_of(th, hinge), fs = frame_of(v3sub(ank, knee), hinge);
    c->wq[b[0]] = q_frames(&ft, &bind_thigh[s]); c->wq[b[1]] = q_frames(&fs, &bind_shin[s]);
    Quat toe = c->wq[b[3]], old = c->wq[b[2]]; old.x = -old.x; old.y = -old.y; old.z = -old.z;
    c->wq[b[3]] = q_mul(foot, q_mul(old, toe)); c->wq[b[2]] = foot;
    c->wp[b[1]] = knee; c->wp[b[2]] = ank; c->wp[b[3]] = v3add(ank, q_rot(foot, v3sub(joint(b[3]), joint(b[2]))));
}

static void skin_matrices(Chr *c)
{
    for (int i = 0; i < CHR_NMATS; i++) {
        Quat q; Vec3 p, j;
        if (i < CHR_NBONES) { q = c->wq[i]; p = c->wp[i]; j = joint(i); }
        else if (i == CHR_NMATS - 1) {                     // the front of the tunic lies over the thigh that is further forward
            const Vec3 f = q_rot(c->wq[B_PELVIS], v3(0, 0, 1)); const float a = -v3dot(q_rot(c->wq[B_THIGHL], v3(0, 1, 0)), f), b = -v3dot(q_rot(c->wq[B_THIGHR], v3(0, 1, 0)), f);
            q = q_mix(c->wq[B_PELVIS], q_mix(c->wq[B_THIGHL], c->wq[B_THIGHR], fm_smooth(0.5f + (b - a) * 1.5f)), 0.64f); p = c->wp[B_PELVIS]; j = joint(B_PELVIS);
        }
        else if (i == CHR_NMATS - 2) {                     // the hem hangs from the pelvis; in a roll it lies over the thighs
            q = c->wq[B_PELVIS]; p = c->wp[B_PELVIS]; j = joint(B_PELVIS);
            if (c->ik < 0.999f) q = q_mix(q, q_mix(c->wq[B_THIGHL], c->wq[B_THIGHR], 0.5f), 0.65f * (1 - c->ik));
        }
        else {                                             // knees and elbows: half way between the two bones
            int a = CHR_HALF[i - CHR_NBONES][0], b = CHR_HALF[i - CHR_NBONES][1]; Quat u = c->wq[a], v = c->wq[b];
            float s = u.x * v.x + u.y * v.y + u.z * v.z + u.w * v.w < 0 ? -1 : 1;
            q = q_norm((Quat){ u.x + s * v.x, u.y + s * v.y, u.z + s * v.z, u.w + s * v.w }); p = c->wp[b]; j = joint(b);
        }
        float x2 = q.x + q.x, y2 = q.y + q.y, z2 = q.z + q.z, xx = q.x * x2, yy = q.y * y2, zz = q.z * z2, xy = q.x * y2, xz = q.x * z2, yz = q.y * z2, wx = q.w * x2, wy = q.w * y2, wz = q.w * z2;
        float (*m)[4] = c->skin[i].m;
        m[0][0] = 1 - yy - zz; m[0][1] = xy + wz; m[0][2] = xz - wy; m[0][3] = 0;
        m[1][0] = xy - wz; m[1][1] = 1 - xx - zz; m[1][2] = yz + wx; m[1][3] = 0;
        m[2][0] = xz + wy; m[2][1] = yz - wx; m[2][2] = 1 - xx - yy; m[2][3] = 0;
        m[3][0] = p.x - (m[0][0] * j.x + m[1][0] * j.y + m[2][0] * j.z);
        m[3][1] = p.y - (m[0][1] * j.x + m[1][1] * j.y + m[2][1] * j.z);
        m[3][2] = p.z - (m[0][2] * j.x + m[1][2] * j.y + m[2][2] * j.z); m[3][3] = 1;
    }
}

// Weights of the clips that walk another way than forwards. Between two neighbouring directions both play; the hips turn one way for
// going forwards and the other way for going back, and change over well past the side so that circling does not flicker.
static float directions(Chr *c, float dir, float dt)
{
#define DW(x) t[(x) - CHR_NGAIT]
    float t[CHR_NLOCO - CHR_NGAIT] = { 0 }, sum = 0, a = fm_abs(dir) * (4 / PI_F); const int l = dir > 0;       // a: 0 ahead, 2 to the side, 4 back
    c->back = c->back ? a > 1.55f : a > 2.45f;
    if (c->back) {
        if (a > 3) { DW(CLIP_BACK) = fm_min(a - 3, 1); DW(l ? CLIP_BACK_L : CLIP_BACK_R) = fm_max(4 - a, 0); }
        else { const float s = fm_min(3 - a, 1); DW(l ? CLIP_BSIDE_L : CLIP_BSIDE_R) = s; DW(l ? CLIP_BACK_L : CLIP_BACK_R) = 1 - s; }
    } else if (a > 1) { const float s = fm_min(a - 1, 1); DW(l ? CLIP_SIDE_L : CLIP_SIDE_R) = s; DW(l ? CLIP_FWD_L : CLIP_FWD_R) = 1 - s; }
    else DW(l ? CLIP_FWD_L : CLIP_FWD_R) = a;
    const float e = c->spd < 0.08f || c->clip ? 1 : fm_ease(9 * dt);
    for (int i = 0; i < CHR_NLOCO - CHR_NGAIT; i++) { c->dw[i] += (t[i] - c->dw[i]) * e; if (c->dw[i] < 0.004f) c->dw[i] = 0; sum += c->dw[i]; }
    return fm_min(sum, 1);
#undef DW
}

// Rolling and jumping back, no foot is on the ground and the clip moves the legs. In a swing the feet are planted as in a walk.
static int is_loose(int clip) { return clip && !(CHR_CLIP[clip].contact[0][0] | CHR_CLIP[clip].contact[0][1]); }

void chr_update(Chr *c, const ChrMove *m, float dt)
{
    c->mv = *m;
    // ---- an action begins, changes or ends: fade over from whatever the pose was
    const int acting = m->clip != 0, loose = is_loose(m->clip), was_loose = is_loose(c->clip);
    if (m->clip != c->clip || m->clip_t < c->clip_t) {
        memcpy(c->from, c->last, sizeof(c->from)); c->from_pel = c->last_pel; c->mix = 0;
        if (!acting) { c->phase = was_loose || c->foot[0].lock_z_rel > c->foot[1].lock_z_rel ? 0.05f : 0.55f; c->spd = m->speed; }       // go on from the foot in front; dodges end on the left
        if (loose || was_loose) for (int s = 0; s < 2; s++) { c->foot[s].planted = 0; c->foot[s].step_t = 0; }
    }
    c->clip = m->clip; c->clip_t = m->clip_t; c->mix = fm_min(c->mix + dt * (loose ? 14 : acting ? 11 : 6), 1);
    const float mix = fm_smooth(c->mix); c->ik = loose ? fm_min(c->ik, 1 - mix) : fm_max(c->ik, mix);
    if (acting) c->spd = m->speed;
    // ---- which two clips, and how far along
    c->spd += fm_max((m->speed - c->spd) * fm_ease(12 * dt), -12 * dt);          // no faster than the player brakes: a wall stops them at once
    if (m->speed == 0 && c->spd < 0.02f) c->spd = 0;
    int k = 0; while (k < CHR_NGAIT - 2 && c->spd >= CHR_CLIP[k + 1].speed) k++;
    const ChrClip *A = &CHR_CLIP[k], *B = &CHR_CLIP[k + 1];
    float w = fm_clamp((c->spd - A->speed) / (B->speed - A->speed), 0, 1), stride = k ? A->stride + (B->stride - A->stride) * w : B->stride * (0.5f + 0.5f * w);
    const float amp = k ? 1 : 0.5f + 0.5f * w, other = directions(c, m->dir, dt), ahead = 1 - other; int side = -1; float most = 0;
    if (other > 0) { stride *= ahead; for (int i = 0; i < CHR_NLOCO - CHR_NGAIT; i++) { stride += c->dw[i] * CHR_CLIP[CHR_NGAIT + i].stride * amp; if (c->dw[i] > most) { most = c->dw[i]; side = i; } } }
    if (k == 0) w = fm_smooth(w * 1.6f);                    // little shuffling between standing and walking
    int standing = !acting && k == 0 && w < 0.5f && m->speed < 0.30f;
    if (standing && c->spd < 0.05f) c->phase = c->foot[0].lock_z_rel < c->foot[1].lock_z_rel ? 0.60f : 0.10f;     // next start: the rear foot steps first
    c->phase += m->speed * dt / stride; c->phase -= (int)c->phase;
    c->idle += dt; while (c->idle >= CHR_CLIP[CLIP_IDLE].time) c->idle -= CHR_CLIP[CLIP_IDLE].time;

    Quat q[CHR_NBONES]; Vec3 pel = v3(0, 0, 0); memset(q, 0, sizeof(q));
    float ta = k ? c->phase * A->frames : c->idle / A->time * A->frames, tb = c->phase * B->frames;
    const float wa = k ? (1 - w) * ahead : 1 - w, wb = w * ahead, wo = k ? 1 : w;
    if (acting) { const ChrClip *X = &CHR_CLIP[m->clip]; add_clip(X, fm_clamp(m->clip_t, 0, 1) * (X->frames - 1.001f), 1, q, &pel); }
    else {
    if (wa > 0.001f) add_clip(A, ta, wa, q, &pel);
    if (wb > 0.001f) add_clip(B, tb, wb, q, &pel);
    if (other > 0) for (int i = 0; i < CHR_NLOCO - CHR_NGAIT; i++) if (c->dw[i] * wo > 0.001f) add_clip(&CHR_CLIP[CHR_NGAIT + i], c->phase * CHR_CLIP[CHR_NGAIT + i].frames, c->dw[i] * wo, q, &pel);
    }
    for (int i = 0; i < CHR_NBONES; i++) { q[i] = c->mix < 1 ? q_mix(c->from[i], q_norm(q[i]), mix) : q_norm(q[i]); c->last[i] = q[i]; }
    if (c->mix < 1) pel = v3add(v3scale(c->from_pel, 1 - mix), v3scale(pel, mix));
    c->last_pel = pel;

    // ---- springs: lean into turns, pitch with acceleration, chest and head lead the turn, with a little overshoot
    float ln = fm_clamp(m->turn * m->speed * 0.022f, -0.20f, 0.20f), pt = fm_clamp(m->accel * 0.020f, -0.13f, 0.15f), tw = fm_clamp(m->turn * 0.085f, -0.38f, 0.38f);
    spring(&c->lean, &c->lean_v, ln, 70, 0.65f, dt); spring(&c->pitch, &c->pitch_v, pt, 80, 0.55f, dt); spring(&c->twist, &c->twist_v, tw, 60, 0.7f, dt);
    const float ln_ = c->lean, pt_ = c->pitch, tw_ = c->twist; c->lean *= c->ik; c->pitch *= c->ik; c->twist *= c->ik;       // not while rolling
    pel.x += c->lean * 0.55f; pel.y -= 0.35f * c->lean * c->lean; pel.z += c->pitch * 0.12f;
    q[B_PELVIS] = q_mul(q_small(c->pitch * 0.3f, 0, -c->lean), q[B_PELVIS]);
    q[B_SPINE1] = q_mul(q_small(c->pitch * 0.35f, c->twist * 0.25f, 0), q[B_SPINE1]);
    q[B_SPINE2] = q_mul(q_small(c->pitch * 0.35f, c->twist * 0.35f, c->lean * 0.25f), q[B_SPINE2]);
    q[B_NECK] = q_mul(q_small(-c->pitch * 0.45f, c->twist * 0.45f, c->lean * 0.3f), q[B_NECK]);
    q[B_HEAD] = q_mul(q_small(-c->pitch * 0.45f, c->twist * 0.45f, c->lean * 0.3f), q[B_HEAD]);

    // ---- forward kinematics straight into world space
    c->lean = ln_; c->pitch = pt_; c->twist = tw_;
    Quat root = q_yaw(m->yaw);
    float lie = 0;                                          // without planted feet the whole body follows the slope
    if (loose) { const float a = fm_sin(m->yaw) * 0.35f, b = fm_cos(m->yaw) * 0.35f; lie = fm_clamp((foot_ground(c, m->pos.x + a, m->pos.z + b) - foot_ground(c, m->pos.x - a, m->pos.z - b)) / 0.7f, -0.6f, 0.6f); }
    c->tilt += (lie - c->tilt) * fm_ease(16 * dt); if (c->tilt * c->tilt * (1 - c->ik) > 1e-6f) root = q_mul(root, q_small(-c->tilt * (1 - c->ik), 0, 0));
    for (int i = 0; i < CHR_NBONES; i++) {
        int p = CHR_PARENT[i]; Quat l = q_norm(q[i]);
        if (p < 0) { c->wq[i] = q_mul(root, l); c->wp[i] = v3add(m->pos, q_rot(root, v3add(joint(i), pel))); }
        else { c->wq[i] = q_mul(c->wq[p], l); c->wp[i] = v3add(c->wp[p], q_rot(c->wq[p], v3sub(joint(i), joint(p)))); }
    }

    // ---- feet: a planted foot keeps its contact point, heading and slope in the world until the clip lifts it
    const int lead = w > 0.5f || k == 0;                    // the idle clip never lifts a foot: starting and stopping go by the walk
    const ChrClip *D = lead ? B : A; int fr = (int)(lead ? tb : ta); if (other > 0.5f && side >= 0) { D = &CHR_CLIP[CHR_NGAIT + side]; fr = (int)(c->phase * D->frames); }
    if (acting) { D = &CHR_CLIP[m->clip]; fr = (int)(fm_clamp(m->clip_t, 0, 1) * (D->frames - 1.001f)); }
    if (fr >= D->frames) fr = 0;
    Vec3 fwd = v3(fm_sin(m->yaw), 0, fm_cos(m->yaw)), way = v3(fm_sin(m->yaw + m->dir), 0, fm_cos(m->yaw + m->dir)), ank[2]; Quat fq[2]; float need = 0;
    for (int s = 0; s < 2; s++) {
        // the pose is a blend of two frames: the foot is let go as soon as the second one lifts it
        Foot *f = &c->foot[s]; int kind = standing ? 2 : D->contact[fr][s] && D->contact[fr + 1 < D->frames ? fr + 1 : 0][s] ? D->contact[fr][s] : 0; const u8 *b = LEG[s]; Vec3 a0 = c->wp[b[2]], fdir;
        const float was_y = f->off.y + f->ease_y; int mode;       // how the foot's height is found this time
        if (f->step_t > 0 || loose) kind = 0;
        // heading and slope (f->yaw is only valid while planted)
        if (kind && f->planted) f->dyaw = fm_clamp(fm_wrap(f->yaw - m->yaw), -0.7f, 0.7f); else f->dyaw -= f->dyaw * fm_ease(12 * dt);
        if (!kind) f->slope_to = 0;
        f->slope += (f->slope_to - f->slope) * fm_ease(18 * dt);
        fq[s] = q_mul(q_yaw(f->dyaw), c->wq[b[2]]); fdir = q_rot(fq[s], v3(0, 0, 1));
        if (fm_abs(f->slope) > 0.01f) { Vec3 ax = v3norm(v3(fdir.z, 0, -fdir.x)); fq[s] = q_mul(q_small(-f->slope * ax.x, 0, -f->slope * ax.z), fq[s]); }
        Vec3 rel = q_rot(fq[s], kind == 1 || (kind == 2 && f->planted == 1) ? HEEL : (kind == 2 && !f->planted ? HEEL : BALL)), ct = v3add(a0, rel);
        if (kind) {
            int ref = kind == 1 && f->planted < 2 ? 1 : 3;                               // heel until the foot is flat, then the ball
            rel = q_rot(fq[s], ref == 3 ? BALL : HEEL); ct = v3add(a0, rel);
            if (!f->planted) { plant(c, f, v3add(ct, f->off), fdir); f->yaw = m->yaw + f->dyaw; }
            else if (ref != f->ref) { Vec3 o = v3add(f->ank, rel); o = ground_at(c, o.x, o.z); f->lock = o; }
            f->ref = ref; f->planted = kind; mode = 1 + ref;
            if (acting) { const float y = foot_ground(c, f->lock.x, f->lock.z); if (fm_abs(y - f->lock.y) > 0.05f) { f->lock.y = y; f->mode = -1; } }       // dropped off something in mid-swing
            Vec3 off = v3sub(f->lock, ct); float r = off.x * off.x + off.z * off.z, lim = 0.30f;
            // a swing out of a walk or a run: a foot that is far from where the swing wants it takes a quick step there
            if (acting && r > 0.10f * 0.10f && (c->foot[!s].step_t <= 0 || r > 0.25f * 0.25f)) { f->step_t = 0.001f; f->from = off; f->from_yaw = f->dyaw; f->planted = 0; }
            if (r > lim * lim) { float g = lim / fm_sqrt(r); off.x *= g; off.z *= g; f->lock.x = ct.x + off.x; f->lock.z = ct.z + off.z; }
            f->off.x = off.x; f->off.z = off.z; f->off.y = off.y;
            if (standing) {                                 // settle: take a small step when a foot is left too far from its place
                float ay = fm_abs(fm_wrap(f->yaw - m->yaw)), other = c->foot[!s].step_t; r = off.x * off.x + off.z * off.z;
                if (other <= 0 && (r > 0.06f * 0.06f || ay > 0.42f) && (c->settle += dt) > 0.10f) { f->step_t = 0.001f; f->from = f->off; f->from_yaw = f->dyaw; f->planted = 0; c->settle = 0; }
            }
        } else {
            f->planted = 0; mode = f->step_t > 0;
            float g = foot_ground(c, a0.x + f->off.x + fwd.x * 0.08f, a0.z + f->off.z + fwd.z * 0.08f) - m->pos.y;
            if (loose) g = 0;
            f->gy += (g - f->gy) * fm_ease(14 * dt);
            if (f->step_t > 0) {
                f->step_t += dt * (acting ? 4.0f : 3.0f); float t = fm_smooth(f->step_t), h = fm_clamp(f->step_t, 0, 1);
                if (acting) { const Vec3 e = v3add(a0, q_rot(fq[s], f->ref == 1 ? HEEL : BALL)); f->from.x = f->lock.x - e.x; f->from.z = f->lock.z - e.z; }       // the pose is still changing: step from the place on the ground
                f->off = v3(f->from.x * (1 - t), f->gy + 0.22f * h * (1 - h), f->from.z * (1 - t)); f->dyaw = f->from_yaw * (1 - t);
                if (f->step_t >= 1) f->step_t = 0;
                if (!standing && !acting) f->step_t = 0;
            } else { float e = fm_ease(9 * dt); f->off.x -= f->off.x * e; f->off.z -= f->off.z * e; f->off.y += (f->gy - f->off.y) * fm_ease(16 * dt); }
        }
        // Swinging, landing, standing and stepping each find the foot's height their own way. Carry the difference over a change
        // and fade it out: a leg that is nearly straight turns a jump of a centimetre into a jerk of the knee.
        if (mode != f->mode) f->ease_y = fm_clamp(was_y - f->off.y, -0.30f, 0.30f);
        f->mode = mode; f->ease_y -= f->ease_y * fm_ease((f->ease_y < 0 ? 24 : 18) * dt);
        ank[s] = v3add(a0, f->off); ank[s].y += f->ease_y; f->ank = ank[s];
        f->lock_z_rel = (ank[s].x - m->pos.x) * way.x + (ank[s].z - m->pos.z) * way.z;
        // how far must the hips come down for this leg to reach?
        Vec3 h = c->wp[b[0]]; float dx = ank[s].x - h.x, dz = ank[s].z - h.z, L = (CHR_LEG0 + CHR_LEG1) * 0.992f, v = L * L - dx * dx - dz * dz;
        need = fm_max(need, h.y - (ank[s].y + (v > 0.09f ? fm_sqrt(v) : 0.3f)));
    }
    need = fm_min(need, 0.30f) * c->ik; c->drop += (need - c->drop) * fm_ease((need > c->drop ? 40 : 9) * dt); if (c->drop < need - 0.03f) c->drop = need - 0.03f;
    if (c->drop > 1e-4f) for (int i = 0; i < CHR_NBONES; i++) c->wp[i].y -= c->drop;
    Vec3 pf = q_rot(c->wq[B_PELVIS], v3(0, 0, 1)); pf.y = 0;
    for (int s = 0; s < 2; s++) {
        const u8 *b = LEG[s]; Quat k[4]; for (int i = 0; i < 4; i++) k[i] = c->wq[b[i]];
        if (c->ik > 0.001f) solve_leg(c, s, ank[s], fq[s], pf);
        if (c->ik < 0.999f) {                               // an action moves the legs itself
            for (int i = 0; i < 4; i++) c->wq[b[i]] = q_mix(k[i], c->wq[b[i]], c->ik);
            for (int i = 1; i < 4; i++) c->wp[b[i]] = v3add(c->wp[b[i - 1]], q_rot(c->wq[b[i - 1]], v3sub(joint(b[i]), joint(b[i - 1]))));
        }
    }
    if (c->ik < 0.999f) {                                   // fading in and out of an action must not push a boot into the ground
        float up = 0;
        for (int s = 0; s < 2; s++) for (int i = 0; i < 2; i++) {
            const int b = LEG[s][2 + i]; const Vec3 p = v3add(c->wp[b], q_rot(c->wq[b], i ? v3(0, -0.028f, 0.075f) : HEEL)); up = fm_max(up, foot_ground(c, p.x, p.z) - p.y);
        }
        up = fm_min(up, 0.2f) * fm_min((1 - c->ik) * 12, 1); if (up > 0) for (int i = 0; i < CHR_NBONES; i++) c->wp[i].y += up;
    }
    skin_matrices(c);

    // ---- light at the chest, eased over time so that probe cells and doorways do not pop
    LightProbe p; level_light(c->l, v3(m->pos.x, m->pos.y + 1.1f, m->pos.z), &p);
    if (!c->lp_ok) { c->lp = p; c->lp_ok = 1; }
    else {
        float e = fm_ease(5 * dt), *a = &c->lp.sh[0][0], *b = &p.sh[0][0];
        for (int i = 0; i < 12; i++) a[i] += (b[i] - a[i]) * e;
        for (int i = 0; i < 3; i++) c->lp.sun_color[i] += (p.sun_color[i] - c->lp.sun_color[i]) * e;
        c->lp.sun_vis += (p.sun_vis - c->lp.sun_vis) * fm_ease(8 * dt); c->lp.exposure += (p.exposure - c->lp.exposure) * e; c->lp.sun_dir = p.sun_dir;
    }
}

// ------------------------------------------------------------------ meshes
#define BLOB_V (1 + 2 * BLOB_SEG)
#define SHD_V (SHD_ROWS * SHD_COLS)
#define BLOB_T (3 * BLOB_SEG)
#define SHD_T ((SHD_ROWS - 1) * (SHD_COLS - 1) * 2)
static DynVert vtx[CHR_NVERTS] __attribute__((aligned(64))), rimv[CHR_NVERTS] __attribute__((aligned(64))), shv[SHD_V], blv[3 * BLOB_V];
static u16 rimi[CHR_NTRIS * 3], shi[SHD_T * 3], bli[3 * BLOB_T * 3];
static DynMesh mesh[GAME_MAX_MESHES];

// Tonemap table: the bake's filmic curve and gamma (grade() in levels/lakehouse/tools/common.py), indexed by the float's own exponent
// and top mantissa bits: 64 steps per octave from 2^-9 to 2^4.
#define TONE_LO (118 << 6)
#define TONE_N (13 << 6)
static float tone[TONE_N];
#define CHR_SUN 0.72f               // the figure shades itself: cloth folds and limbs hide part of a low sun
typedef union { float f; s32 i; } FI;

static float inv_alb[CHR_NCLASS][3], alb[CHR_NCLASS][3];
static void tables(void)                                     // once, at load: libm is slow
{
    static int ready; if (ready) return;
    // Hair is lit as if it were skin and gets its colour from the texture alone: both share triangles along the hairline, and
    // tone(albedo * E) / albedo is far larger for a dark colour, which would run over the skin texels as a bright band.
    ready = 1; for (int k = 0; k < CHR_NCLASS; k++) for (int j = 0; j < 3; j++) { float a = CHR_ALBEDO[k == 4 ? 3 : k][j]; alb[k][j] = powf(a, 2.2f) / PI_F; inv_alb[k][j] = 128.0f / a; }
    for (int i = 0; i < TONE_N; i++) {
        FI u; u.i = ((TONE_LO + i) << 17) + (1 << 16); float x = u.f;
        x = x * (2.51f * x + 0.03f) / (x * (2.43f * x + 0.59f) + 0.14f); if (x > 1) x = 1;
        x += 0.010f * fm_clamp(1 - 3 * x, 0, 1); tone[i] = powf(x, 1 / 2.2f);
    }
    for (int i = 0; i < CHR_NVERTS; i++) { vtx[i].u = CHR_UV[i][0]; vtx[i].v = CHR_UV[i][1]; rimv[i].u = rimv[i].v = 0; }
    int n = 0;
    for (int r = 0; r + 1 < SHD_ROWS; r++) for (int k = 0; k + 1 < SHD_COLS; k++) {
        u16 a = r * SHD_COLS + k, b = a + 1, d = a + SHD_COLS, e = d + 1, t[6] = { a, d, b, b, d, e };
        memcpy(shi + n, t, 12); n += 6;
    }
    n = 0;
    for (int b = 0; b < 3; b++) for (int k = 0; k < BLOB_SEG; k++) {
        u16 o = b * BLOB_V, i0 = o + 1 + k, i1 = o + 1 + (k + 1) % BLOB_SEG, j0 = i0 + BLOB_SEG, j1 = i1 + BLOB_SEG, t[9] = { o, i1, i0, i0, j1, j0, i0, i1, j1 };
        memcpy(bli + n, t, 18); n += 9;
    }
}

// One colour class: E(n) = c[0] + c[1..3].n + c[4] * max(0, dot(n, sun) * wrap.x + wrap.y), already times albedo / pi * exposure.
typedef struct __attribute__((aligned(16))) { float c[5][4], sun[4], h[4], view[4], inv[4]; float wa, wb, spec, sheen; } ClassLight;

static inline u32 grade(float r, float g, float b, const float *inv, u32 a)
{
    FI u; s32 i, j, k;
    u.f = r; i = (u.i >> 17) - TONE_LO; u.f = g; j = (u.i >> 17) - TONE_LO; u.f = b; k = (u.i >> 17) - TONE_LO;
    i = i < 0 ? 0 : (i >= TONE_N ? TONE_N - 1 : i); j = j < 0 ? 0 : (j >= TONE_N ? TONE_N - 1 : j); k = k < 0 ? 0 : (k >= TONE_N ? TONE_N - 1 : k);
    r = tone[i]; g = tone[j]; b = tone[k];
    // cool shadows, warm highlights, a touch of saturation, as in the bake
    float l = 0.2126f * r + 0.7152f * g + 0.0722f * b, l2 = l * l, s = 1 - 3 * l2, h = 2 * l2 - 1; if (s < 0) s = 0; if (h < 0) h = 0;
    r = (l + (r - l) * 1.04f) * (1 - 0.0227f * s + 0.0227f * h); g = (l + (g - l) * 1.04f) * (1 + 0.0045f * h); b = (l + (b - l) * 1.04f) * (1 + 0.0364f * s - 0.0273f * h);
    i = (s32)(r * inv[0]); j = (s32)(g * inv[1]); k = (s32)(b * inv[2]);
    i = i > 255 ? 255 : i; j = j > 255 ? 255 : j; k = k > 255 ? 255 : k;
    return (u32)i | (u32)j << 8 | (u32)k << 16 | a;
}

#ifdef CHR_VERIFY
static DynVert vfy[CHR_NVERTS]; float chr_verify_pos; int chr_verify_col, chr_verify_rim;       // test: C loop against VU0 loop
#endif
static u8 rimf[CHR_NVERTS];                                  // strength of the rim light per vertex
#ifdef _EE
// VU0 macro mode version of the C loop below (same maths, same result to a level or so). Registers: vf16-20 the light's
// columns, vf21 sun, vf22 (wa, wb), vf23 half vector, vf24 view, vf27-31 constants; vf12 position, vf25 normal, vf26.x n.sun.
static const float VK[9][4] __attribute__((aligned(16))) = {
    { 0.2126f, 0.7152f, 0.0722f, 0.002f }, { -0.04f, -0.04f, -0.04f, 1.04f }, { 1, -1, 0, 255.0f }, { -3, 2, 0, 0 }, { 1, 1, 1, 1 },
    { -0.0227f, 0, 0.0364f, 0 }, { 0.0227f, 0.0045f, -0.0273f, 0 }, { 0.15f, 2.5f, 0, 0 }, { 0, 0, 0, 0 } };
static const s32 VI[2][4] __attribute__((aligned(16))) = { { TONE_LO, TONE_LO, TONE_LO, TONE_LO }, { TONE_N - 1, TONE_N - 1, TONE_N - 1, 0 } };
static void skin_class(const Chr *c, int v0, int v1, const ClassLight *L, u32 alpha, int rim)
{
    const ChrVert *s = &CHR_VERT[v0], *end = &CHR_VERT[v1]; DynVert *o = &vtx[v0]; u8 *rf = &rimf[v0]; const Mat *sk = c->skin;
    float rv[4] __attribute__((aligned(16))) = { L->spec, L->sheen, 0, 0 };
    __asm__ volatile(
        "lqc2 $vf16, 0(%0)\n lqc2 $vf17, 16(%0)\n lqc2 $vf18, 32(%0)\n lqc2 $vf19, 48(%0)\n lqc2 $vf20, 64(%0)\n"
        "lqc2 $vf21, 80(%0)\n lqc2 $vf23, 96(%0)\n lqc2 $vf24, 112(%0)\n lqc2 $vf22, 144(%0)\n"
        "lqc2 $vf27, 0(%1)\n lqc2 $vf28, 16(%1)\n lqc2 $vf29, 32(%1)\n lqc2 $vf30, 48(%1)\n lqc2 $vf31, 64(%1)\n" : : "r"(L), "r"(VK) : "memory");
    const float *inv = L->inv;
    for (; s < end; s++, o++, rf++) {
        const Mat *a = &sk[s->b0], *b = &sk[s->b1]; u32 col;
        __asm__ __volatile__("pref 0, 128(%0)\n pref 1, 112(%1)" : : "r"(s), "r"(o));
        __asm__ volatile(
            "lqc2 $vf1, 0(%[s])\n   lqc2 $vf8, 0(%[b])\n  lqc2 $vf9, 16(%[b])\n lqc2 $vf10, 32(%[b])\n lqc2 $vf11, 48(%[b])\n"
            "vsub.w $vf3, $vf0, $vf1\n lqc2 $vf4, 0(%[a])\n  lqc2 $vf5, 16(%[a])\n lqc2 $vf6, 32(%[a])\n lqc2 $vf7, 48(%[a])\n lqc2 $vf2, 16(%[s])\n"
            "vmulaw.xyz $ACC, $vf8, $vf1w\n   vmaddw.xyz $vf4, $vf4, $vf3w\n   vmulaw.xyz $ACC, $vf9, $vf1w\n   vmaddw.xyz $vf5, $vf5, $vf3w\n"
            "vmulaw.xyz $ACC, $vf10, $vf1w\n  vmaddw.xyz $vf6, $vf6, $vf3w\n   vmulaw.xyz $ACC, $vf11, $vf1w\n  vmaddw.xyz $vf7, $vf7, $vf3w\n"
            "vmulax.xyz $ACC, $vf4, $vf2x\n   vmadday.xyz $ACC, $vf5, $vf2y\n  vmaddz.xyz $vf25, $vf6, $vf2z\n"
            "vmulax.xyz $ACC, $vf4, $vf1x\n   vmadday.xyz $ACC, $vf5, $vf1y\n  vmaddaz.xyz $ACC, $vf6, $vf1z\n vmaddw.xyz $vf12, $vf7, $vf0w\n"
            "vmul.xyz $vf14, $vf25, $vf25\n   vaddy.x $vf14, $vf14, $vf14y\n   vaddz.x $vf14, $vf14, $vf14z\n  vrsqrt $Q, $vf0w, $vf14x\n"
            "qmfc2 $8, $vf12\n sw $8, 0(%[o])\n dsrl32 $9, $8, 0\n sw $9, 4(%[o])\n pcpyud $10, $8, $8\n sw $10, 8(%[o])\n"
            "vwaitq\n vmulq.xyz $vf25, $vf25, $Q\n"
            "vmul.xyz $vf26, $vf25, $vf21\n   vaddy.x $vf26, $vf26, $vf26y\n   vaddz.x $vf26, $vf26, $vf26z\n"
            "vmulaw.xyz $ACC, $vf16, $vf0w\n  vmulx.x $vf15, $vf26, $vf22x\n   vaddy.x $vf15, $vf15, $vf22y\n  vmaxx.x $vf15, $vf15, $vf0x\n"
            "vmaddax.xyz $ACC, $vf17, $vf25x\n vmadday.xyz $ACC, $vf18, $vf25y\n vmaddaz.xyz $ACC, $vf19, $vf25z\n vmaddx.xyz $vf15, $vf20, $vf15x\n"
            "vmaxw.xyz $vf15, $vf15, $vf27w\n"
            "lq $11, 0(%[vi])\n lq $12, 16(%[vi])\n qmfc2 $8, $vf15\n"
            "psrlw $8, $8, 17\n psubw $8, $8, $11\n pminw $8, $8, $12\n pmaxw $8, $8, $0\n psllw $8, $8, 2\n"          // three table offsets
            "dsrl32 $9, $8, 0\n pcpyud $10, $8, $8\n sll $8, $8, 0\n sll $10, $10, 0\n addu $8, $8, %[tone]\n addu $9, $9, %[tone]\n addu $10, $10, %[tone]\n"
            "lw $8, 0($8)\n lw $9, 0($9)\n lw $10, 0($10)\n pextlw $8, $9, $8\n pcpyld $8, $10, $8\n qmtc2 $8, $vf15\n"
            "vmul.xyz $vf14, $vf15, $vf27\n   lqc2 $vf13, 0(%[inv])\n lqc2 $vf10, 80(%[vk])\n lqc2 $vf11, 96(%[vk])\n vaddy.x $vf14, $vf14, $vf14y\n vaddz.x $vf14, $vf14, $vf14z\n"
            "vmulax.xyz $ACC, $vf28, $vf14x\n vmaddw.xyz $vf15, $vf15, $vf28w\n vmulx.x $vf14, $vf14, $vf14x\n"
            "vmulaw.xy $ACC, $vf29, $vf0w\n   vmaddx.xy $vf14, $vf30, $vf14x\n  vmul.xyz $vf15, $vf15, $vf13\n  vmaxx.xy $vf14, $vf14, $vf0x\n"
            "vmulaw.xyz $ACC, $vf31, $vf0w\n  vmaddax.xyz $ACC, $vf10, $vf14x\n vmaddy.xyz $vf14, $vf11, $vf14y\n"
            "vmul.xyz $vf15, $vf15, $vf14\n   vminiw.xyz $vf15, $vf15, $vf29w\n vftoi0.xyz $vf15, $vf15\n"
            "qmfc2 $8, $vf15\n ppach $8, $0, $8\n ppacb $8, $0, $8\n sll %[col], $8, 8\n srl %[col], %[col], 8\n"
            : [col] "=r"(col) : [s] "r"(s), [a] "r"(a), [b] "r"(b), [o] "r"(o), [vi] "r"(VI), [tone] "r"(tone), [inv] "r"(inv), [vk] "r"(VK) : "$8", "$9", "$10", "$11", "$12", "memory");
        *(u32 *)&o->r = col | alpha;
        if (rim) {
            s32 q;
            __asm__ volatile(
                "lqc2 $vf10, 112(%[vk])\n vmul.xyz $vf4, $vf25, $vf23\n vmul.xyz $vf5, $vf25, $vf24\n lqc2 $vf11, 0(%[rv])\n"
                "vaddy.x $vf4, $vf4, $vf4y\n vaddy.x $vf5, $vf5, $vf5y\n vaddx.x $vf6, $vf26, $vf10x\n vaddz.x $vf4, $vf4, $vf4z\n vaddz.x $vf5, $vf5, $vf5z\n vmuly.x $vf6, $vf6, $vf10y\n"
                "vmaxx.x $vf4, $vf4, $vf0x\n vabs.x $vf5, $vf5\n vmaxx.x $vf6, $vf6, $vf0x\n vsubx.w $vf7, $vf0, $vf5x\n vmul.x $vf4, $vf4, $vf4\n vminiw.x $vf6, $vf6, $vf0w\n"
                "vmulw.x $vf5, $vf31, $vf7w\n vsub.y $vf8, $vf0, $vf0\n vmul.x $vf4, $vf4, $vf4\n vmul.x $vf5, $vf5, $vf5\n vmul.x $vf4, $vf4, $vf4\n vmul.x $vf5, $vf5, $vf5\n"
                "vmulax.x $ACC, $vf4, $vf11x\n vmaddy.x $vf4, $vf5, $vf11y\n vmulx.x $vf4, $vf4, $vf6x\n vftoi12.x $vf4, $vf4\n qmfc2 %[q], $vf4\n sll %[q], %[q], 0\n sra %[q], %[q], 4\n"
                : [q] "=r"(q) : [vk] "r"(VK), [rv] "r"(rv) : "memory");
            *rf = q > 255 ? 255 : q;
        }
    }
}
#endif
#if !defined(_EE) || defined(CHR_VERIFY)
#ifdef _EE
#define skin_class skin_class_c
#endif
static void skin_class(const Chr *c, int v0, int v1, const ClassLight *L, u32 alpha, int rim)
{
    for (int i = v0; i < v1; i++) {
        const ChrVert *s = &CHR_VERT[i]; const float (*a)[4] = c->skin[s->b0].m, (*b)[4] = c->skin[s->b1].m; float w1 = s->w1, w0 = 1 - w1, m[4][3];
        for (int j = 0; j < 4; j++) for (int k = 0; k < 3; k++) m[j][k] = a[j][k] * w0 + b[j][k] * w1;
        float x = m[0][0] * s->x + m[1][0] * s->y + m[2][0] * s->z + m[3][0], y = m[0][1] * s->x + m[1][1] * s->y + m[2][1] * s->z + m[3][1], z = m[0][2] * s->x + m[1][2] * s->y + m[2][2] * s->z + m[3][2];
        float nx = m[0][0] * s->nx + m[1][0] * s->ny + m[2][0] * s->nz, ny = m[0][1] * s->nx + m[1][1] * s->ny + m[2][1] * s->nz, nz = m[0][2] * s->nx + m[1][2] * s->ny + m[2][2] * s->nz;
        float il = 1.0f / fm_sqrt(nx * nx + ny * ny + nz * nz); nx *= il; ny *= il; nz *= il;
        float nl = nx * L->sun[0] + ny * L->sun[1] + nz * L->sun[2], d = nl * L->wa + L->wb, e[3]; if (d < 0) d = 0;
        for (int k = 0; k < 3; k++) { e[k] = L->c[0][k] + L->c[1][k] * nx + L->c[2][k] * ny + L->c[3][k] * nz + L->c[4][k] * d; if (e[k] < 0.002f) e[k] = 0.002f; }
        DynVert *o = &vtx[i]; o->x = x; o->y = y; o->z = z; u32 col = grade(e[0], e[1], e[2], L->inv, alpha); memcpy(&o->r, &col, 4);
        if (rim) {                                           // grazing sun: a broad highlight around the half vector and an edge glow
            float nh = nx * L->h[0] + ny * L->h[1] + nz * L->h[2], nv = 1 - fm_abs(nx * L->view[0] + ny * L->view[1] + nz * L->view[2]), r = 0;
            if (nl > -0.15f) { if (nh < 0) nh = 0; nh *= nh; nh *= nh; nh *= nh; nv *= nv; nv *= nv; r = (nh * L->spec + nv * L->sheen) * fm_min((nl + 0.15f) * 2.5f, 1); }
            int q = (int)(r * 256.0f); rimf[i] = q > 255 ? 255 : q;
        }
    }
}
#undef skin_class
#endif

// ------------------------------------------------------------------ shadows
static inline void put(DynVert *v, float x, float y, float z, float a) { v->x = x; v->y = y; v->z = z; v->u = v->v = 0; v->r = v->g = v->b = 0; v->a = (u8)(fm_clamp(a, 0, 1) * 128.0f); }

static void blob(DynVert *v, Vec3 o, Vec3 fwd, float rx, float rz, float a, float sx, float sz)      // soft ellipse lying on the slope (sx, sz)
{
    static const float C[BLOB_SEG] = { 1, 0.80902f, 0.30902f, -0.30902f, -0.80902f, -1, -0.80902f, -0.30902f, 0.30902f, 0.80902f };
    static const float S[BLOB_SEG] = { 0, 0.58779f, 0.95106f, 0.95106f, 0.58779f, 0, -0.58779f, -0.95106f, -0.95106f, -0.58779f };
    put(v, o.x, o.y + 0.012f, o.z, a);
    for (int k = 0; k < BLOB_SEG; k++) {
        float p = C[k] * rx, q = S[k] * rz, dx = fwd.z * p + fwd.x * q, dz = -fwd.x * p + fwd.z * q;
        put(v + 1 + k, o.x + dx * 0.55f, o.y + 0.012f + (dx * sx + dz * sz) * 0.55f, o.z + dz * 0.55f, a * 0.52f);
        put(v + 1 + BLOB_SEG + k, o.x + dx, o.y + 0.012f + dx * sx + dz * sz, o.z + dz, 0);
    }
}

static float seg_u(Vec3 a, Vec3 b, float h, const Vec3 *r)      // lateral position of a limb at height h (clamped to its ends)
{ float t = fm_clamp((h - a.y) / (fm_abs(b.y - a.y) < 1e-3f ? 1e-3f : b.y - a.y), 0, 1); return (a.x + (b.x - a.x) * t) * r->x + (a.z + (b.z - a.z) * t) * r->z; }

// Outline of any pose at height y, as seen along the sun: every limb that crosses this height, or comes near it, widens it.
static int outline(const Chr *c, float y, const Vec3 *r, float *l0, float *r1)
{
    *l0 = 1e9f; *r1 = -1e9f;
    for (int b = 0; b < CHR_NBONES; b++) {
        const int p = CHR_PARENT[b]; if (p < 0 || b == B_FINGL || b == B_FINGR || b == B_CLAVL || b == B_CLAVR) continue;
        const Vec3 *q = &c->wp[b], *o = &c->wp[p]; const float e = b == B_HEAD ? 0.11f : b <= B_NECK ? 0.15f : b >= B_THIGHL ? 0.075f : 0.05f, lo = fm_min(q->y, o->y) - e, hi = fm_max(q->y, o->y) + e;
        if (y < lo || y > hi) continue;
        const float u = seg_u(*q, *o, y, r); *l0 = fm_min(*l0, u - e); *r1 = fm_max(*r1, u + e);
    }
    return *r1 > *l0;
}
static int sun_shadow(Chr *c, float alpha)
{
    // The low sun throws a very long shadow. Rows lie across it at growing distance; each asks which height of the body
    // the sun ray through it passes, and takes the silhouette's left and right edge there.
    const LightProbe *p = &c->lp; Vec3 L = p->sun_dir, o = c->mv.pos; float hl = fm_sqrt(L.x * L.x + L.z * L.z);
    if (p->sun_vis * alpha < 0.03f || L.y < 0.03f || hl < 0.2f) return 0;
    Vec3 d = v3(-L.x / hl, 0, -L.z / hl), r = v3(d.z, 0, -d.x); float tn = L.y / hl, far = fm_min(9.5f, 1.85f / tn), base = o.x * r.x + o.z * r.z;
    far = fm_min(far, level_raycast(c->l, v3(o.x, o.y + 0.9f, o.z), d, far, 0.05f)); if (far < 0.3f) return 0;
    const Vec3 *w = c->wp; Vec3 head = v3add(w[B_HEAD], q_rot(c->wq[B_HEAD], v3(0, 0.10f, 0.0f)));
    for (int i = 0; i < SHD_ROWS; i++) {
        float f = i / (float)(SHD_ROWS - 1), s = -0.10f + (far + 0.10f) * f * (0.45f + 0.55f * f), cx = o.x + d.x * s, cz = o.z + d.z * s;
        float gl = level_ground(c->l, cx - r.x * 0.3f, cz - r.z * 0.3f, o.y, 0.42f), gr = level_ground(c->l, cx + r.x * 0.3f, cz + r.z * 0.3f, o.y, 0.42f);
        float gm = (gl + gr) * 0.5f, h = fm_max(s, 0) * tn + gm - o.y, pen = 0.020f + 0.012f * fm_max(s, 0), l0, l1, r0, r1, gap = 0;      // blur grows with distance
        float a = alpha * p->sun_vis * 0.62f * (1 - fm_smooth(s / 9.5f)) * (i == 0 ? 0 : 1) * (far < 9.4f && i == SHD_ROWS - 1 && far < 1.8f / tn ? 0.0f : 1);
        float ya = h + o.y;
        if (h > 1.84f || fm_abs(gl - gr) > 0.7f || fm_abs(gm - o.y) > 1.2f) a = 0;
        if (c->ik < 0.6f) { if (!outline(c, ya, &r, &l0, &r1)) { l0 = r1 = o.x * r.x + o.z * r.z; a = 0; } l1 = r0 = (l0 + r1) * 0.5f; }      // rolling
        else if (ya < w[B_THIGHL].y - 0.10f) {                    // two legs
            float u[2], e[2];
            for (int k = 0; k < 2; k++) {
                const u8 *b = LEG[k]; int low = ya < w[b[2]].y; u[k] = low ? w[b[2]].x * r.x + w[b[2]].z * r.z : ya < w[b[1]].y ? seg_u(w[b[2]], w[b[1]], ya, &r) : seg_u(w[b[1]], w[b[0]], ya, &r);
                e[k] = 0.052f + 0.030f * fm_clamp((ya - w[b[2]].y) * 1.4f, 0, 1);
                if (low) { Vec3 fw = q_rot(c->wq[b[2]], v3(0, 0, 1)); e[k] = 0.05f + 0.06f * fm_abs(fw.x * r.x + fw.z * r.z); u[k] += 0.05f * (fw.x * r.x + fw.z * r.z); }
            }
            int k = u[0] < u[1] ? 0 : 1; l0 = u[k] - e[k]; l1 = u[k] + e[k]; r0 = u[!k] - e[!k]; r1 = u[!k] + e[!k]; gap = r0 - l1;
            if (gap < 0) { l1 = r0 = (l1 + r0) * 0.5f; gap = 0; if (l0 > r0) l0 = r0; if (r1 < l1) r1 = l1; }
        } else if (c->clip) { if (!outline(c, ya, &r, &l0, &r1)) { l0 = r1 = o.x * r.x + o.z * r.z; a = 0; } l1 = r0 = (l0 + r1) * 0.5f; }      // swinging: the arms may be anywhere
        else {                                               // trunk, arms and head as one shape
            float uc, ec;
            if (ya > w[B_NECK].y + 0.09f) { uc = head.x * r.x + head.z * r.z; float q = (ya - head.y) * 8.0f; ec = 0.088f * fm_sqrt(fm_max(1 - q * q, 0)); }
            else {
                uc = ya < w[B_SPINE2].y ? seg_u(w[B_PELVIS], w[B_SPINE2], ya, &r) : seg_u(w[B_SPINE2], w[B_NECK], ya, &r);
                Vec3 sx = q_rot(c->wq[B_SPINE2], v3(1, 0, 0)); float fr = fm_abs(sx.x * r.x + sx.z * r.z);              // chest seen from the front or the side
                ec = (0.115f + 0.055f * fr) * (1 - 0.65f * fm_smooth((ya - w[B_CLAVL].y - 0.01f) * 11));
            }
            l0 = uc - ec; r1 = uc + ec;
            for (int k = 0; k < 2; k++) {
                int b = k ? B_UARMR : B_UARML; const Vec3 *q = &w[b]; float ye = q[1].y, yh = q[2].y - 0.10f, u, e = 0.045f;
                if (ya > q[0].y + 0.05f || ya < fm_min(yh, ye)) continue;
                u = ya > ye ? seg_u(q[1], q[0], ya, &r) : seg_u(q[2], q[1], ya, &r); l0 = fm_min(l0, u - e); r1 = fm_max(r1, u + e);
            }
            l1 = r0 = (l0 + r1) * 0.5f;
        }
        float mid = a * fm_clamp(1 - gap / (2 * pen), 0, 1), cm = (l1 + r0) * 0.5f, in = fm_min(pen, gap * 0.5f), u[7] = { l0 - pen, l0 + pen * 0.7f, l1 - 0.001f, cm, r0 + 0.001f, r1 - pen * 0.7f, r1 + pen };
        (void)in; if (u[1] > u[2]) u[1] = u[2];
        if (u[5] < u[4]) u[5] = u[4];
        float al[7] = { 0, a, a, mid, a, a, 0 }; DynVert *v = shv + i * SHD_COLS;
        for (int k = 0; k < 7; k++) { float t = u[k] - base; put(v + k, cx + r.x * t, gm + (gr - gl) * t * (1 / 0.6f) + 0.016f, cz + r.z * t, al[k]); }
    }
    return 1;
}

static u16 rimm[CHR_NVERTS]; static int rimn;                // compact numbering of the vertices the rim mesh uses
static inline u16 rim_vert(int i, const int *rc, u8 a)
{
    if (rimm[i]) return rimm[i] - 1;
    DynVert *t = &rimv[rimn]; const DynVert *v = &vtx[i]; int q = rimf[i];
    t->x = v->x; t->y = v->y; t->z = v->z; t->r = q * rc[0] >> 8; t->g = q * rc[1] >> 8; t->b = q * rc[2] >> 8; t->a = a; rimm[i] = ++rimn; return rimn - 1;
}

int chr_meshes(Chr *c, Vec3 cam, float alpha, const DynMesh **out)
{
    int n = 0; *out = mesh; const LightProbe *p = &c->lp; Vec3 o = c->mv.pos, fwd = v3(fm_sin(c->mv.yaw), 0, fm_cos(c->mv.yaw));
    // ---- shadows first: contact shadow under the body and each foot, then the long sun shadow
    float e = 0.32f, gx = level_ground(c->l, o.x + e, o.z, o.y, 0.42f) - level_ground(c->l, o.x - e, o.z, o.y, 0.42f), gz = level_ground(c->l, o.x, o.z + e, o.y, 0.42f) - level_ground(c->l, o.x, o.z - e, o.y, 0.42f);
    float sx = fm_abs(gx) < 0.6f ? gx / (2 * e) : 0, sz = fm_abs(gz) < 0.6f ? gz / (2 * e) : 0, amb = 1 - 0.35f * p->sun_vis;
    Vec3 pv = c->wp[B_PELVIS]; pv.y = o.y + (pv.x - o.x) * sx + (pv.z - o.z) * sz;
    blob(blv, pv, fwd, 0.44f, 0.46f, 0.34f * amb, sx, sz);
    for (int s = 0; s < 2; s++) {
        const u8 *b = LEG[s]; Quat fq = c->wq[b[2]]; Vec3 a = v3scale(v3add(c->wp[b[2]], c->wp[b[3]]), 0.5f), fd = q_rot(fq, v3(0, 0, 1)); fd.y = 0; fd = v3norm(fd);
        float gy = o.y + (a.x - o.x) * sx + (a.z - o.z) * sz, h = fm_max(fm_min(c->wp[b[2]].y - 0.095f, c->wp[b[3]].y - 0.028f) - gy, 0);
        if (c->foot[s].planted && h < 0.05f) gy = c->foot[s].lock.y;
        a.y = gy; blob(blv + (1 + s) * BLOB_V, a, fd, 0.085f + 0.15f * h, 0.185f + 0.10f * h, 0.62f * fm_clamp(1 - h * 4.0f, 0, 1), sx, sz);
    }
    mesh[n++] = (DynMesh){ blv, bli, 3 * BLOB_V, 3 * BLOB_T, -1, DYN_MUL };
    if (sun_shadow(c, 1)) mesh[n++] = (DynMesh){ shv, shi, SHD_V, SHD_T, -1, DYN_MUL };
    if (alpha <= 0.01f) return n;

    // ---- light per colour class
    Vec3 view = v3norm(v3sub(cam, v3(o.x, o.y + 1.1f, o.z))), L = p->sun_dir, h = v3norm(v3add(view, L)); float vh = 1 - fm_max(v3dot(view, h), 0), fres = 0.04f + 0.96f * vh * vh * vh * vh * vh;
    static const float WRAP[CHR_NCLASS][2] = { { 0.90f, 0.10f }, { 0.90f, 0.10f }, { 1, 0 }, { 0.76f, 0.24f }, { 0.85f, 0.15f } }, SPEC[CHR_NCLASS] = { 0.5f, 0.4f, 1.6f, 0.5f, 1.3f }, SHEEN[CHR_NCLASS] = { 0.75f, 0.65f, 0.5f, 0.45f, 0.8f };
    int rim = p->sun_vis > 0.04f; u32 al = (u32)(alpha * 128.0f) << 24; float sm = fm_max(p->sun_color[0], fm_max(p->sun_color[1], p->sun_color[2])) + 1e-6f;
    float rc[3] = { fm_sqrt(p->sun_color[0] / sm), fm_sqrt(p->sun_color[1] / sm), fm_sqrt(p->sun_color[2] / sm) }, rs = p->sun_vis * alpha * fm_min(sm * p->exposure * 0.06f, 1.2f);
    for (int k = 0; k < CHR_NCLASS; k++) {
        ClassLight cl;
        for (int j = 0; j < 3; j++) {
            float s = alb[k][j] * p->exposure; cl.inv[j] = inv_alb[k][j]; cl.c[4][j] = p->sun_color[j] * p->sun_vis * s * CHR_SUN;
            for (int t = 0; t < 4; t++) cl.c[t][j] = p->sh[j][t] * s;
        }
        if (k == 3) { cl.c[4][0] *= 1.06f; cl.c[4][2] *= 0.94f; }                         // light through skin
        cl.sun[0] = L.x; cl.sun[1] = L.y; cl.sun[2] = L.z; cl.h[0] = h.x; cl.h[1] = h.y; cl.h[2] = h.z; cl.view[0] = view.x; cl.view[1] = view.y; cl.view[2] = view.z;
        cl.wa = WRAP[k][0]; cl.wb = WRAP[k][1]; cl.spec = SPEC[k] * fres * rs * 1.6f; cl.sheen = SHEEN[k] * rs;
#ifdef CHR_VERIFY
        int v0 = CHR_CLASS_V[k], v1 = CHR_CLASS_V[k + 1]; static u8 rf[CHR_NVERTS];
        skin_class_c(c, v0, v1, &cl, al, rim); memcpy(vfy + v0, vtx + v0, (v1 - v0) * sizeof(DynVert)); memcpy(rf + v0, rimf + v0, v1 - v0);
        skin_class(c, v0, v1, &cl, al, rim);
        for (int i = v0; i < v1; i++) {
            const DynVert *a = &vfy[i], *b = &vtx[i]; float d = fm_abs(a->x - b->x) + fm_abs(a->y - b->y) + fm_abs(a->z - b->z); if (d > chr_verify_pos) chr_verify_pos = d;
            int e[4] = { a->r - b->r, a->g - b->g, a->b - b->b, rim ? rf[i] - rimf[i] : 0 };
            for (int j = 0; j < 4; j++) { int q = e[j] < 0 ? -e[j] : e[j]; if (j < 3 && q > chr_verify_col) chr_verify_col = q; if (j >= 3 && q > chr_verify_rim) chr_verify_rim = q; }
        }
#else
        skin_class(c, CHR_CLASS_V[k], CHR_CLASS_V[k + 1], &cl, al, rim);
#endif
    }
    for (int i = 0; i < CHR_NPAGES; i++)
        mesh[n++] = (DynMesh){ vtx + CHR_PAGE_V[i], CHR_IDX + CHR_PAGE_T[i] * 3, CHR_PAGE_V[i + 1] - CHR_PAGE_V[i], CHR_PAGE_T[i + 1] - CHR_PAGE_T[i], i, alpha < 0.995f ? DYN_BLEND : 0 };
    if (rim) {                                               // only triangles that catch some of it
        int nt = 0, rq[3] = { (int)(rc[0] * 256), (int)(rc[1] * 256), (int)(rc[2] * 256) }; u8 ra = al >> 24; rimn = 0; memset(rimm, 0, sizeof(rimm));
        for (int i = 0; i < CHR_NPAGES; i++) {
            const u16 *ix = CHR_IDX + CHR_PAGE_T[i] * 3, *end = CHR_IDX + CHR_PAGE_T[i + 1] * 3; int b = CHR_PAGE_V[i];
            for (; ix < end; ix += 3) { int p0 = ix[0] + b, p1 = ix[1] + b, p2 = ix[2] + b; if ((rimf[p0] | rimf[p1] | rimf[p2]) > 7) { rimi[nt] = rim_vert(p0, rq, ra); rimi[nt + 1] = rim_vert(p1, rq, ra); rimi[nt + 2] = rim_vert(p2, rq, ra); nt += 3; } }
        }
        if (nt) mesh[n++] = (DynMesh){ rimv, rimi, rimn, nt / 3, -1, DYN_ADD };
    }
    return n;
}

Vec3 chr_way(const Chr *c, int bone, Vec3 bind) { return q_rot(c->wq[bone], bind); }
Vec3 chr_point(const Chr *c, int bone, Vec3 bind) { return v3add(c->wp[bone], q_rot(c->wq[bone], v3sub(bind, joint(bone)))); }
u32 chr_grade(const float e[3], const float inv[3], u32 alpha) { return grade(e[0], e[1], e[2], inv, alpha); }

int chr_textures(const GameTex **out)
{ static GameTex t[CHR_NPAGES]; for (int i = 0; i < CHR_NPAGES; i++) t[i].name = CHR_TEX[i]; *out = t; return CHR_NPAGES; }

void chr_init(Chr *c, const Level *l, const ChrMove *m)
{
    memset(c, 0, sizeof(*c)); c->l = l; c->mv = *m; c->phase = 0.6f; c->mix = c->ik = 1; tables();
    for (int i = 0; i < CHR_NBONES; i++) c->last[i].w = 1;
    for (int s = 0; s < 2; s++) {
        Vec3 h = joint(LEG[s][0]), k = joint(LEG[s][1]), a = joint(LEG[s][2]);
        bind_thigh[s] = frame_of(v3sub(k, h), v3(1, 0, 0)); bind_shin[s] = frame_of(v3sub(a, k), v3(1, 0, 0));
    }
    chr_update(c, m, 1 / 60.0f);
}
