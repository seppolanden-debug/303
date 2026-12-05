/* SPDX-License-Identifier: GPL-3.0-only */
/* The FM-1's USB descriptors, read the way the strictest host reads them. Compiled from firmware/src/usb.c
 * itself: once as the ACID-1 app, once with -DFELUCCA_LOADER as the update loader.
 *
 * Why: Windows reads a string descriptor in two steps, its first 2 bytes, then exactly bLength bytes, and
 * fails the device when fewer come back. Linux (so Android) takes whatever arrives. ACID-1's product string
 * said 26 bytes and had 24: Android named the port, Windows would not start the device (Code 10,
 * STATUS_DEVICE_DATA_ERROR).
 *
 * Checked: every string the descriptors name (bLength = the bytes sent, type 3, even), the language table,
 * the device descriptor, and the configuration walked descriptor by descriptor: lengths, wTotalLength,
 * interface and endpoint counts, the audio-control header's length and collection, the MIDI jacks (unique
 * IDs, the OUT jacks' sources), and each MIDI endpoint's jacks (an OUT endpoint feeds embedded IN jacks, an
 * IN endpoint is fed by embedded OUT jacks). */
#include <stdio.h>
#include <string.h>

#ifndef FELUCCA_OTA
#define FELUCCA_OTA 0                                   /* (the update entry: no descriptor of its own) */
#endif
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
static void fm1_delay_ms(unsigned ms) { (void)ms; }
#include "../firmware/src/usb.c"

#ifdef FELUCCA_LOADER
#define WHAT "the update loader"
#else
#define WHAT "the ACID-1 app"
#endif

static int fails;
#define CHECK(c, ...)                                                                                       \
    do {                                                                                                    \
        if (!(c)) {                                                                                         \
            fails++;                                                                                        \
            printf("usbdesc (%s): ", WHAT);                                                                 \
            printf(__VA_ARGS__);                                                                            \
            printf("\n");                                                                                   \
        }                                                                                                   \
    } while (0)

static const uint8_t *desc(uint32_t wvalue, uint16_t *n)
{
    const uint8_t *d = 0;
    *n = 0;
    return get_desc(wvalue, &d, n) ? d : 0;
}

static void check_string(uint32_t idx, const char *who)
{
    uint16_t n;
    const uint8_t *d = desc(0x0300u | idx, &n);
    CHECK(d != 0, "string %u (%s) is missing: the device would stall its request", idx, who);
    if (!d)
        return;
    /* a strict host asks for exactly bLength and gets min(bytes, bLength) */
    CHECK(n >= 2 && d[0] == n, "string %u (%s): bLength says %u bytes, the device sends %u", idx, who, d[0], n);
    CHECK(d[1] == 3, "string %u (%s): type %u, not 3", idx, who, d[1]);
    CHECK(!(n & 1u), "string %u (%s): odd length %u (UTF-16)", idx, who, n);
}

/* jacks seen in the MIDI streaming interface: type (1 embedded, 2 external) and direction (2 in, 3 out) */
static uint8_t jack_type[256], jack_dir[256];

