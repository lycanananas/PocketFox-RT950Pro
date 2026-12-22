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
    printf("numentry: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
