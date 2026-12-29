// Player controller and third-person camera. World queries only through level_api.h.
#include "dummy.h"
#include "tune.h"

#define WALK_SLOW   0.55f
#define WALK_SPEED  1.8f
#define RUN_SPEED   5.0f
#define P_RADIUS    0.30f
#define P_HEIGHT    1.80f
#define STEP_UP     0.42f
#define CAM_R       0.20f             // camera sphere: larger than the near plane's corners
#define CAM_OUT     3.6f
#define CAM_IN      2.45f
#define PITCH_MIN  -1.05f             // looking down on the player
#define PITCH_MAX   0.60f

enum { ACT_MOVE, ACT_STRAFE, ACT_ROLL, ACT_BACK };       // what the player is doing: walking freely, or around a target while facing it, or a dodge

struct Game {
    const Level *l;
    Chr chr;
    Vec3 pos;                         // feet on the ground
    float yaw, turn, speed, accel, vy, step_off;     // step_off: visual height error left over from a step, eases to 0
    // camera
    Camera cam;
    float cyaw, cpitch, vyaw, vpitch, dist, want, hold, idle_look, shoulder, lift, ayaw, apitch, byaw, sref, sang; int alt, lost;
    Vec3 pivot, last, ideal, piv, anchor;            // lagged look-at point; player, camera goal, look-at point and anchor of the last frame
    Vec3 trail[8]; int ntrail;        // points that lead the camera back to the player once something is in between
    int act; float dir;               // dir: the way the player moves, relative to yaw. 0 unless strafing
    Target tg[MAX_TARGETS]; int ntg, lock, armed, was; float blind, at;       // lock: index of the target, -1 = none; armed: the stick may switch
                                      // was, at: target of the last step and the direction it was in
    float act_t, act_way;             // dodge: time since it began, and the way it goes
    float slip;                       // just fell off something: until this runs out he slides clear of it instead of jumping
    float held, tap; int was_run;     // Circle: how long it is down; time a tap is remembered
    float stam, rest, ghost, show; int tired;         // stamina; time since it was used; for the bar
    float moved;                      // speed over the ground: less than speed while pushing against something. Drives the legs
};
static Game G;

static Vec3 vis_pos(const Game *g) { return v3(g->pos.x, g->pos.y + g->step_off, g->pos.z); }

static float cast(const Level *l, Vec3 a, Vec3 b, float r, Vec3 *end)       // moves a sphere from a to b, stops at a hit
{
    Vec3 d = v3sub(b, a); float len = fm_sqrt(v3dot(d, d)); if (len < 1e-4f) { *end = a; return 0; }
    d = v3scale(d, 1 / len); float t = level_raycast(l, a, d, len, r);
    if (t < len) t = fm_max(t - 0.01f, 0);
    *end = v3add(a, v3scale(d, t)); return t;
}

// ------------------------------------------------------------------ lock-on
static Vec3 aim(const Game *g, int i) { return v3(g->tg[i].pos.x, g->tg[i].pos.y + g->tg[i].aim, g->tg[i].pos.z); }
static int clear_line(const Level *l, Vec3 a, Vec3 b)
{ Vec3 d = v3sub(b, a); const float len = fm_sqrt(v3dot(d, d)); return len < 0.1f || level_raycast(l, a, v3scale(d, 1 / len), len, 0.05f) > len - 0.05f; }
static float flat_dist(Vec3 a, Vec3 b) { return fm_sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); }

// side 0: the target nearest to the middle of the view. 1 or -1: the next one to the right or left of the present one.
static int pick(const Game *g, int side)
{
    const Vec3 eye = v3add(vis_pos(g), v3(0, 1.45f, 0)), c = g->cam.pos; int best = -1; float score = 1e9f; const Vec3 cur = side ? aim(g, g->lock) : c; const float a0 = side ? fm_atan2(cur.x - c.x, cur.z - c.z) : g->cam.yaw;
    for (int i = 0; i < g->ntg; i++) {
        const Vec3 t = aim(g, i); const float dist = flat_dist(t, g->pos), a = fm_wrap(fm_atan2(t.x - c.x, t.z - c.z) - a0);         // to the right the angle falls
        if ((side && i == g->lock) || dist > LOCK_RANGE || (side ? -a * side < 0.01f : fm_abs(a) > LOCK_CONE)) continue;
        const float s = fm_abs(a) + 0.025f * dist; if (s >= score || !clear_line(g->l, eye, t) || !clear_line(g->l, c, t)) continue;
        score = s; best = i;
    }
    return best;
}

