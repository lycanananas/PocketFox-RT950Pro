/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* SPI flash (W25Q on PB12 CS, PB13 SCK, PB14 MISO, PB15 MOSI), read only.
 * Bit-banged SPI mode 0. Only JEDEC ID (0x9F) and READ (0x03) are ever sent: no write enable, program, erase or
 * status write opcode exists in this file, so the image cannot change the flash (calibration lives at 0xF000). */
#include "spiflash.h"
#include "board.h"

#define PIN_SF_SCK  PIN(GPIOB, 13)
#define PIN_SF_MISO PIN(GPIOB, 14)
#define PIN_SF_MOSI PIN(GPIOB, 15)

static bool ready;

static void sf_init(void)
{
    if (ready) {
        return;
    }
    pin_output(PIN_FLASH_CS, true);
    pin_output(PIN_SF_SCK, false);
    pin_output(PIN_SF_MOSI, false);
    pin_input_float(PIN_SF_MISO);
    ready = true;
}

static void dly(void)
{
    for (volatile int i = 0; i < 2; i++) {
    }
}

static uint8_t xfer(uint8_t out)
{
    uint8_t in = 0;
    for (int b = 7; b >= 0; b--) {
        pin_write(PIN_SF_MOSI, (out >> b) & 1u);
        dly();
        pin_set(PIN_SF_SCK);
        in = (uint8_t)(in << 1 | (pin_read(PIN_SF_MISO) ? 1u : 0u));
        dly();
        pin_clr(PIN_SF_SCK);
    }
    return in;
}

uint32_t sf_jedec(void)
{
    sf_init();
    pin_clr(PIN_FLASH_CS);
    xfer(0x9F);
    uint32_t id = (uint32_t)xfer(0) << 16;
    id |= (uint32_t)xfer(0) << 8;
    id |= xfer(0);
    pin_set(PIN_FLASH_CS);
    return id;
}

uint32_t sf_size(uint32_t jedec)
{
    uint8_t cap = jedec & 0xFFu; /* W25Q: 0x15 = 2 MB, 0x16 = 4 MB, 0x17 = 8 MB, 0x18 = 16 MB */
    if (cap < 0x11u || cap > 0x19u) {
        return 0;
    }
    return 1u << cap;
}

void sf_read(uint32_t addr, uint8_t *buf, uint32_t n)
{
    sf_init();
    pin_clr(PIN_FLASH_CS);
    xfer(0x03);
    xfer((uint8_t)(addr >> 16));
    xfer((uint8_t)(addr >> 8));
    xfer((uint8_t)addr);
    for (uint32_t i = 0; i < n; i++) {
        buf[i] = xfer(0);
    }
    pin_set(PIN_FLASH_CS);
}
