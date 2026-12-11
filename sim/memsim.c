/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Memory tool simulator: builds the real src/memtool/memtool.c and src/platform/memsetup.c on a PC and writes their screens as
 * images: memtool.png (the memory tool), memory-error.png (the start-up error screen). Called by sim/build.sh. */
#define BOARD_H /* no hardware: the few board functions memtool.c uses are stand-ins below */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
void board_init(void);
void board_safe_state(void);
void board_fault(const char *what, uint32_t pc) __attribute__((noreturn));
bool board_power_switch_off(void);
void board_power_off(void);
void board_led(bool red, bool green);

#define main memtool_main
#include "../src/memtool/memtool.c"
#undef main
#include "../src/platform/memsetup.c"
#include "lcdsim.h"

static const char *out = "docs/img/screens";

uint32_t sim_ms;
void board_init(void) {}
void board_safe_state(void) {}
void board_fault(const char *what, uint32_t pc) { (void)what; (void)pc; exit(1); }
bool board_power_switch_off(void) { return true; }
void board_power_off(void) { save(out, "memory-error"); exit(0); } /* the error screen loops until power-off */
void board_led(bool red, bool green) { (void)red; (void)green; }
int clock_init(void) { return 1; }
void console_init(uint32_t baud) { (void)baud; }
void console_printf(const char *fmt, ...) { (void)fmt; }
void console_puts(const char *s) { (void)s; }
int console_getc(uint32_t t) { (void)t; return -1; }
void delay_cycles(uint32_t n) { (void)n; }
void keys_pins_init(void) {}
uint32_t keys_raw(void) { return 0; }
bool eopb0_big(void) { return false; }
const char *eopb0_set(bool big, bool dry) { (void)big; (void)dry; return NULL; }

int main(int argc, char **argv)
{
    if (argc > 1) {
        out = argv[1];
    }
    memtool_draw();
    save(out, "memtool");
    memsetup_fail("RAM 224 KB not set", "10 writes, still 96 KB"); /* saves memory-error, exits */
}