static void lock_on(Game *g, const Input *in, float dt)
{
    if (in->lock) { g->lock = g->lock >= 0 ? -1 : pick(g, 0); g->blind = 0; g->armed = 0; }
    if (g->lock < 0) return;
    const Vec3 t = aim(g, g->lock);
    if (clear_line(g->l, v3add(vis_pos(g), v3(0, 1.45f, 0)), t)) g->blind = 0; else g->blind += dt;
    if (g->blind > LOCK_BLIND || flat_dist(t, g->pos) > LOCK_KEEP) { g->lock = -1; return; }
    if (fm_abs(in->rx) < FLICK_OFF) g->armed = 1;
    else if (g->armed && fm_abs(in->rx) > FLICK_ON) { const int n = pick(g, in->rx > 0 ? 1 : -1); if (n >= 0) { g->lock = n; g->blind = 0; } g->armed = 0; }
}

// ------------------------------------------------------------------ camera
static int sees(const Level *l, Vec3 a, Vec3 b)                             // the camera's sphere can go straight from a to b
{
    Vec3 d = v3sub(b, a); float len = fm_sqrt(v3dot(d, d)); if (len < 1e-3f) return 1;
    return level_raycast(l, a, v3scale(d, 1 / len), len, CAM_R - 0.015f) >= len - 1e-3f;
}

// Moves the camera towards its goal at a limited speed and only through free space. When something has come in between,
// it goes back along a trail of points that see each other: old goal, old look-at point, then where the player walked.
static void cam_move(Game *g, Vec3 goal, Vec3 piv, Vec3 anchor, float step)
{
    const Level *l = g->l; Vec3 c = g->cam.pos, to = goal; int n = g->ntrail; Vec3 *t = g->trail;
    if (sees(l, c, goal)) n = 0;
    else {
        if (!n) { t[0] = g->ideal; t[1] = g->piv; t[2] = g->anchor; n = 3; }
        if (sees(l, c, piv)) { t[0] = piv; t[1] = anchor; n = 2; }
        else if (sees(l, c, anchor)) { t[0] = anchor; n = 1; }
        else {
            if (n < 8 && !sees(l, t[n - 1], anchor)) t[n++] = g->anchor;
            for (int k = n - 1; k > 0; k--) if (sees(l, c, t[k])) { for (int i = k; i < n; i++) t[i - k] = t[i]; n -= k; break; }
        }
        to = t[0];
    }
    // every leg was found free when it was made, so it is followed without another cast
    Vec3 d = v3sub(to, c); float len = fm_sqrt(v3dot(d, d));
    c = len > step ? v3add(c, v3scale(d, step / len)) : to;
    if (len <= step && n > 1) { for (int i = 1; i < n; i++) t[i - 1] = t[i]; n--; }
    g->lost = n ? g->lost + 1 : 0; if (g->lost > 90) { c = goal; n = 0; g->lost = 0; }      // never expected: give up and cut
    g->cam.pos = c; g->ntrail = n; g->ideal = goal; g->piv = piv; g->anchor = anchor;
}

