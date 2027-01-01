/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1's screen: see screen.h. Text is Barlow Semi Condensed (scr_font.h, from tools/gen_font.py). */
#include "screen.h"
#include "scr_font.h"
#include <math.h>

const int SCR_ZONE_Y[SCR_NZ + 1] = { 0, 40, 164, 240 };

#define RGB(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define C_BG    RGB(0, 0, 0)
#define C_N1    RGB(34, 34, 40)        /* rules, empty meters */
#define C_N2    RGB(74, 74, 82)        /* parts that are off */
#define C_N3    RGB(150, 150, 158)     /* labels */
#define C_WHITE RGB(255, 255, 255)     /* what is being touched, where we are */
#define C_NOTE  RGB(232, 76, 60)       /* a note: the red of the step lights */
#define C_ACC   RGB(255, 190, 70)      /* an accent */
#define C_SLIDE RGB(60, 180, 235)      /* a slide */
#define C_PLAY  RGB(46, 46, 56)        /* the playing step's column */
#define C_WROW  RGB(40, 40, 48)        /* the roll: a white key's row (a black key's stays black) */
#define C_WPLAY RGB(82, 82, 96)        /* ... where the playing step's column crosses it */
#define C_DIM   RGB(116, 116, 126)     /* ... a note outside the layer being edited or past the end, a tick */
#define C_KEY   RGB(205, 205, 210)     /* the little keyboard: a white key */
#define C_KGAP  RGB(90, 90, 98)        /* ... the line between two */
#define C_CKEY  RGB(60, 210, 120)      /* every C, on the keyboard */
#define C_CLINE RGB(24, 104, 58)       /* ... and its line across the roll */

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

