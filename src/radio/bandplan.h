/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Amateur band plan by IARU region, the transmit lock and the common FT8 / FT4 frequencies.
 * The one place that says where the radio may transmit: TX only inside an amateur band of the chosen region,
 * only on the bands this firmware already keys (hardware tested), and never on CB (26-28 MHz, any region).
 * No dependencies: built into the firmware and into the host test (tests/bandplan_test.c). */
#ifndef BANDPLAN_H
#define BANDPLAN_H
#include <stdbool.h>
#include <stdint.h>

typedef enum { REGION_1 = 0, REGION_2, REGION_3, REGIONS } region_t;
extern const char *const region_names[REGIONS]; /* "Region 1" ... */

typedef enum {
    HB_160M = 0, HB_80M, HB_60M, HB_40M, HB_30M, HB_20M, HB_17M, HB_15M, HB_12M, HB_10M, HB_6M, HB_2M, HB_70CM,
    HAM_BANDS
} ham_band_t;

typedef struct {
    const char *name;         /* "10m", "70cm" (ADIF band names) */
    uint32_t lo[REGIONS];     /* Hz, band edges per region (the IARU allocation; a country may allow less) */
    uint32_t hi[REGIONS];
    uint8_t tx_hw;            /* this firmware may key the transmitter here (tested path) */
} ham_band_info_t;
extern const ham_band_info_t ham_bands[HAM_BANDS];

/* CB (11 m): never transmit, whatever the region or the band table says. */
#define CB_LO_HZ 26000000u
#define CB_HI_HZ 27999999u

/* The amateur band that holds hz in the region, or -1. */
int bandplan_find(uint32_t hz, region_t r);
/* The band name for any region (the widest edges), for logs: "17m", or NULL outside every amateur band. */
const char *bandplan_name(uint32_t hz);
/* The whole span lo..hi Hz (an emission) lies in one amateur band of the region, on a band we may key, and
 * not in CB. */
bool bandplan_tx_ok(uint32_t lo, uint32_t hi, region_t r);
/* lo..hi touches the CB range. */
bool bandplan_cb(uint32_t lo, uint32_t hi);

/* The CW app: the HF amateur bands only (160 m to 10 m, the Si4732's range), with the usual CW segment start. */
#define HB_HF_LAST HB_10M
uint32_t bandplan_cw_start(int b, region_t r); /* where a band change lands: in the band's CW segment */
/* The HF amateur band holding hz in the region, or -1. */
int bandplan_hf_find(uint32_t hz, region_t r);
/* The HF band after (d > 0) or before (d < 0) hz, wrapping: the band hz is in, else the next one above / below. */
int bandplan_hf_next(uint32_t hz, int d, region_t r);
/* hz held inside band b of the region (its edges). */
uint32_t bandplan_clamp(uint32_t hz, int b, region_t r);
/* The CW app's one rule: where it may be. `want` (0: none) from `now` in direction d: inside the band `now` is in
 * (held at its edges); else the CW segment of the next band in direction d (d 0: 10 m). The whole band, not only its
 * CW segment, as the TX gate allows (the maintainer, 2026-12-22). */
uint32_t bandplan_cw_tune(uint32_t now, uint32_t want, int d, region_t r);

/* Common FT8 / FT4 dial frequencies (USB). Users add their own in the settings later. */
typedef enum { DIG_FT8 = 0, DIG_FT4, DIG_MODES } dig_mode_t;
typedef struct {
    uint32_t dial; /* Hz */
    uint8_t mode;  /* dig_mode_t */
    uint8_t band;  /* ham_band_t */
} dig_freq_t;
extern const dig_freq_t dig_freqs[];
extern const int dig_freqs_n;

#endif