static void camera(Game *g, const Input *in, float dt, int cut)
{
    // look: squared response, a little inertia. Stick right turns the view right (yaw falls), stick up looks up.
    float rx = in->rx * (0.35f + 0.65f * fm_abs(in->rx)), ry = in->ry * (0.35f + 0.65f * fm_abs(in->ry)), k = fm_ease(16 * dt);
    float ldt = fm_min(dt, 1 / 30.0f);                   // the view does not swing further because one frame was late
    const int locked = g->lock >= 0, looking = !locked && fm_abs(in->rx) + fm_abs(in->ry) > 0.05f;
    if (locked) {                                        // swing to the target; close to it, its direction means little
        const Vec3 t = aim(g, g->lock); const float dx = t.x - g->piv.x, dz = t.z - g->piv.z, h = fm_sqrt(dx * dx + dz * dz), near = fm_smooth((h - 0.3f) * 0.8f);
        const float a = fm_clamp(fm_wrap(fm_atan2(dx, dz) - g->cyaw) * fm_ease(LOCK_CAM_TURN * ldt) * near, -LOCK_CAM_MAX * ldt, LOCK_CAM_MAX * ldt);
        const float tilt = fm_clamp(fm_atan2(t.y - g->piv.y, fm_max(h, 1.2f)) - LOCK_CAM_TILT, -0.45f, 0.25f), b = (tilt - g->cpitch) * fm_ease(4 * ldt);
        g->cyaw += a; g->cpitch += b; g->vyaw = -a / ldt; g->vpitch = b / ldt;
    } else {
        g->vyaw += (rx * 2.7f - g->vyaw) * k; g->vpitch += (ry * 1.7f - g->vpitch) * k;
        g->cyaw -= g->vyaw * ldt; g->cpitch += g->vpitch * ldt;
    }
    g->idle_look = looking || locked ? 0 : g->idle_look + dt;
    if (g->speed > 0.3f && g->idle_look > 0.6f) {        // drift behind the player; none when walking at the camera
        float d = fm_wrap(g->yaw - g->cyaw), in01 = fm_smooth((g->idle_look - 0.6f) * 1.2f);
        g->cyaw += fm_sin(d) * in01 * (0.35f + 0.13f * g->speed) * ldt;
        g->cpitch += (-0.20f - g->cpitch) * in01 * fm_ease(0.55f * dt);
    }
    if (g->speed > 0.3f && !looking && !locked && g->alt) g->cyaw += fm_clamp(fm_wrap(g->byaw - g->cyaw), -1, 1) * 1.2f * ldt;      // follow a detour
    g->cyaw = fm_wrap(g->cyaw); g->cpitch = fm_clamp(g->cpitch, PITCH_MIN, PITCH_MAX);

    float sy = fm_sin(g->cyaw), cy = fm_cos(g->cyaw), sp = fm_sin(g->cpitch), cp = fm_cos(g->cpitch);
    Vec3 f = v3(sy * cp, sp, cy * cp), right = v3(-cy, 0, sy), p = vis_pos(g);
    float want = level_zone(g->l, v3(p.x, p.y + 1, p.z)) == ZONE_IN ? CAM_IN : CAM_OUT;
    g->want += (want - g->want) * fm_ease(2.2f * dt);

    // look-at point: trails the player a little, rises and moves over the right shoulder as the camera comes close
    float near = fm_max(1 - fm_smooth((g->dist - 0.8f) * 0.8f), locked ? LOCK_CAM_SIDE / 0.30f : 0);
    g->shoulder += (near - g->shoulder) * fm_ease((locked ? 3 : 6) * dt);
    float kh = fm_ease(9 * dt), kv = fm_ease(6 * dt);
    g->pivot.x += (p.x - g->pivot.x) * kh; g->pivot.z += (p.z - g->pivot.z) * kh; g->pivot.y += (p.y - g->pivot.y) * kv;
    Vec3 anchor = v3(p.x, p.y + 1.25f, p.z), piv;        // the anchor is inside the player's own free capsule
    Vec3 goal = v3add(v3(g->pivot.x, g->pivot.y + 1.50f + 0.12f * g->shoulder, g->pivot.z), v3scale(right, 0.30f * g->shoulder));
    cast(g->l, anchor, goal, CAM_R, &piv);

    // boom: the centre ray is a hard limit, side rays pull the camera in early
    Vec3 back = v3scale(f, -1);
    float hit = level_raycast(g->l, piv, back, g->want, CAM_R); if (hit < g->want) hit = fm_max(hit - 0.02f, 0);
    float soft = hit;
    static const float RAY[4][3] = { { 0.985f, 0.174f, 0.20f }, { 0.985f, -0.174f, 0.20f }, { 0.906f, 0.423f, 0.55f }, { 0.906f, -0.423f, 0.55f } };   // cos, sin, slack
    for (int s = 0; s < 4; s++) {
        float t = level_raycast(g->l, piv, v3add(v3scale(back, RAY[s][0]), v3scale(right, RAY[s][1])), g->want, CAM_R * 0.5f);
        soft = fm_min(soft, t + (g->want - t) * RAY[s][2]);
    }
    if (soft < g->dist) { g->dist += (soft - g->dist) * fm_ease(13 * dt); g->hold = 0.25f; }
    else if ((g->hold -= dt) <= 0) g->dist += (soft - g->dist) * fm_ease(2.4f * dt);
    if (g->dist > hit) g->dist = hit;
    goal = v3add(piv, v3scale(back, g->dist));

    // no room behind the player (doorways, back to a wall): stand at the nearest free angle until there is room again
    float room = hit;
    if (g->alt ? hit < 1.35f : hit < 0.95f) {
        // level enough to stay clear of a low roof when looking down, and of the floor when looking up
        float best = -9, len = 0, yaw = g->byaw, bp = fm_clamp(g->cpitch, -0.30f, 0.15f), bc = fm_cos(bp), bs = fm_sin(bp);
        if (g->alt && fm_abs(fm_wrap(yaw - g->cyaw)) < 2.4f) { len = level_raycast(g->l, piv, v3(-fm_sin(yaw) * bc, -bs, -fm_cos(yaw) * bc), 2.2f, CAM_R); best = 0; }
        if (len < 0.95f) {
            for (int s = 1; s < 8; s++) {
                float o = (s >> 1) * 0.6f, y = g->cyaw + (s & 1 ? -o : o), t = level_raycast(g->l, piv, v3(-fm_sin(y) * bc, -bs, -fm_cos(y) * bc), 2.2f, CAM_R), q = fm_min(t, 1.5f) - 0.3f * o + (o == 0) * 0.15f;
                if (q > best) { best = q; yaw = y; len = t; }
            }
        }
        g->alt = 1; g->byaw = fm_wrap(yaw); room = len; len = fm_max(len - 0.02f, 0);
        goal = v3add(piv, v3(-fm_sin(yaw) * bc * len, -bs * len, -fm_cos(yaw) * bc * len));
    } else if (g->alt) { Vec3 q = v3sub(g->cam.pos, piv); g->alt = 0; g->dist = fm_min(hit, fm_sqrt(v3dot(q, q))); goal = v3add(piv, v3scale(back, g->dist)); }

    // none at all: rise and look down over the head instead of moving into the figure, unless looking up
    float lift = (1 - fm_smooth((room - 0.75f) * 1.6f)) * (1 - fm_smooth((g->cpitch - 0.10f) * 4));
    g->lift += (lift - g->lift) * fm_ease((lift > g->lift ? 10 : 3) * dt);
    if (g->lift > 0.01f) {
        Vec3 top; cast(g->l, anchor, v3add(v3(p.x, p.y + 2.62f, p.z), v3scale(v3(-sy, 0, -cy), 0.45f)), CAM_R, &top);
        if (top.y < p.y + 2.42f) cast(g->l, anchor, v3(p.x, p.y + 2.62f, p.z), CAM_R, &top);
        Vec3 mid = v3add(goal, v3scale(v3sub(top, goal), g->lift)); if (top.y > p.y + 2.35f && sees(g->l, piv, mid)) goal = mid;
    }

    float low = level_ground(g->l, goal.x, goal.z, goal.y, 0.25f) + CAM_R; if (goal.y < low) goal.y = low;      // casts along a slope can end a little under it

    Vec3 d = v3sub(p, g->last); g->last = p;
    if (cut) { g->cam.pos = g->ideal = goal; g->piv = piv; g->anchor = anchor; }
    else cam_move(g, goal, piv, anchor, fm_sqrt(v3dot(d, d)) + fm_min((8 + (fm_abs(g->vyaw) + fm_abs(g->vpitch)) * g->dist) * dt, 0.33f));

    // away from its place on the boom the camera turns to keep the player in view
    Vec3 e = v3sub(piv, g->cam.pos);
    d = v3sub(v3add(piv, v3scale(back, g->dist)), g->cam.pos);
    float h = fm_sqrt(e.x * e.x + e.z * e.z), w = fm_smooth((fm_sqrt(v3dot(d, d)) - 0.08f) * 2.5f), wy = w * fm_smooth((h - 0.35f) * 2);
    float ay = wy > 0 ? wy * fm_wrap(fm_atan2(e.x, e.z) - g->cyaw) : 0, ap = w * (fm_clamp(fm_atan2(e.y, h), PITCH_MIN, PITCH_MAX) - g->cpitch);
    g->ayaw += fm_wrap(ay - g->ayaw) * fm_ease(9 * dt); g->apitch += (ap - g->apitch) * fm_ease(9 * dt);
    g->cam.yaw = fm_wrap(g->cyaw + g->ayaw); g->cam.pitch = g->cpitch + g->apitch;
}

