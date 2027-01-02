// The random walk of walk.h in a real level, through engine/src/level.c: test_level level.bin [seed [verbose]]
#include "walk.h"
#include "../../src/level.h"
#include "../../src/dummy.h"
#include "../../src/sword.h"
#define TUNE_SWINGS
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

// Dodging and stamina: how far, how safe, where it must stop, and what it costs.
static float stam(Game *g, int *tired) { float a; return 100 * game_stamina(g, &a, tired); }
static int act_of(Game *g) { return ((struct GameView *)g)->chr.mv.clip; }
static void press_for(Game *g, Input in, float secs, int fps) { in.run = 1; steps(g, in, secs, fps); in.run = 0; game_update(g, &in, 1.0f / fps); }
static void dodges(void)
{
    static const Input none; int tired; float lo[2] = { 9, 9 }, hi[2] = { 0 }, tmin = 9, tmax = 0, safe0 = 9, safe1 = 0, off = 0, sink = 0; int bad = 0;
    // on open ground: distance, time and safety, at three frame rates, in eight directions and out of every pace
    for (int f = 0; f < 3; f++) for (int d = 0; d < 9; d++) for (int pace = 0; pace < 3; pace++) {
        const int fps = f == 0 ? 25 : f == 1 ? 30 : 60, back = d == 8; const float dt = 1.0f / fps; Input in = { sinf(d * 0.7854f), cosf(d * 0.7854f) }; if (back) in = none;
        Game *g = start(); game_place(g, v3(9, 1, -98), 1.4f); { Input go = in; go.run = pace == 2; if (pace) steps(g, go, 0.7f, fps); if (pace == 2) { go.run = 0; steps(g, go, 0.1f, fps); } } game_rest(g);
        const Input pr = { in.lx, in.ly, 0, 0, 1 }; for (int i = 0; i < (int)(0.1f * fps + 0.5f); i++) game_update(g, &pr, dt); Vec3 a = game_player(g, 0, 0); const float yaw0 = game_camera(g)->yaw; float len = 0, safe = 0; int n = 0;
        for (int i = 0; i < fps; i++) {
            game_update(g, &in, dt); if (act_of(g)) { if (act_of(g) != (back ? CLIP_STEP_BACK : CLIP_ROLL)) bad++; len = gap(game_player(g, 0, 0), a); n++; safe += game_safe(g) ? dt : 0; } else if (n) break; else a = game_player(g, 0, 0);
            const DynMesh *m; const int nm = game_meshes(g, &m); if (act_of(g)) for (int k = 0; k < nm; k++) if (m[k].tex == 0 || m[k].tex == 1) for (int j = 0; j < m[k].nverts; j++) { const DynVert *v = &m[k].verts[j]; sink = fminf(sink, v->y - level_ground(&L, v->x, v->z, v->y, 0.42f)); }
        }
        const Vec3 b = game_player(g, 0, 0); const float cy = cosf(yaw0), sy = sinf(yaw0), dx = -cy * in.lx + sy * in.ly, dz = sy * in.lx + cy * in.ly; if (!back) off = fmaxf(off, 1 - ((b.x - a.x) * dx + (b.z - a.z) * dz) / (gap(a, b) + 1e-6f));
        if (!n) { bad++; continue; }
        lo[back] = fminf(lo[back], len); hi[back] = fmaxf(hi[back], len); if (!back) { tmin = fminf(tmin, n * dt); tmax = fmaxf(tmax, n * dt); safe0 = fminf(safe0, safe); safe1 = fmaxf(safe1, safe); } else if (safe > 0) bad++;
    }
    check("a tap rolls, or steps back standing", bad == 0, "%.0f wrong", bad, 0); check("a roll is as long at any frame rate", lo[0] > ROLL_DIST - 0.1f && hi[0] < ROLL_DIST + 0.1f, "%.2f .. %.2f m", lo[0], hi[0]); check("  so is a step back", lo[1] > BACK_DIST - 0.1f && hi[1] < BACK_DIST + 0.1f, "%.2f .. %.2f m", lo[1], hi[1]);
    check("  goes where the stick points", off < 0.02f, "off by %.3f", off, 0); check("  takes its time", tmin > ROLL_TIME - 0.045f && tmax < ROLL_TIME + 0.045f, "%.2f .. %.2f s", tmin, tmax); check("  safe for its first half", safe0 > ROLL_SAFE - 0.045f && safe1 < ROLL_SAFE + 0.045f, "%.2f .. %.2f s", safe0, safe1);
    check("rolling body stays above ground", sink > -0.06f, "lowest %.1f cm", sink * 100, 0);
    // from anywhere to anywhere: never into something, over an edge or into deep water
    static const float R[5][5] = { { 0.9f, -110.0f, 7.1f, -106.7f, 2.4f }, { 0.6f, -104.6f, 6.0f, -103.8f, 2.4f }, { -12.6f, -97.0f, -11.4f, -66.0f, 0.8f }, { -20, -118, 14, -96, -1 }, { -30, -98, 30, -92, -1 } }; int n = 0, in_ = 0, fell = 0, wet = 0, jet = 0; srand(11);
    for (int i = 0; i < 3000; i++) {
        const float *q = R[i % 5]; Vec3 p = v3(q[0] + rnd() * (q[2] - q[0]), 0, q[1] + rnd() * (q[3] - q[1])); p.y = q[4] < 0 ? level_height(&L, p.x, p.z) + 0.1f : q[4]; Vec3 c = p; c.y = level_ground(&L, p.x, p.z, p.y, 0.42f); const Vec3 c0 = c; level_collide(&L, &c, 0.3f, 1.8f); if (gap(c, c0) > 1e-3f || inside(v3(c.x, c.y + 1, c.z), 0.3f) || c.y < L.h->min_ground) continue;
        Game *g = start(); game_place(g, c, rnd() * 6.283f); const float a = rnd() * 6.283f; const Input go = { sinf(a), cosf(a) }; const int fps = i & 1 ? 30 : 60; press_for(g, go, 0.1f, fps); const int on_jetty = i % 5 == 2; n++; float y = game_player(g, 0, 0).y;
        for (int k = 0; k < 0.8f * fps && act_of(g); k++) { game_update(g, &none, 1.0f / fps); const Vec3 e = game_player(g, 0, 0); if (inside(v3(e.x, e.y + 1, e.z), 0)) in_++; if (y - e.y > 0.31f) fell++; if (e.y < L.h->min_ground - 0.05f) wet++; if (on_jetty && y > 0.74f && fabsf(e.x + 12) > 1.28f && e.z > -91.0f) jet++; y = e.y; }
    }
    check("no roll ends in a wall", in_ == 0 && n > 1500, "%.0f frames inside, %.0f rolls", in_, n); check("  nor drops in one frame", fell == 0, "%.0f", fell, 0); check("  nor off the jetty into the water", jet + wet == 0, "%.0f", jet + wet, 0);
    // tap, hold, queue
    Game *g = start(); const Input fwd = { 0, 1 }; game_place(g, v3(4, 1, -98), 1.4f); press_for(g, fwd, 0.4f, 60); int ok = !act_of(g); game_update(g, &fwd, 1 / 60.0f); ok &= !act_of(g); check("holding Circle runs, does not dodge", ok, "", 0, 0);
    steps(g, none, 1, 60); game_rest(g); press_for(g, fwd, 0.1f, 60); steps(g, fwd, 0.45f, 60); ok = act_of(g) == CLIP_ROLL; press_for(g, fwd, 0.05f, 60); steps(g, fwd, 0.3f, 60); ok &= act_of(g) == CLIP_ROLL && fabsf(stam(g, &tired) - 50) < 0.5f; steps(g, fwd, 1, 60); ok &= !act_of(g); check("a tap near the end queues one more", ok, "stamina %.0f", stam(g, &tired), 0);
    // stamina
    game_place(g, v3(-4, 1, -98), 1.4f); const Input run = { 0, 1, 0, 0, 1 }; float t = 0, low = 100; while (t < 14 && !(stam(g, &tired), tired)) { game_update(g, &run, 1 / 60.0f); t += 1 / 60.0f; if (game_player(g, 0, 0).x > 25) { struct GameView *v = (struct GameView *)g; v->pos.x -= 28; v->pos.z = -98; } }
    check("running empties it in ten seconds", t > 9.7f && t < 10.8f, "%.1f s", t, 0); float sp; steps(g, run, 0.8f, 60); game_player(g, 0, &sp); ok = sp < 2.0f && tired; press_for(g, fwd, 0.1f, 60); ok &= !act_of(g); check("out of breath: no running, no dodging", ok, "%.1f m/s", sp, 0);
    game_place(g, v3(9, 1, -98), 1.4f); for (int i = 0; i < 40; i++) { press_for(g, i & 1 ? (Input){ 0, -1 } : fwd, 0.05f, 60); for (int k = 0; k < 40; k++) { game_update(g, &fwd, 1 / 60.0f); low = fminf(low, stam(g, &tired)); } } check("stamina never below zero", low >= 0 && low < 10, "lowest %.1f", low, 0);
    float rest = 0; game_place(g, v3(9, 1, -98), 1.4f); for (int i = 0; i < 4; i++) { press_for(g, i & 1 ? (Input){ 0, -1 } : fwd, 0.05f, 60); steps(g, none, 0.62f, 60); } while (act_of(g)) game_update(g, &none, 1 / 60.0f); const float s0 = stam(g, &tired); while (rest < 9 && stam(g, &tired) < 99.99f) { game_update(g, &none, 1 / 60.0f); rest += 1 / 60.0f; }
    check("then it fills again", s0 < 1 && fabsf(rest - (STAM_PAUSE + STAM_MAX / STAM_REFILL)) < 0.15f, "from %.0f in %.2f s", s0, rest);
}

