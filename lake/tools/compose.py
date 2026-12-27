#!/usr/bin/env python3
"""Lake: tonemap the bake, compose lightmap pages, compute vertex colours (with baked aerial perspective) and pack
data/lake.bin (World v4) + data/tex.bin (TEX4).

World v4 chunk (64 bytes): cx cy cz r | vbase nv ibase ntri sbase nsub | min_dist max_dist | ps us | flags pad
  vertex position = centre + s16 * ps, uv = s16 * us  (power-of-two scales chosen per chunk)
"""
import json, math, os, pickle, struct, sys
import numpy as np
from PIL import Image

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
B = os.path.join(ROOT, 'build'); D = os.path.join(ROOT, 'data'); os.makedirs(D, exist_ok=True)
S = pickle.load(open(os.path.join(B, 'scene.pkl'), 'rb'))
TEX = json.load(open(os.path.join(B, 'textures.json')))
TNAME = {v['id']: k for k, v in TEX.items()}
NBASE = len(TEX)
m = S['m']; SUN = S['SUN']
EXPOSURE = float(os.environ.get('EXPOSURE', 2.4))
VIEW = np.array([0.0, 2.0, -130.0])
HAZE_D = 5000.0
F_BLEND, F_CUTOUT, F_TWOSIDED, F_ADD, F_NOREFLECT, F_WATER, F_SCROLL, F_NOFOG, F_MUL = 1, 2, 4, 8, 32, 256, 512, 1024, 2048
F_LMAP = 4096       # lightmapped (zone A)

def srgb2lin(c): return np.power(np.clip(c, 0, None), 2.2)
def lin2srgb(c): return np.power(np.clip(c, 0, 1), 1 / 2.2)
def aces(x): return np.clip(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0, 1)

def grade(lin):
    x = aces(lin * EXPOSURE)
    lum = (x @ np.array([0.2126, 0.7152, 0.0722]))[..., None]
    x = lum + (x - lum) * 1.04
    shadow = np.clip(1 - lum * 3, 0, 1); high = np.clip(lum * 2 - 1, 0, 1)
    x = x * (1 + shadow * np.array([-0.05, 0.0, 0.08]) + high * np.array([0.05, 0.01, -0.06]))   # teal shadows, warm highs
    x = x + 0.010 * shadow
    return lin2srgb(np.clip(x, 0, 1))

def sky_rgb(d):
    """Vectorised twin of sky() in tools/bake.c."""
    d = d / np.linalg.norm(d, axis=-1, keepdims=True); h = d[..., 1]
    sh = np.array([SUN[0], 0, SUN[2]]); sh /= np.linalg.norm(sh)
    dh = np.stack([d[..., 0], np.zeros_like(h), d[..., 2]], -1); dh /= np.maximum(np.linalg.norm(dh, axis=-1, keepdims=True), 1e-6)
    az = (0.5 + 0.5 * (dh @ sh)) ** 2
    hor = np.array([1.00, 0.60, 0.36]) * az[..., None] + np.array([0.52, 0.52, 0.70]) * (1 - az[..., None])
    t = np.clip(h, 0, None) ** 0.42
    c = hor * (1 - t[..., None]) + np.array([0.16, 0.30, 0.62]) * t[..., None]
    cs = d @ SUN
    c = c + np.array([1.0, 0.62, 0.30]) * (np.exp((cs - 1) * 10.0) * 1.6 + np.exp((cs - 1) * 180.0) * 6.0)[..., None]
    c = np.where((h < 0)[..., None], np.array([0.10, 0.10, 0.11]), c)
    return c * 0.55

def aerial(L, P):
    """Precomputed aerial perspective from the walkable area: extinction + direction-dependent in-scatter."""
    dv = P - VIEW; dist = np.linalg.norm(dv, axis=1)
    dirn = dv / np.maximum(dist[:, None], 1e-3)
    dirn[:, 1] = np.clip(dirn[:, 1], 0.015, 0.08)
    T = np.exp(-dist / HAZE_D)[:, None]
    Lin = sky_rgb(dirn) * 0.95
    return L * T + Lin * (1 - T)

def load_E(path):
    b = open(path, 'rb').read(); n = struct.unpack_from('<I', b, 4)[0]
    return np.frombuffer(b, '<f4', 3 * n, 8).reshape(n, 3).astype(np.float64)

