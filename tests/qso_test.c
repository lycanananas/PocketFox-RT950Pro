/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The QSO sequencer (src/apps/ftx/qso.c) with the real QSO log (qlog.c) on an emulated MCU flash (tests/host):
 * scripted slots of decodes and transmissions, checking what we send in each slot and what is logged.
 *
 * Scenes: answering a CQ to the end (73 sent); calling CQ with two callers (the pick) and RR73 sent twice without
 * a 73; a station that stops answering (given up, nothing logged); a late 73 after the end (logged once); a
 * non-standard call (hash forms); the TX timeout; a transmission refused or too late; the log ring wrapping round
 * its 15 sectors, a deleted record, and the log found again after a restart.
 *
 * run.sh: deps src/services/qlog/qlog.c src/platform/iflash.c src/apps/ftx/ftxmsg.c src/drivers/dsp.c tests/host/rtos.c tests/host/flash.c FT8LIB/ft8/constants.c FT8LIB/ft8/crc.c FT8LIB/ft8/message.c FT8LIB/ft8/text.c
 */
#include "qso.h"
#include "app.h"
#include "flash.h"
#include "qlog.h"
#include "radio.h"
#include "FreeRTOS.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the firmware's other parts, as far as qso.c needs them ---- */
settings_t cfg;
const char *const cq_names[CQ_TYPES] = {"CQ", "CQ DX", "CQ POTA", "CQ TEST"};
static uint64_t now_ms;  /* UTC */
static bool date_known = true;
uint64_t utc_ms(void) { return now_ms; }
bool utc_date_known(void) { return date_known; }
uint32_t band_dial(int b) { return 28074000u + (uint32_t)b; }
static int halts;
void radio_halt(void) { halts++; }
uint16_t rx_free_hz(int parity) { return parity ? 1700u : 1200u; }
uint32_t rx_slot_ms(void) { return 15000u; }
bool rx_ft4(void) { return false; }
static rx_msg_t mine[64];
static int nmine;
void rx_msg_add(const rx_msg_t *m)
{
    if (nmine < 64) {
        mine[nmine++] = *m;
    }
}
/* the centre of a 4-character locator square */
static bool ll(const char *g, double *la, double *lo)
{
    if (strlen(g) < 4 || g[0] < 'A' || g[0] > 'R' || g[1] < 'A' || g[1] > 'R') {
        return false;
    }
    *lo = (g[0] - 'A') * 20.0 + (g[2] - '0') * 2.0 - 180.0 + 1.0;
    *la = (g[1] - 'A') * 10.0 + (g[3] - '0') * 1.0 - 90.0 + 0.5;
    return true;
}
bool grid_dist(const char *a, const char *b, int *km, int *az)
{
    double la1, lo1, la2, lo2;
    if (!ll(a, &la1, &lo1) || !ll(b, &la2, &lo2)) {
        return false;
    }
    const double r = M_PI / 180.0;
    double c = sin(la1 * r) * sin(la2 * r) + cos(la1 * r) * cos(la2 * r) * cos((lo2 - lo1) * r);
    *km = (int)(6371.0 * acos(c > 1.0 ? 1.0 : c));
    *az = 0;
    return true;
}

/* app.c's: the first 4 characters of a valid locator (the tests set valid ones) */
const char *my_locator4(void)
{
    static char g4[5];
    snprintf(g4, sizeof g4, "%.4s", strlen(cfg.grid) >= 4 ? cfg.grid : "");
    return g4;
}

/* ---- the script ---- */
static int fails;
static int32_t slot_now = 1000; /* even: 1st period */
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL line %d: ", __LINE__);                                                                        \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

static rx_msg_t msg(const char *text, int snr)
{
    rx_msg_t m;
    memset(&m, 0, sizeof m);
    m.slot = slot_now;
    m.snr = (int8_t)snr;
    m.hz = 1000;
    snprintf(m.text, sizeof m.text, "%s", text);
    /* as rx.c flags_of */
    size_t cl = strlen(cfg.call);
    if (!strncmp(text, "CQ ", 3)) {
        m.flags |= MSG_CQ;
    }
    if ((!strncmp(text, cfg.call, cl) && text[cl] == ' ') ||
        (text[0] == '<' && !strncmp(text + 1, cfg.call, cl) && text[cl + 1] == '>' && text[cl + 2] == ' ')) {
        m.flags |= MSG_TOME;
    }
    return m;
}

