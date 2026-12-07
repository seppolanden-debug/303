/* SPDX-License-Identifier: GPL-3.0-only */
/* The channel strip (fx.c) on the desktop:
 *   fxtest            checks: transparent when off, the RAT's filter corners and gain against its circuit, bounded
 *                     and finite when driven flat out, levels, the delay, the hall, the cost
 *   fxtest wav OUT    the demo pattern through a few settings, 4 bars each, to a WAV */
#include "acid1.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#define SR 44100
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); } else printf("ok:   "); printf(__VA_ARGS__); printf("\n"); } while (0)

static const int PN[16] = { 33, 33, 33, 45, -1, 36, 40, 33, 33, 45, 43, -1, 40, 36, 33, 33 };
static const int PA[16] = { 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 0, 1 };
static const int PS[16] = { 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0 };

static void strip_cb(void *st, fxp_t *p, float *buf, int n) { fx_process((fx_t *)st, p, buf, n); }

static void setup(acid1_t *a, fx_t *f, int strip)
{
    v303_quality_t q = { 2, 1, 1, 1, 8, 1 };
    acid1_init(a, SR, &q);
    for (int s = 0; s < 16; s++) {
        a->step[s].flags = PN[s] < 0 ? 0 : (uint8_t)(ST_NOTE | (PA[s] ? ST_ACC : 0) | (PS[s] ? ST_SLIDE : 0));
        a->step[s].pitch = (uint8_t)(PN[s] < 0 ? 36 : PN[s]);
    }
    acid1_set_knob(a, KN_CUTOFF, .477f); acid1_set_knob(a, KN_RESO, .97f); acid1_set_knob(a, KN_ENVMOD, .52f);
    acid1_set_knob(a, KN_DECAY, .75f); acid1_set_knob(a, KN_ACCENT, .85f);
    a->no_preview = 1;
    if (strip) { fx_init(f, SR); a->strip = strip_cb; a->strip_state = f; }
}

static void render(acid1_t *a, float *out, int n) { for (int i = 0; i < n; i += 64) acid1_render(a, out + i, n - i < 64 ? n - i : 64); }

static double rms(const float *x, int n) { double s = 0; for (int i = 0; i < n; i++) s += (double)x[i] * x[i]; return sqrt(s / n); }
static float peak(const float *x, int n) { float m = 0; for (int i = 0; i < n; i++) m = fmaxf(m, fabsf(x[i])); return m; }

/* a sine through the strip on its own: the gain (dB) at f, at amplitude amp (in the 303's units) */
static double sine_gain(fxp_t *p, double f, double amp)
{
    static fx_t fx; static float b[SR];
    fx_init(&fx, SR);
    for (int i = 0; i < NFX; i++) fx.ks[i] = p->k[i];          /* no glide */
    int n = SR / 2;
    for (int i = 0; i < n; i++) b[i] = (float)(amp * sin(2 * M_PI * f * i / SR));
    for (int i = 0; i < n; i += 128) fx_process(&fx, p, b + i, n - i < 128 ? n - i : 128);
    return 20 * log10(rms(b + n / 2, n / 2) / (amp / sqrt(2)));
}

