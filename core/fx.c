/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1's channel strip: see fx.h. */
#include "fx.h"
#include <math.h>
#include <string.h>

#define V_PER_UNIT 0.3f               /* the 303's 1.0 in volts */
#define V_LOUDEST (3.1f * V_PER_UNIT) /* its loudest accent */

/* ---- the RAT (ElectroSmash, "ProCo RAT Analysis"); voltages are from the 4.5 V bias ---- */
#define C1 22e-9f                     /* input coupling, into R2 (1M) to the bias */
#define R2 1e6f
#define R4 47.f                       /* gain-setting legs to ground */
#define C5 2.2e-6f
#define R5 560.f
#define C6 4.7e-6f
#define C4 100e-12f                   /* across the DISTORTION pot */
#define RDIST 100e3f
#define GBW 316e3f                    /* LM308, 30 pF: 30 dB at most at 10 kHz with 67 dB set */
#define SLEW 0.3e6f                   /* V/s */
#define RAIL 3.5f                     /* 9 V supply, 4.5 V bias, the output within ~1 V of each rail */
#define R6 1e3f                       /* into the diodes, through C7 */
#define C7 4.7e-6f
#define IS 2.52e-9f                   /* 1N914 */
#define NVT (1.752f * 0.025852f)
#define R7 1.5e3f                     /* the FILTER: R7 + 100K-A into C8 */
#define RFILT 100e3f
#define C8 3.3e-9f

/* ---- the mixer channel (Boss BX-8 / BX-16, its service notes): see fx.h ---- */
#define BX_VP 13.0f                   /* the M5218's swing on +-15 V through 220 R */
#define BX_VN 12.6f
#define BX_C12 1e-6f                  /* the input's coupling capacitor */
#define BX_DON 0.3f                   /* D102 / D103 (1SS133, taken as the 1N914): under 2 uA below this */
#define BX_EQ_NORM 6.5736f            /* 1 / the EQ's loss at 1 kHz with both knobs at noon (16.36 dB) */

#define LIM_CEIL 3.4f                 /* just above the 303's loudest accent */
#define LIM_REL_S 0.08f

static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

static float bessel_i0(float x)
{
    float s = 1.f, t = 1.f;
    for (int k = 1; k < 32; k++) { float q = x / (2.f * (float)k); t *= q * q; s += t; if (t < 1e-9f * s) break; }
    return s;
}

#if FX_DIODE_TABLE
static void diode_table(fx_t *f);
static void bx_diode_table(fx_t *f);
#endif
static void hall_init(fx_t *f);

void fx_init(fx_t *f, float sr)
{
    memset(f, 0, sizeof *f);
    f->sr = sr; f->fs = (float)FX_OS * sr; f->T = 1.f / f->fs;
    f->lim_rel = 1.f - expf(-1.f / (LIM_REL_S * sr));
    f->out_k = -1.f;                                             /* out_lin is worked out on the first block */
    /* the FIR: a windowed sinc cut at 1 / FX_OS of its band (the 1x Nyquist), Kaiser beta 6 (~-60 dB) */
    const float beta = 6.f, i0b = bessel_i0(beta), M = (float)(FX_FIR - 1);
    float sum = 0.f;
    for (int n = 0; n < FX_FIR; n++) {
        float m = (float)n - M / 2.f, u = 2.f * (float)n / M - 1.f;
        const float w = 1.f / (float)FX_OS;                     /* 2 fc, fc = 1 / (2 FX_OS) */
        float s = m == 0.f ? w : sinf(w * 3.14159265f * m) / (3.14159265f * m);           /* 2 fc sinc(2 fc m) */
        f->h[n] = s * bessel_i0(beta * sqrtf(1.f - u * u)) / i0b;
        sum += f->h[n];
    }
    for (int n = 0; n < FX_FIR; n++) f->h[n] /= sum;
#if FX_OS == 2
    /* a half-band FIR: every other tap but the centre is zero (sinf leaves ~1e-9), and it is symmetric; the
     * 2x loops below use only the nonzero ones, 25 multiplies a sample instead of 94 */
    for (int n = 1; n < FX_FIR; n += 2) if (n != 23) f->h[n] = 0.f;
    for (int n = 0; n < 23; n++) f->h[FX_FIR - 1 - n] = f->h[n];
#endif
    f->lim_g = 1.f;
    f->bx_t = -1.f;                                             /* the EQ's network: worked out when first used */
    f->comp_env = -120.f;
    f->byp_st = 1.f / (0.010f * sr);                            /* the bypass: 10 ms either way */
    hall_init(f);
#if FX_DIODE_TABLE
    diode_table(f);
    bx_diode_table(f);
#endif
}

/* -------------------------------------------------------------------- per block --- */
typedef struct {
    int rat;
    /* RAT */
    float hp_a, hp_b;                 /* input high-pass: y = hp_b (x - x1) + hp_a y1 */
    float gR, G4, G5, G6, G7, G8, g1, g2, g7, gt, k;
    float iG5, iG6, iG7, iG8, a_fb, iD, ika, gs, igs;   /* per block, so a sample has no divisions but Newton's */
    int dt_r; float dt_w;             /* FX_DIODE_TABLE: the rows around this FILTER, and the weight between them */
    float level, blend;
    float dc_a;                       /* output coupling, ~3 Hz */
    /* mixer */
    float gain, comp, rf, ri, div, gn, kc;
    int bx_r; float bx_w;             /* FX_DIODE_TABLE: the BX's rows around this GAIN */
} coef_t;

static void coefs(const fx_t *f, const fxp_t *p, coef_t *c)
{
    const float fs = f->fs, *k = f->ks;
    c->rat = p->pedal == PEDAL_RAT;
    float K = 2.f * fs, w = 1.f / (R2 * C1);
    c->hp_b = K / (K + w); c->hp_a = (K - w) / (K + w);
    c->gR = 1.f / (1.f + RDIST * fx_taper_a(k[FX_DRIVE]));      /* + 1 R: the pot's end */
    c->G4 = 2.f * C4 * fs; c->G5 = 2.f * C5 * fs; c->G6 = 2.f * C6 * fs; c->G7 = 2.f * C7 * fs; c->G8 = 2.f * C8 * fs;
    c->g1 = 1.f / (R4 + 1.f / c->G5); c->g2 = 1.f / (R5 + 1.f / c->G6);
    c->g7 = 1.f / (R6 + 1.f / c->G7);
    c->gt = 1.f / (R7 + RFILT * fx_taper_a(k[FX_FILTER]) + 1.f / c->G8);
    c->k = 6.2831853f * GBW / fs;
    c->iG5 = 1.f / c->G5; c->iG6 = 1.f / c->G6; c->iG7 = 1.f / c->G7; c->iG8 = 1.f / c->G8;
    c->iD = 1.f / (c->gR + c->G4 + c->g1 + c->g2);
    c->a_fb = (c->gR + c->G4) * c->iD;
    c->ika = 1.f / (1.f + c->k * c->a_fb);
    c->gs = c->g7 + c->gt; c->igs = 1.f / c->gs;
#if FX_DIODE_TABLE
    {
        float x = (logf(c->gs) - f->dt_l0) * f->dt_lsc;
        if (x < 0.f) x = 0.f;
        if (x > (float)(FX_DT_ROWS - 1) - 1e-4f) x = (float)(FX_DT_ROWS - 1) - 1e-4f;
        c->dt_r = (int)x; c->dt_w = x - (float)c->dt_r;
    }
#endif
    c->level = fx_taper_a(k[FX_LEVEL]);
    c->blend = k[FX_BLEND];
    c->dc_a = 1.f - 6.2831853f * 3.f / fs;
    /* mixer: GAIN's two sides, the fader that follows the gain up to the rails */
    c->rf = fx_bx_rf(k[FX_GAIN]); c->ri = fx_bx_ri(k[FX_GAIN]);
    c->gain = c->rf / c->ri;
    c->div = 1.f / (c->rf + c->ri);                              /* the inverting input off earth: (rf e + ri y) div */
    c->gn = 1.f / c->ri + 1.f / c->rf;                           /* ... seen through both, for the diodes */
    c->kc = 1.f / (c->ri * BX_C12 * fs);                         /* C12's charge over a sample, per volt across R_i */
#if FX_DIODE_TABLE
    {
        float x = (logf(c->gn) - f->bx_l0) * f->bx_lsc;
        x = clampf(x, 0.f, (float)(FX_DT_ROWS - 1) - 1e-4f);
        c->bx_r = (int)x; c->bx_w = x - (float)c->bx_r;
    }
#endif
    float g_rail = BX_VP / V_LOUDEST;                            /* the gain that brings the loudest accent to the rail */
    c->comp = c->gain < g_rail ? 1.f / c->gain : 1.f / (g_rail * sqrtf(c->gain / g_rail));   /* past it, half the dB */
}

