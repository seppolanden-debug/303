/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1's channel strip: what a 303 goes through on a desk, in the order it is patched.
 *
 *   pedal    An original ProCo RAT (LM308), modelled from its circuit, component values after ElectroSmash's
 *            analysis: the input coupling (22 nF into 1M, 7.2 Hz); the non-inverting gain stage, solved as a
 *            circuit each sample (DISTORTION pot 100K-A, 47 R + 2.2 uF and 560 R + 4.7 uF to ground, 100 pF
 *            across), with the LM308's own limits: gain-bandwidth 316 kHz (so 30 dB at most at 10 kHz), slew
 *            0.3 V/us, output within 1 V of the 9 V rails; then 4.7 uF and 1k into the 1N914 pair to ground,
 *            solved with the FILTER network (100K-A + 1k5 into 3.3 nF: 475 Hz to 32 kHz) loading it; the JFET
 *            buffer and the VOLUME pot (100K-A). BLEND mixes the 303 back in (the original has no blend).
 *   mixer    One channel of a Boss BX-8 / BX-16 driven hot: the trim amp (0 to +40 dB: the BX's input range is
 *            -50 to -10 dBm) into its rails, then the 2-band EQ, whose amplifier clips too. The BX's op-amps are
 *            M5218s (7 MHz, 3 V/us), far quicker than a bass line needs, so what shapes the sound is the rails.
 *            There was no BX schematic to work from: the rails (+6.5 / -6.0 V swing), the shelf corners
 *            (100 Hz, 10 kHz, +-15 dB, set here as one tilt) and the slight asymmetry are informed guesses.
 *            The fader follows the trim (dB for dB until the loudest accent reaches the rails, half the dB past
 *            that), as you would pull it down by hand: more gain means more drive, and only a little more volume.
 *   limiter  A peak limiter last, its ceiling just above the 303's loudest accent.
 *
 * The pedal and the mixer run at 4x the sample rate (linear-phase FIR, 24 samples of delay at 1x).
 * Levels: the 303's 1.0 is taken as 0.3 V, so its loudest accents (3.1) reach the pedal at about 0.93 V.
 * With the pedal off, the trim at 0 dB and the tilt flat the strip is transparent (bar the delay and the FIR's
 * roll-off above ~19 kHz).
 *
 * The knobs, readouts and these helpers are all in this header so the instrument and the screen (built into the
 * FM-1 firmware too, where the strip does not run yet) need none of fx.c. */
#ifndef FX_H
#define FX_H
#include <stdint.h>
#include <math.h>

enum { PEDAL_OFF, PEDAL_RAT, NPEDAL };
enum { FX_GAIN, FX_TILT, FX_DRIVE, FX_FILTER, FX_BLEND, FX_LEVEL, NFX };
#define FX_SCOPE 512                  /* the output for the screen's scope: every 4th sample, a ring */

typedef struct {
    int pedal;
    float k[NFX];                     /* the knobs, 0..1 */
    /* readouts, written by fx_process */
    float m_rat;                      /* the RAT's op-amp: peak over its rail (1: at the rail) */
    float m_bx;                       /* the mixer's trim amp: peak over its rail, before it clips (>1: clipping) */
    float m_gr;                       /* the limiter's gain reduction, dB */
    int8_t scope[FX_SCOPE]; int scope_w;
} fxp_t;

static inline void fx_defaults(fxp_t *p)
{
    p->pedal = PEDAL_OFF;
    p->k[FX_GAIN] = 0.f; p->k[FX_TILT] = 0.5f;
    p->k[FX_DRIVE] = 0.5f; p->k[FX_FILTER] = 0.35f; p->k[FX_BLEND] = 1.f; p->k[FX_LEVEL] = 0.7f;
    p->m_rat = p->m_bx = p->m_gr = 0.f;
}

/* a 100K-A pot: the fraction of its track at rotation k (10 % at half way, as the usual log taper) */
static inline float fx_taper_a(float k) { return (expf(k * 4.39444915f) - 1.f) / 80.f; }   /* (81^k - 1) / 80 */
static inline float fx_db(float lin) { return lin > 1e-6f ? 8.68588964f * logf(lin) : -120.f; }   /* 20 log10 */
/* what the knobs mean, for the screen */
static inline float fx_drive_db(float k) { return fx_db(1.f + 100e3f * fx_taper_a(k) / 43.42f); } /* 1 + Rdist / (47 || 560) */
static inline float fx_filter_hz(float k) { return 1.f / (6.2831853f * (100e3f * fx_taper_a(k) + 1.5e3f) * 3.3e-9f); }
static inline float fx_level_db(float k) { return fx_db(fx_taper_a(k)); }
static inline float fx_gain_db(float k) { return 40.f * k; }
static inline float fx_tilt_db(float k) { return 30.f * k - 15.f; }   /* the 10 kHz shelf; 100 Hz goes the other way */
static inline const char *fx_pedal_name(int p) { return p == PEDAL_RAT ? "RAT" : "OFF"; }

/* ------------------------------------------------------------------ fx.c --- */
#define FX_FIR 97                     /* the 4x FIR: 97 taps, Kaiser (beta 6), cut at the 1x Nyquist */
#define FX_UPN 25                     /* taps a phase, at most */
typedef struct {
    float sr, fs, T;                  /* 1x rate; the 4x rate and its period */
    float h[FX_FIR];
    float up[2 * FX_UPN]; int up_w;   /* 1x input history (doubled ring) */
    float dn[2 * FX_FIR]; int dn_w;   /* 4x output history (doubled ring) */
    float ks[NFX];                    /* the knobs, smoothed */
    /* RAT */
    float hp_x, hp_y;                 /* the input's 7 Hz high-pass */
    float vo, ih4, ih5, ih6;          /* op-amp output; the capacitors' history currents (trapezoidal) */
    float v, ih7, ih8;                /* the diodes' node; C7, C8 */
    float dc_x, dc_y;                 /* the output coupling */
    /* mixer */
    float ls_x, ls_y, hs_x, hs_y;     /* the two shelves */
    /* limiter, meters, scope */
    float lim_g;
    int sc_n;
} fx_t;

void fx_init(fx_t *f, float sr);
void fx_process(fx_t *f, fxp_t *p, float *buf, int n);   /* in place, n samples at 1x */

#endif
