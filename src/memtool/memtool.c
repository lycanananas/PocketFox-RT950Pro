/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* PocketFox memory tool: a small firmware image that sets the processor back to 96 KB of RAM, the factory setting,
 * before the original firmware is installed (PocketFox runs only with 224 KB and switches at its start). Installed
 * like PocketFox (the install page's "Install the memory tool", or tools/flash.py). At start it sets 96 KB
 * (src/platform/memsetup.h, restarting once), then says so on the screen and on the console. It keys nothing and sets up no
 * radio chip.
 *
 * Console (115200 Bd, the PocketFox protocol): get (fw=...), ram (the size read from EOPB0: "ram 96 KB, ready for the
 * original firmware"), reboot (into the bootloader window, to install other firmware). */
#include "app.h"
#include "board.h"
#include "clock.h"
#include "console.h"
#include "eopb0.h"
#include "lcd.h"
#include "memsetup.h"

#include "at32f403a_407.h"

#include "FreeRTOS.h"
#include "task.h"

#include <string.h>

#define TOOL_NAME "PocketFox memory tool" /* the install page and tools/flash.py look for it */

bool radio_busy(void); /* eopb0_set(): nothing transmits here */
bool radio_busy(void) { return false; }

/* The screen: drawn once (sim/memsim.c renders it too). */
void memtool_draw(void);
void memtool_draw(void)
{
    static const char *const t[] = {
        "",
        " RAM: 96 KB, the factory",
        " setting.",
        "",
        " Now you may install stock",
        " firmware back.",
        "",
        " Or install PocketFox again",
        " from the install page.",
    };
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    lcd_text(0, 0, " PocketFox memory tool        ", C_YELLOW, C_DARK, 1);
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        lcd_text(0, (uint16_t)((i + 1u) * 16u), t[i], i >= 4 && i <= 5 ? C_YELLOW : C_WHITE, C_BLACK, 1);
    }
}

static void screen_task(void *p)
{
    (void)p;
    lcd_init(C_BLACK);
    lcd_backlight(true);
    memtool_draw();
    for (;;) {
        vTaskDelay(portMAX_DELAY);
    }
}

static void run_line(const char *l)
{
    if (!strcmp(l, "get")) {
        console_printf("fw=%s %s\r\nsetup=1\r\nOK\r\n", TOOL_NAME, FW_VERSION);
    } else if (!strcmp(l, "ram")) {
        console_puts(eopb0_big() ? "ram 224 KB, not ready (EOPB0 not set back)\r\nOK\r\n"
                                 : "ram 96 KB, ready for the original firmware\r\nOK\r\n");
    } else if (!strcmp(l, "reboot")) {
        console_puts("OK\r\n");
        vTaskDelay(pdMS_TO_TICKS(50));
        __disable_irq();
        board_safe_state();
        NVIC_SystemReset();
    } else {
        console_puts("ERR memory tool: get, ram, reboot\r\n");
    }
}

static void console_task(void *p)
{
    (void)p;
    console_printf("\r\n# %s %s: 96 KB, ready for the original firmware\r\n", TOOL_NAME, FW_VERSION);
    char buf[32];
    size_t len = 0;
    for (;;) {
        int c = console_getc(UINT32_MAX);
        if (c == '\r' || c == '\n') {
            if (len) {
                buf[len] = 0;
                run_line(buf);
            }
            len = 0;
        } else if (c >= ' ' && c <= 126 && len < sizeof buf - 1) {
            buf[len++] = (char)c;
        }
    }
}

/* The power switch (as PocketFox's guard task); green LED: running. */
static void guard_task(void *p)
{
    (void)p;
    uint32_t off_ms = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10));
        off_ms = board_power_switch_off() ? off_ms + 10u : 0u;
        if (off_ms >= 100u) {
            board_power_off();
        }
        board_led(false, true);
    }
}

int main(void)
{
    nvic_priority_group_config(NVIC_PRIORITY_GROUP_4);
    if (!clock_init()) {
        board_fault("clock", 0);
    }
    board_init();
    console_init(CONSOLE_BAUD_DEFAULT);
    memsetup_boot(false);
    if (xTaskCreate(guard_task, "guard", 256, NULL, 4, NULL) != pdPASS ||
        xTaskCreate(screen_task, "lcd", 384, NULL, 2, NULL) != pdPASS ||
        xTaskCreate(console_task, "con", 512, NULL, 1, NULL) != pdPASS) {
        board_fault("tasks", 0);
    }
    vTaskStartScheduler();
    board_fault("scheduler", 0);
}
