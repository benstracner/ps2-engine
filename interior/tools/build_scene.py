#!/usr/bin/env python3
"""Interior scene: an alpine study/library lit by low afternoon sun.

Every surface is a planar rectangle ("face") that owns a lightmap chart. Charts are cut into tiles of at most
124x124 texels and shelf-packed (2-texel padding) into 128x128 pages. The path tracer (tools/bake.c) computes
HDR irradiance for every texel; tools/compose.py multiplies by albedo, tonemaps and palettizes each page.

Outputs  build/scene.bin   triangles, materials, charts, portals, emitters (for the baker)
         build/scene.json  faces, tiles, materials (for compose + export)"""
import json, math, os, struct
import numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
BUILD = os.path.join(ROOT, 'build'); os.makedirs(BUILD, exist_ok=True)
PAGE = 128; TILE = 124; PAD = 2

# ---------------------------------------------------------------- room dimensions
X0, X1 = -3.5, 3.5          # interior extents (m)
Z0, Z1 = -2.75, 2.75
H = 3.1                     # ceiling height
WALL = 0.45                 # wall thickness (deep reveals)
SUN_DIR = np.array([-0.40, 0.47, -0.787]); SUN_DIR /= np.linalg.norm(SUN_DIR)   # direction TO the sun

# ---------------------------------------------------------------- materials
# albedo: sRGB tint multiplied with the source texture (normalised to its average), density in texels/m
MATS = {}
def mat(name, tex=None, tint=(1, 1, 1), scale=1.0, density=48, emit=(0, 0, 0), reflect=0.0, albedo=None):
    MATS[name] = dict(id=len(MATS), name=name, tex=tex, tint=list(tint), scale=scale, density=density,
                      emit=list(emit), reflect=reflect, albedo=albedo)
mat('floor',    'wood_floor_worn',        (0.62, 0.46, 0.32), 2.2, 56, reflect=1.0)
mat('rug',      '@rug',                   (1, 1, 1), 1.0, 56)
mat('plaster',  'plastered_wall_02',      (0.86, 0.82, 0.74), 2.5, 32)
mat('ceiling',  'plastered_wall_02',      (0.80, 0.76, 0.68), 2.5, 20)
mat('panel',    'walnut_veneer',          (0.40, 0.27, 0.17), 1.2, 36)
mat('beam',     'wood_table_001',         (0.30, 0.20, 0.13), 1.5, 24)
mat('shelf',    'wood_cabinet_worn_long', (0.36, 0.23, 0.14), 1.0, 40)
mat('books',    '@books',                 (1, 1, 1), 1.0, 80)
mat('bookside', '@bookside',              (1, 1, 1), 1.0, 20)
mat('stone',    'old_stone_wall',         (0.62, 0.58, 0.52), 1.6, 56)
mat('soot',     'old_stone_wall',         (0.12, 0.11, 0.10), 1.6, 40)
mat('desk',     'wood_cabinet_worn_long', (0.40, 0.26, 0.16), 1.0, 44)
mat('leather',  'brown_leather',          (0.44, 0.22, 0.12), 1.0, 44)
mat('reveal',   'plastered_wall_02',      (0.88, 0.84, 0.76), 2.5, 56)
mat('frame',    'walnut_veneer',          (0.55, 0.50, 0.44), 1.0, 36)
mat('painting', '@painting',              (1, 1, 1), 1.0, 96)
mat('paper',    None,                     (0.86, 0.82, 0.70), 1.0, 64, albedo=(0.86, 0.82, 0.70))
mat('brass',    None,                     (0.60, 0.45, 0.20), 1.0, 48, albedo=(0.60, 0.45, 0.20))
mat('ceramic',  None,                     (0.30, 0.42, 0.55), 1.0, 48, albedo=(0.30, 0.42, 0.55))
mat('wax',      None,                     (0.90, 0.86, 0.75), 1.0, 48, albedo=(0.90, 0.86, 0.75))
mat('ember',    None,                     (0.20, 0.08, 0.03), 1.0, 48, emit=(12.0, 4.0, 0.9), albedo=(0.2, 0.08, 0.03))
mat('log',      'wood_table_001',         (0.16, 0.11, 0.08), 1.0, 40)
mat('glass',    None,                     (1, 1, 1), 1.0, 0)            # runtime only (not baked, not occluding)

