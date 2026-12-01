/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1's screen: see screen.h. Text is Barlow Semi Condensed (scr_font.h, from tools/gen_font.py). */
#include "screen.h"
#include "scr_font.h"
#include <math.h>

const int SCR_ZONE_Y[SCR_NZ + 1] = { 0, 40, 164, 240 };

#define RGB(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define C_BG    RGB(0, 0, 0)
#define C_N1    RGB(34, 34, 40)        /* rules, empty meters */
#define C_N2    RGB(74, 74, 82)        /* notes outside the layer being edited, minor ticks */
#define C_N3    RGB(150, 150, 158)     /* labels */
#define C_WHITE RGB(255, 255, 255)     /* what is being touched, where we are */
#define C_NOTE  RGB(232, 76, 60)       /* a note: the red of the step lights */
#define C_ACC   RGB(255, 190, 70)      /* an accent */
#define C_SLIDE RGB(60, 180, 235)      /* a slide */
#define C_PLAY  RGB(46, 46, 56)        /* the playing step's column */

/* ------------------------------------------------------------ drawing on a strip --- */
typedef struct { uint16_t *px; int y0, y1; } cv_t;

static void rect(cv_t *c, int x, int y, int w, int h, uint16_t col)
{
    int xa = x < 0 ? 0 : x, xb = x + w > SCR_W ? SCR_W : x + w;
    int ya = y < c->y0 ? c->y0 : y, yb = y + h > c->y1 ? c->y1 : y + h;
    for (int yy = ya; yy < yb; yy++)
        for (int xx = xa; xx < xb; xx++) c->px[(yy - c->y0) * SCR_W + xx] = col;
}

static void blend(cv_t *c, int x, int y, uint16_t col, int a)      /* a: 0..15 */
{
    if (x < 0 || x >= SCR_W || y < c->y0 || y >= c->y1 || !a) return;
    uint16_t *p = &c->px[(y - c->y0) * SCR_W + x];
    if (a >= 15) { *p = col; return; }
    int r0 = *p >> 11, g0 = (*p >> 5) & 63, b0 = *p & 31, r1 = col >> 11, g1 = (col >> 5) & 63, b1 = col & 31;
    *p = (uint16_t)(((r0 + (r1 - r0) * a / 15) << 11) | ((g0 + (g1 - g0) * a / 15) << 5) | (b0 + (b1 - b0) * a / 15));
}

static int text_w(const scr_font_t *f, const char *s)
{
    int w = 0;
    for (; *s; s++) { int ch = (unsigned char)*s; if (ch >= f->first && ch <= f->last) w += f->adv[ch - f->first]; }
    return w;
}

static int text(cv_t *c, int x, int y, const scr_font_t *f, const char *s, uint16_t col)   /* returns the pen's end */
{
    if (y >= c->y1 || y + f->h <= c->y0) return x + text_w(f, s);
    for (; *s; s++) {
        int ch = (unsigned char)*s;
        if (ch < f->first || ch > f->last) continue;
        int gi = ch - f->first, bw = f->bw[gi], bpr = (bw + 1) / 2;
        const uint8_t *d = f->data + f->off[gi];
        for (int gy = 0; gy < f->h; gy++)
            for (int gx = 0; gx < bw; gx++) {
                uint8_t b = d[gy * bpr + gx / 2];
                blend(c, x - f->pad + gx, y + gy, col, (gx & 1) ? (b & 15) : (b >> 4));
            }
        x += f->adv[gi];
    }
    return x;
}

static void text_r(cv_t *c, int xr, int y, const scr_font_t *f, const char *s, uint16_t col) { text(c, xr - text_w(f, s), y, f, s, col); }
static void text_c(cv_t *c, int xm, int y, const scr_font_t *f, const char *s, uint16_t col) { text(c, xm - text_w(f, s) / 2, y, f, s, col); }

