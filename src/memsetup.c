/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "memsetup.h"
#include "app.h"
#include "battery.h"
#include "board.h"
#include "console.h"
#include "eopb0.h"
#include "keys.h"
#include "lcd.h"
#include "at32f403a_407.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdio.h>
#include <string.h>

#ifndef MEMSETUP_NAME
#define MEMSETUP_NAME FW_NAME
#endif

typedef enum {
    ST_START = 0,
    ST_DONE,     /* at the wanted size (the memory tool only: PocketFox runs instead) */
    ST_WAIT,     /* battery low: waiting for 7.10 V, or for the user to switch anyway */
    ST_CONFIRM,  /* "switch on a low battery?" */
    ST_WRITING,  /* written: restarting */
    ST_ERROR,    /* refused, or no effect after the restart */
    ST_RAM2_BAD, /* 224 KB selected, RAM2 failed its test */
} st_t;

static volatile st_t st;
static const char *volatile why;
static volatile bool force_req; /* the user accepted the risk (key or console) */
static bool want;

/* Survives a reset, not a power-off: a switch was written just before the restart. */
#define TRIED_MAGIC 0x53524D32u
static uint32_t tried __attribute__((section(".noinit")));

static bool at_target(void) { return eopb0_big() == want; }

static void restart(void)
{
    vTaskDelay(pdMS_TO_TICKS(800));
    __disable_irq();
    board_safe_state();
    NVIC_SystemReset();
}

/* ---- screen: 30 columns x 20 rows of 8x16 text ---- */
static void line(int r, const char *s, uint16_t fg, uint16_t bg)
{
    char t[31];
    snprintf(t, sizeof t, "%-30s", s);
    lcd_text(0, (uint16_t)(r * 16), t, fg, bg, 1);
}

/* A key line as in PocketFox: the key in a light box, black letters, then what it does. */
#define C_CHIP RGB(200, 200, 200)
static void keyline(int r, const char *key, const char *label)
{
    uint16_t y = (uint16_t)(r * 16);
    lcd_fill(0, y, LCD_W, 16, C_DARK);
    if (!key[0]) {
        return;
    }
    uint16_t w = (uint16_t)(strlen(key) * 8u + 4u);
    lcd_fill(2, (uint16_t)(y + 1u), w, 14, C_CHIP);
    lcd_text(4, y, key, C_BLACK, C_CHIP, 1);
    lcd_text((uint16_t)(2u + w + 3u), y, label, C_WHITE, C_DARK, 1);
}

static void draw(uint16_t mv)
{
    char b[40];
    line(0, want ? " " MEMSETUP_NAME : " PocketFox memory tool", C_YELLOW, C_DARK);
    line(1, "", C_WHITE, C_BLACK);
    snprintf(b, sizeof b, " RAM now %s, needs %s", eopb0_big() ? "224 KB" : "96 KB", want ? "224 KB" : "96 KB");
    line(2, b, C_WHITE, C_BLACK);
    snprintf(b, sizeof b, " Battery %u.%02u V", mv / 1000u, mv % 1000u / 10u);
    line(3, b, mv < EOPB0_MIN_MV ? C_YELLOW : C_WHITE, C_BLACK);
    const char *t[11] = {""};
    for (int i = 0; i < 11; i++) {
        t[i] = "";
    }
    uint16_t fg = C_WHITE;
    const char *k1 = "", *l1 = "", *k2 = "", *l2 = "";
    switch (st) {
    case ST_START:
        break;
    case ST_DONE:
        t[0] = " Ready for the original";
        t[1] = " firmware: install it with";
        t[2] = " its own tool now.";
        t[4] = " Or install PocketFox again";
        t[5] = " from the install page.";
        break;
    case ST_WAIT:
        fg = C_YELLOW;
        t[0] = " BATTERY LOW";
        t[2] = want ? " PocketFox sets the processor" : " Setting the processor back";
        t[3] = want ? " to 224 KB of RAM once (it" : " to 96 KB of RAM needs";
        t[4] = want ? " runs only with 224 KB). That" : " 7.10 V.";
        t[5] = want ? " needs 7.10 V." : "";
        t[6] = " Connect the charger or";
        t[7] = " charge the battery: it then";
        t[8] = " switches by itself.";
        k1 = "*";
        l1 = "Switch anyway (risk)";
        break;
    case ST_CONFIRM:
        fg = C_YELLOW;
        t[0] = " Switch on a low battery?";
        t[2] = " If the radio loses power";
        t[3] = " while switching, it keeps";
        t[4] = " the old size and asks again.";
        t[5] = " The read protection and the";
        t[6] = " bootloader are not touched.";
        t[8] = " At your own risk.";
        k1 = "OK";
        l1 = "Yes, switch now";
        k2 = "BACK";
        l2 = "No, wait";
        break;
    case ST_WRITING:
        t[0] = " Done: restarting...";
        break;
    case ST_ERROR:
        fg = C_YELLOW;
        t[0] = " Could not switch:";
        snprintf(b, sizeof b, " %s", why ? why : "?");
        t[1] = b;
        t[3] = " Turn the radio off and on";
        t[4] = " to try again.";
        break;
    case ST_RAM2_BAD:
        fg = C_YELLOW;
        t[0] = " The upper 128 KB of RAM";
        t[1] = " failed its test: PocketFox";
        t[2] = " cannot run on this radio.";
        t[4] = " Install the memory tool";
        t[5] = " from the install page to";
        t[6] = " set 96 KB back, then the";
        t[7] = " original firmware.";
        break;
    }
    for (int i = 0; i < 11; i++) {
        line(5 + i, t[i], fg, C_BLACK);
    }
    keyline(18, k1, l1);
    keyline(19, k2, l2);
}

