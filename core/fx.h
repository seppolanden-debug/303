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
 *   mixer    One channel of a Boss BX-8 / BX-16, from its service notes (Apr 1988: the CH board's circuit diagram).
 *            The input: C12 1 uF into R101 1k5 and GAIN (VR101, 100K-C), whose wiper is the inverting input of an
 *            M5218; the pot's far side and R102 220k are the feedback, R103 1M across them: +5 to +44 dB. Because
 *            C12 works into R101 and the pot's near side, the input's low cut rises with the gain, 1.6 Hz at the
 *            bottom to 106 Hz at the top. D102 / D103 across the op-amp's inputs hold them within a diode drop
 *            when it clips. The op-amps run on +-15 V (2SD1406 / 2SB1015 followers off RD16EB zeners), each
 *            through 220 R: about +13 / -12.6 V of swing (the half volt between them is a guess). The stage is
 *            solved as that circuit each sample: while the output is on a rail the inverting input leaves earth,
 *            so C12 all but stops charging, and the low cut that thins a clean signal hardly touches a clipped
 *            one. Then the EQ, passive: BASS (8k2, VR102 50K-A with 47 nF and 220 nF across its halves, 1k5) and
 *            TREBLE (1k5 and 5.6 nF, VR103 50K-A, 27 nF), joined through 1k5 and loaded by the fader (VR104,
 *            50K-A): 16 dB down at noon, +-10 dB at 100 Hz and 10 kHz at the ends (the notes' spec), most of the
 *            boost in the last part of the turn, as the A-taper pots give it. One knob turns both, treble with it
 *            and bass against. The fader feeds a second M5218 at +18 dB (47k over 6k8); here the fader follows
 *            the gain (dB for dB until the loudest accent reaches the rails, half the dB past that), as you would
 *            pull it down by hand, and so that second amp never gets near its rails. The overload light (Q101 /
 *            Q102 off 47k and 12k) would come on at about 6 V, 7 dB before the clip.
 *   digital  (1x, after the mixer) a crusher: sample rate held down (to 800 Hz) and bits taken away (to 2); a DJ
 *            filter, one knob, low-pass to the left of the middle and high-pass to the right, resonant; a phaser
 *            (4 all-pass stages, the classic pedal count, with feedback) or a flanger (0.3-6 ms, feedback).
 *   delay    (1x, after the digital page's effects) a dub delay locked to the tempo (1/16 to 1/2 note, dotted
 *            and triplet times): a send into a line with feedback, a low cut and a high cut inside the loop so
 *            each repeat comes back thinner and darker, a tape's gentle saturation (so feedback past 100 % spirals
 *            instead of blowing up) and wow (the read point wobbling, the repeats' pitch with it). A change of
 *            time or tempo glides, as a tape's speed would. A throw opens the send fully while it is held.
 *   hall     (after the delay: the echoes go in too) a hall reverb at half the sample rate (as the 1980s'
 *            digital halls ran, 20-32 kHz; its tail has nothing above 11 kHz, and it costs half): the send down
 *            through a 7-tap half-band, a low cut and a pre-delay into four all-pass diffusers, then a feedback
 *            delay network of eight lines (31-74 ms, half that for ROOM) mixed by a Householder matrix, each
 *            with its decay gain for the DECAY time and a low-pass (HIGH CUT) so the tail darkens as it fades;
 *            two lines wander a few samples (slow waves) so it never rings metallic; back up to the full rate
 *            in a straight line between samples. The lines are 16 bits, with a soft knee past half their
 *            range. A throw opens the send fully while it is held.
 *   master   a compressor (4:1, soft knee, attack, release, parallel mix, its threshold and make-up set by one
 *            knob), a pump that ducks every 1/4, 1/8 or 1/2 note on the sequencer's own beat (a sidechain without
 *            a kick), the output level, then a peak limiter, its ceiling just above the 303's loudest accent.
 *
 * The pedal and the mixer run at 4x the sample rate (linear-phase FIR, 24 samples of delay at 1x).
 * Levels: the 303's 1.0 is taken as 0.3 V, so its loudest accents (3.1) reach the pedal at about 0.93 V.
 * With the pedal off, the trim at 0 dB and the tilt flat the strip is transparent (bar the delay and the FIR's
 * roll-off above ~19 kHz).
 * The bypass (ARP) takes the inserts, the compressor and the pump out without touching a knob: the 303 goes straight
 * to the output level and the limiter, and the delay and the hall stop taking more but ring on.
 *
 * The knobs, readouts and these helpers are all in this header so the instrument and the screen (built into the
 * FM-1 firmware too, where the strip does not run yet) need none of fx.c. */
#ifndef FX_H
#define FX_H
#include <stdint.h>
#include <math.h>

enum { PEDAL_OFF, PEDAL_RAT, NPEDAL };
/* FX_FORMANT: the browser's test of a formant filter in the mod slot (web/build.sh sets it; the FM-1 build has not) */
#ifndef FX_FORMANT
#define FX_FORMANT 0
#endif
enum { MOD_OFF, MOD_PHASER, MOD_FLANGER,
#if FX_FORMANT
       MOD_FORMANT,
#endif
       NMOD };
enum { PUMP_OFF, PUMP_4, PUMP_8, PUMP_2, NPUMP };       /* a duck every 1/4 note, 1/8, 1/2 */
enum { DLY_OFF, DLY_16, DLY_8T, DLY_8, DLY_8D, DLY_4, DLY_4D, DLY_2, NDTIME };   /* the delay's time */
enum { FX_GAIN, FX_TILT, FX_DRIVE, FX_FILTER, FX_BLEND, FX_LEVEL,         /* the drive page */
       FX_BITS, FX_RATE, FX_DJF, FX_DJRES, FX_MRATE, FX_MDEPTH,          /* the digital page */
       FX_COMP, FX_PUMPAMT, FX_ATT, FX_REL, FX_PMIX, FX_OUT,             /* the master page */
       FX_DSEND, FX_DFB, FX_DLOW, FX_DHIGH, FX_DWOW, FX_DLEVEL,          /* the delay page */
       FX_RSEND, FX_RDECAY, FX_RLOW, FX_RHIGH, FX_RPRE, FX_RLEVEL, NFX };   /* the hall page */
#define FX_V3_N 18                    /* the knobs before the delay's (what the FM-1's project version 3 saved) */
#define FX_V4_N 24                    /* the knobs before the hall's (project version 4) */
enum { REV_OFF, REV_ROOM, REV_HALL, NREV };             /* the hall's size */
enum { FXS_PEDAL, FXS_MOD, FXS_PUMP, FXS_DTIME, FXS_RSIZE, NFXS };   /* each page's Select: a choice */
#define FX_PAGES 5                    /* drive, digital, master, delay, hall */
#define FX_SCOPE 512                  /* the output for the screen's scope: every 4th sample, a ring */

typedef struct {
    int pedal;                        /* the drive page's Select */
    int sel[NFXS];                    /* [FXS_MOD], [FXS_PUMP], [FXS_DTIME], [FXS_RSIZE]: the other pages' ([FXS_PEDAL] unused) */
    float k[NFX];                     /* the knobs, 0..1 */
    int throw_on;                     /* the delay's send fully open while held (the instrument sets it) */
    int rthrow_on;                    /* the hall's, the same */
    int bypass;                       /* the effects out (the instrument sets it; never saved): the pedal, the mixer, the
                                         digital page, the compressor and the pump fade to the dry 303 over 10 ms; the
                                         delay's and the hall's sends close, so their tails ring on (a throw still opens
                                         them); the output level and the limiter stay */
    /* the sequencer, for the pump: beats at the block's start, beats a sample; run 0 when stopped */
    float beat, beat_inc; int run;
    /* readouts, written by fx_process */
    float m_rat;                      /* the RAT's op-amp: peak over its rail (1: at the rail) */
    float m_bx;                       /* the mixer's trim amp: peak over its rail, before it clips (>1: clipping) */
    float m_gr;                       /* the limiter's gain reduction, dB */
    float m_comp, m_pump;             /* the compressor's and the pump's gain reduction, dB */
    float m_dly;                      /* the echoes' peak (the 303's 1.0 scale) */
    float m_rev;                      /* the hall's peak, the same */
    int8_t scope[FX_SCOPE]; int scope_w;
} fxp_t;

/* a knob's starting position (and where a reset puts it back) */
static inline float fx_default_k(int i)
{
    static const float D[NFX] = { 0.f, .5f, .5f, .35f, 1.f, .7f,     /* gain, tilt, drive, filter, blend, level */
                                  0.f, 0.f, .5f, .3f, .3f, .5f,      /* bits, rate, DJ filter, its resonance, mod rate, depth */
                                  0.f, .5f, .3f, .4f, 1.f, .5f,      /* comp, pump amount, attack, release, mix, output */
                                  .4f, .5f, .3f, .45f, .2f, .75f,    /* delay send, feedback, low cut, high cut, wow, level */
                                  .4f, .5f, .45f, .35f, .25f, .75f };   /* hall send, decay, low cut, high cut, pre-delay, level */
    return i >= 0 && i < NFX ? D[i] : 0.f;
}
/* one strip page (fx.h's order: 0 drive .. 4 hall) back to its start: its six knobs, its Select off */
static inline void fx_reset_page(fxp_t *p, int pg)
{
    if (pg < 0 || pg >= FX_PAGES) return;
    for (int i = 6 * pg; i < 6 * pg + 6; i++) p->k[i] = fx_default_k(i);
    if (pg == 0) p->pedal = PEDAL_OFF;
    else p->sel[pg == 1 ? FXS_MOD : pg == 2 ? FXS_PUMP : pg == 3 ? FXS_DTIME : FXS_RSIZE] = 0;
}
static inline void fx_defaults(fxp_t *p)
{
    p->pedal = PEDAL_OFF;
    for (int i = 0; i < NFXS; i++) p->sel[i] = 0;
    for (int i = 0; i < NFX; i++) p->k[i] = fx_default_k(i);
    p->m_rat = p->m_bx = p->m_gr = p->m_comp = p->m_pump = p->m_dly = p->m_rev = 0.f;
    p->throw_on = p->rthrow_on = 0;
    p->bypass = 0;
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
/* the BX's pots: Japanese A taper, 15 % of the track at half turn ((b^k - 1) / (b - 1), b = (1 / .15 - 1)^2) */
static inline float fx_taper_jis(float k) { return (expf(k * 3.46920f) - 1.f) * (1.f / 31.1111f); }
/* GAIN (100K-C, the mirror of an A): its wiper's distance from the R101 end; the stage's gain, R_f / R_i */
static inline float fx_bx_near(float k) { return 100e3f * fx_taper_jis(1.f - k); }
static inline float fx_bx_rf(float k) { return 1.f / (1.f / (220e3f + 100e3f - fx_bx_near(k)) + 1e-6f); }   /* R102 + far side, || R103 */
static inline float fx_bx_ri(float k) { return 1.5e3f + fx_bx_near(k); }                                   /* R101 + near side */
static inline float fx_gain_db(float k) { return fx_db(fx_bx_rf(k) / fx_bx_ri(k)); }
/* EQ tilt: what the treble does at 10 kHz against noon (the bass goes the other way at 100 Hz), from the network
 * (tools/bx_tone.py), every 16th of the turn */
static inline float fx_tilt_db(float k)
{
    static const float D[17] = { -10.64f, -10.26f, -8.06f, -5.85f, -4.07f, -2.69f, -1.59f, -0.72f, 0.f,
                                 .61f, 1.16f, 1.68f, 2.23f, 2.91f, 3.91f, 5.81f, 11.64f };
    float x = (k < 0.f ? 0.f : k > 1.f ? 1.f : k) * 16.f; int i = (int)x; if (i > 15) i = 15;
    return D[i] + (x - (float)i) * (D[i + 1] - D[i]);
}
static inline const char *fx_pedal_name(int p) { return p == PEDAL_RAT ? "RAT" : "OFF"; }
static inline const char *fx_mod_name(int m)
{
#if FX_FORMANT
    if (m == MOD_FORMANT) return "FORMANT";
#endif
    return m == MOD_PHASER ? "PHASER" : m == MOD_FLANGER ? "FLANGER" : "OFF";
}
/* the formant's vowel from MOD DEPTH: U, O, A, E, I left to right (0 .. 4), dark to bright */
static inline float fx_vowel(float depth) { return 4.f * depth; }
static inline const char *fx_vowel_name(float v) { static const char *const N[5] = { "U", "O", "A", "E", "I" }; int i = (int)(v + 0.5f); return N[i < 0 ? 0 : i > 4 ? 4 : i]; }
/* the formant's talk (MOD SPEED): its left end holds the vowel still; from there, how far each note opens it (0..1) */
static inline float fx_vowel_talk(float k) { float s = (k - 0.02f) * (1.f / 0.98f); return s < 0.f ? 0.f : s > 1.f ? 1.f : s; }   /* 0: still */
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
static inline const char *fx_rsize_name(int r) { return r == REV_ROOM ? "ROOM" : r == REV_HALL ? "HALL" : "OFF"; }
static inline int fx_nsel(int fxs)                 /* the choices of a page's Select, by its FXS_ index */
{ return fxs == FXS_PEDAL ? NPEDAL : fxs == FXS_MOD ? NMOD : fxs == FXS_PUMP ? NPUMP : fxs == FXS_DTIME ? NDTIME : NREV; }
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
/* hall */
static inline float fx_rdecay_s(float k) { return 0.3f * expf(k * 3.68887945f); }   /* 0.3 .. 12 s (RT60, low notes) */
static inline float fx_rlow_hz(float k) { return fx_dlow_hz(k); }                   /* 20 Hz .. 1 kHz, on the way in */
static inline float fx_rhigh_hz(float k) { return fx_dhigh_hz(k); }                 /* 20 kHz .. 600 Hz, in the tail */
static inline float fx_rpre_ms(float k) { return 80.f * k; }                         /* 0 .. 80 ms */
static inline float fx_rlevel_db(float k) { return 36.f * k - 30.f; }               /* -30 .. +6 dB */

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
#define FX_LAT ((FX_FIR - 1) / FX_OS)          /* the oversampled part's delay, 1x samples (24 at 4x, 23 at 2x) */
#define FX_BD_N 32                             /* the bypass's dry line (a power of two, past FX_LAT) */
/* the RAT's clipping diodes from a table instead of Newton (fx.c): on by default at 2x (the FM-1) */
#ifndef FX_DIODE_TABLE
#define FX_DIODE_TABLE (FX_OS == 2)
#endif
#define FX_DT_ROWS 9                  /* rows in ln gs over the FILTER knob */
#define FX_DT_N 256                   /* points a row: FX_DT_FINE to the knee, the rest to FX_DT_MAX */
#define FX_DT_FINE 192
#define FX_DT_KNEE 1.5f
#define FX_DT_MAX 12.f
/* The delay's and the hall's memory. These sizes are for up to 48 kHz; a host that runs faster (the plugin) sets
 * bigger ones for every file that includes this one. */
#ifndef FX_DL_N
#define FX_DL_N 65536                 /* the delay's line, samples (a power of two) */
#endif
/* the hall runs at half the rate: its sizes are in those samples, for up to 48 kHz (24 kHz inside) */
#ifndef FX_RV_PRE
#define FX_RV_PRE 2048                /* the hall's pre-delay line (a power of two: 85 ms) */
#endif
#ifndef FX_RV_AP
#define FX_RV_AP 800                  /* its four diffusers (4.8, 3.6, 12.7, 9.3 ms) */
#endif
#ifndef FX_RV_N
#define FX_RV_N 10000                 /* its eight lines (31.7 .. 73.7 ms, and room to wander) */
#endif
typedef struct {
    float sr, fs, T;                  /* 1x rate; the oversampled rate (FX_OS) and its period */
    float h[FX_FIR];
    float up[2 * FX_UPN]; int up_w;   /* 1x input history (doubled ring) */
    float dn[2 * FX_FIR]; int dn_w;   /* 4x output history (doubled ring) */
    int os_on;                        /* the 4x part ran in the last block */
    int blk_n; float blk_sm, blk_fall, lim_rel, out_k, out_lin;   /* constants kept between blocks */
#if FX_DIODE_TABLE
    float dt[FX_DT_ROWS][FX_DT_N + 2], dt_l0, dt_lsc;
    float bx_dt[FX_DT_ROWS][FX_DT_N + 2], bx_l0, bx_lsc;   /* the BX's input diodes, rows in ln gn over GAIN */
#endif
    float ks[NFX];                    /* the knobs, smoothed */
    /* RAT */
    float hp_x, hp_y;                 /* the input's 7 Hz high-pass */
    float vo, ih4, ih5, ih6;          /* op-amp output; the capacitors' history currents (trapezoidal) */
    float v, ih7, ih8;                /* the diodes' node; C7, C8 */
    float dc_x, dc_y;                 /* the output coupling */
    /* mixer: C12's voltage and the op-amp's inverting input; the EQ network (all at 4x): [out, J'] = K [in, J] (J the capacitors' history currents,
     * row 1-4 already the next J's 2 Gc x part), the tilt it was worked out for, and whether it ran last block */
    float bx_vc, bx_v6;
    float bx_K[5][5], bx_J[4], bx_t; int bx_eq_on;
    /* digital: crusher, DJ filter (a TPT state-variable filter), phaser, flanger */
    float cr_ph, cr_hold;
    float sv1, sv2;
    float ph_x[4], ph_y[4], ph_fb, lfo;
    float fl_buf[2048]; int fl_w; float fl_fb;
    /* delay: the line (16 bits: 1.49 s at 44.1 kHz in 128 KB), the delay gliding to its target, the loop's
     * filters, the send's and return's ramps, the wow's two slow waves, and samples left to the line's silence */
    int16_t dl[FX_DL_N]; uint32_t dl_w; float dl_d, dl_hx, dl_hy, dl_lp, dl_send, dl_ret, dl_ph1, dl_ph2; int32_t dl_idle;
    int blk_dn; float blk_dsm, dl_glide;
    /* hall: the pre-delay (16 bits), the diffusers (float), the eight lines (16 bits) one after another, each
     * with its start, length now and write point; the tail's low-passes; the input's low cut (two poles); the send's and
     * return's ramps; the two slow waves; the decay gains (for the size and DECAY they were worked out for);
     * and samples left to the hall's silence */
    int16_t rv_pre[FX_RV_PRE]; uint32_t rv_pw; float rv_pre_d;
    float rv_ap[FX_RV_AP]; int rv_apo[4], rv_apn[4], rv_apw[4];
    int16_t rv_l[FX_RV_N]; int rv_lo[8], rv_cap[8], rv_base[8], rv_len[8], rv_lw[8];
    float rv_lp[8], rv_gq[8], rv_hx, rv_hy, rv_hx2, rv_hy2, rv_send, rv_ret, rv_ph1, rv_ph2, rv_gk, rv_m, rv_bsm, rv_pglide;
    float rv_dr[8], rv_ya, rv_yb;     /* the half-band's input, the last two half-rate outputs */
    int rv_size, rv_gsize, rv_bn, rv_dw, rv_odd; int32_t rv_idle;
    /* master */
    float comp_env;
    /* limiter, meters, scope */
    float lim_g;
    int sc_n;
    /* the bypass: how far out (0 in .. 1 out, 10 ms a way), and the 303 as it came in, so the dry lines up with the
     * oversampled part's delay while that runs */
    float byp, byp_st, bd[FX_BD_N]; uint32_t bd_w;
#if FX_FORMANT
    /* the formant: three band-passes (TPT state-variable filters), their coefficients worked out every 8 samples
     * as the vowel moves, and the low-pass that keeps the dry bass under them (last, so the FM-1's layout stays) */
    float fm_s1[3], fm_s2[3], fm_a1[3], fm_a2[3], fm_a3[3], fm_k[3], fm_amp[3], fm_gain, fm_l1, fm_l2; int fm_n;
    float fm_e1, fm_e2, fm_pk;        /* the talk: the line's level, smoothed twice, and its peak */
#endif
} fx_t;

void fx_init(fx_t *f, float sr);
void fx_process(fx_t *f, fxp_t *p, float *buf, int n);   /* in place, n samples at 1x */

#endif
