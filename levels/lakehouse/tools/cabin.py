#!/usr/bin/env python3
"""The cabin (study inside, stone and timber outside, porch, steps, chimney) and the jetty, as lightmapped faces.

Every surface is a parallelogram ("face") owning a lightmap chart, optionally trimmed by a convex polygon in its own
(s, t) coordinates (gables, pieces cut at the water line). Modelled in the frame of interior/tools/build_scene.py
(y = 0 at the floor, sunny windows towards -z) and turned into world space by common.to_world."""
import math
import numpy as np
from common import *

# ---------------------------------------------------------------- dimensions (local frame)
X0, X1 = -3.5, 3.5; Z0, Z1 = -2.75, 2.75
HT = 3.1; WALL = 0.45
XO, ZO = X1 + WALL, Z1 + WALL                       # outer wall planes
STONE_Y, EAVE_Y, RIDGE_Y = 0.75, 3.3, 5.8
FOOT = -1.35                                        # foundations end here (below the ground)
W1, W2, W3 = (-1.6, 1.15), (1.35, 1.15), (0.6, 1.0) # windows: centre, width
SILL, TOP = 0.82, 2.62
DOOR = (2.25, 3.25, 2.1)                            # x0, x1, height, in the lake-side wall
DECK = dict(x0=0.35, x1=3.95, z0=-5.45, z1=-3.2, y=-0.02)
STEP = dict(x0=1.95, x1=3.55, n=4, rise=0.19, run=0.38)

# ---------------------------------------------------------------- materials
# tint: target average albedo (sRGB); scale: metres per repeat; density: lightmap texels per metre
MATS = {}
def mat(name, tex=None, tint=(1, 1, 1), scale=1.0, density=48, emit=(0, 0, 0), mode='tile', board=0.0, age=0.0):
    MATS[name] = dict(id=len(MATS), name=name, tex=tex, tint=list(tint), scale=scale, density=density, emit=list(emit), mode=mode, board=board, age=age)
mat('floor',    'wood_floor_worn',        (0.62, 0.46, 0.32), 2.2, 56)
mat('rug',      '@rug',                   (1, 1, 1), 1.0, 56, mode='fit')
mat('plaster',  'plastered_wall_02',      (0.86, 0.82, 0.74), 2.5, 32)
mat('ceiling',  'plastered_wall_02',      (0.80, 0.76, 0.68), 2.5, 15)
mat('panel',    'walnut_veneer',          (0.40, 0.27, 0.17), 1.2, 36)
mat('beam',     'wood_table_001',         (0.30, 0.20, 0.13), 1.5, 18, mode='grainv')
mat('shelf',    'wood_cabinet_worn_long', (0.36, 0.235, 0.15), 1.0, 40, mode='grainv')
mat('books',    '@books',                 (1, 1, 1), 1.0, 80, mode='fitv')
mat('bookside', '@bookside',              (1, 1, 1), 1.0, 20)
mat('stone',    'old_stone_wall',         (0.62, 0.58, 0.52), 1.6, 56)
mat('soot',     'old_stone_wall',         (0.17, 0.155, 0.14), 1.6, 40)
mat('desk',     'wood_cabinet_worn_long', (0.40, 0.265, 0.17), 1.0, 44, mode='grainv')
mat('leather',  'brown_leather',          (0.44, 0.22, 0.12), 1.0, 44)
mat('reveal',   'plastered_wall_02',      (0.88, 0.84, 0.76), 2.5, 44)
mat('frame',    'walnut_veneer',          (0.40, 0.33, 0.265), 1.0, 40, mode='grainv')
mat('painting', '@painting',              (1, 1, 1), 1.0, 96, mode='fit')
mat('paper',    None,                     (0.86, 0.82, 0.70), 1.0, 64)
mat('brass',    None,                     (0.60, 0.45, 0.20), 1.0, 48)
mat('ceramic',  None,                     (0.30, 0.42, 0.55), 1.0, 48)
mat('wax',      None,                     (0.90, 0.86, 0.75), 1.0, 48, emit=(0.5, 0.26, 0.08))
mat('flame',    None,                     (0.9, 0.7, 0.3), 1.0, 48, emit=(70.0, 34.0, 9.0))
mat('ember',    None,                     (0.20, 0.08, 0.03), 1.0, 48, emit=(12.0, 4.0, 0.9))
mat('log',      'wood_table_001',         (0.16, 0.11, 0.08), 1.0, 40)
mat('doorwood', 'dark_wooden_planks',     (0.40, 0.29, 0.19), 1.1, 56, mode='tilerot')
mat('iron',     None,                     (0.13, 0.12, 0.115), 1.0, 40)
# outside
mat('xstone',   'old_stone_wall',         (0.375, 0.355, 0.325), 1.7, 42, age=1.0)
mat('xtimber',  'old_wood_floor',         (0.30, 0.255, 0.205), 1.4, 38, mode='siding', board=0.21, age=0.6)
mat('xpost',    'old_wood_floor',         (0.265, 0.205, 0.15), 1.0, 48, mode='grain')
mat('xtrim',    'old_wood_floor',         (0.325, 0.26, 0.19), 1.0, 46, mode='grain')
mat('xshutter', 'dark_wooden_planks',     (0.155, 0.205, 0.19), 1.0, 40, mode='tilerot')
mat('shakes',   'old_wood_floor',         (0.285, 0.25, 0.215), 1.3, 22, mode='shakes', board=0.17, age=0.6)
mat('soffit',   'dark_wooden_planks',     (0.33, 0.25, 0.18), 1.8, 20)
mat('deck',     'old_wood_floor',         (0.40, 0.33, 0.25), 1.5, 48, mode='boards', board=0.16667)
mat('skirt',    'old_wood_floor',         (0.27, 0.215, 0.165), 1.3, 32, mode='boards', board=0.1875, age=0.8)
mat('step',     'dry_riverbed_rock',      (0.35, 0.33, 0.30), 1.6, 44, age=0.4)
mat('xcap',     'dry_riverbed_rock',      (0.32, 0.30, 0.275), 1.5, 24)
mat('firewood', '@logs',                  (1, 1, 1), 1.0, 60)
mat('bark',     'pine_bark',              (0.30, 0.22, 0.16), 1.0, 28)
mat('barrel',   'old_wood_floor',         (0.36, 0.26, 0.18), 1.0, 40, mode='boards', board=0.11)
mat('lamp',     None,                     (0.8, 0.6, 0.35), 1.0, 60, emit=(16.0, 7.6, 2.3))
mat('jdeck',    'old_wood_floor',         (0.45, 0.375, 0.29), 1.5, 44.4, mode='boards', board=0.18)
mat('jpost',    'old_wood_floor',         (0.31, 0.25, 0.185), 1.2, 26, mode='grain')

