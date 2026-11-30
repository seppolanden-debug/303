/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1 on the desktop: scripted key presses, button presses and knob turns drive the same code the
 * firmware will run; audio goes to a WAV, the key lights are printed as text.
 *   sim verify            program the pattern through the keys and directly; the two renders must match
 *   sim demo OUT.wav      program it through the keys, play 16 bars with knob moves, write the audio */
#include "acid1.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

#define SR 44100
#define BLK 32

typedef struct { uint32_t ms; char kind; int id, val; } ev_t;   /* kind: k key, b button, e encoder */
static ev_t evq[4096]; static int nev;
static void ev(uint32_t ms, char kind, int id, int val) { evq[nev++] = (ev_t){ ms, kind, id, val }; }
static int ev_cmp(const void *x, const void *y)
{
    const ev_t *a = x, *b = y;
    return a->ms < b->ms ? -1 : a->ms > b->ms ? 1 : (int)(a - b);
}

/* the pattern (acid303.py's, accents on/off as on a 303) */
static const int PN[16] = { 33, 33, 33, 45, -1, 36, 40, 33, 33, 45, 43, -1, 40, 36, 33, 33 };
static const int PA[16] = { 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 0, 1 };
static const int PS[16] = { 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0 };

/* program it through the keys, step mode: taps for the state, hold + TUNING for the pitch */
static uint32_t program_by_keys(uint32_t t)
{
    for (int s = 0; s < 16; s++) {
        if (PN[s] < 0) continue;
        int key = acid1_white_key(s);
        int taps = PA[s] && PS[s] ? 4 : PS[s] ? 3 : PA[s] ? 2 : 1;
        for (int i = 0; i < taps; i++) { ev(t, 'k', key, 1); ev(t + 40, 'k', key, 0); t += 80; }
        if (PN[s] != 36) {                                    /* hold + TUNING only when the pitch must change */
            ev(t, 'k', key, 1);
            ev(t + 30, 'e', KN_TUNING, PN[s] - 36);
            ev(t + 60, 'k', key, 0);
            t += 100;
        }
    }
    return t;
}

static void print_leds(const acid1_t *a, uint32_t ms, const char *what)
{
    uint8_t kl[27], bl[NB];
    acid1_leds(a, ms, kl, bl);
    char row[17];
    for (int s = 0; s < 16; s++) { uint8_t l = kl[acid1_white_key(s)]; row[s] = l == LED_FULL ? 'O' : l == LED_GLOW ? 'o' : l == LED_BACK ? ',' : '.'; }
    row[16] = 0;
    printf("  %6u ms  steps [%s]  PLAY %s  step %2d  bpm %.0f  cutoff %.3f  %s\n", ms, row,
           bl[B_PLAY] == LED_FULL ? "lit" : "   ", a->running ? a->pos + 1 : 0, a->bpm, a->kv[KN_CUTOFF], what);
}

