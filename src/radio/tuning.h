/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Tuning steps and band stepping, one way for every receiver (HF receiver, CW, FM). No dependencies; tested:
 * tests/tuning_test.c. */
#ifndef TUNING_H
#define TUNING_H
#include <stdbool.h>
#include <stdint.h>

/* hz moved d steps of st: off the grid the first step lands on it. Outside lo..hi: held at the edge, or (wrap) round
 * to the other end's first step inside. */
uint32_t step_tune(uint32_t hz, uint32_t st, int d, uint32_t lo, uint32_t hi, bool wrap);

/* Bands 0..n-1 in frequency order, band i from lo to hi (edges(i, ...)). The band after (d > 0) or before (d < 0):
 * from band `in` (the one hz is in, -1 none), round; between bands the next one above or below hz. */
typedef void (*band_edges_fn)(int i, uint32_t *lo, uint32_t *hi, const void *ctx);
int band_next(int n, int in, uint32_t hz, int d, band_edges_fn edges, const void *ctx);

#endif
