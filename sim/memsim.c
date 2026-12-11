/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Memory setup simulator: builds the real src/memsetup.c on a PC and writes its screens as images (memory-*.png):
 * PocketFox started with 96 KB, and the memory tool. Called by sim/build.sh. */
#define BOARD_H /* no hardware: the few board functions memsetup.c uses are stand-ins below */
#include <stdbool.h>
#include <stdint.h>
void board_safe_state(void);
void board_fault(const char *what, uint32_t pc) __attribute__((noreturn));
bool board_power_switch_off(void);
void board_power_off(void);
void board_led(bool red, bool green);

#include "../src/memsetup.c"
#include "lcdsim.h"

#include <stdlib.h>

uint32_t sim_ms;
static bool sim_big;
static uint16_t sim_mv = 8040;

void board_safe_state(void) {}
void board_fault(const char *what, uint32_t pc) { (void)what; (void)pc; exit(1); }
bool board_power_switch_off(void) { return false; }
void board_power_off(void) {}
void board_led(bool red, bool green) { (void)red; (void)green; }
void console_printf(const char *fmt, ...) { (void)fmt; }
void console_puts(const char *s) { (void)s; }
int console_getc(uint32_t t) { (void)t; return -1; }
void keys_start(void) {}
bool keys_get(key_ev_t *e, uint32_t t) { (void)e; (void)t; return false; }
uint16_t battery_read_mv(void) { return sim_mv; }
uint16_t battery_mv(void) { return sim_mv; }
bool eopb0_big(void) { return sim_big; }
const char *eopb0_set(bool big, bool dry, bool force) { (void)big; (void)dry; (void)force; return NULL; }

static void shot(const char *dir, const char *name, bool want_big, bool big, st_t s, uint16_t mv)
{
    want = want_big;
    sim_big = big;
    st = s;
    sim_mv = mv;
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    draw(mv);
    save(dir, name);
}

int main(int argc, char **argv)
{
    const char *d = argc > 1 ? argv[1] : "docs/img/screens";
    /* PocketFox, started with 96 KB */
    shot(d, "memory-low", true, false, ST_WAIT, 6950);
    shot(d, "memory-confirm", true, false, ST_CONFIRM, 6950);
    shot(d, "memory-switching", true, false, ST_WRITING, 7840);
    why = "written, but no change";
    shot(d, "memory-error", true, false, ST_ERROR, 7840);
    shot(d, "memory-ram2-bad", true, true, ST_RAM2_BAD, 7840);
    /* the memory tool */
    shot(d, "memtool-low", false, true, ST_WAIT, 6950);
    shot(d, "memtool-ready", false, false, ST_DONE, 7840);
    return 0;
}
