#include "app.h"
#include <math.h>
#include <string.h>

#ifndef HAVE_GAME                         // the engine alone: a flying camera and no character
int game_textures(const GameTex **out) { *out = 0; return 0; }
#endif

int app_init(App *a, const void *bin)
{
    memset(a, 0, sizeof(*a));
    if (!level_init(&a->lv, bin)) return 0;
    rdr_init(&a->r, &a->lv);
    a->fx = fx_create(&a->lv);
    a->cam.pos = level_spawn(&a->lv, &a->cam.yaw); a->cam.pos.y += 1.65f;
#ifdef HAVE_GAME
    a->game = game_create(&a->lv); a->cam = *game_camera(a->game);
#else
    a->free_cam = 1;
#endif
    a->gain = a->lv.h->gain[level_zone(&a->lv, a->cam.pos)]; a->hud = 1;
    return 1;
}

void app_update(App *a, const Input *in, float dt)
{
    a->time += dt;
    fx_update(a->fx, dt);
#ifdef HAVE_GAME
    if (!a->free_cam) { 
        game_update(a->game, in, dt); a->cam = *game_camera(a->game);
        const Hit *h; const int n = game_hits(a->game, &h); for (int i = 0; i < n; i++) fx_sparks(a->fx, h[i].at, h[i].way, h[i].damage);
    }
#endif
    if (a->free_cam) {
        Camera *c = &a->cam; const float v = (in->run ? 12.0f : 3.0f) * dt, sy = sinf(c->yaw), cy = cosf(c->yaw);
        c->yaw -= in->rx * 1.8f * dt; c->pitch += in->ry * 1.3f * dt;
        c->pitch = c->pitch > 1.4f ? 1.4f : c->pitch < -1.4f ? -1.4f : c->pitch;
        c->pos.x += (sy * in->ly - cy * in->lx) * v; c->pos.z += (cy * in->ly + sy * in->lx) * v; c->pos.y += sinf(c->pitch) * in->ly * v;
        const float g = level_ground(&a->lv, c->pos.x, c->pos.z, c->pos.y, 0) + 0.3f; if (c->pos.y < g) c->pos.y = g;
    }
    // the eye adapts to the zone the camera is in
    a->gain += (a->lv.h->gain[level_zone(&a->lv, a->cam.pos)] - a->gain) * (1 - expf(-dt * 1.8f));
}

// Stands in for the enemy until there is one: a blow from the target when locked on, otherwise from straight ahead in the view.
// So it strikes him from behind when he faces the camera.
void app_test_blow(App *a, float damage)
{
#ifdef HAVE_GAME
    const Vec3 p = game_player(a->game, 0, 0); Vec3 t, way = v3(-sinf(a->cam.yaw), 0, -cosf(a->cam.yaw)); if (game_target(a->game, &t)) way = v3(p.x - t.x, 0, p.z - t.z);
    game_hurt(a->game, way, damage);
#else
    (void)a; (void)damage;
#endif
}

void app_view(App *a, Vec3 pos, float yaw, float pitch)
{
    a->free_cam = 1; a->cam.pos = pos; a->cam.yaw = yaw; a->cam.pitch = pitch;
    a->gain = a->lv.h->gain[level_zone(&a->lv, pos)];
}

u32 app_draw(App *a, QW *buf, u32 qw, int back, u32 fps10)
{
    Renderer *r = &a->r; const DynMesh *dm = 0; int nd = 0;
#ifdef HAVE_GAME
    nd = game_meshes(a->game, &dm);
#endif
    clk(T_SKIN);
    rdr_begin(r, &a->cam, buf, qw, back);
    r->time = a->time; r->flicker = fx_flicker(a->fx);
    rdr_scene(r, dm, nd);
    fx_draw(a->fx, r);
#ifdef HAVE_GAME
    { Vec3 t; if (game_target(a->game, &t)) fx_marker(a->fx, r, t); }
#endif
    clk(T_FX);
    const int in = r->zone == ZONE_IN;
    post_draw(r, back, a->gain, in ? 0.55f : 0.42f, 0.35f, 0.72f);
#ifdef HAVE_GAME
    { float show; int tired; const float v = game_stamina(a->game, &show, &tired); hud_stamina(r, v, show, tired); }
    { float show; const float v = game_health(a->game, &show); hud_health(r, v, show); hud_fade(r, game_fade(a->game)); }
#endif
    if (a->hud) hud_draw(r, fps10, (r->st_vu + r->st_ee + 500) / 1000);
    const u32 n = rdr_end(r);
    clk(T_POST);
    return n;
}

