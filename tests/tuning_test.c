/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Tuning steps and band stepping (src/radio/tuning.c): off-grid first step onto the grid, edges held or round, the
 * band from the one in, between bands the next above / below, round at both ends. */
#include "tuning.h"
#include <stdio.h>

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                       \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

static const uint32_t lo[3] = {1000, 5000, 9000}, hi[3] = {2000, 6000, 9500};
static void edges(int i, uint32_t *l, uint32_t *h, const void *ctx)
{
    (void)ctx;
    *l = lo[i];
    *h = hi[i];
}

int main(void)
{
    CHECK(step_tune(14074030, 100, 1, 0, 30000000, false) == 14074100);
    CHECK(step_tune(14074030, 100, -1, 0, 30000000, false) == 14074000);
    CHECK(step_tune(14074030, 100, 0, 0, 30000000, false) == 14074030);
    CHECK(step_tune(1000, 9000, -1, 150000, 30000000, false) == 150000);
    CHECK(step_tune(29999000, 1000, 5, 150000, 30000000, false) == 30000000);
    CHECK(step_tune(174000000, 12500, 1, 136000000, 174000000, true) == 136000000);
    CHECK(step_tune(136000000, 12500, -1, 136000000, 174000000, true) == 174000000);
    CHECK(step_tune(28000000, 25000, -1, 28000000, 29700000, true) == 29700000);

    CHECK(band_next(3, 0, 1500, 1, edges, NULL) == 1 && band_next(3, 0, 1500, -1, edges, NULL) == 2);
    CHECK(band_next(3, 2, 9200, 1, edges, NULL) == 0);
    CHECK(band_next(3, -1, 3000, 1, edges, NULL) == 1 && band_next(3, -1, 3000, -1, edges, NULL) == 0);
    CHECK(band_next(3, -1, 9999, 1, edges, NULL) == 0 && band_next(3, -1, 500, -1, edges, NULL) == 2);
    printf("tuning: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