/* ------------------------------------------------------------- words and numbers --- */
static char *put_s(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static char *put_i(char *p, int v)
{
    char t[12]; int n = 0;
    if (v < 0) { *p++ = '-'; v = -v; }
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) *p++ = t[--n];
    *p = 0;
    return p;
}
static char *put_fixed(char *p, float v, int dec, int sign)       /* v with dec decimals, rounded */
{
    int scale = dec == 2 ? 100 : dec == 1 ? 10 : 1;
    int q = (int)(v * (float)scale + (v < 0 ? -0.5f : 0.5f));
    if (q < 0) { *p++ = '-'; q = -q; } else if (sign) *p++ = '+';
    p = put_i(p, q / scale);
    if (dec) {
        *p++ = '.';
        int f = q % scale;
        if (dec == 2 && f < 10) *p++ = '0';
        p = put_i(p, f);
    }
    return p;
}
static char *put_note(char *p, int midi)
{
    static const char *N[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return put_i(put_s(p, N[midi % 12]), midi / 12 - 1);
}

/* the six meters, in the order the knobs sit: Accent and Tuning on the left, the filter on the right */
static const struct { int role; const char *label, *name; } METER[6] = {
    { KN_ACCENT, "ACC", "ACCENT" }, { KN_TUNING, "TUNE", "TUNING" }, { KN_CUTOFF, "CUT", "CUTOFF" },
    { KN_RESO, "RES", "RESONANCE" }, { KN_ENVMOD, "ENV", "ENV MOD" }, { KN_DECAY, "DEC", "DECAY" } };

static int focus_on(const acid1_t *a, uint32_t now) { return a->focus >= 0 && now - a->focus_ms < SCR_FOCUS_MS; }
static int layer_on(const acid1_t *a) { return !a->playin && (a->acc_down || a->slide_down); }
static int held_on(const acid1_t *a) { return !a->playin && a->held_step >= 0; }
static int blink_on(uint32_t now) { return (now / 250u) % 2u == 0u; }
/* a note reached by a slide: its envelopes do not start again, so an accent on it has no hit (drawn hollow) */
static int slid_into(const acid1_t *a, int s)
{
    int len = a->pat[a->cur].len;
    uint8_t pv = a->step[s == 0 ? len - 1 : s - 1].flags;
    return (pv & ST_NOTE) && (pv & ST_SLIDE);
}
static void frame(cv_t *c, int x, int y, int w, int h, uint16_t col)
{
    rect(c, x, y, w, 1, col); rect(c, x, y + h - 1, w, 1, col);
    rect(c, x, y, 1, h, col); rect(c, x + w - 1, y, 1, h, col);
}

/* ------------------------------------------------------------------------ zones --- */
static void draw_top(cv_t *c, const acid1_t *a)
{
    char b[40];
    rect(c, 0, 39, SCR_W, 1, C_N1);
    if (a->pat_down) {                                    /* SEQ held: the keys pick, copy or end a pattern */
        if (a->pat_src >= 0) {
            put_i(put_s(b, "COPY "), a->pat_src + 1);
            text(c, 10, 6, &FONT_M, b, C_ACC);
            text_r(c, 230, 11, &FONT_S, "onto: press a key", C_N3);
        } else {
            put_i(put_s(b, "PATTERN "), a->cur + 1);
            text(c, 10, 6, &FONT_M, b, C_WHITE);
            if (a->next >= 0) { put_i(put_s(b, "next "), a->next + 1); text_r(c, 230, 11, &FONT_S, b, C_WHITE); }
            else { put_s(put_i(b, a->pat[a->cur].len), " steps"); text_r(c, 230, 11, &FONT_S, b, C_N3); }
        }
        return;
    }
    if (layer_on(a)) {
        const char *t = a->acc_down && a->slide_down ? "ACCENT + SLIDE" : a->acc_down ? "ACCENT" : "SLIDE";
        text(c, 10, 6, &FONT_M, t, a->acc_down ? C_ACC : C_SLIDE);
        text_r(c, 230, 11, &FONT_S, "press steps", C_N3);
        return;
    }
    if (held_on(a)) {
        const step_t *s = &a->step[a->held_step];
        put_i(put_s(b, "STEP "), a->held_step + 1);
        int x = text(c, 10, 6, &FONT_M, b, C_WHITE) + 12;
        if (!(s->flags & ST_NOTE)) { text(c, x, 6, &FONT_M, "rest", C_N3); return; }
        put_note(b, s->pitch);
        text(c, x, 6, &FONT_M, b, (s->flags & ST_ACC) ? C_ACC : C_NOTE);
        int xr = 230;
        if (s->flags & ST_SLIDE) { text_r(c, xr, 11, &FONT_S, "SLIDE", C_SLIDE); xr -= text_w(&FONT_S, "SLIDE") + 8; }
        if (s->flags & ST_ACC) text_r(c, xr, 11, &FONT_S, "ACC", slid_into(a, a->held_step) ? C_N3 : C_ACC);
        return;
    }
    /* play state, tempo, wave, mode */
    if (a->running) for (int i = 0; i < 14; i++) rect(c, 10, 13 + i, (i < 7 ? i : 13 - i) + 1, 1, C_WHITE);
    else rect(c, 10, 14, 12, 12, C_N3);
    put_i(b, (int)(a->bpm + 0.5f));
    char pb[12];
    char *e = put_i(put_s(pb, "P"), a->cur + 1);
    if (a->next >= 0) put_i(put_s(e, ">"), a->next + 1);    /* a pattern queued */
    const char *unit = a->ext ? "EXT" : "BPM";             /* EXT: on a MIDI clock */
    const char *mode = a->playin ? "PLAY-IN" : "STEP", *wave = a->p.square ? "SQUARE" : "SAW";
    /* everything if it fits; else shorter words, then no BPM label, then no wave (its button's light shows it) */
    for (int fit = 0; fit < 4; fit++) {
        if (fit == 1) { mode = a->playin ? "IN" : "STEP"; wave = a->p.square ? "SQR" : "SAW"; }
        if (fit == 2 && !a->ext) unit = "";
        if (fit == 3) wave = "";
        int w = 30 + text_w(&FONT_M, b) + 4 + text_w(&FONT_S, unit) + 10 + text_w(&FONT_M, pb)
              + text_w(&FONT_S, wave) + text_w(&FONT_S, mode) + (*wave ? 20 : 8);
        if (w <= 230) break;
    }
    int x = text(c, 30, 6, &FONT_M, b, C_WHITE) + 4;
    x = text(c, x, 13, &FONT_S, unit, a->ext ? C_SLIDE : C_N3);
    int mw = text_w(&FONT_S, mode);
    text_r(c, 230, 13, &FONT_S, mode, a->playin ? C_NOTE : C_N3);
    int xp = text(c, x + 10, 6, &FONT_M, pb, a->next >= 0 ? C_ACC : C_WHITE);
    if (*wave) text_c(c, (xp + 230 - mw) / 2, 13, &FONT_S, wave, a->p.square ? C_WHITE : C_N3);
}

static void draw_roll(cv_t *c, const acid1_t *a, uint32_t now)
{
    const int CW = 15, TOP = 48, BOT = 152, MID = (TOP + BOT) / 2;
    int lo = 127, hi = 0;
    for (int s = 0; s < SEQ_STEPS; s++)
        if (a->step[s].flags & ST_NOTE) { int p = a->step[s].pitch; if (p < lo) lo = p; if (p > hi) hi = p; }
    if (lo > hi) lo = hi = 36;
    if (hi - lo < 12) { lo -= (12 - (hi - lo)) / 2; hi = lo + 12; }
    int span = hi - lo, ppx = (BOT - TOP) / span;
    if (ppx > 8) ppx = 8;
#define YP(p) (MID + ((lo + hi) - 2 * (p)) * ppx / 2)
    int layer = layer_on(a), len = a->pat[a->cur].len;
    uint8_t m = (uint8_t)((a->acc_down ? ST_ACC : 0) | (a->slide_down ? ST_SLIDE : 0));
    if (a->running && a->pos >= 0) rect(c, a->pos * CW, 41, CW, 122, C_PLAY);
    if (len < SEQ_STEPS) rect(c, len * CW - 1, 41, 2, 122, C_N3);                     /* the pattern's end */
    for (int p = lo; p <= hi; p++) if (p % 12 == 0) rect(c, 0, YP(p), SCR_W, 1, C_N1);      /* each C */
    if (held_on(a)) {                                                                     /* the held step */
        int x = a->held_step * CW;
        rect(c, x, 41, CW, 1, C_WHITE); rect(c, x, 162, CW, 1, C_WHITE);
        rect(c, x, 41, 1, 122, C_WHITE); rect(c, x + CW - 1, 41, 1, 122, C_WHITE);
    }
    for (int s = 0; s < SEQ_STEPS; s++) {
        const step_t *st = &a->step[s], *nx = &a->step[(s + 1) % SEQ_STEPS];
        int x = s * CW + 2;
        rect(c, s * CW + 6, 156, 3, (s % 4) ? 2 : 4, (s % 4) ? C_N2 : C_N3);           /* beat ticks */
        if (!(st->flags & ST_NOTE)) continue;
        int acc = st->flags & ST_ACC, sl = st->flags & ST_SLIDE, h = acc ? 6 : 4, y = YP(st->pitch);
        uint16_t col = acc ? C_ACC : C_NOTE;
        if (layer) col = (st->flags & m) == m ? (a->acc_down ? C_ACC : C_SLIDE) : C_N2;
        if (s >= len) col = C_N2;                                 /* past the end: kept, not played */
        int w = sl ? CW : 11;                                    /* a slid note reaches the next one */
        if (acc && s < len && slid_into(a, s) && col != C_N2) {   /* an accent with no hit: hollow */
            frame(c, x, y - h / 2 - 1, w, h + 2, col);
        } else rect(c, x, y - h / 2, w, h, col);
        if (sl) {
            uint16_t sc = (layer && !(st->flags & m & ST_SLIDE)) || s >= len - 1 ? C_N2 : C_SLIDE;
            int xj = (s + 1) * CW + 1;
            if ((nx->flags & ST_NOTE) && s < len - 1) {           /* the glide: a join to the next note's pitch */
                int y2 = YP(nx->pitch), ya = y < y2 ? y : y2, yb = y < y2 ? y2 : y;
                rect(c, xj - 1, ya - 1, 2, yb - ya + 2, sc);
            } else rect(c, xj - 1, y - 4, 2, 8, sc);             /* into a rest, or round to step 1 */
        }
    }
    if (a->playin) {
        if (blink_on(now)) rect(c, a->write_pos * CW + 2, 155, 11, 5, C_WHITE);
        if (a->entry_oct) { char b[12]; put_i(put_s(b, a->entry_oct > 0 ? "OCT +" : "OCT "), a->entry_oct); text_r(c, 236, 42, &FONT_XS, b, C_N3); }
    }
#undef YP
}

static void draw_knobs(cv_t *c, const acid1_t *a, uint32_t now)
{
    char b[24];
    rect(c, 0, 164, SCR_W, 1, C_N1);
    if (focus_on(a, now)) {
        int r = a->focus;
        const char *name = "", *unit = "";
        float v = r < NE ? a->kv[r] : 0.f, bar;
        if (r == FOCUS_TEMPO) { name = "TEMPO"; unit = "BPM"; put_i(b, (int)(a->bpm + 0.5f)); bar = (a->bpm - 40.f) / 260.f; }
        else if (r == KN_SPEED) {
            name = "KNOB SPEED"; unit = "clicks end to end";
            put_i(b, (int)(exp2f(10.f - 6.f * v) + 0.5f)); bar = v;                         /* acid1.c's click_size */
        }
        else if (r == KN_TUNING) { name = "TUNING"; unit = "semitones"; put_fixed(b, v * 24.f - 12.f, 2, 1); bar = v; }
        else {
            for (int i = 0; i < 6; i++) if (METER[i].role == r) name = METER[i].name;
            put_fixed(b, v * 100.f, 1, 0); bar = v;
        }
        text(c, 10, 174, &FONT_S, name, C_WHITE);
        text(c, 10, 196, &FONT_XS, unit, C_N3);
        text_r(c, 232, 166, &FONT_L, b, C_WHITE);
        rect(c, 10, 222, 220, 8, C_N1);
        if (bar < 0.f) bar = 0.f;
        if (bar > 1.f) bar = 1.f;
        if (r == KN_TUNING) { int w = (int)((bar - 0.5f) * 220.f); if (w >= 0) rect(c, 120, 222, w + 1, 8, C_NOTE); else rect(c, 120 + w, 222, -w, 8, C_NOTE); rect(c, 119, 219, 2, 14, C_N3); }
        else rect(c, 10, 222, (int)(bar * 220.f + 0.5f), 8, C_NOTE);
        return;
    }
    rect(c, 80, 172, 1, 62, C_N1);                                                         /* left knobs | filter */
    for (int i = 0; i < 6; i++) {
        int x = i * 40, r = METER[i].role;
        float v = a->kv[r];
        rect(c, x + 14, 172, 12, 42, C_N1);
        if (r == KN_TUNING) {
            int h = (int)((v - 0.5f) * 42.f);
            if (h >= 0) rect(c, x + 14, 193 - h, 12, h + 1, C_NOTE); else rect(c, x + 14, 193, 12, -h, C_NOTE);
            rect(c, x + 11, 193, 18, 1, C_N3);
        } else {
            int h = (int)(v * 42.f + 0.5f);
            rect(c, x + 14, 214 - h, 12, h, C_NOTE);
        }
        text_c(c, x + 20, 219, &FONT_XS, METER[i].label, C_N3);
    }
}

/* ---------------------------------------------------------------- what changed --- */
static uint32_t mix32(uint32_t h, uint32_t v) { h ^= v; return h * 16777619u; }

static void keys(const acid1_t *a, uint32_t now, uint32_t k[SCR_NZ])
{
    uint32_t t = 2166136261u, r = 2166136261u, n = 2166136261u;
    int held = held_on(a) ? a->held_step : -1, layer = layer_on(a);
    t = mix32(t, (uint32_t)(a->bpm * 10.f)); t = mix32(t, (uint32_t)a->p.square); t = mix32(t, (uint32_t)a->playin);
    t = mix32(t, (uint32_t)a->running); t = mix32(t, (uint32_t)(held + 1));
    t = mix32(t, (uint32_t)a->cur); t = mix32(t, (uint32_t)(a->next + 1)); t = mix32(t, (uint32_t)a->ext);
    t = mix32(t, (uint32_t)(a->pat_down ? 1 + a->pat_src + 1 : 0)); t = mix32(t, a->pat[a->cur].len);
    t = mix32(t, (uint32_t)(layer ? a->acc_down + 2 * a->slide_down + 1 : 0));
    if (held >= 0) { t = mix32(t, a->step[held].flags); t = mix32(t, a->step[held].pitch); t = mix32(t, (uint32_t)slid_into(a, held)); }
    for (int s = 0; s < SEQ_STEPS; s++) { r = mix32(r, a->step[s].flags); r = mix32(r, a->step[s].pitch); }
    r = mix32(r, (uint32_t)(a->running ? a->pos + 1 : 0)); r = mix32(r, (uint32_t)(held + 1));
    r = mix32(r, (uint32_t)a->cur); r = mix32(r, a->pat[a->cur].len);
    r = mix32(r, (uint32_t)(layer ? a->acc_down + 2 * a->slide_down + 1 : 0));
    if (a->playin) { r = mix32(r, 0x100u + (uint32_t)a->write_pos); r = mix32(r, (uint32_t)(a->entry_oct + 8)); r = mix32(r, (uint32_t)blink_on(now)); }
    if (focus_on(a, now)) {
        n = mix32(n, 0x1000u + (uint32_t)a->focus);
        n = mix32(n, a->focus == FOCUS_TEMPO ? (uint32_t)(a->bpm * 10.f) : (uint32_t)(a->kv[a->focus] * 10000.f));
    } else for (int i = 0; i < 6; i++) n = mix32(n, (uint32_t)(a->kv[METER[i].role] * 1000.f));
    k[Z_TOP] = t; k[Z_ROLL] = r; k[Z_KNOBS] = n;
}

void screen_init(screen_t *s) { for (int z = 0; z < SCR_NZ; z++) s->key[z] = 0; s->drawn = 0; }

unsigned screen_changed(screen_t *s, const acid1_t *a, uint32_t now)
{
    uint32_t k[SCR_NZ];
    unsigned m = 0;
    keys(a, now, k);
    for (int z = 0; z < SCR_NZ; z++) { if (!s->drawn || k[z] != s->key[z]) m |= 1u << z; s->key[z] = k[z]; }
    s->drawn = 1;
    return m;
}

void screen_render(const acid1_t *a, uint32_t now, int y0, int h, uint16_t *px)
{
    cv_t c = { px, y0, y0 + h };
    rect(&c, 0, y0, SCR_W, h, C_BG);
    if (y0 < SCR_ZONE_Y[Z_TOP + 1]) draw_top(&c, a);
    if (y0 < SCR_ZONE_Y[Z_ROLL + 1] && y0 + h > SCR_ZONE_Y[Z_ROLL]) draw_roll(&c, a, now);
    if (y0 + h > SCR_ZONE_Y[Z_KNOBS]) draw_knobs(&c, a, now);
}
