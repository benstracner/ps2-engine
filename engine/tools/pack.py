#!/usr/bin/env python3
"""Pack a level (scene.npz + level.json, see docs/ENGINE.md) into one level.bin for the engine (engine/src/level.h).

  pack.py levels/lakehouse/build levels/lakehouse/data/level.bin

Geometry: triangles are grouped by material (and by LOD cell), split into tight clusters, and each cluster becomes one
VU1 batch: a triangle strip of at most 76 vertices with a per-vertex flag (+1/-1 winding, 0 = no triangle ends here), so
separate strips simply follow each other. The batch holds finished VIF codes and is sent by reference.
Textures: 128x128 PSMT8 with a CSM1 palette and mips down to 8x8.
"""
import glob, hashlib, json, math, os, struct, sys, time
for _v in ('OPENBLAS_NUM_THREADS', 'VECLIB_MAXIMUM_THREADS', 'OMP_NUM_THREADS'): os.environ.setdefault(_v, '1')   # we run one process per texture
from multiprocessing import Pool
import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
MAXV = 76
SIZE, LEVELS = 128, 5
FPIX = 400.0                          # focal length in pixels (mean of x and y), for the mip level constant
MF = dict(blend=1, cutout=2, twosided=4, add=8, mul=16, water=32, floor=64, scroll_water=128, scroll_cloud=256, scroll_mist=512, flicker=1024)
PASSBIT = dict(main=1, lake_mirror=2, floor_mirror=4)
SECT = 'mat group batch list0 list1 list2 tex portal zonebox floor box cyl grid probe shaft fire view hf prop vif texdata'.split()
VERSION = 3

# ------------------------------------------------------------------------------------------------ textures
def srgb2lin(c): return np.power(np.clip(c, 0, 1), 2.2)
def lin2srgb(c): return np.power(np.clip(c, 0, 1), 1 / 2.2)
def csm1(i): return (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1)

def halve(a): return (a[0::2, 0::2] + a[1::2, 0::2] + a[0::2, 1::2] + a[1::2, 1::2]) / 4

def mips(tex, alpha):
    """RGBA u8 (alpha 128 = 1) -> list of float RGBA levels in 0..1, filtered in linear light."""
    rgb = srgb2lin(tex[..., :3] / 255.0); a = np.clip(tex[..., 3] / 128.0, 0, 2)
    out = [np.concatenate([tex[..., :3] / 255.0, a[..., None]], -1)]
    pm = rgb * a[..., None] if alpha == 'cutout' else rgb
    cov = (a > 0.5).mean(); al = a
    for _ in range(1, LEVELS):
        pm = halve(pm); al = halve(al)
        if alpha != 'cutout': out.append(np.concatenate([lin2srgb(pm), al[..., None]], -1)); continue
        # cut-outs: keep the share of opaque texels constant, or foliage thins out with distance
        thr = float(np.quantile(al, 1 - cov)) if 0 < cov < 1 else 0.5
        mask = al >= max(thr, 0.02)
        col = pm / np.maximum(al, 1e-4)[..., None]
        if mask.any(): col[~mask & (al < 0.02)] = col[mask].mean(0)
        out.append(np.concatenate([lin2srgb(col), mask[..., None].astype(float)], -1))
    return out

def nearest(px, pal):                 # px (n,k), pal (m,k) -> index
    out = np.empty(len(px), np.uint8)
    for i in range(0, len(px), 4096):
        p = px[i:i + 4096]; out[i:i + 4096] = ((p * p).sum(1)[:, None] - 2 * p @ pal.T + (pal * pal).sum(1)[None]).argmin(1)
    return out

def median_cut(px, n):
    boxes = [px]
    while len(boxes) < n:
        k = max(range(len(boxes)), key=lambda i: np.ptp(boxes[i], 0).max() * len(boxes[i]) ** 0.5 if len(boxes[i]) > 1 else -1)
        b = boxes[k]; r = np.ptp(b, 0)
        if len(b) < 2 or r.max() == 0: break
        b = b[np.argsort(b[:, r.argmax()], kind='stable')]; h = len(b) // 2
        boxes[k:k + 1] = [b[:h], b[h:]]
    pal = np.array([b.mean(0) for b in boxes])
    for _ in range(4):
        ix = nearest(px, pal)
        cnt = np.bincount(ix, minlength=len(pal)); s = np.stack([np.bincount(ix, px[:, c], len(pal)) for c in range(px.shape[1])], -1)
        pal = np.where(cnt[:, None] > 0, s / np.maximum(cnt, 1)[:, None], pal)
    return pal