FACES = []
S = dict(zone='in', cl='misc', dens=1.0, world=False, flags=())          # defaults for new faces
class ctx:
    def __init__(self, **k): self.k = k
    def __enter__(self): self.p = dict(S); S.update(self.k)
    def __exit__(self, *a): S.clear(); S.update(self.p)

def face(o, u, v, m, flags=(), uvoff=(0.0, 0.0), poly=None):
    """Parallelogram o + s*u + t*v; normal = u x v must point to the visible side."""
    o = np.asarray(o, float); u = np.asarray(u, float); v = np.asarray(v, float)
    n = np.cross(u, v); ln = np.linalg.norm(n)
    if ln < 1e-9: return None
    n = n / ln; d = S['dens']
    if S['zone'] == 'in' and n[1] < -0.7 and o[1] < 2.0 and m not in ('beam', 'ceiling'): d *= 0.4     # undersides of furniture
    c = o + (u + v) / 2
    if not S['world']: o, u, v, n = to_world(o), dir_world(u), dir_world(v), dir_world(n)
    f = dict(o=o, u=u, v=v, n=n, mat=m, flags=list(flags) + list(S['flags']), uvoff=list(uvoff), dens=d, poly=poly, zone=S['zone'], cl=S['cl'], lc=c)
    FACES.append(f); return f

def quad_out(o, u, v, out, m, **k):
    """face() with the winding chosen so that the normal points along `out` (v stays the vertical direction)."""
    o = np.asarray(o, float); u = np.asarray(u, float); v = np.asarray(v, float)
    if np.dot(np.cross(u, v), out) < 0:
        o, u = o + u, -u
        if k.get('poly') is not None: k['poly'] = [(1 - s, t) for (s, t) in k['poly']][::-1]
    return face(o, u, v, m, **k)

def box(c, size, m, skip=(), mats=None, flags=()):
    c = np.asarray(c, float); hx, hy, hz = np.asarray(size, float) / 2
    x0, x1, y0, y1, z0, z1 = c[0] - hx, c[0] + hx, c[1] - hy, c[1] + hy, c[2] - hz, c[2] + hz
    F = {'px': ([x1, y0, z1], [0, 0, z0 - z1], [0, y1 - y0, 0]), 'nx': ([x0, y0, z0], [0, 0, z1 - z0], [0, y1 - y0, 0]),
         'py': ([x0, y1, z1], [x1 - x0, 0, 0], [0, 0, z0 - z1]), 'ny': ([x0, y0, z0], [x1 - x0, 0, 0], [0, 0, z1 - z0]),
         'pz': ([x0, y0, z1], [x1 - x0, 0, 0], [0, y1 - y0, 0]), 'nz': ([x1, y0, z0], [x0 - x1, 0, 0], [0, y1 - y0, 0])}
    for k, (o, u, v) in F.items():
        if k not in skip: face(o, u, v, (mats or {}).get(k, m), flags)
def box2(a, b, m, **k): a = np.asarray(a, float); b = np.asarray(b, float); box((a + b) / 2, b - a, m, **k)

def oriented_box(c, a0, a1, a2, h0, h1, h2, m, skip=()):
    c = np.asarray(c, float); ax = [np.asarray(a, float) for a in (a0, a1, a2)]; hs = [h0, h1, h2]
    for i in range(3):
        for sg in (1, -1):
            if (i, sg) in skip: continue
            j, k = (i + 1) % 3, (i + 2) % 3
            f = c + ax[i] * hs[i] * sg
            quad_out(f - ax[j] * hs[j] - ax[k] * hs[k], ax[j] * 2 * hs[j], ax[k] * 2 * hs[k], ax[i] * sg, m)

def wall_with_holes(o, u, v, holes, m, flags=()):
    """Rectangle with rectangular holes (s0, t0, s1, t1) in metres along u/v, split into rectangles."""
    U = np.linalg.norm(u); V = np.linalg.norm(v); uh = u / U; vh = v / V
    cl = lambda a, hi: min(max(a, 0.0), hi)
    xs = sorted(set([0.0, U] + [cl(h[0], U) for h in holes] + [cl(h[2], U) for h in holes]))
    ys = sorted(set([0.0, V] + [cl(h[1], V) for h in holes] + [cl(h[3], V) for h in holes]))
    for j in range(len(ys) - 1):
        y0, y1 = ys[j], ys[j + 1]; run = None
        for i in range(len(xs) - 1):
            x0, x1 = xs[i], xs[i + 1]; cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
            inside = any(h[0] <= cx <= h[2] and h[1] <= cy <= h[3] for h in holes)
            if not inside: run = (run[0], x1) if run else (x0, x1)
            if inside or i == len(xs) - 2:
                if run:
                    e = 0.004       # tiny overlap between pieces: hides T-junction cracks
                    face(o + uh * (run[0] - e) + vh * (y0 - e), uh * (run[1] - run[0] + 2 * e), vh * (y1 - y0 + 2 * e), m, flags,
                         uvoff=(0, 0)); FACES[-1]['uvm'] = (run[0], y0)
                    run = None

PORTALS = []; WINDOWS = []; FIRES = []; SHAFTS = []; GLASS = []; CARDS = []
def cylinder(c, r, y0, y1, n, m, cap_top=True, r1=None):
    r1 = r if r1 is None else r1
    for i in range(n):
        a0 = 2 * math.pi * i / n; a1 = 2 * math.pi * (i + 1) / n
        p0 = np.array([c[0] + r * math.cos(a0), y0, c[1] + r * math.sin(a0)]); p1 = np.array([c[0] + r * math.cos(a1), y0, c[1] + r * math.sin(a1)])
        quad_out(p0, p1 - p0, [0, y1 - y0, 0], [math.cos((a0 + a1) / 2), 0, math.sin((a0 + a1) / 2)], m)
    if cap_top:
        a = np.arange(n) * 2 * math.pi / n
        poly = [(0.5 + 0.5 * math.cos(t), 0.5 + 0.5 * math.sin(t)) for t in a]
        quad_out([c[0] - r, y1, c[1] + r], [2 * r, 0, 0], [0, 0, -2 * r], [0, 1, 0], m, poly=poly)

