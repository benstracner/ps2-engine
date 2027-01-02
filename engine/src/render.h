#pragma once
// The renderer: culls the level, writes the frame's DMA chain, and clips the few triangles VU1 has to leave out.
// Platform independent; the PC build interprets the same chain (main_host.c).
#include "config.h"
#include "types.h"
#include "level.h"
#include "game.h"
#include "gfx.h"

// alpha modes
enum { AM_NONE, AM_VERTEX,      // Cs*As + Cd*(1-As)
       AM_CUTOUT,               // alpha test only
       AM_BLENDCUT,             // both
       AM_ADD,                  // Cd + Cs*As, no depth write
       AM_MUL,                  // Cd*As (detail maps, 0x80 = 1.0), no depth write
       AM_SHADOW,               // Cd*(1-As), no depth write
       AM_ZCLEAR };             // colour kept, depth forced

typedef struct {
    s16 tex;                    // -1 = untextured
    u8 amode, prog, twosided;   // prog: VU_ENTRY_*
    float k;                    // mip level constant
    float scroll[2], col[4];    // fx only: uv offset, colour scale (w = alpha scale)
    float fres[3];              // fx only: alpha += fres[0] + m^4 * (fres[1] + fres[2] * m), m = 1 - cos(view, up)
} State;

typedef struct { float x, y, z, flag, u, v; u32 rgba; } DV;     // strip vertex in world space, flag as in level.h

typedef struct { float l, r, b, t, il, ir, ib, it; } Frustum;    // view rectangle in tangents, with plane normalisers
#define MAX_VIS 6
#define MAX_BINDS 640

typedef struct {
    const Level *lv; Chain c;
    Vec3 pos, right, up, fwd;
    float fx, fy, cx, cy, time, flicker;
    int zone;                                 // zone of the camera
    Frustum vis[2][MAX_VIS]; int nvis[2];     // what can be seen of each zone
    Frustum uni[2];                           // one rectangle around all of them, for a quick first test
    int mirror; float mirror_y;
    float m[4][4] __attribute__((aligned(16)));  // world to clip space, columns (x and y divided by the guard band)
    float ms[4][4];                           // the same scaled to the screen edges instead
    float zs, zoff;
    State cur; int cur_ok;
    QW *clip; int nclip;                      // clipped triangles waiting to be sent
    // texture cache
    s16 slot_tex[TEX_SLOTS]; u32 slot_use[TEX_SLOTS]; s16 tex_slot[512]; u32 use;
    int gtex[16];                             // game texture -> level texture
    u16 seq[2][MAX_BINDS]; int nseq[2], cur_seq, seq_pos;   // order of texture binds in this frame and the last one
    s16 seq_next[MAX_BINDS], seq_head[512];
    // statistics of this frame
    u32 st_vu, st_ee, st_up, st_groups, st_batches, st_scan, st_state;
} Renderer;

void rdr_init(Renderer *r, const Level *l);
void rdr_begin(Renderer *r, const Camera *cam, QW *buf, u32 qw, int back);     // back = index of the frame buffer to draw
void rdr_scene(Renderer *r, const DynMesh *dm, int ndm);                       // all geometry passes
u32  rdr_end(Renderer *r);                                                     // adds the FINISH signal, returns quadwords
void rdr_state(Renderer *r, const State *s);
void rdr_strip(Renderer *r, const DV *v, int n);                               // at most VU_MAXV vertices, current state
void rdr_quads(Renderer *r, const DV *v, int nquad);                           // 4 corners each, in order around the quad
// screen space, always on top, current state; at most 39 triangles between flushes happen by themselves
void rdr_screen_quad(Renderer *r, float x0, float y0, float x1, float y1, const u32 rgba[4], int textured);
void rdr_flush(Renderer *r);
int  rdr_sphere_visible(const Renderer *r, int zone, Vec3 c, float rad);
void post_draw(Renderer *r, int back, float gain, float vignette, float bloom, float threshold);

typedef struct Fx Fx;
Fx  *fx_create(const Level *l);
void fx_update(Fx *f, float dt);
void fx_draw(Fx *f, Renderer *r);
void hud_stamina(Renderer *r, float v, float show, int tired);
void hud_health(Renderer *r, float v, float show);
void hud_fade(Renderer *r, float v);                                          // 1 = black
void fx_sparks(Fx *f, Vec3 at, Vec3 way, float damage);              // a blow landed
void fx_marker(Fx *f, Renderer *r, Vec3 at);                  // the light on a locked target
float fx_flicker(const Fx *f);
void hud_draw(Renderer *r, u32 fps10, u32 tris_k);
