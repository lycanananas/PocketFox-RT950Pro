/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Console commands of the WSPR app (src/services/console/cmd.h). */
#include "cmd.h"
#include "wsprrx.h"
#include "wsprtx.h"
#include "wsprcode.h"
#include "app.h"
#include "radio.h"

#include <stdio.h>
#include <string.h>

#include <stdlib.h>

/* wspr [n]: the receiver's state, and the last n decodes (default 0) */
static void cmd_wspr(const args_t *a)
{
    wspr_stat_t s = wspr_stats();
    OUT("wspr %s period %ld rows %u%s, last %ld dec %u cand %u ms %u\r\n", wspr_rx_on() ? "on" : "off", (long)s.period,
        s.rows, s.decoding ? " decoding" : "", (long)s.last_period, s.last_dec, s.last_cands, s.last_ms);
    uint32_t n = (uint32_t)atoi(cmd_arg(a, 1)), total = wspr_msg_count();
    for (uint32_t i = total > n ? total - n : 0; i < total; i++) {
        wspr_msg_t m;
        if (wspr_msg_get(i, &m)) {
            int dt = abs(m.dt10);
            OUT("w %ld %d %c%d.%d %u %+d %s\r\n", (long)m.period, m.snr, m.dt10 < 0 ? '-' : '+', dt / 10, dt % 10, m.hz,
                m.drift, m.text);
        }
    }
    cmd_ok();
}

/* wspr tx [audio Hz]: transmit in the next period that starts at least 3 s from now (the WSPR app must run);
 * wspr tx off: cancel one waiting */
static void cmd_wsprtx(const args_t *a)
{
    if (!strcmp(cmd_arg(a, 1), "off")) {
        radio_halt();
        cmd_ok();
        return;
    }
    char text[24];
    snprintf(text, sizeof text, "%s %.4s %d", cfg.call, cfg.grid, wsprtx_dbm(cfg.power));
    static uint8_t sym[WSPR_SYMBOLS];
    if (!wspr_encode(text, sym)) {
        cmd_err("wspr tx: callsign or locator not for WSPR");
        return;
    }
    int hz = atoi(cmd_arg(a, 1));
    hz = hz >= 1400 && hz <= 1600 ? hz : 1500;
    uint64_t now = utc_ms();
    int32_t p = (int32_t)((now + 3000u) / 120000u) + 1;
    if (!utc_valid() || !radio_wspr_send(sym, (uint16_t)hz, p)) {
        cmd_err(utc_valid() ? "wspr tx: one is waiting, or WSPR does not run (app wspr)" : "wspr tx: clock not set");
        return;
    }
    OUT("wspr tx period %ld in %lu ms at %d Hz: %s\r\n", (long)p, (unsigned long)((uint64_t)p * 120000u + 1000u - now), hz,
        text);
    cmd_ok();
}

static const cmd_t cmds[] = {
    {"wsprtx", cmd_wsprtx, "[<1400-1600 Hz> | off]  WSPR: transmit in the next period (app wspr); off: cancel"},
    {"wspr", cmd_wspr, "[n]  the WSPR receiver (app wspr): period, rows, last decode; the last n messages"},
};
CMD_GROUP(cmd_group_wspr, "WSPR", cmds);
