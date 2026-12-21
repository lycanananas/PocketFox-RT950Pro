/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "hfrx.h"

#include <stdio.h>

/* In order of frequency. Broadcast bands (AM) and the amateur bands (SSB: LSB below 10 MHz, USB above; IARU
 * region 1 edges, receive only: the receiver does not depend on the region). */
const hfrx_band_t hfrx_bands[] = {
    {"LW", 148, 283, 198000, HFRX_AM},           {"MW", 520, 1710, 999000, HFRX_AM},
    {"160m", 1810, 2000, 1840000, HFRX_LSB},     {"SW 120m", 2300, 2495, 2400000, HFRX_AM},
    {"SW 90m", 3200, 3400, 3300000, HFRX_AM},    {"80m", 3500, 3800, 3700000, HFRX_LSB},
    {"SW 75m", 3900, 4000, 3950000, HFRX_AM},    {"SW 60m", 4750, 5060, 4900000, HFRX_AM},
    {"60m", 5351, 5367, 5357000, HFRX_USB},      {"SW 49m", 5900, 6200, 6000000, HFRX_AM},
    {"40m", 7000, 7200, 7100000, HFRX_LSB},      {"SW 41m", 7200, 7450, 7300000, HFRX_AM},
    {"SW 31m", 9400, 9900, 9600000, HFRX_AM},    {"30m", 10100, 10150, 10136000, HFRX_USB},
    {"SW 25m", 11600, 12100, 11800000, HFRX_AM}, {"SW 22m", 13570, 13870, 13700000, HFRX_AM},
    {"20m", 14000, 14350, 14200000, HFRX_USB},   {"SW 19m", 15100, 15800, 15400000, HFRX_AM},
    {"SW 16m", 17480, 17900, 17700000, HFRX_AM}, {"17m", 18068, 18168, 18130000, HFRX_USB},
    {"SW 15m", 18900, 19020, 18950000, HFRX_AM}, {"15m", 21000, 21450, 21250000, HFRX_USB},
    {"SW 13m", 21450, 21850, 21600000, HFRX_AM}, {"12m", 24890, 24990, 24940000, HFRX_USB},
    {"SW 11m", 25670, 26100, 25800000, HFRX_AM}, {"CB", 26965, 27405, 27185000, HFRX_AM},
    {"10m", 28000, 29700, 28500000, HFRX_USB},
};
const int hfrx_nbands = (int)(sizeof hfrx_bands / sizeof hfrx_bands[0]);

static const uint32_t steps_am[] = {1000, 5000, 9000, 10000};
static const uint32_t steps_ssb[] = {10, 50, 100, 500, 1000, 5000};
#define NSTEPS_AM  ((int)(sizeof steps_am / sizeof steps_am[0]))
#define NSTEPS_SSB ((int)(sizeof steps_ssb / sizeof steps_ssb[0]))
#define STEP_AM    0 /* 1 kHz */
#define STEP_SSB   2 /* 100 Hz */

const char *hfrx_mode_name(int mode)
{
    static const char *const n[HFRX_MODES] = {"AM", "USB", "LSB", "CW"};
    return mode >= 0 && mode < HFRX_MODES ? n[mode] : "?";
}

const uint32_t *hfrx_steps(int mode, int *n)
{
    if (mode == HFRX_AM) {
        *n = NSTEPS_AM;
        return steps_am;
    }
    *n = NSTEPS_SSB;
    return steps_ssb;
}

uint32_t hfrx_step_hz(const hfrx_t *s)
{
    int n;
    const uint32_t *t = hfrx_steps(s->mode, &n);
    return t[s->step < n ? s->step : n - 1];
}

hfrx_t hfrx_default(void) { return (hfrx_t){7100000u, HFRX_LSB, STEP_SSB, 0}; }

uint32_t hfrx_tune(const hfrx_t *s, int d)
{
    uint32_t st = hfrx_step_hz(s);
    int64_t f = s->hz;
    int64_t r = f % st;
    if (r && d) {
        f -= r; /* off the grid: the first step lands on it */
        if (d > 0) {
            f += st;
            d--;
        } else {
            d++;
        }
    }
    f += (int64_t)d * st;
    if (f < HFRX_MIN_HZ) {
        f = HFRX_MIN_HZ;
    }
    if (f > HFRX_MAX_HZ) {
        f = HFRX_MAX_HZ;
    }
    return (uint32_t)f;
}

int hfrx_band_of(uint32_t hz)
{
    uint32_t khz = hz / 1000u;
    for (int i = 0; i < hfrx_nbands; i++) {
        /* two bands meet at 7200 and 21450 kHz: the lower one ends below the edge */
        if (khz >= hfrx_bands[i].lo_khz && khz < hfrx_bands[i].hi_khz) {
            return i;
        }
    }
    for (int i = 0; i < hfrx_nbands; i++) {
        if (khz == hfrx_bands[i].hi_khz) {
            return i;
        }
    }
    return -1;
}

int hfrx_band_next(uint32_t hz, int d)
{
    int b = hfrx_band_of(hz);
    if (b >= 0) {
        return (b + (d > 0 ? 1 : -1) + hfrx_nbands) % hfrx_nbands;
    }
    /* between bands: the next one above (or below) */
    if (d > 0) {
        for (int i = 0; i < hfrx_nbands; i++) {
            if (hfrx_bands[i].lo_khz * 1000u > hz) {
                return i;
            }
        }
        return 0;
    }
    for (int i = hfrx_nbands - 1; i >= 0; i--) {
        if (hfrx_bands[i].hi_khz * 1000u < hz) {
            return i;
        }
    }
    return hfrx_nbands - 1;
}

void hfrx_goto_band(hfrx_t *s, int b)
{
    if (b < 0 || b >= hfrx_nbands) {
        return;
    }
    s->hz = hfrx_bands[b].start_hz;
    s->mode = hfrx_bands[b].mode;
    s->step = s->mode == HFRX_AM ? STEP_AM : STEP_SSB;
    if (s->mode == HFRX_AM && hfrx_bands[b].lo_khz == 520) {
        s->step = 2; /* MW: 9 kHz channels (region 1) */
    }
}

void hfrx_set_mode(hfrx_t *s, int mode)
{
    if (mode < 0 || mode >= HFRX_MODES) {
        return;
    }
    uint32_t want = hfrx_step_hz(s);
    s->mode = (uint8_t)mode;
    int n;
    const uint32_t *t = hfrx_steps(mode, &n);
    int best = 0;
    for (int i = 1; i < n; i++) {
        uint32_t a = t[i] > want ? t[i] - want : want - t[i];
        uint32_t b = t[best] > want ? t[best] - want : want - t[best];
        if (a < b) {
            best = i;
        }
    }
    s->step = (uint8_t)best;
    if (mode == HFRX_AM) {
        s->hz = (s->hz + 500u) / 1000u * 1000u; /* the chip tunes AM in whole kHz */
    }
}

void hfrx_format_khz(uint32_t hz, char *out, int n)
{
    snprintf(out, (size_t)n, "%lu.%02lu", (unsigned long)(hz / 1000u), (unsigned long)(hz % 1000u / 10u));
}
