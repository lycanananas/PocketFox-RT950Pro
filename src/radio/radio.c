/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "radio.h"
#include "radio_app.h"
#include "app.h"
#include "bk4829.h"
#include "bkrx.h"
#include "board.h"
#include "console.h"
#include "rfpath.h"
/* The FT8 app, still used by the radio itself: ft8radio (its transmitter, asked every 10 ms), ft8tx (the keyed
 * tone for calibration and the tune signal), rx (the tone measured on the waterfall, slots not decoded), qso (the
 * sequencer off while tuning). AGENTS.md, Source layout. */
#include "ft8radio.h"
#include "ft8tx.h"
#include "qso.h"
#include "rx.h"
#include "si4732.h"
#include "txleak.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#include <stdlib.h>
#include <string.h>

#define SI_CORR_DEFAULT 51000 /* ppb: this radio's Si4732 before calibration */
#define SI_VOLUME       56u

/* Calibration: BK4829 chip 1 keyed (PA stage at CAL_DRIVE, path hf) on a 10 Hz step near dial + 1 kHz with FT8 tone mantissa 22,
 * heard by the Si4732 as a tone near 1 kHz. */
#define CAL_M          22u
#define CAL_OFFSET_HZ  940u   /* carrier above the dial */
#define CAL_SETTLE_MS  350u
#define CAL_ROWS       8u     /* 640 ms */
#define CAL_REPS       3
#define CAL_BAND_MS    10000u /* after the last band change (band key or leaving the menu) */
#define CAL_LONG_MS    8000u  /* a calibration lasts about 7.3 s */


SemaphoreHandle_t radio_lock;
radio_status_t radio_rs;
static volatile int band_req = -1;
static volatile bool cal_req;      /* calibrate as soon as possible (side key 1, console, Status) */
static bool cal_band_wait;         /* calibrate at cal_band_at: the band changed */
static TickType_t cal_band_at;
static uint32_t cal_tick[NBAND_SEL];
static volatile radio_fn_t call_fn;
static void *volatile call_arg;
static TaskHandle_t call_waiter, radio_task_h;
volatile bool ft8tx_abort;
/* Calibration reference. The PA stage at a low drive (path hf; the Si4732 hears it by leakage) is what we transmit
 * with, so RX lands exactly on our own TX (3 readings within 0.2 Hz). Stage B1 without the PA (path si-am) was off
 * from the PA's frequency by a different 250-500 Hz at every power-up (measured 2026-12-09). */
#define CAL_DRIVE 0x40
static int cal_drive = CAL_DRIVE; /* -1: B1 without PA (path si-am); else PA drive (path hf) */

radio_status_t radio_status(void)
{
    xSemaphoreTake(radio_lock, portMAX_DELAY);
    radio_status_t s = radio_rs;
    xSemaphoreGive(radio_lock);
    return s;
}

void radio_set_state(radio_state_t s, const char *err)
{
    xSemaphoreTake(radio_lock, portMAX_DELAY);
    radio_rs.state = s;
    if (err) {
        radio_rs.err = err;
    }
    xSemaphoreGive(radio_lock);
}

/* back to s after a success: the last error no longer applies */
void radio_clear_state(radio_state_t s)
{
    xSemaphoreTake(radio_lock, portMAX_DELAY);
    radio_rs.state = s;
    radio_rs.err = NULL;
    xSemaphoreGive(radio_lock);
}

void radio_set_band(int band)
{
    if (band >= 0 && band < NBAND_SEL) {
        band_req = band;
    }
}

void radio_set_qrg(uint32_t hz)
{
    if (hz < QRG_MIN_HZ || hz > QRG_MAX_HZ) {
        return;
    }
    cfg.qrg_hz = hz;
    bandcal[BAND_QRG].valid = 0; /* another frequency: calibrate (or take over the correction) again */
    band_req = BAND_QRG;
}

void radio_calibrate(void) { cal_req = true; }


/* ---- speaker ---- */
/* Receiver audio on the speaker: the shared audio stage (PB8) and the amplifier (PE4). The Si4732's output feeds the
 * ADC whether or not they are on; the radio's volume knob sets the level. Off before every key (TX, calibration,
 * tuning) and while one lasts. */
static volatile bool spk_ready; /* set by the UI once the boot splash is gone */

void radio_speaker_ready(void) { spk_ready = true; }

void radio_speaker(bool on)
{
    static int8_t now = -1;
    if (now != (int8_t)on) {
        board_sw_set(SW_AMP, on);
        now = (int8_t)on;
    }
}

/* ---- tuning carrier ---- */
static volatile bool tune_req, tune_on;
static volatile uint32_t tune_left_ms;

void radio_tune(bool on)
{
    if (on) {
        tune_req = true;
    } else {
        ft8tx_abort = true;
    }
}