/* the clipper's node: A0 - gs v = 2 Is sinh(v / nVt), solved to within 5e-7 V, from vstart */
static float diode_exact(float A0, float gs, float vstart)
{
    float v0 = A0 / gs, lo = v0 < 0.f ? v0 : 0.f, hi = v0 < 0.f ? 0.f : v0;
    float v = clampf(vstart, lo, hi);
    for (int it = 0; it < 16; it++) {
        /* near 0 (the diodes off) Newton on the equation itself; once they conduct, on v = nVt asinh((A0 - gs v) /
         * 2 Is), which is close to a straight line there, so a far start does not creep back nVt a step. 2.3-2.7
         * steps a solve, every one within 1e-7 V of the exact root. The convergence test comes before the bracket:
         * a last step that small can land on the bracket's edge, and bisecting from there threw the answer away
         * (before: 8 steps a solve, a quarter of them giving up at 16, 1 in 110 off by up to 1.6 V, a click). */
        float d, G;
        if (v < 6.f * NVT && v > -6.f * NVT) {
            float e = expf(v * (1.f / NVT)), ie = 1.f / e;
            float F = A0 - gs * v - IS * (e - ie);
            G = -F; d = F / (-gs - (IS / NVT) * (e + ie));
        } else {
            float q = (A0 - gs * v) * (0.5f / IS), aq = q < 0.f ? -q : q, r = sqrtf(1.f + aq * aq);
            float as = logf(aq + r);                            /* asinh(|q|) */
            G = v - NVT * (q < 0.f ? -as : as);
            d = G / (1.f + NVT * gs * (0.5f / IS) / r);
        }
        if (d < 5e-7f && d > -5e-7f) { v -= d; break; }
        if (G < 0.f) lo = v; else hi = v;
        float vn = v - d;
        if (!(vn > lo && vn < hi)) vn = 0.5f * (lo + hi);
        v = vn;
    }
    return v;
}

#if FX_DIODE_TABLE
/* the same solve read from a table, for the FM-1. v depends on the no-diode voltage a = A0 / gs and on gs, which
 * only the FILTER knob moves: FX_DT_ROWS rows evenly in ln gs over the knob's range, each v(a) on a fine grid to
 * 1.5 V (the knee) and a coarse one to 12 V (the logarithm beyond), odd in a, linear between. No exp, log or
 * division a sample. Against the exact solve, the RAT's output on the demo riff differs by -83 to -87 dB rms
 * (peaks -75 dB) at drives 0.2-1 and filters 0-1; at 2x against 4x its octave bands agree within 0.1 dB up to
 * 12 kHz and 0.6 dB above. */
static float rat_gs(float fs, float kfilt)
{
    float g7 = 1.f / (R6 + 1.f / (2.f * C7 * fs)), gt = 1.f / (R7 + RFILT * fx_taper_a(kfilt) + 1.f / (2.f * C8 * fs));
    return g7 + gt;
}
static float dt_a(int i)                                          /* the grid: a at index i */
{
    return i <= FX_DT_FINE ? (float)i * (FX_DT_KNEE / (float)FX_DT_FINE)
                           : FX_DT_KNEE + (float)(i - FX_DT_FINE) * ((FX_DT_MAX - FX_DT_KNEE) / (float)(FX_DT_N - FX_DT_FINE));
}
static void diode_table(fx_t *f)
{
    float l0 = logf(rat_gs(f->fs, 1.f)), l1 = logf(rat_gs(f->fs, 0.f));   /* the knob's two ends */
    f->dt_l0 = l0; f->dt_lsc = (float)(FX_DT_ROWS - 1) / (l1 - l0);
    for (int r = 0; r < FX_DT_ROWS; r++) {
        float gs = expf(l0 + (l1 - l0) * (float)r / (float)(FX_DT_ROWS - 1)), v = 0.f;
        for (int i = 0; i <= FX_DT_N; i++) { v = diode_exact(dt_a(i) * gs, gs, v); f->dt[r][i] = v; }
        f->dt[r][FX_DT_N + 1] = f->dt[r][FX_DT_N];                 /* past 12 V: held */
    }
}
/* the BX's input diodes the same way: v against a, rows in ln of the conductance they see through R_i and R_f,
 * which only GAIN moves */
static float bx_gn(float k) { return 1.f / fx_bx_ri(k) + 1.f / fx_bx_rf(k); }
__attribute__((noinline)) static void bx_diode_table(fx_t *f)
{
    float l0 = logf(bx_gn(0.f)), l1 = logf(bx_gn(1.f));
    f->bx_l0 = l0; f->bx_lsc = (float)(FX_DT_ROWS - 1) / (l1 - l0);
    for (int r = 0; r < FX_DT_ROWS; r++) {
        float gs = expf(l0 + (l1 - l0) * (float)r / (float)(FX_DT_ROWS - 1)), v = 0.f;
        for (int i = 0; i <= FX_DT_N; i++) { v = diode_exact(dt_a(i) * gs, gs, v); f->bx_dt[r][i] = v; }
        f->bx_dt[r][FX_DT_N + 1] = f->bx_dt[r][FX_DT_N];
    }
}
static inline float dt_row(const float *t, float a)
{
    float x; int i;
    if (a < FX_DT_KNEE) { x = a * ((float)FX_DT_FINE / FX_DT_KNEE); i = (int)x; }
    else {
        x = (float)FX_DT_FINE + (a - FX_DT_KNEE) * ((float)(FX_DT_N - FX_DT_FINE) / (FX_DT_MAX - FX_DT_KNEE));
        if (x >= (float)FX_DT_N) x = (float)FX_DT_N;
        i = (int)x;
    }
    return t[i] + (x - (float)i) * (t[i + 1] - t[i]);
}
#endif

/* ------------------------------------------------------------------ the RAT --- */
static float rat(fx_t *f, const coef_t *c, float x, float *peak)
{
    /* input coupling */
    float vp = c->hp_b * (x - f->hp_x) + c->hp_a * f->hp_y;
    f->hp_x = x; f->hp_y = vp;
    /* the gain stage. The inverting input sits on the feedback network: Vm = a Vo + b, from the node's currents
     * (DISTORTION pot || C4 from the output, the two R-C legs to ground; capacitors as trapezoidal companions).
     * The op-amp is an integrator, dVo/dt = 2 pi GBW (Vp - Vm), stepped implicitly, then held to its slew rate
     * and its rails. */
    float S = c->g1 * f->ih5 * c->iG5 + c->g2 * f->ih6 * c->iG6;
    float a = c->a_fb, b = (S - f->ih4) * c->iD;
    float vo = (f->vo + c->k * (vp - b)) * c->ika;
    float dv = clampf(vo - f->vo, -SLEW * f->T, SLEW * f->T);
    vo = clampf(f->vo + dv, -RAIL, RAIL);
    float vm = a * vo + b;
    f->ih4 = 2.f * c->G4 * (vo - vm) - f->ih4;
    float i1 = c->g1 * (vm - f->ih5 * c->iG5), i2 = c->g2 * (vm - f->ih6 * c->iG6);
    f->ih5 = 2.f * (i1 + f->ih5) - f->ih5;                      /* 2 G vc - ih, with vc = (i + ih) / G */
    f->ih6 = 2.f * (i2 + f->ih6) - f->ih6;
    f->vo = vo;
    float av = vo < 0.f ? -vo : vo; if (av > *peak) *peak = av;
    /* the clipper: through C7 and R6 into the diode pair, loaded by the FILTER network into C8. One unknown, the
     * node's voltage: g7 (Vo - V) - ... = 2 Is sinh(V / nVt) + gt (V - ...). Newton, kept inside the bracket
     * between 0 and the no-diode answer. */
    float A0 = c->g7 * (vo - f->ih7 * c->iG7) + c->gt * f->ih8 * c->iG8, gs = c->gs;
    (void)gs;
#if FX_DIODE_TABLE
    float aa = A0 * c->igs, sa = aa < 0.f ? -aa : aa;
    float v = dt_row(f->dt[c->dt_r], sa), v1 = dt_row(f->dt[c->dt_r + 1], sa);
    v += c->dt_w * (v1 - v);
    if (aa < 0.f) v = -v;
#else
    float v = diode_exact(A0, gs, f->v);
#endif
    f->v = v;
    float is = c->g7 * (vo - v - f->ih7 * c->iG7);
    f->ih7 = 2.f * (is + f->ih7) - f->ih7;
    float it = c->gt * (v - f->ih8 * c->iG8);
    float vc8 = (it + f->ih8) * c->iG8;
    f->ih8 = 2.f * c->G8 * vc8 - f->ih8;
    /* the JFET buffer (a follower) and its output coupling */
    float y = vc8 - f->dc_x + c->dc_a * f->dc_y;
    f->dc_x = vc8; f->dc_y = y;
    return y;
}

