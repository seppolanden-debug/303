# SPDX-License-Identifier: GPL-3.0-only
"""TB-303 style bassline, built to behave like the hardware by default."""
import numpy as np, wave, os, ctypes, subprocess
from scipy.signal import lfilter, resample_poly
SR = 44100
BPM = 138
BARS = 16
WAVE = 'saw'           # 'saw' or 'square'
CUTOFF = 0.477          # cutoff knob 0..1
RESONANCE = 0.97       # resonance knob 0..1
ENV_MOD = 0.52         # env mod knob 0..1
DECAY = 0.75           # decay knob 0..1 (normal notes only; accents ignore it, like the 303)
ACCENT = 0.85          # accent knob 0..1
DRIVE = 1.0            # how hard the signal hits the filter: 1 = clean, 3 = gritty
PEAK_MAX = 4000         # ceiling for the resonance peak in Hz (soft knee); stops the glassy whistle
ACC_OVER = 0.8         # octaves an accent may jump past PEAK_MAX for a split second (bark)
ACC_GRIT = 1.5         # extra drive on accented notes: dirtier, not just louder (0 = like the 303)
RES_LINK = 0.5         # dual-pot link: how much the resonance knob strengthens the accent sweep
SWEEP = 1.3            # slow filter sweep in octaves over 16 bars
FILTER = 'diode'       # 'diode' = circuit model (needs gcc), 'ladder' = the earlier approximation
HUMAN = 0.0            # 0 = robot-stable timing and pitch (preferred by ear), 1 = timing jitter, drift and a hand on the knobs
DRIFT_CENTS = 0.0      # typical pitch drift in cents when HUMAN is on (was an unbounded random walk)
KNOB_WALK = 0.12        # how far the 'hand on the cutoff knob' wanders (0..1 of the knob)
SEED = 7
# steps (any length, 16 = one bar): (MIDI note or None, accent 0..1, slide into next)
PATTERN = [  # bar 1
           (38,1,0),(38,0,0),(50,0,1),(38,0,0),(None,0,0),(38,0,0),(41,.6,1),(43,0,0),
           (38,0,0),(50,1,0),(38,0,0),(48,0,1),(45,0,0),(38,0,0),(None,0,0),(38,.6,0),
           # bar 2
           (38,1,0),(38,0,0),(50,0,0),(51,0,1),(50,0,0),(38,0,0),(None,0,0),(45,.6,0),
           (38,0,0),(41,0,1),(43,0,0),(38,0,0),(50,1,1),(48,0,0),(38,0,0),(None,0,0)]

rng = np.random.default_rng(SEED)
ns = int(60/BPM/4*SR); NSTEP = 16*BARS; N = ns*NSTEP + SR//2