# ---------------------------------------------------------------- faces
FACES = []          # dict(o, u, v (edge vectors: full extent), n, mat, flags)
DENS = [1.0]        # current density multiplier (context for hidden/minor surfaces)
def face(o, u, v, m, flags=(), uvrot=0.0, uvoff=(0.0, 0.0), dens=None):
    """Rectangle o + s*u + t*v (s,t in 0..1); normal = u x v normalised (must point into the visible side)."""
    o = np.asarray(o, float); u = np.asarray(u, float); v = np.asarray(v, float)
    n = np.cross(u, v); ln = np.linalg.norm(n)
    if ln < 1e-9: return
    n = n / ln
    d = DENS[0] if dens is None else dens
    if n[1] < -0.7 and o[1] < 2.0 and m not in ('beam', 'ceiling'): d *= 0.4      # undersides of furniture
    FACES.append(dict(o=o, u=u, v=v, n=n, mat=m, flags=list(flags), uvrot=uvrot, uvoff=list(uvoff), dens=d))

def box(c, size, m, skip=(), mats=None, flags=()):
    """Axis-aligned box: centre c, size (sx, sy, sz). Faces outward. skip: subset of 'px nx py ny pz nz'."""
    c = np.asarray(c, float); hx, hy, hz = np.asarray(size, float) / 2
    x0, x1, y0, y1, z0, z1 = c[0] - hx, c[0] + hx, c[1] - hy, c[1] + hy, c[2] - hz, c[2] + hz
    F = {
        'px': ([x1, y0, z1], [0, 0, z0 - z1], [0, y1 - y0, 0]),
        'nx': ([x0, y0, z0], [0, 0, z1 - z0], [0, y1 - y0, 0]),
        'py': ([x0, y1, z1], [x1 - x0, 0, 0], [0, 0, z0 - z1]),
        'ny': ([x0, y0, z0], [x1 - x0, 0, 0], [0, 0, z1 - z0]),
        'pz': ([x0, y0, z1], [x1 - x0, 0, 0], [0, y1 - y0, 0]),
        'nz': ([x1, y0, z0], [x0 - x1, 0, 0], [0, y1 - y0, 0]),
    }
    for k, (o, u, v) in F.items():
        if k in skip: continue
        face(o, u, v, (mats or {}).get(k, m), flags)

def wall_with_holes(o, u, v, holes, m, flags=()):
    """Rectangle with rectangular holes given in (s0, t0, s1, t1) metres along u/v: split into rectangles."""
    U = np.linalg.norm(u); V = np.linalg.norm(v); uh = u / U; vh = v / V
    xs = sorted(set([0.0, U] + [h[0] for h in holes] + [h[2] for h in holes]))
    ys = sorted(set([0.0, V] + [h[1] for h in holes] + [h[3] for h in holes]))
    # merge cells row by row into maximal horizontal strips
    for j in range(len(ys) - 1):
        y0, y1 = ys[j], ys[j + 1]
        run = None
        for i in range(len(xs) - 1):
            x0, x1 = xs[i], xs[i + 1]
            cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
            inside = any(h[0] <= cx <= h[2] and h[1] <= cy <= h[3] for h in holes)
            if not inside:
                run = (run[0], x1) if run else (x0, x1)
            if inside or i == len(xs) - 2:
                if run:
                    e = 0.004       # tiny overlap between pieces: hides T-junction cracks
                    face(o + uh * (run[0] - e) + vh * (y0 - e), uh * (run[1] - run[0] + 2 * e), vh * (y1 - y0 + 2 * e), m, flags)
                    run = None

FIRE = []           # fire glow sprite for the runtime
PORTALS = []        # window openings (outer plane): corner, u, v, outward normal
WINDOWS = []        # for runtime: glass panes, mullions, shafts