// ------------------------------------------------------------------ dodge and stamina
static int dodging(const Game *g) { return g->act >= ACT_ROLL; }
static void use(Game *g, float n) { g->stam -= n; g->rest = 0; if (g->stam <= 0) { g->stam = 0; g->tired = 1; } }

// Share of the way covered at t (0..1). Starts at a times the mean speed, swells and dies down: the same distance at any frame rate.
static float way(float t, float a, float b) { const float c = 3 * (1 - a - b / 2); return t * (a + t * (b / 2 + t * c / 3)); }

static void dodge_start(Game *g, float mag, float heading)
{
    const int roll = mag > 0.3f;
    g->act = roll ? ACT_ROLL : ACT_BACK; g->act_t = 0; g->tap = 0; g->act_way = roll ? heading : g->yaw + PI_F; g->was = -1;
    use(g, roll ? STAM_ROLL : STAM_BACK);
}
static void dodge_step(Game *g, float dt)                  // sets speed, facing and way for this step
{
    const int roll = g->act == ACT_ROLL; const float T = roll ? ROLL_TIME : BACK_TIME, dist = roll ? ROLL_DIST : BACK_DIST, a = roll ? 0.74f : 1.30f, b = roll ? 2.18f : 0.40f;
    const float t0 = g->act_t / T; g->act_t += dt; const float t1 = fm_min(g->act_t / T, 1);
    g->speed = dist * (way(t1, a, b) - way(t0, a, b)) / dt; g->rest = 0; g->turn = 0;
    if (roll) g->yaw = fm_wrap(g->yaw + fm_wrap(g->act_way - g->yaw) * fm_ease(26 * dt));
    g->dir = fm_wrap(g->act_way - g->yaw);
}