def window_in_wall(axis, side, centre, width, sill, top, name):
    if axis == 'z':
        zi = Z0 if side < 0 else Z1; U = np.array([width, 0, 0]); out = np.array([0, 0, float(side)])
        inner_o = np.array([centre - width / 2, sill, zi])
    else:
        xi = X0 if side < 0 else X1; out = np.array([float(side), 0, 0])
        U = np.array([0, 0, -width]) if side < 0 else np.array([0, 0, width])
        inner_o = np.array([xi, sill, centre + width / 2]) if side < 0 else np.array([xi, sill, centre - width / 2])
    depth = out * WALL; V = np.array([0, top - sill, 0])
    quad_out(inner_o, U, depth, [0, 1, 0], 'reveal'); quad_out(inner_o + V, U, depth, [0, -1, 0], 'reveal')
    quad_out(inner_o, depth, V, U, 'reveal'); quad_out(inner_o + U, depth, V, -U, 'reveal')
    g = inner_o + depth * 0.55
    PORTALS.append(dict(name=name, o=inner_o + depth, u=U, v=V, n=out))
    WINDOWS.append(dict(name=name, inner=inner_o, u=U, v=V, depth=depth, out=out, glass=g))
    uh = U / np.linalg.norm(U); vh = np.array([0, 1.0, 0]); W = np.linalg.norm(U); Hh = V[1]
    mw, md, fw = 0.06, 0.09, 0.07
    B_ = [(g + U * 0.5 + V * 0.5, mw, Hh), (g + V * 0.62 + U * 0.5, W, mw), (g + uh * fw / 2 + V * 0.5, fw, Hh), (g + U - uh * fw / 2 + V * 0.5, fw, Hh),
          (g + U * 0.5 + vh * fw / 2, W, fw), (g + U * 0.5 + V - vh * fw / 2, W, fw)]
    for (c, su, sv) in B_: oriented_box(c, uh, vh, out, su / 2, sv / 2, md / 2, 'frame')

# ---------------------------------------------------------------- the study
def study():
    with ctx(cl='floor'):
        face([X0 - 0.03, 0, Z1 + 0.03], [X1 - X0 + 0.06, 0, 0], [0, 0, Z0 - Z1 - 0.06], 'floor', flags=['floor'])
        face([DOOR[0] - 0.02, 0, Z0 - 0.02], [DOOR[1] - DOOR[0] + 0.04, 0, 0], [0, 0, -WALL + 0.01], 'desk', flags=['nofm'])     # threshold
    with ctx(cl='ceil'):
        face([X0 - 0.03, HT, Z0 - 0.03], [X1 - X0 + 0.06, 0, 0], [0, 0, Z1 - Z0 + 0.06], 'ceiling')
    wainscot = 1.0; x = 0.03
    def wall(o, u, v, holes):
        o, u, v = [np.asarray(a, float) for a in (o, u, v)]; uh = u / np.linalg.norm(u); vh = v / np.linalg.norm(v)
        wall_with_holes(o - uh * x - vh * x, u + uh * 2 * x, v + vh * 2 * x, [(h[0] + x, h[1] + x, h[2] + x, h[3] + x) for h in holes], 'plaster')
    def run(p0, p1, nrm_):
        p0 = np.asarray(p0, float); p1 = np.asarray(p1, float); nr = np.asarray(nrm_, float); d = p1 - p0; L = np.linalg.norm(d)
        quad_out(p0 + nr * 0.02, d, [0, wainscot, 0], nr, 'panel')
        with ctx(dens=0.5):
            oriented_box((p0 + p1) / 2 + nr * 0.035 + np.array([0, wainscot + 0.02, 0]), d / L, [0, 1, 0], nr, L / 2, 0.035, 0.035, 'shelf', skip=((2, -1),))
            oriented_box((p0 + p1) / 2 + nr * 0.03 + np.array([0, 0.06, 0]), d / L, [0, 1, 0], nr, L / 2, 0.06, 0.03, 'shelf', skip=((2, -1),))
    with ctx(cl='s'):
        w = lambda W: (W[0] - W[1] / 2 - X0, SILL, W[0] + W[1] / 2 - X0, TOP)
        wall([X0, 0, Z0], [X1 - X0, 0, 0], [0, HT, 0], [w(W1), w(W2), (DOOR[0] - X0, -0.03, DOOR[1] - X0, DOOR[2])])
        window_in_wall('z', -1, *W1, SILL, TOP, 'win_desk'); window_in_wall('z', -1, *W2, SILL, TOP, 'win_porch')
        run([X0, 0, Z0], [DOOR[0] - 0.09, 0, Z0], [0, 0, 1]); run([DOOR[1] + 0.09, 0, Z0], [X1, 0, Z0], [0, 0, 1])
        # door opening: jambs, head, casing
        dx0, dx1, dh = DOOR
        for xx, sg in ((dx0, 1), (dx1, -1)): quad_out([xx, -0.03, Z0 + 0.03], [0, 0, -WALL - 0.133], [0, dh + 0.03, 0], [sg, 0, 0], 'xtrim')      # one piece through to the front of the casing
        quad_out([dx0, dh, Z0 + 0.03], [dx1 - dx0, 0, 0], [0, 0, -WALL - 0.143], [0, -1, 0], 'xtrim')
        for xx in (dx0 - 0.045, dx1 + 0.045): box([xx, dh / 2, Z0 + 0.02], [0.09, dh, 0.04], 'desk', skip=('ny', 'nz'))
        box([(dx0 + dx1) / 2, dh + 0.05, Z0 + 0.02], [dx1 - dx0 + 0.18, 0.10, 0.04], 'desk', skip=('nz',))
        PORTALS.append(dict(name='door', o=np.array([dx0, 0, -ZO]), u=np.array([dx1 - dx0, 0, 0]), v=np.array([0, dh, 0]), n=np.array([0, 0, -1.0])))
        # the open leaf rests against the fireplace-side wall
        box2([3.355, 0.012, Z0 + 0.05], [3.405, 2.07, Z0 + 1.03], 'doorwood', skip=('px', 'ny'))
        for yy in (0.28, 1.05, 1.82): box2([3.325, yy - 0.06, Z0 + 0.09], [3.355, yy + 0.06, Z0 + 0.99], 'desk', skip=('px',))
        box2([3.30, 0.98, Z0 + 0.91], [3.325, 1.12, Z0 + 0.95], 'iron', skip=('px',))
    with ctx(cl='n'): wall([X1, 0, Z1], [X0 - X1, 0, 0], [0, HT, 0], [(X1 - 1.27, -0.03, X1 + 3.27, 2.43)])        # the bookshelf has its own back
    with ctx(cl='w'):
        wall([X0, 0, Z1], [0, 0, Z0 - Z1], [0, HT, 0], [(Z1 - (W3[0] + W3[1] / 2), SILL + 0.1, Z1 - (W3[0] - W3[1] / 2), TOP - 0.1)])
        window_in_wall('x', -1, *W3, SILL + 0.1, TOP - 0.1, 'win_side')
        run([X0, 0, Z1], [X0, 0, Z0], [1, 0, 0])
    with ctx(cl='e'):
        wall([X1, 0, Z0], [0, 0, Z1 - Z0], [0, HT, 0], [])
        run([X1, 0, Z0], [X1, 0, -0.55], [-1, 0, 0]); run([X1, 0, 1.15], [X1, 0, Z1], [-1, 0, 0])
    with ctx(cl='ceil'):
        for bx in (-2.3, 0.0, 2.3): box([bx, HT - 0.16, 0], [0.26, 0.32, Z1 - Z0], 'beam', skip=('py', 'pz', 'nz'))
        box([0, HT - 0.1, Z0 + 0.12], [X1 - X0, 0.2, 0.24], 'beam', skip=('py', 'nz', 'px', 'nx'))
        box([0, HT - 0.1, Z1 - 0.12], [X1 - X0, 0.2, 0.24], 'beam', skip=('py', 'pz', 'px', 'nx'))
    with ctx(cl='n'): bookshelf()
    with ctx(cl='e'): fireplace()
    with ctx(cl='mid'): furniture()

