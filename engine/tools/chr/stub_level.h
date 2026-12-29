#pragma once
#include "../../src/level_api.h"
#define STUB_NBOX 11
extern const float STUB_BOX[STUB_NBOX][6];
extern int stub_indoor_light;                                // test switch: indoor light everywhere
const Level *stub_level(void);
extern Prop stub_prop[4]; extern int stub_nprop;              // what level_props returns; none unless a test places some
float stub_terrain(float x, float z);
float stub_floor(float x, float z, float lim);
