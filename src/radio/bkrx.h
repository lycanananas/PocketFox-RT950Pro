/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* (Test) Receive on a BK4829 instead of the Si4732: the receive audio on PA2 then comes from the BK chip, and the
 * normal FT8 waterfall and decoder run on it. Runs in the radio task (radio_call). While active the radio task
 * does nothing else: no calibration, no transmission, no band change. */
#ifndef BKRX_H
#define BKRX_H
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    BKRX_FM = 0, /* stock FM receive, AF route 1 (baseline) */
    BKRX_SSB,    /* SSB demodulator: AF route 5 and the "USB" register profile known from BK4819 radios */
    BKRX_RAW,    /* as BKRX_SSB with the RX AF filters bypassed */
    BKRX_R13,    /* FM receive set-up, AF route 13 */
    BKRX_R15,    /* FM receive set-up, AF route 15 */
    BKRX_DSB,    /* the HF receiver (cfg.rx): FM set-up, narrow, AFC off, AF route 5 (flat): DSB around the dial */
    BKRX_PROFILES
} bkrx_prof_t;

const char *bkrx_prof_name(int p);
/* chip 0/1, hz (multiple of 10), REG_48 low 12 bits (AF gain); returns NULL or an error. Radio task only. */
const char *bkrx_start(int chip, uint32_t hz, bkrx_prof_t prof, uint16_t gain12);
/* The chip that receives (bkrx_start) to hz, keeping its profile: only the frequency and a relock (a knob step).
 * false: none receives, or hz needs the other chip (then bkrx_start). Radio task only. */
bool bkrx_retune(uint32_t hz);
void bkrx_stop(void); /* back to the Si4732 (the caller retunes it). Radio task only. */
bool bkrx_active(void);
int bkrx_chip(void);

#endif
