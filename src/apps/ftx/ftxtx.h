/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* FT8 symbols on the PA stage: 8-GFSK, 6.25 baud, BT 2 (the FT8 pulse); FT4: 4-GFSK, 20.83 baud, BT 1; through the BK4829's
 * tone generator held at a fixed phase and REG_40's mantissa (d = K * 2^E * (1 + m/256), measured 2026-12-09).
 * The caller gives the tone-0 mantissa and the mantissa step per tone, both x16. */
#ifndef FTXTX_H
#define FTXTX_H

#include <stdint.h>

/* Tone k of the BK4829 tone generator: carrier + B (1 + m/256) Hz, REG_40 exponent 2 (measured with an SDR). */
#define FTXTX_TONE_B 55.33f

#define FT8_SYMBOLS 79
#define FT4_SYMBOLS 105
#define WSPR_TX_SYMBOLS 162
#define FTX_SYMBOLS_MAX WSPR_TX_SYMBOLS

typedef struct {
    uint32_t hz;      /* carrier (REG_38/39) */
    uint8_t drive;    /* PA drive */
    uint8_t exp;      /* REG_40[10:8] */
    uint32_t m0_x16;  /* tone 0's mantissa x16 */
    uint32_t step_x16;/* mantissa per tone x16 */
    const uint8_t *sym; /* the whole message, FT8_SYMBOLS (FT4_SYMBOLS) */
    uint8_t ft4;        /* FT4: 105 symbols of 48 ms, BT 1 */
    uint8_t wspr;       /* WSPR: 162 symbols of 8192 / 12000 s, 4-FSK, no shaping (the generator's phase runs on) */
    uint32_t first;     /* start with this symbol (a late start); the ones before are not sent */
} ftxtx_t;

/* 0 sent; <0 refused or cut (see the message printed). Blocks for the whole message (WSPR: 110.6 s). */
int ftxtx_run(const ftxtx_t *p, uint32_t *keyed_ms);

/* From another task, during ftxtx_run: carry on with another message (as many symbols, kept by the caller until
 * the run ends). At the next symbol boundary the symbols still to come are replaced, if every symbol already sent
 * (or about to be: the pulse reaches 2 symbols ahead) is the same in both; otherwise the old message goes on. */
void ftxtx_swap(const uint8_t *sym);
/* After the run: FTXTX_SWAP_NONE (none asked), _DONE (the new message went out), _LATE (refused: too late). */
enum { FTXTX_SWAP_NONE = 0, FTXTX_SWAP_DONE, FTXTX_SWAP_LATE };
int ftxtx_swap_result(void);
void ftxtx_swap_clear(void);

/* Also used by the radio itself (radio.c): to be moved to src/radio/ with the keying they share. */
/* Calibration reference: tone m held; drive < 0: stage B1 without the PA (path si-am), else the PA stage at that
 * drive (path hf). Returns the tone offset in mHz, < 0 on error. */
int32_t ftxtx_cal_start(uint32_t hz, uint8_t m, int drive);
void ftxtx_cal_stop(void);
/* Tuning carrier: tone 0 held at `hz` on the PA stage, at most TXPA_TUNE_MAX_MS (amateur bands only); stop with
 * ftxtx_cal_stop. */
int32_t ftxtx_tune_start(uint32_t hz, uint8_t drive);

#endif
