#!/usr/bin/env python3
"""Export runtime geometry for the interior: data/room.bin (alpine World format v3) + data/fx.bin (shaft volumes).

Submesh flags (shared with src/world.h):
  SUB_BLEND 1 (floor: vertex alpha set per frame from a Fresnel term)   SUB_ADD 8 (additive, no depth write)
  SUB_NOREFLECT 32 (excluded from the mirrored floor-reflection pass)   SUB_FLOOR 64
"""
import json, math, os, struct
import numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
B = os.path.join(ROOT, 'build'); D = os.path.join(ROOT, 'data')
PAGE = 128
SUB_BLEND, SUB_CUTOUT, SUB_TWOSIDED, SUB_ADD, SUB_NOREFLECT, SUB_FLOOR = 1, 2, 4, 8, 32, 64

meta = json.load(open(os.path.join(B, 'scene.json')))
pages = json.load(open(os.path.join(B, 'pages.json')))
PID = {n: i for i, n in enumerate(pages['names'])}
FACES, TILES = meta['faces'], meta['tiles']
R = meta['room']; SUN = np.array(meta['sun']); LD = -SUN

items = []      # (page, flags, verts[(x,y,z,u,v,r,g,b,a)], tris[(i,j,k)], key(centre))

def quad_grid(o, u, v, uv00, uv10, uv01, nu, nv, page, flags, alpha=0x80, rgb=(0x80, 0x80, 0x80), alphas=None):
    o = np.asarray(o, float); u = np.asarray(u, float); v = np.asarray(v, float)
    uv00 = np.asarray(uv00, float); du = np.asarray(uv10, float) - uv00; dv = np.asarray(uv01, float) - uv00
    V = []; T = []
    for j in range(nv + 1):
        for i in range(nu + 1):
            s, t = i / nu, j / nv
            p = o + u * s + v * t; q = uv00 + du * s + dv * t
            a = alpha if alphas is None else alphas(s, t)
            V.append((p[0], p[1], p[2], q[0], q[1], rgb[0], rgb[1], rgb[2], a))
    for j in range(nv):
        for i in range(nu):
            a = j * (nu + 1) + i; b = a + 1; c = a + nu + 2; d = a + nu + 1
            T += [(a, b, c), (a, c, d)]
    items.append((page, flags, V, T, o + u * 0.5 + v * 0.5))

# ---------------------------------------------------------------- lightmapped surfaces
for t in TILES:
    f = FACES[t['face']]
    o = np.array(f['o']); u = np.array(f['u']); v = np.array(f['v'])
    s0, s1, t0, t1 = t['s0'] / t['nu'], t['s1'] / t['nu'], t['t0'] / t['nv'], t['t1'] / t['nv']
    po = o + u * s0 + v * t0; pu = u * (s1 - s0); pv = v * (t1 - t0)
    w = t['s1'] - t['s0']; h = t['t1'] - t['t0']
    uv00 = ((t['px']) / PAGE, (t['py']) / PAGE); uv10 = ((t['px'] + w) / PAGE, t['py'] / PAGE); uv01 = (t['px'] / PAGE, (t['py'] + h) / PAGE)
    flags = 0
    area = np.linalg.norm(np.cross(pu, pv))
    if 'floor' in f['flags']:
        flags = SUB_BLEND | SUB_FLOOR | SUB_NOREFLECT
        nu = max(1, int(math.ceil(np.linalg.norm(pu) / 0.5))); nv = max(1, int(math.ceil(np.linalg.norm(pv) / 0.5)))
    else:
        nu = nv = 1
        if 'rug' in f['flags'] or area < 0.004: flags |= SUB_NOREFLECT
    quad_grid(po, pu, pv, uv00, uv10, uv01, nu, nv, t['page'], flags)

# ---------------------------------------------------------------- exterior backdrops (unlit, beyond the windows)
zb = R['z0'] - R['wall'] - 7.0
quad_grid([-7.0, -2.0, zb], [7.0, 0, 0], [0, 7.0, 0], (0, 1), (1, 1), (0, 0), 1, 1, PID['back_s0'], SUB_NOREFLECT)
quad_grid([0.0, -2.0, zb], [7.0, 0, 0], [0, 7.0, 0], (0, 1), (1, 1), (0, 0), 1, 1, PID['back_s1'], SUB_NOREFLECT)
xb = R['x0'] - R['wall'] - 6.0
quad_grid([xb, -1.5, 4.5], [0, 0, -6.5], [0, 6.5, 0], (0, 1), (1, 1), (0, 0), 1, 1, PID['back_w'], SUB_NOREFLECT)