/* The slot ends with these decodes (one at -10 dB unless given), then the next slot starts. */
static void heard(const char *t1, int snr1, const char *t2, int snr2)
{
    rx_msg_t m[2];
    int n = 0;
    if (t1) {
        m[n++] = msg(t1, snr1);
    }
    if (t2) {
        m[n++] = msg(t2, snr2);
    }
    qso_on_slot(slot_now, m, n);
}

/* What the sequencer sends in this slot ("" nothing): taken and reported sent (rc), then the next slot. */
static const char *send_rc(int rc)
{
    static char text[36];
    uint16_t hz = 0;
    text[0] = 0;
    if (qso_tx_for(slot_now, text, &hz)) {
        qso_tx_done(slot_now, text, rc, 0, false);
    } else {
        text[0] = 0;
    }
    return text;
}
static const char *send(void) { return send_rc(0); }

static void next(void)
{
    slot_now++;
    now_ms = (uint64_t)slot_now * 15000u + 200u;
    host_ms += 15000u; /* the tick (TX timeout) */
}

#define EXPECT_SEND(want)                                                                                              \
    do {                                                                                                               \
        const char *g_ = send();                                                                                       \
        CHECK(!strcmp(g_, want), "slot %d: sent \"%s\", want \"%s\"", (int)slot_now, g_, want);                       \
        next();                                                                                                        \
    } while (0)
#define EXPECT_HEARD(t, snr) (heard(t, snr, NULL, 0), next())

static void reset(void)
{
    qso_clear();
    qso_init();
    nmine = 0;
}

static bool last_log(qlog_rec_t *r)
{
    uint32_t n = qlog_count();
    return n && qlog_get(n - 1u, r);
}

