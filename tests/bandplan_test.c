/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host test of src/radio/bandplan.c (tests/run.sh).
 *
 * run.sh: deps src/radio/tuning.c
 */
#include "bandplan.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c)                                                                                                   \
    do {                                                                                                           \
        if (!(c)) {                                                                                                \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                    \
            fails++;                                                                                               \
        }                                                                                                          \
    } while (0)

/* The transmit check before the band plan (0.9.5), for the region 1 comparison. */
static int old_ham(uint32_t hz)
{
    return (hz >= 18068000u && hz <= 18168000u) || (hz >= 21000000u && hz <= 21450000u) ||
           (hz >= 24890000u && hz <= 24990000u) || (hz >= 28000000u && hz <= 29700000u);
}

int main(void)
{
    /* region 1: the same answer as before, every kHz and every band edge +-1 Hz */
    for (uint32_t hz = 0; hz <= 31000000u; hz += 1000u) {
        for (int d = -1; d <= 1; d++) {
            uint32_t f = hz + (uint32_t)d;
            if (bandplan_tx_ok(f, f, REGION_1) != (old_ham(f) != 0)) {
                printf("FAIL R1 differs at %lu Hz\n", (unsigned long)f);
                fails++;
            }
        }
    }
    /* CB never, in any region, also a span that only touches it */
    for (int r = 0; r < REGIONS; r++) {
        CHECK(!bandplan_tx_ok(27185000u, 27188000u, (region_t)r));
        CHECK(!bandplan_tx_ok(27999000u, 28000500u, (region_t)r));
    }
    CHECK(bandplan_cb(26000000u, 26000000u) && bandplan_cb(27999999u, 27999999u));
    CHECK(!bandplan_cb(25999999u, 25999999u) && !bandplan_cb(28000000u, 28000000u));
    /* a span must stay inside one band */
    CHECK(bandplan_tx_ok(28074200u, 28077000u, REGION_1));
    CHECK(!bandplan_tx_ok(29699000u, 29701000u, REGION_1));
    CHECK(!bandplan_tx_ok(18067900u, 18068100u, REGION_1));
    CHECK(!bandplan_tx_ok(28075000u, 28074000u, REGION_1)); /* lo > hi */
    /* bands not keyed yet: receive only */
    CHECK(!bandplan_tx_ok(14074200u, 14077000u, REGION_1));
    /* 2 m / 70 cm (measured 2026-12-21), inside the region's band */
    CHECK(bandplan_tx_ok(144174200u, 144177000u, REGION_1));
    CHECK(bandplan_tx_ok(432174200u, 432177000u, REGION_1));
    CHECK(!bandplan_tx_ok(147000000u, 147010000u, REGION_1) && bandplan_tx_ok(147000000u, 147010000u, REGION_2));
    CHECK(!bandplan_tx_ok(145990000u, 146010000u, REGION_1));
    /* region edges */
    CHECK(bandplan_find(7250000u, REGION_1) < 0 && bandplan_find(7250000u, REGION_2) == HB_40M);
    CHECK(bandplan_find(147000000u, REGION_1) < 0 && bandplan_find(147000000u, REGION_2) == HB_2M);
    CHECK(bandplan_find(1805000u, REGION_1) < 0 && bandplan_find(1805000u, REGION_3) == HB_160M);
    CHECK(bandplan_find(5000000u, (region_t)REGIONS) < 0);
    /* names for logs, any region */
    CHECK(bandplan_name(7250000u) && !strcmp(bandplan_name(7250000u), "40m"));
    CHECK(bandplan_name(432174000u) && !strcmp(bandplan_name(432174000u), "70cm"));
    CHECK(bandplan_name(27185000u) == NULL);
    /* every common frequency: a 3 kHz passband inside its band in region 1 */
    for (int i = 0; i < dig_freqs_n; i++) {
        const dig_freq_t *f = &dig_freqs[i];
        if (bandplan_find(f->dial, REGION_1) != f->band || bandplan_find(f->dial + 3000u, REGION_1) != f->band) {
            printf("FAIL dig_freqs[%d] %lu Hz not in %s\n", i, (unsigned long)f->dial, ham_bands[f->band].name);
            fails++;
        }
    }
    /* the CW app's HF bands: every CW start inside its band in every region, 6 m and up not HF */
    for (int r = 0; r < REGIONS; r++) {
        for (int b = 0; b < HAM_BANDS; b++) {
            uint32_t f = bandplan_cw_start(b, (region_t)r);
            CHECK(b == HB_6M ? f == 0 && bandplan_cw_find(50100000u, (region_t)r) < 0 : bandplan_cw_find(f, (region_t)r) == b);
        }
    }
    CHECK(bandplan_cw_find(50100000u, REGION_1) < 0 && bandplan_cw_find(145000000u, REGION_1) == HB_2M);
    CHECK(bandplan_cw_start(HB_2M, REGION_1) == 144050000u && bandplan_cw_start(HB_70CM, REGION_2) == 432050000u);
    CHECK(bandplan_cw_next(28030000u, 1, REGION_1) == HB_2M && bandplan_cw_next(144050000u, 1, REGION_1) == HB_70CM);
    CHECK(bandplan_cw_next(432050000u, 1, REGION_1) == HB_160M && bandplan_cw_next(1830000u, -1, REGION_1) == HB_70CM);
    CHECK(bandplan_cw_next(50100000u, 1, REGION_1) == HB_2M && bandplan_cw_next(50100000u, -1, REGION_1) == HB_10M);
    CHECK(bandplan_cw_tune(144050000u, 143990000u, -1, REGION_1) == 144000000u);
    CHECK(bandplan_cw_tune(432050000u, 0, 0, REGION_1) == 432050000u && bandplan_cw_find(425000000u, REGION_1) < 0);
    CHECK(bandplan_cw_find(27185000u, REGION_1) < 0 && bandplan_cw_find(9600000u, REGION_1) < 0);
    CHECK(bandplan_cw_start(HB_40M, REGION_1) == 7020000u && bandplan_cw_start(HB_160M, REGION_1) == 1830000u);
    /* next / previous: in a band, between bands (CB, broadcast), wrapping 10 m <-> 160 m */
    CHECK(bandplan_cw_next(7020000u, 1, REGION_1) == HB_30M && bandplan_cw_next(7020000u, -1, REGION_1) == HB_60M);
    CHECK(bandplan_cw_next(28030000u, -1, REGION_1) == HB_12M);
    CHECK(bandplan_cw_next(27185000u, 1, REGION_1) == HB_10M && bandplan_cw_next(27185000u, -1, REGION_1) == HB_12M);
    CHECK(bandplan_cw_next(9600000u, 1, REGION_1) == HB_30M && bandplan_cw_next(500000u, -1, REGION_1) == HB_70CM);
    CHECK(bandplan_cw_next(3900000u, 1, REGION_1) == HB_60M); /* 80 m ends at 3.8 MHz in region 1 */
    CHECK(bandplan_cw_find(3900000u, REGION_2) == HB_80M);
    /* held at the edges */
    CHECK(bandplan_clamp(6990000u, HB_40M, REGION_1) == 7000000u && bandplan_clamp(7250000u, HB_40M, REGION_1) == 7200000u);
    CHECK(bandplan_clamp(7250000u, HB_40M, REGION_2) == 7250000u);
    /* the CW app's rule: held inside its band, the whole band; from outside, a band's CW segment (10 m with no direction) */
    CHECK(bandplan_cw_tune(28500000u, 29800000u, 1, REGION_1) == 29700000u);
    CHECK(bandplan_cw_tune(28050000u, 28300000u, 1, REGION_1) == 28300000u);
    CHECK(bandplan_cw_tune(28050000u, 0, 0, REGION_1) == 28050000u);
    CHECK(bandplan_cw_tune(0, 0, 0, REGION_1) == 28030000u && bandplan_cw_tune(27185000u, 0, 0, REGION_1) == 28030000u);
    CHECK(bandplan_cw_tune(7250000u, 7251000u, 1, REGION_1) == bandplan_cw_start(HB_30M, REGION_1));
    CHECK(bandplan_cw_tune(7250000u, 7249000u, -1, REGION_1) == 7020000u);
    printf("bandplan: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
