"""Animation clips of the stand-in, authored from gait data (stride, stance share, joint ranges) and solved with IK, then
sampled into keyframes: local rotations per bone, pelvis offset, foot contacts. Gait phase 0 = left heel strike.
A clip exported from Blender can replace any of these: same fields, bind rotations = identity (see skeleton.py)."""
import os, re
import numpy as np
from scipy.interpolate import CubicSpline, PchipInterpolator
from skeleton import *
import mesh as ME

D = np.pi / 180
# ---------------------------------------------------------------- rotations as matrices, quaternions x y z w
def ax(a, t):
    a = np.asarray(a, float) / np.linalg.norm(a); K = np.array([[0, -a[2], a[1]], [a[2], 0, -a[0]], [-a[1], a[0], 0]]); return np.eye(3) + np.sin(t) * K + (1 - np.cos(t)) * K @ K
rx, ry, rz = (lambda t: ax((1, 0, 0), t)), (lambda t: ax((0, 1, 0), t)), (lambda t: ax((0, 0, 1), t))
def quat(R):
    q = np.array([R[2, 1] - R[1, 2], R[0, 2] - R[2, 0], R[1, 0] - R[0, 1], 1 + np.trace(R)])
    if q[3] < 0.2:                                           # near a half turn: from the largest diagonal element
        i = int(np.argmax(np.diag(R))); j, k = (i + 1) % 3, (i + 2) % 3; q = np.zeros(4)
        q[i] = 1 + R[i, i] - R[j, j] - R[k, k]; q[j] = R[i, j] + R[j, i]; q[k] = R[i, k] + R[k, i]; q[3] = R[k, j] - R[j, k]
    return q / np.linalg.norm(q)
def frame(d, h):                                             # orthonormal frame from a limb direction and a hinge axis
    d = d / np.linalg.norm(d); h = h - d * (h @ d); h = h / np.linalg.norm(h); return np.stack([d, h, np.cross(d, h)], 1)
FLIP = np.diag([-1.0, 1, 1])
def mirror(R): return FLIP @ R @ FLIP

HEEL, BALL = np.array([0, -0.095, -0.055]), np.array([0, -0.095, 0.135])      # contact points relative to the ankle
LEG = [np.linalg.norm(J[B['shinL']] - J[B['thighL']]), np.linalg.norm(J[B['footL']] - J[B['shinL']])]

def foot_path(v):
    """left ankle (z, y), foot pitch (toes up > 0), toe bend and contact kind as functions of the phase, for the clip's settings v"""
    st, du, zc, hs, to = v['stride'], v['duty'], v['zc'], v['heel'] * D, v['toe'] * D
    p1, p2 = v['flat']                                       # flat on the ground between these phases
    def stance(p):
        z0 = zc - st * p
        if p < p1: f = hs * (1 - p / p1) ** 1.5 if hs else 0.0; piv = HEEL; k = 1 if f > 2 * D else 2
        elif p > p2: f = -to * ((p - p2) / (du - p2)) ** 1.6; piv = BALL; k = 3
        else: f, piv, k = 0.0, HEEL, 2
        a = np.array([0, 0.095, z0]) + piv - rx(-f) @ piv; return a[2], a[1], f, (-f if k == 3 else 0.0), k
    e = 1e-3; a0, a1, b0, b1 = stance(du), stance(du - e), stance(0), stance(e)
    ks = [du] + [du + (1 - du) * q for q in v['sw_t']] + [1.0]; dv = lambda i, q0, q1: (q1[i] - q0[i]) / e
    zs = CubicSpline(ks, [a0[0]] + v['sw_z'] + [b0[0]], bc_type=((1, dv(0, a1, a0)), (1, dv(0, b0, b1)))) if v['sw_z'] else None
    ys = CubicSpline(ks, [a0[1]] + v['sw_y'] + [b0[1]], bc_type=((1, dv(1, a1, a0)), (1, max(-0.9, dv(1, b0, b1)))))
    fs = CubicSpline(ks, [a0[2]] + [x * D for x in v['sw_f']] + [b0[2]], bc_type=((1, 0), (1, 0)))
    ts = CubicSpline([du, du + 0.4 * (1 - du), 1.0], [a0[3], 0.1, 0.0], bc_type='clamped')
    def f(p):
        p = p % 1.0
        return stance(p) if p <= du else (float(zs(p)), float(ys(p)), float(fs(p)), float(ts(p)), 0)
    return f

def solve_leg(hip, ankle, R_foot, R_pelvis, side, out=0.10):
    """two-bone IK; the knee points where the foot and the pelvis point, a little outwards. Returns world rotations and the reach ratio"""
    a, b = J[B['shinL']] - J[B['thighL']], J[B['footL']] - J[B['shinL']]
    if side < 0: a, b = a * [-1, 1, 1], b * [-1, 1, 1]
    d = ankle - hip; L = np.linalg.norm(d); r = L / (sum(LEG)); L = min(L, sum(LEG) * 0.9985); dn = d / np.linalg.norm(d)
    fwd = R_foot[:, 2] * 0.5 + R_pelvis[:, 2] * 0.5 + np.array([side * out, 0, 0]); hinge = np.cross(np.array([0, 1.0, 0]) * 0 + -dn, fwd); hinge /= np.linalg.norm(hinge)      # +x for a leg that points down
    ca = (LEG[0] ** 2 + L ** 2 - LEG[1] ** 2) / (2 * LEG[0] * L); th = ax(hinge, -np.arccos(np.clip(ca, -1, 1))) @ dn          # thigh swings forwards
    knee = hip + LEG[0] * th; sh = hip + dn * L - knee; h0 = np.array([1.0, 0, 0])
    return frame(th, hinge) @ frame(a, h0).T, frame(sh, hinge) @ frame(b, h0).T, r

def fk(loc, pel):
    Rw, P = [None] * NB, np.zeros((NB, 3))
    for i in range(NB):
        p = PARENT[i]
        if p < 0: Rw[i] = loc[i]; P[i] = J[i] + pel
        else: Rw[i] = Rw[p] @ loc[i]; P[i] = P[p] + Rw[p] @ (J[i] - J[p])
    return Rw, P

HINGE = np.array([0.8829, 0.4695, 0])                         # elbow axis of the left arm in the bind pose
def arm(pitch, down, elbow, inward=0.0, twist=0.0, wrist=0.0, curl=20 * D, clav=(0, 0)):
    """left arm: pitch > 0 swings back, down = angle from the vertical, elbow flex, inward = forearm across the body"""
    ua = rx(pitch) @ ry(twist) @ rz(down - 28 * D); fa = ax(ME.ARM1, -inward) @ ax(HINGE, -elbow)
    hand = ax(HINGE, -wrist); s = np.sign(np.cross(ME.S_HW, HAND) @ -ME.S_HN); fg = ax(ME.S_HW, s * curl)
    return {'clavL': rz(clav[0]) @ ry(clav[1]), 'uarmL': ua, 'farmL': fa, 'handL': hand, 'fingL': fg}

