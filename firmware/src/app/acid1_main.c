/* SPDX-License-Identifier: GPL-3.0-only
 * Boot, audio ISR and main loop adapted from X0X's main_fm1.c (fm1-x0x, firmware/X0X-BASE.txt), itself from
 * Felucca's main.c / audio.c, Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hugelton Instruments. */
/* ACID-1 on the FM-1. Boot (watchdog first, boot-loop guard, safe mode, crash screen: X0X's, unchanged in what
 * they do), then the main loop: the panel into an event queue, the lights, the screen and saving, ~60 frames a
 * second. The audio interrupt drains the event queue and the MIDI clock, then renders the core: the core is only
 * ever touched from the audio interrupt (as the browser's audio thread does it), so a knob can never land in the
 * middle of a render. The main loop only reads it, for the lights and the screen. */
extern uint32_t _data_start[], _data_end[], _data_load[], _bss_start[], _bss_end[];
extern uint32_t _pool_start[], _pool_end[], _rt_start[], _rt_end[], _rt_load[], _c1_start[], _c1_end[], _c1_load[];

/* ------------------------------------------------------------ the instrument --- */
static acid1_t A X0X_POOL;
static fx_t FX X0X_POOL;                            /* the channel strip: the effect pages (FX) */
static volatile uint32_t fx_guard_trips, audio_fx_pct;
static volatile uint32_t diag_peak_pct;             /* the worst block since the USB readout last asked (diag_status) */
static const v303_quality_t Q = { 2, 1, 1, 1, 8, 1 };   /* 2x oversampling, the lean filter (as the browser's "2x") */
static screen_t scr;

/* events from the main loop to the audio interrupt: one writer, one reader */
typedef struct { uint8_t t, a; int16_t b; uint32_t ms; } ev_t;
enum { EV_BTN = 1, EV_KEY, EV_ENC, EV_STOP };
#define EVQ 64u
static ev_t evq[EVQ];
static volatile uint32_t ev_w, ev_r;
static void ev_put(uint8_t t, uint32_t a, int32_t b, uint32_t ms)
{
    if (ev_w - ev_r >= EVQ)
        return;                                     /* full (the audio has stopped?): dropped */
    evq[ev_w % EVQ].t = t;
    evq[ev_w % EVQ].a = (uint8_t)a;
    evq[ev_w % EVQ].b = (int16_t)b;
    evq[ev_w % EVQ].ms = ms;
    RING_PUBLISH();
    ev_w++;
}
static void ev_drain(void)                          /* the audio interrupt, before a render */
{
    while (ev_r != ev_w) {
        const ev_t *e = &evq[ev_r % EVQ];
        if (e->t == EV_BTN)
            acid1_button(&A, e->a, e->b, e->ms);
        else if (e->t == EV_KEY)
            acid1_key(&A, e->a, e->b, e->ms);
        else if (e->t == EV_ENC)
            acid1_encoder(&A, e->a, e->b, e->ms);
        else if (e->t == EV_STOP && A.running) {
            acid1_button(&A, B_PLAY, 1, e->ms);
            acid1_button(&A, B_PLAY, 0, e->ms);
        }
        RING_PUBLISH();
        ev_r++;
    }
}

/* --------------------------------------------------------------- audio --- */
/* 256-frame halves (5.8 ms at 44.1 kHz, Felucca's): ACID-1's render is light, so the shorter latency */
#define HALF_FRAMES 256u
#define HALF_WORDS (HALF_FRAMES * 2u)
#define REND_FRAMES 64u

/* The strip runs a chunk (64 frames, 1.45 ms) behind the 303, on the second core when it is up: render_block
 * hands it the last chunk's 303 (fx_wet, worked in place) while this core renders the next, then waits for it.
 * The audio interrupt waits before it returns, so core 1 works only inside it (fm1_cpu1.h). Without core 1
 * the same pipeline runs here. acid1 still calls the strip hook (its pages need one): it leaves the 303 dry. */
static uint32_t fx_ticks;                           /* the strip's time on this core in the current half */
static uint32_t c1_ticks;                           /* and on core 1 */
static float fx_wet[REND_FRAMES];
static void strip_cb(void *st, fxp_t *p, float *buf, int n) { (void)st; (void)p; (void)buf; (void)n; }
static void strip_job(uint32_t arg)
{
    uint32_t t = fm1_ticks();                       /* TIMER4: the same counter on either core */
    (void)arg;
    fx_process(&FX, &A.fx, fx_wet, (int)REND_FRAMES);
    c1_ticks += fm1_ticks() - t;
}
static void strip_here(void)
{
    uint32_t t = fm1_ticks();
    fx_process(&FX, &A.fx, fx_wet, (int)REND_FRAMES);
    fx_ticks += fm1_ticks() - t;
}
static int32_t abuf[2u * HALF_WORDS] __attribute__((aligned(4)));
static float rbuf[REND_FRAMES];
static volatile uint32_t in_audio;                  /* rendering: the timer ISR leaves USB alone meanwhile */
static volatile uint32_t audio_late;
/* when the output was last above -60 dB (fm1_ms): a save waits for the quiet, since a flash erase stops the sound
 * for ~40 ms and the sequencer being stopped does not mean silence (free play, MIDI notes, a delay ringing out) */
static volatile uint32_t audio_loud_ms;
/* when the flash was last erased (fm1_ms): the late blocks it causes are not counted (it is never done while
 * anything sounds, and XR is for dropouts that are heard) */
static volatile uint32_t flash_ms;
/* the audio interrupts so far and their ticks, for the profile SAVE held shows */
static volatile uint32_t audio_halves, audio_isr_ticks;
uint32_t v303_prof_clock(void) { return fm1_ticks(); }     /* the voice's profile (core/v303.h): 24 MHz */
/* the output: the core peaks near 3 on hard accents at full resonance. x0.5 brings that to 1.5; above 1.5 a soft
 * knee towards 2.0, the codec's full scale at Felucca's level (4194303 per 1.0: -6 dBFS) */
#define OUT_GAIN 0.5f
#define OUT_KNEE 1.5f
static float vol_now;
static inline float out_soft(float x)
{
    float ax = fm_fabsf(x), y;
    if (ax <= OUT_KNEE)
        return x;
    y = OUT_KNEE + (2.0f - OUT_KNEE) * fm_tanhf((ax - OUT_KNEE) * (1.0f / (2.0f - OUT_KNEE)));
    return x < 0.0f ? -y : y;
}

