/* SPDX-License-Identifier: GPL-3.0-only */
/* v303: a TB-303 style voice built around a diode-ladder circuit model.
 *
 * One monophonic voice in single-precision float (the FM-1's FPU is float-only), rendered at the
 * host rate (44.1 kHz) with the oscillator, filter and output stage running OS times faster inside.
 * The quality settings are switches so the same code can be heavy on a computer and light on the
 * FM-1: oversampling, Newton rounds per sample, a fast tanh, and a structured (fast) linear solve.
 *
 * Copyright (C) 2026. Intended to be released under GPL-3.0-only with the FM-1 port.
 */
#ifndef V303_H
#define V303_H
#include <stdint.h>

#define V303_MAXOS 4
#define V303_FIRLEN 64            /* decimator taps at the highest oversampling */

typedef struct {
    /* knobs, 0..1 unless noted */
    float cutoff, resonance, envmod, decay, accent;
    float drive;                  /* 1 = clean */
    float peak_max;               /* Hz: soft ceiling for the resonance peak (the glass fix) */
    float acc_over;               /* octaves an accent may jump past peak_max (the bark) */
    float acc_grit;               /* extra drive on accented notes */
    float res_link;               /* resonance knob -> accent sweep (the dual pot) */
    float tune;                   /* semitones, the TUNING knob (-12..+12) */
    int   square;                 /* 0 saw, 1 square */
    unsigned meas;                /* the measured 303 behaviours (after Open303), a bit each: */
#define V303_M_AMPDEC  1u         /*   the amp envelope decays while a note is held (1.23 s) */
#define V303_M_ENVRC   2u         /*   the filter envelope's rounded start (3 ms, accent path 15 ms) */
#define V303_M_ENVMAP  4u         /*   ENV MOD also lowers the sweep's base (the measured mapping) */
#define V303_M_FBHP    8u         /*   the resonance-loop high-pass at 150 Hz (was an estimate, 120 Hz) */
#define V303_M_OUT    16u         /*   the input high-pass at 44.5 Hz and the output stage's filters */
#define V303_M_SQUARE 32u         /*   the square as measured (Open303: hard, 47/53, half level) */
#define V303_M_DECAY  64u         /*   DECAY's range as on an Acidlab Bassline: 0.105-0.92 s (was 0.05-0.5 s) */
#define V303_M_RESLVL 128u        /*   resonance keeps the level, as on the Bassline (was up to 10 dB down) */
#define V303_M_ALL    255u
} v303_params_t;

typedef struct {
    int os;                       /* 1, 2 or 4 */
    int newton_max;               /* Newton rounds per sample (a cap; 1 = one round) */
    int fast_tanh;                /* 1 = rational approximation, 0 = tanhf */
    int fast_solve;               /* 1 = structured solve, 0 = general Gaussian elimination */
    int ctrl;                     /* control rate: pitch and cutoff computed every ctrl samples (1 = every sample) */
    int lin_fp;                   /* 1 = the end-of-step f(s) from the Newton linearisation instead of a fresh evaluation */
} v303_quality_t;

typedef struct {
    v303_params_t p;
    v303_quality_t q;
    float sr, fso;                /* host rate, oversampled rate */
    /* derived from the knobs */
    float k_fb, r_eff, gh, nd, ad, osc_norm, makeup, res_gain;
    float slide_c, sw_ch, sw_dc, att, rel, a_osc, top, top2, sw_rate, sw_amt, inv_m44;
    float rc1, rc2, ampd_c, em_scaler, em_offset;          /* measured-behaviour coefficients */
    float sq_dc, sq_h2;                                     /* the measured square's mean and edge */
    float e1, ae1, ampd;                                    /* smoothed envelopes, amp decay */
    float o_hp_a, o_hp_b0, o_ap_c, nt_b1, nt_a1, nt_a2, nt_b0;   /* output stage */
    float o_hx1, o_hy1, o_ax1, o_ay1, nt_x1, nt_x2, nt_y1, nt_y2;
    /* sequencer-facing state */
    float note, target;           /* semitones (MIDI) */
    int   gliding;                /* this note was slid into */
    int   gate;
    float cur_acc;                /* accent of the current step, 0..1 */
    /* envelopes */
    float e, ae, sw, vca;
    /* oscillator */
    float phase, osc_x1, osc_y1;
    /* filter: y1..y4, z (feedback high-pass state), and the previous step's (T/2)f */
    float s[5], fp[5];
    float g_prev, acc_prev;       /* for interpolation across the oversampled samples */
    float g_cur, g_step, f_cur, f_step; int ctl_left, snap;   /* control-rate ramps */
    /* decimator */
    float fir[V303_FIRLEN];
    int   firlen;
    float hist[2 * V303_FIRLEN];
    int   hpos;
    long  newton_rounds;          /* diagnostics */
    /* analog imperfections, all 0 by default (the approved sound): under test, not yet on any page */
    float asym[4];                /* each ladder stage's pair unequal: tanh(v) + a (1 - tanh(v)^2), even harmonics */
    float thump;                  /* control feedthrough: the cutoff's control leaks into the output (a soft thump) */
    float noise;                  /* noise at the filter's input (RMS), gated by the VCA like the oscillator */
    uint32_t rng;
} v303_t;

/* the sound approved by ear (30 Nov 2026), the knobs as last heard, with every measured behaviour on (DECAY's
 * default moved to keep that sound under the Bassline's range) */
void v303_default_params(v303_params_t *p);
/* a DECAY saved before the Bassline calibration (2 Dec 2026), moved to where it sounds the same now:
 * the old law gave 0.05 + 0.45 d seconds, the new 0.105 + 0.815 d (the old below 0.105 s lands on 0) */
static inline float v303_decay_from_old(float d)
{
    float n = (0.05f + 0.45f * d - 0.105f) / 0.815f;
    return n < 0.f ? 0.f : n > 1.f ? 1.f : n;
}
void v303_init(v303_t *v, float sr, const v303_quality_t *q);
void v303_set_params(v303_t *v, const v303_params_t *p);
/* a note starts; slide = 1 when the step before had SLIDE (no retrigger, the pitch glides) */
void v303_note_on(v303_t *v, int midi_note, float accent, int slide);
void v303_gate_off(v303_t *v);
void v303_set_step_accent(v303_t *v, float accent);   /* a rest step: accent back to 0 */
/* render n samples; sweep_oct is an extra cutoff offset in octaves (an LFO, a knob move, automation) */
void v303_render(v303_t *v, float *out, int n, float sweep_oct);

#endif
