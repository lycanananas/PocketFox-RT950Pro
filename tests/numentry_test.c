/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Typing a frequency (src/ui/numentry.c): a digit 1-9 opens, 0 does not; * deletes, BACK cancels, OK is done; the
 * digits stop at the most; opened empty (CW's 0), a non-digit cancels.
 *
 * run.sh: deps tests/host/rtos.c
 */
#include "keys.h"
#include "numentry.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                                       \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

int main(void)
{
    numentry_t n = {0};
    CHECK(ne_key(&n, K_0, 5) == NE_NOT_MINE && !n.on);
    CHECK(ne_key(&n, K_UP, 5) == NE_NOT_MINE && !n.on);
    CHECK(ne_key(&n, K_1, 5) == NE_TYPED && n.on && !strcmp(n.d, "1"));
    for (int k = 0; k < 6; k++) {
        ne_key(&n, K_4, 5);
    }
    CHECK(!strcmp(n.d, "14444") && ne_len(&n) == 5); /* the most */
    CHECK(ne_key(&n, K_STAR, 5) == NE_TYPED && !strcmp(n.d, "1444"));
    CHECK(ne_key(&n, K_UP, 5) == NE_TYPED && n.on); /* open: every key is its own */
    CHECK(ne_key(&n, K_MENU, 5) == NE_DONE && ne_value(&n) == 1444u);
    ne_close(&n);
    CHECK(!n.on && ne_len(&n) == 0);
    ne_key(&n, K_2, 5);
    CHECK(ne_key(&n, K_BACK, 5) == NE_CANCEL && !n.on);
    /* opened empty (CW: 0 starts typing): a leading 0 ignored, a non-digit cancels */
    ne_open(&n, 6);
    CHECK(ne_key(&n, K_0, 6) == NE_TYPED && ne_len(&n) == 0 && n.on);
    CHECK(ne_key(&n, K_STAR, 6) == NE_CANCEL && !n.on);
    ne_open(&n, 6);
    const int keys[] = {K_1, K_4, K_4, K_0, K_5, K_0};
    for (int k = 0; k < 6; k++) {
        ne_key(&n, keys[k], 6);
    }
    CHECK(ne_value(&n) == 144050u);
    /* the point (#): only where the screen allows decimals, once, after a digit; digits after it up to frac */
    numentry_t p = {.frac = 2};
    CHECK(ne_key(&p, K_HASH, 5) == NE_NOT_MINE && !p.on);
    for (int k = 0; k < 5; k++) {
        ne_key(&p, (int[]){K_1, K_4, K_0, K_7, K_4}[k], 5);
    }
    ne_key(&p, K_HASH, 5);
    ne_key(&p, K_HASH, 5);
    ne_key(&p, K_2, 5);
    ne_key(&p, K_5, 5);
    ne_key(&p, K_9, 5); /* past frac: not taken */
    CHECK(!strcmp(p.d, "14074.25") && ne_dot(&p) && ne_value(&p) == 14074u && ne_scaled(&p, 2) == 1407425u);
    ne_key(&p, K_STAR, 5);
    CHECK(!strcmp(p.d, "14074.2") && ne_scaled(&p, 2) == 1407420u && ne_scaled(&p, 0) == 14074u);
    ne_key(&p, K_STAR, 5);
    ne_key(&p, K_STAR, 5);
    CHECK(!strcmp(p.d, "14074") && !ne_dot(&p) && ne_scaled(&p, 2) == 1407400u);
    numentry_t q = {0};
    ne_key(&q, K_1, 5);
    CHECK(ne_key(&q, K_HASH, 5) == NE_TYPED && !strcmp(q.d, "1")); /* no point here */
    numentry_t f = {.frac = 5};
    for (int k = 0; k < 6; k++) {
        ne_key(&f, (int[]){K_1, K_4, K_5, K_HASH, K_2, K_5}[k], 7);
    }
    CHECK(ne_scaled(&f, 5) * 10u == 145250000u);

    printf("numentry: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