static void check_config(void)
{
    uint16_t n, i, total;
    const uint8_t *c = desc(0x0200, &n);
    uint8_t if_seen[32] = {0}, if_class[32] = {0}, if_sub[32] = {0};
    uint32_t nif = 0, eps_left = 0;
    const uint8_t *ifd = 0, *ac_hdr = 0, *ms_hdr = 0, *ep = 0, *ac_first = 0;
    uint32_t ac_sum = 0, ms_sum = 0, ms_cs_sum = 0;
    CHECK(c && n >= 9 && c[0] == 9 && c[1] == 2, "configuration header");
    if (!(c && n >= 9))
        return;
    total = (uint16_t)(c[2] | c[3] << 8);
    CHECK(total == n, "wTotalLength %u, the device sends %u", total, n);
    CHECK(c[5] == 1, "bConfigurationValue %u: SET_CONFIGURATION takes 1", c[5]);
    if (c[6])
        check_string(c[6], "iConfiguration");
    memset(jack_type, 0, sizeof jack_type);
    memset(jack_dir, 0, sizeof jack_dir);
    for (i = 9; i < n; i = (uint16_t)(i + c[i])) {
        const uint8_t *d = c + i;
        CHECK(d[0] >= 2 && i + d[0] <= n, "descriptor at %u: length %u runs past the end", i, d[0]);
        if (d[0] < 2 || i + d[0] > n)
            return;
        if (d[1] == 4 || d[1] == 0x0B) {                /* a new interface (or association): close the last */
            CHECK(eps_left == 0, "interface %u: %u endpoint(s) short of bNumEndpoints", ifd ? ifd[2] : 0, eps_left);
            if (ac_hdr)
                CHECK((uint32_t)(ac_hdr[5] | ac_hdr[6] << 8) == ac_sum,
                      "audio control header: wTotalLength %u, its descriptors are %u", ac_hdr[5] | ac_hdr[6] << 8, ac_sum);
            if (ms_hdr) {
                uint32_t w = (uint32_t)(ms_hdr[5] | ms_hdr[6] << 8);
                CHECK(w == ms_sum || w == ms_cs_sum, "MIDI header: wTotalLength %u, the interface's descriptors "
                      "are %u (%u without its endpoints)", w, ms_sum, ms_cs_sum);
            }
            ac_hdr = ms_hdr = 0;
            ac_sum = ms_sum = ms_cs_sum = 0;
            ep = 0;
        }
        switch (d[1]) {
        case 0x0B:                                      /* IAD */
            CHECK(d[0] == 8, "IAD at %u: length %u", i, d[0]);
            if (d[7])
                check_string(d[7], "iFunction");
            ifd = 0;
            break;
        case 4:                                         /* interface */
            CHECK(d[0] == 9, "interface at %u: length %u", i, d[0]);
            ifd = d;
            eps_left = d[4];
            if (d[2] < 32u) {
                if (!if_seen[d[2]])
                    nif++;
                if_seen[d[2]] = 1;
                if_class[d[2]] = d[5];
                if_sub[d[2]] = d[6];
            }
            if (d[8])
                check_string(d[8], "iInterface");
            break;
        case 5:                                         /* endpoint */
            CHECK(ifd && eps_left > 0, "endpoint %02X at %u: more endpoints than bNumEndpoints", d[2], i);
            CHECK(d[0] == 7 || d[0] == 9, "endpoint %02X: length %u", d[2], d[0]);
            if (eps_left)
                eps_left--;
            ep = d;
            if (ms_hdr)
                ms_sum += d[0];
            break;
        case 0x24:                                      /* class-specific interface */
            CHECK(ifd != 0, "class descriptor at %u outside an interface", i);
            if (!ifd)
                break;
            if (ifd[5] == 1 && ifd[6] == 1) {           /* audio control */
                if (d[2] == 1) {
                    uint32_t k;
                    ac_hdr = d;
                    if (!ac_first)
                        ac_first = d;
                    CHECK(d[0] == 8u + d[7], "audio control header: length %u for %u interfaces", d[0], d[7]);
                    for (k = 0; k < d[7] && 8u + k < d[0]; k++) {
                        uint8_t f = d[8 + k];
                        CHECK(f < 32u && if_seen[f] == 0, "audio control: collection interface %u comes before "
                              "it or is out of range", f);
                    }
                }
                CHECK(ac_hdr != 0, "audio control: class descriptor before the header");
                ac_sum += d[0];
            } else if (ifd[5] == 1 && ifd[6] == 3) {    /* MIDI streaming */
                if (d[2] == 1) {
                    ms_hdr = d;
                    CHECK(d[0] == 7, "MIDI header: length %u", d[0]);
                } else if (d[2] == 2) {                 /* IN jack */
                    CHECK(d[0] == 6, "MIDI IN jack %u: length %u", d[4], d[0]);
                    CHECK(!jack_dir[d[4]], "MIDI jack ID %u used twice", d[4]);
                    CHECK(d[3] == 1 || d[3] == 2, "MIDI IN jack %u: type %u", d[4], d[3]);
                    jack_type[d[4]] = d[3];
                    jack_dir[d[4]] = 2;
                    if (d[0] == 6 && d[5])
                        check_string(d[5], "iJack");
                } else if (d[2] == 3) {                 /* OUT jack: its sources */
                    uint32_t p = d[5], k;
                    CHECK(d[0] == 7u + 2u * p, "MIDI OUT jack %u: length %u for %u pins", d[4], d[0], p);
                    CHECK(!jack_dir[d[4]], "MIDI jack ID %u used twice", d[4]);
                    CHECK(d[3] == 1 || d[3] == 2, "MIDI OUT jack %u: type %u", d[4], d[3]);
                    for (k = 0; k < p && 7u + 2u * k < d[0]; k++)
                        CHECK(jack_dir[d[6 + 2 * k]] == 2, "MIDI OUT jack %u: source %u is no IN jack (yet)",
                              d[4], d[6 + 2 * k]);
                    jack_type[d[4]] = d[3];
                    jack_dir[d[4]] = 3;
                    if (d[0] == 7u + 2u * p && d[d[0] - 1])
                        check_string(d[d[0] - 1], "iJack");
                }
                CHECK(ms_hdr != 0, "MIDI: class descriptor before the header");
                ms_sum += d[0];
                ms_cs_sum += d[0];
            }
            break;
        case 0x25:                                      /* class-specific endpoint */
            CHECK(ep != 0, "class endpoint descriptor at %u without an endpoint", i);
            if (ifd && ep && ifd[5] == 1 && ifd[6] == 3) {
                uint32_t k, out = !(ep[2] & 0x80u);
                CHECK(d[2] == 1 && d[0] == 4u + d[3], "MIDI endpoint %02X: subtype %u, length %u for %u jacks",
                      ep[2], d[2], d[0], d[3]);
                for (k = 0; k < d[3] && 4u + k < d[0]; k++) {
                    uint8_t j = d[4 + k];
                    CHECK(jack_type[j] == 1 && jack_dir[j] == (out ? 2 : 3), "MIDI endpoint %02X: jack %u is no "
                          "embedded %s jack", ep[2], j, out ? "IN" : "OUT");
                }
                ms_sum += d[0];
            }
            break;
        default:
            break;
        }
    }
    CHECK(eps_left == 0, "last interface: %u endpoint(s) short of bNumEndpoints", eps_left);
    if (ac_hdr)
        CHECK((uint32_t)(ac_hdr[5] | ac_hdr[6] << 8) == ac_sum, "audio control header: wTotalLength %u, its "
              "descriptors are %u", ac_hdr[5] | ac_hdr[6] << 8, ac_sum);
    if (ms_hdr) {
        uint32_t w = (uint32_t)(ms_hdr[5] | ms_hdr[6] << 8);
        CHECK(w == ms_sum || w == ms_cs_sum, "MIDI header: wTotalLength %u, the interface's descriptors are %u "
              "(%u without its endpoints)", w, ms_sum, ms_cs_sum);
    }
    CHECK(c[4] == nif, "bNumInterfaces %u, %u interfaces described", c[4], nif);
    CHECK(ac_first != 0, "no audio control interface: Windows wants one in front of MIDI streaming");
    if (ac_first) {                                     /* the header's collection: streaming interfaces */
        uint32_t k;
        for (k = 0; k < ac_first[7] && 8u + k < ac_first[0]; k++) {
            uint8_t f = ac_first[8 + k];
            CHECK(f < 32u && if_seen[f] && if_class[f] == 1 && (if_sub[f] == 2 || if_sub[f] == 3),
                  "audio control: collection interface %u is no streaming interface", f);
        }
    }
}