static void render_block(int32_t *o)                /* ALNK0: one half, measured */
{
    uint32_t t0 = fm1_ticks(), us, budget = HALF_FRAMES * 1000000u / FS, pkt, k, i;
    float vol = (float)plat_master() * (1.0f / 4096.0f);
    uint8_t mb[24];
    int n;
    in_audio = 1;
    if (v303_prof_on)
        v303_prof_calibrate();                      /* what one reading of the clock costs, each time */
    ev_drain();
    while (plat_midi_in(&pkt)) {                    /* USB and the TRS jack, as USB-MIDI packets */
        uint32_t b = (pkt >> 8) & 0xFFu, cin = pkt & 0x0Fu;
        if (cin == 0x0Fu && (b == 0xF8u || b == 0xFAu || b == 0xFBu || b == 0xFCu))
            acid1_midi_in(&A, (uint8_t)b, fm1_ms);   /* the clock (one-byte packets, CIN 0xF) */
        else if (cin >= 0x8u && cin <= 0xEu && b >= 0x80u && b < 0xF0u)
            acid1_midi_msg(&A, (uint8_t)b, (uint8_t)((pkt >> 16) & 0x7Fu),
                           (uint8_t)(cin == 0xCu || cin == 0xDu ? 0u : (pkt >> 24) & 0x7Fu), fm1_ms);   /* notes, CCs, PC, bend */
    }
    acid1_poll(&A, fm1_ms);
    for (k = 0; k < HALF_FRAMES; k += REND_FRAMES) {
        int on1 = fm1_cpu1_run(strip_job, k);       /* the last chunk's strip, on core 1 */
        if (!on1)
            strip_here();
        acid1_render(&A, rbuf, REND_FRAMES);        /* this chunk's 303, meanwhile */
        if (on1 && fm1_cpu1_wait() < 0)             /* core 1 gave up (held from now on): here */
            strip_here();
        A.fx.run = A.strip_run;                     /* the strip idle: the pump's clock for the chunk just made, */
        A.fx.beat = A.strip_beat;                   /* which it works on next (acid1.h: strip_late) */
        A.fx.beat_inc = A.strip_inc;
        for (i = 0; i < REND_FRAMES; i++) {
            int32_t s;
            if (fm_fabsf(fx_wet[i]) > 0.001f)           /* (-60 dB of the 303's 1.0) */
                audio_loud_ms = fm1_ms;
            vol_now += (vol - vol_now) * 0.0022651f;    /* the MASTER knob, with a ~10 ms glide */
            s = (int32_t)(out_soft(fx_wet[i] * OUT_GAIN) * vol_now * 4194303.0f);
            o[2u * (k + i)] = s;
            o[2u * (k + i) + 1u] = s;
            fx_wet[i] = rbuf[i];                    /* the next job */
        }
    }
    n = acid1_midi_out(&A, mb, (int)sizeof mb);     /* the clock out, on USB */
    for (i = 0; i < (uint32_t)n; i++)
        plat_midi_out(0x0Fu | (uint32_t)mb[i] << 8);
    us = (fm1_ticks() - t0) / FM1_TICKS_PER_US;
    {   /* FX on the SAVE line: the strip's share of the slot, smoothed as CPU is */
        static uint32_t f8;
        uint32_t fus = (fx_ticks + c1_ticks) / FM1_TICKS_PER_US;      /* wherever it ran */
        fx_ticks = 0;
        c1_ticks = 0;
        f8 = (f8 * 15u + (fus * 256u) / budget) / 16u;
        audio_fx_pct = (f8 * 100u) >> 8;
    }
    /* the guard (with core 1, this core's time includes waiting for it): the render runs in this interrupt, so
     * blocks past 92 % of their slot would starve the screen and the buttons. Two in a row turn the strip's 4x
     * part off (the pedal, the trim, the tilt: nearly all of its cost) and count it; SAVE held shows the count
     * as G. One was enough until 5 Dec 2026, and pressing SAVE alone tripped it in the middle of a loud pattern,
     * most likely on the profiler's first block (its code not yet in the cache, its 5 % on top). */
    static uint8_t over;
    over = us * 100u > budget * 92u ? (uint8_t)(over < 255u ? over + 1u : over) : 0u;
    if (over >= 2u && (A.fx.pedal != PEDAL_OFF || A.fx.k[FX_GAIN] > 0.002f ||
                       A.fx.k[FX_TILT] > 0.502f || A.fx.k[FX_TILT] < 0.498f)) {
        A.fx.pedal = PEDAL_OFF;
        A.fx.k[FX_GAIN] = 0.0f;
        A.fx.k[FX_TILT] = 0.5f;
        FX.ks[FX_GAIN] = 0.0f;                      /* and the strip's glide with them: gliding back over ~50 ms */
        FX.ks[FX_TILT] = 0.5f;                      /* kept the 4x part running, ~10 late blocks a trip */
        fx_guard_trips++;
    }
    {
        static uint32_t q8;
        q8 = (q8 * 15u + (us * 256u) / budget) / 16u;
        audio_cpu_pct = (q8 * 100u) >> 8;
        if (us * 100u / budget > audio_peak_pct)
            audio_peak_pct = us * 100u / budget;
        if (us * 100u / budget > diag_peak_pct)
            diag_peak_pct = us * 100u / budget;
    }
    audio_halves++;
    audio_isr_ticks += fm1_ticks() - t0;
    in_audio = 0;
}

void fm1_alnk0_irq(void)                            /* via isr_alnk0 (hal/fm1_isr.S) */
{
    uint8_t p = fm1_audio_pending();
    fm1_audio_ack_aux(p);
    if (p & FM1_AUDIO_HALF) {
        uint32_t half = fm1_audio_free_half();
        render_block(&abuf[half * HALF_WORDS]);
        fm1_audio_ack_half();
        if (fm1_audio_free_half() != half) {
            audio_late++;                           /* the DMA moved on while we rendered */
            if (fm1_ms - flash_ms > 200u)           /* (a flash erase just held the interrupts off: not counted) */
                audio_xruns++;
        }
    }
}
extern void isr_alnk0(void);

static void audio_init(void)
{
    uint32_t i;
    for (i = 0; i < 2u * HALF_WORDS; i++)
        abuf[i] = 0;
    fm1_audio_init(abuf, HALF_WORDS, isr_alnk0, 3);
}

static void audio_silence(void)                     /* IRQs off (flash erase): the DMA would loop stale audio */
{
    uint32_t i;
    flash_ms = fm1_ms;
    for (i = 0; i < sizeof abuf / sizeof abuf[0]; i++)
        abuf[i] = 0;
}

/* ------------------------------------------------------------ timer --- */
static uint8_t usb_due;
void fm1_timer5_irq(void)
{
    static uint32_t sub;
    fm1_timer5_ack();
    fm1_input_tick();
    key_stamp(fm1_ms);                              /* the keys' press and release times (plat_key_tap_ms) */
    if (sub % 5u == 0u)                             /* 2 kHz: USB; never inside the render (shared MIDI queues) */
        usb_due = 1;
    if (usb_due && !in_audio) {
        usb_due = 0;
        usb_poll();
#if ACID1_TRS
        uart_midi_poll();                           /* the TRS jack: same context, same queue */
#endif
    }
    if (++sub == 10u)
        sub = 0;
    {
        static uint32_t last, acc;
        uint32_t now = fm1_ticks();
        acc += now - last;
        last = now;
        while (acc >= 1000u * FM1_TICKS_PER_US) {
            acc -= 1000u * FM1_TICKS_PER_US;
            fm1_ms++;
        }
    }
}
extern void isr_timer5(void);

/* ------------------------------------------------------------- boot --- */
#define BOOTGUARD_MAGIC 0x42475244u
struct bootguard_s bootguard __attribute__((section(".noinit")));
#define DBG_MAGIC 0x31444341u                       /* "ACD1" */
static struct { uint32_t magic, boots, crash_seen; } acid1_dbg __attribute__((section(".noinit")));
static uint8_t safe_mode;

static void hexs(char *b, uint32_t v)
{
    uint32_t i;
    for (i = 0; i < 8u; i++)
        b[i] = "0123456789ABCDEF"[(v >> (28u - 4u * i)) & 15u];
    b[8] = 0;
}

static void fm1_fault(const fm1_crash_t *c)
{
    char b[12];
    uint32_t t0;
    if (fm1_c1_on)
        fm1_cpu1_bar();
    fm1_audio_stop();
    lcd_fill(0, 0, 240, 240, RGB(160, 0, 0));
    draw_text_box(0, 8, 240, &FONT_S, "ACID-1 CRASH", C_WHITE, 1);
    hexs(b, c->vec);
    draw_text_box(10, 40, 220, &FONT_S, b, C_WHITE, 0);
    hexs(b, c->pc);
    draw_text_box(10, 60, 220, &FONT_S, b, C_WHITE, 0);
    hexs(b, c->emu);
    draw_text_box(10, 84, 220, &FONT_S, b, C_WHITE, 0);
    hexs(b, c->dbg);
    draw_text_box(10, 102, 220, &FONT_S, b, C_WHITE, 0);
    hexs(b, c->rets);
    draw_text_box(10, 120, 220, &FONT_S, b, C_WHITE, 0);
    t0 = fm1_ticks();
    while ((uint32_t)(fm1_ticks() - t0) < 4000u * 1000u * FM1_TICKS_PER_US)
        ;
    fm1_reboot();
}

static void enter_uboot(const char *why)
{
    fm1_audio_stop();
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_text_box(0, 110, 240, &FONT_S, why, C_WHITE, 1);
    fm1_delay_ms(20);
    usb_detach();
    fm1_delay_ms(30);
    bootguard.pending = 0;                          /* intentional reset: not a failed boot */
    fm1_cpu1_hold();                                /* the second core held before the reset, as fm1_reboot does */
    fm1_enter_uboot();
}