def window_in_wall(axis, side, centre, width, sill, top, panes=(2, 2)):
    """Cut a window into a wall. axis 'z' = wall at z = Z0/Z1 (u along x); 'x' = wall at x = X0/X1."""
    if axis == 'z':
        zi = Z0 if side < 0 else Z1; zo = zi + side * WALL
        a = np.array([centre - width / 2, sill, zi]); b = np.array([centre + width / 2, sill, zi])
        U = np.array([width, 0, 0]); out = np.array([0, 0, float(side)])
        inner_o = np.array([centre - width / 2, sill, zi])
        depth = np.array([0, 0, side * WALL])
    else:
        xi = X0 if side < 0 else X1
        U = np.array([0, 0, -width]) if side < 0 else np.array([0, 0, width])
        inner_o = np.array([xi, sill, centre + width / 2]) if side < 0 else np.array([xi, sill, centre - width / 2])
        out = np.array([float(side), 0, 0]); depth = np.array([side * WALL, 0, 0])
    Vv = np.array([0, top - sill, 0])
    # reveals (faces point into the opening)
    face(inner_o + Vv, depth, U, 'reveal') if False else None
    # sill (bottom), head (top), jambs
    face(inner_o, U, depth, 'reveal') if np.dot(np.cross(U, depth), [0, 1, 0]) > 0 else face(inner_o + U, -U, depth, 'reveal')
    top_o = inner_o + Vv
    face(top_o + depth, U, -depth, 'reveal') if np.dot(np.cross(U, -depth), [0, -1, 0]) > 0 else face(top_o, U, depth, 'reveal')
    for jo, inward in ((inner_o, U), (inner_o + U, -U)):
        e1 = depth; e2 = Vv
        if np.dot(np.cross(e1, e2), inward) > 0: face(jo, e1, e2, 'reveal')
        else: face(jo + e1, -e1, e2, 'reveal')
    # deep inner sill board (wood), slightly proud
    so = inner_o - out * 0.06 - np.array([0, 0.04, 0]) - (U / np.linalg.norm(U)) * 0.08
    sl = U + (U / np.linalg.norm(U)) * 0.16
    face(so + np.array([0, 0.04, 0]) + (sl if False else 0), sl, depth + out * 0.06 * 0 + out * 0.0 + (-out) * 0.0 + depth * 0 + out * 0.06 * 0 + (depth / np.linalg.norm(depth)) * 0.0 + depth * 0 + (out * 0.0), 'frame') if False else None
    # glass plane sits in the middle of the wall
    glass_o = inner_o + depth * 0.55
    PORTALS.append(dict(o=(inner_o + depth).tolist(), u=U.tolist(), v=Vv.tolist(), n=out.tolist()))
    WINDOWS.append(dict(inner=inner_o.tolist(), u=U.tolist(), v=Vv.tolist(), depth=depth.tolist(), out=out.tolist(),
                        glass=glass_o.tolist(), panes=list(panes)))
    # mullion + transom (occlude light: they cast the window-cross shadow)
    uh = U / np.linalg.norm(U); vh = np.array([0, 1.0, 0]); dh = depth / np.linalg.norm(depth)
    mw = 0.06; md = 0.09
    mid_u = glass_o + U * 0.5; tr_v = glass_o + Vv * 0.62
    for (c, su, sv) in ((mid_u + Vv * 0.5, mw, np.linalg.norm(Vv)), (tr_v + U * 0.5, np.linalg.norm(U), mw)):
        oriented_box(c, uh, vh, dh, su / 2, sv / 2, md / 2, 'frame')
    # outer frame around the glass
    fw = 0.07
    for (c, su, sv) in ((glass_o + uh * fw / 2 + Vv * 0.5, fw, np.linalg.norm(Vv)), (glass_o + U - uh * fw / 2 + Vv * 0.5, fw, np.linalg.norm(Vv)),
                        (glass_o + U * 0.5 + vh * fw / 2, np.linalg.norm(U), fw), (glass_o + U * 0.5 + Vv - vh * fw / 2, np.linalg.norm(U), fw)):
        oriented_box(c, uh, vh, dh, su / 2, sv / 2, md / 2, 'frame')
    return inner_o, U, Vv

def oriented_box(c, a0, a1, a2, h0, h1, h2, m, skip=()):
    c = np.asarray(c, float); ax = [np.asarray(a0, float), np.asarray(a1, float), np.asarray(a2, float)]; hs = [h0, h1, h2]
    for i in range(3):
        for sg in (1, -1):
            if (i, sg) in skip: continue
            j, k = (i + 1) % 3, (i + 2) % 3
            f = c + ax[i] * hs[i] * sg
            o = f - ax[j] * hs[j] - ax[k] * hs[k]; u = ax[j] * 2 * hs[j]; v = ax[k] * 2 * hs[k]
            if np.dot(np.cross(u, v), ax[i] * sg) < 0: o, u = o + u, -u
            face(o, u, v, m)