/* the six meters, in the order the knobs sit: PRESETS (Tuning) and ALGORITHM (Accent) on the left, the filter on the right */
static const struct { int role; const char *label, *name; } METER[6] = {
    { KN_TUNING, "TUNE", "TUNING" }, { KN_ACCENT, "ACC", "ACCENT" }, { KN_CUTOFF, "CUT", "CUTOFF" },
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
/* the last MIDI channel message, short: "ch2 N A2 110", "CC74 100", "PC 3", "BEND +1.2" */
static void put_midi(char *b, const acid1_t *a)
{
    uint8_t st = a->mlast[0], d1 = a->mlast[1], d2 = a->mlast[2];
    char *p = b;
    if ((st & 15u) != (unsigned)a->mchan) p = put_s(put_i(put_s(p, "ch"), (st & 15) + 1), " ");
    switch (st & 0xF0u) {
    case 0x90: if (d2) { p = put_note(put_s(p, "N "), d1); put_i(put_s(p, " "), d2); break; } /* fall through */
    case 0x80: put_note(put_s(p, "OFF "), d1); break;
    case 0xB0: put_i(put_s(put_i(put_s(p, "CC"), d1), " "), d2); break;
    case 0xC0: put_i(put_s(p, "PC "), d1 + 1); break;
    case 0xE0: put_fixed(put_s(p, "BEND "), (float)(((int)d2 << 7 | d1) - 8192) * (MIDI_BEND / 8192.f), 1, 1); break;
    default: put_s(p, "-"); break;
    }
}

static int tool_on(const acid1_t *a, uint32_t now) { return a->tool != TOOL_NONE && now - a->tool_at < 1200u; }
static int fx_tool_on(const acid1_t *a, uint32_t now) { return tool_on(a, now) && a->tool >= TOOL_FXPAGE; }
/* an effects reset or its undo, just used: what the top line says (b: room for the page's name) */
static const char *fx_tool_text(const acid1_t *a, char *b)
{
    int pg = a->fx_tool_page;
    const char *nm = pg == 1 ? "DRIVE" : pg == 2 ? "DIGITAL" : pg == 3 ? "MASTER" : pg == PAGE_DELAY ? "DELAY" : "HALL";
    return a->tool == TOOL_FXPAGE ? (put_s(put_s(b, nm), " RESET"), b) : a->tool == TOOL_FXALL ? "ALL RESET"
         : a->tool == TOOL_FXUNDO ? "UNDONE" : a->tool == TOOL_FXREDO ? "REDONE" : "NOTHING TO UNDO";
}
static void fx_tool_top(cv_t *c, const acid1_t *a)
{
    char b[24];
    int x = text(c, 10, 6, &FONT_M, fx_tool_text(a, b), a->tool == TOOL_FXNOUNDO ? C_N3 : C_WHITE);
    if (a->tool == TOOL_FXNOUNDO) return;
    /* how to undo (or redo), as much of it as fits beside a page's name */
    static const char *const H[2][3] = { { "undo: FX + 2nd black", "2nd black: undo", "" },
                                         { "again: redo", "redo", "" } };
    const char *const *h = H[a->tool == TOOL_FXUNDO];
    int i = 0;
    while (h[i][0] && x + 10 + text_w(&FONT_S, h[i]) > 230) i++;
    if (h[i][0]) text_r(c, 230, 13, &FONT_S, h[i], C_N3);
}

/* the mute held, or its gate still running to the next step */
static int mute_shown(const acid1_t *a) { return a->mute_btn || (a->muted && a->unmute_pending && a->gate > 0); }

static void draw_top(cv_t *c, const acid1_t *a, uint32_t now)
{
    char b[40];
    rect(c, 0, 39, SCR_W, 1, C_N1);
    if (mute_shown(a)) {                                  /* MUTE, or the gate: its name and its bar, the playhead */
        int x = text(c, 10, 6, &FONT_M, a->gate ? "GATE" : "MUTE", C_ACC);
        if (!a->gate) { text_r(c, 230, 11, &FONT_S, "SELECT: gates", C_N3); return; }
        text(c, x + 10, 6, &FONT_M, acid1_gate_name[a->gate], C_WHITE);
        put_i(put_s(put_i(b, acid1_gate_rank(a->gate)), "/"), NGATE - 1);   /* where it sits on SELECT */
        text_r(c, 230, 11, &FONT_S, b, C_N3);
        const int X0 = 10, W = 2, N = 112;                /* 16 steps of 7 columns, 2 px each */
        float pos = acid1_gate_pos(a);
        int ph = (int)(pos * (float)N / 16.f);
        for (int i = 0; i < N; i++) {
            int open = acid1_gate_open(a->gate, ((float)i + 0.5f) * 16.f / (float)N);
            rect(c, X0 + i * W, 29, W, 6, i == ph ? C_WHITE : open ? C_NOTE : (i % 28 < 2 ? C_N2 : C_N1));
        }
        return;
    }
    if (fx_tool_on(a, now)) { fx_tool_top(c, a); return; }   /* an effects reset or its undo just used */
    if (a->fxb_down && a->strip) {                        /* FX held: the white keys pick the page */
        text(c, 10, 6, &FONT_M, "EFFECTS", C_WHITE);
        text_r(c, 230, 11, &FONT_S, "a key: its page", C_N3);
        return;
    }
    if (tool_on(a, now)) {                                /* a pattern tool or a transpose just used */
        const char *t = a->tool == TOOL_NEW ? "NEW LINE" : a->tool == TOOL_UNDO ? "UNDONE" : a->tool == TOOL_NOUNDO ? "NOTHING TO UNDO"
                      : a->tool == TOOL_VARY ? "VARIED" : a->tool == TOOL_ROTL ? "ROTATED <" : a->tool == TOOL_ROTR ? "ROTATED >"
                      : a->tool == TOOL_CLEAR ? "CLEARED" : a->tool == TOOL_CHAIN ? "CHAIN"
                      : a->tool == TOOL_OCTUP ? "OCTAVE +" : a->tool == TOOL_OCTDN ? "OCTAVE -" : a->tool == TOOL_OCTHI ? "HIGHEST OCTAVE"
                      : a->tool == TOOL_OCTLO ? "LOWEST OCTAVE" : "TRANSPOSE";
        int x = text(c, 10, 6, &FONT_M, t, a->tool == TOOL_NOUNDO ? C_N3 : C_WHITE);
        if (a->tool == TOOL_TRANSPOSE) {
            if (a->transpose) put_i(b, a->transpose); else put_s(b, "off");
            if (a->transpose > 0) { b[0] = '+'; put_i(b + 1, a->transpose); }
            text(c, x + 10, 6, &FONT_M, b, a->transpose ? C_NOTE : C_N3);
        } else if (a->tool == TOOL_NEW) text_r(c, 230, 13, &FONT_S, acid1_scale_name[a->gen_scale], C_N3);
        else if (a->tool == TOOL_CHAIN) { put_s(put_i(b, a->chain_n), " patterns in turn"); text_r(c, 230, 13, &FONT_S, b, C_N3); }
        else if (a->tool != TOOL_NOUNDO && a->tool != TOOL_OCTHI && a->tool != TOOL_OCTLO) text_r(c, 230, 13, &FONT_S, "2nd key: undo", C_N3);
        return;
    }
    if (a->mdown) {                                       /* BTN_MIDI held: the channel, and what arrives */
        put_i(put_s(b, "MIDI CH "), a->mchan + 1);
        text(c, 10, 6, &FONT_M, b, C_WHITE);
        if (a->mlast_n) put_midi(b, a); else put_s(b, "nothing yet");
        text_r(c, 230, 11, &FONT_S, b, a->mlast_n && (a->mlast[0] & 15u) == (unsigned)a->mchan ? C_NOTE : C_N3);
        return;
    }
    if (a->pat_down) {                                    /* SEQ held: the keys pick, copy or end a pattern */
        if (a->chain_edit) {                              /* making a chain: the patterns so far, the last few */
            text(c, 10, 6, &FONT_M, "CHAIN", C_SLIDE);
            int nn = a->chain_new_n;
            if (!nn) { text_r(c, 230, 11, &FONT_S, "press patterns in order", C_N3); return; }
            char *e = b;
            int from = nn > 6 ? nn - 6 : 0;
            if (from) e = put_s(e, ".. ");
            for (int i = from; i < nn; i++) { e = put_i(e, a->chain_new[i] + 1); if (i + 1 < nn) e = put_s(e, " "); }
            text_r(c, 230, 11, &FONT_S, b, C_WHITE);
            return;
        }
        if (a->pat_src >= 0) {
            put_i(put_s(b, "COPY "), a->pat_src + 1);
            text(c, 10, 6, &FONT_M, b, C_ACC);
            text_r(c, 230, 11, &FONT_S, "onto: press a key", C_N3);
        } else {
            put_i(put_s(b, "PATTERN "), a->cur + 1);
            text(c, 10, 6, &FONT_M, b, C_WHITE);
            if (a->next >= 0) { put_i(put_s(b, "next "), a->next + 1); text_r(c, 230, 11, &FONT_S, b, C_WHITE); }
            else if (a->chain_n >= 2) { put_i(put_s(put_i(put_s(b, "chain "), a->chain_i + 1), " of "), a->chain_n); text_r(c, 230, 11, &FONT_S, b, C_SLIDE); }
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
    if (a->page) {                                        /* the strip: the pedal, then the tempo and pattern */
        if (a->page == 1) {
            int on = a->fx.pedal != PEDAL_OFF;
            text(c, 30, 6, &FONT_M, on ? fx_pedal_name(a->fx.pedal) : "NO PEDAL", on ? C_NOTE : C_N3);
        } else if (a->page == PAGE_DELAY) {
            int on = a->fx.sel[FXS_DTIME] != DLY_OFF;
            text(c, 30, 6, &FONT_M, a->fx.throw_on ? "THROW" : on ? "DELAY" : "NO DELAY", a->fx.throw_on ? C_ACC : on ? C_NOTE : C_N3);
        } else if (a->page == PAGE_HALL) {
            int sz = a->fx.sel[FXS_RSIZE], on = sz != REV_OFF;
            text(c, 30, 6, &FONT_M, a->fx.rthrow_on ? "THROW" : on ? fx_rsize_name(sz) : "NO HALL", a->fx.rthrow_on ? C_ACC : on ? C_NOTE : C_N3);
        } else text(c, 30, 6, &FONT_M, a->page == 2 ? "DIGITAL" : a->page == 3 ? "MASTER" : "SETTINGS", C_WHITE);
        char *e = put_i(b, (int)(a->bpm + 0.5f));
        e = put_s(e, a->ext ? " EXT  P" : "  P");
        e = put_i(e, a->cur + 1);
        if (a->next >= 0) put_i(put_s(e, ">"), a->next + 1);
        else if (a->chain_n >= 2) put_i(put_s(e, ">"), a->chain[(a->chain_i + 1) % a->chain_n] + 1);
        if (a->page == PAGE_SETTINGS && a->version) {    /* which build: "0.3 BETA 2C" */
            const char *v = a->version;
            char cv[40], *e = put_s(cv, v);
            if (a->cores) { e = put_s(e, " "); e = put_i(e, a->cores); put_s(e, "C"); }    /* "2C": both cores */
            if (text_w(&FONT_XS, cv) > 68) {             /* no room beside the battery: its last word (a dev build's commit) */
                for (const char *q = a->version; *q; q++) if (*q == ' ') v = q + 1;
                e = put_s(cv, v);
                if (a->cores) { e = put_s(e, " "); e = put_i(e, a->cores); put_s(e, "C"); }
            }
            text_r(c, 230, 15, &FONT_XS, cv, C_N3);          /* small: room for the battery beside it */
            int bx = 30 + text_w(&FONT_M, "SETTINGS") + 7;   /* the battery, just after the title */
            if (a->battery == 4) text(c, bx, 15, &FONT_XS, "USB", C_NOTE);          /* on a USB host's power */
            else if (a->battery >= 0) {                   /* three bars, as the stock firmware shows it */
                int by = 16, col = a->battery == 0 ? C_ACC : C_WHITE;
                frame(c, bx, by, 19, 11, col); rect(c, bx + 19, by + 3, 2, 5, col);
                for (int k = 0; k < a->battery; k++) rect(c, bx + 2 + k * 5, by + 2, 4, 7, col);
                if (a->battery == 0) rect(c, bx + 2, by + 2, 2, 7, col);              /* empty: a sliver, in amber */
            }
        } else if (a->fx.bypass && a->strip) text_r(c, 230, 13, &FONT_S, "FX OFF", C_ACC);   /* ARP: the effects out */
        else text_r(c, 230, 13, &FONT_S, b, C_N3);
        return;
    }
    put_i(b, (int)(a->bpm + 0.5f));
    char pb[12];
    char *e = put_i(put_s(pb, "P"), a->cur + 1);
    if (a->vary > 0.005f) e = put_s(e, "~");                /* varying each loop */
    if (a->transpose) { e = put_s(e, a->transpose > 0 ? "+" : ""); e = put_i(e, a->transpose); }
    if (a->next >= 0) put_i(put_s(e, ">"), a->next + 1);    /* a pattern queued */
    else if (a->chain_n >= 2) put_i(put_s(e, ">"), a->chain[(a->chain_i + 1) % a->chain_n] + 1);   /* a chain: what is next */
    const char *unit = a->ext ? "EXT" : "BPM";             /* EXT: on a MIDI clock */
    const int byp = a->fx.bypass && a->strip;            /* ARP: the effects out (the mute, if on, says more) */
    const char *mode = a->muted ? "MUTE" : byp ? "FX OFF" : a->playin == 2 ? "FREE PLAY" : a->playin ? "PLAY-IN" : "STEP", *wave = a->p.super ? "SUPER" : a->p.square ? "SQUARE" : "SAW";
    /* everything if it fits; else shorter words, then no BPM label, then no wave (its button's light shows it) */
    for (int fit = 0; fit < 4; fit++) {
        if (fit == 1) { mode = a->muted ? "MUTE" : byp ? "FX OFF" : a->playin == 2 ? "FREE" : a->playin ? "IN" : "STEP"; wave = a->p.super ? "SUP" : a->p.square ? "SQR" : "SAW"; }
        if (fit == 2 && !a->ext) unit = "";
        if (fit == 3) wave = "";
        int w = 30 + text_w(&FONT_M, b) + 4 + text_w(&FONT_S, unit) + 10 + text_w(&FONT_M, pb)
              + text_w(&FONT_S, wave) + text_w(&FONT_S, mode) + (*wave ? 20 : 8);
        if (w <= 230) break;
    }
    int x = text(c, 30, 6, &FONT_M, b, C_WHITE) + 4;
    x = text(c, x, 13, &FONT_S, unit, a->ext ? C_SLIDE : C_N3);
    int mw = text_w(&FONT_S, mode);
    text_r(c, 230, 13, &FONT_S, mode, a->muted || byp ? C_ACC : a->playin == 2 ? C_SLIDE : a->playin ? C_NOTE : C_N3);
    int xp = text(c, x + 10, 6, &FONT_M, pb, a->next >= 0 ? C_ACC : a->chain_n >= 2 ? C_SLIDE : C_WHITE);
    if (*wave) text_c(c, (xp + 230 - mw) / 2, 13, &FONT_S, wave, a->p.square || a->p.super ? C_WHITE : C_N3);
}

static void seq_hint(cv_t *c, const acid1_t *a)
{
    if (a->pat_down && a->pat_src < 0 && !a->chain_edit) {   /* SEQ held: the black keys' tools */
        rect(c, 0, 146, SCR_W, 17, C_BG);
        text_c(c, SCR_W / 2, 146, &FONT_XS, "NEW UNDO VARY | < > | CLEAR CHAIN", C_N3);
    }
}

/* ------------------------------------------------------------------ the acid face --- */
/* An Easter egg behind the piano roll: our own acid face (spiral eyes, a wavy grin), not the classic logo. Hidden
 * below half resonance, it glows in as RESO comes up (at most 4 of 15 over black, so the notes stay readable),
 * and flashes while an accented step plays with RESO past 85 %. Its eyes and grin are a 1-bit mask, drawn once. */
#define FACE_R 50
#define FACE_D (2 * FACE_R + 1)
static uint8_t face_hole[FACE_D][(FACE_D + 7) / 8];
static int face_made;
static void face_dot(float x, float y, int w, int h)                /* marks a w x h hole at (x, y) */
{
    int x0 = (int)floorf(x) + FACE_R, y0 = (int)floorf(y) + FACE_R;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int xx = x0 + i, yy = y0 + j;
            if (xx >= 0 && xx < FACE_D && yy >= 0 && yy < FACE_D) face_hole[yy][xx >> 3] |= (uint8_t)(1u << (xx & 7));
        }
}
static void face_make(void)
{
    const float PI = 3.14159265f, B = 12.f / (5.f * PI);            /* the spirals: 2.5 turns out to 12 px */
    for (int e = -1; e <= 1; e += 2)                                 /* the eyes wind opposite ways */
        for (float t = 0.f; t < 5.f * PI; t += 0.02f) {
            float r = B * t;
            face_dot(17.f * (float)e + r * sinf(t + 0.5f * PI) * (float)e - 1.f, -13.f + r * sinf(t) - 1.f, 2, 2);
        }
    for (float x = -31.f; x <= 31.f; x += 0.25f) {                   /* the grin: a smile with a wobble */
        float u = x / 31.f;
        face_dot(x, 9.f + 10.f * (1.f - u * u) + 2.5f * sinf(x * 0.42f) - 1.5f, 1, 3);
    }
    face_made = 1;
}
static int face_level(const acid1_t *a)                              /* 0 .. 15 */
{
    float r = a->kv[KN_RESO];
    if (a->face_off || r < 0.5f) return 0;
    if (r > 0.85f && a->running && a->pos >= 0 && (a->step[a->pos].flags & (ST_NOTE | ST_ACC)) == (ST_NOTE | ST_ACC))
        return 10;
    return 1 + (int)((r - 0.5f) * 6.f + 0.5f);                       /* 1 at half, 4 at full */
}
static void draw_face_still(cv_t *c, const acid1_t *a)
{
    const int cx = SCR_W / 2, cy = (SCR_ZONE_Y[Z_ROLL] + SCR_ZONE_Y[Z_ROLL + 1]) / 2;
    int lv = face_level(a);
    if (!lv) return;
    if (!face_made) face_make();
    int ya = cy - FACE_R < c->y0 ? c->y0 : cy - FACE_R, yb = cy + FACE_R + 1 > c->y1 ? c->y1 : cy + FACE_R + 1;
    for (int y = ya; y < yb; y++)
        for (int x = cx - FACE_R; x <= cx + FACE_R; x++) {
            int dx = x - cx, dy = y - cy, hx = dx + FACE_R, hy = dy + FACE_R;
            if (dx * dx + dy * dy > FACE_R * FACE_R) continue;
            if (face_hole[hy][hx >> 3] & (1u << (hx & 7))) continue;
            blend(c, x, y, RGB(255, 210, 0), lv);
        }
}

#ifndef FACE_FRAME_MS
#define FACE_FRAME_MS 27u                                         /* the browser; the FM-1's build sets 40 */
#endif
#if ACID1_FACE
/* The live face: while the pattern plays it is always there, dim, and the 303 drives it. Its glow is the
 * resonance's feedback (the voice's ring meter: the loop's level, up in 20 ms, down in 300), brighter as the cutoff
 * climbs toward the piercing range, so it blooms when the line screams and sinks between. The spiral eyes turn, a turn
 * a bar, faster as the filter opens; an accent kicks the face 2 px and a full scream makes it tremble; the grin is the
 * 303's own waveform, two periods of the note held still on its rising zero crossing, so the mouth is a scope. The
 * roll redraws a frame each FACE_FRAME_MS while it plays. While
 * a step is held or Accent or Slide is down it stays dim, so the notes read */
static struct { uint32_t now; float phi, glow; int lv, sx, sy, last_pos; uint32_t kick_at; signed char my[63]; } fl;
static int face_live(const acid1_t *a) { return a->running && !a->playin && !a->face_off; }
static void face_live_frame(const acid1_t *a, uint32_t now)
{
    if (fl.now == now) return;
    float dt = fl.now ? (float)(int32_t)(now - fl.now) * 0.001f : 0.f;
    if (dt < 0.f || dt > 0.1f) dt = 0.f;
    fl.now = now;
    const v303_t *v = &a->voice;
    float s = (v->fbl - 0.25f) / 0.3f, cut = v->cut_hz < 30.f ? 30.f : v->cut_hz;
    s = s < 0.f ? 0.f : s > 1.f ? 1.f : s;
    float w = log2f(cut / 250.f) / 4.f; w = w < 0.3f ? 0.3f : w > 1.f ? 1.f : w;
    float g = s * w;
    fl.glow += (g > fl.glow ? 0.6f : 0.15f) * (g - fl.glow);
    int lv = 2 + (int)(7.f * fl.glow + 0.5f);
    if (held_on(a) || layer_on(a)) lv = lv > 3 ? 3 : lv;
    fl.lv = lv;
    float cn = log2f(cut / 100.f) / 6.f; cn = cn < 0.f ? 0.f : cn > 1.f ? 1.f : cn;
    fl.phi += dt * 6.2831853f * (a->bpm / 240.f) * (0.5f + 2.5f * cn);
    if (fl.phi > 6.2831853f) fl.phi -= 6.2831853f;
    if (a->pos != fl.last_pos) {                                  /* a new step: an accent kicks the face */
        fl.last_pos = a->pos;
        if (a->pos >= 0 && (a->step[a->pos].flags & (ST_NOTE | ST_ACC)) == (ST_NOTE | ST_ACC)) fl.kick_at = now;
    }
    uint32_t h = now * 2654435761u;
    float kick = (float)(int32_t)(now - fl.kick_at) < 150.f ? 2.f * (1.f - (float)(int32_t)(now - fl.kick_at) / 150.f) : 0.f;
    float trem = fl.glow > 0.75f ? 1.f : 0.f;
    float amp = kick > trem ? kick : trem;
    fl.sx = (int)(amp * ((float)((h >> 8) & 255u) / 127.5f - 1.f) + (amp > 0.f ? 0.5f : 0.f));
    fl.sy = (int)(amp * ((float)((h >> 16) & 255u) / 127.5f - 1.f));
    /* the mouth: two periods of the note, from a rising zero crossing, across 63 columns (the scope keeps every
     * 2nd sample, at 1/4096) */
    float f0 = v->f_cur > 20.f ? v->f_cur : 55.f, per = 0.5f * (float)a->sr / f0;
    int W = (int)(2.f * per); W = W < 64 ? 64 : W > 1024 ? 1024 : W;
    uint32_t end = a->scope_w, st = end - (uint32_t)W - 1u;
    int P = (int)per; P = P > 900 ? 900 : P;
    for (int k = 0; k < P; k++) {
        uint32_t j = st - (uint32_t)k;
        if (a->scope[(j - 1u) & 2047u] < 0 && a->scope[j & 2047u] >= 0) { st = j; break; }
    }
    int pk = 0;
    for (int k = 0; k < W; k += 2) { int x = a->scope[(st + (uint32_t)k) & 2047u]; x = x < 0 ? -x : x; if (x > pk) pk = x; }
    float A = pk > 80 ? (3.f + 4.f * fl.glow) / (float)pk : 0.f;
    for (int i = 0; i < 63; i++) {
        float u = (float)(i - 31) / 31.f, x = (float)a->scope[(st + (uint32_t)(i * W / 62)) & 2047u];
        fl.my[i] = (signed char)(9.f + 10.f * (1.f - u * u) - A * x + 0.5f);
    }
}
static float face_atan2(float y, float x)                         /* within 0.005 rad: enough for a pixel */
{
    float ax = x < 0.f ? -x : x, ay = y < 0.f ? -y : y, mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    if (mx == 0.f) return 0.f;
    float t = mn / mx, t2 = t * t;
    float r = t * (0.9998660f + t2 * (-0.3302995f + t2 * (0.1801410f + t2 * (-0.0851330f + t2 * 0.0208351f))));
    if (ay > ax) r = 1.57079633f - r;
    if (x < 0.f) r = 3.14159265f - r;
    return y < 0.f ? -r : r;
}
static int face_live_hole(int dx, int dy)                         /* the eyes and the mouth, at this frame */
{
    if (dx >= -31 && dx <= 31) {
        int i = dx + 31, m = fl.my[i], lo = m - 1, hi = m + 1;
        if (i > 0) { int p = fl.my[i - 1]; if (p < m) lo = p; if (p > m) hi = p; }   /* joins a steep step */
        if (dy >= lo && dy <= hi) return 1;
    }
    for (int e = -1; e <= 1; e += 2) {
        float ex = (float)(dx - 17 * e) * (float)e, ey = (float)(dy + 13);
        float r = sqrtf(ex * ex + ey * ey);
        if (r > 12.5f) continue;
        const float B = 12.f / (5.f * 3.14159265f);
        float u = r / B - (face_atan2(ey, ex) - fl.phi), w = u / 6.2831853f;
        w -= floorf(w + 0.5f);
        if (w * 2.f * 3.14159265f * B < 1.f && w * 2.f * 3.14159265f * B > -1.f) return 1;
    }
    return 0;
}
static void draw_face(cv_t *c, const acid1_t *a, uint32_t now)
{
    if (!face_live(a)) { fl.now = 0; fl.last_pos = -1; draw_face_still(c, a); return; }
    face_live_frame(a, now);
    const int cx = SCR_W / 2 + fl.sx, cy = (SCR_ZONE_Y[Z_ROLL] + SCR_ZONE_Y[Z_ROLL + 1]) / 2 + fl.sy;
    int ya = cy - FACE_R < c->y0 ? c->y0 : cy - FACE_R, yb = cy + FACE_R + 1 > c->y1 ? c->y1 : cy + FACE_R + 1;
    for (int y = ya; y < yb; y++)
        for (int x = cx - FACE_R; x <= cx + FACE_R; x++) {
            int dx = x - cx, dy = y - cy;
            if (dx * dx + dy * dy > FACE_R * FACE_R) continue;
            if (face_live_hole(dx, dy)) continue;
            blend(c, x, y, RGB(255, 210, 0), fl.lv);
        }
}
static int face_bright(const acid1_t *a) { return face_live(a) && fl.lv > 4; }
#else
static void draw_face(cv_t *c, const acid1_t *a, uint32_t now) { (void)now; draw_face_still(c, a); }
static int face_bright(const acid1_t *a) { (void)a; return 0; }
#endif

/* the keys behind the roll: a row for each semitone, lighter for a white key, and a little keyboard on the left, so
 * that a note can be read without its name. Every C is green, with a line across; the key of the step that sounds (or
 * of the held step) lights in its note's colour */
#define KEYS_W 16
#define ROLL_Y0 41
#define ROLL_Y1 163
static int white_pc(int p) { return (0xAB5 >> (p % 12)) & 1; }                           /* C D E F G A B */
/* the first row of pitch p: ppx rows each, sum / 2 (the lowest and highest note) in the middle */
static int row_top(int sum, int ppx, int p) { return 100 + (((sum - 2 * p - 1) * ppx + 1024) >> 1) - 512; }
/* the pitches that rows y0 .. y1 - 1 show, one more at each end for the white keys' overlap */
static void rows_in(int sum, int ppx, int y0, int y1, int *pl, int *ph)
{
    int half = sum / 2;
    *pl = half - (y1 - 100) / ppx - 3; *ph = half + (100 - y0) / ppx + 3;
    if (*pl < 1) *pl = 1;
}
static void key_rows(cv_t *c, int sum, int ppx, int px, int pw)                          /* px, pw: the playing column */
{
    int ya = c->y0 > ROLL_Y0 ? c->y0 : ROLL_Y0, yb = c->y1 < ROLL_Y1 ? c->y1 : ROLL_Y1, pl, ph;
    if (ya >= yb) return;
    rows_in(sum, ppx, ya, yb, &pl, &ph);
    for (int p = pl; p <= ph; p++) {
        int t = row_top(sum, ppx, p), b = row_top(sum, ppx, p - 1), last = b - 1;
        if (t < ya) t = ya;
        if (b > yb) b = yb;
        if (b <= t) continue;
        if (white_pc(p)) rect(c, KEYS_W, t, SCR_W - KEYS_W, b - t, C_WROW);
        if (pw) rect(c, px, t, pw, b - t, white_pc(p) ? C_WPLAY : C_PLAY);
        if (p % 12 == 0 && last < yb) rect(c, KEYS_W, last, SCR_W - KEYS_W, 1, C_CLINE);
    }
}
static void keyboard(cv_t *c, int sum, int ppx, int lit, uint16_t lcol)
{
    const int BW = 9;                                             /* a black key's length */
    int ya = c->y0 > ROLL_Y0 ? c->y0 : ROLL_Y0, yb = c->y1 < ROLL_Y1 ? c->y1 : ROLL_Y1, pl, ph;
    if (ya >= yb) return;
    rows_in(sum, ppx, ya, yb, &pl, &ph);
    rect(c, KEYS_W - 1, ya, 1, yb - ya, C_BG);
    for (int black = 0; black < 2; black++)                       /* the white keys, then the black ones over them */
        for (int p = pl; p <= ph; p++) {
            if (white_pc(p) == black) continue;
            int t = row_top(sum, ppx, p), b = row_top(sum, ppx, p - 1), last;
            if (!black) {                                         /* a white key reaches half way behind its black ones */
                if (!white_pc(p + 1)) t -= ppx / 2;
                if (!white_pc(p + 11)) b += ppx - ppx / 2;
            }
            last = b - 1;
            if (t < ya) t = ya;
            if (b > yb) b = yb;
            if (b <= t) continue;
            uint16_t col = p == lit ? lcol : black ? C_BG : p % 12 == 0 ? C_CKEY : C_KEY;
            rect(c, 0, t, black ? BW : KEYS_W - 1, b - t, col);
            if (!black && last < yb) rect(c, 0, last, KEYS_W - 1, 1, C_KGAP);
        }
}

static void draw_roll(cv_t *c, const acid1_t *a, uint32_t now)
{
    const int CW = (SCR_W - KEYS_W) / SEQ_STEPS, TOP = 48, BOT = 152, MID = (TOP + BOT) / 2;
    int lo = 127, hi = 0;
    for (int s = 0; s < SEQ_STEPS; s++)
        if (a->step[s].flags & ST_NOTE) { int p = a->step[s].pitch; if (p < lo) lo = p; if (p > hi) hi = p; }
    if (lo > hi) lo = hi = 36;
    if (hi - lo < 12) { lo -= (12 - (hi - lo)) / 2; hi = lo + 12; }
    int span = hi - lo, ppx = (BOT - TOP) / span;
    if (ppx > 8) ppx = 8;
#define YP(p) (MID + (((lo + hi - 2 * (p)) * ppx + 1024) >> 1) - 512)                  /* a pitch's middle */
#define XS(s) (KEYS_W + (s) * CW)                             /* a step's left edge */
    int layer = layer_on(a), len = a->pat[a->cur].len, on = a->running && a->pos >= 0;
    uint8_t m = (uint8_t)((a->acc_down ? ST_ACC : 0) | (a->slide_down ? ST_SLIDE : 0));
    int ls = held_on(a) ? a->held_step : on ? a->pos : -1;        /* the step whose key lights */
    int lit = ls >= 0 && ls < len && (a->step[ls].flags & ST_NOTE) ? a->step[ls].pitch : -1;
    key_rows(c, lo + hi, ppx, on ? XS(a->pos) : 0, on ? CW : 0);
    draw_face(c, a, now);                                         /* behind everything else in the roll */
    if (face_bright(a) && a->pos >= 0)                            /* the playing column over the live face */
        for (int y = 41 < c->y0 ? c->y0 : 41; y < 163 && y < c->y1; y++)
            for (int x = XS(a->pos); x < XS(a->pos) + CW; x++) blend(c, x, y, C_PLAY, 10);
    keyboard(c, lo + hi, ppx, lit, lit >= 0 && (a->step[ls].flags & ST_ACC) ? C_ACC : C_NOTE);
    if (len < SEQ_STEPS) rect(c, XS(len) - 1, 41, 2, 122, C_N3);                     /* the pattern's end */
    if (held_on(a)) {                                                                     /* the held step */
        int x = XS(a->held_step);
        rect(c, x, 41, CW, 1, C_WHITE); rect(c, x, 162, CW, 1, C_WHITE);
        rect(c, x, 41, 1, 122, C_WHITE); rect(c, x + CW - 1, 41, 1, 122, C_WHITE);
    }
    for (int s = 0; s < SEQ_STEPS; s++) {
        const step_t *st = &a->step[s], *nx = &a->step[(s + 1) % SEQ_STEPS];
        int x = XS(s) + 1;
        rect(c, XS(s) + 5, 156, 3, (s % 4) ? 2 : 4, (s % 4) ? C_DIM : C_N3);           /* beat ticks */
        if (!(st->flags & ST_NOTE)) continue;
        int acc = st->flags & ST_ACC, sl = st->flags & ST_SLIDE, h = acc ? 6 : 4, y = YP(st->pitch);
        uint16_t col = acc ? C_ACC : C_NOTE;
        if (layer) col = (st->flags & m) == m ? (a->acc_down ? C_ACC : C_SLIDE) : C_DIM;
        if (s >= len) col = C_DIM;                                 /* past the end: kept, not played */
        int w = sl ? CW : 11;                                    /* a slid note reaches the next one */
        if (face_bright(a)) frame(c, x - 1, y - h / 2 - 1, w + 2, h + 2, C_BG);   /* (the face bright behind it) */
        if (acc && s < len && slid_into(a, s) && col != C_DIM) {   /* an accent with no hit: hollow */
            frame(c, x, y - h / 2 - 1, w, h + 2, col);
        } else rect(c, x, y - h / 2, w, h, col);
        if (sl) {
            uint16_t sc = (layer && !(st->flags & m & ST_SLIDE)) || s >= len - 1 ? C_DIM : C_SLIDE;
            int xj = XS(s + 1);
            if ((nx->flags & ST_NOTE) && s < len - 1) {           /* the glide: a join to the next note's pitch */
                int y2 = YP(nx->pitch), ya = y < y2 ? y : y2, yb = y < y2 ? y2 : y;
                rect(c, xj - 1, ya - 1, 2, yb - ya + 2, sc);
            } else rect(c, xj - 1, y - 4, 2, 8, sc);             /* into a rest, or round to step 1 */
        }
    }
    if (a->playin) {
        if (a->playin == 1 && blink_on(now)) rect(c, XS(a->write_pos) + 1, 155, 11, 5, C_WHITE);
        if (a->entry_oct) { char b[12]; put_i(put_s(b, a->entry_oct > 0 ? "OCT +" : "OCT "), a->entry_oct); text_r(c, 236, 42, &FONT_XS, b, C_N3); }
    }
#undef YP
#undef XS
}

/* the strip page's middle: the output as a scope (left), the pedal, mixer and limiter meters (right) */
static void meter_w(cv_t *c, int x, int y, int W, const char *label, const char *val, float v, float mark, uint16_t col, uint16_t over)
{
    text(c, x, y, &FONT_XS, label, C_N3);
    text_r(c, x + W, y, &FONT_XS, val, C_WHITE);
    rect(c, x, y + 18, W, 8, C_N1);
    if (v < 0.f) v = 0.f;
    if (v > 1.f) v = 1.f;
    int w = (int)(v * (float)W + 0.5f), m = (int)(mark * (float)W + 0.5f);
    if (mark > 0.f && w > m) { rect(c, x, y + 18, m, 8, col); rect(c, x + m, y + 18, w - m, 8, over); }
    else rect(c, x, y + 18, w, 8, col);
    if (mark > 0.f) rect(c, x + m, y + 15, 1, 14, C_N3);
}
static void meter(cv_t *c, int x, int y, const char *label, const char *val, float v, float mark, uint16_t col, uint16_t over)
{ meter_w(c, x, y, 92, label, val, v, mark, col, over); }

/* the output as a scope, left of x = 132: 2 samples a column, from the first rising zero crossing in the older
 * part of the ring */
static void scope(cv_t *c, const fxp_t *p)
{
    const int X0 = 8, CW = 124, MID = 102, AMP = 54;
    int n = FX_SCOPE, start = p->scope_w;                     /* the oldest sample */
    int span = 2 * CW, look = n - span, at = 0;
    for (int i = 1; i < look; i++) {
        int s0 = p->scope[(start + i - 1) % n], s1 = p->scope[(start + i) % n];
        if (s0 < 0 && s1 >= 0) { at = i; break; }
    }
    rect(c, X0, MID, CW, 1, C_N1);
    int ceil_y = (int)(3.4f / 3.5f * (float)AMP);
    for (int x = 0; x < CW; x += 4) { rect(c, X0 + x, MID - ceil_y, 2, 1, C_N2); rect(c, X0 + x, MID + ceil_y, 2, 1, C_N2); }
    int py = MID;
    for (int x = 0; x < CW; x++) {
        int s0 = p->scope[(start + at + 2 * x) % n], s1 = p->scope[(start + at + 2 * x + 1) % n];
        int y0 = MID - s0 * AMP / 127, y1 = MID - s1 * AMP / 127;
        int lo = y0 < y1 ? y0 : y1, hi = y0 < y1 ? y1 : y0;
        if (x) { if (py < lo) lo = py; if (py > hi) hi = py; }
        rect(c, X0 + x, lo, 1, hi - lo + 1, C_NOTE);
        py = y1;
    }
}

/* which parts of the chain are doing something */
enum { CH_303, CH_DRIVE, CH_CRUSH, CH_FILTER, CH_MOD, CH_DELAY, CH_HALL, CH_COMP, CH_PUMP, CH_LIMIT, NCH };
static int chain_on(const fxp_t *p, int i)
{
    const float *k = p->k;
    float dt = k[FX_TILT] - 0.5f, dj = k[FX_DJF] - 0.5f;
    switch (i) {
    case CH_DRIVE: return p->pedal != PEDAL_OFF || k[FX_GAIN] > 0.002f || dt > 0.004f || dt < -0.004f;
    case CH_CRUSH: return k[FX_BITS] > 0.002f || k[FX_RATE] > 0.002f;
    case CH_FILTER: return dj > 0.004f || dj < -0.004f;
    case CH_MOD: return p->sel[FXS_MOD] != MOD_OFF;
    case CH_DELAY: return p->sel[FXS_DTIME] != DLY_OFF;
    case CH_HALL: return p->sel[FXS_RSIZE] != REV_OFF;
    case CH_COMP: return k[FX_COMP] > 0.002f;
    case CH_PUMP: return p->sel[FXS_PUMP] != PUMP_OFF && k[FX_PUMPAMT] > 0.002f;
    default: return 1;
    }
}

static void draw_drive(cv_t *c, const fxp_t *p)
{
    char b[16];
    const int MX = 140;
    scope(c, p);
    if (p->pedal == PEDAL_OFF) { text(c, MX, 48, &FONT_XS, "PEDAL", C_N3); text_r(c, MX + 92, 48, &FONT_XS, "off", C_N3); rect(c, MX, 66, 92, 8, C_N1); }
    else {
        put_s(put_i(b, (int)(p->m_rat * 100.f + 0.5f)), " %");
        meter(c, MX, 48, fx_pedal_name(p->pedal), b, p->m_rat, 0.f, C_NOTE, C_NOTE);
    }
    float bx = fx_db(p->m_bx);                                /* over the rail, dB: the bar runs -24 .. +24 */
    if (bx < -60.f) bx = -60.f;
    put_s(put_fixed(b, bx, 0, 1), " dB");
    meter(c, MX, 86, "BX RAIL", p->m_bx > 1e-4f ? b : "-", (bx + 24.f) / 48.f, 0.5f, C_N3, C_ACC);
    put_s(put_fixed(b, -p->m_gr, 1, 0), " dB");
    meter(c, MX, 124, "LIMIT", p->m_gr > 0.05f ? b : "0", p->m_gr / 12.f, 0.f, C_SLIDE, C_SLIDE);
}

static char *put_hz(char *b, float hz)                       /* "800", "13.2k" */
{
    if (hz < 999.5f) return put_i(b, (int)(hz + 0.5f));
    return put_s(put_fixed(b, hz * 0.001f, hz < 9950.f ? 1 : 0, 0), "k");
}

static void draw_digital(cv_t *c, const acid1_t *a)
{
    const fxp_t *p = &a->fx;
    char b[24], *e;
    const int MX = 140;
    scope(c, p);
    int on = chain_on(p, CH_CRUSH);
    if (on) {
        e = put_s(put_fixed(b, fx_bits(p->k[FX_BITS]), 0, 0), " bit ");
        put_hz(e, fx_rate_hz(p->k[FX_RATE], a->sr));
    } else put_s(b, "off");
    meter(c, MX, 48, "CRUSH", b, 0.5f * (p->k[FX_BITS] + p->k[FX_RATE]), 0.f, on ? C_NOTE : C_N2, C_NOTE);
    on = chain_on(p, CH_FILTER);
    if (on) put_hz(put_s(b, p->k[FX_DJF] < 0.5f ? "LP " : "HP "), fx_djf_hz(p->k[FX_DJF]));
    else put_s(b, "off");
    text(c, MX, 86, &FONT_XS, "FILTER", C_N3); text_r(c, MX + 92, 86, &FONT_XS, b, C_WHITE);
    rect(c, MX, 104, 92, 8, C_N1);
    {   int w = (int)((p->k[FX_DJF] - 0.5f) * 92.f);
        if (w >= 0) rect(c, MX + 46, 104, w + 1, 8, on ? C_NOTE : C_N2); else rect(c, MX + 46 + w, 104, -w, 8, on ? C_NOTE : C_N2);
        rect(c, MX + 45, 101, 2, 14, C_N3); }
    int m = p->sel[FXS_MOD];
    const char *mn = m != MOD_OFF ? fx_mod_name(m) : "MOD";
#if FX_FORMANT
    if (m == MOD_FORMANT) {                                       /* VOWEL  A still, or A talk (how much on knob 3) */
        mn = "VOWEL";
        put_s(put_s(b, fx_vowel_name(fx_vowel(p->k[FX_MDEPTH]))), fx_vowel_talk(p->k[FX_MRATE]) <= 0.f ? " still" : " talk");
    } else
#endif
    if (m != MOD_OFF) put_s(put_fixed(b, fx_mrate_hz(p->k[FX_MRATE]), 2, 0), " Hz"); else put_s(b, "off");
    meter(c, MX, 124, mn, b, p->k[FX_MDEPTH], 0.f, m != MOD_OFF ? C_SLIDE : C_N2, C_SLIDE);
}

static void draw_master(cv_t *c, const fxp_t *p)
{
    static const char *const NAME[NCH] = { "303", "DRIVE", "CRUSH", "FILTER", "MOD", "DELAY", "HALL", "COMP", "PUMP", "LIMIT" };
    char b[16];
    const int BW = 42, BH = 24, Y1 = 46, Y2 = 86, PITCH = 46;
    for (int i = 0; i < NCH; i++) {                           /* the chain: five in each row */
        int row = i >= 5, col = row ? i - 5 : i, x = 6 + col * PITCH, y = row ? Y2 : Y1, on = chain_on(p, i);
        const char *nm = i == CH_MOD && p->sel[FXS_MOD] == MOD_FLANGER ? "FLANG" : i == CH_MOD && p->sel[FXS_MOD] == MOD_PHASER ? "PHASE"
#if FX_FORMANT
                       : i == CH_MOD && p->sel[FXS_MOD] == MOD_FORMANT ? "VOWEL"
#endif
                       : i == CH_HALL && p->sel[FXS_RSIZE] == REV_ROOM ? "ROOM" : NAME[i];
        if (on) rect(c, x, y, BW, BH, C_N1);
        frame(c, x, y, BW, BH, on ? (i == CH_303 ? C_N3 : C_NOTE) : C_N2);
        text_c(c, x + BW / 2, y + 5, &FONT_XS, nm, on ? C_WHITE : C_N3);
        if (i != 4 && i != NCH - 1) rect(c, x + BW, y + BH / 2, PITCH - BW, 1, C_N3);     /* to the next */
    }
    rect(c, 6 + 4 * PITCH + BW / 2, Y1 + BH, 1, 8, C_N3);           /* the end of the first row ... */
    rect(c, 6 + BW / 2, Y1 + BH + 8, 4 * PITCH + 1, 1, C_N3);        /* ... back across ... */
    rect(c, 6 + BW / 2, Y1 + BH + 8, 1, Y2 - Y1 - BH - 8, C_N3);     /* ... into the second */
    put_fixed(b, -p->m_comp, 1, 0);                          /* gain reduction, dB */
    meter_w(c, 6, 124, 70, "COMP", p->m_comp > 0.05f ? b : "0", p->m_comp / 24.f, 0.f, C_ACC, C_ACC);
    put_fixed(b, -p->m_pump, 1, 0);
    meter_w(c, 84, 124, 70, "PUMP", p->m_pump > 0.05f ? b : "0", p->m_pump / 18.f, 0.f, C_SLIDE, C_SLIDE);
    put_fixed(b, -p->m_gr, 1, 0);
    meter_w(c, 162, 124, 70, "LIMIT", p->m_gr > 0.05f ? b : "0", p->m_gr / 12.f, 0.f, C_SLIDE, C_SLIDE);
}

/* the delay: the time (and what it is in ms now), the feedback (100 % marked), the echoes' level */
static void draw_delay(cv_t *c, const acid1_t *a)
{
    const fxp_t *p = &a->fx;
    char b[24], *e;
    const int MX = 140;
    scope(c, p);
    int t = p->sel[FXS_DTIME], on = t != DLY_OFF;
    if (on) { e = put_i(b, (int)(fx_dtime_beats(t) * 60000.f / a->bpm + 0.5f)); put_s(e, " ms"); }
    else put_s(b, "off");
    text(c, MX, 48, &FONT_XS, on ? fx_dtime_name(t) : "TIME", on ? C_WHITE : C_N3); text_r(c, MX + 92, 48, &FONT_XS, b, on ? C_WHITE : C_N3);
    rect(c, MX, 66, 92, 8, C_N1);
    if (on) rect(c, MX, 66, 92 * t / (NDTIME - 1), 8, C_NOTE);
    float fb = fx_dfb(p->k[FX_DFB]);
    put_s(put_i(b, (int)(fb * 100.f + 0.5f)), " %");
    meter(c, MX, 86, "FEEDBACK", b, fb / 1.1f, 1.f / 1.1f, on ? C_NOTE : C_N2, C_ACC);
    float d = fx_db(p->m_dly);
    if (d < -60.f) put_s(b, "-"); else put_s(put_fixed(b, d, 0, 0), " dB");
    meter(c, MX, 124, p->throw_on ? "THROW" : "ECHOES", b, (d + 48.f) / 60.f, 0.f, p->throw_on ? C_ACC : C_SLIDE, C_SLIDE);
}

/* the hall: how long it takes to fade (its size is the top line), the band that goes in and rings (low cut to
 * high cut, on 20 Hz .. 20 kHz), the tail's level */
static void draw_hall(cv_t *c, const acid1_t *a)
{
    const fxp_t *p = &a->fx;
    char b[24], *e;
    const int MX = 140;
    scope(c, p);
    int sz = p->sel[FXS_RSIZE], on = sz != REV_OFF;
    float dk = p->k[FX_RDECAY], dec = fx_rdecay_s(dk);
    if (on) put_s(put_fixed(b, dec, dec < 9.95f ? 1 : 0, 0), " s"); else put_s(b, "off");
    meter(c, MX, 48, "DECAY", b, dk, 0.f, on ? C_NOTE : C_N2, C_NOTE);
    float lo = fx_rlow_hz(p->k[FX_RLOW]), hi = fx_rhigh_hz(p->k[FX_RHIGH]);
    e = put_hz(b, lo); e = put_s(e, "-"); put_hz(e, hi);
    text(c, MX, 86, &FONT_XS, "BAND", C_N3); text_r(c, MX + 92, 86, &FONT_XS, b, on ? C_WHITE : C_N3);
    rect(c, MX, 104, 92, 8, C_N1);
    {   /* log 20 Hz .. 20 kHz across the bar (3 decades); a crossed band (the low cut above the high) shows none */
        int x0 = (int)(92.f * logf(lo / 20.f) / 6.9077553f + 0.5f), x1 = (int)(92.f * logf(hi / 20.f) / 6.9077553f + 0.5f);
        if (x0 < 0) x0 = 0;
        if (x1 > 92) x1 = 92;
        if (x1 > x0) rect(c, MX + x0, 104, x1 - x0, 8, on ? C_SLIDE : C_N2);
    }
    float d = fx_db(p->m_rev);
    if (d < -60.f) put_s(b, "-"); else put_s(put_fixed(b, d, 0, 0), " dB");
    meter(c, MX, 124, p->rthrow_on ? "THROW" : "TAIL", b, (d + 48.f) / 60.f, 0.f, p->rthrow_on ? C_ACC : C_SLIDE, C_SLIDE);
}

/* FX held: the five effect pages on white keys 1-5, in the signal's order, each with what it is doing */
static void draw_fx_pick(cv_t *c, const acid1_t *a)
{
    static const char *const NM[ACID1_NFXP] = { "DRIVE", "DIGITAL", "DELAY", "HALL", "MASTER" };
    const fxp_t *p = &a->fx;
    char b[8];
    for (int i = 0; i < ACID1_NFXP; i++) {
        int y = 44 + i * 20, here = acid1_fx_order(i) == a->page;
        const char *st = i == 0 ? fx_pedal_name(p->pedal) : i == 1 ? fx_mod_name(p->sel[FXS_MOD]) : i == 2 ? fx_dtime_name(p->sel[FXS_DTIME])
                       : i == 3 ? fx_rsize_name(p->sel[FXS_RSIZE]) : fx_pump_name(p->sel[FXS_PUMP]);
        if (here) rect(c, 8, y - 2, 224, 20, C_N1);
        frame(c, 12, y, 16, 16, here ? C_WHITE : C_N2);
        put_i(b, i + 1);
        text_c(c, 20, y + 2, &FONT_XS, b, here ? C_WHITE : C_N3);
        text(c, 38, y + 1, &FONT_S, NM[i], here ? C_WHITE : C_N3);
        int off = st[0] == 'O' && st[1] == 'F';           /* "OFF" */
        text_r(c, 226, y + 3, &FONT_XS, off ? "off" : st, off ? C_N2 : C_NOTE);
    }
    /* the black keys, in the places SEQ's tools have: this page back to its start, undo, everything back */
    text_c(c, SCR_W / 2, 146, &FONT_XS, "RESET UNDO - | - - | RESET ALL", C_N3);
}

static void draw_strip(cv_t *c, const acid1_t *a)
{
    if (a->page == 1) draw_drive(c, &a->fx);
    else if (a->page == 2) draw_digital(c, a);
    else if (a->page == PAGE_DELAY) draw_delay(c, a);
    else if (a->page == PAGE_HALL) draw_hall(c, a);
    else draw_master(c, &a->fx);
}

/* BTN_MIDI held: each knob's label becomes its CC number (acid1_cc_map), for setting up a sequencer */
static const char *cc_label(char *b, const acid1_t *a, int role, int fx, const char *label)
{
    if (!a->mdown) return label;
    for (int i = 0; i < acid1_cc_n; i++)
        if ((role >= 0 && acid1_cc_map[i].role == role) || (fx >= 0 && acid1_cc_map[i].fx == fx)) { put_i(put_s(b, "CC"), acid1_cc_map[i].cc); return b; }
    return label;
}

/* the strip's knobs, a page at a time, in the order they sit: Accent and Tuning on the left, K1-K4 on the right */
typedef struct { int role, fx; const char *label, *name; } fxm_t;
static const fxm_t FXM[FX_PAGES][6] = {
    { { EN_PRESET, FX_TILT, "TILT", "EQ TILT" }, { EN_ALGO, FX_GAIN, "GAIN", "BX GAIN" }, { EN_K1, FX_DRIVE, "DRIVE", "DRIVE" },
      { EN_K2, FX_FILTER, "FILT", "FILTER" }, { EN_K3, FX_BLEND, "BLEND", "BLEND" }, { EN_K4, FX_LEVEL, "LEVEL", "LEVEL" } },
    { { EN_PRESET, FX_RATE, "RATE", "CRUSH RATE" }, { EN_ALGO, FX_BITS, "BITS", "CRUSH BITS" }, { EN_K1, FX_DJF, "DJ", "DJ FILTER" },
      { EN_K2, FX_DJRES, "RES", "FILTER RES" }, { EN_K3, FX_MRATE, "SPEED", "MOD SPEED" }, { EN_K4, FX_MDEPTH, "DEPTH", "MOD DEPTH" } },
    { { EN_PRESET, FX_PUMPAMT, "PUMP", "PUMP" }, { EN_ALGO, FX_COMP, "COMP", "COMPRESSION" }, { EN_K1, FX_ATT, "ATT", "ATTACK" },
      { EN_K2, FX_REL, "REL", "RELEASE" }, { EN_K3, FX_PMIX, "MIX", "PARALLEL MIX" }, { EN_K4, FX_OUT, "OUT", "OUTPUT" } },
    { { EN_PRESET, FX_DFB, "FDBK", "FEEDBACK" }, { EN_ALGO, FX_DSEND, "SEND", "DELAY SEND" }, { EN_K1, FX_DLOW, "LOW", "LOW CUT" },
      { EN_K2, FX_DHIGH, "HIGH", "HIGH CUT" }, { EN_K3, FX_DWOW, "WOW", "TAPE WOW" }, { EN_K4, FX_DLEVEL, "LEVEL", "ECHO LEVEL" } },
    { { EN_PRESET, FX_RDECAY, "DECAY", "DECAY" }, { EN_ALGO, FX_RSEND, "SEND", "HALL SEND" }, { EN_K1, FX_RLOW, "LOW", "LOW CUT" },
      { EN_K2, FX_RHIGH, "HIGH", "HIGH CUT" }, { EN_K3, FX_RPRE, "PRE", "PRE-DELAY" }, { EN_K4, FX_RLEVEL, "LEVEL", "HALL LEVEL" } } };

/* the formant renames knobs 3 and 4 */
static const char *fxm_name(const fxp_t *p, const fxm_t *m, int big)
{
#if FX_FORMANT
    if (p->sel[FXS_MOD] == MOD_FORMANT && (m->fx == FX_MRATE || m->fx == FX_MDEPTH)) return m->fx == FX_MRATE ? "TALK" : "VOWEL";
#else
    (void)p;
#endif
    return big ? m->name : m->label;
}

static int fx_bipolar(int fx) { return fx == FX_TILT || fx == FX_DJF || fx == FX_OUT; }
static int fx_dim(const fxp_t *p, int fx)                     /* a knob whose part is switched off */
{
    if (fx >= FX_DRIVE && fx <= FX_LEVEL) return p->pedal == PEDAL_OFF;
    if (fx == FX_MRATE || fx == FX_MDEPTH) return p->sel[FXS_MOD] == MOD_OFF;
    if (fx == FX_DJRES) return !chain_on(p, CH_FILTER);
    if (fx == FX_ATT || fx == FX_REL || fx == FX_PMIX) return p->k[FX_COMP] <= 0.002f;
    if (fx == FX_PUMPAMT) return p->sel[FXS_PUMP] == PUMP_OFF;
    if (fx >= FX_DSEND && fx <= FX_DLEVEL) return p->sel[FXS_DTIME] == DLY_OFF;
    if (fx >= FX_RSEND && fx <= FX_RLEVEL) return p->sel[FXS_RSIZE] == REV_OFF;
    return 0;
}

/* a knob's value as the screen says it: the number (big) and its unit */
static const char *fx_value(char *b, const acid1_t *a, int fx, float v)
{
    switch (fx) {
    case FX_GAIN:   put_fixed(b, fx_gain_db(v), 1, 1); return "dB gain";
    case FX_TILT:   put_fixed(b, fx_tilt_db(v), 1, 1); return "dB at 10 kHz";
    case FX_DRIVE:  put_fixed(b, fx_drive_db(v), 0, 1); return "dB gain, top";
    case FX_FILTER: put_i(b, (int)(fx_filter_hz(v) + 0.5f)); return "Hz corner";
    case FX_BLEND:  put_i(b, (int)(v * 100.f + 0.5f)); return "% pedal";
    case FX_LEVEL: { float d = fx_level_db(v); if (d < -60.f) put_s(b, "-"); else put_fixed(b, d, 1, 0); return "dB volume"; }
    case FX_BITS:   put_fixed(b, fx_bits(v), 1, 0); return v > 0.002f ? "bits" : "bits: off";
    case FX_RATE:   put_i(b, (int)(fx_rate_hz(v, a->sr) + 0.5f)); return v > 0.002f ? "Hz held" : "Hz: off";
    case FX_DJF: { float d = v - 0.5f;
                   if (d < 0.004f && d > -0.004f) { put_s(b, "-"); return "off: the middle"; }
                   put_i(b, (int)(fx_djf_hz(v) + 0.5f)); return d < 0.f ? "Hz LP" : "Hz HP"; }
    case FX_DJRES:  put_fixed(b, fx_djq(v), 1, 0); return "Q";
#if FX_FORMANT
    case FX_MRATE:  if (a->fx.sel[FXS_MOD] == MOD_FORMANT) {
                        float t = fx_vowel_talk(v); if (t <= 0.f) { put_s(b, "-"); return "still"; }
                        put_i(b, (int)(t * 100.f + 0.5f)); return "% talk: notes open it"; }
                    put_fixed(b, fx_mrate_hz(v), 2, 0); return "Hz";
    case FX_MDEPTH: if (a->fx.sel[FXS_MOD] == MOD_FORMANT) { put_s(b, fx_vowel_name(fx_vowel(v))); return "vowel"; }
                    put_i(b, (int)(v * 100.f + 0.5f)); return "% depth";
#else
    case FX_MRATE:  put_fixed(b, fx_mrate_hz(v), 2, 0); return "Hz";
    case FX_MDEPTH: put_i(b, (int)(v * 100.f + 0.5f)); return "% depth";
#endif
    case FX_COMP:   put_fixed(b, fx_comp_db(v), 1, 0); return "dB threshold";
    case FX_PUMPAMT: put_fixed(b, -fx_pump_db(v), 1, 0); return "dB duck";
    case FX_ATT:    put_fixed(b, fx_att_ms(v), 1, 0); return "ms attack";
    case FX_REL:    put_i(b, (int)(fx_rel_ms(v) + 0.5f)); return "ms release";
    case FX_PMIX:   put_i(b, (int)(v * 100.f + 0.5f)); return "% compressed";
    case FX_DSEND:  put_i(b, (int)(v * 100.f + 0.5f)); return "% into the delay";
    case FX_DFB:    put_i(b, (int)(fx_dfb(v) * 100.f + 0.5f)); return fx_dfb(v) > 1.f ? "% feedback: a spiral" : "% feedback";
    case FX_DLOW:   put_i(b, (int)(fx_dlow_hz(v) + 0.5f)); return "Hz low cut, each repeat";
    case FX_DHIGH:  put_hz(b, fx_dhigh_hz(v)); return "Hz high cut, each repeat";
    case FX_DWOW:   put_fixed(b, fx_dwow_ms(v), 1, 0); return "ms tape wobble";
    case FX_DLEVEL: put_fixed(b, fx_dlevel_db(v), 1, 1); return "dB echoes";
    case FX_RSEND:  put_i(b, (int)(v * 100.f + 0.5f)); return "% into the hall";
    case FX_RDECAY: { float t = fx_rdecay_s(v); put_fixed(b, t, t < 9.95f ? 1 : 0, 0); return "s to fade 60 dB"; }
    case FX_RLOW:   put_i(b, (int)(fx_rlow_hz(v) + 0.5f)); return "Hz low cut, going in";
    case FX_RHIGH:  put_hz(b, fx_rhigh_hz(v)); return "Hz high cut, in the tail";
    case FX_RPRE:   put_i(b, (int)(fx_rpre_ms(v) + 0.5f)); return "ms before the hall";
    case FX_RLEVEL: put_fixed(b, fx_rlevel_db(v), 1, 1); return "dB hall";
    default:        put_fixed(b, fx_out_db(v), 1, 1); return "dB output";
    }
}

/* a knob being turned: its name and number on top, and all six knobs below in the order they sit, the turned one lit.
 * sel -1: the knob or button is not one of the six (SELECT, the tempo), so a thin line shows where it is: frac 0..1,
 * or choice k of n */
typedef struct { float v; int bip, dim; const char *label; } knob6_t;
static void draw_turned(cv_t *c, const char *name, const char *val, const char *unit, uint16_t vcol, const knob6_t k[6], int sel,
                        float frac, int k_of, int n, uint16_t lcol)
{
    char u[32]; int i = 0;
    int x = text(c, 10, 164, &FONT_M, name, C_WHITE), room = 232 - x - 8 - text_w(&FONT_M, val) - 4;
    while (unit[i] && i < 31) { u[i] = unit[i]; i++; }
    u[i] = 0;
    if (text_w(&FONT_XS, u) > room) { for (i = 0; u[i] && u[i] != ' ' && u[i] != ':'; i++) {} u[i] = 0; }    /* no room: "Hz" */
    if (text_w(&FONT_XS, u) > room) u[0] = 0;
    int xr = 232;
    if (u[0]) { text_r(c, xr, 173, &FONT_XS, u, C_N3); xr -= text_w(&FONT_XS, u) + 4; }
    text_r(c, xr, 164, &FONT_M, val, vcol);
    if (sel < 0) {
        if (n > 0) { int w = (220 - 4 * (n - 1)) / n; for (int j = 0; j < n; j++) rect(c, 10 + j * (w + 4), 192, w, 3, j == k_of ? C_NOTE : C_N1); }
        else { rect(c, 10, 192, 220, 3, C_N1); rect(c, 10, 192, (int)((frac < 0.f ? 0.f : frac > 1.f ? 1.f : frac) * 220.f + 0.5f), 3, C_NOTE); }
    }
    rect(c, 80, 198, 1, 36, C_N1);
    for (int j = 0; j < 6; j++) {
        int bx = j * 40 + 13;
        uint16_t col = j == sel ? C_NOTE : k[j].dim ? C_N2 : C_N3;
        rect(c, bx, 197, 14, 21, C_N1);
        if (k[j].bip) {
            int h = (int)((k[j].v - 0.5f) * 20.f);
            if (h >= 0) rect(c, bx, 207 - h, 14, h + 1, col); else rect(c, bx, 207, 14, 1 - h, col);
            rect(c, bx - 3, 207, 20, 1, C_N3);
        } else { int h = (int)(k[j].v * 21.f + 0.5f); rect(c, bx, 218 - h, 14, h, col); }
        text_c(c, j * 40 + 20, 219, &FONT_XS, k[j].label, j == sel ? C_WHITE : lcol);
    }
}

static void draw_fx_knobs(cv_t *c, const acid1_t *a, uint32_t now)
{
    char b[24];
    const fxp_t *p = &a->fx;
    int fp = acid1_fx_page(a->page), fs = acid1_page_sel(a->page);
    const fxm_t *M = FXM[fp];
    if (focus_on(a, now) && a->focus != FOCUS_TEMPO) {
        int r = a->focus, i = -1;
        knob6_t k[6]; char lb[6][8];
        for (int j = 0; j < 6; j++) {
            if (M[j].role == r) i = j;
            k[j] = (knob6_t){ p->k[M[j].fx], fx_bipolar(M[j].fx), fx_dim(p, M[j].fx), cc_label(lb[j], a, -1, M[j].fx, fxm_name(p, &M[j], 0)) };
        }
        if (i < 0) {                                          /* Select: the page's choice */
            static const char *const T[FX_PAGES] = { "PEDAL", "MOD", "PUMP", "DELAY TIME", "HALL SIZE" };
            int sel = fs == FXS_PEDAL ? p->pedal : p->sel[fs], n = fx_nsel(fs);
            const char *nm = fs == FXS_PEDAL ? fx_pedal_name(sel) : fs == FXS_MOD ? fx_mod_name(sel) : fs == FXS_PUMP ? fx_pump_name(sel)
                           : fs == FXS_RSIZE ? fx_rsize_name(sel) : fx_dtime_name(sel);
            draw_turned(c, T[fp], nm, "", sel ? C_NOTE : C_N3, k, -1, 0.f, sel, n, a->mdown ? C_WHITE : C_N3);
            return;
        }
        const char *unit = fx_value(b, a, M[i].fx, p->k[M[i].fx]);
        draw_turned(c, fxm_name(p, &M[i], 1), b, unit, C_NOTE, k, i, 0.f, 0, 0, a->mdown ? C_WHITE : C_N3);
        return;
    }
    rect(c, 80, 172, 1, 62, C_N1);
    for (int i = 0; i < 6; i++) {
        int x = i * 40, dim = fx_dim(p, M[i].fx);
        float v = p->k[M[i].fx];
        rect(c, x + 14, 172, 12, 42, C_N1);
        if (fx_bipolar(M[i].fx)) {
            int h = (int)((v - 0.5f) * 42.f);
            if (h >= 0) rect(c, x + 14, 193 - h, 12, h + 1, dim ? C_N2 : C_NOTE); else rect(c, x + 14, 193, 12, -h, dim ? C_N2 : C_NOTE);
            rect(c, x + 11, 193, 18, 1, C_N3);
        } else {
            int h = (int)(v * 42.f + 0.5f);
            rect(c, x + 14, 214 - h, 12, h, dim ? C_N2 : C_NOTE);
        }
        char lb[8];
        text_c(c, x + 20, 219, &FONT_XS, cc_label(lb, a, -1, M[i].fx, fxm_name(p, &M[i], 0)), a->mdown ? C_WHITE : C_N3);
    }
}

/* the settings page: each setting with its value and a line on what it does; K1 Character, Accent the channel */
static void put_pct(char *b, float v) { put_s(put_i(b, (int)(v * 100.f + 0.5f)), " %"); }
static const char *char_note(float v)
{
    return v < 0.005f ? "off: the approved sound" : v < 0.45f ? "a little" : v < 0.55f ? "the listening test's B"
         : v < 0.95f ? "more than B" : "4 times B";
}
/* the settings page: one row a setting, the knob or button that sets it in grey, by the name printed on the FM-1 */
static void set_row(cv_t *c, int y, const char *name, const char *val, float bar, const char *knob, int on)
{
    (void)bar;                                            /* the knob zone below shows each as a bar */
    text(c, 10, y, &FONT_XS, name, C_WHITE);
    text_r(c, 158, y, &FONT_XS, val, on ? C_NOTE : C_N3);
    text_r(c, 232, y, &FONT_XS, knob, C_N3);
}
static void draw_settings(cv_t *c, const acid1_t *a)
{
    char b[24];
    put_pct(b, a->character);
    set_row(c, 43, "CHARACTER", b, a->character, "KNOB1", a->character > 0.005f);
    put_i(b, a->mchan + 1);
    set_row(c, 55, "MIDI CHANNEL", b, -1.f, "ALGORITHM", 1);
    if (a->vary > 0.005f) put_pct(b, 0.3f * a->vary); else put_s(b, "off");
    set_row(c, 67, "VARY EACH LOOP", b, a->vary, "KNOB4", a->vary > 0.005f);
    set_row(c, 79, "OSC START", a->p.osc_reset ? "RESET" : "FREE", -1.f, "LFO", a->p.osc_reset);
    set_row(c, 91, "FACE", a->face_off ? "OFF" : "ON", -1.f, "SEL", !a->face_off);
    rect(c, 192, 109, 40, 1, C_N1);
    text(c, 10, 103, &FONT_XS, "NEW LINES: SEQ + 1st black key", C_N3);
    set_row(c, 115, "SCALE", acid1_scale_name[a->gen_scale], -1.f, "SELECT", 1);
    put_pct(b, a->gen_notes);   set_row(c, 127, "NOTES", b, a->gen_notes, "PRESETS", 1);
    put_pct(b, a->gen_slides);  set_row(c, 139, "SLIDES", b, a->gen_slides, "KNOB2", 1);
    put_pct(b, a->gen_accents); set_row(c, 151, "ACCENTS", b, a->gen_accents, "KNOB3", 1);
}
static void draw_settings_knobs(cv_t *c, const acid1_t *a, uint32_t now)
{
    char b[24];
    static const char *const LB[NE] = { "SCALE", "MIDI", "NOTES", "CHAR", "SLIDE", "ACC", "VARY" };
    static const char *const NM[NE] = { "SCALE", "MIDI CHANNEL", "NOTES", "CHARACTER", "SLIDES", "ACCENTS", "VARY" };
    float v[NE] = { (float)a->gen_scale / (float)(NGEN - 1), (float)a->mchan / 15.f, a->gen_notes, a->character,
                    a->gen_slides, a->gen_accents, a->vary };
    if (focus_on(a, now) && a->focus >= 0 && a->focus < NE) {
        int r = a->focus;
        const char *unit = r == EN_K1 ? char_note(a->character) : r == EN_ALGO ? "1-16" : r == EN_SELECT ? "for new lines"
                         : r == EN_K4 ? "of the steps change, each loop" : "% of a new line";
        text(c, 10, 174, &FONT_S, NM[r], C_WHITE);
        text(c, 10, 196, &FONT_XS, unit, C_N3);
        if (r == EN_SELECT) text_r(c, 232, 176, &FONT_M, acid1_scale_name[a->gen_scale], C_NOTE);
        else {
            if (r == EN_ALGO) put_i(b, a->mchan + 1);
            else if (r == EN_K4) put_i(b, (int)(30.f * a->vary + 0.5f));
            else put_i(b, (int)(v[r] * 100.f + 0.5f));
            text_r(c, 232, 166, &FONT_L, b, C_WHITE);
        }
        rect(c, 10, 222, 220, 8, C_N1);
        rect(c, 10, 222, (int)(v[r] * 220.f + 0.5f), 8, C_NOTE);
        return;
    }
    rect(c, 80, 172, 1, 62, C_N1);
    for (int i = 0; i < 6; i++) {
        int x = i * 40, role = METER[i].role, h = (int)(v[role] * 42.f + 0.5f);
        rect(c, x + 14, 172, 12, 42, C_N1);
        rect(c, x + 14, 214 - h, 12, h, role == EN_K4 && a->vary <= 0.005f ? C_N2 : C_NOTE);
        text_c(c, x + 20, 219, &FONT_XS, LB[role], C_N3);
    }
}

static void draw_knobs(cv_t *c, const acid1_t *a, uint32_t now)
{
    if (a->page && !(focus_on(a, now) && a->focus == FOCUS_TEMPO)) {
        rect(c, 0, 164, SCR_W, 1, C_N1);
        if (a->page == PAGE_SETTINGS) draw_settings_knobs(c, a, now); else draw_fx_knobs(c, a, now);
        return;
    }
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
        knob6_t k[6]; char lb[6][8]; int sel = -1;
        for (int i = 0; i < 6; i++) {
            if (METER[i].role == r) sel = i;
            k[i] = (knob6_t){ a->kv[METER[i].role], METER[i].role == KN_TUNING, 0, cc_label(lb[i], a, METER[i].role, -1, METER[i].label) };
        }
        draw_turned(c, name, b, unit, C_NOTE, k, sel, bar, 0, 0, a->mdown ? C_WHITE : C_N3);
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
        char lb[8];
        text_c(c, x + 20, 219, &FONT_XS, cc_label(lb, a, METER[i].role, -1, METER[i].label), a->mdown ? C_WHITE : C_N3);
    }
}

/* ---------------------------------------------------------------- what changed --- */
static uint32_t mix32(uint32_t h, uint32_t v) { h ^= v; return h * 16777619u; }

static void keys(const acid1_t *a, uint32_t now, uint32_t k[SCR_NZ])
{
    uint32_t t = 2166136261u, r = 2166136261u, n = 2166136261u;
    int held = held_on(a) ? a->held_step : -1, layer = layer_on(a);
    t = mix32(t, (uint32_t)(a->bpm * 10.f)); t = mix32(t, (uint32_t)a->p.square); t = mix32(t, (uint32_t)a->p.super); t = mix32(t, (uint32_t)a->playin);
    t = mix32(t, (uint32_t)a->running); t = mix32(t, (uint32_t)(held + 1));
    t = mix32(t, (uint32_t)a->cur); t = mix32(t, (uint32_t)(a->next + 1)); t = mix32(t, (uint32_t)a->ext);
    t = mix32(t, (uint32_t)(a->pat_down ? 1 + a->pat_src + 1 : 0)); t = mix32(t, a->pat[a->cur].len);
    t = mix32(t, (uint32_t)(a->chain_edit * 64 + a->chain_n)); t = mix32(t, (uint32_t)a->chain_i);
    for (int i = 0; i < a->chain_n; i++) t = mix32(t, a->chain[i]);
    if (a->chain_edit) { t = mix32(t, 0xC4u + (uint32_t)a->chain_new_n); for (int i = 0; i < a->chain_new_n; i++) t = mix32(t, a->chain_new[i]); }
    t = mix32(t, (uint32_t)(layer ? a->acc_down + 2 * a->slide_down + 1 : 0));
    t = mix32(t, (uint32_t)a->page); t = mix32(t, (uint32_t)a->fx.pedal); t = mix32(t, (uint32_t)a->cores);
    t = mix32(t, (uint32_t)(a->battery + 2)); t = mix32(t, (uint32_t)a->muted);
    t = mix32(t, (uint32_t)(a->fx.bypass && a->strip)); t = mix32(t, (uint32_t)a->fx_tool_page);
    if (mute_shown(a)) { t = mix32(t, 0x6A7Eu + (uint32_t)a->gate); if (a->gate) t = mix32(t, (uint32_t)(acid1_gate_pos(a) * 7.f)); }
    t = mix32(t, (uint32_t)(a->fxb_down && a->strip));
    if (a->fxb_down && a->strip) {                        /* the chooser: the page and what each is doing */
        r = mix32(r, 0xF1u + (uint32_t)a->page); r = mix32(r, (uint32_t)a->fx.pedal);
        r = mix32(r, (uint32_t)(a->fx.sel[FXS_MOD] * 64 + a->fx.sel[FXS_DTIME] * 8 + a->fx.sel[FXS_RSIZE] * 2 + a->fx.sel[FXS_PUMP] * 1024));
    }
    if (a->mdown) { t = mix32(t, 0x4D00u + (uint32_t)a->mchan); t = mix32(t, (uint32_t)a->mlast_n); }
    if (held >= 0) { t = mix32(t, a->step[held].flags); t = mix32(t, a->step[held].pitch); t = mix32(t, (uint32_t)slid_into(a, held)); }
    for (int s = 0; s < SEQ_STEPS; s++) { r = mix32(r, a->step[s].flags); r = mix32(r, a->step[s].pitch); }
    r = mix32(r, (uint32_t)(a->running ? a->pos + 1 : 0)); r = mix32(r, (uint32_t)(held + 1));
    r = mix32(r, (uint32_t)face_level(a));
    r = mix32(r, (uint32_t)a->cur); r = mix32(r, a->pat[a->cur].len);
    r = mix32(r, (uint32_t)(layer ? a->acc_down + 2 * a->slide_down + 1 : 0));
    if (a->playin) { r = mix32(r, 0x100u + (uint32_t)a->write_pos); r = mix32(r, (uint32_t)(a->entry_oct + 8)); r = mix32(r, (uint32_t)blink_on(now)); }
    n = mix32(n, (uint32_t)a->page); n = mix32(n, (uint32_t)a->mdown);
    if (a->page == PAGE_SETTINGS) {
        uint32_t st = (uint32_t)(a->character * 1000.f) * 16u + (uint32_t)a->mchan;
        st = mix32(st, (uint32_t)(a->gen_notes * 1000.f)); st = mix32(st, (uint32_t)(a->gen_slides * 1000.f));
        st = mix32(st, (uint32_t)(a->gen_accents * 1000.f)); st = mix32(st, (uint32_t)(a->vary * 1000.f));
        st = mix32(st, (uint32_t)a->gen_scale); st = mix32(st, (uint32_t)(a->p.osc_reset + 2 * a->face_off));
        r = mix32(r, st); n = mix32(n, st);
    }
    t = mix32(t, tool_on(a, now) ? 0x7700u + (uint32_t)a->tool : 0u); t = mix32(t, (uint32_t)(a->transpose + 64));
    t = mix32(t, a->vary > 0.005f); r = mix32(r, (uint32_t)(a->pat_down + 2 * a->chain_edit));
    if (a->page) {                                        /* the strip: the scope moves all the time */
        r = mix32(r, 0x55u + (uint32_t)a->fx.scope_w); r = mix32(r, (uint32_t)a->fx.pedal);
        r = mix32(r, (uint32_t)(a->fx.sel[FXS_MOD] * 8 + a->fx.sel[FXS_PUMP])); r = mix32(r, (uint32_t)(a->fx.m_comp * 10.f));
        r = mix32(r, (uint32_t)(a->fx.sel[FXS_DTIME] * 2 + a->fx.throw_on)); r = mix32(r, (uint32_t)(a->fx.m_dly * 20.f));
        r = mix32(r, (uint32_t)(a->fx.sel[FXS_RSIZE] * 2 + a->fx.rthrow_on)); r = mix32(r, (uint32_t)(a->fx.m_rev * 20.f));
        r = mix32(r, (uint32_t)(a->bpm * 10.f));
        r = mix32(r, (uint32_t)(a->fx.m_pump * 10.f));
        for (int i = 0; i < NFX; i++) r = mix32(r, (uint32_t)(a->fx.k[i] * 1000.f));
        r = mix32(r, (uint32_t)(a->fx.m_rat * 100.f)); r = mix32(r, (uint32_t)(a->fx.m_bx * 100.f)); r = mix32(r, (uint32_t)(a->fx.m_gr * 10.f));
        n = mix32(n, (uint32_t)a->fx.pedal); n = mix32(n, (uint32_t)(a->fx.sel[FXS_MOD] * 8 + a->fx.sel[FXS_PUMP]));
        n = mix32(n, (uint32_t)a->fx.sel[FXS_DTIME]); t = mix32(t, (uint32_t)(a->fx.sel[FXS_DTIME] * 2 + a->fx.throw_on));
        n = mix32(n, 0x300u + (uint32_t)a->fx.sel[FXS_RSIZE]); t = mix32(t, (uint32_t)(a->fx.sel[FXS_RSIZE] * 2 + a->fx.rthrow_on));
    }
    if (focus_on(a, now)) {
        n = mix32(n, 0x1000u + (uint32_t)a->focus);
        n = mix32(n, a->focus == FOCUS_TEMPO ? (uint32_t)(a->bpm * 10.f) : a->page ? 0u : (uint32_t)(a->kv[a->focus] * 10000.f));
    }
    if (a->page) for (int i = 0; i < NFX; i++) n = mix32(n, (uint32_t)(a->fx.k[i] * 10000.f));
    else for (int i = 0; i < 6; i++) n = mix32(n, (uint32_t)(a->kv[METER[i].role] * 1000.f));
#if ACID1_FACE
    if (face_live(a)) r = mix32(r, now / FACE_FRAME_MS);          /* the live face: a frame each FACE_FRAME_MS */
#endif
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
    if (y0 < SCR_ZONE_Y[Z_TOP + 1]) draw_top(&c, a, now);
    if (y0 < SCR_ZONE_Y[Z_ROLL + 1] && y0 + h > SCR_ZONE_Y[Z_ROLL]) {
        if (a->fxb_down && a->strip) draw_fx_pick(&c, a);
        else if (a->page == PAGE_SETTINGS) draw_settings(&c, a);
        else if (a->page) draw_strip(&c, a);
        else { draw_roll(&c, a, now); seq_hint(&c, a); }
    }
    if (y0 + h > SCR_ZONE_Y[Z_KNOBS]) draw_knobs(&c, a, now);
}
