"""Bakes the sculpt into two 128x128 textures: colours, occlusion, fold shading, painted face, seams. sRGB, alpha 128 = 1.0."""
import os
import numpy as np
from PIL import Image
import sculpt as S
from skeleton import *
from sculpt import sstep, mask
import mesh as ME

ROOT = os.path.join(S.HERE, '..', '..', '..'); SS = 4; N = 128 * SS
# class base colours, sRGB 0..1; the runtime lights each class with its own mean texture colour (see build_chr.py)
BASE = dict(tunic=(0.375, 0.365, 0.315), trousers=(0.300, 0.260, 0.225), boots=(0.300, 0.215, 0.155), skin=(0.690, 0.500, 0.400), hair=(0.240, 0.175, 0.125))
LEATHER, IRON = np.array((0.330, 0.215, 0.135)), np.array((0.46, 0.45, 0.43))
s2l = lambda c: np.power(np.clip(c, 0, None), 2.2); l2s = lambda c: np.power(np.clip(c, 0, 1), 1 / 2.2)

def photo(name):                                             # CC0 scans, https://polyhaven.com/a/<name>: only their fine tone variation is used
    g = np.asarray(Image.open(os.path.join(S.HERE, 'textures_src', name + '.jpg')).convert('L').resize((256, 256), Image.LANCZOS), float)
    from scipy.ndimage import gaussian_filter
    g = g / gaussian_filter(g, 24, mode='wrap'); return np.clip(g, 0.5, 1.6)
def samp(img, u, v): return img[(np.floor(v * 256).astype(int)) % 256, (np.floor(u * 256).astype(int)) % 256]

def raster(m, page):
    """texel -> surface point and normal of the low-poly mesh"""
    P = np.zeros((N, N, 3)); Q = np.zeros((N, N, 3)); C = np.full((N, N), -1)
    for t in m['T'][m['PG'][m['T'][:, 0]] == page]:
        uv = m['UV'][t] * SS; lo = np.floor(uv.min(0)).astype(int); hi = np.ceil(uv.max(0)).astype(int) + 1
        lo = np.maximum(lo, 0); hi = np.minimum(hi, N)
        if (hi <= lo).any(): continue
        x, y = np.meshgrid(np.arange(lo[0], hi[0]) + .5, np.arange(lo[1], hi[1]) + .5)
        d = (uv[1, 0] - uv[0, 0]) * (uv[2, 1] - uv[0, 1]) - (uv[2, 0] - uv[0, 0]) * (uv[1, 1] - uv[0, 1])
        if abs(d) < 1e-9: continue
        b = ((x - uv[0, 0]) * (uv[2, 1] - uv[0, 1]) - (uv[2, 0] - uv[0, 0]) * (y - uv[0, 1])) / d
        c = ((uv[1, 0] - uv[0, 0]) * (y - uv[0, 1]) - (x - uv[0, 0]) * (uv[1, 1] - uv[0, 1])) / d
        ok = (b >= -1e-3) & (c >= -1e-3) & (b + c <= 1 + 1e-3); yy, xx = y[ok].astype(int), x[ok].astype(int); b, c = b[ok][:, None], c[ok][:, None]
        new = C[yy, xx] < 0; yy, xx, b, c = yy[new], xx[new], b[new], c[new]
        P[yy, xx] = (1 - b - c) * m['P'][t[0]] + b * m['P'][t[1]] + c * m['P'][t[2]]
        Q[yy, xx] = (1 - b - c) * m['N'][t[0]] + b * m['N'][t[1]] + c * m['N'][t[2]]; C[yy, xx] = m['CL'][t[0]]
    return P, Q, C