/* -------------------------------------------------------------------- mixer --- */
/* an op-amp output stage reaching its rail: straight to 85 % of it, then a short round knee onto it */
static float rail(float x, float v)
{
    float k0 = 0.85f * v, k1 = 1.15f * v;
    if (x <= k0) return x;
    if (x >= k1) return v;
    float d = x - k0;
    return x - d * d / (2.f * (k1 - k0));
}
static float rails(float x) { return x >= 0.f ? rail(x, BX_VP) : -rail(-x, BX_VN); }

/* the inverting input when the diodes across the op-amp's inputs (D102 / D103) may conduct: a, the voltage it would sit
 * at with them off, seen through gn; solved as the RAT's clipper is (from the last sample's answer, or on the FM-1
 * from a table) */
static float bx_diodes(fx_t *f, const coef_t *c, float a)
{
    if (a < BX_DON && a > -BX_DON) return f->bx_v6 = a;
#if FX_DIODE_TABLE
    float sa = a < 0.f ? -a : a, v = dt_row(f->bx_dt[c->bx_r], sa);
    v += c->bx_w * (dt_row(f->bx_dt[c->bx_r + 1], sa) - v);
    return f->bx_v6 = a < 0.f ? -v : v;
#else
    return f->bx_v6 = diode_exact(c->gn * a, c->gn, f->bx_v6);
#endif
}

/* the gain stage as its circuit: C12 in series with R_i into the inverting input, R_f back from the output. While
 * the op-amp keeps its input at earth, the output is -R_f / R_i times what is across R_i; on a rail it cannot, the
 * input rises toward the signal (held by the diodes), and C12's current, (e - v6) / R_i, nearly stops */
static float channel(fx_t *f, const coef_t *c, float x, float *peak)
{
    float e = x - f->bx_vc;                                      /* across R_i while the input is at earth */
    float lin = -c->gain * e;                                    /* the op-amp, inverting */
    float ay = lin >= 0.f ? lin / BX_VP : -lin / BX_VN; if (ay > *peak) *peak = ay;
    float y = rails(lin);
    float v6 = bx_diodes(f, c, (c->rf * e + c->ri * y) * c->div);   /* 0 while it is linear */
    f->bx_vc += (e - v6) * c->kc;
    return -y * c->comp;                                         /* the fader; the right way up again */
}

/* the EQ, passive, at the 4x rate: the network solved with each capacitor as its trapezoidal companion (2C/T and a history
 * current J), so a sample is [out, J'] = K [in, J]. K is worked out again when the tilt moves: treble at t, bass at
 * 1 - t. Nodes: B2 (R109 / C107), P1 and P2 (BASS's ends), W (its wiper), Q1 and Q2 (TREBLE's ends), T (its wiper:
 * out, into the fader's 50K) */
__attribute__((noinline)) static void bx_eq_build(fx_t *f, float t)
{
    enum { B2, P1, P2, W, Q1, Q2, TT, NN };
    const float gc[4] = { 2.f * 47e-9f * f->fs, 2.f * 220e-9f * f->fs, 2.f * 5.6e-9f * f->fs, 2.f * 27e-9f * f->fs };
    float rb_cut = 50e3f * fx_taper_jis(1.f - t), rt_cut = 50e3f * fx_taper_jis(t);   /* each wiper to its cut end */
    float rb_boost = 50e3f - rb_cut, rt_boost = 50e3f - rt_cut;
    rb_cut = rb_cut < 1.f ? 1.f : rb_cut; rb_boost = rb_boost < 1.f ? 1.f : rb_boost;   /* a pot's end: an ohm, not none */
    rt_cut = rt_cut < 1.f ? 1.f : rt_cut; rt_boost = rt_boost < 1.f ? 1.f : rt_boost;
    float G[NN][NN] = { { 0 } }, R[NN][5] = { { 0 } };          /* columns of R: the input, then J1 .. J4 */
    #define EL(a, b, g) do { float g_ = (g); G[a][a] += g_; G[b][b] += g_; G[a][b] -= g_; G[b][a] -= g_; } while (0)
    #define EG(a, g) (G[a][a] += (g))                           /* to earth */
    #define CJ(a, b, j) do { R[a][1 + (j)] += 1.f; R[b][1 + (j)] -= 1.f; } while (0)
    EG(P1, 1.f / 8.2e3f); R[P1][0] += 1.f / 8.2e3f;             /* R107 from the input */
    EL(P1, W, 1.f / rb_boost); EL(W, P2, 1.f / rb_cut);         /* BASS */
    EL(P1, W, gc[0]); CJ(P1, W, 0);                             /* C105 */
    EL(W, P2, gc[1]); CJ(W, P2, 1);                             /* C106 */
    EG(P2, 1.f / 1.5e3f);                                       /* R108 */
    EL(W, TT, 1.f / 1.5e3f);                                    /* R110 */
    EG(B2, 1.f / 1.5e3f); R[B2][0] += 1.f / 1.5e3f;             /* R109 from the input */
    EL(B2, Q1, gc[2]); CJ(B2, Q1, 2);                           /* C107 */
    EL(Q1, TT, 1.f / rt_boost); EL(TT, Q2, 1.f / rt_cut);       /* TREBLE */
    EG(Q2, gc[3]); R[Q2][4] += 1.f;                             /* C108, to earth */
    EG(TT, 1.f / 50e3f);                                        /* the fader */
    #undef EL
    #undef EG
    #undef CJ
    for (int i = 0; i < NN; i++) {                              /* Gauss-Jordan, partial pivoting */
        int pv = i; for (int r = i + 1; r < NN; r++) if ((G[r][i] < 0.f ? -G[r][i] : G[r][i]) > (G[pv][i] < 0.f ? -G[pv][i] : G[pv][i])) pv = r;
        if (pv != i) for (int q = 0; q < NN; q++) { float tq = G[i][q]; G[i][q] = G[pv][q]; G[pv][q] = tq; if (q < 5) { tq = R[i][q]; R[i][q] = R[pv][q]; R[pv][q] = tq; } }
        float iv = 1.f / G[i][i];
        for (int q = 0; q < NN; q++) G[i][q] *= iv;
        for (int q = 0; q < 5; q++) R[i][q] *= iv;
        for (int r = 0; r < NN; r++) if (r != i && G[r][i] != 0.f) {
            float m = G[r][i];
            for (int q = 0; q < NN; q++) G[r][q] -= m * G[i][q];
            for (int q = 0; q < 5; q++) R[r][q] -= m * R[i][q];
        }
    }
    for (int q = 0; q < 5; q++) {                               /* the capacitors' voltages, then 2 Gc x */
        f->bx_K[0][q] = R[TT][q] * BX_EQ_NORM;
        f->bx_K[1][q] = 2.f * gc[0] * (R[P1][q] - R[W][q]);
        f->bx_K[2][q] = 2.f * gc[1] * (R[W][q] - R[P2][q]);
        f->bx_K[3][q] = 2.f * gc[2] * (R[B2][q] - R[Q1][q]);
        f->bx_K[4][q] = 2.f * gc[3] * R[Q2][q];
    }
    f->bx_t = t;
}

static float bx_eq(fx_t *f, float u)
{
    const float (*K)[5] = (const float (*)[5])f->bx_K;
    float *J = f->bx_J, j0 = J[0], j1 = J[1], j2 = J[2], j3 = J[3];
    float y = K[0][0] * u + K[0][1] * j0 + K[0][2] * j1 + K[0][3] * j2 + K[0][4] * j3;
    J[0] = K[1][0] * u + K[1][1] * j0 + K[1][2] * j1 + K[1][3] * j2 + K[1][4] * j3 - j0;
    J[1] = K[2][0] * u + K[2][1] * j0 + K[2][2] * j1 + K[2][3] * j2 + K[2][4] * j3 - j1;
    J[2] = K[3][0] * u + K[3][1] * j0 + K[3][2] * j1 + K[3][3] * j2 + K[3][4] * j3 - j2;
    J[3] = K[4][0] * u + K[4][1] * j0 + K[4][2] * j1 + K[4][3] * j2 + K[4][4] * j3 - j3;
    return y;
}

