/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host test of src/radio/hfrx.c (tests/run.sh): the HF receiver's bands, steps and tuning.
 *
 * run.sh: deps src/radio/tuning.c
 */
#include "hfrx.h"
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

int main(void)
{
    /* the bands: in order, inside the chip's range, each start inside its band, names fit the screen */
    for (int i = 0; i < hfrx_nbands; i++) {
        const hfrx_band_t *b = &hfrx_bands[i];
        CHECK(b->lo_khz < b->hi_khz);
        CHECK(b->lo_khz * 1000u >= HFRX_MIN_HZ - 2000u && b->hi_khz * 1000u <= HFRX_MAX_HZ);
        CHECK(b->start_hz >= b->lo_khz * 1000u && b->start_hz <= b->hi_khz * 1000u);
        CHECK(hfrx_band_of(b->start_hz) == i);
        CHECK(strlen(b->name) <= 7);
        if (i) {
            CHECK(hfrx_bands[i - 1].lo_khz < b->lo_khz && hfrx_bands[i - 1].hi_khz <= b->lo_khz);
        }
    }
    /* band stepping: every band once, then around */
    hfrx_t s = hfrx_default();
    CHECK(s.hz == 7100000 && s.mode == HFRX_LSB && hfrx_step_hz(&s) == 100);
    int b0 = hfrx_band_of(s.hz);
    CHECK(b0 >= 0 && !strcmp(hfrx_bands[b0].name, "40m"));
    int b = b0;
    for (int k = 0; k < hfrx_nbands; k++) {
        b = hfrx_band_next(hfrx_bands[b].start_hz, 1);
    }
    CHECK(b == b0);
    CHECK(hfrx_band_next(30000000, 1) == 0);             /* above the last: around to LW */
    CHECK(hfrx_band_next(100000, -1) == hfrx_nbands - 1); /* below the first: around to 10 m */
    CHECK(hfrx_band_next(8000000, 1) == hfrx_band_of(9600000));  /* between 41 m and 31 m */
    CHECK(hfrx_band_next(8000000, -1) == hfrx_band_of(7300000));
    CHECK(hfrx_band_of(7200000) == hfrx_band_of(7300000)); /* the shared edge belongs to the upper band */
    CHECK(hfrx_band_of(7199990) == b0);

    /* band change: start, mode, step */
    int mw = hfrx_band_of(999000);
    hfrx_goto_band(&s, mw);
    CHECK(s.hz == 999000 && s.mode == HFRX_AM && hfrx_step_hz(&s) == 9000);
    CHECK(hfrx_tune(&s, 1) == 1008000 && hfrx_tune(&s, -2) == 981000);
    hfrx_goto_band(&s, hfrx_band_of(14200000));
    CHECK(s.mode == HFRX_USB && hfrx_step_hz(&s) == 100);

    /* tuning: onto the grid first, then by steps; held in range */
    s.hz = 14074030;
    CHECK(hfrx_tune(&s, 1) == 14074100);
    CHECK(hfrx_tune(&s, -1) == 14074000);
    CHECK(hfrx_tune(&s, 3) == 14074300);
    CHECK(hfrx_tune(&s, 0) == 14074030);
    s.hz = 14074000;
    CHECK(hfrx_tune(&s, -2) == 14073800);
    s.hz = HFRX_MIN_HZ + 50;
    CHECK(hfrx_tune(&s, -5) == HFRX_MIN_HZ);
    s.hz = HFRX_MAX_HZ - 50;
    CHECK(hfrx_tune(&s, 5) == HFRX_MAX_HZ);

    /* mode change keeps the step near; AM goes to whole kHz */
    s = hfrx_default();
    s.hz = 7100470;
    s.step = 4; /* 1 kHz */
    hfrx_set_mode(&s, HFRX_AM);
    CHECK(s.mode == HFRX_AM && hfrx_step_hz(&s) == 1000 && s.hz == 7100000);
    s.step = 3; /* 10 kHz */
    hfrx_set_mode(&s, HFRX_USB);
    CHECK(hfrx_step_hz(&s) == 5000 || hfrx_step_hz(&s) == 10000);
    hfrx_set_mode(&s, 7);
    CHECK(s.mode == HFRX_USB);
    CHECK(!strcmp(hfrx_mode_name(HFRX_LSB), "LSB") && !strcmp(hfrx_mode_name(9), "?"));
    hfrx_set_mode(&s, HFRX_CW);
    CHECK(s.mode == HFRX_CW && !strcmp(hfrx_mode_name(HFRX_CW), "CW"));
    s.step = 0;
    CHECK(hfrx_step_hz(&s) == 10); /* the SSB steps */

    char t[16];
    hfrx_format_khz(14074030, t, sizeof t);
    CHECK(!strcmp(t, "14074.03"));
    hfrx_format_khz(198000, t, sizeof t);
    CHECK(!strcmp(t, "198.00"));

    /* a saved state: kept if it makes sense, else zeroed (the app's default) */
    hfrx_t m = {14205000u, HFRX_USB, 99, 300};
    hfrx_mend(&m, false);
    CHECK(m.hz == 14205000u && m.step == 0 && m.rit == 0); /* step out of range, no RIT outside CW */
    m = (hfrx_t){28023000u, HFRX_CW, 1, -150};
    hfrx_mend(&m, true);
    CHECK(m.hz == 28023000u && m.step == 1 && m.rit == -150);
    hfrx_mend(&m, false); /* CW is the CW app's */
    CHECK(m.hz == 0);
    m = (hfrx_t){144050000u, HFRX_CW, 0, 0}; /* CW on 2 m: kept (the band is the CW app's check) */
    hfrx_mend(&m, true);
    CHECK(m.hz == 144050000u);
    CHECK(hfrx_tune(&m, 1) > 144050000u && hfrx_tune(&(hfrx_t){29999990u, HFRX_USB, 0, 0}, 1) == HFRX_MAX_HZ);
    m = (hfrx_t){500000000u, HFRX_CW, 0, 0};
    hfrx_mend(&m, true);
    CHECK(m.hz == 0);

    /* the filters: defaults, steps held at the ends, SSB and AM apart, a saved value mended */
    CHECK(hfrx_bw_hz(0, HFRX_USB) == 3000 && hfrx_bw_hz(0, HFRX_AM) == 4000);
    uint8_t bw = hfrx_bw_step(0, HFRX_LSB, -1);
    CHECK(hfrx_bw_hz(bw, HFRX_USB) == 2200 && hfrx_bw_hz(bw, HFRX_AM) == 4000);
    for (int i = 0; i < 9; i++) {
        bw = hfrx_bw_step(bw, HFRX_USB, -1);
    }
    CHECK(hfrx_bw_hz(bw, HFRX_USB) == 500);
    bw = hfrx_bw_step(bw, HFRX_AM, 1);
    bw = hfrx_bw_step(bw, HFRX_AM, 1);
    CHECK(hfrx_bw_hz(bw, HFRX_AM) == 6000 && hfrx_bw_hz(bw, HFRX_USB) == 500);
    CHECK(hfrx_bw_hz(hfrx_bw_set(0, HFRX_AM, 1800), HFRX_AM) == 1800 && hfrx_bw_set(0, HFRX_USB, 1800) == 0);
    CHECK(hfrx_bw_mend(0xFF) == 0 && hfrx_bw_mend(bw) == bw);

    printf("hfrx: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
