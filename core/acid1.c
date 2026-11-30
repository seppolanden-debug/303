/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1: see acid1.h. */
#include "acid1.h"
#include <math.h>
#include <string.h>

static const int8_t WHITE_KEY[SEQ_STEPS] = { 0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26 };
int acid1_white_key(int step) { return (step >= 0 && step < SEQ_STEPS) ? WHITE_KEY[step] : -1; }
int acid1_step_of_key(int key)
{
    for (int s = 0; s < SEQ_STEPS; s++) if (WHITE_KEY[s] == key) return s;
    return -1;
}

#define DEFAULT_PITCH 36          /* a new step's note: C2 */
#define KEY_BASE 29               /* play-in mode: the lowest key (F3 on the panel) plays F1 */

static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

static void apply_knobs(acid1_t *a, const float *k)
{
    a->p.cutoff = k[KN_CUTOFF];
    a->p.resonance = k[KN_RESO];
    a->p.envmod = k[KN_ENVMOD];
    a->p.decay = k[KN_DECAY];
    a->p.accent = k[KN_ACCENT];
    a->p.tune = k[KN_TUNING] * 24.f - 12.f;
}

static void set_tempo(acid1_t *a, float bpm)
{
    a->bpm = clampf(bpm, 40.f, 300.f);
    a->step_len = (double)a->sr * 60.0 / (double)a->bpm / 4.0;
}

void acid1_init(acid1_t *a, float sr, const v303_quality_t *q)
{
    memset(a, 0, sizeof *a);
    a->sr = sr;
    v303_init(&a->voice, sr, q);
    v303_default_params(&a->p);
    a->voice.osc_norm = 0.688f;          /* the levels the approved renders used (acid303.py) */
    a->voice.makeup = 8.87f;
    a->kv[KN_CUTOFF] = a->p.cutoff; a->kv[KN_RESO] = a->p.resonance; a->kv[KN_ENVMOD] = a->p.envmod;
    a->kv[KN_DECAY] = a->p.decay; a->kv[KN_ACCENT] = a->p.accent; a->kv[KN_TUNING] = 0.5f;
    a->kv[KN_SPEED] = 0.5f;
    memcpy(a->ks, a->kv, sizeof a->ks);
    apply_knobs(a, a->ks);
    v303_set_params(&a->voice, &a->p);
    for (int s = 0; s < SEQ_STEPS; s++) a->step[s].pitch = DEFAULT_PITCH;
    set_tempo(a, 138.f);
    a->held_step = -1;
    a->last_written = -1;
    a->gate_off_at = -1;
    a->focus = -1;
}

/* ------------------------------------------------------------------ knobs --- */
/* How far a click moves a knob (0..1 of its range): the knob-speed control sets the base, from 1/1024 (a
 * full sweep in 1024 clicks) to 1/16; a fast turn multiplies it (up to 8x, after Sloop's rule); FINE held
 * divides it by 8. */
static float click_size(acid1_t *a, int role, int clicks, uint32_t now)
{
    float base = exp2f(-10.f + 6.f * a->kv[KN_SPEED]);
    int dir = clicks > 0 ? 1 : -1, n = clicks > 0 ? clicks : -clicks;
    uint32_t dt = (now - a->k_ms[role]) / (uint32_t)n;           /* ms a click in this turn */
    float m = 1.f;
    if (a->k_ms[role] && a->k_dir[role] == dir && dt < 60u) m = clampf(80.f / (float)(dt ? dt : 1u), 1.f, 8.f);
    a->k_ms[role] = now; a->k_dir[role] = dir;
    if (a->fine) m /= 8.f;
    return base * m;
}

static void preview(acid1_t *a, int pitch, int on)
{
    if (a->running || a->no_preview) return;
    if (on) { v303_note_on(&a->voice, pitch, 0.f, 0); a->preview = 1; }
    else if (a->preview) { v303_gate_off(&a->voice); a->preview = 0; }
}

