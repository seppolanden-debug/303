/* SPDX-License-Identifier: GPL-3.0-only */
/* saw vs square through the whole instrument: the pattern written directly, 8 bars, raw float out */
#include "acid1.h"
#include <stdio.h>
#include <stdlib.h>
static const int PN[16] = { 33, 33, 33, 45, -1, 36, 40, 33, 33, 45, 43, -1, 40, 36, 33, 33 };
static const int PA[16] = { 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 0, 1 };
static const int PS[16] = { 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0 };
int main(int argc, char **argv)
{   /* usage: wavetest SQUARE(0/1) MEAS RESONANCE ENVMOD OUT.f32 */
    v303_quality_t q = { 4, 1, 1, 1, 8, 1 };
    static acid1_t a; acid1_init(&a, 44100, &q);
    a.p.square = atoi(argv[1]); a.p.meas = (unsigned)atoi(argv[2]);
    a.kv[KN_RESO] = a.ks[KN_RESO] = (float)atof(argv[3]); a.kv[KN_ENVMOD] = a.ks[KN_ENVMOD] = (float)atof(argv[4]);
    for (int s = 0; s < 16; s++) if (PN[s] >= 0) { a.step[s].pitch = (uint8_t)PN[s]; a.step[s].flags = (uint8_t)(ST_NOTE | (PA[s] ? ST_ACC : 0) | (PS[s] ? ST_SLIDE : 0)); }
    acid1_button(&a, B_PLAY, 1, 0); acid1_button(&a, B_PLAY, 0, 10);
    int n = (int)(8 * 16 * 44100 * 60.0 / 138 / 4) / 32 * 32;
    float *x = calloc((size_t)n, sizeof(float));
    for (int i = 0; i < n; i += 32) acid1_render(&a, x + i, 32);
    FILE *f = fopen(argv[5], "wb"); fwrite(x, sizeof(float), (size_t)n, f); fclose(f);
    return 0;
}
