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
 *   digital  (1x, after the mixer) a crusher: sample rate held down (to 800 Hz) and bits taken away (to 2); a DJ
 *            filter, one knob, low-pass to the left of the middle and high-pass to the right, resonant; a phaser
 *            (4 all-pass stages, the classic pedal count, with feedback) or a flanger (0.3-6 ms, feedback).
 *   delay    (1x, after the digital page's effects) a dub delay locked to the tempo (1/16 to 1/2 note, dotted
 *            and triplet times): a send into a line with feedback, a low cut and a high cut inside the loop so
 *            each repeat comes back thinner and darker, a tape's gentle saturation (so feedback past 100 % spirals
 *            instead of blowing up) and wow (the read point wobbling, the repeats' pitch with it). A change of
 *            time or tempo glides, as a tape's speed would. A throw opens the send fully while it is held.
 *   master   a compressor (4:1, soft knee, attack, release, parallel mix, its threshold and make-up set by one
 *            knob), a pump that ducks every 1/4, 1/8 or 1/2 note on the sequencer's own beat (a sidechain without
 *            a kick), the output level, then a peak limiter, its ceiling just above the 303's loudest accent.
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
enum { MOD_OFF, MOD_PHASER, MOD_FLANGER, NMOD };
enum { PUMP_OFF, PUMP_4, PUMP_8, PUMP_2, NPUMP };       /* a duck every 1/4 note, 1/8, 1/2 */
enum { DLY_OFF, DLY_16, DLY_8T, DLY_8, DLY_8D, DLY_4, DLY_4D, DLY_2, NDTIME };   /* the delay's time */
enum { FX_GAIN, FX_TILT, FX_DRIVE, FX_FILTER, FX_BLEND, FX_LEVEL,         /* the drive page */
       FX_BITS, FX_RATE, FX_DJF, FX_DJRES, FX_MRATE, FX_MDEPTH,          /* the digital page */
       FX_COMP, FX_PUMPAMT, FX_ATT, FX_REL, FX_PMIX, FX_OUT,             /* the master page */
       FX_DSEND, FX_DFB, FX_DLOW, FX_DHIGH, FX_DWOW, FX_DLEVEL, NFX };   /* the delay page */
#define FX_V3_N 18                    /* the knobs before the delay's (what the FM-1's project version 3 saved) */
enum { FXS_PEDAL, FXS_MOD, FXS_PUMP, FXS_DTIME, NFXS };   /* each page's Select: a choice */
#define FX_PAGES 4                    /* drive, digital, master, delay */
#define FX_SCOPE 512                  /* the output for the screen's scope: every 4th sample, a ring */

typedef struct {
    int pedal;                        /* the drive page's Select */
    int sel[NFXS];                    /* [FXS_MOD], [FXS_PUMP], [FXS_DTIME]: the other pages' ([FXS_PEDAL] unused: pedal) */
    float k[NFX];                     /* the knobs, 0..1 */
    int throw_on;                     /* the delay's send fully open while held (the instrument sets it) */
    /* the sequencer, for the pump: beats at the block's start, beats a sample; run 0 when stopped */
    float beat, beat_inc; int run;
    /* readouts, written by fx_process */
    float m_rat;                      /* the RAT's op-amp: peak over its rail (1: at the rail) */
    float m_bx;                       /* the mixer's trim amp: peak over its rail, before it clips (>1: clipping) */
    float m_gr;                       /* the limiter's gain reduction, dB */
    float m_comp, m_pump;             /* the compressor's and the pump's gain reduction, dB */
    float m_dly;                      /* the echoes' peak (the 303's 1.0 scale) */
    int8_t scope[FX_SCOPE]; int scope_w;
} fxp_t;

