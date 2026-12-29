// Platform-independent renderer: culls the level against the view and the portals, writes the frame's VIF1 chain, and
// clips on the EE only those triangles that VU1 has to drop (they cross the near plane or the guard band).
#include "render.h"
#include <math.h>
#include <string.h>

#define GX2048 (2048.0f + 1.0f / 32.0f)        // GS centre; the conversion to 12.4 truncates, so add half a step

// ------------------------------------------------------------------ set-up
void rdr_init(Renderer *r, const Level *l)
{
    memset(r, 0, sizeof(*r));
    r->lv = l;
    for (int i = 0; i < TEX_SLOTS; i++) r->slot_tex[i] = -1;
    memset(r->tex_slot, 0xFF, sizeof(r->tex_slot));
    const GameTex *gt; int n = game_textures(&gt);
    for (int i = 0; i < 16; i++) r->gtex[i] = i < n ? level_find_tex(l, gt[i].name) : -1;
}

static void frustum_set(Frustum *f, float l, float r, float b, float t)
{
    f->l = l; f->r = r; f->b = b; f->t = t;
    f->il = 1 / sqrtf(1 + l * l); f->ir = 1 / sqrtf(1 + r * r); f->ib = 1 / sqrtf(1 + b * b); f->it = 1 / sqrtf(1 + t * t);
}

// Which parts of the screen show the zone the camera is not in: the rectangles around the openings between the zones.
static void find_visible(Renderer *r)
{
    const Level *l = r->lv;
    const float tx = r->cx / r->fx * 1.02f, ty = r->cy / r->fy * 1.02f;
    r->zone = level_zone(l, r->pos);
    const int other = r->zone ^ 1;
    r->nvis[0] = r->nvis[1] = 0;
    frustum_set(&r->vis[r->zone][0], -tx, tx, -ty, ty); r->nvis[r->zone] = 1;
    const float *iv = l->h->in_view, vx = r->pos.x - iv[0], vz = r->pos.z - iv[1];
    if (r->zone == ZONE_OUT && iv[2] > 0 && vx * vx + vz * vz > iv[2] * iv[2]) return;     // too far: opaque cards fill the windows
    if (!l->nportal) { r->vis[other][0] = r->vis[r->zone][0]; r->nvis[other] = 1; return; }
    for (u32 i = 0; i < l->nportal; i++) {
        const Portal *p = &l->portal[i];
        Vec3 d = v3sub(r->pos, v3(p->c[0], p->c[1], p->c[2]));
        float side = d.x * p->out[0] + d.y * p->out[1] + d.z * p->out[2];
        if ((r->zone == ZONE_IN ? side : -side) > 0.05f) continue;             // looking at it from the wrong side
        // view-space corners, clipped to the near plane, then the bounding rectangle of what is left
        float q[4][3], x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f; int any = 0;
        for (int k = 0; k < 4; k++) {
            Vec3 c = v3sub(v3(p->q[k][0], p->q[k][1], p->q[k][2]), r->pos);
            q[k][0] = v3dot(c, r->right); q[k][1] = v3dot(c, r->up); q[k][2] = v3dot(c, r->fwd);
        }
        for (int k = 0; k < 4; k++) {
            const float *a = q[k], *b = q[(k + 1) & 3], n = 0.02f;
            float pt[2][3]; int m = 0;
            if (a[2] >= n) memcpy(pt[m++], a, 12);
            if ((a[2] >= n) != (b[2] >= n)) { float t = (n - a[2]) / (b[2] - a[2]); for (int j = 0; j < 3; j++) pt[m][j] = a[j] + (b[j] - a[j]) * t; m++; }
            for (int j = 0; j < m; j++) {
                float iz = 1.0f / pt[j][2], x = pt[j][0] * iz, y = pt[j][1] * iz;
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
                any = 1;
            }
        }
        if (v3dot(d, d) < 0.6f * 0.6f || fabsf(side) < 0.12f) { x0 = -tx; x1 = tx; y0 = -ty; y1 = ty; any = 1; }  // standing in it
        x0 -= 0.004f; x1 += 0.004f; y0 -= 0.004f; y1 += 0.004f;
        if (x0 < -tx) x0 = -tx;
        if (x1 > tx) x1 = tx;
        if (y0 < -ty) y0 = -ty;
        if (y1 > ty) y1 = ty;
        if (!any || x0 >= x1 || y0 >= y1) continue;
        if (r->nvis[other] < MAX_VIS) frustum_set(&r->vis[other][r->nvis[other]++], x0, x1, y0, y1);
        else {                                                                 // too many: grow the last one
            Frustum *f = &r->vis[other][MAX_VIS - 1];
            frustum_set(f, x0 < f->l ? x0 : f->l, x1 > f->r ? x1 : f->r, y0 < f->b ? y0 : f->b, y1 > f->t ? y1 : f->t);
        }
    }
}

static void seq_begin(Renderer *r);
void rdr_begin(Renderer *r, const Camera *cam, QW *buf, u32 qw, int back)
{
    float cp = cosf(cam->pitch), sp = sinf(cam->pitch), cy = cosf(cam->yaw), sy = sinf(cam->yaw);
    r->pos = cam->pos;
    r->fwd = v3(sy * cp, sp, cy * cp);
    float l = sqrtf(r->fwd.z * r->fwd.z + r->fwd.x * r->fwd.x);
    r->right = v3(-r->fwd.z / l, 0, r->fwd.x / l);
    r->up = v3cross(r->right, r->fwd);
    r->fy = (SCREEN_H * 0.5f) / tanf(FOV_Y_DEG * 0.5f * 3.14159265f / 180.0f);
    r->fx = r->fy * (((float)SCREEN_W / SCREEN_H) / (4.0f / 3.0f));            // 512 pixels across a 4:3 screen
    r->cx = SCREEN_W * 0.5f; r->cy = SCREEN_H * 0.5f;
    r->zs = ZMAX / (1.0f / NEAR_PLANE - 1.0f / FAR_PLANE); r->zoff = r->zs / FAR_PLANE;
    seq_begin(r);
    r->cur_ok = 0; r->nclip = 0; r->mirror = 0; r->flicker = 1;
    r->st_vu = r->st_ee = r->st_up = r->st_groups = r->st_batches = r->st_scan = r->st_state = 0;
    find_visible(r);
    for (int z = 0; z < 2; z++) if (r->nvis[z]) {
        Frustum u = r->vis[z][0];
        for (int i = 1; i < r->nvis[z]; i++) { const Frustum *f = &r->vis[z][i]; frustum_set(&u, f->l < u.l ? f->l : u.l, f->r > u.r ? f->r : u.r, f->b < u.b ? f->b : u.b, f->t > u.t ? f->t : u.t); }
        r->uni[z] = u;
    }
    chain_begin(&r->c, buf, qw);

    // drawing environment, then clear colour and depth with 64-pixel columns (one GS page wide)
    QW *q = chain_direct(&r->c, 16 + 2 * SCREEN_W / 64);
    giftag_ad(q++, 15 + 2 * SCREEN_W / 64, 1);
    ad(q++, GS_FRAME_1, (u64)(back ? VP_FB1 : VP_FB0) | ((u64)(SCREEN_W / 64) << 16) | ((u64)PSMCT32 << 24));
    ad(q++, GS_ZBUF_1, ZBUF(0));
    ad(q++, GS_XYOFFSET_1, (u64)(GS_OFX * 16) | ((u64)(GS_OFY * 16) << 32));
    ad(q++, GS_SCISSOR_1, (u64)(SCREEN_W - 1) << 16 | ((u64)(SCREEN_H - 1) << 48));
    ad(q++, GS_PRMODECONT, 1); ad(q++, GS_COLCLAMP, 1); ad(q++, GS_DTHE, 0); ad(q++, GS_FBA_1, 0); ad(q++, GS_PABE, 0); ad(q++, GS_SCANMSK, 0);
    ad(q++, GS_CLAMP_1, 0);                                                    // textures repeat
    ad(q++, GS_TEST_1, TEST_Z(1));
    ad(q++, GS_PRIM, PRIM_SPRITE);
    const int in = r->zone == ZONE_IN;
    ad(q++, GS_RGBAQ, in ? 0x80060708u : 0x80968C96u);
    ad(q++, GS_TEXFLUSH, 0);
    for (int x = 0; x < SCREEN_W; x += 64) {
        ad(q++, GS_XYZ2, (u64)((GS_OFX + x) * 16) | ((u64)(GS_OFY * 16) << 16));
        ad(q++, GS_XYZ2, (u64)((GS_OFX + x + 64) * 16) | ((u64)((GS_OFY + SCREEN_H) * 16) << 16));
    }
}

