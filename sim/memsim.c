/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Memory tool simulator: builds the real src/memtool.c on a PC and writes its screen as an image (memtool.png).
 * Called by sim/build.sh. */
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
#include "../src/memtool.c"
#undef main
#include "lcdsim.h"

uint32_t sim_ms;
void board_init(void) {}
void board_safe_state(void) {}
void board_fault(const char *what, uint32_t pc) { (void)what; (void)pc; exit(1); }
bool board_power_switch_off(void) { return false; }
void board_power_off(void) {}
void board_led(bool red, bool green) { (void)red; (void)green; }
int clock_init(void) { return 1; }
void console_init(uint32_t baud) { (void)baud; }
void console_printf(const char *fmt, ...) { (void)fmt; }
void console_puts(const char *s) { (void)s; }
int console_getc(uint32_t t) { (void)t; return -1; }
void memsetup_boot(bool want_big) { (void)want_big; }

int main(int argc, char **argv)
{
    memtool_draw();
    save(argc > 1 ? argv[1] : "docs/img/screens", "memtool");
    return 0;
}
