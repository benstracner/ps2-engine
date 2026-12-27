#!/usr/bin/env python3
"""Convert the data of the two old demos into the level contract (docs/ENGINE.md), as test levels for the engine.

  import_old.py lake engine/build/lake_src        import_old.py interior engine/build/interior_src
"""
import json, os, struct, sys
import numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
CLS = ['sky', 'clouds', 'sunglow', 'world', 'zoneA', 'tree_near', 'tree_far', 'zoneA_detail', 'grass', 'reeds', 'water', 'mist', 'treeline', 'wind', 'other']
SF = {1: 'blend', 2: 'cutout', 4: 'twosided', 8: 'add', 2048: 'mul'}
def csm1(i): return (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1)

def read_tex(path, levels):
    b = open(path, 'rb').read(); n = struct.unpack_from('<I', b, 4)[0]; p = 16; T = []; info = []
    sw = np.array([csm1(i) for i in range(256)])
    for _ in range(n):
        nm, fl, k, *_a = struct.unpack_from('<12sIffff', b, p); p += 32
        clut = np.frombuffer(b, np.uint8, 1024, p).reshape(256, 4)[sw]; p += 1024
        T.append(clut[np.frombuffer(b, np.uint8, 16384, p)].reshape(128, 128, 4))
        single = levels == 1 or fl & 2; p += 16384 if single else 21824
        info.append(dict(name=nm.rstrip(b'\0').decode(), mips=not single, alpha='cutout' if fl & 1 else 'blend' if fl & 4 else 'none'))
    return np.array(T), info

def clip_y(P, UV, C, tri):                    # keep y >= 0
    v = [np.concatenate([P[i], UV[i], C[i].astype(float)]) for i in tri]; o = []
    for i in range(3):
        a, b = v[i], v[(i + 1) % 3]
        if a[1] >= 0: o.append(a)
        if (a[1] >= 0) != (b[1] >= 0): m = a + (b - a) * (a[1] / (a[1] - b[1])); m[1] = 0; o.append(m)
    return o

class Out:
    def __init__(self): self.P = []; self.UV = []; self.C = []; self.T = []; self.TM = []; self.TO = []; self.n = 0; self.mats = []; self.mix = {}
    def mat(self, **k):
        key = json.dumps(k, sort_keys=True)
        if key not in self.mix: self.mix[key] = len(self.mats); self.mats.append(k)
        return self.mix[key]
    def add(self, P, UV, C, T, mat, anchor):
        self.P.append(P); self.UV.append(UV); self.C.append(C); self.T.append(np.asarray(T) + self.n); self.n += len(P)
        self.TM.append(np.full(len(T), mat)); self.TO.append(np.tile(anchor, (len(T), 1)))
    def save(self, d, J, TEX, **extra):
        os.makedirs(d, exist_ok=True); J['materials'] = self.mats; cat = np.concatenate
        np.savez(os.path.join(d, 'scene.npz'), P=cat(self.P).astype('f4'), UV=cat(self.UV).astype('f4'), C=cat(self.C).astype('u1'),
                 T=cat(self.T).astype('i4'), TM=cat(self.TM).astype('i4'), TO=cat(self.TO).astype('f4'), TEX=TEX, **extra)
        json.dump(J, open(os.path.join(d, 'level.json'), 'w'), indent=1)
        print('%s: %d triangles, %d vertices, %d materials' % (d, sum(len(t) for t in self.T), self.n, len(self.mats)))

