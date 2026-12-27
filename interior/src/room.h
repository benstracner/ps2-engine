#pragma once
#include "types.h"
#include "world.h"
#include "render.h"

// sticks in -1..1: lx strafe right+, ly forward+, rx look right+, ry look up+
typedef struct { float lx, ly, rx, ry; int run; } Input;

#define DUST_MAX 260
#define SHAFT_MAX 16

typedef struct { Vec3 q[4], e[4]; } Shaft;      // pane corners at the glass and where they land on the floor
typedef struct { u8 shaft; float a, b, t, va, vb, vt, phase, size; } Mote;

typedef struct {
    const World *w;
    Vec3 pos; float yaw, pitch, bob, time, speed, flicker;
    Camera cam;
    Shaft shafts[SHAFT_MAX]; int nshaft;
    Mote motes[DUST_MAX];
    WVert dv[DUST_MAX * 4]; u16 di[DUST_MAX * 6];
} Room;

void room_init(Room *r, const World *w, const void *fx_blob);
void room_update(Room *r, const Input *in, float dt);
void room_draw_dust(Room *r, Renderer *rd);