/* ------------------------------------------------------------------ digital --- */
typedef struct {
    int crush_rate, crush_bits, djf, mod;
    float cr_inc, q_step;
    float g, kq, a1, a2, a3, djf_w; int hp;
    float lfo_inc, depth;
#if FX_FORMANT
    float fm_v, fm_talk, fm_ec, fm_dk, la1, la2, la3;   /* the vowel (0 U .. 4 I), the talk (0..1), its follower, the dry bass's low-pass */
#endif
} dcoef_t;

static void dcoefs(const fx_t *f, const fxp_t *p, dcoef_t *d)
{
    const float *k = f->ks, sr = f->sr;
    /* the transcendentals only for what is on: idle, this runs every block on the FM-1 for nothing */
    d->crush_rate = k[FX_RATE] > 0.002f;
    d->cr_inc = d->crush_rate ? fx_rate_hz(k[FX_RATE], sr) / sr : 0.f;
    d->crush_bits = k[FX_BITS] > 0.002f;
    d->q_step = d->crush_bits ? 7.f / exp2f(fx_bits(k[FX_BITS])) : 1.f;   /* 2^bits levels over +-3.5 */
    float off = k[FX_DJF] - 0.5f; off = off < 0.f ? -off : off;
    d->djf = off > 0.004f;
    d->djf_w = clampf(off / 0.06f, 0.f, 1.f);                    /* into the filter over the first 6 % either side */
    d->hp = k[FX_DJF] > 0.5f;
    d->g = d->kq = d->a1 = d->a2 = d->a3 = 0.f;
    if (d->djf) {
        float fc = fx_djf_hz(k[FX_DJF]); if (fc > 0.45f * sr) fc = 0.45f * sr;
        d->g = tanf(3.14159265f * fc / sr); d->kq = 1.f / fx_djq(k[FX_DJRES]);
        d->a1 = 1.f / (1.f + d->g * (d->g + d->kq)); d->a2 = d->g * d->a1; d->a3 = d->g * d->a2;
    }
    d->mod = p->sel[FXS_MOD];
    d->lfo_inc = d->mod != MOD_OFF ? fx_mrate_hz(k[FX_MRATE]) / sr : 0.f;
    d->depth = k[FX_MDEPTH];
#if FX_FORMANT
    if (d->mod == MOD_FORMANT) {
        d->fm_v = fx_vowel(k[FX_MDEPTH]); d->fm_talk = fx_vowel_talk(k[FX_MRATE]);
        d->fm_ec = 1.f - expf(-6.2831853f * 10.f / sr); d->fm_dk = expf(-1.f / (2.f * sr));   /* 10 Hz twice; the peak falls 1/e in 2 s */
        float g = tanf(3.14159265f * 160.f / sr), kq = 1.41421356f;          /* 160 Hz, Butterworth */
        d->la1 = 1.f / (1.f + g * (g + kq)); d->la2 = g * d->la1; d->la3 = g * d->la2;
    }
#endif
}

#if FX_FORMANT
/* the formant filter: a vowel's three peaks as band-passes, F1 at 0 dB, F2 -6, F3 -12, 90 / 110 / 150 Hz wide,
 * moved in log frequency between U O A E I (Peterson and Barney's men's averages, 1952); the dry signal under
 * 160 Hz kept under them, as the peaks leave the 303's fundamental out. Each vowel's level set so the demo plays
 * at the 303's loudness through it (web/test.mjs) */
static const float FM_F[5][3] = { { 300.f, 870.f, 2240.f }, { 570.f, 840.f, 2410.f }, { 730.f, 1090.f, 2440.f },
                                  { 530.f, 1840.f, 2480.f }, { 270.f, 2290.f, 3010.f } };
/* narrower peaks than the first design (90/110/150 Hz), a strong F2, and the plain low end a touch over full: the
   vowels stand out and the bass stays. Measured over saw, square, dark, bright and low-resonance sounds against that
   first design: the share of the loudness that moves between vowels 28 % -> 31 %, F2 about 6 dB nearer the loudest
   band, the bass under 160 Hz level with the plain 303 (a stronger try, 58/72/98 Hz and 40 % of the low end, reached
   34 % but cost 10 dB of bass) */
static const float FM_BW[3] = { 72.f, 88.f, 120.f }, FM_AMP[3] = { 1.f, 0.7f, 0.25f }, FM_DRY = 1.2f;
static const float FM_LVL[5] = { 4.113f, 4.050f, 4.003f, 3.610f, 2.984f };   /* +9.5 to +12.3 dB: the peaks pass little */
/* Talk (Mod speed): the line's own level opens the mouth. Each note pushes the vowel up to the one Mod depth picks,
   and as the note dies it closes toward U, so a note says "wow", an accent the loudest; the level is smoothed twice
   at 10 Hz (about 30 ms to open) and measured against its own peak, so the pedal or the Accent knob does not move it */
static float formant(fx_t *f, const dcoef_t *d, float x)
{
    float a = (x < 0.f ? -x : x) + 1e-18f;                       /* never sinks to denormals in silence */
    f->fm_e1 += d->fm_ec * (a - f->fm_e1); f->fm_e2 += d->fm_ec * (f->fm_e1 - f->fm_e2);
    float pk = f->fm_pk * d->fm_dk; f->fm_pk = f->fm_e2 > pk ? f->fm_e2 : pk;
    if (f->fm_n <= 0) {
        float v = d->fm_v;
        if (d->fm_talk > 0.f) v *= 1.f - d->fm_talk + d->fm_talk * sqrtf(f->fm_e2 / (f->fm_pk + 1e-3f));
        v = clampf(v, 0.f, 4.f);
        int i = (int)v; if (i > 3) i = 3;
        float t = v - (float)i;
        for (int j = 0; j < 3; j++) {
            float fc = FM_F[i][j] * expf(t * logf(FM_F[i + 1][j] / FM_F[i][j]));
            float g = tanf(3.14159265f * fc / f->sr), kq = FM_BW[j] / fc;
            f->fm_a1[j] = 1.f / (1.f + g * (g + kq)); f->fm_a2[j] = g * f->fm_a1[j]; f->fm_a3[j] = g * f->fm_a2[j];
            f->fm_k[j] = kq; f->fm_amp[j] = FM_AMP[j] * (fc > 500.f ? sqrtf(fc * (1.f / 500.f)) : 1.f);   /* +3 dB/oct above 500 Hz */
        }
        f->fm_gain = FM_LVL[i] + t * (FM_LVL[i + 1] - FM_LVL[i]);
        f->fm_n = 8;
    }
    f->fm_n--;
    float y = 0.f;
    for (int j = 0; j < 3; j++) {                                /* Zavalishin's TPT state-variable filter, band-pass */
        float v3 = x - f->fm_s2[j], v1 = f->fm_a1[j] * f->fm_s1[j] + f->fm_a2[j] * v3;
        float v2 = f->fm_s2[j] + f->fm_a2[j] * f->fm_s1[j] + f->fm_a3[j] * v3;
        f->fm_s1[j] = 2.f * v1 - f->fm_s1[j]; f->fm_s2[j] = 2.f * v2 - f->fm_s2[j];
        y += f->fm_amp[j] * f->fm_k[j] * v1;                     /* k v1: the band-pass at 0 dB on its peak */
    }
    float v3 = x - f->fm_l2, v1 = d->la1 * f->fm_l1 + d->la2 * v3, v2 = f->fm_l2 + d->la2 * f->fm_l1 + d->la3 * v3;
    f->fm_l1 = 2.f * v1 - f->fm_l1; f->fm_l2 = 2.f * v2 - f->fm_l2;
    return FM_DRY * v2 + f->fm_gain * y;
}
#endif