# ---------------------------------------------------------------- the sword in the right hand
# Worked out on the left hand and mirrored. The handle lies across the palm, leaning towards the fingers; the edge faces where the knuckles do.
S_HW, S_HN, LEANS = ME.S_HW, ME.S_HN, 32 * D
BLADE0, EDGE0 = np.cos(LEANS) * S_HW + np.sin(LEANS) * HAND, np.cos(LEANS) * HAND - np.sin(LEANS) * S_HW
GRIP0 = W_L + 0.070 * HAND - 0.034 * S_HN                       # middle of the fist
FIST, REACH = 74 * D, 0.98
def limit(R, most):                                          # the same rotation, no further than `most`
    q = quat(R); a = 2 * np.arccos(np.clip(abs(q[3]), 0, 1)); n = q[:3] * np.sign(q[3] or 1); return R if a <= most else ax(n, most)
def between(a, b):                                           # shortest rotation that takes direction a to b
    c = np.cross(a, b); n = np.linalg.norm(c); return np.eye(3) if n < 1e-6 else ax(c, np.arctan2(n, a @ b))
def carry(chest, a, point, most=42 * D):
    """right arm `a` (as from arm(), left side) with the blade turned to `point` (body space, not mirrored) as far as the wrist allows"""
    up = mirror(chest) @ a['clavL'] @ a['uarmL'] @ a['farmL']; p = np.array(point, float) * [-1, 1, 1]; p /= np.linalg.norm(p)
    h = limit(between(up @ BLADE0, p), most) @ up; s = np.sign(np.cross(S_HW, HAND) @ -S_HN)
    return {**a, 'handL': up.T @ h, 'fingL': ax(S_HW, s * FIST)}
def reach_arm(chest, sh, wrist, hand, pole):
    """left arm by IK in body space: shoulder, wrist, rotation of the hand, where the elbow points. Returns local rotations, wrist bend, stretch"""
    a, b = 0.290, 0.258; d = wrist - sh; L = np.linalg.norm(d); st = L / (a + b); L = min(L, (a + b) * 0.995); dn = d / np.linalg.norm(d)
    h = np.cross(dn, pole); h /= np.linalg.norm(h); ca = (a * a + L * L - b * b) / (2 * a * L); d1 = ax(h, np.arccos(np.clip(ca, -1, 1))) @ dn
    el = sh + a * d1; d2 = sh + dn * L - el; d2 /= np.linalg.norm(d2); hg = np.cross(d2, d1); hg /= np.linalg.norm(hg)
    ua = frame(d1, hg) @ frame(ME.ARM1, HINGE).T; fa = frame(d2, hg) @ frame(ME.ARM2, HINGE).T
    r = quat(fa.T @ hand); r = r * np.sign(r[3] or 1); tw = 2 * np.arctan2(r[:3] @ ME.ARM2, r[3]); fa = fa @ ax(ME.ARM2, 0.55 * tw)      # the forearm turns with the hand
    return ua, fa, np.arccos(np.clip(d2 @ (hand @ HAND), -1, 1)), st

def bell(p, c, w): d = (p - c + 0.5) % 1.0 - 0.5; return np.exp(-(d / w) ** 2)

GAITS = {   # speed m/s, stride m (two steps), duty = stance share. Angles in degrees, lengths in metres
    'creep': dict(speed=0.80, stride=0.96, duty=0.66, zc=0.285, heel=12, toe=46, flat=(0.10, 0.44), sw_t=[0.36, 0.74], sw_z=[-0.10, 0.235], sw_y=[0.185, 0.125], sw_f=[-34, 4],
                  width=0.072, out=8, bob=0.010, bobp=0.31, sway=0.026, pyaw=3.5, list=2.5, ptilt=2, lean=3.0, cyaw=3.0, nod=0.6, arm_a=9, arm_m=2, arm_d=8.5, elb=17, elb_a=4, inward=8, curl=22, reach=0.990),
    'walk': dict(speed=1.75, stride=1.52, duty=0.595, zc=0.352, heel=22, toe=64, flat=(0.100, 0.25), sw_t=[0.30, 0.70], sw_z=[-0.225, 0.290], sw_y=[0.245, 0.140], sw_f=[-50, 6],
                 width=0.056, out=7, bob=0.025, bobp=0.245, sway=0.022, pyaw=6.5, list=4.0, ptilt=3, lean=4.5, cyaw=6.0, nod=1.2, arm_a=19, arm_m=2, arm_d=8.5, elb=24, elb_a=9, inward=10, curl=26, reach=0.9985),
    'jog': dict(speed=3.20, stride=2.24, duty=0.375, zc=0.293, heel=10, toe=58, flat=(0.06, 0.186), sw_t=[0.30, 0.66], sw_z=[-0.303, 0.239], sw_y=[0.310, 0.265], sw_f=[-68, -6],
                width=0.045, out=6, bob=0.030, bobp=0.40, sway=0.012, pyaw=7.5, list=4.0, ptilt=6, lean=9.0, cyaw=9.0, nod=1.5, arm_a=26, arm_m=10, arm_d=11, elb=72, elb_a=12, inward=22, curl=48, reach=0.985),
    'run': dict(speed=5.00, stride=3.05, duty=0.285, zc=0.276, heel=6, toe=58, flat=(0.05, 0.186), sw_t=[0.30, 0.64], sw_z=[-0.359, 0.175], sw_y=[0.345, 0.310], sw_f=[-84, -16],
                width=0.034, out=5, bob=0.036, bobp=0.382, sway=0.008, pyaw=9.5, list=4.5, ptilt=9, lean=13.5, cyaw=12.0, nod=1.8, arm_a=37, arm_m=12, arm_d=13, elb=88, elb_a=16, inward=28, curl=58, reach=0.985),
}
NF = 32
def gait(v, info):
    path = foot_path(v); W = 2 * np.pi; wave = lambda p: v['bob'] * np.cos(2 * W * (p - v['bobp']))
    def pose(p, base):
        loc = {n: np.eye(3) for n in NAMES}
        yaw = -v['pyaw'] * D * np.cos(W * (p - 0.02)); lst = v['list'] * D * np.sin(W * (p + 0.07)); tilt = v['ptilt'] * D + 0.8 * D * np.cos(2 * W * p)
        loc['pelvis'] = ry(yaw) @ rx(tilt) @ rz(lst); pel = np.array([v['sway'] * np.sin(W * (p - 0.03)), base + wave(p), 0.012 * np.cos(2 * W * (p - 0.1))])
        # chest: turned against the pelvis, a little late; leans; the upper back takes the larger part
        cy = v['cyaw'] * D * np.cos(W * (p - 0.05)); lean = (v['lean'] + v['nod'] * np.cos(2 * W * (p - 0.06))) * D; cr = -0.35 * lst + 1.0 * D * np.sin(W * (p - 0.05))
        chest = ry(cy) @ rx(lean) @ rz(cr); s1 = ry(yaw + (cy - yaw) * 0.40) @ rx(tilt + (lean - tilt) * 0.45) @ rz(lst + (cr - lst) * 0.45)
        loc['spine1'] = loc['pelvis'].T @ s1; loc['spine2'] = s1.T @ chest
        head = ry(0.20 * cy) @ rx((2.0 + 0.25 * v['lean'] + 0.7 * v['nod'] * np.cos(2 * W * (p - 0.13))) * D) @ rz(0.25 * cr); nk = ry(0.55 * cy) @ rx(lean * 0.75 + 4 * D) @ rz(0.6 * cr)
        loc['neck'] = chest.T @ nk; loc['head'] = nk.T @ head
        for sd, q in (('L', p), ('R', p + 0.5)):
            sw = np.cos(W * (q - 0.03)); el = np.cos(W * (q - 0.10)); wr = np.cos(W * (q - 0.16))                # +1 = arm at the back; each joint follows late
            a = arm((v['arm_m'] + v['arm_a'] * sw) * D, (v['arm_d'] + 1.5 * sw) * D, (v['elb'] - v['elb_a'] * el) * D, v['inward'] * (1 - 0.5 * el) * D, -6 * D, (4 - 7 * wr) * D, v['curl'] * D,
                    ((1.5 + 0.05 * v['arm_a']) * D * np.cos(2 * W * (q - 0.1)) * 0.5, 0.16 * v['arm_a'] * sw * D))
            if sd == 'R':                                    # the sword arm is bent, the blade level, and swings less
                r = v['speed'] / 5; a = carry(chest, arm((v['arm_m'] + 4 * r + v['arm_a'] * 0.55 * sw) * D, (v['arm_d'] + 5 + 3 * r + 1.5 * sw) * D, (45 + 12 * r - 0.4 * v['elb_a'] * el) * D, 16 * D, -6 * D, 0, 0,
                    ((1.5 + 0.05 * v['arm_a']) * D * np.cos(2 * W * (q - 0.1)) * 0.5, 0.10 * v['arm_a'] * sw * D)), (-0.08 - 0.10 * r, 0.21 + 0.05 * r - 0.05 * sw, 0.97))      # level, rocking a little with the step
            for k, R in a.items(): loc[k[:-1] + sd] = R if sd == 'L' else mirror(R)
        Rw, P = fk([loc[n] for n in NAMES], pel); worst = 0; con = []
        for sd, s, q in (('L', 1, p), ('R', -1, p + 0.5)):
            z, y, f, tb, k = path(q); Rf = ry(s * v['out'] * D) @ rx(-f); con.append(k)
            ank = np.array([s * v['width'] + 0.0, y, z]); ank[0] += s * 0.012 * np.sin(np.pi * np.clip((q % 1 - v['duty']) / (1 - v['duty']), 0, 1))     # the swinging foot passes slightly outside
            th, sh, r = solve_leg(P[B['thigh' + sd]], ank, Rf, Rw[0], s); worst = max(worst, r)
            loc['thigh' + sd] = Rw[0].T @ th; loc['shin' + sd] = th.T @ sh; loc['foot' + sd] = sh.T @ Rf; loc['toe' + sd] = rx(-tb)
        return loc, pel, con, worst
    base = 0.02
    for _ in range(400):                                      # highest pelvis at which no leg is over-stretched
        w = max(pose(i / NF, base)[3] for i in range(NF))
        if w <= v['reach']: break
        base -= 0.0025
    fr = [pose(i / NF, base)[:3] for i in range(NF)]; kn = [2 * np.arccos(np.clip(quat(f[0]['shinL'])[3], -1, 1)) / D for f in fr]
    info.append('%-6s %.2f m/s, stride %.2f m, %.2f s, pelvis %+.3f m, knee bend %.0f..%.0f deg' % (v['name'], v['speed'], v['stride'], v['stride'] / v['speed'], base, min(kn), max(kn)))
    return dict(name=v['name'], speed=v['speed'], stride=v['stride'], time=v['stride'] / v['speed'], frames=fr)

