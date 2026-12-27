"""Clips a face's outline to a window of its (s, t) parameters."""
import numpy as np
def face_poly(f, s0=0.0, t0=0.0, s1=1.0, t1=1.0):
    """The face's outline inside the (s, t) window, as a convex polygon (list of 2-vectors)."""
    poly = [np.array(p, float) for p in (f['poly'] or [(0, 0), (1, 0), (1, 1), (0, 1)])]
    for ax, lim, sg in ((0, s0, 1), (0, s1, -1), (1, t0, 1), (1, t1, -1)):
        out = []
        for i in range(len(poly)):
            a, b = poly[i], poly[(i + 1) % len(poly)]; da, db = sg * (a[ax] - lim), sg * (b[ax] - lim)
            if da >= 0: out.append(a)
            if (da > 1e-12 and db < -1e-12) or (da < -1e-12 and db > 1e-12): out.append(a + (b - a) * (da / (da - db)))
        poly = out
        if len(poly) < 3: return []
    return poly
