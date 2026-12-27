#!/usr/bin/env python3
"""Compose the final baked textures and export runtime data.

  colour = tonemap(exposure * albedo * E / pi + emission)   per lightmap texel
  -> ACES filmic curve, gentle split-tone grade, sRGB, Floyd-Steinberg palettisation per 128x128 page

Albedo comes from Poly Haven scans (normalised so their average equals the material tint) or procedural
images (rug, book spines, painting). Also exports the exterior backdrop, effect textures (light shaft, dust,
window glow) and the runtime geometry (data/room.bin, alpine World format v3 with interior flags).
"""
import json, math, os, struct
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
B = os.path.join(ROOT, 'build'); D = os.path.join(ROOT, 'data'); os.makedirs(D, exist_ok=True)
SRC = os.path.join(ROOT, 'textures_src'); ASSETS = os.path.join(ROOT, 'assets')
PAGE = 128; PAD = 2
EXPOSURE = 3.3

meta = json.load(open(os.path.join(B, 'scene.json')))
FACES, TILES, MATS = meta['faces'], meta['tiles'], meta['mats']
SUN = np.array(meta['sun'])

def srgb2lin(c): return np.power(np.clip(c, 0, None), 2.2)
def lin2srgb(c): return np.power(np.clip(c, 0, 1), 1 / 2.2)

# ---------------------------------------------------------------- lightmap
def load_light(path):
    b = open(path, 'rb').read()
    assert b[:4] == b'LMP1'
    npg, pg = struct.unpack_from('<2I', b, 4)
    n = npg * pg * pg
    E = np.frombuffer(b, '<f4', n * 3, 12).reshape(npg, pg, pg, 3)
    Ed = np.frombuffer(b, '<f4', n * 3, 12 + n * 12).reshape(npg, pg, pg, 3)
    mask = np.frombuffer(b, 'u1', n, 12 + n * 24).reshape(npg, pg, pg)
    return E, Ed, mask

# ---------------------------------------------------------------- procedural albedo images (sRGB)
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
    return np.clip(img, 0, 1)

def proc_bookside(W=256, Hh=256):
    yy, xx = np.mgrid[0:Hh, 0:W]
    pages = 0.80 + 0.06 * np.sin(yy * 2.1) + 0.04 * pnoise(Hh, W, 30, 9)
    img = np.stack([pages * 0.92, pages * 0.86, pages * 0.72], -1)
    return np.clip(img, 0, 1)

def proc_painting():
    im = Image.open(os.path.join(ASSETS, 'painting_src.png')).convert('RGB').resize((640, 448), Image.LANCZOS)
    im = im.filter(ImageFilter.ModeFilter(5)).filter(ImageFilter.SMOOTH_MORE)
    a = np.asarray(im, dtype=np.float64) / 255
    a = a * np.array([1.0, 0.96, 0.86]) * 0.95 + 0.07                     # aged varnish
    n = pnoise(a.shape[0], a.shape[1], 120, 4)
    a *= (0.92 + 0.12 * n)[..., None]
    return np.clip(a, 0, 1)

PROC = {'@rug': (proc_rug, 'fit'), '@books': (proc_books, 'fitv'), '@bookside': (proc_bookside, 'tile'), '@painting': (proc_painting, 'fit')}

# ---------------------------------------------------------------- albedo samplers
_cache = {}
def albedo_image(mname):
    """Linear albedo image + mapping mode + metres per repeat."""
    if mname in _cache: return _cache[mname]
    m = MATS[mname]
    if m['tex'] is None:
        res = (srgb2lin(np.array(m['albedo']))[None, None, :] * np.ones((2, 2, 3)), 'tile', 1.0)
    elif m['tex'].startswith('@'):
        fn, mode = PROC[m['tex']]
        res = (srgb2lin(fn()), mode, m['scale'])
    else:
        im = Image.open(os.path.join(SRC, m['tex'] + '.jpg')).convert('RGB')
        # prefilter to ~2 px per lightmap texel
        px = max(32, int(m['scale'] * m['density'] * 2))
        im = im.resize((px, px), Image.LANCZOS)
        lin = srgb2lin(np.asarray(im, dtype=np.float64) / 255)
        lin = lin / lin.reshape(-1, 3).mean(0) * srgb2lin(np.array(m['tint']))
        res = (lin, 'tile', m['scale'])
    _cache[mname] = res
    return res

