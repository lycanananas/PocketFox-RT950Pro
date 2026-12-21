/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "radio.h"
#include "radio_app.h"
#include "agc.h"
#include "app.h"
#include "bandplan.h"
#include "bk4829.h"
#include "bkrx.h"
#include "fmradio.h"
#include "board.h"
#include "console.h"
#include "cwkey.h"
#include "dac1.h"
#include "hfrx.h"
#include "rfpath.h"
/* The FT8 app, still used by the radio itself: ftxradio (its transmitter, asked every 10 ms), ftxtx (the keyed
 * tone for calibration and the tune signal), rx (the tone measured on the waterfall, slots not decoded), qso (the
 * sequencer off while tuning). AGENTS.md, Source layout. */
#include "ftxradio.h"
#include "ftxtx.h"
#include "qso.h"
#include "rx.h"
#include "si4732.h"
#include "sivfo.h"
#include "txleak.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define SI_CORR_DEFAULT 51000 /* ppb: this radio's Si4732 before calibration */
#define SI_VOLUME       56u
/* The BK4829 that receives a dial: chip 0 on 2 m (VHF path), chip 1 on 70 cm (UHF path) and on HF when cfg.rx is
 * RX_BK4829 (HF path); each is also the chip that transmits there. */
static int bk_rx_chip(uint32_t dial) { return dial >= BAND_VU_HZ && dial < 300000000u ? 0 : 1; }
#define BK_RX_GAIN      0x2B8u /* its REG_48 AF gain (12 bits), as measured with (variant C) */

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
static sivfo_t si_vfo; /* (test) smooth SSB tuning, radio_si_vfo */
/* (test) the measured error of each grid point (sivfo.h), until a restart. RAM2 is not cleared at start: si_grid_ok. */
static int16_t si_grid[SIVFO_GRID_N] __attribute__((section(".ram2")));
static bool si_grid_ok;
static volatile radio_fn_t call_fn;
static void *volatile call_arg;
static TaskHandle_t call_waiter, radio_task_h;
volatile bool ftxtx_abort;
/* Calibration reference. The PA stage at a low drive (path hf; the Si4732 hears it by leakage) is what we transmit
 * with, so RX lands exactly on our own TX (3 readings within 0.2 Hz). Stage B1 without the PA (path si-am) was off
 * from the PA's frequency by a different 250-500 Hz at every power-up (measured 2026-12-09). */
#define CAL_DRIVE 0x40
static int cal_drive = CAL_DRIVE; /* -1: B1 without PA (path si-am); else PA drive (path hf) */
static bool rx_bk;                  /* BK4829 chip 1 receives now (cfg.rx, 18-30 MHz) */
static uint8_t rx_applied = 0xFFu;  /* cfg.rx last applied */
static bool bk_test;                /* (test) console bkrx: nothing else runs until it is stopped */
static void pilot_reset(void);
/* What the radio runs (radio_mode_t): asked for (mode_want), in force (mode_on). Nothing runs at start: the apps
 * start it (Home). HF receiver (hfrx.h): hf_set the tuning asked for, hf_new: not applied */
static volatile radio_mode_t mode_want = RM_IDLE;
static radio_mode_t mode_on = RM_IDLE;
static volatile bool hf_new;
static hfrx_t hf_set, hf_now;
static si_err_t hf_err;

/* The BK4829 receives when chosen and the dial is in its range (18 MHz and up: the HF path's transmit range). */
static bool rx_wants_bk(void)
{
    uint32_t d = band_dial(cfg.band);
    return d >= BAND_VU_HZ || (cfg.rx == RX_BK4829 && d >= QRG_TX_MIN_HZ); /* 2 m / 70 cm: only the BK4829s */
}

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
    if (band >= 0 && band < NBAND_SEL && band_dial(band)) { /* never a Custom frequency that is not set */
        band_req = band;
    }
}

bool radio_set_custom(int i, uint32_t hz, bool use)
{
    int b = BAND_QRG + i;
    if (!hz && (cfg.band == b || band_req == b)) {
        return false; /* the one in use (or asked for) is never cleared: its dial would read 0 */
    }
    if (!custom_set(i, hz)) {
        return false;
    }
    bandcal[b].valid = 0; /* another frequency: calibrate (or take over the correction) again */
    if ((use && hz) || cfg.band == b) {
        band_req = b; /* switch to it, or retune the one in use */
    }
    return true;
}

void radio_set_qrg(uint32_t hz) { radio_set_custom(0, hz, true); }

void radio_calibrate(void) { cal_req = true; }

bool radio_band_pending(void) { return band_req >= 0; }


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
/* radio_halt() counts here; a tune or CW request keeps the count it was made at and is not keyed if a halt came
 * after it (a halt between the request and the key would otherwise be lost: the key clears ftxtx_abort). */
static volatile uint32_t halt_epoch, tune_epoch, cw_epoch;
static volatile bool cw_req;
static volatile bool wspr_req; /* a WSPR transmission asked for (radio_wspr_send) */

void radio_tune(bool on)
{
    if (on) {
        tune_epoch = halt_epoch;
        tune_req = true;
    } else {
        radio_halt();
    }
}

bool radio_tx_pending(void) { return tune_req || cw_req || wspr_req; }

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
    if (!power_drive(cfg.power, hz)) {
        radio_set_state(RS_RX, "Tune: no power value for this frequency");
        return;
    }
    if (rx_sink_active()) {
        radio_set_state(RS_RX, "Tune: not while WSPR runs");
        return;
    }
    uint32_t ep = tune_epoch;
    qso_set_tx_quiet(false); /* the sequencer stays off while tuning (not radio_halt(): that would stop this) */
    rx_skip_slot(utc_slot());
    ftxtx_abort = false; /* a halt from here on stops the key loop */
    if (ep != halt_epoch) {
        radio_set_state(RS_RX, "Tune: stopped");
        return;
    }
    radio_speaker(false);
    radio_tx_begin((uint16_t)(1500u - 56u));
    if (path_set(radio_dial_path(band_dial(cfg.band))) != PATH_OK) {
        radio_tx_end();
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
    int32_t tm = ftxtx_tune_start(hz, power_drive(cfg.power, hz));
    if (tm < 0) {
        ftxtx_cal_stop();
        radio_rx_path();
        radio_tx_end();
        radio_set_state(RS_RX, "Tune: refused");
        if (cfg.uart_log) {
            console_printf("K tune refused %ld\r\n", (long)tm);
        }
        return;
    }
    tune_on = true;
    uint32_t held = 0;
    while (!ftxtx_abort && txleak_keyed() && held < TXPA_TUNE_MAX_MS) {
        vTaskDelay(pdMS_TO_TICKS(50));
        held = (uint32_t)((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS);
        tune_left_ms = held < TXPA_TUNE_MAX_MS ? TXPA_TUNE_MAX_MS - held : 0;
        rx_skip_slot(utc_slot());
    }
    ftxtx_cal_stop();
    tune_on = false;
    ftxtx_abort = false;
    xSemaphoreTake(radio_lock, portMAX_DELAY);
    radio_rs.tx_ms = held;
    xSemaphoreGive(radio_lock);
    radio_rx_path();
    radio_rx_retune();
    radio_tx_end();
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
        if (bk_test) {
            bk_test = false;
            radio_rx_retune(); /* back to the receiver chosen in cfg.rx */
        }
        return;
    }
    r->err = bkrx_start(r->chip, r->hz, (bkrx_prof_t)r->prof, r->gain);
    bk_test = r->err == NULL;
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
    halt_epoch++;
    tune_req = false;
    cw_req = false;
    wspr_req = false;
    ftxtx_abort = true;
}

