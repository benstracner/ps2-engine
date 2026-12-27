"""Albedo images for the lightmapped faces: photo scans normalised to a target colour, and procedural pictures
(rug, book spines, painting: from interior/tools/compose.py; stacked firewood, deck boards, roof shakes: new)."""
import math, os
import numpy as np
from PIL import Image, ImageDraw, ImageFilter
from common import *

def pnoise(h, w, cells, seed):
    rng = np.random.default_rng(seed)
    g = rng.random((cells + 1, cells + 1))
    im = Image.fromarray((g * 255).astype(np.uint8)).resize((w, h), Image.BICUBIC)
    return np.asarray(im, dtype=np.float64) / 255

def proc_rug(W=1200, Hh=960):
    yy, xx = np.mgrid[0:Hh, 0:W]; u = xx / W; v = yy / Hh
    navy = np.array([0.10, 0.13, 0.24]); red = np.array([0.40, 0.10, 0.08]); cream = np.array([0.74, 0.67, 0.53])
    gold = np.array([0.62, 0.46, 0.20]); rust = np.array([0.52, 0.24, 0.12])
    img = np.zeros((Hh, W, 3)) + red
    # borders (distance to edge, in rug units)
    de = np.minimum(np.minimum(u, 1 - u) * 1.25, np.minimum(v, 1 - v))
    img[de < 0.135] = navy
    band = (de > 0.035) & (de < 0.105)
    patt = (np.sin(u * 2 * math.pi * 26) * np.sin(v * 2 * math.pi * 21) > 0.15)
    img[band & patt] = gold; img[band & ~patt] = navy * 1.4
    img[(de > 0.012) & (de < 0.022)] = cream; img[(de > 0.118) & (de < 0.13)] = cream
    # field lattice and central medallion
    cx, cy = (u - 0.5) * 1.25, v - 0.5
    lat = (np.abs(np.sin(cx * 18 + cy * 18)) < 0.12) | (np.abs(np.sin(cx * 18 - cy * 18)) < 0.12)
    field = de >= 0.135
    img[field & lat] = rust
    r = np.abs(cx) + np.abs(cy) * 1.3
    img[field & (r < 0.30)] = navy
    img[field & (r < 0.24)] = cream * 0.9
    img[field & (r < 0.18)] = red * 1.1
    img[field & (r < 0.09)] = gold
    img[field & (np.abs(r - 0.27) < 0.012)] = gold
    for (px, py) in ((-0.33, -0.26), (0.33, -0.26), (-0.33, 0.26), (0.33, 0.26)):
        rr = np.abs(cx - px) + np.abs(cy - py) * 1.3
        img[field & (rr < 0.08)] = navy; img[field & (rr < 0.045)] = gold
    # wool texture, wear and fringe-ends shading
    n = pnoise(Hh, W, 60, 1) * 0.5 + pnoise(Hh, W, 240, 2) * 0.5
    img *= (0.82 + 0.3 * n)[..., None]
    img *= (0.92 + 0.08 * np.sin(xx * 0.9))[..., None]          # weave
    wear = pnoise(Hh, W, 6, 3)
    img = img * (1 - 0.25 * (wear > 0.6)[..., None] * (wear - 0.6)[..., None] * 2.5) + cream * 0.15 * (wear > 0.7)[..., None]
    return np.clip(img, 0, 1)