int main(void)
{
    uint16_t n;
    const uint8_t *d = desc(0x0100, &n), *l;
    CHECK(d && n == 18 && d[0] == 18 && d[1] == 1, "device descriptor");
    if (d && n == 18) {
        CHECK(d[7] == 8 || d[7] == 16 || d[7] == 32 || d[7] == 64, "bMaxPacketSize0 %u", d[7]);
        CHECK(d[17] == 1, "bNumConfigurations %u", d[17]);
        if (d[14])
            check_string(d[14], "iManufacturer");
        if (d[15])
            check_string(d[15], "iProduct");
        if (d[16])
            check_string(d[16], "iSerialNumber");
    }
    l = desc(0x0300, &n);                               /* the language table: US English */
    CHECK(l && n == 4 && l[0] == 4 && l[1] == 3 && l[2] == 0x09 && l[3] == 0x04, "string 0 (languages)");
    CHECK(!desc(0x03EE, &n), "string 0xEE (Microsoft OS descriptor) answered: Windows would then ask for "
          "vendor descriptors the device does not have");
    check_config();
    if (fails) {
        printf("usbdesc (%s): %d problem(s)\n", WHAT, fails);
        return 1;
    }
    d = desc(0x0302, &n);
    printf("usbdesc (%s): ok, \"", WHAT);
    for (n = 2; d && n + 1u < d[0]; n += 2)
        putchar(d[n] < 0x80u ? d[n] : '?');
    printf("\", %u bytes of configuration\n", (unsigned)sizeof CFG_DESC);
    return 0;
}