u32 rdr_end(Renderer *r)
{
    rdr_flush(r);
    QW *q = chain_direct(&r->c, 2);
    giftag_ad(q, 1, 1); ad(q + 1, GS_FINISH, 0);
    return chain_end(&r->c);
}

// ------------------------------------------------------------------ texture cache
// VRAM holds TEX_SLOTS textures. A missing one is uploaded inside the chain, right before its first use. The FLUSH in
// front (chain_direct) lets VU1 and PATH1 finish drawing with the old contents. Which slot to give up? Consecutive frames
// bind their textures in nearly the same order, so last frame's sequence tells when each texture is needed next: the one
// needed last goes. (Least-recently-used is the worst choice for a sequence that repeats and is longer than the cache.)
static void seq_begin(Renderer *r)
{
    r->cur_seq ^= 1; r->nseq[r->cur_seq] = 0; r->seq_pos = 0;
    memset(r->seq_head, 0xFF, sizeof(r->seq_head));
    const u16 *p = r->seq[r->cur_seq ^ 1];
    for (int i = r->nseq[r->cur_seq ^ 1] - 1; i >= 0; i--) { r->seq_next[i] = r->seq_head[p[i]]; r->seq_head[p[i]] = (s16)i; }
}
static int victim(Renderer *r)
{
    int s = 0, far = -1;
    for (int i = 0; i < TEX_SLOTS; i++) {
        const int t = r->slot_tex[i]; if (t < 0) return i;
        int h = r->seq_head[t];
        while (h >= 0 && h < r->seq_pos) h = r->seq_next[h];
        r->seq_head[t] = (s16)h;
        const int d = r->slot_use[i] == r->use ? -1 : h < 0 ? 10000 + (int)(r->use - r->slot_use[i]) : h;       // never the one in use
        if (d > far) { far = d; s = i; }
    }
    return s;
}

static u32 tex_bind(Renderer *r, int tex)
{
    {
        const int c = r->cur_seq; if (r->nseq[c] < MAX_BINDS) r->seq[c][r->nseq[c]++] = (u16)tex;
        int h = r->seq_head[tex]; while (h >= 0 && h < r->seq_pos) h = r->seq_next[h];
        if (h >= 0) { r->seq_pos = h + 1; h = r->seq_next[h]; }                // this is where we are in last frame's sequence
        r->seq_head[tex] = (s16)h;
    }
    int s = r->tex_slot[tex];
    if (s < 0) {
        s = victim(r);
        if (r->slot_tex[s] >= 0) r->tex_slot[r->slot_tex[s]] = -1;
        r->slot_tex[s] = (s16)tex; r->tex_slot[tex] = (s16)s; r->st_up++;
        const LvTex *t = &r->lv->tex[tex];
        const QW *src = (const QW *)(r->lv->texdata + t->dat);
        static const u8 ofs[6] = { 0, 64, 80, 84, 85, 86 };                    // block offsets of the levels and the palette
        const u32 tbp = VP_TEX * 32 + (u32)s * 96;
        for (u32 l = 0; l <= t->nlevel; l++) {
            const int clut = l == t->nlevel;
            const u32 w = clut ? 16 : 128u >> l, qwc = clut ? 64 : w * w / 16;
            QW *q = chain_direct(&r->c, 6);
            giftag_ad(q, 4, 0);
            ad(q + 1, GS_BITBLTBUF, ((u64)(tbp + ofs[clut ? 5 : l]) << 32) | ((u64)(clut ? 1 : 2) << 48) | ((u64)(clut ? PSMCT32 : PSMT8) << 56));
            ad(q + 2, GS_TRXPOS, 0); ad(q + 3, GS_TRXREG, (u64)w | ((u64)w << 32)); ad(q + 4, GS_TRXDIR, 0);
            giftag_image(q + 5, qwc);
            chain_direct_ref(&r->c, src, qwc); src += qwc;
        }
        QW *q = chain_direct(&r->c, 2);
        giftag_ad(q, 1, 1); ad(q + 1, GS_TEXFLUSH, 0);
    }
    r->slot_use[s] = ++r->use;
    return VP_TEX * 32 + (u32)s * 96;
}

// ------------------------------------------------------------------ state
static inline void setf(QW *q, float a, float b, float c, float d) { float *f = (float *)q; f[0] = a; f[1] = b; f[2] = c; f[3] = d; }
static inline void setu(QW *q, u32 a, u32 b, u32 c, u32 d) { u32 *f = (u32 *)q; f[0] = a; f[1] = b; f[2] = c; f[3] = d; }

static inline int prim_bits(const State *s)
{ return PR_IIP | (s->tex >= 0 ? PR_TME : 0) | (s->amode != AM_NONE && s->amode != AM_CUTOUT ? PR_ABE : 0); }