# ---------------------------------------------------------------- light shafts (one prism per glass pane)
shafts = []
for w in meta['windows']:
    g = np.array(w['glass']); U = np.array(w['u']); V = np.array(w['v']); out = np.array(w['out'])
    if np.dot(SUN, out) <= 0.05: continue
    mull = 0.06 / np.linalg.norm(U); tr = 0.62; trw = 0.06 / np.linalg.norm(V)
    for (a0, a1) in ((0.06, 0.5 - mull / 2), (0.5 + mull / 2, 0.94)):
        for (b0, b1) in ((0.05, tr - trw / 2), (tr + trw / 2, 0.95)):
            Q = [g + U * a0 + V * b0, g + U * a1 + V * b0, g + U * a1 + V * b1, g + U * a0 + V * b1]
            # extrude along the light direction to the floor
            ends = [q + LD * (q[1] / -LD[1]) for q in Q]
            shafts.append([q.tolist() for q in Q] + [e.tolist() for e in ends])
            for k in range(4):
                qa, qb = Q[k], Q[(k + 1) % 4]; ea, eb = ends[k], ends[(k + 1) % 4]
                V_ = []
                for (p, uu, vv, al) in ((qa, 0, 0, 24), (qb, 1, 0, 24), (eb, 1, 1, 8), (ea, 0, 1, 8)):
                    V_.append((p[0], p[1], p[2], uu, vv, 0x80, 0x80, 0x80, al))
                items.append((PID['shaft'], SUB_ADD | SUB_TWOSIDED | SUB_NOREFLECT, V_, [(0, 1, 2), (0, 2, 3)], (qa + eb) / 2))

# ---------------------------------------------------------------- window glow (bloom stand-in)
for w in meta['windows']:
    inner = np.array(w['inner']); U = np.array(w['u']); V = np.array(w['v']); out = np.array(w['out'])
    c = inner + U * 0.5 + V * 0.5 - out * 0.04
    gu = U * 1.9; gv = V * 1.6
    o = c - gu / 2 - gv / 2
    if np.dot(np.cross(gu, gv), -out) < 0: o, gu = o + gu, -gu
    quad_grid(o, gu, gv, (0, 0), (1, 0), (0, 1), 1, 1, PID['glow'], SUB_ADD | SUB_NOREFLECT, alpha=40)

# ---------------------------------------------------------------- fire glow (flickers at runtime)
SUB_FLICKER = 128
for f in meta.get('fire', []):
    c = np.array(f['c']); w, h = f['w'] * 1.3, f['h'] * 1.2
    quad_grid(c + np.array([0, -h / 2, -w / 2]), [0, 0, w], [0, h, 0], (0, 0), (1, 0), (0, 1), 1, 1, PID['glow'],
              SUB_ADD | SUB_NOREFLECT | SUB_FLICKER, alpha=120, rgb=(0x80, 0x50, 0x22))

# ---------------------------------------------------------------- pack into World v3
CELL = 2.0
groups = {}
for it in items:
    order = 2 if it[1] & SUB_ADD else (1 if it[1] & SUB_FLOOR else 0)     # opaque, then floor, then additive
    key = (order, int(math.floor(it[4][0] / CELL)), int(math.floor(it[4][2] / CELL)), it[1] & SUB_FLICKER)
    groups.setdefault(key, []).append(it)
chunks = []
for key, its in sorted(groups.items(), key=lambda kv: kv[0]):
    its.sort(key=lambda it: (it[1], it[0]))
    P = []; T = []; subs = []
    for it in its:
        base = len(P)
        if subs and subs[-1][0] == it[0] and subs[-1][1] == it[1]: subs[-1][3] += len(it[3])
        else: subs.append([it[0], it[1], len(T) * 3, len(it[3])])
        P += it[2]; T += [(a + base, b + base, c + base) for (a, b, c) in it[3]]
    P = np.array(P, dtype=np.float64); T = np.array(T, dtype=np.int64)
    assert len(P) < 16000
    c = np.round((P[:, :3].min(0) + P[:, :3].max(0)) / 2 * 64) / 64     # centre on the 1/64 m grid: crack-free quantisation
    r = float(np.linalg.norm(P[:, :3] - c, axis=1).max())
    chunks.append(dict(P=P, T=T, subs=subs, c=c, r=r))