/* SAFE MODE: ACID-1 crashed (or hung) twice while starting. Nothing that makes sound runs; USB is on, so the web
 * installer (and the stock firmware's M-UPGRADE) can reach it. PLAY tries again. (X0X's, unchanged.) */
static void safe_main(void)
{
    char b[24];
    uint32_t t0, play, both, t_oct;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_text_box(0, 18, 240, &FONT_B, "ACID-1 SAFE MODE", C_HI, 1);
    draw_text_box(0, 52, 240, &FONT_S, "IT CRASHED TWICE", C_WHITE, 1);
    draw_text_box(0, 72, 240, &FONT_S, "WHILE STARTING.", C_WHITE, 1);
    draw_text_box(0, 102, 240, &FONT_S, "NO SOUND. USB IS ON:", C_WHITE, 1);
    draw_text_box(0, 122, 240, &FONT_S, "REINSTALL FROM THE", C_WHITE, 1);
    draw_text_box(0, 142, 240, &FONT_S, "WEB INSTALLER.", C_WHITE, 1);
    draw_text_box(0, 172, 240, &FONT_S, "PLAY: TRY AGAIN", C_HI, 1);
    draw_text_box(0, 190, 240, &FONT_S, "HOLD OCT- + OCT+: UPDATE", C_GRAY, 1);
    if (fm1_crash.magic == FM1_CRASH_MAGIC) {
        b[0] = 'P';
        b[1] = 'C';
        b[2] = ' ';
        hexs(b + 3, fm1_crash.pc);
        draw_text_box(0, 208, 240, &FONT_S, b, C_GRAY, 1);
    }
    fm1_input_init();
    panel_init();
    usb_start();
    fm1_timer5_start(isr_timer5, 1);
    fm1_guard_lock_top();
    fm1_irq_enable_all();
    play = 1u << panel.btn[B_PLAY];
    both = (1u << panel.btn[B_OCTDN]) | (1u << panel.btn[B_OCTUP]);
    t0 = t_oct = fm1_ms;
    for (;;) {
        fm1_wdt_feed();
        A.cores = fm1_c1_on ? 2u : 1u;              /* core 1 may have been given up: the settings page says */
        A.battery = (int8_t)plat_battery();         /* and the battery: 0-3 bars, 4 on a USB host's power */
        usb_retry(fm1_ms);
        if (bootguard.pending && fm1_ms - t0 > 10000u)
            bootguard.pending = 0;                  /* safe mode itself is up: not another failed boot */
        if ((fm1_in.buttons & play) && fm1_ms - t0 > 500u) {
            bootguard.failed = 0;
            bootguard.pending = 0;
            draw_text_box(0, 172, 240, &FONT_S, "STARTING ACID-1...", C_HI, 1);
            usb_detach();
            fm1_delay_ms(30);
            fm1_reboot();
        }
        if ((fm1_in.buttons & both) != both)
            t_oct = fm1_ms;
        else if (fm1_ms - t_oct > 5000u)
            enter_uboot("UBOOT");
        ota_service();
        if (usb.ota_req) {
            usb.ota_req = 0;
            if (flash_ok)
                ota_session();
        }
        if (usb.uboot_req)
            enter_uboot("UBOOT (USB)");
    }
}

/* SAVE held: the load on the top line, a few times a second. CPU: the render's share of its time slot (smoothed);
 * PEAK: the worst block since the last look; XRUN: blocks finished too late since boot (clicks) */
static uint32_t stats_shown;
static void stats_frame(void)
{
    static uint32_t last;
    char b[48], *p = b;
    uint32_t v[5], i, k, n;
    /* CPU, PK (the worst block since the last look), FX (the effects' own share), XR (late blocks since boot),
     * G (the guard's trips, when there are any) */
    static const char *const L[5] = { "CPU ", "% PK ", "% FX ", "% XR ", " G " };
    if (stats_shown && fm1_ms - last < 250u)
        return;
    last = fm1_ms;
    v[0] = audio_cpu_pct;
    v[1] = audio_peak_pct;
    v[2] = audio_fx_pct;
    v[3] = audio_xruns;
    v[4] = fx_guard_trips;
    audio_peak_pct = 0;
    n = v[4] ? 5u : 4u;
    for (i = 0; i < n; i++) {
        char t[12];
        int m = 0;
        for (k = 0; L[i][k]; k++)
            *p++ = L[i][k];
        k = v[i];
        do {
            t[m++] = (char)('0' + k % 10u);
            k /= 10u;
        } while (k && m < 10);
        while (m)
            *p++ = t[--m];
    }
    *p = 0;
    lcd_fill(0, 0, 240, 39, C_BLACK);
    draw_text_box(0, 10, 240, &FONT_S, b, C_HI, 1);
    stats_shown = 1;
}

/* SAVE held: under the load line, where the audio interrupt's time goes, as shares of its slot (5.8 ms), over
 * the last half second: the 303 voice's parts (core/v303.h; each reading's own cost taken off), the voice's sum,
 * the rest of the interrupt (the sequencer, the mute, the hand-over to core 1 and the wait for it, the output),
 * and the profiler's own cost. The effects on core 1 are FX on the line above. */
static void put_pct10(char *p, uint32_t t10)        /* tenths of a percent: "12.3%" */
{
    char d[12];
    int m = 0;
    uint32_t k = t10 / 10u;
    do {
        d[m++] = (char)('0' + k % 10u);
        k /= 10u;
    } while (k && m < 10);
    while (m)
        *p++ = d[--m];
    *p++ = '.';
    *p++ = (char)('0' + t10 % 10u);
    *p++ = '%';
    *p = 0;
}
/* the profile's counters are running totals; each reader keeps its own starting point (the SAVE screen, the USB
 * readout) and takes the shares of the slot since then: pc[0..6] the voice's parts, pc[7] their sum, pc[8] the rest
 * of the interrupt, pc[9] the profiler's own cost. 0: no audio interrupt since the last take */
typedef struct { uint32_t t[V303_NPROF], n[V303_NPROF], h, isr; } prof_base_t;
static void prof_mark(prof_base_t *b)
{
    uint32_t s;
    for (s = 0; s < V303_NPROF; s++) {
        b->t[s] = v303_prof_t[s];
        b->n[s] = v303_prof_n[s];
    }
    b->h = audio_halves;
    b->isr = audio_isr_ticks;
}
static int prof_take(prof_base_t *b, float pc[V303_PR_CAL + 3u])
{
    prof_base_t now;
    uint32_t s, dh;
    float slot, lap, voice = 0.f, raw = 0.f, prof = 0.f, rest;
    prof_mark(&now);
    dh = now.h - b->h;
    if (!dh)
        return 0;
    slot = (float)dh * (float)(HALF_FRAMES * 1000000u / FS) * (float)FM1_TICKS_PER_US;   /* the slots' ticks */
    lap = now.n[V303_PR_CAL] - b->n[V303_PR_CAL] ?
          (float)(now.t[V303_PR_CAL] - b->t[V303_PR_CAL]) / (float)(now.n[V303_PR_CAL] - b->n[V303_PR_CAL]) : 0.f;
    for (s = 0; s < V303_PR_CAL; s++) {
        float dt = (float)(now.t[s] - b->t[s]), dn = (float)(now.n[s] - b->n[s]), c = dt - lap * dn;
        pc[s] = c > 0.f ? c / slot : 0.f;
        voice += pc[s];
        raw += dt / slot;
        prof += lap * dn / slot;
    }
    prof += (float)(now.t[V303_PR_CAL] - b->t[V303_PR_CAL]) / slot;
    rest = (float)(now.isr - b->isr) / slot - raw - (float)(now.t[V303_PR_CAL] - b->t[V303_PR_CAL]) / slot;
    pc[V303_PR_CAL] = voice;
    pc[V303_PR_CAL + 1u] = rest < 0.f ? 0.f : rest;
    pc[V303_PR_CAL + 2u] = prof;
    *b = now;
    return 1;
}
static void prof_frame(int first)
{
    static prof_base_t base;
    static uint32_t last;
    static const char *const NAME[V303_PR_CAL] = { "ENVELOPES, VCA", "CONTROL RATE", "OSCILLATOR", "LADDER (NEWTON)",
                                                   "SATURATION", "DECIMATOR FIR", "OUTPUT STAGE" };
    float pc[V303_PR_CAL + 3u];
    uint32_t s;
    char b[16];
    if (!first && fm1_ms - last < 500u)
        return;
    last = fm1_ms;
    if (first) {                                    /* the profile only runs while SAVE is held: from now */
        prof_mark(&base);
        lcd_fill(0, 40, 240, 124, C_BLACK);
        draw_text_box(0, 90, 240, &FONT_T, "MEASURING...", C_GRAY, 1);
        return;
    }
    if (!prof_take(&base, pc))
        return;
    lcd_fill(0, 40, 240, 124, C_BLACK);
    for (s = 0; s < V303_PR_CAL + 3u; s++) {
        uint32_t y = 42u + s * 12u;
        const char *nm = s < V303_PR_CAL ? NAME[s] : s == V303_PR_CAL ? "303 VOICE" : s == V303_PR_CAL + 1u ? "REST OF AUDIO" : "PROFILER";
        uint16_t col = s == V303_PR_CAL ? C_WHITE : s > V303_PR_CAL ? C_GRAY : C_HI;
        put_pct10(b, (uint32_t)(pc[s] * 1000.f + 0.5f));
        draw_text_box(8, y, 150, &FONT_T, nm, col, 0);
        draw_text_box(160, y, 72, &FONT_T, b, col, 2);
    }
}

