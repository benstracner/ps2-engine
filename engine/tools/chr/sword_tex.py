#!/usr/bin/env python3
"""Texture of the sword -> out/sword.png. Upper half: the blade, from the edge (top) to the ridge, along its length (made here). Lower half: the
grip's leather (brown_leather, Poly Haven, CC0) with a cord wound round it, and dark iron (made here). Mean colours are the ones sword.c divides by."""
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
f = np.clip((x < 84) * 1.0 + np.clip((92 - x) / 8, 0, 1) * (x >= 84), 0, 1)       # the fuller runs two thirds of the way
v -= f * 0.15 * np.clip((d - 0.70) / 0.06, 0, 1); v += f * 0.10 * np.exp(-((d - 0.70) / 0.025) ** 2)
v -= 0.08 * np.clip(soft(64, 128, 6, 4) - 0.35, 0, 1) * 2      # stains
blade = v[..., None] * np.array([1.0, 1.015, 1.03]); blade *= np.array([0.52, 0.53, 0.54]) / blade.mean((0, 1))
l = Image.open(os.path.join(H, 'textures_src/brown_leather.jpg')).convert('RGB'); n = min(l.size); l = np.asarray(l.crop((0, 0, n // 2, n // 2)).resize((64, 64), Image.LANCZOS)).astype(float) / 255; l = l / l.mean((0, 1))
yy, xx = np.mgrid[0:64, 0:64]; w = ((yy + xx * 8 / 64 * 1.0) % 8) / 8; wrap = 0.62 + 0.75 * np.sin(np.pi * w) ** 0.7; leather = np.clip(l, 0.5, 1.6) * wrap[..., None]; leather *= np.array([0.30, 0.20, 0.13]) / leather.mean((0, 1))
i = 1 + 0.16 * soft(64, 64, 2, 2) + 0.10 * soft(64, 64, 0.6, 0.6) + 0.15 * soft(64, 64, 9, 9); iron = i[..., None] * np.array([0.34, 0.31, 0.28])
im = np.clip(np.concatenate([blade, np.concatenate([leather, iron], 1)]), 0, 1); a = np.full((128, 128, 1), 128.0)
Image.fromarray(np.concatenate([im * 255, a], 2).round().astype('u1')).save(os.path.join(H, 'out/sword.png'))
