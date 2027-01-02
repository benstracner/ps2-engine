#pragma once
// Player, third-person camera and character. Platform independent. Contract: docs/ENGINE.md.
#include "types.h"
#include "level_api.h"

// sticks in -1..1: lx right+, ly forward+, rx look right+, ry look up+
typedef struct { float lx, ly, rx, ry; int run, lock, quick, heavy; } Input;       // run = Circle held (a tap is a dodge); lock = R3, quick = R1, heavy = R2: only in the frame they are pressed

typedef struct { Vec3 pos; float yaw, pitch; } Camera;

typedef struct { float x, y, z, u, v; u8 r, g, b, a; } DynVert;  // world space, lit; uv in repeats; 128 = 1.0

// One dynamic mesh for the renderer. tex = index into the game's own texture list (game_textures), -1 = untextured.
typedef struct { const DynVert *verts; const u16 *idx; int nverts, ntris, tex, flags; } DynMesh;
#define DYN_BLEND    1         // vertex alpha blend
#define DYN_ADD      2         // additive, no depth write (specular / rim layer)
#define DYN_MUL      4         // darkens what is behind it by vertex alpha, no depth write (shadow)
#define DYN_TWOSIDED 8
#define GAME_MAX_MESHES 12

typedef struct Game Game;

Game *game_create(const Level *l);                                 // static storage, no malloc per frame
void  game_update(Game *g, const Input *in, float dt);             // movement, collision, camera
const Camera *game_camera(const Game *g);
int   game_meshes(Game *g, const DynMesh **out);                   // poses, skins and lights; returns the mesh count
// Game textures: 128x128 RGBA8 (alpha 128 = 1.0), palettised by the packer from engine/tools/chr output.
typedef struct { const char *name; } GameTex;
int   game_textures(const GameTex **out);

void  game_place(Game *g, Vec3 pos, float yaw);                    // teleport: feet at pos, camera settled behind
int   game_safe(const Game *g);                                    // in the part of a roll where nothing can hit
float game_stamina(const Game *g, float *show, int *tired);        // 0..1; show: how visible the bar is
void  game_rest(Game *g);                                          // stamina full again
int   game_hurt(Game *g, Vec3 way, float damage);                  // a blow lands on the player, going this way; 0 = it did not (rolling, or dead already)
float game_health(const Game *g, float *show);                     // 0..1; show: how visible the bar is
float game_fade(const Game *g);                                    // 0..1 how black the picture is: he died and starts again
typedef struct { Vec3 at, way; float damage; } Hit;                // where a blade struck, the way it went
int   game_hits(Game *g, const Hit **out);                         // the blows of the last update
int   game_target(const Game *g, Vec3 *at);                        // locked on? then the point to mark
Vec3  game_player(const Game *g, float *yaw, float *speed);        // feet position; yaw and speed may be NULL
