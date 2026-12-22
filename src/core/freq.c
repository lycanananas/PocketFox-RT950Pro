/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "freq.h"
#include <stdio.h>

const char *freq_mhz(uint32_t hz, int dec, char *b, size_t n)
{
    if (dec <= 0) {
        dec = hz % 1000u == 0 ? 3 : hz % 100u == 0 ? 4 : hz % 10u == 0 ? 5 : 6;
    }
    dec = dec > 6 ? 6 : dec;
    uint32_t div = 1;
    for (int i = dec; i < 6; i++) {
        div *= 10u;
    }
    snprintf(b, n, "%lu.%0*lu", (unsigned long)(hz / 1000000u), dec, (unsigned long)(hz % 1000000u / div));
    return b;
}
