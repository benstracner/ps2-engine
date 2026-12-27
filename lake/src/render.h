#pragma once
#include "types.h"
#include "world.h"

typedef struct { Vec3 pos; float yaw, pitch; } Camera;

#define RDR_MAX_BATCHES 2048
#define RDR_BATCH_VERTS 30000          // < 32767 (GIF tag NLOOP limit), multiple of 3
#define BATCH_HDR_QW    12             // DMA tag, A+D GIF tag, 9 register writes (last: PRIM), REGLIST GIF tag

// GS PRIM register values
#define PRIM_TRI_GOURAUD    0x0B       // TRIANGLE | IIP
#define PRIM_TRI_GOURAUD_A  0x4B       // ... | ABE
#define PRIM_TRI_TEX_FOG    0x3B       // TRIANGLE | IIP | TME | FGE (STQ)
#define PRIM_TRI_TEX_FOG_A  0x7B       // ... | ABE
#define PRIM_TRI_TEX        0x1B       // TRIANGLE | IIP | TME (STQ), no fog
#define PRIM_TRI_TEX_A      0x5B       // ... | ABE

// alpha modes (ALPHA_1 register selection)
#define AMODE_NONE   0
#define AMODE_VERTEX 1                 // Cd' = (Cs - Cd) * As + Cd   (terrain blend layers)
#define AMODE_FIXED  2                 // Cd' = (Cs - Cd) * FIX + Cd  (character shadow)
#define AMODE_CUTOUT 3                 // no blending; alpha test discards texels with A < 0x40
#define AMODE_ADD    4                 // Cd' = Cs * As + Cd, depth test on, depth write off
#define AMODE_MUL    5                 // Cd' = Cd * As (detail maps; 0x80 = 1.0), depth write off
#define AMODE_ZCLEAR 6                 // Cd kept, depth test ALWAYS, Z written (clears depth after the reflection)
#define AMODE_BLENDCUT 7               // vertex-alpha blend + alpha test (cut-out cards that fade with distance)

// Each batch in the output: [DMA tag][A+D GIF tag][TEX0 TEX1 MIPTBP1 MIPTBP2 CLAMP ALPHA TEST ZBUF][REGLIST GIF tag][verts]
// The header is reserved here and filled by the platform backend (it knows the VRAM layout).
typedef struct { QW *hdr; QW *first; u32 nverts; u16 prim; s16 tex; u8 amode, textured; } Batch;

typedef struct {
    Vec3 pos, right, up, fwd;
    float fx, fy, cx, cy, zscale, invfar;
    QW *buf, *cur, *limit;
    Batch batches[RDR_MAX_BATCHES]; int nbatch; int overflow;
    int mirror;                        // 1 while drawing the floor reflection (world mirrored in y = 0)
    float flicker;                     // unused outdoors
    float time;                        // seconds, for scrolling uvs
    float water_alpha_scale;
    u32 st_tris_in, st_tris_out, st_chunks, st_clipped, st_detail_chunks;
} Renderer;

void rdr_begin(Renderer *r, const Camera *cam, QW *buf, u32 capacity_qw);
void rdr_state(Renderer *r, u32 prim, int tex, int amode);   // switch GS state (new batch only if it changed)
void rdr_end(Renderer *r);
void rdr_sky(Renderer *r);                                    // untextured gradient at max depth
void rdr_world(Renderer *r, const World *w, int mirror);      // textured; mirror = floor-reflection pass
void rdr_mesh(Renderer *r, const WVert *v, u32 nv, const u16 *idx, u32 ntri, int fog);   // untextured
void rdr_mesh_2s(Renderer *r, const WVert *v, u32 nv, const u16 *idx, u32 ntri, int fog); // untextured, no culling
u32  rdr_total_verts(const Renderer *r);
void rdr_tmesh(Renderer *r, const WVert *v, const float *uv, u32 nv, const u16 *idx, u32 ntri);   // textured, 2-sided, current state
void rdr_zclear(Renderer *r);
void rdr_screen_quad(Renderer *r, float x0, float y0, float x1, float y1, u32 rgba);   // textured, current state, always on top
void rdr_rect(Renderer *r, float x0, float y0, float x1, float y1, u32 rgba);
void rdr_vignette(Renderer *r, float strength);                // darkened corners (alpha-blended black grid)
void rdr_number(Renderer *r, float x, float y, float scale, u32 value, int min_digits, u32 rgba);
extern const float FOG_RGB[3];
