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

/* Paddle keyer, stepped every 1 ms with the paddles' state (CWP_DIT | CWP_DAH). Iambic: a squeeze alternates dit
 * and dah; the other paddle pressed during an element is remembered and sent next. Mode B keeps that memory when
 * both paddles are let go during the element (one more element after a squeeze), mode A forgets it. Ultimatic: a
 * squeeze sends the paddle pressed last, repeated, while both are held. Bug (semi-automatic): the dit paddle sends
 * dits, the dah paddle keys straight for as long as it is held. Straight: the key follows either contact. Mode
 * numbers as cw_keyer_t (app.h). */
#define CWP_DIT 1u
#define CWP_DAH 2u
enum { CWP_IAMBIC_B = 1, CWP_IAMBIC_A = 2, CWP_STRAIGHT = 3, CWP_ULTIMATIC = 4, CWP_BUG = 5 };
typedef struct {
    uint8_t mode;
    uint16_t dit_on, dah_on, gap; /* ms */
    uint8_t elem;                 /* being sent: CWP_DIT, CWP_DAH; 0 none */
    uint8_t last;                 /* the last element sent */
    uint8_t mem;                  /* the element remembered for next */
    bool on;                      /* key down */
    uint16_t left;                /* ms left of this key-down or gap */
    uint8_t held;                 /* the paddles a tick ago (Ultimatic: which came last) */
    uint8_t newest;               /* Ultimatic: the paddle pressed last */
} cwp_t;
void cwp_init(cwp_t *k, int mode, int wpm, int weight);
bool cwp_tick(cwp_t *k, unsigned paddles); /* one ms; true: key down */
bool cwp_idle(const cwp_t *k);             /* no element under way (key up, no gap) */

#endif
