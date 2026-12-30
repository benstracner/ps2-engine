// Random walk shared by test.c (stub level) and test_level.c (real level): five minutes per seed at uneven frame rates.
#include "../../src/character.h"
#include <stdio.h>
#include <stdlib.h>

struct GameView { const Level *l; Chr chr; Vec3 pos; float yaw, turn, speed, accel, vy, step_off; };     // the start of struct Game in game.c
static Vec3 seen_pos(Game *g) { const struct GameView *v = (const struct GameView *)g; return v3(v->pos.x, v->pos.y + v->step_off, v->pos.z); }

static int fails; static void check(const char *n, int ok, const char *fmt, float a, float b) { printf("%s  %-34s ", ok ? "pass" : "FAIL", n); printf(fmt, a, b); printf("\n"); fails += !ok; }
static float rnd(void) { return rand() / (float)RAND_MAX; }

typedef struct { int frames, in, bad, thru, nan, doors, pin, hidden, pops, off, occl, extra; float jump, hid; } Walk;      // jump: worst camera move beyond the player's own, m
#define MAX_JUMP 0.35f
#define MAX_HIDDEN 0.03f
static int verbose;
// inside(p, margin): non-zero in a solid. pick(p, t, inroom, was): next goal. extra(p): counted, for information.
static Walk walk(Game *g, const Level *l, int seed, float secs, int (*inside)(Vec3, float), Vec3 (*pick)(Vec3, int, int), int (*extra)(Vec3))
{
    Walk w = { 0 }; srand(seed); float t = 0, next = 0, gt = 0; int was = level_zone(l, game_player(g, 0, 0)) == ZONE_IN; Input in = { 0 }; Vec3 pc = game_camera(g)->pos, pp = seen_pos(g), goal = pp;
    while (t < secs) {
        float dt = rnd() < 0.9f ? 1 / 60.0f : 1 / 30.0f; if (rnd() < 0.01f) dt = 0.09f;
        Vec3 p = game_player(g, 0, 0); const Camera *c = game_camera(g);
        if (t > gt || hypotf(goal.x - p.x, goal.z - p.z) < 0.4f) { gt = t + 5; goal = pick(p, level_zone(l, v3(p.x, p.y + 1, p.z)) == ZONE_IN, was); }
        if (t > next) { next = t + 0.3f + rnd() * 1.5f; in.rx = rnd() < 0.45f ? rnd() * 2 - 1 : 0; in.ry = rnd() < 0.35f ? rnd() * 2 - 1 : 0; in.run = rnd() < 0.35f; }
        float dx = goal.x - p.x, dz = goal.z - p.z, len = hypotf(dx, dz) + 1e-3f, m = rnd() < 0.02f ? 0 : 1; dx /= len; dz /= len; float sy = sinf(c->yaw), cy = cosf(c->yaw); in.lx = m * (-cy * dx + sy * dz); in.ly = m * (sy * dx + cy * dz);
        const int run = in.run; if (fmodf(t, 3.7f) < 0.12f) in.run = 1;      // a tap: he dodges about 80 times
        game_update(g, &in, dt); in.run = run; t += dt; w.frames++; c = game_camera(g); const DynMesh *ms; int n = game_meshes(g, &ms); while (n && (ms[n - 1].tex >= CHR_NPAGES || ms[n - 1].flags == (DYN_MUL | DYN_TWOSIDED))) n--;      // the sword and the dummies come last
        if (!(fabsf(c->pos.x) < 1e3f && fabsf(c->pos.y) < 1e3f && fabsf(c->pos.z) < 1e3f && fabsf(c->yaw) < 10 && fabsf(c->pitch) < 10)) w.nan++;
        Vec3 ch = v3(p.x, p.y + 1, p.z);
        for (int k = 0; k < n; k++) for (int i = 0; i < ms[k].nverts; i++) { const DynVert *v = &ms[k].verts[i]; float d = fabsf(v->x - ch.x) + fabsf(v->y - ch.y) + fabsf(v->z - ch.z); if (!(d < (ms[k].flags & DYN_MUL ? 40 : 4))) w.nan++; }
        p = game_player(g, 0, 0); int h = inside(c->pos, 0.02f); if (h && !w.bad) printf("      seed %d, first in a solid: t %.1f, solid %d, camera %.2f %.2f %.2f, player %.2f %.2f %.2f\n", seed, t, h, c->pos.x, c->pos.y, c->pos.z, p.x, p.y, p.z);
        w.bad += h != 0; w.hidden += n <= 2; if (extra) w.extra += extra(c->pos) != 0;
        if (inside(v3(p.x, p.y + 1.0f, p.z), 0)) w.pin++;
        int z = level_zone(l, v3(p.x, p.y + 1, p.z)) == ZONE_IN; w.in += z; w.doors += z != was; was = z;
        Vec3 q = seen_pos(g), a = v3sub(c->pos, pc), b = v3sub(q, pp); float al = sqrtf(v3dot(a, a));
        if (al > 1e-3f && level_raycast(l, pc, v3scale(a, 1 / al), al, 0.03f) < al - 0.005f && level_raycast(l, c->pos, v3scale(a, -1 / al), al, 0.03f) < al - 0.005f) { w.thru++; if (verbose) printf("      through: t %.2f from %.2f %.2f %.2f to %.2f %.2f %.2f, player %.2f %.2f\n", t, pc.x, pc.y, pc.z, c->pos.x, c->pos.y, c->pos.z, p.x, p.z); }
        float j = sqrtf(v3dot(a, a)) - sqrtf(v3dot(b, b)); pc = c->pos; pp = q; if (j > w.jump) w.jump = j;
        if (j > MAX_JUMP) { w.pops++; if (verbose) printf("      jump %.2f m at t %.1f, dt %.3f, player %.2f %.2f, camera now %.2f %.2f %.2f\n", j, t, dt, p.x, p.z, c->pos.x, c->pos.y, c->pos.z); }
        // for information: is the chest on screen, and is anything in front of it
        Vec3 e = v3sub(v3(q.x, q.y + 1.35f, q.z), c->pos); float r = sqrtf(v3dot(e, e)), s = sinf(c->yaw), k = cosf(c->yaw), sp = sinf(c->pitch), cp = cosf(c->pitch), vx = -k * e.x + s * e.z, vy = -s * sp * e.x + cp * e.y - k * sp * e.z, vz = s * cp * e.x + sp * e.y + k * cp * e.z;
        if (n > 2) { if (!(vz > 0.05f && fabsf(vx) < vz * 0.69f && fabsf(vy) < vz * 0.52f)) { w.off++; if (verbose > 1) printf("      off %.2f: t %.2f p %.2f %.2f cam %.2f %.2f %.2f view %.2f %.2f %.2f pitch %.2f\n", r, t, p.x, p.z, c->pos.x, c->pos.y, c->pos.z, vx, vy, vz, c->pitch); } else if (level_raycast(l, c->pos, v3scale(e, 1 / r), r, 0.01f) < r - 0.02f) w.occl++; }
    }
    w.hid = w.hidden / (float)w.frames; return w;
}
// Runs all seeds, prints one line each and checks the worst of them.
static void walks(Game *(*start)(void), const Level *l, const int *seeds, int n, int (*inside)(Vec3, float), Vec3 (*pick)(Vec3, int, int), int (*extra)(Vec3), const char *xname)
{
    Walk s = { 0 }; float hid = 0; int doors = 1 << 30;
    for (int i = 0; i < n; i++) {
        Walk w = walk(start(), l, seeds[i], 300, inside, pick, extra); float f = 100.0f / w.frames;
        printf("      seed %4d: %2.0f%% indoors, %3d doors, worst jump %.2f m (%d over), hidden %.1f%%, chest off screen %.1f%%, behind something %.1f%%", seeds[i], w.in * f, w.doors, w.jump, w.pops, w.hid * 100, w.off * f, w.occl * f);
        if (extra) printf(", %s %.2f%%", xname, w.extra * f);
        printf("\n");
        s.bad += w.bad; s.thru += w.thru; s.nan += w.nan; s.pin += w.pin; s.pops += w.pops; s.jump = fmaxf(s.jump, w.jump); hid = fmaxf(hid, w.hid); if (w.doors < doors) doors = w.doors;
    }
    check("walk really used the door", doors >= 10, "%.0f crossings in the worst seed", doors, 0); check("camera never in a solid", s.bad == 0, "%.0f frames inside", s.bad, 0); check("camera never goes through a solid", s.thru == 0, "%.0f moves", s.thru, 0); check("player never in a solid", s.pin == 0, "%.0f frames inside", s.pin, 0); check("no NaN or stray vertex", s.nan == 0, "%.0f bad values", s.nan, 0);
    check("camera never jumps", s.pops == 0, "worst %.2f m beyond the player's move, limit %.2f", s.jump, MAX_JUMP); check("figure rarely hidden", hid < MAX_HIDDEN, "worst seed %.1f%%, limit %.0f%%", hid * 100, MAX_HIDDEN * 100);
}
