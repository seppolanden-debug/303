/* SPDX-License-Identifier: GPL-3.0-only */
/* v303: see v303.h. Ported from acid303.py (the diode path), sample for sample where it can be:
 * the same envelopes, accent sweep, cutoff law, ceiling, oscillator and diode ladder. */
#include "v303.h"
#include "v303_tables.h"
#include <math.h>
#include <string.h>

#define PI_F 3.14159265358979f

/* ---------------------------------------------------------------- helpers --- */
static inline float tanh_fast(float x)        /* Lambert's continued fraction, 7th order */
{
    if (x > 4.97f) x = 4.97f; else if (x < -4.97f) x = -4.97f;
    float x2 = x * x;
    float a = x * (135135.f + x2 * (17325.f + x2 * (378.f + x2)));
    float b = 135135.f + x2 * (62370.f + x2 * (3150.f + 28.f * x2));
    return a / b;
}
static inline float tanh_fast_nd(float x, float *den)   /* tanh_fast(x) is this over *den */
{
    if (x > 4.97f) x = 4.97f; else if (x < -4.97f) x = -4.97f;
    float x2 = x * x;
    *den = 135135.f + x2 * (62370.f + x2 * (3150.f + 28.f * x2));
    return x * (135135.f + x2 * (17325.f + x2 * (378.f + x2)));
}
static inline float th(const v303_t *v, float x) { return v->q.fast_tanh ? tanh_fast(x) : tanhf(x); }
static inline float softplus(float x) { return x > 20.f ? x : log1pf(expf(x)); }
/* V303_M_RING: full resonance's fraction of critical feedback, for a peak at hz. A real TB-303's ringing dies
 * at much the same rate whatever its pitch (3 patterns of a recorded 303, the decay a second by the ringing's
 * frequency: 51 at 200-400 Hz, 132 at 400-700, 202 at 700-1200, 242 at 1.2-2 kHz, 257 at 2-3.5 kHz, 271 above),
 * where a fixed fraction (0.85: 92, 131, 229, 334, 504, 739) lets it die faster the higher it rings. So the loop
 * falls short of singing by RING_HZ / hz (this: 40, 158, 206, 238, 264, 295), never by more than the Bassline
 * fit's 0.45 (which this law reaches near 290 Hz, and which keeps the Bassline's low peaks) nor less than 0.03. */
#define RING_HZ 130.f
#define RING_MIN 0.55f
#define RING_MAX 0.97f
static inline float ring_kf(float hz)
{
    float k = 1.f - RING_HZ / hz;
    return k < RING_MIN ? RING_MIN : k > RING_MAX ? RING_MAX : k;
}

#define CURVE 0.6f                                 /* the capacitor curve of the saw (acid303.py CURVE) */
static float curve_den, curve_inv, curve_mean;
static inline float curved(float p)                /* (1 - e^(-c p)) / (1 - e^(-c)), 5th-order series */
{
    const float c = CURVE, c2 = c * c / 2.f, c3 = c * c * c / 6.f, c4 = c * c * c * c / 24.f,
                c5 = c * c * c * c * c / 120.f;
    return p * (c - p * (c2 - p * (c3 - p * (c4 - p * c5)))) * curve_inv;
}

/* ---------------------------------------------------------------- set-up --- */
void v303_init(v303_t *v, float sr, const v303_quality_t *q)
{
    memset(v, 0, sizeof *v);
    v->rng = 0x9E3779B9u;
#if ACID1_SECRET
    for (int i = 0; i < 6; i++) v->ss_ph[i] = 0.137f + 0.381966f * (float)i - (float)(int)(0.137f + 0.381966f * (float)i);   /* spread, golden-ratio steps */
#endif
    v->q = *q;
    if (v->q.os != 1 && v->q.os != 2 && v->q.os != 4) v->q.os = 4;
    if (v->q.newton_max < 1) v->q.newton_max = 1;
    if (v->q.ctrl < 1) v->q.ctrl = 1;
    v->sr = sr; v->fso = sr * (float)v->q.os;
    curve_den = 1.f - expf(-CURVE);
    curve_inv = 1.f / curve_den;
    curve_mean = 2.f * (1.f - curve_den / CURVE) / curve_den - 1.f;   /* mean of 2 curved(p) - 1 over 0..1 */
    v->osc_norm = 1.f; v->makeup = 1.f; v->res_gain = 1.f; v->out_gain = 1.f; v->top_drive = 1.f;
    v->k_kf = 0.55f; v->k_kstep = 0.f;
    v->note = v->target = 33.f;
    /* decimator: windowed sinc (Blackman), 16 taps per oversampling step, cutoff 0.92 x Nyquist of sr */
    v->firlen = 16 * v->q.os;
    if (v->q.os > 1) {
        float fc = 0.5f / (float)v->q.os * 0.92f, sum = 0.f, mid = 0.5f * (float)(v->firlen - 1);
        for (int i = 0; i < v->firlen; i++) {
            float t = (float)i - mid, x = 2.f * fc * t;
            float s = fabsf(x) < 1e-6f ? 1.f : sinf(PI_F * x) / (PI_F * x);
            float w = 0.42f - 0.5f * cosf(2.f * PI_F * (float)i / (float)(v->firlen - 1))
                      + 0.08f * cosf(4.f * PI_F * (float)i / (float)(v->firlen - 1));
            v->fir[i] = 2.f * fc * s * w; sum += v->fir[i];
        }
        for (int i = 0; i < v->firlen; i++) v->fir[i] /= sum;
    }
}

void v303_default_params(v303_params_t *p)
{
    memset(p, 0, sizeof *p);
    p->cutoff = 0.477f; p->resonance = 0.97f; p->envmod = 0.52f; p->decay = 0.7463f; p->accent = 0.85f;
    p->drive = 1.f; p->peak_max = 4000.f; p->acc_over = 0.8f; p->acc_grit = 1.5f; p->res_link = 0.5f;
    p->square = 0; p->meas = V303_M_DEFAULT;
}