def ao(p, n, rng, nd=40, rmax=0.20):
    i = np.arange(nd) + .5; z = np.sqrt(1 - i / nd); a = i * 2.399963; r = np.sqrt(1 - z * z); H = np.stack([r * np.cos(a), r * np.sin(a), z], 1)       # cosine weighted
    t = np.cross(n, np.where(np.abs(n[:, 1:2]) < 0.9, [[0, 1.0, 0]], [[1.0, 0, 0]])); t /= np.linalg.norm(t, axis=1)[:, None]; b = np.cross(n, t)
    out = np.zeros(len(p)); o = p + n * 0.0025
    for h in H:
        d = t * h[0] + b * h[1] + n * h[2]; vis = np.ones(len(p))
        for s in (0.006, 0.014, 0.03, 0.06, 0.11, rmax):
            q = o + d * s; q[:, 1] = np.maximum(q[:, 1], 0.002); vis = np.minimum(vis, np.clip(S.dist(q) / (0.18 * s) + 0.5 * (s / rmax) ** 2, 0, 1))
        out += vis
    return out / nd

def paint_face(p, c, cl):
    """eyes, brows, lips, colour of the skin; p in model space; c linear colour"""
    x, y, z = np.abs(p[:, 0]), p[:, 1], p[:, 2]; front = sstep(-0.005, 0.045, z)
    def tint(w, col): c[:] = c * (1 - w[:, None]) + w[:, None] * s2l(np.array(col))
    g = lambda a, s: np.exp(-(a / s) ** 2)
    skin = cl == ME.CLASSES.index('skin')
    blush = g(x - 0.040, 0.018) * g(y - 1.660, 0.017) * front + 0.9 * g(x, 0.012) * g(y - 1.654, 0.012) * (z > 0.08) + 1.0 * (x > 0.070) * (y > 1.64) * (y < 1.72)
    c[skin] *= (1 + np.clip(blush, 0, 1)[:, None] * np.array([0.03, -0.16, -0.17]))[skin]
    beard = sstep(1.652, 1.628, y) * sstep(1.565, 1.585, y) * front + g(x, 0.026) * g(y - 1.638, 0.007) * front        # shaved, a cool shade
    c[skin] *= (1 - np.clip(beard, 0, 1)[:, None] * np.array([0.20, 0.15, 0.10]))[skin]
    lip = np.clip(1.25 - ((x / 0.0245) ** 2 + ((y - 1.6238) / np.where(y > 1.6248, 0.0075, 0.0088)) ** 2), 0, 1) * front; tint(np.minimum(lip * 1.6, 0.62), (0.60, 0.36, 0.32))
    tint(0.85 * g(y - 1.6247 + 6 * np.maximum(x - 0.018, 0) ** 1.5, 0.0017) * (x < 0.0265) * front, (0.24, 0.12, 0.10))
    tint(0.75 * g(x - 0.0068, 0.0036) * g(y - 1.6462, 0.0026) * (z > 0.08), (0.22, 0.12, 0.10))                       # nostrils
    # eye: almond opening, iris under the upper lid, lash line, crease, soft socket
    ex, ey = x - 0.0315, y - 1.6872; w_ = 0.0150; up = 0.0062 * (1 - (ex / w_) ** 2); lo = -0.0046 * (1 - (ex / w_) ** 2)
    inside = (np.abs(ex) < w_) & (ey < up) & (ey > lo) & (z > 0.02)
    tint(0.35 * g(ex, 0.021) * g(ey - 0.004, 0.0095) * front, (0.50, 0.33, 0.27))
    c[inside] = s2l(np.array((0.70, 0.66, 0.61))); r = np.hypot(p[:, 0] - np.sign(p[:, 0]) * 0.0312, ey - 0.0010)
    c[inside & (r < 0.0060)] = s2l(np.array((0.29, 0.25, 0.19))); c[inside & (r < 0.0027)] = s2l(np.array((0.05, 0.04, 0.04)))
    tint(0.50 * inside * g(ey - up, 0.0030), (0.16, 0.11, 0.09))
    tint(0.90 * g(ey - up - 0.0004, 0.0017) * (np.abs(ex) < w_ + 0.001) * front, (0.13, 0.08, 0.06)); tint(0.40 * g(ey - lo, 0.0014) * (np.abs(ex) < w_) * front, (0.32, 0.18, 0.14))
    by = 1.7065 + 0.0035 * np.clip((x - 0.018) / 0.018, -1, 1) - 0.0045 * np.maximum((x - 0.038) / 0.012, 0) ** 2                  # brows
    tint(0.80 * g(y - by, 0.0036) * sstep(0.010, 0.018, x) * sstep(0.055, 0.044, x) * front, (0.22, 0.155, 0.11))