static float digital(fx_t *f, const dcoef_t *d, float x)
{
    if (d->crush_rate) { f->cr_ph += d->cr_inc; if (f->cr_ph >= 1.f) { f->cr_ph -= 1.f; f->cr_hold = x; } x = f->cr_hold; }
    else f->cr_hold = x;
    if (d->crush_bits) x = floorf(x / d->q_step + 0.5f) * d->q_step;
    if (d->djf) {                                                /* Zavalishin's TPT state-variable filter */
        float v3 = x - f->sv2, v1 = d->a1 * f->sv1 + d->a2 * v3, v2 = f->sv2 + d->a2 * f->sv1 + d->a3 * v3;
        f->sv1 = 2.f * v1 - f->sv1; f->sv2 = 2.f * v2 - f->sv2;
        float y = d->hp ? x - d->kq * v1 - v2 : v2;
        x += d->djf_w * (y - x);
    } else f->sv1 = f->sv2 = 0.f;
    if (d->mod == MOD_OFF) return x;
    f->lfo += d->lfo_inc; if (f->lfo >= 1.f) f->lfo -= 1.f;
    float tri = f->lfo < 0.5f ? 4.f * f->lfo - 1.f : 3.f - 4.f * f->lfo;   /* -1 .. 1 */
    if (d->mod == MOD_PHASER) {                                  /* 4 all-pass stages swept 200 Hz .. 3 kHz, feedback */
        float fc = 700.f * expf(tri * d->depth * 1.35f);         /* +-1.35 e-folds at full depth */
        float t = tanf(3.14159265f * fc / f->sr), c = (t - 1.f) / (t + 1.f);
        float u = x + 0.45f * f->ph_fb;
        for (int i = 0; i < 4; i++) { float y = c * u + f->ph_x[i] - c * f->ph_y[i]; f->ph_x[i] = u; f->ph_y[i] = y; u = y; }
        f->ph_fb = u;
        return 0.5f * (x + u);
    }
#if FX_FORMANT
    if (d->mod == MOD_FORMANT) return formant(f, d, x);
#endif
    /* flanger: 0.3 ms plus up to 6 ms, swept; feedback; half and half */
    float dl = (0.3f + 3.f * d->depth * (1.f + tri)) * 0.001f * f->sr;
    float rp = (float)f->fl_w - dl; while (rp < 0.f) rp += 2048.f;
    int i0 = (int)rp; float fr = rp - (float)i0;
    float dv = f->fl_buf[i0 & 2047] + fr * (f->fl_buf[(i0 + 1) & 2047] - f->fl_buf[i0 & 2047]);
    float w = x + 0.55f * dv;
    f->fl_buf[f->fl_w] = w < 1e-15f && w > -1e-15f ? 0.f : w;   /* the line's feedback never sinks to denormals */
    f->fl_w = (f->fl_w + 1) & 2047;
    return 0.5f * (x + dv);
}

/* -------------------------------------------------------------------- delay --- */
#define DL_MASK (FX_DL_N - 1u)
#define DL_Q 8192.f                   /* the line's scale: 16 bits over +-4 */
#define DL_QUIET 2                    /* a sample written within 2 steps of 0 counts as silence */
typedef struct {
    int on;                           /* the line runs this block */
    float d, s0, ds, r0, dr;          /* the target delay (samples); the send's and the return's ramps */
    float fb, ha, la, wow, i1, i2;    /* feedback; the high-pass and low-pass coefficients; the wow (samples), its rates */
} ycoef_t;

static void ycoefs(fx_t *f, const fxp_t *p, int n, ycoef_t *y)
{
    const float *k = f->ks, sr = f->sr;
    int t = p->sel[FXS_DTIME];
    float s_t = t == DLY_OFF ? 0.f : p->throw_on ? 1.f : p->bypass ? 0.f : k[FX_DSEND];   /* bypassed: a throw only */
    float r_t = t == DLY_OFF ? 0.f : expf(fx_dlevel_db(k[FX_DLEVEL]) * 0.115129255f);
    /* silent and fed nothing for a whole line: nothing to do (the line holds only silence) */
    if (f->dl_idle <= 0 && s_t < 1e-4f && f->dl_send < 1e-4f) {
        y->on = 0; f->dl_send = 0.f; f->dl_ret = r_t;
        return;
    }
    if (f->dl_idle <= 0) {                                       /* waking: the delay where it should be, no glide */
        float b = fx_dtime_beats(t ? t : DLY_8D) / (p->beat_inc > 0.f ? p->beat_inc : 1e-4f);
        while (b > (float)FX_DL_N - 1024.f) b *= 0.5f;
        f->dl_d = b; f->dl_idle = FX_DL_N;
    }
    y->on = 1;
    if (n != f->blk_dn) {                                        /* the ramps: ~8 ms, a block at a time */
        f->blk_dn = n; f->blk_dsm = 1.f - expf(-(float)n / (0.008f * sr));
        f->dl_glide = 1.f - expf(-1.f / (0.25f * sr));          /* a change of time glides over ~0.25 s */
    }
    float s1 = f->dl_send + (s_t - f->dl_send) * f->blk_dsm, r1 = f->dl_ret + (r_t - f->dl_ret) * f->blk_dsm;
    y->s0 = f->dl_send; y->ds = (s1 - f->dl_send) / (float)n; f->dl_send = s1;
    y->r0 = f->dl_ret; y->dr = (r1 - f->dl_ret) / (float)n; f->dl_ret = r1;
    float d = fx_dtime_beats(t ? t : DLY_8D) / (p->beat_inc > 0.f ? p->beat_inc : 1e-4f);   /* beat_inc: beats a sample */
    while (d > (float)FX_DL_N - 1024.f) d *= 0.5f;              /* too long for the line at this tempo: half of it (room for the wow) */
    y->d = d;
    y->fb = t == DLY_OFF ? 0.f : fx_dfb(k[FX_DFB]);
    y->ha = 1.f / (1.f + 6.2831853f * fx_dlow_hz(k[FX_DLOW]) / sr);
    y->la = 1.f - expf(-6.2831853f * fx_dhigh_hz(k[FX_DHIGH]) / sr);
    y->wow = fx_dwow_ms(k[FX_DWOW]) * 0.001f * sr;
    y->i1 = 0.57f / sr; y->i2 = 0.13f / sr;
}

static inline float tri_s(float ph)                              /* a smoothed triangle, -1 .. 1: near enough a sine */
{
    float t = ph < 0.5f ? 4.f * ph - 1.f : 3.f - 4.f * ph;
    return t * (1.5f - 0.5f * t * t);
}

/* x in, x and the echoes out; the line fed with the send and the feedback, through the loop's filters and tape */
static float delay(fx_t *f, ycoef_t *y, float x, float *pk)
{
    f->dl_d += (y->d - f->dl_d) * f->dl_glide;
    if ((f->dl_ph1 += y->i1) >= 1.f) f->dl_ph1 -= 1.f;
    if ((f->dl_ph2 += y->i2) >= 1.f) f->dl_ph2 -= 1.f;
    float d = f->dl_d + y->wow * (1.f + 0.7f * tri_s(f->dl_ph1) + 0.3f * tri_s(f->dl_ph2));   /* the wow only adds */
    int di = (int)d; float fr = d - (float)di;
    uint32_t i0 = (f->dl_w - (uint32_t)di) & DL_MASK, i1 = (i0 - 1u) & DL_MASK;
    float a0 = (float)f->dl[i0], wet = (a0 + fr * ((float)f->dl[i1] - a0)) * (1.f / DL_Q);
    float v = y->s0 * x + y->fb * wet;
    float h = y->ha * (f->dl_hy + v - f->dl_hx); f->dl_hx = v; f->dl_hy = h;   /* the low cut */
    f->dl_lp += y->la * (h - f->dl_lp);                                       /* the high cut */
    float t = clampf(f->dl_lp * (1.f / 3.f), -3.f, 3.f);                       /* tape: 3 tanh(v / 3), near enough */
    float q = 3.f * t * (27.f + t * t) / (27.f + 9.f * t * t) * DL_Q;
    int qi = (int)(q < 0.f ? q - 0.5f : q + 0.5f);
    f->dl[f->dl_w] = (int16_t)qi;
    f->dl_w = (f->dl_w + 1u) & DL_MASK;
    if (qi > DL_QUIET || qi < -DL_QUIET) f->dl_idle = FX_DL_N; else if (f->dl_idle > 0) f->dl_idle--;   /* (stays at 0: no wrap) */
    float e = y->r0 * wet;
    y->s0 += y->ds; y->r0 += y->dr;
    float ae = e < 0.f ? -e : e;
    if (ae > *pk) *pk = ae;
    return x + e;
}

