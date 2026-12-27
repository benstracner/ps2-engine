"""Shared by all lakehouse tools: paths, sun and sky, noise, terrain height, tonemapping, cabin placement."""
import json, math, os
import numpy as np

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
B = os.path.join(ROOT, 'build'); SRC = os.path.join(ROOT, 'textures_src'); os.makedirs(B, exist_ok=True)
PAGE = 128
SEED = 11
SUN = np.array([-0.42, 0.105, 0.90]); SUN /= np.linalg.norm(SUN)      # towards the sun: low, beyond the lake
SUN_H = SUN[[0, 2]] / np.linalg.norm(SUN[[0, 2]])
SUN_COL = np.array([1.0, 0.60, 0.30]); SUN_E = 9.0; SKY_SCALE = 0.55
UP = np.array([0, 1.0, 0])
EXPOSURE_OUT = 2.4
EXPOSURE_IN = 3.6
SKY_VIS = 0.66              # the sky and the haze are shown darker than they shine, so the sunset keeps its colour

# ---------------------------------------------------------------- cabin placement: local room frame -> world
CX, CZ, FLOOR_Y = 4.0, -108.0, 2.06          # room centre on the shore, height of the varnished floor
def to_world(p):
    """Local (room of interior/tools/build_scene.py, y = 0 at the floor) -> world: turned 180 degrees about y."""
    p = np.asarray(p, float); return np.stack([CX - p[..., 0], FLOOR_Y + p[..., 1], CZ - p[..., 2]], -1)
def dir_world(d):
    d = np.asarray(d, float); return np.stack([-d[..., 0], d[..., 1], -d[..., 2]], -1)
JETTY = dict(x=-12.0, z0=-98.0, z1=-66.0, w=2.3, y=0.75)

# ---------------------------------------------------------------- noise
def _hash(ix, iz, s):
    h = (ix.astype(np.int64) * 374761393 + iz.astype(np.int64) * 668265263 + s * 1442695041) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((h ^ (h >> 16)) & 0xFFFFFF) / float(0xFFFFFF)
def vnoise(x, z, s=0):
    x = np.asarray(x, np.float64); z = np.asarray(z, np.float64)
    ix = np.floor(x); iz = np.floor(z); fx = x - ix; fz = z - iz
    fx = fx * fx * (3 - 2 * fx); fz = fz * fz * (3 - 2 * fz)
    return (_hash(ix, iz, s) * (1 - fx) + _hash(ix + 1, iz, s) * fx) * (1 - fz) + (_hash(ix, iz + 1, s) * (1 - fx) + _hash(ix + 1, iz + 1, s) * fx) * fz
def fbm(x, z, o=4, s=0):
    v = 0.0; a = 0.5; f = 1.0; t = 0.0
    for i in range(o): v = v + a * vnoise(x * f, z * f, s + i * 17); t += a; a *= 0.5; f *= 2.03
    return v / t
def smoothstep(a, b, x):
    t = np.clip((np.asarray(x, np.float64) - a) / (b - a), 0, 1); return t * t * (3 - 2 * t)
def nrm(v): v = np.asarray(v, float); return v / np.linalg.norm(v)

# ---------------------------------------------------------------- terrain
MC = np.array([0.0, 60.0])            # centre of the mountain ring
SUN_ANG = math.atan2(SUN_H[0], SUN_H[1])
def lake_L(x, z):
    return (x / 195) ** 2 + ((z - 45) / 135) ** 2 + 0.28 * (fbm(x * 0.006 + 3, z * 0.006, 3, 7) - 0.5)

LAYERS = ((300.0, 110.0, 80.0, 0.0060, 0.88), (980.0, 260.0, 190.0, 0.0028, 0.92), (1950.0, 450.0, 340.0, 0.0014, 0.90),
          (3900.0, 900.0, 520.0, 0.0007, 0.70))     # radius, width, amplitude, ridge frequency, suppression in the sun gap

