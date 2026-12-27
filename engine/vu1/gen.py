#!/usr/bin/env python3
"""Writes geom.vsm: the VU1 microcode of the engine (assembled with dvp-as).

The three vertex loops are software-pipelined: gen.py describes one vertex as a list of upper/lower instructions with
their latencies, and an integer program places them in a loop of II cycles so that nothing ever stalls (modulo
scheduling). Only the loop kernel is emitted. The first and last passes read and write a few garbage vertices, which
is why the output buffer has padding on both sides and why the GIF tag is written after the loop.

VU1 data memory (quadwords)
  0..23            constants, written by the state program
  24 / 524         two 500-qw halves (VIF1 BASE 24, OFFSET 500). In a half, relative to TOP:
     0             cx cy cz us          chunk centre, uv scale
     1             ps ps ps NLOOP|EOP   position scale, vertex count | 0x8000
     2 + 3i        x y z flag / u v / r g b a      flag: +1, -1 = winding of the triangle that ends here, 0 = no triangle
     248           GIF tag, then 3 qw per vertex (STQ, RGBA, XYZ2 + ADC)

Constants
  0-3 matrix columns (clip x and y are divided by the guard band)   4 guard, guard, z scale / 16
  5   GS centre (+ 1/32 rounding), -z offset / 16                    6 GIF tag template
  7   x: MAC flag mask (0x22 cull back faces, 0x02 two-sided)  w: winding sign (-1 in mirror passes)
  8   eye position (fx)       9  Fresnel: ka kb c0 c1 (fx)
  10  uv scroll (fx)          11 colour scale, w = alpha scale (fx)

Programs. MSCAL 0 runs the state program: it copies constants, kicks an optional ready-made GIF packet and leaves the
program counter so that every later MSCNT runs the chosen draw program. Its input: qw 0 = (constants, address, draw
program entry, GIF quadwords), then the constants, then the GIF packet.
  entry 2  std: s16 positions and uvs, colours copied
  entry 6  fx:  as std + uv scroll, colour scale, Fresnel alpha:  a' = a*scale + c0 + c1 * m^4 * (ka + kb*m)
  entry 10 dyn: float world positions and uvs (characters, particles)
"""
import os, sys
import numpy as np
from scipy.optimize import milp, LinearConstraint, Bounds
from scipy.sparse import lil_matrix

OUT_TAG = 248
FMAC, LQ, DIVQ, EFU = 4, 4, 7, 24

class Loop:
    def __init__(self): self.ops = []; self.con = []; self.ix = {}
    def op(self, name, pipe, asm, ptr=None):           # ptr = (register, static offset) for lq/sq/isw
        self.ix[name] = len(self.ops); self.ops.append((name, pipe, asm, ptr))
    def dep(self, a, b, lat, om=0, life=True):         # b (of om iterations later) reads what a wrote
        self.con.append((a, b, lat, om, 'ge'))
        if life: self.con.append((a, b, 0, om, 'life'))
    def exact(self, a, b, d): self.con.append((a, b, d, 0, 'eq'))
    def window(self, a, b, lo, hi): self.con.append((a, b, lo, 0, 'ge')); self.con.append((a, b, hi, 0, 'win'))

    def solve(self, II, stages=6, limit=60):
        n = len(self.ops); nv = n * II + n                              # x[i,c], k[i]
        def X(i, c): return i * II + c
        def K(i): return n * II + i
        rows = []; lo = []; hi = []
        def add(coef, l, h): rows.append(coef); lo.append(l); hi.append(h)
        def T(i, s=1.0): return [(X(i, c), s * c) for c in range(II)] + [(K(i), s * II)]
        for i in range(n): add([(X(i, c), 1) for c in range(II)], 1, 1)
        for pipe in 'UL':
            for c in range(II):
                add([(X(i, c), 1) for i in range(n) if self.ops[i][1] == pipe], 0, 1)
        for a, b, d, om, kind in self.con:
            a, b = self.ix[a], self.ix[b]; e = T(b) + T(a, -1.0)
            if kind == 'ge': add(e, d - II * om, np.inf)
            elif kind == 'life': add(e, -np.inf, II - II * om)         # read no later than the next write is issued
            elif kind == 'eq': add(e, d, d)
            else: add(e, -np.inf, II + d)
        add([(X(self.ix['br'], II - 2), 1)], 1, 1)
        add([(X(self.ix['cnt'], c), 1) for c in range(II - 3)], 1, 1)  # a branch must not directly follow its counter
        A = lil_matrix((len(rows), nv))
        for r, co in enumerate(rows):
            for j, v in co: A[r, j] += v
        cost = np.zeros(nv)
        for i in range(n): cost[K(i)] = 1
        ub = np.ones(nv); ub[n * II:] = stages - 1
        r = milp(cost, constraints=LinearConstraint(A.tocsr(), lo, hi), integrality=np.ones(nv), bounds=Bounds(np.zeros(nv), ub),
                 options=dict(time_limit=limit, mip_rel_gap=0.2))
        if r.x is None: return None
        x = np.round(r.x)
        return [int(sum(c * x[X(i, c)] for c in range(II)) + II * x[K(i)]) for i in range(n)]

    def kernel(self, label, lo, hi):
        for II in range(lo, hi):
            t = self.solve(II)
            if t: break
        else: sys.exit('no schedule for ' + label)
        S = max(t) // II + 1
        up = ['nop'] * II; dn = ['nop'] * II
        inc = {p: t[self.ix['inc_' + p]] % II for p in ('in', 'out')}
        for (name, pipe, asm, ptr), ti in zip(self.ops, t):
            c, s = ti % II, ti // II
            if ptr: asm = asm % (ptr[1] - 3 * s - (3 if c > inc[ptr[0]] else 0))
            (up if pipe == 'U' else dn)[c] = asm
        out = ['%s_loop:' % label] + ['        %-36s %s' % (u, d) for u, d in zip(up, dn)]
        print('%s: %d cycles per vertex, %d stages' % (label, II, S))
        return out, S, II

