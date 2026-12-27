#pragma once
// DMA, VIF and GIF packet building. One VIF1 source chain per frame, with the tag transfer enabled (TTE): the upper half
// of every DMA tag carries two VIF codes.
#include "types.h"

// GS registers
enum { GS_PRIM = 0x00, GS_RGBAQ = 0x01, GS_ST = 0x02, GS_UV = 0x03, GS_XYZ2 = 0x05, GS_TEX0_1 = 0x06, GS_CLAMP_1 = 0x08, GS_TEX1_1 = 0x14,
       GS_XYOFFSET_1 = 0x18, GS_PRMODECONT = 0x1A, GS_TEXCLUT = 0x1C, GS_SCANMSK = 0x22, GS_MIPTBP1_1 = 0x34, GS_MIPTBP2_1 = 0x36,
       GS_TEXA = 0x3B, GS_TEXFLUSH = 0x3F, GS_SCISSOR_1 = 0x40, GS_ALPHA_1 = 0x42, GS_DTHE = 0x45, GS_COLCLAMP = 0x46, GS_TEST_1 = 0x47,
       GS_PABE = 0x49, GS_FBA_1 = 0x4A, GS_FRAME_1 = 0x4C, GS_ZBUF_1 = 0x4E, GS_BITBLTBUF = 0x50, GS_TRXPOS = 0x51, GS_TRXREG = 0x52,
       GS_TRXDIR = 0x53, GS_FINISH = 0x61, GS_NOP = 0x0F };
#define PSMCT32 0x00
#define PSMT8   0x13
// PRIM register: type | IIP 8 | TME 16 | ABE 64 | FST 256
#define PRIM_TRI    3
#define PRIM_STRIP  4
#define PRIM_SPRITE 6
#define PR_IIP 8
#define PR_TME 16
#define PR_ABE 64
#define PR_FST 256
// ALPHA register: (A - B) * C + D with A, B, D: 0 Cs, 1 Cd, 2 zero; C: 0 As, 1 Ad, 2 FIX
#define ALPHA(a, b, c, d, fix) ((u64)((a) | ((b) << 2) | ((c) << 4) | ((d) << 6)) | ((u64)(fix) << 32))
#define TEST_Z(ztst) (((u64)1 << 16) | ((u64)(ztst) << 17))                // ztst: 1 always, 2 greater or equal
#define TEST_ACUT   (1ull | (5ull << 1) | (0x40ull << 4))                  // keep alpha >= 0x40, else drop the pixel
#define ZBUF(msk)   ((u64)VP_Z | ((u64)(msk) << 32))                       // PSMZ32

// VIF codes
#define VIF_NOP        0u
#define VIF_STCYCL(cl, wl) (0x01000000u | ((wl) << 8) | (cl))
#define VIF_OFFSET(n)  (0x02000000u | (n))
#define VIF_BASE(n)    (0x03000000u | (n))
#define VIF_STMOD(n)   (0x05000000u | (n))
#define VIF_FLUSH      0x11000000u          // wait for the micro program and for PATH1/PATH2 to drain
#define VIF_MSCAL(a)   (0x14000000u | (a))
#define VIF_MSCNT      0x17000000u
#define VIF_MPG(n, a)  (0x4A000000u | (((n) & 255) << 16) | (a))
#define VIF_DIRECT(q)  (0x50000000u | ((q) & 0xFFFF))
#define VIF_UNPACK(fmt, n, a)  (0x60000000u | ((fmt) << 24) | ((n) << 16) | 0x8000u | (a))       // address relative to TOP
#define UNPACK_V4_32 0xC
#define UNPACK_V2_32 0x4
#define UNPACK_V4_16 0xD
#define UNPACK_V2_16 0x5
#define UNPACK_V4_8  0xE

#define TAG_CNT 1
#define TAG_REF 3
#define TAG_END 7

// Address as the DMA controller sees it. On the PC the "physical" address is the offset into one arena.
#ifdef _EE
static inline u32 dma_addr(const void *p) { return (u32)p & 0x1FFFFFFFu; }
#else
extern u8 *host_arena;
static inline u32 dma_addr(const void *p) { return (u32)((const u8 *)p - host_arena); }
#endif

typedef struct { QW *base, *cur, *end; u32 pend; int overflow; } Chain;       // pend: VIF code that must lead the next tag

static inline void dmatag(QW *t, u32 qwc, u32 id, u32 addr, u32 vif0, u32 vif1)
{ t->lo = (u64)qwc | ((u64)id << 28) | ((u64)addr << 32); t->hi = (u64)vif0 | ((u64)vif1 << 32); }

static inline void ad(QW *q, u32 reg, u64 val) { q->lo = val; q->hi = reg; }
static inline void giftag_ad(QW *q, u32 nloop, int eop) { q->lo = (u64)nloop | ((u64)eop << 15) | (1ull << 60); q->hi = 0xE; }
static inline void giftag_image(QW *q, u32 nloop) { q->lo = (u64)nloop | (1ull << 15) | (2ull << 58); q->hi = 0; }
// Vertices as 2 quadwords (ST RGBAQ XYZ2 NOP). PRIM must be written first: the tag's PRIM field only works in PACKED mode.
static inline void giftag_verts(QW *q, u32 nloop) { q->lo = (u64)nloop | (1ull << 15) | (1ull << 58) | (4ull << 60); q->hi = 0xF512; }

void chain_begin(Chain *c, QW *buf, u32 qw);
void chain_ref(Chain *c, const QW *data, u32 qwc, u32 vif1);     // data sent as it is, by reference
QW  *chain_cnt(Chain *c, u32 qwc, u32 vif1);                     // room for qwc quadwords in the chain itself
QW  *chain_direct(Chain *c, u32 qwc);                            // the same for GIF data on PATH2, after everything before it
void chain_direct_ref(Chain *c, const QW *data, u32 qwc);        // continues a PATH2 packet from other memory
void chain_trim(Chain *c, QW *start, u32 used);                  // shortens the PATH2 packet that was just added
u32  chain_end(Chain *c);                                        // returns the length in quadwords

// Time per part of the frame, printed by the test modes. clk(T_X) books everything since the last call under X.
enum { T_GAME, T_SKIN, T_CULL, T_LAKE, T_FLOOR, T_MAIN, T_DYN, T_LATE, T_FX, T_POST, T_COUNT };
extern u32 clk_sum[T_COUNT], clk_last;
#ifdef _EE
static inline u32 cycles(void) { u32 c; __asm__ volatile("mfc0 %0, $9" : "=r"(c)); return c; }     // COP0 Count, 294.912 MHz
#else
static inline u32 cycles(void) { return 0; }
#endif
static inline void clk(int part) { const u32 t = cycles(); clk_sum[part] += t - clk_last; clk_last = t; }