static void wav_write(const char *path, const float *x, int n)
{
    FILE *f = fopen(path, "wb");
    float pk = 1e-9f; for (int i = 0; i < n; i++) if (fabsf(x[i]) > pk) pk = fabsf(x[i]);
    int32_t d = n * 2, r = SR, br = SR * 2, sz = 36 + d; int16_t one = 1, bits = 16, ba = 2;
    fwrite("RIFF", 1, 4, f); fwrite(&sz, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    int32_t fl = 16; fwrite(&fl, 4, 1, f); fwrite(&one, 2, 1, f); fwrite(&one, 2, 1, f);
    fwrite(&r, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&d, 4, 1, f);
    for (int i = 0; i < n; i++) { int16_t s = (int16_t)lrintf(x[i] / pk * 0.89f * 32767.f); fwrite(&s, 2, 1, f); }
    fclose(f);
}

/* run the queued events against an instrument for `seconds`, the audio into out */
static int run(acid1_t *a, float *out, double seconds, const uint32_t *snap_ms, int nsnap, const char **snap_what)
{
    qsort(evq, (size_t)nev, sizeof evq[0], ev_cmp);
    int n = (int)(seconds * SR) / BLK * BLK, e = 0, sn = 0;
    for (int i = 0; i < n; i += BLK) {
        uint32_t ms = (uint32_t)((double)i * 1000.0 / SR);
        while (e < nev && evq[e].ms <= ms) {
            const ev_t *v = &evq[e++];
            if (v->kind == 'k') acid1_key(a, v->id, v->val, v->ms);
            else if (v->kind == 'b') acid1_button(a, v->id, v->val, v->ms);
            else acid1_encoder(a, v->id, v->val, v->ms);
        }
        while (sn < nsnap && snap_ms[sn] <= ms) { print_leds(a, ms, snap_what[sn]); sn++; }
        acid1_render(a, out + i, BLK);
    }
    return n;
}

int main(int argc, char **argv)
{
    v303_quality_t q = { 4, 1, 1, 1, 8, 1 };                   /* lean 4x */
    static acid1_t A, B;
    if (argc > 1 && !strcmp(argv[1], "verify")) {
        /* 1: through the keys */
        nev = 0;
        uint32_t t = program_by_keys(200);
        uint32_t start = t + 200;
        ev(start, 'b', B_PLAY, 1); ev(start + 30, 'b', B_PLAY, 0);
        acid1_init(&A, SR, &q);
        A.no_preview = 1;
        double secs = start / 1000.0 + 0.05 + 8 * 16 * 60.0 / 138 / 4;
        float *xa = calloc((size_t)(secs * SR) + BLK, sizeof(float)), *xb = calloc((size_t)(secs * SR) + BLK, sizeof(float));
        uint32_t snaps[] = { start - 10 };
        const char *what[] = { "programmed through the keys" };
        int n = run(&A, xa, secs, snaps, 1, what);
        /* 2: the same steps written directly, PLAY at the same moment */
        nev = 0;
        acid1_init(&B, SR, &q);
        for (int s = 0; s < 16; s++)
            if (PN[s] >= 0) { B.step[s].pitch = (uint8_t)PN[s]; B.step[s].flags = (uint8_t)(ST_NOTE | (PA[s] ? ST_ACC : 0) | (PS[s] ? ST_SLIDE : 0)); }
        ev(start, 'b', B_PLAY, 1); ev(start + 30, 'b', B_PLAY, 0);
        run(&B, xb, secs, 0, 0, 0);
        int same = 1; for (int s = 0; s < 16; s++) same &= A.step[s].flags == B.step[s].flags && (!(A.step[s].flags & ST_NOTE) || A.step[s].pitch == B.step[s].pitch);
        double md = 0; for (int i = 0; i < n; i++) { double d = fabs((double)xa[i] - (double)xb[i]); if (d > md) md = d; }
        for (int s = 0; s < 16; s++) if (A.step[s].flags != B.step[s].flags || ((A.step[s].flags & ST_NOTE) && A.step[s].pitch != B.step[s].pitch))
            printf("  step %2d: keys flags %d pitch %d | written flags %d pitch %d\n", s + 1, A.step[s].flags, A.step[s].pitch, B.step[s].flags, B.step[s].pitch);
        printf("pattern entered through the keys matches the written one: %s\n", same ? "yes" : "NO");
        printf("audio, keys vs written: max difference %.3g (%d samples)\n", md, n);
        return (same && md == 0.0) ? 0 : 1;
    }
    const char *out = argc > 2 ? argv[2] : "acid1_demo.wav";
    nev = 0;
    uint32_t t = program_by_keys(200), start = t + 200;
    double bar = 16 * 60.0 / 138 / 4 * 1000.0;
    ev(start, 'b', B_PLAY, 1); ev(start + 30, 'b', B_PLAY, 0);
    /* bars 3-4: the cutoff down slowly (fine clicks), then back up with a fast flick */
    uint32_t b3 = start + (uint32_t)(2 * bar);
    for (int i = 0; i < 24; i++) ev(b3 + (uint32_t)i * 140, 'e', KN_CUTOFF, -1);   /* ~7 clicks a second: slow */
    for (int i = 0; i < 12; i++) ev(b3 + (uint32_t)bar + (uint32_t)i * 12, 'e', KN_CUTOFF, +1);
    /* bar 6: knob speed up, then the same flick moves much further */
    uint32_t b6 = start + (uint32_t)(5 * bar);
    ev(b6, 'e', KN_SPEED, +8);
    for (int i = 0; i < 12; i++) ev(b6 + 100 + (uint32_t)i * 12, 'e', KN_CUTOFF, +1);
    for (int i = 0; i < 4; i++) ev(b6 + (uint32_t)(bar / 2) + (uint32_t)i * 12, 'e', KN_CUTOFF, -1);
    ev(b6 + (uint32_t)bar, 'e', KN_SPEED, -8);                 /* knob speed back to normal */
    /* bars 9-12: square wave; envelope up */
    uint32_t b9 = start + (uint32_t)(8 * bar);
    ev(b9, 'b', BTN_WAVE, 1); ev(b9 + 30, 'b', BTN_WAVE, 0);
    for (int i = 0; i < 20; i++) ev(b9 + 200 + (uint32_t)i * 110, 'e', KN_ENVMOD, +1);
    uint32_t b13 = start + (uint32_t)(12 * bar);
    ev(b13, 'b', BTN_WAVE, 1); ev(b13 + 30, 'b', BTN_WAVE, 0);
    /* bar 14: hold PLAY and turn a knob: the tempo, 138 -> 144 */
    uint32_t b14 = start + (uint32_t)(13 * bar);
    ev(b14, 'b', B_PLAY, 1); ev(b14 + 100, 'e', KN_DECAY, +6); ev(b14 + 300, 'b', B_PLAY, 0);
    double secs = (start + 16 * bar) / 1000.0 + 0.5;
    float *x = calloc((size_t)(secs * SR) + BLK, sizeof(float));
    acid1_init(&A, SR, &q);
    uint32_t snaps[] = { start - 10, start + 20, start + (uint32_t)(bar / 4) + 20, b3 + (uint32_t)bar - 5, b3 + (uint32_t)bar + 400,
                         b6 + (uint32_t)(bar / 2) + 300, b9 + 100, b14 + 400 };
    const char *what[] = { "stopped, pattern in", "playing, step 1", "playing, step 5", "after a slow turn down (24 clicks)",
                           "after the fast flick (12 clicks)", "knob speed up: 12 fast clicks up, 4 down", "square on", "tempo nudged with PLAY held" };
    clock_t c0 = clock();
    int n = run(&A, x, secs, snaps, 8, what);
    double cpu = (double)(clock() - c0) / CLOCKS_PER_SEC;
    wav_write(out, x + (size_t)(start / 1000.0 * SR), n - (int)(start / 1000.0 * SR));
    printf("wrote %s: %.1f s of audio, %.0f ns a sample for the whole instrument\n", out, (n - start / 1000.0 * SR) / SR, cpu * 1e9 / n);
    return 0;
}