def vertex(kind):
    L = Loop(); U = lambda n, a: L.op(n, 'U', a); D = lambda n, a, p=None: L.op(n, 'L', a, p)
    def reg(*defs):                                    # one register: [(writer, latency, readers)...] in program order
        for k, (w, lat, users) in enumerate(defs):
            nxt, om = (defs[k + 1][0], 0) if k + 1 < len(defs) else (defs[0][0], 1)
            for u in users:
                L.con.append((w, u, lat, 0, 'ge')); L.con.append((u, nxt, 0, om, 'ge'))
    # ---- input
    D('lqp', 'lq.xyzw VF10,%d(VI02)', ('in', 0)); D('lqt', 'lq.xyzw VF21,%d(VI02)', ('in', 1)); D('lqc', 'lq.xyzw VF24,%d(VI02)', ('in', 2))
    D('inc_in', 'iaddiu VI02,VI02,3'); D('inc_out', 'iaddiu VI03,VI03,3')
    D('cnt', 'isubiu VI04,VI04,1'); D('br', 'ibne VI04,VI00,%s_loop' % kind)
    # ---- world position; w = triangle flag * winding
    if kind == 'dyn':
        U('p1', 'mul.xyzw VF11,VF10,VF08'); reg(('lqp', LQ, ['p1']))
    else:
        U('itp', 'itof0.xyzw VF10,VF10'); U('p0', 'mulaw.xyzw ACC,VF07,VF00w'); U('p1', 'madd.xyzw VF11,VF10,VF08')
        L.exact('p0', 'p1', 1); reg(('lqp', LQ, ['itp']), ('itp', FMAC, ['p1']))
    # ---- clip space, guard-band and near-plane flags, perspective
    U('m0', 'mulaw.xyzw ACC,VF04,VF00w'); U('m1', 'maddax.xyzw ACC,VF01,VF11x'); U('m2', 'madday.xyzw ACC,VF02,VF11y'); U('m3', 'maddz.xyzw VF12,VF03,VF11z')
    for i in range(3): L.exact('m%d' % i, 'm%d' % (i + 1), 1)
    U('clip', 'clipw.xyz VF12,VF12w'); D('div', 'div Q,VF00w,VF12w'); U('t', 'mul.xy VF13,VF12,VF05')
    U('o0', 'mulaw.xyz ACC,VF06,VF00w'); U('o1', 'maddq.xyz VF14,VF13,Q'); L.exact('o0', 'o1', 1); L.window('div', 'o1', DIVQ, DIVQ - 1)
    U('fix', 'ftoi4.xyz VF20,VF14')
    reg(('m3', FMAC, ['clip', 'div', 't'])); reg(('t', FMAC, ['o1']))
    # ---- back-face test: cross product of the last two screen-space edges
    U('d', 'sub.xy VF16,VF14,VF15'); D('mvo', 'move.xy VF15,VF14'); reg(('o1', FMAC, ['fix', 'd', 'mvo'])); L.dep('mvo', 'd', FMAC, 1)
    D('mvd', 'move.xy VF17,VF16'); U('x0', 'opmula.xyz ACC,VF17,VF16'); U('x1', 'opmsub.xyz VF18,VF16,VF17'); L.exact('x0', 'x1', 1)
    reg(('d', FMAC, ['mvd', 'x0', 'x1'])); L.dep('mvd', 'x0', FMAC, 1); L.dep('mvd', 'x1', FMAC, 1)
    D('mvw', 'move.w VF19,VF11'); U('area', 'mulw.z VF18,VF18,VF19w'); reg(('mvw', FMAC, ['area'])); reg(('x1', FMAC, ['area']))
    # ---- ADC bit: any of the last three vertices clipped, or facing away
    D('fmand', 'fmand VI05,VI06'); L.exact('area', 'fmand', 4)
    D('fcand', 'fcand VI01,0x3FFFF'); L.window('clip', 'fcand', 4, 3)
    D('ior', 'ior VI07,VI05,VI01'); D('adc', 'iaddiu VI09,VI07,0x7FFF'); D('sadc', 'isw.w VI09,%d(VI03)', ('out', 2))
    reg(('fmand', 1, ['ior'])); reg(('fcand', 1, ['ior'])); reg(('ior', 1, ['adc'])); reg(('adc', 1, ['sadc']))
    D('sxyz', 'sq.xyz VF20,%d(VI03)', ('out', 2)); reg(('fix', FMAC, ['sxyz']))
    # ---- texture coordinates
    if kind == 'dyn': U('uv', 'addx.xy VF22,VF21,VF00x'); reg(('lqt', LQ, ['uv']))
    else:
        U('itt', 'itof0.xy VF21,VF21'); reg(('lqt', LQ, ['itt']), ('itt', FMAC, ['uv']))
        if kind == 'std': U('uv', 'mul.xy VF22,VF21,VF09')
        else: U('uv0', 'mulaw.xy ACC,VF25,VF00w'); U('uv', 'madd.xy VF22,VF21,VF09'); L.exact('uv0', 'uv', 1)
    U('stq', 'mulq.xyz VF23,VF22,Q'); reg(('uv', FMAC, ['stq'])); L.window('div', 'stq', DIVQ, DIVQ - 1)
    D('sstq', 'sq.xyz VF23,%d(VI03)', ('out', 0)); reg(('stq', FMAC, ['sstq']))
    # ---- colour
    D('scol', 'sq.xyzw VF24,%d(VI03)', ('out', 1))
    if kind != 'fx': reg(('lqc', LQ, ['scol'])); reg(('p1', FMAC, ['m1', 'm2', 'm3', 'mvw'])); return L
    U('e', 'sub.xyz VF27,VF11,VF29'); D('erl', 'erleng P,VF27'); D('mfp', 'mfp.w VF28,P'); L.window('erl', 'mfp', EFU, EFU - 2)
    U('ab', 'abs.y VF28,VF27'); U('cs', 'mulw.y VF31,VF28,VF28w'); U('m', 'suby.w VF31,VF00,VF31y')      # cos, 1 - cos
    U('mm', 'mulw.w VF27,VF31,VF31w'); U('mmmm', 'mulw.w VF13,VF27,VF27w')
    U('k0', 'mulaz.w ACC,VF31,VF26z'); U('k1', 'maddy.w VF14,VF00,VF26y'); L.exact('k0', 'k1', 1)
    U('k2', 'mulaw.w ACC,VF14,VF13w'); U('k3', 'maddx.w VF16,VF00,VF26x'); L.exact('k2', 'k3', 1)
    U('itc', 'itof0.xyzw VF24,VF24'); U('c0', 'mula.xyzw ACC,VF24,VF30'); U('c1', 'maddw.xyzw VF24,VF00,VF16w'); L.exact('c0', 'c1', 1)
    U('fic', 'ftoi0.xyzw VF24,VF24')
    reg(('p1', FMAC, ['m1', 'm2', 'm3', 'mvw', 'e'])); reg(('e', FMAC, ['erl', 'ab'])); reg(('ab', FMAC, ['cs'])); reg(('mfp', LQ, ['cs']))
    reg(('cs', FMAC, ['m'])); reg(('m', FMAC, ['mm', 'k0'])); reg(('mm', FMAC, ['mmmm'])); reg(('mmmm', FMAC, ['k2']))
    reg(('k1', FMAC, ['k2'])); reg(('k3', FMAC, ['c1']))
    reg(('lqc', LQ, ['itc']), ('itc', FMAC, ['c0']), ('c1', FMAC, ['fic']), ('fic', FMAC, ['scol']))
    return L

