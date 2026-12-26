/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1's own circuits from core/fx.c, one at a time, for DRUM-1: the Boss BX mixer channel, the RAT, the crusher
 * and DJ filter, the dub delay and the hall. core/ is not changed: Analog.c takes fx.c in whole. */
#ifndef DRUM_ANALOG_H
#define DRUM_ANALOG_H
#ifdef __cplusplus
extern "C" {
#endif

typedef struct analog analog_t;
enum { AN_DRY, AN_BX, AN_RAT };
#define AN_LATENCY 24              /* samples analog_drive takes, in every mode (the circuits run at 4x) */

analog_t *analog_new(float sr);
void analog_free(analog_t *a);
void analog_reset(analog_t *a);
/* in to out (may be the same), 1.0 = a full-level drum. drive and colour 0..1: the BX's GAIN and tilt, or the RAT's
 * DISTORTION and FILTER (colour up = brighter) */
void analog_drive(analog_t *a, int mode, float drive, float colour, const float *in, float *out, int n);
/* ACID-1's crusher and DJ filter, in place (knobs 0..1; djf .5 = off) */
void analog_digital(analog_t *a, float bits, float rate, float djf, float djres, float *buf, int n);
/* ACID-1's hall: the send in, the reverb alone added to out. size 0 = off (REV_) */
void analog_hall(analog_t *a, int size, float decay, float low, float high, float pre, float level,
                 const float *send, float *out, int n);
void analog_hall_detune(analog_t *a, float scale);   /* shorter lines: the right channel's, so the tail is wide */

#ifdef __cplusplus
}
#endif
#endif