int32_t radio_tune_left_ms(void) { return tune_on ? (int32_t)tune_left_ms : -1; }

/* A steady carrier at the dial + 1500 Hz, TXPA_TUNE_MAX_MS at most, until radio_tune(false) or radio_halt(). */
static void tune(void)
{
    uint32_t hz = (band_dial(cfg.band) + 1500u - 56u) / 10u * 10u;
    if (!band_tx_ok(cfg.band) || !txleak_ham_band(hz)) {
        radio_set_state(RS_RX, "Tune: not an amateur band");
        return;
    }
    if (txleak_pause_left_ms() > 0u) {
        radio_set_state(RS_RX, "Tune: wait, pause after TX");
        return;
    }
    qso_halt(); /* the sequencer stays off while tuning */
    rx_skip_slot(utc_slot());
    ft8tx_abort = false;
    radio_speaker(false);
    if (path_set(PATH_HF) != PATH_OK) {
        radio_set_state(RS_RX, "Tune: relay");
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(20)); /* relay settle */
    xSemaphoreTake(radio_lock, portMAX_DELAY);
    radio_rs.state = RS_TX;
    strcpy(radio_rs.tx_text, "TUNE");
    radio_rs.tx_slot = utc_slot();
    xSemaphoreGive(radio_lock);
    TickType_t t0 = xTaskGetTickCount();
    int32_t tm = ft8tx_tune_start(hz, power_drive(cfg.power, hz));
    if (tm < 0) {
        ft8tx_cal_stop();
        radio_rx_path();
        radio_set_state(RS_RX, "Tune: refused");
        if (cfg.uart_log) {
            console_printf("K tune refused %ld\r\n", (long)tm);
        }
        return;
    }
    tune_on = true;
    uint32_t held = 0;
    while (!ft8tx_abort && txleak_keyed() && held < TXPA_TUNE_MAX_MS) {
        vTaskDelay(pdMS_TO_TICKS(50));
        held = (uint32_t)((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS);
        tune_left_ms = held < TXPA_TUNE_MAX_MS ? TXPA_TUNE_MAX_MS - held : 0;
        rx_skip_slot(utc_slot());
    }
    ft8tx_cal_stop();
    tune_on = false;
    ft8tx_abort = false;
    xSemaphoreTake(radio_lock, portMAX_DELAY);
    radio_rs.tx_ms = held;
    xSemaphoreGive(radio_lock);
    radio_rx_path();
    radio_si_retune();
    radio_clear_state(RS_RX);
    if (cfg.uart_log) {
        console_printf("K tune %lu ms\r\n", (unsigned long)held);
    }
}

void radio_cal_mode(int drive) { cal_drive = drive; }

/* (test) receive on a BK4829 */
typedef struct {
    int chip;
    uint32_t hz;
    int prof;
    uint16_t gain;
    const char *err;
} bkrx_req_t;

static void bkrx_call(void *arg)
{
    bkrx_req_t *r = arg;
    r->err = NULL;
    if (radio_rs.state != RS_RX || tune_on) {
        r->err = "radio busy";
        return;
    }
    if (r->chip < 0) {
        if (bkrx_active()) {
            bkrx_stop();
            si_volume(SI_VOLUME);
            radio_si_retune();
        }
        return;
    }
    r->err = bkrx_start(r->chip, r->hz, (bkrx_prof_t)r->prof, r->gain);
}

const char *radio_bkrx(int chip, uint32_t hz, int prof, uint16_t gain12)
{
    static bkrx_req_t r; /* static: a late call (after a timeout) must not write a dead stack frame */
    r = (bkrx_req_t){chip, hz, prof, gain12, NULL};
    if (!radio_call(bkrx_call, &r, 15000)) {
        return "timeout";
    }
    return r.err;
}

void radio_halt(void)
{
    ft8tx_abort = true;
}

bool radio_busy(void) { return radio_rs.state == RS_TX || radio_rs.state == RS_CAL; }

bool radio_call(radio_fn_t fn, void *arg, uint32_t timeout_ms)
{
    if (call_fn) {
        return false;
    }
    call_waiter = xTaskGetCurrentTaskHandle();
    ulTaskNotifyTake(pdTRUE, 0);
    call_arg = arg;
    call_fn = fn;
    xTaskNotifyGive(radio_task_h);
    if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(timeout_ms))) {
        return false;
    }
    return true;
}

void radio_si_retune(void)
{
    const bandcal_t *c = &bandcal[cfg.band];
    for (int b = 0; !c->valid && b < NBAND_SEL; b++) {
        if (bandcal[b].valid) {
            c = &bandcal[b]; /* the crystal's error in ppb: the same on every band */
        }
    }
    si_set_corr_ppb(c->valid ? c->ppb : SI_CORR_DEFAULT);
    si_tune(band_dial(cfg.band));
}

