// PS2 platform layer: IOP/pad setup, GS buffers, texture upload, DMA chain submission, main loop.
#include <kernel.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <tamtypes.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <iopcontrol.h>
#include <sbv_patches.h>
#include <libpad.h>
#include <dma.h>
#include <dma_tags.h>
#include <packet.h>
#include <gs_psm.h>
#include <graph.h>
#include <draw.h>

#include "config.h"
#include "world.h"
#include "render.h"
#include "room.h"
#include "textures.h"

// ---- data embedded by data.S
extern u8 world_bin[], world_bin_end[];
extern u8 fx_bin[], fx_bin_end[];
extern u8 tex_bin[], tex_bin_end[];
extern u8 sio2man_irx[], sio2man_irx_end[];
extern u8 padman_irx[], padman_irx_end[];

// ---- frame buffers & stream
#define HEAD_QW   256              // environment + clear packets (clear is drawn in 64px strips)
#define TAIL_QW   8
#define STREAM_QW 120000           // quadwords per frame (the room needs < 40k); ~1.9 MB per buffer

static framebuffer_t fb[2];
static zbuffer_t zb;
static QW *stream[2];
static Renderer rdr;
static Room room;
static World world;
static TextureSet texset;

// GS register addresses
#define GS_PRIM       0x00
#define GS_TEX0_1     0x06
#define GS_CLAMP_1    0x08
#define GS_TEX1_1     0x14
#define GS_MIPTBP1_1  0x34
#define GS_MIPTBP2_1  0x36
#define GS_FOGCOL     0x3D
#define GS_TEXFLUSH   0x3F
#define GS_ALPHA_1    0x42
#define GS_TEST_1     0x47
#define GS_ZBUF_1     0x4E
#define GS_BITBLTBUF  0x50
#define GS_TRXPOS     0x51
#define GS_TRXREG     0x52
#define GS_TRXDIR     0x53

typedef struct { u64 tex0, tex1, miptbp1, miptbp2; } TexRegs;
static TexRegs texregs[TEX_MAX];

// ---- timing: EE COP0 Count runs at the CPU clock (294.912 MHz)
#define EE_HZ 294912000.0f
static inline u32 cycles(void) { u32 c; __asm__ volatile("mfc0 %0, $9" : "=r"(c)); return c; }

// ------------------------------------------------------------------ IOP + controller
static char pad_area[256] __attribute__((aligned(64)));
static int pad_ok = 0, pad_mode_set = 0;

static void iop_init(void)
{
    SifInitRpc(0);
    while (!SifIopReset("", 0)) { }
    while (!SifIopSync()) { }
    SifInitRpc(0);
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();
    // Controller drivers: the console's own from the BIOS ROM; the embedded PS2SDK ones only if those are missing.
    int ret;
    if (SifLoadModule("rom0:SIO2MAN", 0, NULL) < 0)
        SifExecModuleBuffer(sio2man_irx, (u32)(sio2man_irx_end - sio2man_irx), 0, NULL, &ret);
    if (SifLoadModule("rom0:PADMAN", 0, NULL) < 0)
        SifExecModuleBuffer(padman_irx, (u32)(padman_irx_end - padman_irx), 0, NULL, &ret);
    padInit(0);
    pad_ok = padPortOpen(0, 0, pad_area) != 0;
}

static float stick(u8 raw, int invert)
{
    float v = ((int)raw - 128) / 127.0f;
    if (invert) v = -v;
    const float dz = 0.20f;
    if (v > dz) v = (v - dz) / (1 - dz); else if (v < -dz) v = (v + dz) / (1 - dz); else v = 0;
    if (v > 1) v = 1;
    if (v < -1) v = -1;
    return v;
}

static u16 prev_buttons = 0;

static void read_input(Input *in, u16 *pressed)
{
    memset(in, 0, sizeof(*in));
    *pressed = 0;
    if (!pad_ok) return;
    int st = padGetState(0, 0);
    if (st != PAD_STATE_STABLE && st != PAD_STATE_FINDCTP1) return;
    if (!pad_mode_set) {   // request analog (DualShock) mode once the pad is ready
        padSetMainMode(0, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK);
        pad_mode_set = 1;
        return;
    }
    struct padButtonStatus b;
    if (padRead(0, 0, &b) == 0) return;
    u16 btn = 0xFFFF ^ b.btns;                    // buttons are active-low
    *pressed = btn & ~prev_buttons; prev_buttons = btn;
    if ((b.mode >> 4) == 0x7) {                   // analog sticks valid only in DualShock mode
        in->lx = stick(b.ljoy_h, 0); in->ly = stick(b.ljoy_v, 1);
        in->rx = stick(b.rjoy_h, 0); in->ry = stick(b.rjoy_v, 1);
    }
    if (btn & PAD_UP) in->ly = 1;
    if (btn & PAD_DOWN) in->ly = -1;
    if (btn & PAD_LEFT) in->lx = -1;
    if (btn & PAD_RIGHT) in->lx = 1;
    if (btn & PAD_L1) in->rx = -1;                // shoulder buttons orbit the camera (digital pads)
    if (btn & PAD_R1) in->rx = 1;
    in->run = (btn & (PAD_CIRCLE | PAD_R2)) != 0;
}