// ------------------------------------------------------------------ player
static void move(Game *g, const Input *in, float dt)
{
    const Level *l = g->l;
    float mx = in->lx, mz = in->ly, mag = fm_sqrt(mx * mx + mz * mz), ang = fm_atan2(mx, mz);
    // the stick is relative to the view, but a view that turns by itself does not bend the path while the stick is held
    if (mag < 0.2f || fm_abs(fm_wrap(ang - g->sang)) > 0.35f) { g->sref = g->ayaw; g->sang = ang; }
    g->sref += fm_wrap(g->ayaw - g->sref) * fm_ease(0.8f * dt);
    float view = g->cyaw + g->sref, target = 0, diff = 0, want_turn = 0, head = g->yaw + g->dir; const float v0 = g->speed;
    if (mag > 1) mag = 1;
    if (dodging(g) && g->act_t >= (g->act == ACT_ROLL ? ROLL_TIME : BACK_TIME) - 1e-4f) { if (g->act == ACT_ROLL) { g->dir = 0; g->yaw = fm_wrap(g->act_way); } g->act = ACT_MOVE; }
    const int runs = in->run && mag > 0.3f && !g->tired && (g->lock < 0 || g->held > TAP_TIME);         // locked on, a tap must not turn the player away first
    const float at = g->lock >= 0 ? fm_atan2(g->tg[g->lock].pos.x - g->pos.x, g->tg[g->lock].pos.z - g->pos.z) : 0;
    if (g->lock >= 0) view += fm_clamp(fm_wrap(at - view), -0.8f, 0.8f);         // around the target, not around where the camera points just now
    float sy = fm_sin(view), cy = fm_cos(view);
    if (!dodging(g) && g->tap > 0 && !g->tired && g->vy == 0) dodge_start(g, mag, fm_atan2(-cy * mx + sy * mz, sy * mx + cy * mz));
    g->tap -= dt;
    if (dodging(g)) dodge_step(g, dt); else g->act = g->lock >= 0 && !runs ? ACT_STRAFE : ACT_MOVE;
    if (g->act == ACT_STRAFE) {                          // face the target; the way of moving is free of the way of facing
        float tx = 0, tz = 0;
        if (mag > 0.06f) {
            const float dx = (-cy * mx + sy * mz), dz = (sy * mx + cy * mz), n = 1 / fm_sqrt(dx * dx + dz * dz), c = fm_cos(fm_atan2(dx, dz) - at);
            const float top = STRAFE_SIDE + c * (c > 0 ? STRAFE_FWD - STRAFE_SIDE : STRAFE_SIDE - STRAFE_BACK);
            target = WALK_SLOW + (top - WALK_SLOW) * fm_smooth((mag - 0.06f) / 0.86f); tx = dx * n * target; tz = dz * n * target;
        }
        // going round the target turns the whole movement with it: without this one lags behind and drifts outwards
        const float swing = g->was == g->lock ? fm_clamp(fm_wrap(at - g->at), -4 * dt, 4 * dt) : 0; head += swing;
        float vx = g->speed * fm_sin(head), vz = g->speed * fm_cos(head); const float ex = tx - vx, ez = tz - vz, e = fm_sqrt(ex * ex + ez * ez);
        if (e > 1e-5f) { const float s = fm_min(e * fm_ease(9 * dt), 11 * dt) / e; vx += ex * s; vz += ez * s; }
        g->speed = fm_sqrt(vx * vx + vz * vz); if (g->speed < 0.02f && target == 0) g->speed = 0;
        if (g->speed > 0.01f) head = fm_atan2(vx, vz);
        if (flat_dist(g->tg[g->lock].pos, g->pos) > 0.35f) { diff = fm_wrap(at - g->yaw); want_turn = fm_clamp(diff * 9.0f + swing / dt, -7.5f, 7.5f); }
    } else if (mag > 0.06f && g->act == ACT_MOVE) {
        float dx = -cy * mx + sy * mz, dz = sy * mx + cy * mz;          // right * mx + fwd * mz
        diff = fm_wrap(fm_atan2(dx, dz) - g->yaw);
        target = runs ? RUN_SPEED * fm_max(mag, 0.7f) : WALK_SLOW + (WALK_SPEED - WALK_SLOW) * fm_smooth((mag - 0.06f) / 0.86f);
        target *= 0.25f + 0.75f * fm_clamp(1.15f - fm_abs(diff) * 0.62f, 0, 1);      // slow down into sharp turns
        float maxt = g->speed > 2.5f ? 5.5f : 7.5f;
        want_turn = fm_clamp(diff * 9.0f, -maxt, maxt);
    }
    g->was = g->act == ACT_STRAFE ? g->lock : -1; g->at = at;
    if (!dodging(g)) {
    g->turn += (want_turn - g->turn) * fm_ease(18 * dt);
    float dy = g->turn * dt; if (want_turn != 0 && g->act == ACT_MOVE && fm_abs(dy) > fm_abs(diff) && dy * diff > 0) dy = diff;
    if (g->act == ACT_MOVE) {
        if (g->dir != 0) {                               // was strafing: bend the path round while the body turns after it
            if (mag > 0.06f) head += fm_wrap(g->yaw + diff - head) * fm_ease(10 * dt);
            g->dir = fm_wrap(head - g->yaw - dy); if (fm_abs(g->dir) < 0.02f) g->dir = 0;
        }
        float a = fm_clamp((target - g->speed) * 9.0f, -12.0f, 7.5f);
        g->speed += a * dt; if (g->speed < 0.02f && target == 0) g->speed = 0;
    } else g->dir = fm_wrap(head - g->yaw - dy);
    if (g->speed == 0) g->dir = 0;
    g->yaw = fm_wrap(g->yaw + dy);
    }
    if (runs && g->act == ACT_MOVE && g->speed > WALK_SPEED) use(g, STAM_RUN * dt);
    else if ((g->rest += dt) > STAM_PAUSE) g->stam = fm_min(g->stam + STAM_REFILL * dt, STAM_MAX);
    if (g->stam >= STAM_TIRED) g->tired = 0;

    Vec3 p0 = g->pos; float moved = 0;
    if (g->speed > 0 || g->slip > 0) {
        float s = fm_sin(g->yaw + g->dir), c = fm_cos(g->yaw + g->dir), d = g->speed * dt;
        // too steep ahead (banks, cliffs): do not climb. Ramps for steps stay well under this.
        float ahead = level_ground(l, p0.x + s * (d + 0.25f), p0.z + c * (d + 0.25f), p0.y, STEP_UP) - p0.y;
        if (ahead > 0.40f + d) d = 0;
        if (dodging(g) && level_ground(l, p0.x + s * (d + 0.15f), p0.z + c * (d + 0.15f), p0.y, STEP_UP) < p0.y - DODGE_DROP) d = 0;       // a dodge does not go over a high edge
        g->pos.x += s * d; g->pos.z += c * d;
        for (int i = 0; i < g->ntg; i++) {               // targets are solid; the level has the last word
            const float ox = g->pos.x - g->tg[i].pos.x, oz = g->pos.z - g->tg[i].pos.z, r = fm_sqrt(ox * ox + oz * oz), min = g->tg[i].r + P_RADIUS;
            if (r < min && r > 1e-4f && fm_abs(g->pos.y - g->tg[i].pos.y) < P_HEIGHT) { g->pos.x += ox * (min / r - 1); g->pos.z += oz * (min / r - 1); }
        }
        const float wx = g->pos.x, wz = g->pos.z; level_collide(l, &g->pos, P_RADIUS, P_HEIGHT);
        if (g->slip > 0) {                               // at least as fast as he moves, so he still cannot enter a wall
            const float ex = g->pos.x - wx, ez = g->pos.z - wz, e = fm_sqrt(ex * ex + ez * ez), top = (g->speed + 2.0f) * dt; g->slip -= dt;
            if (e > top) { g->pos.x = wx + ex * top / e; g->pos.z = wz + ez * top / e; }
        }
        float mvx = g->pos.x - p0.x, mvz = g->pos.z - p0.z, real = fm_sqrt(mvx * mvx + mvz * mvz) / dt;
        if (real < g->speed) g->speed += (fm_max(real, 0.0f) - g->speed) * fm_ease(12 * dt);          // walking into a wall slows down
        moved = fm_min(real, g->speed);
    }
    g->moved += (moved - g->moved) * fm_ease(25 * dt); if (g->speed == 0) g->moved = 0;
    g->accel += ((g->speed - v0) / dt - g->accel) * fm_ease(14 * dt);

    float gy = level_ground(l, g->pos.x, g->pos.z, g->pos.y, STEP_UP), run = fm_max(g->speed * dt, 0.004f);
    if (gy < g->pos.y - (g->vy < 0 ? 0 : 0.30f)) {       // walked off an edge: fall
        g->slip = 0.4f;
        g->vy -= 9.81f * dt; g->pos.y += g->vy * dt;
        if (g->pos.y <= gy) { g->pos.y = gy; g->step_off += LAND_DIP * g->vy; g->vy = 0; }       // the knees take the landing
    } else {                                             // ramps are followed exactly, sudden steps are eased
        float d = gy - g->pos.y; g->vy = 0; g->pos.y = gy;
        if (fm_abs(d) > run * 0.9f) g->step_off -= d;
    }
    g->step_off = fm_clamp(g->step_off, -0.45f, 0.45f); g->step_off -= g->step_off * fm_ease(11 * dt);
}