void v303_set_params(v303_t *v, const v303_params_t *p)
{
    v->p = *p;
    float sr = v->sr;
    /* the filter envelope's time constant, from the 303's circuit (v303_decay_tau): 68 ms fully left to 1.07 s
     * fully right, most of the knob in the short times as on its A-taper pot. An Acidlab Bassline measured
     * 0.105-0.92 s (2 Dec 2026), the first law (acid303.py) 0.05-0.5 s; the approved 0.3875 s is DECAY 0.7463. */
    float dec_tau = (p->meas & V303_M_DECAY) ? v303_decay_tau(p->decay) : (0.2f + p->decay * 1.8f) * 0.25f;
    v->nd = expf(-1.f / (dec_tau * sr));
    /* the constants (the rates, the oscillator's and the loop's high-pass, the square's shape, the output stage):
     * the sample rate and the flags set them, not the knobs. This runs every block (the knobs glide), so they are
     * computed once per set of flags: about 25 exp / tan / log fewer a block, the same values. */
    if (!v->c_ok || v->c_meas != p->meas) {
        const float dL = (float)(v->q.ctrl - 1);
        /* accents: the 4066 (IC12) shorts the decay pot, so C62 drains through R138 alone: 68 ms, DECAY fully left */
        v->ad = expf(-1.f / (((p->meas & V303_M_ACCDEC) ? 0.068f : 0.05f) * sr));
        v->slide_c = expf(-1.f / (0.022f * sr));
        v->sw_ch = 1.f - expf(-1.f / (0.04f * sr)); v->sw_dc = expf(-1.f / (0.35f * sr));
        v->att = expf(-1.f / (0.002f * sr)); v->rel = expf(-1.f / (0.008f * sr));
        v->a_osc = expf(-2.f * PI_F * ((p->meas & V303_M_OUT) ? 44.486f : 20.f) / v->fso);
        v->gh = tanf(PI_F * ((p->meas & V303_M_TOP) ? 29.f : (p->meas & V303_M_FBHP) ? 150.f : 120.f) / v->fso);
        v->inv_m44 = 1.f / (1.f + v->gh);
        /* Open303's measured behaviours (rosic Open303.cpp, as ported in X0X's bass303.c) */
        v->rc1 = expf(-1.f / (0.003f * sr));           /* normalAttack: the envelope's 3 ms RC follower */
        v->rc2 = expf(-1.f / (0.015f * sr));           /* the accent path's 15 ms follower */
        v->ampd_c = expf(-1.f / (((p->meas & V303_M_VEG) ? 1.5f : 1.23f) * sr));   /* the amp envelope: R123 1.5M x
                                                       C42 1 uF in the circuit (the Bassline 1.44 s), Open303 1230 ms */
        {   /* the measured square's mean over a cycle and the height of its jump at the reset */
            const float F = 69.98419960f, O = 4.37f;
            v->sq_dc = -(logf(coshf(F + O)) - logf(coshf(F - O))) / (2.f * F);
            v->sq_h2 = 0.5f * (tanhf(F + O) + tanhf(F - O));
        }
        {   /* output stage at the host rate: high-pass 24 Hz, all-pass 14 Hz, notch 7.5 Hz (4.7 octaves) */
            float a = expf(-2.f * PI_F * 24.167f / sr); v->o_hp_a = a; v->o_hp_b0 = 0.5f * (1.f + a);
            float t = tanf(PI_F * 14.008f / sr); v->o_ap_c = (t - 1.f) / (t + 1.f);
            float w = 2.f * PI_F * 7.5164f / sr, sn = sinf(w), cs = cosf(w);
            float xx = 0.5f * 0.69314718f * 4.7f * w / sn, alpha = sn * 0.5f * (expf(xx) - expf(-xx));
            float sc = 1.f / (1.f + alpha);
            v->nt_b0 = sc; v->nt_b1 = -2.f * cs * sc; v->nt_a1 = 2.f * cs * sc; v->nt_a2 = (alpha - 1.f) * sc;
        }
        /* the control rate looks ctrl - 1 samples ahead along the decays (render_body): the powers, once */
        v->ad_L = powf(v->ad, dL);
        v->slide_L = powf(v->slide_c, dL);
        v->c_meas = p->meas; v->c_ok = 1;
    }
    v->nd_L = powf(v->nd, (float)(v->q.ctrl - 1));
    /* The filter as the 303's circuit (V303_M_TOP, from the service notes, Feb 1982): the ladder's top pair Q22
     * has its bases on a fixed, decoupled voltage, so it drains the last stage too. That puts the resonant peak
     * 5 times above the passband's corner instead of 11.7, closer to the body, as an Acidlab Bassline shows. The
     * resonance loop's coupling capacitors (C27/C25 into 100k, 16 Hz; C23 into R97 + R98, 13 Hz) take the place
     * of Open303's 150 Hz high-pass, one pole at their sum, 29 Hz: the resonance keeps ringing at low cutoffs
     * (late in a long sweep the Bassline's peak is at 123 Hz, this one's 117; the 150 Hz one had lost it). Full
     * resonance at 0.55 of where the loop would start to sing on its own, fitted on the Bassline (cutoff at 12,
     * resonance full: harmonics 2-6 +4.7 +8.8 +6.4 -4.2 -12.0 dB against the fundamental; this +4.4 +9.0 +4.1 -3.4
     * -8.5; the earlier ladder -0.9 0 +2.9 +4.1 -2.2); with V303_M_RING the fraction follows the peak's frequency
     * instead (ring_kf: 0.55 up to about 290 Hz, then closer to singing the higher it rings, as a real 303's
     * recordings show). The ladder's own gain is a fifth now; its output stage is
     * driven twice as hard as before per unit of the ladder's output, so it saturates less than it did (the
     * Bassline shows little such distortion; driven 5 times, as before overall, it adds a bump past the peak),
     * and 1.15 after it, which gives the previous voice's peak and rms on the strip test's demo (3.17, 0.40). */
    v->k_base = p->resonance * ((p->meas & V303_M_TOP) ? V303_KC_TOP : 1.05f * V303_KC);
    v->k_fb = v->k_base * (!(p->meas & V303_M_TOP) ? 1.f : (p->meas & V303_M_RING) ? v->k_kf : 0.55f);
    v->top_drive = (p->meas & V303_M_TOP) ? 2.f : 1.f;
    v->out_gain = (p->meas & V303_M_TOP) ? 1.15f : 1.f;
    /* The filter stays where the cutoff puts it whatever the resonance, as in the circuit (the resonance pot only
     * sets the feedback): the peak grows out of it, up to R_OSC (1.42) times above. Calibrated on an Acidlab
     * Bassline: resonance up at a fixed cutoff, the fundamental drops ~6.6 dB, the loudness only ~1.7 dB, and the
     * sound gets brighter. (Earlier the base slid down with resonance, by up to 4.7x, to hold the peak at the knob's
     * frequency: at low cutoffs that cost 12-15 dB and made it darker.) R_OSC keeps resonance 0.97 as it was. */
    v->r_eff = (p->meas & V303_M_TOP) ? V303_R_OSC_TOP : V303_R_OSC;
    /* Resonance and level. On the Bassline (cutoff at 12, env mod at 0) resonance from 0 to full costs 1.2 dB of
     * level and gains 7.8 dB A-weighted: the peak adds, the body stays. Here the ladder's passband sinks with the
     * feedback, about 10 dB on average, and at low resonance the output stage was driven up to 10 times harder
     * than at 0.97 (its tanh peaking at 2.5-5 instead of 0.5). This gain, before that stage, gives the level back:
     * 0 dB from resonance 0.9 up, so the approved 0.97 is untouched; at 0 it matches the Bassline (-8.1 dB
     * A-weighted and +0.9 dB unweighted against full, the Bassline -7.8 and +1.2). In 0.1 steps of the knob. */
    {
        static const float RG[11] = { -10.58f, -7.59f, -5.63f, -4.22f, -3.10f, -2.20f, -1.48f, -0.86f, -0.38f, 0.f, 0.f };
        /* with the 303's filter (V303_M_TOP) the loss is smaller: this table gives the Bassline's +1.2 dB
         * unweighted at resonance 0 against full, and -6.7 dB A-weighted (the Bassline -7.8) */
        static const float RGT[11] = { -5.67f, -4.70f, -3.76f, -2.95f, -2.28f, -1.71f, -1.26f, -0.84f, -0.50f, -0.23f, 0.f };
        /* with the ringing as a real 303's (V303_M_RING) the passband sinks further at high cutoffs: this table
         * keeps the loudness at each resonance as the one above gives it (to 0.01 dB, averaged over cutoffs 0.3-0.6
         * and two octaves of ACID-1's demo riff) */
        static const float RGR[11] = { -5.67f, -3.14f, -1.44f, -0.18f, 0.79f, 1.59f, 2.21f, 2.74f, 3.07f, 2.99f, 1.62f };
        const float *rg = !(p->meas & V303_M_TOP) ? RG : (p->meas & V303_M_RING) ? RGR : RGT;
        float r = p->resonance * 10.f; if (r < 0.f) r = 0.f; if (r > 10.f) r = 10.f;
        int i = (int)r; if (i > 9) i = 9;
        float db = rg[i] + (r - (float)i) * (rg[i + 1] - rg[i]);
        v->res_gain = (p->meas & V303_M_RESLVL) ? exp2f(db * 0.16609640f) : 1.f;   /* 10^(dB/20) */
    }
    {   /* calculateEnvModScalerAndOffset: c = where the cutoff sits in the 303's own range */
        float base = 60.f * exp2f(p->cutoff * 6.f);
        float cc = log2f(base / 313.8152786f) / 2.931683907f; if (cc < 0.f) cc = 0.f; if (cc > 1.f) cc = 1.f;
        float slo = 3.773996325f * p->envmod + 0.736965594f, shi = 4.194548788f * p->envmod + 0.864344901f;
        v->em_scaler = (1.f - cc) * slo + cc * shi;
        v->em_offset = 0.048292931f * cc + 0.294391201f;
    }
    v->top = log2f(p->peak_max); v->top2 = v->top + p->acc_over;
    v->sw_rate = 1.f + p->resonance * (1.f + 2.f * p->res_link);
    v->sw_amt = p->accent * (1.f + 1.5f * p->res_link * p->resonance);
    v->acc_dir = p->accent * 1.5f;
    {   /* the bark and the grit (tuned by ear) follow the ACCENT knob as the 303's accent does: none at 0, as they
         * were at the default 0.85 (x / x is exactly 1). Before they ignored the knob: at 0 an accent still jumped
         * 0.8 octave and drove the filter harder. The short decay stays at every setting: on the 303 the accent
         * line shorts the DECAY pot (IC12), whatever the ACCENT pot says. */
        float ak = p->accent / 0.85f;
        v->acc_ov = p->acc_over * ak; v->acc_gr = p->acc_grit * ak;
    }
    if (p->meas & V303_M_ACCSW) {
        /* The 303's accent sweep (service notes, Feb 1982): on accents the MEG runs through IC12 to VR7, the
         * accent pot; its wiper drives D24 and R46 47k into one end of VR4b, the 50k second gang of the
         * resonance pot, whose other end carries C13, 1 uF to ground. VR4b's wiper feeds the cutoff's summing
         * node through R72 100k. Resonance up moves that wiper from the drive to the capacitor: the accent's
         * lift comes later, lasts longer and stands lower (peak at 0, 23 and 53 ms for resonance 0, 0.5, 0.97).
         * R46 and the pot's upper part in series (gx), the part to C13 (gb), R72 (gm); the summing node taken
         * as ground. 1.01 octaves a volt at the wiper: R72 against R63 220k, through which ENV MOD's full
         * 9.8 V swing gives Open303's measured 4.5 octaves. This replaces the lift tuned by ear (both terms). */
        float r = p->resonance < 0.f ? 0.f : p->resonance > 1.f ? 1.f : p->resonance;
        float ra = r * 50e3f, rb = (1.f - r) * 50e3f;
        if (ra < 100.f) ra = 100.f;
        if (rb < 100.f) rb = 100.f;
        v->acc_gx = 1.f / (47e3f + ra); v->acc_gb = 1.f / rb; v->acc_gm = 1.f / 100e3f;
        v->acc_k = 1.f / (sr * 1e-6f);               /* dt / C13 */
        v->acc_isum = 1.f / (v->acc_gx + v->acc_gb + v->acc_gm);
        v->acc_drain = v->acc_gb / (v->acc_gb + v->acc_gm);
        v->acc_rate = v->acc_k * v->acc_gb * v->acc_gm / (v->acc_gb + v->acc_gm);
        v->acc_dir = 0.f; v->sw_amt = 1.01f;
    }
}

