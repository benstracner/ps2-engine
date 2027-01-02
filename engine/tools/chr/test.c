// Host test of the player, character and camera: contact sheets with a small software rasteriser, and pass/fail checks.
//   test sheets outdir | test checks            (run through run_tests.sh)
#define CHR_DATA_IMPL                                        // for the class ranges
#pragma clang diagnostic ignored "-Wunused-const-variable"
#include "walk.h"
#include "stub_level.h"
#include "../../src/dummy.h"
#include "../../src/sword.h"
static Chr *chr_of(Game *g) { return &((struct GameView *)g)->chr; }

// ------------------------------------------------------------------ rasteriser
static int W, H; static float *zb, *fb; static u8 tex[4][128 * 128 * 4]; static Camera cam; static float foc;
typedef struct { float x, y, z, a[6]; } RV;                  // view space; u v r g b a
static void view_begin(int w, int h, Camera c, float fovy)
{
    W = w; H = h; cam = c; foc = 0.5f * h / tanf(fovy * 0.5f); zb = realloc(zb, w * h * 4); fb = realloc(fb, w * h * 12);
    for (int i = 0; i < w * h; i++) { zb[i] = 1e9f; float t = (i / w) / (float)h; fb[i * 3] = 150 + 60 * t; fb[i * 3 + 1] = 150 + 20 * t; fb[i * 3 + 2] = 175 - 30 * t; }
}
static RV xf(float x, float y, float z, float u, float v, float r, float g, float b, float a)
{
    float sy = sinf(cam.yaw), cy = cosf(cam.yaw), sp = sinf(cam.pitch), cp = cosf(cam.pitch); x -= cam.pos.x; y -= cam.pos.y; z -= cam.pos.z;
    return (RV){ -cy * x + sy * z, -sy * sp * x + cp * y - cy * sp * z, sy * cp * x + sp * y + cy * cp * z, { u, v, r, g, b, a } };
}
static void raster(RV a, RV b, RV c, int tx, int flags)      // all in front of the near plane
{
    RV *q[3] = { &a, &b, &c }; float X[3], Y[3], Z[3]; for (int i = 0; i < 3; i++) { Z[i] = 1 / q[i]->z; X[i] = W * 0.5f + q[i]->x * Z[i] * foc; Y[i] = H * 0.5f - q[i]->y * Z[i] * foc; }
    float ar = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]); if (ar >= 0 && !(flags & DYN_TWOSIDED)) return;       // y points down: front faces are negative
    if (fabsf(ar) < 1e-9f) return;
    int x0 = fmaxf(0, floorf(fminf(X[0], fminf(X[1], X[2])))), x1 = fminf(W - 1, ceilf(fmaxf(X[0], fmaxf(X[1], X[2])))), y0 = fmaxf(0, floorf(fminf(Y[0], fminf(Y[1], Y[2])))), y1 = fminf(H - 1, ceilf(fmaxf(Y[0], fmaxf(Y[1], Y[2]))));
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        float px = x + 0.5f, py = y + 0.5f, w1 = ((px - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (py - Y[0])) / ar, w2 = ((X[1] - X[0]) * (py - Y[0]) - (px - X[0]) * (Y[1] - Y[0])) / ar, w0 = 1 - w1 - w2;
        if (w0 < 0 || w1 < 0 || w2 < 0) continue;
        float iz = w0 * Z[0] + w1 * Z[1] + w2 * Z[2], z = 1 / iz; int k = y * W + x; if (z >= zb[k]) continue;
        float v[6]; for (int i = 0; i < 6; i++) v[i] = (w0 * Z[0] * a.a[i] + w1 * Z[1] * b.a[i] + w2 * Z[2] * c.a[i]) * z;
        float al = v[5] / 128, *d = fb + k * 3;
        if (tx == -2) { int ch = ((int)floorf(v[0]) + (int)floorf(v[1])) & 1; for (int i = 0; i < 3; i++) v[2 + i] *= ch ? 1.0f : 0.88f; }
        if (tx >= 0) {
            float u = v[0] * 128 - 0.5f, t = v[1] * 128 - 0.5f; int i0 = floorf(u), j0 = floorf(t); float fu = u - i0, ft = t - j0;
            for (int i = 0; i < 3; i++) {
                #define TX(p, q_) tex[tx][(((q_) & 127) * 128 + ((p) & 127)) * 4 + i]
                float s = (TX(i0, j0) * (1 - fu) + TX(i0 + 1, j0) * fu) * (1 - ft) + (TX(i0, j0 + 1) * (1 - fu) + TX(i0 + 1, j0 + 1) * fu) * ft; v[2 + i] = v[2 + i] * s / 128;
            }
        }
        for (int i = 0; i < 3; i++) { float s = fminf(v[2 + i], 255); d[i] = flags & DYN_MUL ? d[i] * (1 - al) : flags & DYN_ADD ? fminf(255, d[i] + s * al) : flags & DYN_BLEND ? d[i] * (1 - al) + s * al : s; }
        if (!(flags & (DYN_MUL | DYN_ADD))) zb[k] = z;
    }
}
static void tri(RV a, RV b, RV c, int tx, int flags)
{
    const float N = 0.08f; RV in[3] = { a, b, c }, out[4]; int n = 0;
    for (int i = 0; i < 3; i++) {
        RV *p = &in[i], *q = &in[(i + 1) % 3]; if (p->z >= N) out[n++] = *p;
        if ((p->z >= N) != (q->z >= N)) { float t = (N - p->z) / (q->z - p->z); RV r; float *f = &r.x, *g = &p->x, *h = &q->x; for (int k = 0; k < 9; k++) f[k] = g[k] + (h[k] - g[k]) * t; out[n++] = r; }
    }
    for (int i = 2; i < n; i++) raster(out[0], out[i - 1], out[i], tx, flags);
}
static void quad(Vec3 o, Vec3 u, Vec3 v, int nu, int nv, const float *col)      // checker of half metres
{
    float lu = sqrtf(v3dot(u, u)) * 2, lv = sqrtf(v3dot(v, v)) * 2;
    for (int i = 0; i < nu; i++) for (int j = 0; j < nv; j++) {
        RV r[4]; for (int k = 0; k < 4; k++) { float s = (i + (k == 1 || k == 2)) / (float)nu, t = (j + (k >= 2)) / (float)nv; Vec3 p = v3add(o, v3add(v3scale(u, s), v3scale(v, t))); r[k] = xf(p.x, p.y, p.z, s * lu + 0.01f, t * lv + 0.01f, col[0], col[1], col[2], 128); }
        tri(r[0], r[1], r[2], -2, DYN_TWOSIDED); tri(r[0], r[2], r[3], -2, DYN_TWOSIDED);
    }
}
static void draw_level(void)
{
    static const float G[3] = { 128, 112, 92 }, F[3] = { 150, 118, 86 }, S[5][3] = { { 150, 130, 108 }, { 168, 142, 112 }, { 120, 104, 90 }, { 170, 150, 128 }, { 110, 96, 84 } };
    quad(v3(-14, 0, -30), v3(44, 0, 0), v3(0, 0, 60), 44, 60, G);
    for (int i = 0; i < 16; i++) for (int j = 0; j < 60; j++) {
        RV r[4]; for (int k = 0; k < 4; k++) { float x = -30 + i + (k == 1 || k == 2), z = -30 + j + (k >= 2); r[k] = xf(x, stub_terrain(x, z), z, x * 2 + 0.01f, z * 2 + 0.01f, G[0], G[1], G[2], 128); }
        tri(r[0], r[1], r[2], -2, DYN_TWOSIDED); tri(r[0], r[2], r[3], -2, DYN_TWOSIDED);
    }
    quad(v3(6, 0, 4), v3(3, 0, 0), v3(0, 1.5f, 6), 3, 6, F);
    for (int i = 0; i < STUB_NBOX; i++) {
        const float *b = STUB_BOX[i]; Vec3 o = v3(b[0], b[1], b[2]), x = v3(b[3] - b[0], 0, 0), y = v3(0, b[4] - b[1], 0), z = v3(0, 0, b[5] - b[2]); int nx = x.x + 1, ny = y.y + 1, nz = z.z + 1;
        quad(o, x, y, nx, ny, S[0]); quad(v3add(o, z), x, y, nx, ny, S[1]); quad(o, z, y, nz, ny, S[2]); quad(v3add(o, x), z, y, nz, ny, S[3]); quad(o, x, z, nx, nz, S[4]); quad(v3add(o, y), x, z, nx, nz, F);
    }
}
static void draw_meshes(const DynMesh *m, int n)
{
    for (int k = 0; k < n; k++) for (int i = 0; i < m[k].ntris; i++) {
        RV r[3]; for (int j = 0; j < 3; j++) { const DynVert *v = &m[k].verts[m[k].idx[i * 3 + j]]; r[j] = xf(v->x, v->y, v->z, v->u, v->v, v->r, v->g, v->b, v->a); }
        tri(r[0], r[1], r[2], m[k].tex, m[k].flags);
    }
}
// ------------------------------------------------------------------ sheets
static u8 *sheet; static int SW, SH; static const char *outdir;
static void sheet_begin(int cols, int rows, int w, int h) { SW = cols * w; SH = rows * h; sheet = calloc(SW * SH, 3); }
static void cell(int c, int r)
{ for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) for (int i = 0; i < 3; i++) sheet[((r * H + y) * SW + c * W + x) * 3 + i] = (u8)fminf(255, fmaxf(0, fb[(y * W + x) * 3 + i])); }
static void sheet_end(const char *name)
{ char p[512]; snprintf(p, sizeof p, "%s/%s.ppm", outdir, name); FILE *f = fopen(p, "wb"); fprintf(f, "P6 %d %d 255\n", SW, SH); fwrite(sheet, 3, SW * SH, f); fclose(f); free(sheet); }
static Camera look(Vec3 at, float yaw, float pitch, float d)
{ Vec3 f = v3(sinf(yaw) * cosf(pitch), sinf(pitch), cosf(yaw) * cosf(pitch)); return (Camera){ v3sub(at, v3scale(f, d)), yaw, pitch }; }
static void shot(Game *g, Camera c, int w, int h, float fov, int col, int row)
{ view_begin(w, h, c, fov); draw_level(); const DynMesh *m; int n = chr_meshes(chr_of(g), c.pos, 1, &m); draw_meshes(m, n); DynMesh s[2]; n = sword_meshes(chr_of(g), c.pos, 1, 3, s); draw_meshes(s, n); cell(col, row); }
static void game_shot(Game *g, int w, int h, int col, int row)
{ view_begin(w, h, *game_camera(g), 0.96f); draw_level(); const DynMesh *m; int n = game_meshes(g, &m); draw_meshes(m, n); cell(col, row); }
static Game *fresh(Vec3 p, float yaw) { Game *g = game_create(stub_level()); game_place(g, p, yaw); return g; }
static void run(Game *g, Input in, float t) { for (float s = 0; s < t - 1e-4f; s += 1 / 60.0f) { game_rest(g); game_update(g, &in, 1 / 60.0f); } }       // never out of breath

