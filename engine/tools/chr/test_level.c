// The random walk of walk.h in a real level, through engine/src/level.c: test_level level.bin [seed [verbose]]
#include "walk.h"
#include "../../src/level.h"
#include "../../src/dummy.h"
#include "../../src/tune.h"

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

// Lock-on: what it may pick, what the player sees, how he moves around it, and when it lets go.
static float seen_x(const Camera *c, Vec3 q, float *y)               // place on the screen, -1..1 across and up; > 1 = outside
{
    const Vec3 e = v3sub(q, c->pos); const float s = sinf(c->yaw), k = cosf(c->yaw), sp = sinf(c->pitch), cp = cosf(c->pitch), z = s * cp * e.x + sp * e.y + k * cp * e.z;
    if (z < 0.05f) { *y = 9; return 9; }
    *y = (-s * sp * e.x + cp * e.y - k * sp * e.z) / z / 0.52f; return (-k * e.x + s * e.z) / z / 0.69f;
}
static float gap(Vec3 a, Vec3 b) { return hypotf(a.x - b.x, a.z - b.z); }
static void steps(Game *g, Input in, float secs, int fps) { for (int i = 0; i < secs * fps; i++) game_update(g, &in, 1.0f / fps); }
static void locks(void)
{
    static const Input none, press = { .lock = 1 }; const Prop *pr; const int n = level_props(&L, &pr); check("the level has training dummies", n >= 2, "%.0f", n, 0); if (n < 2) return;
    Vec3 d[2], t; for (int i = 0; i < 2; i++) d[i] = v3(pr[i].x, level_ground(&L, pr[i].x, pr[i].z, pr[i].y, 0.42f), pr[i].z);
    // anywhere within 16 m, looking anywhere: it only takes what is near, in view and not behind something
    int tries = 0, got = 0, wall = 0, far = 0, side = 0, missed = 0; srand(3);
    for (int i = 0; i < 4000; i++) {
        const float a = rnd() * 6.283f, r = 1.5f + rnd() * 14.5f; Vec3 p = v3(d[0].x + r * sinf(a), 0, d[0].z + r * cosf(a)); p.y = rnd() < 0.3f ? 2.4f : level_height(&L, p.x, p.z) + 0.1f;
        Vec3 q = p; q.y = level_ground(&L, p.x, p.z, p.y, 0.42f); const Vec3 q0 = q; level_collide(&L, &q, 0.3f, 1.8f); if (gap(q, q0) > 1e-3f || inside(v3(q.x, q.y + 1, q.z), 0.3f)) continue;
        Game *g = start(); game_place(g, q, rnd() * 6.283f); game_update(g, &none, 1 / 60.0f); const Camera cam = *game_camera(g); const Vec3 pp = seen_pos(g); game_update(g, &press, 1 / 60.0f); tries++;
        int free_ = 0; const Vec3 eye = v3(pp.x, pp.y + 1.45f, pp.z);
        for (int k = 0; k < 2; k++) {
            const Vec3 m = v3(d[k].x, d[k].y + 1.22f, d[k].z), e = v3sub(m, eye), f = v3sub(m, cam.pos); const float le = sqrtf(v3dot(e, e)), lf = sqrtf(v3dot(f, f));
            const int clear = level_raycast(&L, eye, v3scale(e, 1 / le), le, 0.05f) > le - 0.06f && level_raycast(&L, cam.pos, v3scale(f, 1 / lf), lf, 0.05f) > lf - 0.06f; float y; const float x = seen_x(&cam, m, &y);
            if (clear && gap(d[k], pp) < LOCK_RANGE - 0.05f && fabsf(x) < 0.95f && fabsf(y) < 1) free_ = 1;
            if (game_target(g, &t) && gap(t, m) < 0.01f) { got++; wall += !clear; far += gap(d[k], pp) > LOCK_RANGE + 0.05f; side += fabsf(x) > 1.4f; }
        }
        missed += free_ && !game_target(g, &t);
    }
    check("lock-on never takes one behind a wall", wall == 0 && got > 300, "%.0f of %.0f", wall, got); check("  nor one too far or out of view", far + side == 0, "%.0f", far + side, 0); check("  and takes one that is in plain view", missed == 0, "missed %.0f of %.0f", missed, tries);
    // every way of holding the stick, at two frame rates: both in the picture, facing it, never inside it
    static const Input HOW[] = { { 1, 0 }, { -1, 0 }, { 0, -1 }, { 0, 1 }, { 0.7f, 0.7f }, { -0.7f, 0.7f }, { 0.7f, -0.7f }, { 0.4f, 0 }, { 1, 0, 0, 0, 1 }, { -0.8f, 0.6f, 0, 0, 1 } };
    int frames = 0, lost = 0, hid = 0, hit = 0; float away = 0, jump = 0, orbit = 0;
    for (int fast = 0; fast < 2; fast++) for (int h = 0; h < 10; h++) for (int k = 0; k < 2; k++) {
        const int fps = fast ? 60 : 30; Game *g = start(); game_place(g, v3(d[k].x + (k ? 1 : -1) * 0.5f, d[k].y, d[k].z + 3.0f), PI_F); game_update(g, &none, 1.0f / fps); game_update(g, &press, 1.0f / fps); steps(g, none, 0.6f, fps);
        const float r0 = gap(game_player(g, 0, 0), d[k]); Vec3 pc = game_camera(g)->pos, pp = seen_pos(g);
        for (int i = 0; i < 7 * fps; i++) {
            game_update(g, &HOW[h], 1.0f / fps); if (!game_target(g, &t)) break;
            const Camera *c = game_camera(g); float yaw, sp, y; const Vec3 p = game_player(g, &yaw, &sp), q = seen_pos(g); const float x = seen_x(c, t, &y); frames++; lost += fabsf(x) > 1 || fabsf(y) > 1;
            float y2; const float x2 = seen_x(c, v3(q.x, q.y + 1.2f, q.z), &y2); hid += fabsf(x2) > 1 || fabsf(y2) > 1; for (int j = 0; j < 2; j++) hit += gap(p, d[j]) < 0.24f + 0.30f - 0.02f;
            if (h < 2 && i < 3 * fps) orbit = fmaxf(orbit, fabsf(gap(p, t) - r0));      // later there are rocks in the way
            if (h < 8 && gap(p, t) > 0.6f) away = fmaxf(away, fabsf(remainderf(atan2f(t.x - p.x, t.z - p.z) - yaw, 2 * PI_F)));
            const Vec3 a = v3sub(c->pos, pc), b = v3sub(q, pp); jump = fmaxf(jump, sqrtf(v3dot(a, a)) - sqrtf(v3dot(b, b))); pc = c->pos; pp = q;
        }
    }
    check("target stays in the picture", lost < 0.01f * frames, "outside in %.0f of %.0f frames", lost, frames); check("player stays in the picture", hid < 0.01f * frames, "outside in %.0f of %.0f frames", hid, frames);
    check("player faces the target", away < 0.25f, "worst %.2f rad", away, 0); check("dummies are solid", hit == 0, "%.0f frames inside", hit, 0); check("circling keeps its distance", orbit < 0.15f, "drifts %.2f m in 3 s", orbit, 0); check("locked camera never jumps", jump < MAX_JUMP, "worst %.2f m beyond the player's move", jump, 0);
    // switching, letting go
    Game *g = start(); game_place(g, v3((d[0].x + d[1].x) / 2, d[0].y, d[0].z + 6), PI_F); steps(g, none, 0.1f, 60); game_update(g, &press, 1 / 60.0f); steps(g, none, 0.5f, 60); int ok = game_target(g, &t); Vec3 t0 = t; float y;
    const float xo = seen_x(game_camera(g), v3(gap(t, d[0]) < 0.1f ? d[1].x : d[0].x, t.y, gap(t, d[0]) < 0.1f ? d[1].z : d[0].z), &y); const Input to = { .rx = xo > 0 ? 1 : -1 }, fro = { .rx = xo > 0 ? -1 : 1 };
    steps(g, to, 1, 60); ok &= game_target(g, &t) && gap(t, t0) > 1; steps(g, none, 0.3f, 60); steps(g, fro, 1, 60); ok &= game_target(g, &t) && gap(t, t0) < 0.1f; check("a flick switches target, once per flick", ok, "", 0, 0);
    game_update(g, &press, 1 / 60.0f); ok = !game_target(g, &t); game_update(g, &press, 1 / 60.0f); ok &= game_target(g, &t); check("pressing again lets go", ok, "", 0, 0);
    const Input runs = { 0, -1, 0, 0, 1 }; float r = 0; game_place(g, v3(d[1].x + 6, d[1].y, -98.5f), atan2f(d[1].x - d[1].x - 6, d[1].z + 98.5f)); game_update(g, &press, 1 / 60.0f);      // along the shore
    for (int i = 0; i < 600 && game_target(g, &t); i++) { game_update(g, &runs, 1 / 60.0f); r = gap(game_player(g, 0, 0), t); }
    check("lets go when too far away", !game_target(g, &t) && r > LOCK_KEEP - 0.2f && r < LOCK_KEEP + 0.3f, "at %.1f m, limit %.0f", r, LOCK_KEEP);
}

