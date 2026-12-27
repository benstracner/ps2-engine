#!/usr/bin/env python3
"""Outdoor geometry of the lakehouse level: terrain, forest, rocks, boat, ground cover, water, sky.
Derived from lake/tools/build_lake.py (same terrain and light); the ground around the cabin and jetty has finer
lightmap tiles, the cabin's footprint is cut out of the terrain, and a worn path joins the porch to the jetty.
The jetty itself lives in cabin.py (lightmapped). build() returns the merged mesh + tables; see build_scene.py."""
import json, math, os
import numpy as np
from common import *

TEX = json.load(open(os.path.join(B, 'textures.json')))

# zone A (walkable shore), lightmapped
ZA = dict(x0=-96.0, x1=96.0, z0=-200.0, z1=-80.0, step=4.0, tpm=5.0, tile_m=24.0)
TER = dict(ext=9000.0, k=0.08, smin=7.0, smax=320.0)

# ---------------------------------------------------------------- objects (filled below)
trees = []           # (x, z, scale)
rocks = []           # (x, z, scale)
colliders = []       # (x, z, r)
CAB = (CX - 3.95, CZ - 3.2, CX + 3.95, CZ + 3.2)                       # outer walls (world x0, z0, x1, z1)
PORCH = (CX - 3.95, CZ + 3.2, CX - 0.35, CZ + 5.45)                    # porch deck
STEPS = (CX - 3.55, CZ + 5.45, CX - 1.95, CZ + 7.0)
def rect_dist(x, z, r):
    x = np.asarray(x, float); z = np.asarray(z, float)
    return np.hypot(np.maximum(np.maximum(r[0] - x, x - r[2]), 0), np.maximum(np.maximum(r[1] - z, z - r[3]), 0))
def cabin_dist(x, z): return np.minimum(np.minimum(rect_dist(x, z, CAB), rect_dist(x, z, PORCH)), rect_dist(x, z, STEPS))