def sample(img, x, y):
    """Bilinear, wrapped; x, y in pixels."""
    h, w = img.shape[:2]
    x0 = np.floor(x).astype(int); y0 = np.floor(y).astype(int); fx = (x - x0)[..., None]; fy = (y - y0)[..., None]
    def g(xx, yy): return img[yy % h, xx % w]
    return (g(x0, y0) * (1 - fx) + g(x0 + 1, y0) * fx) * (1 - fy) + (g(x0, y0 + 1) * (1 - fx) + g(x0 + 1, y0 + 1) * fx) * fy

# ---------------------------------------------------------------- tonemapping and grade
def aces(x):
    return np.clip(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0, 1)

def grade(lin_hdr):
    x = aces(lin_hdr * EXPOSURE)
    lum = (x @ np.array([0.2126, 0.7152, 0.0722]))[..., None]
    x = lum + (x - lum) * 1.08                                       # a touch more saturation
    shadow = np.clip(1 - lum * 3, 0, 1); high = np.clip(lum * 2 - 1, 0, 1)
    x = x * (1 + shadow * np.array([-0.04, 0.0, 0.07]) + high * np.array([0.04, 0.01, -0.05]))
    x = x + 0.012 * shadow                                            # lifted blacks (filmic toe)
    return lin2srgb(np.clip(x, 0, 1))

# ---------------------------------------------------------------- compose pages
def compose(light_path):
    E, Ed, mask = load_light(light_path)
    npg = E.shape[0]
    pages = np.zeros((npg, PAGE, PAGE, 3))
    for t in TILES:
        f = FACES[t['face']]; m = MATS[f['mat']]
        w = t['s1'] - t['s0']; h = t['t1'] - t['t0']
        jj, ii = np.mgrid[-PAD:h + PAD, -PAD:w + PAD]
        s = np.clip((t['s0'] + ii + 0.5) / t['nu'], 0.5 / t['nu'], 1 - 0.5 / t['nu'])
        tt = np.clip((t['t0'] + jj + 0.5) / t['nv'], 0.5 / t['nv'], 1 - 0.5 / t['nv'])
        Lu = np.linalg.norm(f['u']); Lv = np.linalg.norm(f['v'])
        img, mode, sc = albedo_image(f['mat'])
        H_, W_ = img.shape[:2]
        if mode == 'fit':
            X = s * W_; Y = (1 - tt) * H_
        elif mode == 'fitv':
            X = (s * Lu / sc + f['uvoff'][0]) * W_; Y = (1 - tt) * H_
        else:
            X = (s * Lu / sc + f['uvoff'][0]) * W_; Y = (1 - tt * Lv / sc + f['uvoff'][1]) * H_
        alb = sample(img, X - 0.5, Y - 0.5)
        pg, px, py = t['page'], t['px'], t['py']
        e = E[pg, py - PAD:py + h + PAD, px - PAD:px + w + PAD]
        L = alb * e / math.pi + np.array(m['emit'])[None, None] * 0.35
        pages[pg, py - PAD:py + h + PAD, px - PAD:px + w + PAD] = L
    return pages, mask

# ---------------------------------------------------------------- effect + backdrop textures
def backdrop_pages():
    im = Image.open(os.path.join(ASSETS, 'backdrop.png')).convert('RGB')
    a = srgb2lin(np.asarray(im, dtype=np.float64) / 255)
    # exterior is far brighter than the room: expose it hot so it blooms to a soft overexposed view
    a = a * 2.4 + 0.05
    out = lin2srgb(aces(a))
    big = np.asarray(Image.fromarray((out * 255).astype(np.uint8)).resize((256, 128), Image.LANCZOS), dtype=np.float64) / 255
    side = np.asarray(Image.fromarray((out * 255).astype(np.uint8)).crop((380, 40, 640, 300)).resize((128, 128), Image.LANCZOS), dtype=np.float64) / 255
    return [big[:, :128], big[:, 128:], side]