bool radio_rx_path(void)
{
    if (path_get() != PATH_SI_AM) {
        return path_set(PATH_SI_AM) == PATH_OK;
    }
    return true;
}

static bool radio_init(void)
{
    for (int n = 0; n < BK_CHIPS; n++) {
        if (bk_detect(n) && bk_init(n)) {
            bk_af(n, BK_AF_MUTE);
        }
    }
    if (!bk_present(1)) {
        radio_set_state(RS_ERROR, "BK4829 chip 1 absent");
    }
    if (path_set(PATH_SI_AM) != PATH_OK) {
        radio_set_state(RS_ERROR, "path si-am");
        return false;
    }
    si_set_khz_ppb(SI_CORR_DEFAULT);
    si_err_t e = si_power_up(SI_SSB);
    if (e == SI_OK) {
        e = si_ssb_sideband(true);
    }
    if (e == SI_OK) {
        e = si_volume(SI_VOLUME);
    }
    if (e != SI_OK) {
        radio_set_state(RS_ERROR, si_strerror(e));
        return false;
    }
    radio_si_retune();
    return true;
}

/* ---- calibration ---- */
static int cmp_i32(const void *a, const void *b)
{
    int32_t x = *(const int32_t *)a, y = *(const int32_t *)b;
    return (x > y) - (x < y);
}

static void calibrate(int32_t slot)
{
    int b = cfg.band;
    uint32_t dial = band_dial(b); /* calibration keys (short, low drive) work anywhere 18-30 MHz */
    if (dial < QRG_TX_MIN_HZ) {
        return; /* receive only: the correction of another band is used (si_retune) */
    }
    uint32_t fref = dial + CAL_OFFSET_HZ;
    if (fref + 100u > QRG_MAX_HZ) {
        return; /* the key (carrier + tone) would be above 30 MHz: the top 1 kHz is not calibrated */
    }
    radio_set_state(RS_CAL, NULL);
    /* not decoded: this slot, and the next one if the calibration runs into it */
    rx_skip_slots(slot, slot + ((utc_ms() % RX_SLOT_MS) + CAL_LONG_MS >= RX_SLOT_MS ? 1 : 0));
    int32_t err_mhz[CAL_REPS];
    int good = 0;
    int32_t tone_mhz = (int32_t)(FT8TX_TONE_B * (1.0f + (float)CAL_M / 256.0f) * 1000.0f + 0.5f);
    radio_speaker(false);
    if (cal_drive >= 0 && path_set(PATH_HF) != PATH_OK) {
        radio_set_state(RS_RX, "calibration: relay");
        return;
    }
    if (cal_drive >= 0) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    uint32_t held_ms = 0;
    for (int k = 0; k < CAL_REPS; k++) {
        if (k > 0) {
            /* txleak's pause after a key: TXLEAK_PAUSE_MS, or as long as the key was held if longer */
            vTaskDelay(pdMS_TO_TICKS((held_ms > TXLEAK_PAUSE_MS ? held_ms : TXLEAK_PAUSE_MS) + 100u));
        }
        TickType_t t_on = xTaskGetTickCount();
        int32_t tm = ft8tx_cal_start(fref, CAL_M, cal_drive);
        if (tm < 0) {
            ft8tx_cal_stop();
            if (cfg.uart_log) {
                console_printf("C key failed %ld: %s\r\n", (long)tm,
                               tm <= -100 ? txleak_strerror((txleak_err_t)(-100 - tm)) : "already keyed");
            }
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(CAL_SETTLE_MS));
        uint32_t f = rx_measure_tone(CAL_OFFSET_HZ - 300u, CAL_OFFSET_HZ + 400u, CAL_ROWS);
        ft8tx_cal_stop();
        held_ms = (uint32_t)((xTaskGetTickCount() - t_on) * portTICK_PERIOD_MS);
        if (cfg.uart_log) {
            console_printf("C %s rep %d tone %lu mHz std %d cHz\r\n", band_name(b), k, (unsigned long)f, (int)(rx_meas_std * 100.0f));
        }
        if (f) {
            /* expected: CAL_OFFSET_HZ + tone; heard higher = the Si's zero-beat is below the dial */
            err_mhz[good++] = (int32_t)f - (int32_t)(CAL_OFFSET_HZ * 1000u) - tone_mhz;
        }
    }
    if (cal_drive >= 0) {
        radio_rx_path();
    }
    if (good == CAL_REPS) {
        qsort(err_mhz, (size_t)good, sizeof err_mhz[0], cmp_i32);
        int32_t e = err_mhz[good / 2];
        /* zero-beat low by e: the Si runs fast by e/dial more than corrected */
        int32_t ppb_old = bandcal[b].valid ? bandcal[b].ppb : SI_CORR_DEFAULT;
        int64_t resid = -(int64_t)e * 1000000 / (int64_t)dial;
        bandcal[b].ppb = (int32_t)(ppb_old + resid);
        int64_t total_hz = ((int64_t)bandcal[b].ppb - SI_CORR_DEFAULT) * dial / 1000000000; /* vs the default */
        bandcal[b].hz = (int16_t)total_hz;
        bandcal[b].valid = 1;
        bandcal[b].when_s = (uint32_t)((utc_ms() / 1000u) % 86400u);
        xSemaphoreTake(radio_lock, portMAX_DELAY);
        for (int k = 0; k < CAL_REPS; k++) {
            radio_rs.cal_hz[k] = (err_mhz[k] + (err_mhz[k] >= 0 ? 500 : -500)) / 1000;
        }
        xSemaphoreGive(radio_lock);
        radio_si_retune();
        radio_clear_state(RS_RX);
    } else {
        radio_set_state(RS_RX, "calibration: no tone");
    }
    cal_tick[b] = xTaskGetTickCount();
}


