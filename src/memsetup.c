/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "memsetup.h"
#include "board.h"
#include "clock.h"
#include "console.h"
#include "eopb0.h"
#include "lcd.h"

#include <stdio.h>

#define TRIES_MAGIC 0x53524D32u /* "SRM2" */
static struct {
    uint32_t magic, inv, count;
} tries __attribute__((section(".noinit")));

static uint32_t tries_get(void) { return tries.magic == TRIES_MAGIC && tries.inv == ~TRIES_MAGIC ? tries.count : 0u; }

static void tries_set(uint32_t n)
{
    tries.magic = TRIES_MAGIC;
    tries.inv = ~TRIES_MAGIC;
    tries.count = n;
}

void memsetup_fail(const char *what, const char *why)
{
    console_printf("\r\n# ERROR %s: %s\r\n", what, why);
    board_led(true, false);
    lcd_init(C_BLACK);
    lcd_backlight(true);
    char b[40];
    lcd_text(0, 0, " Memory setup error           ", C_YELLOW, C_DARK, 1);
    snprintf(b, sizeof b, " %s", what);
    lcd_text(0, 32, b, C_WHITE, C_BLACK, 1);
    snprintf(b, sizeof b, " %.29s", why);
    lcd_text(0, 48, b, C_YELLOW, C_BLACK, 1);
    static const char *const t[] = {
        " Turn the radio off and on",
        " to try again.",
        "",
        " If it stays: install the",
        " memory tool from the install",
        " page, then stock firmware.",
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        lcd_text(0, (uint16_t)(80u + i * 16u), t[i], C_WHITE, C_BLACK, 1);
    }
    uint32_t off_ms = 0;
    for (;;) {
        delay_us(10000);
        off_ms = board_power_switch_off() ? off_ms + 10u : 0u;
        if (off_ms >= 100u) {
            board_power_off();
        }
    }
}

void memsetup_boot(bool want_big)
{
    uint32_t n = tries_get();
    if (eopb0_big() == want_big) {
        tries_set(0);
        return;
    }
    char b[40];
    if (n >= MEMSETUP_TRIES) {
        tries_set(0);
        snprintf(b, sizeof b, "%u writes, still %s KB", (unsigned)n, want_big ? "96" : "224");
        memsetup_fail(want_big ? "RAM 224 KB not set" : "RAM 96 KB not set", b);
    }
    const char *e = eopb0_set(want_big, false);
    if (e) {
        tries_set(0);
        memsetup_fail(want_big ? "RAM 224 KB not set" : "RAM 96 KB not set", e);
    }
    tries_set(n + 1u);
    console_printf("\r\n# RAM %s KB written (try %u), restarting\r\n", want_big ? "224" : "96", (unsigned)(n + 1u));
    delay_us(20000);
    __disable_irq();
    board_safe_state();
    NVIC_SystemReset();
}