// ------------------------------------------------------------------ GIF helpers
static inline void ad(QW *q, u32 reg, u64 val) { q->lo = val; q->hi = reg; }

static inline void giftag_ad(QW *q, u32 nloop, int eop)
{
    q->lo = (u64)(nloop & 0x7FFF) | ((u64)(eop & 1) << 15) | (1ull << 60) /*NREG=1, PACKED*/;
    q->hi = 0xE;                                   // A+D
}

static inline void giftag_image(QW *q, u32 nloop)
{
    q->lo = (u64)(nloop & 0x7FFF) | (1ull << 15) | (2ull << 58) /*FLG=IMAGE*/;
    q->hi = 0;
}

static inline void giftag_reglist(QW *q, u32 nloop, int textured)
{
    q->lo = (u64)(nloop & 0x7FFF) | (1ull << 15) /*EOP*/
          | (1ull << 58) /*FLG=REGLIST*/ | ((u64)(textured ? 4 : 2) << 60);
    q->hi = textured ? 0xF412 /*ST RGBAQ XYZF2 NOP*/ : 0x51 /*RGBAQ XYZ2*/;
}

#define TAG_CNT  1
#define TAG_NEXT 2
#define TAG_END  7
static inline void dmatag(QW *t, u32 qwc, u32 id, const void *addr)
{
    t->lo = (u64)(qwc & 0xFFFF) | ((u64)(id & 7) << 28) | ((u64)((u32)addr & 0x7FFFFFF0u) << 32);
    t->hi = 0;
}

// The DMA controller's QWC register is 16 bits wide: a transfer is at most 65535 quadwords (just under 1 MB) and a
// larger count is silently truncated, which leaves the GIF stuck inside an unfinished packet. Send long data in pieces
// (the GIF just sees one continuous stream).
#define DMA_MAX_QW 32768
static void send_normal(QW *data, u32 qwc)
{
    FlushCache(0);
    while (qwc) {
        u32 n = qwc > DMA_MAX_QW ? DMA_MAX_QW : qwc;
        dma_channel_send_normal(DMA_CHANNEL_GIF, data, (int)n, 0, 0);
        dma_channel_wait(DMA_CHANNEL_GIF, 0);
        data += n; qwc -= n;
    }
}

// ------------------------------------------------------------------ GS setup
static void gs_init(void)
{
    for (int i = 0; i < 2; i++) {
        fb[i].width = SCREEN_W; fb[i].height = SCREEN_H; fb[i].mask = 0; fb[i].psm = GS_PSM_32;
        fb[i].address = graph_vram_allocate(SCREEN_W, SCREEN_H, GS_PSM_32, GRAPH_ALIGN_PAGE);
    }
    zb.enable = DRAW_ENABLE; zb.mask = 0; zb.method = ZTEST_METHOD_GREATER_EQUAL; zb.zsm = GS_ZBUF_32;
    zb.address = graph_vram_allocate(SCREEN_W, SCREEN_H, GS_ZBUF_32, GRAPH_ALIGN_PAGE);
    graph_initialize(fb[1].address, SCREEN_W, SCREEN_H, GS_PSM_32, 0, 0);

    packet_t *p = packet_init(32, PACKET_NORMAL);
    qword_t *q = p->data;
    q = draw_setup_environment(q, 0, &fb[0], &zb);
    q = draw_primitive_xyoffset(q, 0, GS_OFX, GS_OFY);
    QW *w = (QW *)q;
    giftag_ad(w++, 1, 1);
    ad(w++, GS_FOGCOL, (u64)FOG_RGB[0] | ((u64)FOG_RGB[1] << 8) | ((u64)FOG_RGB[2] << 16));
    q = draw_finish((qword_t *)w);
    send_normal((QW *)p->data, (u32)(q - p->data));
    draw_wait_finish();
    packet_free(p);
}