HEAD = """; Generated by gen.py. Do not edit.
        .vu
        .align 4
        .global vu1_code_start
        .global vu1_code_end
vu1_code_start:
        nop                                  b state
        nop                                  nop
"""
STATE = """state:
        nop                                  xtop VI02
        nop                                  ilw.x VI03,0(VI02)
        nop                                  ilw.y VI04,0(VI02)
        nop                                  ilw.z VI05,0(VI02)
        nop                                  ilw.w VI06,0(VI02)
        nop                                  iaddiu VI07,VI02,%d
        nop                                  iaddiu VI08,VI02,%d
        nop                                  iaddiu VI02,VI02,1
        nop                                  ibeq VI03,VI00,state_gif
        nop                                  nop
state_c:
        nop                                  lqi.xyzw VF20,(VI02++)
        nop                                  isubiu VI03,VI03,1
        nop                                  sqi.xyzw VF20,(VI04++)
        nop                                  ibne VI03,VI00,state_c
        nop                                  nop
state_gif:
        nop                                  ibeq VI06,VI00,state_end
        nop                                  nop
state_g:                                     ; four quadwords at a time (may copy up to three too many)
        nop                                  lqi.xyzw VF20,(VI02++)
        nop                                  lqi.xyzw VF21,(VI02++)
        nop                                  lqi.xyzw VF22,(VI02++)
        nop                                  lqi.xyzw VF23,(VI02++)
        nop                                  sqi.xyzw VF20,(VI07++)
        nop                                  isubiu VI06,VI06,4
        nop                                  sqi.xyzw VF21,(VI07++)
        nop                                  sqi.xyzw VF22,(VI07++)
        nop                                  ibgtz VI06,state_g
        nop                                  sqi.xyzw VF23,(VI07++)
        nop                                  xgkick VI08
state_end:
        nop                                  jr VI05
        nop                                  nop
""" % (OUT_TAG, OUT_TAG)

