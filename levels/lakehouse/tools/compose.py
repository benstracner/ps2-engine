#!/usr/bin/env python3
"""Turns the path tracer's output into the level: tonemapped lightmap pages, vertex colours with baked aerial
perspective, materials, collision, probes, effects. Writes build/scene.npz and build/level.json (docs/ENGINE.md)."""
import json, math, os, pickle, struct, sys
import numpy as np
from PIL import Image
from scipy.ndimage import distance_transform_edt, gaussian_filter
from scipy.spatial import cKDTree
import albedo, cabin, rawdump
from cabin import DECK, STEP, DOOR, ZO, XO, X0, X1, Z0, Z1, HT, FOOT, FURN
from common import *

S = pickle.load(open(os.path.join(B, 'scene.pkl'), 'rb')); TEXM = json.load(open(os.path.join(B, 'textures.json'))); base = np.load(os.path.join(B, 'base_tex.npz'))['T']
m, FACES, TILES, MATS = S['m'], S['faces'], S['tiles'], S['mats']; NB = len(base); PAD = 2
from facepoly import face_poly

# ---------------------------------------------------------------- baker output
def lw2(x, z): p = to_world(np.array([x, 0.0, z])); return (round(float(p[0]), 3), round(float(p[2]), 3))
b = open(os.path.join(B, 'bake_out.bin'), 'rb').read(); hd = struct.unpack_from('<10I', b, 4); off = 44
npg, nsm, nray, npr = hd[4], hd[5], hd[6], hd[7]; nt = npg * PAGE * PAGE
def take(n, t, shape):
    global off
    a = np.frombuffer(b, t, n, off).reshape(shape); off += a.nbytes; return a
assert npg == S['npages'] and nsm == len(S['gsel']) + len(S['vid']), 'bake_out.bin does not belong to this scene: run the baker again'
E = take(nt * 3, '<f4', (npg, PAGE, PAGE, 3)); Esun = take(nt * 3, '<f4', (npg, PAGE, PAGE, 3)); mask = take(nt, 'u1', (npg, PAGE, PAGE))
Es = take(nsm * 6, '<f4', (nsm, 6)).astype(np.float64); Er = take(nray * 3, '<f4', (nray, 3)); Ep = take(npr * 14, '<f4', (npr, 14)).astype(np.float64)

# ---------------------------------------------------------------- lightmap pages of the faces
AMB_IN = 1.5                # the eye opens up in the room: indirect light a little brighter than measured, sun patches a little darker
pages = np.zeros((npg, PAGE, PAGE, 3))
def ember(P): n = fbm(P[..., 2] * 23 + P[..., 1] * 9, P[..., 1] * 31 + P[..., 0] * 17, 3, 61); return smoothstep(0.38, 0.72, n)[..., None] ** 1.5 * np.array([0.28, 0.045, 0.004])     # glows in patches
for t in TILES:
    f = FACES[t['face']]; mt = MATS[f['mat']]; w, h = t['s1'] - t['s0'], t['t1'] - t['t0']; jj, ii = np.mgrid[-PAD:h + PAD, -PAD:w + PAD]
    s = np.clip((t['s0'] + ii + 0.5) / t['nu'], 0.5 / t['nu'], 1 - 0.5 / t['nu']); tt = np.clip((t['t0'] + jj + 0.5) / t['nv'], 0.5 / t['nv'], 1 - 0.5 / t['nv'])
    P = f['o'] + f['u'] * s[..., None] + f['v'] * tt[..., None]; sl = np.s_[t['page'], t['py'] - PAD:t['py'] + h + PAD, t['px'] - PAD:t['px'] + w + PAD]
    Et = E[sl]; Et = Esun[sl] * (0.72 if f['zone'] == 'in' else 1.0) + (Et - Esun[sl]) * (AMB_IN if f['zone'] == 'in' else 1.8 if f['cl'][0] == 'x' else 1.35)       # like a film's soft shoulder and lifted shadows
    L = albedo.albedo(mt, f, s, tt, P) * Et / math.pi + (np.minimum(np.array(mt['emit']), 6.0) * 0.35 if f['mat'] != 'ember' else 0)
    if f['mat'] == 'ember': L = ember(P)
    if P[..., 1].min() < 0: d = np.clip(-P[..., 1:2], 0, None); L = L * np.exp(-d * np.array([0.9, 0.55, 0.45]))
    pages[sl] = grade(L, EXPOSURE_IN if f['zone'] == 'in' else EXPOSURE_OUT)
for i in range(npg):          # bleed charts into the gaps: safe to minify
    bad = mask[i] == 0
    if bad.any() and not bad.all(): _, (jy, jx) = distance_transform_edt(bad, return_indices=True); pages[i] = pages[i][jy, jx]

# ---------------------------------------------------------------- coarse copies of the charts for viewing from further away
from packer import SkyPacker
def shrink(img, w, h): im = [np.asarray(Image.fromarray(srgb2lin(img[..., k]).astype(np.float32), mode='F').resize((w, h), Image.BOX)) for k in range(3)]; return lin2srgb(np.stack(im, -1))
def coarse(sel, k, group=lambda i: 0):
    """Charts of the selected tiles at 1/k density -> pages, {tile index: (page, x, y, w, h)}."""
    pk = SkyPacker(0, 1); where = {}; items = [(i, max(1, math.ceil((TILES[i]['s1'] - TILES[i]['s0']) / k)), max(1, math.ceil((TILES[i]['t1'] - TILES[i]['t0']) / k))) for i in sel]
    for i, w, h in sorted(items, key=lambda q: (group(q[0]), -q[2], -q[1])): pg, x, y = pk.place(w, h); where[i] = (pg, x, y, w, h)
    out = np.zeros((len(pk.sky), PAGE, PAGE, 3)); used = np.zeros((len(pk.sky), PAGE, PAGE), bool)
    for i, (pg, x, y, w, h) in where.items():
        t = TILES[i]; src = pages[t['page'], t['py']:t['py'] + t['t1'] - t['t0'], t['px']:t['px'] + t['s1'] - t['s0']]
        out[pg, y - 1:y + h + 1, x - 1:x + w + 1] = np.pad(shrink(src, w, h), ((1, 1), (1, 1), (0, 0)), mode='edge'); used[pg, y - 1:y + h + 1, x - 1:x + w + 1] = True
    for i in range(len(out)): _, (jy, jx) = distance_transform_edt(~used[i], return_indices=True); out[i] = out[i][jy, jx]
    return out, where
