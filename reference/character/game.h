#pragma once
#include "types.h"
#include "world.h"
#include "render.h"
#include "character.h"

// sticks in -1..1: lx right+, ly forward+, rx look right+, ry look up+
typedef struct { float lx, ly, rx, ry; int run; } Input;


typedef struct {
    const World *w;
    Vec3 pos; float facing, speed, anim, idle;
    float cam_yaw, cam_pitch, cam_dist, cam_dist_cur;
    Camera cam;
    Character chr;                                                            // skinned character (bind pose + skeleton)
    WVert cv[CHR_MAX_VERTS]; int cnv;                                         // posed, lit character vertices (each frame)
    WVert sv[48]; u16 si[48 * 3]; int snv, sni;                               // shadow mesh
} Game;

void game_init(Game *g, const World *w);
void game_update(Game *g, const Input *in, float dt);
void game_build_meshes(Game *g);                   // pose character + project its shadow
void game_draw_character(Game *g, Renderer *r);    // opaque pass
void game_draw_shadow(Game *g, Renderer *r);       // alpha-blended pass
