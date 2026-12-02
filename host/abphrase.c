/* SPDX-License-Identifier: GPL-3.0-only */
/* one 2-bar phrase at 120 BPM, from a fresh ACID-1: bar 1 sweeps the cutoff c0 -> c1, bar 2 holds c1.
 * args: asym thump noise reso env decay c0 c1   (imperfections: 0 = off) -> float32 mono 48 kHz on stdout */
#include "acid1.h"
#include <stdio.h>
#include <stdlib.h>
static const int PN[16] = { 33, 33, 45, 33, -1, 36, 33, 40, 43, 33, 33, -1, 36, 45, 31, 33 };
static const int PS[16] = { 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0 };
int main(int argc, char **argv)
{
    static acid1_t A; static float buf[64];
    v303_quality_t q = { 4, 1, 1, 1, 8, 1 };
    float as = atof(argv[1]), th = atof(argv[2]), nz = atof(argv[3]);
    float reso = atof(argv[4]), env = atof(argv[5]), dec = atof(argv[6]), c0 = atof(argv[7]), c1 = atof(argv[8]);
    acid1_init(&A, 48000, &q); A.no_preview = 1;
    for (int s = 0; s < 16; s++) {
        A.step[s].flags = PN[s] < 0 ? 0 : (uint8_t)(ST_NOTE | (PS[s] ? ST_SLIDE : 0));
        A.step[s].pitch = (uint8_t)(PN[s] < 0 ? 36 : PN[s]);
    }
    /* the pairs a little unequal, each its own way (fixed: one machine) */
    static const float AS[4] = { 1.0f, -0.7f, 0.85f, -0.55f };
    for (int i = 0; i < 4; i++) A.voice.asym[i] = as * AS[i];
    A.voice.thump = th; A.voice.noise = nz;
    acid1_set_tempo(&A, 120.f);
    acid1_set_knob(&A, KN_RESO, reso); acid1_set_knob(&A, KN_ENVMOD, env); acid1_set_knob(&A, KN_DECAY, dec);
    acid1_set_knob(&A, KN_ACCENT, 0.5f); acid1_set_knob(&A, KN_CUTOFF, c0);
    acid1_button(&A, B_PLAY, 1, 0); acid1_button(&A, B_PLAY, 0, 1);
    long N = 4L * 48000, bar = 2L * 48000;
    for (long n = 0; n < N; n += 64) {
        float c = n < bar ? c0 + (c1 - c0) * (float)n / (float)bar : c1;
        A.kv[KN_CUTOFF] = c;
        acid1_render(&A, buf, 64); fwrite(buf, 4, 64, stdout);
    }
    return 0;
}