def bookshelf():
    x0, x1 = -3.3, 1.3; d = 0.42; zb = Z1 - d; htop = 2.45
    shelves = [0.10, 0.52, 0.92, 1.30, 1.66, 2.02, htop - 0.05]
    with ctx(dens=0.3): box([(x0 + x1) / 2, htop / 2, Z1 - 0.02], [x1 - x0, htop, 0.04], 'shelf', skip=('pz',))
    for xs in np.linspace(x0, x1, 4): box([xs, htop / 2, Z1 - d / 2], [0.05, htop, d], 'shelf', skip=('pz',))
    for y in shelves: box([(x0 + x1) / 2, y, Z1 - d / 2], [x1 - x0, 0.04, d], 'shelf', skip=('pz',))
    box([(x0 + x1) / 2, htop + 0.06, Z1 - d / 2 + 0.02], [x1 - x0 + 0.12, 0.08, d + 0.06], 'shelf', skip=('pz',))
    rng = np.random.default_rng(5); bays = np.linspace(x0, x1, 4)
    for b in range(3):
        bx0, bx1 = bays[b] + 0.03, bays[b + 1] - 0.03
        for si in range(len(shelves) - 1):
            ybase = shelves[si] + 0.02; space = shelves[si + 1] - shelves[si] - 0.06; x = bx0
            while x < bx1 - 0.05:
                r = min(bx1 - x, rng.uniform(0.25, 0.6)); hgt = min(space, rng.uniform(0.20, 0.30)); dep = rng.uniform(0.18, 0.26)
                zf = zb + 0.03 + (0.26 - dep) * 0.3
                box([x + r / 2, ybase + hgt / 2, zf + dep / 2], [r, hgt, dep], 'books', mats={'py': 'bookside', 'px': 'bookside', 'nx': 'bookside'}, skip=('pz', 'ny'))
                FACES[-1]['uvoff'] = [rng.random(), 0]
                x += r + rng.uniform(0.0, 0.12)
                if rng.random() < 0.25 and x < bx1 - 0.12: x += rng.uniform(0.04, 0.12)

def candle(x, z, y, h=0.12, r=0.011):
    """Lit candle: wax, a small emissive flame, a flickering glow."""
    cylinder((x, z), r, y, y + h, 6, 'wax')
    box([x, y + h + 0.022, z], [0.012, 0.04, 0.012], 'flame', skip=('ny',), flags=['emit'])
    FIRES.append(dict(c=[x, y + h + 0.025, z], w=0.42, h=0.42, kind='candle'))

