# SPDX-License-Identifier: GPL-3.0-only
import numpy as np
A1 = 0.33/0.18
def H(wn, a1=A1, top=False):
    """small-signal open-loop transfer y4/u at normalized angular freq wn (w=1), no HP. top: the 303's top pair
    (Q22, bases at a fixed voltage) also drains the last stage, as in the service notes"""
    A = np.array([[-2*a1, a1, 0, 0],[1,-2,1,0],[0,1,-2,1],[0,0,1,-2 if top else -1]],float)
    B = np.array([a1,0,0,0],float)
    out=[]
    for w in np.atleast_1d(wn):
        out.append(np.linalg.solve(1j*w*np.eye(4)-A, B)[3])
    return np.array(out)
def crit(a1=A1, top=False):
    w = np.geomspace(0.01, 100, 200001); h = H(w, a1, top)
    ph = np.unwrap(np.angle(h)); i = np.argmin(np.abs(ph + np.pi))
    return w[i], 1/np.abs(h[i])
if __name__ == '__main__':
    r, kc = crit()
    print('a1=%.3f  resonance freq ratio r=%.4f  critical k=%.3f' % (A1, r, kc))
    # slope: dB/oct at a few points above the -3 dB point
    w = np.geomspace(0.01,100,2000); m = 20*np.log10(np.abs(H(w)))
    w3 = w[np.argmin(np.abs(m+3))]; print('-3 dB at w=%.4f' % w3)
    for f in [2,4,8,16]:
        a=20*np.log10(abs(H(w3*f)[0])); b=20*np.log10(abs(H(w3*f*2)[0])); print('slope at %dx cutoff: %.1f dB/oct' % (f, a-b))
    r2,kc2 = crit(1.0); print('for comparison, equal caps: r=%.4f k=%.3f' % (r2,kc2))