void v303_note_on(v303_t *v, int midi_note, float accent, int slide)
{
    v->target = (float)midi_note;
    v->gliding = slide;
    v->gate = 1;
    v->cur_acc = accent;
    v->snap = 1;
    if (!slide) {                                    /* a new note: the envelopes start again */
        if (accent > 0.f) v->ae = accent;
        v->e = 1.f;
        v->ampd = 1.f;                               /* the amp envelope starts again (not on a slide) */
        v->note = v->target;                         /* and the pitch jumps */
        if (v->p.osc_reset) v->phase = 0.f;          /* the wave from its edge: every attack the same */
    }
}
void v303_gate_off(v303_t *v) { v->gate = 0; }
void v303_set_step_accent(v303_t *v, float accent) { v->cur_acc = accent; }

/* ---------------------------------------------------------------- filter --- */
/* (T/2) f(s, x) of the diode ladder (see diode303.c), and optionally the Jacobian's terms */
typedef struct { float d0, d1, d2, d3, d4; } dterm_t;
/* one stage's pair: tanh, or with the pair unequal (a != 0) tanh(x) + a (1 - tanh(x)^2); d its slope */
static inline float stage(const v303_t *v, float x, float a, float *d)
{
    float h = th(v, x), q = 1.f - h * h;
    if (a == 0.f) { *d = q; return h; }
    *d = q * (1.f - 2.f * a * h);
    return h + a * q;
}
static inline void fhat(const v303_t *v, const float s[5], float x, float g, float f[5], dterm_t *dt)
{
    float k = v->k_fb, a1 = V303_A1, d0, d1, d2, d3;
    float u = x - k * (s[3] - s[4]);
    float t0 = stage(v, u - s[0], v->asym[0], &d0), t1 = stage(v, s[0] - s[1], v->asym[1], &d1);
    float t2 = stage(v, s[1] - s[2], v->asym[2], &d2), t3 = stage(v, s[2] - s[3], v->asym[3], &d3);
    float d4 = 0.f, t4 = (v->p.meas & V303_M_TOP) ? stage(v, s[3], 0.f, &d4) : 0.f;   /* the top pair, Q22 */
    f[0] = g * a1 * (t0 - t1);
    f[1] = g * (t1 - t2);
    f[2] = g * (t2 - t3);
    f[3] = g * (t3 - t4);
    f[4] = v->gh * (s[3] - s[4]);
    if (dt) { dt->d0 = d0; dt->d1 = d1; dt->d2 = d2; dt->d3 = d3; dt->d4 = d4; }
}