int main(void)
{
    host_flash_init();
    qlog_init();
    memset(&cfg, 0, sizeof cfg);
    strcpy(cfg.call, "SP5ABC");
    strcpy(cfg.grid, "KO02");
    cfg.auto_seq = 1;
    cfg.band = 0;
    now_ms = (uint64_t)slot_now * 15000u + 200u;
    qso_init();

    /* 1. Answering a CQ: Tx1 (call + locator), the report back, 73 */
    {
        rx_msg_t cq = msg("CQ DL1ABC JO62", -9);
        CHECK(qso_reply(&cq), "reply to a CQ refused");
        next(); /* slot 1001: odd, the one after the CQ */
        EXPECT_SEND("DL1ABC SP5ABC KO02");
        EXPECT_HEARD("SP5ABC DL1ABC -12", -11);
        EXPECT_SEND("DL1ABC SP5ABC R-11"); /* the report: their last message's SNR, not the CQ's */
        EXPECT_HEARD("SP5ABC DL1ABC RR73", -11);
        EXPECT_SEND("DL1ABC SP5ABC 73");
        qso_t q = qso_get();
        CHECK(q.done && !q.tx_enabled, "after 73 sent: done %d, tx %d", q.done, q.tx_enabled);
        qlog_rec_t r;
        CHECK(qlog_count() == 1 && last_log(&r), "log: %u records", qlog_count());
        CHECK(!strcmp(r.call, "DL1ABC") && !strcmp(r.grid, "JO62") && r.rst_sent == -11 && r.rst_rcvd == -12 &&
                  (r.flags & QLOG_F_RCVD) && (r.flags & QLOG_F_TIME) && !strcmp(r.my_call, "SP5ABC") &&
                  !memcmp(r.my_grid, "KO02", 4) && r.dial == 28074000u && r.seq == 1,
              "log record: %s %s %d %d flags %u seq %u", r.call, r.grid, r.rst_sent, r.rst_rcvd, r.flags, r.seq);
        CHECK(nmine == 3, "own messages in the list: %d", nmine);
        EXPECT_HEARD("SP5ABC DL1ABC 73", -11); /* their 73 after ours: not logged twice */
        CHECK(qlog_count() == 1, "a 73 after the end logged again: %u", qlog_count());
        EXPECT_SEND(""); /* TX off */
    }

    /* 2. Calling CQ: two callers (the pick: near and strong beats far and weak), RR73 twice without a 73: done;
     * auto CQ goes back to CQ */
    {
        reset();
        cfg.auto_cq = 1;
        qso_call_cq();
        if (slot_now % 2 != qso_get().parity) {
            next();
        }
        EXPECT_SEND("CQ SP5ABC KO02");
        heard("SP5ABC G4ABC IO91", -15, "SP5ABC OZ1ABC JO65", -5);
        qso_t q = qso_get();
        CHECK(!strcmp(q.dx, "OZ1ABC") && q.callers == 2, "picked %s of %d", q.dx, q.callers);
        next();
        EXPECT_SEND("OZ1ABC SP5ABC -05");
        EXPECT_HEARD("SP5ABC OZ1ABC R-08", -6);
        EXPECT_SEND("OZ1ABC SP5ABC RR73");
        EXPECT_HEARD(NULL, 0);
        EXPECT_SEND("OZ1ABC SP5ABC RR73");
        qlog_rec_t r;
        CHECK(qlog_count() == 2 && last_log(&r) && !strcmp(r.call, "OZ1ABC") && r.rst_rcvd == -8,
              "RR73 twice: logged %u", qlog_count());
        EXPECT_HEARD(NULL, 0);
        EXPECT_SEND("CQ SP5ABC KO02");
        /* a late 73 from OZ1ABC now: not logged again, CQ goes on */
        EXPECT_HEARD("SP5ABC OZ1ABC 73", -6);
        CHECK(qlog_count() == 2, "late 73 logged again: %u", qlog_count());
        EXPECT_SEND("CQ SP5ABC KO02");
        cfg.auto_cq = 0;
    }

    /* 3. A station that stops answering: Tx1 QSO_REPEAT_MAX times, then given up, nothing logged */
    {
        reset();
        rx_msg_t cq = msg("CQ F5ABC JN18", -14);
        CHECK(qso_reply(&cq), "reply refused");
        next();
        for (int i = 0; i < QSO_REPEAT_MAX; i++) {
            EXPECT_SEND("F5ABC SP5ABC KO02");
            EXPECT_HEARD(NULL, 0);
        }
        EXPECT_SEND("");
        qso_t q = qso_get();
        CHECK(!q.tx_enabled && !q.done && qlog_count() == 2, "given up: tx %d done %d log %u", q.tx_enabled, q.done,
              qlog_count());
    }

    /* 4. Answered with a report straight away (no locator), and a 73 heard while we still send RR73 */
    {
        reset();
        rx_msg_t cq = msg("CQ DX EA3ABC IM98", -3);
        CHECK(qso_reply(&cq), "reply to CQ DX refused");
        next();
        EXPECT_SEND("EA3ABC SP5ABC KO02");
        EXPECT_HEARD("SP5ABC EA3ABC R-02", -4);
        EXPECT_SEND("EA3ABC SP5ABC RR73");
        EXPECT_HEARD("SP5ABC EA3ABC 73", -4);
        qso_t q = qso_get();
        qlog_rec_t r;
        CHECK(q.done && qlog_count() == 3 && last_log(&r) && !strcmp(r.call, "EA3ABC") && !strcmp(r.grid, "IM98"),
              "73 on RR73: done %d log %u", q.done, qlog_count());
        EXPECT_SEND("");
    }

    /* 4b. A 73 on our R-report (no RR73): our 73 goes out once and the QSO is logged */
    {
        reset();
        uint32_t n0 = qlog_count();
        rx_msg_t cq = msg("CQ HB9ABC JN47", -7);
        CHECK(qso_reply(&cq), "reply refused");
        next();
        EXPECT_SEND("HB9ABC SP5ABC KO02");
        EXPECT_HEARD("SP5ABC HB9ABC -10", -8);
        EXPECT_SEND("HB9ABC SP5ABC R-08");
        EXPECT_HEARD("SP5ABC HB9ABC 73", -8);
        EXPECT_SEND("HB9ABC SP5ABC 73");
        qlog_rec_t r;
        CHECK(qso_get().done && qlog_count() == n0 + 1u && last_log(&r) && !strcmp(r.call, "HB9ABC") &&
                  r.rst_rcvd == -10,
              "73 on R-report: done %d log %u", qso_get().done, qlog_count());
        EXPECT_SEND("");
    }

    /* 5. A non-standard call: its call in full where there is no report, as <hash> with one */
    {
        reset();
        rx_msg_t cq = msg("CQ PJ4/K1ABC", -7);
        CHECK(qso_reply(&cq), "reply to a non-standard call refused");
        next();
        EXPECT_SEND("PJ4/K1ABC <SP5ABC>");
        EXPECT_HEARD("<SP5ABC> PJ4/K1ABC -10", -7);
        EXPECT_SEND("<PJ4/K1ABC> SP5ABC R-07");
        EXPECT_HEARD("<SP5ABC> PJ4/K1ABC RR73", -7);
        EXPECT_SEND("PJ4/K1ABC <SP5ABC> 73");
        qlog_rec_t r;
        CHECK(qlog_count() == 5 && last_log(&r) && !strcmp(r.call, "PJ4/K1ABC"), "non-standard: log %u %s",
              qlog_count(), r.call);
    }

    /* 6. The TX timeout: CQ with nobody answering stops after cfg.tot_min minutes without a user action */
    {
        reset();
        cfg.tot_min = 2;
        qso_call_cq();
        int sent = 0;
        for (int i = 0; i < 20; i++) {
            if (send()[0]) {
                sent++;
            }
            next();
        }
        qso_t q = qso_get();
        CHECK(!q.tx_enabled && q.tot_hit && sent >= 3 && sent <= 5, "TX timeout: sent %d, tx %d, hit %d", sent,
              q.tx_enabled, q.tot_hit);
        cfg.tot_min = 0;
    }

    /* 7. A transmission refused (TX off) or too late (TX stays on, the try not counted) */
    {
        reset();
        rx_msg_t cq = msg("CQ I2ABC JN45", -12);
        CHECK(qso_reply(&cq), "reply refused");
        next();
        const char *g = send_rc(RADIO_TX_TOO_LATE);
        CHECK(!strcmp(g, "I2ABC SP5ABC KO02") && qso_get().tx_enabled && qso_get().repeats == 0,
              "too late: tx %d repeats %d", qso_get().tx_enabled, qso_get().repeats);
        next();
        next();
        g = send_rc(-1);
        CHECK(g[0] && !qso_get().tx_enabled, "refused: tx still on");
        int h = halts;
        qso_halt();
        CHECK(halts == h + 1, "qso_halt does not stop the radio");
    }

    /* 8. The log: a ring of 15 sectors x 32 records; deleting one; found again after a restart */
    {
        uint32_t before = qlog_count(), seq0 = qlog_last_seq();
        qlog_rec_t r;
        for (int i = 0; i < 500; i++) {
            memset(&r, 0, sizeof r);
            snprintf(r.call, sizeof r.call, "DL%dABC", i % 10);
            CHECK(qlog_add(&r), "qlog_add %d failed", i);
        }
        uint32_t n = qlog_count();
        CHECK(n >= 448 && n <= 480 && qlog_last_seq() == seq0 + 500u, "after 500 more (%u before): %u held, last %u",
              before, n, qlog_last_seq());
        qlog_rec_t first, last;
        CHECK(qlog_get(0, &first) && qlog_get(n - 1u, &last) && last.seq == seq0 + 500u &&
                  first.seq == last.seq - n + 1u,
              "ring order: %u..%u of %u", first.seq, last.seq, n);
        CHECK(qlog_delete(last.seq - 3u) && qlog_count() == n - 1u && !qlog_delete(last.seq - 3u),
              "delete: %u held", qlog_count());
        qlog_init(); /* a restart: the log found again, numbering goes on */
        CHECK(qlog_count() == n - 1u && qlog_last_seq() == seq0 + 500u, "after restart: %u held, last %u",
              qlog_count(), qlog_last_seq());
        memset(&r, 0, sizeof r);
        strcpy(r.call, "G4ABC");
        CHECK(qlog_add(&r) && r.seq == seq0 + 501u && last_log(&last) && !strcmp(last.call, "G4ABC"),
              "after restart: new record %u", r.seq);
        /* the newest deleted, then a restart: its number is not given again */
        CHECK(qlog_delete(seq0 + 501u), "delete the newest");
        qlog_init();
        memset(&r, 0, sizeof r);
        strcpy(r.call, "OZ1ABC");
        CHECK(qlog_add(&r) && r.seq == seq0 + 502u, "after deleting the newest and a restart: number %u", r.seq);
        CHECK(qlog_clear() && qlog_count() == 0, "clear: %u held", qlog_count());
    }

    printf("qso: %s (log sectors erased %u)\n", fails ? "FAILED" : "ok", host_flash_erases());
    return fails != 0;
}
