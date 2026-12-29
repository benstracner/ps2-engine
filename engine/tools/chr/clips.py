"""Animation clips of the stand-in, authored from gait data (stride, stance share, joint ranges) and solved with IK, then
sampled into keyframes: local rotations per bone, pelvis offset, foot contacts. Gait phase 0 = left heel strike.
A clip exported from Blender can replace any of these: same fields, bind rotations = identity (see skeleton.py)."""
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
}
BODY = [('head', (0, 0.10, 0.01), 0.115), ('neck', (0, 0.02, -0.01), 0.075), ('spine2', (0, 0.19, -0.03), 0.090), ('spine2', (0.10, 0.12, -0.03), 0.080), ('spine2', (-0.10, 0.12, -0.03), 0.080), ('spine2', (0, 0.02, -0.01), 0.090), ('spine1', (0, 0, -0.01), 0.085),
        ('pelvis', (0.06, -0.02, -0.03), 0.105), ('pelvis', (-0.06, -0.02, -0.03), 0.105)] + [x for s in 'LR' for x in (('uarm' + s, (0, 0, 0), 0.070), ('farm' + s, (0, 0, 0), 0.050), ('hand' + s, (0, 0, 0), 0.040), ('fing' + s, (0, -0.03, 0), 0.030),
        ('shin' + s, (0, 0, 0.01), 0.065), ('foot' + s, (0, -0.045, -0.02), 0.050), ('toe' + s, (0, 0.0, 0.04), 0.028))]
def action(name, info):
    v = ACTIONS[name]; K = np.array(v['keys'], float); f = PchipInterpolator(K[:, 0], K[:, 1:]); fr = []
    for i in range(NF):
        turn, curl, nod, hl, hr, kl, kr, ft, am, el, ou, air = f(i / (NF - 1)); turn, curl, nod, ft, am, el, ou = (x * D for x in (turn, curl, nod, ft, am, el, ou))
        loc = {n: np.eye(3) for n in NAMES}; loc['pelvis'] = rx(turn); loc['spine1'] = rx(curl * 0.5); loc['spine2'] = rx(curl * 0.5); loc['neck'] = rx(nod * 0.55); loc['head'] = rx(nod * 0.45)
        for sd, h, k, o in (('L', hl, kl, 1), ('R', hr, kr, -1)):
            loc['thigh' + sd] = ry(o * 7 * D) @ rx(-h * D); loc['shin' + sd] = rx(k * D); loc['foot' + sd] = rx(-turn_flat(turn, h, k) - ft)
            for n, R in arm(-am, ou, el, 24 * D, -10 * D, 4 * D, 40 * D).items(): loc[n[:-1] + sd] = R if sd == 'L' else mirror(R)
        Rw, P = fk([loc[n] for n in NAMES], np.zeros(3)); low = min((P[B[b]] + Rw[B[b]] @ np.array(o))[1] - r for b, o, r in BODY)
        mid = np.mean([P[B[b]][2] for b in ('pelvis', 'spine2', 'head', 'shinL', 'shinR', 'footL', 'footR')])      # stays over the player's place
        fr.append([loc, low, mid, air])
    low, mid = (np.array([x[j] for x in fr]) for j in (1, 2)); ker = np.array([1, 2, 1]) / 4
    sm = lambda a: np.convolve(np.pad(a, 1, 'edge'), ker, 'valid'); low = np.minimum(sm(low), low + 0.01); mid = sm(sm(mid))
    out = [(x[0], np.array([0, -low[i] + x[3], -mid[i]]), [0, 0]) for i, x in enumerate(fr)]; h = [o[1][1] + J[0][1] for o in out]
    info.append('%-9s %.2f s, hips %.2f .. %.2f m above the ground, moves %+.2f .. %+.2f m about its place' % (name, v['time'], min(h), max(h), min(o[1][2] for o in out), max(o[1][2] for o in out)))
    return dict(name=name, speed=0.0, stride=0.0, time=v['time'], frames=out)
def turn_flat(turn, h, k):                                   # ankle angle that would lay the sole flat, as far as the ankle bends and while standing on it
    a = (turn + np.pi) % (2 * np.pi) - np.pi - h * D + k * D; up = np.cos(turn); w = np.clip((up - 0.5) * 3, 0, 1); return np.clip(a, -45 * D, 38 * D) * w

def build():
    info = []; out = [idle(info)]
    for k, v in GAITS.items(): v['name'] = k; out.append(gait(v, info))
    out += [strafe(k, info) for k in STRAFES] + [action(k, info) for k in ACTIONS]
    for c in out:                                             # to arrays, quaternions made continuous in time
        q = np.array([[quat(f[0][n]) for n in NAMES] for f in c['frames']])
        for i in range(1, len(q)): s = np.sign((q[i] * q[i - 1]).sum(-1)); q[i] *= np.where(s == 0, 1, s)[:, None]
        c['q'] = q; c['pel'] = np.array([f[1] for f in c['frames']]); c['con'] = np.array([f[2] for f in c['frames']])
    return out, info
if __name__ == '__main__': print('\n'.join(build()[1]))