def setup(kind, S):
    o = ['%s:' % kind]
    def P(u='nop', d='nop'): o.append('        %-36s %s' % (u, d))
    P('sub.xyzw VF08,VF00,VF00', 'xtop VI02')
    for i in range(4): P(d='lq.xyzw VF%02d,%d(VI00)' % (i + 1, i))
    P(d='lq.xyzw VF05,4(VI00)'); P(d='lq.xyzw VF06,5(VI00)')
    P(d='lq.xyzw VF07,0(VI02)'); P(d='lq.xyz VF08,1(VI02)'); P(d='ilw.x VI06,7(VI00)'); P(d='ilw.w VI10,1(VI02)')
    P('addw.xy VF09,VF00,VF07w', 'lq.w VF08,7(VI00)')
    P('addw.z VF22,VF00,VF00w', 'lq.z VF13,4(VI00)')
    if kind == 'fx':
        P(d='lq.xyzw VF29,8(VI00)'); P(d='lq.xyzw VF26,9(VI00)'); P(d='lq.xyzw VF25,10(VI00)'); P(d='lq.xyzw VF30,11(VI00)')
    P(d='iaddiu VI03,VI00,0x7FFF')
    P('mulx.w VF07,VF00,VF00x', 'iand VI04,VI10,VI03')
    P(d='iaddiu VI04,VI04,%d' % (S - 1))
    P(d='iaddiu VI08,VI02,%d' % OUT_TAG); P(d='iaddiu VI03,VI02,%d' % (OUT_TAG + 1)); P(d='iaddiu VI02,VI02,2')
    P(); P()
    return o

def tail(kind):                                        # GIF tag, kick, and stop where MSCNT restarts this program
    return ['        %-36s %s' % ('nop', d) for d in ('lq.xyzw VF20,6(VI00)', 'isw.x VI10,0(VI08)', 'sq.yzw VF20,0(VI08)', 'xgkick VI08', 'b %s_wait' % kind, 'nop')]

def main(path):
    kinds = ('std', 'fx', 'dyn'); code = HEAD.rstrip('\n').split('\n')
    for k in kinds:
        code += ['%s_wait:' % k, '        nop[e]                               nop', '        nop                                  nop',
                 '        nop                                  b %s' % k, '        nop                                  nop']
    code += STATE.rstrip('\n').split('\n')
    for k, lo in (('std', 20), ('fx', 34), ('dyn', 18)):
        body, S, II = vertex(k).kernel(k, lo, lo + 14)
        assert S <= 5
        code += setup(k, S) + body + tail(k)
    code += ['        .align 4', 'vu1_code_end:']
    open(path, 'w').write('\n'.join(code) + '\n')

if __name__ == '__main__': main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), 'geom.vsm'))
