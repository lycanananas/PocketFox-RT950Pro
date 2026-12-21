/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host test of src/radio/bandplan.c (tests/run.sh). */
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
    printf("bandplan: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
