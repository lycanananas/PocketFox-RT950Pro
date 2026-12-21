/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "wsprtx.h"
#include "wsprcode.h"
#include "app.h"
#include "console.h"
#include "radio.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdio.h>
#include <string.h>

#define PERIOD_MS 120000u
#define PLAN_MS   5000u /* the decision for the next period, this long before it */

static int32_t planned = -1, last = -100;
static const char *why;
static uint32_t rnd = 0x9E3779B9u;

static uint32_t next_rand(void)
{
    rnd ^= (uint32_t)xTaskGetTickCount();
    rnd ^= rnd << 13;
    rnd ^= rnd >> 17;
    rnd ^= rnd << 5;
    return rnd;
}

int wsprtx_dbm(int power) { return power == PWR_HIGH ? 37 : power == PWR_MED ? 33 : 30; }

void wsprtx_poll(void)
{
    why = NULL;
    if (!cfg.wspr_tx_pct) {
        return;
    }
    if (!utc_valid()) {
        why = "Clock not set";
        return;
    }
    uint64_t now = utc_ms();
    int32_t next = (int32_t)(now / PERIOD_MS) + 1;
    uint32_t left = (uint32_t)((uint64_t)next * PERIOD_MS - now);
    if (left > PLAN_MS || next == planned) {
        return;
    }
    planned = next;
    int32_t pend;
    if (radio_wspr_pending(&pend) || next == last + 1) {
        return; /* one waiting, or the last period sent: never two in a row */
    }
    if (next_rand() % 100u >= cfg.wspr_tx_pct) {
        return;
    }
    char text[24];
    snprintf(text, sizeof text, "%s %.4s %d", cfg.call, cfg.grid, wsprtx_dbm(cfg.power));
    static uint8_t sym[WSPR_SYMBOLS];
    if (!cfg.call[0] || !wspr_encode(text, sym)) {
        why = "Callsign or locator not for WSPR";
        return;
    }
    uint16_t hz = (uint16_t)(1420u + next_rand() % 161u);
    if (radio_wspr_send(sym, hz, next)) {
        last = next;
        if (cfg.uart_log) {
            console_printf("K wspr tx planned period %ld %u Hz %s\r\n", (long)next, hz, text);
        }
    }
}

wsprtx_stat_t wsprtx_stats(void)
{
    int32_t p;
    wsprtx_stat_t s = {radio_wspr_pending(&p) ? p : -1, last, why};
    return s;
}
