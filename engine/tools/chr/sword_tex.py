#!/usr/bin/env python3
"""Texture of the sword -> out/sword.png. Upper half: the blade, from the edge (top) to the ridge, along its length (made here). Lower half: the
grip's black leather (brown_leather, Poly Haven, CC0, without its colour), fine twisted wire, steel, and the flat of the pommel from its middle (top)
to its rim (made here). Mean colours are the ones sword.c divides by."""
import os
import numpy as np
from PIL import Image, ImageFilter
H = os.path.dirname(os.path.abspath(__file__)); rng = np.random.default_rng(11)
def soft(h, w, sx, sy):                                  # noise stretched along x or y, -1..1
    a = rng.random((h, w)); fx, fy = np.fft.fftfreq(w)[None], np.fft.fftfreq(h)[:, None]; a = np.fft.ifft2(np.fft.fft2(a) * np.exp(-2 * np.pi ** 2 * ((fx * sx) ** 2 + (fy * sy) ** 2))).real; a -= a.mean(); return a / (np.abs(a).max() + 1e-9)
y, x = np.mgrid[0:64, 0:128]; d = y / 61.0                   # d: 0 at the edge, 1 at the ridge
v = 0.52 + 0.02 * soft(64, 128, 2.5, 5) + 0.05 * soft(64, 128, 14, 5)
v += 0.05 * np.exp(-(d / 0.18) ** 2)                         # ground edge: a little brighter. Soft on purpose: seen edge-on the blade is a pixel wide
v -= 0.03 * np.exp(-((d - 0.26) / 0.05) ** 2)
def groove(c, w, end):                                       # a narrow groove: dark where it drops away from the light, a bright lip on the other side
    k = np.clip((end - x) / 5, 0, 1); return k * (-0.10 * np.clip((w - np.abs(d - c)) / 0.03, 0, 1) - 0.24 * np.exp(-((d - c + w) / 0.022) ** 2) + 0.14 * np.exp(-((d - c - w) / 0.022) ** 2))
v += groove(0.64, 0.10, 46) + groove(1.0, 0.13, 54)          # three of them side by side: this one is mirrored, the other lies on the middle line
v -= 0.05 * np.clip(soft(64, 128, 6, 4) - 0.35, 0, 1) * 2      # stains
blade = v[..., None] * np.array([1.0, 1.015, 1.03]); blade *= np.array([0.52, 0.53, 0.54]) / blade.mean((0, 1))
l = Image.open(os.path.join(H, 'textures_src/brown_leather.jpg')).convert('RGB'); n = min(l.size); l = np.asarray(l.crop((0, 0, n // 2, n // 2)).resize((64, 64), Image.LANCZOS)).astype(float) / 255; l = l / l.mean((0, 1))
l = l.mean(2, keepdims=True); leather = np.clip(l, 0.6, 1.5) * (1 + 0.10 * soft(64, 64, 9, 9))[..., None] * np.ones(3); leather *= np.array([0.32, 0.31, 0.31]) / leather.mean((0, 1))
yy, xx = np.mgrid[0:32, 0:64]; w = (yy % 4) / 4; tw = ((xx + yy // 4 * 2) % 4) / 4                                        # wire: turns 4 pixels apart, each of them twisted
wire = (0.72 + 0.40 * np.sin(np.pi * (w + 0.125))) * (0.91 + 0.18 * np.sin(np.pi * tw)); wire = wire[..., None] * np.array([0.42, 0.40, 0.37]); wire *= np.array([0.42, 0.40, 0.37]) / wire.mean((0, 1))
yy, xx = np.mgrid[0:32, 0:32]; r = yy / 31; steel = 0.5 * (1 + 0.05 * soft(32, 32, 5, 1) + 0.06 * soft(32, 32, 6, 6))
disc = 0.5 * (1.04 + 0.03 * soft(32, 32, 5, 1) - 0.72 * np.exp(-((r - 0.72) / 0.06) ** 2) + 0.28 * np.exp(-((r - 0.86) / 0.05) ** 2) - 0.25 * np.clip((r - 0.4) / 0.3, 0, 1) * (r < 0.72))      # a hub in a ring
metal = np.concatenate([wire, np.concatenate([steel, disc], 1)[..., None] * np.ones(3)])
im = np.clip(np.concatenate([blade, np.concatenate([leather, metal], 1)]), 0, 1); a = np.full((128, 128, 1), 128.0)
Image.fromarray(np.concatenate([im * 255, a], 2).round().astype('u1')).save(os.path.join(H, 'out/sword.png'))
