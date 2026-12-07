/* SPDX-License-Identifier: GPL-3.0-only
 * The greeting at power-on: "Acid One. Online." in the 303's own voice (tools/make_greeting.py made it; 7 Dec 2026).
 * 1.9 s at 16 kHz, 8-bit mu-law in the flash (30 KB), played once into the finished output, after the effects, at
 * the level of the 303's plain notes. The FM-1 starts it unless HOME is held at power-on. */
#ifndef GREET_H
#define GREET_H
#include <stdint.h>
typedef struct { uint32_t i; float fr, st; int on; } greet_t;   /* where it is (sample, fraction), its step, playing */
void greet_start(greet_t *g, float sr);                          /* from the start, at the host's rate */
void greet_mix(greet_t *g, float *buf, int n);                    /* adds its next n samples into buf (the 303's scale) */
int greet_ulaw(uint8_t u);                                       /* G.711 mu-law to a 16-bit sample */
uint32_t greet_len(float sr);                                    /* how many samples it lasts at that rate */
#endif