def fireplace():
    xw = X1; zc = 0.3; wb = 1.7; dep = 0.36; sw, sh = 1.7, 1.45; ow, oh = 0.95, 0.85; fx = xw - dep
    box([xw - dep / 2, 1.62 + (HT - 1.62) / 2, zc], [dep, HT - 1.62, wb], 'plaster', skip=('px', 'py'))
    wall_with_holes(np.array([fx, 0, zc - sw / 2]), np.array([0, 0, sw]), np.array([0, sh, 0]), [((sw - ow) / 2, -0.01, (sw + ow) / 2, oh)], 'stone')
    for zz, nz in ((zc - sw / 2, -1), (zc + sw / 2, 1)): quad_out([fx, 0, zz], [dep, 0, 0], [0, sh, 0], [0, 0, nz], 'stone')
    face([xw - 0.02, 0, zc - ow / 2], [0, 0, ow], [0, oh, 0], 'soot')
    for zz, sg in ((zc - ow / 2, 1), (zc + ow / 2, -1)): quad_out([fx, 0, zz], [dep - 0.02, 0, 0], [0, oh, 0], [0, 0, sg], 'soot')
    face([fx, oh, zc - ow / 2], [dep - 0.02, 0, 0], [0, 0, ow], 'soot')
    face([fx, 0.085, zc + ow / 2], [dep, 0, 0], [0, 0, -ow], 'soot')
    box([xw - dep / 2 - 0.12, 0.04, zc], [dep + 0.24, 0.08, sw + 0.2], 'stone', skip=('px', 'ny'))
    box([xw - dep / 2 - 0.06, sh + 0.05, zc], [dep + 0.14, 0.1, sw + 0.16], 'desk', skip=('px',))
    for dz in (-0.22, 0.22): box([xw - 0.24, 0.12, zc + dz], [0.30, 0.04, 0.04], 'iron', skip=('ny',))
    box([xw - 0.17, 0.20, zc], [0.11, 0.11, 0.66], 'log', skip=('ny',)); box([xw - 0.31, 0.20, zc + 0.02], [0.10, 0.10, 0.60], 'log', skip=('ny',))
    box([xw - 0.24, 0.32, zc - 0.04], [0.09, 0.09, 0.52], 'log', skip=('ny',))
    box([xw - 0.24, 0.17, zc], [0.06, 0.06, 0.56], 'ember', skip=('ny',), flags=['emit']); box([xw - 0.24, 0.265, zc - 0.04], [0.05, 0.03, 0.46], 'ember', skip=('ny',), flags=['emit'])
    FIRES.append(dict(c=[xw - 0.30, 0.40, zc], w=ow * 0.9, h=oh * 0.75, kind='hearth'))
    pc = np.array([xw - dep - 0.03, 2.25, zc]); pw, ph = 1.0, 0.7
    face(pc + np.array([0, -ph / 2, -pw / 2]), [0, 0, pw], [0, ph, 0], 'painting')
    for (dz, dy, sz, sy) in ((0, ph / 2 + 0.03, pw + 0.12, 0.06), (0, -ph / 2 - 0.03, pw + 0.12, 0.06), (pw / 2 + 0.03, 0, 0.06, ph), (-pw / 2 - 0.03, 0, 0.06, ph)):
        oriented_box(pc + np.array([-0.02, dy, dz]), [0, 0, 1], [0, 1, 0], [1, 0, 0], sz / 2, sy / 2, 0.03, 'desk', skip=((2, 1),))
    for dz in (-0.6, 0.6):
        c = (xw - dep / 2 - 0.05, zc + dz)
        cylinder(c, 0.035, sh + 0.1, sh + 0.13, 6, 'brass'); cylinder(c, 0.012, sh + 0.13, sh + 0.30, 6, 'brass'); candle(*c, sh + 0.30)

FURN = dict(desk=(-1.6, Z0 + 0.45), chair=(-1.5, Z0 + 1.20), arm=(1.85, 1.0), table=(-0.25, 0.15), side=(-2.9, -0.6))
def furniture():
    face([-1.9, 0.008, 1.25], [3.0, 0, 0], [0, 0, -2.4], 'rug', flags=['rug'])
    dx, dz = FURN['desk']
    box([dx, 0.74, dz], [1.4, 0.05, 0.72], 'desk')
    for sx in (-1, 1): box([dx + sx * 0.52, 0.36, dz], [0.34, 0.72, 0.66], 'desk', skip=('ny',))
    box([dx, 0.62, dz + 0.32], [0.70, 0.12, 0.02], 'desk')
    box([dx - 0.25, 0.775, dz + 0.05], [0.42, 0.02, 0.30], 'paper', skip=('ny',)); box([dx + 0.4, 0.80, dz - 0.15], [0.26, 0.07, 0.20], 'leather', skip=('ny',))
    box([dx + 0.42, 0.865, dz - 0.14], [0.22, 0.06, 0.18], 'panel', skip=('ny',))
    cylinder((dx + 0.15, dz - 0.18), 0.03, 0.765, 0.83, 6, 'ceramic'); cylinder((dx - 0.55, dz - 0.2), 0.04, 0.765, 0.79, 6, 'brass'); candle(dx - 0.55, dz - 0.2, 0.79, 0.16, 0.014)
    cx, cz = FURN['chair']
    box([cx, 0.45, cz], [0.46, 0.05, 0.44], 'desk')
    for sx in (-1, 1):
        for sz in (-1, 1): box([cx + sx * 0.2, 0.22, cz + sz * 0.19], [0.04, 0.44, 0.04], 'desk', skip=('ny', 'py'))
        box([cx + sx * 0.2, 0.73, cz + 0.2], [0.04, 0.56, 0.04], 'desk', skip=('ny',))
    box([cx, 0.92, cz + 0.2], [0.44, 0.12, 0.03], 'desk')
    ax, az = FURN['arm']
    box([ax, 0.22, az], [0.82, 0.30, 0.80], 'leather', skip=('ny',)); box([ax, 0.42, az], [0.62, 0.12, 0.66], 'leather', skip=('ny',))
    box([ax + 0.0, 0.62, az + 0.36], [0.82, 0.86, 0.16], 'leather', skip=('ny',))
    for sx in (-1, 1): box([ax + sx * 0.36, 0.44, az], [0.12, 0.30, 0.72], 'leather', skip=('ny',))
    tx, tz = FURN['table']
    box([tx, 0.44, tz], [1.1, 0.04, 0.6], 'desk')
    for sx in (-1, 1):
        for sz in (-1, 1): box([tx + sx * 0.5, 0.21, tz + sz * 0.25], [0.05, 0.42, 0.05], 'desk', skip=('ny', 'py'))
    box([tx - 0.2, 0.475, tz + 0.05], [0.36, 0.03, 0.26], 'paper', skip=('ny',)); cylinder((tx + 0.3, tz - 0.1), 0.045, 0.46, 0.55, 8, 'ceramic')
    s = FURN['side']
    cylinder(s, 0.24, 0.62, 0.66, 10, 'desk'); cylinder(s, 0.04, 0.0, 0.62, 6, 'desk', cap_top=False); cylinder(s, 0.12, 0.66, 0.70, 8, 'brass')