# ---------------------------------------------------------------- lightmaps
Ea = load_E(os.path.join(B, 'out_a.bin')); Eb = load_E(os.path.join(B, 'out_b.bin'))
nlm = S['n_lm']; PAGE = S['PAGE']
Elm = Ea[:nlm]; Ev = np.zeros((len(m['P']), 3))
Ev[S['solid_v']] = Ea[nlm:]; Ev[S['fol_v']] = Eb
alb = srgb2lin(S['lm_alb'])
lmP = S['lmP']
L = alb * Elm / math.pi
depth = np.clip(-lmP[:, 1], 0, None)[:, None]
L = L * np.exp(-depth * np.array([0.9, 0.55, 0.45])) + np.array([0.004, 0.012, 0.014]) * (1 - np.exp(-depth * 0.8))   # seen through water
L = aerial(L, lmP)
lm_srgb = grade(L).reshape(-1, PAGE, PAGE, 3)
npages = lm_srgb.shape[0]

# ---------------------------------------------------------------- vertex colours
n = len(m['P']); cls = m['CL']; tex = m['TX']
VC = np.full((n, 4), 128.0)
avg = np.ones((n, 3))
for tid, name in TNAME.items():
    sel = tex == tid
    if sel.any(): avg[sel] = np.maximum(np.array(TEX[name]['avg']), 0.08)
lit = np.zeros(n, bool); lit[S['solid_v']] = True; lit[S['fol_v']] = True
Lv = srgb2lin(m['A'][lit]) * Ev[lit] / math.pi
Lv = aerial(Lv, m['P'][lit])
tgt = grade(Lv)
VC[lit, :3] = tgt / avg[lit] * 128
VC[:, 3] = m['AL'] * 128
# sky dome: colours are radiance; clouds / sun glow / mist: display-referred tints
sk = cls == 'sky'
VC[sk, :3] = grade(sky_rgb(m['P'][sk])) * 128
for c in ('clouds', 'sunglow', 'mist', 'wind'):
    s_ = cls == c; VC[s_, :3] = m['A'][s_] * 128
wd = cls == 'wind'; VC[wd, :3] = grade(m['A'][wd]) * 128
wt = cls == 'water'
VC[wt, :3] = m['A'][wt] / avg[wt] * 128
VC = np.clip(np.round(VC), 0, 255)

# underwater fade (shallow bed shows through, deeper water shows the reflection)
under = m['P'][:, 1] < 0.0
fade = np.clip(1 + m['P'][:, 1] / 1.6, 0.0, 1.0)

# ---------------------------------------------------------------- items -> chunks
ORDER = {'sky': 0, 'clouds': 1, 'sunglow': 2, 'world': 3, 'zoneA': 3, 'tree_near': 3, 'tree_far': 3, 'zoneA_detail': 4,
         'grass': 5, 'reeds': 5, 'treeline': 5, 'water': 6, 'wind': 6, 'mist': 7}
CELL = {'sky': 1e9, 'clouds': 1e9, 'sunglow': 1e9, 'mist': 1e9, 'world': 200.0, 'zoneA': 40.0, 'zoneA_detail': 40.0,
        'tree_near': 40.0, 'tree_far': 120.0, 'treeline': 400.0, 'grass': 14.0, 'reeds': 20.0, 'water': 120.0, 'wind': 160.0}
DIST = {'grass': (0, 48.0), 'reeds': (0, 110.0), 'tree_near': (0, 95.0)}
T = m['T']; tcls = cls[T[:, 0]]; ttex = tex[T[:, 0]]; tfl = m['FL'][T[:, 0]]
cent = m['P'][T].mean(1)
ZA = S['ZA']
def near_tree(x, z):
    return math.hypot(max(ZA['x0'] - x, 0, x - ZA['x1']), max(ZA['z0'] - z, 0, z - ZA['z1'])) < 45
groups = {}
for i in range(len(T)):
    c = tcls[i]; fl = int(tfl[i]); tx = int(ttex[i])
    if tx < 0: tx = NBASE + (-1 - tx); fl |= F_LMAP
    vy = m['P'][T[i], 1]
    if c in ('world', 'zoneA') and (vy < 0).any() and not (fl & F_BLEND): fl |= F_BLEND           # submerged base layer
    if c == 'zoneA_detail' and (vy < -0.3).all(): continue
    if c == 'world' and fl & F_BLEND and (vy < -1.4).all(): continue
    cell = CELL[c]
    if c == 'world':
        r_ = math.hypot(cent[i, 0], cent[i, 2] + 130); cell = 100.0 if r_ < 700 else (250.0 if r_ < 2000 else 800.0)
    mind, maxd = DIST.get(c, (0, 0))
    if c == 'tree_far':
        ox, oz = m['OB'][T[i, 0]]
        if near_tree(ox, oz): mind = 95.0; cell = 40.0
    key = (ORDER[c], c, int(math.floor(cent[i, 0] / cell)), int(math.floor(cent[i, 2] / cell)), mind, maxd)
    groups.setdefault(key, []).append((fl, tx, i))