// Camera constants for one pass. mirror: the world is reflected in the plane y = h.
static void set_view(Renderer *r, int mirror, float h)
{
    rdr_flush(r);
    const float G = 1.0f / GUARD_PX;
    float (*m)[4] = r->m;
    const float *R = &r->right.x, *U = &r->up.x, *F = &r->fwd.x;
    for (int i = 0; i < 3; i++) { m[i][0] = R[i] * r->fx * G; m[i][1] = -U[i] * r->fy * G; m[i][2] = m[i][3] = F[i]; }
    m[3][0] = -v3dot(r->right, r->pos) * r->fx * G; m[3][1] = v3dot(r->up, r->pos) * r->fy * G;
    m[3][3] = -v3dot(r->fwd, r->pos); m[3][2] = m[3][3] - 2 * NEAR_PLANE;     // |z| <= w exactly when w >= near
    if (mirror) for (int k = 0; k < 4; k++) { m[3][k] += 2 * h * m[1][k]; m[1][k] = -m[1][k]; }
    r->mirror = mirror; r->mirror_y = h; r->cur_ok = 0;
    for (int k = 0; k < 4; k++) { r->ms[k][0] = m[k][0] * (GUARD_PX * 2 / SCREEN_W); r->ms[k][1] = m[k][1] * (GUARD_PX * 2 / SCREEN_H); r->ms[k][2] = m[k][2]; r->ms[k][3] = m[k][3]; }
    QW *q = chain_cnt(&r->c, 7, VIF_UNPACK(UNPACK_V4_32, 7, 0));
    setu(q, 6, 0, VU_ENTRY_STD, 0);
    memcpy(q + 1, m, 64);
    setf(q + 5, GUARD_PX, GUARD_PX, r->zs / 16, 0);
    setf(q + 6, GX2048, GX2048, -r->zoff / 16, 0);
    r->c.pend = VIF_MSCAL(0);
}

void rdr_state(Renderer *r, const State *s)
{
    if (r->cur_ok && !memcmp(&r->cur, s, sizeof(*s))) return;
    rdr_flush(r);
    r->cur = *s; r->cur_ok = 1; r->st_state++;
    const u32 tbp = s->tex >= 0 ? tex_bind(r, s->tex) : 0;
    const int fx = s->prog == VU_ENTRY_FX, nc = fx ? 6 : 2, ng = s->tex >= 0 ? 8 : 4;
    QW *q = chain_cnt(&r->c, 1 + nc + ng, VIF_UNPACK(UNPACK_V4_32, 1 + nc + ng, 0));
    setu(q++, nc, 6, s->prog, ng);
    setu(q++, 0, (1u << 14) | ((PRIM_STRIP | prim_bits(s)) << 15) | (3u << 28), 0x512, 0);          // PACKED ST RGBAQ XYZ2
    setu(q, s->twosided ? 0x02 : 0x22, 0, 0, 0); ((float *)q)[3] = r->mirror ? 1.0f : -1.0f; q++;
    if (fx) {
        setf(q++, r->pos.x, r->mirror ? 2 * r->mirror_y - r->pos.y : r->pos.y, r->pos.z, 0);
        setf(q++, s->fres[0], s->fres[1], s->fres[2], 0);
        setf(q++, s->scroll[0], s->scroll[1], 0, 0);
        setf(q++, s->col[0], s->col[1], s->col[2], s->col[3]);
    }
    giftag_ad(q++, ng - 1, 1);
    if (s->tex >= 0) {
        const LvTex *t = &r->lv->tex[s->tex];
        const u64 tcc = (t->flags & LTF_ALPHA) ? 1 : 0;
        ad(q++, GS_TEX0_1, (u64)tbp | (2ull << 14) | ((u64)PSMT8 << 20) | (7ull << 26) | (7ull << 30) | (tcc << 34) | ((u64)(tbp + 86) << 37) | (1ull << 61));
        if (t->nlevel > 1) {
            const int k = (int)(s->k * 16.0f + (s->k >= 0 ? 0.5f : -0.5f));
            ad(q++, GS_TEX1_1, (4ull << 2) | (1ull << 5) | (5ull << 6) | ((u64)(k & 0xFFF) << 32));  // trilinear, 5 levels
        } else ad(q++, GS_TEX1_1, (1ull << 5) | (1ull << 6));
        ad(q++, GS_MIPTBP1_1, (u64)(tbp + 64) | (2ull << 14) | ((u64)(tbp + 80) << 20) | (2ull << 34) | ((u64)(tbp + 84) << 40) | (2ull << 54));
        ad(q++, GS_MIPTBP2_1, (u64)(tbp + 85) | (2ull << 14));
    }
    static const u64 alpha[] = { ALPHA(0, 1, 0, 1, 0), ALPHA(0, 1, 0, 1, 0), ALPHA(0, 1, 0, 1, 0), ALPHA(0, 1, 0, 1, 0), ALPHA(0, 2, 0, 1, 0),
                                 ALPHA(1, 2, 0, 2, 0), ALPHA(2, 1, 0, 1, 0), ALPHA(1, 1, 0, 1, 0) };
    ad(q++, GS_ALPHA_1, alpha[s->amode]);
    ad(q++, GS_TEST_1, TEST_Z(s->amode == AM_ZCLEAR ? 1 : 2) | (s->amode == AM_CUTOUT || s->amode == AM_BLENDCUT ? TEST_ACUT : 0));
    ad(q++, GS_ZBUF_1, ZBUF(s->amode == AM_ADD || s->amode == AM_MUL || s->amode == AM_SHADOW));
    r->c.pend = VIF_MSCAL(0);
}

static void material_state(Renderer *r, const Material *m, State *s)
{
    const u32 f = m->flags;
    memset(s, 0, sizeof(*s));
    s->tex = m->tex; s->k = m->k; s->twosided = (f & MF_TWOSIDED) != 0; s->prog = VU_ENTRY_STD;
    s->amode = f & MF_MUL ? AM_MUL : f & MF_ADD ? AM_ADD : (f & MF_BLEND) && (f & MF_CUTOUT) ? AM_BLENDCUT :
               f & (MF_BLEND | MF_WATER | MF_FLOOR) ? AM_VERTEX : f & MF_CUTOUT ? AM_CUTOUT : AM_NONE;
    if (!(f & (MF_WATER | MF_FLOOR | MF_SCROLL_WATER | MF_SCROLL_CLOUD | MF_SCROLL_MIST | MF_FLICKER))) return;
    s->prog = VU_ENTRY_FX;
    s->col[0] = s->col[1] = s->col[2] = s->col[3] = 1;
    const float t = r->time;
    float su = 0, sv = 0;
    if (f & MF_SCROLL_WATER) { su = t * 0.011f; sv = t * 0.007f; }
    if (f & MF_SCROLL_CLOUD) { su = t * 0.0016f; sv = t * 0.0007f; }
    if (f & MF_SCROLL_MIST) { su = t * 0.0040f; sv = t * 0.0013f; }
    s->scroll[0] = su - floorf(su); s->scroll[1] = sv - floorf(sv);
    if (f & MF_FLICKER) s->col[3] = r->flicker;
    // Schlick Fresnel. Water (n = 1.33) reflects 2% head-on and all of it at grazing angles; varnished wood 5% to 45%.
    // What is not reflection is the surface itself, so alpha = 128 * (1 - reflection).
    if (f & MF_WATER) { s->col[3] = 0; s->fres[0] = 125.44f; s->fres[2] = -125.44f; }
    if (f & MF_FLOOR) { s->col[3] = 0; s->fres[0] = 121.6f; s->fres[1] = -51.2f; }
}