def cylinder(c, r, y0, y1, n, m, cap_top=True):
    for i in range(n):
        a0 = 2 * math.pi * i / n; a1 = 2 * math.pi * (i + 1) / n
        p0 = np.array([c[0] + r * math.cos(a0), y0, c[1] + r * math.sin(a0)])
        p1 = np.array([c[0] + r * math.cos(a1), y0, c[1] + r * math.sin(a1)])
        u = p1 - p0; v = np.array([0, y1 - y0, 0])
        if np.dot(np.cross(u, v), [math.cos((a0 + a1) / 2), 0, math.sin((a0 + a1) / 2)]) < 0: p0, u = p1, -u
        face(p0, u, v, m)
    if cap_top:   # square-ish cap (charted as a rect, n-gon geometry approximated by the inscribed square)
        s = r * math.sqrt(2)
        face([c[0] - s / 2, y1, c[1] + s / 2], [s, 0, 0], [0, 0, -s], m)

# ---------------------------------------------------------------- build the room
def build():
    wl = WALL
    # floor (reflective) and ceiling
    face([X0 - 0.03, 0, Z1 + 0.03], [X1 - X0 + 0.06, 0, 0], [0, 0, Z0 - Z1 - 0.06], 'floor', flags=['floor'])
    face([X0 - 0.03, H, Z0 - 0.03], [X1 - X0 + 0.06, 0, 0], [0, 0, Z1 - Z0 + 0.06], 'ceiling')
    # south wall (z = Z0) with two tall windows; faces +z
    w1 = (-1.6, 1.15); w2 = (1.35, 1.15); sill, top = 0.82, 2.62
    holes = [(w1[0] - w1[1] / 2 - X0, sill, w1[0] + w1[1] / 2 - X0, top), (w2[0] - w2[1] / 2 - X0, sill, w2[0] + w2[1] / 2 - X0, top)]
    wainscot = 1.0
    # walls above the wainscot are plaster; the wainscot band is panelled (holes cut where windows dip into it)
    def wall(o, u, v, holes_m):
        # extend 3 cm behind the neighbouring walls, floor and ceiling so the room shell has no cracks
        o = np.asarray(o, float); u = np.asarray(u, float); v = np.asarray(v, float)
        uh = u / np.linalg.norm(u); vh = v / np.linalg.norm(v); x = 0.03
        wall_with_holes(o - uh * x - vh * x, u + uh * 2 * x, v + vh * 2 * x,
                        [(h[0] + x, h[1] + x, h[2] + x, h[3] + x) for h in holes_m], 'plaster')
    wall([X0, 0, Z0], [X1 - X0, 0, 0], [0, H, 0], holes)
    window_in_wall('z', -1, w1[0], w1[1], sill, top)
    window_in_wall('z', -1, w2[0], w2[1], sill, top)
    # north wall (z = Z1), faces -z
    wall([X1, 0, Z1], [X0 - X1, 0, 0], [0, H, 0], [])
    # west wall (x = X0) with one window, faces +x
    w3 = (0.6, 1.0)
    wall([X0, 0, Z1], [0, 0, Z0 - Z1], [0, H, 0], [(Z1 - (w3[0] + w3[1] / 2), sill + 0.1, Z1 - (w3[0] - w3[1] / 2), top - 0.1)])
    window_in_wall('x', -1, w3[0], w3[1], sill + 0.1, top - 0.1)
    # east wall (x = X1), faces -x
    wall([X1, 0, Z0], [0, 0, Z1 - Z0], [0, H, 0], [])
    # wainscot panelling: a 2 cm proud band with a top rail on every wall segment not covered by windows/fireplace
    def wainscot_run(p0, p1, normal):
        p0 = np.asarray(p0, float); p1 = np.asarray(p1, float); nrm = np.asarray(normal, float)
        d = p1 - p0
        base = p0 + nrm * 0.02
        u = d; v = np.array([0, wainscot, 0])
        if np.dot(np.cross(u, v), nrm) < 0: base, u = base + u, -u
        face(base, u, v, 'panel')
        DENS[0] = 0.5
        oriented_box((p0 + p1) / 2 + nrm * 0.035 + np.array([0, wainscot + 0.02, 0]), d / np.linalg.norm(d), [0, 1, 0], nrm,
                     np.linalg.norm(d) / 2, 0.035, 0.035, 'shelf', skip=((2, -1),))
        oriented_box((p0 + p1) / 2 + nrm * 0.03 + np.array([0, 0.06, 0]), d / np.linalg.norm(d), [0, 1, 0], nrm,
                     np.linalg.norm(d) / 2, 0.06, 0.03, 'shelf', skip=((2, -1),))
        DENS[0] = 1.0
    # south wall runs between windows (wainscot stays below the sill)
    wainscot_run([X0, 0, Z0], [X1, 0, Z0], [0, 0, 1])
    wainscot_run([X0, 0, Z1], [X0, 0, Z0], [1, 0, 0])
    wainscot_run([X1, 0, Z0], [X1, 0, -0.75], [-1, 0, 0]); wainscot_run([X1, 0, 1.35], [X1, 0, Z1], [-1, 0, 0])
    # ceiling beams across the room (along z)
    for bx in (-2.3, 0.0, 2.3):
        box([bx, H - 0.16, 0], [0.26, 0.32, Z1 - Z0], 'beam', skip=('py', 'pz', 'nz'))
    box([0, H - 0.1, Z0 + 0.12], [X1 - X0, 0.2, 0.24], 'beam', skip=('py', 'nz', 'px', 'nx'))   # wall plate
    box([0, H - 0.1, Z1 - 0.12], [X1 - X0, 0.2, 0.24], 'beam', skip=('py', 'pz', 'px', 'nx'))
    build_bookshelf()
    build_fireplace()
    build_furniture()

