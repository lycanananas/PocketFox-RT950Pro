/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host stand-in for the Artery library header: the flash controller only (tests/host/flash.c). */
#ifndef HOST_AT32_H
#define HOST_AT32_H
#include <stdint.h>
typedef enum { FLASH_OPERATE_BUSY = 0, FLASH_PROGRAM_ERROR, FLASH_EPP_ERROR, FLASH_OPERATE_DONE, FLASH_OPERATE_TIMEOUT } flash_status_type;
#define FLASH_BANK2_PRGMERR_FLAG 0x80000004u
void flash_unlock(void);
void flash_lock(void);
void flash_flag_clear(uint32_t flag);
flash_status_type flash_sector_erase(uint32_t addr);
flash_status_type flash_word_program(uint32_t addr, uint32_t v);
flash_status_type flash_halfword_program(uint32_t addr, uint16_t v);
#endif
