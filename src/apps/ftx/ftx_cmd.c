/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Console commands of the FT8 / FT4 app (src/services/console/cmd.h). */
#include "cmd.h"
#include "app.h"
#include "dedrift.h"
#include "ftxdec.h"
#include "qso.h"
#include "rx.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* dectune [min osd sub ap [nsync early]]: the decoder's knobs, for tests (not saved) */
static void cmd_dectune(const args_t *a)
{
    if (a->argc >= 5) {
        rx_dec_min = atoi(cmd_arg(a, 1));
        rx_dec_osd = atoi(cmd_arg(a, 2));
        rx_dec_sub = atoi(cmd_arg(a, 3));
        rx_dec_ap = atoi(cmd_arg(a, 4));
    }
    if (a->argc >= 7) {
        ftxdec_nsync_min = atoi(cmd_arg(a, 5));
        ftxdec_ldpc_early = atoi(cmd_arg(a, 6));
    }
    if (a->argc >= 8) {
        rx_dec_skip = atoi(cmd_arg(a, 7));
    }
    if (a->argc >= 9) {
        ftxdec_side = atoi(cmd_arg(a, 8));
    }
    OUT("min %d osd %d sub %d ap %d nsync %d early %d skip %d side %d\r\n", rx_dec_min, rx_dec_osd, rx_dec_sub,
        rx_dec_ap, ftxdec_nsync_min, ftxdec_ldpc_early, rx_dec_skip, ftxdec_side);
    cmd_ok();
}

/* wfosr [1|2]: (test) decoder frequency steps 6.25 / 3.125 Hz (2 needs 224 KB) */
static void cmd_wfosr(const args_t *a)
{
    if (a->argc > 1 && !rx_set_fosr(atoi(cmd_arg(a, 1)))) {
        cmd_err("1, or 2 with 224 KB of SRAM");
        return;
    }
    OUT("wfosr %d\r\n", rx_fosr());
    cmd_ok();
}

static void print_msg(uint32_t seq, const rx_msg_t *m)
{
    char hms[9];
    utc_hms((uint64_t)m->slot * RX_SLOT_MS, hms);
    OUT("M %lu %s %3d %+4.1f %4u %02x %s\r\n", (unsigned long)seq, hms, m->snr, (double)m->dt10 / 10.0, m->hz,
        m->flags, m->text);
}

/* msgs [n]: the last n messages (default 20) */
static void cmd_msgs(const args_t *a)
{
    uint32_t n = a->argc > 1 ? (uint32_t)atoi(a->argv[1]) : 20u;
    uint32_t c = rx_msg_count();
    uint32_t from = c > n ? c - n : 0u;
    rx_msg_t m;
    for (uint32_t s = from; s < c; s++) {
        if (rx_msg_get(s, &m)) {
            print_msg(s, &m);
        }
    }
    cmd_ok();
}

static void print_qso(void)
{
    qso_t q = qso_get();
    OUT("qso active %u tx %u cq %u step %u parity %u hz %u rep %u dx %s grid %s sent %d rcvd %d%s done %u\r\n",
        q.active, q.tx_enabled, q.cq, q.step, q.parity, q.hz, q.repeats, q.dx[0] ? q.dx : "-",
        q.dx_grid[0] ? q.dx_grid : "-", q.rpt_sent, q.rpt_rcvd, q.have_rcvd ? "" : "(none)", q.done);
    OUT("qso from_cq %u callers %u tot_hit %u tot_left %ld last %s\r\n", q.from_cq, q.callers, q.tot_hit,
        (long)qso_tot_left_s(), q.last_dx[0] ? q.last_dx : "-");
    for (int i = 1; i <= 6; i++) {
        char t[36];
        qso_text((uint8_t)i, t);
        OUT("tx%d %s\r\n", i, t);
    }
}

/* qso [cq | reply <seq> | tx on|off | pick <1-6> | clear | hz <hz>] */
static void cmd_qso(const args_t *a)
{
    const char *s = cmd_arg(a, 1);
    if (!strcmp(s, "cq")) {
        qso_call_cq();
    } else if (!strcmp(s, "reply")) {
        rx_msg_t m;
        if (!rx_msg_get((uint32_t)atoi(cmd_arg(a, 2)), &m) || !qso_reply(&m)) {
            cmd_err("no such message, or not one to answer");
            return;
        }
    } else if (!strcmp(s, "tx")) {
        qso_set_tx(!strcmp(cmd_arg(a, 2), "on"));
    } else if (!strcmp(s, "pick")) {
        qso_pick((uint8_t)atoi(cmd_arg(a, 2)));
    } else if (!strcmp(s, "clear")) {
        qso_clear();
    } else if (!strcmp(s, "hz")) {
        qso_set_hz((uint16_t)atoi(cmd_arg(a, 2)));
    } else if (*s) {
        cmd_err("qso [cq|reply <seq>|tx on|off|pick <1-6>|clear|hz <hz>]");
        return;
    }
    print_qso();
    cmd_ok();
}