/* Minutes between automatic calibrations of the band in use; 0: none. cfg.cal_auto: CAL_OFF, CAL_30 (the
 * default), CAL_START (at start and band change only), CAL_15, CAL_60. */
static uint32_t cal_every_min(void)
{
    switch (cfg.cal_auto) {
    case CAL_15: return 15u;
    case CAL_30: return 30u;
    case CAL_60: return 60u;
    default: return 0u;
    }
}

static void radio_task(void *arg)
{
    (void)arg;
    if (radio_init()) {
        radio_set_state(RS_RX, NULL);
        if (cfg.cal_auto != CAL_OFF) {
            calibrate(utc_slot()); /* first thing, not waiting for a slot: nothing is sent yet */
        }
    }
    TickType_t rsq_tick = 0;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
        if (call_fn) {
            radio_fn_t f = call_fn;
            f(call_arg);
            call_fn = NULL;
            xTaskNotifyGive(call_waiter);
        }
        if (radio_rs.state == RS_ERROR || radio_rs.state == RS_INIT) {
            continue;
        }
        radio_speaker(spk_ready && !cfg.spk_off && radio_rs.state == RS_RX && !tune_on);
        if (bkrx_active()) {
            continue; /* (test) receiving on a BK4829: nothing else until it is stopped */
        }
        if (radio_rs.state == RS_RX && !tune_on && (TickType_t)(xTaskGetTickCount() - rsq_tick) >= pdMS_TO_TICKS(1000)) {
            rsq_tick = xTaskGetTickCount();
            si_rsq_t q;
            if (si_rsq(&q) == SI_OK) {
                radio_rs.rssi = q.rssi;
                radio_rs.rx_snr = q.snr;
            }
        }
        if (tune_req) {
            tune_req = false;
            tune();
            continue;
        }
        if (band_req >= 0) {
            cfg.band = (uint8_t)band_req;
            band_req = -1;
            radio_si_retune();
            /* 10 s after the last change: someone stepping through the bands is not keyed on every one */
            cal_band_wait = cfg.cal_auto != CAL_OFF && !bandcal[cfg.band].valid;
            cal_band_at = xTaskGetTickCount() + pdMS_TO_TICKS(CAL_BAND_MS);
        }
        uint64_t now = utc_ms();
        int32_t slot = (int32_t)(now / RX_SLOT_MS);
        uint32_t pos = (uint32_t)(now % RX_SLOT_MS);
        if (ft8radio_poll(slot, pos)) {
            continue; /* the FT8 app transmitted */
        }
        /* calibration. Asked for, or after a band change: now, unless we transmit (then at the start of a slot
         * we do not transmit in). Every 15/30/60 min: at the start of such a slot. */
        TickType_t tk = xTaskGetTickCount();
        if (cal_band_wait && (int32_t)(tk - cal_band_at) >= 0) {
            cal_band_wait = false;
            cal_req = cal_req || !bandcal[cfg.band].valid;
        }
        uint32_t every = cal_every_min();
        bool due = every && bandcal[cfg.band].valid && !cal_band_wait &&
                   (uint32_t)(tk - cal_tick[cfg.band]) > pdMS_TO_TICKS(every * 60u * 1000u);
        if (cal_req || due) {
            bool tx_here;
            bool sending = ft8radio_sending(slot, &tx_here);
            bool start = pos > 200u && pos < 1500u;
            if ((cal_req && !sending) || (start && !tx_here)) {
                cal_req = false;
                calibrate(slot);
            }
        }
    }
}

void radio_start(void)
{
    radio_lock = xSemaphoreCreateMutex();
    radio_rs.state = RS_INIT;
    radio_rs.tx_slot = INT32_MIN;
    xTaskCreate(radio_task, "radio", 640, NULL, PRIO_RADIO, &radio_task_h);
}