def dither(img, pal):                 # Floyd-Steinberg against a fixed palette through PIL (RGB only)
    p = Image.new('P', (1, 1)); fl = np.clip(np.round(pal[:, :3] * 255), 0, 255).astype(np.uint8)
    p.putpalette(np.concatenate([fl, np.repeat(fl[:1], 256 - len(fl), 0)]).tobytes())
    q = np.asarray(Image.fromarray(np.clip(np.round(img[..., :3] * 255), 0, 255).astype(np.uint8)).quantize(palette=p, dither=Image.Dither.FLOYDSTEINBERG))
    return np.where(q < len(pal), q, 0).astype(np.uint8)

def palettise(tex, alpha, mip):
    lv = mips(tex, alpha) if mip else [np.concatenate([tex[..., :3] / 255.0, tex[..., 3:] / 128.0], -1)]
    base = lv[0].reshape(-1, 4)
    if alpha == 'cutout':             # entry 0 = transparent, coloured like its surroundings for the bilinear filter
        op = base[:, 3] > 0.5; px = base[op][:, :3] if op.any() else base[:, :3]
        uq = np.unique(px, axis=0); pal = uq if len(uq) <= 255 else median_cut(px, 255)
        tr = base[~op][:, :3].mean(0) if (~op).any() else pal.mean(0)
        pal = np.concatenate([np.append(tr, 0.0)[None], np.concatenate([pal, np.ones((len(pal), 1))], 1)])
        idx = []
        for l in lv:
            q = nearest(l[..., :3].reshape(-1, 3), pal[1:, :3]).astype(int) + 1 if len(uq) <= 255 and l is lv[0] or l.shape[0] < 32 else dither(l, pal[1:]).reshape(-1).astype(int) + 1
            q[l[..., 3].reshape(-1) < 0.5] = 0; idx.append(q.astype(np.uint8).reshape(l.shape[:2]))
    else:
        px = base if alpha == 'blend' else np.concatenate([base[:, :3], np.ones((len(base), 1))], 1)
        uq = np.unique(px, axis=0); exact = len(uq) <= 256
        if exact and alpha == 'blend' and mip and len(uq) < 256:      # leave room for in-between mip values
            more = np.concatenate([l.reshape(-1, 4) for l in lv[1:]]); extra = median_cut(more, 256 - len(uq)); pal = np.concatenate([uq, extra])
        else: pal = uq if exact else median_cut(px, 256)
        idx = []
        for l in lv:
            f = l.reshape(-1, 4) if alpha == 'blend' else np.concatenate([l[..., :3].reshape(-1, 3), np.ones((l.shape[0] ** 2, 1))], 1)
            if alpha == 'blend' or l.shape[0] < 32 or (exact and l is lv[0]): idx.append(nearest(f, pal).reshape(l.shape[:2]))
            else: idx.append(dither(l, pal))
    clut = np.zeros((256, 4), np.uint8)
    for i in range(min(256, len(pal))):
        clut[csm1(i), :3] = np.clip(np.round(pal[i, :3] * 255), 0, 255); clut[csm1(i), 3] = np.clip(np.round(pal[i, 3] * 128), 0, 255)
    return b''.join(np.ascontiguousarray(i).tobytes() for i in idx) + clut.tobytes()

CACHE = os.path.join(HERE, '..', 'build', 'texcache')      # results by content: repacking after a geometry change is quick
def palettise_job(a):
    with open(__file__, 'rb') as f: h = hashlib.sha1(f.read().split(b'def radial(p):')[0].split(b'# ---')[1])
    h.update(a[0].tobytes() + repr(a[1:]).encode()); path = os.path.join(CACHE, h.hexdigest())
    if os.path.exists(path):
        with open(path, 'rb') as f: return f.read()
    d = palettise(*a); os.makedirs(CACHE, exist_ok=True); tmp = '%s.%d' % (path, os.getpid())
    with open(tmp, 'wb') as f: f.write(d)
    os.replace(tmp, path); return d