# Walking while facing a target: the feet travel along `ang` (degrees, + = to the left) and the chest stays to the front.
# `turn` is how far the hips' frame is turned: with the travel when going forwards, by half a turn less when going backwards. The left foot
# keeps to the left of that frame, so going sideways the feet pass in front of and behind each other instead of colliding.
STRAFES = {  # ang, turn, speed, stride
    'fwd_l': (45, 45, 1.50, 1.22), 'side_l': (90, 90, 1.30, 1.02), 'fwd_r': (-45, -45, 1.50, 1.22), 'side_r': (-90, -90, 1.30, 1.02),
    'back': (180, 0, 1.15, 0.98), 'back_l': (135, -45, 1.15, 0.98), 'back_r': (-135, 45, 1.15, 0.98), 'bside_l': (90, -90, 1.30, 1.02), 'bside_r': (-90, 90, 1.30, 1.02),
}
def strafe(name, info):
    ang, turn, speed, S = STRAFES[name]; W = 2 * np.pi; du = 0.62; back = abs(ang - turn) > 90
    d = np.array([np.sin(ang * D), 0, np.cos(ang * D)]); t = turn * D; side = abs(np.sin(t)); n = np.array([np.cos(t), 0, -np.sin(t)])
    hip = 0.42 * t; wid = 0.075 + 0.060 * side; u0 = S * du / 2 + (-0.01 if side > 0.9 else -0.02 if back else -0.02); heel = not back and side < 0.9; to, land = (10 if back else 36) * D, (16 if back else 14 if heel else 5) * D
    def foot(s):
        yaw = 0.55 * t + s * 8 * D; Ry = ry(yaw)
        def stance(q):                                       # rolls over the ball at the end; lands on the heel forwards, on the ball otherwise
            f, piv, k = 0.0, BALL, 2
            if q < 0.10: f = (land if heel else -land) * (1 - q / 0.10) ** 1.5; k = 3; piv, k = (HEEL, 1 if f > 2 * D else 2) if heel else (BALL, 3)
            elif q > 0.40: f = -to * ((q - 0.40) / (du - 0.40)) ** 1.6; k = 3
            return np.array([0, 0.095, 0]) + n * s * wid + d * (u0 - S * q) + Ry @ (piv - rx(-f) @ piv), f, k
        e = 1e-3; (A, fa, _), (A1, _, _), (Z, fz, _), (Z1, _, _) = stance(du), stance(du - e), stance(0), stance(e); L = 1 - du
        v0, v1 = (A - A1) / e, (Z1 - Z) / e; ks = [du, du + 0.32 * L, du + 0.70 * L, 1.0]
        K = np.array([A, A + (Z - A) * 0.26 + n * s * 0.015, A + (Z - A) * 0.80 + n * s * 0.010, Z]); K[1, 1], K[2, 1] = (0.175, 0.150) if back else (0.205, 0.135)
        v1 = v1.copy(); v1[1] = max(-0.9, v1[1]); P = CubicSpline(ks, K, bc_type=((1, v0), (1, v1)))
        F = CubicSpline([du, du + 0.35 * L, 1.0], [fa, (-14 if back else -30) * D, fz], bc_type='clamped')
        def f(q):
            q = q % 1.0
            if q <= du: a, p, k = stance(q)
            else: a, p, k = P(q), float(F(q)), 0
            return a, Ry @ rx(-p), max(-p, 0) if k == 3 else 0.10 * np.sin(np.pi * (q - du) / L) if k == 0 else 0.0, k
        return f
    feet = {1: foot(1), -1: foot(-1)}
    def pose(p, base):
        loc = {m: np.eye(3) for m in NAMES}; c1, s1w = np.cos(W * (p - 0.02)), np.sin(W * (p + 0.07))
        yaw = hip - (4.5 * D * c1 if not back else -3.0 * D * c1) * (1 - 0.6 * side); lst = 2.6 * D * s1w; tilt = (1 if back else 3) * D
        loc['pelvis'] = ry(yaw) @ rx(tilt) @ rz(lst); sway = 0.020 * np.sin(W * (p - 0.03)); pel = n * sway + np.array([0, base + 0.014 * np.cos(2 * W * (p - 0.27)), 0])
        cy = 0.10 * t + 2.5 * D * c1 * (1 - side); lean = (3.0 if back else 5.0) * D; cr = -0.35 * lst - 1.5 * D * np.sin(ang * D)      # the chest leans a little into the travel
        chest = ry(cy) @ rx(lean) @ rz(cr); s1 = ry(yaw + (cy - yaw) * 0.5) @ rx(tilt + (lean - tilt) * 0.45) @ rz(lst + (cr - lst) * 0.45)
        loc['spine1'] = loc['pelvis'].T @ s1; loc['spine2'] = s1.T @ chest; head = rx(2.5 * D); nk = ry(0.5 * cy) @ rx(lean * 0.75 + 4 * D) @ rz(0.5 * cr)
        loc['neck'] = chest.T @ nk; loc['head'] = nk.T @ head
        for sd, q in (('L', p), ('R', p + 0.5)):
            sw = np.cos(W * (q - 0.03)) * (1 - 0.5 * side); el = np.cos(W * (q - 0.10)); wr = np.cos(W * (q - 0.16))
            a = arm((2 + 9 * sw) * D, (12 + 1.5 * sw) * D, (34 - 5 * el) * D, 12 * D, -6 * D, (4 - 4 * wr) * D, 30 * D, (1.5 * D * np.cos(2 * W * (q - 0.1)), 1.2 * sw * D))
            if sd == 'R': a = carry(chest, arm((4 + 5 * sw) * D, (15 + 1.0 * sw) * D, (50 - 3 * el) * D, 14 * D, -6 * D, 0, 0, (1.5 * D * np.cos(2 * W * (q - 0.1)), 1.0 * sw * D)), (0.05, 0.27 + 0.03 * sw, 0.96))      # ready: the point towards the target's chest
            for k, R in a.items(): loc[k[:-1] + sd] = R if sd == 'L' else mirror(R)
        Rw, P = fk([loc[m] for m in NAMES], pel); worst = 0; con = []
        for sd, s, q in (('L', 1, p), ('R', -1, p + 0.5)):
            ank, Rf, tb, k = feet[s](q); con.append(k); th, sh, r = solve_leg(P[B['thigh' + sd]], ank, Rf, Rw[0], s, 0.12); worst = max(worst, r)
            loc['thigh' + sd] = Rw[0].T @ th; loc['shin' + sd] = th.T @ sh; loc['foot' + sd] = sh.T @ Rf; loc['toe' + sd] = rx(-tb)
        return loc, pel, con, worst
    base = 0.0
    while max(pose(i / NF, base)[3] for i in range(NF)) > 0.992: base -= 0.0025
    fr = [pose(i / NF, base)[:3] for i in range(NF)]; gap = min(np.linalg.norm((feet[1](i / 64)[0] - feet[-1](i / 64 + 0.5)[0])) for i in range(64))
    info.append('%-7s %.2f m/s, stride %.2f m, %.2f s, pelvis %+.3f m, ankles never closer than %.2f m' % (name, speed, S, S / speed, base, gap))
    return dict(name=name, speed=speed, stride=S, time=S / speed, frames=fr)