/* ------------------------------------------------------- the USB readout --- */
/* The load and the profile over the cable, for a page on a computer (the installer site's load.html), so nobody
 * has to read them off the screen: SysEx F0 7D 41 31 cmd F7 (7D, the non-commercial maker; "A1"), answered as
 * F0 7D 41 31 (0x10 + cmd) text F7.
 *   cmd 1: version and cores; CPU, PK (the worst block since the last ask), FX, XR, G; then the profile since the
 *          last ask (each ask keeps the profiler on for 2.5 s; the first only starts it)
 *   cmd 2: what the FPU's operations cost, in ns (for the voice's next round; 5 Dec 2026)
 *   cmd 3: the chip: code from the flash in blocks of growing size, the same code in RAM, reads through the pool,
 *          the RAM and the flash, the CPU's clock (for the effects' next round; 5 Dec 2026)
 * Frames that are not ours are left for ota_service (the installer's handshake). */
#define DIAG_PROF_MS 2500u
static uint32_t diag_prof_at;                       /* fm1_ms of the last ask; 0: none yet */
static int diag_prof_on(void) { return diag_prof_at && fm1_ms - diag_prof_at < DIAG_PROF_MS; }
static char *put_s(char *p, const char *t)
{
    while (*t)
        *p++ = *t++;
    return p;
}
static char *put_u(char *p, uint32_t v)
{
    char d[12];
    int m = 0;
    do {
        d[m++] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v && m < 11);
    while (m)
        *p++ = d[--m];
    return p;
}
static char *put_t(char *p, float v)                /* one decimal: "12.3" */
{
    uint32_t t10 = v > 0.f ? (uint32_t)(v * 10.f + 0.5f) : 0u;
    p = put_u(p, t10 / 10u);
    *p++ = '.';
    *p++ = (char)('0' + t10 % 10u);
    return p;
}
static void diag_reply(uint8_t cmd, const char *t)
{
    static uint8_t m[720];
    uint32_t n = 0;
    m[n++] = 0xF0;
    m[n++] = 0x7D;
    m[n++] = 0x41;
    m[n++] = 0x31;
    m[n++] = cmd;
    while (*t && n < sizeof m - 1u)
        m[n++] = (uint8_t)(*t++ & 0x7Fu);
    m[n++] = 0xF7;
    ota_wire_send(m, n);
}
static void diag_status(void)
{
    static prof_base_t base;
    static char t[320];
    static const char *const K[V303_PR_CAL + 3u] = { "ENV", "CTL", "OSC", "LAD", "SAT", "FIR", "OUT", "VOICE", "REST",
                                                    "PROF" };
    float pc[V303_PR_CAL + 3u];
    char *p = t;
    uint32_t i;
    int fresh = !diag_prof_on();
    v303_prof_on = 1;
    diag_prof_at = fm1_ms ? fm1_ms : 1u;
    p = put_s(p, "ACID-1 " ACID1_VERSION " ");
    p = put_u(p, A.cores);
    p = put_s(p, "C\nCPU ");
    p = put_u(p, audio_cpu_pct);
    p = put_s(p, " PK ");
    p = put_u(p, diag_peak_pct);
    diag_peak_pct = 0;
    p = put_s(p, " FX ");
    p = put_u(p, audio_fx_pct);
    p = put_s(p, " XR ");
    p = put_u(p, audio_xruns);
    p = put_s(p, " G ");
    p = put_u(p, fx_guard_trips);
    *p++ = '\n';
    if (fresh || !prof_take(&base, pc)) {           /* the profiler was off: it counts from now */
        prof_mark(&base);
        p = put_s(p, "PROFILE STARTS\n");
    } else
        for (i = 0; i < V303_PR_CAL + 3u; i++) {
            p = put_s(p, K[i]);
            *p++ = ' ';
            p = put_t(p, pc[i] * 100.f);
            *p++ = i + 1u < V303_PR_CAL + 3u ? ' ' : '\n';
        }
    *p = 0;
    diag_reply(0x11, t);
}

/* cmd 2: the FPU. Each test is a chain of 8 operations a loop turn (each waits for the one before), 128 turns; the
 * fastest of 16 runs counts (an interrupt only makes a run longer), less the empty loop's. TIMER4 ticks 41.7 ns. */