static void wav(const char *path, const float *x, int n, float scale)
{
    FILE *f = fopen(path, "wb"); if (!f) { perror(path); exit(1); }
    uint32_t d = (uint32_t)n * 2, r = 36 + d, sr = SR, br = SR * 2; uint16_t pcm = 1, ch = 1, ba = 2, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&r, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    uint32_t fl = 16; fwrite(&fl, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&sr, 4, 1, f);
    fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&d, 4, 1, f);
    for (int i = 0; i < n; i++) {
        float v = x[i] * scale; v = v > 1.f ? 1.f : v < -1.f ? -1.f : v;
        int16_t s = (int16_t)lrintf(v * 32767.f); fwrite(&s, 2, 1, f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    static acid1_t A, B; static fx_t F;
    const int BAR = (int)(SR * 60.0 / 138 * 4);
    static float dry[SR * 8], wet[SR * 8];
    int n = 4 * BAR;

    if (argc > 2 && !strcmp(argv[1], "wav")) {
        /* settings: pedal, gain, tilt, drive, filter, blend, level */
        static const float S[][7] = {
            { 0, 0, .5f, .5f, .35f, 1, .8f },      /* off: the 303 as it is */
            { 1, 0, .5f, .3f, .35f, 1, .8f },      /* RAT, a little drive */
            { 1, 0, .5f, .65f, .35f, 1, .8f },     /* RAT, more */
            { 1, 0, .5f, 1.f, .55f, 1, .8f },      /* RAT flat out, filter darker */
            { 1, 0, .5f, .8f, .4f, .5f, .8f },     /* RAT, half blend */
            { 0, .6f, .5f, .5f, .35f, 1, .8f },    /* no pedal, the BX channel driven */
            { 0, 1.f, .35f, .5f, .35f, 1, .8f },   /* BX flat out, tilted warm */
            { 1, .55f, .5f, .6f, .4f, 1, .8f },    /* RAT into a driven BX */
        };
        int ns = (int)(sizeof S / sizeof S[0]);
        float *all = malloc(sizeof(float) * (size_t)n * (size_t)ns);
        setup(&A, &F, 1);
        A.running = 0; acid1_button(&A, B_PLAY, 1, 0); acid1_button(&A, B_PLAY, 0, 1);
        for (int s = 0; s < ns; s++) {
            A.fx.pedal = (int)S[s][0];
            for (int i = 0; i <= FX_LEVEL; i++) A.fx.k[i] = S[s][1 + i];
            render(&A, all + (size_t)s * n, n);
        }
        wav(argv[2], all, n * ns, 0.25f);
        printf("%d settings, %d bars each: %s\n", ns, 4, argv[2]);
        return 0;
    }

    /* 1. off, the trim at 0 dB, flat: the 303 straight through (the 4x part skipped), no delay */
    setup(&A, &F, 0); setup(&B, &F, 1);
    acid1_button(&A, B_PLAY, 1, 0); acid1_button(&A, B_PLAY, 0, 1);
    acid1_button(&B, B_PLAY, 1, 0); acid1_button(&B, B_PLAY, 0, 1);
    render(&A, dry, n); render(&B, wet, n);
    double e = 0, s = 0;
    for (int i = SR; i < n; i++) { double d = wet[i] - dry[i]; e += d * d; s += (double)dry[i] * dry[i]; }
    double err_db = 10 * log10(e / s);
    CHECK(err_db < -90, "off: the 303 through the strip differs by %.1f dB (the 4x part skipped), peak %.2f vs %.2f",
          err_db, peak(wet, n), peak(dry, n));
    CHECK(B.fx.m_gr < 0.01f, "off: the limiter stays out (%.3f dB)", B.fx.m_gr);

    /* 2. the RAT's circuit: small-signal gain and filter against the component values */
    fxp_t p; fx_defaults(&p); p.pedal = PEDAL_RAT; p.k[FX_LEVEL] = 1.f;
    double a = 0.003 / 0.3;                                    /* 3 mV at the pedal */
    p.k[FX_DRIVE] = 0.f; p.k[FX_FILTER] = 0.f;
    double g0 = sine_gain(&p, 1000, a);
    CHECK(fabs(g0) < 0.6, "RAT, drive and filter at 0: %.2f dB at 1 kHz (unity buffer, 1k into the filter load)", g0);
    p.k[FX_FILTER] = 1.f;
    double lo = sine_gain(&p, 100, a), at = sine_gain(&p, 470, a);
    CHECK(fabs(at - lo + 3) < 0.7, "RAT filter fully clockwise: %.2f dB at 470 Hz against 100 Hz (corner 470 Hz: 1/(2 pi 102.5k 3.3n))", at - lo);
    p.k[FX_FILTER] = 0.f; p.k[FX_DRIVE] = 1.f;
    double a2 = 0.00002 / 0.3;                                  /* 20 uV: the op-amp stays linear even at 67 dB */
    double d1 = sine_gain(&p, 3000, a2), d10 = sine_gain(&p, 10000, a2), d100 = sine_gain(&p, 30, a2);
    printf("      RAT drive fully clockwise, small signal: %.1f dB at 30 Hz, %.1f dB at 3 kHz, %.1f dB at 10 kHz\n", d100, d1, d10);
    CHECK(d10 > 27 && d10 < 33, "  at 10 kHz the LM308's gain-bandwidth holds it near 30 dB (ElectroSmash: 30 dB)");
    CHECK(d1 > 36 && d1 < 42, "  at 3 kHz about 316k / 3k = 40 dB");
    CHECK(d100 > 38 && d100 < 45, "  at 30 Hz both legs' capacitors are in play: 1 + 100k / |846 R| = 41.5 dB");

    /* 2b. the BX channel against its service notes (CH board): the gain law, the EQ network, the input's low cut.
     * The EQ's figures are the network's, worked out apart in tools/bx_tone.py; here it runs at 4x, where the
     * bilinear map moves 10 kHz by 1 % */
    printf("      BX gain: %.1f, %.1f, %.1f dB at the bottom, half way, the top (R_f / R_i: 5.0, 23.0, 44.2)\n", fx_gain_db(0.f), fx_gain_db(.5f), fx_gain_db(1.f));
    CHECK(fabs(fx_gain_db(0.f) - 5.0) < 0.1 && fabs(fx_gain_db(1.f) - 44.2) < 0.1 && fabs(fx_gain_db(.5f) - 23.0) < 0.2,
          "BX gain from the circuit: (220k + far side) || 1M over 1k5 + near side, 100K-C");
    {
        static const struct { float t; double hz, want; } E[] = {
            { 1.f, 100, -10.15 }, { 1.f, 1000, 1.49 }, { 1.f, 10000, 11.31 },
            { 0.f, 100, 10.35 }, { 0.f, 1000, 0.70 }, { 0.f, 10000, -10.98 },
            { .75f, 100, -3.80 }, { .75f, 10000, 1.90 }, { .25f, 100, 1.63 }, { .25f, 10000, -4.41 } };
        double worst = 0;
        for (unsigned i = 0; i < sizeof E / sizeof E[0]; i++) {
            fxp_t q; fx_defaults(&q); q.k[FX_TILT] = E[i].t;
            double g = sine_gain(&q, E[i].hz, 0.1), d = fabs(g - E[i].want);
            if (d > worst) worst = d;
            if (d > 0.6) printf("      tilt %.2f, %5.0f Hz: %+.2f dB, the network %+.2f\n", E[i].t, E[i].hz, g, E[i].want);
        }
        CHECK(worst < 0.6, "BX EQ, passive, both ends and a quarter in: against the network within %.2f dB (+-10 dB at 100 Hz and 10 kHz, the spec)", worst);
        fxp_t q; fx_defaults(&q); q.k[FX_GAIN] = .003f;
        double n1 = sine_gain(&q, 1000, 0.1), n50 = sine_gain(&q, 50, 0.1);
        CHECK(fabs(n1) < 0.1 && fabs(n50 + 0.85) < 0.3, "  at noon, the channel in: %+.2f dB at 1 kHz, %+.2f dB at 50 Hz (the network: 0, -0.85)", n1, n50);
        q.k[FX_GAIN] = 1.f;
        double h1 = sine_gain(&q, 1000, 0.02), h50 = sine_gain(&q, 50, 0.02);
        CHECK(fabs(h50 - h1 + 8.25) < 0.5, "  GAIN full, clean: 50 Hz %.2f dB under 1 kHz (C12 into 1k5: 106 Hz, 7.4 dB, and the EQ's 0.85)", h1 - h50);
    }

    /* 3. driven flat out: finite, bounded, the meters awake */
    setup(&B, &F, 1); B.fx.pedal = PEDAL_RAT;
    for (int i = 0; i <= FX_LEVEL; i++) B.fx.k[i] = 1.f;
    acid1_button(&B, B_PLAY, 1, 0); acid1_button(&B, B_PLAY, 0, 1);
    render(&B, wet, n);
    int finite = 1; for (int i = 0; i < n; i++) if (!isfinite(wet[i])) finite = 0;
    CHECK(finite && peak(wet, n) <= 3.41f, "everything at full: finite, peak %.2f (limiter ceiling 3.4), RAT op-amp %.2f of its rail, BX %.1fx its rail, limiter %.1f dB",
          peak(wet, n), B.fx.m_rat, B.fx.m_bx, B.fx.m_gr);

    /* 4. levels: the RAT at its defaults against the 303 alone */
    setup(&B, &F, 1); B.fx.pedal = PEDAL_RAT;
    acid1_button(&B, B_PLAY, 1, 0); acid1_button(&B, B_PLAY, 0, 1);
    render(&B, wet, n);
    printf("      RAT at its defaults (drive .5, filter .35, level .7): rms %.2f, peak %.2f; the 303 alone rms %.2f, peak %.2f\n",
           rms(wet + SR, n - SR), peak(wet, n), rms(dry + SR, n - SR), peak(dry, n));
    for (int g = 0; g <= 4; g++) {
        setup(&B, &F, 1); B.fx.k[FX_GAIN] = g / 4.f;
        acid1_button(&B, B_PLAY, 1, 0); acid1_button(&B, B_PLAY, 0, 1);
        render(&B, wet, n);
        printf("      BX gain %2.0f dB: rms %.2f, peak %.2f, trim amp at %.1fx its rail\n", fx_gain_db(g / 4.f), rms(wet + SR, n - SR), peak(wet, n), B.fx.m_bx);
    }

    /* 5. the digital and master pages */
    {
        fxp_t q; fx_defaults(&q);
        double flat = sine_gain(&q, 1000, 1.0);
        CHECK(fabs(flat) < 0.05, "digital and master at their defaults: %.3f dB at 1 kHz (all out)", flat);
        q.k[FX_DJF] = 0.25f;                                   /* low-pass at 1 kHz */
        double l1 = sine_gain(&q, 100, 1.0), l2 = sine_gain(&q, 4000, 1.0);
        CHECK(fabs(l1) < 0.5 && l2 < -20 && l2 > -28, "DJ filter a quarter left: low-pass at %.0f Hz: %.1f dB at 100 Hz, %.1f dB at 4 kHz (12 dB an octave)",
              fx_djf_hz(.25f), l1, l2);
        q.k[FX_DJF] = 0.75f;                                   /* high-pass at 447 Hz */
        double h1 = sine_gain(&q, 100, 1.0), h2 = sine_gain(&q, 4000, 1.0);
        CHECK(h1 < -22 && fabs(h2) < 0.5, "a quarter right: high-pass at %.0f Hz: %.1f dB at 100 Hz, %.1f dB at 4 kHz", fx_djf_hz(.75f), h1, h2);
        fx_defaults(&q); q.k[FX_OUT] = 1.f;
        double o = sine_gain(&q, 1000, 0.1);
        CHECK(fabs(o - 12) < 0.1, "output fully up: %+.2f dB", o);

        static fx_t fx; static float b[SR];
        fx_defaults(&q); q.k[FX_BITS] = 1.f; q.k[FX_RATE] = 1.f;
        fx_init(&fx, SR); for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i];
        for (int i = 0; i < SR; i++) b[i] = (float)(2.0 * sin(2 * M_PI * 110 * i / SR));
        for (int i = 0; i < SR; i += 128) fx_process(&fx, &q, b + i, SR - i < 128 ? SR - i : 128);
        int changes = 0; float lv[16]; int nl = 0;
        for (int i = SR / 2 + 1; i < SR; i++) {
            if (b[i] != b[i - 1]) changes++;
            int k = 0; while (k < nl && lv[k] != b[i]) k++;
            if (k == nl && nl < 16) lv[nl++] = b[i];
        }
        CHECK(changes <= 400 + 5 && nl <= 5, "crusher fully on: %d changes in half a second (held at 800 Hz), %d levels (2 bits)", changes, nl);

        for (int m = MOD_PHASER; m <= MOD_FLANGER; m++) {
            fx_defaults(&q); q.sel[FXS_MOD] = m; q.k[FX_MDEPTH] = 1.f; q.k[FX_MRATE] = .6f;
            fx_init(&fx, SR); for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i];
            for (int i = 0; i < SR; i++) b[i] = (float)((i * 7919 % 2000) / 1000.0 - 1.0);   /* a buzz */
            for (int i = 0; i < SR; i += 128) fx_process(&fx, &q, b + i, SR - i < 128 ? SR - i : 128);
            int fin = 1; for (int i = 0; i < SR; i++) if (!isfinite(b[i]) || fabsf(b[i]) > 3.41f) fin = 0;
            CHECK(fin, "%s at full depth: finite and bounded, rms %.2f", fx_mod_name(m), rms(b + SR / 2, SR / 2));
        }

        /* the compressor and the pump on the playing pattern */
        setup(&B, &F, 1); B.fx.k[FX_COMP] = 1.f;
        acid1_button(&B, B_PLAY, 1, 0); acid1_button(&B, B_PLAY, 0, 1);
        render(&B, wet, n);
        CHECK(B.fx.m_comp > 3.f && peak(wet, n) <= 3.41f, "compression full: %.1f dB of reduction on the 303 (threshold 30 dB down, 4:1), rms %.2f, peak %.2f",
              B.fx.m_comp, rms(wet + SR, n - SR), peak(wet, n));
        setup(&B, &F, 1); B.fx.sel[FXS_PUMP] = PUMP_4; B.fx.k[FX_PUMPAMT] = 1.f;
        for (int s = 0; s < 16; s++) B.step[s].flags = ST_NOTE | ST_SLIDE;   /* one long note: the pump is all you hear move */
        acid1_button(&B, B_PLAY, 1, 0); acid1_button(&B, B_PLAY, 0, 1);
        render(&B, wet, n);
        int beat = (int)(4 * B.step_len), at = 8 * beat;          /* bar 3: the first 1/8 of each beat against its last */
        double early = 0, late = 0;
        for (int k = 0; k < 4; k++) { early += rms(wet + at + k * beat + beat / 16, beat / 8); late += rms(wet + at + k * beat + beat * 13 / 16, beat / 8); }
        double dip = 20 * log10(early / late);
        CHECK(dip < -6, "pump 1/4 fully up: the start of each beat %.1f dB under its end (meter %.1f dB)", dip, B.fx.m_pump);
        {   /* its duck, fully deep, on a 110 Hz sine: what it adds above 3 kHz (4 one-pole high-passes), the click.
             * Down in a straight line from the flat top it was -52 dB at its peak; along a smoothstep, below -66 */
            static fx_t fp; static fxp_t qp; static float sb[SR * 3];
            fx_init(&fp, SR); fx_defaults(&qp);
            qp.sel[FXS_PUMP] = PUMP_4; qp.k[FX_PUMPAMT] = 1.f;
            for (int i = 0; i < NFX; i++) fp.ks[i] = qp.k[i];
            for (int i = 0; i < SR * 3; i++) sb[i] = 0.5f * sinf(6.2831853f * 110.f * (float)i / SR);
            float sl = (float)SR * 60.f / 125.f / 4.f;
            for (int i = 0; i < SR * 3; i += 64) {
                qp.run = 1; qp.beat = (float)i / (4.f * sl); qp.beat_inc = 1.f / (4.f * sl);
                fx_process(&fp, &qp, sb + i, SR * 3 - i < 64 ? SR * 3 - i : 64);
            }
            for (int st = 0; st < 4; st++) {
                float a = expf(-6.2831853f * 3000.f / SR), x1 = 0.f, y1 = 0.f;
                for (int i = 0; i < SR * 3; i++) { float y = a * (y1 + sb[i] - x1); x1 = sb[i]; sb[i] = y1 = y; }
            }
            float hp = peak(sb + SR, 2 * SR);
            CHECK(hp < 0.00025f, "the pump's duck at full depth on a sine: %.1f dB above 3 kHz at its peak (a click would show)",
                  20.f * log10f(hp / 0.5f + 1e-12f));
        }
    }

    /* 6. the delay: when the echoes come, how they fade, the spiral bounded, the throw, the glide, idle again */
    {
        static fx_t fx; static fxp_t q; static float b[SR * 4];
        const float bpm = 120.f, inc = bpm / 60.f / (float)SR;          /* beats a sample */
        const int N = SR * 4, BURST = SR / 50;                        /* a 20 ms burst of 1 kHz */
        #define DSET(t, send, fb) do { fx_defaults(&q); q.sel[FXS_DTIME] = (t); q.k[FX_DSEND] = (send); q.k[FX_DFB] = (fb); \
            q.k[FX_DWOW] = 0.f; q.k[FX_DLOW] = 0.f; q.k[FX_DHIGH] = 0.f; q.k[FX_DLEVEL] = 30.f / 36.f; q.beat_inc = inc; \
            fx_init(&fx, SR); for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i]; } while (0)
        #define BURSTIN() do { memset(b, 0, sizeof b); for (int i = 0; i < BURST; i++) b[i] = 0.5f * sinf(6.2831853f * 1000.f * (float)i / SR); } while (0)
        #define RUN() do { for (int i = 0; i < N; i += 64) fx_process(&fx, &q, b + i, N - i < 64 ? N - i : 64); } while (0)
        /* the peak's place in a window: the first echo of a 1/4 at 120 BPM is 0.5 s after the burst */
        DSET(DLY_4, 1.f, 0.5f); BURSTIN(); RUN();
        int at = 0; float m1 = 0.f, m2 = 0.f;
        for (int i = SR / 4; i < 3 * SR / 4; i++) if (fabsf(b[i]) > m1) { m1 = fabsf(b[i]); at = i; }
        for (int i = 3 * SR / 4; i < 5 * SR / 4; i++) m2 = fmaxf(m2, fabsf(b[i]));
        float ms = (float)(at - BURST / 2) * 1000.f / SR;
        CHECK(fabsf(ms - 500.f) < 12.f && m1 > 0.35f && m1 < 0.6f, "delay 1/4 at 120 BPM: the first echo %.1f ms after the burst, peak %.2f (sent at 0.5)", ms, m1);
        CHECK(m2 > 0.4f * m1 && m2 < 0.7f * m1, "  feedback 55 %%: the second echo %.0f %% of the first", 100.f * m2 / m1);
        /* the low cut and high cut thin each repeat */
        DSET(DLY_4, 1.f, 0.9f); q.k[FX_DHIGH] = 0.8f; q.k[FX_DLOW] = 0.6f; fx.ks[FX_DHIGH] = 0.8f; fx.ks[FX_DLOW] = 0.6f; BURSTIN(); RUN();
        float e1 = 0.f, e4 = 0.f;
        for (int i = SR / 4; i < 3 * SR / 4; i++) e1 = fmaxf(e1, fabsf(b[i]));
        for (int i = 7 * SR / 4; i < 9 * SR / 4; i++) e4 = fmaxf(e4, fabsf(b[i]));
        CHECK(e4 < 0.5f * e1, "  feedback 99 %% with the cuts in: the 4th echo %.0f %% of the 1st, each repeat thinner", 100.f * e4 / e1);
        /* the spiral: full feedback on a loud buzz stays finite and under the tape's ceiling */
        DSET(DLY_8D, 1.f, 1.f);
        for (int i = 0; i < N; i++) b[i] = i < SR / 2 ? (float)((i * 7919 % 2000) / 1000.0 - 1.0) * 3.f : 0.f;
        RUN();
        int fin = 1; float pk = 0.f;
        for (int i = 0; i < N; i++) { if (!isfinite(b[i])) fin = 0; pk = fmaxf(pk, fabsf(b[i])); }
        float late = 0.f; for (int i = 3 * SR; i < N; i++) late = fmaxf(late, fabsf(b[i]));
        CHECK(fin && pk < 6.5f && late > 0.3f, "feedback 110 %%: a spiral, still going 2.5 s after the input stops (%.2f), bounded (peak %.2f)", late, pk);
        /* the throw: the send at 0, held open for the burst */
        DSET(DLY_4, 0.f, 0.3f); BURSTIN(); RUN();
        float none = 0.f; for (int i = SR / 4; i < N; i++) none = fmaxf(none, fabsf(b[i]));
        DSET(DLY_4, 0.f, 0.3f); BURSTIN(); q.throw_on = 1;
        for (int i = 0; i < N; i += 64) { if (i >= SR / 10) q.throw_on = 0; fx_process(&fx, &q, b + i, N - i < 64 ? N - i : 64); }
        float thrown = 0.f; for (int i = SR / 4; i < 3 * SR / 4; i++) thrown = fmaxf(thrown, fabsf(b[i]));
        CHECK(none < 1e-3f && thrown > 0.3f, "the throw: send at 0, no echo (%.4f); held for the burst, an echo of %.2f", none, thrown);
        /* the glide: 1/8 to 1/4, the delay moves over ~0.25 s, not at once */
        DSET(DLY_8, 0.5f, 0.f); for (int i = 0; i < N; i++) b[i] = 0.1f * sinf(6.2831853f * 220.f * (float)i / SR);
        for (int i = 0; i < SR / 2; i += 64) fx_process(&fx, &q, b + i, 64);
        float d0 = fx.dl_d; q.sel[FXS_DTIME] = DLY_4;
        for (int i = SR / 2; i < SR / 2 + SR / 10; i += 64) fx_process(&fx, &q, b + i, 64);
        float d1 = fx.dl_d;
        for (int i = SR / 2 + SR / 10; i < 3 * SR; i += 64) fx_process(&fx, &q, b + i, 64);
        CHECK(fabsf(d0 - 11025.f) < 2.f && d1 > d0 + 1000.f && d1 < 21000.f && fabsf(fx.dl_d - 22050.f) < 30.f,
              "a change of time glides: %.0f samples, %.0f after 0.1 s, %.0f at the end (1/8 to 1/4)", d0, d1, fx.dl_d);
        /* idle: the send at 0, the echoes gone, a whole line of silence: the delay stops running */
        DSET(DLY_4, 1.f, 0.4f); BURSTIN(); q.k[FX_DSEND] = 0.f;
        int idle_at = -1;
        for (int r = 0; r < 3; r++) {                                /* 12 s: the echoes 40 % of the one before, each 0.5 s */
            for (int i = 0; i < N; i += 64) {
                if (r == 0 && i == 64) fx.ks[FX_DSEND] = 0.f;
                fx_process(&fx, &q, b + i, N - i < 64 ? N - i : 64);
                if (idle_at < 0 && fx.dl_idle <= 0) idle_at = r * N + i;
            }
            memset(b, 0, sizeof b);
        }
        CHECK(idle_at > 0 && idle_at < 8 * SR, "the echoes died and a line's length of silence went by: idle %.1f s after the burst (nothing computed)", (float)idle_at / SR);
        /* too long for the line: 1/2 at 40 BPM is 3 s; it plays half of it */
        DSET(DLY_2, 1.f, 0.f); q.beat_inc = 40.f / 60.f / SR; BURSTIN(); RUN();
        CHECK(fx.dl_d < (float)FX_DL_N && fx.dl_d > 0.4f * SR, "1/2 at 40 BPM (3 s) does not fit the %.2f s line: %.2f s instead", (float)FX_DL_N / SR, fx.dl_d / SR);
        /* off: transparent again (the strip's own path unchanged) */
        fx_defaults(&q); fx_init(&fx, SR); for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i];
        for (int i = 0; i < SR; i++) b[i] = 0.3f * sinf(6.2831853f * 440.f * (float)i / SR);
        static float c[SR]; memcpy(c, b, sizeof c);
        for (int i = 0; i < SR; i += 64) fx_process(&fx, &q, b + i, 64);
        float dd = 0.f; for (int i = 0; i < SR; i++) dd = fmaxf(dd, fabsf(b[i] - c[i]));
        CHECK(dd < 1e-6f, "the delay and the hall off (their defaults): the strip passes the sound untouched (%.1e)", dd);
        /* the cost: the delay running against the strip without it */
        DSET(DLY_8D, 0.5f, 0.6f); q.k[FX_DWOW] = 0.3f; fx.ks[FX_DWOW] = 0.3f;
        for (int i = 0; i < N; i++) b[i] = 0.3f * sinf(6.2831853f * 110.f * (float)i / SR);
        clock_t t0 = clock();
        for (int r = 0; r < 20; r++) for (int i = 0; i < N; i += 64) fx_process(&fx, &q, b + i, N - i < 64 ? N - i : 64);
        double on = (double)(clock() - t0) / CLOCKS_PER_SEC * 1e9 / (20.0 * N);
        fx_defaults(&q); fx_init(&fx, SR); for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i];
        t0 = clock();
        for (int r = 0; r < 20; r++) for (int i = 0; i < N; i += 64) fx_process(&fx, &q, b + i, N - i < 64 ? N - i : 64);
        double off = (double)(clock() - t0) / CLOCKS_PER_SEC * 1e9 / (20.0 * N);
        printf("      the delay's cost on this machine: %.1f ns a sample (the strip idle: %.1f ns)\n", on - off, off);
    }

    /* 7. the hall: its decay against DECAY (ROOM and HALL), the pre-delay, the cuts, bounded flat out, the throw, its
     *    level, idle again, the cost */
    {
        static fx_t fx; static fxp_t q; static float b[SR * 16], d[SR * 16];
        static double E[SR * 16];
        #define HSET(size, T, send) do { fx_defaults(&q); q.sel[FXS_RSIZE] = (size); q.k[FX_RSEND] = (send); \
            q.k[FX_RDECAY] = logf((T) / 0.3f) / 3.68887945f; q.k[FX_RLEVEL] = 30.f / 36.f; q.k[FX_RLOW] = 0.f; \
            q.k[FX_RHIGH] = 0.f; q.k[FX_RPRE] = 0.f; fx_init(&fx, SR); for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i]; } while (0)
        #define HRUN(n) do { for (int i = 0; i < (n); i += 64) fx_process(&fx, &q, b + i, (n) - i < 64 ? (n) - i : 64); } while (0)
        #define NOISE(n, amp) do { unsigned rg = 12345u; for (int i = 0; i < (n); i++) { rg = rg * 1664525u + 1013904223u; \
            b[i] = ((float)(rg >> 8) / 16777216.f - 0.5f) * 3.464f * (amp); } } while (0)
        /* the decay time: 0.5 s of noise cut off, the tail's energy summed from the end (Schroeder), -5 to -25 dB, x 3 */
        float worst = 0.f; char line[160]; int pos = 0;
        for (int sz = REV_ROOM; sz <= REV_HALL; sz++)
            for (float T = 0.5f; T <= 8.1f; T *= 4.f) {
                int B = SR / 2, N = B + (int)(SR * (1.2f * T + 0.5f));
                HSET(sz, T, 1.f); memset(b, 0, sizeof b); NOISE(B, 0.3f); memcpy(d, b, sizeof d); HRUN(N);
                double acc = 0.0;
                for (int i = N - 1; i >= B; i--) { acc += (double)(b[i] - d[i]) * (b[i] - d[i]); E[i] = acc; }
                int i5 = -1, i25 = -1;
                for (int i = B; i < N; i++) { double dd = 10.0 * log10(E[i] / E[B] + 1e-30); if (i5 < 0 && dd <= -5.0) i5 = i; if (i25 < 0 && dd <= -25.0) i25 = i; }
                float t = i5 > 0 && i25 > i5 ? 3.f * (float)(i25 - i5) / SR : -1.f, err = fabsf(t / T - 1.f);
                if (!(t > 0.f) || err > worst) worst = t > 0.f ? err : 9.f;
                pos += snprintf(line + pos, sizeof line - pos, "%s %.1f s: %.2f; ", sz == REV_ROOM ? "room" : "hall", T, t);
            }
        CHECK(worst < 0.2f, "the hall fades in the time DECAY says (asked: measured) %swithin %.0f %%", line, 100.f * worst);
        /* the pre-delay: the tail's first sound 80 ms later at PRE fully up */
        int on0 = -1, on1 = -1, at = SR / 5;                         /* (a click once the send has opened) */
        for (int r = 0; r < 2; r++) {
            HSET(REV_HALL, 1.f, 1.f); q.k[FX_RPRE] = fx.ks[FX_RPRE] = (float)r;
            memset(b, 0, sizeof b); b[at] = 1.f; memcpy(d, b, sizeof d); HRUN(SR);
            float m = 0.f; for (int i = at + 1; i < SR; i++) m = fmaxf(m, fabsf(b[i] - d[i]));
            for (int i = at + 1; i < SR; i++) if (fabsf(b[i] - d[i]) > 0.05f * m) { if (r) on1 = i - at; else on0 = i - at; break; }
        }
        float pre = (float)(on1 - on0) * 1000.f / SR;
        CHECK(on0 > 0 && fabsf(pre - 80.f) < 2.f, "PRE-DELAY fully up: the tail starts %.1f ms later (asked 80; at 0 it starts after %.1f ms)", pre, on0 * 1000.f / SR);
        /* the cuts: LOW CUT on the way in keeps a 60 Hz tone out; HIGH CUT in the tail darkens it as it fades (a
         * 4 kHz tone's tail, 0.2 to 0.5 s after it stops) */
        double tl[2], th[2];
        for (int r = 0; r < 2; r++) {
            for (int w = 0; w < 2; w++) {
                float hz = w ? 4000.f : 60.f;
                HSET(REV_HALL, 2.f, 1.f);
                if (w) q.k[FX_RHIGH] = fx.ks[FX_RHIGH] = r ? 0.7f : 0.f; else q.k[FX_RLOW] = fx.ks[FX_RLOW] = r ? 0.6f : 0.f;
                memset(b, 0, sizeof b);
                for (int i = 0; i < SR; i++) b[i] = 0.3f * sinf(6.2831853f * hz * (float)i / SR);
                memcpy(d, b, sizeof d); HRUN(2 * SR);
                double e = 0.0;
                if (w) for (int i = SR + SR / 5; i < SR + SR / 2; i++) e += (double)b[i] * b[i];
                else for (int i = SR / 2; i < SR; i++) e += (double)(b[i] - d[i]) * (b[i] - d[i]);
                if (w) th[r] = e; else tl[r] = e;
            }
        }
        float lc = (float)(10.0 * log10(tl[1] / tl[0])), hc = (float)(10.0 * log10(th[1] / th[0]));
        CHECK(lc < -15.f && hc < -20.f, "LOW CUT at %.0f Hz: a 60 Hz tone's hall %.1f dB; HIGH CUT at %.0f Hz: a 4 kHz tail %.1f dB",
              fx_rlow_hz(0.6f), lc, fx_rhigh_hz(0.7f), hc);
        /* flat out: the longest decay, all of a loud buzz sent, 12 s: finite, the lines held by their soft ceiling */
        HSET(REV_HALL, 12.f, 1.f); q.k[FX_RLEVEL] = fx.ks[FX_RLEVEL] = 1.f;
        int fin = 1; float pk = 0.f, ph = 0.f;
        for (int r = 0; r < 12; r++) {
            for (int i = 0; i < SR; i++) { ph += 55.f / SR; if (ph >= 1.f) ph -= 1.f; b[i] = 3.f * (2.f * ph - 1.f); }
            HRUN(SR);
            for (int i = 0; i < SR; i++) { if (!isfinite(b[i])) fin = 0; pk = fmaxf(pk, fabsf(b[i])); }
        }
        CHECK(fin && pk <= 3.41f, "DECAY 12 s, send and level full, a 3.0 saw for 12 s: finite, peak %.2f (the limiter's 3.4)", pk);
        /* the throw: the send at 0, held open for a burst */
        HSET(REV_HALL, 1.f, 0.f); memset(b, 0, sizeof b); for (int i = 0; i < SR / 50; i++) b[i] = 0.5f * sinf(6.2831853f * 1000.f * (float)i / SR);
        memcpy(d, b, sizeof d); HRUN(SR);
        float none = 0.f; for (int i = 0; i < SR; i++) none = fmaxf(none, fabsf(b[i] - d[i]));
        HSET(REV_HALL, 1.f, 0.f); memset(b, 0, sizeof b); for (int i = 0; i < SR / 50; i++) b[i] = 0.5f * sinf(6.2831853f * 1000.f * (float)i / SR);
        memcpy(d, b, sizeof d); q.rthrow_on = 1;
        for (int i = 0; i < SR; i += 64) { if (i >= SR / 10) q.rthrow_on = 0; fx_process(&fx, &q, b + i, 64); }
        float thrown = 0.f; for (int i = SR / 10; i < SR; i++) thrown = fmaxf(thrown, fabsf(b[i] - d[i]));
        CHECK(none < 1e-4f && thrown > 0.02f, "the hall's throw: send at 0, no tail (%.5f); held for a burst, a tail of %.3f", none, thrown);
        /* its level: a held 110 Hz saw at the 303's level, the defaults (send 30 %%, level -3 dB) */
        fx_defaults(&q); q.sel[FXS_RSIZE] = REV_HALL; fx_init(&fx, SR); for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i];
        ph = 0.f; double sd = 0.0, sw = 0.0;
        for (int r = 0; r < 3; r++) {
            for (int i = 0; i < SR; i++) { ph += 110.f / SR; if (ph >= 1.f) ph -= 1.f; d[i] = b[i] = 2.f * ph - 1.f; }
            HRUN(SR);
            if (r) for (int i = 0; i < SR; i++) { sd += (double)d[i] * d[i]; sw += (double)(b[i] - d[i]) * (b[i] - d[i]); }
        }
        float lev = (float)(10.0 * log10(sw / sd));
        CHECK(lev > -18.f && lev < -6.f, "at its defaults (%.1f s, send %.0f %%, %+.1f dB) the hall sits %.1f dB under the dry", fx_rdecay_s(q.k[FX_RDECAY]),
              100.f * q.k[FX_RSEND], fx_rlevel_db(q.k[FX_RLEVEL]), lev);
        /* idle: the send at 0 after a burst, the tail gone: the hall stops running */
        HSET(REV_HALL, 2.f, 1.f); memset(b, 0, sizeof b); NOISE(SR / 10, 0.3f);
        int idle_at = -1;
        for (int r = 0; r < 12 && idle_at < 0; r++) {
            for (int i = 0; i < SR; i += 64) {
                if (r == 0 && i == SR / 10) q.k[FX_RSEND] = 0.f;
                fx_process(&fx, &q, b + i, 64);
                if (idle_at < 0 && r + i > 0 && fx.rv_idle <= 0) { idle_at = r * SR + i; break; }
            }
            memset(b, 0, sizeof b);
        }
        CHECK(idle_at > SR && idle_at < 8 * SR, "a 2 s hall faded out: idle %.1f s after the burst (nothing computed)", (float)idle_at / SR);
        /* the cost: the hall running (a hall, a beat of clicks into it) against the strip without it */
        HSET(REV_HALL, 2.f, 0.5f);
        for (int i = 0; i < SR * 4; i++) b[i] = (float)(i % 5512 < 30) * 0.5f;
        clock_t t0 = clock();
        for (int r = 0; r < 10; r++) HRUN(SR * 4);
        double on = (double)(clock() - t0) / CLOCKS_PER_SEC * 1e9 / (10.0 * SR * 4);
        fx_defaults(&q); fx_init(&fx, SR); for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i];
        for (int i = 0; i < SR * 4; i++) b[i] = (float)(i % 5512 < 30) * 0.5f;
        t0 = clock();
        for (int r = 0; r < 10; r++) HRUN(SR * 4);
        double off = (double)(clock() - t0) / CLOCKS_PER_SEC * 1e9 / (10.0 * SR * 4);
        printf("      the hall's cost on this machine: %.1f ns a sample (the strip idle: %.1f ns)\n", on - off, off);
    }

    /* 7b. the bypass (ARP): the inserts, the compressor and the pump out, the 303 dry, in step, with no click; the
     * delay's and the hall's tails ring on, they take nothing more but a throw; the output level and the limiter stay */
    {
        static fx_t fx; static fxp_t q; static float in[SR], b[SR], w[SR];
        #define BPSET() do { fx_defaults(&q); fx_init(&fx, SR); } while (0)
        #define BPRUN(x, n) do { for (int i = 0; i < (n); i += 64) fx_process(&fx, &q, (x) + i, (n) - i < 64 ? (n) - i : 64); } while (0)
        /* the 303 itself, dry, as the input */
        setup(&A, &F, 0); acid1_button(&A, B_PLAY, 1, 0); acid1_button(&A, B_PLAY, 0, 1); render(&A, in, SR);
        /* everything on and hard: the RAT, the BX, the crusher, the DJ filter, the phaser, the compressor, the pump.
         * Bypassed from the first sample (the fade is tested below), so the limiter never moved */
        #define HARD(os) do { BPSET(); q.run = 1; q.beat_inc = 2.f / SR; \
            if (os) { q.pedal = PEDAL_RAT; q.k[FX_DRIVE] = 1.f; q.k[FX_GAIN] = .7f; q.k[FX_TILT] = .8f; } \
            q.k[FX_BITS] = .5f; q.k[FX_RATE] = .3f; q.k[FX_DJF] = .2f; q.k[FX_DJRES] = .6f; q.sel[FXS_MOD] = MOD_PHASER; \
            q.k[FX_COMP] = .8f; q.sel[FXS_PUMP] = PUMP_4; q.k[FX_PUMPAMT] = 1.f; \
            for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i]; } while (0)
        for (int os = 1; os >= 0; os--) {
            HARD(os); memcpy(w, in, sizeof w); BPRUN(w, SR);              /* the effects in */
            HARD(os); q.bypass = 1; fx.byp = 1.f; memcpy(b, in, sizeof b); BPRUN(b, SR);   /* out */
            int lat = os ? FX_LAT : 0;
            float off = 0.f, dw = 0.f;
            for (int i = lat; i < SR; i++) { off = fmaxf(off, fabsf(b[i] - in[i - lat])); dw = fmaxf(dw, fabsf(w[i] - in[i - lat])); }
            CHECK(off == 0.f && dw > 0.5f, "bypassed%s: the 303 itself, %d samples late (the 4x part's delay), sample for sample "
                  "(differs by %.1e; with the effects in, by %.2f)", os ? ", the RAT and the BX on" : ", no 4x part", lat, off, dw);
            CHECK(q.m_rat == 0.f && q.m_bx == 0.f && q.m_comp == 0.f && q.m_pump == 0.f,
                  "  its meters stay down: RAT %.2f, BX %.2f, compressor %.2f dB, pump %.2f dB", q.m_rat, q.m_bx, q.m_comp, q.m_pump);
        }
        #undef HARD
        /* the 4x part's delay is FX_LAT: the BX's gain a hair up runs it, all but transparent; where does it line up? */
        BPSET(); q.k[FX_GAIN] = .003f; for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i];
        memcpy(w, in, sizeof w); BPRUN(w, SR);
        int best = -1; double be = 1e30;
        for (int L = 0; L < 40; L++) { double e = 0; for (int i = SR / 10; i < SR; i++) { double d = w[i] - in[i - L]; e += d * d; } if (e < be) { be = e; best = L; } }
        CHECK(best == FX_LAT, "the 4x part lines up %d samples late (FX_LAT %d): the dry is delayed by the same", best, FX_LAT);
        /* no click: a 110 Hz sine through a DJ high-pass (wet: small and turned round), out at 0.25 s and in at 0.5 s */
        BPSET(); q.k[FX_DJF] = .75f; for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i];
        for (int i = 0; i < SR; i++) b[i] = sinf(6.2831853f * 110.f * (float)i / SR);
        memcpy(in, b, sizeof in);
        for (int i = 0; i < SR; i += 64) { q.bypass = i >= SR / 4 && i < SR / 2; fx_process(&fx, &q, b + i, SR - i < 64 ? SR - i : 64); }
        float st = 0.f, tr = 0.f, hard = 0.f;
        for (int i = 1; i < SR; i++) {
            float dd = fabsf(b[i] - b[i - 1]);
            int fade = (i >= SR / 4 && i < SR / 4 + SR / 50) || (i >= SR / 2 && i < SR / 2 + SR / 50);
            if (fade) tr = fmaxf(tr, dd); else if (i > SR / 10) st = fmaxf(st, dd);
        }
        for (int i = SR / 4 - 2000; i < SR / 4; i++) hard = fmaxf(hard, fabsf(in[i] - b[i]));   /* a cut's jump, at worst */
        CHECK(tr < 1.3f * st, "out and back in without a click: the largest step in the fades %.4f, in the sound %.4f "
              "(a hard switch could jump %.2f)", tr, st, hard);
        /* the tails ring on, the sends close, a throw still opens them: a 1/8 delay at 120 BPM, no feedback */
        for (int r = 0; r < 2; r++) {
            BPSET(); q.sel[FXS_DTIME] = DLY_8; q.k[FX_DSEND] = .5f; q.k[FX_DFB] = 0.f; q.k[FX_DWOW] = 0.f;
            q.k[FX_DLOW] = 0.f; q.k[FX_DHIGH] = 0.f; q.beat_inc = 2.f / SR;
            for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i];
            memset(r ? b : w, 0, sizeof b);
            float *x = r ? b : w;
            for (int k = 0; k < 3; k++)                                  /* bursts at 0, 0.4 and 0.7 s */
                for (int i = 0; i < SR / 20; i++) x[k == 0 ? i : k == 1 ? 2 * SR / 5 + i : 7 * SR / 10 + i] = 0.5f * sinf(6.2831853f * 1000.f * (float)i / SR);
            for (int i = 0; i < SR; i += 64) {
                if (r) { q.bypass = i >= SR / 10; q.throw_on = i >= 7 * SR / 10 && i < 3 * SR / 4; }
                fx_process(&fx, &q, x + i, SR - i < 64 ? SR - i : 64);
            }
        }
        double e1w = 0, e1b = 0, e2w = 0, e2b = 0, e3b = 0;                /* each burst's echo, 0.25 s after it */
        for (int i = SR / 4; i < SR / 4 + SR / 20; i++) { e1w += (double)w[i] * w[i]; e1b += (double)b[i] * b[i]; }
        for (int i = 13 * SR / 20; i < 7 * SR / 10; i++) { e2w += (double)w[i] * w[i]; e2b += (double)b[i] * b[i]; }
        for (int i = 19 * SR / 20; i < SR; i++) e3b += (double)b[i] * b[i];
        CHECK(fabs(10 * log10(e1b / e1w)) < 0.5 && 10 * log10(e2b / e2w + 1e-30) < -60.0 && 10 * log10(e3b / e1w) > -3.0,
              "the delay bypassed after a note: its echo rings on (%+.2f dB); a note while bypassed sends none (%.0f dB); a throw "
              "sends one (%+.1f dB)", 10 * log10(e1b / e1w), 10 * log10(e2b / e2w + 1e-30), 10 * log10(e3b / e1w));
        /* the hall the same: a tail started before the bypass carries on */
        for (int r = 0; r < 2; r++) {
            BPSET(); q.sel[FXS_RSIZE] = REV_HALL; q.k[FX_RSEND] = 1.f; for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i];
            float *x = r ? b : w;
            memset(x, 0, sizeof b);
            for (int i = 0; i < SR / 20; i++) x[i] = 0.5f * sinf(6.2831853f * 440.f * (float)i / SR);
            for (int i = 0; i < SR; i += 64) { q.bypass = r && i >= SR / 10; fx_process(&fx, &q, x + i, SR - i < 64 ? SR - i : 64); }
        }
        double tw = 0, tb = 0;
        for (int i = SR / 2; i < SR; i++) { tw += (double)w[i] * w[i]; tb += (double)b[i] * b[i]; }
        CHECK(fabs(10 * log10(tb / tw)) < 0.5, "the hall bypassed mid-tail: the tail rings on (%+.2f dB)", 10 * log10(tb / tw));
        /* the output level and the limiter stay: +12 dB and a hot input, bypassed, never past the ceiling */
        BPSET(); q.k[FX_OUT] = 1.f; q.bypass = 1; for (int i = 0; i < NFX; i++) fx.ks[i] = q.k[i];
        for (int i = 0; i < SR; i++) b[i] = 3.f * sinf(6.2831853f * 110.f * (float)i / SR);
        BPRUN(b, SR);
        float pk = 0.f; for (int i = 0; i < SR; i++) pk = fmaxf(pk, fabsf(b[i]));
        CHECK(pk <= 3.4001f && q.m_gr > 10.f, "bypassed, output +12 dB: the limiter holds it at %.2f (%.1f dB down)", pk, q.m_gr);
        #undef BPSET
        #undef BPRUN
    }

    /* 8. the cost */
    setup(&B, &F, 1); B.fx.pedal = PEDAL_RAT; B.fx.k[FX_DRIVE] = 1.f; B.fx.k[FX_GAIN] = .7f;
    acid1_button(&B, B_PLAY, 1, 0); acid1_button(&B, B_PLAY, 0, 1);
    clock_t t0 = clock();
    for (int r = 0; r < 10; r++) render(&B, wet, n);
    double us = (double)(clock() - t0) / CLOCKS_PER_SEC * 1e6 / (10.0 * n);
    setup(&A, &F, 0); acid1_button(&A, B_PLAY, 1, 0); acid1_button(&A, B_PLAY, 0, 1);
    t0 = clock();
    for (int r = 0; r < 10; r++) render(&A, dry, n);
    double us0 = (double)(clock() - t0) / CLOCKS_PER_SEC * 1e6 / (10.0 * n);
    printf("      cost on this machine: %.3f us a sample with the strip, %.3f without (%.0f %% more)\n", us, us0, 100 * (us / us0 - 1));

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
