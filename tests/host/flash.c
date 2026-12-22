/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The MCU's flash on the PC, mapped at 0x08000000 so the firmware reads it through its own pointers. Programming
 * only clears bits, as on the chip (a write over written bits is an error there); writes outside the pages the
 * firmware may use (AGENTS.md: settings, QSO log, FM memories, RAM counter) or while locked stop the test. */
#include "at32f403a_407.h"
#include "flash.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define BASE   0x08000000u
#define SIZE   0x00100000u
#define SECTOR 2048u

static int unlocked;
static uint32_t erases;

void host_flash_init(void)
{
    void *p = mmap((void *)(uintptr_t)BASE, SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,
                   -1, 0);
    if (p != (void *)(uintptr_t)BASE) {
        printf("FAIL cannot map the flash at 0x%08X\n", BASE);
        exit(1);
    }
    memset(p, 0xFF, SIZE);
}

uint32_t host_flash_erases(void) { return erases; }

static void allowed(uint32_t a, uint32_t n)
{
    int ok = (a >= 0x080F8000u && a + n <= 0x080FF800u) /* QSO log */
             || (a >= 0x080FF800u && a + n <= 0x08100000u) /* settings */
             || (a >= 0x080F7800u && a + n <= 0x080F8000u) /* FM memories */
             || (a >= 0x080EF800u && a + n <= 0x080F0000u); /* RAM counter */
    if (!ok || !unlocked) {
        printf("FAIL flash write at 0x%08X (%u bytes)%s\n", a, n, unlocked ? ": not a page the firmware may use" : " while locked");
        exit(1);
    }
}

void flash_unlock(void) { unlocked = 1; }
void flash_lock(void) { unlocked = 0; }
void flash_flag_clear(uint32_t flag) { (void)flag; }

flash_status_type flash_sector_erase(uint32_t addr)
{
    addr &= ~(SECTOR - 1u);
    allowed(addr, SECTOR);
    memset((void *)(uintptr_t)addr, 0xFF, SECTOR);
    erases++;
    return FLASH_OPERATE_DONE;
}

flash_status_type flash_word_program(uint32_t addr, uint32_t v)
{
    allowed(addr, 4);
    volatile uint32_t *p = (volatile uint32_t *)(uintptr_t)addr;
    if (*p != 0xFFFFFFFFu && v != 0u) {
        return FLASH_PROGRAM_ERROR; /* the chip: only 0 may go over a written word */
    }
    *p &= v;
    return FLASH_OPERATE_DONE;
}

flash_status_type flash_halfword_program(uint32_t addr, uint16_t v)
{
    allowed(addr, 2);
    volatile uint16_t *p = (volatile uint16_t *)(uintptr_t)addr;
    if (*p != 0xFFFFu && v != 0u) {
        return FLASH_PROGRAM_ERROR;
    }
    *p &= v;
    return FLASH_OPERATE_DONE;
}