def place_trees():
    r = np.random.default_rng(SEED)
    cell = 5.0; grid = {}
    def free(x, z, sp):
        gx, gz = int(x // cell), int(z // cell)
        for i in range(gx - 2, gx + 3):
            for j in range(gz - 2, gz + 3):
                for (a, b) in grid.get((i, j), []):
                    if (a - x) ** 2 + (b - z) ** 2 < sp * sp: return False
        return True
    def put(x, z, s):
        grid.setdefault((int(x // cell), int(z // cell)), []).append((x, z)); trees.append((x, z, s)); colliders.append((x, z, 0.45 * s))
    # a framing cluster by the jetty and a few meadow trees
    for (x, z, s) in ((-26, -100, 1.25), (-31, -106, 1.05), (-21, -110, 0.9), (16, -104, 1.15), (21, -112, 0.95), (-55, -125, 1.1), (48, -140, 1.0)):
        put(x, z, s)
    for (x, z, s) in ((70, 90, 1.0), (76, 97, 0.8), (66, 99, 0.7)):         # the island
        put(x, z, s)
    rr = np.random.default_rng(SEED + 3)
    cand = []
    for (sp, r0, r1) in ((9.0, 0, 520), (16.0, 520, 1100)):
        g = np.arange(-1300, 1300, sp)
        X, Z = np.meshgrid(g, np.arange(-700, 1400, sp), indexing='ij')
        X = X.ravel() + rr.uniform(-0.4, 0.4, X.size) * sp; Z = Z.ravel() + rr.uniform(-0.4, 0.4, Z.size) * sp
        d = np.hypot(X, Z + 130); sel = (d >= r0) & (d < r1); X, Z = X[sel], Z[sel]
        h = H(X, Z); f = fmask(X, Z, h)
        keep = (h > 0.8) & (rr.random(X.size) < f * 0.95)
        cand += list(zip(X[keep], Z[keep]))
    for (x, z) in cand:
        if len(trees) >= 4600: break
        put(float(x), float(z), 0.75 + 0.75 * rr.random())

def place_rocks():
    r = np.random.default_rng(SEED + 1)
    tries = 0
    while len(rocks) < 70 and tries < 20000:
        tries += 1
        x = r.uniform(-120, 120); z = r.uniform(-140, -60)
        h = float(H(x, z))
        if h < -1.2 or h > 3.5: continue
        if -16 < x < -8 and z > -100: continue                              # keep the jetty clear
        if any((a - x) ** 2 + (b - z) ** 2 < 9 for (a, b, _) in rocks): continue
        s = (0.5 + 1.8 * r.random() ** 2) * (1.6 if h < 0.3 else 1.0)
        rocks.append((x, z, s)); colliders.append((x, z, 0.8 * s))

place_trees(); place_rocks()
# nothing on the path, under the cabin or right in front of it
rocks = [(x, z, s) for (x, z, s) in rocks if float(path_dist(x, z)) > 0.9 + s and float(cabin_dist(x, z)) > 1.2 + s
         and not (-2 < x < 10 and -103 < z < -88 and s > 0.8)]
colliders = [(x, z, 0.45 * s) for (x, z, s) in trees] + [(x, z, 0.8 * s) for (x, z, s) in rocks]

# ---------------------------------------------------------------- mesh container
class Mesh:
    """Per vertex: P, N, uv, tint (sRGB albedo), alpha, texture, sample kind (bake), class; triangles."""
    def __init__(self):
        self.P = []; self.N = []; self.UV = []; self.A = []; self.AL = []; self.TX = []; self.K = []; self.CL = []; self.OB = []; self.FL = []
        self.T = []; self.n = 0; self.cls = 'world'; self.obj = (np.nan, np.nan); self.flags = 0
    def add(self, P, N, UV, tint, tex, kind=0, alpha=None):
        P = np.asarray(P, float).reshape(-1, 3); k = len(P)
        self.P.append(P); self.N.append(np.asarray(N, float).reshape(-1, 3)); self.UV.append(np.asarray(UV, float).reshape(-1, 2))
        t = np.asarray(tint, float); self.A.append(np.repeat(t[None], k, 0) if t.ndim == 1 else t.reshape(-1, 3))
        self.AL.append(np.ones(k) if alpha is None else np.asarray(alpha, float).reshape(-1))
        self.TX.append(np.full(k, TEX[tex]['id'], np.int32)); self.K.append(np.full(k, kind, np.int32))
        self.CL.append(np.array([self.cls] * k, dtype=object)); self.OB.append(np.repeat(np.array(self.obj, float)[None], k, 0))
        self.FL.append(np.full(k, self.flags, np.int32))
        s = self.n; self.n += k; return s
    def tris(self, T): self.T.append(np.asarray(T, np.int64).reshape(-1, 3))
    def quad(self, a, b, c, d, tint, tex, uv=None, kind=0, normal=None):
        P = np.array([a, b, c, d], float)
        n = nrm(np.cross(P[1] - P[0], P[2] - P[0])) if normal is None else normal
        if uv is None:
            s = TEX[tex]['scale']; ax = np.abs(n)
            if ax[1] >= ax[0] and ax[1] >= ax[2]: uv = P[:, [0, 2]] / s
            elif ax[0] >= ax[2]: uv = np.stack([P[:, 2], -P[:, 1]], 1) / s
            else: uv = np.stack([P[:, 0], -P[:, 1]], 1) / s
        k = self.add(P, [n] * 4, uv, tint, tex, kind); self.tris([[k, k + 1, k + 2], [k, k + 2, k + 3]])
    def quad_out(self, a, b, c, d, tint, tex, out, **kw):
        a, b, c, d = [np.asarray(p, float) for p in (a, b, c, d)]
        if np.dot(np.cross(b - a, c - a), out) < 0: a, b, c, d = d, c, b, a
        self.quad(a, b, c, d, tint, tex, **kw)
    def obox(self, c, ax, hs, tint, tex, skip=()):
        c = np.asarray(c, float)
        for i in range(3):
            for sg in (1, -1):
                if (i, sg) in skip: continue
                j, k = (i + 1) % 3, (i + 2) % 3
                f = c + ax[i] * hs[i] * sg
                self.quad_out(f - ax[j] * hs[j] - ax[k] * hs[k], f + ax[j] * hs[j] - ax[k] * hs[k],
                              f + ax[j] * hs[j] + ax[k] * hs[k], f - ax[j] * hs[j] + ax[k] * hs[k], tint, tex, ax[i] * sg)
    def done(self):
        c = np.concatenate
        return dict(P=c(self.P), N=c(self.N), UV=c(self.UV), A=c(self.A), AL=c(self.AL), TX=c(self.TX), K=c(self.K),
                    CL=c(self.CL), OB=c(self.OB), FL=c(self.FL), T=c(self.T))

class ctx:
    def __init__(self, m, cls=None, obj=None, flags=None): self.m = m; self.c = cls; self.o = obj; self.f = flags
    def __enter__(self):
        self.prev = (self.m.cls, self.m.obj, self.m.flags)
        if self.c is not None: self.m.cls = self.c
        if self.o is not None: self.m.obj = self.o
        if self.f is not None: self.m.flags = self.f
    def __exit__(self, *a): self.m.cls, self.m.obj, self.m.flags = self.prev

# ---------------------------------------------------------------- terrain materials
PAL = dict(grass=(0.30, 0.345, 0.18), pebble=(0.50, 0.47, 0.42), forest=(0.24, 0.20, 0.14), rock=(0.42, 0.39, 0.35),
           snow=(0.92, 0.93, 0.96), mrock=(0.42, 0.40, 0.38), lichen=(0.50, 0.49, 0.44), planks=(0.42, 0.34, 0.26),
           bark=(0.27, 0.225, 0.18), fir=(0.10, 0.20, 0.10), bough=(0.105, 0.172, 0.082), tuft=(0.25, 0.27, 0.13),
           wildfl=(0.34, 0.40, 0.19), reeds=(0.29, 0.32, 0.17), boat=(0.40, 0.24, 0.14), paint=(0.55, 0.16, 0.12))
PAL['canopy'] = (0.12, 0.20, 0.11)
PAL = {k: np.array(v) for k, v in PAL.items()}
_firxy = np.array([(t[0], t[1], t[2]) for t in trees if ZA['x0'] - 30 < t[0] < ZA['x1'] + 30 and ZA['z0'] - 30 < t[1] < ZA['z1'] + 30])

def forest_w(X, Z):
    x = np.asarray(X).ravel(); z = np.asarray(Z).ravel(); acc = np.zeros(x.shape)
    for i0 in range(0, len(x), 2000):
        dx = x[i0:i0 + 2000, None] - _firxy[None, :, 0]; dz = z[i0:i0 + 2000, None] - _firxy[None, :, 1]
        acc[i0:i0 + 2000] = np.exp(-(dx * dx + dz * dz) / (2 * (3.2 * _firxy[None, :, 2]) ** 2)).sum(1)
    return np.clip(acc * 0.8, 0, 0.9).reshape(np.shape(X))

def layers(X, Z, h, N):
    """Blend weights for grass base + overlays (in order) and their tints."""
    steep = 1 - N[..., 1]
    n1 = fbm(X * 0.07, Z * 0.07, 3, 5); n2 = fbm(X * 0.25 + 3, Z * 0.25, 2, 9)
    grass = PAL['grass'][None] * (0.82 + 0.36 * n1[..., None]) * np.array([1.0, 1.0, 1.0])
    dry = smoothstep(0.52, 0.72, fbm(X * 0.045 + 7, Z * 0.045, 3, 13))[..., None] * 0.7
    lush = smoothstep(0.55, 0.75, fbm(X * 0.11, Z * 0.11 + 5, 3, 17))[..., None] * 0.6
    grass = grass * (1 - dry) + np.array([0.50, 0.45, 0.24]) * dry
    grass = grass * (1 - lush) + np.array([0.20, 0.31, 0.09]) * lush
    n3 = fbm(X * 0.6, Z * 0.6, 2, 19)[..., None]; n4 = vnoise(X * 1.9, Z * 1.9, 23)[..., None]
    hill = 0.34 * smoothstep(-190, -240, Z)[..., None]; grass = grass * (1 - hill) + np.array([0.24, 0.255, 0.135]) * hill * (0.8 + 0.4 * n1[..., None])
    grass = grass * (0.84 + 0.32 * n3) * (0.9 + 0.2 * n4)
    shore = (1 - smoothstep(0.35, 1.6, h)) * (h > -2.0)
    wet = 1 - smoothstep(-0.2, 0.45, h)
    peb = PAL['pebble'][None] * (0.85 + 0.3 * n2[..., None]) * (1 - 0.45 * wet[..., None])
    fw = forest_w(X, Z) * 0.6; fm = fmask(X, Z, h)
    forest = np.maximum(fw, fm) * (1 - smoothstep(330, 420, h))
    tc = (fm / (fm + fw + 1e-6))[..., None]
    ftint = (PAL['canopy'][None] * tc + PAL['forest'][None] * (1 - tc)) * (0.8 + 0.4 * n1[..., None])
    rock = np.clip(smoothstep(0.32, 0.55, steep) + smoothstep(420, 650, h) * 0.8, 0, 1)
    snowline = 800 + 160 * (fbm(X * 0.003, Z * 0.003, 2, 51) - 0.5)
    snow = smoothstep(snowline - 40, snowline + 140, h - steep * 520)
    return grass, [('canopy', forest, ftint),
                   ('pebble', shore, peb),
                   ('mrock', rock, PAL['mrock'][None] * (0.85 + 0.3 * n1[..., None])),
                   ('snow', snow, np.repeat(PAL['snow'][None], np.size(h), 0).reshape(np.shape(h) + (3,)))]

def blend_albedo(X, Z, h, N):
    g, L = layers(X, Z, h, N)
    c = g.copy()
    for (_, w, t) in L: c = c * (1 - w[..., None]) + t * w[..., None]
    return c

def ground_albedo(X, Z, h, N):
    """blend_albedo plus the worn path and the trodden, damp earth around the cabin (lightmapped shore only)."""
    c = blend_albedo(X, Z, h, N)
    near = (X > -20) & (X < 20) & (Z > -120) & (Z < -90)
    if not near.any(): return c
    x, z = X[near], Z[near]
    n = fbm(x * 1.3, z * 1.3, 3, 111); n2 = vnoise(x * 5.0, z * 5.0, 113); n3 = fbm(x * 0.5, z * 0.5, 2, 117)
    d = path_dist(x, z) + (n - 0.5) * 0.75
    earth = np.array([0.40, 0.325, 0.235])[None] * (0.80 + 0.28 * n2 + 0.18 * n)[:, None]
    w = (1 - smoothstep(0.30, 0.95, d)) * (0.62 + 0.3 * n3)
    dc = cabin_dist(x, z) + (n - 0.5) * 0.8
    w2 = (1 - smoothstep(0.1, 1.1, dc)) * 0.65
    damp = np.array([0.25, 0.225, 0.155])[None] * (0.8 + 0.4 * n2)[:, None]
    cc = c[near]
    cc = cc * (1 - w2[:, None]) + damp * w2[:, None]
    cc = cc * (1 - w[:, None]) + earth * w[:, None]
    c[near] = cc
    return c

# ---------------------------------------------------------------- build meshes
mesh = Mesh()
samples = []                     # (P, N, kind) appended in order; vertex samples are referenced by index

def tin_points():
    """Terrain points chosen by screen-space error as seen from the walkable shore: a point of the grid with
    spacing s is kept when linear interpolation from the 2s grid would be off by more than ~0.6 px from there,
    or when s is still coarser than the distance-based minimum density. Refined along the shoreline; zone A's
    boundary vertices are included exactly."""
    view = np.array([0.0, -130.0]); TAU = 0.0054
    pts = []
    s = TER['smax']
    g = -TER['ext'] + s * np.arange(int(2 * TER['ext'] / s) + 1)
    X, Z = np.meshgrid(g, g, indexing='ij'); pts.append(np.stack([X.ravel(), Z.ravel()], 1))
    while s / 2 >= TER['smin']:
        c = s; s = s / 2
        n = int(2 * TER['ext'] / s) + 1
        g = -TER['ext'] + s * np.arange(n)
        X, Z = np.meshgrid(g, g, indexing='ij')
        odd = ((np.arange(n)[:, None] % 2) + (np.arange(n)[None, :] % 2)) > 0
        X = X[odd]; Z = Z[odd]
        d = np.hypot(X - view[0], Z - view[1]) + 1.0
        near = d < s / TER['k'] * 1.0          # mandatory density: spacing <= k * distance
        cand = ~near & (s >= d * 0.03)
        Xc, Zc = X[cand], Z[cand]
        x0 = np.floor((Xc + TER['ext']) / c) * c - TER['ext']; z0 = np.floor((Zc + TER['ext']) / c) * c - TER['ext']
        u = (Xc - x0) / c; v = (Zc - z0) / c
        hi = (H(x0, z0) * (1 - u) * (1 - v) + H(x0 + c, z0) * u * (1 - v) + H(x0, z0 + c) * (1 - u) * v + H(x0 + c, z0 + c) * u * v)
        err = np.abs(H(Xc, Zc) - hi) / d[cand]
        keep = np.zeros(len(X), bool); keep[near] = True
        ci = np.nonzero(cand)[0]; keep[ci[err > TAU]] = True
        pts.append(np.stack([X[keep], Z[keep]], 1))
    # shoreline refinement (5 m within the waterline band)
    g = np.arange(-260, 260, 5.0); X, Z = np.meshgrid(g, np.arange(-100, 240, 5.0), indexing='ij'); X = X.ravel(); Z = Z.ravel()
    h = H(X, Z); band = (h > -1.2) & (h < 1.5)
    pts.append(np.stack([X[band & (Z < -20)], Z[band & (Z < -20)]], 1))
    g = np.arange(-260, 260, 8.5); X, Z = np.meshgrid(g, np.arange(-20, 240, 8.5), indexing='ij'); X = X.ravel(); Z = Z.ravel()          # the far shores need less
    h = H(X, Z); band = (h > -1.0) & (h < 1.5); pts.append(np.stack([X[band], Z[band]], 1))
    P = np.concatenate(pts)
    P = np.unique(np.round(P, 3), axis=0)
    inside = (P[:, 0] > ZA['x0'] - 0.01) & (P[:, 0] < ZA['x1'] + 0.01) & (P[:, 1] > ZA['z0'] - 0.01) & (P[:, 1] < ZA['z1'] + 0.01)
    P = P[~inside]
    xs = np.arange(ZA['x0'], ZA['x1'] + 0.01, ZA['step']); zs = np.arange(ZA['z0'], ZA['z1'] + 0.01, ZA['step'])
    border = [(x, ZA['z0']) for x in xs] + [(x, ZA['z1']) for x in xs] + [(ZA['x0'], z) for z in zs[1:-1]] + [(ZA['x1'], z) for z in zs[1:-1]]
    P = np.concatenate([P, np.array(border)])
    bx = np.clip(P[:, 0], ZA['x0'], ZA['x1']); bz = np.clip(P[:, 1], ZA['z0'], ZA['z1'])
    dist = np.hypot(P[:, 0] - bx, P[:, 1] - bz)
    on = np.zeros(len(P), bool); on[-len(border):] = True
    return P[on | (dist > 3.2)]

def terrain_tin():
    from scipy.spatial import Delaunay
    XZ = tin_points()
    tri = Delaunay(XZ).simplices
    cen = XZ[tri].mean(1)
    hole = (cen[:, 0] > ZA['x0']) & (cen[:, 0] < ZA['x1']) & (cen[:, 1] > ZA['z0']) & (cen[:, 1] < ZA['z1'])
    tri = tri[~hole]
    X, Z = XZ[:, 0], XZ[:, 1]; h = H(X, Z)
    tri = tri[(h[tri] > -1.6).any(1)]                                # drop the deep lake bed
    P = np.stack([X, h, Z], 1)
    # orient counter-clockwise seen from above (normal +y)
    e = np.cross(P[tri[:, 1]] - P[tri[:, 0]], P[tri[:, 2]] - P[tri[:, 0]])
    flip = e[:, 1] < 0; tri[flip] = tri[flip][:, [0, 2, 1]]
    N = normal_at(X, Z, 1.0 + 0.01 * np.hypot(X, Z + 130) * 0)
    col = blend_albedo(X, Z, h, N)
    # per-triangle material: a layer that dominates at all three vertices, otherwise the neutral mountain texture
    g, L = layers(X, Z, h, N)
    w = np.stack([np.ones(len(X))] + [l[1] for l in L], 1)
    for k2 in range(1, w.shape[1]): w[:, :k2] *= (1 - w[:, k2:k2 + 1])
    names = ['grass'] + [l[0] for l in L] + ['mtn']
    wt = w[tri]                                        # (ntri, 3, nlayers)
    own = wt.min(1)                                    # weight a layer has at its weakest vertex
    dom = np.argmax(own, 1)
    dom[own[np.arange(len(dom)), dom] < 0.55] = len(names) - 1
    c = P[tri].mean(1)
    far = np.hypot(c[:, 0], c[:, 2] + 130) > 1500
    dom[far & (names_idx := np.isin(dom, [names.index('mrock'), names.index('snow')]))] = len(names) - 1
    mid = np.hypot(c[:, 0], c[:, 2] + 130) > 250
    names.append('fargrass')
    dom[mid & np.isin(dom, [names.index('grass'), names.index('pebble')])] = len(names) - 1
    fnz = np.cross(P[tri[:, 1]] - P[tri[:, 0]], P[tri[:, 2]] - P[tri[:, 0]]); fnz /= np.linalg.norm(fnz, axis=1, keepdims=True)
    dom[(fnz[:, 1] < 0.8) & np.isin(dom, [names.index('mrock'), names.index('snow')])] = len(names) - 1
    fn = np.cross(P[tri[:, 1]] - P[tri[:, 0]], P[tri[:, 2]] - P[tri[:, 0]]); fn /= np.linalg.norm(fn, axis=1, keepdims=True)
    proj = np.where(np.abs(fn[:, 1]) > 0.6, 0, np.where(np.abs(fn[:, 0]) > np.abs(fn[:, 2]), 1, 2))
    for di, name in enumerate(names):
        for pj in range(3):
            sel = tri[(dom == di) & (proj == pj)]
            if not len(sel): continue
            used, inv = np.unique(sel.reshape(-1), return_inverse=True)
            Pu = P[used]; sc = TEX[name]['scale'] * (1.0 if name != 'mrock' else 1.0)
            uv = Pu[:, [0, 2]] if pj == 0 else (np.stack([Pu[:, 2], -Pu[:, 1]], 1) if pj == 1 else np.stack([Pu[:, 0], -Pu[:, 1]], 1))
            with ctx(mesh, 'world', None, 0):
                s0 = mesh.add(Pu, N[used], uv / sc, col[used], name)
                mesh.tris(s0 + inv.reshape(-1, 3))
    print('terrain TIN: %d points, %d triangles' % (len(XZ), len(tri)))

# zone A: lightmapped terrain (4 m mesh; 24 m tiles at 5 texels/m, 12 m tiles at 10 texels/m around cabin and jetty)
PAD = 4
FINE = (-24.0, -128.0, 24.0, -80.0)
za_tiles = []            # dict(x0, z0, size, tpm)
def make_tiles():
    for x0 in np.arange(ZA['x0'], ZA['x1'] - 0.1, 24.0):
        for z0 in np.arange(ZA['z0'], ZA['z1'] - 0.1, 24.0):
            if FINE[0] <= x0 < FINE[2] and FINE[1] <= z0 < FINE[3]:
                za_tiles.extend(dict(x0=x0 + a, z0=z0 + b, size=12.0, tpm=10.0) for a in (0.0, 12.0) for b in (0.0, 12.0))
            else: za_tiles.append(dict(x0=x0, z0=z0, size=24.0, tpm=5.0))
make_tiles()

HOLE = (CAB[0] + 0.25, CAB[1] + 0.25, CAB[2] - 0.25, CAB[3] - 0.25)
def clip_half(poly, ax, s, sg):
    out = []
    for i in range(len(poly)):
        a, b = poly[i], poly[(i + 1) % len(poly)]
        da, db = sg * (a[ax] - s), sg * (b[ax] - s)
        if da >= 0: out.append(a)
        if (da > 0 and db < 0) or (da < 0 and db > 0): out.append(a + (b - a) * (da / (da - db)))
    return out
def cut_hole(P, tl, r):
    """Remove the rectangle r (x0, z0, x1, z1) from a set of ground triangles."""
    P = [p for p in P]; out = []
    for t in tl:
        poly = [P[i] for i in t]
        xs = [p[0] for p in poly]; zs = [p[2] for p in poly]
        if max(xs) <= r[0] or min(xs) >= r[2] or max(zs) <= r[1] or min(zs) >= r[3]: out.append(tuple(t)); continue
        for (ax, s, sg) in ((0, r[0], -1), (0, r[2], 1), (2, r[1], -1), (2, r[3], 1)):
            piece = clip_half(poly, ax, s, sg); poly = clip_half(poly, ax, s, -sg)
            if len(piece) >= 3:
                k = len(P); P += piece; out += [(k, k + i, k + i + 1) for i in range(1, len(piece) - 1)]
            if len(poly) < 3: break
    return np.array(P), np.array(out)

def terrain_zone_a():
    st = ZA['step']
    for page, t in enumerate(za_tiles):
        n = int(t['size'] / st) + 1
        X, Z = np.meshgrid(t['x0'] + st * np.arange(n), t['z0'] + st * np.arange(n), indexing='ij')
        P = np.stack([X, H(X, Z), Z], -1).reshape(-1, 3)
        q = np.array([(a * n + b, (a + 1) * n + b, (a + 1) * n + b + 1, a * n + b + 1) for a in range(n - 1) for b in range(n - 1)])
        tl = np.concatenate([q[:, [0, 3, 2]], q[:, [0, 2, 1]]])
        tl = tl[(P[tl][:, :, 1] > -1.0).any(1)]
        t['page'] = page
        if not len(tl): continue
        if t['x0'] < HOLE[2] and t['x0'] + t['size'] > HOLE[0] and t['z0'] < HOLE[3] and t['z0'] + t['size'] > HOLE[1]: P, tl = cut_hole(P, tl, HOLE)
        Nn = normal_at(P[:, 0], P[:, 2])
        UV = np.stack([(PAD + (P[:, 0] - t['x0']) * t['tpm']) / PAGE, (PAD + (P[:, 2] - t['z0']) * t['tpm']) / PAGE], 1)
        with ctx(mesh, 'zoneA', None, 0):
            s0 = mesh.add(P, Nn, UV, np.ones(3), 'white'); mesh.tris(s0 + tl)
            mesh.TX[-1][:] = -1 - page                     # lightmap page (resolved at export)
        cen = P[tl].mean(1)                                # detail pass: per-triangle dominant material
        g, L = layers(cen[:, 0], cen[:, 2], cen[:, 1], normal_at(cen[:, 0], cen[:, 2]))
        w = np.stack([np.ones(len(cen))] + [l[1] for l in L[:3]], 1)       # grass, forest, pebble, rock
        for k2 in range(1, 4): w[:, :k2] *= (1 - w[:, k2:k2 + 1])
        dom = np.argmax(w, 1)
        for di, dname in enumerate(('d_grass', 'd_forest', 'd_pebble', 'd_rock')):
            sel = tl[(dom == di) & (P[tl][:, :, 1] > -0.3).any(1)]
            if not len(sel): continue
            used, inv = np.unique(sel.reshape(-1), return_inverse=True)
            with ctx(mesh, 'zoneA_detail', None, F_MUL | F_NOREFLECT):
                s1 = mesh.add(P[used], Nn[used], P[used][:, [0, 2]] / TEX[dname]['scale'], np.ones(3), dname, kind=2)
                mesh.tris(s1 + inv.reshape(-1, 3))
terrain_zone_a()
terrain_tin()

# ---------------------------------------------------------------- trees
def ngon(cx, cz, rad, n, ph=0.0):
    return [(cx + rad * math.cos(ph + 2 * math.pi * i / n), cz + rad * math.sin(ph + 2 * math.pi * i / n)) for i in range(n)]

def tree_card(x, z, s, gy, hgt):
    """Distant tree: one silhouette card turned towards the walkable shore."""
    with ctx(mesh, 'tree_far', (x, z), F_CUTOUT | F_TWOSIDED):
        w = hgt * 0.62
        vd = nrm(np.array([x - 0.0, 0, z + 130.0])); sd = np.array([-vd[2], 0, vd[0]])
        P = [np.array([x, gy - 0.3, z]) - sd * w / 2, np.array([x, gy - 0.3, z]) + sd * w / 2,
             np.array([x, gy + hgt, z]) + sd * w / 2, np.array([x, gy + hgt, z]) - sd * w / 2]
        tint = [PAL['bough'] * 0.7, PAL['bough'] * 0.7, PAL['bough'] * 1.05, PAL['bough'] * 1.05]
        k = mesh.add(P, [nrm(-vd + UP * 0.3)] * 4, [(0, 1), (1, 1), (1, 0), (0, 0)], tint, 'pine_imp', kind=5)
        mesh.tris([[k, k + 1, k + 2], [k, k + 2, k + 3]])

def tree_impostor(x, z, s, gy, hgt):
    """Two crossed alpha-tested cards carrying a pine silhouette (fir_bough sprays arranged as a cone are too
    costly at distance); colour gradient darker at the base."""
    with ctx(mesh, 'tree_far', (x, z), F_CUTOUT | F_TWOSIDED):
        w = hgt * 0.62
        for a in (0.3, 0.3 + math.pi / 2):
            sd = np.array([math.cos(a), 0, math.sin(a)])
            P = [np.array([x, gy - 0.3, z]) - sd * w / 2, np.array([x, gy - 0.3, z]) + sd * w / 2,
                 np.array([x, gy + hgt, z]) + sd * w / 2, np.array([x, gy + hgt, z]) - sd * w / 2]
            tint = [PAL['bough'] * 0.7, PAL['bough'] * 0.7, PAL['bough'] * 1.05, PAL['bough'] * 1.05]
            k = mesh.add(P, [nrm(sd * 0 + np.array([0, 0.3, 0]) + np.cross(sd, UP))] * 4, [(0, 1), (1, 1), (1, 0), (0, 0)], tint, 'pine_imp', kind=5)
            mesh.tris([[k, k + 1, k + 2], [k, k + 2, k + 3]])

def tree_near(x, z, s, gy, hgt, r):
    with ctx(mesh, 'tree_near', (x, z), 0):
        n = 7; rb = 0.26 * s; rt = 0.05 * s
        pb = ngon(x, z, rb, n); pt = ngon(x, z, rt, n)
        for i in range(n):
            j = (i + 1) % n
            P = [np.array([pb[i][0], gy - 0.3, pb[i][1]]), np.array([pb[j][0], gy - 0.3, pb[j][1]]),
                 np.array([pt[j][0], gy + hgt * 0.92, pt[j][1]]), np.array([pt[i][0], gy + hgt * 0.92, pt[i][1]])]
            Nn = [nrm([p[0] - x, 0, p[2] - z]) for p in P]
            uv = [(i / n, 0), ((i + 1) / n, 0), ((i + 1) / n, hgt), (i / n, hgt)]
            if np.dot(np.cross(P[1] - P[0], P[2] - P[0]), Nn[0] + Nn[1]) < 0: P = P[::-1]; Nn = Nn[::-1]; uv = uv[::-1]
            k = mesh.add(P, Nn, uv, [PAL['bark'] * (0.16 if p[1] > gy + 1 else 0.8) for p in P], 'bark'); mesh.tris([[k, k + 1, k + 2], [k, k + 2, k + 3]])
    with ctx(mesh, 'tree_near', (x, z), F_CUTOUT | F_TWOSIDED):
        for a in (0.2, 0.2 + math.pi / 3, 0.2 + 2 * math.pi / 3):          # inner volume: crossed silhouettes
            sd = np.array([math.cos(a), 0, math.sin(a)]); w = hgt * 0.50
            P = [np.array([x, gy + 0.6, z]) - sd * w / 2, np.array([x, gy + 0.6, z]) + sd * w / 2,
                 np.array([x, gy + hgt * 0.97, z]) + sd * w / 2, np.array([x, gy + hgt * 0.97, z]) - sd * w / 2]
            nn = nrm(np.cross(sd, UP) + UP * 0.3)
            k = mesh.add(P, [nn] * 4, [(0, 1), (1, 1), (1, 0), (0, 0)], [PAL['bough'] * 0.6] * 2 + [PAL['bough'] * 0.9] * 2, 'pine_imp', kind=5)
            mesh.tris([[k, k + 1, k + 2], [k, k + 2, k + 3]])
        R = 2.4 * s; levels = 8
        for i in range(levels):
            t = i / (levels - 1)
            y = gy + 1.4 + t * (hgt * 0.88 - 1.4)
            L = R * (1 - t) ** 0.85 * (0.85 + 0.3 * r.random()) + 0.45
            cnt = 5 - int(t * 2.5); ph = r.random() * 6.28
            for j in range(cnt):
                ang = ph + j * 2 * math.pi / cnt + (r.random() - 0.5) * 0.5
                dr = np.array([math.cos(ang), 0, math.sin(ang)])
                droop = 0.25 + 0.3 * r.random() + 0.25 * (1 - t)
                base = np.array([x, y, z]) + dr * 0.1; tip = base + dr * L - UP * droop * L
                axis = nrm(tip - base); side = nrm(np.cross(UP, axis))
                bank = (r.random() - 0.5) * 0.9; upv = nrm(np.cross(axis, side))
                side = side * math.cos(bank) + upv * math.sin(bank)
                W = L * 0.95
                P = [base - side * W / 2, tip - side * W / 2, tip + side * W / 2, base + side * W / 2]
                nb = nrm(dr * 0.35 + UP); nt = nrm(dr + UP * 0.45)
                inner = 0.55 + 0.25 * t
                tint = [PAL['bough'] * inner, PAL['bough'], PAL['bough'], PAL['bough'] * inner]
                k = mesh.add(P, [nb, nt, nt, nb], [(0, 0), (1, 0), (1, 1), (0, 1)], tint, 'fir_bough', kind=5)
                mesh.tris([[k, k + 1, k + 2], [k, k + 2, k + 3]])
                # crossing card (spray seen edge-on from the side reads as a drooping silhouette)
                upv2 = nrm(np.cross(axis, side)); W2 = W * 0.6
                P2 = [base - upv2 * W2 / 2, tip - upv2 * W2 / 2, tip + upv2 * W2 / 2, base + upv2 * W2 / 2]
                k = mesh.add(P2, [nb, nt, nt, nb], [(0, 0.2), (1, 0.2), (1, 0.8), (0, 0.8)], tint, 'fir_bough', kind=5)
                mesh.tris([[k, k + 1, k + 2], [k, k + 2, k + 3]])

CAM_ZONE = np.array([0.0, -130.0])
def build_trees():
    r = np.random.default_rng(SEED + 5)
    for (x, z, s) in trees:
        gy = float(H(x, z)); hgt = (9 + 6 * r.random()) * s
        if math.hypot(x, z + 130) > 250: tree_card(x, z, s, gy, hgt)
        else: tree_impostor(x, z, s, gy, hgt)
        dzone = math.hypot(max(ZA['x0'] - x, 0, x - ZA['x1']), max(ZA['z0'] - z, 0, z - ZA['z1']))
        if dzone < 45:
            tree_near(x, z, s, gy, hgt, r)
build_trees()

def steep_at(x, z):
    return np.abs(H(x + 4, z) - H(x - 4, z)) / 8 + np.abs(H(x, z + 4) - H(x, z - 4)) / 8

def treelines():
    """Forest-edge strips: vertical cut-out quads carrying a row of spruce silhouettes, laid along arcs around the
    walkable shore wherever the slope is forested. Seen from the shore they stack into dense, layered forest."""
    V = np.array([0.0, -130.0]); n = 0
    r = 300.0
    while r < 2000:
        seg = 14 + r * 0.045
        nseg = int(2 * math.pi * r / seg)
        ph = (r * 0.37) % 1.0
        ang = (np.arange(nseg + 1) + ph) * 2 * math.pi / nseg
        X = V[0] + r * np.sin(ang); Z = V[1] + r * np.cos(ang)
        h = H(X, Z); f = fmask(X, Z, h)
        ok = np.array([min(f[i], f[i + 1]) >= 0.45 and min(h[i], h[i + 1]) >= 1.0 and abs(h[i + 1] - h[i]) <= seg * 0.6
                       and float(steep_at(X[i], Z[i])) <= 0.55 for i in range(nseg)])
        run = np.zeros(nseg, int)                                   # keep only runs of >= 3 segments (no stray dashes)
        i = 0
        while i < nseg:
            j = i
            while j < nseg and ok[j]: j += 1
            if j - i >= 3: run[i:j] = 1
            i = j + 1
        for i in range(nseg):
            if not run[i]: continue
            ht = 15.0 + 4.0 * float(vnoise(X[i] * 0.01, Z[i] * 0.01, 5))
            a = np.array([X[i], h[i] - 2.5, Z[i]]); b = np.array([X[i + 1], h[i + 1] - 2.5, Z[i + 1]])
            u0 = (i + ph) * seg / 40.0; u1 = u0 + seg / 40.0
            P = [a, b, b + UP * (ht + 2.5), a + UP * (ht + 2.5)]
            nn = nrm(np.array([V[0] - (X[i] + X[i + 1]) / 2, 0.0, V[1] - (Z[i] + Z[i + 1]) / 2]) + UP * 0.4)
            tint = [PAL['bough'] * 0.55, PAL['bough'] * 0.55, PAL['bough'] * 1.0, PAL['bough'] * 1.0]
            with ctx(mesh, 'treeline', None, F_CUTOUT | F_TWOSIDED):
                k = mesh.add(P, [nn] * 4, [(u0, 1), (u1, 1), (u1, 0), (u0, 0)], tint, 'treeline', kind=5)
                mesh.tris([[k, k + 1, k + 2], [k, k + 2, k + 3]])
            n += 1
        r += 22 + r * 0.05
    print('treeline strips: %d' % n)
treelines()

# ---------------------------------------------------------------- rocks, jetty, boat
def boulder(x, z, s, rot, tone, lod):
    gy = float(H(x, z)); t = (1 + 5 ** 0.5) / 2
    V = [nrm(v) for v in ([-1, t, 0], [1, t, 0], [-1, -t, 0], [1, -t, 0], [0, -1, t], [0, 1, t], [0, -1, -t], [0, 1, -t], [t, 0, -1], [t, 0, 1], [-t, 0, -1], [-t, 0, 1])]
    F = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
         (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    cache = {}
    def mid(i, j):
        key = (min(i, j), max(i, j))
        if key not in cache: V.append(nrm(V[i] + V[j])); cache[key] = len(V) - 1
        return cache[key]
    F2 = [] if lod == 0 else F
    if lod == 0:
        for a, b, c in F: ab, bc, ca = mid(a, b), mid(b, c), mid(c, a); F2 += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
    sc = np.array([1.0, 0.6, 0.85]) * s; cr, sr = math.cos(rot), math.sin(rot)
    P = []
    for v in V:
        d = 1 + 0.25 * (float(fbm(v[0] * 2 + x, v[2] * 2 + z + v[1], 2, 71)) - 0.5) * 2
        p = v * d * sc; P.append(np.array([x + p[0] * cr - p[2] * sr, gy - 0.25 * s + p[1], z + p[0] * sr + p[2] * cr]))
    P = np.array(P); Nn = np.zeros_like(P)
    for a, b, c in F2:
        fn = np.cross(P[b] - P[a], P[c] - P[a]); Nn[a] += fn; Nn[b] += fn; Nn[c] += fn
    Nn /= np.linalg.norm(Nn, axis=1, keepdims=True)
    # texture projected along the main axis of each facet: no streaks on steep sides
    Q, N2, uv, F3, seen_ = [], [], [], [], {}
    for tri in F2:
        fn = np.abs(np.cross(P[tri[1]] - P[tri[0]], P[tri[2]] - P[tri[0]])); fn[1] *= 1.3; ax = int(np.argmax(fn)); ids = []
        for i in tri:
            if (i, ax) not in seen_:
                seen_[(i, ax)] = len(Q); p = P[i]; Q.append(p); N2.append(Nn[i]); uv.append(np.array([(p[2], p[1]), (p[0], p[2]), (p[0], p[1])][ax]) / TEX['lichen']['scale'])
            ids.append(seen_[(i, ax)])
        F3.append(ids)
    P, Nn, F2 = np.array(Q), np.array(N2), F3
    with ctx(mesh, 'rock_near' if lod == 0 else 'rock_far', (x, z), 0):
        k = mesh.add(P, Nn, uv, PAL['lichen'] * tone, 'lichen')
        mesh.tris(np.array(F2) + k)

rr = np.random.default_rng(SEED + 7)
for (x, z, s) in rocks:
    _r, _t = rr.random() * 6.28, 0.85 + 0.3 * rr.random()
    for _l in (0, 1): boulder(x, z, s, _r, _t, _l)

def rowboat(cx, cz, yaw):
    """Lofted clinker-style hull, open top; thwarts; painted strake."""
    with ctx(mesh, 'world', None, 0):
        L = 4.2; n = 11; seg = 10
        ca, sa = math.cos(yaw), math.sin(yaw)
        def tw(p):  # boat space (x across, y up, z along) -> world
            return np.array([cx + p[0] * ca + p[2] * sa, p[1], cz - p[0] * sa + p[2] * ca])
        rings = []
        for i in range(n):
            t = i / (n - 1); zz = (t - 0.5) * L
            bw = 0.78 * math.sin(math.pi * (0.06 + 0.88 * t)) ** 0.7; dep = 0.48 * math.sin(math.pi * (0.04 + 0.92 * t)) ** 0.5
            sheer = 0.32 + 0.18 * (2 * t - 1) ** 2
            ring = []
            for k in range(seg + 1):
                a = math.pi * k / seg
                ring.append(np.array([-math.cos(a) * bw, sheer - math.sin(a) * dep - 0.05, zz]))
            rings.append(ring)
        for i in range(n - 1):
            for k in range(seg):
                P = [tw(rings[i][k]), tw(rings[i][k + 1]), tw(rings[i + 1][k + 1]), tw(rings[i + 1][k])]
                mid = (rings[i][k] + rings[i + 1][k + 1]) / 2
                out = tw(np.array([mid[0], mid[1] - 0.2, mid[2]])) - tw(np.array([0, 0.25, mid[2]]))
                tint = PAL['paint'] if k in (0, seg - 1) else PAL['boat']
                mesh.quad_out(*P, tint, 'planks', out)
                mesh.quad_out(*P, PAL['boat'] * 0.7, 'planks', -out)       # inside of the hull
        for zz in (-0.9, 0.1, 1.0):
            mesh.obox(tw(np.array([0, 0.22, zz])), [np.array([ca, 0, -sa]), UP, np.array([sa, 0, ca])], [0.62, 0.025, 0.12], PAL['planks'], 'planks')
rowboat(JETTY['x'] + 2.6, JETTY['z1'] - 3.5, 0.15)

# ---------------------------------------------------------------- reeds, grass, flowers (zone A)
def ground_cover():
    r = np.random.default_rng(SEED + 9)
    pts = np.stack([r.uniform(ZA['x0'] + 2, ZA['x1'] - 2, 30000), r.uniform(ZA['z0'] + 2, ZA['z1'] + 30, 30000)], 1)
    X, Z = pts[:, 0], pts[:, 1]; h = H(X, Z)
    jet = (np.abs(X - JETTY['x']) < 2.0) & (Z > JETTY['z0'] - 3)
    ok = ~jet & (path_dist(X, Z) > 0.95) & (cabin_dist(X, Z) > 0.55)
    for (a, b, s) in rocks: ok &= (X - a) ** 2 + (Z - b) ** 2 > (1.0 * s) ** 2
    fw = forest_w(X, Z)
    meadow = fbm(X * 0.04, Z * 0.04, 2, 81)
    reedn = fbm(X * 0.07, Z * 0.07, 3, 83)
    for i in np.nonzero(ok)[0]:
        x, z, hh = float(X[i]), float(Z[i]), float(h[i])
        if -0.4 < hh < 0.5 and reedn[i] > 0.47 and r.random() < 0.6:
            key, cls, w_, ht = 'reeds', 'reeds', 1.0, 1.1 + 0.9 * r.random()
        elif hh >= 0.9 and fw[i] < 0.35 and z < ZA['z1'] - 1:
            if r.random() > 0.46: continue
            key = 'wildfl' if r.random() < (0.28 if meadow[i] > 0.58 else 0.03) else 'tuft'
            cls, w_, ht = 'grass', 0.85, 0.5
        else:
            continue
        sc = 0.75 + 0.6 * r.random(); w_ *= sc; ht *= sc
        tex = {'reeds': 'reeds', 'wildfl': 'flowers', 'tuft': 'grass_tuft'}[key]
        ph = r.random() * 3.14
        with ctx(mesh, cls, None, F_CUTOUT | F_TWOSIDED | F_NOREFLECT * (cls == 'grass')):
            for a in (ph, ph + math.pi / 2):
                sd = np.array([math.cos(a), 0, math.sin(a)])
                b0 = np.array([x, hh - 0.04, z]) - sd * w_ / 2; b1 = b0 + sd * w_
                lean = np.array([math.cos(a + 1.57), 0, math.sin(a + 1.57)]) * 0.1 * (r.random() - 0.5)
                P = [b0, b1, b1 + UP * ht + lean, b0 + UP * ht + lean]
                nn = nrm(UP * 0.55 + np.cross(sd, UP) * 0.35 + SUN * 0.6)        # blades stand up: the level sun lights them
                t0 = PAL[key] * (0.62 + 0.5 * r.random()) + (np.array([0.05, 0.035, 0.0]) * r.random() ** 2 if key == 'tuft' else 0)
                if key == 'reeds' and r.random() < 0.3: t0 = np.array([0.50, 0.44, 0.27]) * (0.8 + 0.3 * r.random())
                k = mesh.add(P, [nn] * 4, [(0, 1), (1, 1), (1, 0), (0, 0)], [t0 * 0.6, t0 * 0.6, t0, t0], tex, kind=1)
                mesh.tris([[k, k + 1, k + 2], [k, k + 2, k + 3]])
ground_cover()

def cabin_grass():
    """Long grass and flowers along the foundation, where nobody walks."""
    r = np.random.default_rng(SEED + 21); pts = []
    x0, z0, x1, z1 = CAB
    for _ in range(170):
        side = r.integers(0, 4); off = 0.25 + 0.55 * r.random() ** 2
        if side == 0: p = (r.uniform(x0, x1), z0 - off)
        elif side == 1: p = (x0 - off, r.uniform(z0, z1))
        elif side == 2: p = (x1 + off, r.uniform(z0, z1))
        else: p = (r.uniform(PORCH[2] + 0.3, x1), z1 + off)
        pts.append(p)
    for _ in range(40):
        p = (r.uniform(PORCH[0], PORCH[2]), PORCH[3] + 0.2 + 0.4 * r.random())
        if not (STEPS[0] - 0.3 < p[0] < STEPS[2] + 0.3): pts.append(p)
    for (x, z) in pts:
        if float(path_dist(x, z)) < 0.8: continue
        if -0.9 < z - (CZ - 0.3) < 0.9 and x < x0: continue                 # chimney foot
        hh = float(H(x, z)); key, tex = ('wildfl', 'flowers') if r.random() < 0.22 else ('tuft', 'grass_tuft')
        sc = 0.7 + 0.7 * r.random(); w_, ht, ph = 0.8 * sc, 0.55 * sc, r.random() * 3.14
        with ctx(mesh, 'grass', None, F_CUTOUT | F_TWOSIDED | F_NOREFLECT):
            for a in (ph, ph + math.pi / 2):
                sd = np.array([math.cos(a), 0, math.sin(a)])
                b0 = np.array([x, hh - 0.05, z]) - sd * w_ / 2; b1 = b0 + sd * w_
                t0 = PAL[key] * (0.62 + 0.5 * r.random()) + (np.array([0.05, 0.035, 0.0]) * r.random() ** 2 if key == 'tuft' else 0)
                k = mesh.add([b0, b1, b1 + UP * ht, b0 + UP * ht], [nrm(UP * 0.55 + np.cross(sd, UP) * 0.35 + SUN * 0.6)] * 4, [(0, 1), (1, 1), (1, 0), (0, 0)], [t0 * 0.6, t0 * 0.6, t0, t0], tex, kind=1)
                mesh.tris([[k, k + 1, k + 2], [k, k + 2, k + 3]])
cabin_grass()

# ---------------------------------------------------------------- water, sky, clouds, sun, mist
def water():
    """Quadtree of quads: 4 m by the shore and the jetty (Fresnel is evaluated per vertex), up to 64 m far out."""
    near = np.array([(x, -90.0) for x in range(-90, 91, 5)] + [(JETTY['x'], z) for z in range(-90, -60, 4)], float)
    def cell(x, z, s):
        gx, gz = np.meshgrid(np.linspace(x, x + s, 9), np.linspace(z, z + s, 9))
        if H(gx, gz).min() > 0.05: return
        d = np.hypot(np.maximum(np.maximum(x - near[:, 0], near[:, 0] - x - s), 0), np.maximum(np.maximum(z - near[:, 1], near[:, 1] - z - s), 0)).min()
        if s > 4 and d < s * 0.75:
            for a in (0, s / 2):
                for b in (0, s / 2): cell(x + a, z + b, s / 2)
            return
        P = [[x, 0, z], [x, 0, z + s], [x + s, 0, z + s], [x + s, 0, z]]
        mesh.quad_out(*P, np.array([0.05, 0.085, 0.09]), 'water', UP)
    with ctx(mesh, 'water', None, F_WATER | F_BLEND | F_SCROLL | F_NOREFLECT):
        for x in np.arange(-384, 384, 64.0):
            for z in np.arange(-160, 352, 64.0): cell(x, z, 64.0)
water()

def wind_patches():
    """Breeze-roughened patches on the lake: a hazy sky-coloured veil over the mirror reflection (scrolling)."""
    st = 40.0
    xs = np.arange(-340, 340.1, st); zs = np.arange(-140, 320.1, st)
    V = np.array([0.0, 2.0, -130.0])
    with ctx(mesh, 'wind', None, F_BLEND | F_SCROLL | F_NOREFLECT):
        for x in xs[:-1]:
            for z in zs[:-1]:
                gx, gz = np.meshgrid(np.linspace(x, x + st, 6), np.linspace(z, z + st, 6))
                if H(gx, gz).min() > 0.3: continue
                P = [np.array(p, float) for p in ([x, 0.03, z], [x, 0.03, z + st], [x + st, 0.03, z + st], [x + st, 0.03, z])]
                cols = []; al = []
                for p in P:
                    d = p - V; d[1] = -d[1]; cols.append(sky_rgb(d)); al.append(0.5 * float(smoothstep(12, 85, np.hypot(p[0] - JETTY['x'], p[2] - (JETTY['z1'] - 6)))))
                k0 = mesh.add(P, [UP] * 4, [(p[0] / 140.0, p[2] / 140.0) for p in P], np.array(cols), 'mist', kind=99, alpha=np.array(al))
                if np.dot(np.cross(P[1] - P[0], P[2] - P[0]), UP) < 0: mesh.tris([[k0, k0 + 2, k0 + 1], [k0, k0 + 3, k0 + 2]])
                else: mesh.tris([[k0, k0 + 1, k0 + 2], [k0, k0 + 2, k0 + 3]])

def sky_dome():
    R = 10000.0; rings = [0.0, 0.02, 0.05, 0.09, 0.14, 0.22, 0.32, 0.45, 0.62, 0.80, 1.05, 1.5707]
    sa = math.atan2(SUN[2], SUN[0]); off = np.radians([-180, -150, -120, -97, -78, -62, -50, -40, -31, -23, -16, -10, -5, 0, 5, 10, 16, 23, 31, 40, 50, 62, 78, 97, 120, 150, 180])
    azs = sa + off; nseg = len(azs) - 1
    with ctx(mesh, 'sky', None, F_NOFOG):
        for i in range(len(rings) - 1):
            for k in range(nseg):
                pts = []; cols = []
                for (e, a) in ((rings[i], k), (rings[i], k + 1), (rings[i + 1], k + 1), (rings[i + 1], k)):
                    az = azs[a]
                    d = np.array([math.cos(e) * math.cos(az), math.sin(e), math.cos(e) * math.sin(az)])
                    pts.append(d * R); cols.append(sky_rgb(d))
                inward = -(pts[0] + pts[2]) / 2
                P = pts
                if np.dot(np.cross(P[1] - P[0], P[2] - P[0]), inward) < 0: P = P[::-1]; cols = cols[::-1]
                k0 = mesh.add(P, [nrm(-p) for p in P], [(0, 0)] * 4, np.array(cols), 'white', kind=99)
                mesh.tris([[k0, k0 + 1, k0 + 2], [k0, k0 + 2, k0 + 3]])
sky_dome()
wind_patches()

def clouds():
    Y = 2200.0; ext = 12000.0; n = 10
    xs = np.linspace(-ext, ext, n + 1)
    with ctx(mesh, 'clouds', None, F_BLEND | F_SCROLL | F_NOFOG | F_TWOSIDED):
        for i in range(n):
            for j in range(n):
                P = []; cols = []; al = []
                for (a, b) in ((i, j), (i + 1, j), (i + 1, j + 1), (i, j + 1)):
                    p = np.array([xs[a], Y, xs[b]]); P.append(p)
                    hz = np.array([p[0], 0, p[2]]); cs = float(np.dot(hz / max(np.linalg.norm(hz), 1e-6), nrm([SUN[0], 0, SUN[2]])))
                    warm = (0.5 + 0.5 * cs) ** 2
                    col = np.array([1.0, 0.66, 0.42]) * 1.05 * warm + np.array([0.66, 0.58, 0.66]) * 0.8 * (1 - warm)
                    horizon = math.hypot(p[0], p[2]) / ext
                    al.append(float(np.clip((1 - horizon) * 1.6, 0, 1)) * 0.9)
                    cols.append(col)
                k0 = mesh.add(P, [-UP] * 4, [(p[0] / 2600.0, p[2] / 2600.0) for p in P], np.array(cols), 'clouds', kind=99, alpha=np.array(al))
                mesh.tris([[k0, k0 + 1, k0 + 2], [k0, k0 + 2, k0 + 3]])
clouds()

def sun_glow():
    D = SUN * 9500.0
    side = nrm(np.cross(UP, SUN)); up = np.cross(SUN, side)
    with ctx(mesh, 'sunglow', None, F_ADD | F_NOFOG):
        for (size, col, al) in ((3600.0, np.array([1.0, 0.52, 0.22]), 0.34), (900.0, np.array([1.0, 0.80, 0.50]), 0.9), (240.0, np.array([1.0, 0.97, 0.9]), 1.0)):
            P = [D - side * size - up * size, D + side * size - up * size, D + side * size + up * size, D - side * size + up * size]
            if np.dot(np.cross(P[1] - P[0], P[2] - P[0]), -SUN) < 0: P = P[::-1]
            k0 = mesh.add(P, [-SUN] * 4, [(0, 0), (1, 0), (1, 1), (0, 1)], col, 'glow', kind=99, alpha=np.full(4, al))
            mesh.tris([[k0, k0 + 1, k0 + 2], [k0, k0 + 2, k0 + 3]])
sun_glow()


def build():
    m = mesh.done()
    m['trees'] = trees; m['rocks'] = rocks; m['colliders'] = colliders; m['za_tiles'] = za_tiles
    return m

if __name__ == '__main__':
    m = build(); cls = m['CL'][m['T'][:, 0]]
    print('verts %d tris %d' % (len(m['P']), len(cls)), {c: int((cls == c).sum()) for c in np.unique(cls)}, 'pages', len(za_tiles))