# ---------------------------------------------------------------- outside
def plane_wall(axis, off, a0, a1, y0, y1, out, holes, m):
    """Outer wall rectangle on x = off or z = off, spanning a0..a1 on the other axis; holes (a0, y0, a1, y1)."""
    d = np.array([1.0, 0, 0]) if axis == 'z' else np.array([0, 0, 1.0])
    base = (np.array([0, 0, off]) if axis == 'z' else np.array([off, 0, 0])) + np.array([0, y0, 0])
    fl = np.dot(np.cross(d, [0, 1, 0]), out) < 0
    if fl: wall_with_holes(base + d * a1, -d * (a1 - a0), np.array([0, y1 - y0, 0]), [(a1 - h[2], h[1] - y0, a1 - h[0], h[3] - y0) for h in holes], m)
    else: wall_with_holes(base + d * a0, d * (a1 - a0), np.array([0, y1 - y0, 0]), [(h[0] - a0, h[1] - y0, h[2] - a0, h[3] - y0) for h in holes], m)

def exterior():
    P = 0.06; door = (DOOR[0] - 0.12, -5, DOOR[1] + 0.12, DOOR[2] + 0.12)
    win = lambda W, a=0.0: (W[0] - W[1] / 2, SILL + a, W[0] + W[1] / 2, TOP - a)
    F, BK, L, R_ = [0, 0, -1.0], [0, 0, 1.0], [-1.0, 0, 0], [1.0, 0, 0]
    with ctx(cl='xf'):
        plane_wall('z', -ZO - P, -XO - P, DOOR[0] - 0.12, FOOT, STONE_Y, F, [], 'xstone'); plane_wall('z', -ZO - P, DOOR[1] + 0.12, XO + P, FOOT, STONE_Y, F, [], 'xstone')
        plane_wall('z', -ZO, -XO, XO, STONE_Y, EAVE_Y - 0.1, F, [win(W1), win(W2), (DOOR[0], -5, DOOR[1], DOOR[2])], 'xtimber')
        for (a, b) in ((-XO - P, DOOR[0] - 0.12), (DOOR[1] + 0.12, XO + P)): quad_out([a, STONE_Y, -ZO - P], [b - a, 0, 0], [0, 0, P], [0, 1, 0], 'xcap')
        for xx, inner in ((DOOR[0] - 0.06, 'px'), (DOOR[1] + 0.06, 'nx')): box([xx, DOOR[2] / 2, -ZO - 0.05], [0.12, DOOR[2], 0.10], 'xtrim', skip=('ny', 'pz', inner))
        box([(DOOR[0] + DOOR[1]) / 2, DOOR[2] + 0.07, -ZO - 0.05], [DOOR[1] - DOOR[0] + 0.30, 0.14, 0.12], 'xtrim', skip=('pz', 'ny'))
        for W in (W1, W2):
            c, w = W; tz = -ZO - 0.03
            for sx in (-1, 1): box([c + sx * (w / 2 + 0.045), (SILL + TOP) / 2, tz], [0.09, TOP - SILL, 0.06], 'xtrim', skip=('pz', 'ny'))
            box([c, TOP + 0.05, tz], [w + 0.24, 0.10, 0.08], 'xtrim', skip=('pz',)); box([c, SILL - 0.035, -ZO - 0.07], [w + 0.26, 0.07, 0.16], 'xcap', skip=('pz',))
        for (sx) in (-1, 1): box([W1[0] + sx * (W1[1] / 2 + 0.35), (SILL + TOP) / 2, -ZO - 0.045], [0.5, TOP - SILL - 0.04, 0.04], 'xshutter', skip=('pz',))
        # woodpile and rain barrel against the lake-side wall
        box2([-3.86, FOOT, -ZO - 0.50], [-2.80, 0.52, -ZO - P], 'firewood', skip=('pz', 'ny'), mats=dict(px='bark', nx='bark', py='bark'))
        for xx in (-3.90, -2.76): box([xx, -0.25, -ZO - 0.28], [0.07, 1.9, 0.07], 'xpost', skip=('ny',))
        cylinder((-0.14, -ZO - 0.40), 0.27, FOOT + 0.3, 0.28, 10, 'barrel', cap_top=True)
    with ctx(cl='xl'):       # gable with the side window (local -x)
        plane_wall('x', -XO - P, -ZO - P, ZO + P, FOOT, STONE_Y, L, [], 'xstone')
        plane_wall('x', -XO, -ZO, ZO, STONE_Y, EAVE_Y, L, [win(W3, 0.1)], 'xtimber')
        quad_out([-XO, STONE_Y, -ZO - P], [0, 0, 2 * ZO + 2 * P], [-P, 0, 0], [0, 1, 0], 'xcap')
        quad_out([-XO, EAVE_Y, -ZO], [0, 0, 2 * ZO], [0, RIDGE_Y - EAVE_Y, 0], L, 'xtimber', poly=[(0, 0), (1, 0), (0.5, 1)])
        c, w = W3; tx = -XO - 0.03
        for sz in (-1, 1): box([tx, (SILL + TOP) / 2, c + sz * (w / 2 + 0.045)], [0.06, TOP - SILL - 0.2, 0.09], 'xtrim', skip=('px', 'ny'))
        box([tx, TOP - 0.05, c], [0.08, 0.10, w + 0.24], 'xtrim', skip=('px',)); box([-XO - 0.07, SILL + 0.065, c], [0.16, 0.07, w + 0.26], 'xcap', skip=('px',))
        for sz in (-1, 1): box([-XO - 0.045, (SILL + TOP) / 2, c + sz * (w / 2 + 0.33)], [0.04, TOP - SILL - 0.24, 0.46], 'xshutter', skip=('px',))
    with ctx(cl='xr'):       # gable with the chimney (local +x, towards the jetty)
        plane_wall('x', XO + P, -ZO - P, ZO + P, FOOT, STONE_Y, R_, [], 'xstone')
        plane_wall('x', XO, -ZO, ZO, STONE_Y, EAVE_Y, R_, [], 'xtimber')
        quad_out([XO, STONE_Y, -ZO - P], [0, 0, 2 * ZO + 2 * P], [P, 0, 0], [0, 1, 0], 'xcap')
        quad_out([XO, EAVE_Y, -ZO], [0, 0, 2 * ZO], [0, RIDGE_Y - EAVE_Y, 0], R_, 'xtimber', poly=[(0, 0), (1, 0), (0.5, 1)])
        zc = 0.3; x1 = XO + 0.62; a, b = 0.78, 0.44; y1, y2, y3 = 2.6, 3.15, 6.95
        quad_out([x1, FOOT, zc - a], [0, 0, 2 * a], [0, y1 - FOOT, 0], R_, 'xstone')
        quad_out([x1, y1, zc - a], [0, 0, 2 * a], [0, y2 - y1, 0], R_, 'xstone', poly=[(0, 0), (1, 0), ((a + b) / (2 * a), 1), ((a - b) / (2 * a), 1)])
        quad_out([x1, y2, zc - b], [0, 0, 2 * b], [0, y3 - y2, 0], R_, 'xstone')
        for sg in (-1, 1):
            o = [0, 0, float(sg)]
            quad_out([XO, FOOT, zc + sg * a], [x1 - XO, 0, 0], [0, y1 - FOOT, 0], o, 'xstone')
            quad_out([XO, y1, zc + sg * a], [x1 - XO, 0, 0], [0, y2 - y1, -sg * (a - b)], [0, 0.3, sg], 'xstone')
            quad_out([XO, y2, zc + sg * b], [x1 - XO, 0, 0], [0, y3 - y2, 0], o, 'xstone')
        quad_out([XO, 5.0, zc - b], [0, 0, 2 * b], [0, y3 - 5.0, 0], L, 'xstone')
        box([(XO + x1) / 2, y3 + 0.06, zc], [x1 - XO + 0.14, 0.12, 2 * b + 0.14], 'xcap')
        for dz in (-0.2, 0.2): cylinder(((XO + x1) / 2, zc + dz), 0.11, y3 + 0.12, y3 + 0.42, 8, 'xcap', r1=0.09)
    with ctx(cl='xb', dens=0.75):
        plane_wall('z', ZO + P, -XO - P, XO + P, FOOT, STONE_Y, BK, [], 'xstone'); plane_wall('z', ZO, -XO, XO, STONE_Y, EAVE_Y - 0.1, BK, [], 'xtimber')
        quad_out([-XO - P, STONE_Y, ZO], [2 * XO + 2 * P, 0, 0], [0, 0, P], [0, 1, 0], 'xcap')
    with ctx(cl='xf'):       # corner posts
        for (sx, sz) in ((-1, -1), (1, -1)): box2(*sorted_box([sx * (XO - 0.10), STONE_Y, sz * (ZO - 0.10)], [sx * (XO + 0.05), EAVE_Y, sz * (ZO + 0.05)]), 'xpost', skip=('ny', 'py', 'pz', 'px' if sx < 0 else 'nx'))
    with ctx(cl='xb'):
        for (sx, sz) in ((-1, 1), (1, 1)): box2(*sorted_box([sx * (XO - 0.10), STONE_Y, sz * (ZO - 0.10)], [sx * (XO + 0.05), EAVE_Y, sz * (ZO + 0.05)]), 'xpost', skip=('ny', 'py', 'nz', 'px' if sx < 0 else 'nx'))
    roof(); porch()