def proc_books(W=1600, Hh=480, seed=7):
    """1 m of book spines (tiles horizontally); spines vary in height so tops show the shadowed shelf behind."""
    rng = np.random.default_rng(seed)
    cols = [(0.42, 0.08, 0.07), (0.12, 0.25, 0.15), (0.10, 0.14, 0.30), (0.36, 0.22, 0.10), (0.55, 0.42, 0.24),
            (0.15, 0.10, 0.08), (0.62, 0.55, 0.40), (0.30, 0.05, 0.12), (0.20, 0.30, 0.32), (0.50, 0.30, 0.12)]
    img = np.zeros((Hh, W, 3)) + 0.035
    x = 0
    while x < W:
        w = int(rng.uniform(0.022, 0.055) * W)
        c = np.array(cols[int(rng.integers(0, len(cols)))]) * rng.uniform(0.75, 1.15)
        top = int(rng.uniform(0.0, 0.28) * Hh)
        x1 = min(W, x + w)
        sp = img[top:, x:x1]
        sp[:] = c
        # rounded spine shading + leather/cloth grain
        prof = np.sin(np.linspace(0.15, math.pi - 0.15, x1 - x)) ** 0.6
        sp *= (0.62 + 0.38 * prof)[None, :, None]
        g = rng.random(sp.shape[:2]) * 0.08
        sp *= (0.96 + g)[..., None]
        # gilt bands and title label
        hh = Hh - top
        for fy in (0.10, 0.14, 0.86, 0.90):
            y = top + int(fy * hh); sp_ = img[y:y + max(2, hh // 90), x + 2:x1 - 2]
            sp_[:] = np.array([0.80, 0.62, 0.28]) * (0.7 + 0.3 * prof[2:x1 - x - 2][None, :, None] if x1 - x > 4 else 1)
        if rng.random() < 0.6:
            y0 = top + int(0.25 * hh); y1 = top + int(0.40 * hh)
            img[y0:y1, x + 3:x1 - 3] = c * 0.5 if rng.random() < 0.5 else np.array([0.62, 0.48, 0.22])
        img[top:, x:x + 1] *= 0.35                                     # gap shadow between books
        x = x1
    img = (img.mean(-1, keepdims=True) + (img - img.mean(-1, keepdims=True)) * 0.80) * 0.86       # old cloth and leather
    return np.clip(img, 0, 1)

def proc_bookside(W=256, Hh=256):
    yy, xx = np.mgrid[0:Hh, 0:W]
    pages = 0.80 + 0.06 * np.sin(yy * 2.1) + 0.04 * pnoise(Hh, W, 30, 9)
    img = np.stack([pages * 0.92, pages * 0.86, pages * 0.72], -1)
    return np.clip(img, 0, 1)

def proc_painting():
    im = Image.open(os.path.join(SRC, 'painting_src.png')).convert('RGB').resize((640, 448), Image.LANCZOS)
    im = im.filter(ImageFilter.ModeFilter(5)).filter(ImageFilter.SMOOTH_MORE)
    a = np.asarray(im, dtype=np.float64) / 255
    a = a * np.array([1.0, 0.96, 0.86]) * 0.95 + 0.07                     # aged varnish
    n = pnoise(a.shape[0], a.shape[1], 120, 4)
    a *= (0.92 + 0.12 * n)[..., None]
    return np.clip(a, 0, 1)


def proc_logs(n=512, seed=3):
    """Sawn ends of stacked firewood, one metre square, tiling."""
    rng = np.random.default_rng(seed); yy, xx = np.mgrid[0:n, 0:n].astype(float); img = np.zeros((n, n, 3)) + np.array([0.045, 0.035, 0.03])
    r0 = 0.074 * n; row = 0; y = 0.0; pitch = n / round(n / (r0 * 1.74)); step = n / round(n / (2 * r0))
    while y < n - 1:
        x = (row % 2) * step / 2
        while x < n + (row % 2) * step / 2 - 1:
            cx, cy = x + rng.normal(0, 3), y + rng.normal(0, 3); r = r0 * rng.uniform(0.86, 1.04); ex = rng.uniform(0.88, 1.0); a = rng.random() * 3.14
            tone = np.array([0.66, 0.52, 0.36]) * rng.uniform(0.62, 1.05) + np.array([0.0, 0.0, 0.02]); cut = rng.random() < 0.45; ca = rng.random() * 6.28
            dx = (xx - cx + n / 2) % n - n / 2; dy = (yy - cy + n / 2) % n - n / 2; u = dx * math.cos(a) + dy * math.sin(a); v = -dx * math.sin(a) + dy * math.cos(a)
            d = np.hypot(u, v / ex) / r
            if cut: d = np.maximum(d, (dx * math.cos(ca) + dy * math.sin(ca)) / (0.25 * r))        # split halves
            m = d < 1; ring = 0.90 + 0.10 * np.sin(np.hypot(u, v / ex) * 0.9 + 0.6 * np.sin(np.arctan2(v, u) * 3)); crack = np.abs(np.sin(np.arctan2(v, u) * 2.5 + a)) < 0.05
            c = tone[None, None] * ring[..., None] * np.where(crack & (d > 0.2), 0.6, 1.0)[..., None] * (1.05 - 0.25 * d ** 2)[..., None]
            c = np.where((d > 0.88)[..., None], np.array([0.17, 0.12, 0.085]), c); img = np.where(m[..., None], c, img); x += step
        y += pitch; row += 1
    return np.clip(img * (0.9 + 0.2 * rng.random((n, n)))[..., None], 0, 1)

PROC = {'@rug': proc_rug, '@books': proc_books, '@bookside': proc_bookside, '@painting': proc_painting, '@logs': proc_logs}
_cache = {}
def image(m):
    """Linear albedo image of a material, prefiltered to about two pixels per lightmap texel."""
    if m['name'] in _cache: return _cache[m['name']]
    if m['tex'] is None: r = srgb2lin(np.array(m['tint']))[None, None] * np.ones((2, 2, 3))
    elif m['tex'][0] == '@': r = srgb2lin(PROC[m['tex']]())
    else:
        px = max(32, int(m['scale'] * m['density'] * 2)); im = Image.open(os.path.join(SRC, m['tex'] + '.jpg')).convert('RGB').resize((px, px), Image.LANCZOS)
        r = srgb2lin(np.asarray(im, dtype=np.float64) / 255); r = r / r.reshape(-1, 3).mean(0) * srgb2lin(np.array(m['tint']))
    _cache[m['name']] = r; return r

def sample(img, x, y):
    """Bilinear, wrapped; x, y in pixels."""
    h, w = img.shape[:2]; x0 = np.floor(x).astype(int); y0 = np.floor(y).astype(int); fx = (x - x0)[..., None]; fy = (y - y0)[..., None]
    g = lambda a, b: img[b % h, a % w]
    return (g(x0, y0) * (1 - fx) + g(x0 + 1, y0) * fx) * (1 - fy) + (g(x0, y0 + 1) * (1 - fx) + g(x0 + 1, y0 + 1) * fx) * fy

def _rand(i, k): return _hash(np.asarray(i, float), np.full(np.shape(i), float(k)), 77)
from common import _hash

def albedo(m, f, s, t, P):
    """Linear albedo of face f at parameters (s, t); P = world positions."""
    img = image(m); h, w = img.shape[:2]; Lu, Lv = np.linalg.norm(f['u']), np.linalg.norm(f['v']); sc = m['scale']; mode = m['mode']
    if mode == 'fit': return sample(img, s * w - 0.5, (1 - t) * h - 0.5)
    if mode == 'fitv': return sample(img, (s * Lu / sc + f['uvoff'][0]) * w - 0.5, (1 - t) * h - 0.5)
    if f['zone'] == 'out' and mode in ('tile', 'tilerot'):      # world-anchored: neighbouring pieces line up
        a, b = P @ (f['u'] / Lu), P @ (f['v'] / Lv)
    else: uo = f.get('uvm', (0, 0)); a, b = s * Lu + uo[0], t * Lv + uo[1]
    if mode == 'tile': c = sample(img, (a / sc + f['uvoff'][0]) * w - 0.5, (-b / sc + f['uvoff'][1]) * h - 0.5)
    elif mode in ('grain', 'grainv'):        # single timbers: grain along the longer side, every piece cut from another spot
        if Lv > Lu: a, b = b, a
        k = float(np.floor(abs(np.dot(f['o'], [13.7, 7.1, 3.3])) * 10)); p_, q_ = a / sc + _rand(k, 1), b / sc + _rand(k, 2)
        if mode == 'grainv': p_, q_ = q_, p_       # photographs with upright grain
        c = sample(img, p_ * w - 0.5, q_ * h - 0.5)
        mean = img.reshape(-1, 3).mean(0); c = np.clip(mean + (c - mean) * 1.35, mean * 0.25, 1) * (0.85 + 0.3 * _rand(k, 3))
    elif mode == 'tilerot': c = sample(img, (b / sc) * w - 0.5, (a / sc) * h - 0.5)
    elif mode == 'siding':       # horizontal weatherboards, level all around the house
        a, b = P[..., 1], P @ (f['u'] / Lu); bw = m['board']; i = np.floor(a / bw); fr = a / bw - i; run = np.floor(b / 2.7 + _rand(i, 4)); k = i * 7 + run
        c = sample(img, (b / sc + _rand(k, 1)) * w, ((i * 0.377) % 1 + fr * bw / sc) * h); mean = img.reshape(-1, 3).mean(0); c = np.clip(mean + (c - mean) * 1.35, mean * 0.2, 1)
        c = c * (0.74 + 0.48 * _rand(k, 2))[..., None] * (1 + (_rand(k, 3)[..., None] - 0.5) * np.array([0.16, 0.0, -0.14]))
        butt = np.abs(b / 2.7 + _rand(i, 4) - run); butt = np.minimum(butt, 1 - butt) * 2.7
        c = c * (0.25 + 0.75 * smoothstep(0.0, 0.16, 1 - fr))[..., None] * (0.88 + 0.18 * (1 - fr))[..., None] * (0.4 + 0.6 * smoothstep(0.0, 0.02, butt))[..., None]     # shadow under the lap of the board above
    elif mode == 'boards':       # boards laid side by side along u, grain along v
        a, b = s * Lu, t * Lv; bw = m['board']; i = np.floor(a / bw); fr = a / bw - i
        c = sample(img, (b / sc + _rand(i, 1)) * w, ((i * 0.377) % 1 + fr * bw / sc) * h) * (0.70 + 0.55 * _rand(i, 2))[..., None]
        hue = _rand(i, 3)[..., None]; c = c * (1 + (hue - 0.5) * np.array([0.10, 0.0, -0.12]))
        g = np.minimum(fr, 1 - fr) * bw * m['density'] * f['dens']; c = c * (0.40 + 0.60 * smoothstep(0.1, 1.3, g))[..., None]
        if m['name'] == 'jdeck':
            wear = np.exp(-((b - Lv / 2) / 0.55) ** 2); c = c * (0.86 + 0.30 * wear)[..., None]
            moss = smoothstep(0.50, 0.72, fbm(P[..., 0] * 1.7, P[..., 2] * 0.9, 3, 91)) * (1 - wear) * 0.6; c = c * (1 - moss[..., None]) + c * np.array([0.75, 1.02, 0.50]) * moss[..., None]
            for nb in (0.16, Lv - 0.16): c = c * np.where((np.abs(b - nb) < 0.016) & (np.abs(fr - 0.5) * bw < 0.055) & (np.abs(fr - 0.5) * bw > 0.02), 0.45, 1.0)[..., None]
    elif mode == 'shakes':
        a, b = s * Lu, t * Lv; rh = 0.235; r = np.floor(b / rh); fv = b / rh - r; bw = m['board']; off = _rand(r, 5) * 3; i = np.floor(a / bw + off); fu = a / bw + off - i; k = i * 13 + r * 101
        c = sample(img, (b / sc + _rand(k, 1)) * w, (_rand(k, 4) + fu * bw / sc) * h) * (0.62 + 0.70 * _rand(k, 2))[..., None]
        c = c * (1 + (_rand(k, 3)[..., None] - 0.5) * np.array([0.16, 0.02, -0.16]))
        c = c * (0.40 + 0.60 * smoothstep(0.0, 0.22, 1 - fv))[..., None] * (0.55 + 0.45 * smoothstep(0.0, 0.10, np.minimum(fu, 1 - fu)))[..., None] * (1.10 - 0.18 * fv)[..., None]
        moss = smoothstep(0.52, 0.70, fbm(a * 0.8 + 3, b * 1.1, 3, 93) + 0.10 * (1 - t) - 0.03)[..., None] * 0.55
        c = c * (1 - moss) + np.array([0.060, 0.072, 0.022]) * (0.6 + 0.8 * _rand(k, 6))[..., None] * moss
    if m['age'] > 0 and mode != 'shakes':
        n1 = fbm(P[..., 0] * 0.9 + P[..., 2] * 0.9, P[..., 1] * 0.8, 3, 95); streak = vnoise((P[..., 0] + P[..., 2]) * 3.1, P[..., 1] * 0.35, 97)
        c = c * (1 + m['age'] * (0.42 * (n1 - 0.5) + 0.25 * (streak - 0.5)))[..., None]
        ag = np.clip(P[..., 1] - H(P[..., 0], P[..., 2]), 0, 5)
        damp = np.clip((1 - ag / (0.45 + 0.7 * n1)), 0, 1)[..., None] * m['age'] * 0.75
        c = c * (1 - damp) + c * np.array([0.55, 0.66, 0.36]) * damp
    if f['zone'] == 'out' and m['tex'] is None: pass
    return np.clip(c, 0, 1)
