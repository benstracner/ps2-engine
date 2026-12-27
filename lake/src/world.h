#pragma once
#include "types.h"

typedef struct __attribute__((packed)) { float x, y, z; u8 r, g, b, a; } WVert;                 // untextured, 16 bytes
typedef struct { s16 x, y, z, u, v; u8 r, g, b, a; u16 pad; } TVert;   // textured, 16 bytes: pos = centre + xyz*ps, uv = uv*us
typedef struct { float cx, cy, cz, r; u32 vbase, nv, ibase, ntri, sbase, nsub; float min_dist, max_dist, ps, us; u32 flags, pad; } Chunk; // 64 bytes
typedef struct { u16 tex, flags; u32 ibase, ntri, pad; } SubMesh;                               // 16 bytes
#define SUB_BLEND    1         // vertex-alpha blend (terrain layers, submerged shore)
#define SUB_CUTOUT   2         // alpha-tested texture (foliage, grass, reeds)
#define SUB_TWOSIDED 4         // no back-face culling (cards)
#define SUB_ADD      8         // additive (sun glow), no depth write
#define SUB_NOREFLECT 32       // excluded from the mirrored water-reflection pass
#define SUB_WATER    256       // lake surface: Fresnel vertex alpha each frame, scrolling ripples
#define SUB_SCROLL   512       // uv animated (clouds, mist, water)
#define SUB_NOFOG    1024
#define SUB_MUL      2048      // detail map multiplied into the framebuffer (Cd * As)
#define SUB_LMAP     4096      // baked lightmap page
#define CH_NEAR_LOD  0x10000  // chunk flags (upper bits): detailed LOD, skipped in the reflection
#define CH_FAR_LOD   0x20000  // distant LOD of near objects: drawn at any distance in the reflection
typedef struct { float x, z, r, pad; } CircCol;

typedef struct {
    u32 chunk_count, circ_count, sub_count;
    const Chunk *chunks; const SubMesh *subs; const CircCol *circs;
    const float *hf; u32 hf_n; float hf_x0, hf_z0, hf_cell;
    const TVert *verts; const u16 *idx;
    Vec3 spawn, sun;       // sun = unit vector pointing TO the sun
    float jx0, jz0, jx1, jz1, jy;      // jetty deck rectangle and height
    float lake_x0, lake_z0, lake_x1, lake_z1;   // bounds of the water surface
} World;

int   world_init(World *w, const void *blob);
float world_height(const World *w, float x, float z);
float world_ground(const World *w, float x, float z);             // terrain or jetty deck
void  world_collide(const World *w, float *x, float *z, float radius);