/* M d = r with M = I - J: the general way (Gaussian elimination with partial pivoting) */
static void solve_general(float M[5][5], const float r[5], float d[5])
{
    float A[5][6];
    for (int i = 0; i < 5; i++) { for (int j = 0; j < 5; j++) A[i][j] = M[i][j]; A[i][5] = r[i]; }
    for (int c = 0; c < 5; c++) {
        int p = c; float m = fabsf(A[c][c]);
        for (int q = c + 1; q < 5; q++) if (fabsf(A[q][c]) > m) { m = fabsf(A[q][c]); p = q; }
        if (p != c) for (int j = 0; j <= 5; j++) { float t = A[c][j]; A[c][j] = A[p][j]; A[p][j] = t; }
        for (int q = c + 1; q < 5; q++) { float fct = A[q][c] / A[c][c]; for (int j = c; j <= 5; j++) A[q][j] -= fct * A[c][j]; }
    }
    for (int i = 4; i >= 0; i--) { float s = A[i][5]; for (int j = i + 1; j < 5; j++) s -= A[i][j] * d[j]; d[i] = s / A[i][i]; }
}

/* The structured way: M is tridiagonal in y1..y4, z hangs off y4, and only row 0 has the
 * feedback terms (columns 3 and 4). So M = B + e0 w^T with B easy to solve (Thomas + one
 * substitution), and Sherman-Morrison adds the feedback back: about 40 operations. */
static void solve_fast(const float b[4], const float a[4], const float c[4], float m43, float inv_m44,
                       float w3, float w4, const float r[5], float d[5])
{
    float cp[4], id[4];
    id[0] = 1.f / b[0]; cp[0] = c[0] * id[0];
    for (int i = 1; i < 4; i++) { id[i] = 1.f / (b[i] - a[i] * cp[i - 1]); cp[i] = c[i] * id[i]; }
    float y[5], u[5], ry[4], ru[4];
    ry[0] = r[0] * id[0]; ru[0] = id[0];
    for (int i = 1; i < 4; i++) { ry[i] = (r[i] - a[i] * ry[i - 1]) * id[i]; ru[i] = -a[i] * ru[i - 1] * id[i]; }
    y[3] = ry[3]; u[3] = ru[3];
    for (int i = 2; i >= 0; i--) { y[i] = ry[i] - cp[i] * y[i + 1]; u[i] = ru[i] - cp[i] * u[i + 1]; }
    y[4] = (r[4] - m43 * y[3]) * inv_m44; u[4] = -m43 * u[3] * inv_m44;
    float wy = w3 * y[3] + w4 * y[4], wu = w3 * u[3] + w4 * u[4];
    float s = wy / (1.f + wu);
    for (int i = 0; i < 5; i++) d[i] = y[i] - u[i] * s;
}

