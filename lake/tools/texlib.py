"""Shared texture library: tileable noise, procedural foliage, photo-scan flattening, mip chains (with
coverage-preserving cut-outs), palettising and the GS CLUT swizzle. Used by gen_textures.py; no dependencies
outside this folder. Set texlib.SRC to the folder holding the photo scans (.jpg) before calling load_source()."""
import math, os
import numpy as np
from PIL import Image, ImageDraw, ImageFilter

SRC = None
SIZE = 128
LEVELS = 5                     # 128, 64, 32, 16, 8

def srgb2lin(c): return np.power(np.clip(c, 0, 1), 2.2)

def lin2srgb(c): return np.power(np.clip(c, 0, 1), 1 / 2.2)

def pnoise(n, period, seed):
    rng = np.random.default_rng(seed)
    lat = rng.random((period, period))
    x = np.arange(n) * period / n
    i0 = np.floor(x).astype(int); f = x - i0; f = f * f * (3 - 2 * f)
    i1 = (i0 + 1) % period; i0 %= period
    a = lat[i0][:, i0]; b = lat[i0][:, i1]; c = lat[i1][:, i0]; d = lat[i1][:, i1]
    fy = f[:, None]; fx = f[None, :]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy

def pfbm(n, period, octaves, seed):
    v = np.zeros((n, n)); amp = 1.0; tot = 0
    for o in range(octaves):
        v += amp * pnoise(n, period * 2 ** o, seed + o); tot += amp; amp *= 0.5
    return v / tot

def proc_fir(n=512):
    rng = np.random.default_rng(3)
    img = np.zeros((n, n, 3)) + np.array([0.05, 0.12, 0.06])
    for _ in range(9000):
        x, y = rng.random(2) * n
        ang = -math.pi / 2 + (rng.random() - 0.5) * 1.6
        L = 10 + rng.random() * 18
        col = np.array([0.08, 0.22, 0.09]) * (0.6 + 0.9 * rng.random()) + np.array([0.04, 0.05, 0.0]) * rng.random()
        for t in np.linspace(0, 1, int(L)):
            px = int(x + math.cos(ang) * L * t) % n; py = int(y + math.sin(ang) * L * t) % n
            img[py, px] = col; img[py, (px + 1) % n] = col * 0.85
    img *= (0.75 + 0.5 * pfbm(n, 4, 3, 5))[..., None]
    return np.clip(img, 0, 1)

def rgb8(c): return tuple(int(max(0, min(1, v)) * 255) for v in c)

def proc_fir_bough(n=512):
    """A spruce/fir branch seen from above: trunk end at u=0, tip at u=1; dense sprays of needles with
    light green new growth at the tips (spring)."""
    rng = np.random.default_rng(21)
    img = Image.new('RGBA', (n, n), (0, 0, 0, 0)); d = ImageDraw.Draw(img)
    y0 = n * 0.5
    def spray(ax, ay, ang, L, depth):
        dx, dy = math.cos(ang), math.sin(ang)
        steps = max(4, int(L / 3.5))
        for k in range(steps):
            s = k / steps
            px, py = ax + dx * L * s, ay + dy * L * s
            young = s > 0.72
            for sgn in (-1, 1):
                na = ang + sgn * math.radians(50 + 25 * rng.random())
                nl = n * (0.034 if depth else 0.042) * (1 - 0.35 * s) * (0.8 + 0.4 * rng.random())
                base = np.array([0.34, 0.52, 0.14]) if (young and rng.random() < 0.9) else np.array([0.05, 0.15, 0.06]) * (0.7 + 0.9 * rng.random())
                d.line([(px, py), (px + math.cos(na) * nl, py + math.sin(na) * nl)], fill=rgb8(base) + (255,), width=3)
        d.line([(ax, ay), (ax + dx * L, ay + dy * L)], fill=(55, 40, 25, 255), width=2)
        if depth == 0:                                   # secondary branchlets
            for s in np.arange(0.2, 0.85, 0.22):
                for side in (-1, 1):
                    spray(ax + dx * L * s, ay + dy * L * s, ang + side * math.radians(45), L * 0.35 * (1 - s * 0.5), 1)
    for t in np.arange(0.04, 0.94, 0.06):
        ax, ay = n * (0.01 + 0.97 * t), y0 + n * 0.03 * math.sin(math.pi * t)
        L = n * 0.36 * (1 - 0.72 * t) * (0.8 + 0.4 * rng.random())
        for side in (-1, 1):
            spray(ax, ay, side * math.radians(42 + 16 * (rng.random() - 0.5)), L, 0)
    spray(n * 0.92, y0, 0.0, n * 0.08, 1)                # leader at the tip
    d.line([(n * (0.01 + 0.97 * t), y0 + n * 0.03 * math.sin(math.pi * t)) for t in np.linspace(0, 1, 40)],
           fill=(70, 48, 30, 255), width=5)
    return np.asarray(img, dtype=np.float64) / 255.0