def radial(p):
    yy, xx = np.mgrid[0:SIZE, 0:SIZE] / (SIZE - 1); r = np.hypot(xx * 2 - 1, yy * 2 - 1); return np.clip(1 - r, 0, 1) ** p, xx, yy

def fx_textures():
    """Glow, sparkle and light-shaft textures of the two demos (additive, so no alpha)."""
    g, xx, yy = radial(2.6); g = g * 0.75 + radial(8.0)[0] * 0.25
    out = {'fx_glow': np.stack([g, g * 0.9, g * 0.75], -1)}
    cx, cy = np.abs(xx * 2 - 1), np.abs(yy * 2 - 1)
    star = np.clip(1 - cx * 9, 0, 1) * np.clip(1 - cy, 0, 1) + np.clip(1 - cy * 9, 0, 1) * np.clip(1 - cx, 0, 1)
    s = np.clip(radial(3.0)[0] + star * 0.5, 0, 1); out['fx_sparkle'] = np.stack([s, s * 0.92, s * 0.8], -1)
    rng = np.random.default_rng(5); n = rng.random(16); t = xx * 16; i = t.astype(int) % 16; f = t - np.floor(t); f = f * f * (3 - 2 * f)
    a = np.clip(1 - np.abs(xx * 2 - 1), 0, 1) ** 0.6 * (0.75 + 0.25 * (n[i] * (1 - f) + n[(i + 1) % 16] * f))
    out['fx_shaft'] = np.stack([a, a * 0.86, a * 0.62], -1)
    return {k: np.concatenate([np.clip(v * 255 + 0.5, 0, 255).astype(np.uint8), np.full((SIZE, SIZE, 1), 128, np.uint8)], -1) for k, v in out.items()}

# ------------------------------------------------------------------------------------------------ strips
def stripify(tris):
    """Greedy strips over a small triangle list. Returns [(vertex, flag)]. Winding goes into the flag, so a strip may
    continue over any shared edge; repeating one vertex turns a corner and is cheaper than a restart."""
    edges = {}
    for t, (a, b, c) in enumerate(tris):
        for e in ((a, b), (b, c), (c, a)): edges.setdefault(e if e[0] < e[1] else (e[1], e[0]), []).append(t)
    used = [False] * len(tris); left = len(tris); out = []
    def flag(t, x, y, z):
        a, b, c = tris[t]; return 1 if (x, y, z) in ((a, b, c), (b, c, a), (c, a, b)) else -1
    def find(x, y, taken):
        for t in edges.get((x, y) if x < y else (y, x), ()):
            if not used[t] and t not in taken: return t
        return -1
    def grow(t, x, y, z):
        s = [(x, 0), (y, 0), (z, flag(t, x, y, z))]; taken = {t}; p, q, r = x, y, z
        while True:
            n = find(q, r, taken)
            if n < 0:
                n = find(p, r, taken)
                if n < 0: return s, taken
                s.append((p, 0)); q, r = r, p                 # turn: ... p q r p, the next triangle uses edge r-p
            a = [v for v in tris[n] if v != q and v != r]
            if len(a) != 1: taken.add(n); continue            # degenerate triangle: drop it
            s.append((a[0], flag(n, q, r, a[0]))); taken.add(n); p, q, r = q, r, a[0]
    def degree(t):
        a, b, c = tris[t]; return sum(1 for e in ((a, b), (b, c), (c, a)) for o in edges[e if e[0] < e[1] else (e[1], e[0])] if o != t and not used[o])
    while left:
        t = min((degree(t), t) for t in range(len(tris)) if not used[t])[1]
        a, b, c = tris[t]
        if a == b or b == c or a == c: used[t] = True; left -= 1; continue
        s, tk = max((grow(t, *o) for o in ((a, b, c), (b, c, a), (c, a, b))), key=lambda r: len(r[1]) * 2.2 - len(r[0]))
        out += s
        for k in tk: used[k] = True
        left -= len(tk)
    return out

def snap_step(d):                     # position grid by distance from the walkable area: neighbours must agree, or seams open
    return np.where(d < 60, 1 / 1024, np.where(d < 160, 1 / 256, np.where(d < 700, 1 / 64, np.where(d < 2500, 1 / 16, 0.5))))

def pow2_up(x): return 2.0 ** math.ceil(math.log2(x))

