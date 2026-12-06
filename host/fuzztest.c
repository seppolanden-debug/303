/* SPDX-License-Identifier: GPL-3.0-only
 * The instrument under random use: keys, buttons, knobs, MIDI and its clock, blocks of any size, the screen and
 * the lights, in any order, held keys let go late or never. After every event the state is checked against what
 * it may ever be (indices in range, the playing pattern's pointer its own, the mute never stuck, the output
 * finite and bounded). Run it under the sanitizers too (make fuzz-san). build/fuzztest [events] [seed] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "acid1.h"
#include "screen.h"

static acid1_t A;
static fx_t F;
static screen_t S;
static uint16_t px[SCR_W * 40];
static uint32_t rng;
static unsigned rnd(unsigned n) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return n ? rng % n : 0; }
static void strip_cb(void *st, fxp_t *p, float *buf, int n) { fx_process((fx_t *)st, p, buf, n); }

static long fails;
static const char *last_ev = "";
static void bad(const char *what, long ev)
{
    if (fails < 20) printf("FAIL event %ld (%s): %s\n", ev, last_ev, what);
    fails++;
}

static void check_state(long ev, int mute_held)
{
    const acid1_t *a = &A;
    if (a->cur < 0 || a->cur >= NPAT) bad("cur out of range", ev);
    else if (a->step != a->pat[a->cur].step) bad("step pointer not the playing pattern's", ev);
    if (a->next < -1 || a->next >= NPAT) bad("next out of range", ev);
    if (a->chain_n < 0 || a->chain_n > 16) bad("chain_n out of range", ev);
    for (int i = 0; i < a->chain_n && i < 16; i++) if (a->chain[i] >= NPAT) bad("chain entry out of range", ev);
    if (a->chain_n >= 2 && (a->chain_i < 0 || a->chain_i >= a->chain_n)) bad("chain_i out of range", ev);
    if (a->chain_edit && !a->pat_down) bad("chain being made with SEQ up", ev);
    if (a->page < 0 || a->page > PAGE_HALL) bad("page out of range", ev);
    if (!a->strip && acid1_fx_page(a->page) >= 0) bad("an effect page without a strip", ev);
    if (a->playin < 0 || a->playin > 2) bad("playin out of range", ev);
    if (a->playin != 2 && a->fp_down) bad("free-play keys held outside free play", ev);
    if (a->mn < 0 || a->mn > (int)sizeof a->mnote) bad("MIDI notes held out of range", ev);
    if (a->held_step < -1 || a->held_step >= SEQ_STEPS) bad("held_step out of range", ev);
    if (a->write_pos < 0 || a->write_pos >= SEQ_STEPS) bad("write_pos out of range", ev);
    if (a->last_written < -1 || a->last_written >= SEQ_STEPS) bad("last_written out of range", ev);
    if (a->undo_n < 0 || a->undo_n > 16) bad("undo_n out of range", ev);
    for (int p = 0; p < NPAT; p++) {
        if (a->pat[p].len < 1 || a->pat[p].len > SEQ_STEPS) bad("a pattern's length out of range", ev);
        for (int s = 0; s < SEQ_STEPS; s++) {
            if (a->pat[p].step[s].flags & ~(ST_NOTE | ST_ACC | ST_SLIDE)) bad("a step's flags out of range", ev);
            if (a->pat[p].step[s].pitch > 127) bad("a step's pitch out of range", ev);
        }
    }
    for (int r = 0; r < NE; r++) if (!(a->kv[r] >= 0.f && a->kv[r] <= 1.f)) bad("a knob out of 0..1", ev);
    for (int r = 0; r < NFX; r++) if (!(a->fx.k[r] >= 0.f && a->fx.k[r] <= 1.f)) bad("an effect knob out of 0..1", ev);
    if (a->fx.pedal < 0 || a->fx.pedal >= NPEDAL) bad("pedal out of range", ev);
    for (int i = 1; i < NFXS; i++) if (a->fx.sel[i] < 0 || a->fx.sel[i] >= fx_nsel(i)) bad("a Select out of range", ev);
    if (a->fx.bypass != 0 && a->fx.bypass != 1) bad("bypass not 0 or 1", ev);
    if (a->fx.bypass && !a->strip) bad("bypassed without a strip", ev);
    if (a->strip && !(F.byp >= 0.f && F.byp <= 1.f)) bad("the strip's bypass fade out of 0..1", ev);
    if (a->fx_undo_ok) {                         /* the reset's undo: what it would put back is a setting the strip takes */
        for (int r = 0; r < NFX; r++) if (!(a->fx_undo.k[r] >= 0.f && a->fx_undo.k[r] <= 1.f)) bad("an undo knob out of 0..1", ev);
        if (a->fx_undo.pedal < 0 || a->fx_undo.pedal >= NPEDAL) bad("the undo's pedal out of range", ev);
        for (int i = 1; i < NFXS; i++) if (a->fx_undo.sel[i] < 0 || a->fx_undo.sel[i] >= fx_nsel(i)) bad("an undo Select out of range", ev);
    }
    if (!a->ext && !(a->bpm >= 40.f && a->bpm <= 300.f)) bad("tempo out of range on the internal clock", ev);
    if (!(a->bpm > 0.f && isfinite(a->bpm) && a->step_len > 0.f && isfinite(a->step_len))) bad("tempo not finite", ev);
    if (!(a->mute_g >= 0.f && a->mute_g <= 1.f)) bad("mute gain out of 0..1", ev);
    if (a->muted && !a->mute_btn && !a->mute_cc && !a->unmute_pending) bad("muted with nothing holding it", ev);
    if (a->mute_btn && !mute_held) bad("mute_btn with EDIT up", ev);
    if (a->gate < 0 || a->gate >= NGATE) bad("gate out of range", ev);
    if (!(a->gate_pos >= 0.f && a->gate_pos < 16.f)) bad("the gate's position outside the bar", ev);
    { float gp = acid1_gate_pos(a); if (!(gp >= 0.f && gp < 16.f)) bad("the gate's position now outside the bar", ev); }
    if (a->fx_last != 1 && a->fx_last != 2 && a->fx_last != 3 && a->fx_last != PAGE_DELAY && a->fx_last != PAGE_HALL)
        bad("the last effect page not one", ev);
    if (a->fx.throw_on != (a->throw_btn || a->throw_cc)) bad("the throw not its sources' sum", ev);
    if (a->fx.rthrow_on != (a->rthrow_btn || a->rthrow_cc)) bad("the hall's throw not its sources' sum", ev);
    if (a->throw_btn && a->rthrow_btn) bad("both throws held by one button", ev);
    if (a->mchan < 0 || a->mchan > 15) bad("MIDI channel out of range", ev);
    if (a->gen_scale < 0 || a->gen_scale >= NGEN) bad("scale out of range", ev);
    if (a->entry_oct < -3 || a->entry_oct > 3) bad("entry octave out of range", ev);
}