IDLE_POINT = (-0.05, 0.21, 0.98)                                # where the blade points when he stands: ahead, level but for a slight rise (12 degrees)
def idle(info):
    n, T = 40, 6.4; W = 2 * np.pi; fr = []
    def pose(t, base):
        loc = {k: np.eye(3) for k in NAMES}; br = np.sin(2 * W * t - 0.6) + 0.18 * np.sin(4 * W * t - 1.2); sh = np.sin(W * t) + 0.15 * np.sin(3 * W * t + 1)      # two breaths and one shift of weight per loop
        loc['pelvis'] = ry((3 + 1.2 * sh) * D) @ rx(1.0 * D) @ rz(1.5 * sh * D); pel = np.array([0.017 * sh, base - 0.0025 * sh * sh + 0.0015 * br, 0.004 * np.sin(W * t + 1)])
        s1 = ry(1.5 * D) @ rx((1.5 - 0.4 * br) * D) @ rz(-0.3 * sh * D); chest = ry(-1.0 * D) @ rx((3.0 - 1.3 * br) * D) @ rz(-0.9 * sh * D)
        loc['spine1'] = loc['pelvis'].T @ s1; loc['spine2'] = s1.T @ chest; look = np.sin(W * t + 2.2) + 0.4 * np.sin(2 * W * t + 0.5)
        nk = ry(0.8 * look * D) @ rx(5.5 * D) @ rz(-0.3 * sh * D); head = ry(2.6 * look * D) @ rx((3.0 + 0.5 * br) * D) @ rz(0.4 * sh * D); loc['neck'] = chest.T @ nk; loc['head'] = nk.T @ head
        for sd, s in (('L', 1), ('R', -1)):
            a = arm((1.0 + 1.0 * s + 0.5 * sh) * D, (8.5 + 0.6 * br + 0.5 * s * sh) * D, (17 + 3 * s - 0.8 * br) * D, 9 * D, -8 * D, 5 * D, (24 + 3 * s) * D, ((0.8 + 1.3 * br) * D, 0))
            if sd == 'R': a = carry(chest, arm((4 + 0.5 * sh) * D, (14 + 0.6 * br) * D, (44 - 0.8 * br) * D, 16 * D, -8 * D, 0, 0, ((0.8 + 1.3 * br) * D, 0)), IDLE_POINT)
            for k, R in a.items(): loc[k[:-1] + sd] = R if sd == 'L' else mirror(R)
        Rw, P = fk([loc[k] for k in NAMES], pel); worst = 0
        for sd, s, z, o in (('L', 1, 0.045, 10), ('R', -1, -0.045, 14)):
            Rf = ry(s * o * D); th, sn, r = solve_leg(P[B['thigh' + sd]], np.array([s * 0.112, 0.095, z - 0.02]), Rf, Rw[0], s, 0.16); worst = max(worst, r)
            loc['thigh' + sd] = Rw[0].T @ th; loc['shin' + sd] = th.T @ sn; loc['foot' + sd] = sn.T @ Rf
        return loc, pel, [2, 2], worst
    base = 0.02
    while max(pose(i / n, base)[3] for i in range(n)) > 0.990: base -= 0.002
    info.append('idle   %.1f s loop, pelvis %+.3f m' % (T, base))
    return dict(name='idle', speed=0.0, stride=0.0, time=T, frames=[pose(i / n, base)[:3] for i in range(n)])

