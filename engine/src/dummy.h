#pragma once
// Wooden training dummies: something to lock on to until there are enemies. Built and lit once, when a level starts.
#include "character.h"

typedef struct { Vec3 pos; float r, aim; } Target;       // feet; radius of its body; height of the point one looks at
#define MAX_TARGETS 8
#define DUMMY_MAX   4

int dummy_build(const Level *l, Target *out, int max);                          // returns how many the level has
int dummy_meshes(const Camera *c, int tex, DynMesh *out);                       // returns the mesh count (0..2)