// ------------------------------------------------------------------ ready-made triangles (kicked by the state program)
#define CLIP_MAX 117                           // vertices per kick, a multiple of 3
static QW clipbuf[CLIP_MAX * 2] __attribute__((aligned(16)));

void rdr_flush(Renderer *r)
{
    if (!r->nclip) return;
    const int n = r->nclip, ng = 3 + 2 * n;
    r->nclip = 0;
    QW *q = chain_cnt(&r->c, 1 + ng, VIF_UNPACK(UNPACK_V4_32, 1 + ng, 0));
    setu(q, 0, 0, r->cur.prog, ng);
    giftag_ad(q + 1, 1, 0); ad(q + 2, GS_PRIM, PRIM_TRI | prim_bits(&r->cur));
    giftag_verts(q + 3, n);
    memcpy(q + 4, clipbuf, (size_t)n * 32);
    r->c.pend = VIF_MSCAL(0);
    r->st_ee += n / 3;
}

static inline void put_vert(Renderer *r, int x, int y, u32 z, float q, float u, float v, u32 rgba)
{
    GsTVert *t = (GsTVert *)&clipbuf[r->nclip++ * 2];
    t->s = u * q; t->t = v * q; t->rgba = rgba; t->q = q; t->x = (u16)x; t->y = (u16)y; t->zf = z; t->pad = 0;
}

void rdr_screen_quad(Renderer *r, float x0, float y0, float x1, float y1, const u32 rgba[4], int textured)
{
    if (r->nclip + 6 > CLIP_MAX) rdr_flush(r);
    const int X0 = (int)((x0 + GS_OFX) * 16.0f), X1 = (int)((x1 + GS_OFX) * 16.0f), Y0 = (int)((y0 + GS_OFY) * 16.0f), Y1 = (int)((y1 + GS_OFY) * 16.0f);
    const u32 z = (u32)ZMAX; (void)textured;
    put_vert(r, X0, Y0, z, 1, 0, 0, rgba[0]); put_vert(r, X1, Y0, z, 1, 1, 0, rgba[1]); put_vert(r, X1, Y1, z, 1, 1, 1, rgba[2]);
    put_vert(r, X0, Y0, z, 1, 0, 0, rgba[0]); put_vert(r, X1, Y1, z, 1, 1, 1, rgba[2]); put_vert(r, X0, Y1, z, 1, 0, 1, rgba[3]);
}

// ------------------------------------------------------------------ clipping
typedef struct { float x, y, z, w, r, g, b, a, u, v; } CV;
#define CV_N 10
static CV tv[VU_MAXV]; static u8 tg[VU_MAXV];     // vertices and the planes to clip them against

static int clip_plane(const CV *in, int n, CV *out, int axis, float s, float off)      // keep s * axis + w + off >= 0
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        const CV *p = &in[i], *q = &in[i + 1 < n ? i + 1 : 0];
        const float dp = s * (&p->x)[axis] + p->w + off, dq = s * (&q->x)[axis] + q->w + off;
        if (dp >= 0) out[m++] = *p;
        if ((dp >= 0) != (dq >= 0)) {
            const float t = dp / (dp - dq); const float *a = &p->x, *b = &q->x; float *o = &out[m++].x;
            for (int k = 0; k < CV_N; k++) o[k] = a[k] + (b[k] - a[k]) * t;
        }
    }
    return m;
}

static inline u32 clamp255(float v) { int i = (int)v; return (u32)(i < 0 ? 0 : i > 255 ? 255 : i); }

static void clip_tri(Renderer *r, const CV *a, const CV *b, const CV *c, u32 codes, int twosided)
{
    // Start at the same corner whatever the strip's order: a detail layer is the same triangle again, and only the same sums give the same depth.
    if (b->x < a->x && b->x <= c->x) { const CV *t = a; a = b; b = c; c = t; } else if (c->x < a->x && c->x < b->x) { const CV *t = c; c = b; b = a; a = t; }
    CV p[2][12]; int n = 3, k = 0;
    p[0][0] = *a; p[0][1] = *b; p[0][2] = *c;
    if (codes & 1) { n = clip_plane(p[k], n, p[k ^ 1], 0, 0, -NEAR_PLANE); k ^= 1; if (n < 3) return; }
    if (codes & 30) for (int e = 0; e < 4; e++) { n = clip_plane(p[k], n, p[k ^ 1], e >> 1, e & 1 ? -1.0f : 1.0f, 0); k ^= 1; if (n < 3) return; }
    int X[12], Y[12]; u32 Z[12], C[12]; float Q[12], area = 0;
    for (int i = 0; i < n; i++) {
        const CV *v = &p[k][i];
        const float q = 1.0f / (v->w < NEAR_PLANE ? NEAR_PLANE : v->w), z = r->zs * q - r->zoff;
        Q[i] = q; X[i] = (int)((GX2048 + GUARD_PX * v->x * q) * 16.0f); Y[i] = (int)((GX2048 + GUARD_PX * v->y * q) * 16.0f);
        Z[i] = z < 0 ? 0 : z > ZMAX ? (u32)ZMAX : (u32)z;
        C[i] = clamp255(v->r) | clamp255(v->g) << 8 | clamp255(v->b) << 16 | clamp255(v->a) << 24;
    }
    for (int i = 1; i + 1 < n; i++) area += (float)(X[i] - X[0]) * (float)(Y[i + 1] - Y[0]) - (float)(X[i + 1] - X[0]) * (float)(Y[i] - Y[0]);
    if (!twosided && (r->mirror ? area <= 0 : area >= 0)) return;
    const CV *v = p[k];
    for (int i = 1; i + 1 < n; i++) {
        if (r->nclip + 3 > CLIP_MAX) rdr_flush(r);
        put_vert(r, X[0], Y[0], Z[0], Q[0], v[0].u, v[0].v, C[0]);
        put_vert(r, X[i], Y[i], Z[i], Q[i], v[i].u, v[i].v, C[i]);
        put_vert(r, X[i + 1], Y[i + 1], Z[i + 1], Q[i + 1], v[i + 1].u, v[i + 1].v, C[i + 1]);
    }
}

// Clip-space position and outcodes of vertex i. 
static inline void classify(const Renderer *r, int i, float x, float y, float z)
{
    const float (*m)[4] = (const float (*)[4])r->m;
    CV *t = &tv[i];
    const float cx = m[3][0] + m[0][0] * x + m[1][0] * y + m[2][0] * z, cy = m[3][1] + m[0][1] * x + m[1][1] * y + m[2][1] * z;
    const float w = m[3][3] + m[0][3] * x + m[1][3] * y + m[2][3] * z;
    t->x = cx; t->y = cy; t->w = w;
    u32 g = 0;
    if (w < NEAR_PLANE) g = 1;
    if (cx < -w) g |= 2; if (cx > w) g |= 4; if (cy < -w) g |= 8; if (cy > w) g |= 16;
    tg[i] = (u8)g;
}

