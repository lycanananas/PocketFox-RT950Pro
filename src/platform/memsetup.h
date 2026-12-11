/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* RAM size at start: PocketFox runs only with 224 KB, the memory tool (src/memtool/memtool.c) sets 96 KB back before the
 * original firmware. memsetup_boot(), early in main (before the display): if the processor is not at the size this
 * image needs, write the EOPB0 option byte (src/platform/eopb0.h) and restart.
 *
 * Tries are counted in MCU flash, in the 2 KB sector MEMSETUP_PAGE (the last one below the settings area, outside
 * every program image: ld/rt950_app.ld): each write programs the next half-word to 0x0000 (no erase); the count is
 * the number of 0x0000 half-words at the start. At MEMSETUP_TRIES writes without the size changing it stops and shows
 * memsetup_fail() instead: no restart loop, no wear on the option bytes. The sector is erased when the size is
 * right, and when the error is shown: OK on the error screen (or turning the radio off and on) tries again. */
#ifndef MEMSETUP_H
#define MEMSETUP_H
#include <stdbool.h>

#define MEMSETUP_TRIES 10
#define MEMSETUP_PAGE 0x080EF800u

void memsetup_boot(bool want_big); /* returns only at the wanted size */

/* From the running program (console "ram 96 yes", a test): store a request for the next start, which then sets that
 * size instead of want_big (once; the request is erased). The caller restarts at once: the write itself happens at
 * the start, before anything else runs, so it never meets a transmission or a calibration. False: flash write
 * failed. */
bool memsetup_request(bool big);

/* Stop with an error on the screen (drawn without the scheduler) and on the console. OK restarts the radio (another
 * MEMSETUP_TRIES tries); the power switch still turns it off. */
void memsetup_fail(const char *what, const char *why) __attribute__((noreturn));

#endif
