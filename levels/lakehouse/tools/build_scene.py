#!/usr/bin/env python3
"""Puts the level together: outdoor mesh + cabin faces, removes what can never be seen from where the player can go,
packs the lightmap charts by location and writes the path tracer's input (build/bake_in.bin, build/scene.pkl)."""
import math, os, pickle, struct, sys
import numpy as np
from scipy.spatial import cKDTree
import outdoor, cabin, rawdump
from outdoor import PAL, ZA, TEX
from common import *

TILE, PAD = 124, 2
m = outdoor.build(); za_tiles = m['za_tiles']
FACES, MATS = cabin.FACES, cabin.MATS
BOUNDS = (-90.0, -190.0, 90.0, -65.4)

# ---------------------------------------------------------------- faces -> polygons
from facepoly import face_poly
def poly_area(p): p = np.array(p); x, y = p[:, 0], p[:, 1]; return 0.5 * abs(np.dot(x, np.roll(y, -1)) - np.dot(y, np.roll(x, -1)))

# ---------------------------------------------------------------- what can be seen from the walkable area (main view and lake mirror)
def walk_points():
    pts = []
    for x in np.arange(-88, 89, 16.0):
        for z in np.arange(-188, -88, 14.0): pts.append((x + 3, float(H(x + 3, z)), z))
    for x in np.arange(-84, 85, 12.0): pts.append((x, max(float(H(x, -90.5)), 0), -90.5))
    for z in (-94, -86, -78, -70, -66.5): pts.append((JETTY['x'], JETTY['y'], float(z)))
    pts += [(x, float(H(x, z)), z) for (x, z) in ((-5, -107), (-4, -101), (10, -102), (11, -108), (9, -114), (2, -115), (-3, -113), (-8, -104), (5, -99), (-1.2, -108.3))]
    pts += [(1.2, FLOOR_Y, -103.6), (3.0, FLOOR_Y, -106.0), (6.5, FLOOR_Y, -109.0), (-3.0, 1.2, -101.0), (12.0, 1.4, -103.0), (4.0, 2.1, -114.0)]
    return pts