def effect_pages():
    yy, xx = np.mgrid[0:PAGE, 0:PAGE] / (PAGE - 1)
    # light shaft: soft across the beam, faint streaks of dust along it (u across, v along)
    across = np.clip(1 - np.abs(xx * 2 - 1), 0, 1) ** 0.6
    streak = 0.75 + 0.25 * pnoise(PAGE, PAGE, 16, 5)
    shaft = across * streak
    shaft = np.stack([shaft * 1.0, shaft * 0.86, shaft * 0.62], -1)
    # dust mote and window glow: radial falloffs
    r = np.hypot(xx * 2 - 1, yy * 2 - 1)
    mote = np.clip(1 - r, 0, 1) ** 2.2
    glow = np.exp(-(r * 2.4) ** 2) * 0.9 + np.exp(-r * 4) * 0.1
    return [shaft, np.stack([mote, mote * 0.92, mote * 0.8], -1), np.stack([glow, glow * 0.95, glow * 0.85], -1)]

# ---------------------------------------------------------------- palettise + write
def csm1(i): return (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1)

def write_pages(pages_srgb, names, path):
    blob = bytearray(struct.pack('<4sII', b'TEX3', len(pages_srgb), PAGE) + b'\0' * 4)
    for img, name in zip(pages_srgb, names):
        im = Image.fromarray((np.clip(img, 0, 1) * 255 + 0.5).astype(np.uint8))
        q = im.quantize(colors=256, method=Image.Quantize.MEDIANCUT, kmeans=4, dither=Image.Dither.FLOYDSTEINBERG)
        idx = np.asarray(q, dtype=np.uint8)
        pal = np.array(q.getpalette()[:768], np.uint8).reshape(-1, 3)
        if len(pal) < 256: pal = np.concatenate([pal, np.zeros((256 - len(pal), 3), np.uint8)])
        clut = np.zeros((256, 4), np.uint8)
        for i in range(256): clut[csm1(i), :3] = pal[i]; clut[csm1(i), 3] = 0x80
        avg = pal[idx].reshape(-1, 3).mean(0) / 255
        blob += struct.pack('<12sIffff', name.encode()[:12], 2, 0.0, *[float(a) for a in avg])   # flags 2: single level
        blob += clut.tobytes() + idx.tobytes()
    open(path, 'wb').write(blob)

def main(light_path=os.path.join(B, 'light.bin')):
    lin, mask = compose(light_path)
    srgb = grade(lin)
    srgb[mask == 0] = 0
    pages = [srgb[i] for i in range(srgb.shape[0])]
    names = ['lm%02d' % i for i in range(len(pages))]
    bd = backdrop_pages(); fx = effect_pages()
    pages += bd + fx; names += ['back_s0', 'back_s1', 'back_w', 'shaft', 'mote', 'glow']
    write_pages(pages, names, os.path.join(D, 'tex.bin'))
    # preview atlas
    cols = 10; rows = (len(pages) + cols - 1) // cols
    atlas = Image.new('RGB', (cols * PAGE, rows * PAGE))
    for i, p in enumerate(pages): atlas.paste(Image.fromarray((np.clip(p, 0, 1) * 255).astype(np.uint8)), ((i % cols) * PAGE, (i // cols) * PAGE))
    atlas.save(os.path.join(B, 'atlas.png'))
    json.dump(dict(npages=len(pages), lightmap_pages=srgb.shape[0], names=names), open(os.path.join(B, 'pages.json'), 'w'))
    print('pages %d (lightmaps %d)  tex.bin %d KB' % (len(pages), srgb.shape[0], os.path.getsize(os.path.join(D, 'tex.bin')) // 1024))

if __name__ == '__main__':
    import sys
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(B, 'light.bin'))