def sorted_box(a, b): a = np.array(a, float); b = np.array(b, float); return np.minimum(a, b), np.maximum(a, b)

def roof():
    k = (RIDGE_Y - EAVE_Y) / ZO; ze = ZO + 0.55; ye = EAVE_Y - 0.55 * k; xe = XO + 0.45; th = 0.17
    for sg in (-1, 1):
        n = [0, 1, sg * k]; cl = 'xroof_f' if sg < 0 else 'xroof_b'
        with ctx(cl=cl, dens=1.0 if sg < 0 else 0.7):
            quad_out([-xe, ye + th, sg * ze], [2 * xe, 0, 0], [0, RIDGE_Y - ye, -sg * ze], n, 'shakes')
            quad_out([-xe, ye, sg * ze], [2 * xe, 0, 0], [0, th, 0], [0, 0, sg], 'xtrim')                                       # eave edge
            quad_out([-xe, ye, sg * ze], [2 * xe, 0, 0], [0, EAVE_Y - ye, sg * (ZO - ze)], [0, -1, -sg * k], 'soffit')          # eave underside
            for sx in (-1, 1):
                quad_out([sx * xe, ye, sg * ze], [0, RIDGE_Y - ye, -sg * ze], [0, th, 0], [sx, 0, 0], 'xtrim')                  # verge boards
                quad_out([sx * XO, ye, sg * ze], [sx * (xe - XO), 0, 0], [0, RIDGE_Y - ye, -sg * ze], [0, -1, -sg * k], 'soffit')
    with ctx(cl='xroof_f'): oriented_box([0, RIDGE_Y + th - 0.045, 0], [1, 0, 0], [0, 1, 0], [0, 0, 1], xe, 0.095, 0.11, 'xtrim', skip=((1, -1),))

