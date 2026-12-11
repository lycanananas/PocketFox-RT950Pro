/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "mem.h"
#include "app.h"
#include "battery.h"
#include "at32f403a_407.h"

#include "FreeRTOS.h"

#include <stddef.h>

/* linker (ld/rt950_app.ld) */
extern uint8_t _sram2[], _ram2_free[], _eram2[];

static uint8_t heap1[configTOTAL_HEAP_SIZE] __attribute__((aligned(8)));

/* Survives a reset (not a power-off): set just before the restart that should bring 224 KB. */
#define TRIED_MAGIC 0x53524D32u /* "SRM2" */
static uint32_t tried __attribute__((section(".noinit")));

static mem_state_t state;
static const char *error;
static uint32_t heap_bytes;

/* One march pass (0/1 both ways) and an address pass over RAM2. Nothing lives there yet. */
static bool ram2_test(void)
{
    volatile uint32_t *m = (volatile uint32_t *)RAM2_BASE;
    const uint32_t n = RAM2_SIZE / 4u;
    for (uint32_t i = 0; i < n; i++) {
        m[i] = 0u;
    }
    for (uint32_t i = 0; i < n; i++) {
        if (m[i] != 0u) {
            return false;
        }
        m[i] = 0xFFFFFFFFu;
    }
    for (uint32_t i = n; i-- > 0;) {
        if (m[i] != 0xFFFFFFFFu) {
            return false;
        }
        m[i] = 0x55555555u;
    }
    for (uint32_t i = 0; i < n; i++) {
        if (m[i] != 0x55555555u) {
            return false;
        }
        m[i] = i * 2654435761u;
    }
    for (uint32_t i = 0; i < n; i++) {
        if (m[i] != i * 2654435761u) {
            return false;
        }
    }
    return true;
}

void mem_init(void)
{
    if (eopb0_big()) {
        if (ram2_test()) {
            state = MEM_224;
        } else {
            state = MEM_224_BAD;
            error = "RAM2 failed its test at start";
        }
    } else {
        state = MEM_96;
    }
    /* heap_5: regions in address order, then a NULL end marker */
    HeapRegion_t r[3] = {{heap1, sizeof heap1}, {NULL, 0}, {NULL, 0}};
    heap_bytes = sizeof heap1;
    if (state == MEM_224) {
        size_t n = (size_t)(_eram2 - _ram2_free);
        if (n >= 1024u) {
            r[1].pucStartAddress = _ram2_free;
            r[1].xSizeInBytes = n;
            heap_bytes += n;
        }
    }
    vPortDefineHeapRegions(r);
}

static const char *write_224(void)
{
    const char *e = eopb0_set(true, false);
    if (!e) {
        tried = TRIED_MAGIC;
    }
    return e;
}

void mem_boot_switch(void)
{
    bool was_tried = tried == TRIED_MAGIC;
    tried = 0;
    if (eopb0_big() || cfg.sram_keep) {
        return;
    }
    if (was_tried) {
        state = MEM_SWITCH_FAILED;
        error = "224 KB written, but still 96 KB after the restart";
        return;
    }
    if (battery_mv() < MEM_SWITCH_MV) {
        state = MEM_WAIT_BATTERY;
        return;
    }
    const char *e = write_224();
    if (e) {
        state = MEM_SWITCH_FAILED;
        error = e;
        return;
    }
    NVIC_SystemReset();
}

const char *mem_switch_now(void)
{
    if (state != MEM_WAIT_BATTERY) {
        return "nothing to switch";
    }
    if (battery_mv() < MEM_SWITCH_MV) {
        return "battery below 7.10 V";
    }
    const char *e = write_224();
    if (e) {
        state = MEM_SWITCH_FAILED;
        error = e;
    }
    return e;
}

const char *mem_set(bool big, bool dry)
{
    const char *e = big && !dry ? write_224() : eopb0_set(big, dry);
    if (e || dry) {
        return e;
    }
    cfg.sram_keep = big ? 0u : 1u;
    settings_save();
    return NULL;
}

mem_state_t mem_state(void) { return state; }
bool mem_big(void) { return state == MEM_224; }
const char *mem_error(void) { return error; }
uint32_t mem_ram2_static(void) { return (uint32_t)(_ram2_free - _sram2); }
uint32_t mem_heap_size(void) { return heap_bytes; }

void mem_restart(void) { NVIC_SystemReset(); }
