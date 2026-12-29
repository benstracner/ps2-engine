#pragma once
// Runtime form of level.bin (written by engine/tools/pack.py; the numpy dtypes there must match these structs).
#include "types.h"
#include "level_api.h"

// material flags
enum { MF_BLEND = 1, MF_CUTOUT = 2, MF_TWOSIDED = 4, MF_ADD = 8, MF_MUL = 16, MF_WATER = 32, MF_FLOOR = 64,
       MF_SCROLL_WATER = 128, MF_SCROLL_CLOUD = 256, MF_SCROLL_MIST = 512, MF_FLICKER = 1024 };
enum { PASS_MAIN = 0, PASS_LAKE = 1, PASS_FLOOR = 2, PASS_COUNT = 3 };     // geometry passes (material "passes")

typedef struct { s16 tex; u16 flags; u8 zone, passes; s8 order; u8 pad; float k; u32 cls; } Material;   // 16 bytes

// A batch is one VU1 load: up to 76 strip vertices of one material, close together. dat points at finished VIF data:
//   qw 0 [NOP NOP STCYCL UNPACK] 1-2 header, 3 [STCYCL NOP NOP UNPACK], positions (s16 x 4), [UNPACK], uvs (s16 x 2),
//   [UNPACK], colours (u8 x 4), [STCYCL MSCNT], padding.
typedef struct { float cx, cy, cz, r; u32 dat, qwc, nvert, ntri; } VBatch;                              // 32 bytes
// Consecutive batches (their data is contiguous too) of one material.
typedef struct { float cx, cy, cz, r; float lx, lz, min2, max2; u32 first, count, mat, ntri; } Group;  // 48 bytes

typedef struct { char name[16]; u32 flags; u32 dat; u32 nlevel; u32 pad; } LvTex;  // dat: 128,64,32,16,8 px levels, CLUT
#define LTF_ALPHA 1              // the texture's alpha is used
typedef struct { float q[4][3], out[3], c[3], pad[2]; } Portal;                                          // 80 bytes
typedef struct { float x0, y0, z0, x1, y1, z1; } BoxF;
typedef struct { float x0, z0, x1, z1, y0, y1; u32 axis_z, pad; } FloorF;
typedef struct { float x, z, r, y0, y1; } CylF;
typedef struct { u32 zone; float x0, y0, z0, dx, dy, dz; u32 nx, ny, nz, first, pad; } ProbeGrid;
typedef struct { float p[8][3]; } Shaft;
typedef struct { float x, y, z, w, h; } Fire;
typedef struct { char name[16]; float x, y, z, yaw, pitch; } StdView;

typedef struct { u32 n, ofs; } Sect;
enum { S_MAT, S_GROUP, S_BATCH, S_LIST0, S_LIST1, S_LIST2, S_TEX, S_PORTAL, S_ZONEBOX, S_FLOOR, S_BOX, S_CYL, S_GRID,
       S_PROBE, S_SHAFT, S_FIRE, S_VIEW, S_HF, S_PROP, S_VIF, S_TEXDATA, S_COUNT };

typedef struct {
    char magic[4]; u32 version, size, pad;
    float spawn[3], spawn_yaw, sun_dir[3], sun_energy, sun_color[3], floor_y;
    float lake[4];                                // x0 z0 x1 z1
    float gain[2], exposure[2];                   // [ZONE_OUT, ZONE_IN]
    float bounds[4], min_ground;
    float hf_x0, hf_z0, hf_cell; u32 hf_nx, hf_nz;
    u32 own_shafts, own_fires;                    // the level brings these as geometry: the engine only adds dust
    float in_view[4];                             // x, z, distance: from farther away the room is not drawn (0 = always)
    Sect s[S_COUNT];
} LevelHdr;

struct Level {
    const LevelHdr *h;
    const Material *mat; const Group *grp; const VBatch *bat; const u16 *list[PASS_COUNT]; u32 nlist[PASS_COUNT];
    const LvTex *tex; u32 ntex;
    const Portal *portal; u32 nportal;
    const BoxF *zbox, *box; u32 nzbox, nbox;
    const FloorF *floor; u32 nfloor;
    const CylF *cyl; u32 ncyl;
    const ProbeGrid *grid; u32 ngrid; const float *probe;
    const Shaft *shaft; u32 nshaft; const Fire *fire; u32 nfire;
    const StdView *view; u32 nview;
    const Prop *prop; u32 nprop;
    const float *hf;
    const QW *vif; const u8 *texdata;
    Vec3 sun;
};

int   level_init(Level *l, const void *blob);          // blob: 128-byte aligned level.bin
int   level_find_tex(const Level *l, const char *name); // -1 = not there
float level_height(const Level *l, float x, float z);  // terrain only
