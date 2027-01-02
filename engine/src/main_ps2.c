// PS2 platform layer: IOP and pad, GS and VU1 set-up, frame pacing, test modes.
#include <kernel.h>
#include <stdio.h>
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
#include <gs_psm.h>
#include <gs_privileged.h>
#include <graph.h>
#include <screenshot.h>

#include "app.h"

extern u8 level_bin[], sio2man_irx[], sio2man_irx_end[], padman_irx[], padman_irx_end[];
extern u32 vu1_code_start[], vu1_code_end[];

#define CHAIN_QW 40000                         // DMA chain of one frame; the geometry itself is sent by reference
static QW *chain[2];
static App app __attribute__((aligned(64)));

// ---- time: COP0 Count runs at the CPU clock
#define EE_MHZ 294.912f

// ------------------------------------------------------------------ IOP and controller
static char pad_area[256] __attribute__((aligned(64)));
static int pad_ok, pad_mode_set; static u16 prev_buttons;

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
    if (SifLoadModule("rom0:SIO2MAN", 0, NULL) < 0) SifExecModuleBuffer(sio2man_irx, (u32)(sio2man_irx_end - sio2man_irx), 0, NULL, &ret);
    if (SifLoadModule("rom0:PADMAN", 0, NULL) < 0) SifExecModuleBuffer(padman_irx, (u32)(padman_irx_end - padman_irx), 0, NULL, &ret);
    padInit(0);
    pad_ok = padPortOpen(0, 0, pad_area) != 0;
}

static float stick(u8 raw, int invert)
{
    const float dz = 0.20f; float v = ((int)raw - 128) / 127.0f;
    if (invert) v = -v;
    v = v > dz ? (v - dz) / (1 - dz) : v < -dz ? (v + dz) / (1 - dz) : 0;
    return v > 1 ? 1 : v < -1 ? -1 : v;
}

static void read_input(Input *in, u16 *pressed)
{
    memset(in, 0, sizeof(*in)); *pressed = 0;
    if (!pad_ok) return;
    const int st = padGetState(0, 0);
    if (st != PAD_STATE_STABLE && st != PAD_STATE_FINDCTP1) return;
    if (!pad_mode_set) { padSetMainMode(0, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK); pad_mode_set = 1; return; }   // analog mode
    struct padButtonStatus b;
    if (padRead(0, 0, &b) == 0) return;
    const u16 btn = 0xFFFF ^ b.btns;                                           // buttons are active-low
    *pressed = btn & ~prev_buttons; prev_buttons = btn;
    if ((b.mode >> 4) == 0x7) { in->lx = stick(b.ljoy_h, 0); in->ly = stick(b.ljoy_v, 1); in->rx = stick(b.rjoy_h, 0); in->ry = stick(b.rjoy_v, 1); }
    if (btn & PAD_UP) in->ly = 1;
    if (btn & PAD_DOWN) in->ly = -1;
    if (btn & PAD_LEFT) in->lx = -1;
    if (btn & PAD_RIGHT) in->lx = 1;
    in->run = (btn & PAD_CIRCLE) != 0; in->lock = (*pressed & PAD_R3) != 0; in->quick = (*pressed & PAD_R1) != 0; in->heavy = (*pressed & PAD_R2) != 0;
}

// ------------------------------------------------------------------ GS, VIF1, VU1
static volatile u32 vsyncs, gs_done, gs_time;

static int on_vsync(int cause) { (void)cause; vsyncs++; ExitHandler(); return 0; }
static int on_gs(int cause)                                                    // FINISH: the GS has drawn the whole frame
{
    (void)cause;
    if (*GS_REG_CSR & 2) { *GS_REG_CSR = 2; gs_time = cycles(); gs_done = 1; }
    ExitHandler();
    return 0;
}

#define VIF1_CHCR (*(volatile u32 *)0x10009000)
#define VIF1_QWC  (*(volatile u32 *)0x10009020)
#define VIF1_TADR (*(volatile u32 *)0x10009030)
#define D_STAT_   (*(volatile u32 *)0x1000E010)

