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
static fx_t FX;                       /* the channel strip runs here (not yet on the FM-1) */
static void strip(void *st, fxp_t *p, float *buf, int n) { fx_process((fx_t *)st, p, buf, n); }

EXPORT(init) void w_init(float sr, int os)
{
    v303_quality_t q = { os, 1, 1, 1, 8, 1 };
    acid1_init(&A, sr, &q); screen_init(&scr);
    fx_init(&FX, sr); A.strip = strip; A.strip_state = &FX;
}
EXPORT(button) void w_button(int label, int down, uint32_t ms) { acid1_button(&A, label, down, ms); }
EXPORT(key) void w_key(int key, int down, uint32_t ms) { acid1_key(&A, key, down, ms); }
EXPORT(encoder) void w_encoder(int role, int clicks, uint32_t ms) { acid1_encoder(&A, role, clicks, ms); }
EXPORT(render) float *w_render(int n) { if (n > 128) n = 128; acid1_render(&A, out, n); return out; }
EXPORT(leds) uint8_t *w_leds(uint32_t ms) { acid1_leds(&A, ms, leds, leds + 27); return leds; }
EXPORT(knob) float w_knob(int role) { return (role >= 0 && role < NE) ? A.kv[role] : 0.f; }
EXPORT(bpm) float w_bpm(void) { return A.bpm; }
EXPORT(set_bpm) void w_set_bpm(float bpm) { acid1_set_tempo(&A, bpm); }
EXPORT(pos) int w_pos(void) { return A.running ? A.pos : -1; }
EXPORT(running) int w_running(void) { return A.running; }
EXPORT(playin) int w_playin(void) { return A.playin; }
EXPORT(square) int w_square(void) { return A.p.square; }
EXPORT(super) int w_super(void) { return A.p.super; }
EXPORT(face_fbl) float w_face_fbl(void) { return A.voice.fbl; }
EXPORT(face_cut) float w_face_cut(void) { return A.voice.cut_hz; }
EXPORT(muting) int w_muting(void) { return A.mute_btn; }
EXPORT(gate) int w_gate(void) { return A.gate; }
EXPORT(set_gate) void w_set_gate(int g) { A.gate = g >= 0 && g < NGATE ? g : 0; }
EXPORT(held_step) int w_held_step(void) { return A.held_step; }
EXPORT(write_pos) int w_write_pos(void) { return A.write_pos; }
EXPORT(entry_oct) int w_entry_oct(void) { return A.entry_oct; }
EXPORT(step_flags) int w_step_flags(int i) { return (i >= 0 && i < SEQ_STEPS) ? A.step[i].flags : 0; }
EXPORT(step_pitch) int w_step_pitch(int i) { return (i >= 0 && i < SEQ_STEPS) ? A.step[i].pitch : 0; }
EXPORT(set_step) void w_set_step(int i, int flags, int pitch) { if (i >= 0 && i < SEQ_STEPS) { A.step[i].flags = (uint8_t)flags; A.step[i].pitch = (uint8_t)pitch; } }
/* the page restores a saved session through these */
EXPORT(set_knob) void w_set_knob(int role, float v) { acid1_set_knob(&A, role, v); }
EXPORT(set_square) void w_set_square(int on) { A.p.square = on ? 1 : 0; A.p.super = 0; }
EXPORT(set_super) void w_set_super(int n) { A.p.super = n > 1 ? (n > 7 ? 7 : n) : 0; if (A.p.super) A.p.square = 0; }
EXPORT(osc_reset) int w_osc_reset(void) { return A.p.osc_reset; }
EXPORT(set_osc_reset) void w_set_osc_reset(int on) { A.p.osc_reset = on ? 1 : 0; }
EXPORT(face_off) int w_face_off(void) { return A.face_off; }
EXPORT(set_face_off) void w_set_face_off(int on) { A.face_off = on ? 1 : 0; }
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
/* the channel strip: its page, each page's choice (pedal, modulation, pump, delay time, hall size), its knobs (fx.h's
 * order) */
EXPORT(page) int w_page(void) { return A.page; }
EXPORT(pedal) int w_pedal(void) { return A.fx.pedal; }
EXPORT(set_pedal) void w_set_pedal(int p) { if (p >= 0 && p < NPEDAL) A.fx.pedal = p; }
EXPORT(nfx) int w_nfx(void) { return NFX; }
EXPORT(nfxs) int w_nfxs(void) { return NFXS; }
EXPORT(fx_sel) int w_fx_sel(int i) { return i == FXS_PEDAL ? A.fx.pedal : (i > 0 && i < NFXS) ? A.fx.sel[i] : 0; }
EXPORT(set_fx_sel) void w_set_fx_sel(int i, int v)
{
    if (i < 0 || i >= NFXS || v < 0 || v >= fx_nsel(i)) return;
    if (i == FXS_PEDAL) A.fx.pedal = v; else A.fx.sel[i] = v;
}
EXPORT(fx_knob) float w_fx_knob(int i) { return (i >= 0 && i < NFX) ? A.fx.k[i] : 0.f; }
EXPORT(set_fx_knob) void w_set_fx_knob(int i, float v) { if (i >= 0 && i < NFX) A.fx.k[i] = v < 0.f ? 0.f : v > 1.f ? 1.f : v; }
/* the bypass (B, ARP on the FM-1): the page's sounds bring the effects back in */
EXPORT(bypass) int w_bypass(void) { return A.fx.bypass; }
EXPORT(set_bypass) void w_set_bypass(int on) { A.fx.bypass = on ? 1 : 0; }
/* the settings page: Character */
EXPORT(character) float w_character(void) { return A.character; }
EXPORT(set_character) void w_set_character(float v) { A.character = v < 0.f ? 0.f : v > 1.f ? 1.f : v; }
EXPORT(mchan) int w_mchan(void) { return A.mchan; }
/* the settings page's new-line settings and vary: 0 scale (0..4), 1 notes, 2 slides, 3 accents, 4 vary */
EXPORT(setting) float w_setting(int i)
{ return i == 0 ? (float)A.gen_scale : i == 1 ? A.gen_notes : i == 2 ? A.gen_slides : i == 3 ? A.gen_accents : i == 4 ? A.vary : 0.f; }
EXPORT(set_setting) void w_set_setting(int i, float v)
{
    float c = v < 0.f ? 0.f : v > 1.f ? 1.f : v;
    if (i == 0) { int sc = (int)v; A.gen_scale = sc < 0 ? 0 : sc >= NGEN ? NGEN - 1 : sc; }
    else if (i == 1) A.gen_notes = c; else if (i == 2) A.gen_slides = c; else if (i == 3) A.gen_accents = c; else if (i == 4) A.vary = c;
}
EXPORT(transpose) int w_transpose(void) { return A.transpose; }
/* a chain of patterns (BTN_PAT + the chain key): its length (0: none) and entries, for saving and restoring */
EXPORT(chain_n) int w_chain_n(void) { return A.chain_n; }
EXPORT(chain_at) int w_chain_at(int i) { return i >= 0 && i < A.chain_n ? A.chain[i] : 0; }
EXPORT(set_chain_at) void w_set_chain_at(int i, int p) { if (i >= 0 && i < 16 && p >= 0 && p < NPAT) A.chain[i] = (uint8_t)p; }
EXPORT(set_chain_n) void w_set_chain_n(int n) { A.chain_n = n >= 2 && n <= 16 ? n : 0; A.chain_i = 0; }