static void motion(const char *name, Input in, float period, float side_yaw)
{
    Game *g = fresh(v3(0, 0, -2), 0); run(g, in, 3.0f); sheet_begin(8, 2, 200, 330);
    for (int i = 0; i < 16; i++) {
        Vec3 p = game_player(g, 0, 0); float yaw = game_camera(g)->yaw; (void)yaw;
        shot(g, look(v3(p.x, p.y + 0.92f, p.z), side_yaw, -0.05f, 4.2f), 200, 330, 0.50f, i % 8, i / 8); run(g, in, period / 16);
    }
    sheet_end(name);
}
// Walking around a target: one row per way of holding the stick, seen from a fixed side of the player.
static Game *facing(float dist) { stub_nprop = 1; stub_prop[0] = (Prop){ 0, 0, dist, PI_F, PROP_DUMMY }; Game *g = fresh(v3(0, 0, 0), 0); run(g, (Input){ .lock = 0 }, 0.2f); game_update(g, &(Input){ .lock = 1 }, 1 / 60.0f); return g; }
static void strafes(void)
{
    static const float ST[8][2] = { { 1, 0 }, { -1, 0 }, { 0, -1 }, { 0.7f, 0.7f }, { -0.7f, 0.7f }, { 0.7f, -0.7f }, { -0.7f, -0.7f }, { 0, 1 } };
    for (int part = 0; part < 2; part++) {
        sheet_begin(8, 4, 200, 300);
        for (int r = 0; r < 4; r++) {
            Game *g = facing(6); const Input in = { ST[part * 4 + r][0], ST[part * 4 + r][1] }; run(g, in, 1.2f);
            for (int i = 0; i < 8; i++) { const Vec3 p = game_player(g, 0, 0); float yaw; game_player(g, &yaw, 0); shot(g, look(v3(p.x, p.y + 0.92f, p.z), yaw + 2.6f, -0.12f, 4.2f), 200, 300, 0.50f, i, r); run(g, in, 0.8f / 8); }
        }
        sheet_end(part ? "strafe_diagonal" : "strafe_straight");
    }
    // the player's own view: locking on, circling, coming close, running round, letting go
    static const struct { Input in; float t; } V[12] = { { { 0 }, 0.6f }, { { 1, 0 }, 0.8f }, { { 1, 0 }, 0.8f }, { { 1, 0 }, 0.8f }, { { 0, 1 }, 1.2f }, { { 0, 1 }, 1.2f }, { { -1, 0 }, 1.0f }, { { 0, -1 }, 1.5f }, { { -1, 0, 0, 0, 1 }, 0.5f }, { { -1, 0, 0, 0, 1 }, 0.7f }, { { -1, 0 }, 0.5f }, { { 0 }, 1 } };
    Game *g = facing(6); sheet_begin(4, 3, 320, 224); for (int i = 0; i < 12; i++) { run(g, V[i].in, V[i].t); game_shot(g, 320, 224, i % 4, i / 4); } sheet_end("camera_lock");
    sheet_begin(4, 1, 300, 420); for (int i = 0; i < 4; i++) { Vec3 at = v3(0, 0.95f, 6); Camera c = look(at, i * 1.5708f + 0.5f, -0.1f, 4.6f); view_begin(300, 420, c, 0.50f); draw_level(); DynMesh m[2]; const int n = dummy_meshes(&c, 2, m); draw_meshes(m, n); cell(i, 0); } sheet_end("dummy");
    stub_nprop = 0;
}
// The dodges, side on and from behind, one picture per 16th.
static void tap(Game *g, Input in) { in.run = 1; run(g, in, 0.1f); in.run = 0; game_update(g, &in, 1 / 60.0f); }
static void dodges(void)
{
    sheet_begin(8, 6, 200, 240);
    for (int k = 0; k < 3; k++) {
        const Input in = { 0, k < 2, 0, 0, 0 }; const float T = k < 2 ? 0.80f : 0.57f; Game *g = fresh(v3(0, 0, -1), 0); run(g, in, k == 0 ? 1.0f : 0.3f); tap(g, in);
        for (int i = 0; i < 16; i++) { const Vec3 p = game_player(g, 0, 0); shot(g, look(v3(p.x, 0.75f, p.z), k == 1 ? 2.5f : 1.5708f, -0.08f, 4.2f), 200, 240, 0.42f, i % 8, k * 2 + i / 8); run(g, k == 1 ? (Input){ 0 } : in, T / 16); }
    }
    sheet_end("dodge");
}
// Struck from the front, from behind, and for the last time: 16 pictures each, from his right and from the front.
static void hurts(void)
{
    for (int k = 0; k < 3; k++) {
        static const char *const N[3] = { "flinch_front", "flinch_behind", "death" }; sheet_begin(8, 4, 230, 260);
        for (int v = 0; v < 2; v++) {
            const Input none = { 0 }; Game *g = fresh(v3(0, 0, -1), 0); run(g, none, 0.5f); game_hurt(g, v3(0, 0, k == 1 ? 1 : -1), k == 2 ? 100 : 25);
            const float T = k == 2 ? 1.75f : 0.60f, Y = v ? 2.5f : -1.5708f;
            for (int i = 0; i < 16; i++) { const Vec3 p = game_player(g, 0, 0); shot(g, look(v3(p.x, 0.95f, p.z + (k == 2 ? 0.3f : 0)), Y, -0.10f, 4.4f), 230, 260, 0.50f, i % 8, v * 2 + i / 8); run(g, none, T / 16); }
        }
        sheet_end(N[k]);
    }
}
// The swings, 16 pictures each: two rows from his right, two from the front. The three quick ones follow each other.
static void swings(void)
{
    for (int k = 0; k < 4; k++) {
        static const char *const N[4] = { "swing_quick1", "swing_quick2", "swing_quick3", "swing_heavy" }; sheet_begin(8, 4, 230, 260);
        for (int v = 0; v < 2; v++) {
            const Input q = { .quick = 1 }, h = { .heavy = 1 }, none = { 0 }; Game *g = fresh(v3(0, 0, -1), 0); run(g, none, 0.5f); game_update(g, k == 3 ? &h : &q, 1 / 60.0f);
            for (int i = 0; i < (k < 3 ? k : 0); i++) { const float t = i ? 0.47f : 0.49f; run(g, none, 0.2f); game_update(g, &q, 1 / 60.0f); run(g, none, t - 0.2f); }
            const float T = k == 3 ? 1.3f : 0.8f, Y = v ? 2.5f : -1.5708f;
            for (int i = 0; i < 16; i++) { const Vec3 p = game_player(g, 0, 0); shot(g, look(v3(p.x, 1.05f, p.z + (v ? 0 : 0.3f)), Y, -0.06f, 4.4f), 230, 260, 0.50f, i % 8, v * 2 + i / 8); run(g, none, T / 16); }
        }
        sheet_end(N[k]);
    }
    sheet_begin(4, 2, 380, 380); Game *g = fresh(v3(0, 0, 0), 0); run(g, (Input){ 0 }, 1);        // the sword and the hand close up
    for (int i = 0; i < 8; i++) { const Vec3 p = chr_of(g)->wp[B_HANDR]; shot(g, look(i < 4 ? p : v3(p.x, p.y - 0.12f, p.z + 0.35f), i * 1.5708f + 0.6f, i < 4 ? -0.15f : -0.3f, i < 4 ? 0.75f : 1.5f), 380, 380, 0.36f, i % 4, i / 4); }
    sheet_end("sword");
}
static void sheets(int all)
{
    swings(); hurts(); if (!all) return;
    strafes(); dodges();
    Input none = { 0 }, walk = { 0, 1, 0, 0, 0 }, go = { 0, 1, 0, 0, 1 }, slow = { 0, 0.35f, 0, 0, 0 }; Game *g = fresh(v3(0, 0, 8), 0); run(g, none, 1);
    sheet_begin(6, 2, 250, 420);
    for (int i = 0; i < 12; i++) { stub_indoor_light = i >= 6; run(g, none, 1.5f); shot(g, look(v3(0, 0.92f, 8), (i % 6) * 1.0472f + 0.35f, -0.08f, 4.2f), 250, 420, 0.50f, i % 6, i / 6); }
    sheet_end("turntable"); stub_indoor_light = 0;
    sheet_begin(4, 2, 340, 340);
    for (int i = 0; i < 8; i++) { stub_indoor_light = i >= 4; run(g, none, 1.5f); static const float Y[4] = { 3.14159f, 2.5f, 1.65f, 0.4f }; shot(g, look(v3(0, 1.66f, 8.02f), Y[i % 4], -0.03f, 1.1f), 340, 340, 0.36f, i % 4, i / 4); }
    sheet_end("face"); stub_indoor_light = 0;
    motion("walk_side", walk, 0.914f, 1.5708f); motion("walk_behind", walk, 0.914f, 0.0f); motion("run_side", go, 0.61f, 1.5708f); motion("run_behind", go, 0.61f, 0.0f); motion("slow_side", slow, 1.4f, 1.5708f);
    motion("run_front", go, 0.61f, 3.14159f); motion("walk_front", walk, 0.914f, 2.6f);
    // starting, turning and stopping
    g = fresh(v3(0, 0, 0), 0); sheet_begin(8, 3, 200, 330);
    for (int i = 0; i < 24; i++) { Input in = i < 8 ? walk : i < 16 ? (Input){ -1, 0, 0, 0, 1 } : none; run(g, in, 0.12f); Vec3 p = game_player(g, 0, 0); shot(g, look(v3(p.x, p.y + 0.92f, p.z), 1.0f, -0.10f, 4.2f), 200, 330, 0.50f, i % 8, i / 8); }
    sheet_end("start_turn_stop");
    // close-ups while running: hips, armpits, elbows, boots
    sheet_begin(4, 3, 380, 380); g = fresh(v3(0, 0, -2), 0); run(g, go, 2.0f);
    for (int i = 0; i < 12; i++) { run(g, go, 0.61f * 0.3125f); Vec3 p = game_player(g, 0, 0); shot(g, look(v3(p.x, p.y + (i < 8 ? 1.05f : 0.25f), p.z), (i & 3) * 1.4f + 0.5f, -0.05f, 3.0f), 380, 380, 0.36f, i % 4, i / 4); }
    sheet_end("closeup_run");
    // ramp and step
    sheet_begin(8, 1, 200, 330); g = fresh(v3(7.5f, 0, 3.0f), 0);
    for (int i = 0; i < 8; i++) { run(g, walk, 0.45f); Vec3 p = game_player(g, 0, 0); shot(g, look(v3(p.x, p.y + 0.8f, p.z), 1.5708f, -0.05f, 4.2f), 200, 330, 0.50f, i, 0); }
    sheet_end("ramp");
    // what the player sees: outside, through the door, around the table, back out
    sheet_begin(4, 4, 320, 224); g = fresh(v3(0, 0, 2), 3.14159f);
    static const struct { Input in; float t; } S[16] = { { { 0, 0, 0, 0, 0 }, 0.5f }, { { 0, 1, 0, 0, 1 }, 0.5f }, { { 0, 1, 0, 0, 0 }, 1.6f }, { { 0, 1, 0, 0, 0 }, 0.6f }, { { 0, 1, 0, 0, 0 }, 0.6f }, { { 0, 1, 0, 0, 0 }, 0.8f },
        { { 1, 0, 0, 0, 0 }, 0.8f }, { { 0, 0, 1, 0, 0 }, 0.6f }, { { 0, 0, 1, 0, 0 }, 0.6f }, { { 0, 1, 0, 0, 0 }, 1.0f }, { { 0, 0, 0, 1, 0 }, 0.6f }, { { 0, 0, 0, -1, 0 }, 1.0f }, { { -1, 0, 0, 0.3f, 0 }, 1.0f }, { { 0, -1, 0, 0, 0 }, 1.2f }, { { 0, 0, -1, 0, 0 }, 0.9f }, { { 0, 1, 0, 0, 1 }, 1.0f } };
    for (int i = 0; i < 16; i++) { run(g, S[i].in, S[i].t); game_shot(g, 320, 224, i % 4, i / 4); }
    sheet_end("camera_room");
    sheet_begin(4, 2, 320, 224); g = fresh(v3(0, 0, 2), 0.6f);
    for (int i = 0; i < 8; i++) { run(g, i < 4 ? walk : (Input){ 0.7f, 0.7f, 0, 0, 1 }, 0.7f); game_shot(g, 320, 224, i % 4, i / 4); }
    sheet_end("camera_outside");
}
// ------------------------------------------------------------------ checks
// Drift of planted feet: the sole vertices of each boot that touch the ground, followed while they stay down.
static float touch_slide;                                    // same, for any sole point within 4 mm of the ground whatever the clip says
static float slide(Input in, float *mean, float *sink)
{
    Vec3 ts[2][2]; int ton[2][2] = { { 0 } }; touch_slide = 0;
    Game *g = fresh(v3(0, 0, -2), 0); run(g, in, 2.5f); Chr *c = chr_of(g); float worst = 0, sum = 0; int n = 0; *sink = 0; Vec3 st[2]; int on[2] = { 0, 0 }; float mx[2] = { 0, 0 };
    for (int i = 0; i < 1200; i++) {
        run(g, in, 1 / 60.0f); if (game_player(g, 0, 0).z > 26) { Vec3 p = game_player(g, 0, 0); game_place(g, v3(p.x, 0, -2), 0); run(g, in, 2.5f); on[0] = on[1] = 0; memset(ton, 0, sizeof ton); }
        for (int s = 0; s < 2; s++) {
            const Mat *f = &c->skin[s ? B_FOOTR : B_FOOTL]; Vec3 lo = v3(0, 1e9f, 0); float x = s ? -0.108f : 0.108f;
            const Vec3 P[2] = { { x, 0, -0.075f }, { x, 0, 0.115f } }; Vec3 w[2];      // heel and ball of the sole, by the real skinning matrix
            for (int k = 0; k < 2; k++) { w[k] = v3(f->m[0][0] * P[k].x + f->m[2][0] * P[k].z + f->m[3][0], f->m[0][1] * P[k].x + f->m[2][1] * P[k].z + f->m[3][1], f->m[0][2] * P[k].x + f->m[2][2] * P[k].z + f->m[3][2]); if (w[k].y < lo.y) lo = w[k]; }
            if (lo.y < *sink) *sink = lo.y;
            for (int k = 0; k < 2; k++) { if (w[k].y > 0.004f) ton[s][k] = 0; else if (!ton[s][k]) { ton[s][k] = 1; ts[s][k] = w[k]; } else touch_slide = fmaxf(touch_slide, hypotf(w[k].x - ts[s][k].x, w[k].z - ts[s][k].z)); }
            int flat = c->foot[s].planted >= 2; Vec3 b = w[1];                       // the ball stays put from flat foot to toe-off
            if (flat) { if (!on[s]) { st[s] = b; on[s] = 1; mx[s] = 0; } float d = hypotf(b.x - st[s].x, b.z - st[s].z); if (d > mx[s]) mx[s] = d; }
            else if (on[s]) { on[s] = 0; sum += mx[s]; n++; if (mx[s] > worst) worst = mx[s]; }
        }
    }
    *mean = n ? sum / n : 9; return worst;
}
static int inside(Vec3 p, float m)
{ for (int i = 0; i < STUB_NBOX; i++) { const float *b = STUB_BOX[i]; if (p.x > b[0] - m && p.x < b[3] + m && p.y > b[1] - m && p.y < b[4] + m && p.z > b[2] - m && p.z < b[5] + m) return i + 1; } return p.y < stub_floor(p.x, p.z, p.y + 0.3f) + m ? 100 : 0; }
// Vertex colours multiply the texture, so an edge from hair to skin must not step in brightness more than one within the skin.
static float edge_step(int light, float *same)
{
    static const LightProbe P[3] = { { { { 0.16f, 0, 0.02f, 0.10f }, { 0.07f, 0, 0.01f, 0.04f }, { 0.035f, 0, 0, 0.02f } }, 0, { -0.4207f, 0.1052f, 0.9011f }, { 9.0f, 5.4f, 2.7f }, 3.6f } };
    Game *g = fresh(v3(0, 0, light ? 0 : -5), 0); Chr *c = chr_of(g); if (!light) c->lp = P[0]; const DynMesh *m; int n = chr_meshes(c, v3(0, 1.6f, 4), 1, &m); float mix = 1; *same = 1;
    for (int k = 0; k < n; k++) if (m[k].tex == 1) for (int i = 0; i < m[k].ntris * 3; i++) {
        int a = m[k].idx[i], b = m[k].idx[i / 3 * 3 + (i + 1) % 3], v0 = CHR_PAGE_V[1], ha = a + v0 >= CHR_CLASS_V[4], hb = b + v0 >= CHR_CLASS_V[4]; const u8 *p = &m[k].verts[a].r, *q = &m[k].verts[b].r;
        for (int j = 0; j < 3; j++) { float r = (p[j] + 4.0f) / (q[j] + 4.0f); if (r < 1) r = 1 / r; if (ha != hb) mix = fmaxf(mix, r); else if (!ha) *same = fmaxf(*same, r); }
    }
    return mix;
}
static Vec3 pick(Vec3 p, int inroom, int was)               // next goal; crossing the wall goes by the door
{
    float r = rnd();
    if (fabsf(p.x) < 0.5f && fabsf(p.z + 3.4f) < 1.2f) return p.z < -3.4f || (was && rnd() < 0.3f) ? v3(rnd() * 6 - 3, 0, -4 - rnd() * 4.5f) : r < 0.7f ? v3(0, 0, -5) : v3(rnd() * 30 - 20, 0, rnd() * 18 - 2);
    if (r < 0.5f) return v3(0, 0, inroom ? -2.8f : fabsf(p.x) < 0.6f && p.z < 0 ? -4.4f : -2.4f);
    return inroom ? v3(rnd() * 7 - 3.5f, 0, -3.5f - rnd() * 5.5f) : v3(rnd() * 34 - 22, 0, rnd() * 22 - 4);
}
static Game *start(void) { return fresh(v3(0, 0, 1), 3.14159f); }
static int checks(void)
{
    Game *g = fresh(v3(0, 0, 0), 0.3f); float y0 = game_camera(g)->yaw, p0 = game_camera(g)->pitch; Input rx = { 0, 0, 1, 0, 0 }, ry = { 0, 0, 0, 1, 0 };
    run(g, rx, 0.3f); check("stick right lowers yaw", game_camera(g)->yaw < y0 - 0.1f, "yaw %.2f -> %.2f", y0, game_camera(g)->yaw);
    // and something to the right on screen moves left: the centre view direction swings to screen right
    { float a = y0, b = game_camera(g)->yaw; Vec3 right = v3(-cosf(a), 0, sinf(a)), f = v3(sinf(b), 0, cosf(b)); check("  the view turns to the right", v3dot(right, f) > 0.1f, "dot(right, new forward) %.2f", v3dot(right, f), 0); }
    run(g, ry, 0.3f); check("stick up raises pitch", game_camera(g)->pitch > p0 + 0.05f, "pitch %.2f -> %.2f", p0, game_camera(g)->pitch);
    float sp[2]; for (int r = 0; r < 2; r++) {
        g = fresh(v3(0, 0, 0), 0.4f); Vec3 a = game_player(g, 0, 0); float cy = game_camera(g)->yaw; Input f = { 0, 1, 0, 0, r }; run(g, f, 2.0f); Vec3 b = game_player(g, 0, &sp[r]);
        if (!r) check("forward moves away from the camera", (b.x - a.x) * sinf(cy) + (b.z - a.z) * cosf(cy) > 2.0f, "%.2f m along the view in 2 s", (b.x - a.x) * sinf(cy) + (b.z - a.z) * cosf(cy), 0);
        g = fresh(v3(0, 0, 0), 0.4f);
    }
    check("Circle is faster", sp[1] > sp[0] * 2, "walk %.2f, run %.2f m/s", sp[0], sp[1]);
    { Input rt = { 1, 0, 0, 0, 0 }; g = fresh(v3(0, 0, 0), 0); run(g, rt, 0.8f); check("stick right walks to screen right", game_player(g, 0, 0).x < -0.3f, "x %.2f (right is -x)", game_player(g, 0, 0).x, 0); }
    { static const struct { const char *n; Input in; } M[4] = { { "foot drift, slow walk", { 0, 0.35f, 0, 0, 0 } }, { "foot drift, walk", { 0, 1, 0, 0, 0 } }, { "foot drift, jog", { 0, 0.72f, 0, 0, 1 } }, { "foot drift, run", { 0, 1, 0, 0, 1 } } };
      for (int i = 0; i < 4; i++) { float mean, sink, w = slide(M[i].in, &mean, &sink); check(M[i].n, w < 0.02f && w >= 0, "worst %.2f cm, mean %.2f cm per step", w * 100, mean * 100); printf("info    incl. touch-down and lift-off      worst %.2f cm while within 4 mm of the ground\n", touch_slide * 100); check("  sole not under the ground", sink > -0.015f, "lowest %.2f cm", sink * 100, 0); } }
    for (int i = 0; i < 2; i++) { float same, mix = edge_step(i, &same); check(i ? "no step at the hairline, sun" : "no step at the hairline, dim room", mix < 1.25f * same, "brightest edge x%.2f hair to skin, x%.2f within skin", mix, same); }
    static const int SEEDS[8] = { 5, 1, 2, 3, 77, 1234, 4242, 9001 }; walks(start, 0, SEEDS, 8, inside, pick, 0, 0);
    printf(fails ? "%d CHECKS FAILED\n" : "ALL CHECKS PASSED\n", fails); return fails;
}
int main(int c, char **v)
{
    for (int i = 0; i < 4; i++) { char p[64]; snprintf(p, 64, "build/tex%d.raw", i); FILE *f = fopen(p, "rb"); if (f) { if (fread(tex[i], 1, 65536, f) != 65536) puts("short texture"); fclose(f); } }
    if (c > 2 && !strcmp(v[1], "sheets")) { outdir = v[2]; sheets(c < 4); return 0; }
    if (c > 2 && !strcmp(v[1], "seed")) { verbose = c > 3 ? atoi(v[3]) : 1; Walk w = walk(start(), 0, atoi(v[2]), 300, inside, pick, 0); printf("%d jumps, worst %.2f, hidden %.1f%%, off %d, behind %d of %d\n", w.pops, w.jump, w.hid * 100, w.off, w.occl, w.frames); return 0; }
    return checks() != 0;
}
