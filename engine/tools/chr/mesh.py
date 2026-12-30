"""Low-poly mesh of the stand-in: clean rings around the skeleton, shrink-wrapped onto the sculpt, with UVs and weights.
Vertices carry: position, normal, uv (pixels of a 128x128 page), page, colour class, up to 4 weights."""
import numpy as np
import sculpt as S
from skeleton import *
from sculpt import sstep, mask

CLASSES = ['tunic', 'trousers', 'boots', 'skin', 'hair']
class Mesh:
    def __init__(s): s.P, s.UV, s.PG, s.CL, s.W, s.NM, s.T, s.KEY = [], [], [], [], [], [], [], []
    def vert(s, p, uv, page, cls, w, nmask):
        s.P.append(np.asarray(p, float)); s.UV.append(uv); s.PG.append(page); s.CL.append(CLASSES.index(cls)); s.NM.append(nmask)
        w = {B[k]: v for k, v in w.items() if v > 1e-3}; t = sum(w.values()); s.W.append({k: v / t for k, v in w.items()}); return len(s.P) - 1
    def tri(s, a, b, c): s.T.append((a, b, c))
    def quads(s, r0, r1, flip=False):
        """strip between two rings of vertex indices (None = hole); splits along the shorter diagonal"""
        for k in range(len(r0) - 1):
            a, b, c, d = r0[k], r0[k + 1], r1[k + 1], r1[k]
            if None in (a, b, c, d): continue
            if flip: a, b, c, d = b, a, d, c
            P = s.P
            if np.linalg.norm(P[a] - P[c]) <= np.linalg.norm(P[b] - P[d]): s.tri(a, b, c); s.tri(a, c, d)
            else: s.tri(a, b, d); s.tri(b, c, d)

def cast(O, D, m, folds=0.45, rmax=0.30):
    """from inside point O along D: first crossing of the surface of parts m"""
    O = np.asarray(O, float); D = np.asarray(D, float); D = D / np.linalg.norm(D, axis=-1, keepdims=True); O = np.broadcast_to(O, D.shape)
    t = np.linspace(0, rmax, 240); P = O[:, None] + t[None, :, None] * D[:, None]
    d = S.dist(P.reshape(-1, 3), m, folds).reshape(len(D), -1); k = np.argmax(d > 0, 1); bad = ~(d > 0).any(1)
    if bad.any():                                                                      # armpits: no way out, take the point nearest to the surface
        k[bad] = 40 + np.argmin(np.abs(d[bad, 40:]), 1); print('cast: %d rays without a hit' % bad.sum())
    a, b = t[np.maximum(k - 1, 0)], t[k]
    for _ in range(14):
        c = (a + b) / 2; q = S.dist(O + c[:, None] * D, m, folds) > 0; b = np.where(q, c, b); a = np.where(q, a, c)
    return O + a[:, None] * D

def blend(a, b, t): return {a: 1 - t, b: t} if a != b else {a: 1}