TI = range(len(TILES)); cl_of = lambda i: FACES[TILES[i]['face']]['cl']
lo_room, w_room = coarse([i for i in TI if FACES[TILES[i]['face']]['zone'] == 'in'], 2.2, lambda i: 0 if cl_of(i) == 'floor' else 1 if cl_of(i) == 'n' else 2)
FG = {c: k for k, g in enumerate((('xp', 'xf', 'xroof_p'), ('xl', 'xr', 'xroof_f'), ('xb', 'xroof_b'))) for c in g}
lo_cab, w_cab = coarse([i for i in TI if cl_of(i)[0] == 'x'], 3, lambda i: FG[cl_of(i)]); lo_jet, w_jet = coarse([i for i in TI if cl_of(i) == 'jetty'], 3.7)

# ---------------------------------------------------------------- shore pages
ng = S['gpages']; gE = np.zeros((ng * PAGE * PAGE, 6)); gE[S['gsel']] = Es[:len(S['gsel'])]; gE = gE.reshape(ng, PAGE, PAGE, 6); ground = np.zeros((ng, PAGE, PAGE, 3))
for i in range(ng):
    e = gE[i].copy(); bad = ~S['gI'][i]
    if bad.any(): _, (jy, jx) = distance_transform_edt(bad, return_indices=True); e = e[jy, jx]
    ind = np.stack([gaussian_filter(e[..., 3 + k], 1.6, mode='nearest') for k in range(3)], -1); sn = np.stack([gaussian_filter(e[..., k], 0.45, mode='nearest') for k in range(3)], -1)
    P = S['gP'][i]; L = srgb2lin(S['gA'][i]) * (sn + ind) / math.pi; d = np.clip(-P[..., 1:2], 0, None)
    L = L * np.exp(-d * np.array([0.9, 0.55, 0.45])) + np.array([0.004, 0.012, 0.014]) * (1 - np.exp(-d * 0.8))
    ground[i] = grade(aerial(L.reshape(-1, 3), P.reshape(-1, 3)).reshape(L.shape))

# coarse shore: nine tiles to a page
pk = SkyPacker(0, 2); w_shore = {}
for z in sorted(S['za_tiles'], key=lambda z: (math.floor((z['z0'] + 200) / 72), math.floor((z['x0'] + 96) / 72), z['z0'], z['x0'])):
    if z['lm'] >= 0: n = 38; w_shore[z['page']] = (*pk.place(n, n), n)
lo_shore = np.zeros((len(pk.sky), PAGE, PAGE, 3))
for z in S['za_tiles']:
    if z['lm'] < 0: continue
    pg, x, y, n = w_shore[z['page']]; lo_shore[pg, y - 2:y + n + 2, x - 2:x + n + 2] = np.pad(shrink(ground[z['lm'], 4:124, 4:124], n, n), ((2, 2), (2, 2), (0, 0)), mode='edge')

