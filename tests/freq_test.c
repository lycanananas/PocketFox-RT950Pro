/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* One way to write a frequency (src/core/freq.c): fixed decimals cut, not rounded; automatic as few as exact. */
#include "freq.h"
#include <stdio.h>
#include <string.h>

static int fails;
static void eq(uint32_t hz, int dec, const char *want)
{
    char b[16];
    if (strcmp(freq_mhz(hz, dec, b, sizeof b), want)) {
        printf("FAIL %lu %d: %s, want %s\n", (unsigned long)hz, dec, b, want);
        fails++;
    }
}

int main(void)
{
    eq(14074000u, 3, "14.074");
    eq(7074000u, 3, "7.074");
    eq(28074600u, 3, "28.074");
    eq(28124600u, 4, "28.1246");
    eq(28075123u, 6, "28.075123");
    eq(145500000u, 0, "145.500");
    eq(145506250u, 0, "145.50625");
    eq(145512500u, 0, "145.5125");
    eq(432174001u, 0, "432.174001");
    eq(0u, 3, "0.000");
    printf("freq: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
