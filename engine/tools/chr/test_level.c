// The random walk of walk.h in a real level, through engine/src/level.c: test_level level.bin [seed [verbose]]
#include "walk.h"
#include "../../src/level.h"

static Level L;
static int inside(Vec3 p, float m)
{
    for (u32 i = 0; i < L.nbox; i++) { const BoxF *b = &L.box[i]; if (p.x > b->x0 - m && p.x < b->x1 + m && p.y > b->y0 - m && p.y < b->y1 + m && p.z > b->z0 - m && p.z < b->z1 + m) return i + 1; }
    for (u32 i = 0; i < L.nfloor; i++) { const FloorF *f = &L.floor[i]; if (p.x < f->x0 || p.x > f->x1 || p.z < f->z0 || p.z > f->z1) continue; float t = f->axis_z ? (p.z - f->z0) / (f->z1 - f->z0) : (p.x - f->x0) / (f->x1 - f->x0); if (fabsf(p.y - f->y0 - (f->y1 - f->y0) * t) < m) return 200 + i; }
    return p.y < level_height(&L, p.x, p.z) + m ? 100 : 0;
}
static int trunk(Vec3 p) { for (u32 i = 0; i < L.ncyl; i++) { const CylF *c = &L.cyl[i]; if (hypotf(p.x - c->x, p.z - c->z) < c->r && p.y > c->y0 && p.y < c->y1) return 1; } return 0; }
// Places of the lakehouse, and which can be walked between in a straight line: room, door, porch, ramp, meadow, jetty.
static int at, used[6];
static Vec3 pick(Vec3 p, int inroom, int was)
{
    static const float R[6][4] = { { 0.9f, -110.0f, 7.1f, -106.7f }, { 1.2f, -106.0f, 1.3f, -105.7f }, { 1.2f, -103.9f, 1.4f, -103.4f }, { 1.1f, -100.2f, 1.4f, -99.8f }, { -40, -120, 12, -96.5f }, { -12.3f, -97.0f, -11.7f, -67.0f } };       // x0 z0 x1 z1
    static const u8 NEXT[6][4] = { { 0, 0, 1, 1 }, { 0, 2, 0, 2 }, { 1, 3, 1, 1 }, { 2, 2, 4, 5 }, { 3, 3, 3, 5 }, { 5, 3, 5, 3 } };
    float d = 1e9f; for (int i = 0; i < 6; i++) {        // where the player really is
        float x = fmaxf(fmaxf(R[i][0] - p.x, p.x - R[i][2]), 0), z = fmaxf(fmaxf(R[i][1] - p.z, p.z - R[i][3]), 0), e = hypotf(x, z) + (i == 4) * 0.5f; if (e < d) { d = e; at = i; }
    }
    used[at]++; if (d > 6) return v3(1.25f, 0, -100);
    if (at == 4 && p.z < -103) { Vec3 q = v3(p.x < 4 ? -4 : 12, 0, -99); if (rnd() < 0.7f) return q; }     // from behind the house: walk round it
    int n = NEXT[at][rand() & 3]; return v3(R[n][0] + rnd() * (R[n][2] - R[n][0]), 0, R[n][1] + rnd() * (R[n][3] - R[n][1]));
}
static Game *start(void) { return game_create(&L); }
int main(int c, char **v)
{
    FILE *f = c > 1 ? fopen(v[1], "rb") : 0; if (!f) { puts("no level.bin"); return 2; }
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); void *b; if (posix_memalign(&b, 128, n + 128) || fread(b, 1, n, f) != (size_t)n || !level_init(&L, b)) { puts("cannot use level.bin"); return 2; }
    fclose(f);
    if (c > 2) { verbose = c > 3 ? atoi(v[3]) : 1; Walk w = walk(start(), &L, atoi(v[2]), 300, inside, pick, trunk); printf("%d jumps, worst %.2f, hidden %.1f%%, off %d, behind %d of %d\n", w.pops, w.jump, w.hid * 100, w.off, w.occl, w.frames); return 0; }
    static const int SEEDS[8] = { 5, 1, 2, 3, 77, 1234, 4242, 9001 }; walks(start, &L, SEEDS, 8, inside, pick, trunk, "in a trunk");
    printf("      goals chosen from: room %d, door %d, porch %d, ramp %d, meadow %d, jetty %d\n", used[0], used[1], used[2], used[3], used[4], used[5]);
    printf(fails ? "%d CHECKS FAILED\n" : "ALL CHECKS PASSED\n", fails); return fails != 0;
}
