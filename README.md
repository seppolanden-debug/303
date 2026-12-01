# ACID-1

A TB-303 for the M-VAVE FM-1: one bass voice, one 16-step sequencer, and every knob live at once.

ACID-1 is meant to become firmware for the FM-1, built on [Felucca](https://github.com/hugelton/Felucca)'s
hardware layer. Today the instrument runs on a desktop computer: the same code the firmware will run,
driven by simulated key presses and knob turns.

## The sound

The voice (`core/v303.c`) is a circuit model of the 303, in single-precision float for the FM-1's
float-only FPU:

- a capacitor-style saw with a band-limited reset, and the 303's square as measured (Open303's values);
- a diode-ladder filter: 4 coupled stages with diode saturation in each, the bottom capacitor at
  0.18 µF against 0.33 µF (x0xb0x documentation), a high-pass in the resonance loop, solved exactly every
  sample (zero-delay feedback, Newton's method), oversampled 4x;
- the 303's envelopes and accent: a short fixed decay for accents, the accent-sweep capacitor, the
  measured env-mod law, the amp envelope's 1.23 s decay, the output stage's filters (after Open303);
- slides only on slid notes (an RC glide of about 60 ms), rock-stable pitch;
- tuned by ear: a soft 4 kHz ceiling on the resonance peak, slower sweeps, and barking accents.

Quality is a set of switches (oversampling 1/2/4, solver rounds, fast tanh, structured solve, control
rate), so the same code can be full-weight on a computer and lean on the FM-1.

## The instrument

`core/acid1.c` holds the sequencer, the knobs and the keys and lights:

| FM-1 control | ACID-1 |
| --- | --- |
| KNOB 1-4 | cutoff, resonance, env mod, decay |
| PRESETS | tuning (while a step is held: that step's pitch, a semitone a click) |
| ALGORITHM | accent |
| SELECT | knob speed: how far the other knobs move a click |
| MASTER | volume (analog, never reaches the firmware) |
| 16 white keys | the 16 steps; a tap cycles rest, note, accent, accent + slide, slide |
| OCT- / OCT+ | the 303's down / up for a held step, or the entry octave in play-in mode |
| PLAY | run / stop; held while turning a knob: tempo |
| SEQ | patterns: held, the white keys pick one of 16 (it starts after the current pattern's last step), copy one onto another (hold the first, press the second); a step held, then SEQ: the pattern ends there; SEQ held, OCT- / OCT+: a step shorter / longer |

Patterns are 1 to 16 steps long; steps past the end keep their notes. A slide on the last step carries
into the next pattern's first. MIDI clock: ACID-1 follows a clock that arrives (6 ticks a step, START,
CONTINUE, STOP; the tempo read from the tick spacing, EXT on the screen) and, on its own clock, sends one
(24 ticks a beat, START, STOP). If the clock stops coming for 500 ms, it carries on at the clock's last
tempo. `build/seqtest` checks all of this; clock in at 120 BPM plays sample for sample like the internal
clock at 120.

Accent and slide can also be set directly: hold ACCENT (or SLIDE, or both) and press steps to toggle
that mark; a held step takes it from a press of the button. While either is held, the step lights show
that layer only. In play-in mode, a note played with ACCENT or SLIDE held gets the mark; a press on its
own marks the note just played.

The screen (`core/screen.c`, the FM-1's 240 x 240 colour panel) has three fixed zones, each redrawn
only when what it shows changes: a top line (play state, tempo, wave, mode; a held step's note; the
Accent or Slide layer being edited), the pattern as a piano roll (red notes, amber accents, blue slide
joins, the playing step lit, the play-in cursor), and the six sound knobs as meters, with the one just
turned shown big for 1.5 s. It renders in strips, so the device needs no full frame buffer. Text is
Barlow Semi Condensed (SIL OFL 1.1, `assets/fonts/`), rendered by `tools/gen_font.py` into
`core/scr_font.h`. `make screens` draws six states to `build/screens.ppm`.

Lights: a rest is dark, a note glows, an accent is fully lit, a slide blinks; a chase light shows the
playing step. Knobs are speed-sensitive and glide over about 10 ms, and holding FINE makes them extra fine.
The remaining button choices are placeholders until they are tried on the device.

## Build and test

```sh
make          # build/sim and build/wavetest
make test     # a pattern entered through the keys must play exactly like the same pattern written directly
make demo     # 16 bars with knob moves: build/acid1_demo.wav
```

## On the FM-1

`firmware/` builds ACID-1 for the FM-1 on X0X's hardware layer (see `firmware/BUILDING.md`). Every push
to main builds the package on GitHub and puts it on the web installer:
https://seppolanden-debug.github.io/303/ (Chrome or Edge, the FM-1 on USB). The page can also put
M-VAVE's stock firmware back. This first version has not run on a real FM-1 yet. Hold SAVE to see the
load on the top line: CPU (the render's share of its time, smoothed), PEAK (the worst block since the last
look) and XRUN (late blocks since boot). It runs the filter at 2x oversampling: against 4x, the octave
bands differ by under 0.02 dB below 2 kHz and at most 0.4 dB at 8-16 kHz, for about 1.7x the work.

## In the browser

`web/` runs the same core as WebAssembly in a browser, with a panel laid out like the FM-1: the
seven encoders, volume, the eight buttons ACID-1 uses and the 27 keys with their step lights. The
core runs in an AudioWorklet, with a main-thread fallback.

```sh
make web                     # clang (wasm32 target) and wasm-ld build web/acid1.wasm and web/acid1-engine.js
cd web && python3 -m http.server 8000   # then open http://localhost:8000
```

`index.html` and `acid1-engine.js` are the whole instrument. The page scales the core's output by
about 0.25: an accent at resonance 0.97 peaks near 3 at the core's output, and the firmware will
need the same headroom.

`prototype/` holds the Python prototype the sound was tuned with (needs numpy, scipy and a C compiler);
`tools/gen_reff_table.py` regenerates `core/v303_tables.h` from its filter theory.

## Status

Done: the voice, the instrument core, desktop tests, the browser version. Next: the Felucca port (audio, keys, lights,
screen), the knob calibration against an Acidlab Bassline, and the first build for the device.

## Credits and licence

GPL-3.0-only (see `LICENSE`), as Felucca. The screen font is Barlow Semi Condensed by The Barlow
Project Authors, SIL OFL 1.1 (`assets/fonts/Barlow-OFL.txt`); its glyph format follows Felucca's. The measured 303 behaviours follow Robin Schmidt's Open303,
as read in the GPL-3.0 port in [X0X](https://github.com/charlesvestal/fm1-x0x); the filter's capacitor
values come from the [x0xb0x](https://www.ladyada.net/wiki/x0x/voltagecontrolledfilter) documentation.
