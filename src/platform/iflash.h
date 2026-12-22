/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The MCU's own flash, written by the running program: settings (core/app.c), FM memories (apps/fm/fmmem.c) and the
 * QSO log (services/qlog/qlog.c), all in bank 2 (README: the flash map). One lock for every write: a task that
 * unlocks the flash controller must not be preempted by another one doing the same, and those pages are also read
 * under it (reading bank 2 while one of its sectors is erased can stop the CPU). The RAM size counter
 * (platform/memsetup.c) writes before the scheduler and needs no lock. */
#ifndef IFLASH_H
#define IFLASH_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void iflash_init(void); /* the lock; before any task writes (main) */

/* The lock (no-ops before iflash_init). Every iflash_* below expects it held. */
void flash_write_begin(void);
void flash_write_end(void);

/* Erase the 2 KB sector at addr and write len bytes there (whole words); true when it reads back as written. */
bool iflash_page_write(uint32_t addr, const void *data, size_t len);

/* Write len bytes (whole words) at addr, no erase (the place is blank, or only 0 goes over written bits); true when
 * it reads back as written. */
bool iflash_words_write(uint32_t addr, const void *data, size_t len);

bool iflash_sector_erase(uint32_t addr); /* the 2 KB sector holding addr */

#endif
