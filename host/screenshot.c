/* SPDX-License-Identifier: GPL-3.0-only */
/* Renders ACID-1's screen in a few states to PPM images (240 x 240 each, side by side in one file),
 * drawn in 40-row strips the way the firmware will send them:  screenshot OUT.ppm */
#include "screen.h"
#include <stdio.h>
#include <string.h>

static const int PN[16] = { 33, 33, 33, 45, -1, 36, 40, 33, 33, 45, 43, -1, 40, 36, 33, 33 };
static const int PA[16] = { 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 0, 1 };
static const int PS[16] = { 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0 };
#define NSHOT 39
static uint16_t img[NSHOT][SCR_H * SCR_W];

static void strip_cb(void *st, fxp_t *p, float *buf, int n) { fx_process((fx_t *)st, p, buf, n); }

static void shoot(acid1_t *a, uint32_t ms, int i)
{
    for (int y = 0; y < SCR_H; y += 40) screen_render(a, ms, y, 40, img[i] + y * SCR_W);
}

/* FX held and white key k: that effect page (drive, digital, delay, hall, master) */
static void fxpage(acid1_t *a, int k, uint32_t ms)
{
    acid1_button(a, BTN_FX, 1, ms);
    acid1_key(a, acid1_white_key(k), 1, ms + 5); acid1_key(a, acid1_white_key(k), 0, ms + 10);
    acid1_button(a, BTN_FX, 0, ms + 15);
}

