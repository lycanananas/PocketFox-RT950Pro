/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* RAM size at start: PocketFox runs only with 224 KB, the memory tool (src/memtool.c) sets 96 KB back before the
 * original firmware. memsetup_boot(), early in main (before the display): if the processor is not at the size this
 * image needs, write the EOPB0 option byte (src/eopb0.h) and restart.
 *
 * Tries: a counter in .noinit, a RAM section that a reset keeps and a power-off clears (with a magic word and its
 * inverse, so the random content after power-on reads as 0). Each write adds one; at MEMSETUP_TRIES writes without
 * the size changing it stops and shows memsetup_fail() instead: no restart loop, no wear on the option bytes.
 * Turning the radio off and on clears the counter. */
#ifndef MEMSETUP_H
#define MEMSETUP_H
#include <stdbool.h>

#define MEMSETUP_TRIES 3

void memsetup_boot(bool want_big); /* returns only at the wanted size */

/* Stop with an error on the screen (drawn without the scheduler) and on the console; the power switch still turns
 * the radio off. */
void memsetup_fail(const char *what, const char *why) __attribute__((noreturn));

#endif
