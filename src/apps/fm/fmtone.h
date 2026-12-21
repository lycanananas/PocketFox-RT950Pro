/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* FM: sub-tones (CTCSS, DCS), the bands, steps and repeater shifts. No dependencies (host test tests/fmtone_test.c).
 *
 * A tone as saved (fm_vfo_cfg_t.tone_rx / tone_tx): 0 none; 1..FM_CTCSS_N a CTCSS tone (index + 1 into
 * fm_ctcss_dhz); FM_DCS | code, the 9-bit code (the octal digits' value, 023 = 19), FM_DCS_INV for the inverted
 * polarity. BK4829 words (Beken's register table, values as documented by other open RT-950 projects):
 * the CTCSS generator (REG_71) Hz x 10.32444, the CTCSS detector (REG_07) tenths of Hz x 2.064888, the DCS
 * word (REG_08) the 12 data bits (0x800 | code) and 11 parity bits of the Golay (23,12) code. */
#ifndef FMTONE_H
#define FMTONE_H
#include <stdbool.h>
#include <stdint.h>

#ifndef FM_DCS
#define FM_DCS     0x8000u
#define FM_DCS_INV 0x4000u
#endif
#define FM_CTCSS_N 50
#define FM_DCS_N   104
#define FM_TONES   (1 + FM_CTCSS_N + 2 * FM_DCS_N) /* none, CTCSS, DCS normal, DCS inverted */

extern const uint16_t fm_ctcss_dhz[FM_CTCSS_N]; /* tenths of Hz: 670 .. 2541 */
extern const uint16_t fm_dcs_codes[FM_DCS_N];   /* 9-bit codes, 023 .. 754 octal */

bool fm_tone_valid(uint16_t t);
uint16_t fm_tone_step(uint16_t t, int d);     /* none -> CTCSS -> DCS N -> DCS I, wrapping */
const char *fm_tone_name(uint16_t t, char *b, int n); /* "Off", "88.5", "D023N", "D023I" */
/* "88.5", "D023N" / "D023I" / "D023" (normal) or "off": false if not a tone of the lists */
bool fm_tone_parse(const char *s, uint16_t *t);

uint16_t fm_ctcss_tx_word(uint16_t dhz);
uint16_t fm_ctcss_rx_word(uint16_t dhz);
uint32_t fm_dcs_word(uint16_t code9); /* 23 bits: data | parity << 12 */

/* The bands of the FM app. VFO A: chip 0 (2 m). VFO B: chip 1, 70 cm or 10 m. Receive ranges, wider than the
 * amateur bands (repeater outputs, PMR next door); transmit only where bandplan_tx_ok says. */
typedef enum { FMB_10M = 0, FMB_2M, FMB_70CM, FM_BANDS } fm_band_t;
typedef struct {
    const char *name;
    uint32_t lo, hi;     /* receive */
    uint32_t dflt;       /* a first frequency */
    int32_t shift;       /* the usual repeater offset (signed: TX = RX + shift) */
    uint8_t step;        /* the usual step (index into fm_steps) */
} fm_band_info_t;
extern const fm_band_info_t fm_bands[FM_BANDS];
int fm_band_of(uint32_t hz); /* -1 outside every FM band */

#define FM_STEPS 8
extern const uint32_t fm_steps[FM_STEPS]; /* Hz: 1k 2.5k 5k 6.25k 10k 12.5k 20k 25k */

/* The usual repeater offset for an output frequency hz in the region index (0: Region 1; 0 Hz: simplex). 2 m:
 * Region 1 and 3 145.6-145.8 MHz -600 kHz; Region 2 146-147 and 145.1-145.5 -600 kHz, 147-148 +600 kHz. 70 cm:
 * Region 1 438.65-439.425 -7.6 MHz; else 442-445 +5 MHz, 447-450 -5 MHz. 10 m: 29.62-29.69 MHz -100 kHz. */
int32_t fm_shift_dflt(uint32_t hz, int region);

#endif
