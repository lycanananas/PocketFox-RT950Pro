/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "ftxmsg.h"
#include "qso.h"
#include "app.h"
#include "qlog.h"
#include "radio.h"

#include "FreeRTOS.h"
#include "semphr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static SemaphoreHandle_t lock;
static qso_t q;
static char last_sent[36];
static TickType_t wd_tick; /* the last activity (user action or progress in a QSO): TX watchdog */

/* Calls worked since power-up: the auto pick passes over them. */
#define WORKED_MAX 16
static char worked[WORKED_MAX][12];
static uint8_t worked_n, worked_next;

/* A completed QSO waiting to be written to the log (outside the lock: flash writes take a while). */
static qlog_rec_t log_pending;
static bool log_due;

static uint32_t utc_s_or_0(void) { return utc_date_known() ? (uint32_t)(utc_ms() / 1000u) : 0u; }

static void log_flush(void)
{
    if (!log_due) {
        return;
    }
    log_due = false;
    qlog_rec_t r = log_pending;
    qlog_add(&r);
}

static void wd_kick(void) { wd_tick = xTaskGetTickCount(); }

static bool was_worked(const char *c)
{
    for (int i = 0; i < worked_n; i++) {
        if (!strcmp(worked[i], c)) {
            return true;
        }
    }
    return false;
}

static void add_worked(const char *c)
{
    if (!c[0] || was_worked(c)) {
        return;
    }
    strncpy(worked[worked_next], c, sizeof worked[0] - 1u);
    worked[worked_next][sizeof worked[0] - 1u] = 0;
    worked_next = (uint8_t)((worked_next + 1u) % WORKED_MAX);
    if (worked_n < WORKED_MAX) {
        worked_n++;
    }
}

void qso_init(void)
{
    lock = xSemaphoreCreateMutex();
    memset(&q, 0, sizeof q);
    q.step = 6;
}

qso_t qso_get(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    qso_t c = q;
    xSemaphoreGive(lock);
    return c;
}

static void rpt(char *out, size_t n, int8_t v, bool r)
{
    int x = v < -30 ? -30 : v > 49 ? 49 : v;
    snprintf(out, n, "%s%c%02d", r ? "R" : "", x < 0 ? '-' : '+', abs(x));
}

/* "CQ SP9ABC JO90" (the CQ type chosen; no locator when ours is not one) */
static void cq_text(char out[36])
{
    const char *g = my_locator4();
    snprintf(out, 36, "%s %s%s%s", cq_names[cfg.cq_type < CQ_TYPES ? cfg.cq_type : 0], cfg.call, *g ? " " : "", g);
}

static void text_locked(uint8_t step, char out[36])
{
    char r[8];
    /* A non-standard call (ftxmsg.h) goes in full in messages without a report and as <hash> in those with one.
     * FT8 cannot carry two non-standard calls in one message. */
    bool me_std = ftxmsg_std_call(cfg.call);
    bool dx_std = !q.dx[0] || ftxmsg_std_call(q.dx);
    if (!q.dx[0] && step != 6) {
        dx_std = me_std; /* no partner yet: show the plain form */
    }
    if (me_std != dx_std || (!me_std && step == 6)) {
        switch (step) {
        case 1:
            if (!me_std) {
                snprintf(out, 36, "<%s> %s", q.dx, cfg.call);
            } else {
                snprintf(out, 36, "%s <%s>", q.dx, cfg.call);
            }
            return;
        case 2:
        case 3:
            rpt(r, sizeof r, q.rpt_sent, step == 3);
            if (!me_std) {
                snprintf(out, 36, "%s <%s> %s", q.dx, cfg.call, r);
            } else {
                snprintf(out, 36, "<%s> %s %s", q.dx, cfg.call, r);
            }
            return;
        case 4:
        case 5:
            if (!me_std) {
                snprintf(out, 36, "<%s> %s %s", q.dx, cfg.call, step == 4 ? "RR73" : "73");
            } else {
                snprintf(out, 36, "%s <%s> %s", q.dx, cfg.call, step == 4 ? "RR73" : "73");
            }
            return;
        default:
            if (!me_std) {
                snprintf(out, 36, "CQ %s", cfg.call); /* no locator or CQ modifier with a non-standard call */
            } else {
                cq_text(out);
            }
            return;
        }
    }
    switch (step) {
    case 1:
        snprintf(out, 36, "%s %s%s%s", q.dx, cfg.call, *my_locator4() ? " " : "", my_locator4());
        break;
    case 2:
        rpt(r, sizeof r, q.rpt_sent, false);
        snprintf(out, 36, "%s %s %s", q.dx, cfg.call, r);
        break;
    case 3:
        rpt(r, sizeof r, q.rpt_sent, true);
        snprintf(out, 36, "%s %s %s", q.dx, cfg.call, r);
        break;
    case 4:
        snprintf(out, 36, "%s %s RR73", q.dx, cfg.call);
        break;
    case 5:
        snprintf(out, 36, "%s %s 73", q.dx, cfg.call);
        break;
    default:
        cq_text(out);
        break;
    }
}