void acid1_encoder(acid1_t *a, int role, int clicks, uint32_t now)
{
    if (!clicks || role < 0 || role >= NE) return;
    a->now_ms = now;
    if (a->play_down) {                                   /* PLAY held: any knob nudges the tempo */
        set_tempo(a, a->bpm + (float)clicks);
        a->play_used = 1;
        a->focus = FOCUS_TEMPO; a->focus_ms = now;
        return;
    }
    if (role == KN_TUNING && a->held_step >= 0) {        /* a held step: its pitch, a semitone a click */
        step_t *s = &a->step[a->held_step];
        int pch = (int)s->pitch + clicks;
        s->pitch = (uint8_t)(pch < 24 ? 24 : pch > 72 ? 72 : pch);
        s->flags |= ST_NOTE;
        a->held_used = 1;
        a->focus = -1;                                    /* the screen shows the held step instead */
        preview(a, s->pitch, 1);
        return;
    }
    a->focus = role; a->focus_ms = now;
    if (role == KN_SPEED) {                               /* the knob speed itself: 32 clicks end to end */
        a->kv[KN_SPEED] = clampf(a->kv[KN_SPEED] + (float)clicks / 32.f, 0.f, 1.f);
        return;
    }
    a->kv[role] = clampf(a->kv[role] + (float)clicks * click_size(a, role, clicks, now), 0.f, 1.f);
}

/* ------------------------------------------------------------- keys, buttons --- */
static uint8_t next_state(uint8_t f)                      /* the tap cycle */
{
    if (!(f & ST_NOTE)) return ST_NOTE;
    switch (f & (ST_ACC | ST_SLIDE)) {                    /* note, accent, accent + slide, slide: each tap adds */
    case 0: return ST_NOTE | ST_ACC;                      /* until the 4th, which takes the accent away */
    case ST_ACC: return ST_NOTE | ST_ACC | ST_SLIDE;
    case ST_ACC | ST_SLIDE: return ST_NOTE | ST_SLIDE;
    default: return 0;                                    /* back to a rest */
    }
}

/* Accent and/or Slide held, a step pressed: those marks go on (the step becomes a note), or off if it has them all */
static uint8_t mark(uint8_t f, int acc, int slide)
{
    uint8_t m = (uint8_t)((acc ? ST_ACC : 0) | (slide ? ST_SLIDE : 0));
    if (!(f & ST_NOTE)) return (uint8_t)(ST_NOTE | m);
    return (f & m) == m ? (uint8_t)(f & ~m) : (uint8_t)(f | m);
}

static void marks_used(acid1_t *a) { if (a->acc_down) a->acc_used = 1; if (a->slide_down) a->slide_used = 1; }

void acid1_key(acid1_t *a, int key, int down, uint32_t now)
{
    a->now_ms = now;
    if (key < 0 || key > 26) return;
    if (a->playin) {                                      /* play-in: every key writes the next note */
        int pitch = KEY_BASE + key + 12 * a->entry_oct;
        if (down) {
            step_t *s = &a->step[a->write_pos];
            s->pitch = (uint8_t)pitch;
            s->flags = (uint8_t)(ST_NOTE | (a->acc_down ? ST_ACC : 0) | (a->slide_down ? ST_SLIDE : 0));
            marks_used(a);
            a->last_written = a->write_pos;
            a->write_pos = (a->write_pos + 1) % SEQ_STEPS;
        }
        preview(a, pitch, down);
        return;
    }
    int st = acid1_step_of_key(key);
    if (st < 0) return;                                   /* step mode: black keys do nothing yet */
    if (down && (a->acc_down || a->slide_down)) {          /* Accent / Slide held: mark the step, no tap */
        a->step[st].flags = mark(a->step[st].flags, a->acc_down, a->slide_down);
        marks_used(a);
        a->held_step = st; a->held_used = 1; a->held_since = now;
        preview(a, a->step[st].pitch, 1);
    } else if (down) {
        a->held_step = st; a->held_used = 0; a->held_since = now;
        if (a->step[st].flags & ST_NOTE) preview(a, a->step[st].pitch, 1);
    } else if (st == a->held_step) {
        if (!a->held_used && now - a->held_since < TAP_MS) a->step[st].flags = next_state(a->step[st].flags);
        a->held_step = -1;
        preview(a, 0, 0);
    }
}