static ChrMove chr_move(const Game *g) { return (ChrMove){ vis_pos(g), g->yaw, g->moved, g->turn, g->dir == 0 ? g->accel : g->accel * fm_cos(g->dir), g->dir,
    g->act == ACT_ROLL ? CLIP_ROLL : g->act == ACT_BACK ? CLIP_STEP_BACK : 0, dodging(g) ? g->act_t / (g->act == ACT_ROLL ? ROLL_TIME : BACK_TIME) : 0 }; }

void game_place(Game *g, Vec3 pos, float yaw)
{
    const Level *l = g->l;
    Target tg[MAX_TARGETS]; const int n = g->ntg; memcpy(tg, g->tg, sizeof(tg));
    memset(g, 0, sizeof(*g)); g->l = l; memcpy(g->tg, tg, sizeof(tg)); g->ntg = n; g->lock = g->was = -1; g->stam = g->ghost = STAM_MAX;
    g->pos = pos; g->pos.y = level_ground(l, pos.x, pos.z, pos.y + 0.1f, STEP_UP); g->yaw = g->cyaw = yaw; g->cpitch = -0.20f;
    g->pivot = g->pos; g->idle_look = 10;
    g->dist = g->want = level_zone(l, v3(pos.x, g->pos.y + 1, pos.z)) == ZONE_IN ? CAM_IN : CAM_OUT;
    ChrMove m = chr_move(g); chr_init(&g->chr, l, &m);
    Input none = { 0 }; g->last = vis_pos(g); camera(g, &none, 1 / 60.0f, 1);
}

