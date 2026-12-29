#!/usr/bin/env python3
"""Texture of the training dummies -> out/dummy.png: upper half wood (weathered_planks, Poly Haven, CC0), lower half sacking
(made here). Prints the mean colours that engine/src/dummy.c needs."""
import os
import numpy as np
from PIL import Image, ImageFilter
H = os.path.dirname(os.path.abspath(__file__)); rng = np.random.default_rng(5)
w = Image.open(os.path.join(H, '../../../levels/lakehouse/textures_src/weathered_planks.jpg')).convert('RGB'); n = min(w.size)
w = np.asarray(w.crop((0, 0, n, n)).rotate(90).resize((128, 128), Image.LANCZOS)).astype(float)[:64] / 255
w = np.clip((w - w.mean((0, 1))) * 1.0 + np.array([0.470, 0.390, 0.310]), 0, 1)
y, x = np.mgrid[0:64, 0:128]; thread = lambda t, p: 0.5 + 0.5 * np.cos(2 * np.pi * t / p)
weave = np.where((x // 2 + y // 2) % 2 == 0, thread(x, 4), thread(y, 4)); soft = lambda s, k: np.asarray(Image.fromarray((rng.random((64, 128)) * 255).astype('u1')).filter(ImageFilter.GaussianBlur(s))).astype(float) / 255 * k
st = soft(5, 3.2); st -= st.mean(); fine = rng.random((64, 128)) - 0.5; slub = np.repeat(rng.random((64, 1)) - 0.5, 128, 1) * 0.10 + np.repeat(rng.random((1, 128)) - 0.5, 64, 0) * 0.07
v = 1 + 0.26 * (weave - 0.5) + st + 0.12 * fine + slub; b = v[..., None] * np.array([0.560, 0.455, 0.310])
b *= np.array([0.560, 0.455, 0.310]) / b.mean((0, 1)); im = np.clip(np.concatenate([w, b]), 0, 1)
a = np.full((128, 128, 1), 128.0); Image.fromarray(np.concatenate([im * 255, a], 2).round().astype('u1')).save(os.path.join(H, 'out/dummy.png'))
print('mean colours', im[:64].mean((0, 1)).round(3), im[64:].mean((0, 1)).round(3))
