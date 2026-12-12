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

/* ACID1_FACE: the acid face driven by the voice (its meters here, its scope in acid1_t, its drawing in screen.c);
 * on in every build unless set to 0 */
#ifndef ACID1_FACE
#define ACID1_FACE 1
#endif
#include <stdint.h>
#include <math.h>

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
    int   osc_reset;              /* 1: every new note starts the wave from its edge (a digital-style option);
                                     0: it runs on freely, as the 303's oscillator does (default) */
    unsigned meas;                /* the measured 303 behaviours (after Open303), a bit each: */
#define V303_M_AMPDEC  1u         /*   the amp envelope decays while a note is held (1.23 s, or 1.5 s with M_VEG) */
#define V303_M_ENVRC   2u         /*   the filter envelope's rounded start (3 ms, accent path 15 ms) */
#define V303_M_ENVMAP  4u         /*   ENV MOD also lowers the sweep's base (the measured mapping) */
#define V303_M_FBHP    8u         /*   the resonance-loop high-pass at 150 Hz (was an estimate, 120 Hz) */
#define V303_M_OUT    16u         /*   the input high-pass at 44.5 Hz and the output stage's filters */
#define V303_M_SQUARE 32u         /*   the square as measured (Open303: hard, 47/53, half level) */
#define V303_M_DECAY  64u         /*   DECAY as the 303's circuit: 68 ms-1.07 s on a 1 Mohm A-taper pot (was 0.05-0.5 s) */
#define V303_M_RESLVL 128u        /*   resonance keeps the level, as on the Bassline (was up to 10 dB down) */
#define V303_M_VEG    256u        /*   the amp envelope's 1.5 s, the circuit's R123 x C42 (Open303: 1.23 s) */
#define V303_M_ACCDEC 512u        /*   accents decay as DECAY fully left, 68 ms (R138 x C62), not 50 ms */
#define V303_M_ACCSW 1024u        /*   the accent sweep as the circuit: C13 1 uF behind D24, R46 47k and the
                                       resonance pot's second gang, its wiper into the cutoff through R72 100k */
#define V303_M_TOP   2048u        /*   the filter as the 303's circuit: the top pair (Q22) drains the last stage, the
                                       loop's coupling capacitors (13 and 16 Hz) in place of a 150 Hz high-pass */
#define V303_M_RING  4096u        /*   full resonance as a real TB-303 rings (with M_TOP): the loop falls short of singing
                                       on its own by less the higher it rings, so above ~700 Hz the ringing dies in 4-5 ms
                                       at any cutoff (before: a fixed 0.55 of where it would sing, fitted on a Bassline) */
#define V303_M_ALL    8191u
/* the default: every measured behaviour. M_RING went in on 3 Dec 2026: a real TB-303's recordings cross zero
 * 6 to 7 times a cycle where ACID-1 did 2 to 3 at full resonance. The circuit accent went in the same day,
 * checked against a real TB-303 (a recording from a comparison site): its accented notes' resonant peak tops
 * out about 26 ms after the note (24-30), the circuit accent's at 23-32 ms at high resonance, the earlier one
 * tuned by ear's at 16-20 ms. */
#define V303_M_DEFAULT V303_M_ALL
    int   super;                  /* the browser's secret wave (ACID1_SECRET builds only): this many saws, detuned
                                     around the 303's own; 0 the 303's wave. The FM-1 build leaves it 0. Last, so
                                     the fields the voice's hot code reads keep their places */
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
    float k_fb, k_base, r_eff, gh, nd, ad, osc_norm, makeup, res_gain, out_gain, top_drive;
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
    float acv, acc_gx, acc_gb, acc_gm, acc_k, acc_dir, acc_ov, acc_gr;      /* the circuit accent sweep: C13's volts, conductances */
    float acc_isum, acc_drain, acc_rate;   /* 1 / (gx + gb + gm), gb / (gb + gm), C13's drain a sample with D24 off */
    float nd_L, ad_L, slide_L;    /* nd, ad and slide_c to the power ctrl - 1: the control rate's look-ahead */
    uint32_t c_meas; int c_ok;    /* the set-up's constants (the rates, the output stage) are for these flags */
    /* oscillator */
    float phase, osc_x1, osc_y1;
    /* filter: y1..y4, z (feedback high-pass state), and the previous step's (T/2)f */
    float s[5], fp[5];
    float g_prev, acc_prev;       /* for interpolation across the oversampled samples */
    float g_cur, g_step, f_cur, f_step; int ctl_left, snap;   /* control-rate ramps */
    float k_kf, k_kstep;          /* with M_RING: the feedback's fraction of critical, ramped with the cutoff */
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
#if ACID1_SECRET
    float ss_ph[6];               /* the supersaw's other saws, free-running */
