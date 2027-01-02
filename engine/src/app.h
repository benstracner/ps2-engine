#pragma once
// What the PS2 program and the PC renderer share: one level, the game (or a free camera), and how a frame is put together.
#include "render.h"

typedef struct {
    Level lv; Renderer r; Fx *fx; Game *game;
    Camera cam; int free_cam;             // free_cam: fixed or flying camera, the game stands still
    float gain, time; int hud;
    int wp, wdone; Vec3 way[12]; int nway, wstuck; float wtime, wbest, wbest_t, wfight;       // scripted walk
} App;

int  app_init(App *a, const void *level_bin);                 // 0 = bad level data
void app_update(App *a, const Input *in, float dt);
u32  app_draw(App *a, QW *buf, u32 qw, int back, u32 fps10);  // returns the length of the DMA chain
void app_test_blow(App *a, float damage);                     // for trying out health: one of the enemy's blows, without the enemy
void app_view(App *a, Vec3 pos, float yaw, float pitch);      // fixed camera, everything settled
const char *app_figure(App *a, int k, Vec3 *cam, float *yaw, float *pitch);   // places the character for test view k, 0 = no more
void app_walk_start(App *a);
int  app_walk_input(App *a, Input *in, float dt);             // 0 when the walk is over
