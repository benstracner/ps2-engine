"""Python access to sculpt.c (built on demand into build/, called in parallel threads)."""
import ctypes, os, subprocess
import numpy as np
from concurrent.futures import ThreadPoolExecutor
from skeleton import *

HERE = os.path.dirname(os.path.abspath(__file__)); BUILD = os.path.join(HERE, 'build'); os.makedirs(BUILD, exist_ok=True)
_so, _c = os.path.join(BUILD, 'sculpt.so'), os.path.join(HERE, 'sculpt.c')
if not os.path.exists(_so) or os.path.getmtime(_so) < os.path.getmtime(_c):
    subprocess.check_call(['cc', '-O3', '-ffast-math', '-shared', '-fPIC', '-o', _so, _c, '-lm'])
_L = ctypes.CDLL(_so); _pool = ThreadPoolExecutor(6); _F = ctypes.POINTER(ctypes.c_float); _I = ctypes.POINTER(ctypes.c_int)
PARTS = ['tunic', 'trousers', 'boots', 'skin', 'ear', 'hair', 'hands']; ALL = 127
def mask(*names): return sum(1 << PARTS.index(n) for n in names)

def norm(v): return np.sqrt((v * v).sum(-1))
def sstep(a, b, x): t = np.clip((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t)
def scene(P, m=ALL, folds=1.0):
    """distance and nearest part of each point"""
    P = np.ascontiguousarray(P, np.float32); D = np.empty(len(P), np.float32); M = np.empty(len(P), np.int32)
    def run(a, b): _L.eval(P[a:b].ctypes.data_as(_F), int(b - a), int(m), ctypes.c_float(folds), D[a:b].ctypes.data_as(_F), M[a:b].ctypes.data_as(_I))
    e = np.linspace(0, len(P), 25).astype(int).tolist(); list(_pool.map(run, e[:-1], e[1:])); return D, M
def dist(P, m=ALL, folds=1.0): return scene(P, m, folds)[0]
def hairline(P):
    P = np.ascontiguousarray(P, np.float32); D = np.empty(len(P), np.float32); _L.eval_hairline(P.ctypes.data_as(_F), len(P), D.ctypes.data_as(_F)); return D
def grad(P, m=ALL, folds=1.0, e=0.0015):
    g = np.stack([dist(P + e * np.eye(3)[i], m, folds) - dist(P - e * np.eye(3)[i], m, folds) for i in range(3)], 1)
    return g / np.maximum(norm(g), 1e-9)[:, None]