def build_bookshelf():
    x0, x1 = -3.3, 1.3; d = 0.42; zb = Z1 - d; htop = 2.45
    shelves = [0.10, 0.52, 0.92, 1.30, 1.66, 2.02, htop - 0.05]
    DENS[0] = 0.3
    box([(x0 + x1) / 2, htop / 2, Z1 - 0.02], [x1 - x0, htop, 0.04], 'shelf', skip=('pz',))          # back (mostly hidden)
    DENS[0] = 1.0
    for xs in np.linspace(x0, x1, 4):                                                                 # uprights
        box([xs, htop / 2, Z1 - d / 2], [0.05, htop, d], 'shelf', skip=('pz',))
    for y in shelves:
        box([(x0 + x1) / 2, y, Z1 - d / 2], [x1 - x0, 0.04, d], 'shelf', skip=('pz',))
    box([(x0 + x1) / 2, htop + 0.06, Z1 - d / 2 + 0.02], [x1 - x0 + 0.12, 0.08, d + 0.06], 'shelf', skip=('pz',))   # cornice
    rng = np.random.default_rng(5)
    bays = np.linspace(x0, x1, 4)
    for b in range(3):
        bx0, bx1 = bays[b] + 0.03, bays[b + 1] - 0.03
        for si in range(len(shelves) - 1):
            ybase = shelves[si] + 0.02; space = shelves[si + 1] - shelves[si] - 0.06
            x = bx0
            while x < bx1 - 0.05:
                # a run of books: one box whose front face carries the spines texture
                run = min(bx1 - x, rng.uniform(0.25, 0.6))
                hgt = min(space, rng.uniform(0.20, 0.30))
                dep = rng.uniform(0.18, 0.26)
                zf = zb + 0.03 + (0.26 - dep) * 0.3
                c = [x + run / 2, ybase + hgt / 2, zf + dep / 2]
                box(c, [run, hgt, dep], 'books', mats={'py': 'bookside', 'px': 'bookside', 'nx': 'bookside'}, skip=('pz', 'ny'))
                FACES[-1]['uvoff'] = [rng.random(), 0]          # the 'nz' face (front) is added last
                x += run + rng.uniform(0.0, 0.12)
                if rng.random() < 0.25 and x < bx1 - 0.12:      # a leaning book or a gap
                    x += rng.uniform(0.04, 0.12)