bool radio_busy(void) { return radio_rs.state == RS_TX || radio_rs.state == RS_CAL; }

int radio_si_vfo(uint32_t hz, int32_t rit, bool *full, int32_t *khz, int32_t *bfo)
{
    int32_t z = (int32_t)((int64_t)hz - (int64_t)hz * si_corr_ppb() / 1000000000);
    si_vfo.rit = rit;
    *full = sivfo_set(&si_vfo, z);
    *khz = si_vfo.khz;
    *bfo = sivfo_bfo_cmd(&si_vfo, si_grid_ok ? si_grid : NULL);
    si_err_t e = si_ssb_set(si_vfo.khz, *bfo, *full);
    if (e != SI_OK) {
        si_vfo.khz = 0;
    }
    return (int)e;
}

void radio_mode(radio_mode_t m)
{
    if (m != mode_want) {
        qso_halt(); /* FT8 stops: no TX enable left behind; a CW message stops */
        if (m == RM_HF) {
            hf_new = true;
        }
    }
    mode_want = m;
}

radio_mode_t radio_mode_get(void) { return mode_want; }

bool radio_hfrx_on(void) { return mode_want == RM_HF; }

void radio_hfrx_set(const hfrx_t *s)
{
    hfrx_t c = *s;
    if (c.rit > HFRX_RIT_MAX || c.rit < -HFRX_RIT_MAX) {
        c.rit = c.rit > 0 ? HFRX_RIT_MAX : -HFRX_RIT_MAX;
    }
    taskENTER_CRITICAL();
    hf_set = c;
    hf_new = true;
    taskEXIT_CRITICAL();
}

void radio_cw_rx_changed(void)
{
    taskENTER_CRITICAL();
    if (hf_set.mode == HFRX_CW) {
        hf_new = true;
    }
    taskEXIT_CRITICAL();
}

hfrx_t radio_hfrx_get(void)
{
    taskENTER_CRITICAL();
    hfrx_t s = hf_set;
    taskEXIT_CRITICAL();
    return s;
}

int radio_hfrx_err(void) { return (int)hf_err; }

/* Nothing runs (from idle_enter on): FT8 does not decode (rx_pause), transmit or calibrate, the speaker is off. */
static void idle_enter(void)
{
    rx_pause(true);
    fm_leave();
    if (bkrx_active()) {
        bkrx_stop(); /* path si-am */
    }
    rx_bk = false;
    if (path_get() != PATH_SI_AM) {
        path_set(PATH_SI_AM);
    }
    cal_req = false;
    cal_band_wait = false;
    radio_speaker(false);
}

/* The HF receiver in force (from idle); the Si4732 runs the chip's AGC. */
static void hf_enter(void)
{
    hf_now.mode = 0xFFu; /* nothing tuned yet */
    hf_new = true;
}

bool radio_cal_here(int band)
{
    return band >= 0 && band < NBAND_SEL && bandcal[band].valid && bandcal[band].dial == band_dial(band);
}

/* The receiver that tunes anywhere (HF, CW): the crystal's error as well as it is known, this band's calibration or
 * another band's (each off by its own kHz's error, up to +-10 ppm), else the default. */
static int32_t cal_crystal_ppb(void)
{
    const bandcal_t *c = &bandcal[cfg.band];
    for (int b = 0; !c->valid && b < NBAND_SEL; b++) {
        if (bandcal[b].valid) {
            c = &bandcal[b];
        }
    }
    return c->valid ? c->ppb : SI_CORR_DEFAULT;
}

/* Tune the Si4732 to hf_set: a mode change powers the chip up again (SSB loads the patch, about 1 s). SSB tunes
 * smoothly (sivfo: only the BFO, the kHz on a fixed grid), corrected by the crystal's error from calibration. */
static void hf_apply(void)
{
    taskENTER_CRITICAL();
    hfrx_t s = hf_set;
    hf_new = false;
    taskEXIT_CRITICAL();
    si_mode_t want = s.mode == HFRX_AM ? SI_AM : SI_SSB;
    si_err_t e = SI_OK;
    bool up = si_mode() != want;
    si_set_corr_ppb(cal_crystal_ppb()); /* anywhere: not radio_rx_retune's (only at its own dial) */
    if (up) {
        radio_speaker(false); /* the power-up clicks */
        e = si_power_up(want);
        if (e == SI_OK) {
            e = si_agc_set(false, 0);
        }
        if (e == SI_OK) {
            e = si_volume(SI_VOLUME);
        }
    }
    if (e == SI_OK && want == SI_AM) {
        e = si_tune(s.hz);
    } else if (e == SI_OK) {
        bool usb = s.mode != HFRX_LSB; /* CW: USB, the pitch below */
        if (up || s.mode != hf_now.mode) {
            si_ssb_sideband(usb); /* the next tune is a full one */
            si_vfo.khz = 0;
        }
        static const uint8_t cw_bw[CWF_TYPES] = {SI_BW_500, SI_BW_1000, SI_BW_1200, SI_BW_2200, SI_BW_3000};
        bool cw = s.mode == HFRX_CW;
        e = si_ssb_bw(cw && cfg.cw_filter < CWF_TYPES ? cw_bw[cfg.cw_filter] : SI_BW_3000);
        int32_t fix = 0;
        if (cw) {
            radio_cw_fix(&fix);
        }
        uint32_t dial = cw ? s.hz - (uint32_t)cw_pitch_hz() + (uint32_t)fix : s.hz;
        int32_t z = (int32_t)((int64_t)dial - (int64_t)dial * si_corr_ppb() / 1000000000);
        si_vfo.rit = cw ? s.rit : 0; /* receive only: the CW key stays on s.hz */
        bool full = sivfo_set(&si_vfo, z) || up;
        /* USB and LSB alike: the chip's zero-beat is kHz * 1000 - BFO (measured with a carrier, 2026-12-20) */
        if (e == SI_OK) {
            e = si_ssb_set(si_vfo.khz, si_vfo.bfo, full);
        }
        if (e != SI_OK) {
            si_vfo.khz = 0;
        }
    }
    hf_err = e;
    hf_now = s;
    if (e != SI_OK) {
        radio_set_state(RS_RX, si_strerror(e));
        hf_now.mode = 0xFFu;
    }
}