def visibility():
    cls = m['CL'][m['T'][:, 0]]; base = np.load(os.path.join(B, 'base_tex.npz'))['T']
    tx = m['TX'][m['T'][:, 0]]; fl = m['FL'][m['T'][:, 0]]
    mats, key, TM = [], {}, np.zeros(len(cls), int)
    for i in range(len(cls)):
        k = (int(max(tx[i], 0)), int(fl[i]), cls[i])
        if k not in key:
            F = [n for n, b in (('blend', F_BLEND), ('cutout', F_CUTOUT), ('twosided', F_TWOSIDED), ('add', F_ADD), ('mul', F_MUL), ('water', F_WATER)) if k[1] & b]
            key[k] = len(mats); lod = {'tree_near': (0, 95.0)}.get(k[2], (0, 0))
            mats.append(dict(tex=k[0], flags=F, zone='out', passes=['main'] + ([] if k[1] & (F_NOREFLECT | F_WATER) or k[2] in ('tree_near', 'rock_near') else ['lake_mirror']), order=0, min_dist=lod[0], max_dist=lod[1], cls=k[2]))
        TM[i] = key[k]
    # the cabin hides things too
    P, T = [m['P']], [m['T']]; nv = len(m['P']); extra = []
    for f in FACES:
        p = face_poly(f); q = np.array([f['o'] + f['u'] * a[0] + f['v'] * a[1] for a in p]); P.append(q); extra += [(nv, nv + i, nv + i + 1) for i in range(1, len(p) - 1)]; nv += len(p)
    mats.append(dict(tex=0, flags=[], zone='out', passes=['main', 'lake_mirror'], order=0, cls='faces'))
    fid = np.concatenate([np.full(len(face_poly(f)) - 2, i) for i, f in enumerate(FACES)])
    P = np.concatenate(P); T = np.concatenate([m['T'], np.array(extra)]); TM = np.concatenate([TM, np.full(len(extra), len(mats) - 1)])
    UV = np.concatenate([m['UV'], np.zeros((len(P) - len(m['UV']), 2))])
    raw = os.path.join(B, 'vis.raw'); vw = os.path.join(B, 'vis_views.txt'); out = os.path.join(B, 'vis.bin')
    rawdump.dump(raw, P, UV, np.full((len(P), 4), 128, np.uint8), T, TM, base, np.ones(len(base), np.uint8), mats, [], 0.0, [0] * 6)
    V = []
    for i, (x, y, z) in enumerate(walk_points()):
        for h in (1.1, 2.7):
            for k in range(5): V.append(dict(name='v', pos=(x, y + h, z), yaw=k * 2 * math.pi / 5 + i * 0.7, pitch=0.05 if h < 2 else -0.08))
    rawdump.write_views(vw, V); rawdump.run(['vis', raw, vw, out])
    a = np.fromfile(out, '<u4').reshape(2, -1); n = len(cls); face_px = np.zeros((2, len(FACES)), int)
    for k in (0, 1): np.maximum.at(face_px[k], fid, a[k, n:])
    # the room: from everywhere inside, and from below without the floor (that is what the varnish mirrors)
    fin = np.array([FACES[i]['zone'] == 'in' for i in fid]); flo = np.array([FACES[i]['mat'] in ('floor', 'rug') or 'nofm' in FACES[i]['flags'] for i in fid])
    for below in (False, True):
        sel = ~flo if below else np.ones(len(fid), bool); V = []
        for x in np.arange(-3.0, 3.1, 1.2):
            for z in np.arange(-2.3, 2.3, 1.1):
                for y in ((0.6, 1.4, 2.5) if not below else (-1.0, -1.9)):
                    p = to_world(np.array([x, y, z])); V += [dict(name='v', pos=p, yaw=k * 2 * math.pi / 5 + x, pitch=(0.0 if not below else 0.25)) for k in range(5)]
        for q in ((2.7, 1.5, -4.4), (1.3, 1.5, -4.2), (2.7, 1.0, -7.0), (-1.6, 1.4, -4.6), (-5.0, 1.2, 0.6)): V += [dict(name='v', pos=to_world(np.array(q)), yaw=math.pi + k * 0.8, pitch=0.0) for k in (-1, 0, 1)]
        E_ = np.array(extra)[sel]; rawdump.dump(raw, P, UV, np.full((len(P), 4), 128, np.uint8), E_, np.zeros(len(E_), int), base, np.ones(len(base), np.uint8), [dict(tex=0, flags=[], zone='in', passes=['main'], order=0, cls='f')], [], 0.0, [0] * 6)
        rawdump.write_views(vw, V); rawdump.run(['vis', raw, vw, out]); np.maximum.at(face_px[0], fid[sel], np.fromfile(out, '<u4')[:len(E_)])
    os.remove(raw); print('visibility: %d of %d faces can be seen' % ((face_px[0] > 0).sum(), len(FACES))); return a[:, :n], cls, face_px
if '--novis' in sys.argv and os.path.exists(os.path.join(B, 'vis_cache.npz')): _z = np.load(os.path.join(B, 'vis_cache.npz')); seen, face_px, tcls = _z['s'], _z['f'], m['CL'][m['T'][:, 0]]
else: seen, tcls, face_px = visibility(); np.savez(os.path.join(B, 'vis_cache.npz'), s=seen, f=face_px)
# ---------------------------------------------------------------- charts, packed cluster by cluster so that one view needs few pages
def cuts(n):
    """Chart edges: full-size tiles plus a remainder (packs better than equal pieces)."""
    if n <= TILE: return [0, n]
    e = list(range(0, n, TILE)) + [n]
    if e[-1] - e[-2] < 10: e[-2] = (e[-3] + e[-1]) // 2
    return e
