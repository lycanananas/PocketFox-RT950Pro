/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* PocketFox-RT950Pro: FT8 / FT4, CW, FM, a WSPR receiver and an HF receiver. HF receive through the Si4732, 2 m /
 * 70 cm through the BK4829s; transmit through the BK4829's PA stage. Tasks: audio (waterfall rows), decode, radio (tuning, calibration, TX), ui, keys, console, guard. */
#include "battery.h"
#include "app.h"
#include "bk4829.h"
#include "board.h"
#include "capture.h"
#include "clock.h"
#include "console.h"
#include "iflash.h"
#include "keys.h"
#include "mem.h"
#include "memsetup.h"
#include "qlog.h"
#include "qso.h"
#include "cwtx.h"
#include "fmradio.h"
#include "ftxradio.h"
#include "radio.h"
#include "rx.h"
#include "si4732.h"
#include "txleak.h"
#include "ui.h"

#include "FreeRTOS.h"
#include "task.h"

void cmd_start(void);

#define GUARD_PERIOD_MS   10u
#define POWER_OFF_HOLD_MS 100u

static void guard_task(void *p)
{
    (void)p;
    uint32_t off_ms = 0;
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(GUARD_PERIOD_MS));
        txleak_poll();
        if (board_power_switch_off()) {
            off_ms += GUARD_PERIOD_MS;
            if (off_ms >= POWER_OFF_HOLD_MS) {
                txleak_stop();
                board_power_off();
            }
        } else {
            off_ms = 0;
        }
        /* LED: red while keyed (TX, or the calibration tone on the PA), green while receiving */
        bool tx = txleak_keyed();
        board_led(tx, !tx);
    }
}

int main(void)
{
    nvic_priority_group_config(NVIC_PRIORITY_GROUP_4);
    if (!clock_init()) {
        board_fault("clock", 0);
    }
    board_init();
    mem_init(); /* before anything allocates (console_init creates a mutex): tests RAM2, sets up the heap */
    console_init(CONSOLE_BAUD_DEFAULT);
    memsetup_boot(true); /* PocketFox needs 224 KB: at 96 KB write EOPB0 and restart (before the display) */
    if (!mem_big()) {
        memsetup_fail("RAM test failed", "upper 128 KB");
    }
    bk_bus_init();
    si_bus_init();
    capture_init();
    battery_init();
    power_table_load();
    settings_load();
    iflash_init();
    qlog_init();
    qso_init();
    rx_start();
    /* the apps the radio task runs, by radio mode */
    radio_client_set(RM_FTX, &ftxradio_client);
    radio_client_set(RM_HF, &cwtx_client);
    radio_client_set(RM_FM, &fm_client);
    radio_start();
    keys_start();
    ui_start();
    cmd_start();
    if (xTaskCreate(guard_task, "guard", 256, NULL, PRIO_GUARD, NULL) != pdPASS) {
        board_fault("tasks", 0);
    }
    vTaskStartScheduler();
    board_fault("scheduler", 0);
}