/* ---- CW: text (keys 1-4, console) or the paddle on the HF receiver's frequency in CW mode, at cfg.power ---- */
#define CW_RISE_US 5000u /* raised-cosine edges */
#define CW_HANG_MIN_MS 800u /* the paddle: the transmission ends this long (or 10 dits) after the last element */
static char cw_buf[64];
static const char *cw_err;
static volatile bool cwcal_req;
/* the CW receiver's error measured by radio_cw_calibrate near cw_fix_at (Hz, added to its tuning) */
static int32_t cw_fix_hz;
static uint32_t cw_fix_at;
#define CW_FIX_SPAN_HZ 10000u /* the correction holds this far from where it was measured (the Si4732's kHz grid) */

static int cw_wpm_now(void) { return cfg.cw_wpm ? cfg.cw_wpm : 20; }
static int cw_weight_now(void) { return cfg.cw_weight ? cfg.cw_weight : 50; }

bool radio_cw_send(const char *text)
{
    if (cw_req || mode_want != RM_HF) {
        return false;
    }
    snprintf(cw_buf, sizeof cw_buf, "%s", text);
    cw_epoch = halt_epoch;
    cw_req = true;
    return true;
}

void radio_cw_speed(int wpm, int weight)
{
    if (wpm > 0) {
        cfg.cw_wpm = (uint8_t)(wpm < CW_WPM_MIN ? CW_WPM_MIN : wpm > CW_WPM_MAX ? CW_WPM_MAX : wpm);
    }
    if (weight > 0) {
        cfg.cw_weight = (uint8_t)(weight < CW_WEIGHT_MIN ? CW_WEIGHT_MIN : weight > CW_WEIGHT_MAX ? CW_WEIGHT_MAX : weight);
    }
}

void radio_cw_get(int *wpm, int *weight, bool *busy, const char **err)
{
    *wpm = cw_wpm_now();
    *weight = cw_weight_now();
    *busy = cw_req;
    *err = cw_err;
}

void radio_cw_calibrate(void) { cwcal_req = true; }

bool radio_cw_fix(int32_t *hz)
{
    uint32_t h = hf_set.hz;
    bool ok = cw_fix_at && (h > cw_fix_at ? h - cw_fix_at : cw_fix_at - h) <= CW_FIX_SPAN_HZ;
    *hz = ok ? cw_fix_hz : 0;
    return ok;
}

/* the paddle's contacts (PC10 dit, PC11 dah, to ground) while the console lends them */
static unsigned paddle_read(void)
{
    if (!console_pins_lent()) {
        return 0;
    }
    return (pin_read(PIN_UART_TX) ? 0u : CWP_DIT) | (pin_read(PIN_UART_RX) ? 0u : CWP_DAH);
}

/* sidetone (cfg.sidetone): DAC1 into the speaker, the Si4732 silent meanwhile */
static int8_t st_level(void)
{
    static const int8_t lv[ST_TYPES] = {8, 0, 6, 10};
    return lv[cfg.sidetone < ST_TYPES ? cfg.sidetone : 0];
}

static void st_begin(void)
{
    if (st_level()) {
        si_volume(0);
        dac1_tone_setup((uint32_t)cw_pitch_hz(), st_level());
        vTaskDelay(pdMS_TO_TICKS(30)); /* as stock: the DAC first, then the amplifier */
        radio_speaker(true);
    }
}

static void st_end(void)
{
    if (st_level()) {
        radio_speaker(false);
        vTaskDelay(pdMS_TO_TICKS(30));
        dac1_tone_off();
        si_volume(SI_VOLUME);
    }
}

typedef struct {
    TickType_t wake;
    uint8_t drive;
    bool stop;
} cw_key_t;

/* one key-down or key-up period: the edge (CW_RISE_US) is inside it, so the length is kept */
static void cw_put(void *ctx, bool on, uint32_t ms)
{
    cw_key_t *k = ctx;
    if (k->stop) {
        return;
    }
    if (ftxtx_abort || !txleak_keyed()) {
        k->stop = true;
        return;
    }
    txleak_pa_level(on ? k->drive : 0u, CW_RISE_US);
    dac1_tone_gate(on);
    k->wake += pdMS_TO_TICKS(ms);
    TickType_t now = xTaskGetTickCount();
    if ((int32_t)(k->wake - now) > 0) {
        vTaskDelay(k->wake - now);
    }
}

/* The CW transmitter on hf_now.hz, keyed with the PA at 0 (key up): checks, relay, state. Returns the frequency, or 0
 * (cw_err says why). */
static uint32_t cw_key_begin(const char *what)
{
    uint32_t f = (hf_now.hz + 5u) / 10u * 10u; /* the BK4829 tunes in 10 Hz steps */
    cw_err = NULL;
    if (hf_now.mode != HFRX_CW) {
        cw_err = "CW: the receiver is not in CW";
    } else if (!bandplan_tx_ok(f - 100u, f + 100u, (region_t)settings_region())) {
        cw_err = "CW: not in an amateur band we key";
    } else if (txleak_pause_left_ms() > 0u) {
        cw_err = "CW: wait, pause after TX";
    } else if (!power_drive(cfg.power, f)) {
        cw_err = "CW: no power value for this frequency";
    }
    if (cw_err) {
        radio_set_state(RS_RX, cw_err);
        return 0;
    }
    radio_speaker(false);
    int tone = cw_pitch_hz() - hf_now.rit; /* our key in the audio; off it (RIT far up): no blanking */
    radio_tx_begin((uint16_t)(tone > 0 ? tone : 0));
    if (path_set(PATH_HF) != PATH_OK) {
        radio_tx_end();
        cw_err = "CW: relay";
        radio_set_state(RS_RX, cw_err);
        return 0;
    }
    vTaskDelay(pdMS_TO_TICKS(20)); /* relay settle */
    xSemaphoreTake(radio_lock, portMAX_DELAY);
    radio_rs.state = RS_TX;
    snprintf(radio_rs.tx_text, sizeof radio_rs.tx_text, "CW %.32s", what);
    radio_rs.tx_slot = utc_slot();
    xSemaphoreGive(radio_lock);
    txleak_err_t e = txleak_start_pa(f, 0, cw_tot_ms(), 0, 0); /* keyed, the PA at 0: key up */
    if (e != TXLEAK_OK) {
        cw_err = txleak_strerror(e);
        txleak_stop();
        path_set(PATH_SI_AM);
        radio_tx_end();
        radio_set_state(RS_RX, cw_err);
        return 0;
    }
    st_begin();
    return f;
}

