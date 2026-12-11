/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Memory setup: the screen, keys and console that set the processor's RAM size (EOPB0 option byte, src/eopb0.h)
 * and nothing else. Runs instead of the program:
 * - PocketFox, started with 96 KB (it runs only with 224 KB): memsetup_run(true) switches to 224 KB and restarts.
 * - The memory tool (src/memtool.c), before the original firmware: memsetup_run(false) sets 96 KB back.
 *
 * With the battery at 7.10 V or more it switches by itself. Below that it shows a warning (connect the charger, or
 * charge the battery) and switches by itself once the battery reads 7.10 V; the user may also switch anyway after
 * a second question (at their own risk). One write per power-on: if the size did not change after the restart, it
 * says so instead of writing again (no restart loop). It keys nothing: no radio chip is set up.
 *
 * Console (115200 Bd, the PocketFox protocol): get (fw=...), sram (state, one line starting with "sram"),
 * sram force (switch now whatever the battery), reboot (into the bootloader window). */
#ifndef MEMSETUP_H
#define MEMSETUP_H
#include <stdbool.h>

/* want_big: the size this image needs. ram2_bad: 224 KB is selected but RAM2 failed its test (PocketFox cannot
 * run; nothing to switch). Never returns. */
void memsetup_run(bool want_big, bool ram2_bad) __attribute__((noreturn));

#endif
