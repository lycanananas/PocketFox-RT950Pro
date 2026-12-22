/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* QSO log records: mode names, ADIF modes, reports in dB and RST, typed reports refused or kept. */
#include "qlog.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c)                                                                                                   \
    do {                                                                                                           \
        if (!(c)) {                                                                                                \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                    \
            fails++;                                                                                               \
        }                                                                                                          \
    } while (0)

static const char *rep(const qlog_rec_t *r, bool rcvd)
{
    static char b[2][8];
    qlog_report(r, rcvd, b[rcvd]);
    return b[rcvd];
}

int main(void)
{
    const char *sub;
    CHECK(!strcmp(qlog_adif_mode(QLOG_FT8, &sub), "FT8") && !sub);
    CHECK(!strcmp(qlog_adif_mode(QLOG_FT4, &sub), "MFSK") && !strcmp(sub, "FT4"));
    CHECK(!strcmp(qlog_adif_mode(QLOG_CW, &sub), "CW") && !sub);
    CHECK(!strcmp(qlog_adif_mode(QLOG_SSB, &sub), "SSB"));
    CHECK(!strcmp(qlog_mode_name(QLOG_FM), "FM") && !strcmp(qlog_mode_name(QLOG_AM), "AM"));
    CHECK(!strcmp(qlog_mode_name(200), "FT8"));
    CHECK(!strcmp(qlog_default_report(QLOG_CW), "599") && !strcmp(qlog_default_report(QLOG_FM), "59"));
    CHECK(!strcmp(qlog_default_report(QLOG_FT8), ""));
    CHECK(!strcmp(qlog_default_report(QLOG_RTTY), "599") && !strcmp(qlog_default_report(QLOG_SSTV), "59"));
    CHECK(qlog_digital(QLOG_JT65) && !qlog_digital(QLOG_PSK31));
    CHECK(!strcmp(qlog_adif_mode(QLOG_PSK31, &sub), "PSK") && !strcmp(sub, "PSK31"));
    CHECK(!strcmp(qlog_adif_mode(QLOG_RTTY, &sub), "RTTY") && !sub);
    CHECK(qlog_mode_parse("psk31") == QLOG_PSK31 && qlog_mode_parse("SSTV") == QLOG_SSTV);

    /* a record from the FT8 app: dB, the received one only with its flag */
    qlog_rec_t r;
    memset(&r, 0, sizeof r);
    r.rst_sent = -7;
    r.rst_rcvd = 3;
    CHECK(!strcmp(rep(&r, false), "-07"));
    CHECK(!strcmp(rep(&r, true), ""));
    r.flags |= QLOG_F_RCVD;
    CHECK(!strcmp(rep(&r, true), "+03"));

    /* typed by hand: dB */
    memset(&r, 0, sizeof r);
    CHECK(qlog_set_report(&r, false, "-12") && qlog_set_report(&r, true, "+5"));
    CHECK(!strcmp(rep(&r, false), "-12") && !strcmp(rep(&r, true), "+05"));
    CHECK(!qlog_set_report(&r, false, "60") && !qlog_set_report(&r, false, "-") && !qlog_set_report(&r, true, "5x"));
    CHECK(!strcmp(rep(&r, false), "-12"));
    CHECK(qlog_set_report(&r, false, "") && !strcmp(rep(&r, false), "") && (r.flags & QLOG_F_NOSENT));
    CHECK(qlog_set_report(&r, true, "") && !strcmp(rep(&r, true), "") && !(r.flags & QLOG_F_RCVD));

    /* RST and RS: the T digits apart, sent and received */
    memset(&r, 0, sizeof r);
    r.mode = QLOG_CW;
    CHECK(qlog_set_report(&r, false, "599") && qlog_set_report(&r, true, "449"));
    CHECK(!strcmp(rep(&r, false), "599") && !strcmp(rep(&r, true), "449"));
    CHECK(qlog_set_report(&r, true, "57"));
    CHECK(!strcmp(rep(&r, false), "599") && !strcmp(rep(&r, true), "57"));
    CHECK(!qlog_set_report(&r, true, "699") && !qlog_set_report(&r, true, "509") && !qlog_set_report(&r, true, "590"));
    CHECK(!qlog_set_report(&r, true, "5") && !qlog_set_report(&r, true, "5999") && !qlog_set_report(&r, true, "-5"));
    CHECK(!strcmp(rep(&r, true), "57"));
    r.mode = QLOG_SSB;
    CHECK(qlog_set_report(&r, false, "") && !strcmp(rep(&r, false), "") && !strcmp(rep(&r, true), "57"));

    /* a QSO by hand */
    CHECK(qlog_mode_parse("cw") == QLOG_CW && qlog_mode_parse("Ft4") == QLOG_FT4 && qlog_mode_parse("olivia") < 0);
    qlog_hand(&r, QLOG_CW, 7020000u, 1766300000u, "SP9ABC", "JO90XX");
    CHECK(r.flags == (QLOG_F_HAND | QLOG_F_TIME | QLOG_F_RCVD) && r.t_off == r.t_on && r.tx_hz == 0);
    CHECK(!strcmp(rep(&r, false), "599") && !strcmp(rep(&r, true), "599"));
    CHECK(!strcmp(r.my_call, "SP9ABC") && !memcmp(r.my_grid, "JO90", 4));
    qlog_hand(&r, QLOG_FT8, 28074000u, 0, "SP9ABC", "JO9");
    CHECK(r.flags == (QLOG_F_HAND | QLOG_F_NOSENT) && !strcmp(rep(&r, false), "") && !strcmp(rep(&r, true), ""));
    CHECK(!memcmp(r.my_grid, "JO9", 4));

    if (fails) {
        printf("qlogfmt: %d failed\n", fails);
        return 1;
    }
    printf("qlogfmt: ok\n");
    return 0;
}