def build_fireplace():
    xw = X1; zc = 0.3; wbreast = 1.7; dep = 0.36
    # chimney breast (plaster) to the ceiling
    box([xw - dep / 2, 1.62 + (H - 1.62) / 2, zc], [dep, H - 1.62, wbreast], 'plaster', skip=('px', 'py'))
    # stone surround with an opening
    sw, sh = 1.7, 1.45; ow, oh = 0.95, 0.85
    face_x = xw - dep
    # front face with the opening: (u along -z? face points -x) build as wall_with_holes
    wall_with_holes(np.array([face_x, 0, zc - sw / 2]), np.array([0, 0, sw]), np.array([0, sh, 0]),
                    [((sw - ow) / 2, -0.01, (sw + ow) / 2, oh)], 'stone')                            # faces -x (into the room)
    for zz, nz in ((zc - sw / 2, -1), (zc + sw / 2, 1)):           # sides of the surround
        o = np.array([face_x, 0, zz]); u = np.array([dep, 0, 0]); v = np.array([0, sh, 0])
        if np.dot(np.cross(u, v), [0, 0, nz]) < 0: o, u = o + u, -u
        face(o, u, v, 'stone')
    # firebox interior (sooty): back, sides, top
    fx = face_x
    face([xw - 0.02, 0, zc - ow / 2], [0, 0, ow], [0, oh, 0], 'soot')                                   # back (faces -x)
    for zz, sg in ((zc - ow / 2, 1), (zc + ow / 2, -1)):
        o = np.array([fx, 0, zz]); u = np.array([dep - 0.02, 0, 0]); v = np.array([0, oh, 0])
        if np.dot(np.cross(u, v), [0, 0, sg]) < 0: o, u = o + u, -u
        face(o, u, v, 'soot')
    face([fx, oh, zc - ow / 2], [dep - 0.02, 0, 0], [0, 0, ow], 'soot')                                # top (faces -y)
    face([fx, 0.005, zc + ow / 2], [dep, 0, 0], [0, 0, -ow], 'soot')                                    # hearth floor
    # hearth slab and mantel shelf
    box([xw - dep / 2 - 0.12, 0.04, zc], [dep + 0.24, 0.08, sw + 0.2], 'stone', skip=('px', 'ny'))
    box([xw - dep / 2 - 0.06, sh + 0.05, zc], [dep + 0.14, 0.1, sw + 0.16], 'desk', skip=('px',))
    # logs and embers (emissive)
    for dz in (-0.22, 0.22):                                                                         # andirons
        box([xw - 0.24, 0.07, zc + dz], [0.30, 0.04, 0.04], 'brass', skip=('ny',))
    box([xw - 0.17, 0.15, zc], [0.11, 0.11, 0.66], 'log', skip=('ny',))
    box([xw - 0.31, 0.15, zc + 0.02], [0.10, 0.10, 0.60], 'log', skip=('ny',))
    box([xw - 0.24, 0.27, zc - 0.04], [0.09, 0.09, 0.52], 'log', skip=('ny',))
    box([xw - 0.24, 0.12, zc], [0.06, 0.06, 0.56], 'ember', skip=('ny',), flags=['emit'])              # ember bed
    box([xw - 0.24, 0.215, zc - 0.04], [0.05, 0.03, 0.46], 'ember', skip=('ny',), flags=['emit'])
    FIRE.append(dict(c=[xw - 0.30, 0.35, zc], w=ow * 0.9, h=oh * 0.75))
    # painting above the mantel
    pc = np.array([xw - dep - 0.03, 2.25, zc]); pw, ph = 1.0, 0.7
    face(pc + np.array([0, -ph / 2, -pw / 2]), [0, 0, pw], [0, ph, 0], 'painting')                    # faces -x
    for (dz, dy, sz, sy) in ((0, ph / 2 + 0.03, pw + 0.12, 0.06), (0, -ph / 2 - 0.03, pw + 0.12, 0.06),
                             (pw / 2 + 0.03, 0, 0.06, ph), (-pw / 2 - 0.03, 0, 0.06, ph)):
        oriented_box(pc + np.array([-0.02, dy, dz]), [0, 0, 1], [0, 1, 0], [1, 0, 0], sz / 2, sy / 2, 0.03, 'desk', skip=((2, 1),))
    # candlesticks on the mantel
    for dz in (-0.6, 0.6):
        cylinder((xw - dep / 2 - 0.05, zc + dz), 0.035, sh + 0.1, sh + 0.13, 6, 'brass')
        cylinder((xw - dep / 2 - 0.05, zc + dz), 0.012, sh + 0.13, sh + 0.30, 6, 'brass')
        cylinder((xw - dep / 2 - 0.05, zc + dz), 0.011, sh + 0.30, sh + 0.42, 6, 'wax')

