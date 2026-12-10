/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The radio task: owns the Si4732, both BK4829s and the RF path. Band changes, calibration and transmissions are
 * requests that it carries out at the right moment of the slot. */
#ifndef RADIO_H
#define RADIO_H
#include <stdbool.h>
#include <stdint.h>

typedef enum { RS_INIT = 0, RS_RX, RS_TX, RS_CAL, RS_ERROR } radio_state_t;

typedef struct {
    radio_state_t state;
    int32_t tx_slot;      /* slot of the current / last transmission */
    uint32_t tx_ms;       /* how long it was keyed */
    int tx_rc;            /* ft8tx_run's result, 0 = sent */
    int32_t tx_start_ms;  /* first symbol, ms after the slot start */
    char tx_text[36];
    int32_t cal_hz[3];    /* last calibration: the three measurements' errors, Hz at the dial */
    const char *err;      /* last error, NULL if none */
} radio_status_t;

void radio_start(void);
radio_status_t radio_status(void);

void radio_set_band(int band);  /* retune now (and calibrate at the next free slot if cal_auto) */
void radio_calibrate(void);     /* at the next slot with no TX */
void radio_set_qrg(uint32_t hz); /* own dial frequency (QRG_MIN_HZ..QRG_MAX_HZ), and switch to it */
void radio_cal_mode(int drive); /* -1: BK stage B1 without the PA (default); else the PA at this drive */
void radio_tune(bool on);       /* steady carrier for an antenna tuner: on (30 s at most) / off now */
int32_t radio_tune_left_ms(void); /* ms of tuning left, -1 when not tuning */
void radio_halt(void);          /* stops a transmission at once (and the sequencer's TX enable) */
bool radio_busy(void);          /* keyed or calibrating */

/* For the console: run something that needs the radio's bus in the radio task. */
typedef void (*radio_fn_t)(void *arg);
bool radio_call(radio_fn_t fn, void *arg, uint32_t timeout_ms);

#endif
