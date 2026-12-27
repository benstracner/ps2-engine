#pragma once
// Engine configuration, shared by the PS2 build and the PC renderer.
#define SCREEN_W      512          // stretched to full width by the GS display unit (frees VRAM for textures)
#define SCREEN_H      448
#define NEAR_PLANE    0.10f
#define FAR_PLANE     60000.0f
#define FOV_Y_DEG     55.0f
#define GUARD_PX      2000.0f      // GS coordinates reach +-2048 px from the centre; triangles inside need no clipping
#define ZMAX          268435440.0f // 28 of the 32 depth bits: far terrain keeps useful precision
#define GS_OFX        (2048 - SCREEN_W / 2)
#define GS_OFY        (2048 - SCREEN_H / 2)

// ---- VRAM, in 8 KB pages (512 in all). 512x448x32 bits = 112 pages.
#define VP_FB0        0
#define VP_FB1        112
#define VP_Z          224
#define VP_BLOOM_A    336          // 128x112x32 = 8 pages each
#define VP_BLOOM_B    344
#define VP_TEX        352          // texture slots of 3 pages: 128x128 PSMT8 + mips + palette = 90 of 96 blocks
#define TEX_SLOTS     53
#define BLOOM_W       128
#define BLOOM_H       112

// ---- VU1 memory (see vu1/gen.py)
#define VU_BASE       24
#define VU_OFFSET     500
#define VU_MAXV       76
#define VU_KICK_QW    240          // largest ready-made GIF packet that fits next to its own copy
#define VU_ENTRY_STD  2
#define VU_ENTRY_FX   6
#define VU_ENTRY_DYN  10