void qso_text(uint8_t step, char out[36])
{
    xSemaphoreTake(lock, portMAX_DELAY);
    text_locked(step, out);
    xSemaphoreGive(lock);
}

/* Words of a message. */
static int words(const char *t, char w[4][14])
{
    int n = 0;
    while (*t && n < 4) {
        while (*t == ' ') {
            t++;
        }
        if (!*t) {
            break;
        }
        int k = 0;
        while (*t && *t != ' ') {
            if (k < 13) {
                w[n][k++] = *t;
            }
            t++;
        }
        w[n][k] = 0;
        ftxmsg_unhash(w[n]); /* "<PJ4/K1ABC>" -> "PJ4/K1ABC" */
        n++;
    }
    return n;
}

static bool is_grid(const char *s)
{
    return strlen(s) == 4 && s[0] >= 'A' && s[0] <= 'R' && s[1] >= 'A' && s[1] <= 'R' && s[2] >= '0' &&
           s[2] <= '9' && s[3] >= '0' && s[3] <= '9' && strcmp(s, "RR73") != 0;
}

/* "+05" / "-12" / "R-12": the report, true if it is one. */
static bool parse_rpt(const char *s, bool *r, int8_t *v)
{
    *r = false;
    if (*s == 'R' && (s[1] == '+' || s[1] == '-')) {
        *r = true;
        s++;
    }
    if ((*s != '+' && *s != '-') || s[1] < '0' || s[1] > '9') {
        return false;
    }
    *v = (int8_t)atoi(s);
    return true;
}

static uint16_t pick_hz(int parity)
{
    if (cfg.tx_hz) {
        return cfg.tx_hz;
    }
    uint16_t f = rx_free_hz(parity);
    return f ? f : 1500u;
}

static void start_qso(const char *dx, int32_t their_slot, uint8_t step)
{
    strncpy(q.dx, dx, sizeof q.dx - 1u);
    q.dx[sizeof q.dx - 1u] = 0;
    q.dx_grid[0] = 0;
    q.active = true;
    q.cq = false;
    q.done = false;
    q.t_on = utc_s_or_0();
    q.from_cq = false;
    q.tot_hit = false;
    q.have_rcvd = false;
    q.step = step;
    q.repeats = 0;
    q.parity = (uint8_t)((their_slot + 1) & 1);
    if (!q.hz || cfg.tx_hz) {
        q.hz = pick_hz(q.parity);
    }
}

/* The QSO is over (or given up): remember it, then CQ again (auto CQ, after answering our CQ) or TX off. Locked. */
static void qso_end(bool completed)
{
    if (completed) {
        q.done = true;
        add_worked(q.dx);
        strcpy(q.last_dx, q.dx);
        qlog_rec_t *r = &log_pending;
        memset(r, 0, sizeof *r);
        r->t_on = q.t_on;
        r->t_off = utc_s_or_0();
        r->flags = (uint8_t)((q.t_on && r->t_off ? QLOG_F_TIME : 0u) | (q.have_rcvd ? QLOG_F_RCVD : 0u));
        r->mode = rx_ft4() ? QLOG_FT4 : QLOG_FT8;
        if (!(r->flags & QLOG_F_TIME)) {
            r->t_on = r->t_off = 0;
        }
        r->dial = band_dial(cfg.band);
        r->band = cfg.band;
        r->tx_hz = q.hz;
        r->rst_sent = q.rpt_sent;
        r->rst_rcvd = q.rpt_rcvd;
        strncpy(r->call, q.dx, sizeof r->call - 1u);
        strncpy(r->grid, q.dx_grid, sizeof r->grid - 1u);
        strncpy(r->my_call, cfg.call, sizeof r->my_call - 1u);
        memcpy(r->my_grid, cfg.grid, strnlen(cfg.grid, sizeof r->my_grid));
        log_due = true;
    }
    if (q.from_cq && cfg.auto_cq) {
        q.cq = true;
        q.from_cq = false;
        q.step = 6;
        q.repeats = 0;
        q.dx[0] = 0;
        q.dx_grid[0] = 0;
        q.have_rcvd = false;
        /* parity and frequency stay: the CQ goes out in the slots we used */
    } else {
        q.tx_enabled = false;
    }
}

