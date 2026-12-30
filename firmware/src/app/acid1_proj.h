/* SPDX-License-Identifier: GPL-3.0-only
 * ACID-1's project: what a save holds (acid1_main.c keeps it in the flash), taken from the core and put back into it,
 * and its way over USB to the installer page and back (web/install/fm1proj.js). No hardware here: host/projtest.c
 * tests it on a computer, and web/proj-test.mjs reads and writes the same bytes. */
#ifndef ACID1_PROJ_H
#define ACID1_PROJ_H
#include <stdint.h>
#include <string.h>
#include "acid1.h"

#define PROJ_MAGIC 0x4A525031u                      /* "1PRJ" */
#define PROJ_VERSION 5u                             /* 2: the settings page (Character, MIDI channel, new lines, vary);
                                                     * 3: the effects; 4: the delay and the chain; 5: the hall */
typedef struct {
    uint32_t magic;
    uint16_t version, size;
    float kv[NE], bpm;
    uint8_t square, cur, mchan, character;        /* character: 0..255 for 0..1 */
    uint8_t gen_scale, gen_notes, gen_slides, gen_accents, vary;   /* the settings page, 0..255 for 0..1 */
    uint8_t cal;                                  /* DECAY's law when saved: 2 the 303's circuit; 1 the Bassline's, 0 the first (moved on load) */
    uint8_t osc_reset;                            /* the settings page's OSC START: 0 free (the 303), 1 reset */
    uint8_t face_off;                             /* the settings page's FACE: 0 on (and in older saves), 1 off */
    uint8_t res[8];                               /* room for settings to come (0: their default) */
    pattern_t pat[NPAT];
    /* version 3: the effects' three pages (their knobs, the pedal, the mod and the pump choices) */
    float fx_k[FX_V3_N];
    uint8_t fx_pedal, fx_mod, fx_pump, fx_res;
    /* version 4: the delay (its knobs, its time) and the chain */
    float fx_k4[FX_V4_N - FX_V3_N];
    uint8_t fx_dtime, chain_n, res4[2];
    uint8_t chain[16];
    /* version 5: the hall (its knobs, its size); the mute's gate (in what was a spare byte: 0, the plain mute, in
     * an early version 5 save) */
    float fx_k5[NFX - FX_V4_N];
    uint8_t fx_rsize, gate, res5[2];
} proj_t;
#define PROJ_V2_SIZE ((uint32_t)__builtin_offsetof(proj_t, fx_k))     /* a version 2 save: all before the effects */
#define PROJ_V3_SIZE ((uint32_t)__builtin_offsetof(proj_t, fx_k4))    /* a version 3 save: all before the delay */
#define PROJ_V4_SIZE ((uint32_t)__builtin_offsetof(proj_t, fx_k5))    /* a version 4 save: all before the hall */
_Static_assert(__builtin_offsetof(proj_t, fx_k) == 588u, "proj_t: a version 2 save is the first 588 bytes");
_Static_assert(__builtin_offsetof(proj_t, fx_k4) == 664u, "proj_t: a version 3 save is the first 664 bytes");
_Static_assert(__builtin_offsetof(proj_t, fx_k5) == 708u, "proj_t: a version 4 save is the first 708 bytes");
static void proj_take(proj_t *p, const acid1_t *a)   /* a snapshot of the core (it reads only) */
{
    uint32_t r;
    memset(p, 0, sizeof *p);
    p->magic = PROJ_MAGIC;
    p->version = (uint16_t)PROJ_VERSION;
    p->size = (uint16_t)sizeof *p;
    for (r = 0; r < NE; r++)
        p->kv[r] = a->kv[r];
    p->bpm = a->bpm;
    p->square = (uint8_t)(a->p.square != 0);
    p->cur = (uint8_t)a->cur;
    p->mchan = (uint8_t)a->mchan;
    p->character = (uint8_t)(a->character * 255.f + 0.5f);
    p->gen_scale = (uint8_t)a->gen_scale;
    p->gen_notes = (uint8_t)(a->gen_notes * 255.f + 0.5f);
    p->gen_slides = (uint8_t)(a->gen_slides * 255.f + 0.5f);
    p->gen_accents = (uint8_t)(a->gen_accents * 255.f + 0.5f);
    p->vary = (uint8_t)(a->vary * 255.f + 0.5f);
    p->osc_reset = (uint8_t)(a->p.osc_reset != 0);
    p->face_off = (uint8_t)(a->face_off != 0);
    p->cal = 2u;
    memcpy(p->pat, a->pat, sizeof a->pat);
    for (r = 0; r < FX_V3_N; r++)
        p->fx_k[r] = a->fx.k[r];
    for (r = FX_V3_N; r < FX_V4_N; r++)
        p->fx_k4[r - FX_V3_N] = a->fx.k[r];
    for (r = FX_V4_N; r < NFX; r++)
        p->fx_k5[r - FX_V4_N] = a->fx.k[r];
    p->fx_pedal = (uint8_t)a->fx.pedal;
    p->fx_mod = (uint8_t)a->fx.sel[FXS_MOD];
    p->fx_pump = (uint8_t)a->fx.sel[FXS_PUMP];
    p->fx_dtime = (uint8_t)a->fx.sel[FXS_DTIME];
    p->fx_rsize = (uint8_t)a->fx.sel[FXS_RSIZE];
    p->gate = (uint8_t)a->gate;
    p->chain_n = (uint8_t)a->chain_n;
    memcpy(p->chain, a->chain, sizeof p->chain);
}

