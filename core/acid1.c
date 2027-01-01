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

/* ------------------------------------------------------------ pattern tools --- */
const char *const acid1_scale_name[NGEN] = { "MINOR", "PHRYGIAN", "DORIAN", "PENTATONIC", "BLUES" };
/* the trance gates: each opens for `open` steps every `per` (from `off` into the bar), or on the steps of a 16-step
 * mask for three quarters of each. A gate's number is its place here, and that is what gets saved; SELECT walks
 * them in acid1_gate_order */
const char *const acid1_gate_name[NGATE] = { "MUTE", "1/2", "1/4", "OFFBEAT", "DOTTED", "1/8", "1/8T", "TRANCE", "1/16", "1/32" };
static const struct { float per, open, off; uint16_t mask; } GATE[NGATE] = {
    { 16.f, 0.f, 0.f, 0 },                                /* the plain mute: never open */
    { 8.f, 4.f, 0.f, 0 }, { 4.f, 2.f, 0.f, 0 }, { 4.f, 2.f, 2.f, 0 }, { 3.f, 1.5f, 0.f, 0 },
    { 2.f, 1.f, 0.f, 0 }, { 4.f / 3.f, 2.f / 3.f, 0.f, 0 },
    { 1.f, 0.75f, 0.f, 0x6D6Du },                         /* x.xx.xx.x.xx.xx. (bit n: step n) */
    { 1.f, 0.5f, 0.f, 0 }, { 0.5f, 0.25f, 0.f, 0 } };
/* SELECT's order (Tuomas, 6 Dec 2026): the plain mute, then what a live mix drops on the beat (the trance pattern,
 * 1/16, 1/32, 1/8, the dotted eighth), then the slow ones (1/4, 1/2), and the odd ones last (1/8T, the offbeat) */
const uint8_t acid1_gate_order[NGATE] = { 0, 7, 8, 9, 5, 4, 2, 1, 6, 3 };
int acid1_gate_rank(int gate)
{
    for (int i = 0; i < NGATE; i++) if (acid1_gate_order[i] == gate) return i;
    return 0;
}
int acid1_gate_open(int gate, float pos)
{
    if (gate <= 0 || gate >= NGATE) return 0;
    if (GATE[gate].mask) {
        int st = (int)pos & 15;
        return ((GATE[gate].mask >> st) & 1u) && pos - floorf(pos) < GATE[gate].open;
    }
    float p = pos - GATE[gate].off;
    if (p < 0.f) p += 16.f;
    return p - GATE[gate].per * floorf(p / GATE[gate].per) < GATE[gate].open;
}
float acid1_gate_pos(const acid1_t *a)
{
    if (!a->running || a->nsteps <= 0) return a->gate_pos;
    float fr = (float)(int32_t)(a->t - a->last_step_at) / a->step_len;   /* into this step (held at its end while
                                                                            a MIDI clock is late or has stopped) */
    fr = fr < 0.f ? 0.f : fr > 0.999f ? 0.999f : fr;
    return (float)((a->nsteps - 1) & 15) + fr;
}
static const int8_t SCALE[NGEN][8] = { { 0, 2, 3, 5, 7, 8, 10, -1 }, { 0, 1, 3, 5, 7, 8, 10, -1 }, { 0, 2, 3, 5, 7, 9, 10, -1 },
                                       { 0, 3, 5, 7, 10, -1 }, { 0, 3, 5, 6, 7, 10, -1 } };
/* the black keys, left to right (the panel's keys run from F: F# G# A# C# D# F# G# A# C# D# F#): what each
 * transposes by, the middle one none */
static const int8_t BLACK_KEY[11] = { 1, 3, 5, 8, 10, 13, 15, 17, 20, 22, 25 };
const int8_t acid1_transpose_of[11] = { -12, -7, -5, -3, -2, 0, 2, 3, 5, 7, 12 };
int acid1_black_index(int key) { for (int i = 0; i < 11; i++) if (BLACK_KEY[i] == key) return i; return -1; }

static uint32_t rnd_u(acid1_t *a) { uint32_t x = a->rnd ? a->rnd : 0x2545F491u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return a->rnd = x; }
static float rnd_f(acid1_t *a) { return (float)(rnd_u(a) >> 8) * (1.f / 16777216.f); }

/* undo: the pattern as it was before a tool or an edit. Edits to one pattern within 2 s make one undo step. */
static void undo_push(acid1_t *a, int idx, int edit, uint32_t now)
{
    if (edit && a->undo_n) {
        acid1_undo_t *t = &a->undo[a->undo_n - 1];
        if (t->edit && t->idx == idx && now - t->at < 2000u) { t->at = now; return; }
    }
    if (a->undo_n == (int)(sizeof a->undo / sizeof a->undo[0])) {
        for (int i = 1; i < a->undo_n; i++) a->undo[i - 1] = a->undo[i];
        a->undo_n--;
    }
    a->undo[a->undo_n].p = a->pat[idx]; a->undo[a->undo_n].idx = (int8_t)idx;
    a->undo[a->undo_n].edit = (uint8_t)edit; a->undo[a->undo_n].at = now;
    a->undo_n++;
}
static void edited(acid1_t *a, uint32_t now) { undo_push(a, a->cur, 1, now); }

static int undo_pop(acid1_t *a)
{
    if (!a->undo_n) return 0;
    a->undo_n--;
    a->pat[a->undo[a->undo_n].idx] = a->undo[a->undo_n].p;
    return 1;
}

/* the pattern's root: its first note, else A1 */
static int root_of(const acid1_t *a)
{
    for (int i = 0; i < a->pat[a->cur].len; i++) if (a->step[i].flags & ST_NOTE) return a->step[i].pitch;
    return 33;
}
static int scale_n(int sc) { int n = 0; while (n < 8 && SCALE[sc][n] >= 0) n++; return n; }

/* a scale tone, weighted the way acid lines lean: the root most, then the fifth, the minor seventh and third */
static int pick_tone(acid1_t *a, int root)
{
    int sc = a->gen_scale, n = scale_n(sc);
    float w[8], sum = 0.f;
    for (int i = 0; i < n; i++) {
        int d = SCALE[sc][i];
        w[i] = d == 0 ? 6.f : d == 7 ? 2.f : (d == 10 || d == 3) ? 1.5f : d == 5 ? 1.f : 0.8f;
        sum += w[i];
    }
    float r = rnd_f(a) * sum; int i = 0;
    while (i < n - 1 && r >= w[i]) { r -= w[i]; i++; }
    /* the octave: the root often up one, the low degrees (to the third) sometimes up, the fifth and above
     * sometimes down below the root: a line from a fourth under the root to a tenth over it */
    float o = rnd_f(a);
    int d = SCALE[sc][i], oct = d == 0 ? (o < 0.25f ? 12 : 0) : d <= 3 ? (o < 0.15f ? 12 : 0) : d >= 7 ? (o < 0.2f ? -12 : 0) : 0;
    int pch = root + d + oct;
    while (pch > 72) pch -= 12;
    while (pch < 24) pch += 12;
    return pch;
}

/* a new line into the current pattern, its length kept: step 1 always the root */
static void gen_line(acid1_t *a)
{
    int root = root_of(a), len = a->pat[a->cur].len;
    for (int i = 0; i < len; i++) {
        step_t *st = &a->step[i];
        int note = i == 0 || rnd_f(a) < a->gen_notes;
        st->pitch = (uint8_t)(i == 0 ? root : pick_tone(a, root));
        st->flags = !note ? 0 : (uint8_t)(ST_NOTE | (rnd_f(a) < 0.6f * a->gen_accents ? ST_ACC : 0)
                                                   | (rnd_f(a) < 0.5f * a->gen_slides ? ST_SLIDE : 0));
    }
}

