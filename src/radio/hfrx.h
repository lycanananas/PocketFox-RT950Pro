/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* HF receiver: the Si4732 as a plain receiver (AM, USB, LSB) from long wave to 30 MHz, no transmitting; the CW app
 * uses the same logic in CW. This file
 * is its logic only (bands, steps, tuning by steps); the radio task tunes the chip (radio_hfrx_*), the UI shows it.
 * No dependencies (tests/hfrx_test.c). */
#ifndef HFRX_H
#define HFRX_H
#include <stdbool.h>
#include <stdint.h>

#define HFRX_MIN_HZ 150000u   /* the chip's AM / SSB range: 149-30000 kHz */
#define HFRX_MAX_HZ 30000000u
#define HFRX_CW_MAX_HZ 450000000u /* CW also on 2 m and 70 cm (the BK4829s); bandplan_cw_find says where exactly */
#define HFRX_MAX(cw) ((cw) ? HFRX_CW_MAX_HZ : HFRX_MAX_HZ)

/* CW: received as USB the pitch (cw_pitch_hz(), app.h) below the frequency shown, so a station on it is heard at the
 * pitch; our CW transmits on it. The RIT moves the receiver only. */
typedef enum { HFRX_AM = 0, HFRX_USB, HFRX_LSB, HFRX_CW, HFRX_MODES } hfrx_mode_t;
#define HFRX_RX_MODES 3 /* the HF receiver app's modes: AM, USB, LSB (CW belongs to the CW app) */
#define HFRX_RIT_MAX  2000 /* Hz, CW */
#define HFRX_RIT_STEP 10

typedef struct {
    uint32_t hz;  /* AM, CW: the carrier; USB / LSB: the dial (zero-beat) */
    uint8_t mode; /* hfrx_mode_t */
    uint8_t step; /* index into hfrx_steps(mode) */
    int16_t rit;  /* CW: Hz the receiver listens above the frequency shown (a station there sounds this much lower) */
} hfrx_t;

typedef struct {
    const char *name; /* "MW", "SW 49m", "40m", "CB" */
    uint16_t lo_khz, hi_khz;
    uint32_t start_hz; /* where a band change lands */
    uint8_t mode;      /* the mode there */
} hfrx_band_t;

extern const hfrx_band_t hfrx_bands[];
extern const int hfrx_nbands;

const char *hfrx_mode_name(int mode);              /* "AM", "USB", "LSB", "CW" */
/* the steps of a mode, Hz, smallest first */
const uint32_t *hfrx_steps(int mode, int *n);
uint32_t hfrx_step_hz(const hfrx_t *s);
/* the default state: 40 m LSB, 7.100 MHz */
hfrx_t hfrx_default(void);
void hfrx_mend(hfrx_t *h, bool cw); /* a saved state: kept if it makes sense, else zeroed (the default) */
/* d steps up (d < 0 down) from s->hz: first onto the step's grid, then on it; held in HFRX_MIN_HZ..HFRX_MAX_HZ */
uint32_t hfrx_tune(const hfrx_t *s, int d);
/* the band hz is in, or -1 */
int hfrx_band_of(uint32_t hz);
/* the band after (d > 0) or before (d < 0) frequency hz, wrapping around */
int hfrx_band_next(uint32_t hz, int d);
/* s moved to band b: its start, mode and the mode's default step */
void hfrx_goto_band(hfrx_t *s, int b);
/* a new mode: the step kept as near in Hz as the new mode allows; AM moves onto the 1 kHz grid */
void hfrx_set_mode(hfrx_t *s, int mode);
/* The HF receiver's filter (the Si4732's): one byte for both, the SSB one in the low nibble, AM's in the high one,
 * each 0 for its default (SSB 3.0 kHz, AM 4.0 kHz), else 1 + its place in the list (narrowest first). */
uint16_t hfrx_bw_hz(uint8_t bw, int mode);         /* the filter's width for mode (AM, else SSB), Hz */
uint8_t hfrx_bw_step(uint8_t bw, int mode, int d); /* d > 0 wider, d < 0 narrower (held at the ends) */
uint8_t hfrx_bw_set(uint8_t bw, int mode, uint32_t hz); /* that width if the list has it, else bw unchanged */
uint8_t hfrx_bw_mend(uint8_t bw);                  /* a saved value: an unknown nibble its default */
/* "14074.00" (kHz, 10 Hz) */
void hfrx_format_khz(uint32_t hz, char *out, int n);

#endif