/* put a save into the core: 1 = done, 0 = not a save. The strip's own smoothed knobs are the caller's */
static int proj_apply(acid1_t *a, const proj_t *q, int n)
{
    uint32_t p, r;
    int v5 = n == (int)sizeof *q && q->version == PROJ_VERSION && q->size == sizeof *q;
    int v4 = v5 || (n == (int)PROJ_V4_SIZE && q->version == 4u && q->size == PROJ_V4_SIZE);
    int v3 = n == (int)PROJ_V3_SIZE && q->version == 3u && q->size == PROJ_V3_SIZE;
    int v2 = n == (int)PROJ_V2_SIZE && q->version == 2u && q->size == PROJ_V2_SIZE;
    if (q->magic != PROJ_MAGIC || !(v4 || v3 || v2))         /* (v4: a version 4 or 5 save) */
        return 0;
    for (r = 0; r < NE; r++)
        acid1_set_knob(a, (int)r, (r == KN_DECAY && q->cal < 2u) ? v303_decay_from_law(q->kv[r], q->cal) : q->kv[r]);
    acid1_set_tempo(a, q->bpm);
    a->p.square = q->square;
    a->mchan = q->mchan & 15u;
    a->character = (float)q->character * (1.f / 255.f);
    a->gen_scale = q->gen_scale < NGEN ? q->gen_scale : 0;
    a->gen_notes = (float)q->gen_notes * (1.f / 255.f);
    a->gen_slides = (float)q->gen_slides * (1.f / 255.f);
    a->gen_accents = (float)q->gen_accents * (1.f / 255.f);
    a->vary = (float)q->vary * (1.f / 255.f);
    a->p.osc_reset = q->osc_reset == 1u;
    a->face_off = q->face_off == 1u;
    memcpy(a->pat, q->pat, sizeof a->pat);
    for (p = 0; p < NPAT; p++)
        if (a->pat[p].len < 1u || a->pat[p].len > SEQ_STEPS)
            a->pat[p].len = SEQ_STEPS;
    acid1_select(a, q->cur < NPAT ? q->cur : 0);
    if (v3 || v4) {                             /* the effects as they were (a version 2 save: their defaults) */
        for (r = 0; r < NFX; r++) {             /* (an older save: the newer pages at their defaults) */
            float k = r < FX_V3_N ? q->fx_k[r] : r < FX_V4_N ? (v4 ? q->fx_k4[r - FX_V3_N] : -1.f)
                    : v5 ? q->fx_k5[r - FX_V4_N] : -1.f;
            if (k >= 0.f && k <= 1.f)           /* (and a NaN fails both) */
                a->fx.k[r] = k;
        }
        a->fx.pedal = q->fx_pedal < NPEDAL ? q->fx_pedal : PEDAL_OFF;
        a->fx.sel[FXS_MOD] = q->fx_mod < NMOD ? q->fx_mod : MOD_OFF;
        a->fx.sel[FXS_PUMP] = q->fx_pump < NPUMP ? q->fx_pump : PUMP_OFF;
        if (v4) a->fx.sel[FXS_DTIME] = q->fx_dtime < NDTIME ? q->fx_dtime : DLY_OFF;
        if (v5) a->fx.sel[FXS_RSIZE] = q->fx_rsize < NREV ? q->fx_rsize : REV_OFF;
        if (v5) a->gate = q->gate < NGATE ? q->gate : 0;
    }
    if (v4 && q->chain_n >= 2u && q->chain_n <= 16u) {   /* the chain, from its first pattern */
        for (r = 0; r < q->chain_n; r++)
            a->chain[r] = q->chain[r] < NPAT ? q->chain[r] : 0u;
        a->chain_n = q->chain_n;
        a->chain_i = 0;
    }
    return 1;
}

/* ------------------------------------------------------------- over USB --- */
/* SysEx F0 7D 41 31 04 part F7 asks for a part of the project; the answer is F0 7D 41 31 14 part parts data F7. Part 0
 * takes the snapshot. SysEx F0 7D 41 31 05 part parts data F7 sends one, answered F0 7D 41 31 15 part status F7
 * (PX_*). The data are 7-bit packed, least bit first; the parts together are the save's bytes and their CRC-32. */