tiles = []
for fi, f in enumerate(FACES):
    if face_px[0][fi] == 0: continue             # never seen: only blocks light
    d = MATS[f['mat']]['density'] * f['dens']; Lu, Lv = np.linalg.norm(f['u']), np.linalg.norm(f['v'])
    nu, nv = max(2, math.ceil(Lu * d)), max(2, math.ceil(Lv * d)); cu, cv = cuts(nu), cuts(nv)
    for s0, s1 in zip(cu[:-1], cu[1:]):
        for t0, t1 in zip(cv[:-1], cv[1:]):
            p = face_poly(f, s0 / nu, t0 / nv, s1 / nu, t1 / nv)
            if len(p) >= 3 and poly_area(p) > 1e-9: tiles.append(dict(face=fi, s0=s0, s1=s1, t0=t0, t1=t1, nu=nu, nv=nv))
from packer import SkyPacker
def cluster(t):
    f = FACES[t['face']]; return 'shelf' if f['cl'] == 'n' and f['mat'] in ('shelf', 'bookside') else f['cl']
def block(t):
    """Order inside a cluster: long ones are cut into spatial blocks first."""
    f = FACES[t['face']]; c = f['lc'] if f['cl'] != 'jetty' else f['o'] + (f['u'] * (t['s0'] + t['s1']) / 2 / t['nu']) + f['v'] * 0.5
    return int((c[2] - JETTY['z0']) // 8.2) if f['cl'] == 'jetty' else 0
def pack(idx, first):
    """Best of several tries: fewest pages, then the emptiest last page."""
    rg = np.random.default_rng(3); best = None
    for k in range(28):
        jit = dict(zip(idx, rg.uniform(1 - 0.02 * k, 1 + 0.02 * k, len(idx)))); pk = SkyPacker(first); at = []
        size = lambda i: (-(tiles[i]['t1'] - tiles[i]['t0'] + (0.5 if k % 2 else 0.0) * (tiles[i]['s1'] - tiles[i]['s0'])) * jit[i], -(tiles[i]['s1'] - tiles[i]['s0']))
        for i in sorted(idx, key=lambda i: (block(tiles[i]), *size(i))): t = tiles[i]; at.append((i, pk.place(t['s1'] - t['s0'], t['t1'] - t['t0'])))
        q = (len(pk.sky), int(pk.sky[-1].sum()) if pk.sky else 0)
        if best is None or q < best[0]: best = (q, at)
    for i, a in best[1]: tiles[i]['page'], tiles[i]['px'], tiles[i]['py'] = a
    return best[0][0]
npages = 0; page_cl = []
# clusters that are seen together share pages
for name, grp in dict(floor=['floor'], mid=['mid', 'misc'], east=['e'], south=['s'], ceil=['ceil'], west=['w'], books=['n'], shelf=['shelf'], xfront=['xp', 'xf', 'xroof_p'], xroof=['xroof_f'], xr=['xr'], xl=['xl'], xb=['xb', 'xroof_b'], jetty=['jetty']).items():
    n = pack([i for i, t in enumerate(tiles) if cluster(t) in grp], npages); npages += n; page_cl += [name] * n
fill = sum((t['s1'] - t['s0'] + 4) * (t['t1'] - t['t0'] + 4) for t in tiles) / max(1, npages * PAGE * PAGE)
print('faces %d tiles %d pages %d (%.0f%% full)' % (len(FACES), len(tiles), npages, 100 * fill), {c: page_cl.count(c) for c in sorted(set(page_cl))})

T = m['T']; keep = np.ones(len(T), bool); mir = np.zeros(len(T), bool); nofl = (m['FL'][T[:, 0]] & (F_NOREFLECT | F_WATER)) != 0
w = tcls == 'world'
vis_v = np.zeros(len(m['P']), bool); vis_v[T[w & (seen[0] > 0)]] = True
# neighbours are found by position (vertices are split per material)
def grow(sel):
    q = np.round(m['P'][T[sel]].reshape(-1, 3), 2); have = set(map(tuple, q)); c = np.nonzero(w)[0]
    return np.array([i for i in c if any(tuple(p) in have for p in np.round(m['P'][T[i]], 2))], int)
near = np.hypot(m['P'][T][:, :, 0].mean(1), m['P'][T][:, :, 2].mean(1) + 118) < 160
keep[w] = False; keep[grow(w & (seen[0] > 0))] = True; keep[w & near & (m['P'][T][:, :, 1].max(1) > -1.4)] = True
_ob = np.nan_to_num(m['OB'][T[:, 0]], nan=-1e5); obj = np.round(_ob[:, 0] * 1000).astype(np.int64) * 1000003 + np.round(_ob[:, 1] * 1000).astype(np.int64)
for c, lim in (('tree_far', 9), ('treeline', 6)):
    s = tcls == c; o = obj[s] if c == 'tree_far' else np.arange(s.sum()) // 2
    _, inv = np.unique(o, return_inverse=True); px = np.bincount(inv, seen[0][s]); keep[s] = px[inv] >= lim
    pm = np.bincount(inv, seen[1][s]); mir[s] = pm[inv] >= lim * (4 if c == 'tree_far' else 1)
mir[w] = seen[1][w] > np.where(tcls[w] == 'tree_far', 5, 1); mir[tcls == 'rock_far'] = seen[1][tcls == 'rock_far'] > 2
mir[np.isin(tcls, ['sky', 'clouds', 'sunglow', 'zoneA', 'reeds'])] = True; mir[(tcls == 'zoneA') | (tcls == 'reeds')] = (seen[1] > 2)[(tcls == 'zoneA') | (tcls == 'reeds')]
mir &= ~nofl
print('triangles kept: main', {c: '%d/%d' % (keep[tcls == c].sum(), (tcls == c).sum()) for c in np.unique(tcls)}, 'mirror', {c: int(mir[tcls == c].sum()) for c in np.unique(tcls)})

# ---------------------------------------------------------------- samples: shore lightmap texels
used_v = np.zeros(len(m['P']), bool); used_v[T[keep | mir]] = True
def za_mesh_height(X, Z):
    st = ZA['step']; fx = (X - ZA['x0']) / st; fz = (Z - ZA['z0']) / st
    a = np.clip(np.floor(fx), 0, (ZA['x1'] - ZA['x0']) / st - 1); b = np.clip(np.floor(fz), 0, (ZA['z1'] - ZA['z0']) / st - 1)
    u = np.clip(fx - a, 0, 1); v = np.clip(fz - b, 0, 1); x0 = ZA['x0'] + a * st; z0 = ZA['z0'] + b * st
    h0 = H(x0, z0); h1 = H(x0 + st, z0); h2 = H(x0 + st, z0 + st); h3 = H(x0, z0 + st)
    return np.where(v >= u, h0 + (h2 - h3) * u + (h3 - h0) * v, h0 + (h1 - h0) * u + (h2 - h1) * v)
gP, gN, gA, gI = [], [], [], []
gpages = 0
for t in za_tiles:
    has = ((m['TX'] == -1 - t['page']) & used_v).any()
    t['lm'] = -1
    if not has: continue
    t['lm'] = gpages
    jj, ii = np.mgrid[0:PAGE, 0:PAGE]
    X = np.clip(t['x0'] + (ii - outdoor.PAD + 0.5) / t['tpm'], ZA['x0'], ZA['x1']); Z = np.clip(t['z0'] + (jj - outdoor.PAD + 0.5) / t['tpm'], ZA['z0'], ZA['z1'])
    Hh = za_mesh_height(X, Z) + 0.02; Nn = normal_at(X, Z)
    c = outdoor.CAB; ins = (X > c[0] - 0.05) & (X < c[2] + 0.05) & (Z > c[1] - 0.05) & (Z < c[3] + 0.05)
    ch = (np.abs(Z - (CZ - 0.3)) < 0.80) & (X > CX - 4.6) & (X < CX); st_ = outdoor.STEPS; ins |= ch | ((X > st_[0]) & (X < st_[2]) & (Z > st_[1]) & (Z < st_[3]))
    ok = (Hh > -1.6) & ~ins
    gA.append(outdoor.ground_albedo(X, Z, Hh, Nn)); gP.append(np.stack([X, Hh, Z], -1)); gN.append(Nn); gI.append(ok); gpages += 1
gP, gN, gA, gI = [np.stack(a) for a in (gP, gN, gA, gI)]
lit = np.isin(m['CL'], ['world', 'rock_near', 'rock_far', 'tree_near', 'tree_far', 'grass', 'reeds', 'treeline']) & used_v
vid = np.nonzero(lit)[0]
tid = {(t[0], t[1]): i for i, t in enumerate(m['trees'])}
vobj = np.array([tid.get((a, b), -1) for a, b in m['OB'][vid]], np.int32)
vobj[(m['K'][vid] & 1) == 0] = -1               # trunks and rocks stand in the shade of their own tree

# ---------------------------------------------------------------- bake input
def lin_tint(mt):
    a = np.array(mt['tint'])
    return srgb2lin(a) ** 0.72 if mt['name'][0] != 'x' else srgb2lin(a)        # a touch more bounce indoors than physical
tri = []        # P(9) albedo(3) face obj flags
sol = np.isin(tcls, ['zoneA', 'world', 'rock_near']) & keep
cen = m['P'][T[sol]].mean(1); alb = m['A'][T[sol][:, 0]].copy(); z = tcls[sol] == 'zoneA'
alb[z] = outdoor.blend_albedo(cen[z, 0], cen[z, 2], cen[z, 1], normal_at(cen[z, 0], cen[z, 2]))
rec = np.dtype([('p', '<f4', 9), ('a', '<f4', 3), ('f', '<i4'), ('o', '<i4'), ('fl', '<u4')])
R1 = np.zeros(sol.sum(), rec); R1['p'] = m['P'][T[sol]].reshape(-1, 9); R1['a'] = srgb2lin(alb); R1['f'] = -1; R1['o'] = -1
cones = []
for i, (x, zz, s) in enumerate(m['trees']):
    gy = float(H(x, zz)); hgt = 12 * s; pts = outdoor.ngon(x, zz, 2.4 * s, 6)
    for k in range(6): cones.append((pts[k][0], gy + 1.8, pts[k][1], pts[(k + 1) % 6][0], gy + 1.8, pts[(k + 1) % 6][1], x, gy + hgt, zz, i))
cones = np.array(cones); R2 = np.zeros(len(cones), rec); R2['p'] = cones[:, :9]; R2['a'] = srgb2lin(PAL['bough']); R2['f'] = -1; R2['o'] = cones[:, 9]; R2['fl'] = 1
R3 = []
for fi, f in enumerate(FACES):
    p = face_poly(f); q = [f['o'] + f['u'] * a[0] + f['v'] * a[1] for a in p]
    for i in range(1, len(q) - 1): R3.append((np.concatenate([q[0], q[i], q[i + 1]]), (0, 0, 0), fi, -1, 0))
R3 = np.array(R3, rec); Rt = np.concatenate([R1, R2, R3])
fr = np.zeros(len(FACES), np.dtype([('g', '<f4', 12), ('a', '<f4', 3), ('e', '<f4', 3), ('z', '<u4')]))
for i, f in enumerate(FACES):
    mt = MATS[f['mat']]; fr[i] = (np.concatenate([f['o'], f['u'], f['v'], f['n']]), lin_tint(mt), mt['emit'], 1 if f['zone'] == 'in' else 0)
tr = np.array([(t['face'], t['s0'], t['s1'], t['t0'], t['t1'], t['nu'], t['nv'], t['page'], t['px'] | (t['py'] << 16)) for t in tiles], '<u4')
portals = []
for p in cabin.PORTALS:
    o, u, v, n = to_world(p['o']), dir_world(p['u']), dir_world(p['v']), dir_world(p['n'])
    portals.append(dict(name=p['name'], o=o, u=u, v=v, n=n))
srec = np.dtype([('p', '<f4', 3), ('n', '<f4', 3), ('o', '<i4'), ('k', '<u4')])
gsel = np.nonzero(gI.ravel())[0]
S1 = np.zeros(len(gsel), srec); S1['p'] = gP.reshape(-1, 3)[gsel]; S1['n'] = gN.reshape(-1, 3)[gsel]; S1['o'] = -1
S2 = np.zeros(len(vid), srec); S2['p'] = m['P'][vid]; S2['n'] = m['N'][vid]; S2['o'] = vobj; k = m['K'][vid]; S2['k'] = np.where(k == 99, 0, k)
# window cards: what a distant viewer sees through each opening (radiance towards a typical spot down by the water)
CARD = 60; rays = []
for p in portals:
    s, t = np.meshgrid((np.arange(CARD) + 0.5) / CARD, 1 - (np.arange(CARD) + 0.5) / CARD)
    pt = p['o'] + p['u'] * s[..., None] + p['v'] * t[..., None]; eye = p['o'] + p['u'] / 2 + p['n'] * 30 + np.array([0, 0.5, 0])
    rays.append(np.concatenate([pt - p['n'] * 0.0, pt - eye], -1).reshape(-1, 6))
rays = np.concatenate(rays).astype('<f4')
# light probes, finest region first
regions = []; pp = []
def region(zone, x0, y0, z0, x1, y1, z1, nx, ny, nz):
    g = np.stack(np.meshgrid(np.linspace(x0, x1, nx), np.linspace(y0, y1, ny), np.linspace(z0, z1, nz), indexing='ij'), -1).reshape(-1, 3)
    regions.append(dict(zone=zone, x0=x0, y0=y0, z0=z0, dx=(x1 - x0) / (nx - 1), dy=(y1 - y0) / (ny - 1), dz=(z1 - z0) / (nz - 1), nx=nx, ny=ny, nz=nz, first=sum(map(len, pp)))); pp.append(g)
region('in', CX - 3.3, FLOOR_Y + 0.25, CZ - 2.6, CX + 3.3, FLOOR_Y + 2.65, CZ + 2.6, 9, 4, 8)
region('out', CX - 4.3, 1.2, CZ + 2.95, CX + 0.6, 4.3, CZ + 7.0, 7, 4, 6)
region('out', -18.0, 0.7, -114.0, 14.0, 4.3, -64.0, 17, 3, 26)
region('out', -92.0, 0.6, -192.0, 92.0, 11.4, -78.0, 47, 4, 30)
pp = np.concatenate(pp); pr = np.zeros(len(pp), np.dtype([('p', '<f4', 3), ('z', '<u4')])); pr['p'] = pp
tmp = os.path.join(B, 'bake_in.bin.tmp')
with open(tmp, 'wb') as f:
    f.write(b'LHB1' + struct.pack('<10I', len(Rt), len(FACES), len(tiles), len(portals), npages, len(S1) + len(S2), len(rays), len(pp), 0, 0))
    f.write(struct.pack('<9f', *SUN, *SUN_COL, SUN_E, SKY_SCALE, 0.38))
    for a in (Rt, fr, tr): f.write(a.tobytes())
    for p in portals: f.write(np.concatenate([p['o'], p['u'], p['v'], p['n']]).astype('<f4').tobytes())
    for a in (S1, S2, rays, pr): f.write(a.tobytes())
os.replace(tmp, os.path.join(B, 'bake_in.bin'))
pickle.dump(dict(m=m, keep=keep, mir=mir, tcls=tcls, faces=FACES, tiles=tiles, mats=MATS, npages=npages, page_cl=page_cl, za_tiles=za_tiles, gpages=gpages, gP=gP, gA=gA, gI=gI, gsel=gsel, vid=vid,
                 portals=portals, regions=regions, pp=pp, CARD=CARD, nray=len(rays), bounds=BOUNDS, fmir=face_px[1] > 1), open(os.path.join(B, 'scene.pkl'), 'wb'))
print('occluders %d (+%d cones, %d cabin) | shore pages %d (%d texels) | vertices %d | probes %d | lightmap pages %d' % (len(R1), len(R2), len(R3), gpages, len(gsel), len(vid), len(pp), npages))