/* --------------------------------------------------------------------- hall --- */
#define RV_Q 16000.f                  /* the lines' scale: 16 bits over +-2 (a little short of full scale) */
#define RV_QUIET (3.f / RV_Q)         /* below 3 steps of the lines: silence */
#define RV_IDLE (FX_RV_N + FX_RV_PRE) /* silent this long (half-rate samples): the hall holds only silence */
#define RV_OUT 0.5f                   /* the lines' sum to the hall's level (LEVEL at 0 dB) */
#define RV_H1 0.2849f                 /* the 7-tap half-band: 0.5 at its centre, these at 1 and 3 samples out */
#define RV_H3 (-0.0349f)
static const float RV_MS[8] = { 31.7f, 37.1f, 41.9f, 47.3f, 53.3f, 59.9f, 67.1f, 73.7f };   /* the HALL's lines */
static const float RV_APMS[4] = { 4.771f, 3.595f, 12.735f, 9.307f };   /* the diffusers (Dattorro's, in ms) */
static const float RV_APG[4] = { 0.75f, 0.75f, 0.625f, 0.625f };

/* the lines laid out one after another, sized for this rate (lines 0 and 4 wander: room for it) */
static void hall_init(fx_t *f)
{
    float hr = 0.5f * f->sr, m = 4.f * hr / 22050.f, need = 0.f, sc = 1.f;
    int o = 0, marg = 0;
    f->rv_m = m;
    for (int i = 0; i < 8; i++) { need += RV_MS[i] * 0.001f * hr; marg += (i & 3) ? 2 : (int)(2.f * m) + 4; }
    if (need + (float)marg > (float)FX_RV_N - 8.f)               /* (past 48 kHz: a smaller hall; the margins kept) */
        sc = ((float)(FX_RV_N - marg) - 8.f) / need;
    for (int i = 0; i < 8; i++) {
        int L = (int)(RV_MS[i] * 0.001f * hr * sc + 0.5f);
        f->rv_base[i] = f->rv_len[i] = L;
        f->rv_cap[i] = L + ((i & 3) ? 2 : (int)(2.f * m) + 4);
        f->rv_lo[i] = o; o += f->rv_cap[i];
    }
    need = 0.f; sc = 1.f; o = 0;
    for (int j = 0; j < 4; j++) need += RV_APMS[j] * 0.001f * hr + 1.f;
    if (need > (float)FX_RV_AP) sc = ((float)FX_RV_AP - 8.f) / need;
    for (int j = 0; j < 4; j++) {
        f->rv_apn[j] = (int)(RV_APMS[j] * 0.001f * hr * sc + 0.5f);
        f->rv_apo[j] = o; o += f->rv_apn[j];
    }
    f->rv_size = REV_HALL; f->rv_gsize = -1; f->rv_gk = -1.f;
    f->rv_pglide = 1.f - expf(-1.f / (0.05f * hr));             /* a change of PRE-DELAY glides over ~50 ms */
}

typedef struct {
    int on;                           /* the hall runs this block */
    float s0, ds, r0, dr;             /* the send's and the return's ramps (full rate) */
    float ha, la, pre;                /* the low cut, the high cut, the pre-delay (half-rate samples) */
    float wd0, wd4;                   /* how far lines 0 and 4 read past their length (the slow waves, a block) */
} rcoef_t;

static void rcoefs(fx_t *f, const fxp_t *p, int n, rcoef_t *r)
{
    const float *k = f->ks, sr = f->sr, hr = 0.5f * f->sr;
    int sz = p->sel[FXS_RSIZE];
    float s_t = sz == REV_OFF ? 0.f : p->rthrow_on ? 1.f : p->bypass ? 0.f : k[FX_RSEND];   /* bypassed: a throw only */
    float r_t = sz == REV_OFF ? 0.f : expf(fx_rlevel_db(k[FX_RLEVEL]) * 0.115129255f);
    /* silent and fed nothing for a whole journey through it: nothing to do */
    if (f->rv_idle <= 0 && s_t < 1e-4f && f->rv_send < 1e-4f) {
        r->on = 0; f->rv_send = 0.f; f->rv_ret = r_t;
        return;
    }
    r->on = 1;
    if (sz != REV_OFF && sz != f->rv_size) {                     /* a new size: the lines' lengths */
        f->rv_size = sz;
        for (int i = 0; i < 8; i++) f->rv_len[i] = sz == REV_ROOM ? (f->rv_base[i] + 1) / 2 : f->rv_base[i];
    }
    if (f->rv_gsize != f->rv_size || f->rv_gk != k[FX_RDECAY]) { /* the decay gains: -60 dB in DECAY, each line */
        float c = -6.90775528f / (fx_rdecay_s(k[FX_RDECAY]) * hr);
        f->rv_gsize = f->rv_size; f->rv_gk = k[FX_RDECAY];
        for (int i = 0; i < 8; i++)                              /* (with the lines' scale folded in) */
            f->rv_gq[i] = expf(c * ((float)f->rv_len[i] + ((i & 3) ? 0.f : f->rv_m))) * (1.f / RV_Q);
    }
    if (n != f->rv_bn) { f->rv_bn = n; f->rv_bsm = 1.f - expf(-(float)n / (0.008f * sr)); }   /* ~8 ms ramps */
    float s1 = f->rv_send + (s_t - f->rv_send) * f->rv_bsm, r1 = f->rv_ret + (r_t - f->rv_ret) * f->rv_bsm;
    r->s0 = f->rv_send; r->ds = (s1 - f->rv_send) / (float)n; f->rv_send = s1;
    r->r0 = f->rv_ret; r->dr = (r1 - f->rv_ret) / (float)n; f->rv_ret = r1;
    r->ha = 1.f / (1.f + 6.2831853f * fx_rlow_hz(k[FX_RLOW]) / hr);
    r->la = 1.f - expf(-6.2831853f * fx_rhigh_hz(k[FX_RHIGH]) / hr);
    r->pre = clampf(fx_rpre_ms(k[FX_RPRE]) * 0.001f * hr, 0.f, (float)FX_RV_PRE - 2.f);
    /* the waves (0.37 and 0.61 Hz) move a line's read point by under 0.02 samples a block: once a block will do */
    if ((f->rv_ph1 += 0.37f * (float)n / sr) >= 1.f) f->rv_ph1 -= 1.f;
    if ((f->rv_ph2 += 0.61f * (float)n / sr) >= 1.f) f->rv_ph2 -= 1.f;
    r->wd0 = f->rv_m * (1.f + tri_s(f->rv_ph1)); r->wd4 = f->rv_m * (1.f + tri_s(f->rv_ph2));
}

/* 16 bits over +-2: straight up to 1, then a soft knee towards 2 (a long DECAY fed hard builds up past 1);
 * truncated, so the last step of a tail falls to 0 */
static inline int rv_q(float v)
{
    float a = v < 0.f ? -v : v;
    if (a > 1.f) { float e = a - 1.f; a = 1.f + e / (1.f + e); v = v < 0.f ? -a : a; }
    return (int)(v * RV_Q);
}
static inline float rv_tap(const fx_t *f, int i)                 /* a line's oldest sample */
{
    int ri = f->rv_lw[i] - f->rv_len[i];
    if (ri < 0) ri += f->rv_cap[i];
    return (float)f->rv_l[f->rv_lo[i] + ri];
}
static inline float rv_tap_w(const fx_t *f, int i, float wd)    /* the same, wd samples further (between two) */
{
    float d = (float)f->rv_len[i] + wd;
    int dd = (int)d, ri = f->rv_lw[i] - dd, rj;
    if (ri < 0) ri += f->rv_cap[i];
    rj = ri ? ri - 1 : f->rv_cap[i] - 1;
    const int16_t *l = f->rv_l + f->rv_lo[i];
    return (float)l[ri] + (d - (float)dd) * (float)(l[rj] - l[ri]);
}

