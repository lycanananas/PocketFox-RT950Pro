/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host test of src/radio/sivfo.c (tests/run.sh): no jump in the frequency heard, few kHz retunes. */
#include "sivfo.h"
#include <stdio.h>

static int fails;
#define CHECK(c)                                                                                                   \
    do {                                                                                                           \
        if (!(c)) {                                                                                                \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                    \
            fails++;                                                                                               \
        }                                                                                                          \
    } while (0)

static int sweep(sivfo_t *v, int32_t from, int32_t to, int32_t step)
{
    int retunes = 0;
    for (int32_t z = from; step > 0 ? z <= to : z >= to; z += step) {
        retunes += sivfo_set(v, z);
        if (sivfo_heard(v) != z + v->rit || v->bfo < -SIVFO_WINDOW_HZ || v->bfo > SIVFO_WINDOW_HZ) {
            printf("FAIL at %ld Hz: heard %ld bfo %ld\n", (long)z, (long)sivfo_heard(v), (long)v->bfo);
            fails++;
            break;
        }
    }
    return retunes;
}

int main(void)
{
    sivfo_t v = {0};
    /* first tune: full */
    CHECK(sivfo_set(&v, 28074000) && v.khz == 28084 && v.bfo == 10000); /* the nearest grid point */
    /* 1 MHz up in 10 Hz knob steps: one retune per grid step (28 kHz) */
    int r = sweep(&v, 28074000, 29074000, 10);
    CHECK(r >= 34 && r <= 37);
    CHECK(v.khz % SIVFO_GRID_KHZ == 0);
    /* and back down */
    r = sweep(&v, 29074000, 28074000, -10);
    CHECK(r >= 34 && r <= 37);
    /* wiggling +-2 kHz around a retune point retunes at most once */
    sivfo_t w = {0};
    sivfo_set(&w, 7074000);
    sweep(&w, 7074000, 7100001, 1);   /* just past the edge: retuned */
    r = 0;
    for (int i = 0; i < 50; i++) {
        r += sweep(&w, 7098000, 7102000, 100);
        r += sweep(&w, 7102000, 7098000, -100);
    }
    CHECK(r == 0);
    /* RIT: heard moves, the kHz stays */
    sivfo_t t = {0};
    sivfo_set(&t, 14074000);
    t.rit = 500;
    CHECK(!sivfo_set(&t, 14074000) && sivfo_heard(&t) == 14074500);
    t.rit = -5000;
    CHECK(!sivfo_set(&t, 14074000));
    t.rit = 0;
    /* a big jump (band change): one retune */
    CHECK(sivfo_set(&t, 21074000) && t.khz == 21084);
    /* 1 Hz steps over 100 kHz: never a jump */
    sweep(&t, 21074000, 21174000, 1);
    /* the grid table */
    CHECK(sivfo_grid_index(18010) == -1 && sivfo_grid_index(17948) == -1 && sivfo_grid_index(30016) == -1);
    CHECK(sivfo_grid_index(28084) == 28084 / 28 - SIVFO_GRID_LO);
    {
        static int16_t tab[SIVFO_GRID_N];
        for (int i = 0; i < SIVFO_GRID_N; i++) {
            tab[i] = SIVFO_UNKNOWN;
        }
        sivfo_t g = {0};
        sivfo_set(&g, 28074000);
        CHECK(sivfo_bfo_cmd(&g, tab) == g.bfo && sivfo_bfo_cmd(&g, NULL) == g.bfo);
        tab[sivfo_grid_index(g.khz)] = 120; /* hears 120 Hz too low */
        CHECK(sivfo_bfo_cmd(&g, tab) == g.bfo - 120);
        CHECK(sivfo_bfo_cmd(&g, tab) >= -16383 + 150 && sivfo_bfo_cmd(&g, tab) <= 16383 - 150);
    }
    printf("sivfo: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
