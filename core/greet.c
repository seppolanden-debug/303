/* SPDX-License-Identifier: GPL-3.0-only
 * The greeting: the clip in greet_data.h, decoded (G.711 mu-law: a few shifts, no table) and stretched from 16 kHz to
 * the host's rate by straight lines between samples (the voice lives below 7.5 kHz; what that leaves above 8 kHz is
 * far down). Reading it streams 16 KB a second from the flash, once, at power-on. */
#include "greet.h"
#include "greet_data.h"

int greet_ulaw(uint8_t u)
{
    int t;
    u = (uint8_t)~u;
    t = (((u & 0x0F) << 3) + 0x84) << ((u & 0x70) >> 4);
    return (u & 0x80) ? 0x84 - t : t - 0x84;
}
void greet_start(greet_t *g, float sr)
{
    g->i = 0; g->fr = 0.f; g->st = GREET_SR / sr; g->on = 1;
}
uint32_t greet_len(float sr) { return (uint32_t)((float)(GREET_N - 1u) * sr / GREET_SR); }
void greet_mix(greet_t *g, float *buf, int n)
{
    if (!g->on) return;
    for (int k = 0; k < n; k++) {
        if (g->i + 1u >= GREET_N) { g->on = 0; return; }
        float a = (float)greet_ulaw(greet_clip[g->i]), b = (float)greet_ulaw(greet_clip[g->i + 1u]);
        buf[k] += (a + g->fr * (b - a)) * GREET_GAIN;
        g->fr += g->st;
        while (g->fr >= 1.f) { g->fr -= 1.f; g->i++; }
    }
}
