/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* SRAM size: 96 KB (default) or 224 KB, chosen by the EOPB0 option byte (bit 0 = 0: 224 KB), read at reset.
 *
 * eopb0_set() is the only code that writes the MCU's user system data (AGENTS.md, "Hardware safety"): it erases
 * the user system data and programs EOPB0 (0x1FFFF810) only. It never writes the FAP half-word at 0x1FFFF800
 * (0xA5 there would mass-erase the flash, bootloader included) and does not use the library's
 * flash_user_system_data_erase(), which may program FAP. It refuses unless FAP is enabled as stored FF/FF (erasing
 * gives FF/FF again: the protection stays exactly as it is), the security library is off, every other byte is at
 * its erased/default value, the battery reads EOPB0_MIN_MV or more (or the user
 * accepted the risk) and the radio is not transmitting. */
#ifndef EOPB0_H
#define EOPB0_H
#include <stdbool.h>

#define RAM2_BASE 0x20018000u /* the upper 128 KB, present in 224 KB mode only */
#define RAM2_SIZE (128u * 1024u)
#define EOPB0_MIN_MV 7100u /* no write below 7.10 V (20 %): a power loss mid-write is harmless, but avoid it */

bool eopb0_big(void); /* 224 KB now (as loaded at the last reset) */
/* big: 224 KB (else back to 96 KB); dry: unlock and lock again, write nothing; force: also below EOPB0_MIN_MV
 * (only after the user accepted the risk on the screen or the console). Returns NULL or why not.
 * Takes effect at the next reset. */
const char *eopb0_set(bool big, bool dry, bool force);

#endif
