#pragma once
// Lake configuration (shared by the PS2 build and the host reference renderer)
#define SCREEN_W      512          // 512x448, stretched to full width by the GS display unit (frees VRAM for textures)
#define SCREEN_H      448
#define NEAR_PLANE    0.12f
#define FAR_PLANE     14000.0f
#define FOV_Y_DEG     55.0f
#define GUARD_PX      1300.0f
#define FOG_NEAR      1e8f         // aerial perspective is baked into the vertex colours
#define FOG_FAR       2e8f
#define GS_OFX        (2048 - SCREEN_W / 2)
#define GS_OFY        (2048 - SCREEN_H / 2)
#define SHADOW_ALPHA  0x40
#define EYE_HEIGHT    1.65f
