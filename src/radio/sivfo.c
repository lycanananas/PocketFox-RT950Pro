/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Smooth SSB tuning of the Si4732 (sivfo.h). */
#include "sivfo.h"

bool sivfo_set(sivfo_t *v, int32_t z)
{
    int32_t want = z + v->rit;
    int32_t bfo = v->khz * 1000 - want;
    if (v->khz && bfo >= -SIVFO_WINDOW_HZ && bfo <= SIVFO_WINDOW_HZ) {
        v->bfo = bfo;
        return false;
    }
    const int32_t g = SIVFO_GRID_KHZ * 1000;
    v->khz = (want + g / 2) / g * SIVFO_GRID_KHZ; /* the nearest grid point: |BFO| <= g / 2 */
    v->bfo = v->khz * 1000 - want;
    return true;
}

int sivfo_grid_index(int32_t khz)
{
    if (khz % SIVFO_GRID_KHZ) {
        return -1;
    }
    int i = (int)(khz / SIVFO_GRID_KHZ) - SIVFO_GRID_LO;
    return i >= 0 && i < SIVFO_GRID_N ? i : -1;
}

int32_t sivfo_bfo_cmd(const sivfo_t *v, const int16_t *table)
{
    int i = sivfo_grid_index(v->khz);
    if (!table || i < 0 || table[i] == SIVFO_UNKNOWN) {
        return v->bfo;
    }
    return v->bfo - table[i]; /* heard too low by c: a smaller BFO raises what it hears */
}
