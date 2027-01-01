# ACID-1

A TB-303 for the M-VAVE FM-1: one bass voice, one 16-step sequencer, and every knob live at once.

ACID-1 is beta firmware for the M-VAVE FM-1, built on [Felucca](https://github.com/hugelton/Felucca)'s
hardware layer by way of [X0X](https://github.com/charlesvestal/fm1-x0x). The same core also runs on a desktop
computer, where every build is tested, and in a browser.

Idea, sound and testing by Seppo L. Code written with [Claude](https://claude.com), by Anthropic (Opus 5.6, Opus 5.5 and
Sonnet 5.6).

- **Install it** (Chrome or Edge, with the FM-1 plugged in by USB): <https://seppolanden-debug.github.io/303/>
- **Try it in your browser**, on a computer or a phone, no FM-1 needed: <https://seppolanden-debug.github.io/303/play/>
- **Watch how it works** (7 minutes, made with AI): <https://www.youtube.com/watch?v=V5XT6xOaCX0>
- **Bugs and ideas**: [open an issue](https://github.com/seppolanden-debug/303/issues). Say what you did, what
  happened, and whether your FM-1 has the M-VAVE logo under the screen.

Custom firmware, no warranty: you install it at your own risk.

**Back up your work first**, with the firmware you are on now. From ACID-1, *Save my patterns* on the
[install page](https://seppolanden-debug.github.io/303/) puts all 16 patterns, the knobs, the effects and the settings
in a file, and *Load my patterns* puts them back; the browser version reads and writes the same files. ACID-1 keeps
its patterns and settings in the part of the FM-1's memory where other firmwares keep theirs, in a format of its own. It can't read their projects and writes over
some of them, and another firmware may write over ACID-1's.

## The sound

The voice (`core/v303.c`) is a circuit model of the 303, in single-precision float for the FM-1's
float-only FPU:

- a capacitor-style saw with a band-limited reset, and the 303's square as measured (Open303's values);
- a diode-ladder filter: 4 coupled stages with diode saturation in each, the bottom capacitor at
  0.18 µF against 0.33 µF (x0xb0x documentation), a high-pass in the resonance loop, solved exactly every
  sample (zero-delay feedback, Newton's method), oversampled 4x;
- the 303's envelopes and accent: a short fixed decay for accents, the accent-sweep capacitor, the
  measured env-mod law, the output stage's filters (after Open303);
- the envelopes from the TB-303 service notes (Feb 1982): DECAY drains C62 (1 uF) through R138 68k and a
  1 Mohm A-taper pot, 68 ms to 1.07 s with most of the knob in the short times; the amp envelope is R123 1.5M
  against C42 1 uF, 1.5 s (Open303 had 1.23). An Acidlab Bassline measured 0.105-0.92 s and 1.44 s. The approved
  sound sits where it was: DECAY's default is 0.7463, the same 0.3875 s;
- the filter as the 303's circuit: the ladder's top pair (Q22) drains its last stage too, which puts the
  resonant peak 5 times above the passband's corner instead of 11.7, and the resonance loop's coupling
  capacitors (13 and 16 Hz) replace Open303's 150 Hz high-pass, so the resonance keeps ringing at low cutoffs.
  Against an Acidlab Bassline at full resonance (harmonics 2-8 against the fundamental): the Bassline +4.7 +8.8
  +6.4 -4.2 -12.0 -13.1 -12.8 dB, this +4.3 +8.9 +3.7 -4.6 -8.7 -9.9 -11.6, the ladder before it -1.1 -0.5 +1.9
  +5.3 +1.0 -4.9 -9.3. Late in a long sweep the Bassline's peak is at 123 Hz, this one's at 126 Hz; the earlier
  one had lost its peak;
- full resonance rings as a real TB-303's: its ringing dies at much the same rate at any cutoff, so the loop
  comes closer to singing the higher it rings (1 - 130 Hz / the peak, between 0.55 and 0.97 of critical). On
  recordings of a real 303 the ringing decays 51, 132, 202, 242, 257 and 271 times a second for peaks at 200-400,
  400-700, 700-1200 Hz, 1.2-2, 2-3.5 and 3.5-6 kHz; here 40, 157, 206, 239, 265 and 295 (with a fixed 0.85 of
  critical: 92, 131, 229, 334, 504, 739). The 303 crosses zero 6 to 7 times a cycle in the middle of those
  recordings, ACID-1 did 2 to 3 at full resonance before. That ringing is what a distortion pedal turns into
  its fizz: through ACID-1's RAT it now lands on a real RAT's recording (2.4-6 kHz -2.0 dB against 150-600 Hz,
  the RAT -1.3; 6-16 kHz -7.1, the RAT -7.8; before -11.8 and -19.2);
- resonance keeps the level and the body as it does on the Bassline (+1.2 dB unweighted from full resonance to
  none there, +1.3 here before the ringing above; the level at each resonance is kept as it was);
- the circuit accent: accents decay as DECAY fully left (68 ms,
  the 4066 shorts the pot), and the accent sweep is the circuit itself, C13 1 uF behind D24 and R46 47k on the
  resonance pot's second gang. Resonance up makes the accent's lift come later, last longer and stand lower
  (peaking at 0, 23 and 53 ms for resonance 0, 0.5 and 0.97). On a real TB-303's recording the accented
  notes' resonant peak tops out about 26 ms after the note; measured the same way, this accent at 23-32 ms
  (the one tuned by ear before it, 16-20 ms);
- slides only on slid notes (an RC glide of about 60 ms), rock-stable pitch (the Bassline drifted 0.16 cents
  in 2.4 minutes);
- tuned by ear: a soft 4 kHz ceiling on the resonance peak, slower sweeps, and barking accents. The bark and
  the accents' extra drive follow the ACCENT knob, none at 0. What stays at every setting is the accent's
  short decay: on the 303 the accent line shorts the DECAY pot (IC12) whatever the ACCENT pot says, so even at
  0 an accented note closes faster, 4-5 dB less above 1 kHz on its step; a slid accent too, since the slide
  keeps the envelope going and the accent only speeds its fall.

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
| 16 white keys | the 16 steps; a tap cycles rest, note, slide, accent, accent + slide |
| OCT- / OCT+ | the 303's down / up for a held step; with nothing held, the whole pattern an octave; or the octave the keys play in (play-in, free play) |
| PLAY | run / stop; held while turning a knob: tempo |
| REC | step mode, then play-in mode (lit), then free play (a slow blink), then step mode again |
| ENV / SEL | accent / slide: held, the steps pressed get that mark (see below) |
| FX | the effect pages: a tap opens the one used last, each tap after that the next; held, white key 1-5: drive, digital, delay, hall, master; held, a black key: the resets (see the effect pages) |
| HOME | back to the 303's page |
| EDIT | the mute, held, on any page; SELECT turned while it is held: a trance gate (see below) |
| LFO | saw / square; on the settings page OSC START; on the delay and hall pages, held: that page's throw |
| GLO | the settings page; held, a white key: the MIDI channel |
| ARP | bypass: every effect out, the next press back in (see the effect pages) |
| SEQ | patterns: held, the white keys pick one of 16 (it starts after the current pattern's last step), copy one onto another (hold the first, press the second); a step held, then SEQ: the pattern ends there; SEQ held, OCT- / OCT+: a step shorter / longer |

Patterns are 1 to 16 steps long; steps past the end keep their notes. A slide on the last step carries
into the next pattern's first. MIDI clock: ACID-1 follows a clock that arrives (6 ticks a step, START,
CONTINUE, STOP; the tempo read from the tick spacing, EXT on the screen) and, on its own clock, sends one
(24 ticks a beat, START, STOP). If the clock stops coming for 500 ms, it carries on at the clock's last
tempo. `build/seqtest` checks all of this; clock in at 120 BPM plays sample for sample like the internal
clock at 120.

### Settings (GLO tapped; every host, the FM-1 too)

A tap on GLO opens the settings page and another goes back; GLO held with a key still sets the MIDI
channel. Select picks the new-line scale, Tuning and K2-K3 their share of notes, slides and accents, K4
is Vary. Knob 1 is Character: at 0 the approved sound, bit for bit; turning it up makes each ladder
stage's pair a little unequal (tanh(v) + a (1 - tanh(v)^2), in the Newton solve with its slope) and lets
the cutoff's control leak into the output (a soft thump), growing as the square of the knob: half way is
the listening test's B (December 2026: a touch more presence, about +0.7 dB at 1.3-2.5 kHz and +1.5 dB
above 5 kHz), fully up four times that. It costs nothing measurable. Accent there steps the MIDI channel.
The other knobs are free for settings to come. Both save with the project.

A tap on Slide (SEL) there turns the acid face behind the piano roll off or on (FACE): off, nothing behind the
notes glows, turns or flashes. It is on at first; in the browser it starts off where the computer asks for
reduced motion.

### New lines, undo, vary, transpose (every host)

Hold SEQ and press the first black key: a new line in the current pattern, its length kept, step 1 on the
pattern's first note (A1 if it has none), the rest drawn from a scale (minor, phrygian, dorian,
pentatonic, blues) leaning the way acid lines do (the root most, then the fifth, the minor seventh and
third; the root often an octave up, the fifth and above sometimes under it), with the settings page's
share of notes, slides and accents. The second black key undoes (16 steps back: new lines, variations,
copies, and edits, which within 2 s of each other make one step); the third keeps a variation (about 30 %
of the steps changed: another scale tone, a slide or accent turned over, a note dropped or a rest filled).
Vary on the settings page (K4) plays each loop as a fresh variation of up to 30 % of the steps, the
pattern itself untouched; the top line shows a ~ by the pattern number. In step mode the black keys
transpose live from the next step, left to right -12, -7, -5, -3, -2, 0, +2, +3, +5, +7, +12; the lit
key is the one in use. OCT- and OCT+ with nothing held move the pattern's own notes an octave: that is kept
and saved with it, undo brings it back, and where a note would leave the range (C1 to C5) nothing moves. OSC START on the settings page (the WAVE button there) chooses how a new note
starts the wave: FREE, the default, lets the oscillator run on as the 303's does, so each attack lands
somewhere else on the cycle; RESET starts every note from the wave's edge, the same punch each time, a
digital-synth habit. The browser can also show all 16 patterns as text (`P1: A1! A1 . C2/ ...`: !
accent, / slide into the next, . rest) to copy, and load such lines back.

### MIDI in (the FM-1; USB or the 3.5 mm jack)

ACID-1 listens on one channel, 1 to 16: hold GLO and press white key 1-16 to set it, or turn Accent on
the settings page (saved with the project). While GLO is held, the top line shows the channel and the last message that arrived on any
channel (one on another channel is marked "ch n", in grey), and the knobs' labels become their CC numbers.

| MIDI | ACID-1 |
| --- | --- |
| Note, velocity 1-100 | plays the note on the 303 voice |
| Note, velocity 101-127 | plays it with an accent (the 303's accent is on or off) |
| A note pressed while another is held | slides into it; let go and it slides back to the one still held |
| Program Change 1-16 | pattern 1-16: after the current pattern, as SEQ + its key; one that arrives in the first third of a loop's first step switches at once (a sequencer that sends it on the downbeat is never a pattern late) |
| CC 74, 71, 12, 75, 16, 104 | cutoff, resonance, env mod, decay, accent, tuning (64 is the middle) |
| CC 17, 18, 19, 20, 21, 22, 23 | the strip's drive, filter, blend, level, BX gain, EQ tilt, pedal (64 and up: RAT) |
| CC 24, 25, 28; CC 26 | the delay's send, feedback, echo level; the throw (64 and up: held) |
| CC 91, 30, 31; CC 29 | the hall's send, decay, level; its throw (64 and up: held) |
| CC 27 | the mute (64 and up: muted) |
| CC 85 | the bypass (64 and up: the effects out) |
| CC 70 | wave: 0-63 saw, 64-127 square |
| Pitch bend | +-2 semitones |
| CC 120, 123; STOP | let go of any MIDI notes left hanging |

While a MIDI note is held it has the voice and the pattern's steps do not sound; let go and the pattern
takes it back at its next step. To play ACID-1 only from MIDI while following a clock, pick an empty
pattern. The 303's knob CCs follow Roland's: the TB-3 uses 74, 71, 12 and 16, and Roland's synths put
decay on 75. A Digitakt's MIDI track sends notes, velocity and length (a trig longer than its step
overlaps the next: a slide), eight CCs of your choice (its LFO can move one), and Program Change when its
pattern changes (SETTINGS > MIDI CONFIG > SYNC: PROG CH SEND, with PROG CHG OUT on ACID-1's channel).

Accent and slide can also be set directly: hold ACCENT (ENV) or SLIDE (SEL), or both, and press steps to toggle
that mark; a held step takes it from a press of the button. While either is held, the step lights show
that layer only. In play-in mode, a note played with ACCENT or SLIDE held gets the mark; a press on its
own marks the note just played.

The mute: hold EDIT, on any page, and the 303 goes silent within 3 ms, before the strip, so the sequencer
keeps running (in time with a clock it follows) and the delay's echoes and the hall ring on and fade. Let go and
it comes back at the start of the next step, a clean note's attack, or at once if let go in the first third of a
step (a hair late on the one still lands on it). EDIT is lit while muted and blinks while it waits for the step;
the top line says MUTE. EDIT sits beside LFO, so on the delay or hall page both can be held: the last note thrown
into the echoes and the 303 cut at the same moment. CC 27 at 64 and up mutes too, and back below 64 unmutes at
once (a sequencer's trig is on time).

Its gates (5 Dec 2026): turn SELECT while EDIT is held and the mute becomes a trance gate, the 303 let through
only on parts of each bar, counted from PLAY (or on the tempo from the press, when stopped). SELECT walks them
in the order a live mix wants them (since 6 Dec): a trance pattern (x.xx.xx.x.xx.xx., each three quarters of its
step), 1/16, 1/32, 1/8 and dotted 1/8, the ones you drop on the beat; then the slow 1/4 and 1/2; the odd ones
last, 1/8 triplet and offbeat. A saved gate is kept by what it is, not where it sits, so the new order changed
no saved project. Its edges are 2 ms ramps. The top line draws the gate across the
bar with a playhead, and EDIT's light is lit where it cuts. Let go and the gate runs on to the next step (or
stops at once in a step's first third), then the 303 is whole again. The gate picked stays: the next press
brings it straight back in, from its first sample, and it is saved with the project (a byte that was spare in
version 5); SELECT back to the left end gives the plain mute, which stays the same way. The gate comes before
the strip, so the delay and the hall fill its gaps. CC 27 always mutes plainly, and wins over a gate. Fine moves come from the knob speed (SELECT): at its slowest a sweep takes 1024 clicks. Tuning moves
on a grid of cents that divides the octave, its step set by the knob speed (1, 2, 5, 10, 25, 50 cents, a
semitone), a fast turn whole steps of it, so it always lands back on the grid. The settings page's top line also shows the battery, three bars as the
stock firmware reads it (amber when empty), or USB when a computer powers the unit.

Free play (REC a second time; its light blinks slowly, the top line says FREE): all 27 keys play the 303
over the running pattern and nothing is written, the way a MIDI note does: a key held has the voice, a key
pressed while another is held slides into it, ACCENT held makes the note an accent, and the pattern takes
the voice back at its next step once every key is up. The keys glow dimly and light while held. REC
again goes back to step mode; a key still held then is let go of.

### Rotate, clear, chain (every host)

SEQ held, the black keys after new line, undo and vary: the 4th and 5th rotate the pattern a step left or
right within its length (the same notes, the accents and slides on other beats), the 6th clears it to
rests, every note back to C2 (the length kept; undo brings the old line back), the 7th starts a chain: press the patterns in the
order they should play (the same one twice is fine), then let go of SEQ. Two or more play in turn,
each after the last step of the one before, round and round; the top line shows the next one (P2>3),
PLAY or a MIDI START begins from the chain's first, and picking a single pattern (SEQ + its key, or a
Program Change) ends it, and so does the chain key with no patterns after it. A chain of one is a plain
pick. The chain saves with the project.

The screen (`core/screen.c`, the FM-1's 240 x 240 colour panel) has three fixed zones, each redrawn
only when what it shows changes: a top line (play state, tempo, wave, mode; a held step's note; the
Accent or Slide layer being edited), the pattern as a piano roll (red notes, amber accents, blue slide
joins, the playing step lit, the play-in cursor; behind it the keys, so you can see where you are without note
names: light rows are white keys, a little keyboard runs down the left, every C is green, and the key of the
playing or held step lights in its note's colour), and the six sound knobs as meters, with the one just
turned shown big for 1.5 s. Past half resonance an acid face of our own (spiral eyes, a wavy grin) glows in
behind the roll, and it flashes on accented steps past 85 %. It renders in strips, so the device needs no full frame buffer. Text is
Barlow Semi Condensed (SIL OFL 1.1, `assets/fonts/`), rendered by `tools/gen_font.py` into
`core/scr_font.h`. `make screens` draws 39 states to `build/screens.ppm`.

Lights: a rest is dark, a note glows, an accent is fully lit, a slide blinks; a chase light shows the
playing step. Knobs are speed-sensitive and glide over about 10 ms; the knob speed (SELECT) sets how fine.
Every button now has a job; what is left free is SEQ with the 8th to 11th black keys, FX with all but the 1st, 2nd and
6th black keys, and GLO with the black keys.

## Build and test

```sh
make          # build/sim, wavetest, screenshot, seqtest and fxtest
make test     # the keys, the sequencer and clock, the channel strip against its circuit, the USB descriptors
make demo     # 16 bars with knob moves: build/acid1_demo.wav
make build/vnull   # the voice's null test: did a change to the 303's code change its sound?
```

## On the FM-1

`firmware/` builds ACID-1 for the FM-1 on X0X's hardware layer (see `firmware/BUILDING.md`). Every push
to main builds the package on GitHub and puts it on the web installer:
https://seppolanden-debug.github.io/303/ (Chrome or Edge, the FM-1 on USB). A branch `release/X.Y` builds that version as
its tag will, to try on an FM-1 first; the tag `vX.Y` publishes it. The FM-1 answers over USB with ACID-1's own number,
FM-1_1394 and the version (0.3 is FM-1_1394000300), and `fmhub.json` is ACID-1's card on
[The Firmware Hub](https://thefirmwarehub.com/). The page can also put
M-VAVE's stock firmware back. An Android phone with Chrome and a charged battery is a good place to flash
from: it rides through a power cut that would stop a desktop half way, and it has flashed every build since
the first. It runs on a real FM-1 (3 Dec 2026: CPU 54 %, PEAK 57 % with the 303 alone).

At power-on it says "Acid One. Online." in the 303's own voice (7 Dec 2026): a vocoder, espeak-ng's female voice
f3 shaping ACID-1's saw on a held A, made by `tools/make_greeting.py` (which `core/greet_data.h` comes from: 1.9 s
at 16 kHz, 8-bit mu-law, 30 KB of the flash). It plays once, after the effects, as loud as the 303's plain notes
(peak 1.11 on its scale), under the MASTER knob. Hold HOME while switching on and it stays quiet. The desktop
test plays it through the same code and checks it decodes as G.711, lasts its 1.9 s at 44.1 and 48 kHz, ends,
and peaks where the plain notes do.

On Windows (5 Dec 2026) the FM-1 sat in Device Manager under sound, video and game controllers with a yellow
mark: Code 10, STATUS_DEVICE_DATA_ERROR, and Chrome saw no MIDI port, so the installer found nothing. ACID-1's
USB name, "ACID-1 FM-1", said it was 26 bytes long and was 24. Linux (so Android) reads what arrives; Windows asks
for exactly the length the name gives, gets less, and does not start the device. The name now says 24 and Windows
lists the FM-1 as a MIDI device, no yellow mark (confirmed the same day), and `make test` reads every USB descriptor of the app and of the update loader the way
Windows does (host/usbdesc.c). Two smaller USB fixes came with it: a request Windows sends right after one the
FM-1 refuses is no longer left waiting, and the MIDI endpoints restart in step with the computer when Windows
selects the MIDI interface. The update loader is Felucca's, unchanged. If the yellow mark stays after the new
build is flashed (from the phone), unplug the FM-1, uninstall it in Device Manager, and plug it in again.
Hold SAVE to see the load on the top line: CPU (the render's share of its time, smoothed), PEAK (the worst
block since the last look), XRUN (late blocks since boot) and G (the strip's guard, below). Under it, after
half a second, where the audio interrupt's time goes, as shares of its 5.8 ms slot over the last half second:
the 303 voice's parts (the envelopes and VCA, the control rate, the oscillator, the diode ladder's Newton step,
the saturation, the decimator's FIR, the output stage), their sum, the rest of the interrupt (the sequencer,
the mute, handing the strip to core 1 and waiting for it, the output), and the profiler's own cost. The voice
reads a 24 MHz clock at the end of each part (10 readings a sample) only while SAVE is held; what a reading
costs is measured each interrupt and taken off. The render is built twice (core/v303.c), so with SAVE up the
loop is exactly the plain one. `make build/vprof` shows the same parts on a computer, but trust the FM-1's: on
5 Dec 2026, with everything on and a lot of delay, the voice took 62 % of the slot, the ladder alone 32 % (half the
voice), the oscillator and the decimator about 8 % each, the saturation 5 % (on a computer it had looked like 18 %
of the voice), the envelopes 4, the control rate 3, the output stage 2, the rest of the interrupt 8 and the
profiler 5. So the ladder went first. It now keeps its state in local variables through each step, with the same
operations in the same order (the same samples to the bit); the oscillator's phase step and the oversampling
fractions are worked out once a sample; the decimator adds its mirrored taps before multiplying (half the
multiplications); the set-up's constants (the rates, the high-passes, the output stage) are computed once per set
of flags instead of every block; the control rate's look-ahead powers come from the set-up; and a few divisions
became multiplications. The accent sweep's capacitor (C13) is updated from the difference worked out first: as
written before, w and C13's voltage agreed to 3 digits and their difference kept little more than w's rounding.
On a computer the voice runs a third fewer instructions. On the FM-1 (build 3a65bf5, everything on, read with
the load meter below over 96 and 321 half-second readings, played from the sequencer and by hand: the same to
0.4) the voice takes 47 % of the slot instead of 62: the ladder 24 (32), the oscillator and the decimator 5.5
each (8.4, 8.2), the saturation 4.0 (4.6), the envelopes 3.4 (3.7), the control rate 3.1 (3.3), the output stage
1.5 (1.8), and the rest of the interrupt 3.8 (8.2). The whole interrupt is about 48 % without the profiler (55 %
with it, which costs 6), the worst block 62 % (76), no dropouts, no guard trips. The FPU, measured on the chip
(cycles at 360 MHz, each operation waiting on the one before): add 3.4, multiply 3.5, divide 5.6, multiply then
add 5.4, a multiply among four side by side 2.75, an integer divide 15.9, float to int and back 5.6, a load,
multiply and add 8.6, and the voice's rational tanh 39. A division costs little more than a multiplication here,
so trading divisions for extra multiplications would lose; an integer division (the history's %) cost as much
as 4.5 multiplications, and one tanh as 11: the voice runs 12 a sample, about 6 % of the slot. `make build/vnull`
renders six 20 s scenes as the FM-1 computes them (its maths, no fused multiply-add) and compares two renders:
these changes differ from before by -98 dB without the output stage (-138 dB in the scenes away from full
resonance). Through the output stage any change at all, even a rounding, shows as -60 dB below 20 Hz: its filters
(a 7.5 Hz notch, a 14 Hz all-pass, a 24 Hz high-pass) are float with their poles next to 1, so their rounding noise
moves with whatever comes in. That noise was always there and sits far below hearing.

The load can also be read over the USB cable: https://seppolanden-debug.github.io/303/load.html (Chrome or Edge,
the FM-1 plugged in). Start a pattern, press Start measuring, and the page averages the FM-1's figures every half
second, with a button that copies them for pasting into a chat; Test the FPU measures what the chip's single
operations cost (add, multiply, divide, an integer divide, a conversion, a load and multiply-add, the voice's
tanh), for the next round of work on the voice. The FM-1 answers SysEx F0 7D 41 31 01 F7 (the load since the last
ask and the profile, as text) and F0 7D 41 31 02 F7 (the FPU), as F0 7D 41 31 11 / 12 text F7; 7D is MIDI's
non-commercial maker ID. Each ask keeps the profiler on for 2.5 s; the first only starts it.

A chip test (F0 7D 41 31 03 F7, answered as 13; 5-6 Dec 2026) timed what the AC79 does with
code and memory, which nothing published says: a block of xorshift steps run straight through from the flash,
entered so that 16 to 4096 triples of shift-and-xor ran (12 bytes a triple, six two-byte instructions: 0.2 to 48 KB
of code), where the time a triple jumps marks the cache's size; the same 64 triples in RAM; reads each waiting on
the one before, 64 bytes apart, round 1 to 128 KB of the pool, 1 to 64 KB of the RAM and up to 64 KB of the flash;
and the CPU's cycle counter against TIMER4. Its 48 KB of test code shifted where everything after it sat in the
flash, so once it had answered it went (the load meter's button with it).

What it found (6 Dec 2026, b8d64b8, stopped, the strip at 34 % on the other core). The clock is 360 MHz: from
3 KB to 24 KB of code a triple takes 16.7 ns, six instructions at one a cycle (the 320 MHz guess was wrong; the
FPU's timings carry their loops' own cost, and TANH is 107 ns, DIV 15, IDIV 44). No cycle counter answered, so
TIMER4 stays the reference. The cache in front of the flash holds between 32 and 48 KB, and its edge is a
cliff: 24 KB of code runs at full speed, 48 KB at 285.7 ns a triple, 17 times slower (a loop past the cache
misses every line, about 24 ns for each byte fetched again from the flash). Data read from the flash is the
same: 47.1 ns a read up to 32 KB, 2,576 ns at 64 KB. Code in RAM is no faster than cached flash code (16.0
against 16.9 ns a triple); it only cannot be pushed out. The pool and the RAM read alike, 49.9 ns a dependent
read with the loop's own work, at every span from 1 to 128 KB: no data cache in the way, and nothing gained by
moving the hall's lines or any other state between them. So hot code is the budget to watch: the voice's render
(19.3 KB) and acid1_render (2.2 KB) on one core, the strip's fx_process (21.1 KB) on the other. Each fits; both
together (over 40 KB) would not if the two cores share the cache. The 24 KB block kept full speed with the strip
running on the other core, though a best of 12 can pick a quiet moment.

The project saves itself (the SAVE light is lit while there are changes not yet saved; a tap on SAVE saves as
soon as it may): 2 s after the last change, once the sequencer is stopped and the output has been quiet (below
-60 dB) for 1 s. A flash erase stops the sound for about 40 ms, and a stopped sequencer is not silence: free
play, MIDI notes and a delay ringing out all sound with it stopped (until 5 Dec 2026 a save could cut into them).
The late blocks an erase itself causes are not counted in XRUN, which is for dropouts that are heard. A delay
fed back past 100 % never goes quiet on its own: the save waits until it is turned down.

The effect pages run on the FM-1 too (FX). The render runs in the audio interrupt, so blocks past
92 % of their slot would starve the screen and the buttons: two in a row turn the strip's oversampled part off
(the pedal, the BX gain, the tilt) and count it as G. Until 5 Dec 2026 one was enough, and pressing SAVE to measure
tripped it in the middle of a loud pattern, most likely on the profiler's first block (its code not yet in the
cache). That part is skipped whenever it would do nothing, so the
digital and master pages cost little (on a computer, against the voice at 2x: +1 to +8 %). At 4x the RAT and the
mixer channel did not fit (the guard took them off at once, 3 Dec 2026), so the FM-1 builds them at 2x
(-DFX_OS=2) with the RAT's diodes read from a table: on a computer about half the voice's cost instead of 1.7
times, the same sound within -83 dB of the exact solve and 0.1 dB of 4x per octave up to 12 kHz. SAVE held
shows the strip's own share as FX. The effects, the delay and a chain are saved with the project (project
versions 3 and 4, 4 Dec 2026; 5 with the hall, 5 Dec 2026; an older save loads, the newer parts at their
defaults), and the guard still takes the pedal off at boot if a unit cannot carry it. The delay's line takes
128 KB of the pool and the hall 27 KB (about 263 KB of its 336 KB in use); both run on core 1 with the
rest of the strip.

Decaying states (the envelopes, the VCA, the output stage, the strip's filters and meters) are set to 0 once
they fall below -300 dB, checked once a block. Left alone they sank to denormal numbers after a few seconds of
silence, and the first notes after it ran 1.8 times slower on a computer (3.5 times for the voice alone); on the
FM-1 that showed as late blocks on the first notes of free play (5 Dec 2026).

The FM-1's chip has a second core, which X0X runs its drum machines on (its hardware layer is ACID-1's, with
the hardening for units that misread on that core: a check word on every job, and one core from the first
wrong one). ACID-1 runs the strip there: the audio interrupt hands core 1 the last 64-frame chunk of the 303
while it renders the next, then waits for it, so the strip plays 1.45 ms later and costs this core only the
wait. If core 1 does not start or gives up, the same pipeline runs on one core. The settings page's top line
shows the build and "2C" or "1C". SLOOP's dual-core branch (isod89's SLOOP, Andre Rezemini's series, after
X0X and Melodee) is where the idea came from. It runs the filter at 2x oversampling: against 4x, the octave
bands differ by under 0.02 dB below 2 kHz and at most 0.4 dB at 8-16 kHz, for about 1.7x the work.

## In the browser

`web/` runs the same core as WebAssembly in a browser (every push to `main` puts it at
<https://seppolanden-debug.github.io/303/play/>), with a panel laid out like the FM-1: the
seven encoders, volume, the buttons ACID-1 uses and the 27 keys with their step lights. The
core runs in an AudioWorklet, with a main-thread fallback.

On a phone (7 Dec 2026) it plays by touch: a finger turns a knob without the page scrolling under it, a long
press is a hold, not a menu, and held upright the keys fold into two rows, steps 1 to 8 over 9 to 16 (sideways,
one row fits). Before, a knob's drag scrolled the page and lost the finger part way, and steps 9 to 16 sat off
the side of the screen, out of reach.

The page also has a secret wave (10 Dec 2026, a test, not on the FM-1): hold Wave and turn Knob speed to go
saw, square, supersaw; a press of Wave from it goes back to the saw, and Wave's light blinks while it is on.
The supersaw is the 303's curved saw with two plain band-limited saws 16 cents either side, free-running, at
the saw's loudness through the filter (`web/test.mjs` checks, within 1 LU). It is built only with
`ACID1_SECRET` (`web/build.sh` sets it), so the firmware's voice code is unchanged. Counted on a computer, 3
saws cost the voice 6 % more at 2x and 7 saws 17 %; at 1x the voice costs about half, and against 2x its
octave bands stay within 1 dB below 4 kHz and lose 1 to 3 dB at 8-16 kHz. The page's quality choice now
includes 1x.

The browser's mod slot also has a formant filter (10 Dec 2026, a test, built only with `FX_FORMANT`, which
`web/build.sh` sets): a vowel's three resonances as band-passes (state-variable), moved in log frequency through
U, O, A, E and I (Peterson and Barney's averages). Mod depth becomes Vowel and picks it, and the digital page and
the big readout show its letter. Mod speed becomes Talk (13 Dec 2026; it was a sweep): at its left end the vowel
stays still for turning by hand; turned up, the line's own level opens the mouth, so each note pushes the vowel up
to the chosen one and it closes toward U as the note dies, an accent opening widest. The level is smoothed twice at
10 Hz (about 30 ms to open) and measured against its own peak over 2 s, so the pedal or the Accent knob do not move
it. The same day the resonances got narrower (72, 88 and 120 Hz wide, from 90, 110 and 150), F2 louder (3 dB under
F1, from 6) and F3 at 12 dB under, both rising 3 dB an octave above 500 Hz, with the plain signal under 160 Hz at
1.2 so the bass stays level with the plain 303. Measured over saw, square, dark, bright and low-resonance sounds,
the share of the loudness that changes from vowel to vowel went from 28 % to 31 %, and F2 sits about 6 dB nearer the
loudest band, so E and I read even on a closed filter. (A stronger try, 58, 72 and 98 Hz with 40 % of the low end,
reached 34 % but lost 10 dB of bass.) Each vowel's level is set so the demo plays at the plain 303's loudness
through it (`web/test.mjs`: within 0.5 LU, under the ceiling, I's second resonance well above U's, Talk moving
plain notes toward U and accents wider, and each vowel's letter on the screen).

The acid face comes alive while the pattern plays (12 Dec 2026; `ACID1_FACE`, on in every build): it is
always there, dim, and the voice drives it. Its glow follows the resonance loop's own level (the feedback's
RMS inside the ladder, up in 20 ms and down in 300), weighted up as the cutoff climbs toward 4 kHz, so it
blooms when the line screams; the notes get a black edge when it is bright, and it stays dim while a step is
held or Accent or Slide is down. The spiral eyes turn a turn a bar, faster as the filter opens; an accent
kicks the face 2 px and a full scream makes it tremble. The grin is a scope: two periods of the 303's own
output (every 2nd sample kept, 4 KB), held on a rising zero crossing. The roll redraws every 40 ms on the FM-1
and every 27 ms in the browser while it plays. Counted on a computer, the meter and the scope's buffer add
about 2 % to the voice, and each redraw of the roll costs 57 % more than with the still face: about 23 million
instructions a second more at 25 frames a second, on the core the voice is on (the screen takes what the
audio leaves; the load meter has the FM-1's figure).

The page has 13 sounds of its own (7 Dec 2026), a row of buttons under the panel: Plain, Squelch, Rubber,
Deep, Distorted, Scream, Dub, Space, Pump, Phaser, Jet, Crushed and Intro. Each is made from the knobs the
device has: it sets Accent, Cutoff, Resonance, Env mod, Decay, the wave and all 30 effect knobs and 5 choices,
and takes Bypass off; the tempo, tuning, patterns, settings and volume stay. Undo swaps back to the sound
before the last tap. They are levelled by loudness, not by peak: `node tools/preset_levels.mjs` plays each
over the demo pattern through the browser engine, measures it (ITU-R BS.1770, the same meter as pyloudnorm,
within 0.1 dB) and sets its Output to the plain 303's loudness, unless the limiter would then take more than
1.5 dB off its loudest notes. Pump is the one held back, 0.8 dB under: a duck on every beat lowers the average
while the accents between beats stay at full height. `web/test.mjs` checks each sound reads back from the
core, stays finite and under the ceiling, and sits within 1 LU of Plain. They are in `index.html` (the script
`presets`), so the page and the engine are still the whole instrument; the FM-1 has no sounds.

```sh
make web                     # clang (wasm32 target) and wasm-ld build web/acid1.wasm and web/acid1-engine.js
cd web && python3 -m http.server 8000   # then open http://localhost:8000
```

`index.html` and `acid1-engine.js` are the whole instrument. The page scales the core's output by
about 0.25: an accent at resonance 0.97 peaks near 3 at the core's output, and the firmware will
need the same headroom.

### The effect pages

`core/fx.c` is what a 303 goes through, in patch order: a pedal and a mixer channel (the drive page), a
crusher, a DJ filter and a phaser or flanger (the digital page), a dub delay (the delay page), a hall
(the hall page), a compressor, a pump and the output (the master page), then a limiter. FX (F on the
computer) switches the knobs to the effects: its first tap opens the page used last, each tap after that the
next, in the signal's order; held, white keys 1-5 jump to drive, digital, delay, hall and master (they light,
and the screen lists the pages with what each is doing). HOME (H on the computer) goes back to the 303. Until
5 Dec 2026 ENV, EDIT and ARP had a page each (EDIT twice the delay, three times the hall), FX was the accent and
a held HOME the mute, on the 303's page only; the label printed on FX now says what it does, EDIT is free for a
mute that works on every page, beside LFO's throw, and ARP was left free (since 6 Dec the bypass). PLAY, the keys and
the patterns work on every page.

| FM-1 control | Drive (FX + key 1) | Digital (key 2) | Delay (key 3) | Hall (key 4) | Master (key 5) |
| --- | --- | --- | --- | --- | --- |
| SELECT | pedal: off, RAT | modulation: off, phaser, flanger | time: off, 1/16, 1/8T, 1/8, 3/16, 1/4, 3/8, 1/2 | size: off, room, hall | pump: off, every 1/4, 1/8, 1/2 note |
| ALGORITHM | BX gain, +5 to +44 dB | crush bits, 16 to 2 | send | send | compression: threshold 0 to -30 dB, with make-up |
| PRESETS | EQ tilt: treble at 10 kHz one way, bass at 100 Hz the other, +-10 dB | crush rate, down to 800 Hz | feedback, to 110 % | decay, 0.3-12 s | pump depth, to -18 dB |
| KNOB 1 | the RAT's DISTORTION | DJ filter: left low-pass (to 50 Hz), right high-pass (to 10 kHz) | low cut in the loop, 20 Hz-1 kHz | low cut on the way in, 20 Hz-1 kHz | attack, 0.1-30 ms |
| KNOB 2 | its FILTER | the DJ filter's resonance | high cut in the loop, 20 kHz-600 Hz | high cut in the tail, 20 kHz-600 Hz | release, 50-1200 ms |
| KNOB 3 | blend with the dry 303 | modulation speed, 0.05-8 Hz | tape wow, to +-3 ms | pre-delay, 0-80 ms | parallel mix |
| KNOB 4 | its VOLUME | modulation depth | the echoes' level, -30 to +6 dB | the hall's level, -30 to +6 dB | output, -12 to +12 dB |

Bypass (ARP, B on the computer, CC 85) takes every effect out at once without touching a knob: the pedal,
the mixer channel, the digital page, the compressor and the pump fade to the dry 303 over 10 ms, so it never
clicks, and the delay and the hall close their sends but ring on (a throw still opens them, for a dub hit out
of a dry line). The output level and the limiter stay in. While the 4x part runs, the dry is delayed by the
same 24 samples (23 at the FM-1's 2x), so the fade has no comb. ARP is lit and the top line says FX OFF while
the effects are out; the bypass is never saved. The level can jump either way, as with a real pedal's switch:
with COMP fully up the loudest accents come back up to about 7 dB louder and the quietest notes up to 16 dB
quieter. `build/fxtest` checks that the bypassed output is the 303 itself, sample for sample, behind the RAT,
the BX, the crusher, the DJ filter, the phaser, the compressor and the pump; that the fade's largest step is
no bigger than the sound's own; that the echoes and the hall's tail ring on, a note sends nothing and a throw
does; and that the limiter still holds +12 dB of output.

FX held, the black keys reset, in the places SEQ's tools have: the first puts the page on screen back to its
start (its six knobs where they began, its Select off; nothing on the 303's page), the sixth does that to every
effect page, and the second undoes the reset. Undo swaps, so pressing it again redoes. The 303's knobs, the
patterns, the mute and the bypass stay as they are. The FM-1 saves the project 2 s after a change while
stopped, so without the undo a slip would be kept at once. The black keys light where they would act, and the
page list shows them along its foot.

The delay comes after the digital page's effects and before the compressor, so the pump and the limiter
take the echoes too. Its time is a share of the beat, from the sequencer's tempo or the MIDI clock's, and
it glides over about 0.25 s when the time or the tempo changes, as a tape's speed would (the repeats bend
in pitch on the way). The line is 16 bits, 65536 samples (1.49 s at 44.1 kHz, 128 KB); a time longer than
that at a slow tempo plays half of it. Inside the loop a one-pole low cut and high cut thin and darken each
repeat, and a tape-like saturation (3 tanh(v / 3)) holds feedback past 100 % to a spiral instead of a
blow-up. Wow wobbles the read point with two slow waves (0.57 and 0.13 Hz). Hold LFO on the delay page
(W on the computer) for a throw: the send opens fully over about 8 ms and closes again on release, the
echoes ringing on. CC 24, 25 and 28 move the send, the feedback and the echoes' level; CC 26 at 64 and up
is the throw. Once the send is closed and a whole line's length of silence has gone through, the delay
stops computing until something is sent again. `build/fxtest` checks the echo's timing (a 1/4 at 120 BPM
lands 0.5 s on), the feedback's decay, the spiral's bounds, the throw, the glide and the idling.

The hall comes after the delay, so the echoes go into it, and before the compressor, so the pump ducks its
tail too. It runs at half the sample rate, as the digital halls of the 1980s did: a 7-tap half-band filter
down, a straight line between samples back up, so nothing above about 10 kHz rings and it costs half as much.
The send goes through a low cut (two poles, 12 dB an octave, so the 303's bass stays out of the tail) and a
pre-delay, then four all-pass diffusers (Dattorro's lengths, 3.6 to 12.7 ms) smear it into a cloud. Eight
16-bit lines (32 to 74 ms; ROOM halves them) feed each other through a Householder mix, each darkened by its
own one-pole high cut and faded so the whole tail falls 60 dB in the DECAY time. Two of them wander, slowly
and a little (0.37 and 0.61 Hz, 0.2 ms), so a long tail does not ring like metal. A long DECAY fed hard builds
up past full scale, and a soft ceiling on the lines holds it. Hold LFO on the hall page for a throw. CC 91
(the usual reverb send), 30 and 31 move the send, the decay and the level; CC 29 at 64 and up is the throw.
When the send is closed and the tail has gone quiet for as long as a trip through the hall takes, it stops
computing. `build/fxtest` checks the decay against DECAY (ROOM and HALL from 0.5 to 8 s, within 16 %: the
16-bit lines truncate on every pass, so long tails come out a little short), the pre-delay, both cuts, the
bounds flat out, the throw, its level at the defaults (about 13 dB under a held saw) and the idling. On a
computer it costs about a fifth of the voice's instructions; on the FM-1 that should be about 10 % of the
slot, on the second core, which had about 14 points to spare with everything else on (5 Dec 2026, to be
measured).

The digital page runs at 1x: the crusher holds samples and drops bits as a crusher should (its aliasing
is the point); the DJ filter is a resonant state-variable filter (12 dB an octave) that fades in over the
first 6 % either side of the middle; the phaser is four all-pass stages with feedback, the flanger a
0.3-6 ms delay with feedback. The compressor is 4:1 with a 6 dB soft knee, its one knob lowering the
threshold and making up 70 % of what it takes off the loudest accent, so the level holds; the pump ducks
on the sequencer's own beat (3 ms down along a smoothstep, then a curve back up), a sidechain without a
kick. Until 6 Dec 2026 it clicked at full depth on the FM-1: acid1_render wrote the pump's clock while
core 1 read it for the chunk before, so now and then the phase jumped a chunk (1.45 ms, up to 9 dB of
gain at once in the 3 ms down); the firmware now hands the clock over when core 1 is idle (acid1.h,
strip_late). The straight line down from the flat top added a faint tick of its own (-52 dB above 3 kHz
on a sine at its peak; the smoothstep, -74). The master page's screen draws the chain, lit where a part is
on, with the compressor's, the pump's and the limiter's gain reduction. `build/fxtest` checks the filter's
slopes, the crusher's rate and levels, the output gain, the compressor and the pump, its click included.

The drive page:

The RAT is the original circuit (LM308), component values after ElectroSmash's analysis, solved each
sample: the input coupling, the non-inverting gain stage with its whole feedback network and the
LM308's gain-bandwidth (316 kHz), slew rate (0.3 V/us) and rails, then the 1N914 pair behind 4.7 uF and
1k, solved together with the FILTER network that loads it, and the VOLUME pot. `build/fxtest` checks it
against the circuit: 30 dB at most at 10 kHz with the distortion fully up, the filter's corner at 470 Hz
fully clockwise. The mixer is one channel of a Boss BX-8 / BX-16, rebuilt on 7 Dec 2026 from the
mixers' service notes (Apr 1988, the CH board's circuit diagram; until then its rails and EQ were guesses).
The input is C12 (1 uF) into R101 (1k5) and the GAIN pot (100K-C), whose wiper is an M5218's inverting
input; the pot's far side and R102 (220k), with R103 (1M) across, are the feedback: +5 to +44 dB. The
op-amps run on +-15 V through 220 R each, about +-13 V of swing. Because C12 works into R101 and the
pot's near side, the input's low cut rises with the gain, 1.6 Hz at the bottom to 106 Hz at the top; the
stage is solved as its circuit each sample, so while the output sits on a rail the inverting input leaves
earth (held by D102 / D103), C12 all but stops charging, and that low cut thins a clean signal but hardly
touches a clipped one. The EQ is passive, BASS and TREBLE (50K-A pots) in a network that is 16 dB down
at noon and +-10 dB at 100 Hz and 10 kHz at its ends, as the notes' spec says; it is solved as that
network (its four capacitors as trapezoidal companions) and turned by one knob, treble with it and bass
against. `build/fxtest` checks the gain law and the EQ against the network worked out apart
(`tools/bx_tone.py`), within 0.1 dB at 4x. The fader feeds a second amp at +18 dB; here it follows the gain
(dB for dB until the loudest accent reaches the rails, half the dB past that), as you would pull it
down by hand, so that second amp never reaches its rails and is left out. More gain is more drive and only a little more volume. A peak limiter sits last. The pedal and mixer
run at 4x (a 97-tap linear-phase FIR, 24 samples of delay); with the RAT flat out, aliases stay 63 dB or
more under a 440 Hz fundamental. With the pedal off, the gain at its bottom and the tilt at noon, the strip passes
the 303 through within -71 dB. `build/fxtest wav OUT.wav` plays the demo through eight settings.

`prototype/` holds the Python prototype the sound was tuned with (needs numpy, scipy and a C compiler);
`tools/gen_reff_table.py` regenerates `core/v303_tables.h` from its filter theory.

## Status

Done: the voice, the instrument core, desktop tests, the browser version, the FM-1 build and its web installer, the
channel strip (RAT and BX), the dub delay and the hall, in the browser and on the FM-1's second core; the bypass
and the effect resets; the greeting. Next: the
hall's cost measured on the FM-1, one install run from a Windows PC, the knob calibration against an Acidlab
Bassline, the Boss BD-2 as a second pedal.

## Credits and licence

GPL-3.0-only (see `LICENSE`), as Felucca. The screen font is Barlow Semi Condensed by The Barlow
Project Authors, SIL OFL 1.1 (`assets/fonts/Barlow-OFL.txt`); its glyph format follows Felucca's. The measured 303 behaviours follow Robin Schmidt's Open303,
as read in the GPL-3.0 port in [X0X](https://github.com/charlesvestal/fm1-x0x); the filter's capacitor
values come from the [x0xb0x](https://www.ladyada.net/wiki/x0x/voltagecontrolledfilter) documentation.