static bool callable(const char *c)
{
    return c[0] && c[0] != '<' && strlen(c) >= 3 && strcmp(c, cfg.call) != 0;
}

/* A station answering our CQ: its first message (grid, plain, or a report). Starts the QSO. Locked. */
static bool new_caller(const rx_msg_t *m, char w[4][14], int n)
{
    const char *de = w[1];
    const char *x = n >= 3 ? w[2] : "";
    bool r;
    int8_t v;
    if (!callable(de)) {
        return false;
    }
    if (is_grid(x) || n == 2) {
        start_qso(de, m->slot, 2);
        if (is_grid(x)) {
            strcpy(q.dx_grid, x);
        }
        q.rpt_sent = m->snr;
    } else if (parse_rpt(x, &r, &v)) {
        start_qso(de, m->slot, r ? 4 : 3);
        q.rpt_sent = m->snr;
        q.rpt_rcvd = v;
        q.have_rcvd = true;
    } else {
        return false;
    }
    q.from_cq = true;
    q.tx_enabled = q.tx_enabled || cfg.auto_seq;
    wd_kick();
    return true;
}

/* How much we want to answer this caller (higher is better): cfg.cq_pick. */
static int32_t caller_score(const rx_msg_t *m, char w[4][14], int n, int order)
{
    const char *x = n >= 3 ? w[2] : "";
    int km = -1, az;
    if (!(is_grid(x) && grid_dist(cfg.grid, x, &km, &az))) {
        km = -1;
    }
    int snr = m->snr < -24 ? -24 : m->snr > 20 ? 20 : m->snr;
    int32_t s;
    switch (cfg.cq_pick) {
    case PICK_FAR:
        s = km < 0 ? 0 : km;
        break;
    case PICK_STRONG:
        s = snr * 100;
        break;
    case PICK_FIRST:
        s = -order;
        break;
    default: {
        /* distance up to 15000 km is worth 0..30 points; signal -20..+10 dB 0..15; an unknown grid counts
         * as 1500 km. Weak callers (below -18 dB) are a risk to finish: -10. */
        int d = km < 0 ? 1500 : km > 15000 ? 15000 : km;
        int sn = snr < -20 ? -20 : snr > 10 ? 10 : snr;
        s = d / 500 + (sn + 20) / 2;
        if (snr < -18) {
            s -= 10;
        }
        break;
    }
    }
    if (was_worked(w[1])) {
        s -= 100000; /* already worked: only if nobody else calls */
    }
    return s;
}

/* A message from the station we work. Locked. */
static void from_partner(const rx_msg_t *m, char w[4][14], int n)
{
    (void)m;
    const char *x = n >= 3 ? w[2] : "";
    bool r;
    int8_t v;
    if (!cfg.auto_seq || q.done) {
        return; /* done: a late 73 must not end (and log) it twice */
    }
    wd_kick();
    if (is_grid(x)) {
        strcpy(q.dx_grid, x);
        if (q.step == 1) {
            q.step = 2;
            q.rpt_sent = m->snr;
            q.repeats = 0;
        }
    } else if (parse_rpt(x, &r, &v)) {
        q.rpt_rcvd = v;
        q.have_rcvd = true;
        uint8_t old = q.step;
        if (!r) {
            if (q.step == 1) {
                q.rpt_sent = m->snr;
                q.step = 3;
            } else if (q.step == 2) {
                q.step = 3;
            }
        } else if (q.step <= 3) {
            q.step = 4;
        }
        if (q.step != old) {
            q.repeats = 0;
        }
    } else if (!strcmp(x, "RR73") || !strcmp(x, "RRR")) {
        if (q.step <= 4) {
            q.step = 5;
            q.repeats = 0;
        }
    } else if (!strcmp(x, "73")) {
        if (q.step == 4 || q.step == 5) {
            qso_end(true);
        } else if (q.step == 3 && q.have_rcvd) {
            q.step = 5; /* 73 on our R-report (no RR73): both reports are through; our 73 ends and logs it */
            q.repeats = 0;
        }
    }
}

