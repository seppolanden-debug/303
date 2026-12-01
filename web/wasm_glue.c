/* SPDX-License-Identifier: GPL-3.0-only */
/* The WebAssembly face of ACID-1: one instrument, plain functions for the page's audio worklet. */
#include "acid1.h"
#include "screen.h"
#define EXPORT(name) __attribute__((export_name(#name)))

static acid1_t A;
static float out[128];
static uint8_t leds[27 + NB];
static screen_t scr;
static uint16_t fb[SCR_W * SCR_H];

EXPORT(init) void w_init(float sr, int os) { v303_quality_t q = { os, 1, 1, 1, 8, 1 }; acid1_init(&A, sr, &q); screen_init(&scr); }
EXPORT(button) void w_button(int label, int down, uint32_t ms) { acid1_button(&A, label, down, ms); }
EXPORT(key) void w_key(int key, int down, uint32_t ms) { acid1_key(&A, key, down, ms); }
EXPORT(encoder) void w_encoder(int role, int clicks, uint32_t ms) { acid1_encoder(&A, role, clicks, ms); }
EXPORT(render) float *w_render(int n) { if (n > 128) n = 128; acid1_render(&A, out, n); return out; }
EXPORT(leds) uint8_t *w_leds(uint32_t ms) { acid1_leds(&A, ms, leds, leds + 27); return leds; }
EXPORT(knob) float w_knob(int role) { return (role >= 0 && role < NE) ? A.kv[role] : 0.f; }
EXPORT(bpm) float w_bpm(void) { return A.bpm; }
EXPORT(set_bpm) void w_set_bpm(float bpm) { A.bpm = bpm; A.step_len = (double)A.sr * 60.0 / (double)bpm / 4.0; }
EXPORT(pos) int w_pos(void) { return A.running ? A.pos : -1; }
EXPORT(running) int w_running(void) { return A.running; }
EXPORT(playin) int w_playin(void) { return A.playin; }
EXPORT(square) int w_square(void) { return A.p.square; }
EXPORT(fine) int w_fine(void) { return A.fine; }
EXPORT(held_step) int w_held_step(void) { return A.held_step; }
EXPORT(write_pos) int w_write_pos(void) { return A.write_pos; }
EXPORT(entry_oct) int w_entry_oct(void) { return A.entry_oct; }
EXPORT(step_flags) int w_step_flags(int i) { return (i >= 0 && i < SEQ_STEPS) ? A.step[i].flags : 0; }
EXPORT(step_pitch) int w_step_pitch(int i) { return (i >= 0 && i < SEQ_STEPS) ? A.step[i].pitch : 0; }
EXPORT(set_step) void w_set_step(int i, int flags, int pitch) { if (i >= 0 && i < SEQ_STEPS) { A.step[i].flags = (uint8_t)flags; A.step[i].pitch = (uint8_t)pitch; } }
/* the page restores a saved session through these */
EXPORT(set_knob) void w_set_knob(int role, float v) { if (role >= 0 && role < NE) { if (v < 0.f) v = 0.f; if (v > 1.f) v = 1.f; A.kv[role] = A.ks[role] = v; } }
EXPORT(set_square) void w_set_square(int on) { A.p.square = on ? 1 : 0; }
/* the screen: which zones changed (and then all rows drawn into fb), and fb itself */
EXPORT(screen) int w_screen(uint32_t ms) { unsigned m = screen_changed(&scr, &A, ms); if (m) screen_render(&A, ms, 0, SCR_H, fb); return (int)m; }
EXPORT(fb) uint16_t *w_fb(void) { return fb; }
/* patterns: any of the 16, and which one plays */
static int okp(int p, int i) { return p >= 0 && p < NPAT && i >= 0 && i < SEQ_STEPS; }
EXPORT(pat_flags) int w_pat_flags(int p, int i) { return okp(p, i) ? A.pat[p].step[i].flags : 0; }
EXPORT(pat_pitch) int w_pat_pitch(int p, int i) { return okp(p, i) ? A.pat[p].step[i].pitch : 0; }
EXPORT(pat_len) int w_pat_len(int p) { return okp(p, 0) ? A.pat[p].len : 16; }
EXPORT(set_pat_step) void w_set_pat_step(int p, int i, int flags, int pitch) { if (okp(p, i)) { A.pat[p].step[i].flags = (uint8_t)flags; A.pat[p].step[i].pitch = (uint8_t)pitch; } }
EXPORT(set_pat_len) void w_set_pat_len(int p, int len) { if (okp(p, 0) && len >= 1 && len <= SEQ_STEPS) A.pat[p].len = (uint8_t)len; }
EXPORT(cur) int w_cur(void) { return A.cur; }
EXPORT(next) int w_next(void) { return A.next; }
EXPORT(select) void w_select(int p) { acid1_select(&A, p); }
/* MIDI clock */
static uint8_t mbuf[64];
EXPORT(ext) int w_ext(void) { return A.ext; }
EXPORT(midi_in) void w_midi_in(int b, uint32_t ms) { acid1_midi_in(&A, (uint8_t)b, ms); }
EXPORT(poll) void w_poll(uint32_t ms) { acid1_poll(&A, ms); }
EXPORT(midi_out) int w_midi_out(void) { return acid1_midi_out(&A, mbuf, (int)sizeof mbuf); }
EXPORT(mbuf) uint8_t *w_mbuf(void) { return mbuf; }