def petal_flower(d, cx, cy, r, col, centre, rng, petals=5):
    rot = rng.random() * 6.28
    for k in range(petals):
        a = rot + k * 2 * math.pi / petals
        px, py = cx + math.cos(a) * r * 0.55, cy + math.sin(a) * r * 0.55
        d.ellipse([px - r * 0.5, py - r * 0.5, px + r * 0.5, py + r * 0.5], fill=col)
    d.ellipse([cx - r * 0.22, cy - r * 0.22, cx + r * 0.22, cy + r * 0.22], fill=centre)

def grass_blades(d, n, rng, count, x_lo, x_hi, h_lo, h_hi, w0):
    for _ in range(count):
        bx = n * (x_lo + (x_hi - x_lo) * rng.random()); h = n * (h_lo + (h_hi - h_lo) * rng.random())
        lean = (rng.random() - 0.5) * 0.9 + (bx / n - 0.5) * 0.8
        w = w0 * (0.7 + 0.6 * rng.random())
        pts_l, pts_r = [], []
        for k in range(9):
            t = k / 8
            x = bx + lean * h * t * t; y = n - h * t
            ww = w * (1 - t) + 0.5
            pts_l.append((x - ww, y)); pts_r.append((x + ww, y))
        g = np.array([0.20, 0.42, 0.10]) * (0.6 + 0.6 * rng.random())
        if rng.random() < 0.3: g = g * 0.6 + np.array([0.45, 0.48, 0.20]) * 0.4
        d.polygon(pts_l + pts_r[::-1], fill=rgb8(g) + (255,))

def proc_grass_tuft(n=512):
    rng = np.random.default_rng(23)
    img = Image.new('RGBA', (n, n), (0, 0, 0, 0)); d = ImageDraw.Draw(img)
    grass_blades(d, n, rng, 90, 0.15, 0.85, 0.35, 0.95, n * 0.012)
    return np.asarray(img, dtype=np.float64) / 255.0

def proc_wildflowers(n=512):
    rng = np.random.default_rng(24)
    img = Image.new('RGBA', (n, n), (0, 0, 0, 0)); d = ImageDraw.Draw(img)
    grass_blades(d, n, rng, 45, 0.1, 0.9, 0.25, 0.7, n * 0.010)
    kinds = [((0.98, 0.98, 0.95), (0.95, 0.80, 0.15), 8), ((0.98, 0.85, 0.15), (0.90, 0.70, 0.10), 5),
             ((0.62, 0.42, 0.85), (0.40, 0.25, 0.60), 5), ((0.95, 0.55, 0.70), (0.80, 0.30, 0.45), 5)]
    for _ in range(26):
        x = n * (0.1 + 0.8 * rng.random()); top = n * (0.25 + 0.45 * rng.random())
        d.line([(x, n), (x + (rng.random() - 0.5) * 20, top)], fill=(55, 105, 35, 255), width=3)
        col, ctr, pet = kinds[int(rng.integers(0, len(kinds)))]
        petal_flower(d, x, top, n * (0.025 + 0.015 * rng.random()), rgb8(col) + (255,), rgb8(ctr) + (255,), rng, pet)
    return np.asarray(img, dtype=np.float64) / 255.0

def load_source(src, contrast):
    im = Image.open(os.path.join(SRC, src + '.jpg')).convert('RGB')
    s = min(im.size); im = im.crop((0, 0, s, s))
    a = np.asarray(im, dtype=np.float64) / 255.0
    lin = srgb2lin(a)
    lum = lin @ np.array([0.2126, 0.7152, 0.0722])
    small = Image.fromarray((np.clip(lum, 0, 1) * 65535).astype(np.uint16)).resize((8, 8), Image.BOX)
    tiled = np.tile(np.asarray(small, dtype=np.float64) / 65535, (3, 3))
    big = Image.fromarray(tiled.astype(np.float32), mode='F').resize((s * 3, s * 3), Image.BICUBIC)
    low = np.asarray(big)[s:2 * s, s:2 * s]
    lin = lin * (lum.mean() / np.maximum(low, 1e-4))[..., None] ** 0.8
    if contrast != 1.0:                               # soften detail around the mean (keeps average colour)
        mean = lin.reshape(-1, 3).mean(0)
        lin = mean + (lin - mean) * contrast
    return lin2srgb(lin)

