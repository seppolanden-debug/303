/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1's screen: the FM-1's 240 x 240 colour panel. Three fixed zones, each redrawn only when what it shows
 * has changed (a full frame takes ~21 ms over the FM-1's SPI and the panel has no tearing signal):
 *   top    tempo (EXT on a MIDI clock), play state, pattern (and the one queued), wave and mode; a held step's
 *          note; the Accent / Slide layer being edited; with SEQ held, the pattern to pick or copy
 *   roll   the 16 steps as a piano roll over the keys (light rows for the white ones, a little keyboard on the
 *          left, every C green, the key of the step that sounds or is held lit): pitch, accent, slide, the playing step, the play-in cursor, the
 *          pattern's end (steps past it grey);
 *          an accent on a note reached by a slide is hollow: the slide keeps the envelopes, so it has no hit
 *   knobs  the six sound knobs as meters; the one just turned (or the tempo) as a big number
 * Rendering works on strips of rows, so the device needs no full frame buffer; the browser renders all rows.
 * Pixels are RGB565 in native order (the FM-1's panel takes them byte-swapped). */
#ifndef SCREEN_H
#define SCREEN_H
#include "acid1.h"

#define SCR_W 240
#define SCR_H 240
#define SCR_FOCUS_MS 1500u            /* how long a turned knob stays big */
enum { Z_TOP, Z_ROLL, Z_KNOBS, SCR_NZ };
extern const int SCR_ZONE_Y[SCR_NZ + 1];   /* zone z: rows SCR_ZONE_Y[z] .. SCR_ZONE_Y[z + 1] - 1 */

typedef struct { uint32_t key[SCR_NZ]; int drawn; } screen_t;

void screen_init(screen_t *s);
/* the zones whose content changed since the last call (bit z); render their rows after it */
unsigned screen_changed(screen_t *s, const acid1_t *a, uint32_t now_ms);
/* draws rows y0 .. y0 + h - 1 into px (SCR_W * h pixels) */
void screen_render(const acid1_t *a, uint32_t now_ms, int y0, int h, uint16_t *px);

#endif
