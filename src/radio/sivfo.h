/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Smooth SSB tuning of the Si4732: the chip's kHz stays put and only the BFO moves (one property write, no audio
 * break), until the BFO would leave its window; then the kHz moves to the nearest point of a fixed grid (every
 * SIVFO_GRID_KHZ) and the BFO takes the rest. The chip misses every kHz by its own error (a synthesiser grid,
 * agent-docs/si4732-khz-grid.md); on the fixed grid each frequency always uses the same kHz, so that error can be
 * measured once per grid point and taken off the BFO (sivfo_grid_*). RIT: a receive-only offset.
 * No dependencies: the radio task turns the result into si_* calls; tests/sivfo_test.c checks it on the PC. */
#ifndef SIVFO_H
#define SIVFO_H
#include <stdbool.h>
#include <stdint.h>

#define SIVFO_WINDOW_HZ 16000 /* |BFO| at most this before the kHz moves: the chip takes +-16383, the drift trim +-150 */
#define SIVFO_GRID_KHZ  28    /* the kHz is a multiple of this: |BFO| <= 14 kHz after a move, 2 kHz of hysteresis */
#define SIVFO_CORR_MAX  700   /* Hz: a grid correction must stay inside the window margin (16383 - 16000 - 150 + ...) */

/* Grid corrections for 18-30 MHz (the band where the BK4829 can measure them), Hz the chip hears too low at each
 * grid point; SIVFO_UNKNOWN where not measured. */
#define SIVFO_GRID_LO   (18000 / SIVFO_GRID_KHZ)
#define SIVFO_GRID_N    (30000 / SIVFO_GRID_KHZ - SIVFO_GRID_LO + 1)
#define SIVFO_UNKNOWN   (-32768)

typedef struct {
    int32_t khz;   /* the chip's tuned kHz (0: not tuned yet) */
    int32_t bfo;   /* Hz; the chip hears khz * 1000 - bfo */
    int32_t rit;   /* Hz, receive only */
} sivfo_t;

/* Tune to zero-beat z Hz (after the clock correction) plus the RIT. True when the kHz changed: the caller sends a
 * full tune (si_tune); false: only the BFO (si_bfo). */
bool sivfo_set(sivfo_t *v, int32_t z);
/* Index of grid point khz in a table of SIVFO_GRID_N, or -1 (not a grid point, or outside 18-30 MHz). */
int sivfo_grid_index(int32_t khz);
/* The BFO to send: v->bfo less the grid point's correction (table: SIVFO_GRID_N entries, or NULL). */
int32_t sivfo_bfo_cmd(const sivfo_t *v, const int16_t *table);
/* The zero-beat the chip hears now. */
static inline int32_t sivfo_heard(const sivfo_t *v) { return v->khz * 1000 - v->bfo; }

#endif