static inline float diode_step(v303_t *v, float x, float g)
{
    float prev[5], f[5], G[5], d[5];
    dterm_t dt;
    for (int j = 0; j < 5; j++) { prev[j] = v->s[j]; v->s[j] = prev[j] + 2.f * v->fp[j]; }   /* predictor */
    float a1 = V303_A1, k = v->k_fb, gh = v->gh;
    for (int it = 0; it < v->q.newton_max; it++) {
        fhat(v, v->s, x, g, f, &dt);
        for (int j = 0; j < 5; j++) G[j] = v->s[j] - prev[j] - v->fp[j] - f[j];
        float M00 = 1.f + g * a1 * (dt.d0 + dt.d1), M01 = -g * a1 * dt.d1;
        float M03 = g * a1 * k * dt.d0, M04 = -g * a1 * k * dt.d0;
        float M10 = -g * dt.d1, M11 = 1.f + g * (dt.d1 + dt.d2), M12 = -g * dt.d2;
        float M21 = -g * dt.d2, M22 = 1.f + g * (dt.d2 + dt.d3), M23 = -g * dt.d3;
        float M32 = -g * dt.d3, M33 = 1.f + g * (dt.d3 + dt.d4);
        float M43 = -gh, M44 = 1.f + gh;
        if (v->q.fast_solve) {
            const float bb[4] = { M00, M11, M22, M33 }, aa[4] = { 0.f, M10, M21, M32 }, cc[4] = { M01, M12, M23, 0.f };
            solve_fast(bb, aa, cc, M43, v->inv_m44, M03, M04, G, d);
        } else {
            float M[5][5] = { { M00, M01, 0.f, M03, M04 }, { M10, M11, M12, 0.f, 0.f }, { 0.f, M21, M22, M23, 0.f },
                              { 0.f, 0.f, M32, M33, 0.f }, { 0.f, 0.f, 0.f, M43, M44 } };
            solve_general(M, G, d);
        }
        float err = 0.f;
        for (int j = 0; j < 5; j++) { v->s[j] -= d[j]; err += fabsf(d[j]); }
        v->newton_rounds++;
        if (v->q.lin_fp && it == v->q.newton_max - 1) {   /* last round: no fresh evaluation */
            float Md0 = M00 * d[0] + M01 * d[1] + M03 * d[3] + M04 * d[4];
            float Md1 = M10 * d[0] + M11 * d[1] + M12 * d[2];
            float Md2 = M21 * d[1] + M22 * d[2] + M23 * d[3];
            float Md3 = M32 * d[2] + M33 * d[3];
            float Md4 = M43 * d[3] + M44 * d[4];
            v->fp[0] = f[0] - d[0] + Md0; v->fp[1] = f[1] - d[1] + Md1; v->fp[2] = f[2] - d[2] + Md2;
            v->fp[3] = f[3] - d[3] + Md3; v->fp[4] = f[4] - d[4] + Md4;
            return v->s[3];
        }
        if (err < 1e-6f) break;
    }
    fhat(v, v->s, x, g, v->fp, 0);
    return v->s[3];
}

/* The FM-1's ladder (and the browser's 2x): one Newton round, the end-of-step f(s) from its linearisation, the
 * structured solve, the rational tanh. The same operations in the same order as diode_step and solve_fast with
 * those settings, so the same samples to the bit, with the state in locals: diode_step keeps it in v->s and v->fp
 * and walks arrays, which the compiler leaves in memory (on the FM-1 the ladder took 32 % of the audio slot, half
 * the voice, 5 Dec 2026). */
static inline float stage_fast(float x, float a, float *d)
{
    float h = tanh_fast(x), q = 1.f - h * h;
    if (a == 0.f) { *d = q; return h; }
    *d = q * (1.f - 2.f * a * h);
    return h + a * q;
}
static inline float diode_step_lean(v303_t *v, float x, float g)
{
    const float a1 = V303_A1, k = v->k_fb, gh = v->gh, inv_m44 = v->inv_m44;
    const float p0 = v->s[0], p1 = v->s[1], p2 = v->s[2], p3 = v->s[3], p4 = v->s[4];
    const float q0 = v->fp[0], q1 = v->fp[1], q2 = v->fp[2], q3 = v->fp[3], q4 = v->fp[4];
    float s0 = p0 + 2.f * q0, s1 = p1 + 2.f * q1, s2 = p2 + 2.f * q2, s3 = p3 + 2.f * q3, s4 = p4 + 2.f * q4;
    /* f(s) and the stages' slopes (fhat) */
    float d0, d1, d2, d3, d4 = 0.f;
    float u = x - k * (s3 - s4);
    float t0 = stage_fast(u - s0, v->asym[0], &d0), t1 = stage_fast(s0 - s1, v->asym[1], &d1);
    float t2 = stage_fast(s1 - s2, v->asym[2], &d2), t3 = stage_fast(s2 - s3, v->asym[3], &d3);
    float t4 = (v->p.meas & V303_M_TOP) ? stage_fast(s3, 0.f, &d4) : 0.f;
    float f0 = g * a1 * (t0 - t1), f1 = g * (t1 - t2), f2 = g * (t2 - t3), f3 = g * (t3 - t4), f4 = gh * (s3 - s4);
    float G0 = s0 - p0 - q0 - f0, G1 = s1 - p1 - q1 - f1, G2 = s2 - p2 - q2 - f2, G3 = s3 - p3 - q3 - f3;
    float G4 = s4 - p4 - q4 - f4;
    /* M = I - J */
    float M00 = 1.f + g * a1 * (d0 + d1), M01 = -g * a1 * d1;
    float M03 = g * a1 * k * d0, M04 = -g * a1 * k * d0;
    float M10 = -g * d1, M11 = 1.f + g * (d1 + d2), M12 = -g * d2;
    float M21 = -g * d2, M22 = 1.f + g * (d2 + d3), M23 = -g * d3;
    float M32 = -g * d3, M33 = 1.f + g * (d3 + d4);
    float M43 = -gh, M44 = 1.f + gh;
    /* M e = G (solve_fast: Thomas on y0..y3, y4 by substitution, Sherman-Morrison for row 0's feedback) */
    float id0 = 1.f / M00, cp0 = M01 * id0;
    float id1 = 1.f / (M11 - M10 * cp0), cp1 = M12 * id1;
    float id2 = 1.f / (M22 - M21 * cp1), cp2 = M23 * id2;
    float id3 = 1.f / (M33 - M32 * cp2);
    float ry0 = G0 * id0, ru0 = id0;
    float ry1 = (G1 - M10 * ry0) * id1, ru1 = -M10 * ru0 * id1;
    float ry2 = (G2 - M21 * ry1) * id2, ru2 = -M21 * ru1 * id2;
    float ry3 = (G3 - M32 * ry2) * id3, ru3 = -M32 * ru2 * id3;
    float y3 = ry3, u3 = ru3;
    float y2 = ry2 - cp2 * y3, u2 = ru2 - cp2 * u3;
    float y1 = ry1 - cp1 * y2, u1 = ru1 - cp1 * u2;
    float y0 = ry0 - cp0 * y1, u0 = ru0 - cp0 * u1;
    float y4 = (G4 - M43 * y3) * inv_m44, u4 = -M43 * u3 * inv_m44;
    float wy = M03 * y3 + M04 * y4, wu = M03 * u3 + M04 * u4;
    float sm = wy / (1.f + wu);
    float e0 = y0 - u0 * sm, e1 = y1 - u1 * sm, e2 = y2 - u2 * sm, e3 = y3 - u3 * sm, e4 = y4 - u4 * sm;
    v->s[0] = s0 - e0; v->s[1] = s1 - e1; v->s[2] = s2 - e2; v->s[3] = s3 - e3; v->s[4] = s4 - e4;
    v->newton_rounds++;
    /* the end-of-step f(s) from the linearisation: f - e + M e */
    v->fp[0] = f0 - e0 + (M00 * e0 + M01 * e1 + M03 * e3 + M04 * e4);
    v->fp[1] = f1 - e1 + (M10 * e0 + M11 * e1 + M12 * e2);
    v->fp[2] = f2 - e2 + (M21 * e1 + M22 * e2 + M23 * e3);
    v->fp[3] = f3 - e3 + (M32 * e2 + M33 * e3);
    v->fp[4] = f4 - e4 + (M43 * e3 + M44 * e4);
    return v->s[3];
}