Game *game_create(const Level *l) { G.l = l; G.ntg = dummy_build(l, G.tg, MAX_TARGETS); float yaw; Vec3 p = level_spawn(l, &yaw); game_place(&G, p, yaw); return &G; }

void game_update(Game *g, const Input *in, float dt)
{
    if (dt <= 0) return;
    if (dt > 1 / 12.0f) dt = 1 / 12.0f;
    lock_on(g, in, dt);
    if (in->run) g->held = g->was_run ? g->held + dt : dt;
    else { if (g->was_run && g->held <= TAP_TIME + 1e-4f) g->tap = QUEUE_TIME; g->held = 0; }
    g->was_run = in->run;
    int n = dt > 0.034f ? 2 : 1;                         // long frames: move in two steps so nothing is jumped over
    for (int i = 0; i < n; i++) move(g, in, dt / n);
    ChrMove m = chr_move(g); chr_update(&g->chr, &m, dt);
    camera(g, in, dt, 0);
    g->ghost = g->ghost < g->stam ? g->stam : g->ghost + (g->stam - g->ghost) * fm_ease((g->rest > 0.25f ? 7 : 1.2f) * dt);        // the bar
    const int busy = g->stam < STAM_MAX; g->show = fm_clamp(g->show + (busy ? 7 : -1.6f) * dt, 0, 1.4f);
}