#endif
#if ACID1_FACE
    /* the acid face's meters: the resonance feedback's energy over a block, its RMS smoothed (up in 20 ms, down in
     * 300), and the cutoff in Hz at the block's end. Last, so the fields the render loop reads keep their places */
    float mt_fb, fbl, cut_hz;
#endif
} v303_t;

/* the sound approved by ear (30 Nov 2026), the knobs as last heard, with every measured behaviour on (DECAY's
 * default moved to keep that sound under the Bassline's range) */
void v303_default_params(v303_params_t *p);
/* DECAY's filter-envelope time constant in seconds: the TB-303 service notes (Feb 1982), C62 1 uF draining
 * through R138 68k and VR6, a 1 Mohm A-taper pot wired as a variable resistor, the taper taken as 10% of its
 * resistance at half turn (81^d) */
static inline float v303_decay_tau(float d)
{
    return 0.068f + 1.0f * (exp2f(d * 6.3398500f) - 1.f) * (1.f / 80.f);
}
/* the knob that gives a time constant (the inverse, clamped to the knob's range) */
static inline float v303_decay_knob(float tau)
{
    float a = (tau - 0.068f) * 80.f + 1.f;
    float d = a > 1.f ? log2f(a) * (1.f / 6.3398500f) : 0.f;
    return d > 1.f ? 1.f : d;
}
/* a DECAY saved under an earlier law, moved to where it sounds the same: law 0 is the first (0.05 + 0.45 d
 * seconds), law 1 the Bassline calibration of 2 Dec 2026 (0.105 + 0.815 d) */
static inline float v303_decay_from_law(float d, int law)
{
    return v303_decay_knob(law == 1 ? 0.105f + 0.815f * d : 0.05f + 0.45f * d);
}
void v303_init(v303_t *v, float sr, const v303_quality_t *q);
void v303_set_params(v303_t *v, const v303_params_t *p);
/* a note starts; slide = 1 when the step before had SLIDE (no retrigger, the pitch glides) */
void v303_note_on(v303_t *v, int midi_note, float accent, int slide);
void v303_gate_off(v303_t *v);
void v303_set_step_accent(v303_t *v, float accent);   /* a rest step: accent back to 0 */
/* render n samples; sweep_oct is an extra cutoff offset in octaves (an LFO, a knob move, automation) */
void v303_render(v303_t *v, float *out, int n, float sweep_oct);

/* Where the render's time goes (built with -DV303_PROF; the FM-1 shows it while SAVE is held). While
 * v303_prof_on is set, v303_render reads the host's free-running clock at the end of each part and adds the
 * ticks (v303_prof_t) and the number of readings (v303_prof_n) per part; v303_prof_calibrate times 16 empty
 * readings into V303_PR_CAL, what one reading itself costs, so it can be taken off. Off, the loop tests a local
 * flag; built without, nothing. Parts, per output sample: the envelopes and VCA; the control rate (pitch and
 * cutoff every 8 samples, ramped between); per oversampled sample the oscillator (with its high-pass and the
 * input gain), the diode ladder's Newton step, the saturation into the decimator's history; then the decimator's
 * FIR and the output stage. */
enum { V303_PR_ENV, V303_PR_CTL, V303_PR_OSC, V303_PR_LADDER, V303_PR_SAT, V303_PR_FIR, V303_PR_OUT, V303_PR_CAL,
       V303_NPROF };
#ifdef V303_PROF
extern volatile int v303_prof_on;
extern volatile uint32_t v303_prof_t[V303_NPROF], v303_prof_n[V303_NPROF];
uint32_t v303_prof_clock(void);       /* the host's */
void v303_prof_calibrate(void);
#endif

#endif
