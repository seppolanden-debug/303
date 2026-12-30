/* SPDX-License-Identifier: GPL-3.0-only
 * The FM-1's save (firmware/src/app/acid1_proj.h) on a computer: out of one instrument over the USB protocol, into
 * another, and back; what must be refused is. build/projtest PIPE lets web/proj-test.mjs talk to the same code:
 * each line of hex in is a SysEx frame's body, each line out the answer. */
#include <stdio.h>
#include <stdlib.h>
#include "../firmware/src/app/acid1_proj.h"
static int bad;
static void check(int ok, const char *w) { printf("%s %s\n", ok ? "ok  " : "FAIL", w); if (!ok) bad++; }
static const v303_quality_t Q = { 2, 1, 1, 1, 8, 1 };
static void scramble(acid1_t *a, unsigned seed)
{
    srand(seed);
    for (int i = 0; i < NE; i++) acid1_set_knob(a, i, (float)(rand() % 1001) / 1000.f);
    acid1_set_tempo(a, 60.f + (float)(rand() % 1200) / 10.f);
    a->p.square = rand() & 1; a->p.osc_reset = rand() & 1; a->face_off = rand() & 1; a->mchan = rand() % 16;
    a->character = .4f; a->gen_scale = 3; a->gen_notes = .8f; a->gen_slides = .2f; a->gen_accents = .6f; a->vary = .4f;
    for (int p = 0; p < NPAT; p++) {
        for (int s = 0; s < SEQ_STEPS; s++) { a->pat[p].step[s].flags = (uint8_t)(rand() & 7); a->pat[p].step[s].pitch = (uint8_t)(24 + rand() % 49); }
        a->pat[p].len = (uint8_t)(1 + rand() % 16);
    }
    acid1_select(a, rand() % NPAT);
    for (int i = 0; i < NFX; i++) a->fx.k[i] = (float)(rand() % 1001) / 1000.f;
    a->fx.pedal = 1; a->fx.sel[FXS_MOD] = 2; a->fx.sel[FXS_PUMP] = 1; a->fx.sel[FXS_DTIME] = 5; a->fx.sel[FXS_RSIZE] = 2; a->gate = 4;
    a->chain[0] = 3; a->chain[1] = 7; a->chain[2] = 1; a->chain_n = 3;
}
static int pass(px_t *x, const acid1_t *from, proj_t *q, int flip)   /* every part out and in */
{
    uint8_t m[320]; int st = PX_BAD;
    static px_t in;
    for (uint32_t i = 0; i < PX_PARTS; i++) {
        uint32_t n = px_out(x, from, i, m);
        for (uint32_t k = 1; k + 1 < n; k++) if (m[k] & 0x80) return -1;
        if (flip >= 0 && i == 1) m[20 + flip] ^= 4;
        st = px_in(&in, m + 5, n - 6, q);
        if (st == PX_BAD) return st;
    }
    return st;
}
static int hex(const char *s, uint8_t *b) { int n = 0; unsigned v; while (sscanf(s, "%2x", &v) == 1) { b[n++] = (uint8_t)v; s += 2; if (*s == '\n' || !*s) break; } return n; }
int main(int argc, char **argv)
{
    static acid1_t a, b; static px_t x; static proj_t p, q, r;
    acid1_init(&a, 44100, &Q); acid1_init(&b, 44100, &Q);
    if (argc > 1) {                                                /* for web/proj-test.mjs */
        char ln[2048]; uint8_t f[700], m[320]; static px_t in;
        scramble(&a, 5);
        while (fgets(ln, sizeof ln, stdin)) {
            int n = hex(ln, f); uint32_t k = 0;
            if (n >= 4 && f[3] == 4) k = n == 5 ? px_out(&x, &a, f[4], m) : 0;
            else if (n >= 4 && f[3] == 5) {
                int st = a.running ? PX_PLAYING : px_in(&in, f + 4, (uint32_t)n - 4, &q);
                if (st == PX_DONE && !proj_apply(&a, &q, (int)sizeof q)) st = PX_BAD;
                uint8_t t[8] = { 0xF0, 0x7D, 0x41, 0x31, 0x15, f[4], (uint8_t)st, 0xF7 }; memcpy(m, t, 8); k = 8;
            } else if (n == 1) { a.running = f[0]; }
            for (uint32_t i = 0; i < k; i++) printf("%02x", m[i]);
            printf("\n"); fflush(stdout);
        }
        return 0;
    }
    check(sizeof(proj_t) == 736u && PX_PARTS == 4u, "a save is 736 bytes, 4 parts");
    int same = 1, done = 1;
    for (unsigned s = 1; s <= 50; s++) {
        scramble(&a, s); proj_take(&p, &a);
        if (pass(&x, &a, &q, -1) != PX_DONE) { done = 0; continue; }
        if (!proj_apply(&b, &q, (int)sizeof q)) done = 0;
        proj_take(&r, &b);
        if (memcmp(&p, &r, sizeof p)) same = 0;
    }
    check(done, "50 random projects: out of one, taken by the other");
    check(same, "  and every byte the same there");
    check(pass(&x, &a, &q, 3) == PX_BAD, "one bit wrong on the way: refused");
    { uint8_t m[320]; uint32_t n = px_out(&x, &a, 0, m); n = px_out(&x, &a, 2, m); static px_t in; check(px_in(&in, m + 5, n - 6, &q) == PX_BAD, "a part out of turn: refused");
      n = px_out(&x, &a, 0, m); check(px_in(&in, m + 5, n - 9, &q) == PX_BAD, "a short part: refused"); check(px_out(&x, &a, 4, m) == 0, "a fifth part: none"); }
    a.fx.k[3] = 0.f / 0.f; check(pass(&x, &a, &q, -1) == PX_BAD, "not a number in a knob: refused"); a.fx.k[3] = .5f;
    a.pat[2].step[3].pitch = 250; a.pat[2].step[3].flags = 255;
    check(pass(&x, &a, &q, -1) == PX_DONE && q.pat[2].step[3].pitch == 96 && q.pat[2].step[3].flags == 7, "a wild note is brought into range");
    proj_take(&p, &a); p.version = 3; p.size = PROJ_V3_SIZE; check(proj_apply(&b, &p, (int)PROJ_V3_SIZE), "an old version 3 save still loads");
    p.magic = 1; check(!proj_apply(&b, &p, (int)PROJ_V3_SIZE), "  something else does not");
    printf(bad ? "%d failed\n" : "all passed\n", bad);
    return bad != 0;
}