def porch():
    D = DECK; zf = D['z0']; F = [0, 0, -1.0]
    with ctx(cl='xp'):
        quad_out([D['x0'], D['y'], D['z1']], [D['x1'] - D['x0'], 0, 0], [0, 0, zf - D['z1']], [0, 1, 0], 'deck')
        # edge boards and skirt down to the ground
        quad_out([D['x0'], D['y'] - 0.15, zf], [D['x1'] - D['x0'], 0, 0], [0, 0.15, 0], F, 'xtrim')
        for xx, o in ((D['x0'], -1), (D['x1'], 1)):
            quad_out([xx, D['y'] - 0.15, zf], [0, 0, D['z1'] - zf], [0, 0.15, 0], [o, 0, 0], 'xtrim')
            quad_out([xx - o * 0.04, FOOT, zf], [0, 0, D['z1'] - zf], [0, D['y'] - 0.15 - FOOT, 0], [o, 0, 0], 'skirt')
        for (a, b) in ((D['x0'], STEP['x0'] + 0.02), (STEP['x1'] - 0.02, D['x1'])): quad_out([a, FOOT, zf + 0.04], [b - a, 0, 0], [0, D['y'] - 0.15 - FOOT, 0], F, 'skirt')
        # posts, beam, rails
        zp = zf + 0.12; yb = 2.20; xs = (D['x0'] + 0.10, STEP['x0'] - 0.07, D['x1'] - 0.10)
        for xx in xs: box([xx, (yb + D['y']) / 2, zp], [0.14, yb - D['y'], 0.14], 'xpost', skip=('ny', 'py'))
        box([(D['x0'] + D['x1']) / 2, yb + 0.08, zp], [D['x1'] - D['x0'] + 0.3, 0.16, 0.14], 'xpost')
        for (yr, h) in ((0.93, 0.07), (0.48, 0.05), (0.14, 0.05)):
            box([(xs[0] + xs[1]) / 2, yr, zp], [xs[1] - xs[0] - 0.14, h, 0.06], 'xpost', skip=('px', 'nx'))
            for xx in (xs[0], xs[2]): box([xx, yr, (zp - ZO) / 2 - 0.06], [0.06, h, (-ZO - zp) - 0.10], 'xpost', skip=('pz', 'nz'))
        for t in (0.25, 0.5, 0.75): box([xs[0] + (xs[1] - xs[0]) * t, 0.52, zp], [0.04, 0.72, 0.03], 'xpost', skip=('ny', 'py'))
        # steps
        for i in range(STEP['n']):
            yt = D['y'] - STEP['rise'] * (i + 1); z1 = zf - STEP['run'] * i + (0.0 if i == 0 else 0.0); z0 = zf - STEP['run'] * (i + 1)
            quad_out([STEP['x0'], yt, z1], [STEP['x1'] - STEP['x0'], 0, 0], [0, 0, z0 - z1], [0, 1, 0], 'step')
            quad_out([STEP['x0'], yt - STEP['rise'] - (0.5 if i == STEP['n'] - 1 else 0.0), z0], [STEP['x1'] - STEP['x0'], 0, 0], [0, STEP['rise'] + (0.5 if i == STEP['n'] - 1 else 0.0), 0], F, 'step')
            for xx, o in ((STEP['x0'], -1), (STEP['x1'], 1)): quad_out([xx, FOOT, z0], [0, 0, z1 - z0], [0, yt - FOOT, 0], [o, 0, 0], 'step')
        quad_out([STEP['x0'], D['y'] - STEP['rise'], zf], [STEP['x1'] - STEP['x0'], 0, 0], [0, STEP['rise'] - 0.15, 0], F, 'step')
        # bench under the window
        box2([0.80, 0.41, -ZO - 0.46], [1.88, 0.46, -ZO - 0.12], 'xtrim')
        for xx in (0.92, 1.76): box2([xx - 0.04, D['y'], -ZO - 0.42], [xx + 0.04, 0.41, -ZO - 0.16], 'xpost', skip=('ny', 'py'))
        # lantern between window and door
        lx, ly, lz = 2.04, 1.80, -ZO - 0.17
        box([lx, ly, lz], [0.10, 0.17, 0.10], 'lamp', skip=('ny', 'py'), flags=['emit'])
        box([lx, ly + 0.105, lz], [0.15, 0.04, 0.15], 'iron'); box([lx, ly - 0.10, lz], [0.13, 0.03, 0.13], 'iron'); box([lx, ly + 0.17, lz + 0.05], [0.025, 0.025, 0.22], 'iron')
        FIRES.append(dict(c=[lx, ly, lz], w=0.95, h=0.95, kind='lamp'))
    # roof of the porch: tucked under the main eave, low enough for the level sun to pass beneath
    with ctx(cl='xroof_p'):
        xa, xb = D['x0'] - 0.22, D['x1'] + 0.40; za, zb = -ZO - 0.02, zf - 0.32; ya, yb2 = 3.02, 2.40; th = 0.09; n = [0, 1, -0.27]
        quad_out([xa, yb2, zb], [xb - xa, 0, 0], [0, ya - yb2, za - zb], n, 'shakes')
        quad_out([xa, yb2 - th, zb], [xb - xa, 0, 0], [0, ya - yb2, za - zb], [0, -1, 0.27], 'soffit')
        quad_out([xa, yb2 - th, zb], [xb - xa, 0, 0], [0, th, 0], F, 'xtrim')
        for xx, o in ((xa, -1), (xb, 1)): quad_out([xx, yb2 - th, zb], [0, ya - yb2, za - zb], [0, th, 0], [o, 0, 0], 'xtrim')

# ---------------------------------------------------------------- jetty (world coordinates)
def jetty():
    j = JETTY; xm, w, y = j['x'], j['w'], j['y']; L = j['z1'] - j['z0']
    with ctx(world=True, zone='out', cl='jetty', flags=('jetty',)):
        quad_out([xm - w / 2, y, j['z0']], [0, 0, L], [w, 0, 0], [0, 1, 0], 'jdeck')
        for sx in (-1, 1):
            xs = xm + sx * (w / 2 + 0.065)
            for (o, u, v, n) in (([xs + sx * 0.065, y - 0.26, j['z0']], [0, 0, L], [0, 0.26, 0], [sx, 0, 0]), ([xs - 0.065, y + 0.0, j['z0']], [0, 0, L], [0.13, 0, 0], [0, 1, 0])):
                with ctx(dens=0.8): quad_out(o, u, v, n, 'jpost')
        for zz in (j['z0'], j['z1']):
            quad_out([xm - w / 2 - 0.13, y - 0.26, zz], [w + 0.26, 0, 0], [0, 0.26, 0], [0, 0, -1 if zz == j['z0'] else 1], 'jpost')
        zz = j['z0'] + 1.0; k = 0
        while zz <= j['z1'] + 0.01:
            for sx in (-1, 1):
                c = [xm + sx * (w / 2 + 0.22), y - 0.75, zz]; top = 0.42 + 0.07 * math.sin(k * 2.3)
                box2([c[0] - 0.10, 0.0, zz - 0.10], [c[0] + 0.10, y + top, zz + 0.10], 'jpost', skip=('ny',)); k += 1
                if float(H(c[0], zz)) < 0:
                    with ctx(dens=0.4): box2([c[0] - 0.10, -1.2, zz - 0.10], [c[0] + 0.10, 0.0, zz + 0.10], 'jpost', skip=('ny', 'py'))
            zz += 3.0
JPOSTS = [(JETTY['x'] + sx * (JETTY['w'] / 2 + 0.22), JETTY['z0'] + 1.0 + 3.0 * i) for i in range(11) for sx in (-1, 1)]

with ctx(zone='in'): study()
with ctx(zone='out'): exterior()
jetty()
if __name__ == '__main__':
    print(len(FACES), 'faces')