#define PX_PART 240u                                /* bytes a part (275 on the wire; the FM-1 takes 640) */
#define PX_TOTAL ((uint32_t)sizeof(proj_t) + 4u)
#define PX_PARTS ((PX_TOTAL + PX_PART - 1u) / PX_PART)
enum { PX_NEXT, PX_DONE, PX_BAD, PX_PLAYING };      /* go on; loaded; refused; stop the pattern first */
typedef struct { union { proj_t p; uint8_t b[sizeof(proj_t) + 4u]; } u; uint32_t got; } px_t;
static uint32_t px_crc(const uint8_t *p, uint32_t n)   /* zlib's CRC-32 */
{
    uint32_t c = 0xFFFFFFFFu, k;
    while (n--)
        for (c ^= *p++, k = 0; k < 8u; k++)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    return ~c;
}
static uint32_t px_out(px_t *x, const acid1_t *a, uint32_t part, uint8_t *m)   /* the answer to cmd 4: its length, 0 none */
{
    uint32_t n = 0, i, end, acc = 0, nb = 0;
    if (part >= PX_PARTS)
        return 0;
    if (part == 0) {
        uint32_t c;
        proj_take(&x->u.p, a);
        c = px_crc(x->u.b, (uint32_t)sizeof(proj_t));
        for (i = 0; i < 4u; i++)
            x->u.b[sizeof(proj_t) + i] = (uint8_t)(c >> (8u * i));
        x->got = 0;
    }
    m[n++] = 0xF0; m[n++] = 0x7D; m[n++] = 0x41; m[n++] = 0x31; m[n++] = 0x14;
    m[n++] = (uint8_t)part;
    m[n++] = (uint8_t)PX_PARTS;
    end = (part + 1u) * PX_PART < PX_TOTAL ? (part + 1u) * PX_PART : PX_TOTAL;
    for (i = part * PX_PART; i < end; i++)
        for (acc |= (uint32_t)x->u.b[i] << nb, nb += 8u; nb >= 7u; nb -= 7u, acc >>= 7)
            m[n++] = (uint8_t)(acc & 0x7Fu);
    if (nb)
        m[n++] = (uint8_t)(acc & 0x7Fu);
    m[n++] = 0xF7;
    return n;
}
static int px_float_ok(const float *k, uint32_t n)
{
    while (n--) {
        if (!(*k >= 0.f && *k <= 1.f))              /* (a NaN fails too) */
            return 0;
        k++;
    }
    return 1;
}
/* cmd 5's body (part, parts, data) into x; after the last part the whole save is checked and copied to q */
static int px_in(px_t *x, const uint8_t *f, uint32_t n, proj_t *q)
{
    uint32_t part, at, len, i, acc = 0, nb = 0, k = 0, c = 0;
    if (n < 2u || f[1] != PX_PARTS || f[0] >= PX_PARTS)
        return PX_BAD;
    part = f[0];
    if (part == 0)
        x->got = 0;
    if (part != x->got)                             /* (in order) */
        return PX_BAD;
    at = part * PX_PART;
    len = at + PX_PART < PX_TOTAL ? PX_PART : PX_TOTAL - at;
    if (n - 2u != (len * 8u + 6u) / 7u)
        return PX_BAD;
    for (i = 2; i < n; i++) {
        acc |= (uint32_t)(f[i] & 0x7Fu) << nb;
        nb += 7u;
        if (nb >= 8u && k < len) {
            x->u.b[at + k++] = (uint8_t)acc;
            acc >>= 8;
            nb -= 8u;
        }
    }
    x->got = part + 1u;
    if (x->got < PX_PARTS)
        return PX_NEXT;
    x->got = 0;
    for (i = 0; i < 4u; i++)
        c |= (uint32_t)x->u.b[sizeof *q + i] << (8u * i);
    if (c != px_crc(x->u.b, (uint32_t)sizeof *q))
        return PX_BAD;
    *q = x->u.p;
    if (q->magic != PROJ_MAGIC || q->version != PROJ_VERSION || q->size != sizeof *q || !px_float_ok(q->kv, NE) ||
        !(q->bpm >= 20.f && q->bpm <= 400.f) || !px_float_ok(q->fx_k, FX_V3_N) ||
        !px_float_ok(q->fx_k4, FX_V4_N - FX_V3_N) || !px_float_ok(q->fx_k5, NFX - FX_V4_N))
        return PX_BAD;
    for (i = 0; i < NPAT; i++)
        for (k = 0; k < SEQ_STEPS; k++) {
            step_t *s = &q->pat[i].step[k];
            s->flags &= ST_NOTE | ST_ACC | ST_SLIDE;
            s->pitch = s->pitch < 12u ? 12u : s->pitch > 96u ? 96u : s->pitch;
        }
    return PX_DONE;
}
#endif