static void vif1_send(const QW *c)             // source chain with tag transfer: each tag's upper half is VIF code
{
    FlushCache(0);                             // the DMA controller reads main RAM, not the data cache
    while (VIF1_CHCR & 0x100) { }
    D_STAT_ = 1 << 1;
    VIF1_QWC = 0; VIF1_TADR = (u32)c & 0x1FFFFFFFu;
    __asm__ volatile("sync.l; sync.p");
    VIF1_CHCR = 0x145;                         // from memory | chain | TTE | start
}

static void video_init(void)
{
    dma_reset();
    graph_initialize(VP_FB1 * 2048, SCREEN_W, SCREEN_H, GS_PSM_32, 0, 0);
    AddIntcHandler(INTC_VBLANK_S, on_vsync, 0); EnableIntc(INTC_VBLANK_S);
    AddIntcHandler(INTC_GS, on_gs, 0);
    *GS_REG_CSR = 2; GsPutIMR(GsGetIMR() & ~0x0200ull); EnableIntc(INTC_GS);

    // Whatever ran before us may have left a PATH3 packet open, which blocks PATH1 and PATH2 for ever: reset GIF and VIF1.
    *(volatile u32 *)0x10003000 = 1;                                           // GIF_CTRL.RST
    *(volatile u32 *)0x10003C10 = 1;                                           // VIF1_FBRST.RST
    *(volatile u32 *)0x10003C20 = 0;                                           // VIF1_ERR
    __asm__ volatile("sync.l; sync.p");

    static QW q[8] __attribute__((aligned(64))); Chain c; chain_begin(&c, q, 100);
    const u32 n = (u32)((u8 *)vu1_code_end - (u8 *)vu1_code_start);
    u32 *w = (u32 *)chain_cnt(&c, 1, 0);
    w[0] = VIF_STCYCL(1, 1); w[1] = VIF_STMOD(0); w[2] = VIF_BASE(VU_BASE); w[3] = VIF_OFFSET(VU_OFFSET);
    c.pend = VIF_FLUSH;
    chain_ref(&c, (const QW *)vu1_code_start, (n + 15) / 16, VIF_MPG(n / 8, 0));
    chain_end(&c);
    vif1_send(q);
}

// ------------------------------------------------------------------ one frame
// The EE writes frame n + 1 while VU1 and the GS draw frame n. A frame stays on screen for a fixed number of vsyncs:
// 2 (30 FPS) unless the last two seconds had room to spare for 1. Alternating between 1 and 3 looks worse than a steady 2.
static struct { u32 ee, wait, gpu, frame, tv, te, up, scan, chain, n; } pf, pf_max;
static int back, started, hold = 2, calm; static u32 t_kick, t_flip, last_vs, cur_fps10 = 300;