#define BENCH_TURNS 128u
#define BENCH_RUNS 16u
static volatile float bench_seed = 1.0000001f, bench_sink;
static volatile uint32_t bench_useed = 1234567u, bench_div = 7u, bench_usink;
static float bench_arr[64];
static inline float bench_tanh(float x)             /* the voice's tanh_fast (core/v303.c), as a whole */
{
    if (x > 4.97f) x = 4.97f; else if (x < -4.97f) x = -4.97f;
    float x2 = x * x;
    float a = x * (135135.f + x2 * (17325.f + x2 * (378.f + x2)));
    float b = 135135.f + x2 * (62370.f + x2 * (3150.f + 28.f * x2));
    return a / b;
}
#define B8(op) do { op; op; op; op; op; op; op; op; } while (0)
static __attribute__((noinline)) uint32_t bench_run(uint32_t k)
{
    float x = bench_seed, y = bench_seed, z = 1e-7f * bench_seed, x1 = x, x2 = x, x3 = x;
    uint32_t u = bench_useed, d = bench_div, i, t0 = fm1_ticks();
    for (i = 0; i < BENCH_TURNS; i++) {
        switch (k) {
        case 1: B8(x = x + z); break;                                   /* add */
        case 2: B8(x = x * y); break;                                   /* multiply */
        case 3: B8(x = y / x); break;                                   /* divide */
        case 4: B8(x = x * y + z); break;                               /* multiply, then add */
        case 5: B8(x = x * y; x1 = x1 * y; x2 = x2 * y; x3 = x3 * y); break;   /* 4 multiplies side by side */
        case 6: B8(u = u / d + 12345u); break;                          /* integer divide */
        case 7: B8(x = (float)(int32_t)x + z); break;                   /* float to int and back, then add */
        case 8: {                                                       /* load, multiply, add (a FIR's tap) */
            const float *a = &bench_arr[(i * 8u) & 63u];
            x = x + a[0] * y; x = x + a[1] * y; x = x + a[2] * y; x = x + a[3] * y;
            x = x + a[4] * y; x = x + a[5] * y; x = x + a[6] * y; x = x + a[7] * y;
            break;
        }
        case 9: B8(x = bench_tanh(x)); break;                           /* the voice's tanh */
        default: break;                                                 /* the loop alone */
        }
        __asm__ volatile("" ::: "memory");
    }
    t0 = fm1_ticks() - t0;
    bench_sink = x + x1 + x2 + x3;
    bench_usink = u;
    return t0;
}
static void diag_bench(void)
{
    static const char *const K[10] = { "", "ADD", "MUL", "DIV", "MULADD", "MUL4", "IDIV", "CVT", "LOADMAC", "TANH" };
    static char t[320];
    uint32_t best[10], k, r;
    char *p = t;
    for (k = 0; k < 64u; k++)
        bench_arr[k] = 1e-3f * (float)k;
    for (k = 0; k < 10u; k++) {
        best[k] = 0xFFFFFFFFu;
        for (r = 0; r < BENCH_RUNS; r++) {
            uint32_t v = bench_run(k);
            if (v < best[k])
                best[k] = v;
        }
    }
    p = put_s(p, "FPU NS EACH (360 MHZ: X 0.36 = CYCLES)\n");
    for (k = 1; k < 10u; k++) {
        float ops = (float)(BENCH_TURNS * (k == 5u ? 32u : 8u));
        float ns = best[k] > best[0] ? (float)(best[k] - best[0]) * (1000.f / (float)FM1_TICKS_PER_US) / ops : 0.f;
        p = put_s(p, K[k]);
        *p++ = ' ';
        p = put_t(p, ns);
        *p++ = k < 9u ? ' ' : '\n';
    }
    p = put_s(p, "TICKS");
    for (k = 0; k < 10u; k++) {
        *p++ = ' ';
        p = put_u(p, best[k]);
    }
    *p++ = '\n';
    *p = 0;
    diag_reply(0x12, t);
}
/* cmd 3: the chip. The AC79's caches and memories are not documented where we can read them, so they are timed:
 * - code: chains of xorshift steps (a triple of shift-and-xor, each waiting for the one before) run straight
 *   through from the flash, from 16 to 4096 triples: where the block outgrows the instruction cache, each pass
 *   fetches it from the flash again and the time a triple jumps. One block, entered part way through by a
 *   switch whose cases fall into each other (computed gotos came out as an empty function from this compiler);
 *   its bytes a triple are in the firmware build's notes.
 * - the same 64 triples copied to RAM (.ram_text), against the flash's, hot in the cache.
 * - reads, each address waiting on the read before (an opaque zero added in), 64 bytes apart, round and round
 *   spans of growing size: through the pool (the delay's line, read only), the RAM (read only) and the flash.
 * - the CPU's cycle counter against TIMER4: the clock, if the counter runs.
 * Each figure is the fastest of 12 runs, each under a millisecond, so most runs fall between the audio's
 * interrupts (one making a run longer is thrown away). The main loop waits meanwhile (about a second: the screen
 * stands still); the audio and core 1 go on, so a run while playing shows what the effects leave the rest. */
#define CX1 x ^= x << 13; x ^= x >> 17; x ^= x << 5;
#define CX4 CX1 CX1 CX1 CX1
#define CX16 CX4 CX4 CX4 CX4
#define CX64 CX16 CX16 CX16 CX16
#define CX256 CX64 CX64 CX64 CX64
#define CHIP_RUNS 12u
#define CHIP_NE 8
static volatile uint32_t chip_zero, chip_sink = 0x9E3779B9u;
static const uint16_t CHIP_U[CHIP_NE] = { 4096, 2048, 1024, 512, 256, 64, 16, 0 };   /* triples from each to the end */
static __attribute__((noinline)) uint32_t chip_code(uint32_t x, uint32_t e)
{
    switch (e) {                                    /* each case falls into the next */
    case 0: CX256 CX256 CX256 CX256 CX256 CX256 CX256 CX256
    case 1: CX256 CX256 CX256 CX256
    case 2: CX256 CX256
    case 3: CX256
    case 4: CX64 CX64 CX64
    case 5: CX16 CX16 CX16
    case 6: CX16
    default: break;
    }
    return x;
}
static RAMFN uint32_t chip_ram_code(uint32_t x) { CX64 return x; }
static __attribute__((noinline)) uint32_t chip_reads(const uint8_t *b, uint32_t span, uint32_t n, uint32_t z)
{
    uint32_t off = 0, v = 0;
    while (n--) {
        v = fm1_read32(b + off + (v & z));
        off += 64u;
        if (off >= span)
            off = 0;
    }
    return v;
}
static uint32_t chip_time_code(uint32_t e, uint32_t reps)
{
    uint32_t best = 0xFFFFFFFFu, r, i, t, x = chip_sink | 1u;
    for (r = 0; r < CHIP_RUNS; r++) {
        t = fm1_ticks();
        for (i = 0; i < reps; i++)
            x = chip_code(x, e);
        t = fm1_ticks() - t;
        if (t < best)
            best = t;
    }
    chip_sink = x;
    return best;
}
static float chip_read_ns(const uint8_t *b, uint32_t span)   /* ns a read, 2048 reads a run */
{
    uint32_t best = 0xFFFFFFFFu, r, t, z = chip_zero;
    chip_sink = chip_reads(b, span, 256u, z);       /* the span once, before the runs */
    for (r = 0; r < CHIP_RUNS; r++) {
        t = fm1_ticks();
        chip_sink = chip_reads(b, span, 2048u, z);
        t = fm1_ticks() - t;
        if (t < best)
            best = t;
    }
    return (float)best * (1000.f / (float)FM1_TICKS_PER_US) / 2048.f;
}
static char *chip_span(char *p, const char *name, const uint8_t *b, const uint16_t *kb, uint32_t n)
{
    uint32_t i;
    p = put_s(p, name);
    p = put_s(p, " KB:NS");
    for (i = 0; i < n; i++) {
        *p++ = ' ';
        p = put_u(p, kb[i]);
        *p++ = ':';
        p = put_t(p, chip_read_ns(b, (uint32_t)kb[i] * 1024u));
        fm1_wdt_feed();
    }
    *p++ = '\n';
    return p;
}
static void diag_chip(void)
{
    static char t[640];
    static const uint16_t POOL_KB[8] = { 1, 2, 4, 8, 16, 32, 64, 128 }, RAM_KB[4] = { 1, 4, 16, 64 };
    static const uint16_t FLASH_KB[5] = { 1, 4, 16, 32, 64 };
    const uint8_t *code = (const uint8_t *)(uintptr_t)((uint32_t)(uintptr_t)&chip_code & ~63u);
    uint32_t ticks[CHIP_NE], reps[CHIP_NE], i, nf, c0, t0, dc, dt;
    char *p = t;
    p = put_s(p, "CHIP ");
    p = put_s(p, ACID1_VERSION);
    p = put_s(p, A.running ? " PLAYING FX " : " STOPPED FX ");
    p = put_u(p, audio_fx_pct);
    p = put_s(p, " (NS; 360 MHZ: X 0.36 = CYCLES)\nCLOCK ");
    c0 = fm1_perf_cycles();                         /* the cycle counter, if it runs, against TIMER4 */
    t0 = fm1_ticks();
    while ((uint32_t)(fm1_ticks() - t0) < 2400u)    /* 100 us */
        ;
    dc = fm1_perf_cycles() - c0;
    dt = fm1_ticks() - t0;
    if (dc && dt) { p = put_u(p, (dc * 24u + dt / 2u) / dt); p = put_s(p, " MHZ\n"); }
    else p = put_s(p, "? (NO CYCLE COUNTER)\n");
    for (i = 0; i < CHIP_NE; i++) {
        reps[i] = CHIP_U[i] >= 16u ? 4096u / CHIP_U[i] : 256u;
        ticks[i] = chip_time_code(i, reps[i]);
        fm1_wdt_feed();
    }
    {   /* ns a triple, less the calls' own time (the empty entry's) */
        float call = (float)ticks[CHIP_NE - 1] / (float)reps[CHIP_NE - 1];
        p = put_s(p, "CODE TRIPLES:NS A TRIPLE");
        for (i = 0; i + 1u < CHIP_NE; i++) {
            float tk = (float)ticks[i] - call * (float)reps[i];
            *p++ = ' ';
            p = put_u(p, CHIP_U[i]);
            *p++ = ':';
            p = put_t(p, (tk > 0.f ? tk : 0.f) * (1000.f / (float)FM1_TICKS_PER_US) / (float)(reps[i] * CHIP_U[i]));
        }
        *p++ = '\n';
        nf = 0;                                     /* the flash spans from the block on that end before _etext */
        while (nf < 5u && code + (uint32_t)FLASH_KB[nf] * 1024u <= (const uint8_t *)(const void *)_etext)
            nf++;
    }
    {   /* the same 64 triples in RAM and in the flash, 64 calls a run, hot */
        uint32_t (*ram)(uint32_t) = FL_FAR(chip_ram_code), best = 0xFFFFFFFFu, r, k, tt, x = chip_sink | 1u;
        for (r = 0; r < CHIP_RUNS; r++) {
            tt = fm1_ticks();
            for (k = 0; k < 64u; k++)
                x = ram(x);
            tt = fm1_ticks() - tt;
            if (tt < best)
                best = tt;
        }
        chip_sink = x;
        p = put_s(p, "64 TRIPLES, NS A TRIPLE: RAM ");
        p = put_t(p, ((float)best - 64.f * (float)ticks[CHIP_NE - 1] / (float)reps[CHIP_NE - 1]) * (1000.f / (float)FM1_TICKS_PER_US) / 4096.f);
        p = put_s(p, " FLASH ");
        p = put_t(p, ((float)ticks[5] - (float)reps[5] * (float)ticks[CHIP_NE - 1] / (float)reps[CHIP_NE - 1]) * (1000.f / (float)FM1_TICKS_PER_US) / 4096.f);
        *p++ = '\n';
    }
    p = chip_span(p, "READS POOL", (const uint8_t *)(const void *)FX.dl, POOL_KB, 8u);
    p = chip_span(p, "RAM", (const uint8_t *)(const void *)_data_start, RAM_KB, 4u);   /* the RAM region's start */
    p = chip_span(p, "FLASH", code, FLASH_KB, nf);
    p = put_s(p, "TICKS");
    for (i = 0; i < CHIP_NE; i++) {
        *p++ = ' ';
        p = put_u(p, ticks[i]);
    }
    *p++ = '\n';
    *p = 0;
    diag_reply(0x13, t);
}
static void diag_service(void)
{
    const uint8_t *f;
    uint32_t n;
    uint8_t cmd;
    if (!ota_frame_get(&f, &n) || n < 4u || f[0] != 0x7Du || f[1] != 0x41u || f[2] != 0x31u)
        return;                                     /* nothing, or not ours: ota_service's */
    cmd = f[3];
    ota_frame_done();
    if (cmd == 1u)
        diag_status();
    else if (cmd == 2u)
        diag_bench();
    else if (cmd == 3u)
        diag_chip();
}

