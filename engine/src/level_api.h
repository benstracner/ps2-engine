#pragma once
// World queries used by game code. Implemented by the engine (engine/src/level.c). Contract: docs/ENGINE.md.
#include "types.h"

typedef struct Level Level;

// Things the game places when a level starts.
enum { PROP_DUMMY = 1 };
typedef struct { float x, y, z, yaw; u32 kind; } Prop;

enum { ZONE_OUT = 0, ZONE_IN = 1 };

// Light at a point for moving objects. Irradiance for a surface with unit normal n, per channel c:
//   E = sh[c][0] + sh[c][1]*n.x + sh[c][2]*n.y + sh[c][3]*n.z  +  sun_vis * sun_color[c] * max(0, dot(n, sun_dir))
typedef struct {
    float sh[3][4];
    float sun_vis;            // 0..1
    Vec3  sun_dir;            // unit, towards the sun
    float sun_color[3];       // irradiance at normal incidence (colour * energy)
    float exposure;           // multiply radiance by this before the tonemap curve (matches the baked zone)
} LightProbe;

int   level_props(const Level *l, const Prop **out);
Vec3  level_spawn(const Level *l, float *yaw);
int   level_zone(const Level *l, Vec3 p);
// Highest walkable surface at (x, z) that is no higher than feet_y + step_up. Falls back to the terrain.
float level_ground(const Level *l, float x, float z, float feet_y, float step_up);
// Pushes a vertical capsule standing at *feet out of boxes, cylinders, level bounds and too-deep water (moves x and z only).
void  level_collide(const Level *l, Vec3 *feet, float radius, float height);
// Sphere cast from o along unit d against boxes, floors, ceilings and terrain. Returns the free distance, at most maxt.
float level_raycast(const Level *l, Vec3 o, Vec3 d, float maxt, float radius);
void  level_light(const Level *l, Vec3 p, LightProbe *out);       // trilinear between probes, blends across zones
