/* SPDX-License-Identifier: GPL-3.0-only
 * Where the 303 voice's time goes on this computer, part by part, at the FM-1's quality (2x, the lean filter),
 * with the same hooks the FM-1 shows while SAVE is held (built with -DV303_PROF). The readings' own cost is
 * measured and taken off; the sum is checked against the voice timed with the hooks off.
 * build/vprof [seconds] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "acid1.h"
#if defined(__x86_64__) || defined(__i386__)
#include <x86intrin.h>
uint32_t v303_prof_clock(void) { return (uint32_t)__rdtsc(); }
#else
uint32_t v303_prof_clock(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 1000000000ull + t.tv_nsec); }
#endif

static acid1_t A;
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }

static void setup(void)
{
    static const v303_quality_t Q = { 2, 1, 1, 1, 8, 1 };      /* the FM-1's */
    acid1_init(&A, 44100.f, &Q); A.no_preview = 1;
    for (int s = 0; s < SEQ_STEPS; s++) {                     /* a busy line: notes, accents, slides */
        A.step[s].flags = ST_NOTE | (s % 3 == 0 ? ST_ACC : 0) | (s % 5 == 2 ? ST_SLIDE : 0);
        A.step[s].pitch = (uint8_t)(36 + (s * 7) % 13);
    }
    A.kv[KN_RESO] = 0.85f; A.kv[KN_ENVMOD] = 0.7f; A.kv[KN_ACCENT] = 0.8f;
    acid1_button(&A, B_PLAY, 1, 100); acid1_button(&A, B_PLAY, 0, 130);
}

int main(int argc, char **argv)
{
    double secs = argc > 1 ? atof(argv[1]) : 20.0;
    long blocks = (long)(secs * 44100.0 / 64.0);
    float buf[64];
    /* the voice alone, hooks off: the reference */
    setup();
    v303_prof_on = 0;
    double t0 = now_s();
    for (long b = 0; b < blocks; b++) acid1_render(&A, buf, 64);
    double off_ns = (now_s() - t0) * 1e9 / (double)(blocks * 64);
    /* hooks on */
    setup();
    memset((void *)v303_prof_t, 0, sizeof v303_prof_t); memset((void *)v303_prof_n, 0, sizeof v303_prof_n);
    v303_prof_on = 1;
    uint32_t c0 = v303_prof_clock(); t0 = now_s();
    for (long b = 0; b < blocks; b++) { v303_prof_calibrate(); acid1_render(&A, buf, 64); }
    double wall = now_s() - t0; uint32_t c1 = v303_prof_clock();
    double tick_ns = wall * 1e9 / (double)(uint32_t)(c1 - c0);      /* the clock's tick, in ns */
    double lap = (double)v303_prof_t[V303_PR_CAL] / (double)v303_prof_n[V303_PR_CAL];
    static const char *const NAME[V303_PR_CAL] = { "envelopes, VCA", "control rate", "oscillator", "ladder (Newton)",
                                                   "saturation", "decimator FIR", "output stage" };
    double part[V303_PR_CAL], sum = 0.0, nsamp = (double)(blocks * 64);
    for (int s = 0; s < V303_PR_CAL; s++) {
        double c = (double)v303_prof_t[s] - lap * (double)v303_prof_n[s];
        part[s] = (c > 0.0 ? c : 0.0) * tick_ns / nsamp;
        sum += part[s];
    }
    printf("the voice alone, hooks off: %.1f ns a sample (%.1f %% of a sample's time at 44.1 kHz)\n", off_ns, off_ns / 22675.7 * 100.0);
    printf("a reading costs %.1f ticks (%.2f ns); %u readings a sample\n", lap, lap * tick_ns, (unsigned)(v303_prof_n[V303_PR_ENV] ? (double)(v303_prof_n[V303_PR_ENV] + v303_prof_n[V303_PR_CTL] + v303_prof_n[V303_PR_OSC] + v303_prof_n[V303_PR_LADDER] + v303_prof_n[V303_PR_SAT] + v303_prof_n[V303_PR_FIR] + v303_prof_n[V303_PR_OUT]) / nsamp + 0.5 : 0));
    for (int s = 0; s < V303_PR_CAL; s++)
        printf("  %-16s %6.1f ns a sample  %5.1f %%\n", NAME[s], part[s], part[s] / sum * 100.0);
    printf("  %-16s %6.1f ns a sample (hooks off: %.1f; the rest of acid1_render is in the difference)\n", "sum", sum, off_ns);
    return 0;
}