def bake(m):
    cloth, leather = photo('velour_velvet'), photo('brown_leather'); pages = []; stats = {}; rng = np.random.RandomState(3)
    for page in (0, 1):
        P, Q, C = raster(m, page); idx = np.where(C.ravel() >= 0)[0]; p, n, cl = P.reshape(-1, 3)[idx], Q.reshape(-1, 3)[idx], C.ravel()[idx]
        n = n / np.linalg.norm(n, axis=1)[:, None]
        grp = np.array([mask('tunic'), mask('trousers'), mask('boots'), mask('skin', 'ear', 'hair', 'hands'), mask('skin', 'ear', 'hair')])[cl]
        hit, nh, part = p.copy(), n.copy(), np.zeros(len(p), int)
        for g in np.unique(grp):                                                        # low-poly point -> sculpt, along the normal
            i = np.where(grp == g)[0]; o = p[i] + n[i] * 0.022; t = np.zeros(len(i)); live = np.ones(len(i), bool)
            for _ in range(60): d, k = S.scene(o - n[i] * t[:, None], g); t = t + np.where(np.abs(d) > 2e-4, np.maximum(d, -.002) * .7, 0)
            ok = (np.abs(d) < 2e-3) & (t < 0.05); h = np.where(ok[:, None], o - n[i] * t[:, None], p[i]); hit[i] = h
            part[i] = S.scene(h, g)[1]; gn = S.grad(h, g, 1.0, 0.0012); nh[i] = np.where(ok[:, None], gn, n[i])
        names = np.array(S.PARTS)[part]
        half = np.zeros(N * N, bool); yy, xx = np.divmod(idx, N); sub = (yy % 2 == 0) & (xx % 2 == 0)       # occlusion at half resolution
        a = np.ones(len(p)); a_ = ao(hit[sub], nh[sub], rng); grid = np.full((N // 2, N // 2), np.nan); grid[yy[sub] // 2, xx[sub] // 2] = a_
        a = grid[yy // 2, xx // 2]; a = np.where(np.isnan(a), np.nanmean(a_), a)
        # ---- albedo (linear)
        c = np.zeros((len(p), 3)); x, y, z = hit.T; ax = np.abs(x)
        for k, nm in enumerate(ME.CLASSES): c[cl == k] = s2l(np.array(BASE[nm]))
        hr = np.isin(cl, [3, 4]) & (names == 'hair'); c[hr] = s2l(np.array(BASE['hair'])); fl = np.isin(cl, [3, 4]) & (names != 'hair'); c[fl] = s2l(np.array(BASE['skin']))
        s_, th_, r_ = arm_coords(hit); arm = (cl == 0) & (P.reshape(-1, 3)[idx][:, 0] != 0) & (yy >= 70.6 * SS); tun = cl == 0
        u, v = np.arctan2(x, z) * 0.16, y; u = np.where(arm, th_ * 0.05, u); v = np.where(arm, s_, v)
        f = samp(cloth, u * 2.2, v * 2.2) * (1 + 0.05 * S.dist(hit * 0 + 9)[0] * 0); wv = 1 + 0.10 * (f - 1)
        big = 0.5 + 0.5 * np.sin(x * 21 + 3 * np.sin(y * 17 + 1) + 2 * np.sin(z * 23)); c[tun | (cl == 1)] *= (wv * (0.93 + 0.12 * big))[tun | (cl == 1), None]
        # tunic: sun-faded shoulders, dirt at the hem and cuffs, seams, placket with lacing
        k = tun & ~arm; dirt = sstep(0.90, 0.76, y); c[k] *= (1 + 0.12 * sstep(1.25, 1.45, y) - 0.0 * dirt)[k, None] * (1 - dirt[:, None] * np.array([0.24, 0.29, 0.34]))[k]
        c[arm] *= (1 - 0.30 * sstep(0.47, 0.54, s_))[arm, None]
        line = lambda d, w: np.exp(-(d / w) ** 2); seam = np.zeros(len(p))
        seam = np.maximum(seam, k * line(z + 0.008, 0.0035) * (ax > 0.1) * (y < 1.33)); seam = np.maximum(seam, k * line(y - 0.779, 0.0030)); seam = np.maximum(seam, k * line(y - (1.503 - z * 0.12), 0.0035) * (ax < 0.09))
        seam = np.maximum(seam, (tun & (names == 'tunic')) * line(s_ + 0.004 - 0.015 * np.cos(th_), 0.0045) * (y > 1.33) * (ax > 0.12)); seam = np.maximum(seam, arm * line(s_ - 0.525, 0.0035))
        slit = k * (z > 0) * (y > 1.395) * line(x, 0.0042); seam = np.maximum(seam, slit * 1.5); seam = np.maximum(seam, 0.55 * k * (z > 0) * (y > 1.385) * line(ax - 0.017, 0.0026)); seam = np.maximum(seam, 0.5 * k * (z > 0) * (ax < 0.018) * line(y - 1.388, 0.004))
        c *= (1 - 0.55 * np.clip(seam, 0, 1.4))[:, None]
        lace = k * (z > 0) * (y > 1.405) * (y < 1.495) * (ax < 0.013) * line(((y - 1.41) % 0.024) - 0.012 + x * 0.35, 0.0034); c = c * (1 - lace[:, None]) + lace[:, None] * s2l(LEATHER * 1.05)
        belt = k & (y > 0.9745) & (y < 1.0225); e = np.minimum(y - 0.9745, 1.0225 - y); lt = samp(leather, u * 3, v * 3)
        c[belt] = (s2l(LEATHER) * (0.55 + 0.45 * sstep(0, 0.008, e) + 0.35 * (lt - 1))[:, None])[belt]
        bk = k & (z > 0.05) & (ax < 0.030) & (np.abs(y - 0.9985) < 0.029); hole = (ax < 0.018) & (np.abs(y - 0.9985) < 0.017) & (np.abs(x) > 0.004); c[bk] = s2l(IRON); c[bk & hole] = s2l(LEATHER * 0.75)
        # trousers: outer seam, dust above the boots, worn knees
        k = cl == 1; c[k] *= (1 - 0.35 * line(z - 0.0, 0.004) * (ax > 0.12))[k, None] * (1 + 0.16 * line(y - 0.505, 0.05) * (z > 0.03))[k, None]
        # boots: worn leather, straps, sole
        k = cl == 2; lt = samp(leather, np.arctan2(z, ax - 0.1) * 0.12 + z, y * 1.6 + z * 0.5); c[k] *= (1 + 0.55 * (lt - 1) + 0.22 * sstep(0.02, 0.12, z) * sstep(0.03, 0.07, y) - 0.20 * sstep(0.10, 0.02, y))[k, None]
        st = k & (z < 0.07) & ((np.abs(y - 0.245 - 0.10 * z) < 0.010)); c[st] *= 0.55; edge = k & (z < 0.07) & (np.abs(np.abs(y - 0.245 - 0.10 * z) - 0.011) < 0.003); c[edge] *= 0.45
        c[k & (y < 0.023)] = s2l(np.array((0.13, 0.105, 0.085)))
        # skin and hair
        head = page == 1; fc = np.isin(cl, [3, 4]) & (y > 1.40); ci = c[fc]; hk = names[fc] == 'hair'; cc = ci.copy(); paint_face(hit[fc], cc, np.where(hk, 4, 3)); ci[~hk] = cc[~hk]; c[fc] = ci
        k = np.isin(cl, [3, 4]) & (names == 'hair'); st = np.sin(x * 420 + 5 * np.sin(y * 40) + 90 * (y - 1.72) * np.clip((x - 0.022) * 40, -1, 1)) * np.sin(x * 190 + y * 60 + z * 30); c[k] *= (1 + 0.38 * st + 0.18 * sstep(1.72, 1.80, y))[k, None]
        k = fc & (names != 'hair'); thin = sstep(-0.010, 0.0, S.hairline(hit)); c[k] = c[k] * (1 - 0.55 * thin[k])[:, None] + 0.55 * thin[k][:, None] * s2l(np.array(BASE['hair']))
        hnd = (cl == 3) & (y < 1.1); l_ = (np.stack([ax, y, z], 1) - W_L) @ HAND; c[hnd] *= (1 - np.clip(0.22 * line(l_ - 0.086, 0.006) + 0.20 * line(l_ - 0.125, 0.004), 0, 1)[:, None] * [0.7, 1, 1.05])[hnd]; c[hnd] *= [0.97, 0.92, 0.90]
        # ---- shading of the detail that the low-poly normals cannot show: a soft key from above and a little from the front
        lk = np.array([0.0, 0.80, 0.0]); sh = 1 + 0.95 * ((nh - n) @ lk) + 0.30 * ((nh - n) * n).sum(1); cav = np.clip(S.dist(hit + nh * 0.005) / 0.005, 0, 1)
        a = np.clip(a, 0, 1); k_ao = np.where(np.isin(cl, [3, 4]), 0.85, 1.0); shade = np.clip(a * 1.12, 0.10, 1.05) ** k_ao * np.clip(sh, 0.35, 1.5) * (0.75 + 0.25 * cav)
        shade = np.where((cl == 1) & (y > 0.66), np.maximum(shade, 0.62 * sstep(0.66, 0.74, y)), shade)      # under the skirt: a raised thigh comes out of its shadow
        for kk, nm in enumerate(ME.CLASSES):
            i = cl == kk
            if i.any():
                q = c[i] if nm != 'tunic' else c[i & ~belt]; q = q if nm not in ('skin', 'hair') else s2l(np.array([BASE[nm]])); stats[nm] = l2s(q.mean(0)); print('%-9s mean albedo %s, occlusion %.2f' % (nm, np.round(stats[nm], 3), shade[i].mean()))
        img = np.zeros((N * N, 3)); w = np.zeros(N * N); img[idx] = c * shade[:, None]; w[idx] = 1
        img = img.reshape(128, SS, 128, SS, 3).sum((1, 3)); w = w.reshape(128, SS, 128, SS).sum((1, 3)); ok = w > 0; img[ok] /= w[ok][:, None]
        for _ in range(12):                                                           # grow the charts so that filtering never picks up background
            pi, po = np.pad(img, ((1, 1), (1, 1), (0, 0))), np.pad(ok, 1).astype(float); sm = sum(np.roll(pi * po[..., None], s, (0, 1)) for s in ((0, 1), (0, -1), (1, 0), (-1, 0)))[1:-1, 1:-1]
            ct = sum(np.roll(po, s, (0, 1)) for s in ((0, 1), (0, -1), (1, 0), (-1, 0)))[1:-1, 1:-1]; new = ~ok & (ct > 0); img[new] = sm[new] / ct[new][:, None]; ok = ok | new
        pages.append((l2s(img) * 255 + 0.5).astype(np.uint8))
    return pages, stats

def arm_coords(P):
    """distance along the arm from the shoulder (elbow at 0.29) and angle around it (0 = outside, pi/2 = front)"""
    Q = P.copy(); Q[:, 0] = np.abs(Q[:, 0]); s1 = (Q - S_L) @ ARM1; s2 = 0.290 + (Q - E_L) @ ARM2; s = np.where(s1 < 0.29, s1, np.maximum(s2, 0.29))
    c = np.where((s1 < 0.29)[:, None], S_L + s1[:, None] * ARM1, E_L + (s - 0.29)[:, None] * ARM2); d = Q - c
    return s, np.arctan2(d[:, 2], d @ np.array([0.8829, 0.4695, 0])), np.linalg.norm(d, axis=1)
