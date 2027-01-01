/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1: a TB-303 for the M-VAVE FM-1. The instrument above the voice (v303): the 16-step
 * sequencer, the knob model and the keys and lights. Hardware-free: the firmware's input and
 * audio code call these functions; the desktop simulation calls the same ones.
 *
 * Panel ids follow Felucca / Sloop (panel.c): buttons by label, encoders by role, note keys
 * 0..26 = F3..G5 (the 16 white keys are the steps).
 * Intended licence: GPL-3.0-only, as Felucca. */
#ifndef ACID1_H
#define ACID1_H
#include <stdint.h>
#include "v303.h"
#include "fx.h"

/* buttons, by printed label (Sloop's panel.c order) */
#ifndef ACID1_PANEL_FROM_PLATFORM          /* the FM-1 build takes these from the platform's plat.h (same order) */
enum { B_FX, B_SCL, B_ENV, B_LFO, B_EDIT, B_GLO, B_HOME, B_SAVE, B_ARP, B_SEQ, B_PLAY, B_REC,
       B_OCTDN, B_OCTUP, NB };
/* encoders, by role; the MASTER volume knob is analog and never reaches the firmware */
enum { EN_SELECT, EN_ALGO, EN_PRESET, EN_K1, EN_K2, EN_K3, EN_K4, NE };
#else
#define B_SCL B_SEL                          /* the platform's name for the second button */
#endif

/* what ACID-1 puts on them (placeholders for the buttons until they are tried on the device) */
#define KN_SPEED   EN_SELECT      /* knob speed: how far the other knobs move a click */
#define KN_ACCENT  EN_ALGO
#define KN_TUNING  EN_PRESET      /* held step: that step's pitch, a semitone a click */
#define KN_CUTOFF  EN_K1
#define KN_RESO    EN_K2
#define KN_ENVMOD  EN_K3
#define KN_DECAY   EN_K4
#define BTN_WAVE   B_LFO          /* saw / square; on the settings page OSC START; on the delay and hall pages, held:
                                     that page's throw */