def resize_f(ch, size):
    return np.asarray(Image.fromarray(ch.astype(np.float32), mode='F').resize((size, size), Image.BOX))

def sharpen(img, amount=0.45):
    pil = Image.fromarray((np.clip(img, 0, 1) * 255 + 0.5).astype(np.uint8))
    blur = np.asarray(pil.filter(ImageFilter.GaussianBlur(0.9)), dtype=np.float64) / 255
    return np.clip(img + (img - blur) * amount, 0, 1)

def build_levels(src):
    """RGB(A) source -> list of RGB(A) levels. Cut-outs: premultiplied downsampling, colour bleeding into
    transparent texels, and per-level alpha thresholds that keep the base coverage."""
    cut = src.shape[-1] == 4
    levels = []
    lin = srgb2lin(src[..., :3])
    a = src[..., 3] if cut else None
    cov0 = None
    for l in range(LEVELS):
        s = SIZE >> l
        if cut:
            al = resize_f(a, s)
            pm = np.stack([resize_f(lin[..., k] * a, s) for k in range(3)], -1)
            col = pm / np.maximum(al, 1e-4)[..., None]
            if cov0 is None:
                cov0 = (al > 0.5).mean(); thr = 0.5
            else:
                thr = float(np.quantile(al, 1 - cov0)) if cov0 > 0 else 0.5
            mask = al >= max(thr, 0.02)
            # bleed opaque colours outwards so bilinear filtering at edges doesn't pick up black
            fill = col.copy(); known = mask.copy()
            for _ in range(8):
                acc = np.zeros_like(fill); cnt = np.zeros(known.shape)
                for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
                    acc += np.roll(np.roll(fill * known[..., None], dy, 0), dx, 1)
                    cnt += np.roll(np.roll(known, dy, 0), dx, 1)
                newk = (~known) & (cnt > 0)
                fill[newk] = acc[newk] / cnt[newk][:, None]; known |= newk
            fill[~known] = (col[mask].mean(0) if mask.any() else 0.2)
            rgb = lin2srgb(fill)
            if l == 0: rgb = sharpen(rgb, 0.3)
            levels.append(np.concatenate([rgb, mask[..., None].astype(np.float64)], -1))
        else:
            rgb = lin2srgb(np.stack([resize_f(lin[..., k], s) for k in range(3)], -1))
            if l == 0: rgb = sharpen(rgb)
            levels.append(rgb)
    return levels

def quantize(levels):
    """One palette shared by all mip levels. Cut-outs reserve index 0 for transparent."""
    cut = levels[0].shape[-1] == 4
    ncol = 255 if cut else 256
    base_rgb = levels[0][..., :3]
    if cut:      # build the palette from opaque texels only
        m = levels[0][..., 3] > 0.5
        samp = base_rgb[m].reshape(1, -1, 3) if m.any() else base_rgb.reshape(1, -1, 3)
        pal_src = Image.fromarray((np.clip(samp, 0, 1) * 255 + 0.5).astype(np.uint8))
    else:
        pal_src = Image.fromarray((np.clip(base_rgb, 0, 1) * 255 + 0.5).astype(np.uint8))
    pal_img = pal_src.quantize(colors=ncol, method=Image.Quantize.MEDIANCUT, kmeans=3)
    pal = np.array(pal_img.getpalette()[:ncol * 3], dtype=np.uint8).reshape(-1, 3)
    if pal.shape[0] < ncol: pal = np.concatenate([pal, np.zeros((ncol - pal.shape[0], 3), np.uint8)])
    out = []
    for l in levels:
        im = Image.fromarray((np.clip(l[..., :3], 0, 1) * 255 + 0.5).astype(np.uint8))
        q = np.asarray(im.quantize(palette=pal_img, dither=Image.Dither.FLOYDSTEINBERG if l.shape[0] >= 32 else Image.Dither.NONE),
                       dtype=np.uint8)
        if cut:
            q = (q.astype(np.int32) + 1).clip(0, 255).astype(np.uint8)
            q[l[..., 3] < 0.5] = 0
        out.append(q)
    if cut:
        avg = pal.astype(np.float64).mean(0)
        pal = np.concatenate([avg[None].astype(np.uint8), pal])          # index 0: transparent, average colour
    return out, pal, cut

def csm1_swizzle(i):   # CLUT storage mode 1 for 8-bit indices: swap bits 3 and 4
    return (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1)