/* ---------------------------------------------------------------- render --- */
#ifdef V303_PROF
volatile int v303_prof_on;
volatile uint32_t v303_prof_t[V303_NPROF], v303_prof_n[V303_NPROF];
void v303_prof_calibrate(void)
{
    uint32_t pt = v303_prof_clock(), lt = 0, ln = 0;
    for (int k = 0; k < 16; k++) { uint32_t t_ = v303_prof_clock(); lt += t_ - pt; ln++; pt = t_; }
    v303_prof_t[V303_PR_CAL] += lt; v303_prof_n[V303_PR_CAL] += ln;
}
#define LAP(slot) do { if (prof) { uint32_t t_ = v303_prof_clock(); lt[slot] += t_ - pt; ln[slot]++; pt = t_; } } while (0)
#else
#define LAP(slot) ((void)0)
#endif

#if ACID1_SECRET
/* the secret supersaw (the browser only): the 303's curved saw in the middle, with plain band-limited saws detuned
 * around it, free-running, as the 1990s' supersaws did; the sum at the 303's saw's RMS less 2.1 dB, where it comes
 * out of the filter as loud as the saw over the demo (web/test.mjs). 3 saws: +-0.95 % (16 cents); 7: Szabo's JP-8000 spread at a quarter of its range (+-2.75 % at the edges) */
static float supersaw(v303_t *v, int n, float dtp, float centre)
{
    static const float D3[2] = { -0.0095f, 0.0095f };
    static const float D7[6] = { -0.0049f, 0.0050f, -0.0157f, 0.0155f, -0.0275f, 0.0269f };
    const float *d = n >= 7 ? D7 : D3;
    const int m = n >= 7 ? 6 : 2;
    const float w = n >= 7 ? 0.65f : 0.8f, norm = n >= 7 ? 0.4180f : 0.5190f;   /* 1 / sqrt(1 + m w^2), 2.1 dB down */
    float sum = centre;
    for (int i = 0; i < m; i++) {
        float dt = dtp * (1.f + d[i]), ph = v->ss_ph[i] + dt;
        if (ph >= 1.f) ph -= 1.f;
        v->ss_ph[i] = ph;
        float sw = 2.f * ph - 1.f;
        if (ph < dt) { float x = ph / dt; sw -= 2.f * x - x * x - 1.f; }
        else if (ph > 1.f - dt) { float x = (ph - 1.f) / dt; sw -= x * x + 2.f * x + 1.f; }
        sum += w * sw;
    }
    return sum * norm;
}
#endif

/* the render, built twice from this body: with the profile's readings (prof 1) and without (prof 0, exactly the
 * plain loop: a reading that might happen would keep the compiler from holding the state in registers) */
