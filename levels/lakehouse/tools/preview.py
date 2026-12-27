#!/usr/bin/env python3
"""Pictures of the finished level without the engine: preview.py [outdir] [--post] [--view name] [--cam x y z yaw pitch]"""
import json, os, sys
import numpy as np
from PIL import Image
import rawdump
from common import B
def load():
    d = np.load(os.path.join(B, 'scene.npz')); L = json.load(open(os.path.join(B, 'level.json'))); b = L['zones']['in']['boxes'][0]
    raw = os.path.join(B, 'scene.raw')
    if not os.path.exists(raw) or os.path.getmtime(raw) < os.path.getmtime(os.path.join(B, 'scene.npz')):
        rawdump.dump(raw, d['P'], d['UV'], d['C'], d['T'], d['TM'], d['TEX'], np.array([t['mips'] for t in L['textures']], np.uint8), L['materials'], L['portals'], L['floor_plane']['y'], [b[0], b[1], b[2], b[3], b[4], b[5]], d['TO'])
    return raw, L
if __name__ == '__main__':
    a = sys.argv[1:]; out = a[0] if a and not a[0].startswith('--') else os.path.join(B, 'shots'); os.makedirs(out, exist_ok=True); raw, L = load(); V = L['views']
    if '--view' in a: n = a[a.index('--view') + 1].split(','); V = [v for v in V if v['name'] in n]
    if '--cam' in a:
        V = []; i = 0
        while '--cam' in a[i:]: i = a.index('--cam', i) + 1; q = list(map(float, a[i:i + 5])); V.append(dict(name='cam%d' % len(V), pos=q[:3], yaw=q[3], pitch=q[4]))
    vf = os.path.join(out, 'views.txt'); rawdump.write_views(vf, V)
    print(rawdump.run(['shot', raw, vf, out] + (['post'] if '--post' in a else [])), end='')
    for v in V: p = os.path.join(out, v['name']); Image.open(p + '.ppm').save(p + '.png'); os.remove(p + '.ppm')
    if len(V) > 1:
        k = 2 if len(V) <= 4 else 3; W, Hh = 640, 448; im = Image.new('RGB', (k * W, (len(V) + k - 1) // k * Hh))
        for i, v in enumerate(V): im.paste(Image.open(os.path.join(out, v['name'] + '.png')), (i % k * W, i // k * Hh))
        im.save(os.path.join(out, 'sheet.png'))