static inline void fx_defaults(fxp_t *p)
{
    static const float D[NFX] = { 0.f, .5f, .5f, .35f, 1.f, .7f,     /* gain, tilt, drive, filter, blend, level */
                                  0.f, 0.f, .5f, .3f, .3f, .5f,      /* bits, rate, DJ filter, its resonance, mod rate, depth */
                                  0.f, .5f, .3f, .4f, 1.f, .5f,      /* comp, pump amount, attack, release, mix, output */
                                  .4f, .5f, .3f, .45f, .2f, .75f };  /* delay send, feedback, low cut, high cut, wow, level */
    p->pedal = PEDAL_OFF;
    for (int i = 0; i < NFXS; i++) p->sel[i] = 0;
    for (int i = 0; i < NFX; i++) p->k[i] = D[i];
    p->m_rat = p->m_bx = p->m_gr = p->m_comp = p->m_pump = p->m_dly = 0.f;
    p->throw_on = 0;
    p->beat = p->beat_inc = 0.f; p->run = 0;
    for (int i = 0; i < FX_SCOPE; i++) p->scope[i] = 0;
    p->scope_w = 0;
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
static inline const char *fx_mod_name(int m) { return m == MOD_PHASER ? "PHASER" : m == MOD_FLANGER ? "FLANGER" : "OFF"; }
static inline const char *fx_pump_name(int m) { return m == PUMP_4 ? "1/4" : m == PUMP_8 ? "1/8" : m == PUMP_2 ? "1/2" : "OFF"; }
static inline const char *fx_dtime_name(int d)
{
    static const char *const N[NDTIME] = { "OFF", "1/16", "1/8T", "1/8", "3/16", "1/4", "3/8", "1/2" };
    return d > 0 && d < NDTIME ? N[d] : "OFF";
}
static inline float fx_dtime_beats(int d)        /* in quarter notes */
{
    static const float B[NDTIME] = { 0.f, 0.25f, 1.f / 3.f, 0.5f, 0.75f, 1.f, 1.5f, 2.f };
    return d > 0 && d < NDTIME ? B[d] : 0.f;
}
static inline int fx_nsel(int fxs)                 /* the choices of a page's Select, by its FXS_ index */
{ return fxs == FXS_PEDAL ? NPEDAL : fxs == FXS_MOD ? NMOD : fxs == FXS_PUMP ? NPUMP : NDTIME; }
/* digital */
static inline float fx_bits(float k) { return 16.f - 14.f * k; }                      /* 16 (off) .. 2 bits */
static inline float fx_rate_hz(float k, float sr) { return sr * expf(k * logf(800.f / sr)); }   /* sr (off) .. 800 Hz */
static inline float fx_djf_hz(float k)          /* left of the middle: a low-pass, 20 kHz .. 50 Hz; right: a high-pass, 20 Hz .. 10 kHz */
{
    float d = k - 0.5f;
    if (d < 0.f) return 20000.f * expf((-d / 0.5f) * logf(50.f / 20000.f));
    return 20.f * expf((d / 0.5f) * logf(10000.f / 20.f));
}
static inline float fx_djq(float k) { return 0.6f + 9.4f * k * k; }
static inline float fx_mrate_hz(float k) { return 0.05f * expf(k * logf(160.f)); }      /* 0.05 .. 8 Hz */
/* master */
static inline float fx_comp_db(float k) { return -30.f * k; }    /* the threshold, below the loudest accent */
static inline float fx_pump_db(float k) { return 18.f * k; }
static inline float fx_att_ms(float k) { return 0.1f * expf(k * logf(300.f)); }         /* 0.1 .. 30 ms */
static inline float fx_rel_ms(float k) { return 50.f * expf(k * logf(24.f)); }          /* 50 .. 1200 ms */
static inline float fx_out_db(float k) { return 24.f * k - 12.f; }
/* delay */
static inline float fx_dfb(float k) { return 1.1f * k; }        /* feedback: 110 % fully up, a spiral the tape holds */
static inline float fx_dlow_hz(float k) { return 20.f * expf(k * 3.91202301f); }             /* 20 Hz .. 1 kHz */
static inline float fx_dhigh_hz(float k) { return 20000.f * expf(-k * 3.5065579f); }         /* 20 kHz .. 600 Hz */
static inline float fx_dwow_ms(float k) { return 3.f * k; }     /* the read point's wobble, +- ms */
static inline float fx_dlevel_db(float k) { return 36.f * k - 30.f; }   /* the echoes' level: -30 .. +6 dB */

/* ------------------------------------------------------------------ fx.c --- */
/* the RAT and the mixer channel run oversampled: 4x on a computer; the FM-1 builds them at 2x (-DFX_OS=2, set for
 * every unit, since it sizes fx_t), where 4x does not fit. The FIR keeps about the same transition band either way:
 * 97 taps at 4x, 47 at 2x, Kaiser (beta 6), cut at the 1x Nyquist. */
#ifndef FX_OS
#define FX_OS 4
#endif
#if FX_OS == 4
#define FX_FIR 97
#elif FX_OS == 2
#define FX_FIR 47
#else
#error "FX_OS: 2 or 4"
#endif
#define FX_UPN ((FX_FIR + FX_OS - 1) / FX_OS)   /* taps a phase, at most */
/* the RAT's clipping diodes from a table instead of Newton (fx.c): on by default at 2x (the FM-1) */
#ifndef FX_DIODE_TABLE
#define FX_DIODE_TABLE (FX_OS == 2)
#endif
#define FX_DT_ROWS 9                  /* rows in ln gs over the FILTER knob */
#define FX_DT_N 256                   /* points a row: FX_DT_FINE to the knee, the rest to FX_DT_MAX */
#define FX_DT_FINE 192
#define FX_DT_KNEE 1.5f
#define FX_DT_MAX 12.f
#define FX_DL_N 65536                 /* the delay's line, samples (a power of two) */
typedef struct {
    float sr, fs, T;                  /* 1x rate; the oversampled rate (FX_OS) and its period */
    float h[FX_FIR];
    float up[2 * FX_UPN]; int up_w;   /* 1x input history (doubled ring) */
    float dn[2 * FX_FIR]; int dn_w;   /* 4x output history (doubled ring) */
    int os_on;                        /* the 4x part ran in the last block */
    int blk_n; float blk_sm, blk_fall, lim_rel, out_k, out_lin;   /* constants kept between blocks */
#if FX_DIODE_TABLE
    float dt[FX_DT_ROWS][FX_DT_N + 2], dt_l0, dt_lsc;
#endif
    float ks[NFX];                    /* the knobs, smoothed */
    /* RAT */
    float hp_x, hp_y;                 /* the input's 7 Hz high-pass */
    float vo, ih4, ih5, ih6;          /* op-amp output; the capacitors' history currents (trapezoidal) */
    float v, ih7, ih8;                /* the diodes' node; C7, C8 */
    float dc_x, dc_y;                 /* the output coupling */
    /* mixer */
    float ls_x, ls_y, hs_x, hs_y;     /* the two shelves */
    /* digital: crusher, DJ filter (a TPT state-variable filter), phaser, flanger */
    float cr_ph, cr_hold;
    float sv1, sv2;
    float ph_x[4], ph_y[4], ph_fb, lfo;
    float fl_buf[2048]; int fl_w; float fl_fb;
    /* delay: the line (16 bits: 1.49 s at 44.1 kHz in 128 KB), the delay gliding to its target, the loop's
     * filters, the send's and return's ramps, the wow's two slow waves, and samples left to the line's silence */
    int16_t dl[FX_DL_N]; uint32_t dl_w; float dl_d, dl_hx, dl_hy, dl_lp, dl_send, dl_ret, dl_ph1, dl_ph2; int32_t dl_idle;
    int blk_dn; float blk_dsm, dl_glide;
    /* master */
    float comp_env;
    /* limiter, meters, scope */
    float lim_g;
    int sc_n;
} fx_t;

void fx_init(fx_t *f, float sr);
void fx_process(fx_t *f, fxp_t *p, float *buf, int n);   /* in place, n samples at 1x */

#endif
