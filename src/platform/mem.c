/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "mem.h"
#include "eopb0.h"

#include "FreeRTOS.h"

#include <stddef.h>
#include <string.h>

/* linker (ld/rt950_app.ld) */
extern uint8_t _ram2_start[], _ram2_free[], _eram2[];

static uint8_t heap1[configTOTAL_HEAP_SIZE] __attribute__((aligned(8)));

static mem_state_t state;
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
    state = !eopb0_big() ? MEM_96 : ram2_test() ? MEM_224 : MEM_224_BAD;
    /* heap_5: regions in address order, then a NULL end marker */
    HeapRegion_t r[3] = {{heap1, sizeof heap1}, {NULL, 0}, {NULL, 0}};
    heap_bytes = sizeof heap1;
    if (state == MEM_224) {
        memset(_ram2_start, 0, (size_t)(_ram2_free - _ram2_start)); /* .ram2 starts zeroed, like .bss */
        size_t n = (size_t)(_eram2 - _ram2_free);
        if (n >= 1024u) {
            r[1].pucStartAddress = _ram2_free;
            r[1].xSizeInBytes = n;
            heap_bytes += n;
        }
    }
    vPortDefineHeapRegions(r);
}

mem_state_t mem_state(void) { return state; }
bool mem_big(void) { return state == MEM_224; }
uint32_t mem_ram2_static(void) { return (uint32_t)(_ram2_free - _ram2_start); }
uint32_t mem_heap_size(void) { return heap_bytes; }
