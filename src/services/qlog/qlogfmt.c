/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* What a QSO log record means (mode names, ADIF mode, reports), apart from the flash (qlog.c). */
#include "qlog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *const names[QLOG_MODES] = {"FT8", "FT4", "CW",   "SSB",  "FM",
                                              "AM",  "RTTY", "PSK31", "JT65", "SSTV"};

const char *qlog_mode_name(uint8_t mode) { return mode < QLOG_MODES ? names[mode] : names[QLOG_FT8]; }

const char *qlog_adif_mode(uint8_t mode, const char **submode)
{
    *submode = NULL;
    if (mode == QLOG_FT4) {
        *submode = "FT4"; /* ADIF: FT4 is a submode of MFSK */
        return "MFSK";
    }
    if (mode == QLOG_PSK31) {
        *submode = "PSK31"; /* ADIF: a submode of PSK */
        return "PSK";
    }
    return qlog_mode_name(mode);
}

bool qlog_digital(uint8_t mode)
{
    return mode == QLOG_FT8 || mode == QLOG_FT4 || mode == QLOG_JT65 || mode >= QLOG_MODES;
}

const char *qlog_default_report(uint8_t mode)
{
    return qlog_digital(mode) ? "" : mode == QLOG_CW || mode == QLOG_RTTY || mode == QLOG_PSK31 ? "599" : "59";
}

void qlog_report(const qlog_rec_t *r, bool rcvd, char out[8])
{
    out[0] = 0;
    if (rcvd ? !(r->flags & QLOG_F_RCVD) : (r->flags & QLOG_F_NOSENT) != 0) {
        return;
    }
    int v = rcvd ? r->rst_rcvd : r->rst_sent;
    if (qlog_digital(r->mode)) {
        snprintf(out, 8, "%+03d", v);
        return;
    }
    unsigned t = rcvd ? (unsigned)r->rsv >> 4 : r->rsv & 15u;
    if (t) {
        snprintf(out, 8, "%d%u", v, t);
    } else {
        snprintf(out, 8, "%d", v);
    }
}

bool qlog_set_report(qlog_rec_t *r, bool rcvd, const char *s)
{
    uint8_t flag = rcvd ? QLOG_F_RCVD : QLOG_F_NOSENT;
    int v;
    unsigned t = 0;
    if (!s[0]) {
        v = 0;
    } else if (qlog_digital(r->mode)) {
        char *end;
        long x = strtol(s, &end, 10);
        if (*end || x < -50 || x > 49 || !strchr("+-0123456789", s[0])) {
            return false;
        }
        v = (int)x;
    } else {
        size_t n = strlen(s);
        if (n < 2 || n > 3 || strspn(s, "0123456789") != n || s[0] < '1' || s[0] > '5' || s[1] < '1' ||
            (n == 3 && s[2] < '1')) {
            return false;
        }
        v = (s[0] - '0') * 10 + (s[1] - '0');
        t = n == 3 ? (unsigned)(s[2] - '0') : 0u;
    }
    bool have = s[0] != 0;
    /* QLOG_F_RCVD set when there is one, QLOG_F_NOSENT when there is none */
    if (have == rcvd) {
        r->flags |= flag;
    } else {
        r->flags &= (uint8_t)~flag;
    }
    if (rcvd) {
        r->rst_rcvd = (int8_t)v;
        r->rsv = (uint8_t)((r->rsv & 0x0Fu) | (t << 4));
    } else {
        r->rst_sent = (int8_t)v;
        r->rsv = (uint8_t)((r->rsv & 0xF0u) | t);
    }
    return true;
}

int qlog_mode_parse(const char *name)
{
    for (int i = 0; i < QLOG_MODES; i++) {
        if (!strcasecmp(name, names[i])) {
            return i;
        }
    }
    return -1;
}

void qlog_hand(qlog_rec_t *r, uint8_t mode, uint32_t dial_hz, uint32_t utc_s, const char *my_call,
               const char *my_grid)
{
    memset(r, 0, sizeof *r);
    r->mode = mode < QLOG_MODES ? mode : QLOG_FT8;
    r->dial = dial_hz;
    r->band = 0xFFu; /* none of the FT8 app's bands */
    r->t_on = r->t_off = utc_s;
    r->flags = (uint8_t)(QLOG_F_HAND | (utc_s ? QLOG_F_TIME : 0u));
    snprintf(r->my_call, sizeof r->my_call, "%s", my_call);
    memcpy(r->my_grid, my_grid, strnlen(my_grid, sizeof r->my_grid));
    const char *d = qlog_default_report(r->mode);
    qlog_set_report(r, false, d);
    qlog_set_report(r, true, d);
}