#define BTN_FX     B_FX           /* the effect pages (only where a host runs the strip). A tap from the 303's page:
                                     the one used last; a tap on one: the next (drive, digital, delay, hall, master,
                                     the signal's order). Held, white key 1-5: that page */
#define BTN_HOME   B_HOME         /* back to the 303's page, from any other */
#define BTN_MUTE   B_EDIT         /* held: the 303 silent, on every page (the effects ring on), or cut by the trance
                                     gate last picked; SELECT turned while it is held picks the gate (the left end:
                                     silence). Let go: back on the next step */
#define BTN_ACC    B_ENV          /* held: steps pressed get an accent (step mode) or are played in with one;
                                     pressed on its own in play-in mode: accent on the note just entered (beside
                                     SLIDE: the pair together) */
#define BTN_SLIDE  B_SCL          /* the same for slide; tapped on the settings page: the acid face on or off */
#define BTN_MODE   B_REC          /* step mode -> play-in mode -> free play -> step mode */
#define BTN_MIDI   B_GLO          /* tapped: the settings page and back; held: the white keys set the MIDI channel
                                      (1-16) and the screen shows what arrives */
#define BTN_BYPASS B_ARP          /* a press: the effects out, the next: back in (only where a host runs the strip):
                                     the pedal, mixer, digital page, compressor and pump; the delay and the hall stop
                                     taking more and ring on; the output level and the limiter stay. Never saved */
#define PAGE_SETTINGS 4            /* a->page: the settings page (every host: it needs no strip) */
#define PAGE_DELAY 5               /* a->page: the delay page (FX's third) */
#define PAGE_HALL 6                /* a->page: the hall page (FX's fourth) */
/* the effect pages in BTN_FX's order, the signal's: drive, digital, delay, hall, master (white keys 1-5) */
#define ACID1_NFXP 5
static inline int acid1_fx_order(int i) { return i == 0 ? 1 : i == 1 ? 2 : i == 2 ? PAGE_DELAY : i == 3 ? PAGE_HALL : 3; }
static inline int acid1_fx_index(int page)
{ return page == 1 ? 0 : page == 2 ? 1 : page == PAGE_DELAY ? 2 : page == PAGE_HALL ? 3 : page == 3 ? 4 : -1; }
/* a page's place among the strip's pages (fx.h's FX_PAGES: drive, digital, master, delay, hall), -1 for the others */
static inline int acid1_fx_page(int page)
{ return page >= 1 && page <= 3 ? page - 1 : page == PAGE_DELAY ? 3 : page == PAGE_HALL ? 4 : -1; }
/* a strip page's Select, as fx.h's FXS_ index */
static inline int acid1_page_sel(int page)
{ return page == 1 ? FXS_PEDAL : page == 2 ? FXS_MOD : page == 3 ? FXS_PUMP : page == PAGE_HALL ? FXS_RSIZE : FXS_DTIME; }
#define BTN_PAT    B_SEQ          /* held: the white keys are the 16 patterns. Press one: it plays next (after the
                                     current pattern's last step; at once when stopped). Hold one and press another:
                                     a copy onto the second. A step held, then this: the pattern ends at that step.
                                     Held, OCT- / OCT+: the pattern a step shorter / longer */

#define FOCUS_TEMPO NE              /* acid1_t.focus: PLAY held and a knob turned */
#define SEQ_STEPS 16
#define NPAT 16
#define TAP_MS 350u                   /* a press shorter than this is a tap; longer is a hold */
enum { ST_NOTE = 1, ST_ACC = 2, ST_SLIDE = 4 };
typedef struct { uint8_t flags; uint8_t pitch; } step_t;     /* pitch: MIDI note */
typedef struct { step_t step[SEQ_STEPS]; uint8_t len; } pattern_t;  /* len: 1..16 steps */
typedef struct { pattern_t p; int8_t idx; uint8_t edit; uint32_t at; } acid1_undo_t;   /* a pattern as it was */
typedef struct { float k[NFX]; int pedal, sel[NFXS]; } acid1_fxset_t;   /* the effects' settings, for their undo */

/* light levels for a key or button; LED_BLINK may be or-ed in */
enum { LED_OFF = 0, LED_BACK = 1, LED_GLOW = 2, LED_FULL = 3, LED_BLINK = 0x80 };

typedef struct {
    float sr;
    v303_t voice;
    v303_params_t p;
    /* sequencer */
    pattern_t pat[NPAT];
    step_t *step;                      /* the current pattern's steps: pat[cur].step */
    int cur, next;                     /* the pattern playing (and being edited), the one queued (-1 none) */
    int pat_down, pat_src, pat_src_used;   /* BTN_PAT held; a pattern key held meanwhile (copy source), -1 none */
    uint8_t played;                    /* the flags of the step that sounded last: a slide on it carries on */
    int slid;                          /* the step sounding was reached by a slide */
    float bpm;
    int running, pos;                  /* pos: the step sounding */
    int fresh;                         /* the first step since PLAY: nothing is sounding to slide from */
    int64_t t;                         /* samples rendered since power-on */
    int64_t last_step_at, next_step_at, gate_off_at;   /* absolute samples; gate_off_at < 0: none */
    float step_len, step_frac;         /* samples a step, and the fraction carried to the next one (float: the FM-1's
                                          FPU has no doubles; at ~6000 samples a step that is ~0.0005 of a sample) */
    int preview;                       /* a note sounding for a held key while stopped */
    /* knobs: targets (what the screen shows) and smoothed values (what the voice hears) */
    float kv[NE], ks[NE];
    uint32_t k_ms[NE]; int k_dir[NE];
    /* keys and modes */
    int playin;                        /* 0 step mode, 1 play-in mode, 2 free play (the keys play over the pattern) */
    uint32_t fp_down;                  /* free play: the keys held (a bit a key), and the note each one plays */
    uint8_t fp_pitch[27];
    int held_step;                     /* a white key held in step mode, -1 none */
    int held_used;                     /* the held step's pitch or octave was changed (no tap on release) */
    uint32_t held_since;               /* a release counts as a tap only after a short press (< TAP_MS) */
    int no_preview;                    /* tests: keys do not sound while stopped */
    int write_pos, entry_oct;          /* play-in mode */
    int last_written;
    int play_down, play_used;          /* PLAY held: a knob turned meanwhile nudges the tempo */
    int fxb_down, fxb_used;            /* BTN_FX held; a white key pressed meanwhile (no tap on release) */
    int fx_last;                       /* the effect page used last: BTN_FX from the 303's page opens it */
    acid1_fxset_t fx_undo;             /* the effects as they were before the last reset (BTN_FX + black keys) */
    int fx_undo_ok, fx_undone;         /* there is one; undo has swapped it in (so the next swap is a redo) */
    int fx_tool_page;                  /* the page the last page reset was on (a->page's numbering), for the screen */
    /* the mute: the 303 silent before the strip (the delay's echoes and the hall ring on). BTN_MUTE held, on any
     * page, or CC 27; on at once, back on the next step (or now, if let go in a step's first third). SELECT turned
     * while BTN_MUTE is held: a trance gate (gate 1..NGATE-1) on the bar's grid in its place, until the mute ends;
     * the gate picked stays for the next press (and is saved), 0 the plain mute */
    int muted, mute_btn, mute_cc, unmute_pending;
    int gate;
    float gate_pos;                    /* where in the bar the gate is, in steps, when the sequencer is stopped */
    int throw_btn, throw_cc;           /* the delay's throw: LFO held on its page, CC 26 (fx.throw_on: either) */
    int wave_down, wave_turned, wave_sq0, wave_sup0;   /* ACID1_SECRET: Wave held on a 303 page, SELECT turned since, what it was */
    int rthrow_btn, rthrow_cc;         /* the hall's: LFO held on its page, CC 29 (fx.rthrow_on: either) */
    float mute_g;                      /* the gain now, ramping 3 ms to 0 or 1 */
    int acc_down, slide_down;          /* BTN_ACC / BTN_SLIDE held: a step key pressed meanwhile gets that mark */
    int acc_used, slide_used;          /* a key was marked while it was held (no toggle on release) */
    int focus;                         /* the control last turned, for the screen: an encoder role, FOCUS_TEMPO, -1 */
    uint32_t focus_ms;
    uint32_t now_ms;
    /* MIDI clock: followed when one arrives (6 ticks a step), sent while on the internal clock */
    int ext;                           /* following an external clock */
    int ext_ticks;                     /* ticks since START: a step on every 6th */
    int64_t ext_last;                  /* the sample time of the last tick */
    float ext_tick;                    /* samples a tick, smoothed */
    uint32_t ext_ms;                   /* when the last tick came: the clock counts as gone 500 ms later */
    int64_t tick_at; int tick_k;       /* internal clock: the next tick to send, and its number in the step */
    uint8_t mout[64]; int mout_n;      /* MIDI bytes waiting to go out (acid1_midi_out drains them) */
    /* the channel strip (fx.h): its knobs and readouts are here; the strip itself runs where a host has hung it
     * on (strip, strip_state: the browser's, the FM-1's second core). Without one its pages never open. */
    fxp_t fx;
    int page;                          /* 0 the 303's knobs; 1 drive: Select the pedal, Accent the mixer's gain, Tuning
                                          its EQ tilt, K1-K4 drive, filter, blend, level; 2 digital: Select phaser or
                                          flanger, Accent bits, Tuning rate, K1-K4 DJ filter, resonance, mod rate,
                                          depth; 3 master: Select the pump's beat, Accent compression, Tuning pump,
                                          K1-K4 attack, release, mix, output; 4 settings; 5 delay: Select the time,
                                          Accent send, Tuning feedback, K1-K4 low cut, high cut, wow, level; 6 hall:
                                          Select the size, Accent send, Tuning decay, K1-K4 low cut, high cut,
                                          pre-delay, level */
    int32_t nsteps;                    /* steps played since PLAY (the pump's beat) */
    void (*strip)(void *state, fxp_t *p, float *buf, int n);
    void *strip_state;
    /* the pump's clock (fx.run, fx.beat, fx.beat_inc) at the start of the block acid1_render just made. It sets
     * fx's from these right before it calls the strip on that block. A host that runs the strip itself, a block
     * later and on another core (strip_late: the FM-1), copies them into fx when that strip is idle instead: had
     * acid1_render written fx's clock as the other core read it, the pump's phase jumped a block (1.45 ms on the
     * FM-1) now and then, and a full duck clicked (6 Dec 2026) */
    int strip_late, strip_run;
    float strip_beat, strip_inc;
    /* MIDI in on one channel: notes play the voice (velocity over MIDI_ACC_VEL accents, a note overlapping the last
     * slides), Program Change picks a pattern, CCs move the knobs (acid1_cc_map), pitch bend +-2 semitones */
    int mchan;                         /* 0..15: channel 1..16 */
    int mdown, mused; uint32_t mdown_at; /* BTN_MIDI held; a key was used with it; since when */
    /* the settings page (BTN_MIDI tapped): K1 Character, Accent the MIDI channel; the other knobs are free for
     * whatever comes next */
    /* the pattern tools: BTN_PAT held + the first three black keys: a new line, undo, a variation kept */
    int gen_scale;                     /* GEN_MINOR .. (Select on the settings page) */
    float gen_notes, gen_slides, gen_accents;   /* a new line's share of notes, slides, accents (Tuning, K2, K3) */
    float vary;                        /* each loop plays a variation of the pattern, this much (K4; 0: none) */
    step_t var[SEQ_STEPS]; int var_on; /* this loop's variation (the pattern itself stays as it is) */
    int transpose;                     /* live transpose, semitones: the black keys in step mode */
    uint32_t rnd, tool_at; int tool;   /* the random generator; the last tool or transpose, for the screen */
    acid1_undo_t undo[16]; int undo_n;
    /* a chain: patterns played in turn (BTN_PAT held, the chain key, then the patterns in order); 0 or 1: none.
     * A new one is made in chain_new while the old one plays on, and takes over when BTN_PAT is let go. */
    uint8_t chain[16]; int chain_n, chain_i, chain_edit;
    uint8_t chain_new[16]; int chain_new_n;
    const char *version;               /* the firmware's build, shown on the settings page (NULL: not shown) */
    uint8_t cores;                     /* the firmware's cores in use, shown there too (0: not shown) */
    int8_t battery;                    /* 0..3 bars, 4 powered by a USB host, -1 not known (not shown) */
    float character;                   /* 0..1: 0 the approved sound; 0.5 the ladder's pairs a little unequal and
                                          the cutoff's control leaking through (the listening test's B); 1 four
                                          times that */
    uint8_t mnote[8], mvel[8]; int mn; /* MIDI notes held, oldest first: the newest sounds */
    float bend;                        /* semitones */
    uint8_t mlast[3]; uint32_t mlast_ms; int mlast_n;   /* the last channel message seen on any channel (screen) */
#if ACID1_FACE
    int16_t scope[2048]; uint32_t scope_w, scope_ph;   /* every 2nd voice sample (85 ms at 48 kHz), for the face's mouth */
#endif
    uint8_t face_off;                  /* 1: no acid face behind the roll (a tap on BTN_SLIDE on the settings page), for
                                          whoever a moving, flashing picture bothers; 0: on */
    int oct_down, oct_moved;           /* OCT- (1) and OCT+ (2) held; the first one moved the pattern */
} acid1_t;

enum { GEN_MINOR, GEN_PHRYGIAN, GEN_DORIAN, GEN_PENTA, GEN_BLUES, NGEN };
enum { TOOL_NONE, TOOL_NEW, TOOL_UNDO, TOOL_NOUNDO, TOOL_VARY, TOOL_TRANSPOSE, TOOL_ROTL, TOOL_ROTR, TOOL_CLEAR,
       TOOL_CHAIN, TOOL_OCTUP, TOOL_OCTDN, TOOL_OCTHI, TOOL_OCTLO,    /* the whole pattern an octave; HI, LO: no room */
       TOOL_FXPAGE, TOOL_FXALL, TOOL_FXUNDO, TOOL_FXREDO, TOOL_FXNOUNDO };
/* BTN_PAT held, the black keys left to right: new line, undo, vary | rotate left, rotate right | clear, chain */
enum { BK_NEW, BK_UNDO, BK_VARY, BK_ROTL, BK_ROTR, BK_CLEAR, BK_CHAIN, NBK };
/* BTN_FX held, the same places: this page back to its start, undo (and again: redo), every effect back to its start */
#define FXK_PAGE BK_NEW
#define FXK_UNDO BK_UNDO
#define FXK_ALL  BK_CLEAR
extern const char *const acid1_scale_name[NGEN];
/* the mute's trance gates, by SELECT while BTN_MUTE is held: 0 the plain mute. A gate's number (what is saved) is
 * its place in acid1_gate_name; SELECT walks them in acid1_gate_order: the mute, the ones a mix drops on the beat,
 * the slow ones, the odd ones */
#define NGATE 10
extern const char *const acid1_gate_name[NGATE];
extern const uint8_t acid1_gate_order[NGATE];   /* SELECT's n-th click from the left end: this gate */
int acid1_gate_rank(int gate);                  /* and back: where a gate sits in SELECT's order (0: the mute) */
/* does the gate let the 303 through at pos (steps into a bar of 16, 0 up to 16)? the plain mute never does */
int acid1_gate_open(int gate, float pos);
/* where the gate is now, in steps into the bar (the sequencer's grid when it runs) */
float acid1_gate_pos(const acid1_t *a);
extern const int8_t acid1_transpose_of[11];   /* the black keys, left to right */
int acid1_black_index(int key);              /* 0..10 for a black key, -1 for a white one */

#define MIDI_ACC_VEL 100               /* a note's velocity above this: an accent (the 303's accent is on or off) */
#define MIDI_BEND 2.f                  /* pitch bend range, semitones */
/* the CCs: the 303's knobs on Roland's numbers (the TB-3's cutoff 74, resonance 71, env mod 12, accent 16; decay 75
 * as Roland's synths), then the strip's. role: a knob role, or -1; fx: an fx.h knob, or -1. */
typedef struct { uint8_t cc; int8_t role, fx; const char *name; } acid1_cc_t;
extern const acid1_cc_t acid1_cc_map[];
extern const int acid1_cc_n;

void acid1_init(acid1_t *a, float sr, const v303_quality_t *q);
void acid1_button(acid1_t *a, int label, int down, uint32_t now_ms);
void acid1_key(acid1_t *a, int key, int down, uint32_t now_ms);
void acid1_encoder(acid1_t *a, int role, int clicks, uint32_t now_ms);
void acid1_render(acid1_t *a, float *out, int n);
void acid1_leds(const acid1_t *a, uint32_t now_ms, uint8_t key_led[27], uint8_t btn_led[NB]);
void acid1_select(acid1_t *a, int pattern);     /* as a press of the pattern's key with BTN_PAT held */
void acid1_set_tempo(acid1_t *a, float bpm);    /* 40..300 */
void acid1_set_knob(acid1_t *a, int role, float v);   /* 0..1, at once (restoring a saved project) */
/* MIDI in: clock (0xF8), START (0xFA), CONTINUE (0xFB) and STOP (0xFC); other bytes are ignored. Call between
 * acid1_render calls; a tick counts from the start of the next block. */
void acid1_midi_in(acid1_t *a, uint8_t byte, uint32_t now_ms);
/* MIDI in, a channel message (status 0x80-0xEF, its data bytes; d2 0 for one-byte messages): on the channel set
 * with BTN_MIDI, notes, CCs, Program Change and pitch bend; any channel's is shown while BTN_MIDI is held */
void acid1_midi_msg(acid1_t *a, uint8_t st, uint8_t d1, uint8_t d2, uint32_t now_ms);
void acid1_poll(acid1_t *a, uint32_t now_ms);   /* now and then: notices a clock that has stopped coming */
int  acid1_midi_out(acid1_t *a, uint8_t *buf, int max);   /* the bytes to send since the last call */
int  acid1_white_key(int step);         /* note key (0..26) of a step, and back: */
int  acid1_step_of_key(int key);        /*   -1 for a black key */

#endif