# Actions play once, from 0 to 1. Key poses in degrees: turn = pelvis about its side axis (forwards > 0), curl = bend of the back, nod = neck and
# head, hip and knee per leg (left, right), foot (toes up > 0), arm = swing forwards, elb = elbow, out = arm away from the body.
# The height is not authored: the lowest point of the body always rests on the ground, unless `air` lifts it.
ACTIONS = {
    'roll': dict(time=0.65, keys=[
        # t     turn curl nod  hipL hipR kneeL kneeR foot arm  elb out air
        (0.00,   14,  10,   4,  48,  20,  50,  44,   4,   20,  40, 14, 0),
        (0.10,   46,  34,  18, 100,  58, 100,  66,  -4,   84,  46, 14, 0),
        (0.20,   92,  62,  60, 116,  92, 108,  84, -16,  102,  92, 18, 0),
        (0.34,  168,  74,  70, 122, 112, 122, 112, -18,   72, 104, 18, 0),
        (0.52,  262,  72,  60, 122, 116, 128, 122, -10,   58,  98, 18, 0),
        (0.66,  334,  52,  32, 122, 108, 128, 118,   8,   56,  72, 16, 0),
        (0.78,  374,  30,   6, 112,  80, 112,  92,   8,   50,  50, 16, 0),
        (1.00,  376,  12,  -4,  52,  20,  56,  44,   4,   22,  38, 13, 0)]),
    'step_back': dict(time=0.42, keys=[
        (0.00,   10,  10,   2,  42,  34,  54,  50,   0,    8,  36, 14, 0),
        (0.16,   16,  14,   0,  62,  44,  66,  44, -14,   22,  46, 20, 0.01),
        (0.42,   12,  14,  -2,  56,  18,  58,  40, -18,   34,  54, 24, 0.075),
        (0.68,   14,  16,  -2,  44,  16,  54,  46,   0,   26,  52, 22, 0.012),
        (0.82,   18,  18,   0,  54,  34,  72,  66,   2,   16,  46, 18, 0),
        (1.00,   10,  10,   0,  36,  18,  46,  40,   2,    8,  34, 13, 0)]),
    'death': dict(time=1.70, keys=[                          # a jolt, down on the knees, a moment there, then forwards onto the chest
        (0.00,    3,   4,   4,  10,   6,  16,  14,   0,    4,  34, 12, 0),
        (0.09,   -5, -14, -12,  12,   6,  34,  30,   4,  -12,  30, 22, 0),
        (0.24,    2,  16,  22,  26,  20,  84,  78, -16,   10,  44, 20, 0),
        (0.33,    5,  26,  34,  10,   6, 100,  96, -40,   12,  34, 14, 0),
        (0.48,    9,  30,  40,  12,   8, 101,  97, -42,   14,  26, 12, 0),
        (0.66,   44,  22,  16,  10,   4,  72,  66, -44,    8,  22, 28, 0),
        (0.78,   84,   4,  -8,   2,   0,  20,  14, -46,  -10,  10, 42, 0),
        (0.86,   84,   6,  -4,   4,   0,  10,   5, -56,  -14,   6, 46, 0),
        (1.00,   86,   4,  -2,   2,   0,  5,   2, -58,  -13,   6, 46, 0)]),
}
BODY = [('head', (0, 0.10, 0.01), 0.115), ('neck', (0, 0.02, -0.01), 0.075), ('spine2', (0, 0.19, -0.03), 0.090), ('spine2', (0.10, 0.12, -0.03), 0.080), ('spine2', (-0.10, 0.12, -0.03), 0.080), ('spine2', (0, 0.02, -0.01), 0.090), ('spine1', (0, 0, -0.01), 0.085),
        ('pelvis', (0.06, -0.02, -0.03), 0.105), ('pelvis', (-0.06, -0.02, -0.03), 0.105)] + [x for s in 'LR' for x in (('uarm' + s, (0, 0, 0), 0.070), ('farm' + s, (0, 0, 0), 0.050), ('hand' + s, (0, 0, 0), 0.040), ('fing' + s, (0, -0.03, 0), 0.030),
        ('shin' + s, (0, 0, 0.01), 0.065), ('foot' + s, (0, -0.045, -0.02), 0.050), ('toe' + s, (0, 0.0, 0.04), 0.028))]
FRONT = [('spine2', (0, 0.12, 0.03), 0.105), ('spine1', (0, 0.02, 0.03), 0.105), ('pelvis', (0, -0.02, 0.02), 0.115), ('shinL', (0, 0, 0.0), 0.072), ('shinR', (0, 0, 0.0), 0.072)]      # what he lies on when he falls forwards
def action(name, info):
    v = ACTIONS[name]; K = np.array(v['keys'], float); f = PchipInterpolator(K[:, 0], K[:, 1:]); fr = []
    for i in range(NF):
        turn, curl, nod, hl, hr, kl, kr, ft, am, el, ou, air = f(i / (NF - 1)); turn, curl, nod, ft, am, el, ou = (x * D for x in (turn, curl, nod, ft, am, el, ou))
        loc = {n: np.eye(3) for n in NAMES}; loc['pelvis'] = rx(turn); loc['spine1'] = rx(curl * 0.5); loc['spine2'] = rx(curl * 0.5); loc['neck'] = rx(nod * 0.55); loc['head'] = rx(nod * 0.45)
        for sd, h, k, o in (('L', hl, kl, 1), ('R', hr, kr, -1)):
            loc['thigh' + sd] = ry(o * 7 * D) @ rx(-h * D); loc['shin' + sd] = rx(k * D); loc['foot' + sd] = rx(-turn_flat(turn, h, k) - ft)
            a = arm(-am, ou, el, 24 * D, -10 * D, 4 * D, 40 * D)
            if sd == 'R':                                    # rolling, the blade points to the side: it goes round with him without touching the ground
                ch = rx(turn + curl); w = np.clip(np.sin(np.pi * np.clip(i / (NF - 1), 0, 1)) * 2.2, 0, 1) if name == 'roll' else 0; a = arm(-am, ou + 14 * D * w, el, (24 - 34 * w) * D, -10 * D, 0, 0)
                if name == 'death': a = carry(ch, arm(-am, ou + 6 * D, el, 16 * D, -10 * D, 0, 0), (lambda k: np.array([-0.30, 0.20, 0.95]) * (1 - k) + np.array([-0.93, 0.02, 0.10]) * k)(np.clip((turn / D - 15) / 60, 0, 1)), 110 * D); loc.update({n[:-1] + sd: mirror(R) for n, R in a.items()}); continue      # the blade comes to lie flat
                out, low = np.array([-1.0, 0.0, 0.0]), ch @ np.array([-0.1, 0.25, 0.96]); a = carry(ch, a, out * w + low * (1 - w) if name == 'roll' else (-0.12, 0.25, 0.96), 150 * D * w + 45 * D * (1 - w))
            for n, R in a.items(): loc[n[:-1] + sd] = R if sd == 'L' else mirror(R)
        Rw, P = fk([loc[n] for n in NAMES], np.zeros(3)); low = min((P[B[b]] + Rw[B[b]] @ np.array(o))[1] - r for b, o, r in BODY + (FRONT if name == 'death' else []))
        mid = np.mean([P[B[b]][2] for b in ('pelvis', 'spine2', 'head', 'shinL', 'shinR', 'footL', 'footR')])      # stays over the player's place
        fr.append([loc, low, mid, air])
    low, mid = (np.array([x[j] for x in fr]) for j in (1, 2)); ker = np.array([1, 2, 1]) / 4
    sm = lambda a: np.convolve(np.pad(a, 1, 'edge'), ker, 'valid'); low = np.minimum(sm(low), low + 0.01); mid = sm(sm(mid))
    out = [(x[0], np.array([0, -low[i] + x[3], -mid[i]]), [0, 0]) for i, x in enumerate(fr)]; h = [o[1][1] + J[0][1] for o in out]
    info.append('%-9s %.2f s, hips %.2f .. %.2f m above the ground, moves %+.2f .. %+.2f m about its place' % (name, v['time'], min(h), max(h), min(o[1][2] for o in out), max(o[1][2] for o in out)))
    return dict(name=name, speed=0.0, stride=0.0, time=v['time'], frames=out)