def H(x, z):
    x = np.asarray(x, np.float64); z = np.asarray(z, np.float64)
    L = lake_L(x, z)
    base = np.where(L < 1, -11.0 * np.clip(1 - L, 0, 1) ** 0.55, 12.0 * (1 - np.exp(-np.clip(L - 1, 0, None) / 2.5)))
    dx, dz = x - MC[0], z - MC[1]; r = np.hypot(dx, dz) + 1e-6
    ang = np.arctan2(dx, dz); dang = np.angle(np.exp(1j * (ang - SUN_ANG)))
    gap = np.exp(-(dang / 0.27) ** 2)                      # a notch in the ridges where the sun goes down
    south = 0.62 + 0.38 * np.clip(dz / r + 0.3, 0, 1)      # lower hills behind the walkable shore
    m = 0.0
    for k, (R, w, amp, f, gs) in enumerate(LAYERS):
        rn = 1 - np.abs(2 * fbm(x * f + 11 * k, z * f - 7 * k, 5, 21 + k) - 1)
        m = m + amp * smoothstep(R - w, R + w, r) * (0.22 + 0.95 * rn ** 2.0) * (1 - gs * gap) * (south if k < 2 else 1.0)
    hills = (fbm(x * 0.02, z * 0.02, 3, 31) - 0.5) * (1.2 + 10 * smoothstep(250, 500, r))
    isl = 13.5 * np.exp(-((x - 72) ** 2 + (z - 92) ** 2) / (2 * 15.0 ** 2)) * (0.8 + 0.4 * fbm(x * 0.15, z * 0.15, 2, 61))
    return base + isl + m + np.where(L < 1, 0, hills * smoothstep(1.0, 1.3, L))

def fmask(x, z, h=None):
    """Conifer forest cover 0..1 (canopy texture on distant terrain, where the trees stand)."""
    x = np.asarray(x, np.float64); z = np.asarray(z, np.float64)
    if h is None: h = H(x, z)
    steep = np.abs(H(x + 4, z) - H(x - 4, z)) / 8 + np.abs(H(x, z + 4) - H(x, z - 4)) / 8
    thr = 0.31 + 0.15 * smoothstep(200, 420, h)
    f = smoothstep(thr, thr + 0.08, fbm(x * 0.0042 + 1.7, z * 0.0042 - 3.1, 4, 41))
    f = f * (1 - smoothstep(340, 450, h)) * (1 - smoothstep(0.75, 1.05, steep)) * smoothstep(1.12, 1.4, lake_L(x, z))
    # woods on the slopes behind the shore, open towards the cabin
    g = smoothstep(0.36, 0.44, fbm(x * 0.0075 + 9.2, z * 0.0075 + 2.2, 3, 47)) * smoothstep(-228, -250, z) * (1 - smoothstep(0.75, 1.0, steep)) * (1 - smoothstep(300, 420, h))
    f = np.maximum(f, g)
    meadow = smoothstep(-120, -70, x) * (1 - smoothstep(60, 110, x)) * smoothstep(-260, -215, z) * (1 - smoothstep(-90, -40, z))
    return f * (1 - meadow)

def normal_at(x, z, e=0.5):
    gx = (H(x + e, z) - H(x - e, z)) / (2 * e); gz = (H(x, z + e) - H(x, z - e)) / (2 * e)
    n = np.stack([-gx, np.ones_like(gx), -gz], -1); return n / np.linalg.norm(n, axis=-1, keepdims=True)

# ---------------------------------------------------------------- the worn path from the porch steps to the jetty
PATH = np.array([(1.25, -101.2), (0.7, -100.0), (-1.2, -99.0), (-4.2, -98.6), (-7.5, -98.75), (-10.2, -98.9), (-12.0, -98.4), (-12.0, -97.4)])
def _curve(P, n=14):
    Q = np.concatenate([[2 * P[0] - P[1]], P, [2 * P[-1] - P[-2]]]); out = []
    for i in range(1, len(Q) - 2):
        for t in np.arange(n) / n:
            a, b, c, d = Q[i - 1:i + 3]
            out.append(0.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t + (3 * b - a - 3 * c + d) * t ** 3))
    return np.array(out + [P[-1]])
