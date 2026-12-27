#pragma once
#include "types.h"

typedef struct __attribute__((packed)) { float x, y, z; u8 r, g, b, a; } WVert;                 // untextured, 16 bytes
typedef struct { s16 x, y, z, u, v; u8 r, g, b, a; u16 pad; } TVert;   // textured, 16 bytes: pos = chunk centre + xyz/64, uv/256
typedef struct { float cx, cy, cz, r; u32 vbase, nv, ibase, ntri, sbase, nsub; float min_dist, max_dist; } Chunk; // 48 bytes
// min/max_dist (0 = unlimited): camera-to-centre distance range in which the chunk is drawn (detail + tree LODs)
typedef struct { u16 tex, flags; u32 ibase, ntri, pad; } SubMesh;                               // 16 bytes; ibase in u16 units
#define SUB_BLEND    1         // vertex-alpha overlay layer (terrain)
#define SUB_CUTOUT   2         // alpha-tested texture (foliage, flowers, railings)
#define SUB_TWOSIDED 4         // no back-face culling (cards)
#define SUB_ADD      8         // additive (light shafts, glow), no depth write
#define SUB_NOREFLECT 32       // excluded from the mirrored floor-reflection pass
#define SUB_FLOOR    64        // reflective floor: vertex alpha from a Fresnel term each frame
#define SUB_FLICKER  128       // fire glow: vertex alpha scaled by Renderer.flicker
typedef struct { float x0, z0, x1, z1; } RectCol;
typedef struct { float x, z, r, pad; } CircCol;

typedef struct {
    u32 chunk_count, rect_count, circ_count, sub_count;
    const Chunk *chunks; const SubMesh *subs; const RectCol *rects; const CircCol *circs;
    const float *hf; u32 hf_n; float hf_x0, hf_cell;
    const u8 *shade; u32 sh_n; float sh_x0, sh_cell;
    const TVert *verts; const u16 *idx;
    Vec3 spawn, sun;       // sun = unit vector pointing TO the sun
} World;

int   world_init(World *w, const void *blob);
float world_height(const World *w, float x, float z);
float world_shade(const World *w, float x, float z);              // 0 = in shadow, 1 = sunlit
void  world_collide(const World *w, float *x, float *z, float radius);
int   world_blocked(const World *w, float x, float z, float radius);
