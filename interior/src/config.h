#pragma once
// Interior configuration (shared by the PS2 build and the host reference renderer)
#define SCREEN_W      512          // 512x448, stretched to full width by the GS display unit (frees VRAM for lightmaps)
#define SCREEN_H      448
#define NEAR_PLANE    0.05f
#define FAR_PLANE     40.0f
#define FOV_Y_DEG     60.0f
#define GUARD_PX      1300.0f
#define FOG_NEAR      1000.0f      // no aerial haze indoors
#define FOG_FAR       2000.0f
#define GS_OFX        (2048 - SCREEN_W / 2)
#define GS_OFY        (2048 - SCREEN_H / 2)
#define SHADOW_ALPHA  0x40
