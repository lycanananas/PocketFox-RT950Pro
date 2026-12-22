/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Typing a frequency as digits on the keypad, the same on every screen (HF receiver / CW kHz, FM MHz): 0-9 type,
 * # the point (where the screen allows decimals: frac), * deletes the last one, BACK cancels, OK is done. While it is open every key belongs to it. Tested:
 * tests/numentry_test.c. */
#ifndef NUMENTRY_H
#define NUMENTRY_H
#include <stdbool.h>
#include <stdint.h>

#define NUMENTRY_MAX 8

typedef struct {
    bool on;                   /* typing (perhaps no digit yet) */
    uint8_t max;               /* digits before the point at most */
    uint8_t frac;              /* digits after the point at most; 0: no point (set once by the screen) */
    char d[NUMENTRY_MAX + 8];  /* the digits typed, perhaps a '.' */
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
uint32_t ne_value(const numentry_t *n); /* the digits before the point as a number */
bool ne_dot(const numentry_t *n);       /* a point was typed */
/* the number times 10^frac: 14074.5 with frac 2 is 1407450 (digits past frac cut) */
uint32_t ne_scaled(const numentry_t *n, int frac);

#endif
