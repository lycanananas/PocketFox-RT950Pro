/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* RAM size at start: PocketFox runs only with 224 KB, the memory tool (src/memtool.c) sets 96 KB back before the
 * original firmware. memsetup_boot(), early in main (before the display): if the processor is not at the size this
 * image needs, write the EOPB0 option byte (src/eopb0.h) and restart. One write per power-on: a marker in .noinit
 * (kept by a reset, not by a power-off) stops a restart loop; then it stops with a fault message instead. */
#ifndef MEMSETUP_H
#define MEMSETUP_H
#include <stdbool.h>

void memsetup_boot(bool want_big); /* returns only at the wanted size */

#endif
