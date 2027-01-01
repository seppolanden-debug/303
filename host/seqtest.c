/* SPDX-License-Identifier: GPL-3.0-only */
/* Checks ACID-1's patterns and MIDI clock through the same calls the firmware makes:  seqtest
 * Exit status 0 when every check passes. */
#include "acid1.h"
#include "greet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define SR 48000
#define BLK 40                                    /* 1000 samples a tick is 25 blocks: ticks land exactly */
static int fails;
static void check(int ok, const char *what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }
static const v303_quality_t Q = { 1, 1, 1, 1, 8, 1 };

static void strip_cb(void *st, fxp_t *p, float *buf, int n) { fx_process((fx_t *)st, p, buf, n); }
static void noop_strip(void *st, fxp_t *p, float *buf, int n) { (void)st; (void)p; (void)buf; (void)n; }
static void tap(acid1_t *a, int key, uint32_t *ms) { acid1_key(a, key, 1, *ms); acid1_key(a, key, 0, *ms + 40); *ms += 100; }
static void press(acid1_t *a, int b, uint32_t *ms) { acid1_button(a, b, 1, *ms); acid1_button(a, b, 0, *ms + 30); *ms += 100; }
static void fill(acid1_t *a, int p, int pitch)            /* pattern p: a note on every step */
{
    for (int s = 0; s < SEQ_STEPS; s++) { a->pat[p].step[s].flags = ST_NOTE; a->pat[p].step[s].pitch = (uint8_t)(pitch + s % 3); }
}
/* renders until the sequencer has played `steps` more steps; returns the samples rendered */
static long run_steps(acid1_t *a, int steps, int blk, int *pos_log, int *pat_log)
{
    float buf[256]; long n = 0; int seen = 0, last = a->pos; int64_t last_at = a->last_step_at;
    while (seen < steps) {
        acid1_render(a, buf, blk); n += blk;
        if (a->last_step_at != last_at || a->pos != last) {
            if (pos_log) pos_log[seen] = a->pos;
            if (pat_log) pat_log[seen] = a->cur;
            seen++; last = a->pos; last_at = a->last_step_at;
        }
    }
    return n;
}

