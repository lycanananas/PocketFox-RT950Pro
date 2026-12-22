/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The CW app's transmitter: text (keys 1-4, console) or the paddle on the HF receiver's frequency in CW mode, at
 * cfg.power, through the radio's TX gate (radio_app.h); the sidetone. Run by the radio task as the HF receiver's
 * client (radio_client_t). */
#include "cwtx.h"
#include "app.h"
#include "board.h"
#include "console.h"
#include "cwkey.h"
#include "dac1.h"
#include "radio_app.h"
#include "txleak.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdio.h>

static volatile bool cw_req;
static volatile uint32_t cw_epoch; /* radio_halts() when asked: a halt after it cancels the request */

#define CW_RISE_US 5000u /* raised-cosine edges */
#define CW_HANG_MIN_MS 800u /* the paddle: the transmission ends this long (or 10 dits) after the last element */
static char cw_buf[64];
static const char *cw_err;

static int cw_wpm_now(void) { return cfg.cw_wpm ? cfg.cw_wpm : 20; }
static int cw_weight_now(void) { return cfg.cw_weight ? cfg.cw_weight : 50; }

bool cwtx_send(const char *text)
{
    if (cw_req || !radio_hfrx_on()) {
        return false;
    }
    snprintf(cw_buf, sizeof cw_buf, "%s", text);
    cw_epoch = radio_halts();
    cw_req = true;
    return true;
}

void cwtx_speed(int wpm, int weight)
{
    if (wpm > 0) {
        cfg.cw_wpm = (uint8_t)(wpm < CW_WPM_MIN ? CW_WPM_MIN : wpm > CW_WPM_MAX ? CW_WPM_MAX : wpm);
    }
    if (weight > 0) {
        cfg.cw_weight = (uint8_t)(weight < CW_WEIGHT_MIN ? CW_WEIGHT_MIN : weight > CW_WEIGHT_MAX ? CW_WEIGHT_MAX : weight);
    }
}

void cwtx_get(int *wpm, int *weight, bool *busy, const char **err)
{
    *wpm = cw_wpm_now();
    *weight = cw_weight_now();
    *busy = cw_req;
    *err = cw_err;
}


/* the paddle's contacts (PC10 dit, PC11 dah, to ground) while the console lends them */
static unsigned paddle_read(void)
{
    if (!console_pins_lent()) {
        return 0;
    }
    unsigned dit = pin_read(PIN_UART_TX) ? 0u : 1u, dah = pin_read(PIN_UART_RX) ? 0u : 1u;
    if (cfg.cw_swap) {
        unsigned t = dit;
        dit = dah;
        dah = t;
    }
    return (dit ? CWP_DIT : 0u) | (dah ? CWP_DAH : 0u);
}

/* sidetone (cfg.sidetone): DAC1 into the speaker, the Si4732 silent meanwhile */
static int8_t st_level(void)
{
    static const int8_t lv[ST_LEVELS] = {0, 7, 8, 9, 10, 11}; /* DAC1 triangle: 6 dB a step, 11 full scale */
    return lv[cfg.sidetone < ST_LEVELS ? cfg.sidetone : ST_DEFAULT];
}

static void st_begin(void)
{
    if (st_level()) {
        radio_si_mute(true);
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
        radio_si_mute(false);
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
    if (radio_abort || !txleak_keyed()) {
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

/* the receive path at f: the Si4732 on HF, the BK4829 of the band on 2 m / 70 cm (no relay click between) */
static path_t cw_rx_path(uint32_t f) { return f >= RF_VU_HZ ? rf_path(f) : PATH_SI_AM; }

/* The CW transmitter on hf_now.hz, keyed with the PA at 0 (key up): checks, relay, state. Returns the frequency, or 0
 * (cw_err says why). */
static uint32_t cw_key_begin(const char *what)
{
    hfrx_t hf_now = radio_hf_now();
    uint32_t f = (hf_now.hz + 5u) / 10u * 10u; /* the BK4829 tunes in 10 Hz steps */
    cw_err = NULL;
    if (hf_now.mode != HFRX_CW) {
        cw_err = "CW: the receiver is not in CW";
        radio_set_state(RS_RX, cw_err);
        return 0;
    }
    char text[sizeof radio_rs.tx_text];
    snprintf(text, sizeof text, "CW %.32s", what);
    int tone = cw_pitch_hz() - hf_now.rit; /* our key in the audio; off it (RIT far up): no blanking */
    radio_tx_t t = {"CW", f - 100u, f + 100u, f, rf_path(f), tone > 0 ? tone : 0, text};
    uint8_t drive;
    cw_err = radio_tx_open(&t, &drive);
    if (cw_err) {
        return 0;
    }
    txleak_err_t e = txleak_start_pa(f, 0, cw_tot_ms(), 0, 0); /* keyed, the PA at 0: key up */
    if (e != TXLEAK_OK) {
        cw_err = txleak_strerror(e);
        txleak_stop();
        path_set(cw_rx_path(f));
        radio_tx_close(0, cw_err);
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
    radio_abort = false;
    path_set(cw_rx_path(radio_hf_now().hz));
    radio_hf_retune(); /* a full tune after our TX */
    radio_tx_close(held, cw_err);
    if (cfg.uart_log) {
        console_printf("K cw %lu ms %s\r\n", (unsigned long)held, cw_err ? cw_err : "sent");
    }
}

static void cw_send(void)
{
    radio_abort = false; /* a halt from here on stops the elements (cw_put) */
    if (cw_epoch != radio_halts()) { /* a halt after the request */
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
    radio_abort = false;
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
    while (!radio_abort && txleak_keyed()) {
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
    cw_key_end(radio_abort);
}

static bool cw_poll(int32_t slot, uint32_t pos)
{
    (void)slot;
    (void)pos;
    if (cw_req) {
        cw_send();
        cw_req = false;
        return true;
    }
    if (radio_hf_now().mode == HFRX_CW && paddle_read()) {
        cw_paddle();
        return true;
    }
    return false;
}

static bool cw_pending(void) { return cw_req; }

const radio_client_t cwtx_client = {.poll = cw_poll, .pending = cw_pending};
