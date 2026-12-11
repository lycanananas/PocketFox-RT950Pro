/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Memory: PocketFox runs only with 224 KB of SRAM: the 96 KB every radio has, plus the upper 128 KB (RAM2) that
 * the EOPB0 option byte adds (src/platform/eopb0.h, agent-docs/ram-224k.md). Started with 96 KB, it switches and restarts
 * first (src/platform/memsetup.h).
 *
 * mem_init(), first thing in main: in 224 KB mode tests RAM2 and clears the static .ram2 section; hands the FreeRTOS
 * heap its memory (heap_5): a block of the low 96 KB, plus what .ram2 leaves of RAM2 when RAM2 passed. */
#ifndef MEM_H
#define MEM_H
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MEM_96 = 0,  /* 96 KB (memsetup_boot() switches before mem_init(): not seen in a running PocketFox) */
    MEM_224,     /* 224 KB, RAM2 tested at this start */
    MEM_224_BAD, /* 224 KB selected, RAM2 failed its test: PocketFox stops (board_fault) */
} mem_state_t;

void mem_init(void);
mem_state_t mem_state(void);
bool mem_big(void);             /* RAM2 usable (MEM_224) */
uint32_t mem_ram2_static(void); /* bytes of the static .ram2 section */
uint32_t mem_heap_size(void);   /* bytes given to the FreeRTOS heap */

#endif
