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
#define BTN_FINE   B_HOME         /* on the 303's page, held: the mute; elsewhere a tap (no knob turned): back to
                                     the 303's page */
#define BTN_ACC    B_FX           /* held: steps pressed get an accent (step mode) or are played in with one;
                                     pressed on its own in play-in mode: accent on the note just entered */
#define BTN_SLIDE  B_SCL          /* the same for slide */
#define BTN_MODE   B_REC          /* step mode -> play-in mode -> free play -> step mode */
#define BTN_STRIP  B_ENV          /* the channel strip's pages and back (only where a host runs the strip):     */
#define BTN_DIGI   B_EDIT         /*   ENV the drive page, EDIT the digital page, ARP the master page; the same */
#define BTN_MASTER B_ARP          /*   button again goes back to the 303's knobs (EDIT: first to the delay page, then
                                     the hall page) */
#define BTN_MIDI   B_GLO          /* tapped: the settings page and back; held: the white keys set the MIDI channel
                                      (1-16) and the screen shows what arrives */
#define PAGE_SETTINGS 4            /* a->page: the settings page (every host: it needs no strip) */
#define PAGE_DELAY 5               /* a->page: the delay page (EDIT twice) */
#define PAGE_HALL 6                /* a->page: the hall page (EDIT three times) */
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
    int fine, fine_used;               /* BTN_FINE (HOME) held; a knob turned meanwhile (no tap on release) */
    uint32_t fine_at;
    /* the mute: the 303 silent before the strip (the delay's echoes ring on). Held BTN_FINE on the 303's page, or
     * CC 27; on at once, back on the next step (or now, if let go in a step's first third) */
    int muted, mute_home, mute_cc, unmute_pending;
    int throw_btn, throw_cc;           /* the delay's throw: LFO held on its page, CC 26 (fx.throw_on: either) */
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
} acid1_t;

enum { GEN_MINOR, GEN_PHRYGIAN, GEN_DORIAN, GEN_PENTA, GEN_BLUES, NGEN };
enum { TOOL_NONE, TOOL_NEW, TOOL_UNDO, TOOL_NOUNDO, TOOL_VARY, TOOL_TRANSPOSE, TOOL_ROTL, TOOL_ROTR, TOOL_CLEAR,
       TOOL_CHAIN };
/* BTN_PAT held, the black keys left to right: new line, undo, vary | rotate left, rotate right | clear, chain */
enum { BK_NEW, BK_UNDO, BK_VARY, BK_ROTL, BK_ROTR, BK_CLEAR, BK_CHAIN, NBK };
extern const char *const acid1_scale_name[NGEN];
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
