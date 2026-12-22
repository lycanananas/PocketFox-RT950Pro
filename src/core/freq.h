/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* A frequency as text, one way for the whole firmware (screens, console, log). Tested: tests/freq_test.c. */
#ifndef FREQ_H
#define FREQ_H
#include <stddef.h>
#include <stdint.h>

/* hz in MHz with dec decimals (3: kHz, 4: 100 Hz, 6: Hz; the rest cut, not rounded), or dec 0: as many as show it
 * exactly, at least 3 ("145.500", "145.50625"). Returns b. */
const char *freq_mhz(uint32_t hz, int dec, char *b, size_t n);

#endif