def turn_flat(turn, h, k):                                   # ankle angle that would lay the sole flat, as far as the ankle bends and while standing on it
    a = (turn + np.pi) % (2 * np.pi) - np.pi - h * D + k * D; up = np.cos(turn); w = np.clip((up - 0.5) * 3, 0, 1); return np.clip(a, -45 * D, 38 * D) * w

# ---------------------------------------------------------------- swings
# What is authored is the sword: the middle of the fist and the way the blade points, in body space (metres; x = left, z = ahead). The arm follows by IK,
# and how the hand is turned about the blade is searched for: the edge leads through the cut, the wrist bends as little as possible.
# body: pelvis turn and pitch, chest turn (left > 0), pitch, roll, crouch in cm, sway to the left in cm. off: the free arm as for arm(). feet: start (x, z, out)
# and steps (from, to, x, z, out), measured from where the player stood when the swing began. elbow: where the elbow points.
def tune():
    t = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../src/tune.h')).read(); t = t[t.index('SWING[4] = {'):]; t = t[:t.index('};')]
    k = ('time', 'stamina', 'damage', 'step', 'm0', 'm1', 'hit0', 'hit1', 'next', 'stop'); return [dict(zip(k, (float(x.rstrip('f')) for x in r.split(',')))) for r in re.findall(r'\{ ([^{}]*) \}', t)]
TUNE = tune()
def tune_flinch():
    t = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../src/tune.h')).read(); t = t[t.index('FLINCH[2] = {'):]; t = t[:t.index('};')]
    return [dict(zip(('time', 'step', 'm0', 'm1'), (float(x.strip().rstrip('f')) for x in r.split(','))), hit0=0.1, hit1=0.3) for r in re.findall(r'\{ ([^{}]*) \}', t)]
