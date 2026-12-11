/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* SRAM size: 96 KB (default) or 224 KB, chosen by the EOPB0 option byte (bit 0 = 0: 224 KB), read at reset.
 *
 * eopb0_set() is the only code that writes the MCU's user system data (AGENTS.md, "Hardware safety"): it erases
 * the user system data and programs EOPB0 (0x1FFFF810) only. It never writes the FAP half-word at 0x1FFFF800
 * (0xA5 there would mass-erase the flash, bootloader included) and does not use the library's
 * flash_user_system_data_erase(), which may program FAP. It refuses unless FAP is enabled as stored FF/FF (erasing
 * gives FF/FF again: the protection stays exactly as it is), the security library is off, every other byte is at
 * its erased/default value (or the load error flag says a write was cut short: then anything goes, the erase repairs
 * it) and the radio is not transmitting. No battery limit: a power loss mid-write leaves half-erased pairs, read as
 * defaults (96 KB), and erasing can only set bits, so it cannot turn FAP's FF into 0xA5. */
#ifndef EOPB0_H
#define EOPB0_H
#include <stdbool.h>

#define RAM2_BASE 0x20018000u /* the upper 128 KB, present in 224 KB mode only */
#define RAM2_SIZE (128u * 1024u)

bool eopb0_big(void); /* 224 KB now (as loaded at the last reset) */
/* big: 224 KB (else back to 96 KB); dry: unlock and lock again, write nothing. Returns NULL or why not.
 * Takes effect at the next reset. */
const char *eopb0_set(bool big, bool dry);

#endif