// ------------------------------------------------------------------ scripted walk: room, door, porch, jetty and back
#ifdef HAVE_GAME
void app_walk_start(App *a)
{
    const Level *l = &a->lv; Vec3 *w = a->way; int n = 0; float yaw; const Vec3 s = level_spawn(l, &yaw);
    a->free_cam = 0;
    for (u32 i = 0; i < l->nportal; i++) {
        const Portal *p = &l->portal[i]; const Vec3 c = v3(p->c[0], p->c[1], p->c[2]), o = v3(p->out[0], 0, p->out[2]);
        float low = 1e9f; for (int k = 0; k < 4; k++) if (p->q[k][1] < low) low = p->q[k][1];
        if (level_ground(l, c.x, c.z, low, 0.4f) < low - 0.3f) continue;       // a window
        w[n++] = v3add(c, v3scale(o, -2.5f)); w[n++] = v3add(c, v3scale(o, 0.8f)); w[n++] = v3add(c, v3scale(o, 5.5f)); break;
    }
    const int room = n > 0; const Vec3 land = v3add(s, v3(0, 0, -5.5f));     // step onto the jetty from its landward end
    w[n++] = land; w[n++] = v3add(s, v3(0, 0, 24.0f)); w[n++] = land;
    if (room) { w[n] = w[2]; w[n + 1] = w[1]; w[n + 2] = w[0]; n += 3; }
    a->nway = n; a->wp = 1; a->wtime = a->wbest_t = a->wfight = 0; a->wbest = 1e9f;
    Vec3 st = w[0]; st.y = s.y;
    if (room) for (float y = 0; y < 12; y += 0.25f) { const float g = level_ground(l, w[1].x, w[1].z, y, 0); if (g > 0.2f && g > level_height(l, w[1].x, w[1].z) + 0.1f) { st.y = g + 0.1f; break; } }
    game_place(a->game, st, atan2f(w[1].x - st.x, w[1].z - st.z)); a->cam = *game_camera(a->game);
    a->gain = l->h->gain[level_zone(l, a->cam.pos)];
}