int main(void)
{
    static acid1_t A;
    uint32_t ms = 1000;
    int pos[64], pat[64];

    /* --- patterns: select while stopped, queue while playing --- */
    acid1_init(&A, SR, &Q); A.no_preview = 1;
    fill(&A, 0, 36); fill(&A, 1, 48); fill(&A, 2, 40);
    acid1_button(&A, BTN_PAT, 1, ms); tap(&A, acid1_white_key(2), &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
    check(A.cur == 2 && A.step == A.pat[2].step && A.next == -1, "stopped: SEQ + key 3 selects pattern 3 at once");
    acid1_button(&A, BTN_PAT, 1, ms); tap(&A, acid1_white_key(0), &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
    press(&A, B_PLAY, &ms);
    run_steps(&A, 5, 64, NULL, NULL);
    acid1_button(&A, BTN_PAT, 1, ms); tap(&A, acid1_white_key(1), &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
    check(A.cur == 0 && A.next == 1, "playing: SEQ + key 2 queues pattern 2, pattern 1 keeps playing");
    run_steps(&A, 14, 64, pos, pat);
    check(pat[10] == 0 && pos[10] == 15 && pat[11] == 1 && pos[11] == 0 && A.next == -1,
          "pattern 2 starts right after pattern 1's 16th step");
    press(&A, B_PLAY, &ms);

    /* --- length: hold a step, press SEQ --- */
    acid1_init(&A, SR, &Q); A.no_preview = 1; fill(&A, 0, 36);
    acid1_key(&A, acid1_white_key(11), 1, ms); acid1_button(&A, BTN_PAT, 1, ms + 50); acid1_button(&A, BTN_PAT, 0, ms + 100);
    acid1_key(&A, acid1_white_key(11), 0, ms + 150); ms += 400;
    check(A.pat[0].len == 12 && A.held_step == -1 && A.step[11].flags == ST_NOTE, "hold step 12 + SEQ: 12 steps long, step 12 unchanged");
    press(&A, B_PLAY, &ms);
    run_steps(&A, 30, 64, pos, NULL);
    int wraps = 1; for (int i = 0; i < 30; i++) wraps &= pos[i] == i % 12;
    check(wraps, "a 12-step pattern plays steps 1 to 12 and round again");
    press(&A, B_PLAY, &ms);

    /* --- length a step at a time: SEQ held, OCT- / OCT+ --- */
    acid1_button(&A, BTN_PAT, 1, ms);
    for (int i = 0; i < 3; i++) press(&A, B_OCTDN, &ms);
    press(&A, B_OCTUP, &ms);
    acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
    check(A.pat[0].len == 10 && A.entry_oct == 0, "SEQ + OCT- three times, OCT+ once: 12 steps becomes 10, nothing else moves");
    acid1_button(&A, BTN_PAT, 1, ms);
    for (int i = 0; i < 20; i++) press(&A, B_OCTUP, &ms);
    acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
    check(A.pat[0].len == 16, "and it stops at 16");

    /* --- copy: hold SEQ, hold key 1, press key 4 --- */
    acid1_init(&A, SR, &Q); A.no_preview = 1; fill(&A, 0, 40); A.pat[0].len = 7;
    acid1_button(&A, BTN_PAT, 1, ms);
    acid1_key(&A, acid1_white_key(0), 1, ms + 20); acid1_key(&A, acid1_white_key(3), 1, ms + 60); acid1_key(&A, acid1_white_key(3), 0, ms + 90);
    acid1_key(&A, acid1_white_key(0), 0, ms + 120); acid1_button(&A, BTN_PAT, 0, ms + 150); ms += 400;
    check(!memcmp(&A.pat[3], &A.pat[0], sizeof A.pat[0]) && A.cur == 0, "SEQ + hold 1 + press 4: pattern 4 is a copy of 1, 1 stays selected");

    /* --- a slide carries across a change of pattern --- */
    acid1_init(&A, SR, &Q); A.no_preview = 1; fill(&A, 0, 36); fill(&A, 1, 48);
    A.pat[0].step[15].flags = ST_NOTE | ST_SLIDE;
    press(&A, B_PLAY, &ms); acid1_select(&A, 1);
    run_steps(&A, 17, 64, NULL, NULL);                    /* pattern 1's 16 steps, then pattern 2's first */
    check(A.cur == 1 && A.pos == 0 && A.slid, "pattern 1's last step slides into pattern 2's first");
    press(&A, B_PLAY, &ms);

    /* --- MIDI clock out: 6 ticks a step, evenly spaced, START and STOP --- */
    acid1_init(&A, SR, &Q); A.no_preview = 1; fill(&A, 0, 36);
    A.bpm = 120.f; A.step_len = SR * 60.0 / 120.0 / 4.0;   /* 6000 samples a step, 1000 a tick */
    uint8_t mo[64]; int nt = 0, starts = 0, stops = 0, even = 1; long t = 0, last_tick = -1;
    press(&A, B_PLAY, &ms);
    for (long i = 0; i < SR * 2; i += 8) {               /* 8-sample blocks: ticks can be timed to 8 samples */
        float buf[8]; acid1_render(&A, buf, 8); t += 8;
        int n = acid1_midi_out(&A, mo, sizeof mo);
        for (int k = 0; k < n; k++) {
            if (mo[k] == 0xFA) starts++;
            if (mo[k] == 0xF8) { if (last_tick >= 0 && labs((t - last_tick) - 1000) > 8) even = 0; last_tick = t; nt++; }
        }
    }
    press(&A, B_PLAY, &ms);
    { int n = acid1_midi_out(&A, mo, sizeof mo); for (int k = 0; k < n; k++) if (mo[k] == 0xFC) stops++; }
    check(starts == 1 && stops == 1, "clock out: START when PLAY starts, STOP when it stops");
    check(nt >= 95 && nt <= 97 && even, "clock out: 24 ticks a beat (96 in 2 s at 120 BPM), 1000 samples apart");

    /* --- following a MIDI clock: the same audio as the internal clock at the same tempo --- */
    static acid1_t I, E;
    acid1_init(&I, SR, &Q); acid1_init(&E, SR, &Q);
    acid1_t *both[2] = { &I, &E };
    for (int k = 0; k < 2; k++) {
        acid1_t *x = both[k];
        x->no_preview = 1;
        for (int s = 0; s < 16; s++) { x->step[s].flags = (uint8_t)(ST_NOTE | (s % 4 == 0 ? ST_ACC : 0) | (s == 6 ? ST_SLIDE : 0)); x->step[s].pitch = (uint8_t)(33 + (s * 5) % 12); }
    }
    { float b0[BLK]; acid1_render(&I, b0, BLK); acid1_render(&E, b0, BLK); }
    I.bpm = 120.f; I.step_len = 6000.0;
    E.bpm = 120.f; E.step_len = 6000.0;
    acid1_button(&I, B_PLAY, 1, 0); acid1_button(&I, B_PLAY, 0, 0);
    acid1_midi_in(&E, 0xFA, 0);
    const long N = SR * 6;
    float *oi = malloc(sizeof(float) * N), *oe = malloc(sizeof(float) * N);
    for (long i = 0; i < N; i += BLK) {
        if ((i % 1000) == 0) acid1_midi_in(&E, 0xF8, (uint32_t)(i / 48));
        acid1_render(&I, oi + i, BLK); acid1_render(&E, oe + i, BLK);
        acid1_poll(&E, (uint32_t)(i / 48));
    }
    double md = 0; for (long i = 0; i < N; i++) { double d = fabs((double)oi[i] - (double)oe[i]); if (d > md) md = d; }
    char msg[160];
    snprintf(msg, sizeof msg, "clock in at 120 BPM plays exactly like the internal clock at 120 (max difference %.3g over %ld samples)", md, N);
    check(md == 0.0 && E.ext, msg);
    snprintf(msg, sizeof msg, "the tempo read from the clock: %.2f BPM", E.bpm);
    check(fabs(E.bpm - 120.f) < 0.01f, msg);
    int64_t pos_before = E.pos;
    float b1[BLK];
    for (long i = 0; i < SR; i += BLK) { acid1_render(&E, b1, BLK); acid1_poll(&E, (uint32_t)((N + i) / 48)); }
    check(!E.ext && E.running && E.pos != pos_before, "the clock stops coming: it carries on at the clock's last tempo");
    acid1_midi_in(&E, 0xFC, 99999);
    check(!E.running, "STOP stops it");
    free(oi); free(oe);

    /* --- MIDI in: the channel, notes (velocity accent, overlap slide), CCs, Program Change, pitch bend --- */
    {
        float buf[64];
        acid1_init(&A, SR, &Q); A.no_preview = 1;
        acid1_button(&A, BTN_MIDI, 1, ms); tap(&A, acid1_white_key(2), &ms); acid1_button(&A, BTN_MIDI, 0, ms); ms += 100;
        check(A.mchan == 2 && A.held_step == -1 && !(A.step[2].flags & ST_NOTE), "GLO + key 3: MIDI channel 3, no step touched");
        acid1_midi_msg(&A, 0x90, 45, 90, ms);               /* channel 1: not ours */
        check(!A.voice.gate && A.mn == 0 && A.mlast_n == 1, "a note on another channel: ignored (but shown)");
        acid1_midi_msg(&A, 0x92, 45, 90, ms);
        check(A.voice.gate && A.voice.target == 45.f && !A.voice.gliding && A.voice.cur_acc == 0.f, "note 45, velocity 90: plays, no accent");
        acid1_midi_msg(&A, 0x92, 48, 120, ms);
        check(A.voice.target == 48.f && A.voice.gliding && A.voice.cur_acc == 1.f, "48 over it, velocity 120: slides in, accented");
        acid1_midi_msg(&A, 0x82, 48, 0, ms);
        check(A.voice.gate && A.voice.target == 45.f && A.voice.gliding, "48 let go: slides back to the 45 still held");
        acid1_midi_msg(&A, 0x92, 45, 0, ms);
        check(!A.voice.gate && A.mn == 0, "45 let go (note on, velocity 0): the gate closes");
        acid1_midi_msg(&A, 0x92, 50, 100, ms);
        check(A.voice.gate && !A.voice.gliding && A.voice.cur_acc == 0.f, "a fresh note at velocity 100: new envelope, no accent (over 100 accents)");
        acid1_midi_msg(&A, 0x82, 50, 0, ms);
        acid1_midi_msg(&A, 0xB2, 74, 127, ms); acid1_midi_msg(&A, 0xB2, 104, 64, ms); acid1_midi_msg(&A, 0xB2, 17, 0, ms);
        acid1_midi_msg(&A, 0xB2, 23, 127, ms); acid1_midi_msg(&A, 0xB2, 70, 100, ms);
        check(A.kv[KN_CUTOFF] == 1.f && A.kv[KN_TUNING] == 0.5f && A.fx.k[FX_DRIVE] == 0.f && A.fx.pedal == PEDAL_RAT && A.p.square,
              "CC 74 cutoff, 104 tuning (64: the middle), 17 drive, 23 pedal, 70 square");
        acid1_midi_msg(&A, 0xE2, 0x7F, 0x7F, ms);
        acid1_render(&A, buf, 64);
        check(fabsf(A.bend - 2.f) < 0.01f && fabsf(A.p.tune - 2.f) < 0.01f, "pitch bend fully up: +2 semitones");
        acid1_midi_msg(&A, 0xE2, 0, 0x40, ms);
        check(A.bend == 0.f, "pitch bend centred: 0");

        /* Program Change: stopped, at once; playing, after the pattern; just after a loop starts, at once */
        fill(&A, 0, 36); fill(&A, 1, 48); fill(&A, 2, 60);
        acid1_midi_msg(&A, 0xC2, 1, 0, ms);
        check(A.cur == 1 && A.next == -1, "stopped: Program Change 2 selects pattern 2");
        acid1_midi_msg(&A, 0xC2, 0, 0, ms);
        press(&A, B_PLAY, &ms);
        run_steps(&A, 5, 64, NULL, NULL);
        acid1_midi_msg(&A, 0xC2, 1, 0, ms);
        check(A.cur == 0 && A.next == 1, "playing, mid-pattern: Program Change 2 queues pattern 2");
        run_steps(&A, 12, 64, pos, pat);                /* steps 6-16, then pattern 2's first */
        check(pat[10] == 0 && pos[10] == 15 && pat[11] == 1 && pos[11] == 0, "  it starts after pattern 1's last step");
        run_steps(&A, 16, 64, NULL, NULL);              /* pattern 2 round once: its step 1 again */
        acid1_render(&A, buf, 64);                      /* a little way into it */
        acid1_midi_msg(&A, 0xC2, 2, 0, ms);
        check(A.cur == 2 && A.next == -1 && A.pos == 0 && A.voice.target == 60.f && A.voice.gate,
              "Program Change 3 just after the loop's first step: pattern 3 at once, its step 1 sounding");
        run_steps(&A, 16, 64, NULL, NULL);
        for (int i = 0; i < 40; i++) acid1_render(&A, buf, 64);   /* half way through step 1 */
        acid1_midi_msg(&A, 0xC2, 0, 0, ms);
        check(A.cur == 2 && A.next == 0, "the same, late in step 1: queued (a pattern later)");

        /* notes held from MIDI keep the sequencer off the voice */
        acid1_midi_msg(&A, 0x92, 30, 100, ms);
        run_steps(&A, 3, 64, NULL, NULL);
        check(A.voice.target == 30.f && A.voice.gate, "a MIDI note held while the pattern plays: the note keeps the voice");
        acid1_midi_msg(&A, 0x82, 30, 0, ms);
        run_steps(&A, 1, 64, NULL, NULL);
        check(A.voice.target != 30.f, "let go: the pattern has it again at the next step");
        acid1_midi_msg(&A, 0x92, 31, 100, ms);
        acid1_midi_in(&A, 0xFC, ms);
        check(A.mn == 0 && !A.voice.gate, "STOP clears notes left hanging");
    }

    /* --- the settings page: GLO tapped opens it, held with a key sets the channel; K1 Character, Accent channel --- */
    {
        float buf[64];
        acid1_init(&A, SR, &Q); A.no_preview = 1;
        float cut0 = A.kv[KN_CUTOFF];
        press(&A, BTN_MIDI, &ms);
        check(A.page == PAGE_SETTINGS, "GLO tapped: the settings page (no strip needed)");
        acid1_button(&A, BTN_MIDI, 1, ms); tap(&A, acid1_white_key(4), &ms); acid1_button(&A, BTN_MIDI, 0, ms); ms += 100;
        check(A.page == PAGE_SETTINGS && A.mchan == 4, "GLO held + key 5: channel 5, the page stays");
        acid1_encoder(&A, EN_ALGO, -1, ms); ms += 50;
        check(A.mchan == 3, "Accent on the settings page: the channel down one");
        check(A.character == 0.f, "Character starts at 0");
        for (int i = 0; i < 400 && A.character < 0.5f; i++) { acid1_encoder(&A, EN_K1, 1, ms); ms += 200; }
        acid1_render(&A, buf, 64);
        float c = 4.f * A.character * A.character;
        check(A.character >= 0.5f && fabsf(A.voice.asym[0] - 0.015f * c) < 1e-6f && fabsf(A.voice.thump - 0.5f * c * (float)Q.os / 4.f) < 1e-6f,
              "knob 1 to half way: the listening test's B");
        check(A.kv[KN_CUTOFF] == cut0, "the 303's cutoff untouched by knob 1 on this page");
        check(!A.face_off, "the acid face is on at first");
        press(&A, BTN_SLIDE, &ms);
        check(A.face_off, "Slide tapped on the settings page: the face off");
        acid1_button(&A, BTN_SLIDE, 1, ms); tap(&A, acid1_white_key(2), &ms); acid1_button(&A, BTN_SLIDE, 0, ms); ms += 50;
        check(A.face_off, "Slide held with a step there marks the step, the face stays off");
        press(&A, BTN_SLIDE, &ms);
        check(!A.face_off, "and a tap again: on");
        press(&A, BTN_MIDI, &ms);
        check(A.page == 0, "GLO tapped again: back to the 303");
        press(&A, BTN_SLIDE, &ms);
        check(!A.face_off, "Slide on the 303's page leaves the face alone");
    }

    /* --- pattern tools: transpose, new line, undo, vary --- */
    {
        acid1_init(&A, SR, &Q); A.no_preview = 1;
        fill(&A, 0, 33);
        pattern_t base = A.pat[0];
        int bk_up5 = -1, bk_mid = -1;
        for (int k = 0; k < 27; k++) { int bi = acid1_black_index(k); if (bi >= 0 && acid1_transpose_of[bi] == 5) bk_up5 = k; if (bi == 5) bk_mid = k; }
        tap(&A, bk_up5, &ms);
        check(A.transpose == 5 && !memcmp(&A.pat[0], &base, sizeof base), "a black key: transpose +5, the pattern itself untouched");
        press(&A, B_PLAY, &ms);
        run_steps(&A, 1, 64, NULL, NULL);
        check(A.voice.target == (float)(base.step[0].pitch + 5), "the next step plays 5 semitones up");
        tap(&A, bk_mid, &ms);
        check(A.transpose == 0, "the middle black key: back to none");
        press(&A, B_PLAY, &ms);

        int bk0 = -1, bk1 = -1, bk2 = -1;
        for (int k = 0; k < 27; k++) { int bi = acid1_black_index(k); if (bi == 0) bk0 = k; if (bi == 1) bk1 = k; if (bi == 2) bk2 = k; }
        A.pat[0].len = 12; base = A.pat[0];
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk0, &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        int changed = memcmp(&A.pat[0], &base, sizeof base) != 0, in_scale = 1, root = base.step[0].pitch;
        for (int i = 0; i < 12; i++) if (A.step[i].flags & ST_NOTE) {
            int d = ((A.step[i].pitch - root) % 12 + 12) % 12;
            if (!(d == 0 || d == 2 || d == 3 || d == 5 || d == 7 || d == 8 || d == 10)) in_scale = 0;
        }
        check(changed && A.pat[0].len == 12 && A.step[0].pitch == root && (A.step[0].flags & ST_NOTE) && in_scale && A.cur == 0,
              "SEQ + 1st black key: a new line, 12 steps kept, step 1 the root, every note in A minor");
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk1, &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        check(!memcmp(&A.pat[0], &base, sizeof base) && A.tool == TOOL_UNDO, "SEQ + 2nd black key: undone, the pattern exactly as it was");
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk1, &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        check(A.tool == TOOL_NOUNDO, "  again: nothing left to undo");
        int diff = 0;
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk2, &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        for (int i = 0; i < 12; i++) diff += memcmp(&A.step[i], &base.step[i], sizeof(step_t)) != 0;
        printf("      (%d of 12 steps varied)\n", diff);
        check(diff >= 1 && diff <= 9, "SEQ + 3rd black key: a variation kept");
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk1, &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        check(!memcmp(&A.pat[0], &base, sizeof base), "  undone");

        /* edits: taps within 2 s are one undo step */
        tap(&A, acid1_white_key(3), &ms); tap(&A, acid1_white_key(4), &ms);
        check(memcmp(&A.pat[0], &base, sizeof base) != 0, "two taps change the pattern");
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk1, &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        check(!memcmp(&A.pat[0], &base, sizeof base), "  one undo takes both back");

        /* copy onto pattern 2, undone */
        pattern_t p2 = A.pat[1];
        acid1_button(&A, BTN_PAT, 1, ms); acid1_key(&A, acid1_white_key(0), 1, ms); tap(&A, acid1_white_key(1), &ms);
        acid1_key(&A, acid1_white_key(0), 0, ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        int copied = !memcmp(&A.pat[1], &A.pat[0], sizeof p2);
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk1, &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        check(copied && !memcmp(&A.pat[1], &p2, sizeof p2), "a copy onto pattern 2, undone: pattern 2 back");

        /* vary each loop: what plays changes, the pattern does not */
        A.vary = 1.f;
        press(&A, B_PLAY, &ms);
        int heard_diff = 0;
        for (int loop = 0; loop < 6; loop++) {
            run_steps(&A, 12, 64, NULL, NULL);
            for (int i = 0; i < 12; i++) heard_diff += memcmp(&A.var[i], &A.step[i], sizeof(step_t)) != 0;
        }
        printf("      (%d steps varied over 6 loops)\n", heard_diff);
        check(A.var_on && heard_diff > 0 && !memcmp(&A.pat[0], &base, sizeof base),
              "vary fully up: each loop plays a variation, the pattern itself unchanged");
        press(&A, B_PLAY, &ms);
    }

    /* --- FX: the effect pages (a tap: the last one used, then the next; held, white key 1-5: that page); HOME: back --- */
    {
        static fx_t F;
        acid1_init(&A, SR, &Q); A.no_preview = 1;
        press(&A, BTN_FX, &ms);
        check(A.page == 0, "FX with no strip running: no page");
        fx_init(&F, SR); A.strip = strip_cb; A.strip_state = &F;
        press(&A, BTN_FX, &ms);
        check(A.page == 1, "FX tapped: the drive page first (the chain's start)");
        static const int ORDER[5] = { 2, PAGE_DELAY, PAGE_HALL, 3, 1 };
        static const char *const NAME[5] = { "the digital page", "the delay page", "the hall page", "the master page",
                                             "round to the drive page" };
        for (int i = 0; i < 5; i++) {
            press(&A, BTN_FX, &ms);
            char m[64]; snprintf(m, sizeof m, "  FX again: %s", NAME[i]);
            check(A.page == ORDER[i], m);
        }
        press(&A, BTN_HOME, &ms);
        check(A.page == 0, "HOME: back to the 303");
        press(&A, BTN_MIDI, &ms); press(&A, BTN_HOME, &ms);
        check(A.page == 0, "HOME on the settings page: back to the 303");
        uint8_t bl[NB], kl[27];
        acid1_button(&A, BTN_FX, 1, ms);
        acid1_leds(&A, ms, kl, bl);
        int lit5 = 1;
        for (int k = 0; k < 16; k++) lit5 &= k < 5 ? kl[acid1_white_key(k)] != LED_OFF : kl[acid1_white_key(k)] == LED_OFF;
        check(lit5 && bl[BTN_FX] == LED_FULL, "FX held: white keys 1-5 lit, the others dark, FX lit");
        acid1_key(&A, acid1_white_key(3), 1, ms + 20); acid1_key(&A, acid1_white_key(3), 0, ms + 40);
        acid1_button(&A, BTN_FX, 0, ms + 60); ms += 100;
        check(A.page == PAGE_HALL, "FX held, white key 4: the hall page (and no tap on release)");
        press(&A, BTN_HOME, &ms); press(&A, BTN_FX, &ms);
        check(A.page == PAGE_HALL, "HOME, then FX: the page used last");
        acid1_button(&A, BTN_FX, 1, ms); acid1_key(&A, acid1_white_key(9), 1, ms + 20); acid1_key(&A, acid1_white_key(9), 0, ms + 40);
        acid1_button(&A, BTN_FX, 0, ms + 60); ms += 100;
        check(A.page == PAGE_HALL && A.step[9].flags == 0, "FX held, white key 10: nothing (no page, no step)");
        acid1_button(&A, BTN_FX, 1, ms); acid1_key(&A, acid1_white_key(2), 1, ms + 20); acid1_key(&A, acid1_white_key(2), 0, ms + 40);
        acid1_button(&A, BTN_FX, 0, ms + 60); ms += 100;
        check(A.page == PAGE_DELAY, "FX held, white key 3: the delay page");
        int sq = A.p.square;
        acid1_button(&A, BTN_WAVE, 1, ms);
        check(A.fx.throw_on == 1 && !A.fx.rthrow_on && A.p.square == sq, "LFO held on the delay page: the throw, the wave untouched");
        acid1_button(&A, BTN_WAVE, 0, ms + 300); ms += 400;
        check(A.fx.throw_on == 0, "  let go: the throw ends");
        acid1_encoder(&A, EN_SELECT, 1, ms); acid1_encoder(&A, EN_SELECT, 1, ms + 10); acid1_encoder(&A, EN_ALGO, 5, ms + 20); ms += 100;
        check(A.fx.sel[FXS_DTIME] == DLY_8T && A.fx.k[FX_DSEND] > 0.4f, "the delay page's Select: its time; Accent: the send");
        press(&A, BTN_FX, &ms);
        float send0 = A.fx.k[FX_RSEND], dec0 = A.fx.k[FX_RDECAY];
        acid1_encoder(&A, EN_SELECT, 1, ms); acid1_encoder(&A, EN_SELECT, 1, ms + 10);
        acid1_encoder(&A, EN_ALGO, 5, ms + 20); acid1_encoder(&A, EN_PRESET, -5, ms + 40); ms += 100;
        check(A.page == PAGE_HALL && A.fx.sel[FXS_RSIZE] == REV_HALL && A.fx.k[FX_RSEND] > send0 && A.fx.k[FX_RDECAY] < dec0,
              "the hall page's Select: its size; Accent: the send; Tuning: the decay");
        check(A.fx.sel[FXS_DTIME] == DLY_8T, "  the delay's time untouched");
        sq = A.p.square;
        acid1_button(&A, BTN_WAVE, 1, ms);
        check(A.fx.rthrow_on == 1 && !A.fx.throw_on && A.p.square == sq, "LFO held on the hall page: the hall's throw, not the delay's");
        acid1_button(&A, BTN_WAVE, 0, ms + 300); ms += 400;
        check(A.fx.rthrow_on == 0, "  let go: it ends");
        press(&A, BTN_BYPASS, &ms);
        check(A.page == PAGE_HALL && A.fx.bypass, "ARP: the effects bypassed, the page unchanged");
        press(&A, BTN_BYPASS, &ms);
        press(&A, BTN_HOME, &ms);
    }

    /* --- ARP: the bypass; FX held + black keys: this page back to its start, undo / redo, every effect back --- */
    {
        static fx_t F;
        uint8_t bl[NB], kl[27];
        int bk[NBK];
        for (int k = 0; k < 27; k++) { int bi = acid1_black_index(k); if (bi >= 0 && bi < NBK) bk[bi] = k; }
        acid1_init(&A, SR, &Q); A.no_preview = 1;
        press(&A, BTN_BYPASS, &ms);
        check(!A.fx.bypass, "ARP with no strip running: nothing");
        fx_init(&F, SR); A.strip = strip_cb; A.strip_state = &F;
        press(&A, BTN_BYPASS, &ms); acid1_leds(&A, ms, kl, bl);
        check(A.fx.bypass && bl[BTN_BYPASS] == LED_FULL && A.page == 0, "ARP: the effects out, ARP lit, the page unchanged");
        press(&A, BTN_BYPASS, &ms); acid1_leds(&A, ms, kl, bl);
        check(!A.fx.bypass && bl[BTN_BYPASS] != LED_FULL, "ARP again: back in, its light out");
        acid1_midi_msg(&A, (uint8_t)(0xB0 | A.mchan), 85, 127, ms);
        int on = A.fx.bypass;
        acid1_midi_msg(&A, (uint8_t)(0xB0 | A.mchan), 85, 0, ms);
        check(on && !A.fx.bypass, "CC 85: 127 bypasses, 0 brings the effects back");
        acid1_button(&A, BTN_FX, 1, ms); tap(&A, bk[FXK_UNDO], &ms); acid1_button(&A, BTN_FX, 0, ms); ms += 50;
        check(A.tool == TOOL_FXNOUNDO, "FX held, the second black key with no reset yet: nothing to undo");
        /* something on four pages */
        A.fx.pedal = PEDAL_RAT; A.fx.k[FX_DRIVE] = .9f;
        A.fx.sel[FXS_DTIME] = DLY_4; A.fx.k[FX_DSEND] = .8f; A.fx.k[FX_DFB] = .9f;
        A.fx.sel[FXS_RSIZE] = REV_HALL; A.fx.k[FX_RDECAY] = .9f; A.fx.k[FX_OUT] = .7f;
        float cut = A.kv[KN_CUTOFF]; pattern_t p0 = A.pat[0];
        acid1_button(&A, BTN_FX, 1, ms); acid1_leds(&A, ms, kl, bl);
        check(kl[bk[FXK_PAGE]] == LED_OFF && kl[bk[FXK_UNDO]] == LED_OFF && kl[bk[FXK_ALL]] != LED_OFF && kl[bk[BK_VARY]] == LED_OFF,
              "FX held on the 303's page: of the black keys only the sixth lit (no effect page here, nothing to undo)");
        tap(&A, bk[FXK_PAGE], &ms); acid1_button(&A, BTN_FX, 0, ms); ms += 50;
        check(A.page == 0 && A.fx.pedal == PEDAL_RAT && A.fx.sel[FXS_DTIME] == DLY_4 && !A.fx_undo_ok,
              "  the first black key there: nothing reset, no page opened");
        acid1_button(&A, BTN_FX, 1, ms); tap(&A, acid1_white_key(2), &ms); tap(&A, bk[FXK_PAGE], &ms); acid1_leds(&A, ms, kl, bl);
        acid1_button(&A, BTN_FX, 0, ms); ms += 50;
        check(A.page == PAGE_DELAY && A.fx.sel[FXS_DTIME] == DLY_OFF && A.fx.k[FX_DSEND] == fx_default_k(FX_DSEND)
              && A.fx.k[FX_DFB] == fx_default_k(FX_DFB), "FX held, white key 3, then the first black key: the delay page back to its start, its time off");
        check(A.fx.pedal == PEDAL_RAT && A.fx.k[FX_DRIVE] == .9f && A.fx.sel[FXS_RSIZE] == REV_HALL && A.fx.k[FX_OUT] == .7f,
              "  the other pages untouched");
        check(A.tool == TOOL_FXPAGE && A.fx_tool_page == PAGE_DELAY && kl[bk[FXK_UNDO]] != LED_OFF, "  the top line says so, and the undo key lights");
        acid1_button(&A, BTN_FX, 1, ms); tap(&A, bk[FXK_UNDO], &ms); acid1_button(&A, BTN_FX, 0, ms); ms += 50;
        check(A.fx.sel[FXS_DTIME] == DLY_4 && A.fx.k[FX_DSEND] == .8f && A.fx.k[FX_DFB] == .9f && A.tool == TOOL_FXUNDO && A.page == PAGE_DELAY,
              "FX held, the second black key: undone, the delay as it was");
        acid1_button(&A, BTN_FX, 1, ms); tap(&A, bk[FXK_UNDO], &ms); acid1_button(&A, BTN_FX, 0, ms); ms += 50;
        check(A.fx.sel[FXS_DTIME] == DLY_OFF && A.tool == TOOL_FXREDO, "  again: redone, back to its start");
        acid1_button(&A, BTN_FX, 1, ms); tap(&A, bk[FXK_UNDO], &ms); acid1_button(&A, BTN_FX, 0, ms); ms += 50;
        press(&A, BTN_BYPASS, &ms);
        acid1_button(&A, BTN_FX, 1, ms); tap(&A, bk[FXK_ALL], &ms); acid1_button(&A, BTN_FX, 0, ms); ms += 50;
        int all = A.fx.pedal == PEDAL_OFF;
        for (int i = 0; i < NFX; i++) all &= A.fx.k[i] == fx_default_k(i);
        for (int i = 0; i < NFXS; i++) all &= A.fx.sel[i] == 0;
        check(all && A.tool == TOOL_FXALL, "FX held, the sixth black key: every effect knob back to its start, every page off");
        check(A.fx.bypass && A.kv[KN_CUTOFF] == cut && !memcmp(&A.pat[0], &p0, sizeof p0) && A.page == PAGE_DELAY,
              "  the bypass, the 303's knobs, the patterns and the page untouched");
        acid1_button(&A, BTN_FX, 1, ms); tap(&A, bk[FXK_UNDO], &ms); acid1_button(&A, BTN_FX, 0, ms); ms += 50;
        check(A.fx.pedal == PEDAL_RAT && A.fx.k[FX_DRIVE] == .9f && A.fx.sel[FXS_DTIME] == DLY_4 && A.fx.sel[FXS_RSIZE] == REV_HALL
              && A.fx.k[FX_RDECAY] == .9f && A.fx.k[FX_OUT] == .7f, "  undo: all of it back");
        acid1_fxset_t was; memcpy(was.k, A.fx.k, sizeof was.k);
        acid1_button(&A, BTN_FX, 1, ms); tap(&A, bk[BK_VARY], &ms); tap(&A, bk[BK_ROTL], &ms); tap(&A, bk[BK_CHAIN], &ms);
        acid1_button(&A, BTN_FX, 0, ms); ms += 50;
        check(!memcmp(was.k, A.fx.k, sizeof was.k) && A.page == PAGE_DELAY && A.transpose == 0 && !A.chain_edit,
              "FX held, the other black keys: nothing (no transpose, no chain)");
        press(&A, BTN_BYPASS, &ms);
        check(!A.fx.bypass, "ARP: the effects back in");
    }

    /* --- REC: step -> play-in -> free play -> step; free play sounds the keys over the pattern, writes nothing --- */
    {
        acid1_init(&A, SR, &Q); A.no_preview = 1;
        fill(&A, 0, 36);
        pattern_t base = A.pat[0];
        press(&A, BTN_MODE, &ms);
        check(A.playin == 1, "REC: play-in");
        press(&A, BTN_MODE, &ms);
        check(A.playin == 2, "REC again: free play");
        press(&A, B_PLAY, &ms);
        run_steps(&A, 2, 64, NULL, NULL);
        int k1 = acid1_white_key(4), k2 = acid1_white_key(6);
        acid1_key(&A, k1, 1, ms);
        float buf[64]; acid1_render(&A, buf, 64);
        check(A.mn == 1 && A.voice.gate && A.voice.target == (float)(29 + k1), "free play: a key takes the voice (F1 + its place)");
        run_steps(&A, 3, 64, NULL, NULL);
        check(A.voice.target == (float)(29 + k1) && A.voice.gate, "  held over 3 steps: the pattern stays out of the way");
        acid1_key(&A, k2, 1, ms + 10);
        check(A.voice.target == (float)(29 + k2) && A.mn == 2, "  a second key while the first is held: it slides there");
        acid1_key(&A, k2, 0, ms + 20); acid1_key(&A, k1, 0, ms + 30); ms += 100;
        check(A.mn == 0 && A.fp_down == 0, "  both let go: the pattern has the voice again");
        acid1_button(&A, BTN_ACC, 1, ms); acid1_key(&A, k1, 1, ms + 10);
        check(A.mvel[0] > MIDI_ACC_VEL, "  ACCENT held: an accented note");
        acid1_key(&A, k1, 0, ms + 20); acid1_button(&A, BTN_ACC, 0, ms + 30); ms += 100;
        check(!memcmp(&A.pat[0], &base, sizeof base), "  nothing written into the pattern");
        acid1_key(&A, k1, 1, ms); press(&A, BTN_MODE, &ms);
        check(A.playin == 0 && A.mn == 0, "REC a third time: step mode, a key still held let go of");
        acid1_key(&A, k1, 0, ms); ms += 100;
        check(!memcmp(&A.pat[0], &base, sizeof base), "  and its release edits nothing");
        press(&A, B_PLAY, &ms);
    }

    /* --- SEQ + black keys 4-7: rotate left / right, clear, chain --- */
    {
        acid1_init(&A, SR, &Q); A.no_preview = 1;
        int bk[NBK];
        for (int k = 0; k < 27; k++) { int bi = acid1_black_index(k); if (bi >= 0 && bi < NBK) bk[bi] = k; }
        for (int s = 0; s < SEQ_STEPS; s++) { A.step[s].flags = ST_NOTE; A.step[s].pitch = (uint8_t)(30 + s); }
        A.pat[0].len = 8;
        pattern_t base = A.pat[0];
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk[BK_ROTL], &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        check(A.step[0].pitch == 31 && A.step[6].pitch == 37 && A.step[7].pitch == 30 && A.step[8].pitch == 38,
              "SEQ + 4th black key: rotated left within the 8 steps (step 1 to the end)");
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk[BK_ROTR], &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        check(!memcmp(&A.pat[0], &base, sizeof base), "SEQ + 5th: rotated right, back where it was");
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk[BK_CLEAR], &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        int rests = 1; for (int s2 = 0; s2 < SEQ_STEPS; s2++) rests &= A.step[s2].flags == 0 && A.step[s2].pitch == 36;
        check(rests && A.pat[0].len == 8, "SEQ + 6th: cleared to rests, every note back to C2, the length kept");
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk[BK_UNDO], &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        check(!memcmp(&A.pat[0], &base, sizeof base), "  undone");

        /* --- OCT- / OCT+ on their own in step mode: the whole pattern an octave --- */
        for (int s = 0; s < SEQ_STEPS; s++) { A.step[s].flags = s == 3 ? 0 : ST_NOTE | (s & 1 ? ST_ACC : 0); A.step[s].pitch = (uint8_t)(s == 3 ? 24 : 40 + s % 9); }
        pattern_t was = A.pat[0];
        press(&A, B_OCTUP, &ms); ms += 100;
        int up = A.tool == TOOL_OCTUP; for (int s = 0; s < SEQ_STEPS; s++) up &= A.step[s].pitch == was.step[s].pitch + 12 && A.step[s].flags == was.step[s].flags;
        check(up, "OCT+: every note an octave up, accents, slides and rests as they were");
        press(&A, B_OCTUP, &ms); ms += 100;
        pattern_t top = A.pat[0]; press(&A, B_OCTUP, &ms); ms += 100;
        check(A.tool == TOOL_OCTHI && !memcmp(&top, &A.pat[0], sizeof top), "no room above: the pattern stays whole, the screen says so");
        for (int i = 0; i < 2; i++) { acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk[BK_UNDO], &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100; }
        check(!memcmp(&was, &A.pat[0], sizeof was), "undo twice: the line as it was, the refused press took no undo");
        press(&A, B_OCTDN, &ms); ms += 100;
        int dn = A.tool == TOOL_OCTDN; for (int s = 0; s < SEQ_STEPS; s++) if (A.step[s].flags) dn &= A.step[s].pitch == was.step[s].pitch - 12;
        check(dn && A.step[3].pitch == 24, "OCT-: an octave down; a rest's note stays where there is no room for it");
        A.pat[0] = was;
        acid1_button(&A, B_OCTDN, 1, ms); acid1_button(&A, B_OCTUP, 1, ms + 30); acid1_button(&A, B_OCTDN, 0, ms + 5000); acid1_button(&A, B_OCTUP, 0, ms + 5010); ms += 5200;
        check(!memcmp(&was, &A.pat[0], sizeof was), "both held, the FM-1's update mode: the pattern unchanged");
        A.pat[0] = top;
        acid1_button(&A, B_OCTUP, 1, ms); acid1_button(&A, B_OCTDN, 1, ms + 30); acid1_button(&A, B_OCTDN, 0, ms + 60); acid1_button(&A, B_OCTUP, 0, ms + 90); ms += 300;
        check(!memcmp(&top, &A.pat[0], sizeof top), "and so at the top, where the first one could not move it");

        /* a chain 2, 3, 2 then round: each pattern after the one before's last step */
        acid1_init(&A, SR, &Q); A.no_preview = 1;
        fill(&A, 1, 40); fill(&A, 2, 50); A.pat[1].len = 4; A.pat[2].len = 3;
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk[BK_CHAIN], &ms);
        tap(&A, acid1_white_key(1), &ms); tap(&A, acid1_white_key(2), &ms); tap(&A, acid1_white_key(1), &ms);
        check(A.chain_edit && A.chain_new_n == 3 && A.chain_n == 0 && A.cur == 0, "SEQ + 7th, then patterns 2 3 2: a chain being made, nothing picked yet");
        acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        check(!A.chain_edit && A.chain_n == 3 && A.cur == 1, "SEQ let go: the chain set, stopped: its first pattern at once");
        press(&A, B_PLAY, &ms);
        run_steps(&A, 12, 64, pos, pat);
        check(pat[0] == 1 && pat[3] == 1 && pat[4] == 2 && pat[6] == 2 && pat[7] == 1 && pat[11] == 1,
              "  playing: 2 (4 steps), 3 (3 steps), 2 (4 steps), round");
        check(pos[11] == 0 && A.chain_i == 0, "  ... and round again to its first (11 steps a round)");
        press(&A, B_PLAY, &ms); press(&A, B_PLAY, &ms);
        check(A.cur == 1 && A.chain_i == 0, "PLAY again: from the chain's first pattern");
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, acid1_white_key(0), &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        check(A.chain_n == 0 && A.next == 0, "one pattern picked: the chain is gone, pattern 1 queued");
        press(&A, B_PLAY, &ms);
        acid1_button(&A, BTN_PAT, 1, ms); tap(&A, bk[BK_CHAIN], &ms); tap(&A, acid1_white_key(2), &ms); acid1_button(&A, BTN_PAT, 0, ms); ms += 100;
        check(A.chain_n == 0 && A.cur == 2, "a chain of one: just a pick");
    }

    /* --- the mute: EDIT held, on any page; on at once, back on a step; the delay's echoes ring on; its gates --- */
    {
        static fx_t F;
        float b[64];
        uint8_t kl[27], bl[NB];
        #define PEAK(nb, pk) do { pk = 0.f; for (int j = 0; j < (nb); j++) { acid1_render(&A, b, 64); for (int i = 0; i < 64; i++) pk = fmaxf(pk, fabsf(b[i])); } } while (0)
        acid1_init(&A, SR, &Q); A.no_preview = 1;
        fx_init(&F, SR); A.strip = strip_cb; A.strip_state = &F;
        fill(&A, 0, 36);
        press(&A, B_PLAY, &ms);
        run_steps(&A, 2, 64, NULL, NULL);
        float pk; PEAK(40, pk);
        check(pk > 0.05f, "playing: the 303 sounds");
        acid1_button(&A, BTN_MUTE, 1, ms);
        acid1_leds(&A, ms, kl, bl);
        acid1_render(&A, b, 64); acid1_render(&A, b, 64); acid1_render(&A, b, 64);   /* the 3 ms ramp */
        PEAK(200, pk);
        check(A.muted && pk == 0.f && bl[BTN_MUTE] == LED_FULL, "EDIT held: silent within 3 ms, EDIT lit");
        check(A.running && A.page == 0, "  the sequencer runs on, the page stays");
        while ((float)(int32_t)(A.t - A.last_step_at) < 0.5f * A.step_len) acid1_render(&A, b, 64);
        acid1_button(&A, BTN_MUTE, 0, ms + 1500); ms += 1600;
        check(A.muted && A.unmute_pending, "  let go half way through a step: still silent, waiting for the next step");
        int64_t at = A.last_step_at;
        while (A.muted) acid1_render(&A, b, 64);
        check(A.last_step_at != at && (int32_t)(A.t - A.last_step_at) <= 64, "  back on the next step's first block");
        acid1_button(&A, BTN_MUTE, 1, ms); acid1_render(&A, b, 64);
        at = A.last_step_at; while (A.last_step_at == at) acid1_render(&A, b, 64);   /* a step just began */
        acid1_button(&A, BTN_MUTE, 0, ms + 400); ms += 500;
        check(!A.muted && !A.unmute_pending, "  let go in a step's first third: back at once");
        acid1_button(&A, BTN_FX, 1, ms); tap(&A, acid1_white_key(2), &ms); acid1_button(&A, BTN_FX, 0, ms); ms += 50;
        acid1_button(&A, BTN_MUTE, 1, ms); acid1_button(&A, BTN_WAVE, 1, ms + 10);
        check(A.page == PAGE_DELAY && A.muted && A.fx.throw_on, "on the delay page: EDIT mutes too, with LFO's throw at once (the dub move)");
        acid1_button(&A, BTN_WAVE, 0, ms + 300); acid1_button(&A, BTN_MUTE, 0, ms + 310); ms += 400;
        while (A.muted) acid1_render(&A, b, 64);
        check(A.page == PAGE_DELAY && !A.fx.throw_on, "  both let go: the page stays");
        press(&A, BTN_HOME, &ms);
        acid1_midi_msg(&A, 0xB0, 27, 127, ms);
        check(A.muted, "CC 27 at 127: muted");
        acid1_midi_msg(&A, 0xB0, 27, 0, ms + 10);
        check(!A.muted && !A.unmute_pending, "CC 27 at 0: back at once (a sequencer's trig is on time)");
        /* with the delay on, the echoes ring on through the mute; without it, silence */
        A.fx.sel[FXS_DTIME] = DLY_8D; A.fx.k[FX_DSEND] = 1.f; A.fx.k[FX_DFB] = 0.6f;
        PEAK(400, pk);
        acid1_button(&A, BTN_MUTE, 1, ms);
        PEAK(4, pk);
        float echoes; PEAK(150, echoes);
        check(echoes > 0.02f, "the delay on: muted, the echoes ring on");
        acid1_button(&A, BTN_MUTE, 0, ms + 3000); ms += 3100;
        while (A.muted) acid1_render(&A, b, 64);
        A.fx.sel[FXS_DTIME] = DLY_OFF;
        PEAK(400, pk);
        acid1_button(&A, BTN_MUTE, 1, ms);
        PEAK(4, pk);
        PEAK(150, pk);
        check(pk < 1e-4f, "the delay off: muted is silent");
        acid1_button(&A, BTN_MUTE, 0, ms + 3000); ms += 3100;
        while (A.muted) acid1_render(&A, b, 64);

        /* the gates: SELECT while EDIT is held. The 303 heard only where the gate is open, on the bar's grid */
        float spd = A.kv[KN_SPEED];
        acid1_button(&A, BTN_MUTE, 1, ms);
        check(A.gate == 0, "EDIT pressed, no gate picked yet: the plain mute");
        acid1_encoder(&A, EN_SELECT, 1, ms + 10); acid1_encoder(&A, EN_SELECT, 1, ms + 20);
        check(!strcmp(acid1_gate_name[A.gate], "1/16") && acid1_gate_rank(A.gate) == 2 && A.kv[KN_SPEED] == spd,
              "  SELECT 2 clicks: the 1/16 gate (the knob speed untouched)");
        {   /* SELECT's order: the mute, what a mix drops on the beat, the slow ones, the odd ones; every gate once */
            static const char *const WANT[NGATE] = { "MUTE", "TRANCE", "1/16", "1/32", "1/8", "DOTTED", "1/4", "1/2", "1/8T", "OFFBEAT" };
            int seen = 0, inorder = 1;
            for (int i = 0; i < NGATE; i++) seen |= 1 << acid1_gate_order[i];
            for (int i = 0; i < 12; i++) acid1_encoder(&A, EN_SELECT, -1, ms + 30 + i);
            inorder &= A.gate == 0;
            for (int i = 1; i < NGATE + 2; i++) {
                acid1_encoder(&A, EN_SELECT, 1, ms + 50 + i);
                inorder &= !strcmp(acid1_gate_name[A.gate], WANT[i < NGATE ? i : NGATE - 1]) && acid1_gate_rank(A.gate) == (i < NGATE ? i : NGATE - 1);
            }
            check(inorder && seen == (1 << NGATE) - 1, "  SELECT walks the mute, TRANCE, 1/16, 1/32, 1/8, DOTTED, 1/4, 1/2, 1/8T, "
                  "OFFBEAT, and stops there; each gate once");
        }
        for (int g = 2; g <= 3; g++) {                    /* 1/4: each beat's first half; OFFBEAT: its second */
            A.gate = g;
            double e_open = 0.0, e_shut = 0.0; int n_open = 0, n_shut = 0;
            for (int blk = 0; blk < 16 * 40; blk++) {
                float p0 = acid1_gate_pos(&A);
                acid1_render(&A, b, 64);
                float p1 = p0 + 64.f / A.step_len, m = 0.f;
                for (int i = 0; i < 64; i++) m = fmaxf(m, fabsf(b[i]));
                /* blocks well inside one part of the gate (clear of the 2 ms ramps and the step's edge) */
                float q0 = p0 - 0.12f, q1 = p1 + 0.12f;
                int o0 = acid1_gate_open(g, q0 < 0.f ? q0 + 16.f : q0), o1 = acid1_gate_open(g, q1 >= 16.f ? q1 - 16.f : q1);
                int om = acid1_gate_open(g, p0);
                if (o0 == om && o1 == om && p1 < 16.f) { if (om) { e_open += m; n_open++; } else { e_shut += m; n_shut++; } }
            }
            char msg[120];
            snprintf(msg, sizeof msg, "  the %s gate: open %.3f on average, shut %.5f (%d and %d blocks)", acid1_gate_name[g],
                     n_open ? e_open / n_open : 0.0, n_shut ? e_shut / n_shut : 0.0, n_open, n_shut);
            check(n_open > 40 && n_shut > 40 && e_open / n_open > 0.02 && e_shut / n_shut < 1e-4, msg);
        }
        A.gate = 7;
        int cut_lit = 0, open_dark = 0, n_l = 0;
        for (int blk = 0; blk < 400; blk++) {
            acid1_render(&A, b, 64);
            acid1_leds(&A, ms, kl, bl);
            float p = acid1_gate_pos(&A), f = p - floorf(p);
            if (f > 0.1f && f < 0.6f) { n_l++; if (acid1_gate_open(7, p)) open_dark += bl[BTN_MUTE] == LED_OFF; else cut_lit += bl[BTN_MUTE] == LED_FULL; }
        }
        check(cut_lit + open_dark == n_l && n_l > 50, "  EDIT's light follows the TRANCE gate: lit where it cuts");
        acid1_midi_msg(&A, 0xB0, 27, 127, ms + 30);
        PEAK(4, pk); PEAK(100, pk);
        check(pk < 1e-4f, "  CC 27 on meanwhile: plain silence wins");
        acid1_midi_msg(&A, 0xB0, 27, 0, ms + 40);
        while ((float)(int32_t)(A.t - A.last_step_at) < 0.5f * A.step_len) acid1_render(&A, b, 64);
        acid1_button(&A, BTN_MUTE, 0, ms + 2000); ms += 2100;
        check(A.muted && A.unmute_pending && A.gate == 7, "  let go half way through a step: the gate runs on to the next step");
        while (A.muted) acid1_render(&A, b, 64);
        PEAK(20, pk);
        check(pk > 0.02f && A.mute_g == 1.f, "  then the 303 whole again");
        acid1_button(&A, BTN_MUTE, 1, ms);
        check(A.gate == 7 && A.muted, "  pressed again: the same gate, straight back in");
        for (int i = 0; i < 12; i++) acid1_encoder(&A, EN_SELECT, -1, ms + 10 + i);
        check(A.gate == 0, "  SELECT to the left end: the plain mute");
        acid1_button(&A, BTN_MUTE, 0, ms + 100); ms += 200;
        while (A.muted) acid1_render(&A, b, 64);
        acid1_button(&A, BTN_MUTE, 1, ms);
        check(A.gate == 0, "  and that stays for the next press too");
        acid1_button(&A, BTN_MUTE, 0, ms + 100); ms += 200;
        press(&A, B_PLAY, &ms);
        acid1_render(&A, b, 64);
        check(!A.muted, "stopped: nothing left muted");
        acid1_button(&A, BTN_MUTE, 1, ms); acid1_encoder(&A, EN_SELECT, 5, ms + 10);
        float g0 = A.gate_pos; PEAK(100, pk);
        check(acid1_gate_rank(A.gate) == 1 && A.gate_pos != g0, "stopped: a gate (SELECT's first) still runs on the tempo (its own clock)");
        acid1_button(&A, BTN_MUTE, 0, ms + 100); ms += 200;
        acid1_render(&A, b, 64);
        check(!A.muted, "  let go: at once (no step to wait for)");
    }

    /* --- the pump's clock with the strip a block behind on another core (the FM-1, strip_late): acid1_render
     *     leaves fx's alone, the host hands strip_* over with its strip idle, and each block's follows the last --- */
    {
        float b[64];
        acid1_init(&A, SR, &Q); A.no_preview = 1; A.strip = noop_strip; A.strip_late = 1;
        fill(&A, 0, 36);
        press(&A, B_PLAY, &ms);
        int untouched = 1, jumps = 0, runs = 0;
        float prev = -1.f;
        for (int blk = 0; blk < 3000; blk++) {
            A.fx.beat = -7.f;                                 /* a mark: acid1_render must not write it */
            acid1_render(&A, b, 64);
            if (A.fx.beat != -7.f) untouched = 0;
            if (A.strip_run) {
                runs++;
                if (prev >= 0.f && fabsf(A.strip_beat - prev - 64.f * A.strip_inc) > 1e-3f) jumps++;
                prev = A.strip_beat;
            }
            A.fx.run = A.strip_run; A.fx.beat = A.strip_beat; A.fx.beat_inc = A.strip_inc;   /* the host's turn */
        }
        check(untouched && runs > 2900, "the strip a block behind (the FM-1): acid1_render leaves the pump's clock in fx alone");
        check(jumps == 0, "  and the clock it hands over moves on by exactly a block each time (4.4 s, no jump)");
        press(&A, B_PLAY, &ms);
        A.strip_late = 0; A.strip = strip_cb;
        static fx_t F2; fx_init(&F2, SR); A.strip_state = &F2;
        press(&A, B_PLAY, &ms); acid1_render(&A, b, 64); acid1_render(&A, b, 64);   /* (the first step: the first block) */
        check(A.fx.run && A.fx.beat == A.strip_beat && A.fx.beat > 0.f, "a strip run in the block (the browser): fx's clock set from it before the call");
        press(&A, B_PLAY, &ms);
    }

    /* --- the tuning knob: on a grid of cents, back in place after the ends and a change of speed --- */
    {
        acid1_init(&A, SR, &Q); A.no_preview = 1;
        #define CENTS() (A.kv[KN_TUNING] * 2400.f - 1200.f)
        A.kv[KN_SPEED] = 1.f;                                         /* the fastest: a semitone a click */
        for (int i = 0; i < 3; i++) { acid1_encoder(&A, KN_TUNING, 1, ms); ms += 200; }
        check(fabsf(CENTS() - 300.f) < 0.01f, "tuning at the fastest knob speed: 3 slow clicks, +3 semitones exactly");
        for (int i = 0; i < 20; i++) { acid1_encoder(&A, KN_TUNING, 1, ms); ms += 5; }   /* a fast spin to the end */
        check(fabsf(CENTS() - 1200.f) < 0.01f, "  a fast spin: stops at +12 exactly");
        for (int i = 0; i < 12; i++) { acid1_encoder(&A, KN_TUNING, -1, ms); ms += 200; }
        check(fabsf(CENTS()) < 0.01f, "  12 slow clicks back: 0 exactly");
        A.kv[KN_SPEED] = 0.f;                                         /* the slowest: a cent a click */
        for (int i = 0; i < 7; i++) { acid1_encoder(&A, KN_TUNING, 1, ms); ms += 200; }
        check(fabsf(CENTS() - 7.f) < 0.01f, "  the slowest: 7 clicks, 7 cents");
        A.kv[KN_SPEED] = 1.f;
        acid1_encoder(&A, KN_TUNING, -1, ms); ms += 200;
        check(fabsf(CENTS()) < 0.01f, "  back to the fastest, one click down: onto the semitone grid (0), not a fraction off");
        int ok = 1;
        for (int k = 0; k < 400; k++) {                               /* any speed, any turn: always on the grid */
            A.kv[KN_SPEED] = (float)((k * 37) % 33) / 32.f;
            acid1_encoder(&A, KN_TUNING, (k * 7919) % 5 - 2 ? (k * 7919) % 5 - 2 : 1, ms); ms += (uint32_t)(k % 3 ? 7 : 150);
            float c = CENTS();
            ok &= c >= -1200.01f && c <= 1200.01f && fabsf(c - roundf(c)) < 0.01f;
        }
        check(ok, "  400 turns at mixed speeds: always whole cents, within +-12 semitones");
    }

    /* --- a note held over a change of mode is let go; the throw's two sources apart --- */
    {
        acid1_init(&A, SR, &Q);
        press(&A, BTN_MODE, &ms);                                     /* play-in, stopped: a key previews its note */
        acid1_key(&A, acid1_white_key(3), 1, ms);
        check(A.voice.gate, "play-in, stopped: a key held sounds its note");
        press(&A, BTN_MODE, &ms);                                     /* free play, the key still held */
        check(!A.voice.gate, "  REC pressed while it is held: the note let go (it would hang: the release goes to free play)");
        acid1_key(&A, acid1_white_key(3), 0, ms); ms += 100;
        press(&A, BTN_MODE, &ms);
        static fx_t F2;
        fx_init(&F2, SR); A.strip = strip_cb; A.strip_state = &F2;
        acid1_midi_msg(&A, 0xB0, 26, 127, ms);
        check(A.fx.throw_on, "CC 26 at 127: the throw");
        press(&A, BTN_WAVE, &ms);                                     /* LFO tapped on the 303's page: the wave */
        check(A.fx.throw_on, "  LFO tapped meanwhile: the throw stays (the CC still holds it)");
        acid1_button(&A, BTN_FX, 1, ms); tap(&A, acid1_white_key(2), &ms); acid1_button(&A, BTN_FX, 0, ms); ms += 50;
        acid1_button(&A, BTN_WAVE, 1, ms); acid1_midi_msg(&A, 0xB0, 26, 0, ms + 10);
        check(A.fx.throw_on, "  on the delay page LFO held, the CC let go: the throw stays (LFO holds it)");
        acid1_button(&A, BTN_WAVE, 0, ms + 50); ms += 100;
        check(!A.fx.throw_on, "  LFO let go too: no throw");
    }

    /* --- after a silence no state is left denormal (they slow every sample's maths) --- */
    {
        static fx_t F;
        float b[64];
        acid1_init(&A, 44100.f, &Q); A.no_preview = 1;
        fx_init(&F, 44100.f); A.strip = strip_cb; A.strip_state = &F;
        A.fx.pedal = PEDAL_RAT; A.fx.sel[FXS_MOD] = MOD_FLANGER; A.fx.sel[FXS_DTIME] = DLY_8D; A.fx.k[FX_COMP] = 0.6f; A.fx.k[FX_DJF] = 0.3f;
        A.fx.sel[FXS_RSIZE] = REV_HALL; A.fx.k[FX_RDECAY] = 1.f; A.fx.k[FX_RSEND] = 0.6f;   /* the longest hall */
        fill(&A, 0, 36); A.kv[KN_RESO] = 0.9f;
        press(&A, B_PLAY, &ms);
        for (int i = 0; i < 44100 * 3 / 64; i++) acid1_render(&A, b, 64);
        press(&A, B_PLAY, &ms);
        for (int i = 0; i < 44100 * 30 / 64; i++) acid1_render(&A, b, 64);
        const v303_t *v = &A.voice;
        const float vs[] = { v->e, v->e1, v->ae, v->ae1, v->sw, v->vca, v->acv, v->acc_prev, v->o_hx1, v->o_hy1, v->o_ax1,
                             v->o_ay1, v->nt_x1, v->nt_x2, v->nt_y1, v->nt_y2, v->osc_x1, v->osc_y1, v->s[0], v->s[1], v->s[2], v->s[3], v->s[4] };
        const float fs[] = { F.hp_x, F.hp_y, F.vo, F.ih4, F.ih5, F.ih6, F.v, F.ih7, F.ih8, F.dc_x, F.dc_y, F.bx_vc, F.bx_J[0], F.bx_J[1], F.bx_J[2], F.bx_J[3],
                             F.sv1, F.sv2, F.ph_fb, F.fl_fb, F.dl_hx, F.dl_hy, F.dl_lp, F.comp_env, A.fx.m_rat, A.fx.m_bx, A.fx.m_dly,
                             F.rv_hx, F.rv_hy, F.rv_ya, F.rv_yb, A.fx.m_rev };
        int dn = 0;
        for (size_t i = 0; i < sizeof vs / sizeof vs[0]; i++) dn += fpclassify(vs[i]) == FP_SUBNORMAL;
        for (size_t i = 0; i < sizeof fs / sizeof fs[0]; i++) dn += fpclassify(fs[i]) == FP_SUBNORMAL;
        for (int i = 0; i < 2 * FX_UPN; i++) dn += fpclassify(F.up[i]) == FP_SUBNORMAL;
        for (int i = 0; i < 2048; i++) dn += fpclassify(F.fl_buf[i]) == FP_SUBNORMAL;
        for (int i = 0; i < 8; i++) dn += (fpclassify(F.rv_lp[i]) == FP_SUBNORMAL) + (fpclassify(F.rv_dr[i]) == FP_SUBNORMAL);
        for (int i = 0; i < FX_RV_AP; i++) dn += fpclassify(F.rv_ap[i]) == FP_SUBNORMAL;
        check(dn == 0, "30 s of silence after the RAT, flanger, delay and a 12 s hall: no state denormal");
        check(F.rv_idle == 0, "  and the hall has gone idle (it costs nothing in silence)");
    }

    /* --- the greeting at power-on: "Acid One. Online.", once, at the 303's plain notes' level --- */
    {
        check(greet_ulaw(0xFF) == 0 && greet_ulaw(0x80) == 32124 && greet_ulaw(0x00) == -32124 && greet_ulaw(0x7F) == 0,
              "the greeting's mu-law decodes as G.711 (0xFF: 0; 0x80 and 0x00: +-32124)");
        static float g[44100 * 3];
        for (int i = 0; i < 44100 * 3; i++) g[i] = 0.25f;               /* it adds to what is there */
        greet_t G; greet_start(&G, 44100.f);
        long last = -1; int ended = 0;
        for (int i = 0; i < 44100 * 3; i += 64) {
            greet_mix(&G, g + i, 64);
            if (!G.on && !ended) { ended = 1; last = i; }                 /* the block it finished in */
        }
        float pk = 0.f; double e = 0; long voiced = 0;
        for (int i = 0; i < 44100 * 3; i++) { float v = g[i] - 0.25f; pk = fmaxf(pk, fabsf(v)); if (fabsf(v) > 0.01f) { e += (double)v * v; voiced++; } }
        long len = (long)greet_len(44100.f), tail = 0;
        for (int i = len + 64; i < 44100 * 3; i++) tail += g[i] != 0.25f;
        char msg[160];
        snprintf(msg, sizeof msg, "the greeting plays once: %.2f s at 44.1 kHz, then nothing (%ld samples)", len / 44100.f, tail);
        check(ended && labs(last - len) < 128 && tail == 0, msg);
        snprintf(msg, sizeof msg, "  at the 303's level: peak %.2f, RMS %.2f while it speaks (its plain notes: 1.11 and 0.17)", pk, sqrt(e / voiced));
        check(pk > 1.0f && pk < 1.13f && sqrt(e / voiced) > 0.08 && sqrt(e / voiced) < 0.4, msg);
        greet_t H; greet_start(&H, 48000.f);
        long n48 = 0; while (H.on) { static float z[64]; greet_mix(&H, z, 64); n48 += 64; }
        snprintf(msg, sizeof msg, "  at 48 kHz it lasts the same %.2f s", n48 / 48000.f);
        check(labs(n48 - (long)greet_len(48000.f)) < 128, msg);
    }

    printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