def build_furniture():
    # rug
    face([-1.5, 0.008, 1.3], [3.0, 0, 0], [0, 0, -2.4], 'rug', flags=['rug'])
    # writing desk under the left south window
    dx, dz = -1.6, Z0 + 0.45
    box([dx, 0.74, dz], [1.4, 0.05, 0.72], 'desk')
    for sx in (-1, 1):
        box([dx + sx * 0.52, 0.36, dz], [0.34, 0.72, 0.66], 'desk', skip=('ny',))        # pedestals
    box([dx, 0.62, dz + 0.32], [0.70, 0.12, 0.02], 'desk')                              # drawer front
    # desk items: open book, stacked books, ink pot, candle
    box([dx - 0.25, 0.775, dz + 0.05], [0.42, 0.02, 0.30], 'paper')
    box([dx + 0.4, 0.80, dz - 0.15], [0.26, 0.07, 0.20], 'leather')
    box([dx + 0.42, 0.865, dz - 0.14], [0.22, 0.06, 0.18], 'panel')
    cylinder((dx + 0.15, dz - 0.18), 0.03, 0.765, 0.83, 6, 'ceramic')
    cylinder((dx - 0.55, dz - 0.2), 0.04, 0.765, 0.79, 6, 'brass')
    cylinder((dx - 0.55, dz - 0.2), 0.014, 0.79, 0.95, 6, 'wax')
    # chair at the desk
    cx, cz = dx + 0.1, dz + 0.75
    box([cx, 0.45, cz], [0.46, 0.05, 0.44], 'desk')
    for sx in (-1, 1):
        for sz in (-1, 1):
            box([cx + sx * 0.2, 0.22, cz + sz * 0.19], [0.04, 0.44, 0.04], 'desk', skip=('ny', 'py'))
        box([cx + sx * 0.2, 0.73, cz + 0.2], [0.04, 0.56, 0.04], 'desk', skip=('ny',))
    box([cx, 0.92, cz + 0.2], [0.44, 0.12, 0.03], 'desk')
    # armchair by the fire
    ax, az = 2.1, 1.15
    box([ax, 0.22, az], [0.82, 0.30, 0.80], 'leather', skip=('ny',))
    box([ax, 0.42, az], [0.62, 0.12, 0.66], 'leather', skip=('ny',))
    box([ax + 0.06, 0.62, az + 0.36], [0.82, 0.86, 0.16], 'leather', skip=('ny',))
    for sx in (-1, 1):
        box([ax + sx * 0.36, 0.44, az + 0.0], [0.12, 0.30, 0.72], 'leather', skip=('ny',))
    # low table on the rug
    tx, tz = 0.3, 0.2
    box([tx, 0.44, tz], [1.1, 0.04, 0.6], 'desk')
    for sx in (-1, 1):
        for sz in (-1, 1):
            box([tx + sx * 0.5, 0.21, tz + sz * 0.25], [0.05, 0.42, 0.05], 'desk', skip=('ny', 'py'))
    box([tx - 0.2, 0.475, tz + 0.05], [0.36, 0.03, 0.26], 'paper')                      # open book
    cylinder((tx + 0.3, tz - 0.1), 0.045, 0.46, 0.55, 8, 'ceramic')                      # cup
    # side table + globe stand near the west window
    cylinder((-2.9, -0.6), 0.24, 0.62, 0.66, 10, 'desk')
    cylinder((-2.9, -0.6), 0.04, 0.0, 0.62, 6, 'desk', cap_top=False)
    cylinder((-2.9, -0.6), 0.12, 0.66, 0.70, 8, 'brass')

build()

# ---------------------------------------------------------------- charts: tile faces and pack into pages
class Packer:
    def __init__(self): self.pages = []; self.cur = None
    def new_page(self): self.pages.append([]); self.x = 0; self.y = 0; self.rowh = 0
    def place(self, w, h):
        W = w + 2 * PAD; Hh = h + 2 * PAD
        if not self.pages: self.new_page()
        if self.x + W > PAGE: self.x = 0; self.y += self.rowh; self.rowh = 0
        if self.y + Hh > PAGE: self.new_page()
        r = (len(self.pages) - 1, self.x + PAD, self.y + PAD)
        self.x += W; self.rowh = max(self.rowh, Hh)
        return r