def build():
    M = Mesh(); deg = np.pi / 180
    # ------------------------------------------------------------ tunic body: 16 columns, seam at the back
    TH = np.array([-180, -160, -140, -118, -90, -62, -40, -20, 0, 20, 40, 62, 90, 118, 140, 160, 180.0]) * deg
    mt, mb = mask('tunic'), mask('tunic')
    U = 1 + (np.cumsum(np.r_[0, np.full(16, 1.0)]) / 16) * 0; prof = np.interp(TH, [-np.pi, -np.pi / 2, 0, np.pi / 2, np.pi], [0, .25, .5, .75, 1]); U = 1.0 + prof * 126
    def tw(p):                                                                        # torso weights
        x, y, z = p; ax = abs(x); sd = 'L' if x >= 0 else 'R'; w = {}
        if y < 0.99:                                                                  # skirt: follows the thighs towards the hem
            if z >= 0:                                                                # front: a leg a side, and between them the part that the raised one takes along
                t = sstep(0.985, 0.86, y) * (0.82 + 0.18 * sstep(0.0, 0.05, z)); c = 1 - sstep(0.015, 0.085, ax); return {'thigh' + sd: t * (1 - c), 'apron': t * c, 'pelvis': 1 - t}
            t = sstep(0.975, 0.83, y) * 0.70 * sstep(0.0, 0.13, ax); l = float(x >= 0)          # back: hangs from the hips in the middle, one leg a side, so it never splits
            return {'thighL': t * l, 'thighR': t * (1 - l), 'pelvis': 1 - t}
        a, b = sstep(0.99, 1.10, y), sstep(1.13, 1.27, y)
        w = {'pelvis': 1 - a, 'spine1': a * (1 - b), 'spine2': b}
        s = (np.array([ax, y, z]) - S_L) @ ARM1; u = 0.9 * sstep(-0.095, 0.075, s) * sstep(0.10, 0.17, ax) * sstep(1.27, 1.40, y); c = 0.75 * sstep(0.06, 0.15, ax) * sstep(1.33, 1.44, y)
        w = {k: v * (1 - u) * (1 - c) for k, v in w.items()}; w['clav' + sd] = c * (1 - u); w['uarm' + sd] = u
        if y > 1.485: n = 0.35 * sstep(1.485, 1.52, y); w = {k: v * (1 - n) for k, v in w.items()}; w['neck'] = n
        return w
    rows = []                                                                         # (points, v pixel)
    dirs = np.stack([np.sin(TH), 0 * TH, np.cos(TH)], 1)
    for y, vp in [(0.768, 69.5), (0.835, 60.5), (0.905, 51.5), (0.972, 43.5), (0.977, 42.5), (1.020, 36.0), (1.026, 35.0), (1.070, 30.5), (1.140, 25.0), (1.230, 18.5), (1.312, 13.0),
                  (1.362, 10.0), (1.410, 7.5)]:
        g = cast((0, y, 0), dirs, mask('tunic'))
        if y > 1.2:                                                                   # do not run out along the sleeve
            r = np.linalg.norm(g[:, [0, 2]], axis=1); g[:, [0, 2]] *= (np.minimum(r, np.where(np.abs(np.sin(TH)) > 0.99, 0.170, 0.168)) / r)[:, None]
        rows.append([g, vp])
    # shoulder line: from the collar bones over the shoulder tops, then the collar
    ax = np.abs(np.sin(TH)); fr = np.cos(TH)
    tgt = np.stack([np.sin(TH) * np.where(ax > 0.8, 0.143, 0.122), 1.450 + 0.004 * ax ** 4 + np.where(fr < 0, 0.014, 0) * -fr, np.where(fr > 0, 0.075, 0.100) * fr - 0.010], 1)
    o = np.array([0, 1.36, -0.005]); rows.append([cast(o, tgt - o, mask('tunic')), 4.8])
    tgt = np.stack([np.sin(TH) * 0.074, 1.490 - 0.006 * fr + 0.004 * ax, fr * 0.070 - 0.020], 1); o = np.array([0, 1.42, -0.015]); rows.append([cast(o, tgt - o, mt), 2.6])
    c = np.stack([np.sin(TH) * 0.0655, 1.521 - 0.12 * (fr * 0.066 - 0.018), fr * 0.0665 - 0.019], 1); rows.append([c, 0.8])
    HOLE = {(j, k) for j in (11, 12) for k in (4, 12)}                                 # vertices inside the armholes
    R = []
    for j, (g, vp) in enumerate(rows):
        R.append([None if (j, k) in HOLE else M.vert(g[k], (U[k], vp), 0, 'tunic', tw(g[k]), mt) for k in range(17)])
    hem = [M.vert(g_ * [0.93, 1, 0.93] + [0, 0.05, 0], (U[k], 68.0), 0, 'tunic', tw(g_), None) for k, g_ in enumerate(rows[0][0])]     # inside of the hem
    M.quads(hem, R[0])
    for j in range(len(R) - 1): M.quads(R[j], R[j + 1])
    TJ, TK = 10, None
    # ------------------------------------------------------------ sleeves: 10 around, first ring welded to the armhole
    for side in (1, -1):
        X = np.array([side, 1, 1.0]); sd = 'L' if side > 0 else 'R'; c0 = 12 if side > 0 else 4; f = c0 - side; b = c0 + side
        ring0 = [(13, c0), (13, f), (12, f), (11, f), (10, f), (10, c0), (10, b), (11, b), (12, b), (13, b)]
        ang = np.arange(10) * 36 * deg; order = np.r_[5:10, 0:6]                       # seam on the inside (index 5)
        up = np.array([0.8829, 0.4695, 0]); fz = np.array([0, 0, 1.0])
        def au(i): return 0.8 + 62.4 * i / 10
        prev = [M.vert(rows[ring0[k][0]][0][ring0[k][1]], (au(i), 70.8), 0, 'tunic', tw(rows[ring0[k][0]][0][ring0[k][1]]), mt) for i, k in enumerate(order)]
        for s in (0.040, 0.100, 0.180, 0.245, 0.290, 0.335, 0.395, 0.465, 0.522, 0.543, 0.538):
            lip = s == 0.538
            c = S_L + s * ARM1 if s < 0.29 else E_L + (s - 0.29) * ARM2
            ax_ = ARM1 if s < 0.27 else (ARM2 if s > 0.31 else (ARM1 + ARM2) / np.linalg.norm(ARM1 + ARM2))
            if s < 0.15:                                                              # the ring planes turn from upright (armhole) to square on the arm
                ax_ = np.array([0.985, -0.17, 0]) if s < 0.1 else np.array([0.84, -0.54, 0]); ax_ /= np.linalg.norm(ax_)
            u_ = up - ax_ * (up @ ax_); u_ /= np.linalg.norm(u_); w_ = np.cross(ax_, u_); w_ *= np.sign(w_[2])
            D = np.cos(ang)[:, None] * u_ + np.sin(ang)[:, None] * w_
            if lip: g = c + D * 0.026
            else: g = cast(c, D, mask('tunic'), 0.7, 0.12)
            if s < 0.15: g = c + (g - c) * (1 - (0.13 if s < 0.1 else 0.07) * np.clip(np.cos(ang), 0, 1))[:, None]      # the arms hang lower than in the bind pose: no square shoulders
            h = 'elbow' + sd; ua, fa = 'uarm' + sd, 'farm' + sd
            if s < 0.2:
                t = sstep(-0.075, 0.085, s); w = {ua: t, 'clav' + sd: 1 - t}
            elif s < 0.29: w = blend(ua, h, sstep(0.20, 0.29, s) * 0.9)
            elif s == 0.29: w = {h: 1}
            else: w = blend(h, fa, sstep(0.29, 0.385, s) * 0.9 + 0.1)
            if s > 0.53: w = {fa: 0.85, 'hand' + sd: 0.15}
            cur = [M.vert(g[k] * X, (au(i), 71.5 + min(s, 0.543) / 0.543 * 55.7), 0, 'tunic', w, None if lip else mt) for i, k in enumerate(order)]
            M.quads(prev, cur, side < 0); prev = cur
        # -------------------------------------------------------- hands: 8 around, knuckles and curled fingers, thumb
        H, HW, HN = HAND, S_HW, S_HN; hd, fg = 'hand' + sd, 'fing' + sd; mh = mask('hands')
        def hp(l, w, n): return W_L + l * H + w * HW + n * HN
        an = np.array([0, 40, 90, 140, 180, 220, 270, 320]) * deg; prev = None; oh = np.r_[4:8, 0:5]     # 0 = thumb side, 90 = back
        curl = [(-0.030, 0, 0, 0, .030), (0.010, 0, 0, 0, .030), (0.042, 0, 0, 0, .060), (0.084, 0.0, 0.0, -0.25, .06), (0.122, 0, -0.010, -0.65, .06), (0.150, 0, -0.027, -0.9, .06)]
        for i, (l, w0, n0, tilt, rm) in enumerate(curl):
            ax_ = H * np.cos(tilt) + HN * np.sin(tilt); nn = np.cross(HW, ax_); nn *= np.sign(nn @ HN); c = hp(l, w0, n0)
            D = np.cos(an)[:, None] * HW + np.sin(an)[:, None] * nn * (1 if i < 2 else 0.8)
            if i == 2: q = cast(c, D, mh, 0, 0.12); q[0] = c + HW * 0.041
            else: q = cast(c, D, mh, 0, 0.12)
            if i == len(curl) - 1: pass
            w = {'farm' + sd: 0.75, hd: 0.25} if i == 0 else {hd: 1} if i < 3 else {hd: 0.5, fg: 0.5} if i == 3 else {fg: 1}
            cur = [M.vert(q[k] * X, (73.5 + 36.0 * j / 8, 78.0 + [0, 8, 17, 28, 38, 45][i]), 1, 'skin', w, mh) for j, k in enumerate(oh)]
            if prev: M.quads(prev, cur, side > 0)
            prev = cur
        tip = M.vert(hp(0.158, 0.001, -0.040) * X, (91.5, 126.0), 1, 'skin', {fg: 1}, mh)
        for k in range(8): M.tri(*((prev[k], prev[k + 1], tip) if side < 0 else (prev[k + 1], prev[k], tip)))
        prev = None                                                                    # thumb: 5 around
        t0, t1, t2 = hp(0.030, 0.024, -0.009), hp(0.066, 0.052, -0.020), hp(0.095, 0.053, -0.032)
        for i, (c, ax_, vp) in enumerate([(t0, t1 - t0, 79), (t0 * .25 + t1 * .75, t1 - t0, 96), (t1 * .35 + t2 * .65, t2 - t1, 112)]):
            ax_ = ax_ / np.linalg.norm(ax_); u_ = HN - ax_ * (HN @ ax_); u_ /= np.linalg.norm(u_); w_ = np.cross(ax_, u_); r = [0.0125, 0.0118, 0.0108][i]
            g = [c + r * (np.cos(a) * u_ + np.sin(a) * w_) for a in np.arange(5) * 72 * deg]
            cur = [M.vert(g[k % 5] * X, (113 + 13.0 * k / 5, vp), 1, 'skin', {hd: 1}, mh) for k in range(6)]
            if prev: M.quads(prev, cur, side < 0)
            prev = cur
        tip = M.vert((t2 + 0.0085 * (t2 - t1) / np.linalg.norm(t2 - t1)) * X, (119.5, 122.0), 1, 'skin', {hd: 1}, mh)
        for k in range(5): M.tri(*((prev[k], prev[k + 1], tip) if side > 0 else (prev[k + 1], prev[k], tip)))
        # -------------------------------------------------------- trousers: 10 around, seam on the inside
        an = np.arange(11) * 36 * deg; prev = None; mtr = mask('trousers'); th, sh, kn, ft, to = (n + sd for n in ('thigh', 'shin', 'knee', 'foot', 'toe'))
        D = np.stack([-np.cos(an), 0 * an, np.sin(an)], 1); D[[0, 10]] = [-1, 0, 0]
        for y, w in [(0.875, {th: 1}), (0.750, {th: 1}), (0.600, {th: .8, kn: .2}), (0.550, {th: .35, kn: .65}), (0.510, {kn: 1}), (0.470, {kn: .65, sh: .35}),
                     (0.420, {kn: .15, sh: .85}), (0.375, {sh: 1}), (0.340, {sh: 1})]:
            c = np.array([np.interp(y, [0.35, 0.51, 0.90], [0.102, 0.100, 0.090]), y, np.interp(y, [0.35, 0.51, 0.90], [-0.012, 0.008, -0.004])])
            g = cast(c, D, mtr, 0.7, 0.15) if y > 0.35 else c + D * 0.050
            if y > 0.8: g = c + (g - c) * 0.80
            cur = [M.vert(g[k] * X, (64.8 + 62.4 * k / 10, 71 + (0.875 - y) / 0.535 * 56), 0, 'trousers', w, mtr) for k in range(11)]
            if prev: M.quads(prev, cur, side > 0)
            prev = cur
        # -------------------------------------------------------- boots: 8 around; the ring planes turn from level to upright
        an = np.arange(9) * 45 * deg; prev = None; mbt = mask('boots')
        for i, (c, tilt, vp, w) in enumerate([((.102, .343, -.014), 0, 77, {sh: 1}), ((.102, .345, -.014), -6, 78.0, {sh: 1}), ((.1025, .270, -.016), 0, 86, {sh: 1}), ((.103, .180, -.018), 0, 94, {sh: 1}),
                ((.104, .125, -.018), 8, 100, {sh: .6, ft: .4}), ((.104, .092, -.006), 38, 106, {ft: .85, sh: .15}), ((.106, .062, .035), 72, 112, {ft: 1}), ((.110, .040, .092), 88, 117, {ft: .75, to: .25}),
                ((.111, .034, .130), 90, 121, {ft: .2, to: .8}), ((.111, .027, .172), 90, 124.5, {to: 1})]):
            t = tilt * deg; f_ = np.array([0, np.sin(t), np.cos(t)]); D = -np.cos(an)[:, None] * [1, 0, 0] + np.sin(an)[:, None] * f_
            c = np.array(c); g = c + D * 0.054 if i == 0 else cast(c, D, mbt, 0.6, 0.16)
            cur = [M.vert(g[k] * X, (0.8 + 70.4 * k / 8, vp), 1, 'boots', w, mbt if i else None) for k in range(9)]
            if prev: M.quads(prev, cur, side > 0)
            prev = cur
        tip = M.vert(cast(np.array([[.111, .024, .17]]), np.array([[0, 0, 1.0]]), mbt, 0, .08)[0] * X, (36, 127.3), 1, 'boots', {to: 1}, mbt)
        for k in range(8): M.tri(*((prev[k], prev[k + 1], tip) if side < 0 else (prev[k + 1], prev[k], tip)))
    # ------------------------------------------------------------ head: 18 columns, dense at the front, seam at the back
    A = np.array([-180, -148, -118, -92, -66, -44, -27, -13, -5.5, 0, 5.5, 13, 27, 44, 66, 92, 118, 148, 180.0]); TH = A * deg
    UH = 0.8 + 126.4 * np.interp(A, [-180, -92, -66, -44, -27, 0, 27, 44, 66, 92, 180], [0, .15, .215, .29, .38, .5, .62, .71, .785, .85, 1])
    mh = mask('skin', 'hair'); prev = None
    neck = [(1.485, 1.4850, 76, {'spine2': .5, 'neck': .5}), (1.530, 1.5350, 72, {'neck': .9, 'head': .1})]
    rowsH = [(1.553, 1.578, 67.0), (1.576, 1.600, 61.5), (1.595, 1.617, 57.0), (1.612, 1.634, 52.0), (1.6245, 1.645, 48.0), (1.637, 1.657, 44.0), (1.653, 1.670, 39.5), (1.672, 1.682, 34.5), (1.688, 1.694, 29.5),
             (1.704, 1.706, 25.0), (1.726, 1.726, 20.0), (1.752, 1.752, 14.0), (1.7865, 1.784, 7.0)]
    dirs = np.stack([np.sin(TH), 0 * TH, np.cos(TH)], 1); fr = 0.5 + 0.5 * np.cos(TH)
    allr = [(yf, yb, v, w, -0.016 if i else -0.03) for i, (yf, yb, v, w) in enumerate(neck)] + [(yf, yb, v, None, None) for yf, yb, v in rowsH]
    for i, (yf, yb, vp, w, zc) in enumerate(allr):
        y = yb + (yf - yb) * sstep(0, 1, fr) if i > 1 else np.full(19, yf)
        if i < 2: O_ = np.stack([0 * TH, y, 0 * TH + zc], 1); D = dirs
        else:
            zo = np.interp(i, [2, 4, 9, 14], [0.010, 0.006, 0.0, -0.012]); O_ = np.stack([0 * TH, y, 0 * TH + zo], 1); D = dirs.copy()
            if i == 2: O_[:, 1] = y + 0.030; D = dirs * 0.055 + [0, -0.030, 0]                                  # under the jaw
        g = cast(O_, D, mask('skin') if i < 2 else mh, 0.6, 0.16)
        if i >= 2: w = {'head': .55, 'neck': .45} if i == 2 else {'head': 1}
        if i in (3, 4): w = None
        if i == len(allr) - 1: pass
        hr = S.hairline(g)
        cur = []
        for k in range(19):
            ww = w or {'head': .7 + .3 * fr[k], 'neck': .3 - .3 * fr[k]}
            cur.append(M.vert(g[k], (UH[k], vp), 1, 'hair' if i > 2 and hr[k] > 0.004 else 'skin', ww, mh))
        if prev: M.quads(prev, cur)
        prev = cur
    top = [M.vert(cast(np.array([[0, 1.72, -.012]]), np.array([[0, 1.0, -0.05]]), mh, .6, .16)[0], (UH[k + 1], 1.0), 1, 'hair', {'head': 1}, mh) for k in range(0, 18, 2)]
    for k in range(18): M.tri(prev[k], prev[k + 1], top[k // 2])
    # ears: a bent leaf on each side
    for side in (1, -1):
        X = np.array([side, 1, 1.0]); base = np.array([0.0745, 1.682, -0.010])
        q = [(-.004, -.028, .008), (-.004, .000, .016), (-.004, .024, .012), (.006, .027, -.006), (.011, .008, -.014), (.004, -.020, -.006), (.0055, .002, .001)]
        ii = [M.vert((base + a) * X, (UH[15 if side > 0 else 3] + side * (-a[2] * 260), 32.5 - a[1] * 300), 1, 'skin', {'head': 1}, None) for a in map(np.array, q)]
        for a, b in [(0, 1), (1, 2), (2, 3), (3, 4), (4, 5), (5, 0)]: M.tri(*((ii[a], ii[b], ii[6]) if side < 0 else (ii[b], ii[a], ii[6])))
        bk = [M.vert((base + np.array(a)) * X, (UH[16 if side > 0 else 2], 40 - a[1] * 200), 1, 'skin', {'head': 1}, None) for a in [(-.008, .022, -.012), (-.008, -.018, -.010)]]
        for a, b, c in [(3, 4, bk[0]), (4, bk[1], bk[0]), (4, 5, bk[1])]:
            a_, b_ = ii[a], (ii[b] if b < 7 else b); M.tri(*((a_, b_, c) if side > 0 else (b_, a_, c)))
    return finish(M)

S_HW = np.array([0.0, 0.158, 0.987]); S_HW = S_HW - HAND * (S_HW @ HAND); S_HW /= np.linalg.norm(S_HW)
S_HN = np.cross(S_HW, HAND); S_HN /= np.linalg.norm(S_HN); S_HN = S_HN if S_HN[0] > 0 else -S_HN

def finish(M):
    P = np.array(M.P); T = np.array(M.T); UV = np.array(M.UV, float); n = len(P)
    fn = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]]); keep = np.linalg.norm(fn, axis=1) > 1e-9; T, fn = T[keep], fn[keep]
    used = np.unique(T); new = np.full(n, -1); new[used] = np.arange(len(used)); T = new[T]; P, UV, n = P[used], UV[used], len(used)      # drop what no triangle uses
    for a in ('PG', 'CL', 'W', 'NM'): setattr(M, a, [getattr(M, a)[i] for i in used])
    key = {}; rep = np.array([key.setdefault(tuple(np.round(p * 1e5).astype(int)), i) for i, p in enumerate(P)])     # weld seams for the normals
    N = np.zeros((n, 3))
    for c in range(3): np.add.at(N, rep[T[:, c]], fn)
    N = N[rep]; N /= np.maximum(np.linalg.norm(N, axis=1), 1e-12)[:, None]
    g = S.grad(P[T].mean(1), S.ALL, 0.0, 0.004); s_ = (g * fn).sum(1) / np.linalg.norm(fn, axis=1); cl = np.array(M.CL)[T[:, 0]]
    print('faces that look inwards:', {CLASSES[c]: int((s_[cl == c] < -0.2).sum()) for c in range(5)}, 'of', np.bincount(cl))
    for m in set(M.NM) - {None}:                                                        # smoother normals from the sculpt without folds
        i = np.array([k for k in range(n) if M.NM[k] == m]); g = S.grad(P[i], m, 0.0, 0.004 if m & 8 else 0.008)
        ok = (g * N[i]).sum(1) > 0.5; g = np.where(ok[:, None], 0.6 * g + 0.4 * N[i], N[i]); N[i] = g / np.linalg.norm(g, axis=1)[:, None]
    return dict(P=P, N=N, UV=UV, PG=np.array(M.PG), CL=np.array(M.CL), W=M.W, T=T, rep=rep)

if __name__ == '__main__':
    m = build(); print(len(m['P']), 'verts', len(m['T']), 'tris', 'page tris', np.bincount(m['PG'][m['T'][:, 0]]), 'height', m['P'][:, 1].max())