// Upload all texture pages (PSMT8 128x128, one level, TBW = 2) and their CLUTs (16x16 PSMCT32, CSM1) to VRAM.
// Per page: 64 blocks of texels + 4 blocks of CLUT (block = 64 words). 63 pages = 4284 blocks.
static void textures_upload(void)
{
    const u32 per_tex_blocks = 64 + 4;
    int base_words = graph_vram_allocate(64, per_tex_blocks * texset.count, GS_PSM_32, GRAPH_ALIGN_BLOCK);
    u32 bp = (u32)base_words / 64;
    u32 total_qw = 8;
    for (u32 t = 0; t < texset.count; t++) total_qw += 2 * 7 + 1024 / 16 + (TEX_SIZE * TEX_SIZE) / 16;
    QW *pkt = (QW *)memalign(128, total_qw * sizeof(QW));
    QW *q = pkt;
    for (u32 t = 0; t < texset.count; t++) {
        const Texture *tx = &texset.tex[t];
        u32 tbp = bp + t * per_tex_blocks, cbp = tbp + 64;
        for (int clut = 0; clut < 2; clut++) {
            u32 w = clut ? 16 : TEX_SIZE, h = w;
            u32 dbp = clut ? cbp : tbp, dbw = clut ? 1 : 2, psm = clut ? GS_PSM_32 : GS_PSM_8;
            const void *src = clut ? (const void *)tx->clut : (const void *)tx->level[0];
            u32 bytes = clut ? 1024 : w * h;
            giftag_ad(q++, 4, 0);
            ad(q++, GS_BITBLTBUF, ((u64)dbp << 32) | ((u64)dbw << 48) | ((u64)psm << 56));
            ad(q++, GS_TRXPOS, 0);
            ad(q++, GS_TRXREG, (u64)w | ((u64)h << 32));
            ad(q++, GS_TRXDIR, 0);
            giftag_image(q++, bytes / 16);
            memcpy(q, src, bytes); q += bytes / 16;
        }
        TexRegs *r = &texregs[t];
        r->tex0 = (u64)tbp | (2ull << 14) | ((u64)GS_PSM_8 << 20) | (7ull << 26) | (7ull << 30)
                | (0ull << 34) /*TCC=RGB: alpha from the vertex*/ | (0ull << 35) /*MODULATE*/ | ((u64)cbp << 37)
                | (0ull << 51) /*CT32*/ | (0ull << 55) /*CSM1*/ | (1ull << 61) /*CLD: load*/;
        r->tex1 = (0ull << 2) /*MXL=0*/ | (1ull << 5) /*MMAG linear*/ | (1ull << 6) /*MMIN linear*/;
        r->miptbp1 = 0; r->miptbp2 = 0;
    }
    giftag_ad(q++, 1, 1);
    ad(q++, GS_TEXFLUSH, 0);
    send_normal(pkt, (u32)(q - pkt));
    free(pkt);
}

// ------------------------------------------------------------------ DMA chain construction
// Layout of one frame buffer (all in one contiguous allocation):
//   [NEXT tag][environment GIF packets...]   -> jumps to the first batch
//   per batch: [CNT tag][A+D tag][TEX0 TEX1 MIPTBP1 MIPTBP2 CLAMP ALPHA][REGLIST tag][verts...]
//   [END tag][FINISH]
static void fill_batch_header(const Batch *b)
{
    QW *h = b->hdr;
    u32 vqw = b->nverts * (b->textured ? 2 : 1);
    dmatag(h, BATCH_HDR_QW - 1 + vqw, TAG_CNT, 0);
    const TexRegs *t = &texregs[b->tex >= 0 ? b->tex : 0];
    u64 alpha = b->amode == AMODE_FIXED ? (0x64ull | ((u64)SHADOW_ALPHA << 32))   // (Cs-Cd)*FIX + Cd
              : b->amode == AMODE_ADD ? 0x48ull                                  // Cs*As + Cd (A=Cs, B=0, C=As, D=Cd)
              : 0x44ull;                                                         // (Cs-Cd)*As  + Cd
    u64 zbuf = (u64)(zb.address / 2048) | ((u64)zb.zsm << 24) | ((u64)(b->amode == AMODE_ADD ? 1 : 0) << 32);   // ZMSK for additive
    // depth test GEQUAL always; cut-outs add an alpha test (ATST=GEQUAL, AREF=0x40, AFAIL=KEEP)
    u64 test = (1ull << 16) | (2ull << 17);
    if (b->amode == AMODE_CUTOUT) test |= 1ull | (5ull << 1) | (0x40ull << 4);
    giftag_ad(h + 1, 9, 0);
    ad(h + 2, GS_TEX0_1, t->tex0);
    ad(h + 3, GS_TEX1_1, t->tex1);
    ad(h + 4, GS_MIPTBP1_1, t->miptbp1);
    ad(h + 5, GS_MIPTBP2_1, t->miptbp2);
    ad(h + 6, GS_CLAMP_1, 0);                    // REPEAT in both directions
    ad(h + 7, GS_ALPHA_1, alpha);
    ad(h + 8, GS_TEST_1, test);
    ad(h + 9, GS_ZBUF_1, zbuf);
    ad(h + 10, GS_PRIM, b->prim);             // the GIF tag PRIM field only counts in PACKED mode, so set it here
    giftag_reglist(h + 11, b->nverts, b->textured);
}

