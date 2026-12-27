"""Collision height field: the rendered shore mesh sampled on a 2 m grid (terrain function outside of it)."""
import numpy as np
from common import H
ZA = (-96.0, -200.0, 96.0, -80.0)
def mesh_height(X, Z, st=4.0):
    fx = (X - ZA[0]) / st; fz = (Z - ZA[1]) / st; a = np.clip(np.floor(fx), 0, 47); b = np.clip(np.floor(fz), 0, 29); u = np.clip(fx - a, 0, 1); v = np.clip(fz - b, 0, 1)
    x0 = ZA[0] + a * st; z0 = ZA[1] + b * st; h0, h1, h2, h3 = H(x0, z0), H(x0 + st, z0), H(x0 + st, z0 + st), H(x0, z0 + st)
    return np.where(v >= u, h0 + (h2 - h3) * u + (h3 - h0) * v, h0 + (h1 - h0) * u + (h2 - h1) * v)
def heightfield(P=None, T=None):
    x0, z0, cell, nx, nz = -100.0, -204.0, 2.0, 101, 75
    X, Z = np.meshgrid(x0 + cell * np.arange(nx), z0 + cell * np.arange(nz), indexing='ij')
    ins = (X >= ZA[0]) & (X <= ZA[2]) & (Z >= ZA[1]) & (Z <= ZA[3])
    return np.where(ins, mesh_height(X, Z), H(X, Z)), dict(x0=x0, z0=z0, cell=cell, nx=nx, nz=nz)