// Which vertices does VU1 reject? This runs over every vertex of every batch near the camera, so on the PS2 it is done by
// VU0 with the same operations in the same order as the VU1 program: both must agree on each vertex, or a triangle would be
// drawn twice or not at all. code[i] = 0: drawn by VU1.
#define CM(m) ((const float (*)[4])(m))
static u8 vcode[VU_MAXV + 4], scode[VU_MAXV + 4], vdone[VU_MAXV];    // scode: the same test against the screen edges
#ifdef _EE
static inline void vu0_matrix(const float (*m)[4])
{ __asm__ volatile("lqc2 $vf4, 0(%0)\n lqc2 $vf5, 16(%0)\n lqc2 $vf6, 32(%0)\n lqc2 $vf7, 48(%0)\n" : : "r"(m)); }

#define XFORM(v) "vmulaw.xyzw $ACC, $vf7, $vf0w\n vmaddax.xyzw $ACC, $vf4, " v "x\n vmadday.xyzw $ACC, $vf5, " v "y\n vmaddz.xyzw " v ", $vf6, " v "z\n"
#define FLAGS "vclipw.xyz $vf1, $vf1w\n vclipw.xyz $vf2, $vf2w\n vclipw.xyz $vf3, $vf3w\n vclipw.xyz $vf8, $vf8w\n vnop\n vnop\n vnop\n vnop\n vnop\n cfc2 %0, $18\n"
static inline u32 put_codes(u8 *c, u32 f)      // the clip flag register keeps the last four results, 6 bits each
{ c[0] = (u8)((f >> 18) & 63); c[1] = (u8)((f >> 12) & 63); c[2] = (u8)((f >> 6) & 63); c[3] = (u8)(f & 63); return f; }

static u32 scan_level(const float (*m)[4], const float *h, const s16 *p, int n, u8 *code)
{
    u32 any = 0, f;
    vu0_matrix(m);
    __asm__ volatile("lqc2 $vf9, 0(%0)\n lqc2 $vf10, 16(%0)\n" : : "r"(h));    // centre, scale
    for (int i = 0; i < n; i += 4, p += 16) {
        __asm__ volatile(
            "lq $8, 0(%1)\n lq $9, 16(%1)\n"
            "pextlh $10, $8, $0\n pextuh $11, $8, $0\n pextlh $12, $9, $0\n pextuh $13, $9, $0\n"
            "psraw $10, $10, 16\n psraw $11, $11, 16\n psraw $12, $12, 16\n psraw $13, $13, 16\n"
            "qmtc2 $10, $vf1\n qmtc2 $11, $vf2\n qmtc2 $12, $vf3\n qmtc2 $13, $vf8\n"
            "vitof0.xyzw $vf1, $vf1\n vitof0.xyzw $vf2, $vf2\n vitof0.xyzw $vf3, $vf3\n vitof0.xyzw $vf8, $vf8\n"
            "vmulaw.xyz $ACC, $vf9, $vf0w\n vmaddx.xyz $vf1, $vf1, $vf10x\n vmaddx.xyz $vf2, $vf2, $vf10x\n vmaddx.xyz $vf3, $vf3, $vf10x\n vmaddx.xyz $vf8, $vf8, $vf10x\n"
            XFORM("$vf1") XFORM("$vf2") XFORM("$vf3") XFORM("$vf8") FLAGS
            : "=r"(f) : "r"(p) : "$8", "$9", "$10", "$11", "$12", "$13");
        any |= put_codes(code + i, f & (i + 4 <= n ? 0xFFFFFF : 0xFFFFFF << (6 * (i + 4 - n))));
    }
    return any;
}
static u32 scan_dyn(const float (*m)[4], const float *p, int n, u8 *code)
{
    u32 any = 0, f;
    vu0_matrix(m);
    for (int i = 0; i < n; i += 4, p += 16) {
        __asm__ volatile("lqc2 $vf1, 0(%1)\n lqc2 $vf2, 16(%1)\n lqc2 $vf3, 32(%1)\n lqc2 $vf8, 48(%1)\n"
            XFORM("$vf1") XFORM("$vf2") XFORM("$vf3") XFORM("$vf8") FLAGS : "=r"(f) : "r"(p));
        any |= put_codes(code + i, f & (i + 4 <= n ? 0xFFFFFF : 0xFFFFFF << (6 * (i + 4 - n))));
    }
    return any;
}
#else
static u32 scan_dyn(const float (*m)[4], const float *p, int n, u8 *code)
{
    u32 any = 0;
    for (int i = 0; i < n; i++, p += 4) {
        float c[4]; for (int k = 0; k < 4; k++) c[k] = m[3][k] + m[0][k] * p[0] + m[1][k] * p[1] + m[2][k] * p[2];
        const float w = fabsf(c[3]); int f = 0;
        for (int k = 0; k < 3; k++) f |= (c[k] > w) << (2 * k) | (c[k] < -w) << (2 * k + 1);
        any |= code[i] = (u8)f;
    }
    return any;
}
static u32 scan_level(const float (*m)[4], const float *h, const s16 *p, int n, u8 *code)
{
    float v[VU_MAXV][4]; for (int i = 0; i < n; i++) for (int k = 0; k < 3; k++) v[i][k] = h[k] + p[i * 4 + k] * h[4];
    return scan_dyn(m, v[0], n, code);
}
#endif

// Draw what VU1 leaves out. Only the vertices of those triangles are set up (load), and most triangles then turn out to be
// off screen altogether.
typedef struct { Renderer *r; const float *h; const s16 *p, *uv; const u8 *c; const float *dp, *duv; int fx; } ClipSrc;
static void load_vert(const ClipSrc *s, int i)
{
    if (vdone[i]) return;
    vdone[i] = 1;
    const Renderer *r = s->r; const float *h = s->h;
    if (s->dp) classify(r, i, s->dp[i * 4], s->dp[i * 4 + 1], s->dp[i * 4 + 2]);
    else classify(r, i, h[0] + s->p[i * 4] * h[4], h[1] + s->p[i * 4 + 1] * h[4], h[2] + s->p[i * 4 + 2] * h[4]);
}
static void load_attr(const ClipSrc *s, int i)
{
    if (vdone[i] == 2) return;
    vdone[i] = 2;
    CV *t = &tv[i]; const u8 *c = s->c + i * 4; const Renderer *r = s->r;
    t->r = c[0]; t->g = c[1]; t->b = c[2]; t->a = c[3];
    if (s->dp) { t->u = s->duv[i * 2]; t->v = s->duv[i * 2 + 1]; return; }
    const float *h = s->h; const s16 *p = s->p + i * 4;
    t->u = s->uv[i * 2] * h[3]; t->v = s->uv[i * 2 + 1] * h[3];
    if (!s->fx) return;
    const State *st = &r->cur;
    t->u += st->scroll[0]; t->v += st->scroll[1]; t->r *= st->col[0]; t->g *= st->col[1]; t->b *= st->col[2];
    const float ex = h[0] + p[0] * h[4] - r->pos.x, ez = h[2] + p[2] * h[4] - r->pos.z;
    const float ey = h[1] + p[1] * h[4] - (r->mirror ? 2 * r->mirror_y - r->pos.y : r->pos.y);
    const float k = 1 - fabsf(ey) / sqrtf(ex * ex + ey * ey + ez * ez + 1e-6f), k2 = k * k;
    t->a = t->a * st->col[3] + st->fres[0] + k2 * k2 * (st->fres[1] + st->fres[2] * k);
}
static void clip_tris(const ClipSrc *s, int n)
{
    Renderer *r = s->r; const int two = r->cur.twosided;
    memset(vdone, 0, (size_t)n);
    for (int i = 2; i < n; i++) {
        if (!(vcode[i] | vcode[i - 1] | vcode[i - 2])) continue;
        const float w = s->dp ? s->dp[i * 4 + 3] : s->p[i * 4 + 3];
        if (w == 0) continue;
        if (scode[i] & scode[i - 1] & scode[i - 2]) continue;                  // all three beyond the same edge
        for (int k = i - 2; k <= i; k++) { load_vert(s, k); load_attr(s, k); }
        const u32 g = tg[i] | tg[i - 1] | tg[i - 2];
        if (w > 0) clip_tri(r, &tv[i - 2], &tv[i - 1], &tv[i], g, two); else clip_tri(r, &tv[i - 1], &tv[i - 2], &tv[i], g, two);
    }
}

