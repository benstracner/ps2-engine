#pragma once
// The longsword, held in one hand: where it is, its mesh, its shadow. Built here; texture sword.png from engine/tools/chr/sword_tex.py.
#include "character.h"

#define SWORD_TIP 0.82f                                  // from the middle of the fist
void sword_line(const Chr *c, Vec3 *guard, Vec3 *tip);   // the cutting part
int  sword_meshes(const Chr *c, Vec3 cam, float alpha, int tex, DynMesh *out);        // 0..2: shadow, sword