tiles = []
for fi, f in enumerate(FACES):
    m = MATS[f['mat']]
    if m['density'] == 0: continue
    L_u = np.linalg.norm(f['u']); L_v = np.linalg.norm(f['v'])
    dd = m['density'] * f['dens']
    nu = max(2, int(math.ceil(L_u * dd))); nv = max(2, int(math.ceil(L_v * dd)))
    tu = int(math.ceil(nu / TILE)); tv = int(math.ceil(nv / TILE))
    for a in range(tu):
        for b in range(tv):
            s0, s1 = a * nu // tu, (a + 1) * nu // tu
            t0, t1 = b * nv // tv, (b + 1) * nv // tv
            tiles.append(dict(face=fi, s0=s0, s1=s1, t0=t0, t1=t1, nu=nu, nv=nv))
order = sorted(range(len(tiles)), key=lambda i: (-(tiles[i]['t1'] - tiles[i]['t0']), -(tiles[i]['s1'] - tiles[i]['s0'])))
pk = Packer()
for i in order:
    t = tiles[i]
    t['page'], t['px'], t['py'] = pk.place(t['s1'] - t['s0'], t['t1'] - t['t0'])
npages = len(pk.pages)

# ---------------------------------------------------------------- baker input
# per tile, texel (i, j) (page coords px+i, py+j) sits at face param s = (s0 + i + 0.5)/nu, t = (t0 + j + 0.5)/nv;
# padding texels extend i,j into -PAD..w+PAD-1 and the baker clamps s,t to the face (seam-free filtering).
tris = []
for fi, f in enumerate(FACES):
    if f['mat'] == 'glass': continue
    o, u, v = f['o'], f['u'], f['v']
    p = [o, o + u, o + u + v, o + v]
    tris.append((p[0], p[1], p[2], fi)); tris.append((p[0], p[2], p[3], fi))

def tex_avg(m):
    if m['albedo'] is not None: return np.array(m['albedo'])
    return np.array(m['tint'])       # tints are the target average albedo (compose normalises textures)

blob = bytearray()
blob += struct.pack('<4sIIIIII', b'SCN1', len(tris), len(FACES), len(tiles), len(PORTALS), len(MATS), npages)
blob += struct.pack('<3f', *SUN_DIR)
for m in MATS.values():
    a = tex_avg(m)
    blob += struct.pack('<3f3f', float(a[0]), float(a[1]), float(a[2]), *[float(e) for e in m['emit']])
for f in FACES:
    blob += struct.pack('<3f3f3f3fI', *f['o'], *f['u'], *f['v'], *f['n'], MATS[f['mat']]['id'])
for (a, b, c, fi) in tris:
    blob += struct.pack('<3f3f3fI', *a, *b, *c, fi)
for t in tiles:
    blob += struct.pack('<9I', t['face'], t['s0'], t['s1'], t['t0'], t['t1'], t['nu'], t['nv'], t['page'], t['px'] | (t['py'] << 16))
for p in PORTALS:
    blob += struct.pack('<3f3f3f3f', *p['o'], *p['u'], *p['v'], *p['n'])
open(os.path.join(BUILD, 'scene.bin'), 'wb').write(blob)

meta = dict(faces=[dict(o=f['o'].tolist(), u=f['u'].tolist(), v=f['v'].tolist(), n=f['n'].tolist(), mat=f['mat'],
                        flags=f['flags'], uvoff=f['uvoff']) for f in FACES],
            tiles=tiles, mats=MATS, npages=npages, windows=WINDOWS, portals=PORTALS, sun=SUN_DIR.tolist(), fire=FIRE,
            room=dict(x0=X0, x1=X1, z0=Z0, z1=Z1, h=H, wall=WALL))
json.dump(meta, open(os.path.join(BUILD, 'scene.json'), 'w'))
texels = sum((t['s1'] - t['s0'] + 2 * PAD) * (t['t1'] - t['t0'] + 2 * PAD) for t in tiles)
print('faces %d  tris %d  tiles %d  pages %d  texels %d (%.0f%% fill)  portals %d' %
      (len(FACES), len(tris), len(tiles), npages, texels, 100.0 * texels / (npages * PAGE * PAGE), len(PORTALS)))
