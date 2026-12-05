/* SPDX-License-Identifier: GPL-3.0-only
 * The voice's null test: did a change to the 303's code change its sound?
 *   build/vnull out.f32           render the scenes below, as the FM-1 renders them (2x, the lean filter, the
 *                                 FM-1's own maths with -Ifirmware/include, no fused multiply-add)
 *   build/vnull --dry out.f32     the same without the voice's output stage, whose sub-audio filters turn any
 *                                 rounding upstream into their own noise below 20 Hz (see cmp)
 *   build/vnull --cmp a.f32 b.f32 compare two renders: the largest difference and the difference's level
 * A change that only reorders work gives identical samples; one that rounds differently (a reciprocal multiplied
 * instead of a division) gives a difference far below hearing. Each scene runs 20 s through acid1 itself: a busy
 * line (notes, accents, slides), saw and square, the resonance from 0 to full, the cutoff and the env mod swept,
 * the decay short and long, and the character (the pairs unequal) up. */
#include <stdio.h>
#include <stdlib.h>
#include "acid1.h"

double sqrt(double);                                         /* (libm: this file leaves <math.h> to the core) */
double log10(double);

#define SCENES 6
#define SECS 20

static acid1_t A;
static int dry;                                               /* --dry: without the output stage (V303_M_OUT) */

static void scene(int k)
{
    static const v303_quality_t Q = { 2, 1, 1, 1, 8, 1 };      /* the FM-1's */
    acid1_init(&A, 44100.f, &Q);
    A.no_preview = 1;
    if (dry)
        A.p.meas &= ~V303_M_OUT;
    for (int s = 0; s < SEQ_STEPS; s++) {
        A.step[s].flags = ST_NOTE | (s % 3 == 0 ? ST_ACC : 0) | (s % 5 == 2 ? ST_SLIDE : 0);
        A.step[s].pitch = (uint8_t)(24 + (s * 7 + k * 5) % 25);
    }
    A.kv[KN_RESO] = k == 2 ? 1.f : k == 3 ? 0.f : 0.85f;
    A.kv[KN_ENVMOD] = 0.7f;
    A.kv[KN_ACCENT] = k == 4 ? 1.f : 0.8f;
    A.kv[KN_DECAY] = k == 5 ? 0.1f : 0.75f;
    if (k & 1) {                                              /* square */
        acid1_button(&A, BTN_WAVE, 1, 10);
        acid1_button(&A, BTN_WAVE, 0, 40);
    }
    if (k == 4)
        A.character = 1.f;                                    /* the pairs unequal: stage() with a != 0 */
    acid1_button(&A, B_PLAY, 1, 100);
    acid1_button(&A, B_PLAY, 0, 130);
}

static int render(const char *path)
{
    FILE *f = fopen(path, "wb");
    float buf[64];
    if (!f)
        return 1;
    for (int k = 0; k < SCENES; k++) {
        long blocks = SECS * 44100L / 64, b;
        double ss = 0.0;
        scene(k);
        for (b = 0; b < blocks; b++) {
            float t = (float)b / (float)blocks;
            A.kv[KN_CUTOFF] = 0.5f + 0.48f * (t < 0.5f ? 2.f * t - 0.5f : 1.5f - 2.f * t);   /* down and up */
            if (k == 0)
                A.kv[KN_ENVMOD] = t;
            if (k == 2)
                A.kv[KN_RESO] = t < 0.5f ? 1.f : 2.f - 2.f * t;
            acid1_render(&A, buf, 64);
            for (int i = 0; i < 64; i++)
                ss += (double)buf[i] * buf[i];
            fwrite(buf, sizeof buf, 1, f);
        }
        printf("scene %d: rms %.4f%s\n", k, sqrt(ss / (double)(blocks * 64)), A.p.square ? " (square)" : "");
    }
    fclose(f);
    return 0;
}

/* the voice's output stage (a 7.5 Hz notch, a 14 Hz all-pass, a 24 Hz high-pass) is float with its poles next to
 * 1: any change upstream, even a rounding, changes its rounding noise below 20 Hz, about -60 dB (5 Dec 2026). So
 * the difference is also given above 20 Hz, through a 4th-order Butterworth high-pass in double: that is the
 * part that can be heard. */
typedef struct { double b0, b1, b2, a1, a2, x1, x2, y1, y2; } bq_t;
static void bq_hp(bq_t *q, double fc, double qf)
{
    double w = 2.0 * 3.141592653589793 * fc / 44100.0, c = 1.0 - w * w / 2.0 + w * w * w * w / 24.0, sn = w - w * w * w / 6.0;
    double al = sn / (2.0 * qf), a0 = 1.0 + al;
    q->b0 = (1.0 + c) / 2.0 / a0; q->b1 = -(1.0 + c) / a0; q->b2 = q->b0;
    q->a1 = -2.0 * c / a0; q->a2 = (1.0 - al) / a0;
    q->x1 = q->x2 = q->y1 = q->y2 = 0.0;
}
static double bq_run(bq_t *q, double x)
{
    double y = q->b0 * x + q->b1 * q->x1 + q->b2 * q->x2 - q->a1 * q->y1 - q->a2 * q->y2;
    q->x2 = q->x1; q->x1 = x; q->y2 = q->y1; q->y1 = y;
    return y;
}

static int cmp(const char *pa, const char *pb)
{
    FILE *fa = fopen(pa, "rb"), *fb = fopen(pb, "rb");
    float a[64], b[64];
    double se = 0.0, ss = 0.0, sh = 0.0, mx = 0.0;
    long n = 0, same = 0;
    bq_t h1, h2;
    bq_hp(&h1, 20.0, 0.5411961);                           /* Butterworth, 4th order: Q 0.541 and 1.307 */
    bq_hp(&h2, 20.0, 1.3065630);
    if (!fa || !fb)
        return 1;
    while (fread(a, sizeof a, 1, fa) == 1 && fread(b, sizeof b, 1, fb) == 1)
        for (int i = 0; i < 64; i++, n++) {
            double d = (double)a[i] - (double)b[i], dh = bq_run(&h2, bq_run(&h1, d));
            se += d * d;
            sh += dh * dh;
            ss += (double)a[i] * a[i];
            if (d < 0)
                d = -d;
            if (d > mx)
                mx = d;
            same += a[i] == b[i];
        }
    fclose(fa);
    fclose(fb);
    if (!n)
        return 1;
    if (se == 0.0)
        printf("identical: %ld samples\n", n);
    else
        printf("differ: largest %.3g; the difference at %.1f dB of the signal, above 20 Hz %.1f dB; %.1f %% of samples "
               "equal\n", mx, 10.0 * log10(se / ss), 10.0 * log10(sh / ss + 1e-300), 100.0 * (double)same / (double)n);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 4 && argv[1][0] == '-' && argv[1][1] == '-' && argv[1][2] == 'c')
        return cmp(argv[2], argv[3]);
    if (argc == 2)
        return render(argv[1]);
    if (argc == 3 && argv[1][0] == '-' && argv[1][1] == '-' && argv[1][2] == 'd') {
        dry = 1;
        return render(argv[2]);
    }
    fprintf(stderr, "usage: vnull out.f32 | vnull --cmp a.f32 b.f32\n");
    return 2;
}
