#pragma once
#include "types.h"
#include "world.h"

// Skinned character: a lofted-tube body bound to a 16-bone skeleton (2 bones per vertex),
// posed every frame on the EE and lit per vertex with the same sun/sky model as the baked world.
#define CHR_MAX_VERTS 768
#define CHR_MAX_TRIS  1400

typedef struct { float m[3][3]; Vec3 t; } Xform;

typedef struct {
    // bind pose (built once)
    int nv, ntri;
    Vec3 bpos[CHR_MAX_VERTS], bnrm[CHR_MAX_VERTS];
    u8 bone0[CHR_MAX_VERTS], bone1[CHR_MAX_VERTS]; float w1[CHR_MAX_VERTS];
    float alb[CHR_MAX_VERTS][3];                    // linear albedo
    u16 idx[CHR_MAX_TRIS * 3];
    // per-frame pose
    Xform bone_world[16];
} Character;

typedef struct {
    float phase;        // gait phase (radians)
    float speed;        // m/s
    float idle;         // seconds, for breathing
    float facing;       // radians, 0 = +z
    Vec3 pos;           // feet position
    float lit;          // 0..1 baked sun visibility at the character
} CharPose;

void chr_build(Character *c);
// Poses the skeleton, skins the mesh and lights it. Writes world-space untextured vertices.
void chr_skin(Character *c, const CharPose *p, Vec3 sun, WVert *out);