static void transport(acid1_t *a, int run)
{
    if (run && !a->running) {
        a->running = 1;
        a->pos = -1;
        a->fresh = 1;
        a->next_step_at = a->t;                           /* the first step at once */
        a->step_frac = 0.0;
        a->preview = 0;
    } else if (!run && a->running) {
        a->running = 0;
        v303_gate_off(&a->voice);
        a->gate_off_at = -1;
    }
}

void acid1_button(acid1_t *a, int label, int down, uint32_t now)
{
    a->now_ms = now;
    switch (label) {
    case B_PLAY:                                          /* acts on release, unless a knob nudged the tempo */
        if (down) { a->play_down = 1; a->play_used = 0; }
        else { if (a->play_down && !a->play_used) transport(a, !a->running); a->play_down = 0; }
        return;
    case BTN_FINE: a->fine = down; return;
    case BTN_WAVE: if (down) { a->p.square = !a->p.square; } return;
    case BTN_MODE: if (down) { a->playin = !a->playin; a->write_pos = 0; a->last_written = -1; a->held_step = -1; a->acc_used = a->slide_used = 1; } return;
    case B_OCTDN: case B_OCTUP:
        if (!down) return;
        if (!a->playin && a->held_step >= 0) {            /* a held step: an octave down / up */
            step_t *s = &a->step[a->held_step];
            int pch = (int)s->pitch + (label == B_OCTUP ? 12 : -12);
            if (pch >= 24 && pch <= 72) s->pitch = (uint8_t)pch;
            s->flags |= ST_NOTE;
            a->held_used = 1;
            preview(a, s->pitch, 1);
        } else if (a->playin) {
            a->entry_oct += label == B_OCTUP ? 1 : -1;
            if (a->entry_oct < -1) a->entry_oct = -1;
            if (a->entry_oct > 2) a->entry_oct = 2;
        }
        return;
    case BTN_ACC: case BTN_SLIDE: {
        int acc = label == BTN_ACC;
        int *held = acc ? &a->acc_down : &a->slide_down, *used = acc ? &a->acc_used : &a->slide_used;
        if (down) {
            *held = 1; *used = 0;
            if (!a->playin && a->held_step >= 0) {        /* a step held: mark it now */
                a->step[a->held_step].flags = mark(a->step[a->held_step].flags, acc, !acc);
                a->held_used = 1; *used = 1;
            }
        } else {
            /* play-in mode, pressed on its own (no key while held): the mark on the note just entered */
            if (*held && !*used && a->playin && a->last_written >= 0)
                a->step[a->last_written].flags ^= (uint8_t)(acc ? ST_ACC : ST_SLIDE);
            *held = 0;
        }
        return;
    }
    default: return;
    }
}

/* ------------------------------------------------------------------ audio --- */
static void step_event(acid1_t *a)
{
    a->pos = (a->pos + 1) % SEQ_STEPS;
    a->last_step_at = a->t;
    a->step_frac += a->step_len;
    int64_t whole = (int64_t)a->step_frac;
    a->step_frac -= (double)whole;
    a->next_step_at = a->t + whole;
    const step_t *s = &a->step[a->pos], *pv = &a->step[(a->pos + SEQ_STEPS - 1) % SEQ_STEPS];
    /* a slide on step 16 carries round into step 1, but not into the very first step after PLAY */
    if (s->flags & ST_NOTE) {
        int slide_in = !a->fresh && (pv->flags & ST_NOTE) && (pv->flags & ST_SLIDE);
        v303_note_on(&a->voice, s->pitch, (s->flags & ST_ACC) ? 1.f : 0.f, slide_in);
        /* the 303's gate: half a step; a slid step holds into the next (an eighth of a step past it) */
        a->gate_off_at = a->t + (int64_t)((s->flags & ST_SLIDE) ? a->step_len * 1.125 : a->step_len * 0.5);
    } else {
        v303_set_step_accent(&a->voice, 0.f);
    }
    a->fresh = 0;
}

