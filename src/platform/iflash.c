/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "iflash.h"

#include "at32f403a_407.h"

#include "FreeRTOS.h"
#include "semphr.h"

#include <string.h>

static SemaphoreHandle_t lock;

void iflash_init(void)
{
    if (!lock) {
        lock = xSemaphoreCreateMutex();
    }
}

void flash_write_begin(void)
{
    if (lock) {
        xSemaphoreTake(lock, portMAX_DELAY);
    }
}

void flash_write_end(void)
{
    if (lock) {
        xSemaphoreGive(lock);
    }
}

static bool program(uint32_t addr, const void *data, size_t len)
{
    const uint8_t *b = data;
    bool ok = true;
    for (size_t k = 0; ok && k + 4u <= len; k += 4u) {
        uint32_t w;
        memcpy(&w, b + k, 4u);
        ok = flash_word_program(addr + k, w) == FLASH_OPERATE_DONE;
    }
    return ok;
}

bool iflash_page_write(uint32_t addr, const void *data, size_t len)
{
    flash_unlock();
    bool ok = flash_sector_erase(addr) == FLASH_OPERATE_DONE && program(addr, data, len);
    flash_lock();
    return ok && memcmp((const void *)(uintptr_t)addr, data, len) == 0;
}

bool iflash_words_write(uint32_t addr, const void *data, size_t len)
{
    flash_unlock();
    bool ok = program(addr, data, len);
    flash_lock();
    return ok && memcmp((const void *)(uintptr_t)addr, data, len) == 0;
}

bool iflash_sector_erase(uint32_t addr)
{
    flash_unlock();
    bool ok = flash_sector_erase(addr) == FLASH_OPERATE_DONE;
    flash_lock();
    return ok;
}