/* a variation of steps src into dst: about amount x 30 % of the steps change, each in one way: another scale
 * tone, its slide or accent turned over, now and then a note dropped or a rest filled */
static void vary_into(acid1_t *a, const step_t *src, step_t *dst, float amount)
{
    int root = root_of(a), len = a->pat[a->cur].len;
    for (int i = 0; i < SEQ_STEPS; i++) dst[i] = src[i];
    for (int i = 0; i < len; i++) {
        if (rnd_f(a) >= 0.3f * amount) continue;
        step_t *st = &dst[i];
        float r = rnd_f(a);
        if (!(st->flags & ST_NOTE)) { if (r < 0.5f) { st->flags = ST_NOTE; st->pitch = (uint8_t)pick_tone(a, root); } continue; }
        if (r < 0.5f) st->pitch = (uint8_t)pick_tone(a, root);
        else if (r < 0.7f) st->flags ^= ST_SLIDE;
        else if (r < 0.9f) st->flags ^= ST_ACC;
        else if (i > 0) st->flags = 0;
    }
}

static void tool(acid1_t *a, int t, uint32_t now) { a->tool = t; a->tool_at = now; }

/* the effects' settings (knobs and Selects), taken and put back: the undo of a reset swaps them, so undo pressed again
 * is a redo and nothing is ever lost */
static void fxset_take(const fxp_t *p, acid1_fxset_t *s)
{
    memcpy(s->k, p->k, sizeof s->k); s->pedal = p->pedal; memcpy(s->sel, p->sel, sizeof s->sel);
}
static void fxset_put(fxp_t *p, const acid1_fxset_t *s)
{
    memcpy(p->k, s->k, sizeof s->k); p->pedal = s->pedal; memcpy(p->sel, s->sel, sizeof s->sel);
}
/* BTN_FX held, a black key: this page back to its start (on an effect page), undo / redo, or every effect back to its
 * start. The FM-1 saves 2 s after a change, so a slip would be kept at once: hence the undo. */
static void fx_tool(acid1_t *a, int bi, uint32_t now)
{
    if (bi == FXK_PAGE || bi == FXK_ALL) {
        int pg = acid1_fx_page(a->page);
        if (bi == FXK_PAGE && pg < 0) return;            /* the 303's page or the settings: no effect page to reset */
        fxset_take(&a->fx, &a->fx_undo); a->fx_undo_ok = 1; a->fx_undone = 0;
        if (bi == FXK_PAGE) { fx_reset_page(&a->fx, pg); a->fx_tool_page = a->page; tool(a, TOOL_FXPAGE, now); }
        else { for (int g = 0; g < FX_PAGES; g++) fx_reset_page(&a->fx, g); tool(a, TOOL_FXALL, now); }
    } else if (bi == FXK_UNDO) {
        if (!a->fx_undo_ok) { tool(a, TOOL_FXNOUNDO, now); return; }
        acid1_fxset_t t;
        fxset_take(&a->fx, &t); fxset_put(&a->fx, &a->fx_undo); a->fx_undo = t;
        a->fx_undone = !a->fx_undone;
        tool(a, a->fx_undone ? TOOL_FXUNDO : TOOL_FXREDO, now);
    }
}
#define KEY_BASE 29               /* play-in mode: the lowest key (F3 on the panel) plays F1 */

static float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static void midi_put(acid1_t *a, uint8_t b) { if (a->mout_n < (int)sizeof a->mout) a->mout[a->mout_n++] = b; }
static int pat_len(const acid1_t *a) { return a->pat[a->cur].len; }

static void apply_knobs(acid1_t *a, const float *k)
{
    a->p.cutoff = k[KN_CUTOFF];
    a->p.resonance = k[KN_RESO];
    a->p.envmod = k[KN_ENVMOD];
    a->p.decay = k[KN_DECAY];
    a->p.accent = k[KN_ACCENT];
    a->p.tune = k[KN_TUNING] * 24.f - 12.f + a->bend;
}

static void set_tempo(acid1_t *a, float bpm)
{
    a->bpm = clampf(bpm, 40.f, 300.f);
    a->step_len = (float)a->sr * 60.f / a->bpm / 4.f;
}

void acid1_set_tempo(acid1_t *a, float bpm) { set_tempo(a, bpm); }
void acid1_set_knob(acid1_t *a, int role, float v)
{
    if (role < 0 || role >= NE) return;
    a->kv[role] = a->ks[role] = clampf(v, 0.f, 1.f);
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
    for (int p = 0; p < NPAT; p++) {
        a->pat[p].len = SEQ_STEPS;
        for (int s = 0; s < SEQ_STEPS; s++) a->pat[p].step[s].pitch = DEFAULT_PITCH;
    }
    a->step = a->pat[0].step;
    a->next = -1; a->pat_src = -1;
    a->gen_scale = GEN_MINOR; a->gen_notes = 0.75f; a->gen_slides = 0.4f; a->gen_accents = 0.4f;
    a->tick_at = INT64_MAX;
    set_tempo(a, 138.f);
    a->held_step = -1;
    a->last_written = -1;
    a->gate_off_at = -1;
    a->focus = -1;
    a->mute_g = 1.f; a->battery = -1;
    a->fx_last = 1;                                       /* FX first opens the drive page, the chain's start */
    fx_defaults(&a->fx);
}

/* ------------------------------------------------------------------ knobs --- */
/* How far a click moves a knob (0..1 of its range): the knob-speed control sets the base, from 1/1024 (a
 * full sweep in 1024 clicks) to 1/16; a fast turn multiplies it (up to 8x, after Sloop's rule). */
static float click_size(acid1_t *a, int role, int clicks, uint32_t now)
{
    float base = exp2f(-10.f + 6.f * a->kv[KN_SPEED]);
    int dir = clicks > 0 ? 1 : -1, n = clicks > 0 ? clicks : -clicks;
    uint32_t dt = (now - a->k_ms[role]) / (uint32_t)n;           /* ms a click in this turn */
    float m = 1.f;
    if (a->k_ms[role] && a->k_dir[role] == dir && dt < 60u) m = clampf(80.f / (float)(dt ? dt : 1u), 1.f, 8.f);
    a->k_ms[role] = now; a->k_dir[role] = dir;
    return base * m;
}

/* the tuning knob: on a grid of cents that divides the octave, its step set by the knob speed (1 cent at its
 * slowest, a semitone at its fastest), a fast turn whole multiples of it; every move lands back on the grid,
 * so the ends and a change of speed never leave it off by a fraction (5 Dec 2026: 1.5 then 1 a click, and
 * off its place after a trip to the end) */
