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

/* buttons, by printed label (Sloop's panel.c order) */
enum { B_FX, B_SCL, B_ENV, B_LFO, B_EDIT, B_GLO, B_HOME, B_SAVE, B_ARP, B_SEQ, B_PLAY, B_REC,
       B_OCTDN, B_OCTUP, NB };
/* encoders, by role; the MASTER volume knob is analog and never reaches the firmware */
enum { EN_SELECT, EN_ALGO, EN_PRESET, EN_K1, EN_K2, EN_K3, EN_K4, NE };

/* what ACID-1 puts on them (placeholders for the buttons until they are tried on the device) */
#define KN_SPEED   EN_SELECT      /* knob speed: how far the other knobs move a click */
#define KN_ACCENT  EN_ALGO
#define KN_TUNING  EN_PRESET      /* held step: that step's pitch, a semitone a click */
#define KN_CUTOFF  EN_K1
#define KN_RESO    EN_K2
#define KN_ENVMOD  EN_K3
#define KN_DECAY   EN_K4
#define BTN_WAVE   B_LFO          /* saw / square */
#define BTN_FINE   B_HOME         /* hold: every knob extra fine */
#define BTN_ACC    B_FX           /* held: steps pressed get an accent (step mode) or are played in with one;
                                     pressed on its own in play-in mode: accent on the note just entered */
#define BTN_SLIDE  B_SCL          /* the same for slide */
#define BTN_MODE   B_REC          /* step mode <-> play-in mode */

#define FOCUS_TEMPO NE              /* acid1_t.focus: PLAY held and a knob turned */
#define SEQ_STEPS 16
#define TAP_MS 350u                   /* a press shorter than this is a tap; longer is a hold */
enum { ST_NOTE = 1, ST_ACC = 2, ST_SLIDE = 4 };
typedef struct { uint8_t flags; uint8_t pitch; } step_t;     /* pitch: MIDI note */

/* light levels for a key or button; LED_BLINK may be or-ed in */
enum { LED_OFF = 0, LED_BACK = 1, LED_GLOW = 2, LED_FULL = 3, LED_BLINK = 0x80 };

typedef struct {
    float sr;
    v303_t voice;
    v303_params_t p;
    /* sequencer */
    step_t step[SEQ_STEPS];
    float bpm;
    int running, pos;                  /* pos: the step sounding */
    int fresh;                         /* the first step since PLAY: nothing is sounding to slide from */
    int64_t t;                         /* samples rendered since power-on */
    int64_t last_step_at, next_step_at, gate_off_at;   /* absolute samples; gate_off_at < 0: none */
    double step_len, step_frac;        /* samples a step, and the fraction carried to the next one */
    int preview;                       /* a note sounding for a held key while stopped */
    /* knobs: targets (what the screen shows) and smoothed values (what the voice hears) */
    float kv[NE], ks[NE];
    uint32_t k_ms[NE]; int k_dir[NE];
    /* keys and modes */
    int playin;                        /* 0 step mode, 1 play-in mode */
    int held_step;                     /* a white key held in step mode, -1 none */
    int held_used;                     /* the held step's pitch or octave was changed (no tap on release) */
    uint32_t held_since;               /* a release counts as a tap only after a short press (< TAP_MS) */
    int no_preview;                    /* tests: keys do not sound while stopped */
    int write_pos, entry_oct;          /* play-in mode */
    int last_written;
    int play_down, play_used;          /* PLAY held: a knob turned meanwhile nudges the tempo */
    int fine;                          /* BTN_FINE held */
    int acc_down, slide_down;          /* BTN_ACC / BTN_SLIDE held: a step key pressed meanwhile gets that mark */
    int acc_used, slide_used;          /* a key was marked while it was held (no toggle on release) */
    int focus;                         /* the control last turned, for the screen: an encoder role, FOCUS_TEMPO, -1 */
    uint32_t focus_ms;
    uint32_t now_ms;
} acid1_t;

void acid1_init(acid1_t *a, float sr, const v303_quality_t *q);
void acid1_button(acid1_t *a, int label, int down, uint32_t now_ms);
void acid1_key(acid1_t *a, int key, int down, uint32_t now_ms);
void acid1_encoder(acid1_t *a, int role, int clicks, uint32_t now_ms);
void acid1_render(acid1_t *a, float *out, int n);
void acid1_leds(const acid1_t *a, uint32_t now_ms, uint8_t key_led[27], uint8_t btn_led[NB]);
int  acid1_white_key(int step);         /* note key (0..26) of a step, and back: */
int  acid1_step_of_key(int key);        /*   -1 for a black key */

#endif