PATH_C = _curve(PATH)
def path_dist(x, z):
    x = np.asarray(x, float); z = np.asarray(z, float); d = np.full(x.shape, 1e9)
    for a, b in zip(PATH_C[:-1], PATH_C[1:]):
        e = b - a; t = np.clip(((x - a[0]) * e[0] + (z - a[1]) * e[1]) / (e @ e), 0, 1)
        d = np.minimum(d, np.hypot(x - a[0] - e[0] * t, z - a[1] - e[1] * t))
    return d

# ---------------------------------------------------------------- light and tonemapping
def srgb2lin(c): return np.power(np.clip(c, 0, None), 2.2)
def lin2srgb(c): return np.power(np.clip(c, 0, 1), 1 / 2.2)
def aces(x): return np.clip(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0, 1)

def grade(lin, exposure=EXPOSURE_OUT):
    x = aces(lin * exposure)
    lum = (x @ np.array([0.2126, 0.7152, 0.0722]))[..., None]
    x = lum + (x - lum) * 1.05
    shadow = np.clip(1 - lum * 3, 0, 1); high = np.clip(lum * 2 - 1, 0, 1)
    x = x * (1 + shadow * np.array([-0.05, 0.0, 0.08]) + high * np.array([0.05, 0.01, -0.06]))   # teal shadows, warm highs
    x = x + 0.010 * shadow
    return lin2srgb(np.clip(x, 0, 1))

def sky_rgb(d):
    """Vectorised twin of sky() in tools/bake.c (radiance)."""
    d = np.asarray(d, float); d = d / np.linalg.norm(d, axis=-1, keepdims=True); h = d[..., 1]
    sh = np.array([SUN_H[0], 0, SUN_H[1]])
    dh = np.stack([d[..., 0], np.zeros_like(h), d[..., 2]], -1); dh = dh / np.maximum(np.linalg.norm(dh, axis=-1, keepdims=True), 1e-6)
    az = (0.5 + 0.5 * (dh @ sh)) ** 2
    hor = np.array([1.00, 0.60, 0.36]) * az[..., None] + np.array([0.52, 0.52, 0.70]) * (1 - az[..., None])
    t = np.clip(h, 0, None) ** 0.42
    c = hor * (1 - t[..., None]) + np.array([0.16, 0.30, 0.62]) * t[..., None]
    cs = d @ SUN
    c = c + np.array([1.0, 0.62, 0.30]) * (np.exp((cs - 1) * 10.0) * 1.6 + np.exp((cs - 1) * 180.0) * 6.0)[..., None]
    c = np.where((h < 0)[..., None], np.array([0.10, 0.10, 0.11]), c)
    return c * SKY_SCALE

VIEW = np.array([0.0, 2.0, -118.0]); HAZE_D = 4300.0
def aerial(L, P):
    """Precomputed aerial perspective from the walkable area: extinction + direction-dependent in-scatter."""
    dv = P - VIEW; dist = np.linalg.norm(dv, axis=1)
    dirn = dv / np.maximum(dist[:, None], 1e-3)
    dirn[:, 1] = np.clip(dirn[:, 1], 0.015, 0.08)
    T = np.exp(-(dist / HAZE_D) ** 1.35)[:, None]           # clear air close by, haze gathers with distance
    return L * T + sky_rgb(dirn) * 0.95 * SKY_VIS * (1 - T)

def save_atomic(path, fn):
    tmp = path + '.tmp' + os.path.splitext(path)[1]; fn(tmp); os.replace(tmp, path)

# mesh flags used between the tools (translated to the contract's names in compose.py)
F_BLEND, F_CUTOUT, F_TWOSIDED, F_ADD, F_NOREFLECT, F_WATER, F_SCROLL, F_NOFOG, F_MUL = 1, 2, 4, 8, 32, 256, 512, 1024, 2048