/* one sample of the hall at half the rate: the decimated send in, the tail out */
static float hall_half(fx_t *f, const rcoef_t *r, float x)
{
    /* the low cut (two poles, 12 dB an octave: the 303's bass kept out of the tail), the pre-delay */
    float h1 = r->ha * (f->rv_hy + x - f->rv_hx); f->rv_hx = x; f->rv_hy = h1;
    float h = r->ha * (f->rv_hy2 + h1 - f->rv_hx2); f->rv_hx2 = h1; f->rv_hy2 = h;
    f->rv_pre[f->rv_pw] = (int16_t)rv_q(h);
    f->rv_pre_d += (r->pre - f->rv_pre_d) * f->rv_pglide;
    int di = (int)f->rv_pre_d; float fr = f->rv_pre_d - (float)di;
    uint32_t i0 = (f->rv_pw - (uint32_t)di) & (FX_RV_PRE - 1u), i1 = (i0 - 1u) & (FX_RV_PRE - 1u);
    float a0 = (float)f->rv_pre[i0], in = (a0 + fr * ((float)f->rv_pre[i1] - a0)) * (1.f / RV_Q);
    f->rv_pw = (f->rv_pw + 1u) & (FX_RV_PRE - 1u);
    /* four all-pass diffusers: the input smeared into a cloud */
    for (int j = 0; j < 4; j++) {
        float *b = f->rv_ap + f->rv_apo[j], d = b[f->rv_apw[j]], g = RV_APG[j];
        float u = in + g * d;
        in = d - g * u;
        b[f->rv_apw[j]] = u < 1e-15f && u > -1e-15f ? 0.f : u;  /* (no denormals in the cloud's tail) */
        if (++f->rv_apw[j] >= f->rv_apn[j]) f->rv_apw[j] = 0;
    }
    /* the eight lines: read (0 and 4 wandering), darken and fade (the low-pass fed the faded sample) */
    float y[8], sum = 0.f;
    y[0] = rv_tap_w(f, 0, r->wd0);
    y[4] = rv_tap_w(f, 4, r->wd4);
    y[1] = rv_tap(f, 1); y[2] = rv_tap(f, 2); y[3] = rv_tap(f, 3);
    y[5] = rv_tap(f, 5); y[6] = rv_tap(f, 6); y[7] = rv_tap(f, 7);
    for (int i = 0; i < 8; i++) {
        f->rv_lp[i] += r->la * (y[i] * f->rv_gq[i] - f->rv_lp[i]);
        y[i] = f->rv_lp[i];
        sum += y[i];
    }
    /* mixed (Householder: each line gets its own less a quarter of all), the input added with alternating signs */
    float mix = -0.25f * sum, e = 0.5f * in, out = 0.f;
    for (int i = 0; i < 8; i++) {
        f->rv_l[f->rv_lo[i] + f->rv_lw[i]] = (int16_t)rv_q(y[i] + mix + ((i & 1) ? -e : e));
        if (++f->rv_lw[i] >= f->rv_cap[i]) f->rv_lw[i] = 0;
        out += (i & 1) ? -y[i] : y[i];
    }
    float lv = (y[0] < 0.f ? -y[0] : y[0]) + (y[3] < 0.f ? -y[3] : y[3]) + (h < 0.f ? -h : h);
    if (lv > RV_QUIET) f->rv_idle = RV_IDLE; else if (f->rv_idle > 0) f->rv_idle--;
    return out;
}

/* x in, x and the hall out (full rate): down by two, the hall every other sample, back up in a straight line */
static float hall(fx_t *f, rcoef_t *r, float x, float *pk)
{
    f->rv_dr[f->rv_dw] = r->s0 * x;
    f->rv_dw = (f->rv_dw + 1) & 7;
    float o;
    if ((f->rv_odd ^= 1)) {
        const float *d = f->rv_dr;
        int w = f->rv_dw;                                        /* the newest at w - 1 */
        float xd = 0.5f * d[(w - 4) & 7] + RV_H1 * (d[(w - 3) & 7] + d[(w - 5) & 7]) + RV_H3 * (d[(w - 1) & 7] + d[(w - 7) & 7]);
        f->rv_ya = f->rv_yb;
        f->rv_yb = hall_half(f, r, xd);
        o = f->rv_ya;
    } else
        o = 0.5f * (f->rv_ya + f->rv_yb);
    o *= r->r0 * RV_OUT;
    r->s0 += r->ds; r->r0 += r->dr;
    float ao = o < 0.f ? -o : o;
    if (ao > *pk) *pk = ao;
    return x + o;
}

/* ------------------------------------------------------------------- master --- */
typedef struct {
    int comp, pump;
    float thr, mk, att, rel, mix, out, pump_db, divs, fall;
} mcoef_t;

static void mcoefs(const fx_t *f, const fxp_t *p, mcoef_t *m)
{
    const float *k = f->ks, sr = f->sr;
    m->comp = k[FX_COMP] > 0.002f;
    m->thr = m->mk = m->att = m->rel = 0.f;
    if (m->comp) {
        m->thr = fx_db(3.1f) + fx_comp_db(k[FX_COMP]);
        m->mk = -0.7f * fx_comp_db(k[FX_COMP]) * 0.75f;         /* 70 % of the 4:1 reduction at the loudest accent:
                                                                    the 303's loudness about where it was */
        m->att = 1.f - expf(-1.f / (fx_att_ms(k[FX_ATT]) * 0.001f * sr));
        m->rel = 1.f - expf(-1.f / (fx_rel_ms(k[FX_REL]) * 0.001f * sr));
    }
    m->mix = k[FX_PMIX];
    m->out = f->out_lin;                                         /* fx_process keeps it for the knob's value */
    int ps = p->sel[FXS_PUMP];
    m->pump = ps != PUMP_OFF && p->run && k[FX_PUMPAMT] > 0.002f;
    m->pump_db = fx_pump_db(k[FX_PUMPAMT]);
    m->divs = ps == PUMP_8 ? 2.f : ps == PUMP_2 ? 0.5f : 1.f;   /* ducks a beat */
    m->fall = 0.003f * sr * p->beat_inc * m->divs;               /* 3 ms down, as a part of the duck's cycle */
}

/* the compressor: a peak detector in dB with attack and release, 4:1 above the threshold with a 6 dB soft knee */
static float compress(fx_t *f, const mcoef_t *m, float x, float *gr_max)
{
    float a = x < 0.f ? -x : x, l = fx_db(a + 1e-6f);
    f->comp_env += (l > f->comp_env ? m->att : m->rel) * (l - f->comp_env);
    float o = f->comp_env - m->thr, gr;
    if (o <= -3.f) gr = 0.f;
    else if (o < 3.f) { float u = o + 3.f; gr = 0.75f * u * u / 12.f; }
    else gr = 0.75f * o;
    if (gr > *gr_max) *gr_max = gr;
    float y = x * expf((m->mk - gr) * 0.115129255f);
    return x + m->mix * (y - x);
}

