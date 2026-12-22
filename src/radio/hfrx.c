/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "hfrx.h"
#include "tuning.h"

#include <stdio.h>
#include <string.h>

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

static const uint16_t ssb_bw[] = {500, 1000, 1200, 2200, 3000, 4000};
static const uint16_t am_bw[] = {1000, 1800, 2000, 2500, 3000, 4000, 6000};
#define SSB_BW_DEF 4 /* 3.0 kHz */
#define AM_BW_DEF  5 /* 4.0 kHz */
#define NB(a)      ((int)(sizeof a / sizeof a[0]))

/* the list of mode, its length, the default's place, the nibble's shift */
static const uint16_t *bw_list(int mode, int *n, int *def, int *sh)
{
    bool am = mode == HFRX_AM;
    *n = am ? NB(am_bw) : NB(ssb_bw);
    *def = am ? AM_BW_DEF : SSB_BW_DEF;
    *sh = am ? 4 : 0;
    return am ? am_bw : ssb_bw;
}

static int bw_index(uint8_t bw, int mode)
{
    int n, def, sh;
    bw_list(mode, &n, &def, &sh);
    int v = (bw >> sh) & 0x0F;
    return v >= 1 && v <= n ? v - 1 : def;
}

static uint8_t bw_put(uint8_t bw, int mode, int i)
{
    int n, def, sh;
    bw_list(mode, &n, &def, &sh);
    return (uint8_t)((bw & ~(0x0F << sh)) | ((i + 1) << sh));
}

uint16_t hfrx_bw_hz(uint8_t bw, int mode)
{
    int n, def, sh;
    return bw_list(mode, &n, &def, &sh)[bw_index(bw, mode)];
}

uint8_t hfrx_bw_step(uint8_t bw, int mode, int d)
{
    int n, def, sh;
    bw_list(mode, &n, &def, &sh);
    int i = bw_index(bw, mode) + (d > 0 ? 1 : d < 0 ? -1 : 0);
    return bw_put(bw, mode, i < 0 ? 0 : i >= n ? n - 1 : i);
}

uint8_t hfrx_bw_set(uint8_t bw, int mode, uint32_t hz)
{
    int n, def, sh;
    const uint16_t *l = bw_list(mode, &n, &def, &sh);
    for (int i = 0; i < n; i++) {
        if (l[i] == hz) {
            return bw_put(bw, mode, i);
        }
    }
    return bw;
}

uint8_t hfrx_bw_mend(uint8_t bw)
{
    uint8_t s = bw & 0x0F, a = bw >> 4;
    return (uint8_t)((s <= NB(ssb_bw) ? s : 0) | ((a <= NB(am_bw) ? a : 0) << 4));
}

/* A saved HF receiver (cw false) or CW state: kept if it makes sense, else 0 (the app's default) */
void hfrx_mend(hfrx_t *h, bool cw)
{
    int n = 0;
    if (h->hz < HFRX_MIN_HZ || h->hz > HFRX_MAX(cw) || h->mode >= HFRX_MODES || (h->mode == HFRX_CW) != cw) {
        memset(h, 0, sizeof *h);
        return;
    }
    hfrx_steps(h->mode, &n);
    if (h->step >= n) {
        h->step = 0;
    }
    if (h->rit > HFRX_RIT_MAX || h->rit < -HFRX_RIT_MAX || !cw) {
        h->rit = 0;
    }
}

uint32_t hfrx_tune(const hfrx_t *s, int d)
{
    return step_tune(s->hz, hfrx_step_hz(s), d, HFRX_MIN_HZ, HFRX_MAX(s->mode == HFRX_CW), false);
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

static void hfrx_edges(int i, uint32_t *lo, uint32_t *hi, const void *ctx)
{
    (void)ctx;
    *lo = hfrx_bands[i].lo_khz * 1000u;
    *hi = hfrx_bands[i].hi_khz * 1000u;
}

int hfrx_band_next(uint32_t hz, int d) { return band_next(hfrx_nbands, hfrx_band_of(hz), hz, d, hfrx_edges, NULL); }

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