/* ------------------------------------------------------------ the project --- */
/* the 16 patterns, the knobs, the tempo, the wave, the MIDI channel and Character (in what were spare bytes, so
 * older saves load as channel 1 and Character 0), and the effects (version 3, at the end: a version 2 save is the
 * same layout without them and loads with the effects at their defaults; versions 4 and 5 add the delay and the
 * hall the same way), as one storage object (CRC'd, A/B copies: storage.c).
 * Saved when it has changed and the sequencer is stopped (a flash erase stops the audio for a moment), or at once
 * on SAVE when stopped. The SAVE button lights while there are changes not yet saved. */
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
    uint8_t res[9];                               /* room for settings to come (0: their default) */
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
static proj_t proj_saved, proj_now, proj_prev;
static uint32_t proj_changed_ms;
static uint8_t save_req;

static void proj_take(proj_t *p)                    /* main loop: a snapshot of the core (it reads only) */
{
    uint32_t r;
    memset(p, 0, sizeof *p);
    p->magic = PROJ_MAGIC;
    p->version = (uint16_t)PROJ_VERSION;
    p->size = (uint16_t)sizeof *p;
    for (r = 0; r < NE; r++)
        p->kv[r] = A.kv[r];
    p->bpm = A.bpm;
    p->square = (uint8_t)(A.p.square != 0);
    p->cur = (uint8_t)A.cur;
    p->mchan = (uint8_t)A.mchan;
    p->character = (uint8_t)(A.character * 255.f + 0.5f);
    p->gen_scale = (uint8_t)A.gen_scale;
    p->gen_notes = (uint8_t)(A.gen_notes * 255.f + 0.5f);
    p->gen_slides = (uint8_t)(A.gen_slides * 255.f + 0.5f);
    p->gen_accents = (uint8_t)(A.gen_accents * 255.f + 0.5f);
    p->vary = (uint8_t)(A.vary * 255.f + 0.5f);
    p->osc_reset = (uint8_t)(A.p.osc_reset != 0);
    p->cal = 2u;
    memcpy(p->pat, A.pat, sizeof A.pat);
    for (r = 0; r < FX_V3_N; r++)
        p->fx_k[r] = A.fx.k[r];
    for (r = FX_V3_N; r < FX_V4_N; r++)
        p->fx_k4[r - FX_V3_N] = A.fx.k[r];
    for (r = FX_V4_N; r < NFX; r++)
        p->fx_k5[r - FX_V4_N] = A.fx.k[r];
    p->fx_pedal = (uint8_t)A.fx.pedal;
    p->fx_mod = (uint8_t)A.fx.sel[FXS_MOD];
    p->fx_pump = (uint8_t)A.fx.sel[FXS_PUMP];
    p->fx_dtime = (uint8_t)A.fx.sel[FXS_DTIME];
    p->fx_rsize = (uint8_t)A.fx.sel[FXS_RSIZE];
    p->gate = (uint8_t)A.gate;
    p->chain_n = (uint8_t)A.chain_n;
    memcpy(p->chain, A.chain, sizeof p->chain);
}

/* the browser version's two starting patterns (web/index.html), for a unit with nothing saved */
static const uint8_t DEMO_P[2][16] = { {33, 33, 33, 45, 36, 36, 40, 33, 33, 45, 43, 36, 40, 36, 33, 33},
                                       {36, 36, 48, 36, 43, 36, 46, 36, 41, 36, 48, 43, 39, 36, 34, 36} };
static const uint8_t DEMO_F[2][16] = { {3, 1, 1, 3, 0, 5, 3, 3, 1, 3, 1, 0, 7, 1, 1, 3},
                                       {3, 1, 3, 1, 1, 1, 7, 1, 3, 0, 1, 3, 1, 5, 3, 1} };

