/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* CW keyer timing: text to key-down / key-up periods (PARIS: a dit is 1200 / WPM ms). Letters, digits, the usual
 * punctuation and prosigns written <AR>, <SK>, <BT>, <KN>. No dependencies (tests/cwkey_test.c). */
#ifndef CWKEY_H
#define CWKEY_H
#include <stdbool.h>
#include <stdint.h>

#define CW_WPM_MIN    5
#define CW_WPM_MAX    40
#define CW_WEIGHT_MIN 30 /* key-down share of a dit plus its gap, %: 50 is the standard */
#define CW_WEIGHT_MAX 70

/* The dots and dashes of c (".-"), or NULL when it has none (a space is not a character). */
const char *cw_code(char c);

/* One period: key down (on) or up, ms. */
typedef void (*cw_put_t)(void *ctx, bool on, uint32_t ms);

/* Calls put for every period of text at wpm and weight (clamped to their ranges), from the first key-down to the
 * last key-up gap (one element space after the last element). Characters with no code are skipped; spaces make
 * word gaps (several count once). Returns the total ms. put may be NULL (only the length). */
uint32_t cw_text(const char *text, int wpm, int weight, cw_put_t put, void *ctx);

#endif