static void step(uint16_t mv)
{
    if (st == ST_ERROR || st == ST_RAM2_BAD || st == ST_WRITING || st == ST_DONE) {
        return;
    }
    if (st == ST_START && tried == TRIED_MAGIC) {
        tried = 0;
        st = ST_ERROR;
        why = "written, but no change";
        return;
    }
    tried = 0;
    bool force = force_req;
    if (!force && mv < EOPB0_MIN_MV) {
        if (st != ST_CONFIRM) {
            st = ST_WAIT;
        }
        return;
    }
    const char *e = eopb0_set(want, false, force);
    if (e) {
        why = e;
        st = ST_ERROR;
        return;
    }
    tried = TRIED_MAGIC;
    st = ST_WRITING;
}

static void setup_task(void *p)
{
    (void)p;
    lcd_init(C_BLACK);
    lcd_backlight(true);
    lcd_fill(0, 0, LCD_W, LCD_H, C_BLACK);
    TickType_t last = 0;
    for (;;) {
        key_ev_t e;
        if (keys_get(&e, 100) && e.kind == KE_PRESS) {
            if (st == ST_WAIT && e.key == K_STAR) {
                st = ST_CONFIRM;
            } else if (st == ST_CONFIRM && e.key == K_MENU) {
                force_req = true;
            } else if (st == ST_CONFIRM && e.key == K_BACK) {
                st = ST_WAIT;
            }
            last = 0; /* now */
        }
        if (last == 0 || force_req || xTaskGetTickCount() - last >= pdMS_TO_TICKS(1000)) {
            uint16_t mv = battery_read_mv();
            step(mv);
            draw(mv);
            last = xTaskGetTickCount();
            if (st == ST_WRITING) {
                restart();
            }
        }
    }
}

static void run_line(const char *l)
{
    if (!strcmp(l, "get")) {
        console_printf("fw=%s %s\r\nsetup=1\r\nOK\r\n", want ? MEMSETUP_NAME : "PocketFox memory tool", FW_VERSION);
    } else if (!strcmp(l, "sram")) {
        static const char *const nm[] = {"starting",
                                         "ready for the original firmware",
                                         "battery low, waiting for 7.10 V",
                                         "battery low, asking to switch anyway",
                                         "written, restarting",
                                         "error",
                                         "RAM2 failed its test"};
        console_printf("sram %s KB, needs %s KB: %s%s%s\r\nOK\r\n", eopb0_big() ? "224" : "96", want ? "224" : "96",
                       nm[st], st == ST_ERROR ? ": " : "", st == ST_ERROR && why ? why : "");
    } else if (!strcmp(l, "sram force")) {
        if (st == ST_WAIT || st == ST_CONFIRM) {
            force_req = true;
            console_puts("OK\r\n");
        } else {
            console_puts("ERR nothing waits\r\n");
        }
    } else if (!strcmp(l, "reboot")) {
        console_puts("OK\r\n");
        vTaskDelay(pdMS_TO_TICKS(50));
        __disable_irq();
        board_safe_state();
        NVIC_SystemReset();
    } else {
        console_puts("ERR memory setup: get, sram, sram force, reboot\r\n");
    }
}

static void console_task(void *p)
{
    (void)p;
    console_printf("\r\n# %s %s memory setup\r\n", want ? MEMSETUP_NAME : "PocketFox memory tool", FW_VERSION);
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

void memsetup_run(bool want_big, bool ram2_bad)
{
    want = want_big;
    st = ram2_bad ? ST_RAM2_BAD : at_target() ? ST_DONE : ST_START;
    if (st == ST_DONE) {
        tried = 0;
    }
    keys_start();
    if (xTaskCreate(guard_task, "guard", 256, NULL, 4, NULL) != pdPASS ||
        xTaskCreate(setup_task, "setup", 512, NULL, 2, NULL) != pdPASS ||
        xTaskCreate(console_task, "con", 512, NULL, 1, NULL) != pdPASS) {
        board_fault("tasks", 0);
    }
    vTaskStartScheduler();
    board_fault("scheduler", 0);
}
