/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#ifndef POC_SPIFLASH_H
#define POC_SPIFLASH_H
#include <stdint.h>

/* Read-only access to the radio's SPI flash: no write or erase command is implemented. */
uint32_t sf_jedec(void);
uint32_t sf_size(uint32_t jedec); /* bytes from the JEDEC capacity code, 0 if unknown */
void sf_read(uint32_t addr, uint8_t *buf, uint32_t n);

#endif