static void clip_batch(Renderer *r, const VBatch *b)
{
    const QW *d = r->lv->vif + b->dat; const int n = (int)b->nvert;
    ClipSrc s; memset(&s, 0, sizeof(s));
    s.r = r; s.h = (const float *)(d + 1); s.p = (const s16 *)(d + 4); s.uv = s.p + 4 * n + 2; s.c = (const u8 *)(s.uv + 2 * n + 2);
    s.fx = r->cur.prog == VU_ENTRY_FX;
    r->st_scan++;
    if (!scan_level(CM(r->m), s.h, s.p, n, vcode)) return;
    scan_level(CM(r->ms), s.h, s.p, n, scode);
    clip_tris(&s, n);
}

// ------------------------------------------------------------------ level geometry
static inline void to_view(const Renderer *r, float x, float y, float z, float *v)
{
    if (r->mirror) y = 2 * r->mirror_y - y;
    const float dx = x - r->pos.x, dy = y - r->pos.y, dz = z - r->pos.z;
    v[0] = dx * r->right.x + dy * r->right.y + dz * r->right.z;
    v[1] = dx * r->up.x + dy * r->up.y + dz * r->up.z;
    v[2] = dx * r->fwd.x + dy * r->fwd.y + dz * r->fwd.z;
}

// Sphere against the visible rectangles of a zone: 0 = hidden, 1 = partly, 2 = entirely inside one of them.
static inline int sphere_vis(const Frustum *f, int n, const float *v, float rad)
{
    int best = 0;
    if (v[2] + rad < NEAR_PLANE) return 0;
    for (int i = 0; i < n; i++, f++) {
        const float a = (v[0] - f->l * v[2]) * f->il, b = (f->r * v[2] - v[0]) * f->ir, c = (v[1] - f->b * v[2]) * f->ib, d = (f->t * v[2] - v[1]) * f->it;
        if (a < -rad || b < -rad || c < -rad || d < -rad) continue;
        if (a > rad && b > rad && c > rad && d > rad) return 2;
        best = 1;
    }
    return best;
}

int rdr_sphere_visible(const Renderer *r, int zone, Vec3 c, float rad)
{ float v[3]; to_view(r, c.x, c.y, c.z, v); return sphere_vis(r->vis[zone], r->nvis[zone], v, rad); }

// 1 = no vertex in the sphere can touch the near plane or the guard band: VU1 draws everything
static inline int sphere_safe(const Renderer *r, const float *v, float rad)
{
    const float gx = GUARD_PX / r->fx, gy = GUARD_PX / r->fy;                  // about 5.4 and 4.6
    if (v[2] - rad < NEAR_PLANE * 1.05f) return 0;
    return (gx * v[2] - fabsf(v[0])) > rad * (gx + 1) && (gy * v[2] - fabsf(v[1])) > rad * (gy + 1);
}

static void draw_run(Renderer *r, const VBatch *b, u32 n)
{
    u32 q = 0;
    for (u32 i = 0; i < n; i++) { q += b[i].qwc; r->st_vu += b[i].ntri; }
    chain_ref(&r->c, r->lv->vif + b->dat, q, 0);
    r->st_batches += n;
}

static void draw_group(Renderer *r, const Group *g, const Material *m, State *st, u32 *last_mat)
{
    const Level *l = r->lv;
    const Frustum *f = r->vis[m->zone]; const int nf = r->nvis[m->zone];
    if (g->max2 > 0 || g->min2 > 0) {
        const float dx = g->lx - r->pos.x, dz = g->lz - r->pos.z, d2 = dx * dx + dz * dz;
        if ((g->max2 > 0 && d2 > g->max2) || d2 < g->min2) return;
    }
    float v[3];
    to_view(r, g->cx, g->cy, g->cz, v);
    if (nf > 1 && !sphere_vis(&r->uni[m->zone], 1, v, g->r)) return;
    const int vis = sphere_vis(f, nf, v, g->r);
    if (!vis) return;
    if (r->mirror == PASS_LAKE) {
        // a reflection is only seen where the line of sight to the mirrored object crosses the lake
        const float hy = g->cy > 0 ? g->cy : 0, t = r->pos.y / (r->pos.y + hy + 1e-3f);
        const float qx = r->pos.x + (g->cx - r->pos.x) * t, qz = r->pos.z + (g->cz - r->pos.z) * t, w = g->r * t + 25.0f;
        const float *lk = l->h->lake;
        if (qx < lk[0] - w || qx > lk[2] + w || qz < lk[1] - w || qz > lk[3] + w) return;
    }
    if (*last_mat != g->mat) { material_state(r, m, st); *last_mat = g->mat; }
    rdr_state(r, st);
    r->st_groups++;
    const VBatch *b = l->bat + g->first;
    const int safe = sphere_safe(r, v, g->r);
    if (vis == 2 && safe) { draw_run(r, b, g->count); return; }
    u32 run = 0, i;
    u32 need = 0;                                                              // batches with triangles to clip
    for (i = 0; i < g->count; i++) {
        to_view(r, b[i].cx, b[i].cy, b[i].cz, v);
        if (sphere_vis(f, nf, v, b[i].r)) {
            run++;
            if (!safe && !sphere_safe(r, v, b[i].r)) need |= 1u << i;
        } else if (run) { draw_run(r, b + i - run, run); run = 0; }
    }
    if (run) draw_run(r, b + i - run, run);
    for (i = 0; need; i++, need >>= 1) if (need & 1) clip_batch(r, b + i);
}

