/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Smooth SSB tuning of the Si4732: the chip's kHz stays put and only the BFO moves (one property write, no audio
 * break), until the BFO would leave its window; then the kHz moves to the nearest one and the BFO takes the rest, so
 * the frequency heard is the same either way (no jump). RIT: a receive-only offset.
 * No dependencies: the radio task turns the result into si_* calls; tests/sivfo_test.c checks it on the PC. */
#ifndef SIVFO_H
#define SIVFO_H
#include <stdbool.h>
#include <stdint.h>

#define SIVFO_WINDOW_HZ 16000 /* |BFO| at most this before the kHz moves: the chip takes +-16383, the drift trim +-150 */

typedef struct {
    int32_t khz;   /* the chip's tuned kHz (0: not tuned yet) */
    int32_t bfo;   /* Hz; the chip hears khz * 1000 - bfo */
    int32_t rit;   /* Hz, receive only */
} sivfo_t;

/* Tune to zero-beat z Hz (after the clock correction) plus the RIT. True when the kHz changed: the caller sends a
 * full tune (si_tune); false: only the BFO (si_bfo). */
bool sivfo_set(sivfo_t *v, int32_t z);
/* The zero-beat the chip hears now. */
static inline int32_t sivfo_heard(const sivfo_t *v) { return v->khz * 1000 - v->bfo; }

#endif
