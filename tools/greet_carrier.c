/* SPDX-License-Identifier: GPL-3.0-only
 * The greeting's carrier (tools/make_greeting.py): ACID-1's own saw, a held note (every step tied), the filter well
 * open, a little resonance; raw float32 at 44.1 kHz to stdout. Args: the note (MIDI) and the seconds. */
#include "acid1.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv)
{
    static acid1_t A; static float buf[64];
    const v303_quality_t Q = { 2, 1, 1, 1, 8, 1 };              /* the FM-1's */
    if (argc < 3) return 1;
    acid1_init(&A, 44100, &Q); A.no_preview = 1;
    for (int s = 0; s < 16; s++) { A.step[s].flags = ST_NOTE | ST_SLIDE; A.step[s].pitch = (uint8_t)atoi(argv[1]); }
    acid1_set_tempo(&A, 120.f); A.p.square = 0;
    acid1_set_knob(&A, KN_CUTOFF, 0.85f); acid1_set_knob(&A, KN_RESO, 0.35f); acid1_set_knob(&A, KN_ENVMOD, 0.f);
    acid1_set_knob(&A, KN_DECAY, 1.f); acid1_set_knob(&A, KN_ACCENT, 0.f); acid1_set_knob(&A, KN_TUNING, 0.5f);
    acid1_button(&A, B_PLAY, 1, 0); acid1_button(&A, B_PLAY, 0, 1);
    long n = (long)(atof(argv[2]) * 44100);
    for (long i = 0; i < n; i += 64) { acid1_render(&A, buf, 64); fwrite(buf, 4, 64, stdout); }
    return 0;
}