class Packer:
    def __init__(self, src):
        self.src = src; self.J = json.load(open(os.path.join(src, 'level.json'))); self.Z = np.load(os.path.join(src, 'scene.npz'))
        self.vif = bytearray(); self.batches = []; self.groups = []; self.mats = []; self.lists = [[], [], []]; self.stat = dict(verts=0, tris=0)

    def geometry(self):
        J, Z = self.J, self.Z; P = Z['P'].astype(np.float64); UV = Z['UV'].astype(np.float64); C = Z['C']; T = Z['T']; TM = Z['TM']
        ctr = np.array(J['spawn']['pos'], float); step = snap_step(np.linalg.norm((P - ctr)[:, [0, 2]], axis=1))
        P = np.round(P / step[:, None]) * step[:, None]
        self.P, self.UV, self.C, self.step = P, UV, C, step
        e1 = P[T[:, 1]] - P[T[:, 0]]; e2 = P[T[:, 2]] - P[T[:, 0]]; area = np.linalg.norm(np.cross(e1, e2), axis=1)
        d1 = UV[T[:, 1]] - UV[T[:, 0]]; d2 = UV[T[:, 2]] - UV[T[:, 0]]; uva = np.abs(d1[:, 0] * d2[:, 1] - d1[:, 1] * d2[:, 0])
        dens = np.log2(np.sqrt(np.maximum(uva, 1e-12) * SIZE * SIZE / np.maximum(area, 1e-9)) / FPIX)
        keep = area > 1e-9
        anchor = Z['TO'] if 'TO' in Z else None
        cent = P[T].mean(1)
        for mi, m in enumerate(J['materials']):
            sel = np.where((TM == mi) & keep)[0]
            if not len(sel): continue
            fl = 0; self.cur = m.get('cls', m['name'])
            for f in m['flags']: fl |= MF[f]
            tx = J['textures'][m['tex']]; bias = tx.get('lod_bias', 0.2 if tx['alpha'] == 'none' else 0.0)
            # one mip constant per material; triangles much denser or coarser than its median get a copy of the material
            med = self.wmedian(dens[sel], area[sel]); bk = np.round((dens[sel] - med) / 1.5).astype(int) if tx['mips'] else np.zeros(len(sel), int)
            for b in np.unique(bk):
                if (bk == b).sum() < 40: bk[bk == b] = 0
            for b in np.unique(bk):
                s = sel[bk == b]; k = self.wmedian(dens[s], area[s]) + bias if tx['mips'] else 0.0
                mid = len(self.mats)
                self.mats.append((m['tex'], fl, 1 if m['zone'] == 'in' else 0, sum(PASSBIT[p] for p in m['passes']), m.get('order', 0), 0, k, mi))
                lod = m.get('min_dist', 0) > 0 or m.get('max_dist', 0) > 0
                first = len(self.groups)
                if lod:               # near and far versions of an object must switch together: same anchor or same grid cell
                    a = anchor[s] if anchor is not None else np.floor(cent[s][:, [0, 2]] / 16.0) * 16.0 + 8.0
                    ak, inv = np.unique(np.round(a, 2), axis=0, return_inverse=True); inv = inv.reshape(-1)
                    for q in range(len(ak)): self.cluster(s[inv == q], mid, ak[q], m)
                else: self.cluster(s, mid, None, m)
                for g in range(first, len(self.groups)):
                    for p in range(3):
                        if self.mats[mid][3] & (1 << p): self.lists[p].append((m.get('order', 0), fl & (MF['blend'] | MF['add'] | MF['mul']), m['tex'], mid, g))

    @staticmethod
    def wmedian(x, w):
        o = np.argsort(x); c = np.cumsum(w[o]); return float(x[o][np.searchsorted(c, c[-1] / 2)])

    def cluster(self, sel, mid, anchor, m):
        T = self.Z['T']; tris = T[sel]; cent = self.P[tris].mean(1)
        # weld identical vertices so strips can cross exporter splits
        vid = np.unique(tris); key = np.concatenate([self.P[vid], np.round(self.UV[vid] * 4096), self.C[vid]], 1)
        _, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True); rep = vid[first]; mp = dict(zip(vid.tolist(), rep[inv.reshape(-1)].tolist()))
        tl = [tuple(mp[v] for v in t) for t in tris.tolist()]
        # kd order, then cut the list into runs that just fit a batch. A run may not straddle a kd split much larger than
        # itself, so clusters stay tight.
        order = []; lvl = []
        def kd(ix, big):
            if len(ix) <= 12: order.extend(ix.tolist()); lvl.extend([big] + [0] * (len(ix) - 1)); return
            c = cent[ix]; ax = np.ptp(c, 0).argmax(); o = ix[np.argsort(c[:, ax], kind='stable')]; h = len(o) // 2
            kd(o[:h], big); kd(o[h:], len(ix))
        kd(np.arange(len(sel)), len(sel)); leaves = []; i = 0; est = 40
        while i < len(order):
            def fit(n): s = stripify([tl[t] for t in order[i:i + n]]); return s if len(s) <= MAXV else None
            lim = next((k - i for k in range(i + 20, min(i + MAXV, len(order))) if lvl[k] > 400), len(order) - i)
            n = min(est, lim); s = fit(n)
            while s is None: n = max(1, int(n * 0.88)); s = fit(n)
            while n < lim and len(s) < MAXV - 5:
                w = min(lim, n + max(1, int((MAXV - len(s)) * n / max(len(s), 1) * 0.9))); q = fit(w)
                if q is None: break
                n, s = w, q
            if s: leaves.append((order[i:i + n], s))
            i += n; est = n
        for i in range(0, len(leaves), 8):                       # kd order: neighbours in the list are neighbours in space
            part = leaves[i:i + 8]; b0 = len(self.batches)
            for ix, s in part: self.batch(s, len(ix))
            pv = self.P[np.unique([v for _, s in part for v, _ in s])]; c = (pv.min(0) + pv.max(0)) / 2; r = np.linalg.norm(pv - c, axis=1).max() * 1.0001 + 1e-3
            a = anchor if anchor is not None else c[[0, 2]]
            self.groups.append((*c, r, a[0], a[1], m.get('min_dist', 0) ** 2, m.get('max_dist', 0) ** 2, b0, len(part), mid, sum(len(ix) for ix, _ in part)))

    def batch(self, strip, ntri):
        v = np.array([s[0] for s in strip]); f = np.array([s[1] for s in strip]); n = len(v)
        P = self.P[v]; lo, hi = P.min(0), P.max(0)
        ps = max(float(self.step[v].min()), pow2_up(max((hi - lo).max() / 2 / 32000, 1e-9)))
        c = np.round((lo + hi) / 2 / ps) * ps; q = np.round((P - c) / ps); assert np.abs(q).max() <= 32767
        r = float(np.linalg.norm(P - c, axis=1).max()) * 1.0001 + 1e-3
        uv = self.UV[v]; uv = uv - np.floor(uv.mean(0)); us = max(pow2_up(max(np.abs(uv).max(), 1e-6) / 32000), 1 / 4096); uq = np.clip(np.round(uv / us), -32768, 32767)
        U = lambda vnvl, num, addr, usn=0: ((0x60 | vnvl) << 24) | (num << 16) | 0x8000 | (usn << 14) | addr
        CYC = lambda cl, wl: (1 << 24) | (wl << 8) | cl
        b = struct.pack('<4I', 0, 0, CYC(1, 1), U(0xC, 2, 0)) + struct.pack('<4f', *c, us) + struct.pack('<3fI', ps, ps, ps, n | 0x8000)
        b += struct.pack('<4I', CYC(3, 1), 0, 0, U(0xD, n, 2)) + np.concatenate([q, f[:, None]], 1).astype('<i2').tobytes()
        b += struct.pack('<I', U(0x5, n, 3)) + uq.astype('<i2').tobytes()
        b += struct.pack('<I', U(0xE, n, 4, 1)) + self.C[v].tobytes() + struct.pack('<2I', CYC(1, 1), 0x17 << 24)
        b += b'\0' * (-len(b) % 16)
        self.batches.append((*c, r, len(self.vif) // 16, len(b) // 16, n, ntri)); self.vif += b
        self.stat['verts'] += n; self.stat['tris'] += ntri; c_ = self.stat.setdefault('cls', {}).setdefault(self.cur, [0, 0, 0, []]); c_[0] += 1; c_[1] += n; c_[2] += ntri; c_[3].append(r)

    def textures(self):
        J = self.J; recs = []; blob = bytearray(); names = set(); jobs = []
        def add(name, tex, alpha, mip): names.add(name); jobs.append((name, np.asarray(tex), alpha, mip))
        for i, t in enumerate(J['textures']): add(t['name'], self.Z['TEX'][i], t.get('alpha', 'none'), t.get('mips', True))
        for name, tex in fx_textures().items():
            if name not in names: add(name, tex, 'none', True)
        for f in sorted(glob.glob(os.path.join(HERE, 'chr', 'out', '*.png'))):
            im = Image.open(f).convert('RGBA'); im = im.resize((SIZE, SIZE), Image.LANCZOS) if im.size != (SIZE, SIZE) else im
            a = np.array(im); au = a[..., 3].copy(); alpha = 'none' if au.min() > 250 or (au.min() >= 128 and au.max() == 128) else 'blend'
            if au.max() > 128: a[..., 3] = np.round(au * 128 / 255)
            add(os.path.splitext(os.path.basename(f))[0], a, alpha, True)
        with Pool() as pool: data = pool.map(palettise_job, [j[1:] for j in jobs], chunksize=2)
        for (name, _, alpha, mip), d in zip(jobs, data):
            assert len(d) % 16 == 0; recs.append((name.encode()[:15], 0 if alpha == 'none' else 1, len(blob), LEVELS if mip else 1, 0)); blob.extend(d)
        return recs, bytes(blob)

    def write(self, path):
        J, Z = self.J, self.Z; t0 = time.time(); self.geometry(); t1 = time.time(); trec, tdat = self.textures()
        S = {}; A = lambda dt, rows: np.array(rows, np.dtype(dt)) if len(rows) else np.zeros(0, np.dtype(dt))
        S['mat'] = A([('t', '<i2'), ('f', '<u2'), ('z', 'u1'), ('p', 'u1'), ('o', 'i1'), ('x', 'u1'), ('k', '<f4'), ('c', '<u4')], self.mats)
        S['group'] = A([('a', '<f4', 8), ('b', '<u4', 4)], [(g[:8], g[8:]) for g in self.groups])
        S['batch'] = A([('a', '<f4', 4), ('b', '<u4', 4)], [(b[:4], b[4:]) for b in self.batches])
        for p in range(3): S['list%d' % p] = np.array([x[-1] for x in sorted(self.lists[p])], '<u2')
        S['tex'] = A([('n', 'S16'), ('u', '<u4', 4)], [(t[0], t[1:]) for t in trec])
        def portal(p):
            q = np.array(p['corners'], float); return np.concatenate([q.reshape(-1), p['outward'], q.mean(0), [0, 0]])
        S['portal'] = np.array([portal(p) for p in J.get('portals', [])], '<f4')
        col = J.get('collision', {}); zn = J.get('zones', {})
        S['zonebox'] = np.array(zn.get('in', {}).get('boxes', []), '<f4')
        S['floor'] = A([('a', '<f4', 6), ('b', '<u4', 2)], [([f['x0'], f['z0'], f['x1'], f['z1'], f['y0'], f['y1']], [int(f.get('axis', 'x') == 'z'), 0]) for f in col.get('floors', [])])
        S['box'] = np.array(col.get('boxes', []), '<f4'); S['cyl'] = np.array(col.get('cylinders', []), '<f4')
        S['grid'] = A([('z', '<u4'), ('a', '<f4', 6), ('b', '<u4', 5)], [(int(g['zone'] in ('in', 1)), [g[k] for k in ('x0', 'y0', 'z0', 'dx', 'dy', 'dz')], [g['nx'], g['ny'], g['nz'], g['first'], 0]) for g in J.get('probes', [])])
        S['probe'] = (Z['PR'] if 'PR' in Z else np.zeros((0, 13))).astype('<f4')
        fx = J.get('fx', {}); S['shaft'] = np.array(fx.get('shafts', []), '<f4').reshape(-1, 24)
        S['fire'] = np.array([[*f['pos'], f['w'], f['h']] for f in fx.get('fires', [])], '<f4').reshape(-1, 5)
        sp = J['spawn']; views = J.get('views') or [dict(name='spawn', pos=[sp['pos'][0], sp['pos'][1] + 1.65, sp['pos'][2]], yaw=sp['yaw'], pitch=0.0)]
        S['view'] = A([('n', 'S16'), ('a', '<f4', 5)], [(v['name'].encode()[:15], [*v['pos'], v['yaw'], v['pitch']]) for v in views])
        kinds = {'dummy': 1}; S['prop'] = A([('a', '<f4', 4), ('k', '<u4')], [([*p['pos'], p.get('yaw', 0.0)], kinds[p['kind']]) for p in J.get('props', [])])
        hf = col.get('heightfield') or dict(x0=-1e4, z0=-1e4, cell=2e4, nx=2, nz=2); S['hf'] = Z['HF'].astype('<f4') if 'HF' in Z else np.full((2, 2), -1e4, '<f4')
        S['vif'] = np.frombuffer(bytes(self.vif), np.uint8).reshape(-1, 16); S['texdata'] = np.frombuffer(tdat, np.uint8)
        fl = [i for i, m in enumerate(J['materials']) if 'floor' in m['flags']]; ft = np.isin(Z['TM'], fl)
        floor_y = J['floor_plane']['y'] if 'floor_plane' in J else float(np.median(self.P[Z['T'][ft]][..., 1])) if ft.any() else 0.0
        big = 1e6; sun = J['sun']; lake = J.get('lake') or dict(x0=0, z0=0, x1=0, z1=0); ex = J.get('exposure', {})
        gain = lambda z: float(zn.get(z, {}).get('gain', 1.0)); expo = lambda z: float(ex.get(z, 1.0))
        d = np.array(sun['dir'], float); d /= np.linalg.norm(d)
        hdr = struct.pack('<3f f 3f f 3f f', *sp['pos'], sp['yaw'], *d, sun.get('energy', 1.0), *sun.get('color', [1, 1, 1]), floor_y)
        hdr += struct.pack('<4f 4f 4f f', lake['x0'], lake['z0'], lake['x1'], lake['z1'], gain('out'), gain('in'), expo('out'), expo('in'), *col.get('bounds', [-big, -big, big, big]), col.get('min_ground', -big))
        own = [any(m.get('cls') == 'shaft' for m in J['materials']), any('flicker' in m['flags'] for m in J['materials'])]
        hdr += struct.pack('<3f4I', hf['x0'], hf['z0'], hf['cell'], hf['nx'], hf['nz'], *own)
        zi = J.get('zones', {}).get('in', {}); hdr += struct.pack('<4f', *zi.get('view_center', [0, 0]), zi.get('max_view_dist', 0), 0)
        ofs = 16 + len(hdr) + 8 * len(SECT); body = bytearray(); tab = b''
        for s in SECT:
            al = 128 if s in ('vif', 'texdata') else 16
            body += b'\0' * (-(ofs + len(body)) % al); tab += struct.pack('<2I', len(S[s]), ofs + len(body)); body += S[s].tobytes()
        body += b'\0' * (-(ofs + len(body)) % 128)
        out = struct.pack('<4s3I', b'LVL1', VERSION, ofs + len(body), 0) + hdr + tab + body
        os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True); open(path, 'wb').write(out)
        st = self.stat
        print('%s: %d KB (geometry %d KB, %d textures %d KB) | %d tris in %d batches (%.1f tris, %.1f verts each; %.2f verts per tri), %d groups, %d materials | %.1f s + %.1f s' % (
            path, len(out) // 1024, len(self.vif) // 1024, len(trec), len(tdat) // 1024, st['tris'], len(self.batches), st['tris'] / max(1, len(self.batches)),
            st['verts'] / max(1, len(self.batches)), st['verts'] / max(1, st['tris']), len(self.groups), len(self.mats), t1 - t0, time.time() - t1))

if __name__ == '__main__' and len(sys.argv) == 3 and os.environ.get('PACK_STATS'):
    p = Packer(sys.argv[1]); p.write(sys.argv[2])
    for k, v in sorted(p.stat['cls'].items()): print('  %-14s %5d batches %6d tris  %.1f verts, %.1f tris per batch, radius %.1f median %.1f max' % (k, v[0], v[2], v[1] / v[0], v[2] / v[0], np.median(v[3]), max(v[3])))
elif __name__ == '__main__':
    if len(sys.argv) != 3: sys.exit(__doc__)
    Packer(sys.argv[1]).write(sys.argv[2])