int main(int argc, char **argv)
{
    static acid1_t A;
    v303_quality_t q = { 1, 1, 1, 1, 8, 1 };
    acid1_init(&A, 44100, &q);
    for (int s = 0; s < 16; s++)
        if (PN[s] >= 0) { A.step[s].pitch = (uint8_t)PN[s]; A.step[s].flags = (uint8_t)(ST_NOTE | (PA[s] ? ST_ACC : 0) | (PS[s] ? ST_SLIDE : 0)); }
    float buf[64];
    acid1_button(&A, B_PLAY, 1, 0); acid1_button(&A, B_PLAY, 0, 20);
    for (int i = 0; i < 5 * 120; i++) acid1_render(&A, buf, 64);               /* into step 5 or so */
    uint32_t t = 10000;
    shoot(&A, t, 0);                                                            /* playing */
    acid1_encoder(&A, KN_CUTOFF, -3, t); shoot(&A, t + 100, 1);                 /* cutoff turned */
    acid1_key(&A, acid1_white_key(12), 1, t + 3000); shoot(&A, t + 3100, 2);    /* step 13 held */
    acid1_key(&A, acid1_white_key(12), 0, t + 3600);
    acid1_button(&A, BTN_ACC, 1, t + 4000); shoot(&A, t + 4100, 3);             /* Accent held */
    acid1_button(&A, BTN_ACC, 0, t + 4200);
    acid1_encoder(&A, KN_TUNING, 3, t + 6000); shoot(&A, t + 6100, 4);         /* tuning turned */
    acid1_button(&A, B_PLAY, 1, t + 9000); acid1_button(&A, B_PLAY, 0, t + 9020);   /* stop */
    acid1_button(&A, BTN_MODE, 1, t + 9100); acid1_button(&A, BTN_MODE, 0, t + 9120);
    acid1_button(&A, B_OCTUP, 1, t + 9200); acid1_button(&A, B_OCTUP, 0, t + 9220);
    for (int k = 0; k < 5; k++) { acid1_key(&A, 4 + 3 * k, 1, t + 9300 + 100 * k); acid1_key(&A, 4 + 3 * k, 0, t + 9350 + 100 * k); }
    shoot(&A, t + 12000, 5);                                                    /* play-in, 5 notes in */
    acid1_button(&A, BTN_MODE, 1, t + 13000); acid1_button(&A, BTN_MODE, 0, t + 13020);   /* free play ... */
    acid1_button(&A, BTN_MODE, 1, t + 13040); acid1_button(&A, BTN_MODE, 0, t + 13060);   /* ... and back to step */
    A.step[6].flags |= ST_ACC; A.step[7].flags = ST_NOTE | ST_SLIDE; A.step[8].flags = ST_NOTE | ST_ACC;
    shoot(&A, t + 13100, 6);                                                    /* accents after slides: hollow */
    A.pat[0].len = 12; A.next = 11; A.running = 1; A.pos = 3; A.playin = 1; A.p.square = 1;
    shoot(&A, t + 14000, 7);                                                    /* 12 steps long, pattern 5 queued */
    A.running = 0; A.next = -1; A.playin = 0; A.p.square = 0;
    acid1_button(&A, BTN_PAT, 1, t + 15000); acid1_key(&A, acid1_white_key(0), 1, t + 15050);
    shoot(&A, t + 15100, 8);                                                    /* SEQ + key 1 held: copy */
    acid1_key(&A, acid1_white_key(0), 0, t + 15200); acid1_button(&A, BTN_PAT, 0, t + 15250);
    /* the channel strip's page (where a host runs the strip) */
    static fx_t F; fx_init(&F, 44100); A.strip = strip_cb; A.strip_state = &F;
    A.pat[0].len = 16;
    fxpage(&A, 0, t + 16000);                                                   /* FX + key 1: drive */
    acid1_encoder(&A, EN_SELECT, 1, t + 16100);                                 /* the RAT on */
    A.fx.k[FX_DRIVE] = .75f; A.fx.k[FX_GAIN] = .55f;
    acid1_button(&A, B_PLAY, 1, t + 16200); acid1_button(&A, B_PLAY, 0, t + 16220);
    for (int i = 0; i < 3 * 120; i++) acid1_render(&A, buf, 64);
    shoot(&A, t + 20000, 9);                                                    /* the strip, playing */
    acid1_encoder(&A, EN_K2, -2, t + 21000); shoot(&A, t + 21100, 10);          /* the RAT's filter turned */
    acid1_encoder(&A, EN_SELECT, -1, t + 24000); shoot(&A, t + 24100, 11);      /* Select: no pedal */
    acid1_button(&A, BTN_HOME, 1, t + 25000); acid1_button(&A, BTN_HOME, 0, t + 25020);
    acid1_midi_msg(&A, 0x90, 45, 120, t + 25100);
    acid1_button(&A, BTN_MIDI, 1, t + 25200); shoot(&A, t + 25300, 12);         /* GLO held: the MIDI channel */
    acid1_button(&A, BTN_MIDI, 0, t + 25400); acid1_midi_msg(&A, 0x80, 45, 0, t + 25500);
    /* the digital page, then the master page */
    fxpage(&A, 1, t + 26000);
    A.fx.k[FX_BITS] = .6f; A.fx.k[FX_RATE] = .3f; A.fx.k[FX_DJF] = .3f; A.fx.sel[FXS_MOD] = MOD_PHASER;
    for (int i = 0; i < 2 * 120; i++) acid1_render(&A, buf, 64);
    shoot(&A, t + 27000, 13);
    acid1_encoder(&A, EN_K1, -1, t + 27500); shoot(&A, t + 27600, 14);           /* DJ filter turned */
    fxpage(&A, 4, t + 28000);
    A.fx.k[FX_COMP] = .6f; A.fx.sel[FXS_PUMP] = PUMP_4; A.fx.k[FX_PUMPAMT] = .7f;
    for (int i = 0; i < 2 * 120; i++) acid1_render(&A, buf, 64);
    shoot(&A, t + 29000, 15);
    acid1_encoder(&A, EN_SELECT, 1, t + 29500); shoot(&A, t + 29600, 16);       /* the pump's beat */
    acid1_button(&A, BTN_MIDI, 1, t + 30000); acid1_button(&A, BTN_MIDI, 0, t + 30100);   /* GLO tapped: settings */
    A.character = .5f; A.version = "0.1-dev 804b0de"; A.cores = 2; A.battery = 2; shoot(&A, t + 31000, 17);
    A.battery = 0; acid1_encoder(&A, EN_K1, 1, t + 31500); shoot(&A, t + 31600, 18);   /* Character turned, battery empty */
    A.battery = 4; shoot(&A, t + 32000, 28);                                     /* on USB power */
    A.battery = -1;
    acid1_button(&A, BTN_MIDI, 1, t + 33000); acid1_button(&A, BTN_MIDI, 0, t + 33100);   /* back to the 303 */
    A.vary = .5f;
    acid1_key(&A, 20, 1, t + 34000); acid1_key(&A, 20, 0, t + 34050); shoot(&A, t + 34100, 19);   /* transpose +5 */
    shoot(&A, t + 36000, 20);                                                    /* P1~+5 on the top line */
    acid1_button(&A, BTN_PAT, 1, t + 37000); shoot(&A, t + 37100, 21);         /* SEQ held: the tools */
    acid1_button(&A, BTN_PAT, 0, t + 37200);
    /* the delay page (FX + key 3), its time knob, a throw; the master page's chain with the delay in it */
    fxpage(&A, 2, t + 38000);
    for (int i = 0; i < 4; i++) acid1_encoder(&A, EN_SELECT, 1, t + 38100 + i);
    for (int i = 0; i < 3 * 120; i++) acid1_render(&A, buf, 64);
    shoot(&A, t + 40000, 22);                                                    /* the delay page */
    acid1_encoder(&A, EN_SELECT, 1, t + 40500); shoot(&A, t + 40600, 23);        /* its time */
    acid1_button(&A, BTN_WAVE, 1, t + 41000);
    for (int i = 0; i < 60; i++) acid1_render(&A, buf, 64);
    shoot(&A, t + 41500, 24);                                                    /* a throw */
    acid1_button(&A, BTN_WAVE, 0, t + 41600);
    /* the hall page (FX tapped on the delay page: the next one): a hall, its decay turned, a throw into it */
    acid1_button(&A, BTN_FX, 1, t + 41700); acid1_button(&A, BTN_FX, 0, t + 41720);
    acid1_encoder(&A, EN_SELECT, 1, t + 41730); acid1_encoder(&A, EN_SELECT, 1, t + 41740);
    for (int i = 0; i < 3 * 120; i++) acid1_render(&A, buf, 64);
    shoot(&A, t + 44000, 30);                                                    /* the hall page */
    acid1_encoder(&A, EN_PRESET, 4, t + 44500); shoot(&A, t + 44600, 31);        /* its decay */
    acid1_button(&A, BTN_WAVE, 1, t + 47000);
    for (int i = 0; i < 60; i++) acid1_render(&A, buf, 64);
    shoot(&A, t + 47500, 32);                                                    /* a throw into it */
    acid1_button(&A, BTN_WAVE, 0, t + 47600);
    t += 7000;                                                                   /* (the rest as it was, later) */
    acid1_button(&A, BTN_FX, 1, t + 42000); acid1_button(&A, BTN_FX, 0, t + 42020);   /* FX again: master */
    A.fx.sel[FXS_MOD] = MOD_FLANGER; shoot(&A, t + 43000, 25);                  /* the chain, the delay and the hall in it */
    acid1_button(&A, BTN_FX, 1, t + 43500); shoot(&A, t + 43600, 33);           /* FX held: the five pages */
    acid1_button(&A, BTN_FX, 0, t + 43650);   /* (a tap: on to the drive page) */
    acid1_button(&A, BTN_HOME, 1, t + 44000); acid1_button(&A, BTN_HOME, 0, t + 44050);   /* HOME: the 303 */
    acid1_button(&A, BTN_MODE, 1, t + 44100); acid1_button(&A, BTN_MODE, 0, t + 44120);
    acid1_button(&A, BTN_MODE, 1, t + 44140); acid1_button(&A, BTN_MODE, 0, t + 44160);
    acid1_key(&A, 9, 1, t + 44200); shoot(&A, t + 44300, 26);                    /* free play, a key held */
    acid1_key(&A, 9, 0, t + 44400);
    acid1_button(&A, BTN_PAT, 1, t + 45000); acid1_key(&A, 15, 1, t + 45010); acid1_key(&A, 15, 0, t + 45020);   /* the chain key */
    acid1_key(&A, acid1_white_key(0), 1, t + 45100); acid1_key(&A, acid1_white_key(0), 0, t + 45110);
    acid1_key(&A, acid1_white_key(3), 1, t + 45200); acid1_key(&A, acid1_white_key(3), 0, t + 45210);
    acid1_key(&A, acid1_white_key(1), 1, t + 45300); acid1_key(&A, acid1_white_key(1), 0, t + 45310);
    shoot(&A, t + 45400, 27);                                                    /* making a chain: 1 4 2 */
    acid1_button(&A, BTN_PAT, 0, t + 45500);
    acid1_button(&A, BTN_MODE, 1, t + 46000); acid1_button(&A, BTN_MODE, 0, t + 46020);   /* back to step mode */
    acid1_button(&A, BTN_MUTE, 1, t + 50000);
    for (int i = 0; i < 4; i++) acid1_render(&A, buf, 64);
    shoot(&A, t + 50100, 29);                                                    /* EDIT held: muted */
    acid1_encoder(&A, EN_SELECT, 1, t + 50150);                                  /* SELECT, a click: the TRANCE gate */
    A.running = 1; A.nsteps = 6; A.last_step_at = A.t; A.pos = 5;
    shoot(&A, t + 50300, 34);                                                    /* the gate, its playhead */
    A.running = 0;
    acid1_button(&A, BTN_MUTE, 0, t + 50400);
    /* the bypass (ARP) and the resets (FX held, black keys) */
    int bk0 = 0;
    for (int k = 0; k < 27; k++) if (acid1_black_index(k) == FXK_PAGE) bk0 = k;
    acid1_button(&A, BTN_BYPASS, 1, t + 51000); acid1_button(&A, BTN_BYPASS, 0, t + 51020);
    shoot(&A, t + 51100, 35);                                                    /* ARP: the effects out */
    fxpage(&A, 2, t + 51200); shoot(&A, t + 51300, 36);                          /* the delay page, bypassed */
    acid1_button(&A, BTN_BYPASS, 1, t + 51400); acid1_button(&A, BTN_BYPASS, 0, t + 51420);
    acid1_button(&A, BTN_FX, 1, t + 51500); shoot(&A, t + 51600, 37);           /* FX held: the pages, the resets */
    acid1_key(&A, bk0, 1, t + 51700); acid1_key(&A, bk0, 0, t + 51710);
    shoot(&A, t + 51800, 38);                                                    /* the first black key: DELAY RESET */
    acid1_button(&A, BTN_FX, 0, t + 51900);
    FILE *f = fopen(argc > 1 ? argv[1] : "screens.ppm", "wb");
    if (!f) return 1;
    fprintf(f, "P6\n%d %d\n255\n", SCR_W * NSHOT + 8 * (NSHOT - 1), SCR_H);
    for (int y = 0; y < SCR_H; y++)
        for (int i = 0; i < NSHOT; i++) {
            for (int x = 0; x < SCR_W; x++) {
                uint16_t v = img[i][y * SCR_W + x];
                unsigned char rgb[3] = { (unsigned char)((v >> 11) * 255 / 31), (unsigned char)(((v >> 5) & 63) * 255 / 63), (unsigned char)((v & 31) * 255 / 31) };
                fwrite(rgb, 1, 3, f);
            }
            if (i < NSHOT - 1) for (int x = 0; x < 8; x++) fwrite("\x60\x60\x60", 1, 3, f);
        }
    fclose(f);
    return 0;
}