// The jetty: over dry land one can drop off its sides, however one moves; over water not; and nobody walks through it from below.
static void drops(void)
{
    static const Input none; int n = 0, stuck = 0, under = 0, in_ = 0, over = 0, wet = 0, slow = 0; float hop = 0, dip = 0; srand(5);
    for (int i = 0; i < 1200; i++) {
        const int fps = i & 1 ? 30 : 60, side = i & 2 ? 1 : -1, how = i / 4 % 4, dry = i / 16 % 3 != 0; const float dt = 1.0f / fps, z = dry ? -96.5f + rnd() * 4.3f : -90.3f + rnd() * 22, slant = (rnd() - 0.5f) * (dry ? 0.6f : 2.4f);
        Game *g = start(); game_place(g, v3(-12, 0.8f, z), side * 1.5708f); const float yaw = game_camera(g)->yaw, dx = side * cosf(slant), dz = sinf(slant), sy = sinf(yaw), cy = cosf(yaw);
        Input go = { -cy * dx + sy * dz, sy * dx + cy * dz }; if (how == 0) { go.lx *= 0.4f; go.ly *= 0.4f; } go.run = how == 2; if (how == 3) press_for(g, go, 0.1f, fps);       // creep, walk, run, roll
        Vec3 p = game_player(g, 0, 0); int off = 0; float t = 0; n++;
        for (; t < 5; t += dt) {
            const Vec3 q = p, s0 = seen_pos(g); if (off > (i / 4 & 3) * 2) go = none;              // let go of the stick at the edge, or a little later
            game_rest(g); game_update(g, &go, dt); p = game_player(g, 0, 0); const float sp = ((struct GameView *)g)->speed; hop = fmaxf(hop, gap(p, q) - (sp + 2.05f) * dt); dip = fmaxf(dip, s0.y - seen_pos(g).y - 5.0f * dt); if (!off && fabsf(p.x + 12) > 1.28f) { off = 1; over += p.z > -91.0f; }
            const float gy = level_ground(&L, p.x, p.z, p.y, 0.42f); if (fabsf(p.x + 12) < 1.15f && p.y < 0.6f) under++; if (inside(v3(p.x, p.y + 1, p.z), 0)) in_++; if (p.y < gy - 0.01f) in_++;
            if (off && ++off > 1.2f * fps) break;
        }
        if (dry) { if (!off) stuck += fabsf(fmodf(p.z + 97 + 1.5f, 3) - 1.5f) > 0.45f;       // a post may stop him
            else if (fabsf(p.y - level_ground(&L, p.x, p.z, p.y, 0.42f)) > 0.01f) slow++; } if (p.y < L.h->min_ground - 0.01f) wet++;
    }
    check("one can drop off the jetty onto land", stuck + slow == 0, "%.0f of %.0f did not", stuck + slow, n); check("  but not into the water", over + wet == 0, "%.0f", over + wet, 0); check("  never ends up in something", in_ == 0, "%.0f frames", in_, 0);
    check("  sinks and slides smoothly", hop < 0.01f && dip < 0.06f, "%.1f cm sideways, %.1f cm down too much in a frame", hop * 100, dip * 100);
    int up = 0, no = 0; for (int i = 0; i < 400; i++) {      // from the ground: up where it is low, stopped where it is high
        const int side = i & 1 ? 1 : -1; const float z = -96.5f + rnd() * 5.2f; Game *g = start(); game_place(g, v3(-12 + side * 2.6f, level_height(&L, -12 + side * 2.6f, z) + 0.05f, z), -side * 1.5708f); const Input go = { 0, 1, 0, 0, i & 2 };
        const float gy = level_height(&L, -12 + side * 1.5f, z); int on = 0; for (int k = 0; k < 90; k++) { game_rest(g); game_update(g, &go, 1 / 60.0f); const Vec3 p = game_player(g, 0, 0); on |= fabsf(p.x + 12) < 1.0f && p.y > 0.7f; if (fabsf(p.x + 12) < 1.15f && p.y < 0.6f) under++; }
        if (gy > 0.42f && !on && fabsf(fmodf(z + 97 + 1.5f, 3) - 1.5f) > 0.5f) up++; if (gy < 0.30f && on) no++;
    }
    check("one steps up on it where it is low", up == 0, "%.0f did not", up, 0); check("  and is stopped where it is high", no + under == 0, "%.0f, %.0f frames under the deck", no, under);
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
// Swings: the same blow at any frame rate, once each, not through walls; how they follow each other; where they carry the player.
static const Input NONE, QUICK = { .quick = 1 }, HEAVY = { .heavy = 1 };
static Prop *dummy_at(int i) { const Prop *p; level_props(&L, &p); return (Prop *)p + i; }
// Swing k (0..2 quick, 3 heavy) from here at the first dummy. Returns the number of blows, and the first one's place and the time in the swing.
static int behind;                                           // blows that something solid was in the way of
static int blows(Vec3 p, float yaw, int k, int fps, Hit *first, float *when)
{
    Game *g = start(); game_place(g, p, yaw); int n = 0; const Hit *h; const float dt = 1.0f / fps; steps(g, NONE, 0.2f, fps); game_update(g, k == 3 ? &HEAVY : &QUICK, dt);
    const int want = k == 3 ? CLIP_HEAVY : CLIP_QUICK1 + k; float t = 0;
    for (int i = 0; i < 4 * fps; i++) {
        const Input in = act_of(g) >= CLIP_QUICK1 && act_of(g) < want ? QUICK : NONE; game_update(g, &in, dt); const int m = game_hits(g, &h); if (act_of(g) == want) { t = ((struct GameView *)g)->chr.mv.clip_t * SWING[k].time; if (m && !n) { *first = h[0]; *when = t; }
            if (m) { const Vec3 e = v3add(game_player(g, 0, 0), v3(0, 1.3f, 0)), w = v3sub(h[0].at, e); const float l = sqrtf(v3dot(w, w)); behind += level_raycast(&L, e, v3scale(w, 1 / l), l, 0) < l - 0.06f; } n += m; } else if (t > 0) break;
    }
    return n;
}
static void swings(void)
{
    static const int FPS[6] = { 480, 120, 60, 40, 30, 20 }; const Prop d = *dummy_at(0), d1 = *dummy_at(1); const float gy = level_ground(&L, d.x, d.z, d.y, 0.42f); int bad = 0, twice = 0; Hit h = { { 0 } }; float when = 0;
    for (int k = 0; k < 4; k++) {
        float reach[6], t0 = 9, t1 = 0, y0 = 9, y1 = 0;                  // the longest reach, straight ahead and a little to the side; when and where a blow lands from a middling distance
        for (int f = 0; f < 6; f++) {
            reach[f] = 0; for (int i = 0; i < 90; i++) { const float r = 0.70f + 0.03f * i; const int n = blows(v3(d.x, gy + 0.1f, d.z + r), PI_F, k, FPS[f], &h, &when); if (n) reach[f] = r; twice += n > 1; if (!n && r < 1.3f) bad++; if (n && i == 14) { t0 = fminf(t0, when); t1 = fmaxf(t1, when); y0 = fminf(y0, h.at.y - gy); y1 = fmaxf(y1, h.at.y - gy); } }
        }
        float lo = 9, hi = 0; for (int f = 0; f < 6; f++) { lo = fminf(lo, reach[f]); hi = fmaxf(hi, reach[f]); }
        static const char *const N[4] = { "quick 1", "quick 2", "quick 3", "heavy" }; char s[64]; snprintf(s, 64, "%s reaches as far at any rate", N[k]); check(s, hi - lo < 0.07f && lo > 1.5f, "%.2f .. %.2f m, 20 to 480 frames a second", lo, hi);
        check("  and strikes the same place", y1 - y0 < 0.12f, "%.2f .. %.2f m up", y0, y1); check("  at the same time", t1 - t0 < 0.055f && t0 >= SWING[k].hit0 * SWING[k].time, "%.3f .. %.3f s into it", t0, t1);
    }
    check("near enough, a swing always hits", bad == 0, "%.0f missed", bad, 0); check("  and never twice", twice == 0, "%.0f", twice, 0);
    // a dummy on the other side of a wall
    srand(5); int tries = 0, thru = 0, open = 0; const Hit *hp;
    for (int i = 0; i < 60000 && tries < 500; i++) {
        const int in = i & 1; Vec3 p = in ? v3(0.9f + rnd() * 6.2f, 2.4f, -110 + rnd() * 3.3f) : v3(-1 + rnd() * 10, 2.4f, -112 + rnd() * 9); p.y = level_ground(&L, p.x, p.z, p.y, 0.42f); const Vec3 p0 = p; level_collide(&L, &p, 0.3f, 1.8f); if (gap(p, p0) > 1e-3f || inside(v3(p.x, p.y + 1, p.z), 0.3f)) continue;
        const float a = rnd() * 6.283f, r = 0.7f + rnd() * 0.9f; const Vec3 q = v3(p.x + r * sinf(a), p.y, p.z + r * cosf(a)); if (inside(v3(q.x, q.y + 1, q.z), 0.1f) || fabsf(level_ground(&L, q.x, q.z, p.y, 0.42f) - p.y) > 0.4f) continue;
        int hid = 1; const Vec3 e = v3(p.x, p.y + 1.3f, p.z); for (int y = 0; y < 5; y++) for (int s = -1; s < 2; s++) { const Vec3 w = v3sub(v3(q.x + s * 0.25f * cosf(a), q.y + 0.2f + 0.35f * y, q.z - s * 0.25f * sinf(a)), e); const float l = sqrtf(v3dot(w, w)); if (level_raycast(&L, e, v3scale(w, 1 / l), l, 0) > l - 0.02f) hid = 0; }
        if (!hid && open > 200) continue;
        *dummy_at(0) = (Prop){ q.x, q.y + 0.1f, q.z, 0, PROP_DUMMY }; *dummy_at(1) = (Prop){ 300, 0, 300, 0, PROP_DUMMY }; float tt; Hit hh; const int n = blows(p, a, (i >> 1) % 4, i & 4 ? 30 : 60, &hh, &tt); if (hid) { tries++; thru += n > 0; } else       // thru: hidden when the swing began; he may have stepped into a doorway since
         open += n > 0;
    }
    *dummy_at(0) = d; *dummy_at(1) = d1; check("no blow goes through a wall", behind == 0 && thru < 12 && tries > 100 && open > 100, "%.0f, and %.0f stepped round a corner", behind, thru);
    // one after another
    int seq[16], ns = 0, tired, ok = 1; float t = 0, at[16]; Game *g = start(); game_place(g, v3(9, 1, -98), 1.4f); steps(g, NONE, 0.2f, 60); { int was = 0; for (int i = 0; i < 60 * 3.2f; i++, t += 1 / 60.0f) { game_update(g, i % 7 == 0 && i < 90 ? &QUICK : &NONE, 1 / 60.0f); const int a = act_of(g); if (a != was && ns < 16) { at[ns] = t; seq[ns++] = a; } was = a; } }
    ok = ns >= 4 && seq[0] == CLIP_QUICK1 && seq[1] == CLIP_QUICK2 && seq[2] == CLIP_QUICK3 && seq[3] == 0; check("pressing R1 on and on chains three", ok, "second after %.2f s, third after %.2f s", ns > 1 ? at[1] - at[0] : 0, ns > 2 ? at[2] - at[1] : 0);
    game_rest(g); game_update(g, &QUICK, 1 / 60.0f); const float s1 = stam(g, &tired); steps(g, NONE, 1, 60); ok = !act_of(g); game_rest(g); game_update(g, &HEAVY, 1 / 60.0f); const float s2 = stam(g, &tired); check("a swing costs its stamina", ok && fabsf(s1 - 80) < 0.1f && fabsf(s2 - 65) < 0.1f, "%.0f and %.0f left", s1, s2); steps(g, NONE, 2, 60);
    { const Input go = { 0, 1, 0, 0, 1 }, off = { 0, 1 }; int cut = 0, rolled = 0; float len = 0; game_rest(g); game_update(g, &HEAVY, 1 / 60.0f);       // running and rolling do not call it off; a roll pressed near the end follows
      for (int i = 0; i < 120; i++) { const float e = i / 60.0f; game_update(g, e > 0.3f && e < 0.4f ? &go : e > 1.12f && e < 1.2f ? &go : &off, 1 / 60.0f); const int a = act_of(g); if (a == CLIP_HEAVY) len = e; if (a == CLIP_ROLL) { rolled = 1; if (e < 1.25f) cut = 1; } }
      check("a swing cannot be called off", !cut && len > 1.24f, "%.2f s", len, 0); check("  a roll pressed near its end follows", rolled, "", 0, 0); }
    steps(g, NONE, 1, 60); for (int i = 0; i < 8 && !(stam(g, &tired), tired); i++) { game_update(g, &HEAVY, 1 / 60.0f); while (act_of(g)) game_update(g, &NONE, 1 / 60.0f); } game_update(g, &QUICK, 1 / 60.0f); check("out of breath: no swinging", tired && !act_of(g), "", 0, 0);
    // a blow holds everything for a moment, and the dummy rocks and comes to rest; the same at any frame rate
    float top[2] = { 0 }, still[2] = { 0 }, last[2] = { 0 }; for (int f = 0; f < 2; f++) { const int fps = f ? 60 : 30; g = start(); game_place(g, v3(d.x, gy + 0.1f, d.z + 1.1f), PI_F); steps(g, NONE, 0.2f, fps); game_update(g, &HEAVY, 1.0f / fps); float c0 = -1; for (int i = 0; i < 5 * fps; i++) { game_update(g, &NONE, 1.0f / fps); const float ct = ((struct GameView *)g)->chr.mv.clip_t, dc = ct - c0; if (act_of(g) && ct < 0.999f && dc < 0.99f / fps / 1.3f) still[f] += 1.0f / fps - dc * 1.3f; c0 = ct; const Vec3 q = dummy_lean(0); const float e = hypotf(q.x, q.z); top[f] = fmaxf(top[f], e); if (e > 0.01f) last[f] = i / (float)fps; } }
    check("a blow stands still for a moment", fabsf(still[0] - SWING[3].stop) < 0.02f && fabsf(still[1] - SWING[3].stop) < 0.02f, "%.3f and %.3f s", still[0], still[1]); check("the dummy rocks", top[0] > 0.08f && fabsf(top[0] - top[1]) < 0.02f, "its top moves %.2f and %.2f m", top[0], top[1]); check("  and comes to rest", last[0] < 3.5f && fabsf(last[0] - last[1]) < 0.15f, "after %.1f and %.1f s", last[0], last[1]);
    // anywhere, out of every pace: not into walls, not over the jetty's edge, no jerks, blade and boots out of the ground
    static const float R[4][5] = { { 0.9f, -110.0f, 7.1f, -106.7f, 2.4f }, { 0.6f, -104.6f, 6.0f, -103.8f, 2.4f }, { -12.6f, -97.0f, -11.4f, -66.0f, 0.8f }, { -20, -118, 14, -96, -1 } }; int n = 0, in_ = 0, wet = 0; float knee[2] = { 0 }, slip = 0, tip = 9, hips = 0, sole = 0; srand(12); (void)hp;
    for (int i = 0; i < 1600; i++) {
        const float *q = R[i % 4]; Vec3 p = v3(q[0] + rnd() * (q[2] - q[0]), 0, q[1] + rnd() * (q[3] - q[1])); p.y = q[4] < 0 ? level_height(&L, p.x, p.z) + 0.1f : q[4]; Vec3 c = p; c.y = level_ground(&L, p.x, p.z, p.y, 0.42f); const Vec3 c0 = c; level_collide(&L, &c, 0.3f, 1.8f); if (gap(c, c0) > 1e-3f || inside(v3(c.x, c.y + 1, c.z), 0.3f) || c.y < L.h->min_ground) continue;
        const int f = i >> 2 & 1, fps = f ? 60 : 30, pace = i >> 3 & 3; g = start(); game_place(g, c, rnd() * 6.283f); const float a = rnd() * 6.283f; Input go = { sinf(a), cosf(a) }; go.run = pace == 2; if (pace == 1 || pace == 2) steps(g, go, 0.5f, fps); if (pace == 3) { press_for(g, go, 0.1f, fps); steps(g, NONE, 0.4f, fps); }
        go.run = 0; Chr *C = &((struct GameView *)g)->chr; Vec3 k0[2] = { { 0 } }, l0[2] = { { 0 } }; int pl[2] = { 0, 0 }, air = 0; float yaw0 = 0; const int heavy = i >> 5 & 1; n++; game_update(g, heavy ? &HEAVY : &QUICK, 1.0f / fps); int first = 1;
        for (int j = 0; j < 3.2f * fps; j++) {
            const Input in = { go.lx * (j < 8), go.ly * (j < 8), .quick = !heavy && j == fps / 3 }; game_update(g, &in, 1.0f / fps); const Vec3 e = game_player(g, 0, 0); if (inside(v3(e.x, e.y + 1, e.z), 0)) in_++; if (i % 4 == 2 && c.y > 0.74f && e.y < 0.6f && e.z > -91) wet++;
            float yaw; game_player(g, &yaw, 0); const Vec3 pp = seen_pos(g); if (act_of(g) >= CLIP_QUICK1) { Vec3 x, y; sword_line(C, &x, &y); if (q[4] < 0 || q[4] > 2) tip = fminf(tip, y.y - level_ground(&L, y.x, y.z, e.y, 0.42f) + (fabsf(level_ground(&L, y.x, y.z, e.y, 0.42f) - e.y) > 0.25f)); }
            for (int s = 0; s < 2; s++) { const int b = s ? B_SHINR : B_SHINL; Vec3 w = v3sub(C->wp[b], pp); const float cy = cosf(yaw), sy = sinf(yaw); w = v3(w.x * cy - w.z * sy, w.y, w.x * sy + w.z * cy); const Vec3 kd = v3sub(w, k0[s]); if (!first && !air && fabsf(yaw - yaw0) < 0.3f) knee[f] = fmaxf(knee[f], sqrtf(v3dot(kd, kd))); k0[s] = w;
                const Foot *F = &C->foot[s]; const Vec3 ball = v3add(C->wp[s ? B_TOER : B_TOEL], v3(0, 0, 0)); if (C->ik > 0.99f && F->planted == 2 && pl[s] == 2 && act_of(g) >= CLIP_QUICK1) slip = fmaxf(slip, gap(ball, l0[s])); pl[s] = F->planted; l0[s] = ball; sole = fminf(sole, C->wp[s ? B_TOER : B_TOEL].y - 0.028f - level_ground(&L, ball.x, ball.z, e.y, 0.42f)); }
            yaw0 = yaw; first = 0; air = ((struct GameView *)g)->vy != 0 ? fps / 4 : air > 0 ? air - 1 : 0; hips = fmaxf(hips, C->drop);
        }
    }
    check("no swing ends in a wall", in_ == 0 && n > 900, "%.0f frames inside, %.0f swings", in_, n); check("  nor off the jetty into the water", wet == 0, "%.0f", wet, 0);
    check("knees do not jerk in a swing, 60 fps", knee[1] < 0.15f, "worst %.1f cm in one frame", knee[1] * 100, 0); check("  30 fps", knee[0] < 0.21f, "worst %.1f cm", knee[0] * 100, 0); check("a planted foot stays where it is", slip < 0.05f, "worst %.1f cm in one frame", slip * 100, 0); check("the point stays above the ground", tip > -0.05f, "lowest %.2f m", tip, 0); printf("info  toes at the lowest %.1f cm\n", sole * 100);
}

// ------------------------------------------------------------------ being struck, and dying
static float hp(Game *g) { float s; return 100 * game_health(g, &s); }
static float facing(Game *g) { float y; game_player(g, &y, 0); return y; }
static Vec3 heading(float a) { return v3(sinf(a), 0, cosf(a)); }
static int anywhere(int i, Vec3 *c)                          // a free place: room, porch, jetty, meadow in turn; 0 = not this time
{
    static const float R[4][5] = { { 0.9f, -110.0f, 7.1f, -106.7f, 2.4f }, { 0.6f, -104.6f, 6.0f, -103.8f, 2.4f }, { -12.6f, -97.0f, -11.4f, -66.0f, 0.8f }, { -20, -118, 14, -96, -1 } }; const float *q = R[i % 4];
    Vec3 p = v3(q[0] + rnd() * (q[2] - q[0]), 0, q[1] + rnd() * (q[3] - q[1])); p.y = q[4] < 0 ? level_height(&L, p.x, p.z) + 0.1f : q[4]; *c = p; c->y = level_ground(&L, p.x, p.z, p.y, 0.42f); const Vec3 c0 = *c; level_collide(&L, c, 0.3f, 1.8f);
    return gap(*c, c0) < 1e-3f && !inside(v3(c->x, c->y + 1, c->z), 0.3f) && c->y >= L.h->min_ground;
}
static void hurts(void)
{
    static const int FPS[5] = { 20, 30, 60, 144, 240 }; const Vec3 open = v3(4, 1, -98); Game *g = start(); int ok, t_; float lo = 9, hi = 0, t0 = 9, t1 = 0, h0 = 9, h1 = 0, off = 0;
    for (int f = 0; f < 5; f++) for (int k = 0; k < 4; k++) {   // from the front and behind, light and heavy
        const int fps = FPS[f]; game_place(g, open, 1.4f); steps(g, NONE, 0.5f, fps); const Vec3 p = game_player(g, 0, 0), way = heading(1.4f + (k & 1 ? 0.5f : 0.5f + 3.1416f)); game_hurt(g, way, k < 2 ? 25 : 45);
        float t = 0; do { game_update(g, &NONE, 1.0f / fps); t += 1.0f / fps; } while ((act_of(g) || t < HURT_STOP + 0.05f) && t < 3); const Vec3 d = v3sub(game_player(g, 0, 0), p); const float m = d.x * way.x + d.z * way.z, side = fabsf(d.x * way.z - d.z * way.x);
        lo = fminf(lo, m); hi = fmaxf(hi, m); off = fmaxf(off, side); if (k < 2) { t0 = fminf(t0, t); t1 = fmaxf(t1, t); } else { h0 = fminf(h0, t); h1 = fmaxf(h1, t); }
    }
    check("a blow pushes as far at any frame rate", hi - lo < 0.06f && lo > 0.3f, "%.2f .. %.2f m", lo, hi); check("  the way it goes", off < 0.12f, "%.2f m aside", off, 0);
    check("  light ones hold him this long", t0 > FLINCH[0].time - 0.01f && t1 < FLINCH[0].time + HURT_STOP + 0.06f, "%.2f .. %.2f s", t0, t1); check("  heavy ones longer", h0 > t1 && h1 < FLINCH[0].time * HURT_LONGER + HURT_STOP + 0.06f, "%.2f .. %.2f s", h0, h1);

    game_place(g, open, 1.4f); steps(g, NONE, 0.5f, 60); float show; game_health(g, &show); ok = show < 0.01f; game_hurt(g, v3(1, 0, 0), 25); ok &= fabsf(hp(g) - 75) < 0.01f; steps(g, NONE, 3, 60); game_health(g, &show); ok &= show > 0.99f && fabsf(hp(g) - 75) < 0.01f; check("health goes down and stays down", ok, "%.0f left", hp(g), 0);
    game_update(g, &QUICK, 1 / 60.0f); steps(g, NONE, 0.2f, 60); ok = act_of(g) == CLIP_QUICK1; game_hurt(g, v3(1, 0, 0), 25); steps(g, NONE, 0.1f, 60); ok &= act_of(g) >= CLIP_FLINCH_F; steps(g, NONE, 1, 60); ok &= !act_of(g); check("a blow breaks off his swing", ok, "", 0, 0);
    int safe = 0, open_ = 0, wrong = 0; for (int i = 0; i < 40; i++) {       // all through a roll
        const Input fwd = { 0, 1 }; game_place(g, open, 1.4f); press_for(g, fwd, 0.1f, 60); steps(g, fwd, i / 60.0f, 60); const int roll = act_of(g) == CLIP_ROLL, s = game_safe(g), hit = game_hurt(g, v3(1, 0, 0), 25); safe += s; open_ += roll && !s; wrong += hit == s || (hp(g) < 99) == s;
    }
    check("the first half of a roll is safe, the rest not", !wrong && safe > 15 && open_ > 12, "%.0f frames safe, %.0f not", safe, open_);

    float yaw; const Vec3 home = level_spawn(&L, &yaw); float worst = 0, tb = 9, te = 0; ok = 1; for (int f = 0; f < 5; f++) {       // the last blow
        const int fps = FPS[f]; game_place(g, open, 1.4f); for (int i = 0; i < 4; i++) { ok &= game_hurt(g, v3(-1, 0, 0.2f), 25); ok &= hp(g) == 75 - 25 * i; steps(g, NONE, i < 3 ? 0.8f : HURT_STOP + 0.06f, fps); }
        ok &= act_of(g) == CLIP_DEATH && !game_hurt(g, v3(1, 0, 0), 25); const Input all = { 1, 1, 0, 0, 1, 1, 1, 0 }; float t = 0, dark = 0; Vec3 p = game_player(g, 0, 0); const Vec3 p0 = p; Vec3 t3;
        for (;;) { dark = game_fade(g); game_update(g, &all, 1.0f / fps); t += 1.0f / fps; const Vec3 q = game_player(g, 0, 0); if (gap(p, q) > 1 || t > 9) break; p = q; ok &= act_of(g) == CLIP_DEATH && !game_target(g, &t3); }
        ok &= gap(p, p0) < 0.5f && dark > 0.999f && game_fade(g) > 0.9f && gap(game_player(g, 0, 0), home) < 0.4f && hp(g) == 100 && stam(g, &t_) > 90; worst = fmaxf(worst, 1 - dark); tb = fminf(tb, t); te = fmaxf(te, t);
        steps(g, NONE, FADE_IN + 0.1f, fps); ok &= game_fade(g) == 0 && !act_of(g); steps(g, (Input){ 0, 1 }, 1, fps); ok &= gap(game_player(g, 0, 0), home) > 0.8f;
    }
    check("the fourth blow kills, nothing helps then", ok, "", 0, 0); check("  and he stands on the jetty again", te - tb < 0.15f, "after %.2f .. %.2f s, in the dark", tb, te);

    // anywhere, out of every pace: pushed into no wall, off no edge, no jerks; and there is room to fall
    int n = 0, in_ = 0, wet = 0, dead = 0, wall = 0; float knee[2] = { 0 }, slip = 0, deep = 0, high = 0; srand(21);
    for (int i = 0; i < 1600; i++) {
        Vec3 c; if (!anywhere(i, &c)) continue;
        const int f = i >> 2 & 1, fps = f ? 60 : 30, pace = i >> 3 & 3, kill = i >> 5 & 1; game_place(g, c, rnd() * 6.283f); const float a = rnd() * 6.283f; Input go = { sinf(a), cosf(a) }; go.run = pace == 2; if (pace == 1 || pace == 2) steps(g, go, 0.5f, fps); if (pace == 3) { game_update(g, &QUICK, 1.0f / fps); steps(g, NONE, 0.3f, fps); }
        go.run = 0; steps(g, NONE, 0.04f, fps); Chr *C = &((struct GameView *)g)->chr; n++; dead += kill; game_hurt(g, heading(rnd() * 6.283f), kill ? 100 : i >> 6 & 1 ? 45 : 25); Vec3 k0[2] = { { 0 } }, l0[2] = { { 0 } }; int pl[2] = { 0, 0 }, air = 0, first = 1; float yaw0 = 0;
        for (int j = 0; j < (kill ? 1.8f : 1.2f) * fps; j++) {
            game_update(g, &NONE, 1.0f / fps); const Vec3 e = game_player(g, 0, 0), pp = seen_pos(g); if (inside(v3(e.x, e.y + 1, e.z), 0)) in_++; if (i % 4 == 2 && c.y > 0.74f && e.y < 0.6f && e.z > -91) wet++;
            const float y = facing(g); if (((struct GameView *)g)->vy != 0) air = fps / 4; else if (air) air--;
            if (!kill) for (int s = 0; s < 2; s++) { const int b = s ? B_SHINR : B_SHINL; Vec3 w = v3sub(C->wp[b], pp); w = v3(w.x * cosf(y) - w.z * sinf(y), w.y, w.x * sinf(y) + w.z * cosf(y)); const Vec3 kd = v3sub(w, k0[s]); if (!first && !air && fabsf(y - yaw0) < 0.3f) knee[f] = fmaxf(knee[f], sqrtf(v3dot(kd, kd))); k0[s] = w;
                const Foot *F = &C->foot[s]; const Vec3 ball = C->wp[s ? B_TOER : B_TOEL]; if (C->ik > 0.99f && F->planted == 2 && pl[s] == 2 && act_of(g)) slip = fmaxf(slip, gap(ball, l0[s])); pl[s] = F->planted; l0[s] = ball; }
            yaw0 = y; first = 0;
        }
        if (kill) { static const u8 P[6] = { B_HEAD, B_SPINE2, B_PELVIS, B_SHINL, B_FOOTL, B_FOOTR }; const Vec3 e = game_player(g, 0, 0); int bad = 0; float mid = 0; for (int k = 0; k < 6; k++) { const Vec3 w = C->wp[P[k]]; const float gr = level_ground(&L, w.x, w.z, e.y, 0.42f); mid = k < 3 ? fmaxf(mid, w.y - gr) : mid; deep = fminf(deep, w.y - gr); bad |= inside(v3(w.x, fmaxf(w.y, gr + 0.15f), w.z), 0) != 0; } high = fmaxf(high, mid); wall += bad; if (getenv("CASES") && (bad || mid > 0.4f)) printf("case %d at %.2f %.2f %.2f yaw %.2f solid %d mid %.2f head %.2f %.2f %.2f hips %.2f %.2f %.2f feet %.2f %.2f\n", i, e.x, e.y, e.z, facing(g), bad, mid, C->wp[B_HEAD].x, C->wp[B_HEAD].y, C->wp[B_HEAD].z, C->wp[B_PELVIS].x, C->wp[B_PELVIS].y, C->wp[B_PELVIS].z, C->wp[B_FOOTL].x, C->wp[B_FOOTL].z); }
    }
    check("no blow pushes him into a wall", in_ == 0 && n > 900, "%.0f frames inside, %.0f blows", in_, n); check("  nor off the jetty into the water", wet == 0, "%.0f", wet, 0); check("knees do not jerk, 60 fps", knee[1] < 0.15f, "worst %.1f cm in one frame", knee[1] * 100, 0); check("  30 fps", knee[0] < 0.21f, "worst %.1f cm", knee[0] * 100, 0);
    check("a planted foot stays where it is", slip < 0.05f, "worst %.1f cm in one frame", slip * 100, 0); check("there is room to fall", wall < dead * 0.03f, "%.0f of %.0f touch a wall or post with a boot or the head", wall, dead); printf("info  lying: %.0f cm at the lowest, chest or hips up to %.0f cm up\n", deep * 100, high * 100);
}
int main(int c, char **v)
{
    FILE *f = c > 1 ? fopen(v[1], "rb") : 0; if (!f) { puts("no level.bin"); return 2; }
    fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); void *b; if (posix_memalign(&b, 128, n + 128) || fread(b, 1, n, f) != (size_t)n || !level_init(&L, b)) { puts("cannot use level.bin"); return 2; }
    fclose(f);
    if (c > 2 && !strcmp(v[2], "hurts")) { hurts(); printf(fails ? "%d CHECKS FAILED\n" : "ALL CHECKS PASSED\n", fails); return fails != 0; }
    if (c > 2 && !strcmp(v[2], "swings")) { swings(); printf(fails ? "%d CHECKS FAILED\n" : "ALL CHECKS PASSED\n", fails); return fails != 0; }
    if (c > 2) { verbose = c > 3 ? atoi(v[3]) : 1; Walk w = walk(start(), &L, atoi(v[2]), 300, inside, pick, trunk); printf("%d jumps, worst %.2f, hidden %.1f%%, off %d, behind %d of %d\n", w.pops, w.jump, w.hid * 100, w.off, w.occl, w.frames); return 0; }
    static const int SEEDS[8] = { 5, 1, 2, 3, 77, 1234, 4242, 9001 }; walks(start, &L, SEEDS, 8, inside, pick, trunk, "in a trunk");
    knees(); locks(); dodges(); drops();
    printf("      goals chosen from: room %d, door %d, porch %d, ramp %d, meadow %d, jetty %d\n", used[0], used[1], used[2], used[3], used[4], used[5]);
    printf(fails ? "%d CHECKS FAILED\n" : "ALL CHECKS PASSED\n", fails); return fails != 0;
}
