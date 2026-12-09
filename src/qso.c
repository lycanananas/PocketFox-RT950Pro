#include "qso.h"
#include "app.h"
#include "radio.h"

#include "FreeRTOS.h"
#include "semphr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static SemaphoreHandle_t lock;
static qso_t q;
static char last_sent[36];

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

static void text_locked(uint8_t step, char out[36])
{
    char r[8];
    switch (step) {
    case 1:
        snprintf(out, 36, "%s %s %s", q.dx, cfg.call, cfg.grid);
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
        snprintf(out, 36, "%s %s %s", cq_names[cfg.cq_type < CQ_TYPES ? cfg.cq_type : 0], cfg.call, cfg.grid);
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
    q.have_rcvd = false;
    q.step = step;
    q.repeats = 0;
    q.parity = (uint8_t)((their_slot + 1) & 1);
    if (!q.hz || cfg.tx_hz) {
        q.hz = pick_hz(q.parity);
    }
}

/* One message to us from the station we work (or anyone, while calling CQ). Locked. */
static void handle_to_me(const rx_msg_t *m, char w[4][14], int n)
{
    if (n < 2) {
        return;
    }
    const char *de = w[1];
    bool ours = q.active && !q.cq && strcmp(de, q.dx) == 0;
    const char *x = n >= 3 ? w[2] : "";
    bool r;
    int8_t v;
    if (!ours) {
        /* a new caller: only while calling CQ or idle with auto seq, and only if it is a fresh call */
        if (!q.cq) {
            return;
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
            return;
        }
        q.tx_enabled = q.tx_enabled || cfg.auto_seq;
        return;
    }
    if (!cfg.auto_seq) {
        return;
    }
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
            q.done = true;
            q.tx_enabled = false;
        }
    }
}

void qso_on_slot(int32_t slot, const rx_msg_t *m, int n)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    for (int i = 0; i < n; i++) {
        if (!(m[i].flags & MSG_TOME)) {
            continue;
        }
        if ((slot & 1) == q.parity && q.tx_enabled) {
            continue; /* our own slot: not from the partner */
        }
        char w[4][14];
        int nw = words(m[i].text, w);
        handle_to_me(&m[i], w, nw);
    }
    xSemaphoreGive(lock);
}

void qso_call_cq(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    q.active = true;
    q.cq = true;
    q.done = false;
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
    q.parity = (uint8_t)(s & 1);
    q.hz = pick_hz(q.parity);
    q.tx_enabled = true;
    xSemaphoreGive(lock);
}

bool qso_reply(const rx_msg_t *m)
{
    char w[4][14];
    int n = words(m->text, w);
    xSemaphoreTake(lock, portMAX_DELAY);
    bool ok = true;
    if (m->flags & MSG_TOME) {
        q.active = false; /* answer it as a new caller */
        q.cq = true;
        handle_to_me(m, w, n);
    } else if (m->flags & MSG_CQ) {
        /* CQ [DX|POTA|..] CALL [GRID] */
        int ci = 1;
        if (n >= 3 && !is_grid(w[2]) && strlen(w[1]) <= 4 && strpbrk(w[1], "0123456789") == NULL) {
            ci = 2;
        }
        if (ci < n) {
            start_qso(w[ci], m->slot, 1);
            if (ci + 1 < n && is_grid(w[ci + 1])) {
                strcpy(q.dx_grid, w[ci + 1]);
            }
            q.rpt_sent = m->snr;
            q.tx_enabled = true;
        } else {
            ok = false;
        }
    } else if (n >= 2) {
        /* someone else's QSO: call the second station (it sent this) */
        start_qso(w[1], m->slot, 1);
        q.rpt_sent = m->snr;
        q.tx_enabled = true;
    } else {
        ok = false;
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
    xSemaphoreGive(lock);
}

void qso_set_tx(bool on)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    q.tx_enabled = on && q.active;
    if (on) {
        q.repeats = 0;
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
    xSemaphoreGive(lock);
}

void qso_set_hz(uint16_t hz)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    q.hz = hz;
    xSemaphoreGive(lock);
}

bool qso_tx_for(int32_t slot, char text[36], uint16_t *hz)
{
    bool go = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (q.active && q.tx_enabled && (slot & 1) == q.parity) {
        if (q.repeats >= QSO_REPEAT_MAX) {
            q.tx_enabled = false; /* no answer */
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

void qso_tx_done(int32_t slot, const char *text, int rc)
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
    if (rc == 0 && q.step == 5) {
        /* 73 sent: the QSO is over */
        q.done = true;
        q.tx_enabled = false;
    } else if (rc == 0 && q.step == 4 && q.repeats >= 2) {
        /* RR73 twice without a 73: done (as WSJT-X does with RR73) */
        q.done = true;
        q.tx_enabled = false;
    } else if (rc != 0) {
        q.tx_enabled = false;
    }
    xSemaphoreGive(lock);
}
