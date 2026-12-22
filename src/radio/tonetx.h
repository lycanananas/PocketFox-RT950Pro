/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Keying through the BK4829's tone generator (the radio's, for every mode that sends tones): the TX filters
 * bypassed (a DC path through the tone generator), REG_40 sets the tone (d = K * 2^E * (1 + m/256), measured
 * 2026-12-09), the generator on at a fixed phase. FT8 / FT4 messages (src/apps/ftx/ftxtx.c), the calibration
 * reference and the tuning carrier key this way. The chip: 0 on 2 m, 1 on HF and 70 cm (rf_chip, rfpath.h); the
 * calibration (no PA) always chip 1. Radio task only. */
#ifndef TONETX_H
#define TONETX_H

#include "txleak.h"

#include <stdint.h>

/* Tone m of the generator at REG_40 exponent 2: carrier + B (1 + m/256) Hz (measured with an SDR). */
#define TONETX_TONE_B 55.33f

/* Save the registers it changes, bypass the filters, REG_40 = reg40, key (drive < 0: stage B1 without the PA,
 * path si-am; else the PA stage at that drive, keyed at most max_ms) and turn the phase a quarter (103 ms). Not
 * keyed: the registers back, the error. */
txleak_err_t tonetx_begin(uint32_t hz, int drive, uint32_t max_ms, uint16_t reg40);
void tonetx_reg40(uint16_t v); /* the tone while keyed */
/* Unkey (txleak_stop) and the registers back, tones off first. Nothing begun: just txleak_stop. */
void tonetx_end(void);

/* Calibration reference: tone m held at exponent 2; drive < 0: no PA. Returns the tone's offset in mHz, < 0 on error
 * (-100 - txleak_err_t). Stop with tonetx_end. */
int32_t tonetx_cal_start(uint32_t hz, uint8_t m, int drive);
/* Tuning carrier: tone 0 held at hz on the PA stage, at most TXPA_TUNE_MAX_MS. Stop with tonetx_end. */
int32_t tonetx_tune_start(uint32_t hz, uint8_t drive);

#endif
