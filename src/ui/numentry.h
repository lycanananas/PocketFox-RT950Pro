/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Typing a frequency as digits on the keypad, the same on every screen (HF receiver / CW kHz, FM MHz): 0-9 type,
 * * deletes the last digit, BACK cancels, OK is done. While it is open every key belongs to it. Tested:
 * tests/numentry_test.c. */
#ifndef NUMENTRY_H
#define NUMENTRY_H
#include <stdbool.h>
#include <stdint.h>

#define NUMENTRY_MAX 8

typedef struct {
    bool on;                   /* typing (perhaps no digit yet) */
    uint8_t max;               /* digits at most */
    char d[NUMENTRY_MAX + 1];  /* the digits typed */
} numentry_t;

typedef enum {
    NE_NOT_MINE = 0, /* closed and not a digit 1-9: the screen's own key */
    NE_TYPED,        /* taken (a digit, a delete, or ignored while open) */
    NE_DONE,         /* OK: the digits stand (ne_value), then ne_close */
    NE_CANCEL,       /* BACK, or a non-digit before the first digit: closed */
} ne_result_t;

void ne_open(numentry_t *n, int max);   /* open with no digit yet (CW: 0 starts typing) */
void ne_close(numentry_t *n);
/* key: a key_t (keys.h). Closed: a digit 1-9 opens it (max digits) and is the first one. */
ne_result_t ne_key(numentry_t *n, int key, int max);
int ne_len(const numentry_t *n);
uint32_t ne_value(const numentry_t *n); /* the digits as a number */

#endif
