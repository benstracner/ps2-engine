#!/usr/bin/env python3
"""Base texture set (tiled photo scans, procedural foliage, clouds, detail maps) -> build/base_tex.npz.
Copied from lake/tools/gen_textures.py; only the output format differs."""
import json, math, os, struct
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
SRC = os.path.join(ROOT, "textures_src"); B = os.path.join(ROOT, "build"); os.makedirs(B, exist_ok=True)
import texlib
SIZE = 128; LEVELS = 5; FY = 404.0
TEXF_CUTOUT, TEXF_SINGLE, TEXF_ALPHA = 1, 2, 4

texlib.SRC = SRC        # photo scans come from this project's folder
srgb2lin, lin2srgb, pfbm, pnoise = texlib.srgb2lin, texlib.lin2srgb, texlib.pfbm, texlib.pnoise
def smoothstep(a, b, x): t = np.clip((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t)

def proc_reeds(n=512):
    rng = np.random.default_rng(41)
    img = Image.new('RGBA', (n, n), (0, 0, 0, 0)); d = ImageDraw.Draw(img)
    for _ in range(70):
        bx = n * (0.1 + 0.8 * rng.random()); h = n * (0.55 + 0.45 * rng.random()); lean = (rng.random() - 0.5) * 0.35
        w = n * 0.007 * (0.7 + 0.6 * rng.random())
        pts_l = []; pts_r = []
        for k in range(10):
            t = k / 9; x = bx + lean * h * t * t; y = n - h * t; ww = w * (1 - 0.8 * t) + 0.6
            pts_l.append((x - ww, y)); pts_r.append((x + ww, y))
        g = np.array([0.36, 0.42, 0.16]) * (0.6 + 0.6 * rng.random())
        if rng.random() < 0.35: g = np.array([0.55, 0.48, 0.28]) * (0.7 + 0.5 * rng.random())     # dry stems
        d.polygon(pts_l + pts_r[::-1], fill=texlib.rgb8(g) + (255,))
        if rng.random() < 0.3:                                                                   # bulrush heads
            x = bx + lean * h * 0.8; y = n - h * 0.86
            d.ellipse([x - w * 1.6, y - n * 0.05, x + w * 1.6, y + n * 0.05], fill=(78, 52, 30, 255))
    return np.asarray(img, dtype=np.float64) / 255.0

def draw_spruce(d, rng, n, cx, top, half_w, wrap=0):
    """One side-on spruce: trunk + tiers of drooping needle sprays. top = y of the tip, half_w = base half width."""
    d.line([(cx, n), (cx, top)], fill=(60, 42, 28, 255), width=max(2, n // 90))
    tiers = 24
    hh = n * 0.96 - top
    for i in range(tiers):
        t = i / (tiers - 1)
        y = n * 0.96 - hh * t
        L = half_w * (1 - t) ** 0.9 + n * 0.02
        for side in (-1, 1):
            for k in range(3):
                Lk = L * (0.65 + 0.35 * rng.random())
                droop = hh * (0.03 + 0.06 * rng.random()) * (1 - 0.5 * t)
                for j, s in enumerate(np.linspace(0, 1, 10)):
                    px = cx + side * Lk * s; py = y - n * 0.01 + droop * s * s + (rng.random() - 0.5) * 2
                    for _ in range(3):
                        a = math.radians(90 + side * (35 + 40 * rng.random())) if rng.random() < 0.5 else math.radians(-90 + side * (35 + 40 * rng.random()))
                        nl = n * 0.024 * (1 - 0.4 * s) * (0.6 + 0.8 * rng.random())
                        lit = 0.6 + 0.6 * rng.random() * (0.5 + 0.5 * s)
                        c = np.array([0.07, 0.16, 0.07]) * lit
                        for off in ((0, -n, n) if wrap else (0,)):
                            d.line([(px + off, py), (px + off + math.cos(a) * nl, py + math.sin(a) * nl * 0.7)], fill=rgb8(c) + (255,), width=2)

def proc_treeline(n=512):
    """A horizontally tiling row of spruce silhouettes (forest edge strips)."""
    rng = np.random.default_rng(78)
    img = Image.new('RGBA', (n, n), (0, 0, 0, 0)); d = ImageDraw.Draw(img)
    xs = np.cumsum(rng.uniform(0.07, 0.13, 14)) * n; xs = xs[xs < n]
    for x in xs:
        top = n * rng.uniform(0.04, 0.38)
        draw_spruce(d, rng, n, x, top, n * rng.uniform(0.13, 0.19) * (n * 0.96 - top) / (n * 0.7), wrap=1)
    a = np.asarray(img, dtype=np.float64) / 255.0
    a[int(n * 0.86):, :, 3] = np.where(a[int(n * 0.86):, :, 3] > 0, 1, 1)          # solid foot: no gaps at the base
    a[int(n * 0.86):, :, :3] = np.where(a[int(n * 0.86):, :, 3:] > 0, a[int(n * 0.86):, :, :3], np.array([0.05, 0.10, 0.05]))
    return a

def proc_canopy(n=512):
    """Conifer forest seen from above / at a distance: lit crowns, dark gaps (tiles)."""
    rng = np.random.default_rng(79)
    img = np.zeros((n, n, 3)) + np.array([0.025, 0.05, 0.03])
    yy, xx = np.mgrid[0:n, 0:n]
    for _ in range(420):
        cx, cy = rng.random(2) * n; r = n * rng.uniform(0.035, 0.065)
        tone = np.array([0.06, 0.15, 0.065]) * rng.uniform(0.7, 1.3) + np.array([0.03, 0.02, 0.0]) * rng.random()
        for ox in (-n, 0, n):
            for oy in (-n, 0, n):
                dx = xx - (cx + ox); dy = yy - (cy + oy)
                if abs(cx + ox - n / 2) > n / 2 + r or abs(cy + oy - n / 2) > n / 2 + r: continue
                d2 = (dx * dx + dy * dy) / (r * r)
                m = d2 < 1
                if not m.any(): continue
                shade = np.clip(0.55 + 0.6 * (-(dx + dy) / (1.414 * r)), 0.2, 1.2) * (1 - 0.5 * d2)
                img[m] = tone * shade[m, None]
    img *= (0.8 + 0.4 * pfbm(n, 8, 3, 7))[..., None]
    lum = (img @ np.array([0.3, 0.59, 0.11]))[..., None]
    img = lum + (img - lum) * 0.25                 # nearly neutral: the hue comes from the vertex colours
    img = img.mean() + (img - img.mean()) * 0.5    # far away it must not sparkle
    img *= 0.36 / img.mean()                       # bright enough that vertex colours can light it without clamping
    return np.clip(img, 0, 1)

def proc_fargrass(n=512):
    """Neutral mottling for distant meadows and slopes: shrubs, scree patches, worn paths (mean ~0.5)."""
    rng = np.random.default_rng(81)
    a = pfbm(n, 8, 5, 82); b = pfbm(n, 32, 3, 83)
    v = 0.52 + 0.22 * (a - 0.5) * 2 + 0.10 * (b - 0.5) * 2
    yy, xx = np.mgrid[0:n, 0:n]
    for _ in range(260):                            # dark shrub clumps
        cx, cy = rng.random(2) * n; r = n * rng.uniform(0.006, 0.02)
        dx = (xx - cx + n / 2) % n - n / 2; dy = (yy - cy + n / 2) % n - n / 2
        v -= 0.22 * np.exp(-(dx * dx + dy * dy) / (r * r))
    v = np.clip(v, 0.1, 0.95)
    return np.stack([v, v * 0.99, v * 0.95], -1)

def proc_mtn(n=512):
    """Neutral grey mountain face: down-slope gullies and buttresses (vertical streaks), faint strata, cracks.
    Vertex colours carry rock / snow / haze; this only adds structure (mean 0.5)."""
    a = pfbm(n, 4, 5, 91)
    st = pfbm(n // 4, 8, 4, 93)                                   # 128 x 128, stretched 4x vertically -> gullies
    streak = np.tile(np.asarray(Image.fromarray(st.astype(np.float32), mode='F').resize((n // 4, n), Image.BICUBIC)), (1, 4))
    streak = np.roll(streak, 0, 0)
    fine = pfbm(n, 32, 3, 94)
    yy = np.mgrid[0:n, 0:n][0] / n
    strata = 0.5 + 0.5 * np.sin((yy * 9 + a * 0.6) * 2 * math.pi)
    v = 0.5 + 0.30 * (streak - 0.5) * 2 + 0.14 * (a - 0.5) * 2 + 0.06 * (strata - 0.5) + 0.10 * (fine - 0.5) * 2
    v = np.clip(v, 0.08, 0.95)
    return np.stack([v * 1.0, v * 0.98, v * 0.96], -1)

def proc_pine(n=512):
    """Side-on spruce silhouette for distant cross cards: trunk + ~22 tiers of drooping needle sprays."""
    rng = np.random.default_rng(77)
    img = Image.new('RGBA', (n, n), (0, 0, 0, 0)); d = ImageDraw.Draw(img)
    cx = n / 2
    d.line([(cx, n), (cx, n * 0.80)], fill=(60, 42, 28, 255), width=max(2, n // 80))
    tiers = 26
    for i in range(tiers):
        t = i / (tiers - 1)
        y = n * (0.94 - 0.90 * t)
        L = n * 0.47 * (1 - t) ** 0.9 + n * 0.03
        for side in (-1, 1):
            for k in range(3):
                Lk = L * (0.65 + 0.35 * rng.random())
                droop = n * (0.03 + 0.06 * rng.random()) * (1 - 0.5 * t)
                pts = []
                for s in np.linspace(0, 1, 12):
                    pts.append((cx + side * Lk * s, y - n * 0.012 + droop * s * s + (rng.random() - 0.5) * 2))
                for j, (px, py) in enumerate(pts):
                    s = j / 11
                    for _ in range(4):
                        a = math.radians(90 + side * (35 + 40 * rng.random())) if rng.random() < 0.5 else math.radians(-90 + side * (35 + 40 * rng.random()))
                        nl = n * 0.028 * (1 - 0.4 * s) * (0.6 + 0.8 * rng.random())
                        lit = 0.6 + 0.6 * rng.random() * (0.5 + 0.5 * s)
                        c = np.array([0.07, 0.16, 0.07]) * lit
                        d.line([(px, py), (px + math.cos(a) * nl, py + math.sin(a) * nl * 0.7)], fill=rgb8(c) + (255,), width=2)
    return np.asarray(img, dtype=np.float64) / 255.0

def rgb8(c): return texlib.rgb8(c)

def proc_ripples(n=512):
    a = pfbm(n, 4, 4, 51); b = pfbm(n, 16, 3, 52)
    v = 0.5 + 0.5 * np.sin((a * 2.2 + b * 0.6) * 12.0)
    v = 0.82 + 0.18 * v ** 3
    return np.clip(np.stack([v * 0.92, v * 0.97, v], -1), 0, 1)

def proc_clouds(n=512):
    a = pfbm(n, 3, 6, 61)
    streak = pfbm(n, 6, 4, 62)
    d = np.clip((a * 0.75 + streak * 0.25 - 0.48) * 3.2, 0, 1) ** 1.3
    return d

def proc_mist(n=256):
    a = pfbm(n, 3, 4, 71)
    return np.clip((a - 0.25) * 1.6, 0, 1) ** 1.5

def radial(n=128, p=2.0):
    yy, xx = np.mgrid[0:n, 0:n] / (n - 1)
    r = np.hypot(xx * 2 - 1, yy * 2 - 1)
    return np.clip(1 - r, 0, 1) ** p

def detail_from(src, scale_px=512):
    """High-pass grayscale detail (mean 1.0) from a photo scan."""
    im = Image.open(os.path.join(SRC, src + '.jpg')).convert('L').resize((scale_px, scale_px), Image.LANCZOS)
    a = np.asarray(im, dtype=np.float64) / 255
    low = np.asarray(Image.fromarray((a * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(24)), dtype=np.float64) / 255
    d = a / np.maximum(low, 0.05)
    d = 1 + (d - 1) * 1.9
    return np.clip(d / d.mean(), 0, 1.99)

# name: (kind, source, metres per repeat, LOD bias)
TEXTURES = [
    ('white',     'colour',   None,               1.0, 0.0),
    ('grass',     'colour',   'leafy_grass',      3.0, 0.4),
    ('pebble',    'colour',   'river_small_rocks', 2.5, 0.4),
    ('forest',    'colour',   'forest_ground_04', 4.0, 0.4),
    ('mrock',     'colour',   'aerial_rocks_02', 24.0, 0.3),
    ('snow',      'colour',   'snow_02',          8.0, 0.4),
    ('lichen',    'colour',   'lichen_rock',      2.0, 0.2),
    ('planks',    'colour',   'weathered_planks', 1.6, 0.2),
    ('bark',      'colour',   'pine_bark',        1.2, 0.2),
    ('water',     'colour',   '@ripples',         9.0, 0.6),
    ('fir_bough', 'cutout',   '@fir_bough',       2.0, 0.0),
    ('grass_tuft','cutout',   '@grass_tuft',      0.6, 0.0),
    ('flowers',   'cutout',   '@wildflowers',     0.6, 0.0),
    ('reeds',     'cutout',   '@reeds',           1.0, 0.0),
    ('clouds',    'alpha',    '@clouds',       2600.0, 0.0),
    ('mist',      'alpha',    '@mist',           90.0, 0.0),
    ('glow',      'additive', '@glow',            1.0, 0.0),
    ('flames',    'additive', '@flames',          1.0, 0.0),
    ('d_grass',   'detail',   'leafy_grass',      1.4, 0.4),
    ('d_pebble',  'detail',   'river_small_rocks', 1.2, 0.4),
    ('d_forest',  'detail',   'forest_ground_04', 1.8, 0.4),
    ('d_rock',    'detail',   'dry_riverbed_rock', 2.5, 0.4),
    ('pine_imp',  'cutout',   '@pine',            8.0, 0.0),
    ('canopy',    'colour',   '@canopy',         30.0, 0.3),
    ('treeline',  'cutout',   '@treeline',       40.0, 0.0),
    ('mtn',       'colour',   '@mtn',           260.0, 0.0),
    ('fargrass',  'colour',   '@fargrass',       60.0, 0.0),
]
CONTRAST = {'mrock': 0.5, 'rock': 0.8}
def proc_spruce_bough(n=512):
    """The spring fir bough re-coloured for late summer: dark blue-green needles, no light new growth."""
    a = texlib.proc_fir_bough(n).copy()
    rgb = a[..., :3]; lum = rgb @ np.array([0.3, 0.59, 0.11])
    wood = (rgb[..., 0] > rgb[..., 1] * 1.05)
    rng = np.random.default_rng(5)
    needle = lum[..., None] * np.array([0.55, 0.95, 0.60]) * 0.95 + np.array([0.0, 0.01, 0.0])
    needle = np.minimum(needle, np.array([0.10, 0.22, 0.12]) * (0.8 + 0.4 * rng.random(lum.shape))[..., None])
    a[..., :3] = np.where(wood[..., None], np.array([0.09, 0.08, 0.05]), needle)
    return a

def proc_flames(n):
    """A low, uneven wood fire seen from the front (additive): tongues of different height, ember light along the logs."""
    yy, xx = np.mgrid[0:n, 0:n] / (n - 1.0); y = 1 - yy; rng = np.random.default_rng(12); out = np.zeros((n, n, 3))
    wob = 0.030 * np.sin(y * 9 + xx * 5) + 0.018 * np.sin(y * 21 + 1.7 + xx * 11)
    heat = np.zeros((n, n))
    for cx, h, w in ((0.20, 0.34, 0.075), (0.31, 0.58, 0.085), (0.42, 0.46, 0.07), (0.52, 0.80, 0.10), (0.63, 0.55, 0.075), (0.72, 0.66, 0.08), (0.83, 0.32, 0.06)):
        t = np.clip(y / h, 0, 1); width = w * (0.55 + 1.2 * t) * (1 - t) ** 0.75 + 1e-4; lean = 0.05 * np.sin(cx * 17) * t ** 1.5
        d = (xx - cx - lean - wob * (0.4 + 2.2 * t)) / width; heat += np.exp(-d * d * 1.3) * (1 - t) ** 0.8 * (y < h) * smoothstep(0.0, 0.10, y + 0.02)
    lick = 0.72 + 0.56 * pfbm(n, 6, 3, 21); heat = np.clip(heat * lick, 0, 1.25)
    bed = np.exp(-((y - 0.05) / 0.055) ** 2) * smoothstep(0.03, 0.18, xx) * smoothstep(0.03, 0.18, 1 - xx) * np.clip(pfbm(n, 9, 3, 33) * 2.2 - 0.55, 0, 1)
    out += np.stack([np.clip(heat * 1.25, 0, 1), np.clip(heat - 0.12, 0, 1) ** 1.5 * 0.72, np.clip(heat - 0.55, 0, 1) ** 2 * 0.55], -1) * 0.85
    out += bed[..., None] * np.array([0.85, 0.26, 0.05]); edge = smoothstep(0.0, 0.06, xx) * smoothstep(0.0, 0.06, 1 - xx) * smoothstep(0.0, 0.05, yy)
    return np.clip(out * edge[..., None], 0, 1)

PROC = {'@fir': texlib.proc_fir, '@fir_bough': proc_spruce_bough, '@grass_tuft': texlib.proc_grass_tuft,
        '@wildflowers': texlib.proc_wildflowers, '@reeds': proc_reeds, '@ripples': proc_ripples, '@pine': proc_pine, '@canopy': proc_canopy, '@treeline': proc_treeline, '@mtn': proc_mtn, '@fargrass': proc_fargrass}

def main():
    """Writes build/base_tex.npz (n, 128, 128, 4; sRGB, alpha 128 = 1.0) and build/textures.json."""
    out = []; meta = {}
    for tid, (name, kind, src, scale, bias) in enumerate(TEXTURES):
        A = np.full((SIZE, SIZE), 128.0); alpha = 'none'; mips = True
        if kind == 'alpha':
            a = {'@clouds': proc_clouds, '@mist': proc_mist}[src]()
            A = texlib.resize_f(a, SIZE) * 128; rgb = np.ones((SIZE, SIZE, 3)); avg = (1, 1, 1); alpha = 'blend'
        elif kind == 'detail':
            d = texlib.resize_f(detail_from(src), SIZE); A = np.clip(d * 128, 0, 255); rgb = np.repeat(np.clip(d / 2, 0, 1)[..., None], 3, -1); avg = (1, 1, 1); alpha = 'blend'
        elif name == 'white': rgb = np.ones((SIZE, SIZE, 3)); avg = (1, 1, 1); mips = False
        elif src == '@flames': rgb = proc_flames(SIZE); avg = (1, 1, 1); mips = False
        elif kind == 'additive':
            g = radial(SIZE, 2.6) * 0.75 + radial(SIZE, 8.0) * 0.25; rgb = np.stack([g, g * 0.9, g * 0.75], -1); avg = (1, 1, 1); mips = False
        else:
            img = PROC[src]() if src.startswith('@') else texlib.load_source(src, CONTRAST.get(name, 1.0))
            l0 = texlib.build_levels(img)[0]; rgb = l0[..., :3]
            if l0.shape[-1] == 4: A = np.where(l0[..., 3] > 0.5, 128.0, 0.0); alpha = 'cutout'
            avg = rgb[A > 64].mean(0)
        if name in ('pine_imp', 'treeline', 'fir_bough'):       # nearly neutral and mid-bright: vertex colours carry hue and light
            lum = (rgb @ np.array([0.3, 0.59, 0.11]))[..., None]; rgb = lum + (rgb - lum) * (0.5 if name == 'fir_bough' else 0.2)
            rgb = np.clip(rgb * (0.40 / rgb[A > 64].mean()), 0, 1); avg = rgb[A > 64].mean(0)
        out.append(np.concatenate([np.clip(rgb, 0, 1) * 255, A[..., None]], -1).round().astype(np.uint8))
        meta[name] = dict(id=tid, kind=kind, scale=scale, alpha=alpha, mips=mips, avg=[float(x) for x in avg])
    np.savez(os.path.join(B, 'base_tex.npz'), T=np.stack(out))
    json.dump(meta, open(os.path.join(B, 'textures.json'), 'w'), indent=1)
    print('%d base textures' % len(out))

if __name__ == '__main__':
    main()
