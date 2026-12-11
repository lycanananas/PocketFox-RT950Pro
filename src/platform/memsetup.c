/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "memsetup.h"
#include "board.h"
#include "clock.h"
#include "console.h"
#include "eopb0.h"
#include "keys.h"
#include "lcd.h"
#include "at32f403a_407.h"

#include <stdio.h>

#define PAGE ((const volatile uint16_t *)MEMSETUP_PAGE)
#define REQ_IDX 0x200u /* the request half-word, at offset 0x400 of the sector */
#define REQ_96  0x0096u
#define REQ_224 0x0224u

static uint32_t tries_get(void)
{
    uint32_t n = 0;
    while (n < 16u && PAGE[n] == 0x0000u) {
        n++;
    }
    return n;
}

static void tries_reset(void)
{
    if (PAGE[0] == 0xFFFFu && PAGE[1] == 0xFFFFu && PAGE[REQ_IDX] == 0xFFFFu) {
        return; /* erased already: no wear */
    }
    flash_unlock();
    flash_sector_erase(MEMSETUP_PAGE);
    flash_lock();
}

static void tries_add(uint32_t n)
{
    if (PAGE[n] != 0xFFFFu) { /* not erased (leftovers of other firmware): start over */
        tries_reset();
        n = 0;
    }
    flash_unlock();
    flash_halfword_program(MEMSETUP_PAGE + 2u * n, 0x0000u);
    flash_lock();
    if (PAGE[n] != 0x0000u) {
        memsetup_fail("RAM size counter", "flash write failed");
    }
}

void memsetup_fail(const char *what, const char *why)
{
    console_printf("\r\n# ERROR %s: %s\r\n", what, why);
    board_led(true, false);
    lcd_init(C_BLACK);
    lcd_backlight(true);
    char b[40];
    lcd_text(0, 0, " PocketFox memory error       ", C_YELLOW, C_DARK, 1);
    snprintf(b, sizeof b, " %s", what);
    lcd_text(0, 32, b, C_WHITE, C_BLACK, 1);
    snprintf(b, sizeof b, " %.29s", why);
    lcd_text(0, 48, b, C_YELLOW, C_BLACK, 1);
    static const char *const t[] = {
        " Press OK to try again.",
        "",
        " If it stays: install the",
        " memory tool from the install",
        " page, then stock firmware.",
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        lcd_text(0, (uint16_t)(80u + i * 16u), t[i], C_WHITE, C_BLACK, 1);
    }
    /* the key line as in PocketFox: the key in a light box, then what it does */
    const uint16_t y = LCD_H - 16u, chip = RGB(200, 200, 200);
    lcd_fill(0, y, LCD_W, 16, C_DARK);
    lcd_fill(2, (uint16_t)(y + 1u), 2u * 8u + 4u, 14, chip);
    lcd_text(4, y, "OK", C_BLACK, chip, 1);
    lcd_text(25, y, "Try again", C_WHITE, C_DARK, 1);

    keys_pins_init();
    uint32_t off_ms = 0, ok_ms = 0;
    for (;;) {
        delay_us(10000);
        off_ms = board_power_switch_off() ? off_ms + 10u : 0u;
        if (off_ms >= 100u) {
            board_power_off();
        }
        /* OK held 50 ms (debounce), then released: restart (the counter was cleared above) */
        bool ok = (keys_raw() & (1u << K_MENU)) != 0;
        if (ok) {
            ok_ms += 10u;
        } else if (ok_ms >= 50u) {
            console_puts("# try again\r\n");
            delay_us(20000);
            __disable_irq();
            board_safe_state();
            NVIC_SystemReset();
        } else {
            ok_ms = 0;
        }
    }
}

bool memsetup_request(bool big)
{
    tries_reset();
    flash_unlock();
    flash_halfword_program(MEMSETUP_PAGE + 2u * REQ_IDX, big ? REQ_224 : REQ_96);
    flash_lock();
    return PAGE[REQ_IDX] == (big ? REQ_224 : REQ_96);
}

void memsetup_boot(bool want_big)
{
    uint16_t req = PAGE[REQ_IDX];
    bool requested = false;
    if (req != 0xFFFFu) { /* a request from the console (or leftovers): this start only, then forgotten */
        if (req == REQ_96 || req == REQ_224) {
            requested = want_big != (req == REQ_224);
            want_big = req == REQ_224;
        }
        tries_reset();
    }
    uint32_t n = tries_get();
    if (eopb0_big() == want_big) {
        tries_reset();
        return;
    }
    char b[40];
    if (n >= MEMSETUP_TRIES) {
        tries_reset();
        snprintf(b, sizeof b, "%u writes, still %s KB", (unsigned)n, want_big ? "96" : "224");
        memsetup_fail(want_big ? "RAM 224 KB not set" : "RAM 96 KB not set", b);
    }
    const char *e = eopb0_set(want_big, false);
    if (e) {
        tries_reset();
        memsetup_fail(want_big ? "RAM 224 KB not set" : "RAM 96 KB not set", e);
    }
    if (requested) { /* the request is erased already: no loop; not a try towards this image's size */
        console_printf("\r\n# RAM %s KB written (requested), restarting\r\n", want_big ? "224" : "96");
    } else {
        tries_add(n);
        console_printf("\r\n# RAM %s KB written (try %u), restarting\r\n", want_big ? "224" : "96", (unsigned)(n + 1u));
    }
    delay_us(20000);
    __disable_irq();
    board_safe_state();
    NVIC_SystemReset();
}
