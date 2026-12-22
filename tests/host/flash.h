/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The MCU's flash on the PC (tests/host/flash.c): 1 MB at its own address, 0x08000000, erased. */
#ifndef HOST_FLASH_H
#define HOST_FLASH_H
#include <stdint.h>
void host_flash_init(void);
uint32_t host_flash_erases(void); /* sectors erased so far */
#endif