blob = bytearray(b'\0' * 256)
def align(n=16):
    while len(blob) % n: blob.append(0)
off = {}
align(); off['chunks'] = len(blob); blob += b'\0' * (48 * len(chunks))
align(); off['subs'] = len(blob)
sb = []; nsub = 0
for ch in chunks:
    sb.append(nsub)
    for (pg, fl, i0, n) in ch['subs']: blob += struct.pack('<HHII4x', pg, fl, i0, n); nsub += 1
rects = [(-1.6 - 0.75, -2.75, -1.6 + 0.75, -2.75 + 0.85), (-3.35, 2.75 - 0.48, 1.35, 2.75), (3.5 - 0.62, 0.3 - 0.95, 3.5, 0.3 + 0.95),
         (2.1 - 0.48, 1.15 - 0.46, 2.1 + 0.48, 1.15 + 0.5), (0.3 - 0.6, 0.2 - 0.34, 0.3 + 0.6, 0.2 + 0.34), (-1.5 - 0.3, -1.7 - 0.3, -1.5 + 0.3, -1.7 + 0.3)]
circs = [(-2.9, -0.6, 0.28)]
align(); off['rects'] = len(blob)
for rc in rects: blob += struct.pack('<4f', *rc)
align(); off['circs'] = len(blob)
for cc in circs: blob += struct.pack('<4f', *cc, 0.0)
align(); off['hf'] = len(blob); blob += np.zeros(4, '<f4').tobytes()
align(); off['shade'] = len(blob); blob += bytes([255] * 4)
align(); off['verts'] = len(blob)
vb = []; vt = 0
vdt = np.dtype([('p', '<i2', 3), ('uv', '<i2', 2), ('c', 'u1', 4), ('pad', '<u2')])
for ch in chunks:
    vb.append(vt)
    arr = np.zeros(len(ch['P']), vdt)
    arr['p'] = np.round((ch['P'][:, :3] - ch['c']) * 64); arr['uv'] = np.round(ch['P'][:, 3:5] * 256)
    arr['c'] = ch['P'][:, 5:9]
    blob += arr.tobytes(); vt += len(ch['P'])
align(); off['idx'] = len(blob)
ib = []; it_ = 0
for ch in chunks:
    ib.append(it_); blob += ch['T'].astype('<u2').tobytes(); it_ += ch['T'].size
align(128)
for i, ch in enumerate(chunks):
    struct.pack_into('<4f6I2f', blob, off['chunks'] + i * 48, *ch['c'], ch['r'], vb[i], len(ch['P']), ib[i], len(ch['T']), sb[i], len(ch['subs']), 0.0, 0.0)
spawn = (1.6, 0.0, 1.9)
hdr = struct.pack('<4sIIIII', b'ALPN', 3, len(chunks), len(rects), len(circs), vt)
hdr += struct.pack('<IIffI', 2, 2, -100.0, 200.0, 0)
hdr += struct.pack('<IIff', 2, 0, -100.0, 200.0)
hdr += struct.pack('<3f3f', *spawn, *SUN)
hdr += struct.pack('<8I', off['chunks'], off['rects'], off['circs'], off['hf'], off['shade'], off['verts'], off['idx'], it_)
hdr += struct.pack('<2I', off['subs'], nsub)
blob[:len(hdr)] = hdr
open(os.path.join(D, 'room.bin'), 'wb').write(blob)

# shaft prisms for the dust particles
fx = bytearray(struct.pack('<4sI', b'SHF1', len(shafts)))
for s in shafts:
    for p in s: fx += struct.pack('<3f', *p)
open(os.path.join(D, 'fx.bin'), 'wb').write(fx)
print('room.bin %d KB: %d chunks, %d submeshes, %d verts, %d tris; %d shafts' % (len(blob) // 1024, len(chunks), nsub, vt, it_ // 3, len(shafts)))
