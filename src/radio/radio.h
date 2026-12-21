/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The radio task: owns the Si4732, both BK4829s and the RF path. Band changes, calibration and the tune signal are
 * requests that it carries out at the right moment of the slot; FT8 transmissions are the FT8 app's
 * (src/apps/ftx/ftxradio.h), run from this task. */
#ifndef RADIO_H
#define RADIO_H
#include <stdbool.h>
#include <stdint.h>

#include "hfrx.h"

#define RADIO_TX_TOO_LATE (-103) /* qso_tx_done rc: the slot had passed by the key; not sent, TX stays on */

typedef enum { RS_INIT = 0, RS_RX, RS_TX, RS_CAL, RS_ERROR } radio_state_t;

typedef struct {
    radio_state_t state;
    int32_t tx_slot;      /* slot of the current / last transmission */
    uint32_t tx_ms;       /* how long it was keyed */
    int tx_rc;            /* ftxtx_run's result, 0 = sent */
    int32_t tx_start_ms;  /* first symbol sent, ms after the slot start */
    uint8_t tx_first;     /* the first symbol sent (0: the whole message; more: started late, the rest sent) */
    char tx_text[36];
    int32_t cal_hz[3];    /* last calibration: the three measurements' errors, Hz at the dial */
    uint8_t rssi;         /* receiver signal level, dBuV (Si4732 RSQ), read once a second in RX */
    uint8_t rx_snr;       /* the Si4732's own SNR estimate, dB */
    const char *err;      /* last error, NULL if none */
} radio_status_t;

void radio_start(void);
radio_status_t radio_status(void);

void radio_set_band(int band);  /* retune now (and calibrate at the next free slot if cal_auto) */
void radio_calibrate(void);     /* at the next slot with no TX */
bool radio_cal_here(int band); /* that band calibrated at the dial it has now (bandcal_t) */
bool radio_band_pending(void);  /* a band asked for and not yet in cfg.band */
void radio_set_qrg(uint32_t hz); /* Custom 1's dial frequency (QRG_MIN_HZ..QRG_MAX_HZ), and switch to it */
/* Custom i (0-3): its dial frequency (0 clears Custom 2-4, not the one in use); use: switch to it. The one in use
 * retunes. False: refused. */
bool radio_set_custom(int i, uint32_t hz, bool use);
void radio_cal_mode(int drive); /* -1: BK stage B1 without the PA (default); else the PA at this drive */
void radio_tune(bool on);       /* steady carrier for an antenna tuner: on (30 s at most) / off now */
int32_t radio_tune_left_ms(void); /* ms of tuning left, -1 when not tuning */
void radio_halt(void);          /* stops a transmission at once, and a tune or CW request not yet keyed */
bool radio_tx_pending(void);    /* a tune or CW request not yet keyed (PTT stops it) */
void radio_speaker_ready(void); /* the speaker may come on (after the boot splash) */
bool radio_busy(void);          /* keyed or calibrating */
/* (test) receive on BK4829 `chip` (-1: back to the Si4732) at hz with a bkrx profile and REG_48 AF gain (12 bits).
 * Returns NULL or an error. */
const char *radio_bkrx(int chip, uint32_t hz, int prof, uint16_t gain12);

/* (test) the BK4829 pilot that keeps the Si4732's BFO on frequency between our transmissions; ref_hz: also
 * measure a tone there after each key (0: no). */
void radio_pilot(bool on, uint16_t ref_hz);

/* What the radio runs, set by the app that runs. RM_IDLE (at start, no app): nothing tuned, no decoding, TX or
 * calibration, the speaker off. RM_FTX: FT8 / FT4 / WSPR on cfg.band (calibrated on entry if the band has no
 * correction). RM_HF: the HF receiver (hfrx.h): the Si4732 receives what radio_hfrx_set asks (AM, USB, LSB, CW).
 * A change stops the sequencer's TX (qso_halt) and any CW message. */
typedef enum { RM_IDLE = 0, RM_FTX, RM_HF, RM_FM } radio_mode_t;
void radio_mode(radio_mode_t m);
radio_mode_t radio_mode_get(void);
bool radio_hfrx_on(void);
void radio_hfrx_set(const hfrx_t *s);
hfrx_t radio_hfrx_get(void);
void radio_cw_rx_changed(void); /* cfg.cw_pitch10 / cw_filter changed: the CW receiver retunes */
int radio_hfrx_err(void); /* the last tune's si_err_t, 0 OK */
/* (test keyer) CW: send text on the HF receiver's frequency when it is in CW mode (its own checks: amateur band we
 * key), at cfg.power. False: one is being sent, or the HF receiver is not running. */
bool radio_cw_send(const char *text);
void radio_cw_speed(int wpm, int weight); /* <= 0 keeps a value */
void radio_cw_get(int *wpm, int *weight, bool *busy, const char **err);
/* CW: calibrate the receiver against our own transmitter here (a short calibration key, 18-30 MHz); the correction
 * holds within 10 kHz of this frequency. radio_cw_fix: the correction in use (false: none here). */
void radio_cw_calibrate(void);
bool radio_cw_fix(int32_t *hz);

/* WSPR transmit (the WSPR app runs): the 162 symbols keyed 1 s into 2-minute period `period` (UTC minutes / 2) with
 * tone 0 at audio_hz over the band's dial, at cfg.power; amateur bands only. False: one is waiting, or WSPR does not run. radio_wspr_pending: the period of the one waiting or
 * being sent (false: none). */
#define WSPR_TX_SYMS 162
bool radio_wspr_send(const uint8_t *sym, uint16_t audio_hz, int32_t period);
bool radio_wspr_pending(int32_t *period);

/* For the console: run something that needs the radio's bus in the radio task. */
typedef void (*radio_fn_t)(void *arg);
bool radio_call(radio_fn_t fn, void *arg, uint32_t timeout_ms);
/* (test) Smooth SSB tuning of the Si4732 to dial hz plus rit (sivfo.h), in the radio task (radio_call). *full: the
 * kHz moved. The next band change tunes the usual way and starts it again. Returns a si_err_t. */
int radio_si_vfo(uint32_t hz, int32_t rit, bool *full, int32_t *khz, int32_t *bfo);
/* (test) The Si4732's error at grid point khz (sivfo.h), Hz heard too low (SIVFO_UNKNOWN: not measured); khz < 0:
 * forget all. In the radio task (radio_call). Returns 0, -1 not a grid point. */
int radio_si_grid(int32_t khz, int32_t *err_hz);
/* (test) Measure the grid points lo..hi kHz with calibration keys (BK4829 into the antenna, path hf switched once;
 * 17-10 m amateur bands only), print each as "grid <kHz> <+Hz>" or "grid <kHz> failed <n>" (-2 Si, -3 outside the
 * bands we key, -4 no tone, -6 implausible). In the radio task. Returns how many, or -2 busy, -5 relay. */
int radio_si_grid_learn(int32_t lo_khz, int32_t hi_khz);

#endif
