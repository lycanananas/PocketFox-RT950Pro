/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Console commands of the WSPR app (src/services/console/cmd.h). */
#include "cmd.h"
#include "wsprrx.h"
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

static const cmd_t cmds[] = {
    {"wspr", cmd_wspr, "[n]  the WSPR receiver (app wspr): period, rows, last decode; the last n messages"},
};
CMD_GROUP(cmd_group_wspr, "WSPR", cmds);
