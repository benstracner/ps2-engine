// Measures the real EE cost of the player and character with the stub level. Run: tools/pcsx2/ps2test.sh build/chr_ee.elf outdir 25
// game_update and game_meshes are timed with the CPU's cycle counter, on a scripted walk, run, turn and room visit.
#include <stdio.h>
#include <tamtypes.h>
#include <kernel.h>
#include <sifrpc.h>
#include "../../../src/game.h"
#include "../stub_level.h"
static inline u32 cycles(void) { u32 c; __asm__ volatile("mfc0 %0, $9" : "=r"(c)); return c; }
#define US(c) ((c) * (1.0f / 294.912f))
static float sum_u, sum_m, max_u, max_m, col; static int n, tris;
static void leg(Game *g, const char *name, Input in, int frames)
{
    sum_u = sum_m = max_u = max_m = 0; n = 0; const DynMesh *m = 0; int k = 0;
    for (int i = 0; i < frames; i++) {
        FlushCache(0);                                       // the rest of a frame leaves none of our data in the cache
        if (name[0] == 'd' && name[2] == 'd') { in.run = i % 24 < 3; game_rest(g); }      // "dodge"
        u32 a = cycles(); game_update(g, &in, 1 / 30.0f); u32 b = cycles(); k = game_meshes(g, &m); u32 c = cycles();
        float u = US(b - a), v = US(c - b); sum_u += u; sum_m += v; n++; if (u > max_u) max_u = u;
        if (v > max_m) max_m = v;
        for (int j = 0; j < k; j++) col += m[j].verts[0].x;
    }
    tris = 0; for (int j = 0; j < k; j++) tris += m[j].ntris;
    printf("PERF %s update_us=%d max=%d meshes_us=%d max=%d meshes=%d tris=%d\n", name, (int)(sum_u / n), (int)max_u, (int)(sum_m / n), (int)max_m, k, tris);
}
int main(void)
{
    SifInitRpc(0); Game *g = game_create(stub_level());
    leg(g, "idle_sun", (Input){ 0, 0, 0, 0, 0 }, 60);
    leg(g, "walk_sun", (Input){ 0, 1, 0, 0, 0 }, 90);
    leg(g, "run_turn_sun", (Input){ 0.7f, 0.7f, 0.3f, 0, 1 }, 120);
    leg(g, "dodge_sun", (Input){ 0.5f, 0.6f, 0, 0, 0 }, 120);
    game_place(g, v3(0, 0, -5), 3.0f);
    leg(g, "idle_room", (Input){ 0, 0, 0.5f, 0, 0 }, 60);
    leg(g, "walk_room", (Input){ 0.5f, 1, 0.5f, 0, 0 }, 90);
    for (int i = 0; i < 4; i++) { game_place(g, v3(0, 0, -3.2f - 0.1f * i), 1.57f); leg(g, "doorway", (Input){ i & 1 ? 0.6f : -0.6f, 0.3f, i & 1 ? 0.8f : -0.8f, 0, 0 }, 60); }     // most camera casts
#ifdef CHR_VERIFY
    extern float chr_verify_pos; extern int chr_verify_col, chr_verify_rim;
    printf("PERF verify VU0 against C: position %d um, colour %d levels, rim %d levels\n", (int)(chr_verify_pos * 1e6f), chr_verify_col, chr_verify_rim);
#endif
    printf("CHECK %d\n", (int)col); printf("TEST DONE\n"); SleepThread(); return 0;
}