void qso_on_slot(int32_t slot, const rx_msg_t *m, int n)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    int best = -1, ncallers = 0;
    int32_t best_s = 0;
    for (int i = 0; i < n; i++) {
        if (!(m[i].flags & MSG_TOME)) {
            continue;
        }
        if ((slot & 1) == q.parity && q.tx_enabled) {
            continue; /* our own slot: not from the partner */
        }
        char w[4][14];
        int nw = words(m[i].text, w);
        if (nw < 2) {
            continue;
        }
        if (q.active && !q.cq && !strcmp(w[1], q.dx)) {
            from_partner(&m[i], w, nw);
        } else if (q.cq && callable(w[1])) {
            /* answering our CQ: collect them all, pick one after the slot (as common FT8 programs do) */
            const char *x = nw >= 3 ? w[2] : "";
            bool r;
            int8_t v;
            if (!(nw == 2 || is_grid(x) || parse_rpt(x, &r, &v))) {
                continue;
            }
            int32_t sc = caller_score(&m[i], w, nw, ncallers);
            if (best < 0 || sc > best_s) {
                best = i;
                best_s = sc;
            }
            ncallers++;
        }
    }
    if (best >= 0 && q.cq) {
        char w[4][14];
        int nw = words(m[best].text, w);
        if (new_caller(&m[best], w, nw)) {
            q.callers = (uint8_t)ncallers;
        }
    }
    xSemaphoreGive(lock);
    log_flush();
}

void qso_call_cq(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    q.active = true;
    q.cq = true;
    q.done = false;
    q.from_cq = false;
    q.tot_hit = false;
    q.dx[0] = 0;
    q.dx_grid[0] = 0;
    q.step = 6;
    q.repeats = 0;
    /* the next slot that starts at least 1 s from now */
    uint64_t now = utc_ms();
    int32_t s = (int32_t)(now / RX_SLOT_MS) + 1;
    if (now % RX_SLOT_MS < 1000u) {
        s--;
    }
    if (cfg.cq_slot && (s & 1) != cfg.cq_slot - 1) {
        s++; /* the slot chosen in the menu (CQ slot) or with side key 2 */
    }
    q.parity = (uint8_t)(s & 1);
    q.hz = pick_hz(q.parity);
    q.tx_enabled = true;
    wd_kick();
    xSemaphoreGive(lock);
}

bool qso_reply(const rx_msg_t *m)
{
    char w[4][14];
    int n = words(m->text, w);
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = false;
    if ((m->flags & MSG_TOME) && n >= 2) {
        /* a station calling us, chosen by hand: answer it as a caller to our CQ */
        bool was_cq = q.cq;
        q.cq = true;
        ok = new_caller(m, w, n);
        if (ok) {
            q.tx_enabled = true;
        } else {
            q.cq = was_cq;
        }
    } else if (m->flags & MSG_CQ) {
        /* CQ [DX|POTA|..] CALL [GRID] */
        int ci = 1;
        if (n >= 3 && !is_grid(w[2]) && strlen(w[1]) <= 4 && strpbrk(w[1], "0123456789") == NULL) {
            ci = 2;
        }
        if (ci < n && callable(w[ci])) {
            start_qso(w[ci], m->slot, 1);
            if (ci + 1 < n && is_grid(w[ci + 1])) {
                strcpy(q.dx_grid, w[ci + 1]);
            }
            q.rpt_sent = m->snr;
            q.tx_enabled = true;
            ok = true;
        }
    } else if (n >= 2 && callable(w[1])) {
        /* someone else's QSO ("DL1ABC G4ABC -09"): call the station that sent it, the second call (G4ABC) */
        start_qso(w[1], m->slot, 1);
        q.rpt_sent = m->snr;
        q.tx_enabled = true;
        ok = true;
    }
    if (ok) {
        wd_kick();
    }
    xSemaphoreGive(lock);
    return ok;
}

void qso_pick(uint8_t step)
{
    if (step < 1 || step > 6) {
        return;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    q.step = step;
    q.repeats = 0;
    q.cq = step == 6;
    q.active = true;
    wd_kick();
    xSemaphoreGive(lock);
}

void qso_set_tx_quiet(bool on)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    q.tx_enabled = on && q.active;
    xSemaphoreGive(lock);
}

void qso_set_tx(bool on)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    q.tx_enabled = on && q.active;
    if (on) {
        q.repeats = 0;
        q.tot_hit = false;
        wd_kick();
    }
    xSemaphoreGive(lock);
    if (!on) {
        radio_halt();
    }
}

