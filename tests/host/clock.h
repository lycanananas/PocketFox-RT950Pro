/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host stand-in for src/platform/clock.h: no cycle counter (profiling figures read 0). */
#ifndef CLOCK_H
#define CLOCK_H
#include <stdint.h>
#define SYSCLK_HZ 240000000u
#define TMR_HZ    240000000u
static inline uint32_t clock_cycles(void) { return 0; }
#endif