int game_safe(const Game *g) { return g->act == ACT_ROLL && g->act_t <= ROLL_SAFE; }
float game_stamina(const Game *g, float *lost, float *show, int *tired) { *lost = g->ghost / STAM_MAX; *show = fm_min(g->show, 1); *tired = g->tired; return g->stam / STAM_MAX; }
void game_rest(Game *g) { g->stam = STAM_MAX; g->tired = 0; }
int game_target(const Game *g, Vec3 *at) { if (g->lock < 0) return 0; *at = aim(g, g->lock); return 1; }
const Camera *game_camera(const Game *g) { return &g->cam; }
Vec3 game_player(const Game *g, float *yaw, float *speed) { if (yaw) *yaw = g->yaw; if (speed) *speed = g->speed; return g->pos; }

int game_meshes(Game *g, const DynMesh **out)
{
    // fade the figure out when the camera is almost inside it
    Vec3 p = vis_pos(g), c = g->cam.pos; float y = fm_clamp(c.y, p.y + 0.4f, p.y + 1.6f);
    Vec3 d = v3(c.x - p.x, c.y - y, c.z - p.z); float r = fm_sqrt(v3dot(d, d));
    static DynMesh all[GAME_MAX_MESHES]; const DynMesh *m; int n = chr_meshes(&g->chr, c, fm_clamp((r - 0.62f) * (1 / 0.30f), 0, 1), &m);
    memcpy(all, m, n * sizeof(*m)); *out = all; return n + dummy_meshes(&g->cam, CHR_NPAGES, all + n);
}
int game_textures(const GameTex **out)
{ static GameTex t[CHR_NPAGES + 1]; const GameTex *c; const int n = chr_textures(&c); memcpy(t, c, n * sizeof(*c)); t[n].name = "dummy"; *out = t; return n + 1; }