static void cw_key_end(bool stopped)
{
    txleak_pa_level(0, CW_RISE_US);
    dac1_tone_gate(false);
    bool timed_out = !txleak_keyed(); /* the guard ended the key: the TOT (Settings > CW) */
    uint32_t held = timed_out ? cw_tot_ms() : txleak_keyed_ms();
    txleak_stop();
    st_end();
    if (stopped) {
        cw_err = "CW: stopped";
    } else if (timed_out) {
        cw_err = "CW: TOT";
    }
    ftxtx_abort = false;
    xSemaphoreTake(radio_lock, portMAX_DELAY);
    radio_rs.tx_ms = held;
    xSemaphoreGive(radio_lock);
    path_set(PATH_SI_AM);
    radio_tx_end();
    hf_now.mode = 0xFFu; /* tune again (a full tune after our TX) */
    hf_new = true;
    if (cw_err) {
        radio_set_state(RS_RX, cw_err);
    } else {
        radio_clear_state(RS_RX);
    }
    if (cfg.uart_log) {
        console_printf("K cw %lu ms %s\r\n", (unsigned long)held, cw_err ? cw_err : "sent");
    }
}

static void cw_send(void)
{
    ftxtx_abort = false; /* a halt from here on stops the elements (cw_put) */
    if (cw_epoch != halt_epoch) {
        cw_err = "CW: stopped";
        radio_set_state(RS_RX, cw_err);
        return;
    }
    uint32_t f = cw_key_begin(cw_buf);
    if (!f) {
        return;
    }
    cw_key_t k = {xTaskGetTickCount(), power_drive(cfg.power, f), false};
    cw_text(cw_buf, cw_wpm_now(), cw_weight_now(), cw_put, &k);
    cw_key_end(k.stop);
}

/* The paddle (cfg.cw_keyer): one transmission from the first contact until it has been quiet for the hang time. */
static void cw_paddle(void)
{
    ftxtx_abort = false;
    uint32_t f = cw_key_begin("paddle");
    if (!f) {
        while (paddle_read()) {
            vTaskDelay(pdMS_TO_TICKS(10)); /* refused: once per touch, not a retry every ms */
        }
        return;
    }
    uint8_t drive = power_drive(cfg.power, f);
    cwp_t k;
    cwp_init(&k, cfg.cw_keyer, cw_wpm_now(), cw_weight_now());
    uint32_t hang = 10u * 1200u / (uint32_t)cw_wpm_now();
    hang = hang < CW_HANG_MIN_MS ? CW_HANG_MIN_MS : hang;
    uint32_t quiet = 0;
    bool was = false;
    TickType_t t = xTaskGetTickCount();
    while (!ftxtx_abort && txleak_keyed()) {
        unsigned p = paddle_read();
        bool on = cwp_tick(&k, p);
        if (on != was) {
            txleak_pa_level(on ? drive : 0u, CW_RISE_US); /* 5 ms: the ticks after it catch up */
            dac1_tone_gate(on);
            was = on;
        }
        quiet = cwp_idle(&k) && !p ? quiet + 1u : 0u;
        if (quiet >= hang) {
            break;
        }
        vTaskDelayUntil(&t, 1);
    }
    cw_key_end(ftxtx_abort);
}

/* Coarse calibration of the CW receiver against our own transmitter: a calibration key (PA at a low drive, short)
 * CAL_OFFSET_HZ above where the receiver's zero-beat should be, heard by the Si4732 through the full 3 kHz filter;
 * what it hears off is added to the tuning near this frequency (cw_fix_hz). */
static int32_t cal_key_err_mhz(uint32_t fref, const char *what, int rep, uint32_t *held_ms);
static void cw_calibrate(void)
{
    uint32_t zb = hf_now.hz - (uint32_t)cw_pitch_hz() + (uint32_t)(int32_t)hf_now.rit; /* the intended zero-beat */
    uint32_t fref = (zb + CAL_OFFSET_HZ + 5u) / 10u * 10u;
    int32_t off_mhz = ((int32_t)fref - (int32_t)(zb + CAL_OFFSET_HZ)) * 1000;
    if (hf_now.mode != HFRX_CW || fref < QRG_TX_MIN_HZ || fref + 100u > QRG_MAX_HZ) {
        radio_set_state(RS_RX, "Calibration: CW 18-30 MHz only");
        return;
    }
    if (txleak_pause_left_ms() > 0u) {
        radio_set_state(RS_RX, "Calibration: wait, pause after TX");
        return;
    }
    radio_set_state(RS_CAL, NULL);
    radio_speaker(false);
    si_ssb_bw(SI_BW_3000);
    if (cal_drive >= 0 && path_set(PATH_HF) != PATH_OK) {
        radio_set_state(RS_RX, "calibration: relay");
        hf_new = true;
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(300)); /* the filter and the relay settle */
    int32_t ev[CAL_REPS];
    int good = 0;
    uint32_t held = 0;
    for (int k = 0; k < CAL_REPS; k++) {
        if (k > 0) {
            vTaskDelay(pdMS_TO_TICKS((held > TXLEAK_PAUSE_MS ? held : TXLEAK_PAUSE_MS) + 100u));
        }
        int32_t e = cal_key_err_mhz(fref, "cw", k, &held);
        if (e == INT32_MIN && !held) {
            break;
        }
        if (e != INT32_MIN) {
            ev[good++] = e - off_mhz;
        }
    }
    path_set(PATH_SI_AM);
    if (good >= 2) {
        for (int i = 1; i < good; i++) { /* sorted: the median */
            for (int j = i; j > 0 && ev[j - 1] > ev[j]; j--) {
                int32_t x = ev[j];
                ev[j] = ev[j - 1];
                ev[j - 1] = x;
            }
        }
        int32_t m = good == 3 ? ev[1] : (ev[0] + ev[1]) / 2;
        cw_fix_hz = (cw_fix_at ? cw_fix_hz : 0) + (m + (m >= 0 ? 500 : -500)) / 1000;
        cw_fix_hz = cw_fix_hz > 2000 ? 2000 : cw_fix_hz < -2000 ? -2000 : cw_fix_hz;
        cw_fix_at = hf_now.hz;
        radio_clear_state(RS_RX);
        if (cfg.uart_log) {
            console_printf("C cw fix %+ld Hz at %lu\r\n", (long)cw_fix_hz, (unsigned long)cw_fix_at);
        }
    } else {
        radio_set_state(RS_RX, "calibration: no tone");
    }
    hf_now.mode = 0xFFu; /* tune again with the filter and the correction */
    hf_new = true;
}

/* ---- WSPR transmit ---- */
#define WSPR_PERIOD_MS 120000u
#define WSPR_KEY_AT_MS 1000u   /* into the period */
#define WSPR_LATE_MS   1500u   /* later than this: not sent */
static uint8_t wspr_sym[WSPR_TX_SYMS];
static uint16_t wspr_audio;
static volatile int32_t wspr_period;
static volatile uint32_t wspr_epoch;