int main(int argc, char **argv)
{
    long events = argc > 1 ? atol(argv[1]) : 300000;
    rng = argc > 2 ? (uint32_t)strtoul(argv[2], 0, 0) : 0x12345u;
    if (!rng) rng = 1;
    static const v303_quality_t Q = { 1, 1, 1, 1, 8, 1 };
    for (int pass = 0; pass < 2; pass++) {       /* with the strip, then without (a host that has none) */
        acid1_init(&A, 44100.f, &Q);
        if (pass == 0) { fx_init(&F, 44100.f); A.strip = strip_cb; A.strip_state = &F; }
        screen_init(&S);
        A.version = "0.1-dev fuzz"; A.cores = 2;
        uint32_t now = 1000;
        int key_dn[27] = { 0 }, btn_dn[NB] = { 0 };
        float buf[512], peak = 0.f;
        long nev = events / 2;
        for (long ev = 0; ev < nev; ev++) {
            now += rnd(8) == 0 ? rnd(2000) : rnd(60);
            unsigned w = rnd(100);
            if (w < 30) {                            /* a key: mostly pressed then let go, sometimes not */
                int k = (int)rnd(27);
                if (key_dn[k] && rnd(4)) { acid1_key(&A, k, 0, now); key_dn[k] = 0; last_ev = "key up"; }
                else if (!key_dn[k]) { acid1_key(&A, k, 1, now); key_dn[k] = 1; last_ev = "key down"; }
                else { acid1_key(&A, k, 1, now); last_ev = "key down again"; }
            } else if (w < 50) {                     /* a button */
                int b = (int)rnd(NB);
                if (b == B_PLAY && rnd(3)) { acid1_button(&A, b, 1, now); acid1_button(&A, b, 0, now + 30); last_ev = "PLAY tap"; }
                else if (btn_dn[b]) { acid1_button(&A, b, 0, now); btn_dn[b] = 0; last_ev = "button up"; }
                else { acid1_button(&A, b, 1, now); btn_dn[b] = 1; last_ev = "button down"; }
            } else if (w < 62) {                     /* a knob */
                int c = (int)rnd(11) - 5;
                acid1_encoder(&A, (int)rnd(NE), c ? c : 1, now); last_ev = "encoder";
            } else if (w < 72) {                     /* MIDI: notes, CCs from the map, program changes, bend, others */
                unsigned m = rnd(6);
                uint8_t ch = rnd(4) ? (uint8_t)A.mchan : (uint8_t)rnd(16);
                if (m == 0) { acid1_midi_msg(&A, 0x90 | ch, (uint8_t)rnd(128), (uint8_t)rnd(128), now); last_ev = "note on"; }
                else if (m == 1) { acid1_midi_msg(&A, 0x80 | ch, (uint8_t)rnd(128), 0, now); last_ev = "note off"; }
                else if (m == 2) { acid1_midi_msg(&A, 0xB0 | ch, (uint8_t)acid1_cc_map[rnd((unsigned)acid1_cc_n)].cc, (uint8_t)rnd(128), now); last_ev = "CC"; }
                else if (m == 3) { acid1_midi_msg(&A, 0xC0 | ch, (uint8_t)rnd(128), 0, now); last_ev = "program change"; }
                else if (m == 4) { acid1_midi_msg(&A, 0xE0 | ch, (uint8_t)rnd(128), (uint8_t)rnd(128), now); last_ev = "bend"; }
                else { acid1_midi_msg(&A, 0xB0 | ch, (uint8_t)rnd(128), (uint8_t)rnd(128), now); last_ev = "any CC"; }
            } else if (w < 78) {                     /* the clock: runs of ticks, starts, stops, continues */
                static const uint8_t RT[] = { 0xF8, 0xF8, 0xF8, 0xF8, 0xF8, 0xF8, 0xFA, 0xFB, 0xFC };
                int nt = 1 + (int)rnd(24);
                for (int t = 0; t < nt; t++) { acid1_midi_in(&A, RT[rnd(sizeof RT)], now); acid1_render(&A, buf, 1 + (int)rnd(80)); now += rnd(3); }
                last_ev = "clock";
            } else if (w < 80) {
                acid1_select(&A, (int)rnd(NPAT)); last_ev = "select";
            } else if (w < 81) {
                acid1_set_tempo(&A, 20.f + (float)rnd(320)); last_ev = "set tempo";
            } else {                                 /* render: blocks of any size */
                int n = 1 + (int)rnd(512);
                acid1_render(&A, buf, n);
                for (int i = 0; i < n; i++) {
                    if (!isfinite(buf[i])) { bad("output not finite", ev); break; }
                    float v = fabsf(buf[i]); if (v > peak) peak = v;
                }
                acid1_poll(&A, now);
                uint8_t mo[64]; acid1_midi_out(&A, mo, (int)sizeof mo);
                last_ev = "render";
            }
            check_state(ev, btn_dn[BTN_MUTE]);
            if (rnd(50) == 0) {                      /* the lights and the screen, now and then */
                uint8_t kl[27], bl[NB];
                acid1_leds(&A, now, kl, bl);
                unsigned z = screen_changed(&S, &A, now);
                if (z) for (int y = 0; y < SCR_H; y += 40) screen_render(&A, now, y, 40, px);
            }
            if (rnd(20000) == 0) {                   /* now and then everything let go */
                for (int k = 0; k < 27; k++) if (key_dn[k]) { acid1_key(&A, k, 0, now); key_dn[k] = 0; }
                for (int b = 0; b < NB; b++) if (btn_dn[b]) { acid1_button(&A, b, 0, now); btn_dn[b] = 0; }
                check_state(ev, 0);
            }
        }
        /* at the end: everything let go, stopped, a while rendered: nothing held, nothing muted, nothing sounding
         * forever */
        for (int k = 0; k < 27; k++) if (key_dn[k]) acid1_key(&A, k, 0, now);
        for (int b = 0; b < NB; b++) if (btn_dn[b]) acid1_button(&A, b, 0, now);
        acid1_midi_msg(&A, 0xB0 | A.mchan, 123, 0, now);          /* all notes off */
        acid1_midi_msg(&A, 0xB0 | A.mchan, 27, 0, now);           /* the mute's CC off */
        acid1_midi_msg(&A, 0xB0 | A.mchan, 26, 0, now);           /* the throws' CCs off */
        acid1_midi_msg(&A, 0xB0 | A.mchan, 29, 0, now);
        if (A.running) { acid1_button(&A, B_PLAY, 1, now); acid1_button(&A, B_PLAY, 0, now + 30); }
        now += 100;
        for (int i = 0; i < 2000; i++) acid1_render(&A, buf, 64);
        check_state(nev, 0);
        if (A.muted) bad("muted after everything was let go and stopped", nev);
        if (A.fp_down) bad("free-play keys still held after all were let go", nev);
        if (A.fx.throw_on || A.fx.rthrow_on) bad("a throw still on after everything was let go", nev);
        printf("%s: %ld events, output peak %.2f\n", pass == 0 ? "with the strip" : "without", nev, peak);
        if (peak > 60.f) bad("output peak implausibly high", nev);
    }
    printf(fails ? "%ld failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