# ---------------------------------------------------------------- effect pages
def px(img): return np.concatenate([np.clip(img, 0, 1) * 255, np.full(img.shape[:2] + (1,), 128.0)], -1).round().astype(np.uint8)
yy, xx = np.mgrid[0:PAGE, 0:PAGE] / (PAGE - 1)
shaft = np.clip(1 - np.abs(xx * 2 - 1), 0, 1) ** 0.6 * (0.75 + 0.25 * albedo.pnoise(PAGE, PAGE, 16, 5)); shaft = np.stack([shaft, shaft * 0.74, shaft * 0.44], -1)
card = np.zeros((PAGE, PAGE, 3)); n = S['CARD']
for i in range(len(S['portals'])):
    im = np.pad(grade(Er[i * n * n:(i + 1) * n * n].reshape(n, n, 3), EXPOSURE_IN * 0.9), ((2, 2), (2, 2), (0, 0)), mode='edge'); card[(i // 2) * 64:(i // 2) * 64 + 64, (i % 2) * 64:(i % 2) * 64 + 64] = im
TEX = np.concatenate([base, np.stack([px(p) for p in pages]), np.stack([px(p) for p in ground]), px(shaft)[None], px(card)[None]] + [np.stack([px(p) for p in q]) for q in (lo_room, lo_cab, lo_jet, lo_shore)])
T_LM, T_GR, T_SHAFT, T_CARD = NB, NB + npg, NB + npg + ng, NB + npg + ng + 1
T_LR = T_CARD + 1; T_LC = T_LR + len(lo_room); T_LJ = T_LC + len(lo_cab); T_LS = T_LJ + len(lo_jet)
texinfo = [dict(name=k, mips=v['mips'], alpha=v['alpha']) for k, v in sorted(TEXM.items(), key=lambda q: q[1]['id'])]
texinfo += [dict(name='lm_%s_%d' % (c, i), mips=c[0] in 'xj', alpha='none') for i, c in enumerate(S['page_cl'])] + [dict(name='shore_%d' % i, mips=True, alpha='none') for i in range(ng)]
texinfo += [dict(name='shaft', mips=False, alpha='none'), dict(name='window_card', mips=True, alpha='none')] + [dict(name='%s_far_%d' % (n, i), mips=n != 'room', alpha='none') for n, q in (('room', lo_room), ('cabin', lo_cab), ('jetty', lo_jet), ('shore', lo_shore)) for i in range(len(q))]; TID = {t['name']: i for i, t in enumerate(texinfo)}

# ---------------------------------------------------------------- vertex colours (outdoor mesh)
nv = len(m['P']); cls, tx = m['CL'], m['TX']; VC = np.full((nv, 4), 128.0); avg = np.ones((nv, 3))
for k, v in TEXM.items(): s = tx == v['id']; avg[s] = np.maximum(np.array(v['avg']), 0.08)
vid = S['vid']; Ev = Es[len(S['gsel']):]; Lv = srgb2lin(m['A'][vid]) * (Ev[:, :3] + Ev[:, 3:]) / math.pi
VC[vid, :3] = grade(aerial(Lv, m['P'][vid])) / avg[vid] * 128; VC[:, 3] = m['AL'] * 128
s = cls == 'sky'; VC[s, :3] = grade(sky_rgb(m['P'][s]) * SKY_VIS) * 128
for c in ('clouds', 'sunglow'): s = cls == c; VC[s, :3] = m['A'][s] * 128
s = cls == 'wind'; VC[s, :3] = grade(m['A'][s] * SKY_VIS) * 128; s = cls == 'water'; VC[s, :3] = m['A'][s] / avg[s] * 128
fade = np.clip(1 + m['P'][:, 1] / 1.6, 0, 1); VC = np.clip(VC, 0, 255)

# ---------------------------------------------------------------- triangle soup with materials
MATL, MKEY = [], {}; SP, SU, SC, SM, SA = [], [], [], [], []
def material(name, tex, flags, zone, passes, order, cl, mn=0, mx=0, lod=None):
    """lod = (centre x, centre z, distance, 'near' | 'far'); the centre goes to emit() as the anchor (array TO), so both
    versions of a surface switch at the same moment."""
    if lod: mn, mx = (0, lod[2]) if lod[3] == 'near' else (lod[2], mx)
    k = (tex, tuple(flags), zone, tuple(passes), order, mn, mx, cl)
    if k not in MKEY: MKEY[k] = len(MATL); MATL.append(dict(name='%s_%d' % (name, len(MATL)), tex=int(tex), flags=list(flags), zone=zone, passes=list(passes), order=order, min_dist=mn, max_dist=mx, cls=cl))
    return MKEY[k]
def emit(P, U, C, mid, to=None):
    P = np.asarray(P, float).reshape(-1, 3); n = len(P) // 3; SP.append(P); SU.append(np.asarray(U, float).reshape(-1, 2)); SC.append(np.asarray(C, float).reshape(-1, 4)); SM.append(np.full(n, mid))
    SA.append(np.tile(np.asarray(to[:2], float), (n, 1)) if to is not None else np.floor(P.reshape(-1, 3, 3).mean(1)[:, [0, 2]] / 16) * 16 + 8)
def clip0(V):
    """Triangle corners (3, 9: xyz uv rgba) -> list of triangles above the water plane."""
    out = []
    for i in range(3):
        a, b_ = V[i], V[(i + 1) % 3]
        if a[1] >= 0: out.append(a)
        if (a[1] > 0) != (b_[1] > 0) and abs(a[1] - b_[1]) > 1e-9: q = a + (b_ - a) * (a[1] / (a[1] - b_[1])); q[1] = 0; out.append(q)
    return [np.stack([out[0], out[i], out[i + 1]]) for i in range(1, len(out) - 1)]
ORD = dict(floor=0, sky=1, clouds=2, sunglow=3, solid=4, submerged=5, zoneA_detail=6, cutout=7, water=8, wind=9, glass=10, add=11)
T = m['T']; fl = m['FL'][T[:, 0]]; tcls = S['tcls']; keep, mir = S['keep'], S['mir']; V9 = np.concatenate([m['P'], m['UV'], VC], 1); ZA = (-96, -200, 96, -80)
LOD = {'zoneA_detail': (0, 44.0), 'rock_near': (0, 34.0), 'rock_far': (34.0, 130.0), 'tree_near': (0, 95.0), 'reeds': (0, 110.0), 'grass': (0, 44.0)}
rg = np.random.default_rng(4); rank = np.zeros(len(T), int); rank[tcls == 'reeds'] = np.arange((tcls == 'reeds').sum()); half = np.repeat(rg.random(len(T) // 4 + 4) < 0.5, 4)
for i in range(len(T)):
    if not (keep[i] or mir[i]): continue
    c = tcls[i]; t = int(tx[T[i, 0]]); V = V9[T[i]].copy(); F = []
    if t < 0:
        z = S['za_tiles'][-1 - t]; t = T_GR + z['lm']
        if z['lm'] < 0: continue
    else: z = None
    if fl[i] & F_CUTOUT: F.append('cutout')
    if fl[i] & F_TWOSIDED: F.append('twosided')
    if fl[i] & F_ADD: F.append('add')
    if fl[i] & F_MUL: F.append('mul')
    if fl[i] & F_BLEND: F.append('blend')
    if c == 'water': F += ['water', 'scroll_water']
    if c == 'clouds': F.append('scroll_cloud')
    if c == 'wind': F.append('scroll_mist')
    o = ORD.get(c, ORD['cutout'] if c in ('grass', 'reeds', 'treeline') else ORD['solid']); mn, mx = LOD.get(c, (0, 0))
    if c == 'tree_far':
        ox, oz = m['OB'][T[i, 0]]
        if math.hypot(max(ZA[0] - ox, 0, ox - ZA[2]), max(ZA[1] - oz, 0, oz - ZA[3])) < 45: mn = 95.0
    if c == 'grass': mx = 44.0 if half[i] else 24.0
    sub = c in ('world', 'zoneA') and V[:, 1].min() < 0; crosses = V[:, 1].min() < 0
    shared = keep[i] and mir[i] and not sub and not crosses and not mn and c != 'reeds'
    if z is not None:           # shore: fine page nearby, shared coarse page further off and in the mirror
        pg, x_, y_, n_ = w_shore[z['page']]; far = V.copy(); k_ = n_ / 120.0
        far[:, 3] = (x_ + (V[:, 3] * 128 - 4) * k_) / 128; far[:, 4] = (y_ + (V[:, 4] * 128 - 4) * k_) / 128; c0 = (z['x0'] + z['size'] / 2, z['z0'] + z['size'] / 2); D_ = 36.0 if z['size'] > 20 else 24.0
        F2 = F + ['blend'] if sub else F; od = ORD['submerged'] if sub else o
        for W, tt, side in ((V.copy(), t, 'near'), (far.copy(), T_LS + pg, 'far')):
            if sub: W[:, 8] = 128 * fade[T[i]]
            if keep[i]: emit(W[:, :3], W[:, 3:5], W[:, 5:], material(c, tt, F2, 'out', ['main'], od, c, lod=(*c0, D_, side)), c0)
        if mir[i]:
            for W in clip0(far): emit(W[:, :3], W[:, 3:5], W[:, 5:], material(c, T_LS + pg, F, 'out', ['lake_mirror'], o, c))
        continue
    to = np.floor(V[:, [0, 2]].mean(0) / 12) * 12 + 6 if c == 'zoneA_detail' else m['OB'][T[i, 0]] if c in ('tree_far', 'tree_near', 'rock_near', 'rock_far') else None
    if keep[i]:
        F2 = F + ['blend'] if sub else F; W = V
        if sub: W = V.copy(); W[:, 8] = 128 * fade[T[i]]
        emit(W[:, :3], W[:, 3:5], W[:, 5:], material(c, t, F2, 'out', ['main', 'lake_mirror'] if shared else ['main'], ORD['submerged'] if sub else o, c, mn, mx), to)
    if mir[i] and not shared and not (c == 'reeds' and rank[i] % 4 >= 2):          # one card per plant is enough in the reflection
        for W in clip0(V): emit(W[:, :3], W[:, 3:5], W[:, 5:], material(c, t, F, 'out', ['lake_mirror'], o, c, 0, mx if c in ('grass', 'reeds') else 0), to)

# faces
FAR_IN = 17.0; fmir = S['fmir']; ROOM_C = (CX, CZ)
CL_LOD = {k: (*lw2(0, 1.0), 5.6) for k in ('n', 'mid', 'ceil')}; CL_LOD.update(shelf=(*lw2(-1.0, 2.4), 3.5), w=(*lw2(-3.3, 0.0), 4.6), e=(*lw2(3.3, 0.5), 4.8), s=(*lw2(0, -0.4), 4.2))           # sharp from anywhere in the room, coarse from the porch
X_LOD = {'xb': (*lw2(0, 10.0), 7.2), 'xroof_b': (*lw2(0, 10.0), 7.2), 'xr': (*lw2(10.5, 0), 7.0), 'xl': (*lw2(-10.5, 0), 7.0),
         'xf': (*lw2(1.0, -12.0), 9.3), 'xp': (*lw2(1.0, -12.0), 9.3), 'xroof_p': (*lw2(1.0, -12.0), 9.3), 'xroof_f': (*lw2(1.0, -12.0), 9.3)}        # inside the room: coarse
def export_tile(i, tex, px_, py_, w_, h_, F, zone, passes, o, cl, g, sub, name, **kw):
    t = TILES[i]; f = FACES[t['face']]; w, h = t['s1'] - t['s0'], t['t1'] - t['t0']; Lu, Lv = np.linalg.norm(f['u']) * w / t['nu'], np.linalg.norm(f['v']) * h / t['nv']
    ku, kv = max(1, math.ceil(Lu / g)), max(1, math.ceil(Lv / g)); mid = material(name, tex, F, zone, passes, o, cl, **kw)
    for a in range(ku):
        for c in range(kv):
            s0, s1 = (t['s0'] + w * a / ku) / t['nu'], (t['s0'] + w * (a + 1) / ku) / t['nu']; t0, t1 = (t['t0'] + h * c / kv) / t['nv'], (t['t0'] + h * (c + 1) / kv) / t['nv']
            q = face_poly(f, s0, t0, s1, t1)
            if len(q) < 3: continue
            q = np.array(q); P = f['o'] + q[:, :1] * f['u'] + q[:, 1:] * f['v']; U = np.stack([(px_ + (q[:, 0] * t['nu'] - t['s0']) / w * w_) / PAGE, (py_ + (q[:, 1] * t['nv'] - t['t0']) / h * h_) / PAGE], 1)
            C = np.full((len(q), 4), 128.0); C[:, 3] = 128 * np.clip(1 + P[:, 1] / 1.6, 0, 1) if sub else 128
            for k in range(1, len(q) - 1): I = [0, k, k + 1]; emit(P[I], U[I], C[I], mid, kw['lod'] if 'lod' in kw else None)
for i, t in enumerate(TILES):
    f = FACES[t['face']]; cl = f['cl']; w, h = t['s1'] - t['s0'], t['t1'] - t['t0']; fine = (T_LM + t['page'], t['px'], t['py'], w, h); area = np.linalg.norm(np.cross(f['u'], f['v'])) * w * h / t['nu'] / t['nv']
    c = f['o'] + f['u'] * (t['s0'] + w / 2) / t['nu'] + f['v'] * (t['t0'] + h / 2) / t['nv']
    if f['zone'] == 'in':
        fl_ = 'floor' in f['flags']; F, o = (['floor', 'blend'], ORD['floor']) if fl_ else ([], ORD['solid']); passes = ['main']
        if not fl_ and 'rug' not in f['flags'] and 'nofm' not in f['flags'] and area > 0.003: passes.append('floor_mirror')
        q = w_room[i]; lc = CL_LOD.get('shelf' if cl == 'n' and f['mat'] in ('shelf', 'bookside') else cl) or (round(float(c[0]), 2), round(float(c[2]), 2), 4.4); g = 0.75 if fl_ else 2.6; nm = 'floor' if fl_ else cl
        export_tile(i, *fine, F, 'in', passes, o, 'room', g, False, nm, lod=(*lc, 'near')); export_tile(i, T_LR + q[0], *q[1:], F, 'in', passes, o, 'room', g, False, nm + '_far', lod=(*lc, 'far'))
        continue
    jet = cl == 'jetty'; sub = f['o'][1] < -0.01; F, o = (['blend'], ORD['submerged']) if sub else ([], ORD['solid'])
    q, base_t = (w_jet[i], T_LJ) if jet else (w_cab[i], T_LC); lod = (JETTY['x'], JETTY['z0'] + 8 * math.floor((c[2] - JETTY['z0']) / 8 - 1e-6) + 4, 12.0) if jet else X_LOD.get(cl, (*lw2(0, -3.4), 12.0))
    m_ = bool(fmir[t['face']]) and not sub; k = 'jetty' if jet else 'cabin'
    export_tile(i, *fine, F, 'out', ['main'], o, k, 2.6, sub, cl, lod=(*lod, 'near')); export_tile(i, base_t + q[0], *q[1:], F, 'out', ['main'], o, k, 5.5, sub, cl + '_far', lod=(*lod, 'far'))
    if m_: export_tile(i, base_t + q[0], *q[1:], F, 'out', ['lake_mirror'], o, k, 5.5, sub, cl + '_mirror')

def quad(o, u, v, uv, col, mid, out=None, to=None):
    o, u, v = [np.asarray(a, float) for a in (o, u, v)]; P = np.array([o, o + u, o + u + v, o + v]); U = np.array(uv, float); C = np.asarray(col, float) * np.ones((4, 1)) if np.ndim(col) == 1 else np.asarray(col, float)
    if out is not None and np.dot(np.cross(u, v), out) < 0: P, U, C = P[::-1], U[::-1], C[::-1]
    for I in ([0, 1, 2], [0, 2, 3]): emit(P[I], U[I], C[I], mid, to)
UV4 = [(0, 1), (1, 1), (1, 0), (0, 0)]
shafts, LD = [], -SUN
for i, p in enumerate(S['portals']):
    o, u, v, n_ = p['o'], p['u'], p['v'], p['n']; door = p['name'] == 'door'; ins = -n_ * cabin.WALL
    g = o + ins * (1.0 if door else 0.45)                                     # glass plane / inner side of the door opening
    # far card: what shows in the opening once the room itself is no longer drawn; always used in the lake mirror
    cu, cv = (i % 2) * 64 + 2, (i // 2) * 64 + 2; uv = [((cu + a * 60) / 128, (cv + (1 - b_) * 60) / 128) for a, b_ in ((0, 0), (1, 0), (1, 1), (0, 1))]
    # (chart runs along the portal's own u)
    quad(g - n_ * 0.02, u, v, uv, (128, 128, 128, 128), material('window_card', T_CARD, [], 'out', ['main'], ORD['solid'], 'card', lod=(*ROOM_C, FAR_IN, 'far')), n_, ROOM_C)
    quad(g - n_ * 0.02, u, v, uv, (128, 128, 128, 128), material('window_card', T_CARD, [], 'out', ['lake_mirror'], ORD['solid'], 'card'), n_)
    # what the varnished floor mirrors in the opening: the outdoors is not drawn in that pass, so a plain gradient from the
    # far shore up to the porch roof or the sky stands in (without it the lake pass's bright sky shows through)
    lo, hi = (92, 78, 56, 128), ((44, 32, 25, 128) if p['name'] in ('door', 'win_porch') else (150, 120, 100, 128))
    quad(g + n_ * 0.04, u, v, UV4, np.array([lo, lo, hi, hi]), material('mirror_card', TID['white'], [], 'in', ['floor_mirror'], ORD['solid'], 'card'), -n_)
    if not door:            # glass: a faint reflection of the evening sky, seen from outside only
        eye = o + u / 2 + n_ * 14 + np.array([0, -0.4, 0]); cols = []
        for q in (g, g + u, g + u + v, g + v):
            d = q - eye; d = d - 2 * np.dot(d, n_) * n_; d[1] = abs(d[1]) + 0.15 * np.linalg.norm(d); c = grade(sky_rgb(d)) * 128; cols.append([*c, 30 if q[1] < g[1] + 0.1 else 44])
        quad(g + n_ * 0.03, u, v, UV4, np.array(cols), material('glass', TID['white'], ['blend'], 'out', ['main'], ORD['glass'], 'glass'), n_)
    if np.dot(SUN, n_) < 0.05: continue
    un, vn = np.linalg.norm(u), np.linalg.norm(v); panes = [(0.03, 0.97, 0.0, 0.98)] if door else [(a0, a1, b0, b1) for (a0, a1) in ((0.06, 0.5 - 0.03 / un), (0.5 + 0.03 / un, 0.94)) for (b0, b1) in ((0.05, 0.62 - 0.03 / vn), (0.62 + 0.03 / vn, 0.95))]
    ms = material('shaft', T_SHAFT, ['add', 'twosided'], 'in', ['main'], ORD['add'], 'shaft')
    for (a0, a1, b0, b1) in panes:
        Q = [g + u * a0 + v * b0, g + u * a1 + v * b0, g + u * a1 + v * b1, g + u * a0 + v * b1]; back = CZ - 2.33        # as far as the bookshelf
        En = [q + LD * min((q[2] - back) / -LD[2], (q[1] - FLOOR_Y) / -LD[1] + 0.01) for q in Q]; shafts.append([list(map(float, q)) for q in Q + En])
        if door: continue                        # through the low doorway the patch on the floor says it all; a beam would end in hard edges
        for k in range(4):
            j = (k + 1) % 4; al = 7 if not door else 5
            quad(Q[k], Q[j] - Q[k], En[k] - Q[k], [(0, 0), (1, 0), (1, 1), (0, 1)], np.array([(128, 128, 128, al), (128, 128, 128, al), (128, 128, 128, 2), (128, 128, 128, 2)]), ms)
            P = np.array([Q[k], Q[j], En[j], En[k]]); SP[-1][:] = P[[0, 2, 3]]; SP[-2][:] = P[[0, 1, 2]]
    c = o + ins * 1.09 + u / 2 + v / 2; quad(c - u * 0.95 - v * 0.8, u * 1.9, v * 1.6, UV4, (128, 104, 74, 22), material('window_glow', TID['glow'], ['add'], 'in', ['main'], ORD['add'], 'glow'), -n_)
fires = []
for f in cabin.FIRES:
    c = to_world(f['c']); w, h = f['w'] * 1.25, f['h'] * 1.2; k = f['kind']; fires.append(dict(pos=list(map(float, c)), w=f['w'], h=f['h'], kind=k))
    zone = 'out' if k == 'lamp' else 'in'; col = dict(hearth=(128, 74, 30, 60), candle=(128, 88, 40, 84), lamp=(128, 84, 38, 96))[k]
    mt = material('fire_glow', TID['glow'], ['add', 'flicker'] + ([] if k == 'hearth' else ['twosided']), zone, ['main'], ORD['add'], 'glow')
    if k == 'hearth':        # flames: two layers of the same picture, one mirrored
        mf = material('flames', TID['flames'], ['add', 'flicker'], 'in', ['main'], ORD['add'], 'glow'); wz, hy = 0.74, 0.50
        for dx, fl_, a in ((0.10, 0, 105), (-0.03, 1, 70)): quad(c + np.array([-dx, -0.22, -wz / 2]), [0, 0, wz], [0, hy, 0], UV4 if not fl_ else [(1, 1), (0, 1), (0, 0), (1, 0)], (128, 118, 108, a), mf, [1.0, 0, 0])
    if k in ('hearth',): quad(c + np.array([0, -h / 2, -w / 2]), [0, 0, w], [0, h, 0], UV4, col, mt, [1.0, 0, 0])
    else:
        quad(c + np.array([-w / 2, -h / 2, 0.0]), [w, 0, 0], [0, h, 0], UV4, col, mt); quad(c + np.array([0, -h / 2, -w / 2]), [0, 0, w], [0, h, 0], UV4, col, mt)

# ---------------------------------------------------------------- weld
P = np.concatenate(SP); U = np.concatenate(SU); C = np.clip(np.round(np.concatenate(SC)), 0, 255); TM = np.concatenate(SM).astype(np.int32); TO = np.concatenate(SA).astype('f4')
U = U.copy(); tri_u = U.reshape(-1, 3, 2); fl_ = np.floor(tri_u.min(1) / 1.0)                  # keep repeat counts small is left to the packer
key = np.concatenate([np.round(P, 4), np.round(U, 5), C, np.repeat(TM, 3)[:, None]], 1); _, ix, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
P, U, C, TT = P[ix].astype('f4'), U[ix].astype('f4'), C[ix].astype('u1'), inv.reshape(-1, 3).astype('i4')
e = np.linalg.norm(np.cross(P[TT[:, 1]] - P[TT[:, 0]], P[TT[:, 2]] - P[TT[:, 0]]), axis=1); ok = e > 1e-7; TT, TM, TO = TT[ok], TM[ok], TO[ok]

# ---------------------------------------------------------------- collision
def lb(x0, y0, z0, x1, y1, z1): a, c = to_world(np.array([x0, y0, z0])), to_world(np.array([x1, y1, z1])); return [round(float(q), 4) for q in (*np.minimum(a, c), *np.maximum(a, c))]
boxes = [lb(-XO, FOOT, -ZO - 0.06, DOOR[0], 3.4, Z0), lb(DOOR[1], FOOT, -ZO - 0.06, XO, 3.4, Z0), lb(DOOR[0], DOOR[2], -ZO - 0.06, DOOR[1], 3.4, Z0), lb(-XO, FOOT, Z1, XO, 3.4, ZO + 0.06),
         lb(-XO - 0.06, FOOT, -ZO, X0, 3.4, ZO), lb(X1, FOOT, -ZO, XO + 0.06, 3.4, ZO), lb(-XO, HT, -ZO, XO, HT + 0.3, ZO),
         lb(X1, FOOT, -0.50, XO + 0.62, 7.0, 1.10), lb(DECK['x0'] - 0.2, 2.36, DECK['z0'] - 0.3, DECK['x1'] + 0.35, 3.05, -ZO)]
boxes += [lb(bx - 0.13, HT - 0.32, Z0, bx + 0.13, HT, Z1) for bx in (-2.3, 0.0, 2.3)]
d, ch, ar, tb, sd = [FURN[k] for k in ('desk', 'chair', 'arm', 'table', 'side')]
boxes += [lb(-3.36, 0, 2.30, 1.36, 2.55, Z1), lb(3.08, 0, -0.55, X1, HT, 1.15), lb(d[0] - 0.70, 0, d[1] - 0.36, d[0] + 0.70, 0.80, d[1] + 0.36), lb(ch[0] - 0.23, 0, ch[1] - 0.22, ch[0] + 0.23, 0.98, ch[1] + 0.22),
          lb(ar[0] - 0.42, 0, ar[1] - 0.40, ar[0] + 0.42, 1.05, ar[1] + 0.44), lb(tb[0] - 0.55, 0, tb[1] - 0.30, tb[0] + 0.55, 0.50, tb[1] + 0.30), lb(3.30, 0, Z0, X1, 2.07, Z0 + 1.03)]
zp = DECK['z0'] + 0.12; xs = (DECK['x0'] + 0.10, STEP['x0'] - 0.07, DECK['x1'] - 0.10)
boxes += [lb(x - 0.07, FOOT, zp - 0.07, x + 0.07, 2.3, zp + 0.07) for x in xs] + [lb(xs[0], 0, zp - 0.04, xs[1], 0.97, zp + 0.04)] + [lb(x - 0.04, 0, zp, x + 0.04, 0.97, -ZO) for x in (xs[0], xs[2])]
boxes += [lb(0.80, 0, -ZO - 0.46, 1.88, 0.46, -ZO), lb(-3.92, FOOT, -ZO - 0.50, -2.74, 0.75, -ZO), lb(DECK['x0'], FOOT, DECK['z0'], DECK['x1'], DECK['y'] - 0.04, -ZO)]
sz1 = DECK['z0'] - STEP['run'] * STEP['n']; boxes += [lb(x - 0.03, FOOT, sz1, x + 0.03, DECK['y'] - 0.04, DECK['z0']) for x in (STEP['x0'], STEP['x1'])]
J = JETTY; jx, jw = J['x'], J['w'] / 2
import build_height
HF, hfm = build_height.heightfield(m['P'], T[(tcls == 'zoneA') & keep])
def walk_y(x, z):          # the ground one walks on: the mesh, up to 0.4 m off the smooth H at the shore
    a, b_ = (x - hfm['x0']) / hfm['cell'], (z - hfm['z0']) / hfm['cell']; i, j = int(a), int(b_); a -= i; b_ -= j; return float((HF[i, j] * (1 - b_) + HF[i, j + 1] * b_) * (1 - a) + (HF[i + 1, j] * (1 - b_) + HF[i + 1, j + 1] * b_) * a)
wet = [next(z for z in np.arange(J['z0'], J['z1'], 0.05) if walk_y(jx + sx * (jw + 0.6), z) < 0.02) for sx in (-1, 1)]      # over land one can drop off the sides; over water an invisible wall
boxes += [[jx + sx * (jw + 0.17) - 0.17, -3.0, round(float(z), 3), jx + sx * (jw + 0.17) + 0.17, 1.6, J['z1'] + 0.3] for sx, z in zip((-1, 1), wet)] + [[jx - 1.6, -3.0, J['z1'], jx + 1.6, 1.6, J['z1'] + 0.3]]
boxes += [[jx - jw - 0.03, -3.0, J['z0'], jx + jw + 0.03, J['y'] - 0.07, J['z1']]]                  # not under the deck: stops whoever stands too low to step up on it (STEP_UP in game.c)
rz1 = CZ - DECK['z0'] + 1.9; ry1 = float(H(CX - 2.75, rz1))
floors = [dict(x0=CX - X1, z0=CZ - Z1, x1=CX + X1, z1=CZ + ZO + 0.03, y0=FLOOR_Y, y1=FLOOR_Y, axis='x'), dict(x0=CX - X1, z0=CZ - 1.25, x1=CX - 2.90, z1=CZ + 0.65, y0=FLOOR_Y + 0.08, y1=FLOOR_Y + 0.08, axis='x'),
          dict(x0=CX - DECK['x1'], z0=CZ + ZO, x1=CX - DECK['x0'], z1=CZ - DECK['z0'], y0=FLOOR_Y + DECK['y'], y1=FLOOR_Y + DECK['y'], axis='x'),
          dict(x0=CX - STEP['x1'], z0=CZ - DECK['z0'], x1=CX - STEP['x0'], z1=rz1, y0=FLOOR_Y + DECK['y'], y1=ry1, axis='z'),
          dict(x0=jx - jw - 0.13, z0=J['z0'], x1=jx + jw + 0.13, z1=J['z1'], y0=J['y'], y1=J['y'], axis='z')]
BD = S['bounds']; cyl = []
for (x, z, s) in m['trees']:
    if BD[0] - 4 < x < BD[2] + 4 and BD[1] - 4 < z < BD[3] + 4: gy = float(H(x, z)); cyl.append([x, z, 0.38 * s, gy - 1, gy + 11 * s])
for (x, z, s) in m['rocks']:
    if BD[0] - 4 < x < BD[2] + 4 and BD[1] - 4 < z < BD[3] + 4: gy = float(H(x, z)); cyl.append([x, z, 0.85 * s, gy - 1, gy + 0.36 * s])
cyl += [[jx + 2.6, J['z1'] - 3.5, 1.2, -1.0, 1.1], [CX - sd[0], CZ - sd[1], 0.25, FLOOR_Y, FLOOR_Y + 0.7], [CX + 0.14, CZ + ZO + 0.40, 0.27, 0.8, FLOOR_Y + 0.28]]
cyl += [[x, z, 0.13, -1.0, J['y'] + 0.65] for x, z in cabin.JPOSTS if z < max(wet)]
cyl = [[round(float(a), 4) for a in c] for c in cyl]

# ---------------------------------------------------------------- probes
PR = Ep[:, :13].copy(); pp = S['pp']
for r in S['regions']:
    if r['zone'] == 'in': PR[r['first']:r['first'] + r['nx'] * r['ny'] * r['nz'], :12] *= AMB_IN
badp = Ep[:, 13] > 0.18
gy = H(pp[:, 0], pp[:, 2]); badp |= pp[:, 1] < gy + 0.1
for bx in boxes[:6] + boxes[7:9]: badp |= np.all((pp > np.array(bx[:3]) + 0.0) & (pp < np.array(bx[3:]) - 0.0), 1)
for r in S['regions']:
    a = np.arange(r['first'], r['first'] + r['nx'] * r['ny'] * r['nz'])
    inr = np.all((pp[a] > [CX + X0, FLOOR_Y, CZ + Z0]) & (pp[a] < [CX + X1, FLOOR_Y + HT, CZ + Z1]), 1)
    bad = badp[a] | (inr if r['zone'] == 'out' else ~inr)
    if bad.any(): w = np.array([1.0, 1.7, 1.0]); tr = cKDTree(pp[a[~bad]] * w); _, j = tr.query(pp[a[bad]] * w); PR[a[bad]] = PR[a[~bad]][j]
    r['bad'] = int(bad.sum())

# ---------------------------------------------------------------- views
def look(name, p, to): d = np.array(to, float) - np.array(p, float); return dict(name=name, pos=[round(float(q), 3) for q in p], yaw=round(math.atan2(d[0], d[2]), 4), pitch=round(math.atan2(d[1], math.hypot(d[0], d[2])), 4))
gr = lambda x, z, h=1.65: (x, float(H(x, z)) + h, z); lw = lambda x, y, z: tuple(to_world(np.array([x, y, z])))
views = [look('jetty_sun', (-12, 2.4, -95.0), (-12 - 40 * 0.39, 2.9, -95 + 40 * 0.92)), look('meadow_forest', gr(-24, -121), (-52, 5.0, -175)), look('room_windows', lw(-1.6, 1.6, 1.9), lw(1.0, 1.35, -2.7)), look('room_fireplace', lw(-2.9, 1.65, -2.1), lw(2.6, 1.05, 1.2)),
         look('room_bookshelf', lw(2.4, 1.6, -2.2), lw(-1.2, 1.15, 2.4)), look('doorway_out', lw(2.6, 1.62, -2.5), (-6.5, 1.7, -75)), look('cabin_lake', gr(19, -125, 2.6), (1.0, 2.6, -100)), look('door_in', lw(2.75, 1.5, -5.6), lw(1.9, 1.15, 2.0)),
         look('cabin_from_jetty', (-12, 2.4, -82), (2.0, 3.0, -106)), look('path_cabin', gr(-9.5, -96.5), (1.5, 3.3, -106)), look('porch', lw(2.7, 1.62, -4.9), (-9.5, 1.2, -82)), look('shore_east', gr(46, -98), (-10, 2.6, -92)), look('jetty_back', (-12, 2.4, -68), (-3, 3.4, -106)),
         look('forest_edge', gr(-40, -150), (0, 3.0, -95))]
# two training dummies in the clearing between jetty and cabin, facing the jetty
props = [dict(kind='dummy', pos=[round(x, 3), round(float(H(x, z)), 3), round(z, 3)], yaw=round(math.atan2(jx - x, J['z0'] - z), 3)) for x, z in ((-9.0, -102.3), (-5.2, -102.0))]
D = dict(name='lakehouse', materials=MATL, textures=texinfo, spawn=dict(pos=[jx, J['y'], J['z0'] + 3.0], yaw=round(math.atan2(SUN[0], SUN[2]) + 0.05, 4)), sun=dict(dir=SUN.tolist(), color=SUN_COL.tolist(), energy=SUN_E),
         lake=dict(zip(('x0', 'z0', 'x1', 'z1'), [float(q) for q in (m['P'][cls == 'water'][:, 0].min(), m['P'][cls == 'water'][:, 2].min(), m['P'][cls == 'water'][:, 0].max(), m['P'][cls == 'water'][:, 2].max())])),
         zones={'in': dict(boxes=[lb(X0, -0.05, Z0, X1, HT, Z1), lb(DOOR[0], -0.05, -ZO, DOOR[1], DOOR[2], Z0)], gain=1.0, max_view_dist=FAR_IN, view_center=list(ROOM_C)), 'out': dict(gain=1.0)},
         portals=[dict(name=p['name'], corners=[[round(float(c), 4) for c in q] for q in (p['o'], p['o'] + p['u'], p['o'] + p['u'] + p['v'], p['o'] + p['v'])], outward=[float(q) for q in p['n']]) for p in S['portals']],
         collision=dict(heightfield=hfm, floors=[{k: (v if k == 'axis' else round(float(v), 4)) for k, v in f.items()} for f in floors], boxes=boxes, cylinders=cyl, bounds=list(BD), min_ground=-0.25),
         probes=[{k: v for k, v in r.items() if k != 'bad'} for r in S['regions']], fx=dict(shafts=shafts, fires=fires), props=props, exposure={'in': EXPOSURE_IN, 'out': EXPOSURE_OUT}, views=views,
         floor_plane=dict(y=FLOOR_Y, x0=CX - X1, z0=CZ - Z1, x1=CX + X1, z1=CZ + Z1), cabin=dict(center=[CX, FLOOR_Y, CZ], rotation_deg=180))
save_atomic(os.path.join(B, 'scene.npz'), lambda p: np.savez(p, P=P, UV=U, C=C, T=TT, TM=TM, TO=TO, TEX=TEX, HF=HF.astype('f4'), PR=PR.astype('f4')))
save_atomic(os.path.join(B, 'level.json'), lambda p: json.dump(D, open(p, 'w'), default=float))
print('verts %d tris %d materials %d textures %d (faces %d, shore %d) exposure %.1f / %.1f probes filled %s' % (len(P), len(TT), len(MATL), len(TEX), npg, ng, EXPOSURE_IN, EXPOSURE_OUT, [r['bad'] for r in S['regions']]))
