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
    CHECK(sivfo_set(&v, 28074000) && v.khz == 28074 && v.bfo == 0);
    /* 1 MHz up in 10 Hz knob steps: about one retune per 10 kHz */
    int r = sweep(&v, 28074000, 29074000, 10);
    CHECK(r >= 90 && r <= 101);
    /* and back down */
    r = sweep(&v, 29074000, 28074000, -10);
    CHECK(r >= 90 && r <= 101);
    /* wiggling +-2 kHz around a retune point retunes at most once */
    sivfo_t w = {0};
    sivfo_set(&w, 7074000);
    sweep(&w, 7074000, 7084001, 1);   /* just past the edge: retuned */
    r = 0;
    for (int i = 0; i < 50; i++) {
        r += sweep(&w, 7082000, 7086000, 100);
        r += sweep(&w, 7086000, 7082000, -100);
    }
    CHECK(r == 0);
    /* RIT: heard moves, the kHz stays */
    sivfo_t t = {0};
    sivfo_set(&t, 14074000);
    t.rit = 500;
    CHECK(!sivfo_set(&t, 14074000) && sivfo_heard(&t) == 14074500);
    t.rit = -9999;
    CHECK(!sivfo_set(&t, 14074000));
    t.rit = 0;
    /* a big jump (band change): one retune */
    CHECK(sivfo_set(&t, 21074000) && t.khz == 21074);
    /* 1 Hz steps over 100 kHz: never a jump */
    sweep(&t, 21074000, 21174000, 1);
    printf("sivfo: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