/* --------------------------------------------------------------- the whole strip --- */
void fx_process(fx_t *f, fxp_t *p, float *buf, int n)
{
    if (n <= 0) return;
    if (n != f->blk_n) {                                         /* the block's constants, kept for its length */
        f->blk_n = n;
        f->blk_sm = 1.f - expf(-(float)n / (0.010f * f->sr));   /* the knobs glide (~10 ms), a block at a time */
        f->blk_fall = expf(-(float)n / (0.3f * f->sr));
    }
    float sm = f->blk_sm;
    for (int i = 0; i < NFX; i++) f->ks[i] += (p->k[i] - f->ks[i]) * sm;
    if (f->ks[FX_OUT] != f->out_k) { f->out_k = f->ks[FX_OUT]; f->out_lin = expf(fx_out_db(f->out_k) * 0.115129255f); }
    coef_t c;
    /* the channel is in while its GAIN is up or its EQ off noon (both there: transparent, as if the 303 went to
     * the desk with nothing on it). It runs in the 4x part: its gain stage clips, and its EQ's treble, worked out
     * with the bilinear map, would land 17 % high at 10 kHz at 1x (4x: 1 %; the FM-1's 2x: 4 %, 0.3 dB) */
    int bx_gain = f->ks[FX_GAIN] > 0.002f, bx_eq_on = bx_gain || f->ks[FX_TILT] > 0.502f || f->ks[FX_TILT] < 0.498f;
    int os_on = p->pedal == PEDAL_RAT || bx_eq_on;
    if (bx_eq_on) {
        if (f->ks[FX_TILT] != f->bx_t) bx_eq_build(f, f->ks[FX_TILT]);
        if (!f->bx_eq_on) f->bx_J[0] = f->bx_J[1] = f->bx_J[2] = f->bx_J[3] = 0.f;
    }
    f->bx_eq_on = bx_eq_on;
    if (!bx_gain) f->bx_vc = f->bx_v6 = 0.f;                     /* C12 settles while the stage is out */
    if (os_on) coefs(f, p, &c); else c.rat = 0;
    float pk_rat = 0.f, pk_bx = 0.f, g_min = 1.f, gr_c = 0.f, duck = 0.f;
    dcoef_t dc; dcoefs(f, p, &dc);
    mcoef_t mc; mcoefs(f, p, &mc);
    ycoef_t yc = { 0 }; ycoefs(f, p, n, &yc);
    rcoef_t rc = { 0 }; rcoefs(f, p, n, &rc);
    float pk_dly = 0.f, pk_rev = 0.f;
    float beat = p->beat;
    float rel = f->lim_rel;
    float byp = f->byp;
    const float byt = p->bypass ? 1.f : 0.f, bst = f->byp_st;
    /* the 4x part (the RAT, the mixer channel and the FIRs around them) only while it does something: the pedal
     * on, or the trim or the tilt off their neutral (where the channel is transparent). Off, the 303 goes straight
     * to the digital page's effects, 24 samples (0.5 ms) sooner; back on, the 4x part starts from silence, a
     * fade-in of those 24 samples. On the FM-1 that part is most of the strip's cost. */
    if (os_on && !f->os_on) {
        for (int j = 0; j < 2 * FX_UPN; j++) f->up[j] = 0.f;
        for (int j = 0; j < 2 * FX_FIR; j++) f->dn[j] = 0.f;
    }
    f->os_on = os_on;
    for (int i = 0; i < n; i++) {
      float out = 0.f;
      const float x_in = buf[i];
      f->bd[f->bd_w & (FX_BD_N - 1)] = x_in;                     /* the dry 303, for the bypass */
      if (!os_on) out = buf[i];
      else {
        /* up to 4x: the newest input first in the doubled ring */
        f->up_w = f->up_w ? f->up_w - 1 : FX_UPN - 1;
        f->up[f->up_w] = f->up[f->up_w + FX_UPN] = buf[i] * V_PER_UNIT;
        const float *x = f->up + f->up_w;
        for (int ph = 0; ph < FX_OS; ph++) {
            float u = 0.f;
#if FX_OS == 2
            /* the 2x FIR is half-band and symmetric: phase 0 takes 12 pairs, phase 1 the centre tap alone */
            if (ph == 0) for (int q = 0; q < 12; q++) u += f->h[2 * q] * (x[q] + x[23 - q]);
            else u = f->h[23] * x[11];
#else
            for (int j = ph, q = 0; j < FX_FIR; j += FX_OS, q++) u += f->h[j] * x[q];
#endif
            u *= (float)FX_OS;
            float w = u;
            if (c.rat) { float r = rat(f, &c, u, &pk_rat) * c.level; w = u + c.blend * (r - u); }
            float y = bx_gain ? channel(f, &c, w, &pk_bx) : w;
            if (bx_eq_on) y = bx_eq(f, y);
            y *= 1.f / V_PER_UNIT;
            f->dn_w = f->dn_w ? f->dn_w - 1 : FX_FIR - 1;
            f->dn[f->dn_w] = f->dn[f->dn_w + FX_FIR] = y;
            if (ph == 0) {                     /* down to 1x: (FX_FIR - 1) / FX_OS samples behind (24 at 4x, 23 at 2x) */
                const float *d = f->dn + f->dn_w;
#if FX_OS == 2
                out = f->h[23] * d[23];                          /* the centre and 12 symmetric pairs: 13 multiplies */
                for (int k = 0; k < 12; k++) out += f->h[2 * k] * (d[2 * k] + d[46 - 2 * k]);
#else
                for (int j = 0; j < FX_FIR; j++) out += f->h[j] * d[j];
#endif
            }
        }
      }
        out = digital(f, &dc, out);
        if (byp > 0.f) {                         /* the bypass: the dry 303 in place of the inserts, in step with the
                                                    4x part's delay while that runs (no comb as it fades) */
            float dry = os_on ? f->bd[(f->bd_w - FX_LAT) & (FX_BD_N - 1)] : x_in;
            out = byp >= 1.f ? dry : out + byp * (dry - out);
        }
        if (yc.on) out = delay(f, &yc, out, &pk_dly);
        if (rc.on) out = hall(f, &rc, out, &pk_rev);
        const float pre = out;                   /* before the compressor and the pump (the bypass skips them) */
        if (mc.comp) out = compress(f, &mc, out, &gr_c); else f->comp_env = -120.f;
        if (mc.pump) {                                           /* the pump: down in 3 ms, back up over the rest */
            float ph = beat * mc.divs; ph -= floorf(ph);
            float sh;
            /* down along a smoothstep (no corner where it starts: a straight line in dB from the flat top ticked
             * at full depth), back up as a square, flat again at the next beat */
            if (ph < mc.fall) { float u = ph / mc.fall; sh = u * u * (3.f - 2.f * u); }
            else { sh = (1.f - ph) / (1.f - mc.fall); sh *= sh; }
            float dd = mc.pump_db * sh;
            if (dd > duck) duck = dd;
            out *= expf(-dd * 0.115129255f);
        }
        if (byp > 0.f) out = byp >= 1.f ? pre : out + byp * (pre - out);
        beat += p->beat_inc;
        out *= mc.out;
        /* the limiter: down at once to the ceiling, back up over ~80 ms */
        float a = out < 0.f ? -out : out, tg = a > LIM_CEIL ? LIM_CEIL / a : 1.f;
        if (tg < f->lim_g) f->lim_g = tg; else f->lim_g += (tg - f->lim_g) * rel;
        if (f->lim_g < g_min) g_min = f->lim_g;
        out *= f->lim_g;
        buf[i] = out;
        if (++f->sc_n >= 4) {                                    /* the scope */
            f->sc_n = 0;
            float s = clampf(out * (127.f / 3.5f), -127.f, 127.f);
            p->scope[p->scope_w] = (int8_t)(s < 0.f ? s - 0.5f : s + 0.5f);
            p->scope_w = (p->scope_w + 1) % FX_SCOPE;
        }
        f->bd_w++;
        if (byp != byt) { byp += byp < byt ? bst : -bst; byp = byp < 0.f ? 0.f : byp > 1.f ? 1.f : byp; }
    }
    f->byp = byp;
    if (byp >= 1.f) pk_rat = pk_bx = gr_c = duck = 0.f;          /* bypassed: their meters fall (they run on, unheard) */
    /* meters: up at once, down over ~0.3 s */
    float fall = f->blk_fall;
    pk_rat /= RAIL;
    p->m_rat = c.rat ? (pk_rat > p->m_rat * fall ? pk_rat : p->m_rat * fall) : 0.f;
    p->m_bx = pk_bx > p->m_bx * fall ? pk_bx : p->m_bx * fall;
    float gr = g_min < 1.f ? -fx_db(g_min) : 0.f;
    p->m_gr = gr > p->m_gr * fall ? gr : p->m_gr * fall;
    p->m_comp = gr_c > p->m_comp * fall ? gr_c : p->m_comp * fall;
    p->m_pump = duck > p->m_pump * fall ? duck : p->m_pump * fall;
    p->m_dly = pk_dly > p->m_dly * fall ? pk_dly : p->m_dly * fall;
    p->m_rev = pk_rev > p->m_rev * fall ? pk_rev : p->m_rev * fall;
    /* decaying states and meters below -300 dB: 0, before they turn denormal and slow every sample's maths
     * (v303.c says more). Once a block; the histories drain to exact zeros once their inputs are. */
    #define DZ(x) do { if ((x) < 1e-15f && (x) > -1e-15f) (x) = 0.f; } while (0)
    DZ(f->hp_x); DZ(f->hp_y); DZ(f->vo); DZ(f->ih4); DZ(f->ih5); DZ(f->ih6); DZ(f->v); DZ(f->ih7); DZ(f->ih8);
    DZ(f->dc_x); DZ(f->dc_y); DZ(f->bx_vc); DZ(f->bx_v6); DZ(f->bx_J[0]); DZ(f->bx_J[1]); DZ(f->bx_J[2]); DZ(f->bx_J[3]); DZ(f->cr_hold);
    DZ(f->sv1); DZ(f->sv2); DZ(f->ph_fb); DZ(f->fl_fb); DZ(f->dl_hx); DZ(f->dl_hy); DZ(f->dl_lp); DZ(f->comp_env);
    for (int j = 0; j < 4; j++) { DZ(f->ph_x[j]); DZ(f->ph_y[j]); }
    for (int j = 0; j < 2 * FX_UPN; j++) DZ(f->up[j]);
    for (int j = 0; j < 8; j++) { DZ(f->rv_lp[j]); DZ(f->rv_dr[j]); }
    DZ(f->rv_hx); DZ(f->rv_hy); DZ(f->rv_hx2); DZ(f->rv_hy2); DZ(f->rv_ya); DZ(f->rv_yb);
    DZ(p->m_rat); DZ(p->m_bx); DZ(p->m_gr); DZ(p->m_comp); DZ(p->m_pump); DZ(p->m_dly); DZ(p->m_rev);
    #undef DZ
}
