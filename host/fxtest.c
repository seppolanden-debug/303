/* SPDX-License-Identifier: GPL-3.0-only */
/* The channel strip (fx.c) on the desktop:
 *   fxtest            checks: transparent when off, the RAT's filter corners and gain against its circuit, bounded
 *                     and finite when driven flat out, levels, the cost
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
            for (int i = 0; i < NFX; i++) A.fx.k[i] = S[s][1 + i];
            render(&A, all + (size_t)s * n, n);
        }
        wav(argv[2], all, n * ns, 0.25f);
        printf("%d settings, %d bars each: %s\n", ns, 4, argv[2]);
        return 0;
    }

    /* 1. off, the trim at 0 dB, flat: the 303 through unchanged, 24 samples late */
    setup(&A, &F, 0); setup(&B, &F, 1);
    acid1_button(&A, B_PLAY, 1, 0); acid1_button(&A, B_PLAY, 0, 1);
    acid1_button(&B, B_PLAY, 1, 0); acid1_button(&B, B_PLAY, 0, 1);
    render(&A, dry, n); render(&B, wet, n);
    double e = 0, s = 0;
    for (int i = SR; i < n; i++) { double d = wet[i] - dry[i - 24]; e += d * d; s += (double)dry[i - 24] * dry[i - 24]; }
    double err_db = 10 * log10(e / s);
    CHECK(err_db < -30, "off: the 303 through the strip differs by %.1f dB (the FIR's top-end roll-off), peak %.2f vs %.2f",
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

    /* 3. driven flat out: finite, bounded, the meters awake */
    setup(&B, &F, 1); B.fx.pedal = PEDAL_RAT;
    for (int i = 0; i < NFX; i++) B.fx.k[i] = 1.f;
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

    /* 5. the cost */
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