// part: 0 = everything, 1 = up to the water, 2 = the rest
static void draw_pass(Renderer *r, int pass, int part)
{
    const Level *l = r->lv; const u16 *list = l->list[pass];
    State st; u32 last = ~0u; int after = 0;
    for (u32 i = 0; i < l->nlist[pass]; i++) {
        const Group *g = &l->grp[list[i]]; const Material *m = &l->mat[g->mat];
        if (!r->nvis[m->zone]) continue;
        if (part) {                                                            // room glows also go over the characters
            if (m->flags & MF_WATER) after = 1;
            const int late = (after && !(m->flags & MF_FLOOR)) || ((m->flags & MF_ADD) && m->zone == ZONE_IN);
            if (late != (part == 2)) continue;
        }
        draw_group(r, g, m, &st, &last);
    }
}

static int any_visible(Renderer *r, u32 flag)  // can any group with this material flag be seen?
{
    const Level *l = r->lv;
    for (u32 i = 0; i < l->nlist[PASS_MAIN]; i++) {
        const Group *g = &l->grp[l->list[PASS_MAIN][i]]; const Material *m = &l->mat[g->mat];
        if (!(m->flags & flag) || !r->nvis[m->zone]) continue;
        float v[3]; to_view(r, g->cx, g->cy, g->cz, v);
        if (sphere_vis(r->vis[m->zone], r->nvis[m->zone], v, g->r)) return 1;
    }
    return 0;
}

// ------------------------------------------------------------------ dynamic geometry
static inline u32 packet_qw(int n) { return (u32)(16 + 16 + n * 16 + 4 + n * 8 + 4 + n * 4 + 8 + 15) / 16 + 2; }

// VIF data in the layout of a level batch, but with float positions and uvs. Returns the vertex streams to fill.
static QW *dyn_packet(Chain *c, int n, float **pos, float **uv, u32 **col)
{
    const u32 qw = packet_qw(n);
    QW *q = chain_cnt(c, qw, 0); u32 *w = (u32 *)q;
    setu(q, 0, 0, VIF_STCYCL(1, 1), VIF_UNPACK(UNPACK_V4_32, 2, 0));
    setf(q + 1, 0, 0, 0, 1);
    setf(q + 2, 1, 1, 1, 0); w[11] = (u32)n | 0x8000;
    setu(q + 3, VIF_STCYCL(3, 1), 0, 0, VIF_UNPACK(UNPACK_V4_32, n, 2));
    w += 16; *pos = (float *)w; w += n * 4;
    *w++ = VIF_UNPACK(UNPACK_V2_32, n, 3); *uv = (float *)w; w += n * 2;
    *w++ = VIF_UNPACK(UNPACK_V4_8, n, 4) | 0x4000; *col = w; w += n;
    *w++ = VIF_STCYCL(1, 1); *w++ = VIF_MSCNT;
    while (w < (u32 *)(q + qw)) *w++ = 0;
    return q;
}

static void clip_dv(Renderer *r, const float *pos, const float *uv, const u32 *col, int n)
{
    ClipSrc s; memset(&s, 0, sizeof(s));
    s.r = r; s.dp = pos; s.duv = uv; s.c = (const u8 *)col;
    r->st_scan++;
    if (!scan_dyn(CM(r->m), pos, n, vcode)) return;
    scan_dyn(CM(r->ms), pos, n, scode);
    clip_tris(&s, n);
}

void rdr_strip(Renderer *r, const DV *v, int n)
{
    float *p, *t; u32 *c;
    dyn_packet(&r->c, n, &p, &t, &c);
    for (int i = 0; i < n; i++, v++) {
        p[0] = v->x; p[1] = v->y; p[2] = v->z; p[3] = v->flag; p += 4;
        t[0] = v->u; t[1] = v->v; t += 2; *c++ = v->rgba;
        if (v->flag != 0) r->st_vu++;
    }
    clip_dv(r, p - n * 4, t - n * 2, c - n, n);
}

void rdr_quads(Renderer *r, const DV *v, int nq)
{
    DV b[VU_MAXV]; int n = 0;
    for (int i = 0; i < nq; i++, v += 4) {
        if (n + 4 > VU_MAXV) { rdr_strip(r, b, n); n = 0; }
        b[n] = v[0]; b[n + 1] = v[1]; b[n + 2] = v[3]; b[n + 3] = v[2];
        b[n].flag = b[n + 1].flag = 0; b[n + 2].flag = 1; b[n + 3].flag = -1; n += 4;
    }
    if (n) rdr_strip(r, b, n);
}

// Strips for the game's index lists, built the first time a list is seen (the topology of a mesh does not change).
#define DS_MESHES 16
#define DS_VERTS  24000
#define DS_TRIS   6000
typedef struct { const u16 *idx; int ntri; u32 sum; int first, nvert, varies; } DynStrip;
static DynStrip ds[DS_MESHES]; static int nds, ds_used;
static u16 ds_v[DS_VERTS]; static s8 ds_f[DS_VERTS];           // vertex index and flag; batches are cut every VU_MAXV

#define EH 8192
static s16 eh_head[EH]; static s16 eh_next[DS_TRIS * 3]; static u8 tri_used[DS_TRIS];
static inline u32 ehash(u32 a, u32 b) { u32 l = a < b ? a : b, h = a < b ? b : a; return (l * 31 + h * 1009) & (EH - 1); }

static int find_edge(const u16 *idx, u32 a, u32 b)             // an unused triangle on the edge a-b
{
    for (int e = eh_head[ehash(a, b)]; e >= 0; e = eh_next[e]) {
        const int t = e / 3, k = e % 3; const u16 *q = idx + t * 3; const u32 p0 = q[k], p1 = q[(k + 1) % 3];
        if (!tri_used[t] && ((p0 == a && p1 == b) || (p0 == b && p1 == a))) return t;
    }
    return -1;
}
static inline int wind(const u16 *q, u32 a, u32 b, u32 c)
{ return (q[0] == a && q[1] == b && q[2] == c) || (q[1] == a && q[2] == b && q[0] == c) || (q[2] == a && q[0] == b && q[1] == c) ? 1 : -1; }

