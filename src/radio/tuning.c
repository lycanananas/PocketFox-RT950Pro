/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "tuning.h"

uint32_t step_tune(uint32_t hz, uint32_t st, int d, uint32_t lo, uint32_t hi, bool wrap)
{
    int64_t f = hz, r = st ? f % st : 0;
    if (r && d) {
        f -= r; /* off the grid: the first step lands on it */
        if (d > 0) {
            f += st;
            d--;
        } else {
            d++;
        }
    }
    f += (int64_t)d * st;
    if (f < lo) {
        f = wrap && st ? (int64_t)(hi / st * st) : lo;
    } else if (f > hi) {
        f = wrap && st ? (int64_t)((lo + st - 1u) / st * st) : hi;
    }
    return (uint32_t)f;
}

int band_next(int n, int in, uint32_t hz, int d, band_edges_fn edges, const void *ctx)
{
    if (in >= 0) {
        return (in + (d > 0 ? 1 : n - 1)) % n;
    }
    uint32_t lo, hi;
    if (d > 0) {
        for (int i = 0; i < n; i++) {
            edges(i, &lo, &hi, ctx);
            if (lo > hz) {
                return i;
            }
        }
        return 0;
    }
    for (int i = n - 1; i >= 0; i--) {
        edges(i, &lo, &hi, ctx);
        if (hi < hz) {
            return i;
        }
    }
    return n - 1;
}