static void project_load(void)                      /* before the audio starts */
{
    int n = plat_store_load(OBJ_PAT0, &proj_now, sizeof proj_now);
    uint32_t p, s, r;
    int v5 = n == (int)sizeof proj_now && proj_now.version == PROJ_VERSION && proj_now.size == sizeof proj_now;
    int v4 = v5 || (n == (int)PROJ_V4_SIZE && proj_now.version == 4u && proj_now.size == PROJ_V4_SIZE);
    int v3 = n == (int)PROJ_V3_SIZE && proj_now.version == 3u && proj_now.size == PROJ_V3_SIZE;
    int v2 = n == (int)PROJ_V2_SIZE && proj_now.version == 2u && proj_now.size == PROJ_V2_SIZE;
    if (proj_now.magic == PROJ_MAGIC && (v4 || v3 || v2)) {   /* (v4: a version 4 or 5 save) */
        for (r = 0; r < NE; r++)
            acid1_set_knob(&A, (int)r, (r == KN_DECAY && proj_now.cal < 2u) ? v303_decay_from_law(proj_now.kv[r], proj_now.cal) : proj_now.kv[r]);
        acid1_set_tempo(&A, proj_now.bpm);
        A.p.square = proj_now.square;
        A.mchan = proj_now.mchan & 15u;
        A.character = (float)proj_now.character * (1.f / 255.f);
        A.gen_scale = proj_now.gen_scale < NGEN ? proj_now.gen_scale : 0;
        A.gen_notes = (float)proj_now.gen_notes * (1.f / 255.f);
        A.gen_slides = (float)proj_now.gen_slides * (1.f / 255.f);
        A.gen_accents = (float)proj_now.gen_accents * (1.f / 255.f);
        A.vary = (float)proj_now.vary * (1.f / 255.f);
        A.p.osc_reset = proj_now.osc_reset == 1u;
        memcpy(A.pat, proj_now.pat, sizeof A.pat);
        for (p = 0; p < NPAT; p++)
            if (A.pat[p].len < 1u || A.pat[p].len > SEQ_STEPS)
                A.pat[p].len = SEQ_STEPS;
        acid1_select(&A, proj_now.cur < NPAT ? proj_now.cur : 0);
        if (v3 || v4) {                             /* the effects as they were (a version 2 save: their defaults) */
            for (r = 0; r < NFX; r++) {             /* (an older save: the newer pages at their defaults) */
                float k = r < FX_V3_N ? proj_now.fx_k[r] : r < FX_V4_N ? (v4 ? proj_now.fx_k4[r - FX_V3_N] : -1.f)
                        : v5 ? proj_now.fx_k5[r - FX_V4_N] : -1.f;
                if (k >= 0.f && k <= 1.f)           /* (and a NaN fails both) */
                    A.fx.k[r] = k;
            }
            A.fx.pedal = proj_now.fx_pedal < NPEDAL ? proj_now.fx_pedal : PEDAL_OFF;
            A.fx.sel[FXS_MOD] = proj_now.fx_mod < NMOD ? proj_now.fx_mod : MOD_OFF;
            A.fx.sel[FXS_PUMP] = proj_now.fx_pump < NPUMP ? proj_now.fx_pump : PUMP_OFF;
            if (v4) A.fx.sel[FXS_DTIME] = proj_now.fx_dtime < NDTIME ? proj_now.fx_dtime : DLY_OFF;
            if (v5) A.fx.sel[FXS_RSIZE] = proj_now.fx_rsize < NREV ? proj_now.fx_rsize : REV_OFF;
            if (v5) A.gate = proj_now.gate < NGATE ? proj_now.gate : 0;
            for (r = 0; r < NFX; r++)
                FX.ks[r] = A.fx.k[r];               /* the strip starts on them, not gliding up from 0 */
        }
        if (v4 && proj_now.chain_n >= 2u && proj_now.chain_n <= 16u) {   /* the chain, from its first pattern */
            for (r = 0; r < proj_now.chain_n; r++)
                A.chain[r] = proj_now.chain[r] < NPAT ? proj_now.chain[r] : 0u;
            A.chain_n = proj_now.chain_n;
            A.chain_i = 0;
        }
    } else {
        for (p = 0; p < 2u; p++)
            for (s = 0; s < SEQ_STEPS; s++) {
                A.pat[p].step[s].flags = DEMO_F[p][s];
                A.pat[p].step[s].pitch = DEMO_P[p][s];
            }
    }
    proj_take(&proj_saved);
    proj_prev = proj_saved;
}

static void project_service(void)                   /* main loop, each frame */
{
    proj_take(&proj_now);
    if (memcmp(&proj_now, &proj_prev, sizeof proj_now)) {
        proj_prev = proj_now;
        proj_changed_ms = fm1_ms;
    }
    if (!flash_ok || !memcmp(&proj_now, &proj_saved, sizeof proj_now)) {
        save_req = 0;
        return;
    }
    if (A.running || fm1_ms - audio_loud_ms < 1000u)
        return;                                     /* never while anything sounds: the erase stops the sound */
    if (save_req || fm1_ms - proj_changed_ms > 2000u) {
        if (plat_store_save(OBJ_PAT0, &proj_now, sizeof proj_now) == 0)
            proj_saved = proj_now;
        save_req = 0;
    }
}
static int project_dirty(void) { return memcmp(&proj_now, &proj_saved, sizeof proj_now) != 0; }

/* ------------------------------------------------------------ the panel --- */
static uint32_t btn_was, keys_was, key_dn_ms[NKEYS];
static void input(void)
{
    uint32_t now = fm1_ms, b = plat_buttons(), k = plat_keys(), ch, i;
    for (ch = b ^ btn_was, i = 0; ch; i++, ch >>= 1)
        if (ch & 1u) {
            uint32_t down = (b >> i) & 1u;
            if (i == B_SAVE && down)
                save_req = 1;                       /* SAVE: now if stopped, else at the stop */
            ev_put(EV_BTN, i, (int32_t)down, now);
        }
    btn_was = b;
    for (ch = k ^ keys_was, i = 0; ch; i++, ch >>= 1)
        if (ch & 1u) {                              /* the keys' own times (fm1-x0x#47): a slow frame is no hold */
            uint32_t held = plat_key_tap_ms((int)i);
            if ((k >> i) & 1u) {
                key_dn_ms[i] = now - (held < 2000u ? held : 0u);
                ev_put(EV_KEY, i, 1, key_dn_ms[i]);
            } else
                ev_put(EV_KEY, i, 0, key_dn_ms[i] + held);
        }
    keys_was = k;
    for (i = 0; i < NE; i++) {
        int32_t d = plat_enc((int)i);
        if (d)
            ev_put(EV_ENC, i, d, now);
    }
}

static void lights(void)
{
    uint8_t kl[NKEYS], bl[NB];
    uint32_t lit = 0, dim = 0, blit = 0, i;
    acid1_leds(&A, fm1_ms, kl, bl);
    for (i = 0; i < NKEYS; i++) {                   /* the keys have three levels: off, dim, lit */
        if (kl[i] >= LED_FULL)
            lit |= 1u << i;
        else if (kl[i] == LED_GLOW)
            dim |= 1u << i;                         /* (LED_BACK: off) */
    }
    for (i = 0; i < NB; i++)
        if (bl[i] >= LED_FULL)
            blit |= 1u << i;
    if (project_dirty())
        blit |= 1u << B_SAVE;
    plat_glow(1);                                   /* every button not lit glows dimly */
    plat_keys_dim(dim);
    plat_play_red(0);
    plat_leds(blit, lit);
}

/* the screen: the zones that changed, in 20-row strips, two buffers so one renders while the other goes out */
#define STRIP 20
static uint16_t sbuf[2][SCR_W * STRIP] X0X_POOL;
static void screen_frame(unsigned skip)            /* skip: zones another screen has (bits) */
{
    unsigned m = screen_changed(&scr, &A, fm1_ms) & ~skip;
    int z, y, h, b = 0;
    uint32_t i;
    for (z = 0; z < SCR_NZ; z++) {
        if (!(m & (1u << z)))
            continue;
        for (y = SCR_ZONE_Y[z]; y < SCR_ZONE_Y[z + 1]; y += h) {
            h = SCR_ZONE_Y[z + 1] - y;
            if (h > STRIP)
                h = STRIP;
            screen_render(&A, fm1_ms, y, h, sbuf[b]);   /* (its previous transfer ended before the other began) */
            for (i = 0; i < (uint32_t)(SCR_W * h); i++)
                sbuf[b][i] = swap16(sbuf[b][i]);   /* the panel takes RGB565 big-endian */
            lcd_blit(0, (uint32_t)y, SCR_W, (uint32_t)h, sbuf[b]);
            b ^= 1;
        }
    }
}