void acid1_render(acid1_t *a, float *out, int n)
{
    /* the knobs glide to where they were turned (~10 ms), a block at a time */
    float c = 1.f - expf(-(float)n / (0.010f * a->sr));
    for (int r = 0; r < NE; r++) a->ks[r] += (a->kv[r] - a->ks[r]) * c;
    apply_knobs(a, a->ks);
    v303_set_params(&a->voice, &a->p);
    int i = 0;
    while (i < n) {
        int chunk = n - i;
        if (a->running) {
            int64_t ev = a->next_step_at;
            if (a->gate_off_at >= 0 && a->gate_off_at < ev) ev = a->gate_off_at;
            if (ev - a->t < chunk) chunk = (int)(ev - a->t);
        }
        if (chunk > 0) { v303_render(&a->voice, out + i, chunk, 0.f); i += chunk; a->t += chunk; }
        if (a->running) {
            if (a->gate_off_at >= 0 && a->t >= a->gate_off_at) { v303_gate_off(&a->voice); a->gate_off_at = -1; }
            if (a->t >= a->next_step_at) step_event(a);
        }
    }
}

/* ------------------------------------------------------------------ lights --- */
static uint8_t step_light(uint8_t f)
{
    if (!(f & ST_NOTE)) return LED_OFF;
    uint8_t lv = (f & ST_ACC) ? LED_FULL : LED_GLOW;
    return (f & ST_SLIDE) ? (uint8_t)(lv | LED_BLINK) : lv;
}

void acid1_leds(const acid1_t *a, uint32_t now, uint8_t key_led[27], uint8_t btn_led[NB])
{
    int blink_on = (now / 250u) % 2u == 0u;
    memset(key_led, LED_OFF, 27);
    for (int k = 0; k < 27; k++) if (acid1_step_of_key(k) < 0 && a->playin) key_led[k] = LED_BACK;
    /* Accent and/or Slide held in step mode: the lights show that layer only (lit: has it, backlight: a note without) */
    int layer = !a->playin && (a->acc_down || a->slide_down);
    uint8_t m = (uint8_t)((a->acc_down ? ST_ACC : 0) | (a->slide_down ? ST_SLIDE : 0));
    for (int s = 0; s < SEQ_STEPS; s++) {
        uint8_t f = a->step[s].flags, lv;
        if (layer) lv = !(f & ST_NOTE) ? LED_OFF : (f & m) == m ? LED_FULL : LED_BACK;
        else { lv = step_light(f); if (a->held_step == s) lv = LED_FULL; }
        if (a->playin && a->write_pos == s) lv = (uint8_t)(LED_FULL | LED_BLINK);
        if (a->running && a->pos == s) {                  /* the chase light: inverted for the first 40 % */
            double into = (double)(a->t - a->last_step_at) / a->step_len;
            if (into < 0.4) lv = (uint8_t)((lv & 3u) ? LED_OFF : LED_FULL);
        }
        if ((lv & LED_BLINK) && !blink_on) lv = LED_OFF;
        key_led[WHITE_KEY[s]] = (uint8_t)(lv & 3u);
    }
    for (int b = 0; b < NB; b++) btn_led[b] = LED_BACK;
    if (a->running) btn_led[B_PLAY] = LED_FULL;
    if (a->playin) btn_led[BTN_MODE] = LED_FULL;
    if (a->p.square) btn_led[BTN_WAVE] = LED_FULL;
    if (a->fine) btn_led[BTN_FINE] = LED_FULL;
    if (a->acc_down) btn_led[BTN_ACC] = LED_FULL;
    if (a->slide_down) btn_led[BTN_SLIDE] = LED_FULL;
}