static inline __attribute__((always_inline)) void render_body(v303_t *v, float *out, int n, float sweep_oct, const int prof)
{
#ifdef V303_PROF
    uint32_t pt = prof ? v303_prof_clock() : 0u, lt[V303_NPROF] = { 0 }, ln[V303_NPROF] = { 0 };
#else
    (void)prof;
#endif
    const v303_params_t *p = &v->p;
    const float fso = v->fso;
    const int os = v->q.os;
    const float slide_c = v->slide_c, sw_ch = v->sw_ch, sw_dc = v->sw_dc, att = v->att, rel = v->rel;
    const float a_osc = v->a_osc, top = v->top, top2 = v->top2, kn = 3.f, sw_rate = v->sw_rate, sw_amt = v->sw_amt;
    const int ring = (p->meas & (V303_M_TOP | V303_M_RING)) == (V303_M_TOP | V303_M_RING);
    const int lean = v->q.newton_max == 1 && v->q.lin_fp && v->q.fast_solve && v->q.fast_tanh;   /* the FM-1's */
    const float inv_os = 1.f / (float)os;            /* exact: os is 1, 2 or 4 (v303_init) */
    for (int i = 0; i < n; i++) {
        /* pitch: only slid notes glide */
        v->note = v->gliding ? slide_c * v->note + (1.f - slide_c) * v->target : v->target;
        /* envelopes (cheap: every sample) */
        v->e *= (v->cur_acc > 0.f) ? v->ad : v->nd;
        v->ae *= v->ad;
        if (p->meas & V303_M_ENVRC) {                     /* the capacitors round the envelopes' start */
            v->e1 = v->rc1 * v->e1 + (1.f - v->rc1) * v->e;
            v->ae1 = v->rc2 * v->ae1 + (1.f - v->rc2) * v->ae;
        } else { v->e1 = v->e; v->ae1 = v->ae; }
        if (p->meas & V303_M_ACCSW) {                      /* the circuit: sw is VR4b's wiper, in volts */
            float vs = p->accent * 9.8f * v->ae - 0.6f;        /* VR7's wiper less D24's drop */
            float gx = v->acc_gx, gb = v->acc_gb;
            float w = (gx * vs + gb * v->acv) * v->acc_isum;
            /* C13: acv += k gb (w - acv), with w - acv worked out first. Written as is, w and acv agree to 3
             * digits with D24 off, and the difference kept only the rounding of w: at full resonance a change of
             * w's last bit moved the ringing by -82 dB (the null test, 5 Dec 2026). Now no division a sample. */
            if (vs <= w) {                                     /* D24 off: C13 drains through R72 */
                w = v->acv * v->acc_drain;
                v->acv -= v->acv * v->acc_rate;
            } else
                v->acv += v->acc_k * gb * (gx * (vs - v->acv) - v->acc_gm * v->acv) * v->acc_isum;
            v->sw = w;
        } else
            v->sw = v->sw * sw_dc + sw_ch * (v->ae1 - v->sw) * sw_rate;
        float tgt = (float)v->gate * (1.f + 1.8f * p->accent * v->cur_acc * (0.5f + 0.5f * v->ae1));
        if (p->meas & V303_M_AMPDEC) { v->ampd *= v->ampd_c; tgt *= v->ampd; }
        float co = tgt > v->vca ? att : rel;
        v->vca = v->vca * co + (1.f - co) * tgt;
        LAP(V303_PR_ENV);
        /* the expensive part (pitch to Hz, the cutoff law, the ceiling, tan) at the control rate,
         * ramped linearly in between; a note start computes it at once */
        if (v->ctl_left <= 0 || v->snap) {
            int L = v->q.ctrl;
            /* look L samples ahead along the envelopes' decays, so the ramp ends where they will be */
            float e_n = v->e1, ae_n = v->ae1, sw_n = v->sw, note_n = v->note;
            if (L > 1) {                                  /* (the powers from v303_set_params) */
                e_n *= (v->cur_acc > 0.f) ? v->ad_L : v->nd_L; ae_n *= v->ad_L;
                if (v->gliding) note_n = v->target + (v->note - v->target) * v->slide_L;
            }
            float env_oct = (p->meas & V303_M_ENVMAP) ? v->em_scaler * (e_n - v->em_offset) : p->envmod * 4.f * e_n;
            float octs = 5.906890596f + p->cutoff * 6.f + sweep_oct + env_oct
                         + v->acc_dir * ae_n + sw_amt * sw_n;                    /* log2(60) = 5.9069 */
            octs = top - softplus(kn * (top - octs)) / kn;
            if (v->acc_ov > 0.f) { octs += v->acc_ov * ae_n; octs = top2 - softplus(kn * (top2 - octs)) / kn; }
            float cut = exp2f(octs); if (cut < 30.f) cut = 30.f; if (cut > 16000.f) cut = 16000.f;
#if ACID1_SECRET
            v->cut_hz = cut;
#endif
            float wc = cut / v->r_eff; if (wc > 0.2f * fso) wc = 0.2f * fso;
            float g_end = tanf(3.14159265358979f * wc / fso);
            float f_end = 440.f * exp2f((note_n + p->tune - 69.f) / 12.f);
            float kf_end = ring ? ring_kf(cut) : v->k_kf;
            if (v->snap || v->g_cur == 0.f || L == 1) {     /* jump: a note start, the first block, or no ramp */
                float f_now = 440.f * exp2f((v->note + p->tune - 69.f) / 12.f);
                v->f_cur = f_now; v->f_step = L > 1 ? (f_end - f_now) / (float)(L - 1) : 0.f;
                if (L == 1 || v->g_cur == 0.f) { v->g_cur = g_end; v->g_step = 0.f; v->k_kf = kf_end; v->k_kstep = 0.f; }
                else {                                          /* the envelope jumped: start from its new value */
                    float env0 = (p->meas & V303_M_ENVMAP) ? v->em_scaler * (v->e1 - v->em_offset) : p->envmod * 4.f * v->e1;
                    float o0 = 5.906890596f + p->cutoff * 6.f + sweep_oct + env0
                               + v->acc_dir * v->ae1 + sw_amt * v->sw;
                    o0 = top - softplus(kn * (top - o0)) / kn;
                    if (v->acc_ov > 0.f) { o0 += v->acc_ov * v->ae1; o0 = top2 - softplus(kn * (top2 - o0)) / kn; }
                    float c0 = exp2f(o0); if (c0 < 30.f) c0 = 30.f; if (c0 > 16000.f) c0 = 16000.f;
                    float w0 = c0 / v->r_eff; if (w0 > 0.2f * fso) w0 = 0.2f * fso;
                    v->g_cur = tanf(3.14159265358979f * w0 / fso);
                    v->g_step = (g_end - v->g_cur) / (float)(L - 1);
                    if (ring) { v->k_kf = ring_kf(c0); v->k_kstep = (kf_end - v->k_kf) / (float)(L - 1); }
                }
            } else {
                v->g_step = (g_end - v->g_cur) / (float)L;
                v->f_step = (f_end - v->f_cur) / (float)L;
                v->k_kstep = (kf_end - v->k_kf) / (float)L;
            }
            v->ctl_left = L; v->snap = 0;
        } else {
            v->g_cur += v->g_step; v->f_cur += v->f_step; v->k_kf += v->k_kstep;
        }
        if (ring) v->k_fb = v->k_base * v->k_kf;
        v->ctl_left--;
        float g = v->g_cur, freq = v->f_cur;
        if (v->g_prev == 0.f) v->g_prev = g;
        float y_dec = 0.f;
        const float dtp = freq / fso;                     /* the phase's step: the pitch holds over the sample */
        LAP(V303_PR_CTL);
        for (int j = 0; j < os; j++) {
            float fr = (float)j * inv_os;
            float gi = v->g_prev + fr * (g - v->g_prev);
            float acc_i = v->acc_prev + fr * (v->ae1 - v->acc_prev);
            /* oscillator */
            v->phase += dtp; if (v->phase >= 1.f) v->phase -= 1.f;
            float ph = v->phase;
            float saw = 2.f * curved(ph) - 1.f;
            if (ph < dtp) { float x = ph / dtp; saw -= 2.f * x - x * x - 1.f; }
            else if (ph > 1.f - dtp) { float x = (ph - 1.f) / dtp; saw -= x * x + 2.f * x + 1.f; }
            saw -= curve_mean;
            float o;
#if ACID1_SECRET
            if (p->super > 1) o = supersaw(v, p->super, dtp, saw); else
#endif
            if (!p->square) o = saw;
            else if (p->meas & V303_M_SQUARE) {
                /* Open303's measured 303 square (fillWithSquare303): -tanh(F (2p - 1) + O), F = 36.9 dB,
                 * O = 4.37: a hard edge mid-cycle a little before half way (about 47/53), the jump at the
                 * reset band-limited like the saw's, minus its mean, at half the saw's level */
                float sq = -tanhf(69.98419960f * (2.f * ph - 1.f) + 4.37f);
                if (ph < dtp) { float x = ph / dtp; sq += v->sq_h2 * (2.f * x - x * x - 1.f); }
                else if (ph > 1.f - dtp) { float x = (ph - 1.f) / dtp; sq += v->sq_h2 * (x * x + 2.f * x + 1.f); }
                o = 0.5f * (sq - v->sq_dc);
            } else o = th(v, 6.f * (saw - 0.06f)) + 0.15f * saw;     /* the earlier, softer square */
            float hp = a_osc * (v->osc_y1 + o - v->osc_x1); v->osc_x1 = o; v->osc_y1 = hp;
            float x = 0.5f * p->drive * hp * v->osc_norm * (1.f + v->acc_gr * acc_i);
            if (v->noise > 0.f) {                         /* white noise (uniform, RMS v->noise) into the filter */
                v->rng ^= v->rng << 13; v->rng ^= v->rng >> 17; v->rng ^= v->rng << 5;
                x += v->noise * 3.4641016f * ((float)(v->rng >> 8) * (1.f / 16777216.f) - 0.5f);
            }
            LAP(V303_PR_OSC);
            /* the diode ladder and the output stage, at the oversampled rate */
            float y4 = ((lean ? diode_step_lean(v, x, gi) : diode_step(v, x, gi)) + v->thump * gi) * v->makeup *
                       v->res_gain * v->top_drive;
            LAP(V303_PR_LADDER);
#if ACID1_SECRET
            { float fbv = v->k_fb * (v->s[3] - v->s[4]); v->mt_fb += fbv * fbv; v->mt_in += x * x; v->mt_y += y4 * y4; }
#endif
            float gg = 1.f + v->acc_gr * acc_i;
            float z = 1.8f * y4 * gg, cg = 1.f + 0.5f * v->acc_gr * acc_i, sig;
            if (v->q.fast_tanh) {                         /* tanh's fraction and the grit's: one division */
                float den, num = tanh_fast_nd(z, &den);
                sig = num / (den * cg) * v->out_gain;
            } else
                sig = tanhf(z) / cg * v->out_gain;
            if (os == 1) y_dec = sig;
            else {
                v->hist[v->hpos] = sig; v->hist[v->hpos + v->firlen] = sig;
                if (++v->hpos == v->firlen) v->hpos = 0;  /* (not %: an integer division a step) */
            }
            LAP(V303_PR_SAT);
        }
        if (os > 1) {                                     /* one output sample: the FIR over the history */
            /* symmetric (linear phase): the pairs first, half the multiplications; two sums, so a pipelined
             * FPU need not wait on each addition */
            const float *h = &v->hist[v->hpos], *c = v->fir;
            const int L = v->firlen;
            float acc0 = 0.f, acc1 = 0.f;
            for (int t = 0; t < L / 2; t += 2) {
                acc0 += c[t] * (h[t] + h[L - 1 - t]);
                acc1 += c[t + 1] * (h[t + 1] + h[L - 2 - t]);
            }
            y_dec = acc0 + acc1;
        }
        LAP(V303_PR_FIR);
        v->g_prev = g; v->acc_prev = v->ae1;
        float yo = y_dec * v->vca;
        if (p->meas & V303_M_OUT) {                       /* the output stage: high-pass, all-pass, notch */
            float h = v->o_hp_b0 * (yo - v->o_hx1) + v->o_hp_a * v->o_hy1; v->o_hx1 = yo; v->o_hy1 = h;
            float a = v->o_ap_c * h + v->o_ax1 - v->o_ap_c * v->o_ay1; v->o_ax1 = h; v->o_ay1 = a;
            float nt = v->nt_b0 * a + v->nt_b1 * v->nt_x1 + v->nt_b0 * v->nt_x2 + v->nt_a1 * v->nt_y1 + v->nt_a2 * v->nt_y2;
            v->nt_x2 = v->nt_x1; v->nt_x1 = a; v->nt_y2 = v->nt_y1; v->nt_y1 = nt;
            yo = nt;
        }
        out[i] = yo;
        LAP(V303_PR_OUT);
    }
#ifdef V303_PROF
    if (prof) for (int s = 0; s < V303_NPROF; s++) { v303_prof_t[s] += lt[s]; v303_prof_n[s] += ln[s]; }
#endif
#if ACID1_SECRET
    {   /* the acid face's meters: the feedback against the filter's input (how hard the resonance rings) and the
         * ladder's output level, each up in 20 ms and down in 300 */
        float r = v->mt_in > 1e-12f ? sqrtf(v->mt_fb / v->mt_in) : 0.f, l = sqrtf(v->mt_y / (float)(n * os));
        float fl = sqrtf(v->mt_fb / (float)(n * os));
        float dt = (float)n * (float)os / fso, up = dt / 0.02f, dn = dt / 0.3f;
        up = up > 1.f ? 1.f : up; dn = dn > 1.f ? 1.f : dn;
        v->ring += (r > v->ring ? up : dn) * (r - v->ring);
        v->lvl += (l > v->lvl ? up : dn) * (l - v->lvl);
        v->fbl += (fl > v->fbl ? up : dn) * (fl - v->fbl);
        v->mt_fb = v->mt_in = v->mt_y = 0.f;
    }
#endif
        /* a decaying state below -300 dB is silence: 0, before it turns denormal. Left alone, the envelopes, the VCA
     * and the output stage sink to denormals after a few seconds of silence, and every sample's maths with them
     * runs slow (on a computer the next notes took 1.8 times as long for seconds; the FM-1 counted late blocks
     * on the first notes of free play after a silence, 5 Dec 2026). Once a block: about 20 compares. */
    #define DZ(x) do { if ((x) < 1e-15f && (x) > -1e-15f) (x) = 0.f; } while (0)
    DZ(v->e); DZ(v->e1); DZ(v->ae); DZ(v->ae1); DZ(v->sw); DZ(v->vca); DZ(v->acv); DZ(v->acc_prev);
    DZ(v->o_hx1); DZ(v->o_hy1); DZ(v->o_ax1); DZ(v->o_ay1); DZ(v->nt_x1); DZ(v->nt_x2); DZ(v->nt_y1); DZ(v->nt_y2);
    DZ(v->osc_x1); DZ(v->osc_y1);
    for (int j = 0; j < 5; j++) DZ(v->s[j]);
    #undef DZ
}

void v303_render(v303_t *v, float *out, int n, float sweep_oct)
{
#ifdef V303_PROF
    if (v303_prof_on) { render_body(v, out, n, sweep_oct, 1); return; }
#endif
    render_body(v, out, n, sweep_oct, 0);
}