static u32 build_frame(QW *base, int draw_fb, const Camera *cam, int show_hud, u32 fps10, u32 tris_k)
{
    Renderer *r = &rdr;
    rdr_begin(r, cam, base + HEAD_QW, STREAM_QW - HEAD_QW - TAIL_QW);
    r->flicker = room.flicker;
    rdr_world(r, &world, 1);          // floor reflection: the room mirrored in y = 0
    rdr_world(r, &world, 0);          // the room, then the reflective floor, then shafts and glow
    room_draw_dust(&room, r);
    rdr_vignette(r, 0.55f);
    if (show_hud) {
        rdr_state(r, PRIM_TRI_GOURAUD, -1, AMODE_NONE);
        const float s = 2.2f, d = 8 * s;
        rdr_rect(r, 10, 10, 16 + 3 * d + 12, 10 + 10 * s + 30, 0x80101010u);
        rdr_number(r, 16, 15, s, fps10 / 10, 2, 0x8000E0FFu);
        rdr_rect(r, 16 + 2 * d, 15 + 10 * s - 3, 16 + 2 * d + 3, 15 + 10 * s, 0x8000E0FFu);
        rdr_number(r, 16 + 2 * d + 6, 15, s, fps10 % 10, 1, 0x8000E0FFu);
        rdr_number(r, 16, 15 + 10 * s + 8, 1.2f, tris_k, 1, 0x80E0E0E0u);   // thousands of triangles sent to the GS
    }
    rdr_end(r);

    // head: select the back buffer, clear colour and depth
    qword_t *q = (qword_t *)(base + 1);
    q = draw_framebuffer(q, 0, &fb[draw_fb]);
    q = draw_disable_tests(q, 0, &zb);
    q = draw_clear(q, 0, GS_OFX, GS_OFY, SCREEN_W, SCREEN_H, 8, 7, 6);
    q = draw_enable_tests(q, 0, &zb);
    u32 head_qw = (u32)((QW *)q - (base + 1));
    QW *first = r->nbatch ? r->batches[0].hdr : r->cur;
    dmatag(base, head_qw, TAG_NEXT, first);

    for (int i = 0; i < r->nbatch; i++) fill_batch_header(&r->batches[i]);
    QW *tail = r->cur;
    q = draw_finish((qword_t *)(tail + 1));
    dmatag(tail, (u32)((QW *)q - (tail + 1)), TAG_END, 0);
    return (u32)((QW *)q - base);
}

// ------------------------------------------------------------------ main
int main(void)
{
    iop_init();
    dma_channel_initialize(DMA_CHANNEL_GIF, NULL, 0);
    dma_channel_fast_waits(DMA_CHANNEL_GIF);
    gs_init();

    if (!world_init(&world, world_bin) || !textures_init(&texset, tex_bin)) { SleepThread(); }
    textures_upload();
    room_init(&room, &world, fx_bin);
    for (int i = 0; i < 2; i++) stream[i] = (QW *)memalign(128, STREAM_QW * sizeof(QW));

    int ctx = 0, first = 1, show_hud = 1;
    u32 t_prev = cycles(), fps10 = 600, frame_acc_cycles = 0, frame_acc_n = 0;
    float dt = 1.0f / 60.0f;

    for (;;) {
        Input in; u16 pressed;
        read_input(&in, &pressed);
        if (pressed & PAD_SELECT) show_hud ^= 1;
        room_update(&room, &in, dt);

        u32 tris_k = (rdr.st_tris_out + 500) / 1000;
        u32 qwc = build_frame(stream[ctx], ctx, &room.cam, show_hud, fps10, tris_k);

        // wait for the GS to finish the previous frame, then show it on the next vsync
        if (!first) {
            draw_wait_finish();
            graph_wait_vsync();
            graph_set_framebuffer_filtered(fb[ctx ^ 1].address, fb[ctx ^ 1].width, fb[ctx ^ 1].psm, 0, 0);
        }
        first = 0;

        FlushCache(0);                              // write back the D-cache: DMA reads main RAM directly
        dma_wait_fast();
        dma_channel_send_chain(DMA_CHANNEL_GIF, stream[ctx], (int)qwc, 0, 0);
        ctx ^= 1;

        u32 now = cycles(), el = now - t_prev; t_prev = now;
        dt = el / EE_HZ;
        if (dt > 0.1f) dt = 0.1f;
        if (dt < 1.0f / 120.0f) dt = 1.0f / 120.0f;
        frame_acc_cycles += el; frame_acc_n++;
        if (frame_acc_cycles > (u32)(EE_HZ / 2)) {
            fps10 = (u32)(frame_acc_n * 10.0f * EE_HZ / frame_acc_cycles + 0.5f);
            frame_acc_cycles = 0; frame_acc_n = 0;
        }
    }
    return 0;
}