static const DynStrip *dyn_strips(const u16 *idx, int nt)
{
    u32 sum = (u32)nt;
    for (int i = 0; i < nt * 3; i += 7) sum = sum * 33 + idx[i];
    for (int i = 0; i < nds; i++) if (ds[i].idx == idx) {
        if (ds[i].ntri != nt || ds[i].sum != sum) ds[i].varies = 1;            // a list rebuilt every frame: not worth stripping
        return &ds[i];
    }
    if (nt > DS_TRIS) nt = DS_TRIS;
    if (nds >= DS_MESHES || ds_used + nt * 3 + VU_MAXV > DS_VERTS) nds = ds_used = 0;       // start over
    DynStrip *d = &ds[nds++];
    d->idx = idx; d->ntri = nt; d->sum = sum; d->first = ds_used; d->varies = 0;
    memset(eh_head, 0xFF, sizeof(eh_head)); memset(tri_used, 0, sizeof(tri_used));
    for (int t = 0; t < nt; t++) for (int k = 0; k < 3; k++) {
        const u32 h = ehash(idx[t * 3 + k], idx[t * 3 + (k + 1) % 3]);
        eh_next[t * 3 + k] = eh_head[h]; eh_head[h] = (s16)(t * 3 + k);
    }
    u16 *v = ds_v + d->first; s8 *f = ds_f + d->first; int n = 0;
#define ROOM(k) do { if (n % VU_MAXV + (k) > VU_MAXV) while (n % VU_MAXV) { v[n] = v[n - 1]; f[n++] = 0; } } while (0)
    for (int t = 0; t < nt; t++) {
        const u16 *q = idx + t * 3;
        if (tri_used[t]) continue;
        tri_used[t] = 1;
        if (q[0] == q[1] || q[1] == q[2] || q[0] == q[2]) continue;
        ROOM(3);
        int k = find_edge(idx, q[1], q[2]) >= 0 ? 0 : find_edge(idx, q[2], q[0]) >= 0 ? 1 : 2;
        u32 a = q[k], b = q[(k + 1) % 3], c = q[(k + 2) % 3];
        v[n] = (u16)a; f[n++] = 0; v[n] = (u16)b; f[n++] = 0; v[n] = (u16)c; f[n++] = 1;
        for (;;) {
            if (n % VU_MAXV == 0) break;                                       // batch full: restart
            int e = find_edge(idx, b, c);
            if (e < 0) {
                e = find_edge(idx, a, c);
                if (e < 0 || n % VU_MAXV + 2 > VU_MAXV) break;
                v[n] = (u16)a; f[n++] = 0; b = c; c = a;                       // turn the corner with one extra vertex
            }
            const u16 *w = idx + e * 3; u32 x = w[0] != b && w[0] != c ? w[0] : w[1] != b && w[1] != c ? w[1] : w[2];
            tri_used[e] = 1;
            if (x == b || x == c) continue;
            v[n] = (u16)x; f[n++] = (s8)wind(w, b, c, x); a = b; b = c; c = x;
        }
    }
    d->nvert = n; ds_used += n;
    return d;
}

static void draw_dyn(Renderer *r, const DynMesh *m)
{
    if (!m->ntris) return;
    Vec3 lo = v3(1e9f, 1e9f, 1e9f), hi = v3(-1e9f, -1e9f, -1e9f);
    for (int i = 0; i < m->nverts; i++) {
        const DynVert *v = &m->verts[i];
        if (v->x < lo.x) lo.x = v->x; if (v->x > hi.x) hi.x = v->x;
        if (v->y < lo.y) lo.y = v->y; if (v->y > hi.y) hi.y = v->y;
        if (v->z < lo.z) lo.z = v->z; if (v->z > hi.z) hi.z = v->z;
    }
    const Vec3 c = v3scale(v3add(lo, hi), 0.5f), e = v3sub(hi, c); const float rad = sqrtf(v3dot(e, e));
    float cv[3]; to_view(r, c.x, c.y, c.z, cv);
    // only over the floor that reflects: someone outside must not hang from the plane of the cabin floor
    if (r->mirror && level_zone(r->lv, c) != (r->mirror == PASS_FLOOR ? ZONE_IN : ZONE_OUT)) return;
    if (r->mirror && r->mirror_y > c.y) return;
    { const int z = level_zone(r->lv, c); if (!sphere_vis(r->vis[z], r->nvis[z], cv, rad + 0.5f)) return; }
    const int safe = sphere_safe(r, cv, rad);
    State s; memset(&s, 0, sizeof(s));
    s.tex = m->tex >= 0 && m->tex < 16 ? (s16)r->gtex[m->tex] : -1; s.prog = VU_ENTRY_DYN; s.k = -1.0f;
    s.amode = m->flags & DYN_MUL ? AM_SHADOW : m->flags & DYN_ADD ? AM_ADD : m->flags & DYN_BLEND ? AM_VERTEX : AM_NONE;
    s.twosided = (m->flags & DYN_TWOSIDED) != 0;
    rdr_state(r, &s);
    const DynStrip *d = dyn_strips(m->idx, m->ntris);
    const int step = d->varies ? VU_MAXV / 3 * 3 : VU_MAXV, total = d->varies ? m->ntris * 3 : d->nvert;
    for (int i = 0; i < total; i += step) {
        const int n = total - i < step ? total - i : step;
        const u16 *ix = d->varies ? m->idx + i : ds_v + d->first + i; const s8 *fl = ds_f + d->first + i;
        float *p, *t; u32 *col;
        dyn_packet(&r->c, n, &p, &t, &col);
        for (int k = 0; k < n; k++) {
            const DynVert *v = &m->verts[ix[k]];
            p[0] = v->x; p[1] = v->y; p[2] = v->z; p[3] = d->varies ? (k % 3 == 2) : fl[k]; p += 4;
            t[0] = v->u; t[1] = v->v; t += 2; *col++ = *(const u32 *)&v->r;
        }
        if (!safe) clip_dv(r, p - n * 4, t - n * 2, col - n, n);
    }
    r->st_vu += m->ntris;
}

// ------------------------------------------------------------------ the frame
void rdr_scene(Renderer *r, const DynMesh *dm, int ndm)
{
    const Level *l = r->lv;
    set_view(r, 0, 0);
    clk(T_CULL);
    if (l->nlist[PASS_LAKE] && r->nvis[ZONE_OUT] && r->pos.y > 0 && any_visible(r, MF_WATER)) {
        set_view(r, PASS_LAKE, 0);
        draw_pass(r, PASS_LAKE, 0);
        for (int i = 0; i < ndm; i++) if (!(dm[i].flags & (DYN_MUL | DYN_ADD))) draw_dyn(r, &dm[i]);
        // reset the depth so that the real scene composes over the reflection
        static const u32 none[4]; State z; memset(&z, 0, sizeof(z)); z.tex = -1; z.amode = AM_ZCLEAR; z.prog = VU_ENTRY_STD;
        rdr_state(r, &z);
        for (int x = 0; x < SCREEN_W; x += 64) rdr_screen_quad(r, (float)x, 0, (float)(x + 64), SCREEN_H, none, 0);
        for (int i = 0; i < r->nclip; i++) ((GsTVert *)&clipbuf[i * 2])->zf = 0;
        set_view(r, 0, 0);
    }
    clk(T_LAKE);
    if (l->nlist[PASS_FLOOR] && r->nvis[ZONE_IN] && any_visible(r, MF_FLOOR)) {
        set_view(r, PASS_FLOOR, l->h->floor_y);
        draw_pass(r, PASS_FLOOR, 0);
        for (int i = 0; i < ndm; i++) if (!(dm[i].flags & (DYN_MUL | DYN_ADD))) draw_dyn(r, &dm[i]);
        set_view(r, 0, 0);
    }
    clk(T_FLOOR);
    draw_pass(r, PASS_MAIN, 1);
    clk(T_MAIN);
    for (int i = 0; i < ndm; i++) draw_dyn(r, &dm[i]);
    clk(T_DYN);
    draw_pass(r, PASS_MAIN, 2);
    clk(T_LATE);
}