int app_walk_input(App *a, Input *in, float dt)
{
    memset(in, 0, sizeof(*in));
    if (a->wtime > 90) return 0;
    if (a->wp >= a->nway) {                                                    // at the end ten seconds of fighting a dummy, then he is struck twice, dies and starts again
        const Prop *pr; const float t = a->wfight, u = t + dt; if (!level_props(&a->lv, &pr) || t > 17) return 0;
        if (t == 0) { game_place(a->game, v3(pr->x + 0.5f, pr->y, pr->z + 2.6f), 3.1416f); a->cam = *game_camera(a->game); }
        if (t > 10) { a->wfight = u; for (int i = 0; i < 2; i++) if (u >= 10.2f + i && t < 10.2f + i) app_test_blow(a, i ? 100 : 25); return 1; }
        in->lock = t == 0; in->ly = u < 0.8f; in->heavy = (int)(u / 3.3f) != (int)(t / 3.3f); in->quick = !in->heavy && (int)(u * 4) != (int)(t * 4) && u > 0.8f; in->lx = (int)(t / 2.5f) & 1 ? 0.8f : 0;
        in->run = u > 5 && u < 5.12f; a->wfight = u; game_rest(a->game); return 1;
    }
    a->wtime += dt;
    const Vec3 p = game_player(a->game, 0, 0), d = v3sub(a->way[a->wp], p); const float len = sqrtf(d.x * d.x + d.z * d.z);
    if (len < a->wbest - 0.1f) { a->wbest = len; a->wbest_t = a->wtime; }
    const int stuck = a->wtime - a->wbest_t > 4;                               // blocked: go on to the next point
    if (len < 0.5f || stuck) { if (stuck) a->wstuck++; a->wp++; a->wbest = 1e9f; a->wbest_t = a->wtime; return 1; }
    const float sy = sinf(a->cam.yaw), cy = cosf(a->cam.yaw), dx = d.x / len, dz = d.z / len;
    in->lx = -cy * dx + sy * dz; in->ly = sy * dx + cy * dz; in->run = len > 6;
    float turn = atan2f(dx, dz) - a->cam.yaw;                                  // look where we are going
    while (turn > 3.14159f) turn -= 6.28318f;
    while (turn < -3.14159f) turn += 6.28318f;
    in->rx = turn > 0.5f ? -1 : turn < -0.5f ? 1 : -turn * 2;
    return 1;
}
// The figure close to a fixed camera: 0 in the room, 1 on the jetty from the front, 2 the same from the side, over the water, 3 locked on, 4 rolling, 5 dropping off the jetty,
// 6 a quick swing striking, 7 the heavy one about to come down,
// 8 struck for the second time, 9 dead, 10 the picture going dark.
const char *app_figure(App *a, int k, Vec3 *cam, float *yaw, float *pitch)
{
    static const char *const name[11] = { "fig_room", "fig_jetty", "fig_water", "fig_lock", "fig_roll", "fig_drop", "fig_swing", "fig_heavy", "fig_flinch", "fig_dead", "fig_fade" };
    const Prop *pr; if (k > 10 || (k >= 3 && !level_props(&a->lv, &pr))) return 0;
    app_walk_start(a);
    Vec3 p = game_player(a->game, 0, 0); if (k) { p = level_spawn(&a->lv, 0); p.z += 14; }
    game_place(a->game, p, k ? 0.3f : 2.6f); p.y = level_ground(&a->lv, p.x, p.z, p.y, 0.4f);
    const Vec3 o = k == 0 ? v3(1.7f, 1.5f, -1.2f) : k == 1 ? v3(0.7f, 1.6f, 2.0f) : v3(6.0f, 1.9f, -3.5f);
    *cam = v3add(p, o); *yaw = atan2f(-o.x, -o.z); *pitch = atan2f(1.05f - o.y, sqrtf(o.x * o.x + o.z * o.z));
    if (k == 5) {                                                              // dropping off the side of the jetty onto the shore, seen from the lake
        const Input fwd = { .ly = 1 }; game_place(a->game, v3(p.x, p.y, -92.2f), 1.5708f);
        for (int i = 0; i < 90 && game_player(a->game, 0, 0).y > p.y - 0.15f; i++) game_update(a->game, &fwd, 1 / 30.0f);
        p = game_player(a->game, 0, 0); *cam = v3add(p, v3(1.6f, 1.0f, 3.6f)); *yaw = 3.1416f + 0.42f; *pitch = -0.05f;
    } else if (k >= 3) {                                                       // locked on to the first dummy, walking round it, as the player sees it
        const Input none = { .run = 0 }, press = { .lock = 1 }, round = { .lx = 1 };
        game_place(a->game, v3(pr->x + 0.5f, pr->y, pr->z + 3.2f), 3.1416f); game_update(a->game, &none, 1 / 30.0f); game_update(a->game, &press, 1 / 30.0f);
        for (int i = 0; i < 50; i++) game_update(a->game, i < 20 ? &none : &round, 1 / 30.0f);
        if (k == 4) for (int i = 0; i < 11; i++) { Input in = round; in.run = i < 3; game_update(a->game, &in, 1 / 30.0f); }      // half way through a roll
        if (k >= 8) {
            const Vec3 way = v3(0.3f, 0, 1); game_hurt(a->game, way, k == 8 ? 25 : 100); const int n = k == 8 ? 30 : k == 9 ? 54 : 73;
            for (int i = 0; i < n; i++) game_update(a->game, &none, 1 / 30.0f);
            if (k == 8) { game_hurt(a->game, way, 25); for (int i = 0; i < 7; i++) game_update(a->game, &none, 1 / 30.0f); }
        } else if (k >= 6) {
            const Input hit = { .quick = k == 6, .heavy = k == 7 }; const Hit *h; int n = 0;
            game_place(a->game, v3(pr->x + 0.35f, pr->y, pr->z + 1.5f), 3.1416f); game_update(a->game, &press, 1 / 30.0f); for (int i = 0; i < 40; i++) game_update(a->game, &none, 1 / 30.0f);
            game_update(a->game, &hit, 1 / 30.0f); for (int i = 0; i < (k == 7 ? 17 : 40) && !n; i++) { game_update(a->game, &none, 1 / 30.0f); n = game_hits(a->game, &h); }
            for (int i = 0; i < n; i++) fx_sparks(a->fx, h[i].at, h[i].way, h[i].damage);
            if (n) { fx_update(a->fx, 1 / 30.0f); game_update(a->game, &none, 1 / 30.0f); }
        }
        const Camera *c = game_camera(a->game); *cam = c->pos; *yaw = c->yaw; *pitch = c->pitch;
    }
    return name[k];
}
#else
const char *app_figure(App *a, int k, Vec3 *cam, float *yaw, float *pitch) { (void)a; (void)k; (void)cam; (void)yaw; (void)pitch; return 0; }
void app_walk_start(App *a) { a->wtime = 0; }
int app_walk_input(App *a, Input *in, float dt) { memset(in, 0, sizeof(*in)); a->wtime += dt; in->ly = 0.6f; in->rx = 0.3f; return a->wtime < 10; }
#endif