static void tune_click(acid1_t *a, int clicks, uint32_t now)
{
    static const float STEP[7] = { 1.f, 2.f, 5.f, 10.f, 25.f, 50.f, 100.f };               /* cents */
    float step = STEP[(int)(a->kv[KN_SPEED] * 6.999f)];
    float m = click_size(a, KN_TUNING, clicks, now) / exp2f(-10.f + 6.f * a->kv[KN_SPEED]);  /* the turn's speed-up */
    int mult = (int)(m + 0.5f);
    float cents = a->kv[KN_TUNING] * 2400.f - 1200.f, q = cents / step;
    /* off the grid (a slower step's leftover): the first click lands on the grid point that way */
    if (clicks > 0) cents = (floorf(q + 1e-3f) + (float)(clicks * mult)) * step;
    else cents = (-floorf(1e-3f - q) + (float)(clicks * mult)) * step;     /* ceil, from floorf (the FM-1 has no ceilf) */
    cents = cents < -1200.f ? -1200.f : cents > 1200.f ? 1200.f : cents;
    a->kv[KN_TUNING] = (cents + 1200.f) / 2400.f;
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
#if ACID1_SECRET
    if (a->wave_down && role == EN_SELECT) {              /* Wave held, SELECT turned: saw, square, the secret supersaw */
        if (!a->wave_turned) { a->wave_turned = 1; a->p.square = a->wave_sq0; a->p.super = a->wave_sup0; }   /* the press undone */
        int w = (a->p.super ? 2 : a->p.square) + (clicks > 0 ? 1 : -1);
        w = w < 0 ? 0 : w > 2 ? 2 : w;
        a->p.square = w == 1; a->p.super = w == 2 ? 3 : 0;
        return;
    }
#endif
    if (a->mute_btn && role == EN_SELECT) {               /* the mute held: SELECT picks a trance gate, a click a gate */
        int r = acid1_gate_rank(a->gate) + (clicks > 0 ? 1 : -1);   /* a step along SELECT's order */
        a->gate = acid1_gate_order[r < 0 ? 0 : r >= NGATE ? NGATE - 1 : r];
        return;
    }
    if (a->play_down) {                                   /* PLAY held: any knob nudges the tempo */
        set_tempo(a, a->bpm + (float)clicks);
        a->play_used = 1;
        a->focus = FOCUS_TEMPO; a->focus_ms = now;
        return;
    }
    if (role == KN_TUNING && a->held_step >= 0) {        /* a held step: its pitch, a semitone a click */
        edited(a, now);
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
    if (a->page == PAGE_SETTINGS) {                       /* the settings page */
        float d = (float)clicks * click_size(a, role, clicks, now);
        if (role == EN_K1) a->character = clampf(a->character + d, 0.f, 1.f);
        else if (role == EN_ALGO) { int ch = a->mchan + (clicks > 0 ? 1 : -1); a->mchan = ch < 0 ? 0 : ch > 15 ? 15 : ch; }
        else if (role == EN_SELECT) { int sc = a->gen_scale + (clicks > 0 ? 1 : -1); a->gen_scale = sc < 0 ? 0 : sc >= NGEN ? NGEN - 1 : sc; }
        else if (role == EN_PRESET) a->gen_notes = clampf(a->gen_notes + d, 0.f, 1.f);
        else if (role == EN_K2) a->gen_slides = clampf(a->gen_slides + d, 0.f, 1.f);
        else if (role == EN_K3) a->gen_accents = clampf(a->gen_accents + d, 0.f, 1.f);
        else if (role == EN_K4) a->vary = clampf(a->vary + d, 0.f, 1.f);
        return;
    }
    if (acid1_fx_page(a->page) >= 0) {                    /* the strip's pages */
        static const int8_t FX_OF[FX_PAGES][NE] = {
            { -1, FX_GAIN, FX_TILT, FX_DRIVE, FX_FILTER, FX_BLEND, FX_LEVEL },
            { -1, FX_BITS, FX_RATE, FX_DJF, FX_DJRES, FX_MRATE, FX_MDEPTH },
            { -1, FX_COMP, FX_PUMPAMT, FX_ATT, FX_REL, FX_PMIX, FX_OUT },
            { -1, FX_DSEND, FX_DFB, FX_DLOW, FX_DHIGH, FX_DWOW, FX_DLEVEL },
            { -1, FX_RSEND, FX_RDECAY, FX_RLOW, FX_RHIGH, FX_RPRE, FX_RLEVEL } };
        if (role == EN_SELECT) {                          /* the page's choice: a click a choice */
            int fs = acid1_page_sel(a->page);
            int *sel = fs == FXS_PEDAL ? &a->fx.pedal : &a->fx.sel[fs];
            int v = *sel + (clicks > 0 ? 1 : -1), n = fx_nsel(fs);
            *sel = v < 0 ? 0 : v >= n ? n - 1 : v;
            return;
        }
        float *v = &a->fx.k[FX_OF[acid1_fx_page(a->page)][role]];
        *v = clampf(*v + (float)clicks * click_size(a, role, clicks, now), 0.f, 1.f);
        return;
    }
    if (role == KN_SPEED) {                               /* the knob speed itself: 32 clicks end to end */
        a->kv[KN_SPEED] = clampf(a->kv[KN_SPEED] + (float)clicks / 32.f, 0.f, 1.f);
        return;
    }
    if (role == KN_TUNING) { tune_click(a, clicks, now); return; }
    a->kv[role] = clampf(a->kv[role] + (float)clicks * click_size(a, role, clicks, now), 0.f, 1.f);
}

/* ------------------------------------------------------------- keys, buttons --- */
static void mnote_on(acid1_t *a, int note, int vel);
static void mnote_off(acid1_t *a, int note);

/* the pattern a step around: dir +1 every step one earlier (the first to the end), -1 one later */
static void rotate(acid1_t *a, int dir)
{
    int len = pat_len(a);
    step_t t[SEQ_STEPS];
    for (int i = 0; i < len; i++) t[i] = a->step[(i + dir + len) % len];
    for (int i = 0; i < len; i++) a->step[i] = t[i];
}

/* a pattern to play: now when stopped, else after the current one's last step */
static void pick(acid1_t *a, int p)
{
    if (a->running) { a->next = p == a->cur ? -1 : p; return; }
    a->cur = p; a->step = a->pat[p].step; a->next = -1;
    a->held_step = -1; a->write_pos = 0; a->last_written = -1;
}
static void chain_restart(acid1_t *a)                    /* PLAY or a MIDI START: from the chain's first pattern */
{
    if (a->chain_n < 2) return;
    a->chain_i = 0; a->cur = a->chain[0]; a->step = a->pat[a->cur].step; a->next = -1;
}

/* free play: let go of every key still sounding (leaving the mode) */
static void fp_release(acid1_t *a)
{
    for (int k = 0; k < 27; k++) if (a->fp_down & (1u << k)) mnote_off(a, a->fp_pitch[k]);
    a->fp_down = 0;
}
/* the mute let go of: back now if stopped or still in the first third of a step, else at the next step */
static void unmute_soon(acid1_t *a)
{
    int32_t since = (int32_t)(a->t - a->last_step_at);
    if (!a->running || (since >= 0 && (float)since < a->step_len / 3.f)) { a->muted = 0; a->unmute_pending = 0; }
    else a->unmute_pending = 1;
}
/* a trance gate in the mute's place: BTN_MUTE held (or just let go, until the next step), a gate picked, and no
 * CC 27 asking for silence */
static int gating(const acid1_t *a) { return a->muted && a->gate > 0 && !a->mute_cc && (a->mute_btn || a->unmute_pending); }
static void mute_apply(acid1_t *a, float *x, int n)        /* the 303's own output, before the strip */
{
    float g = a->mute_g;
    if (gating(a)) {                                      /* the gate's edges: 2 ms ramps, on the bar's grid */
        float pos = acid1_gate_pos(a), inc = 1.f / a->step_len, d = 1.f / (0.002f * a->sr);
        for (int i = 0; i < n; i++) {
            float tgt = acid1_gate_open(a->gate, pos) ? 1.f : 0.f;
            if (tgt > g) { g += d; if (g > 1.f) g = 1.f; } else if (tgt < g) { g -= d; if (g < 0.f) g = 0.f; }
            x[i] *= g;
            pos += inc; if (pos >= 16.f) pos -= 16.f;
        }
        a->mute_g = g; a->gate_pos = pos;
        return;
    }
    float tgt = a->muted ? 0.f : 1.f;
    if (g == tgt) {
        if (g == 0.f) for (int i = 0; i < n; i++) x[i] = 0.f;
        return;
    }
    float d = 1.f / (0.003f * a->sr);
    for (int i = 0; i < n; i++) {
        if (tgt > g) { g += d; if (g > 1.f) g = 1.f; } else { g -= d; if (g < 0.f) g = 0.f; }
        x[i] *= g;
    }
    a->mute_g = g;
}

static uint8_t next_state(uint8_t f)                      /* the tap cycle */
{
    if (!(f & ST_NOTE)) return ST_NOTE;
    switch (f & (ST_ACC | ST_SLIDE)) {                    /* note, slide, accent, accent + slide (Tuomas's order) */
    case 0: return ST_NOTE | ST_SLIDE;
    case ST_SLIDE: return ST_NOTE | ST_ACC;
    case ST_ACC: return ST_NOTE | ST_ACC | ST_SLIDE;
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
    if (!down && (a->fp_down & (1u << key))) {            /* a key that free play sounded: let go, whatever else is held */
        a->fp_down &= ~(1u << key);
        mnote_off(a, a->fp_pitch[key]);
        return;
    }
    if (a->fxb_down) {                                    /* BTN_FX held: white keys 1-5 are the effect pages, the black
                                                             keys the resets and their undo */
        int s = acid1_step_of_key(key), bi = acid1_black_index(key);
        if (down && s >= 0 && s < ACID1_NFXP && a->strip) { a->page = a->fx_last = acid1_fx_order(s); a->focus = -1; }
        if (down && bi >= 0 && a->strip) fx_tool(a, bi, now);
        if (down) a->fxb_used = 1;
        return;
    }
    if (a->mdown) {                                       /* BTN_MIDI held: a white key is a MIDI channel */
        int ch = acid1_step_of_key(key);
        if (down && ch >= 0) a->mchan = ch;
        a->mused = 1;
        return;
    }
    if (a->pat_down) {                                    /* BTN_PAT held: the white keys are the patterns */
        int p = acid1_step_of_key(key), bi = acid1_black_index(key);
        if (bi >= 0) {                                    /* ... and the black keys the tools */
            if (!down) return;
            a->rnd ^= now * 2654435761u;                  /* each press its own line */
            if (bi == BK_NEW) { undo_push(a, a->cur, 0, now); gen_line(a); tool(a, TOOL_NEW, now); }
            else if (bi == BK_UNDO) tool(a, undo_pop(a) ? TOOL_UNDO : TOOL_NOUNDO, now);
            else if (bi == BK_VARY) {
                step_t v[SEQ_STEPS];
                undo_push(a, a->cur, 0, now);
                vary_into(a, a->step, v, 1.f);
                for (int i = 0; i < SEQ_STEPS; i++) a->step[i] = v[i];
                tool(a, TOOL_VARY, now);
            } else if (bi == BK_ROTL || bi == BK_ROTR) {
                undo_push(a, a->cur, 0, now);
                rotate(a, bi == BK_ROTL ? 1 : -1);
                tool(a, bi == BK_ROTL ? TOOL_ROTL : TOOL_ROTR, now);
            } else if (bi == BK_CLEAR) {                  /* every step a rest at a new pattern's note; undo has the old line */
                undo_push(a, a->cur, 0, now);
                for (int i = 0; i < SEQ_STEPS; i++) { a->step[i].flags = 0; a->step[i].pitch = DEFAULT_PITCH; }
                tool(a, TOOL_CLEAR, now);
            } else if (bi == BK_CHAIN) {                  /* a new chain: the patterns pressed next, in order (the
                                                             one playing plays on until SEQ is let go) */
                a->chain_edit = 1; a->chain_new_n = 0; a->pat_src = -1;
            } else return;
            a->pat_src_used = 1; a->var_on = 0;
            return;
        }
        if (a->chain_edit) {                              /* making a chain: each pattern pressed joins it */
            if (down && p >= 0 && a->chain_new_n < (int)sizeof a->chain_new) a->chain_new[a->chain_new_n++] = (uint8_t)p;
            return;
        }
        if (down && p >= 0) {
            if (a->pat_src < 0) { a->pat_src = p; a->pat_src_used = 0; }
            else if (p != a->pat_src) { undo_push(a, p, 0, now); a->pat[p] = a->pat[a->pat_src]; a->pat_src_used = 1; }   /* a copy */
        } else if (!down) {
            if (p >= 0 && p == a->pat_src) { if (!a->pat_src_used) acid1_select(a, p); a->pat_src = -1; }
            else if (!a->playin && p >= 0 && p == a->held_step) a->held_step = -1;   /* held before BTN_PAT */
            preview(a, 0, 0);
        }
        return;
    }
    if (a->playin == 2) {                                 /* free play: the keys play the voice over the pattern */
        if (down) {
            int pitch = KEY_BASE + key + 12 * a->entry_oct;
            a->fp_pitch[key] = (uint8_t)pitch; a->fp_down |= 1u << key;
            mnote_on(a, pitch, a->acc_down ? 127 : 90);   /* ACCENT held: an accent; overlapping keys slide */
            marks_used(a);
        }
        return;
    }
    if (a->playin) {                                      /* play-in: every key writes the next note */
        int pitch = KEY_BASE + key + 12 * a->entry_oct;
        if (down) {
            edited(a, now);
            if (a->write_pos >= pat_len(a)) a->write_pos = 0;
            step_t *s = &a->step[a->write_pos];
            s->pitch = (uint8_t)pitch;
            s->flags = (uint8_t)(ST_NOTE | (a->acc_down ? ST_ACC : 0) | (a->slide_down ? ST_SLIDE : 0));
            marks_used(a);
            a->last_written = a->write_pos;
            a->write_pos = (a->write_pos + 1) % pat_len(a);
        }
        preview(a, pitch, down);
        return;
    }
    int st = acid1_step_of_key(key);
    if (st < 0) {                                         /* step mode: a black key transposes from the next step */
        int bi = acid1_black_index(key);
        if (down && bi >= 0) { a->transpose = acid1_transpose_of[bi]; tool(a, TOOL_TRANSPOSE, now); }
        return;
    }
    if (down && (a->acc_down || a->slide_down)) {          /* Accent / Slide held: mark the step, no tap */
        edited(a, now);
        a->step[st].flags = mark(a->step[st].flags, a->acc_down, a->slide_down);
        marks_used(a);
        a->held_step = st; a->held_used = 1; a->held_since = now;
        preview(a, a->step[st].pitch, 1);
    } else if (down) {
        a->held_step = st; a->held_used = 0; a->held_since = now;
        if (a->step[st].flags & ST_NOTE) preview(a, a->step[st].pitch, 1);
    } else if (st == a->held_step) {
        if (!a->held_used && now - a->held_since < TAP_MS) { edited(a, now); a->step[st].flags = next_state(a->step[st].flags); }
        a->held_step = -1;
        preview(a, 0, 0);
    }
}

static void transport(acid1_t *a, int run)
{
    if (run && !a->running) {
        chain_restart(a);
        a->running = 1;
        a->pos = -1;
        a->nsteps = 0;
        a->fresh = 1;
        a->step_frac = 0.0;
        a->preview = 0;
        if (a->ext) { a->next_step_at = INT64_MAX; a->ext_ticks = 0; }   /* the first step on the next tick */
        else { a->next_step_at = a->t; midi_put(a, 0xFA); }               /* the first step at once */
    } else if (!run && a->running) {
        a->running = 0;
        v303_gate_off(&a->voice);
        a->gate_off_at = -1;
        a->tick_at = INT64_MAX;
        if (!a->ext) midi_put(a, 0xFC);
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
    case BTN_HOME:                                        /* back to the 303's page */
        if (down) { a->page = 0; a->focus = -1; }
        return;
    case BTN_BYPASS:                                      /* the effects out, the next press back in */
        if (down && a->strip) a->fx.bypass = !a->fx.bypass;
        return;
    case BTN_MUTE:                                        /* held: silent at once, on any page, or the gate last
                                                             picked from the first sample */
        if (down) { a->mute_btn = 1; a->muted = 1; a->unmute_pending = 0; }
        else if (a->mute_btn) { a->mute_btn = 0; if (!a->mute_cc) unmute_soon(a); }
        return;
    case BTN_PAT:
        if (down) {
            a->pat_down = 1; a->pat_src = -1;
            if (!a->playin && a->held_step >= 0) {        /* a step held: the pattern ends there */
                a->pat[a->cur].len = (uint8_t)(a->held_step + 1);
                a->held_used = 1;
            }
        } else {
            a->pat_down = 0; a->pat_src = -1;
            if (a->chain_edit) {                          /* the chain made: two or more play in turn; one is a pick;
                                                             none ends the chain */
                int n = a->chain_new_n;
                a->chain_edit = 0;
                if (n >= 2) {
                    memcpy(a->chain, a->chain_new, (unsigned)n);
                    a->chain_i = 0; a->chain_n = n;
                    pick(a, a->chain[0]);
                    tool(a, TOOL_CHAIN, now);
                } else {
                    a->chain_n = 0; a->chain_i = 0;
                    if (n == 1) pick(a, a->chain_new[0]);
                }
            }
        }
        return;
    case BTN_WAVE:                                        /* on the settings page: the oscillator's start; on the delay
                                                             and hall pages, held: that one's throw */
        if (!down) {
            a->throw_btn = 0; a->fx.throw_on = a->throw_cc;
            a->rthrow_btn = 0; a->fx.rthrow_on = a->rthrow_cc;
            a->wave_down = 0;
            return;
        }
        if (a->page == PAGE_DELAY) { a->throw_btn = 1; a->fx.throw_on = 1; }
        else if (a->page == PAGE_HALL) { a->rthrow_btn = 1; a->fx.rthrow_on = 1; }
        else if (a->page == PAGE_SETTINGS) a->p.osc_reset = !a->p.osc_reset;
        else {
#if ACID1_SECRET
            a->wave_down = 1; a->wave_turned = 0; a->wave_sq0 = a->p.square; a->wave_sup0 = a->p.super;
            if (a->p.super) { a->p.super = 0; a->p.square = 0; return; }   /* a press from the secret wave: the saw */
#endif
            a->p.square = !a->p.square;
        }
        return;
    case BTN_FX:                                          /* acts on release, unless a white key picked a page */
        if (down) { a->fxb_down = 1; a->fxb_used = 0; return; }
        if (a->fxb_down && !a->fxb_used && a->strip) {
            int i = acid1_fx_index(a->page);
            a->page = a->fx_last = i >= 0 ? acid1_fx_order((i + 1) % ACID1_NFXP) : a->fx_last;
            a->focus = -1;
        }
        a->fxb_down = 0;
        return;
    case BTN_MIDI:                                        /* a tap: the settings page; held with a key: the channel */
        if (down) { a->mdown = 1; a->mused = 0; a->mdown_at = now; }
        else {
            a->mdown = 0;
            if (!a->mused && now - a->mdown_at < 600u) { a->page = a->page == PAGE_SETTINGS ? 0 : PAGE_SETTINGS; a->focus = -1; }
        }
        return;
    case BTN_MODE:                                        /* step -> play-in -> free play -> step */
        if (down) {
            if (a->playin == 2) fp_release(a);
            preview(a, 0, 0);                             /* a key's note held over the change: let go */
            a->playin = (a->playin + 1) % 3;
            a->write_pos = 0; a->last_written = -1; a->held_step = -1; a->acc_used = a->slide_used = 1;
        }
        return;
    case B_OCTDN: case B_OCTUP: {
        int bit = label == B_OCTUP ? 2 : 1, other = a->oct_down & ~bit;
        if (!down) { a->oct_down &= ~bit; return; }
        a->oct_down |= bit;
        if (a->pat_down) {                                /* SEQ held: the pattern a step shorter / longer */
            int len = a->pat[a->cur].len + (label == B_OCTUP ? 1 : -1);
            if (len >= 1 && len <= SEQ_STEPS) { edited(a, now); a->pat[a->cur].len = (uint8_t)len; }
            a->pat_src = -1;
            return;
        }
        if (!a->playin && a->held_step >= 0) {            /* a held step: an octave down / up */
            edited(a, now);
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
        } else if (other) {                               /* both (held: the FM-1's update mode): the first one taken back */
            if (a->oct_moved) undo_pop(a);
            a->oct_moved = 0;
        } else {                                          /* step mode, nothing held: the whole pattern, an octave */
            int d = label == B_OCTUP ? 12 : -12, room = 1;
            for (int i = 0; i < SEQ_STEPS; i++) {
                int pch = (int)a->step[i].pitch + d;
                if ((a->step[i].flags & ST_NOTE) && (pch < 24 || pch > 72)) room = 0;
            }
            a->oct_moved = room;
            if (room) {
                undo_push(a, a->cur, 0, now);
                for (int i = 0; i < SEQ_STEPS; i++) {     /* the rests too, so the next taps fit the line */
                    int pch = (int)a->step[i].pitch + d;
                    if (pch >= 24 && pch <= 72) a->step[i].pitch = (uint8_t)pch;
                }
                a->var_on = 0;
            }
            tool(a, room ? (d > 0 ? TOOL_OCTUP : TOOL_OCTDN) : (d > 0 ? TOOL_OCTHI : TOOL_OCTLO), now);
        }
        return;
    }
    case BTN_ACC: case BTN_SLIDE: {
        int acc = label == BTN_ACC;
        int *held = acc ? &a->acc_down : &a->slide_down, *used = acc ? &a->acc_used : &a->slide_used;
        if (down) {
            *held = 1; *used = 0;
            if (!a->playin && a->held_step >= 0) {        /* a step held: mark it now */
                edited(a, now);
                a->step[a->held_step].flags = mark(a->step[a->held_step].flags, acc, !acc);
                a->held_used = 1; *used = 1;
            }
        } else {
            /* play-in mode, pressed on its own (no key while held): the mark on the note just entered */
            if (!acc && *held && !*used && a->page == PAGE_SETTINGS) a->face_off = !a->face_off;   /* the settings page's FACE */
            else if (*held && !*used && a->playin == 1 && a->last_written >= 0)
                a->step[a->last_written].flags ^= (uint8_t)(acc ? ST_ACC : ST_SLIDE);
            *held = 0;
        }
        return;
    }
    default: return;
    }
}

void acid1_select(acid1_t *a, int p)
{
    if (p < 0 || p >= NPAT) return;
    a->chain_n = 0;                                       /* one pattern picked: no chain */
    pick(a, p);                                           /* (after the current pattern's last step if playing) */
}

/* ------------------------------------------------------------- MIDI clock --- */
void acid1_midi_in(acid1_t *a, uint8_t b, uint32_t now)
{
    switch (b) {
    case 0xF8:                                            /* a tick: 24 a beat, so a step every 6th */
        if (!a->ext) {                                    /* a clock arrives: it takes over */
            a->ext = 1; a->ext_last = -1; a->ext_tick = 0.0; a->ext_ticks = 0;
            a->tick_at = INT64_MAX;
            if (a->running) a->next_step_at = INT64_MAX;
        }
        a->ext_ms = now;
        if (a->ext_last >= 0) {
            float d = (float)(int32_t)(a->t - a->ext_last);   /* (through 32 bits: the FM-1 links no 64-bit helpers) */
            if (d > 0.f && d < (float)a->sr) a->ext_tick = a->ext_tick > 0.f ? a->ext_tick + 0.1f * (d - a->ext_tick) : d;
        }
        a->ext_last = a->t;
        if (a->ext_tick > 0.f) { a->step_len = 6.f * a->ext_tick; a->bpm = (float)a->sr * 60.f / (24.f * a->ext_tick); }
        if (a->running) { if (a->ext_ticks % 6 == 0) a->next_step_at = a->t; a->ext_ticks++; }
        return;
    case 0xFA: case 0xFB:                                 /* START from step 1, CONTINUE from where it stopped */
        if (!a->ext) { a->ext = 1; a->ext_last = -1; a->ext_tick = 0.0; }
        a->ext_ms = now;
        if (b == 0xFA || !a->running) {
            if (b == 0xFA) { a->pos = -1; a->nsteps = 0; chain_restart(a); }
            a->running = 1; a->fresh = 1; a->preview = 0;
        }
        a->ext_ticks = 0; a->next_step_at = INT64_MAX; a->tick_at = INT64_MAX;
        return;
    case 0xFC:                                            /* STOP (and any MIDI notes left hanging) */
        if (a->running) { a->running = 0; v303_gate_off(&a->voice); a->gate_off_at = -1; }
        if (a->mn) { a->mn = 0; v303_gate_off(&a->voice); }
        return;
    default: return;
    }
}

/* ------------------------------------------------------ MIDI notes, CCs, patterns --- */
const acid1_cc_t acid1_cc_map[] = {
    { 74, KN_CUTOFF, -1, "CUTOFF" }, { 71, KN_RESO, -1, "RESONANCE" }, { 12, KN_ENVMOD, -1, "ENV MOD" },
    { 75, KN_DECAY, -1, "DECAY" }, { 16, KN_ACCENT, -1, "ACCENT" }, { 104, KN_TUNING, -1, "TUNING" },
    { 17, -1, FX_DRIVE, "DRIVE" }, { 18, -1, FX_FILTER, "FILTER" }, { 19, -1, FX_BLEND, "BLEND" },
    { 20, -1, FX_LEVEL, "LEVEL" }, { 21, -1, FX_GAIN, "BX GAIN" }, { 22, -1, FX_TILT, "EQ TILT" },
    { 24, -1, FX_DSEND, "DLY SEND" }, { 25, -1, FX_DFB, "DLY FDBK" }, { 28, -1, FX_DLEVEL, "DLY LEVEL" },
    { 91, -1, FX_RSEND, "HALL SEND" }, { 30, -1, FX_RDECAY, "HALL DECAY" }, { 31, -1, FX_RLEVEL, "HALL LEVEL" },
    { 70, -1, -1, "WAVE" }, { 23, -1, -1, "PEDAL" }, { 26, -1, -1, "THROW" }, { 29, -1, -1, "HALL THROW" },
    { 27, -1, -1, "MUTE" }, { 85, -1, -1, "FX BYPASS" } };
const int acid1_cc_n = (int)(sizeof acid1_cc_map / sizeof acid1_cc_map[0]);

static void mnote_drop(acid1_t *a, int i)
{
    for (; i + 1 < a->mn; i++) { a->mnote[i] = a->mnote[i + 1]; a->mvel[i] = a->mvel[i + 1]; }
    a->mn--;
}

/* A note from MIDI takes the voice from the sequencer for as long as one is held. A note pressed while another is
 * held slides into it, as on the 303 (the gate stays up); letting go of the newest slides back to the one still
 * held; letting go of the last closes the gate. */
static void mnote_on(acid1_t *a, int note, int vel)
{
    for (int i = 0; i < a->mn; i++) if (a->mnote[i] == note) { mnote_drop(a, i); break; }
    if (a->mn == (int)sizeof a->mnote) mnote_drop(a, 0);
    int legato = a->mn > 0;
    a->mnote[a->mn] = (uint8_t)note; a->mvel[a->mn] = (uint8_t)vel; a->mn++;
    a->gate_off_at = -1; a->preview = 0;
    v303_note_on(&a->voice, note < 12 ? 12 : note > 108 ? 108 : note, vel > MIDI_ACC_VEL ? 1.f : 0.f, legato);
}

static void mnote_off(acid1_t *a, int note)
{
    int i = 0;
    while (i < a->mn && a->mnote[i] != note) i++;
    if (i == a->mn) return;
    int top = i == a->mn - 1;
    mnote_drop(a, i);
    if (!top) return;
    if (a->mn) {
        int n = a->mnote[a->mn - 1];
        v303_note_on(&a->voice, n < 12 ? 12 : n > 108 ? 108 : n, a->mvel[a->mn - 1] > MIDI_ACC_VEL ? 1.f : 0.f, 1);
    } else v303_gate_off(&a->voice);
}

/* Program Change: the pattern plays after the current one, as BTN_PAT + its key. One that arrives just after a new
 * loop has started (in the first third of its first step: a sequencer that sends it on the downbeat, a hair after
 * the clock) switches at once, the step played again from the new pattern, so it is never a pattern late. */
static void midi_pattern(acid1_t *a, int p)
{
    if (p < 0 || p >= NPAT) return;
    int32_t into = (int32_t)(a->t - a->last_step_at);
    if (a->running && p != a->cur && a->pos == 0 && into >= 0 && (float)into < a->step_len / 3.f) {
        a->cur = p; a->step = a->pat[p].step; a->next = -1; a->chain_n = 0;
        if (a->mn) return;
        const step_t *s = &a->step[0];
        a->var_on = 0;
        if (s->flags & ST_NOTE) {
            int pch = (int)s->pitch + a->transpose;
            v303_note_on(&a->voice, pch < 12 ? 12 : pch > 108 ? 108 : pch, (s->flags & ST_ACC) ? 1.f : 0.f, a->slid);
            a->gate_off_at = a->last_step_at + (int32_t)((s->flags & ST_SLIDE) ? a->step_len * 1.125f : a->step_len * 0.5f);
        } else { v303_gate_off(&a->voice); v303_set_step_accent(&a->voice, 0.f); a->gate_off_at = -1; }
        a->played = s->flags;
        return;
    }
    acid1_select(a, p);
}

void acid1_midi_msg(acid1_t *a, uint8_t st, uint8_t d1, uint8_t d2, uint32_t now)
{
    if (st < 0x80u || st >= 0xF0u) return;
    a->mlast[0] = st; a->mlast[1] = d1; a->mlast[2] = d2; a->mlast_ms = now; a->mlast_n++;
    if ((st & 15u) != (unsigned)a->mchan) return;
    d1 &= 0x7Fu; d2 &= 0x7Fu;
    switch (st & 0xF0u) {
    case 0x80: case 0x90:                                 /* a note on with velocity 0 is a note off */
        if ((st & 0xF0u) == 0x90u && d2) mnote_on(a, d1, d2); else mnote_off(a, d1);
        return;
    case 0xC0: midi_pattern(a, d1); return;
    case 0xE0: a->bend = (float)(((int)d2 << 7 | d1) - 8192) * (MIDI_BEND / 8192.f); return;
    case 0xB0:
        if (d1 == 120 || d1 == 123) { if (a->mn) { a->mn = 0; v303_gate_off(&a->voice); } return; }   /* all off */
        for (int i = 0; i < acid1_cc_n; i++) {
            const acid1_cc_t *c = &acid1_cc_map[i];
            if (c->cc != d1) continue;
            float v = d2 == 64 ? 0.5f : (float)d2 / 127.f;     /* 64 is the middle (tuning, tilt: none) */
            if (c->role >= 0) a->kv[c->role] = v;
            else if (c->fx >= 0) a->fx.k[c->fx] = v;
            else if (c->cc == 70) { a->p.square = d2 >= 64; a->p.super = 0; }
            else if (c->cc == 26) { a->throw_cc = d2 >= 64; a->fx.throw_on = a->throw_cc || a->throw_btn; }
            else if (c->cc == 29) { a->rthrow_cc = d2 >= 64; a->fx.rthrow_on = a->rthrow_cc || a->rthrow_btn; }
            else if (c->cc == 27) {                       /* the mute from a sequencer: on its trig, both ways */
                a->mute_cc = d2 >= 64;
                if (a->mute_cc) { a->muted = 1; a->unmute_pending = 0; }
                else if (!a->mute_btn) { a->muted = 0; a->unmute_pending = 0; }
            }
            else if (c->cc == 23) a->fx.pedal = d2 >= 64 ? PEDAL_RAT : PEDAL_OFF;
            else if (c->cc == 85) { if (a->strip) a->fx.bypass = d2 >= 64; }   /* the bypass, both ways */
            return;
        }
        return;
    default: return;
    }
}

void acid1_poll(acid1_t *a, uint32_t now)
{
    if (a->ext && now - a->ext_ms > 500u) {               /* the clock has gone: carry on at its last tempo */
        a->ext = 0;
        set_tempo(a, a->bpm);
        if (a->running) {
            int64_t n = a->last_step_at + (int32_t)a->step_len;
            a->next_step_at = n > a->t ? n : a->t; a->step_frac = 0.0;
        }
    }
}

int acid1_midi_out(acid1_t *a, uint8_t *buf, int max)
{
    int n = a->mout_n < max ? a->mout_n : max;
    memcpy(buf, a->mout, (unsigned)n);
    memmove(a->mout, a->mout + n, (unsigned)(a->mout_n - n));
    a->mout_n -= n;
    return n;
}

/* ------------------------------------------------------------------ audio --- */
static void step_event(acid1_t *a)
{
    if (a->unmute_pending) { a->muted = 0; a->unmute_pending = 0; }   /* the mute let go of: back on this step */
    if (a->pos + 1 >= pat_len(a)) {                       /* the pattern's last step has played */
        if (a->next >= 0) { a->cur = a->next; a->step = a->pat[a->cur].step; a->next = -1; }
        else if (a->chain_n >= 2) {                       /* a chain: its next pattern */
            a->chain_i = (a->chain_i + 1) % a->chain_n;
            a->cur = a->chain[a->chain_i]; a->step = a->pat[a->cur].step;
        }
        a->pos = 0;
    } else a->pos++;
    a->last_step_at = a->t;
    a->nsteps++;
    if (a->ext) a->next_step_at = INT64_MAX;              /* the next step comes with the 6th tick */
    else {
        a->step_frac += a->step_len;
        int32_t whole = (int32_t)a->step_frac;
        a->step_frac -= (float)whole;
        a->next_step_at = a->t + whole;
        midi_put(a, 0xF8);                                /* the clock out: this step's first tick ... */
        a->tick_k = 1; a->tick_at = a->t + (int32_t)(a->step_len / 6.f + 0.5f);
    }
    if (a->pos == 0) {                                    /* a loop starts: this time round, a variation? */
        a->var_on = a->vary > 0.005f;
        if (a->var_on) vary_into(a, a->step, a->var, a->vary);
    }
    if (a->mn) { a->played = 0; a->slid = 0; a->fresh = 0; return; }   /* MIDI notes have the voice */
    const step_t *s = a->var_on ? &a->var[a->pos] : &a->step[a->pos];
    /* a slide on the step that sounded last carries into this one (round from the last step to the first, and
     * across a change of pattern), but not into the very first step after PLAY */
    if (s->flags & ST_NOTE) {
        int slide_in = !a->fresh && (a->played & ST_NOTE) && (a->played & ST_SLIDE);
        a->slid = slide_in;
        int pch = (int)s->pitch + a->transpose;
        v303_note_on(&a->voice, pch < 12 ? 12 : pch > 108 ? 108 : pch, (s->flags & ST_ACC) ? 1.f : 0.f, slide_in);
        /* the 303's gate: half a step; a slid step holds into the next (an eighth of a step past it) */
        a->gate_off_at = a->t + (int32_t)((s->flags & ST_SLIDE) ? a->step_len * 1.125f : a->step_len * 0.5f);
    } else {
        v303_set_step_accent(&a->voice, 0.f);
        a->slid = 0;
    }
    a->played = s->flags;
    a->fresh = 0;
}

void acid1_render(acid1_t *a, float *out, int n)
{
    /* the knobs glide to where they were turned (~10 ms), a block at a time */
    float c = 1.f - expf(-(float)n / (0.010f * a->sr));
    for (int r = 0; r < NE; r++) a->ks[r] += (a->kv[r] - a->ks[r]) * c;
    apply_knobs(a, a->ks);
    v303_set_params(&a->voice, &a->p);
    {   /* Character: the listening test's B at the half-way point, growing as its square (4 times B fully up). The
         * thump rides on the filter's coefficient, which scales with 1 / oversampling: kept as heard at 4x. */
        static const float AS[4] = { 1.0f, -0.7f, 0.85f, -0.55f };
        float ch = 4.f * a->character * a->character;
        for (int j = 0; j < 4; j++) a->voice.asym[j] = 0.015f * ch * AS[j];
        a->voice.thump = 0.5f * ch * (float)a->voice.q.os * 0.25f;
    }
    /* the pump's clock at this block's start: where the sequencer is, in beats (fx's is set from it below, or by a
     * host whose strip runs a block later) */
    a->strip_run = a->running && a->nsteps > 0;
    a->strip_inc = 1.f / (4.f * a->step_len);
    a->strip_beat = a->strip_run ? ((float)(a->nsteps - 1) + (float)(int32_t)(a->t - a->last_step_at) / a->step_len) * 0.25f : 0.f;
    if (!a->running && a->unmute_pending) { a->muted = 0; a->unmute_pending = 0; }   /* stopped: no step to wait for */
    int i = 0;
    while (i < n) {
        int chunk = n - i;
        if (a->running) {
            int64_t ev = a->next_step_at;
            if (a->gate_off_at >= 0 && a->gate_off_at < ev) ev = a->gate_off_at;
            if (a->tick_at < ev) ev = a->tick_at;
            if (ev - a->t < chunk) chunk = (int)(ev - a->t);
        }
        if (chunk > 0) {
            v303_render(&a->voice, out + i, chunk, 0.f); mute_apply(a, out + i, chunk);
#if ACID1_FACE
            for (int j = 0; j < chunk; j++)                      /* every 2nd sample, at 1/8 per 4096 */
                if ((a->scope_ph++ & 1u) == 0u) { float y = out[i + j] * 4096.f; a->scope[(a->scope_w++) & 2047u] = (int16_t)(y > 32767.f ? 32767.f : y < -32767.f ? -32767.f : y); }
#endif
            i += chunk; a->t += chunk;
        }
        if (a->running) {
            if (a->gate_off_at >= 0 && a->t >= a->gate_off_at) { v303_gate_off(&a->voice); a->gate_off_at = -1; }
            if (a->t >= a->tick_at) {                     /* ... and its other five */
                midi_put(a, 0xF8);
                a->tick_at = ++a->tick_k >= 6 ? INT64_MAX : a->last_step_at + (int32_t)(a->step_len * (float)a->tick_k / 6.f + 0.5f);
            }
            if (a->t >= a->next_step_at) step_event(a);
        }
    }
    if (a->strip) {
        if (!a->strip_late) { a->fx.run = a->strip_run; a->fx.beat_inc = a->strip_inc; a->fx.beat = a->strip_beat; }
        a->strip(a->strip_state, &a->fx, out, n);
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
    for (int k = 0; k < 27; k++) {                        /* the black keys */
        int bi = acid1_black_index(k);
        if (bi < 0) continue;
        if (a->mdown) key_led[k] = LED_OFF;
        else if (a->fxb_down)                             /* BTN_FX held: the resets, lit where they would act */
            key_led[k] = !a->strip ? LED_OFF : bi == FXK_PAGE ? (acid1_fx_page(a->page) >= 0 ? LED_GLOW : LED_OFF)
                       : bi == FXK_UNDO ? (a->fx_undo_ok ? LED_GLOW : LED_OFF) : bi == FXK_ALL ? LED_GLOW : LED_OFF;
        else if (a->pat_down) key_led[k] = bi == BK_CHAIN && a->chain_edit ? LED_FULL : bi < NBK ? LED_GLOW : LED_OFF;   /* the tools */
        else if (a->playin == 2) key_led[k] = (a->fp_down >> k) & 1u ? LED_FULL : LED_GLOW;   /* free play: a keyboard */
        else if (a->playin) key_led[k] = LED_BACK;        /* notes */
        else key_led[k] = acid1_transpose_of[bi] == a->transpose ? (a->transpose ? LED_FULL : LED_GLOW) : LED_OFF;
    }
    /* Accent and/or Slide held in step mode: the lights show that layer only (lit: has it, backlight: a note without) */
    int layer = !a->playin && (a->acc_down || a->slide_down);
    uint8_t m = (uint8_t)((a->acc_down ? ST_ACC : 0) | (a->slide_down ? ST_SLIDE : 0));
    for (int s = 0; s < SEQ_STEPS; s++) {
        uint8_t f = a->step[s].flags, lv;
        if (a->mdown) { key_led[WHITE_KEY[s]] = s == a->mchan ? LED_FULL : LED_BACK; continue; }   /* the channel */
        if (a->fxb_down) {                                /* BTN_FX held: keys 1-5 the effect pages, this one full */
            key_led[WHITE_KEY[s]] = s >= ACID1_NFXP ? LED_OFF : acid1_fx_order(s) == a->page ? LED_FULL : LED_GLOW;
            continue;
        }
        if (a->pat_down) {                                /* BTN_PAT held: the keys are the patterns */
            int has = 0;
            for (int i = 0; i < a->pat[s].len; i++) has |= a->pat[s].step[i].flags & ST_NOTE;
            int in_chain = 0;
            for (int i = 0; i < a->chain_new_n; i++) in_chain |= a->chain_new[i] == s;
            if (a->chain_edit) lv = in_chain ? LED_FULL : has ? LED_GLOW : LED_OFF;
            else lv = s == a->cur || s == a->pat_src ? LED_FULL : s == a->next ? (uint8_t)(LED_FULL | LED_BLINK) : has ? LED_GLOW : LED_OFF;
            if ((lv & LED_BLINK) && !blink_on) lv = LED_OFF;
            key_led[WHITE_KEY[s]] = (uint8_t)(lv & 3u);
            continue;
        }
        if (a->playin == 2) lv = (a->fp_down >> WHITE_KEY[s]) & 1u ? LED_FULL : LED_GLOW;   /* free play: a keyboard */
        else if (s >= pat_len(a)) lv = LED_BACK;          /* past the pattern's end: a dim backlight */
        else if (layer) lv = !(f & ST_NOTE) ? LED_OFF : (f & m) == m ? LED_FULL : LED_BACK;
        else { lv = step_light(f); if (a->held_step == s) lv = LED_FULL; }
        if (a->playin == 1 && a->write_pos == s) lv = (uint8_t)(LED_FULL | LED_BLINK);
        if (a->running && a->pos == s) {                  /* the chase light: inverted for the first 40 % */
            float into = (float)(int32_t)(a->t - a->last_step_at) / a->step_len;
            if (into < 0.4f) lv = (uint8_t)((lv & 3u) ? LED_OFF : LED_FULL);
        }
        if ((lv & LED_BLINK) && !blink_on) lv = LED_OFF;
        key_led[WHITE_KEY[s]] = (uint8_t)(lv & 3u);
    }
    for (int b = 0; b < NB; b++) btn_led[b] = LED_BACK;
    if (a->running) btn_led[B_PLAY] = LED_FULL;
    if (a->playin == 1) btn_led[BTN_MODE] = LED_FULL;
    if (a->playin == 2) btn_led[BTN_MODE] = (now / 500u) % 2u ? LED_OFF : LED_FULL;   /* free play: a slow blink */
    if (a->p.square) btn_led[BTN_WAVE] = LED_FULL;
    if (a->p.super) btn_led[BTN_WAVE] = (uint8_t)(LED_FULL | LED_BLINK);   /* the secret wave */
    if (a->muted) btn_led[BTN_MUTE] = a->unmute_pending ? (uint8_t)(LED_FULL | LED_BLINK) : LED_FULL;
    if (gating(a)) btn_led[BTN_MUTE] = acid1_gate_open(a->gate, acid1_gate_pos(a)) ? LED_OFF : LED_FULL;   /* lit: cut */
    if (a->acc_down) btn_led[BTN_ACC] = LED_FULL;
    if (a->slide_down) btn_led[BTN_SLIDE] = LED_FULL;
    if (a->pat_down) btn_led[BTN_PAT] = LED_FULL;
    if (acid1_fx_index(a->page) >= 0 || a->fxb_down) btn_led[BTN_FX] = LED_FULL;   /* an effect page: FX lit */
    if (a->page == PAGE_SETTINGS) btn_led[BTN_MIDI] = LED_FULL;
    if (a->fx.bypass) btn_led[BTN_BYPASS] = LED_FULL;     /* lit: the effects are out */
    if (a->fx.throw_on || a->fx.rthrow_on) btn_led[BTN_WAVE] = LED_FULL;
    if (a->mdown) btn_led[BTN_MIDI] = LED_FULL;
    if (!a->pat_down && a->next >= 0) btn_led[BTN_PAT] = blink_on ? LED_FULL : LED_OFF;   /* a pattern is queued */
}