bool radio_wspr_send(const uint8_t *sym, uint16_t audio_hz, int32_t period)
{
    if (wspr_req || mode_want != RM_FTX) {
        return false;
    }
    memcpy(wspr_sym, sym, sizeof wspr_sym);
    wspr_audio = audio_hz;
    wspr_period = period;
    wspr_epoch = halt_epoch;
    wspr_req = true;
    return true;
}

bool radio_wspr_pending(int32_t *period)
{
    *period = wspr_period;
    return wspr_req;
}

static void wspr_send(void)
{
    uint64_t at = (uint64_t)wspr_period * WSPR_PERIOD_MS + WSPR_KEY_AT_MS, now = utc_ms();
    if (now + 60u < at) {
        return; /* not yet */
    }
    const char *err = NULL;
    ftxtx_t p = {0};
    uint32_t want = band_dial(cfg.band) + wspr_audio; /* tone 0 */
    uint32_t c = (want - 56u) / 10u * 10u;             /* the carrier on a 10 Hz step: tone 0 = carrier + 56..65 Hz */
    float m0 = ((float)(want - c) / FTXTX_TONE_B - 1.0f) * 256.0f;
    float step = (12000.0f / 8192.0f) / FTXTX_TONE_B * 256.0f;
    p.hz = c;
    p.drive = power_drive(cfg.power, c);
    p.exp = 2;
    p.wspr = 1;
    p.m0_x16 = (uint32_t)(m0 * 16.0f + 0.5f);
    p.step_x16 = (uint32_t)(step * 16.0f + 0.5f);
    p.sym = wspr_sym;
    ftxtx_abort = false; /* a halt from here on stops it */
    if (wspr_epoch != halt_epoch) {
        err = "WSPR TX: stopped";
    } else if (now > at + WSPR_LATE_MS) {
        err = "WSPR TX: too late for the period";
    } else if (!bandplan_tx_ok(c, c + 120u, (region_t)settings_region())) {
        err = "WSPR TX: not in an amateur band we key";
    } else if (txleak_pause_left_ms() > 0u) {
        err = "WSPR TX: wait, pause after TX";
    } else if (!p.drive) {
        err = "WSPR TX: no power value for this frequency";
    }
    int rc = -1;
    uint32_t held = 0;
    if (!err) {
        radio_speaker(false);
        radio_tx_begin(wspr_audio);
        if (path_set(radio_dial_path(band_dial(cfg.band))) != PATH_OK) {
            err = "WSPR TX: relay";
        } else {
            vTaskDelay(pdMS_TO_TICKS(20)); /* relay settle */
            xSemaphoreTake(radio_lock, portMAX_DELAY);
            radio_rs.state = RS_TX;
            snprintf(radio_rs.tx_text, sizeof radio_rs.tx_text, "WSPR %u Hz", wspr_audio);
            radio_rs.tx_slot = utc_slot();
            xSemaphoreGive(radio_lock);
            rc = ftxtx_run(&p, &held);
            xSemaphoreTake(radio_lock, portMAX_DELAY);
            radio_rs.tx_ms = held;
            radio_rs.tx_rc = rc;
            xSemaphoreGive(radio_lock);
            if (rc == -50) {
                err = "WSPR TX: stopped";
            } else if (rc) {
                err = "WSPR TX: cut";
            }
        }
        radio_rx_path();
        radio_rx_retune();
        radio_tx_end();
    }
    ftxtx_abort = false;
    wspr_req = false;
    if (err) {
        radio_set_state(RS_RX, err);
    } else {
        radio_clear_state(RS_RX);
    }
    if (cfg.uart_log) {
        console_printf("K wspr tx period %ld %lu ms rc %d %s\r\n", (long)wspr_period, (unsigned long)held, rc,
                       err ? err : "sent");
    }
}

/* FT8 / FT4 / WSPR (from idle): the Si4732 in USB on the band's dial, decoding again from the next slot; calibrated
 * first if the band has no correction yet (automatic calibration on). */
static void ftx_enter(void)
{
    if (band_req >= 0) {
        cfg.band = (uint8_t)band_req;
        band_req = -1;
    }
    if (si_mode() != SI_SSB) {
        si_err_t e = si_power_up(SI_SSB);
        if (e != SI_OK) {
            radio_set_state(RS_RX, si_strerror(e));
        }
    }
    si_err_t e = si_ssb_bw(SI_BW_3000); /* FT8 / FT4 / WSPR: the full width, not the CW filter */
    if (e != SI_OK) {
        radio_set_state(RS_RX, si_strerror(e));
    }
    si_ssb_sideband(true);
    pilot_reset();
    radio_rx_retune();
    rx_pause(false);
    cal_req = cfg.cal_auto != CAL_OFF && !radio_cal_here(cfg.band) && band_dial(cfg.band) >= QRG_TX_MIN_HZ &&
              band_dial(cfg.band) < BAND_VU_HZ;
}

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
    /* the caller's other notifications (the console's UART) also wake it: done only when call_fn is cleared */
    TickType_t t0 = xTaskGetTickCount(), lim = pdMS_TO_TICKS(timeout_ms);
    while (call_fn) {
        TickType_t used = xTaskGetTickCount() - t0;
        if (used >= lim) {
            return false;
        }
        ulTaskNotifyTake(pdTRUE, lim - used);
    }
    return true;
}

void radio_rx_retune(void)
{
    rx_applied = cfg.rx;
    if (rx_wants_bk()) {
        /* path hf (as for TX: no relay switching between RX and TX); the Si4732 silent */
        const char *e = bkrx_start(bk_rx_chip(band_dial(cfg.band)), band_dial(cfg.band), BKRX_DSB, BK_RX_GAIN);
        rx_bk = e == NULL;
        if (rx_bk) {
            return;
        }
        radio_set_state(RS_RX, "BK4829 receiver failed");
    }
    rx_bk = false;
    if (bkrx_active()) {
        bkrx_stop(); /* path si-am */
    }
    radio_rx_path();
    /* a calibration only where it was measured: borrowed by another dial it would add that kHz's error (up to
     * +-300 Hz at 28 MHz: WSPR on 10 m heard FT8's calibration 270 Hz off, out of its 220 Hz window) */
    si_set_corr_ppb(radio_cal_here(cfg.band) ? bandcal[cfg.band].ppb : SI_CORR_DEFAULT);
    si_vfo.khz = 0; /* a plain tune: the smooth tuning starts again */
    si_tune(band_dial(cfg.band));
    agc_apply(); /* a tune may restart the chip's AGC; sets the volume */
}

void radio_tx_begin(uint16_t hz)
{
    rx_tx_hold(true, hz);
    agc_tx(true);
}

void radio_tx_end(void)
{
    agc_tx(false);
    rx_tx_hold(false, 0);
}

