#pragma once
#include "types.h"
#include "world.h"
#include "render.h"

// sticks in -1..1: lx strafe right+, ly forward+, rx look right+, ry look up+
typedef struct { float lx, ly, rx, ry; int run; } Input;

#define GLINT_MAX 220

typedef struct {
    const World *w;
    Vec3 pos; float yaw, pitch, bob, time, speed, eye;
    Camera cam;
    int tex_sparkle, tex_glow;
    float sun_vis;
    WVert gv[GLINT_MAX * 4]; float guv[GLINT_MAX * 8]; u16 gi[GLINT_MAX * 6];
} Lake;

void lake_init(Lake *l, const World *w, int tex_sparkle, int tex_glow);
void lake_draw_sun_fx(Lake *l, Renderer *rd);           // veiling glare + lens ghosts when the sun is in view
void lake_update(Lake *l, const Input *in, float dt);
void lake_draw_glints(Lake *l, Renderer *rd, int mirror);
