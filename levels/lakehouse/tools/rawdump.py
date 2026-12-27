"""scene arrays -> build/*.raw for tools/preview.c, plus camera helpers."""
import json, os, struct, subprocess
import numpy as np
from common import B
FLAG = dict(blend=1, cutout=2, twosided=4, add=8, mul=16, water=32, floor=64, scroll_water=128, scroll_cloud=256, scroll_mist=512, flicker=1024)
PASS = dict(main=1, lake_mirror=2, floor_mirror=4)
def dump(path, P, UV, C, T, TM, TEX, mips, mats, portals, floor_y, room, TO=None):
    cls = sorted(set(m['cls'] for m in mats)); np_ = len(portals)
    if TO is None: TO = np.asarray(P, float)[np.asarray(T)].mean(1)[:, [0, 2]]          # LOD anchor per triangle
    with open(path, 'wb') as f:
        f.write(struct.pack('<8I', len(P), len(T), len(mats), len(TEX), np_, 0, 0, 0))
        for a, t in ((P, '<f4'), (UV, '<f4'), (C, 'u1'), (T, '<i4'), (TM, '<i4'), (TEX, 'u1'), (mips, 'u1'), (TO, '<f4')): f.write(np.ascontiguousarray(a, t).tobytes())
        for m in mats:
            f.write(struct.pack('<iIiiiffi', m['tex'], sum(FLAG[x] for x in m['flags']), 1 if m['zone'] == 'in' else 0, sum(PASS[x] for x in m['passes']), m['order'],
                                m.get('min_dist', 0), m.get('max_dist', 0), cls.index(m['cls'])))
        for p in portals: f.write(np.concatenate([np.array(p['corners'], float).ravel(), np.array(p['outward'], float)]).astype('<f4').tobytes())
        f.write(struct.pack('<f6fi', floor_y, *room, len(cls)))
        for c in cls: f.write(struct.pack('<24s', c.encode()))
def run(args, threads=5): return subprocess.run([os.path.join(B, 'preview')] + args, env=dict(os.environ, OMP_NUM_THREADS=str(threads)), check=True, capture_output=True, text=True).stdout
def write_views(path, views):
    with open(path, 'w') as f:
        for v in views: f.write('%s %.4f %.4f %.4f %.5f %.5f\n' % (v['name'], *v['pos'], v['yaw'], v['pitch']))