CLSID = {c: i for i, c in enumerate(['sky', 'clouds', 'sunglow', 'world', 'zoneA', 'tree_near', 'tree_far', 'zoneA_detail', 'grass', 'reeds', 'water', 'mist', 'treeline', 'wind'])}
def pow2_scale(maxabs, limit=32000):
    e = math.floor(math.log2(limit / max(maxabs, 1e-6)))
    return 2.0 ** (-e)

chunks = []
for key in sorted(groups):
    items = groups[key]
    items.sort(key=lambda t: ((t[0] & (F_BLEND | F_CUTOUT | F_MUL)) != 0, t[0], t[1]))
    # split into <16000-vertex chunks
    start = 0
    while start < len(items):
        used = {}; subs = []; tl = []
        k = start
        while k < len(items) and len(used) < 15990:
            fl, tx, ti = items[k]
            for v in T[ti]:
                if v not in used: used[v] = len(used)
            if subs and subs[-1][0] == tx and subs[-1][1] == fl: subs[-1][3] += 1
            else: subs.append([tx, fl, len(tl) * 3, 1])
            tl.append([used[v] for v in T[ti]]); k += 1
        start = k
        vids = np.array(sorted(used, key=used.get))
        P = m['P'][vids]; UV = m['UV'][vids].copy(); C = VC[vids].copy()
        # per-submesh alpha overrides for submerged base layers
        tl = np.array(tl)
        for s in subs:
            if s[1] & F_BLEND and key[1] in ('world', 'zoneA'):
                tri = tl[s[2] // 3: s[2] // 3 + s[3]]
                vv = np.unique(tri)
                gv = vids[vv]
                if s[1] & F_LMAP or (m['AL'][gv] >= 0.999).all():
                    C[vv, 3] = np.round(128 * fade[gv])
                else:
                    C[vv, 3] = np.round(C[vv, 3] * fade[gv])
        lo, hi = P.min(0), P.max(0)
        ps = pow2_scale(np.abs(hi - lo).max() / 2 + 1.0)
        c = np.round((lo + hi) / 2 / ps) * ps
        uoff = np.floor(UV.mean(0))
        UV -= uoff
        us = pow2_scale(np.abs(UV).max() + 1.0, 30000)
        us = max(us, 1 / 256.0)
        r = float(np.linalg.norm(P - c, axis=1).max())
        fl0 = subs[0][1]
        if key[1] == 'tree_near': fl0 |= 0x10000
        if key[1] == 'tree_far' and key[4] > 0: fl0 |= 0x20000
        if key[1] in ('tree_near', 'tree_far', 'treeline', 'grass') and P[:, 1].min() > 14.0:
            for sb_ in subs: sb_[1] |= F_NOREFLECT                       # well above the water: not worth reflecting
            fl0 = subs[0][1] | (fl0 & 0x30000)
        chunks.append(dict(c=c, r=r, ps=ps, us=us, P=P, UV=UV, C=C, T=tl, subs=subs, mind=key[4], maxd=key[5], flags=fl0, cls=key[1]))

# ---------------------------------------------------------------- pack World v4
blob = bytearray(b'\0' * 256)
def align(n=16):
    while len(blob) % n: blob.append(0)
off = {}
align(); off['chunks'] = len(blob); blob += b'\0' * (64 * len(chunks))
align(); off['subs'] = len(blob); sb = []; nsub = 0
for ch in chunks:
    sb.append(nsub)
    for (tx, fl, i0, cnt) in ch['subs']: blob += struct.pack('<HHII4x', tx, fl, i0, cnt); nsub += 1
circs = [(x, z, r) for (x, z, r) in S['colliders'] if -130 < x < 130 and -260 < z < -40]
J = S['JETTY']
circs.append((J['x'] + 2.6, J['z1'] - 3.5, 1.2))
align(); off['circs'] = len(blob)
for cc in circs: blob += struct.pack('<4f', *cc, 0.0)
align(); off['hf'] = len(blob); blob += S['hf'].astype('<f4').tobytes()
align(); off['verts'] = len(blob)
vdt = np.dtype([('p', '<i2', 3), ('uv', '<i2', 2), ('c', 'u1', 4), ('pad', '<u2')])
vb = []; vt = 0
for ch in chunks:
    vb.append(vt)
    a = np.zeros(len(ch['P']), vdt)
    q = np.round((ch['P'] - ch['c']) / ch['ps']); assert np.abs(q).max() < 32767, ch['cls']
    a['p'] = q
    qu = np.round(ch['UV'] / ch['us']); assert np.abs(qu).max() < 32767, ch['cls']
    a['uv'] = qu; a['c'] = ch['C']
    blob += a.tobytes(); vt += len(ch['P'])
align(); off['idx'] = len(blob); ib = []; it = 0
for ch in chunks:
    ib.append(it); blob += ch['T'].astype('<u2').tobytes(); it += ch['T'].size
align(128)
for i, ch in enumerate(chunks):
    struct.pack_into('<4f6I2f2f2I', blob, off['chunks'] + i * 64, *ch['c'], ch['r'], vb[i], len(ch['P']), ib[i], len(ch['T']),
                     sb[i], len(ch['subs']), ch['mind'], ch['maxd'], ch['ps'], ch['us'], ch['flags'], CLSID.get(ch['cls'], 14))
HF = S['HF']
spawn = (J['x'], J['y'], J['z0'] + 3.0)
hdr = struct.pack('<4sIIIII', b'LAKE', 4, len(chunks), 0, len(circs), vt)
hdr += struct.pack('<Ifff', HF['n'], HF['x0'], HF['z0'], HF['cell'])
hdr += struct.pack('<3f3f', *spawn, *SUN)
hdr += struct.pack('<4f', J['x'] - J['w'] / 2 - 0.1, J['z0'] - 0.5, J['x'] + J['w'] / 2 + 0.1, J['z1'], )
hdr += struct.pack('<f', J['y'])
wv = m['P'][cls == 'water']
hdr += struct.pack('<4f', wv[:, 0].min(), wv[:, 2].min(), wv[:, 0].max(), wv[:, 2].max())
hdr += struct.pack('<8I', off['chunks'], off['circs'], off['hf'], off['verts'], off['idx'], it, off['subs'], nsub)
blob[:len(hdr)] = hdr
open(os.path.join(D, 'lake.bin'), 'wb').write(blob)

# ---------------------------------------------------------------- tex.bin (TEX4): base set + lightmap pages
def csm1(i): return (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1)
tb = bytearray(struct.pack('<4sII', b'TEX4', NBASE + npages, 128) + b'\0' * 4)
tb += open(os.path.join(B, 'tex_base.bin'), 'rb').read()
for i in range(npages):
    im = Image.fromarray((np.clip(lm_srgb[i], 0, 1) * 255 + 0.5).astype(np.uint8))
    qz = im.quantize(colors=256, method=Image.Quantize.MEDIANCUT, kmeans=4, dither=Image.Dither.FLOYDSTEINBERG)
    idx = np.asarray(qz, np.uint8); pal = np.array(qz.getpalette()[:768], np.uint8).reshape(-1, 3)
    if len(pal) < 256: pal = np.concatenate([pal, np.zeros((256 - len(pal), 3), np.uint8)])
    clut = np.zeros((256, 4), np.uint8)
    for k in range(256): clut[csm1(k), :3] = pal[k]; clut[csm1(k), 3] = 0x80
    a = pal[idx].reshape(-1, 3).mean(0) / 255
    tb += struct.pack('<12sIffff', ('lm%02d' % i).encode(), 2, 0.0, *[float(x) for x in a]) + clut.tobytes() + idx.tobytes()
open(os.path.join(D, 'tex.bin'), 'wb').write(tb)
atlas = Image.new('RGB', (5 * 128, 3 * 128))
for i in range(npages): atlas.paste(Image.fromarray((lm_srgb[i] * 255).astype(np.uint8)).transpose(Image.TRANSPOSE), ((i // 3) * 128, (2 - i % 3) * 128))
atlas.save(os.path.join(B, 'lightmaps.png'))
from collections import Counter
cc = Counter(ch['cls'] for ch in chunks)
print('lake.bin %d KB: %d chunks %s, %d subs, %d verts, %d tris | tex.bin %d KB (%d + %d lightmaps) exposure %.2f' %
      (len(blob) // 1024, len(chunks), dict(cc), nsub, vt, it // 3, len(tb) // 1024, NBASE, npages, EXPOSURE))
