/* SPDX-License-Identifier: GPL-3.0-only */
/* A taste of the effect pages: ACID-1's second demo pattern at 138 BPM, the approved sound, 4 bars an effect,
 * the knobs moving where a sweep shows more. Writes float32 mono at 44.1 kHz to stdout. */
#include "acid1.h"
#include <stdio.h>
#include <string.h>
static const int P2[16] = { 36, 36, 48, 36, 43, 36, 46, 36, 41, 36, 48, 43, 39, 36, 34, 36 };
static const int N2[16] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1 };
static const int A2[16] = { 1, 0, 1, 0, 0, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 0 };
static const int S2[16] = { 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0 };
static void strip_cb(void *st, fxp_t *p, float *buf, int n) { fx_process((fx_t *)st, p, buf, n); }
static float tri(float x) { return x < 0.5f ? 2.f * x : 2.f - 2.f * x; }   /* 0 -> 1 -> 0 over a section */
int main(void)
{
    static acid1_t A; static fx_t F; static float buf[64];
    const float SR = 44100.f;
    v303_quality_t q = { 4, 1, 1, 1, 8, 1 };
    acid1_init(&A, SR, &q); A.no_preview = 1;
    fx_init(&F, SR); A.strip = strip_cb; A.strip_state = &F;
    for (int s = 0; s < 16; s++) {
        A.step[s].pitch = (uint8_t)P2[s];
        A.step[s].flags = (uint8_t)(N2[s] ? ST_NOTE | (A2[s] ? ST_ACC : 0) | (S2[s] ? ST_SLIDE : 0) : 0);
    }
    acid1_set_tempo(&A, 138.f);
    acid1_set_knob(&A, KN_CUTOFF, .477f); acid1_set_knob(&A, KN_RESO, .97f); acid1_set_knob(&A, KN_ENVMOD, .52f);
    acid1_set_knob(&A, KN_DECAY, .75f); acid1_set_knob(&A, KN_ACCENT, .85f);
    acid1_button(&A, B_PLAY, 1, 0); acid1_button(&A, B_PLAY, 0, 1);
    const long SEC = (long)(SR * 60.f / 138.f * 16.f + 0.5f);   /* 4 bars */
    const int NS = 10;
    fxp_t base = A.fx;
    for (int sec = 0; sec < NS; sec++) {
        for (long n = 0; n < SEC; n += 64) {
            float x = (float)n / (float)SEC;
            fxp_t *p = &A.fx;
            int keep_scope = p->scope_w;
            memcpy(p->k, base.k, sizeof p->k); p->pedal = PEDAL_OFF; p->sel[FXS_MOD] = MOD_OFF; p->sel[FXS_PUMP] = PUMP_OFF;
            p->scope_w = keep_scope;
            switch (sec) {
            case 0: break;                                                     /* the 303 alone */
            case 1: p->k[FX_BITS] = 0.88f * x; break;                          /* bits: 16 down to about 4 */
            case 2: p->k[FX_RATE] = 0.85f * x; break;                          /* sample rate down to about 1.8 kHz */
            case 3: p->k[FX_DJF] = 0.5f - 0.44f * tri(x); p->k[FX_DJRES] = 0.6f; break;   /* low-pass down and back */
            case 4: p->k[FX_DJF] = 0.5f + 0.42f * tri(x); p->k[FX_DJRES] = 0.6f; break;   /* high-pass up and back */
            case 5: p->sel[FXS_MOD] = MOD_PHASER; p->k[FX_MRATE] = .45f; p->k[FX_MDEPTH] = .85f; break;
            case 6: p->sel[FXS_MOD] = MOD_FLANGER; p->k[FX_MRATE] = .35f; p->k[FX_MDEPTH] = .7f; break;
            case 7: p->pedal = PEDAL_RAT; p->k[FX_DRIVE] = .6f; p->k[FX_FILTER] = .35f; p->k[FX_LEVEL] = .7f; break;
            case 8: p->k[FX_COMP] = .6f; p->sel[FXS_PUMP] = PUMP_4; p->k[FX_PUMPAMT] = .7f; break;
            default:                                                           /* together */
                p->pedal = PEDAL_RAT; p->k[FX_DRIVE] = .45f; p->k[FX_LEVEL] = .7f;
                p->k[FX_BITS] = .35f; p->k[FX_DJF] = 0.5f - 0.38f * tri(x); p->k[FX_DJRES] = .55f;
                p->sel[FXS_PUMP] = PUMP_4; p->k[FX_PUMPAMT] = .5f;
            }
            acid1_render(&A, buf, 64);
            fwrite(buf, 4, 64, stdout);
        }
    }
    return 0;
}