// Knees must not jerk: how far a knee, seen from its hip, departs from steady motion within one frame (second difference), over
// ways of moving, places and frame rates. Slopes, steps, walls and standing after a turn each used to break this.
static void knees(void)
{
    static const struct { Vec3 p; float yaw; const char *n; } PL[] = { { { 12, 0, -104 }, 1.5f, "shore" }, { { -12, 2, -97 }, 0, "jetty" }, { { 10, 3, -125 }, 2.6f, "meadow" }, { { 4, 2.3f, -108 }, 1.2f, "room" }, { { 1.25f, 2.3f, -103.6f }, 0, "steps" }, { { -7.5f, 2, -98.5f }, 3.14159f, "dummies" } };
    static const char *HOW[] = { "standing", "creep", "slow walk", "walk", "run", "walk and stop", "run and stop", "walk in circles", "run in circles", "turn on the spot", "zigzag", "wobbly stick", "locked, side to side", "locked, all round", "locked, start and stop", "locked, run and walk" };
    static const u8 LEG[2][2] = { { B_THIGHL, B_SHINL }, { B_THIGHR, B_SHINR } };
    float worst[2] = { 0 }, still = 0;
    for (int fast = 0; fast < 2; fast++) for (int pl = 0; pl < 6; pl++) for (int h = pl == 5 ? 12 : 0; h < (pl == 5 ? 16 : 12); h++) {
        const int fps = fast ? 60 : 30; const float dt = 1.0f / fps; Vec3 k1[2] = { { 0 } }, k2[2] = { { 0 } }; float w = 0;
        Game *g = start(); game_place(g, PL[pl].p, PL[pl].yaw); const Chr *c = &((struct GameView *)g)->chr;
        for (int i = 0; i < fps * 8; i++) {
            const float t = i * dt; Input in = { 0 }; in.run = h == 4 || h == 6 || h == 8;
            if (h == 0) in.lx = t < 0.4f;                       // turn first, then stand
            else if (h <= 4) in.ly = h == 1 ? 0.15f : h == 2 ? 0.5f : 1;
            else if (h <= 6) in.ly = fmodf(t, 1.6f) < 0.85f;
            else if (h <= 8) { in.lx = sinf(t * 1.5f); in.ly = cosf(t * 1.5f); }
            else if (h == 9) { const float u = fmodf(t, 2); in.lx = u < 0.3f ? 0.3f : 0; in.ly = u > 1 && u < 1.3f ? -0.3f : 0; }
            else if (h == 10) { in.lx = fmodf(t, 1) < 0.5f ? 0.7f : -0.7f; in.ly = 0.7f; }
            else if (h == 11) { in.ly = 0.6f + 0.35f * sinf(t * 9); in.lx = 0.3f * sinf(t * 7); }
            else {
                in.lock = i == 5; if (h == 12) in.lx = fmodf(t, 2) < 1 ? 1 : -1;
                else if (h == 13) { in.lx = sinf(t * 1.3f); in.ly = cosf(t * 1.3f); }
                else if (h == 14) { const float a = (int)(t / 1.2f) * 2.4f; if (fmodf(t, 1.2f) < 0.7f) { in.lx = sinf(a); in.ly = cosf(a); } }
                else { in.lx = fmodf(t, 4) < 2 ? 1 : -1; in.run = fmodf(t, 1.6f) < 0.8f; }
            }
            game_update(g, &in, dt);
            for (int s = 0; s < 2; s++) {
                const Vec3 u = v3sub(c->wp[LEG[s][1]], c->wp[LEG[s][0]]); const float a = sinf(c->mv.yaw), b = cosf(c->mv.yaw);
                const Vec3 k = v3(u.x * b - u.z * a, u.y, u.x * a + u.z * b), j = v3add(v3sub(k, v3scale(k1[s], 2)), k2[s]);
                if (t > (h ? 0.5f : 3)) w = fmaxf(w, 100 * sqrtf(v3dot(j, j)));
                k2[s] = k1[s]; k1[s] = k;
            }
        }
        if (h == 0) still = fmaxf(still, w); else worst[fast] = fmaxf(worst[fast], w);
        if (w > (h == 0 ? 0.5f : fast ? 14 : 21)) printf("      knee jerk %.1f cm: %s, %s, %d fps\n", w, HOW[h], PL[pl].n, fps);
    }
    check("knees rest when standing", still < 0.5f, "worst %.2f cm in one frame, limit %.1f", still, 0.5f);
    check("knees do not jerk, 60 fps", worst[1] < 14, "worst %.1f cm in one frame, limit %.0f", worst[1], 14);
    check("knees do not jerk, 30 fps", worst[0] < 21, "worst %.1f cm in one frame, limit %.0f", worst[0], 21);
}
int main(int c, char **v)
{
    FILE *f = c > 1 ? fopen(v[1], "rb") : 0; if (!f) { puts("no level.bin"); return 2; }
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); void *b; if (posix_memalign(&b, 128, n + 128) || fread(b, 1, n, f) != (size_t)n || !level_init(&L, b)) { puts("cannot use level.bin"); return 2; }
    fclose(f);
    if (c > 2) { verbose = c > 3 ? atoi(v[3]) : 1; Walk w = walk(start(), &L, atoi(v[2]), 300, inside, pick, trunk); printf("%d jumps, worst %.2f, hidden %.1f%%, off %d, behind %d of %d\n", w.pops, w.jump, w.hid * 100, w.off, w.occl, w.frames); return 0; }
    static const int SEEDS[8] = { 5, 1, 2, 3, 77, 1234, 4242, 9001 }; walks(start, &L, SEEDS, 8, inside, pick, trunk, "in a trunk");
    knees(); locks();
    printf("      goals chosen from: room %d, door %d, porch %d, ramp %d, meadow %d, jetty %d\n", used[0], used[1], used[2], used[3], used[4], used[5]);
    printf(fails ? "%d CHECKS FAILED\n" : "ALL CHECKS PASSED\n", fails); return fails != 0;
}
