/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Memory: the 96 KB every radio has, and the upper 128 KB (RAM2) once the EOPB0 option byte selects 224 KB
 * (src/eopb0.h, agent-docs/sram-224k.md).
 *
 * - mem_init(), first thing in main: tests RAM2 (224 KB mode only) and hands the FreeRTOS heap its memory: a block
 *   of the 96 KB, plus the part of RAM2 that the static .ram2 section leaves, if RAM2 passed.
 * - mem_boot_switch(), once the battery and the settings are read: in 96 KB mode, unless the user chose to stay
 *   there (cfg.sram_keep), switch to 224 KB and restart. Only once per start: a switch that did not take effect is
 *   not tried again until the radio is turned off and on (no restart loop, no wear on the option bytes).
 *   With the battery below MEM_SWITCH_MV it waits instead (MEM_WAIT_BATTERY): the screen asks for the charger. */
#ifndef MEM_H
#define MEM_H
#include <stdbool.h>
#include <stdint.h>
#include "eopb0.h"

#define MEM_SWITCH_MV EOPB0_MIN_MV /* 7.10 V, 20 % on the battery scale: lower, no option byte write */

typedef enum {
    MEM_96 = 0,           /* 96 KB, staying there (the user's choice, or no switch possible) */
    MEM_224,              /* 224 KB, RAM2 tested at this start */
    MEM_224_BAD,          /* 224 KB selected, but RAM2 failed its test: used as 96 KB */
    MEM_WAIT_BATTERY,     /* 96 KB, the switch waits for the battery (charger) */
    MEM_SWITCH_FAILED,    /* 96 KB, a switch was refused or did not take effect (mem_error()) */
} mem_state_t;

void mem_init(void);
void mem_boot_switch(void);
mem_state_t mem_state(void);
bool mem_big(void);             /* RAM2 usable now */
const char *mem_error(void);    /* why MEM_SWITCH_FAILED / MEM_224_BAD, or NULL */
uint32_t mem_ram2_static(void); /* bytes of the static .ram2 section */
uint32_t mem_heap_size(void);   /* bytes given to the FreeRTOS heap */

/* The waiting switch (MEM_WAIT_BATTERY), from the screen that asks for the charger: if the battery reads
 * MEM_SWITCH_MV or more, switch. Returns NULL when written (the caller restarts), or why not yet / not at all. */
const char *mem_switch_now(void);
void mem_restart(void) __attribute__((noreturn)); /* after a switch: the new size takes effect */

/* The user's choice from the console: 224 (automatic again) or 96 (stay). Writes the option byte and the setting;
 * the caller restarts. dry: unlock and lock only. */
const char *mem_set(bool big, bool dry);

#endif