def lake(d):
    b = open(os.path.join(ROOT, 'lake/data/lake.bin'), 'rb').read()
    nch, _, ncirc, _ = struct.unpack_from('<4I', b, 8); hn, hx, hz, hc = struct.unpack_from('<Ifff', b, 24)
    spawn = struct.unpack_from('<3f', b, 40); sun = struct.unpack_from('<3f', b, 52)
    jx0, jz0, jx1, jz1, jy, lx0, lz0, lx1, lz1 = struct.unpack_from('<9f', b, 64); oc, oci, ohf, ov, oi, _, os_, _ = struct.unpack_from('<8I', b, 100)
    TEX, tinfo = read_tex(os.path.join(ROOT, 'lake/data/tex.bin'), 5); O = Out()
    vdt = np.dtype([('p', '<i2', 3), ('uv', '<i2', 2), ('c', 'u1', 4), ('pad', '<u2')])
    ORDER = dict(sky=0, clouds=1, sunglow=2, world=3, zoneA=3, tree_near=3, tree_far=3, zoneA_detail=4, grass=5, reeds=5, treeline=5, water=6, wind=6, mist=7)
    for ci in range(nch):
        cx, cy, cz, r, vb, nv, ib, nt, sb, ns, mind, maxd, ps, us, cf, cl = struct.unpack_from('<4f6I2f2f2I', b, oc + ci * 64)
        cls = CLS[min(cl & 15, 14)]; v = np.frombuffer(b, vdt, nv, ov + vb * 18 if vdt.itemsize == 18 else ov + vb * 16)
        P = v['p'] * ps + np.array([cx, cy, cz]); UV = v['uv'] * us; idx = np.frombuffer(b, '<u2', nt * 3, oi + ib * 2).reshape(-1, 3)
        cell = 40.0 if cls in ('tree_near', 'tree_far') and (mind or maxd) else 0
        for si in range(ns):
            tx, fl, i0, cnt = struct.unpack_from('<HHII', b, os_ + (sb + si) * 16); T = idx[i0 // 3:i0 // 3 + cnt].astype(int)
            flags = [n for k, n in SF.items() if fl & k]
            if fl & 256: flags += ['water', 'scroll_water']
            elif fl & 512: flags.append('scroll_cloud' if fl & 1024 else 'scroll_mist')
            order = ORDER.get(cls, 3) * 4 + (2 if fl & 2048 else 1 if fl & 3 else 0)
            base = dict(name=cls, tex=tx, flags=flags, zone='out', order=order, cls=cls)
            anchor = np.floor(P[T].mean((0, 1))[[0, 2]] / cell) * cell + cell / 2 if cell else np.array([cx, cz])
            nomir = bool(fl & (32 | 256)) or cls == 'tree_near'; y = P[T][..., 1]; lod = dict(min_dist=mind, max_dist=maxd)
            above = (y >= 0).all(1); below = (y <= 0).all(1); same = not nomir and not (mind or maxd)
            def put(sel, passes, **kw):
                if sel.any():
                    vs, inv = np.unique(T[sel], return_inverse=True); O.add(P[vs], UV[vs], v['c'][vs], inv.reshape(-1, 3), O.mat(**base, passes=passes, **kw), anchor)
            if same: put(above, ['main', 'lake_mirror'], min_dist=0, max_dist=0); put(~above, ['main'], min_dist=0, max_dist=0)
            else: put(np.ones(len(T), bool), ['main'], **lod)
            if not nomir:
                if not same: put(above, ['lake_mirror'], min_dist=0, max_dist=maxd)       # reflections use the far tree at any distance
                for t in T[~above & ~below]:
                    p = clip_y(P, UV, v['c'], t)
                    if len(p) >= 3:
                        q = np.array(p); O.add(q[:, :3], q[:, 3:5], np.clip(np.round(q[:, 5:]), 0, 255), [(0, i, i + 1) for i in range(1, len(q) - 1)],
                                               O.mat(**base, passes=['lake_mirror'], min_dist=0, max_dist=maxd), anchor)
    HF = np.frombuffer(b, '<f4', hn * hn, ohf).reshape(hn, hn); circ = np.frombuffer(b, '<f4', ncirc * 4, oci).reshape(-1, 4)
    def ground(x, z): i = int((x - hx) / hc); j = int((z - hz) / hc); return float(HF[i, j])
    J = dict(textures=tinfo, spawn=dict(pos=list(spawn), yaw=float(np.arctan2(sun[0], sun[2]) + 0.05)), sun=dict(dir=sun, color=[1.0, 0.62, 0.35], energy=3.0), lake=dict(x0=lx0, z0=lz0, x1=lx1, z1=lz1),
             zones=dict(out=dict(gain=1.0)), portals=[], probes=[], fx={}, exposure=dict(out=2.4),
             collision=dict(heightfield=dict(x0=hx, z0=hz, cell=hc, nx=hn, nz=hn), floors=[dict(x0=jx0, z0=jz0, x1=jx1, z1=jz1, y0=jy, y1=jy, axis='x')], boxes=[],
                            cylinders=[[float(x), float(z), float(r), ground(x, z) - 1, ground(x, z) + 12 * float(r) / 0.45] for x, z, r, _ in circ], bounds=[-96, -196, 96, -60], min_ground=-0.25))
    def view(n, x, z, yaw, pitch, y=None):
        g = ground(x, z); g = max(g, jy) if jx0 < x < jx1 and jz0 < z < jz1 else g; return dict(name=n, pos=[x, (g + 1.65) if y is None else y, z], yaw=yaw, pitch=pitch)
    J['views'] = [view('a', -12, -95, -0.40, 0.02), view('b', -11.8, -112, -0.02, -0.02), view('c', 40, -150, 0.9, 0.0), view('d', -60, -120, -1.2, -0.05),
                  view('jetty_end', -12, -68, 2.9, -0.1), view('forest', 60, -180, -0.6, 0.05), view('down', -5, -104, 0.4, -0.7)]
    O.save(d, J, TEX, HF=HF)

def interior(d):
    b = open(os.path.join(ROOT, 'interior/data/room.bin'), 'rb').read(); h = struct.unpack_from('<4s7I2f3I2f3f3f10I', b, 0)
    nch, nrect, ncirc = h[2:5]; spawn, sun = h[15:18], h[18:21]; oc, orc, oci, _, _, ov, oi, _, osb, _ = h[21:31]
    TEX, tinfo = read_tex(os.path.join(ROOT, 'interior/data/tex.bin'), 1); O = Out()
    vdt = np.dtype([('p', '<i2', 3), ('uv', '<i2', 2), ('c', 'u1', 4), ('pad', '<u2')])
    for ci in range(nch):
        cx, cy, cz, r, vb, nv, ib, nt, sb, ns, mind, maxd = struct.unpack_from('<4f6I2f', b, oc + ci * 48)
        v = np.frombuffer(b, vdt, nv, ov + vb * 16); P = v['p'] / 64 + np.array([cx, cy, cz]); idx = np.frombuffer(b, '<u2', nt * 3, oi + ib * 2).reshape(-1, 3)
        for si in range(ns):
            tx, fl, i0, cnt = struct.unpack_from('<HHII', b, osb + (sb + si) * 16); T = idx[i0 // 3:i0 // 3 + cnt].astype(int); nm = tinfo[tx]['name']
            if nm == 'shaft': continue                                                       # drawn by the engine from fx.shafts
            flags = [n for k, n in SF.items() if fl & k] + (['floor'] if fl & 64 else []) + (['flicker'] if fl & 128 else [])
            vs, inv = np.unique(T, return_inverse=True); above = (P[T][..., 1] >= -0.01).all()
            O.add(P[vs], v['uv'][vs] / 256, v['c'][vs], inv.reshape(-1, 3), O.mat(name=nm, tex=tx, flags=flags, zone='in', passes=['main'] if fl & (32 | 8 | 64) or not above else ['main', 'floor_mirror'],
                  order=8 if fl & 8 else 4 if fl & 64 else 0, min_dist=0, max_dist=0, cls=nm), np.array([cx, cz]))
    fb = open(os.path.join(ROOT, 'interior/data/fx.bin'), 'rb').read(); n = struct.unpack_from('<I', fb, 4)[0]
    rect = np.frombuffer(b, '<f4', nrect * 4, orc).reshape(-1, 4)
    J = dict(textures=tinfo, spawn=dict(pos=[spawn[0], 0.0, spawn[2]], yaw=-2.55), sun=dict(dir=sun, color=[1, 0.85, 0.65], energy=5.0),
             zones={'in': dict(boxes=[[-3.6, -0.5, -2.9, 3.6, 4, 2.9]], gain=1.0), 'out': dict(gain=0.8)}, portals=[], probes=[], exposure={'in': 1.0},
             fx=dict(shafts=np.frombuffer(fb, '<f4', n * 24, 8).reshape(n, 8, 3).tolist(), fires=[]),
             collision=dict(floors=[dict(x0=-3.6, z0=-2.9, x1=3.6, z1=2.9, y0=0, y1=0, axis='x')], boxes=[[float(x0), 0, float(z0), float(x1), 1.2, float(z1)] for x0, z0, x1, z1 in rect], cylinders=[], bounds=[-3.5, -2.75, 3.5, 2.75]))
    J['views'] = [dict(name='room', pos=[spawn[0], 1.62, spawn[2]], yaw=-2.55, pitch=-0.12), dict(name='room_b', pos=[1.6, 1.62, 1.9], yaw=-2.55, pitch=-0.12), dict(name='room_floor', pos=[0, 1.62, 1.0], yaw=3.1, pitch=-0.5)]
    O.save(d, J, TEX)

if __name__ == '__main__':
    if len(sys.argv) != 3 or sys.argv[1] not in ('lake', 'interior'): sys.exit(__doc__)
    globals()[sys.argv[1]](sys.argv[2])