path_t radio_dial_path(uint32_t dial)
{
    return dial < BAND_VU_HZ ? PATH_HF : bk_rx_chip(dial) == 0 ? PATH_VHF : PATH_UHF;
}

bool radio_rx_path(void)
{
    path_t p = rx_wants_bk() ? radio_dial_path(band_dial(cfg.band)) : PATH_SI_AM;
    if (path_get() != p) {
        return path_set(p) == PATH_OK;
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
    return true; /* not tuned: nothing runs until an app starts (radio_mode) */
}

/* ---- pilot (test): the Si4732's oscillator drifts tens of Hz after our own TX (agent-docs/si4732-drift-after-tx.md).
 * BK4829 chip 1, without the PA, sends a short carrier at dial + PILOT_HZ between our transmissions; the Si4732
 * should hear it at PILOT_HZ (calibration ties the two together), so the BFO trim follows the error. */
#define PILOT_HZ       2750u
#define PILOT_SETTLE_MS 250u
#define PILOT_ROWS     16u    /* 1.28 s */
#define PILOT_LAST_MS  13500u /* no key after this in the slot: our TX starts at +500 ms in the next */
#define PILOT_TRIM_MAX 150
#define PILOT_PK_MIN   12.0f  /* dB over the window's median: else no pilot heard */
static volatile bool pilot_on;
static volatile uint16_t pilot_ref; /* (test) also measure a tone here (Hz) after each key, 0: no */
static volatile bool pilot_clear;

void radio_pilot(bool on, uint16_t ref_hz)
{
    pilot_ref = ref_hz;
    pilot_on = on;
    pilot_clear = !on;
}

/* The drift model: d(t) = d_last + rate * (t - t_last), d the Si4732's audio error without the trim (Hz); the trim
 * is -d. Extrapolated at most PILOT_AHEAD_MS (our TX leaves a 13 s gap), then held. */
#define PILOT_AHEAD_MS 4000u
#define PILOT_RATE_MAX 4.0f /* Hz/s */
static bool pilot_have, pilot_have2;
static float pilot_d, pilot_rate;
static TickType_t pilot_t;

static void pilot_reset(void)
{
    pilot_have = pilot_have2 = false;
    pilot_rate = 0;
    si_bfo_trim(0);
}

static void pilot_track(void)
{
    if (!pilot_have) {
        return;
    }
    uint32_t dt = (uint32_t)((xTaskGetTickCount() - pilot_t) * portTICK_PERIOD_MS);
    if (dt > PILOT_AHEAD_MS) {
        dt = PILOT_AHEAD_MS;
    }
    float d = pilot_d + pilot_rate * (float)dt / 1000.0f;
    int32_t t = (int32_t)(d >= 0 ? -(d + 0.5f) : -(d - 0.5f));
    t = t > PILOT_TRIM_MAX ? PILOT_TRIM_MAX : t < -PILOT_TRIM_MAX ? -PILOT_TRIM_MAX : t;
    if (t != si_bfo_trim_get()) {
        si_bfo_trim((int16_t)t);
    }
}

static void pilot_step(int32_t slot, uint32_t pos)
{
    if (pilot_clear) {
        pilot_clear = false;
        pilot_reset();
    }
    if (!pilot_on || pos > PILOT_LAST_MS || txleak_keyed() || txleak_pause_left_ms() > 0u || path_get() != PATH_SI_AM) {
        pilot_track();
        return;
    }
    bool tx_here;
    if (ftxradio_sending(slot, &tx_here) && tx_here) {
        return;
    }
    uint32_t dial = band_dial(cfg.band);
    uint32_t hz = dial + PILOT_HZ;
    if (dial < QRG_TX_MIN_HZ || hz + 100u > QRG_MAX_HZ) {
        return;
    }
    pilot_track();
    txleak_err_t e = txleak_start(1, hz, TXLEAK_B1);
    if (e != TXLEAK_OK) {
        txleak_stop();
        if (cfg.uart_log) {
            console_printf("P key failed: %s\r\n", txleak_strerror(e));
        }
        pilot_on = false;
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(PILOT_SETTLE_MS));
    TickType_t tm = xTaskGetTickCount() + pdMS_TO_TICKS(PILOT_ROWS * 40u); /* the middle of the measurement */
    uint32_t f = rx_measure_sum(PILOT_HZ - 150u, PILOT_HZ + 150u, PILOT_ROWS);
    float pk = rx_meas_pk_db, sd = rx_meas_std;
    txleak_stop();
    int16_t trim = si_bfo_trim_get();
    float d = 0;
    if (f && pk >= PILOT_PK_MIN) {
        d = ((float)f / 1000.0f - (float)PILOT_HZ) - (float)trim; /* heard = PILOT_HZ + d + trim */
        if (pilot_have) {
            float dts = (float)((tm - pilot_t) * portTICK_PERIOD_MS) / 1000.0f;
            float r = dts > 0.5f && dts < 8.0f ? (d - pilot_d) / dts : 0.0f;
            /* a fresh pair after a gap (our TX) starts the rate over; else smooth it a little */
            pilot_rate = !pilot_have2 || dts >= 8.0f ? r : 0.7f * r + 0.3f * pilot_rate;
            pilot_rate = pilot_rate > PILOT_RATE_MAX ? PILOT_RATE_MAX : pilot_rate < -PILOT_RATE_MAX ? -PILOT_RATE_MAX : pilot_rate;
            pilot_have2 = dts < 8.0f;
        }
        pilot_d = d;
        pilot_t = tm;
        pilot_have = true;
        pilot_track();
    }
    uint32_t r = pilot_ref ? rx_measure_sum(pilot_ref - 100u, pilot_ref + 100u, 8u) : 0;
    if (cfg.uart_log) {
        console_printf("P %lu %lu pk %d sd %d trim %d d %d rate %d ref %lu\r\n", (unsigned long)(utc_ms() % RX_SLOT_MS),
                       (unsigned long)f, (int)(pk * 10.0f), (int)(sd * 100.0f), (int)trim, (int)(d * 10.0f),
                       (int)(pilot_rate * 100.0f), (unsigned long)r);
    }
}

/* ---- calibration ---- */
static int cmp_i32(const void *a, const void *b)
{
    int32_t x = *(const int32_t *)a, y = *(const int32_t *)b;
    return (x > y) - (x < y);
}

/* One calibration key: BK4829 chip 1 at fref with FT8 tone CAL_M (cal_drive), the Si4732 measures the tone.
 * Returns the tone heard minus the one expected (mHz; + = the Si's zero-beat is below), or INT32_MIN when the key
 * failed (logged) or no tone was found. *held_ms: how long it was keyed. The caller sets the path and waits out the
 * pause after the previous key. */
static int32_t cal_key_err_mhz(uint32_t fref, const char *what, int rep, uint32_t *held_ms)
{
    int32_t tone_mhz = (int32_t)(FTXTX_TONE_B * (1.0f + (float)CAL_M / 256.0f) * 1000.0f + 0.5f);
    TickType_t t_on = xTaskGetTickCount();
    int32_t tm = ftxtx_cal_start(fref, CAL_M, cal_drive);
    if (tm < 0) {
        ftxtx_cal_stop();
        if (cfg.uart_log) {
            console_printf("C key failed %ld: %s\r\n", (long)tm,
                           tm <= -100 ? txleak_strerror((txleak_err_t)(-100 - tm)) : "already keyed");
        }
        *held_ms = 0;
        return INT32_MIN;
    }
    vTaskDelay(pdMS_TO_TICKS(CAL_SETTLE_MS));
    uint32_t f = rx_measure_tone(CAL_OFFSET_HZ - 300u, CAL_OFFSET_HZ + 400u, CAL_ROWS);
    ftxtx_cal_stop();
    *held_ms = (uint32_t)((xTaskGetTickCount() - t_on) * portTICK_PERIOD_MS);
    if (cfg.uart_log) {
        console_printf("C %s rep %d tone %lu mHz std %d cHz\r\n", what, rep, (unsigned long)f, (int)(rx_meas_std * 100.0f));
    }
    /* expected: CAL_OFFSET_HZ + tone; heard higher = the Si's zero-beat is below the dial */
    return f ? (int32_t)f - (int32_t)(CAL_OFFSET_HZ * 1000u) - tone_mhz : INT32_MIN;
}

static void calibrate(int32_t slot)
{
    int b = cfg.band;
    uint32_t dial = band_dial(b); /* calibration keys (short, low drive) work anywhere 18-30 MHz */
    if (rx_bk) {
        return; /* it measures the Si4732 against our transmitter; the BK4829 is both */
    }
    if (dial < QRG_TX_MIN_HZ) {
        return; /* receive only: the default correction (radio_rx_retune) */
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
        int32_t e = cal_key_err_mhz(fref, band_name(b), k, &held_ms);
        if (e == INT32_MIN && !held_ms) {
            break; /* the key failed */
        }
        if (e != INT32_MIN) {
            err_mhz[good++] = e;
        }
    }
    if (cal_drive >= 0) {
        radio_rx_path();
    }
    if (good == CAL_REPS) {
        qsort(err_mhz, (size_t)good, sizeof err_mhz[0], cmp_i32);
        int32_t e = err_mhz[good / 2];
        /* zero-beat low by e: the Si runs fast by e/dial more than corrected */
        int32_t ppb_old = si_corr_ppb(); /* the correction the key was heard with */
        int64_t resid = -(int64_t)e * 1000000 / (int64_t)dial;
        bandcal[b].ppb = (int32_t)(ppb_old + resid);
        int64_t total_hz = ((int64_t)bandcal[b].ppb - SI_CORR_DEFAULT) * dial / 1000000000; /* vs the default */
        bandcal[b].hz = (int16_t)total_hz;
        bandcal[b].dial = dial;
        bandcal[b].valid = 1;
        pilot_reset(); /* measured with the trim in: the new correction includes it */
        bandcal[b].when_s = (uint32_t)((utc_ms() / 1000u) % 86400u);
        xSemaphoreTake(radio_lock, portMAX_DELAY);
        for (int k = 0; k < CAL_REPS; k++) {
            radio_rs.cal_hz[k] = (err_mhz[k] + (err_mhz[k] >= 0 ? 500 : -500)) / 1000;
        }
        xSemaphoreGive(radio_lock);
        radio_rx_retune();
        radio_clear_state(RS_RX);
    } else {
        radio_set_state(RS_RX, "calibration: no tone");
    }
    cal_tick[b] = xTaskGetTickCount();
}


static void si_grid_clear(void)
{
    for (int i = 0; i < SIVFO_GRID_N; i++) {
        si_grid[i] = SIVFO_UNKNOWN;
    }
    si_grid_ok = true;
}

int radio_si_grid(int32_t khz, int32_t *err_hz)
{
    if (!si_grid_ok) {
        si_grid_clear();
    }
    if (khz < 0) {
        si_grid_clear();
        return 0;
    }
    int i = sivfo_grid_index(khz);
    if (i < 0) {
        return -1;
    }
    *err_hz = si_grid[i];
    return 0;
}

/* One grid point, path hf already set: the Si4732 on grid point khz (BFO 0), a calibration key 940 Hz above. */
static int si_grid_point(int32_t khz, int32_t *err_hz)
{
    int i = sivfo_grid_index(khz);
    if (i < 0) {
        return -1;
    }
    /* the dial whose zero-beat, with today's correction, is the grid point exactly (BFO 0) */
    uint32_t hz = (uint32_t)((int64_t)khz * 1000 * 1000000000 / (1000000000 - si_corr_ppb()));
    uint32_t fref = (hz + CAL_OFFSET_HZ + 5u) / 10u * 10u; /* the key takes 10 Hz steps */
    int32_t off_mhz = ((int32_t)fref - (int32_t)(hz + CAL_OFFSET_HZ)) * 1000; /* expected that much higher */
    if (fref < QRG_TX_MIN_HZ || fref + 100u > QRG_MAX_HZ ||
        !bandplan_tx_ok(fref, fref + 100u, (region_t)settings_region())) {
        return -3; /* the key would be outside the amateur bands we key (never CB) */
    }
    while (txleak_pause_left_ms() > 0u) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    si_vfo.khz = 0;
    if (si_ssb_set(khz, 0, true) != SI_OK) {
        return -2;
    }
    int32_t ev[CAL_REPS];
    int good = 0;
    for (int k = 0; k < CAL_REPS; k++) { /* the median of three keys, as a calibration */
        while (txleak_pause_left_ms() > 0u) {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        uint32_t held_ms;
        int32_t e1 = cal_key_err_mhz(fref, "grid", (int)khz, &held_ms);
        if (e1 != INT32_MIN) {
            ev[good++] = e1;
        }
    }
    if (good < 2) {
        return -4;
    }
    qsort(ev, (size_t)good, sizeof ev[0], cmp_i32);
    int32_t e = (good == 3 ? ev[1] : (ev[0] + ev[1]) / 2) - off_mhz;
    int32_t c = (e + (e >= 0 ? 500 : -500)) / 1000;
    if (c < -SIVFO_CORR_MAX || c > SIVFO_CORR_MAX) {
        return -6;
    }
    si_grid[i] = (int16_t)c;
    *err_hz = c;
    return 0;
}

int radio_si_grid_learn(int32_t lo_khz, int32_t hi_khz)
{
    if (!si_grid_ok) {
        si_grid_clear();
    }
    if (rx_bk || bk_test || radio_busy() || si_mode() != SI_SSB) {
        return -2;
    }
    radio_set_state(RS_CAL, NULL);
    radio_speaker(false);
    if (cal_drive >= 0 && path_set(PATH_HF) != PATH_OK) { /* once for the whole range: the relay's limit */
        radio_set_state(RS_RX, "calibration: relay");
        return -5;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    int n = 0;
    for (int32_t k = (lo_khz + SIVFO_GRID_KHZ - 1) / SIVFO_GRID_KHZ * SIVFO_GRID_KHZ; k <= hi_khz; k += SIVFO_GRID_KHZ) {
        rx_skip_slots(utc_slot(), utc_slot() + 1);
        int32_t c = 0;
        int r = si_grid_point(k, &c);
        if (r == 0) {
            n++;
            console_printf("grid %ld %+ld Hz\r\n", (long)k, (long)c);
        } else {
            console_printf("grid %ld failed %d\r\n", (long)k, r);
        }
    }
    if (cal_drive >= 0) {
        radio_rx_path();
    }
    radio_rx_retune();
    radio_clear_state(RS_RX);
    return n;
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
        idle_enter();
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
        radio_speaker(spk_ready && radio_rs.state == RS_RX && !tune_on && mode_on != RM_IDLE &&
                      (mode_on != RM_FM || fm_audio()));
        if (bk_test) {
            continue; /* (test) receiving on a BK4829: nothing else until it is stopped */
        }
        radio_mode_t mw = mode_want;
        if (mw != mode_on) {
            idle_enter(); /* the old one stops */
            mode_on = mw;
            if (mw == RM_FTX) {
                ftx_enter();
            } else if (mw == RM_HF) {
                hf_enter();
            } else if (mw == RM_FM) {
                fm_enter();
            }
        }
        if (mode_on == RM_FM) {
            fm_poll(); /* the FM app: nothing else (no FT8, calibration, tuning carrier) */
            tune_req = false;
            cal_req = false;
            continue;
        }
        if (mode_on == RM_IDLE) {
            tune_req = false;
            cal_req = false;
            continue; /* a band asked for waits (band_req): taken when FT8 / FT4 / WSPR starts */
        }
        if (mode_on == RM_HF) {
            /* the HF receiver: no FT8, no band changes, calibration or tuning carrier */
            if (hf_new) {
                hf_apply();
            }
            if (cw_req) {
                cw_send();
                cw_req = false;
            } else if (cwcal_req) {
                cwcal_req = false;
                cw_calibrate();
            } else if (hf_now.mode == HFRX_CW && paddle_read()) {
                cw_paddle();
            }
            if ((TickType_t)(xTaskGetTickCount() - rsq_tick) >= pdMS_TO_TICKS(250)) {
                rsq_tick = xTaskGetTickCount();
                si_rsq_t q;
                if (si_rsq(&q) == SI_OK) {
                    radio_rs.rssi = q.rssi;
                    radio_rs.rx_snr = q.snr;
                }
            }
            tune_req = false;
            cal_req = false;
            continue;
        }
        if (radio_rs.state == RS_RX && !tune_on && rx_applied != cfg.rx) {
            radio_rx_retune(); /* the receiver changed (menu, console) */
        }
        if (radio_rs.state == RS_RX && !tune_on && (TickType_t)(xTaskGetTickCount() - rsq_tick) >= pdMS_TO_TICKS(1000)) {
            rsq_tick = xTaskGetTickCount();
            if (rx_bk) {
                bk_status_t st = bk_status(bkrx_chip() >= 0 ? bkrx_chip() : 1);
                int dbuv = st.rssi_half_dbm / 2 + 107; /* dBm + 107 */
                radio_rs.rssi = (uint8_t)(dbuv < 0 ? 0 : dbuv > 255 ? 255 : dbuv);
                radio_rs.rx_snr = 0; /* no SNR estimate from the BK4829 */
            } else {
                si_rsq_t q;
                if (si_rsq(&q) == SI_OK) {
                    radio_rs.rssi = q.rssi;
                    radio_rs.rx_snr = q.snr;
                }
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
            pilot_reset();
            radio_rx_retune();
            /* 10 s after the last change: someone stepping through the bands is not keyed on every one */
            cal_band_wait = cfg.cal_auto != CAL_OFF && !radio_cal_here(cfg.band) && band_dial(cfg.band) < BAND_VU_HZ;
            cal_band_at = xTaskGetTickCount() + pdMS_TO_TICKS(CAL_BAND_MS);
        }
        uint64_t now = utc_ms();
        int32_t slot = (int32_t)(now / RX_SLOT_MS);
        uint32_t pos = (uint32_t)(now % RX_SLOT_MS);
        if (!rx_bk) {
            agc_poll(); /* the Si4732's gain */
        }
        if (rx_sink_active()) {
            /* WSPR has the audio: no FT8 / FT4 key, and no calibration (it measures on FT8's waterfall) */
            cal_band_wait = false;
            cal_req = false;
            if (wspr_req) {
                wspr_send();
            }
            continue;
        }
        if (ftxradio_poll(slot, pos)) {
            continue; /* the FT8 app transmitted */
        }
        /* calibration. Asked for, or after a band change: now, unless we transmit (then at the start of a slot
         * we do not transmit in). Every 15/30/60 min: at the start of such a slot. */
        TickType_t tk = xTaskGetTickCount();
        if (rx_bk) {
            /* calibration ties the Si4732 to the transmitter: nothing to do while the BK4829 receives */
            cal_band_wait = false;
            if (cal_req) {
                cal_req = false;
                if (band_dial(cfg.band) < BAND_VU_HZ) {
                    radio_set_state(RS_RX, "calibration: Si4732 only");
                }
            }
        }
        if (cal_band_wait && (int32_t)(tk - cal_band_at) >= 0) {
            cal_band_wait = false;
            cal_req = cal_req || !radio_cal_here(cfg.band);
        }
        uint32_t every = cal_every_min();
        bool due = every && radio_cal_here(cfg.band) && !cal_band_wait &&
                   (uint32_t)(tk - cal_tick[cfg.band]) > pdMS_TO_TICKS(every * 60u * 1000u);
        if (cal_req || due) {
            bool tx_here;
            bool sending = ftxradio_sending(slot, &tx_here);
            bool start = pos > 200u && pos < 1500u;
            if ((cal_req && !sending) || (start && !tx_here)) {
                cal_req = false;
                calibrate(slot);
            }
        }
        if (radio_rs.state == RS_RX && !tune_on && !cal_req) {
            pilot_step(slot, (uint32_t)(utc_ms() % RX_SLOT_MS));
        }
    }
}

void radio_start(void)
{
    radio_lock = xSemaphoreCreateMutex();
    radio_rs.state = RS_INIT;
    radio_rs.tx_slot = INT32_MIN;
    hf_set = hfrx_default();
    xTaskCreate(radio_task, "radio", 640, NULL, PRIO_RADIO, &radio_task_h);
}
