/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* FT8 symbols on the PA stage (TXLEAK image only): 8-GFSK, 6.25 baud, BT 2 (the FT8 pulse), through the BK4829's
 * tone generator held at a fixed phase and REG_40's mantissa (d = K * 2^E * (1 + m/256), measured 2026-12-09).
 * The caller gives the tone-0 mantissa and the mantissa step per tone, both x16. */
#ifndef FT8TX_H
#define FT8TX_H

#include <stdint.h>

#define FT8_SYMBOLS 79

typedef struct {
    uint32_t hz;      /* carrier (REG_38/39) */
    uint8_t drive;    /* PA drive */
    uint8_t exp;      /* REG_40[10:8] */
    uint32_t m0_x16;  /* tone 0's mantissa x16 */
    uint32_t step_x16;/* mantissa per tone x16 */
    const uint8_t *sym;
    uint32_t n;
} ft8tx_t;

/* 0 sent; <0 refused or cut (see the message printed). Blocks for the whole message. */
int ft8tx_run(const ft8tx_t *p, uint32_t *keyed_ms);

/* Calibration reference: tone m held; drive < 0: stage B1 without the PA (path si-am), else the PA stage at that
 * drive (path hf). Returns the tone offset in mHz, < 0 on error. */
int32_t ft8tx_cal_start(uint32_t hz, uint8_t m, int drive);
void ft8tx_cal_stop(void);
/* Tuning carrier: tone 0 held at `hz` on the PA stage, at most TXPA_TUNE_MAX_MS (amateur bands only); stop with
 * ft8tx_cal_stop. */
int32_t ft8tx_tune_start(uint32_t hz, uint8_t drive);

#endif
