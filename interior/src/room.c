#include "room.h"
#include <math.h>
#include <string.h>

static u32 rng_state = 0x12345678u;
static float frand(void) { rng_state ^= rng_state << 13; rng_state ^= rng_state >> 17; rng_state ^= rng_state << 5; return (rng_state & 0xFFFFFF) / 16777216.0f; }

static Vec3 lerp3(Vec3 a, Vec3 b, float t) { return v3add(a, v3scale(v3sub(b, a), t)); }
static Vec3 bilerp(const Vec3 *q, float a, float b) { return lerp3(lerp3(q[0], q[1], a), lerp3(q[3], q[2], a), b); }

static void spawn(Mote *m, int nshaft)
{
    m->shaft = (u8)(frand() * nshaft) % nshaft;
    m->a = frand(); m->b = frand(); m->t = frand() * 0.95f;
    m->va = (frand() - 0.5f) * 0.03f; m->vb = (frand() - 0.5f) * 0.03f; m->vt = (frand() - 0.5f) * 0.015f;
    m->phase = frand() * 6.283f; m->size = 0.004f + frand() * 0.006f;
}

void room_init(Room *r, const World *w, const void *fx)
{
    memset(r, 0, sizeof(*r));
    r->w = w;
    r->pos = v3(w->spawn.x, 1.62f, w->spawn.z);
    r->yaw = -2.55f; r->pitch = -0.12f;
    const u8 *b = (const u8 *)fx;
    if (b && b[0] == 'S' && b[1] == 'H' && b[2] == 'F') {
        u32 n; memcpy(&n, b + 4, 4); if (n > SHAFT_MAX) n = SHAFT_MAX;
        const float *f = (const float *)(b + 8);
        for (u32 i = 0; i < n; i++) {
            for (int k = 0; k < 4; k++) r->shafts[i].q[k] = v3(f[k * 3], f[k * 3 + 1], f[k * 3 + 2]);
            for (int k = 0; k < 4; k++) r->shafts[i].e[k] = v3(f[12 + k * 3], f[12 + k * 3 + 1], f[12 + k * 3 + 2]);
            f += 24;
        }
        r->nshaft = (int)n;
    }
    if (r->nshaft) for (int i = 0; i < DUST_MAX; i++) spawn(&r->motes[i], r->nshaft);
}

void room_update(Room *r, const Input *in, float dt)
{
    const World *w = r->w;
    r->time += dt;
    // fire flicker: a few incommensurate sines plus a little noise
    float tt = r->time;
    r->flicker = 0.78f + 0.12f * sinf(tt * 7.3f) + 0.08f * sinf(tt * 13.1f + 1.3f) + 0.06f * sinf(tt * 2.9f) + 0.06f * (frand() - 0.5f);
    r->yaw -= in->rx * 1.9f * dt;
    r->pitch += in->ry * 1.4f * dt;
    if (r->pitch > 1.1f) r->pitch = 1.1f;
    if (r->pitch < -1.2f) r->pitch = -1.2f;
    float sy = sinf(r->yaw), cy = cosf(r->yaw);
    Vec3 fwd = v3(sy, 0, cy), right = v3(-cy, 0, sy);
    float target = in->run ? 2.4f : 1.2f;
    float mag = sqrtf(in->lx * in->lx + in->ly * in->ly); if (mag > 1) mag = 1;
    float want = mag * target;
    r->speed += (want - r->speed) * (1.0f - expf(-8.0f * dt));
    if (mag > 0.01f) {
        Vec3 d = v3add(v3scale(right, in->lx), v3scale(fwd, in->ly));
        float l = sqrtf(d.x * d.x + d.z * d.z);
        r->pos.x += d.x / l * r->speed * dt; r->pos.z += d.z / l * r->speed * dt;
    }
    // keep inside the room and out of the furniture
    const float m = 0.35f;
    if (r->pos.x < -3.5f + m) r->pos.x = -3.5f + m;
    if (r->pos.x > 3.5f - m) r->pos.x = 3.5f - m;
    if (r->pos.z < -2.75f + m) r->pos.z = -2.75f + m;
    if (r->pos.z > 2.75f - m) r->pos.z = 2.75f - m;
    world_collide(w, &r->pos.x, &r->pos.z, 0.3f);
    r->bob += r->speed * dt * 7.0f;
    float bob = sinf(r->bob) * 0.012f * (r->speed / 1.2f);
    r->cam.pos = v3(r->pos.x, 1.62f + bob, r->pos.z);
    r->cam.yaw = r->yaw; r->cam.pitch = r->pitch;
    // dust: slow brownian drift inside the sunbeams, gently rising in the warm air
    for (int i = 0; i < DUST_MAX && r->nshaft; i++) {
        Mote *mo = &r->motes[i];
        mo->va += (frand() - 0.5f) * 0.02f * dt; mo->vb += (frand() - 0.5f) * 0.02f * dt; mo->vt += (frand() - 0.5f) * 0.01f * dt;
        mo->va *= 0.995f; mo->vb *= 0.995f; mo->vt *= 0.995f;
        mo->a += mo->va * dt; mo->b += (mo->vb + 0.004f) * dt; mo->t += mo->vt * dt;
        if (mo->a < 0 || mo->a > 1 || mo->b < 0 || mo->b > 1 || mo->t < 0 || mo->t > 0.97f) spawn(mo, r->nshaft);
    }
}

