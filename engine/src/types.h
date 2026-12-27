#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef _EE
#include <tamtypes.h>          // PS2SDK defines u8..u64 itself
#else
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int32_t s32; typedef int16_t s16; typedef int8_t s8;
#endif
typedef struct { float x, y, z; } Vec3;
static inline Vec3 v3(float x, float y, float z) { Vec3 v = { x, y, z }; return v; }
static inline Vec3 v3add(Vec3 a, Vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline Vec3 v3sub(Vec3 a, Vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline Vec3 v3scale(Vec3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline float v3dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline Vec3 v3cross(Vec3 a, Vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }

typedef struct __attribute__((aligned(16))) { u64 lo, hi; } QW;      // one GIF quadword

// Untextured vertex for a REGLIST(RGBAQ, XYZ2) GIF packet: one quadword.
typedef struct __attribute__((aligned(16))) {
    u32 rgba;      // R | G<<8 | B<<16 | A<<24
    u32 q;         // float 1.0 bits
    u16 x, y;      // 12.4 fixed-point GS coordinates
    u32 z;         // depth (24-bit range used everywhere; bigger = nearer)
} GsVert;

// Textured vertex for a REGLIST(ST, RGBAQ, XYZF2, NOP) GIF packet: two quadwords.
typedef struct __attribute__((aligned(16))) {
    float s, t;    // ST = (u/z, v/z)
    u32 rgba;      // vertex colour (128 = 1.0 when modulating) and alpha
    float q;       // Q = 1/z
    u16 x, y;      // 12.4 fixed point
    u32 zf;        // Z (24 bits) | fog << 24   (fog: 255 = clear, 0 = fully fogged)
    u64 pad;       // NOP register slot
} GsTVert;
