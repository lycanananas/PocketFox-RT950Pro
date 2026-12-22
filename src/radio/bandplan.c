/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Amateur band plan by IARU region and the transmit lock (bandplan.h). */
#include "bandplan.h"
#include "tuning.h"
#include <stddef.h>

const char *const region_names[REGIONS] = {"Region 1", "Region 2", "Region 3"};

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))
#define ALL(lo, hi) {MHZ(lo), MHZ(lo), MHZ(lo)}, {MHZ(hi), MHZ(hi), MHZ(hi)}

/* IARU allocations (lo, hi inclusive). tx_hw: the HF path is built and tested for 17-10 m only (AGENTS.md,
 * hardware safety); 2 m / 70 cm since their TX spectrum measurement (agent-docs/vhf-uhf-tx-spectrum.md). */
const ham_band_info_t ham_bands[HAM_BANDS] = {
    [HB_160M] = {"160m", {MHZ(1.810), MHZ(1.800), MHZ(1.800)}, {MHZ(2.000), MHZ(2.000), MHZ(2.000)}, 0},
    [HB_80M] = {"80m", {MHZ(3.500), MHZ(3.500), MHZ(3.500)}, {MHZ(3.800), MHZ(4.000), MHZ(3.900)}, 0},
    [HB_60M] = {"60m", ALL(5.3515, 5.3665), 0},
    [HB_40M] = {"40m", {MHZ(7.000), MHZ(7.000), MHZ(7.000)}, {MHZ(7.200), MHZ(7.300), MHZ(7.200)}, 0},
    [HB_30M] = {"30m", ALL(10.100, 10.150), 0},
    [HB_20M] = {"20m", ALL(14.000, 14.350), 0},
    [HB_17M] = {"17m", ALL(18.068, 18.168), 1},
    [HB_15M] = {"15m", ALL(21.000, 21.450), 1},
    [HB_12M] = {"12m", ALL(24.890, 24.990), 1},
    [HB_10M] = {"10m", ALL(28.000, 29.700), 1},
    [HB_6M] = {"6m", {MHZ(50.0), MHZ(50.0), MHZ(50.0)}, {MHZ(52.0), MHZ(54.0), MHZ(54.0)}, 0},
    [HB_2M] = {"2m", {MHZ(144.0), MHZ(144.0), MHZ(144.0)}, {MHZ(146.0), MHZ(148.0), MHZ(148.0)}, 1},
    [HB_70CM] = {"70cm", {MHZ(430.0), MHZ(420.0), MHZ(430.0)}, {MHZ(440.0), MHZ(450.0), MHZ(440.0)}, 1},
};

int bandplan_find(uint32_t hz, region_t r)
{
    if ((unsigned)r >= REGIONS) {
        return -1;
    }
    for (int b = 0; b < HAM_BANDS; b++) {
        if (hz >= ham_bands[b].lo[r] && hz <= ham_bands[b].hi[r]) {
            return b;
        }
    }
    return -1;
}

const char *bandplan_name(uint32_t hz)
{
    for (int b = 0; b < HAM_BANDS; b++) {
        for (int r = 0; r < REGIONS; r++) {
            if (hz >= ham_bands[b].lo[r] && hz <= ham_bands[b].hi[r]) {
                return ham_bands[b].name;
            }
        }
    }
    return NULL;
}

/* the usual CW segment's start (IARU band plans), clamped into the region's band; 0: not a CW band */
static const uint32_t cw_start[HAM_BANDS] = {
    [HB_160M] = 1830000u,  [HB_80M] = 3530000u,  [HB_60M] = 5354000u,    [HB_40M] = 7020000u,
    [HB_30M] = 10116000u,  [HB_20M] = 14030000u, [HB_17M] = 18080000u,   [HB_15M] = 21030000u,
    [HB_12M] = 24900000u,  [HB_10M] = 28030000u, [HB_2M] = 144050000u,   [HB_70CM] = 432050000u,
};
/* the CW bands in frequency order (band_next) */
static const uint8_t cw_bands[] = {HB_160M, HB_80M, HB_60M, HB_40M, HB_30M, HB_20M, HB_17M,
                                   HB_15M,  HB_12M, HB_10M, HB_2M,  HB_70CM};