# --- sequencer: slides are an RC glide (exponential), not a straight line ---
target = np.zeros(N); gate = np.zeros(N); trig = np.zeros(N); acc = np.zeros(N)
glide = np.zeros(N, bool)   # True only on steps that were slid into
lastn = next(p[0] for p in PATTERN if p[0] is not None)   # start on the pattern's first note
for i in range(NSTEP):
    n, a, s = PATTERN[i % len(PATTERN)]
    jit = int(rng.normal(0, 0.0012*SR*HUMAN))           # ~1 ms timing jitter
    a0 = max(0, i*ns + jit); a1 = (i+1)*ns
    target[i*ns:a1] = lastn                            # hold the previous pitch until this note starts
    if n is None:
        target[a0:a1] = lastn; continue
    prev = PATTERN[(i-1) % len(PATTERN)]
    target[a0:a1] = n
    if not (prev[2] and prev[0] is not None):
        trig[a0] = 1
    else:
        glide[a0:a1] = True                            # slid into: the pitch glides here
    glen = ns if s else int(ns*0.5)                     # 303 gate is half a step
    gate[a0:a0+glen+(ns//8 if s else 0)] = 1
    acc[a0:a1] = a; lastn = n
target[NSTEP*ns:] = lastn
slide_c = np.exp(-1/(0.022*SR))                          # ~60 ms to settle
note = np.zeros(N); x = target[0]
for k in range(N):
    if glide[k]:
        x = slide_c*x + (1-slide_c)*target[k]          # slide: RC glide, like the 303
    else:
        x = target[k]                                    # normal note: pitch jumps at once
    note[k] = x
# slow pitch drift, a few cents, like a warm analog VCO
# bounded drift: a slow wander that always pulls back toward pitch (like a warming VCO),
# instead of a random walk that can wander off. DRIFT_CENTS is its typical size.
nd_ = N//4410+2; dr = np.zeros(nd_); th = 0.1/4.0      # ~4 s time constant at 10 updates/s
for j in range(1, nd_):
    dr[j] = dr[j-1]*(1-th) + DRIFT_CENTS*np.sqrt(2*th)*rng.normal()
drift = HUMAN*np.interp(np.arange(N), np.arange(nd_)*4410, dr)
freq = 440*2**((note - 69 + drift/100)/12)

# --- oscillator: the 303 saw is a capacitor ramp, slightly curved; square is shaped from it ---
PH0 = rng.random()
CURVE = 0.6                                              # gentle capacitor curve
def make_osc(fr, sr):
    ph = (np.cumsum(fr/sr) + PH0) % 1.0
    saw = (1-np.exp(-CURVE*ph))/(1-np.exp(-CURVE))       # 0..1, slightly bowed
    saw = 2*saw - 1
    # band-limit the reset: PolyBLEP smooths the jump over two samples, which removes
    # most of the aliasing a raw digital saw makes (the jump is 2, the same as a plain saw)
    dt = fr/sr; blep = np.zeros_like(ph)
    m = ph < dt; x = ph[m]/dt[m]; blep[m] = 2*x - x*x - 1
    m = ph > 1 - dt; x = (ph[m] - 1)/dt[m]; blep[m] = x*x + 2*x + 1
    saw = saw - blep
    saw = saw - np.mean((2*(1-np.exp(-CURVE*np.linspace(0,1,1000)))/(1-np.exp(-CURVE)))-1)  # recentre
    if WAVE == 'square':
        # transistor shaper switching near the middle of the ramp: close to 50% duty,
        # with a little of the ramp left on the tops so they tilt
        o = np.tanh(6.0*(saw - 0.06)) + 0.15*saw
    else:
        o = saw
    a = np.exp(-2*np.pi*20/sr)                           # coupling capacitor droop
    o = lfilter([a, -a], [1, -a], o)
    return o/np.max(np.abs(o))

# --- envelopes ---
dec_t = 0.2 + DECAY*1.8                                   # normal decay 0.2..2 s
nd = np.exp(-1/(dec_t*0.25*SR)); ad = np.exp(-1/(0.2*SR*0.25))   # accents: fixed short decay
fenv = np.zeros(N); acc_env = np.zeros(N); sweep = np.zeros(N); vca = np.zeros(N)
e = ae = c = v = 0.0
sw_ch = 1-np.exp(-1/(0.04*SR)); sw_dc = np.exp(-1/(0.35*SR))
att = np.exp(-1/(0.002*SR)); rel = np.exp(-1/(0.008*SR))
for k in range(N):
    if trig[k]:
        if acc[k] > 0: ae = acc[k]; e = 1.0
        else: e = 1.0
    e *= ad if acc[k] > 0 else nd
    ae *= ad
    # accent sweep: a capacitor that charges with each accent and drains slowly,
    # so accents close together push the filter higher and higher (the 'wow')
    c = c*sw_dc + sw_ch*(ae - c)*(1.0 + RESONANCE*(1.0 + 2.0*RES_LINK))
    fenv[k] = e; acc_env[k] = ae; sweep[k] = c
    tgt = gate[k]*(1 + 1.8*ACCENT*acc[k]*(0.5 + 0.5*ae))
    co = att if tgt > v else rel
    v = v*co + (1-co)*tgt; vca[k] = v

# --- a hand on the cutoff knob: a slow random walk instead of a perfect curve ---
walk = np.cumsum(rng.normal(0, 1, N//2205+2)); walk -= np.linspace(walk[0], walk[-1], len(walk))
walk = walk/np.max(np.abs(walk))
walk = np.interp(np.arange(N), np.arange(len(walk))*2205, walk)
knob = np.clip(CUTOFF + KNOB_WALK*HUMAN*walk, 0, 1)

# cutoff in octaves (exponential, like analog), envelope and accent added in octaves
sweep_lfo = 0.5 - 0.5*np.cos(2*np.pi*np.arange(N)/(ns*16*16))
octs = (np.log2(60) + knob*6.0 + SWEEP*sweep_lfo
        + ENV_MOD*4.0*fenv
        + ACCENT*1.5*acc_env
        + ACCENT*(1.0 + 1.5*RES_LINK*RESONANCE)*sweep)
# soft ceiling: below PEAK_MAX nothing changes, near it the sweep bends over smoothly
top = np.log2(PEAK_MAX); kn = 3.0
octs = top - np.logaddexp(0, kn*(top - octs))/kn
# accents may poke past the ceiling briefly; the spike decays in ~50 ms, so it barks, not whistles
if ACC_OVER > 0:
    octs = octs + ACC_OVER*acc_env
    top2 = top + ACC_OVER
    octs = top2 - np.logaddexp(0, kn*(top2 - octs))/kn
cut = np.clip(2**octs, 30, 16000)

def load_diode():
    here = os.path.dirname(os.path.abspath(__file__))
    so = os.path.join(here, 'libdiode303.so')
    if not os.path.exists(so):
        subprocess.run(['gcc', '-O3', '-ffast-math', '-shared', '-fPIC', '-o', so,
                        os.path.join(here, 'diode303.c'), '-lm'], check=True)
    lib = ctypes.CDLL(so); P = ctypes.POINTER(ctypes.c_double)
    lib.diode303.restype = ctypes.c_long
    lib.diode303.argtypes = [P, P, ctypes.c_double, P, ctypes.c_double, ctypes.c_int, P]
    return lib, P

if FILTER == 'diode':
    # --- filter: diode ladder circuit model (diode303.c), run at 4x the sample rate ---
    from diode_linear import H, crit, A1
    OS = 4; FS4 = SR*OS
    R_OSC, KC = crit()                       # self-oscillation freq ratio and critical feedback
    k_fb = RESONANCE*1.05*KC                 # knob at max sits just past self-oscillation
    if k_fb < KC:                            # below that, the peak sits lower: correct for it
        wn = np.geomspace(0.3, 3, 20001); h = H(wn)
        r_eff = wn[np.argmax(np.abs(h/(1 + k_fb*h)))]
    else:
        r_eff = R_OSC
    t4 = np.arange(N*OS)/OS
    osc4 = make_osc(np.interp(t4, np.arange(N), freq), FS4)
    cut4 = np.interp(t4, np.arange(N), cut)
    g4 = np.ascontiguousarray(np.tan(np.pi*np.minimum(cut4/r_eff, 0.2*FS4)/FS4))
    acc4 = np.interp(t4, np.arange(N), acc_env)
    x4 = np.ascontiguousarray(0.5*DRIVE*osc4*(1 + ACC_GRIT*acc4))
    kk = np.full(len(x4), k_fb); y4 = np.zeros(len(x4))
    lib, P = load_diode()
    lib.diode303(x4.ctypes.data_as(P), g4.ctypes.data_as(P), np.tan(np.pi*120/FS4),
                 kk.ctypes.data_as(P), A1, len(x4), y4.ctypes.data_as(P))
    y4 = y4/np.percentile(np.abs(y4), 99.9)*0.7
    gg = 1 + ACC_GRIT*acc4                   # accents hit the output stage harder too
    sig4 = np.tanh(1.8*y4*gg)/(1 + 0.5*ACC_GRIT*acc4)   # output stage drive, still at 4x
    out = resample_poly(sig4, 1, OS)[:N]     # anti-alias filter and back to 44.1 kHz
    sig = out*vca
else:
    osc = make_osc(freq, SR)
    g = np.tan(np.pi*np.minimum(cut, 0.45*SR)/SR); G = g/(1+g)
    # --- filter: 303-style ladder approximation ---
    # 4 stages, first one tuned higher, saturation in every stage, a high-pass in the
    # resonance loop so the bass doesn't vanish when resonance is high.
    k_res = RESONANCE*4.3
    s1 = s2 = s3 = s4 = 0.0; hp = hx = 0.0
    a_fb = np.exp(-2*np.pi*120/SR)
    out = np.zeros(N)
    for k in range(N):
        Gk = G[k]; G1 = min(Gk*1.8, 0.99)
        fb_in = s4
        hp = a_fb*(hp + fb_in - hx); hx = fb_in          # HP in feedback loop
        u = np.tanh(DRIVE*(osc[k] - k_res*hp))
        s1 += G1*(np.tanh(u) - np.tanh(s1))
        s2 += Gk*(np.tanh(s1) - np.tanh(s2))
        s3 += Gk*(np.tanh(s2) - np.tanh(s3))
        s4 += Gk*(np.tanh(s3) - np.tanh(s4))
        out[k] = s4
    sig = np.tanh(1.8*out)*vca                              # gentle drive, then VCA

# output coupling high-pass (~35 Hz) and a hint of analog noise floor
a_o = np.exp(-2*np.pi*35/SR); y = lfilter([a_o, -a_o], [1, -a_o], sig)
y += rng.normal(0, 0.0006, N)
fade = np.minimum(1, (N - np.arange(N))/(0.3*SR)); y *= fade
y = 0.9*y/np.max(np.abs(y))
name = 'blood_rave_original_138.wav'
with wave.open(name, 'wb') as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes((y*32767).astype(np.int16).tobytes())
if __name__ == '__main__':
    print(name, round(N/SR,1), 's')