static void frame(const Input *in, float dt)
{
    const u32 t0 = cycles();
    clk_last = t0;
    app_update(&app, in, dt);
    clk(T_GAME);
    const u32 qwc = app_draw(&app, chain[back], CHAIN_QW, back, cur_fps10);
    const u32 t1 = cycles();
    u32 gpu = 0;
    if (started) {
        while (!gs_done) if (cycles() - t_kick > 590000000u) {                 // two seconds: something in the chain is wrong
            printf("ASSERT: GPU hang, VIF1 chcr %08x tadr %08x stat %08x code %08x, GIF stat %08x, VU stat %08x, csr %08x\n", (unsigned)VIF1_CHCR, (unsigned)VIF1_TADR,
                   (unsigned)*(volatile u32 *)0x10003C00, (unsigned)*(volatile u32 *)0x10003C80, (unsigned)*(volatile u32 *)0x10003020, 0u, (unsigned)*GS_REG_CSR);
            printf("TEST DONE\n"); SleepThread();
        }
        gpu = gs_time - t_kick;
    }
    const u32 t2 = cycles();
    if (started) {
        while (vsyncs - last_vs < (u32)hold) { }
        last_vs = vsyncs;
        graph_set_framebuffer_filtered((back ^ 1 ? VP_FB1 : VP_FB0) * 2048, SCREEN_W, GS_PSM_32, 0, 0);
    } else last_vs = vsyncs;
    const u32 now = cycles(), el = now - t_flip; t_flip = now;
    gs_done = 0; t_kick = cycles();
    vif1_send(chain[back]);
    started = 1; back ^= 1;

    const u32 ee = t1 - t0, work = ee > gpu ? ee : gpu;
    if (work > (u32)(EE_MHZ * 15000.0f)) { calm = 0; hold = 2; }               // down at once, up only after two easy seconds
    else if (hold == 2) { calm = work < (u32)(EE_MHZ * 12500.0f) ? calm + 1 : 0; if (calm > 60) hold = 1; }
    const Renderer *r = &app.r;
    pf.ee += ee; pf.wait += t2 - t1; pf.gpu += gpu; pf.frame += el; pf.tv += r->st_vu; pf.te += r->st_ee; pf.up += r->st_up; pf.scan += r->st_scan; pf.chain += qwc; pf.n++;
    if (r->c.overflow) printf("ASSERT: DMA chain overflow\n");
    if (ee > pf_max.ee) pf_max.ee = ee;
    if (gpu > pf_max.gpu) pf_max.gpu = gpu;
    static u32 acc, cnt; acc += el; cnt++;
    if (acc > (u32)(EE_MHZ * 500000.0f)) { cur_fps10 = (u32)(cnt * 10.0f * EE_MHZ * 1e6f / acc + 0.5f); acc = cnt = 0; }
}

static u32 us(u32 c, u32 n) { return (u32)(c / EE_MHZ / (n ? n : 1)); }
static u32 perf_print(const char *name)
{
    const u32 n = pf.n ? pf.n : 1, f = us(pf.frame / n, 1);
    printf("PERF %s frame_us=%u ee_us=%u wait_us=%u tris_vu=%u tris_ee=%u tex_up=%u fps=%u.%u gpu_us=%u ee_max=%u gpu_max=%u scan=%u chain_qw=%u state=%u\n", name, f, us(pf.ee / n, 1), us(pf.wait / n, 1),
           pf.tv / n, pf.te / n, pf.up / n, 1000000 / (f ? f : 1), 10000000 / (f ? f : 1) % 10, us(pf.gpu / n, 1), us(pf_max.ee, 1), us(pf_max.gpu, 1), pf.scan / n, pf.chain / n, app.r.st_state);
    const u32 w = pf.ee / n > pf.gpu / n ? pf.ee / n : pf.gpu / n;
    static const char *const part[T_COUNT] = { "game", "skin", "cull", "lake", "floor", "main", "dyn", "late", "fx", "post" };
    printf("PROF %s", name); for (int i = 0; i < T_COUNT; i++) printf(" %s=%u", part[i], us(clk_sum[i] / n, 1)); printf("\n");
    memset(clk_sum, 0, sizeof(clk_sum));
    memset(&pf, 0, sizeof(pf)); memset(&pf_max, 0, sizeof(pf_max));
    return w;
}

static void shot(const char *name)
{
    char path[64]; snprintf(path, sizeof(path), "host:%s.tga", name);
    while (!gs_done) { }
    ps2_screenshot_file(path, (u32)(back ^ 1 ? VP_FB1 : VP_FB0) * 32, SCREEN_W, SCREEN_H, GS_PSM_32);
    *GS_REG_CSR = 2; GsPutIMR(GsGetIMR() & ~0x0200ull);                        // the screenshot code masks the GS interrupts
    printf("SHOT %s\n", path);
}

static u32 run_view(const char *name, Vec3 p, float yaw, float pitch, int save)
{
    static const Input none;
    app_view(&app, p, yaw, pitch);
    for (int i = 0; i < 4; i++) frame(&none, 1 / 30.0f);                       // textures settle
    memset(&pf, 0, sizeof(pf)); memset(&pf_max, 0, sizeof(pf_max));
    memset(clk_sum, 0, sizeof(clk_sum));
    for (int i = 0; i < 12; i++) frame(&none, 1 / 30.0f);
    const u32 w = perf_print(name);
    if (save) shot(name);
    return w;
}