#define CW_BANDS ((int)(sizeof cw_bands / sizeof cw_bands[0]))

uint32_t bandplan_clamp(uint32_t hz, int b, region_t r)
{
    if (b < 0 || b >= HAM_BANDS || (unsigned)r >= REGIONS) {
        return hz;
    }
    return hz < ham_bands[b].lo[r] ? ham_bands[b].lo[r] : hz > ham_bands[b].hi[r] ? ham_bands[b].hi[r] : hz;
}

uint32_t bandplan_cw_start(int b, region_t r)
{
    return b >= 0 && b < HAM_BANDS && cw_start[b] ? bandplan_clamp(cw_start[b], b, r) : 0u;
}

uint32_t bandplan_cw_tune(uint32_t now, uint32_t want, int d, region_t r)
{
    int b = bandplan_cw_find(now, r);
    if (b >= 0) {
        return bandplan_clamp(want ? want : now, b, r);
    }
    return bandplan_cw_start(d ? bandplan_cw_next(now, d, r) : HB_10M, r);
}

int bandplan_cw_find(uint32_t hz, region_t r)
{
    int b = bandplan_find(hz, r);
    return b >= 0 && cw_start[b] ? b : -1;
}

static void cw_edges(int i, uint32_t *lo, uint32_t *hi, const void *ctx)
{
    region_t r = *(const region_t *)ctx;
    *lo = ham_bands[cw_bands[i]].lo[r];
    *hi = ham_bands[cw_bands[i]].hi[r];
}

int bandplan_cw_next(uint32_t hz, int d, region_t r)
{
    r = (unsigned)r < REGIONS ? r : REGION_1;
    int b = bandplan_cw_find(hz, r), in = -1;
    for (int i = 0; b >= 0 && i < CW_BANDS; i++) {
        in = cw_bands[i] == b ? i : in;
    }
    return cw_bands[band_next(CW_BANDS, in, hz, d, cw_edges, &r)];
}

bool bandplan_cb(uint32_t lo, uint32_t hi) { return lo <= CB_HI_HZ && hi >= CB_LO_HZ; }

bool bandplan_tx_ok(uint32_t lo, uint32_t hi, region_t r)
{
    if (lo > hi || bandplan_cb(lo, hi)) {
        return false;
    }
    int b = bandplan_find(lo, r);
    return b >= 0 && ham_bands[b].tx_hw && hi <= ham_bands[b].hi[r];
}

const dig_freq_t dig_freqs[] = {
    {1840000, DIG_FT8, HB_160M},   {3573000, DIG_FT8, HB_80M},    {5357000, DIG_FT8, HB_60M},
    {7074000, DIG_FT8, HB_40M},    {10136000, DIG_FT8, HB_30M},   {14074000, DIG_FT8, HB_20M},
    {18100000, DIG_FT8, HB_17M},   {21074000, DIG_FT8, HB_15M},   {24915000, DIG_FT8, HB_12M},
    {28074000, DIG_FT8, HB_10M},   {50313000, DIG_FT8, HB_6M},    {144174000, DIG_FT8, HB_2M},
    {432174000, DIG_FT8, HB_70CM},
    {3575000, DIG_FT4, HB_80M},    {7047500, DIG_FT4, HB_40M},    {10140000, DIG_FT4, HB_30M},
    {14080000, DIG_FT4, HB_20M},   {18104000, DIG_FT4, HB_17M},   {21140000, DIG_FT4, HB_15M},
    {24919000, DIG_FT4, HB_12M},   {28180000, DIG_FT4, HB_10M},   {50318000, DIG_FT4, HB_6M},
    {144170000, DIG_FT4, HB_2M},
};
const int dig_freqs_n = (int)(sizeof dig_freqs / sizeof dig_freqs[0]);
