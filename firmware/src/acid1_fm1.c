/* SPDX-License-Identifier: GPL-3.0-only */
/* ACID-1 on the M-VAVE FM-1: the unity build of everything but the core.
 *
 * The hardware layer is X0X's (fm1-x0x, itself a fork of Felucca by Hugelton Instruments; see
 * firmware/X0X-BASE.txt and X0X-LICENSING.md): the HAL, libc, the screen, USB MIDI, the TRS MIDI input,
 * torn-write-safe flash storage, the M-UPGRADE update path (so the web installer can always reach the unit),
 * the panel map and the platform layer (plat.h). ACID-1's own part is app/acid1_main.c: boot, the audio
 * interrupt, the main loop. The core (core/acid1.c, v303.c, screen.c) builds as separate units, the same
 * code the desktop tests and the browser version run. */
#include <stdint.h>
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "fm1_input.h"
#include "fm1_timer.h"
#include "fm1_audio.h"
#include "fm1_adc.h"
#include "fm1_lcd_hw.h"
#include "fm1_cpu1.h"
#include "fm1_flash.h"
#include "fm1_flash_ok.h"   /* the flash parts the storage may use (FM1B_FLASH_JEDEC_OK) */
#include "fm1_xip.h"
#include "fm1_perf.h"

#include "libc.c"
void *memmove(void *d, const void *s, unsigned n)   /* (libc.c has no memmove; the core's MIDI queue uses it) */
{
    unsigned char *p = d;
    const unsigned char *q = s;
    if (p < q)
        while (n--)
            *p++ = *q++;
    else {
        p += n;
        q += n;
        while (n--)
            *--p = *--q;
    }
    return d;
}
#include "lcd.c"
#include "gfx.c"

static volatile uint32_t fm1_ms;  /* milliseconds since boot (TIMER5 ISR) */
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
static inline int32_t clamp(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }

#include "app/plat.h"

#ifndef ACID1_VERSION
#define ACID1_VERSION "0.2-dev"
#endif
#define FELUCCA_OTA 1             /* M-UPGRADE update entry: keeps the web installer working */
#define FELUCCA_CDC 0             /* no USB serial console: one plain MIDI interface */
#define FELUCCA_UAC 0             /* no USB audio input (yet) */
#ifndef FELUCCA_ID
#define FELUCCA_ID "FM-1_1394000000"     /* package identity (tools/build.py) */
#endif
#include "usb.c"
#define ACID1_TRS 1               /* MIDI IN on the TRS jack: a clock from DIN gear */
#include "midi_uart.c"

static uint8_t flash_ok;          /* a known flash part at boot (fm1_flash_ok.h) */
static void audio_silence(void);
static int st_read(uint32_t off, void *dst, uint32_t n)   /* 256-byte IRQ-off windows: audio keeps up */
{
    uint8_t *d = dst;
    while (n) {
        uint32_t k = n > 256u ? 256u : n, f = irq_save();
        int rc = FL_FAR(fl_read_ram)(off, d, k);
        irq_restore(f);
        if (rc)
            return rc;
        off += k;
        d += k;
        n -= k;
    }
    return 0;
}
static int st_erase(uint32_t off)
{
    uint32_t took;
    if (!FL_STORE_OK(off, 0x1000u))
        return -8;
    audio_silence();
    return fl_erase4k(off, &took);
}
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    if (!FL_STORE_OK(off, n))
        return -8;
    return fl_write(off, src, n);
}
#include "storage.c"

struct bootguard_s { uint32_t magic, failed, pending; };
extern struct bootguard_s bootguard;
#include "ota.c"
static uint32_t ota_now_ms(void) { return fm1_ms; }
static void ota_idle(void) { fm1_wdt_feed(); }
static int ota_in_area(uint32_t off, uint32_t n) { return FL_IN(off, n, OTA_AREA, OTA_AREA + OTA_AREA_LEN); }
static int ota_erase(uint32_t off)
{
    uint32_t took;
    if (!ota_in_area(off, 0x1000u) || (off & 0xFFFu))
        return -8;
    audio_silence();
    return fl_erase4k(off, &took);
}
static int ota_prog(uint32_t off, const void *p, uint32_t n)
{
    if (!ota_in_area(off, n))
        return -8;
    return fl_write(off, p, n);
}
static int ota_fread(uint32_t off, void *p, uint32_t n) { return st_read(off, p, n); }
static void ota_show(uint32_t step, int32_t code)
{
    static const char *const STEP[] = {"", "PACKAGE", "CHECK HEAD", "LOADER", "CONFIRM", "RESTART"};
    lcd_fill(0, 0, 240, 240, C_BLACK);
    draw_text_box(0, 92, 240, &FONT_S, "UPDATE", C_WHITE, 1);
    if (step < 9u) {
        draw_text_box(0, 124, 240, &FONT_S, STEP[step < 6u ? step : 0], C_HI, 1);
        return;
    }
    draw_text_box(0, 124, 240, &FONT_S, code == 1 ? "DRY RUN OK" : "FAILED", C_HI, 1);
    fm1_delay_ms(1500);
}
static void ota_commit(const uint8_t *parm)
{
    bootguard.pending = 0;                              /* intentional reset */
    bootguard.failed = 0;                               /* a new install starts with a clean slate */
    usb_detach();
    fm1_delay_ms(30);
    fm1_enter_update(parm);
}

#include "app/panel.c"
#include "app/plat_fm1.c"

/* the core's interface; its panel names come from plat.h (the same order) */
#include "fastmath.h"
#define FS 44100u                 /* the codec's rate (X0X: seq/sequencer.h; it runs a little fast, ~44,145 Hz) */
#define ACID1_PANEL_FROM_PLATFORM 1
#include "acid1.h"
#include "screen.h"
#include "greet.h"
#include "app/acid1_main.c"
