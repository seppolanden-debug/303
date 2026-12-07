# SPDX-License-Identifier: GPL-3.0-only
# The Boss BX-8 / BX-16 channel's passive EQ (service notes, Apr 1988, CH board), solved by nodal analysis in
# the frequency domain, apart from core/fx.c's time-domain version: fx.h's EQ-tilt readout table and the figures
# host/fxtest.c checks against come from here.   python3 tools/bx_tone.py
#   in -R107 8k2- P1 -[BASS 50K-A: P1..W..P2; C105 47n across P1-W, C106 220n across W-P2]- P2 -R108 1k5- gnd
#   W -R110 1k5- T;  in -R109 1k5- B2 -C107 5.6n- Q1 -[TREBLE 50K-A: Q1..T..Q2]- Q2 -C108 27n- gnd;  T -fader 50K- gnd
import numpy as np

def taper(k, mid=0.15):                     # Japanese A taper: 15 % of the track at half turn
    b = (1 / mid - 1) ** 2
    return (b ** k - 1) / (b - 1)

def eq(f, t):                               # the tilt: treble at t, bass at 1 - t; out / in
    w = 2j * np.pi * f
    N = ['B2', 'P1', 'P2', 'W', 'Q1', 'Q2', 'T']; ix = {n: i for i, n in enumerate(N)}
    Y = np.zeros((7, 7), complex); I = np.zeros(7, complex)
    def el(a, b, y):
        for n, m, s in ((a, a, 1), (b, b, 1), (a, b, -1), (b, a, -1)):
            if n in ix and m in ix: Y[ix[n], ix[m]] += s * y
        if a == 'in' and b in ix: I[ix[b]] += y
    rb_cut = max(50e3 * taper(1 - t), 1); rt_cut = max(50e3 * taper(t), 1)
    el('in', 'P1', 1 / 8.2e3); el('P1', 'W', 1 / max(50e3 - rb_cut, 1)); el('P1', 'W', w * 47e-9)
    el('W', 'P2', 1 / rb_cut); el('W', 'P2', w * 220e-9); el('P2', 'g', 1 / 1.5e3); el('W', 'T', 1 / 1.5e3)
    el('in', 'B2', 1 / 1.5e3); el('B2', 'Q1', w * 5.6e-9); el('Q1', 'T', 1 / max(50e3 - rt_cut, 1))
    el('T', 'Q2', 1 / rt_cut); el('Q2', 'g', w * 27e-9); el('T', 'g', 1 / 50e3)
    return np.linalg.solve(Y, I)[ix['T']]

db = lambda v: 20 * np.log10(abs(v))
if __name__ == '__main__':
    n1k = eq(1000, .5)
    print(f'noon, 1 kHz: {db(n1k):.2f} dB (BX_EQ_NORM {1 / abs(n1k):.4f})')
    for t in (0, .25, .5, .75, 1):
        print(f'tilt {t:4.2f}:', '  '.join(f'{f} Hz {db(eq(f, t) / n1k):+6.2f}' for f in (50, 100, 1000, 10000)))
    ts = np.linspace(0, 1, 17)
    print('fx_tilt_db, treble at 10 kHz against noon:', ', '.join(f'{db(eq(1e4, t)) - db(eq(1e4, .5)):.2f}' for t in ts))