void room_draw_dust(Room *r, Renderer *rd)
{
    if (!r->nshaft) return;
    int nv = 0, ni = 0;
    Vec3 R = rd->right, U = rd->up;
    for (int i = 0; i < DUST_MAX; i++) {
        const Mote *mo = &r->motes[i];
        const Shaft *s = &r->shafts[mo->shaft];
        Vec3 p = lerp3(bilerp(s->q, mo->a, mo->b), bilerp(s->e, mo->a, mo->b), mo->t);
        float tw = 0.55f + 0.45f * sinf(mo->phase + r->time * (0.8f + 0.6f * (i & 7) / 7.0f));   // glints as motes tumble
        float edge = sinf(mo->a * 3.14159f) * sinf(mo->b * 3.14159f);                            // dimmer near beam edges
        float dc = sqrtf(v3dot(v3sub(p, rd->pos), v3sub(p, rd->pos)));
        float nearfade = (dc - 0.35f) / 0.9f; if (nearfade < 0) nearfade = 0; if (nearfade > 1) nearfade = 1;   // no fat squares at the lens
        u8 al = (u8)((28 + 70 * tw * edge) * nearfade);
        float sz = mo->size;
        Vec3 c[4] = { v3sub(v3sub(p, v3scale(R, sz)), v3scale(U, sz)), v3sub(v3add(p, v3scale(R, sz)), v3scale(U, sz)),
                      v3add(v3add(p, v3scale(R, sz)), v3scale(U, sz)), v3add(v3sub(p, v3scale(R, sz)), v3scale(U, sz)) };
        for (int k = 0; k < 4; k++) {
            WVert *wv = &r->dv[nv + k];
            wv->x = c[k].x; wv->y = c[k].y; wv->z = c[k].z; wv->r = 255; wv->g = 232; wv->b = 196; wv->a = al;
        }
        // winding chosen to face the camera (R x U points away from the viewer in this basis)
        r->di[ni++] = nv; r->di[ni++] = nv + 2; r->di[ni++] = nv + 1;
        r->di[ni++] = nv; r->di[ni++] = nv + 3; r->di[ni++] = nv + 2;
        nv += 4;
    }
    rdr_state(rd, PRIM_TRI_GOURAUD_A, -1, AMODE_ADD);
    rdr_mesh_2s(rd, r->dv, nv, r->di, ni / 3, 0);
}