/* busy [parity]: the busy map (0-7 per 25 Hz channel) and the free frequency */
static void cmd_busy(const args_t *a)
{
    int p = atoi(cmd_arg(a, 1)) & 1;
    uint8_t b[RX_WF_CH];
    rx_busy(p, b);
    char line[RX_WF_CH + 1];
    for (uint32_t i = 0; i < RX_WF_CH; i++) {
        line[i] = (char)('0' + b[i]);
    }
    line[RX_WF_CH] = 0;
    OUT("busy %d %s free %u\r\n", p, line, rx_free_hz(p));
    cmd_ok();
}

static void dump_put(const uint8_t *b, uint32_t n) { console_write(b, n); }

/* wf: the last decoded slot's waterfall as "DUMP <n>", n raw bytes, then "SLOT <slot>" */
static void cmd_wf(const args_t *a)
{
    (void)a;
    uint32_t blocks, row;
    rx_dump_dims(&blocks, &row);
    /* bytes first (as before), then the shape: blocks of `row` bytes (TSUB rows of the bins, 0.5 dB units) */
    OUT("DUMP %lu %lux%lu\r\n", (unsigned long)(blocks * row), (unsigned long)blocks, (unsigned long)row);
    int32_t s = rx_dump_last(dump_put);
    OUT("\r\nSLOT %ld\r\n", (long)s);
    cmd_ok();
}

/* wf6: the last decoded slot as stored, 6-bit, while the waterfall runs: "DUMP6 <blocks> <bytes> <values> <levels>",
 * then <blocks> floors (0.5 dB from -120 dB) and <blocks> x <bytes> (TSUB rows of the even 3.125 Hz bins, then the
 * odd ones; 4 values of 6 bits in 3 bytes, little-endian; value q = floor + level q), then "SLOT <slot> BAD <first
 * block perhaps overwritten before it was sent; <blocks> if none>". */
static void cmd_wf6(const args_t *a)
{
    (void)a;
    uint32_t blocks, bytes, values;
    rx_dump6_dims(&blocks, &bytes, &values);
    OUT("DUMP6 %lu %lu %lu", (unsigned long)blocks, (unsigned long)bytes, (unsigned long)values);
    for (int q = 0; q < FTXDEC_NLEV; q++) {
        OUT("%c%u", q ? ',' : ' ', ftxdec_level[q]);
    }
    OUT("\r\n");
    int32_t s;
    uint32_t bad = rx_dump6(dump_put, &s);
    OUT("\r\nSLOT %ld BAD %lu\r\n", (long)s, (unsigned long)bad);
    cmd_ok();
}

/* (test) budget [ms]: the decoder's time per slot */
static void cmd_budget(const args_t *a)
{
    if (a->argc > 1) {
        int ms = atoi(cmd_arg(a, 1));
        rx_budget_ms = (uint32_t)(ms < 600 ? 600 : ms > 10000 ? 10000 : ms);
    }
    OUT("budget %lu ms\r\n", (unsigned long)rx_budget_ms);
    cmd_ok();
}

static const cmd_t cmds[] = {
    {"qso", cmd_qso, "[cq | reply <msg no.> | tx on|off | pick <1-6> | clear | hz <Hz>]  QSO control"},
    {"msgs", cmd_msgs, "[n]  the last n received / sent messages"},
    {"budget", cmd_budget, "[ms]  (test) the decoder's time per slot (1300)"},
    {"dectune", cmd_dectune, "[min osd sub ap [nsync early [skip [side]]]]  (test) decoder knobs: min sync score, OSD, subtraction, a-priori, Costas hard-sync gate, LDPC early stop, skip repeats, half-tone retry weight"},
    {"wfosr", cmd_wfosr, "[1|2]  (test) decoder steps 6.25 / 3.125 Hz (2, the default: search 6.25, decode 3.125)"},
    {"busy", cmd_busy, "[parity]  (test) busy audio channels"},
    {"wf", cmd_wf, "(test) binary dump of the last slot's waterfall: DUMP <bytes> <blocks>x<row>, data, SLOT"},
    {"wf6", cmd_wf6, "(test) the last slot's waterfall as stored (6-bit), without stopping it: DUMP6 ..., floors, data, SLOT"},
};
CMD_GROUP(cmd_group_ftx, "FT8 / FT4", cmds);
