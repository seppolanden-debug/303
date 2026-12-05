/* SPDX-License-Identifier: GPL-3.0-only
 * The strip under random use: knobs jumped anywhere, the Selects, the throw, the tempo (a clock's included),
 * the pump's run and beat, blocks of any size, and signals from silence to ten times the 303's loudest accent
 * (DC, noise, clicks, sines). The output must stay finite and under the limiter's ceiling, the meters finite, and
 * the delay's state within its line. build/fxfuzz [blocks] [seed] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "fx.h"

static fx_t F;
static fxp_t P;
static uint32_t rng;
static unsigned rnd(unsigned n) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return n ? rng % n : 0; }
static float frnd(void) { return (float)rnd(1u << 24) / (float)(1u << 24); }

int main(int argc, char **argv)
{
    long blocks = argc > 1 ? atol(argv[1]) : 200000;
    rng = argc > 2 ? (uint32_t)strtoul(argv[2], 0, 0) : 0xBEEFu;
    if (!rng) rng = 1;
    const float SR = argc > 3 ? (float)atof(argv[3]) : 44100.f;   /* (the browser runs at its sound card's rate) */
    long fails = 0;
    float buf[512], peak = 0.f, ph = 0.f;
    int sig = 0;
    fx_init(&F, SR); fx_defaults(&P);
    P.beat_inc = 138.f / 60.f / SR;
    for (long b = 0; b < blocks; b++) {
        unsigned w = rnd(100);
        if (w < 25) P.k[rnd(NFX)] = rnd(4) ? frnd() : (rnd(2) ? 0.f : 1.f);   /* a knob, often to an end */
        else if (w < 30) P.pedal = (int)rnd(NPEDAL);
        else if (w < 38) { int i = 1 + (int)rnd(NFXS - 1); P.sel[i] = (int)rnd((unsigned)fx_nsel(i)); }
        else if (w < 40) P.throw_on = (int)rnd(2);
        else if (w < 42) P.rthrow_on = (int)rnd(2);
        else if (w < 45) {                                   /* the tempo: the internal range, or a clock's anything */
            float bpm = rnd(3) ? 40.f + 260.f * frnd() : 1.f + 3000.f * frnd();
            P.beat_inc = bpm / 60.f / SR;
        } else if (w < 47) P.run = (int)rnd(2);
        else if (w < 52) sig = (int)rnd(6);
        int n = 1 + (int)rnd(512);
        for (int i = 0; i < n; i++) {
            float x;
            switch (sig) {
            case 0: x = 0.f; break;                                          /* silence */
            case 1: x = 3.f * sinf(ph); ph += 0.0627f; if (ph > 6.2832f) ph -= 6.2832f; break;   /* a loud sine */
            case 2: x = 6.f * (frnd() * 2.f - 1.f); break;                   /* loud noise */
            case 3: x = rnd(2000) == 0 ? (rnd(2) ? 30.f : -30.f) : 0.f; break;   /* clicks, ten times the accent */
            case 4: x = 2.f; break;                                          /* DC */
            default: x = 1e-30f * (frnd() - 0.5f); break;                    /* near-denormal dust */
            }
            buf[i] = x;
        }
        fx_process(&F, &P, buf, n);
        if (P.run) P.beat += P.beat_inc * (float)n;
        if (P.beat > 1e6f) P.beat = 0.f;
        for (int i = 0; i < n; i++) {
            float a = fabsf(buf[i]);
            if (!isfinite(buf[i]) || a > 3.4f * 1.001f) {
                if (fails < 10) printf("FAIL block %ld: output %g (sig %d, pedal %d, sel %d %d %d %d, throws %d %d)\n", b, buf[i], sig,
                                       P.pedal, P.sel[FXS_MOD], P.sel[FXS_PUMP], P.sel[FXS_DTIME], P.sel[FXS_RSIZE], P.throw_on, P.rthrow_on);
                fails++; break;
            }
            if (a > peak) peak = a;
        }
        if (!isfinite(P.m_rat) || !isfinite(P.m_bx) || !isfinite(P.m_gr) || !isfinite(P.m_comp) || !isfinite(P.m_pump) || !isfinite(P.m_dly)
            || !isfinite(P.m_rev)) {
            if (fails < 10) printf("FAIL block %ld: a meter not finite\n", b);
            fails++;
        }
        if (!(F.dl_d >= 0.f && F.dl_d < (float)FX_DL_N) || F.dl_w >= FX_DL_N) {
            if (fails < 10) printf("FAIL block %ld: the delay's state outside its line (d %g, w %u)\n", b, F.dl_d, F.dl_w);
            fails++;
        }
        int hok = F.rv_pre_d >= 0.f && F.rv_pre_d <= (float)FX_RV_PRE - 2.f && F.rv_pw < FX_RV_PRE && isfinite(F.rv_ya) && isfinite(F.rv_yb);
        for (int i = 0; i < 8; i++)
            hok &= F.rv_lw[i] >= 0 && F.rv_lw[i] < F.rv_cap[i]   /* (lines 0 and 4 read up to 2 m past their length, and one more) */
                && (float)F.rv_len[i] + ((i & 3) ? 0.f : 2.f * F.rv_m + 1.f) <= (float)F.rv_cap[i]
                && F.rv_lo[i] + F.rv_cap[i] <= FX_RV_N && isfinite(F.rv_lp[i]);
        for (int j = 0; j < 4; j++) hok &= F.rv_apw[j] >= 0 && F.rv_apw[j] < F.rv_apn[j] && F.rv_apo[j] + F.rv_apn[j] <= FX_RV_AP;
        if (!hok) {
            if (fails < 10) printf("FAIL block %ld: the hall's state outside its lines (pre %g)\n", b, F.rv_pre_d);
            fails++;
        }
    }
    printf("%ld blocks, output peak %.3f\n", blocks, peak);
    printf(fails ? "%ld failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