static void test_mode(int argc, char **argv)
{
    app.hud = 0;
    if (!strcmp(argv[0], "view") && argc >= 6)
        run_view(argc > 6 ? argv[6] : "view", v3(atof(argv[1]), atof(argv[2]), atof(argv[3])), atof(argv[4]), atof(argv[5]), 1);
    else if (!strcmp(argv[0], "tour")) {
        u32 worst = 0; const char *wn = "none"; const int save = argc > 1 && !strcmp(argv[1], "shots");
        for (u32 i = 0; i < app.lv.nview; i++) {
            const StdView *v = &app.lv.view[i]; const u32 w = run_view(v->name, v3(v->x, v->y, v->z), v->yaw, v->pitch, save);
            if (w > worst) { worst = w; wn = v->name; }
        }
        for (int k = 0; ; k++) {                                               // the figure close by, for the mirror passes
            static const Input none; Vec3 p; float yaw, pitch; const char *nm = app_figure(&app, k, &p, &yaw, &pitch);
            if (!nm) break;
            for (int i = 0; i < 3; i++) frame(&none, 1 / 30.0f);
            const u32 w = run_view(nm, p, yaw, pitch, save); if (w > worst) { worst = w; wn = nm; }
        }
        printf("PERF worst=%s work_us=%u\n", wn, us(worst, 1));
    } else if (!strcmp(argv[0], "walk")) {
        Input in; u32 worst = 0, k = 0, wk = 0; u32 slow = 0; float at[3] = { 0, 0, 0 }; const int every = argc > 1 ? atoi(argv[1]) : 0;
        app_walk_start(&app);
        while (app_walk_input(&app, &in, 1 / 30.0f)) {
            memset(&pf, 0, sizeof(pf));
            frame(&in, 1 / 30.0f); k++;
            const u32 w = pf.ee > pf.gpu ? pf.ee : pf.gpu;
            if (k > 4 && us(w, 1) > 33000) slow++;
            if (k > 4 && w > worst) { worst = w; wk = k; at[0] = app.cam.pos.x; at[1] = app.cam.pos.y; at[2] = app.cam.pos.z; perf_print("walk"); }
            if (every && k % every == 0) { char n[24]; snprintf(n, sizeof(n), "walk%04u", k); shot(n); }
        }
        printf("PERF walk_worst work_us=%u at frame %u of %u, camera %.1f %.1f %.1f, slow_frames=%u stuck=%d\n", us(worst, 1), wk, k, at[0], at[1], at[2], slow, app.wstuck);
    } else printf("TEST unknown arguments\n");
    printf("TEST DONE\n");
    SleepThread();
}

int main(int argc, char **argv)
{
    iop_init();
    video_init();
    for (int i = 0; i < 2; i++) chain[i] = (QW *)memalign(128, CHAIN_QW * sizeof(QW));
    if (!app_init(&app, level_bin)) { printf("ASSERT: bad level.bin\n"); SleepThread(); }
    for (int i = 0; i < argc; i++) if (!strcmp(argv[i], "view") || !strcmp(argv[i], "tour") || !strcmp(argv[i], "walk")) test_mode(argc - i, argv + i);

    u32 prev = cycles();
    for (;;) {
        Input in; u16 pressed; read_input(&in, &pressed);
        if (pressed & PAD_SELECT) app.hud ^= 1;
        if (pressed & PAD_TRIANGLE) app_test_blow(&app, 25);                 // until the enemy is there: his quick slash ...
        if (pressed & PAD_SQUARE) app_test_blow(&app, 45);                   // ... and his heavy blow
        const u32 now = cycles(); float dt = (now - prev) / (EE_MHZ * 1e6f); prev = now;
        frame(&in, dt > 0.1f ? 0.1f : dt < 1 / 120.0f ? 1 / 120.0f : dt);
    }
    return 0;
}
