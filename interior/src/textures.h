#pragma once
#include "types.h"

// data/tex.bin (tools/compose.py): 16-byte header 'TEX3', then per texture
//   { char name[12]; u32 flags; float lod_k; float avg[3]; u32 clut[256] (CSM1 order); u8 level0 (128x128) }
// Interior pages are unique baked lightmapped textures: one level, no mipmaps.
#define TEX_SIZE   128
#define TEX_LEVELS 1
#define TEX_MAX    72

#define TEXF_CUTOUT 1          // binary alpha in the CLUT (index 0 transparent): use TCC=RGBA + alpha test
typedef struct { char name[12]; u32 flags; float k; float avg[3]; } TexHeader;
typedef struct {
    const TexHeader *hdr;
    const u32 *clut;                        // 256 entries, CSM1-swizzled, RGBA (A = 0x80)
    const u8 *level[TEX_LEVELS];
} Texture;

typedef struct { u32 count; Texture tex[TEX_MAX]; } TextureSet;

static inline u32 tex_level_bytes(int l) { u32 s = TEX_SIZE >> l; return s * s; }

static inline int textures_init(TextureSet *ts, const void *blob)
{
    const u8 *b = (const u8 *)blob;
    if (b[0] != 'T' || b[1] != 'E' || b[2] != 'X' || b[3] != '3') return 0;
    u32 n = *(const u32 *)(b + 4);
    if (n > TEX_MAX) n = TEX_MAX;
    ts->count = n;
    const u8 *p = b + 16;
    for (u32 i = 0; i < n; i++) {
        Texture *t = &ts->tex[i];
        t->hdr = (const TexHeader *)p; p += sizeof(TexHeader);
        t->clut = (const u32 *)p; p += 1024;
        for (int l = 0; l < TEX_LEVELS; l++) { t->level[l] = p; p += tex_level_bytes(l); }
    }
    return 1;
}

static inline int clut_index(int i) { return (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1); }