def root(v, t): x = np.clip((t - v['m0']) / (v['m1'] - v['m0']), 0, 1); return v['step'] * x * x * (3 - 2 * x)
IL, IR = (0.112, 0.025, 10), (-0.112, -0.065, 14)               # the feet of the idle clip
R1, R2 = root(TUNE[0], TUNE[0]['next']), root(TUNE[1], TUNE[1]['next'])
REST = ((-0.259, 0.911, 0.210), IDLE_POINT)
SWINGS = {
    'quick1': dict(n=36, feet=dict(L=(IL, [(0.68, 0.92, 0.112, 0.56, 10)]), R=(IR, [(0.12, 0.40, -0.105, 0.62, 8)])),
        sword=[(0.00, *REST), (0.10, (-0.40, 1.15, 0.02), (-0.45, 0.45, 0.50)), (0.20, (-0.43, 1.50, -0.05), (-0.40, 0.85, -0.25)), (0.31, (-0.46, 1.52, -0.02), (-0.50, 0.55, -0.66)),
               (0.38, (-0.42, 1.38, 0.27), (-0.88, 0.32, 0.20)), (0.43, (-0.20, 1.22, 0.47), (-0.42, 0.05, 0.90)), (0.48, (0.08, 1.05, 0.45), (0.42, -0.22, 0.88)), (0.54, (0.24, 0.94, 0.29), (0.90, -0.34, 0.28)),
               (0.64, (0.28, 0.93, 0.20), (0.92, -0.30, -0.20)), (0.80, (0.02, 0.92, 0.32), (0.40, -0.25, 0.80)), (1.00, *REST)],
        body=[(0.00, 3, 1, -1, 3, 0, 0, 0), (0.18, -16, 2, -34, 0, -3, 2, -2), (0.31, -20, 3, -42, 1, -4, 4, -2), (0.43, 4, 6, 2, 12, 2, 7, 0), (0.54, 18, 7, 34, 17, 5, 8, 1), (0.64, 18, 6, 36, 16, 5, 7, 1), (1.00, 3, 1, -1, 3, 0, 0, 0)],
        off=[(0.0, 2, 9, 20, 9), (0.25, -34, 24, 48, 14), (0.43, 10, 28, 46, 6), (0.54, 34, 26, 38, 0), (0.66, 32, 24, 36, 2), (1.0, 2, 9, 20, 9)]),
    'quick2': dict(n=36, feet=dict(L=((0.112, 0.025 - R1, 10), [(0.05, 0.35, 0.115, 0.60, 10)]), R=((-0.105, 0.62 - R1, 8), [(0.68, 0.92, -0.112, 0.485, 14)])),
        sword=[(0.00, (0.28, 0.93, 0.20), (0.92, -0.30, -0.20)), (0.12, (0.29, 1.08, 0.17), (0.72, 0.12, -0.66)), (0.25, (0.27, 1.20, 0.22), (0.76, 0.16, -0.60)), (0.32, (0.16, 1.20, 0.42), (0.92, 0.08, 0.20)),
               (0.37, (-0.08, 1.19, 0.52), (0.44, 0.02, 0.90)), (0.42, (-0.34, 1.18, 0.44), (-0.42, 0.00, 0.90)), (0.48, (-0.54, 1.18, 0.22), (-0.94, 0.05, 0.30)), (0.60, (-0.58, 1.18, 0.10), (-0.94, 0.12, -0.25)),
               (0.78, (-0.46, 1.00, 0.20), (-0.55, -0.15, 0.72)), (1.00, *REST)],
        body=[(0.00, 18, 6, 36, 16, 5, 7, 1), (0.12, 20, 5, 42, 12, 3, 5, 2), (0.25, 16, 5, 36, 10, 1, 5, 1), (0.37, 0, 6, 0, 11, -1, 7, 0), (0.48, -18, 5, -34, 9, -3, 8, -1), (0.60, -20, 5, -38, 8, -3, 7, -1), (1.00, 3, 1, -1, 3, 0, 0, 0)],
        off=[(0.0, 32, 24, 36, 2), (0.22, 6, 18, 64, 30), (0.42, 22, 36, 40, 4), (0.56, 26, 40, 34, 0), (1.0, 2, 9, 20, 9)]),
    'quick3': dict(n=36, feet=dict(L=((0.115, 0.60 - R2, 10), [(0.72, 0.94, 0.112, 0.64, 10)]), R=((-0.105, 0.62 - R1 - R2, 8), [(0.06, 0.38, -0.105, 0.72, 8)])),
        sword=[(0.00, (-0.58, 1.18, 0.10), (-0.94, 0.12, -0.25)), (0.12, (-0.52, 1.52, 0.02), (-0.72, 0.62, -0.30)), (0.22, (-0.34, 1.74, -0.02), (-0.28, 0.80, -0.55)), (0.31, (-0.30, 1.77, 0.00), (-0.20, 0.55, -0.82)),
               (0.37, (-0.25, 1.66, 0.28), (-0.22, 0.93, 0.25)), (0.42, (-0.14, 1.38, 0.50), (-0.12, 0.42, 0.90)), (0.47, (0.00, 1.08, 0.52), (0.14, -0.15, 0.97)), (0.53, (0.13, 0.86, 0.42), (0.42, -0.50, 0.76)),
               (0.68, (0.16, 0.82, 0.36), (0.50, -0.50, 0.70)), (0.84, (-0.12, 0.84, 0.28), (0.12, -0.42, 0.90)), (1.00, *REST)],
        body=[(0.00, -20, 5, -38, 8, -3, 7, -1), (0.16, -18, 2, -34, -2, -4, 3, -2), (0.30, -14, 1, -26, -6, -4, 3, -2), (0.42, 2, 8, 2, 14, 1, 8, 0), (0.53, 14, 12, 24, 27, 4, 12, 1), (0.68, 13, 11, 22, 26, 4, 11, 1), (1.00, 3, 1, -1, 3, 0, 0, 0)],
        off=[(0.0, 26, 40, 34, 0), (0.28, -46, 30, 42, 10), (0.44, 16, 30, 44, 4), (0.56, 42, 26, 34, 0), (0.70, 38, 24, 34, 2), (1.0, 2, 9, 20, 9)]),
    'heavy': dict(n=48, feet=dict(L=(IL, [(0.63, 0.90, 0.112, 0.735, 10)]), R=(IR, [(0.30, 0.52, -0.105, 0.80, 8)])),
        sword=[(0.00, *REST), (0.10, (-0.38, 1.12, 0.06), (-0.40, 0.55, 0.45)), (0.20, (-0.32, 1.62, 0.00), (-0.25, 0.88, -0.30)), (0.32, (-0.20, 1.80, -0.05), (-0.08, 0.35, -0.93)), (0.44, (-0.17, 1.83, -0.06), (-0.04, 0.05, -1.00)),
               (0.485, (-0.16, 1.82, 0.12), (-0.05, 0.85, -0.52)), (0.52, (-0.13, 1.62, 0.42), (-0.04, 0.80, 0.60)), (0.55, (-0.08, 1.28, 0.56), (0.00, 0.18, 0.98)), (0.585, (-0.02, 0.94, 0.53), (0.05, -0.38, 0.92)),
               (0.62, (0.01, 0.84, 0.46), (0.08, -0.50, 0.86)), (0.74, (0.00, 0.83, 0.43), (0.08, -0.50, 0.86)), (0.87, (-0.18, 0.84, 0.28), (-0.05, -0.45, 0.88)), (1.00, *REST)],
        body=[(0.00, 3, 1, -1, 3, 0, 0, 0), (0.16, -10, 1, -20, 0, -3, 3, -2), (0.32, -12, -3, -20, -13, -3, 1, -1), (0.44, -12, -4, -20, -17, -3, 1, -1), (0.53, 0, 8, -2, 12, 0, 8, 0), (0.60, 10, 16, 13, 32, 2, 8, 0), (0.74, 9, 14, 12, 30, 2, 6, 0), (1.00, 3, 1, -1, 3, 0, 0, 0)],
        off=[(0.0, 2, 9, 20, 9), (0.22, -50, 22, 40, 16), (0.44, -72, 26, 30, 10), (0.54, 6, 26, 40, 4), (0.62, 44, 24, 34, 0), (0.75, 40, 22, 34, 2), (1.0, 2, 9, 20, 9)]),
}
FL = tune_flinch(); F0, F1 = FL[0]['step'], FL[1]['step']
# Struck: the same kind of clip as a swing, the sword arm is thrown about instead of leading.
FLINCHES = {
    'flinch_f': dict(n=24, feet=dict(L=(IL, [(0.44, 0.84, 0.112, 0.025 + F0, 10)]), R=(IR, [(0.02, 0.40, -0.125, -0.065 + F0, 18)])),
        sword=[(0.00, *REST), (0.16, (-0.40, 1.02, 0.18), (-0.50, 0.46, 0.72)), (0.34, (-0.46, 0.98, 0.10), (-0.66, 0.28, 0.66)), (0.62, (-0.36, 0.92, 0.18), (-0.30, 0.12, 0.92)), (1.00, *REST)],
        body=[(0.00, 3, 1, -1, 3, 0, 0, 0), (0.16, -6, -7, -18, -17, -6, 3, 0), (0.32, -8, -2, -20, -9, -6, 9, 1), (0.60, -2, 5, -8, 11, -2, 7, 1), (1.00, 3, 1, -1, 3, 0, 0, 0)],
        off=[(0.0, 2, 9, 20, 9), (0.18, -44, 34, 46, 4), (0.36, -30, 36, 58, 8), (0.64, -4, 20, 40, 10), (1.0, 2, 9, 20, 9)]),
    'flinch_b': dict(n=24, feet=dict(L=(IL, [(0.46, 0.86, 0.112, 0.025 + F1, 10)]), R=(IR, [(0.04, 0.42, -0.110, -0.065 + F1, 10)])),
        sword=[(0.00, *REST), (0.16, (-0.36, 0.98, 0.10), (-0.34, 0.50, 0.78)), (0.36, (-0.34, 0.90, 0.30), (-0.20, -0.06, 0.97)), (0.62, (-0.30, 0.88, 0.28), (-0.12, 0.02, 0.98)), (1.00, *REST)],
        body=[(0.00, 3, 1, -1, 3, 0, 0, 0), (0.13, 4, 9, 8, -9, 3, 2, 0), (0.34, 8, 14, 14, 27, 5, 9, 0), (0.60, 6, 9, 8, 20, 2, 7, 0), (1.00, 3, 1, -1, 3, 0, 0, 0)],
        off=[(0.0, 2, 9, 20, 9), (0.15, 34, 24, 30, 0), (0.36, -38, 26, 44, 8), (0.64, -14, 18, 36, 10), (1.0, 2, 9, 20, 9)]),
}
FLIPV = np.array([-1.0, 1, 1])
def swing(name, info, v, T):
    n = v['n']; ts = np.arange(n) / (n - 1)
    vec = lambda k: PchipInterpolator([x[0] for x in k], [np.ravel([y for y in x[1:]]) if np.ndim(x[1]) == 0 else np.concatenate(x[1:]) for x in k])
    S, Bd, Of = vec(v['sword']), vec(v['body']), vec(v['off'])
    grip = S(ts)[:, :3]; point = S(ts)[:, 3:]; point = point / np.linalg.norm(point, axis=1)[:, None]
    e = 0.004; tip = lambda t: (lambda q: q[:3] + 0.7 * q[3:] / np.linalg.norm(q[3:]) + [0, 0, root(T, t)])(S(np.clip(t, 0, 1))); vel = np.array([(tip(t + e) - tip(t - e)) / (2 * e * T['time']) for t in ts])
    def foot(sd, t):                                         # ankle, rotation, toe bend, contact in body space
        s = 1 if sd == 'L' else -1; (x, z, out), steps = v['feet'][sd]; rt = root(T, t); up = 0.0; k = 2; air = f0 = w = 0.0; heel = lambda q: -np.clip((-q - 0.16) * 135, 0, 46) * D       # a foot left behind rolls over its ball
        for a, b, x1, z1, o1 in steps:
            if t >= b: x, z, out = x1, z1, o1
            elif t > a:
                u = (t - a) / (b - a); w = u * u * (3 - 2 * u); z0 = z; f0 = heel(z - root(T, a)); x += (x1 - x) * w + s * 0.025 * np.sin(np.pi * u); z += (z1 - z) * w; out += (o1 - out) * w
                up = 0.13 * np.sin(np.pi * u) ** 1.2 * min(1, abs(z1 - z0) * 2.2 + 0.35); air = -26 * D * np.sin(np.pi * min(u * 1.6, 1)) + 10 * D * np.sin(np.pi * max(u * 1.6 - 0.6, 0)); k = 0
        z -= rt; roll = f0 * (1 - w) if k == 0 else heel(z); f = roll + air
        Ry = ry(s * out * D); a = np.array([x, 0.095 + up, z]) + Ry @ (BALL - rx(-roll) @ BALL); return a, Ry @ rx(-f), max(-roll, 0) if k else max(-roll, 0.1), 3 if k and f < -2 * D else k
    def pose(i, t, drop, hand):
        py, pp, cy, cp, cr, low, sway = Bd(t) * [D, D, D, D, D, 0.01, 0.01]; loc = {m: np.eye(3) for m in NAMES}
        loc['pelvis'] = ry(py) @ rx(pp); s1 = ry(py + (cy - py) * 0.5) @ rx(pp + (cp - pp) * 0.5) @ rz(cr * 0.5); chest = ry(cy) @ rx(cp) @ rz(cr); loc['spine1'] = loc['pelvis'].T @ s1; loc['spine2'] = s1.T @ chest
        look = ry(0.12 * cy) @ rx((3 + 0.25 * cp / D) * D); nk = ry(0.5 * cy) @ rx(0.6 * cp + 3 * D); loc['neck'] = chest.T @ nk; loc['head'] = nk.T @ look      # the eyes stay on the target
        pel = np.array([sway, drop, -0.10 * np.sin(cp) - 0.02])
        a = arm(*(Of(t) * D), -6 * D, 4 * D, 34 * D)
        for k, R in a.items(): loc[k] = R
        Rw, P = fk([loc[m] for m in NAMES], pel); feet = {sd: foot(sd, t) for sd in 'LR'}; r = 0
        for sd, s in (('L', 1), ('R', -1)):
            an, Rf, tb, _ = feet[sd]; th, sh, q = solve_leg(P[B['thigh' + sd]], an, Rf, Rw[0], s, 0.16); r = max(r, q); loc['thigh' + sd] = Rw[0].T @ th; loc['shin' + sd] = th.T @ sh; loc['foot' + sd] = sh.T @ Rf; loc['toe' + sd] = rx(-tb)
        if hand is None: return r
        # the sword arm, on the left and mirrored: the shoulder comes up and forward with the hand
        M = mirror(chest); g, b = grip[i] * FLIPV, point[i] * FLIPV; base = P[B['spine2']] * FLIPV; h = M.T @ (g - base)
        cl = rz(np.clip((h[1] - 0.25) * 55, -4, 24) * D) @ ry(-np.clip((h[2] - 0.15) * 45, -14, 16) * D); cj = base + M @ (J[B['clavL']] - J[B['spine2']]); sh = cj + M @ cl @ (J[B['uarmL']] - J[B['clavL']])
        e0 = np.cross(b, [0.0, 1.0, 0.0]); e0 = e0 if np.linalg.norm(e0) > 0.15 else np.cross(b, [0.0, 0, 1.0]); e0 /= np.linalg.norm(e0)
        pole = np.array([0.45, -0.75, -0.45]) if h[1] < 0.3 else np.array([0.75, -0.55, 0.05])
        def one(roll):
            ed = ax(b, roll) @ e0; R = np.stack([b, ed, np.cross(b, ed)], 1) @ np.stack([BLADE0, EDGE0, np.cross(BLADE0, EDGE0)], 1).T; return R, ed, reach_arm(M, sh, g - R @ (GRIP0 - W_L), R, pole)
        if hand == 'search':
            sp = np.linalg.norm(vel[i]); w = np.clip((sp - 2) / 5, 0, 1); vd = vel[i] * FLIPV / max(sp, 1e-6); vd = vd - b * (vd @ b); vd /= max(np.linalg.norm(vd), 1e-6); c, ref = [], []
            for q in range(72):
                R, ed, (ua, fa, bend, st) = one(q * 5 * D); c.append(bend ** 2 + 3 * max(bend - 65 * D, 0) ** 2 + 1.6 * w * (1 - ed @ vd)); ref.append(ed * FLIPV)
            return np.array(c), np.array(ref)
        R, ed, (ua, fa, bend, st) = one(hand); q = {'clavL': cl, 'uarmL': (M @ cl).T @ ua, 'farmL': ua.T @ fa, 'handL': fa.T @ R, 'fingL': ax(S_HW, np.sign(np.cross(S_HW, HAND) @ -S_HN) * FIST)}
        for k, X in q.items(): loc[k[:-1] + 'R'] = mirror(X)
        lead = (ed * FLIPV) @ (vel[i] / max(np.linalg.norm(vel[i]), 1e-6)); return loc, pel, [feet['L'][3], feet['R'][3]], bend, st, lead
    hi = []                                                    # pelvis height: as high as the legs reach, less the crouch, smooth in time
    for i, t in enumerate(ts):
        d = 0.02
        while pose(i, t, d, None) > 0.985: d -= 0.004
        hi.append(min(d, 0.0) - Bd(t)[5] * 0.01)
    hi = np.array(hi); lo = np.array([hi[max(0, i - 2):i + 3].min() for i in range(n)]); ker = np.array([1, 2, 3, 2, 1]) / 9; drop = np.convolve(np.pad(lo, 2, 'edge'), ker, 'valid')
    C, E = zip(*(pose(i, t, drop[i], 'search') for i, t in enumerate(ts))); best, back = C[0], []        # smoothest cheap way through the turns of the hand
    for i in range(1, n):
        turn = np.arccos(np.clip(E[i - 1] @ E[i].T, -1, 1)); step = best[:, None] + 2.2 * turn ** 2; back.append(step.argmin(0)); best = step.min(0) + C[i]
    k = [int(best.argmin())]
    for b in back[::-1]: k.append(int(b[k[-1]]))
    a = np.unwrap(np.array(k[::-1]) * 5 * D); a = np.convolve(np.pad(a, 1, 'edge'), [0.25, 0.5, 0.25], 'valid'); fr = [pose(i, t, drop[i], a[i]) for i, t in enumerate(ts)]
    cut = [i for i, t in enumerate(ts) if T['hit0'] <= t <= T['hit1']]
    info.append('%-7s %.2f s, step %.2f m, tip up to %.0f m/s, wrist bends up to %.0f deg (cut %.0f), arm stretched to %.2f, edge leads by %.2f or better, hips %.2f m lower at most' % (name, T['time'], T['step'], max(np.linalg.norm(x) for x in vel),
        max(f[3] for f in fr) / D, max(fr[i][3] for i in cut) / D, max(f[4] for f in fr), min(fr[i][5] for i in cut), -min(drop)))
    return dict(name=name, speed=0.0, stride=0.0, time=T['time'], frames=[f[:3] for f in fr])

def build():
    info = []; out = [idle(info)]
    for k, v in GAITS.items(): v['name'] = k; out.append(gait(v, info))
    out += [strafe(k, info) for k in STRAFES] + [action(k, info) for k in ACTIONS] + [swing(k, info, v, TUNE[i]) for i, (k, v) in enumerate(SWINGS.items())] + [swing(k, info, v, FL[i]) for i, (k, v) in enumerate(FLINCHES.items())]
    for c in out:                                             # to arrays, quaternions made continuous in time
        q = np.array([[quat(f[0][n]) for n in NAMES] for f in c['frames']])
        for i in range(1, len(q)): s = np.sign((q[i] * q[i - 1]).sum(-1)); q[i] *= np.where(s == 0, 1, s)[:, None]
        c['q'] = q; c['pel'] = np.array([f[1] for f in c['frames']]); c['con'] = np.array([f[2] for f in c['frames']])
    return out, info
if __name__ == '__main__': print('\n'.join(build()[1]))