void qso_toggle_tx(void)
{
    qso_t c = qso_get();
    qso_set_tx(!c.tx_enabled);
}

void qso_halt(void) { qso_set_tx(false); }

void qso_clear(void)
{
    qso_halt();
    xSemaphoreTake(lock, portMAX_DELAY);
    uint16_t hz = q.hz;
    memset(&q, 0, sizeof q);
    q.step = 6;
    q.hz = hz;
    wd_kick();
    xSemaphoreGive(lock);
}

bool qso_set_parity(int parity)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = !q.active || q.cq; /* in a QSO the slot is the other station's opposite */
    if (ok && q.parity != (uint8_t)parity) {
        q.parity = (uint8_t)parity;
        if (!cfg.tx_hz) {
            q.hz = pick_hz(q.parity); /* the free spot of the other slot */
        }
    }
    xSemaphoreGive(lock);
    return ok;
}

void qso_set_hz(uint16_t hz)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    q.hz = hz;
    xSemaphoreGive(lock);
}

static bool tot_expired(void)
{
    return cfg.tot_min && (xTaskGetTickCount() - wd_tick) >= pdMS_TO_TICKS((uint32_t)cfg.tot_min * 60000u);
}

int32_t qso_tot_left_s(void)
{
    qso_t c = qso_get();
    if (!cfg.tot_min || !c.tx_enabled) {
        return -1;
    }
    uint32_t used = (uint32_t)(xTaskGetTickCount() - wd_tick) / configTICK_RATE_HZ;
    uint32_t lim = (uint32_t)cfg.tot_min * 60u;
    return used >= lim ? 0 : (int32_t)(lim - used);
}

bool qso_tx_for(int32_t slot, char text[36], uint16_t *hz)
{
    bool go = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (q.active && q.tx_enabled && (slot & 1) == q.parity) {
        if (tot_expired()) {
            q.tx_enabled = false;
            q.tot_hit = true;
        } else if (q.step != 6 && q.repeats >= QSO_REPEAT_MAX) {
            qso_end(false); /* no answer: CQ again (auto CQ) or TX off */
            if (q.tx_enabled && q.cq) {
                text_locked(q.step, text);
                *hz = q.hz;
                q.repeats++;
                go = true;
            }
        } else {
            text_locked(q.step, text);
            if (!q.hz) {
                q.hz = pick_hz(q.parity);
            }
            *hz = q.hz;
            q.repeats++;
            go = true;
        }
    }
    xSemaphoreGive(lock);
    return go;
}

bool qso_text_now(int32_t slot, char text[36])
{
    xSemaphoreTake(lock, portMAX_DELAY);
    bool go = q.active && q.tx_enabled && (slot & 1) == q.parity;
    if (go) {
        text_locked(q.step, text);
    }
    xSemaphoreGive(lock);
    return go;
}

void qso_tx_done(int32_t slot, const char *text, int rc, uint8_t first, bool swapped)
{
    if (rc == 0) {
        rx_msg_t m;
        memset(&m, 0, sizeof m);
        m.slot = slot;
        m.hz = qso_get().hz;
        m.flags = MSG_MINE;
        strncpy(m.text, text, sizeof m.text - 1u);
        rx_msg_add(&m);
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    strncpy(last_sent, text, sizeof last_sent - 1u);
    if (swapped && rc == 0) {
        q.repeats = 1; /* the message for the new step went out once (the step change had reset the count) */
    }
    if (((rc == 0 && first >= QSO_PARTIAL_SYM) || rc == RADIO_TX_TOO_LATE) && q.repeats > 0) {
        q.repeats--; /* started so late that it hardly counts as a try, or not sent at all */
    }
    char want[36];
    text_locked(q.step, want);
    bool sent_step = !strcmp(text, want); /* a late decode moved the step on but the swap came too late */
    if (rc == 0 && q.done) {
        /* already ended by a 73 decoded during this transmission: logged once */
    } else if (rc == 0 && q.step == 5 && sent_step) {
        qso_end(true); /* 73 sent: the QSO is over */
    } else if (rc == 0 && q.step == 4 && q.repeats >= 2) {
        qso_end(true); /* RR73 twice without a 73: done (the usual FT8 convention) */
    } else if (rc != 0 && rc != RADIO_TX_TOO_LATE) {
        q.tx_enabled = false; /* refused, cut or stopped; too late only moves it to the next slot */
    }
    xSemaphoreGive(lock);
    log_flush();
}