static uint32_t upd_shown;                          /* the update-mode countdown on screen: seconds left, 0 none */
static void fm1_main(void)
{
    int32_t knob = 512 * 16;
    uint32_t last_frame = 0;
    {
        uint32_t f = irq_save();
        fm1_vdc14_raise(7);                         /* M-VAVE's own supplies before anything loads them */
        fm1_sysvdd_raise(15);
        plat_vdc14_level = (uint8_t)fm1_vdc14();
        plat_sysvdd_level = (uint8_t)fm1_sysvdd();
        flash_ok = FM1B_FLASH_JEDEC_OK(FL_FAR(fl_jedec_ram)());   /* a known 1 MiB part, else RAM only */
        irq_restore(f);
        if (flash_ok)
            ota_boot_cleanup();
    }
    lcd_init();
    palette_set(1);
    draw_text_box(0, 96, 240, &FONT_M, "ACID-1", C_HI, 1);
    draw_text_box(0, 134, 240, &FONT_S, "BASS LINE  " ACID1_VERSION, C_GRAY, 1);
    if (acid1_dbg.magic != DBG_MAGIC) {
        memset(&acid1_dbg, 0, sizeof acid1_dbg);
        acid1_dbg.magic = DBG_MAGIC;
    }
    if (safe_mode)
        safe_main();                                /* never returns */
    if (fm1_crash.magic == FM1_CRASH_MAGIC && fm1_crash.count != acid1_dbg.crash_seen) {
        char b[16];                                 /* a crash since the last boot: say so, a moment */
        acid1_dbg.crash_seen = fm1_crash.count;
        b[0] = 'P';
        b[1] = 'C';
        b[2] = ' ';
        hexs(b + 3, fm1_crash.pc);
        draw_text_box(0, 176, 240, &FONT_S, "RESTARTED AFTER A CRASH", RGB(255, 80, 60), 1);
        draw_text_box(0, 196, 240, &FONT_S, b, C_GRAY, 1);
        fm1_wdt_feed();
        fm1_delay_ms(2500);
        fm1_wdt_feed();
    }
    acid1_dbg.boots++;
    fm1_input_init();
    fm1_adc_init();
    panel_init();
    led_pos_init();
    plat_perf_init();
    acid1_init(&A, (float)FS, &Q);
    A.version = ACID1_VERSION;                      /* on the settings page */
    fx_init(&FX, (float)FS);                        /* the effects: as saved, by project_load (the guard below
                                                     * still turns a pedal off that the unit cannot carry) */
    A.strip = strip_cb;
    A.strip_late = 1;                               /* the strip runs here a chunk later: the clock is ours to hand over */
    A.strip_state = &FX;
    plat_cpu2_set(1);                               /* the strip's core (the guards opened for its start, as X0X
                                                     * does); on failure, or a unit barred, one core */
    A.cores = fm1_c1_on ? 2u : 1u;
    project_load();
    audio_init();
    usb_start();
#if ACID1_TRS
    uart_midi_init();                               /* before TIMER5: it read-modify-writes port H too */
#endif
    /* above ALNK0 (3): the key / encoder / LED matrix is scanned one column per tick and must keep its rhythm */
    fm1_timer5_start(isr_timer5, 4);
    fm1_guard_lock_top();
    fm1_irq_enable_all();
    fm1_delay_ms(30);
    if ((fm1_in.buttons & 3u) == 3u)
        panel_setup();                              /* OCT- + OCT+ held at power-on: teach the panel (X0X's) */
    fm1_delay_ms(300);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    screen_init(&scr);
    for (;;) {
        fm1_wdt_feed();
        A.cores = fm1_c1_on ? 2u : 1u;              /* core 1 may have been given up: the settings page says */
        A.battery = (int8_t)plat_battery();         /* and the battery: 0-3 bars, 4 on a USB host's power */
        usb_retry(fm1_ms);
        if (fm1_ms > 30000u && bootguard.pending) {     /* a crash or hang in the first 30 s counts */
            bootguard.pending = 0;
            bootguard.failed = 0;
        }
        {
            int32_t bt = fm1_adc_read(FM1_ADC_BATT);    /* the battery: a slow average (plat_battery) */
            if (bt > 0)
                batt_raw = batt_raw ? batt_raw + (bt - batt_raw) / 32 : bt;
        }
        {
            int32_t a = fm1_adc_read(FM1_ADC_MASTER);
            if (a >= 0) {
                uint32_t k10;
                knob += (a * 16 - knob) / 8;
                k10 = (uint32_t)(knob / 16);
                master_q12 = (k10 * k10) >> 8;           /* 0 .. ~4096 */
            }
        }
        {   /* OCT- + OCT+ held 5 s: the chip's update mode (Felucca's, unchanged); a countdown after 2 s */
            static uint32_t t0;
            uint32_t shown = upd_shown;
            uint32_t both = (1u << panel.btn[B_OCTDN]) | (1u << panel.btn[B_OCTUP]);
            if ((fm1_in.buttons & both) != both) {
                if (shown)
                    screen_init(&scr);              /* cancelled: the screen as it was */
                upd_shown = 0;
                t0 = fm1_ms;
            } else if (fm1_ms - t0 > 2000u && fm1_ms - t0 <= 5000u) {
                uint32_t left = (5000u - (fm1_ms - t0) + 999u) / 1000u;
                if (left != shown) {
                    char d[24] = "UPDATE MODE IN 0";
                    d[15] = (char)('0' + left);
                    lcd_fill(0, 0, 240, 40, C_BLACK);
                    draw_text_box(0, 10, 240, &FONT_S, d, C_HI, 1);
                    shown = left;
                }
                upd_shown = shown;
            } else if (fm1_ms - t0 > 5000u) {
                enter_uboot("UBOOT");
            }
        }
        diag_service();                             /* the USB readout (load.html): before the installer's */
        ota_service();                              /* M-UPGRADE handshake: the web installer */
        if (usb.ota_req) {
            usb.ota_req = 0;
            ev_put(EV_STOP, 0, 0, fm1_ms);
            fm1_delay_ms(20);
            if (flash_ok)
                ota_session();                      /* returns only if nothing was committed */
            lcd_fill(0, 0, 240, 240, C_BLACK);
            screen_init(&scr);
        }
        if (usb.uboot_req)
            enter_uboot("UBOOT (USB)");
        input();
        if (fm1_ms - last_frame >= 16u) {           /* ~60 frames/s at most; input in between */
            last_frame = fm1_ms;
            lights();
            project_service();
            if (upd_shown)                          /* the update countdown has the top line */
                screen_frame(1u << Z_TOP);
            else if (btn_was & (1u << B_SAVE)) {    /* SAVE held: the load, and where it goes */
                int first = !stats_shown;
                v303_prof_on = 1;
                stats_frame();
                prof_frame(first);
                screen_frame((1u << Z_TOP) | (1u << Z_ROLL));
            } else {
                v303_prof_on = diag_prof_on();      /* off, unless the USB readout is asking */
                if (stats_shown) {                  /* SAVE let go: the top line back */
                    stats_shown = 0;
                    screen_init(&scr);
                }
                screen_frame(0);
            }
        }
    }
}

void fm1_cstart(void)
{
    uint32_t *s, *d, p3, src, wdt;
    fm1_cpu1_halt();                                /* a second core left running by the reset would read
                                                     * the RAM cleared below (Jangada, fm1-x0x#10) */
    fm1_time_init();
    fm1_reset_reason();
    p3 = fm1_boot.p3_rst;
    src = fm1_boot.rst_src;
    wdt = fm1_boot.wdt_con;
    fm1_wdt_arm(0x0D);
    if (bootguard.magic != BOOTGUARD_MAGIC) {
        bootguard.magic = BOOTGUARD_MAGIC;
        bootguard.failed = 0;
        bootguard.pending = 0;
    }
    if (bootguard.pending)
        bootguard.failed++;
    bootguard.pending = 1;
    if (bootguard.failed >= 4u) {                   /* safe mode failed too: the chip's own update mode */
        bootguard.failed = 0;
        bootguard.pending = 0;
        fm1_enter_uboot();
    }
    p3 |= (bootguard.failed >= 2u) << 8;            /* two failed boots: safe mode (kept past the .bss clear) */
    fm1_irq_init();
    irq_stack_mark();
    for (d = _bss_start; d < _bss_end; d++)
        *d = 0;
    for (d = _pool_start; d < _pool_end; d++)
        *d = 0;
    for (s = _data_load, d = _data_start; d < _data_end; s++, d++)
        *d = *s;
    for (s = _rt_load, d = _rt_start; d < _rt_end; s++, d++)
        *d = *s;
    for (s = _c1_load, d = _c1_start; d < _c1_end; s++, d++)
        *d = *s;
    fm1_mailbox_clear();
    fm1_guard_enable(FM1_GUARD_STACK | FM1_GUARD_WRITE | FM1_GUARD_BUS | FM1_GUARD_PC);
    safe_mode = (uint8_t)(p3 >> 8);
    fm1_boot.p3_rst = (uint8_t)p3;
    fm1_boot.rst_src = src;
    fm1_boot.wdt_con = (uint8_t)wdt;
    fm1_main();
    for (;;)
        ;
}
