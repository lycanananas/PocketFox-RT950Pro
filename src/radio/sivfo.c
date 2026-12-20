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
    v->khz = (want + 500) / 1000; /* the nearest kHz: the full window on both sides again */
    v->bfo = v->khz * 1000 - want;
    return true;
}
