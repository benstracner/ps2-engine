#pragma once
// Player character: skeleton, clips, foot planting, skinning, lighting, shadows. Mesh, skeleton and clips are data
// (chr_data.h, written by engine/tools/chr/build_chr.py). Platform independent; VU0 fast paths under _EE.
#include "game.h"
#include "chr_data.h"
#include <math.h>
#include <string.h>

// ---- cheap maths (the EE's libm is slow software; sqrt and division are fine)
#define PI_F 3.14159265f
#ifdef _EE
static inline float fm_sqrt(float x) { float r; __asm__("sqrt.s %0, %1" : "=f"(r) : "f"(x)); return r; }
#else
static inline float fm_sqrt(float x) { return sqrtf(x); }
#endif
static inline float fm_abs(float x) { return x < 0 ? -x : x; }
static inline float fm_min(float a, float b) { return a < b ? a : b; }
static inline float fm_max(float a, float b) { return a > b ? a : b; }
static inline float fm_clamp(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
static inline float fm_wrap(float a)                       // to -pi..pi, for |a| < 1e5
{ float k = a * (0.5f / PI_F); int i = (int)(k + (k < 0 ? -0.5f : 0.5f)); return a - i * (2 * PI_F); }
static inline float fm_sin(float a)                        // error < 2e-4
{
    a = fm_wrap(a);
    if (a > PI_F * 0.5f) a = PI_F - a; else if (a < -PI_F * 0.5f) a = -PI_F - a;
    float s = a * a; return a * (0.9999966f + s * (-0.16664824f + s * (0.00830629f - s * 0.00018363f)));
}
static inline float fm_cos(float a) { return fm_sin(a + PI_F * 0.5f); }
static inline float fm_atan2(float y, float x)             // error < 2e-3
{
    float ax = fm_abs(x), ay = fm_abs(y), m = fm_max(ax, ay); if (m < 1e-9f) return 0;
    float t = fm_min(ax, ay) / m, s = t * t, r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * t + t;
    if (ay > ax) r = PI_F * 0.5f - r;
    if (x < 0) r = PI_F - r;
    return y < 0 ? -r : r;
}
static inline float fm_ease(float x) { return 1.0f - 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x); }   // 1 - exp(-x)
static inline float fm_smooth(float t) { t = fm_clamp(t, 0, 1); return t * t * (3 - 2 * t); }

typedef struct { float x, y, z, w; } Quat;
typedef struct __attribute__((aligned(16))) { float m[4][4]; } Mat;      // columns: x axis, y axis, z axis, translation

// What the player controller tells the character each step.
typedef struct { Vec3 pos; float yaw, speed, turn, accel, dir; int clip; float clip_t; } ChrMove;      // feet, facing, m/s, rad/s, m/s^2 (all as really moved); dir: way it moves,
                                                         // relative to yaw; clip: action being played, 0 = none, and how far along it is, 0..1

typedef struct {                                         // one foot's planting state
    Vec3 lock, off, ank, from;                           // locked world contact; offset from the clip; corrected ankle; step start
    float yaw, dyaw, from_yaw;                           // heading while planted, and its difference from the body
    float slope, slope_to, gy, step_t, lock_z_rel;       // ground slope and height, idle step 0..1, place ahead of the hips
    float ease_y;                                        // height left over from the last change of state, fades out
    int mode;                                            // 0 swing, 1 settling step, 2 on the heel, 4 on the ball
    int planted, ref;                                    // contact kind in the clip (0 swing, 1 heel, 2 flat, 3 ball); 1 heel, 3 ball
} Foot;

#define SHD_ROWS 14
#define SHD_COLS 7
#define BLOB_SEG 10
typedef struct {
    const Level *l; ChrMove mv;
    float phase, idle, blend, spd;                       // gait cycle 0..1, idle clip time, smoothed clip speed
    float lean, lean_v, pitch, pitch_v, twist, twist_v;  // springs: into the turn, with acceleration, head and chest lead
    float dw[CHR_NLOCO - CHR_NGAIT]; int back;          // weights of the clips that walk sideways and backwards; hips turned for walking back
    float settle, drop;                                  // wait before a settling step; pelvis lowered to reach the lower foot
    int clip; float clip_t, mix, ik, tilt;               // action; fade from the pose at the last change; how far the feet are planted; lie of the ground
    Quat from[CHR_NBONES], last[CHR_NBONES]; Vec3 from_pel, last_pel;       // pose to fade from; the last one
    Foot foot[2];
    LightProbe lp; int lp_ok;
    Quat wq[CHR_NBONES]; Vec3 wp[CHR_NBONES];            // world pose
    Mat skin[CHR_NMATS];
} Chr;

void chr_init(Chr *c, const Level *l, const ChrMove *m);
void chr_update(Chr *c, const ChrMove *m, float dt);     // clips, blending, foot planting, IK (the pose is valid after this)
int  chr_meshes(Chr *c, Vec3 cam, float alpha, const DynMesh **out);     // skins, lights, shadows; alpha 0..1 (0 = hidden)
int  chr_textures(const GameTex **out);
Vec3 chr_point(const Chr *c, int bone, Vec3 bind);       // where a point of the bind pose is now, moving with this bone
Vec3 chr_way(const Chr *c, int bone, Vec3 bind);         // the same for a direction
u32  chr_grade(const float e[3], const float inv[3], u32 alpha);         // light to vertex colour; inv = 128 / mean colour of the texture
