/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "radio.h"
#include "app.h"
#include "bk4829.h"
#include "bkrx.h"
#include "board.h"
#include "console.h"
#include "ft8tx.h"
#include "qso.h"
#include "rfpath.h"
#include "ft8msg.h"
#include "rx.h"
#include "si4732.h"
#include "txleak.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#include <ft8/encode.h>
#include <ft8/message.h>
#include <stdlib.h>
#include <string.h>

#define SI_CORR_DEFAULT 51000 /* ppb: this radio's Si4732 before calibration */
#define SI_VOLUME       56u

/* Calibration: BK4829 chip 1 keyed (stage B1, no PA) on a 10 Hz step near dial + 1 kHz with FT8 tone mantissa 22,
 * heard by the Si4732 as a tone near 1 kHz. */
#define CAL_M          22u
#define CAL_OFFSET_HZ  940u   /* carrier above the dial */
#define CAL_SETTLE_MS  350u
#define CAL_ROWS       8u     /* 640 ms */
#define CAL_REPS       3
#define CAL_BAND_MS    10000u /* after the last band change (band key or leaving the menu) */
#define CAL_LONG_MS    8000u  /* a calibration lasts about 7.3 s */

/* TX: tone k at carrier + B (1 + m/256) Hz, REG_40 exponent 2 (measured with an SDR). */
#define TONE_B      55.33f
#define TX_GLIDE_MS 103   /* ft8tx_run: from the key to symbol 0 */
#define TX_SYM0_MS  500u  /* symbol 0 after the slot start (the FT8 convention) */
#define TX_SYM_MS   160u
/* Late in the slot: the whole message may start up to TX_SLIP_MS late (the other station sees DT up to +0.5 s and
 * still has its time to decode); later than that it starts on the symbol that is due by the clock, the ones before it
 * left out (like a message that started on time but was not heard at first). The last symbol always ends on time. */
#define TX_SLIP_MS  500u
#define TX_LAST_SYM 72u   /* the latest first symbol: at least the last sync block (7 symbols, ~1.1 s) goes out */
#define TX_PREP_MS  (20u + TX_GLIDE_MS + 10u) /* relay settle, the glide, margin */
/* Wait for the previous slot's decode (and the sequencer's answer to it) only as long as the whole message can still
 * start: later, start with what the sequencer has and let a late decode swap the rest (radio_tx_recheck). */
#define TX_DEC_WAIT_MS (TX_SYM0_MS + TX_SLIP_MS - TX_PREP_MS)

extern ftx_callsign_hash_interface_t rx_hash_if;

static SemaphoreHandle_t lock;
static radio_status_t rs;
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
    xSemaphoreTake(lock, portMAX_DELAY);
    radio_status_t s = rs;
    xSemaphoreGive(lock);
    return s;
}

static void set_state(radio_state_t s, const char *err)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    rs.state = s;
    if (err) {
        rs.err = err;
    }
    xSemaphoreGive(lock);
}

/* back to s after a success: the last error no longer applies */
static void clear_state(radio_state_t s)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    rs.state = s;
    rs.err = NULL;
    xSemaphoreGive(lock);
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

static bool rx_path(void);
static void si_retune(void);
static uint32_t tx_first_sym(uint32_t pos, uint32_t *at_ms);

/* ---- speaker ---- */
/* Receiver audio on the speaker: the shared audio stage (PB8) and the amplifier (PE4). The Si4732's output feeds the
 * ADC whether or not they are on; the radio's volume knob sets the level. Off before every key (TX, calibration,
 * tuning) and while one lasts. */
static volatile bool spk_ready; /* set by the UI once the boot splash is gone */

void radio_speaker_ready(void) { spk_ready = true; }

static void speaker_set(bool on)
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
        set_state(RS_RX, "Tune: not an amateur band");
        return;
    }
    if (txleak_pause_left_ms() > 0u) {
        set_state(RS_RX, "Tune: wait, pause after TX");
        return;
    }
    qso_halt(); /* the sequencer stays off while tuning */
    rx_skip_slot(utc_slot());
    ft8tx_abort = false;
    speaker_set(false);
    if (path_set(PATH_HF) != PATH_OK) {
        set_state(RS_RX, "Tune: relay");
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(20)); /* relay settle */
    xSemaphoreTake(lock, portMAX_DELAY);
    rs.state = RS_TX;
    strcpy(rs.tx_text, "TUNE");
    rs.tx_slot = utc_slot();
    xSemaphoreGive(lock);
    TickType_t t0 = xTaskGetTickCount();
    int32_t tm = ft8tx_tune_start(hz, power_drive(cfg.power, hz));
    if (tm < 0) {
        ft8tx_cal_stop();
        rx_path();
        set_state(RS_RX, "Tune: refused");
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
    xSemaphoreTake(lock, portMAX_DELAY);
    rs.tx_ms = held;
    xSemaphoreGive(lock);
    rx_path();
    si_retune();
    clear_state(RS_RX);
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
    if (rs.state != RS_RX || tune_on) {
        r->err = "radio busy";
        return;
    }
    if (r->chip < 0) {
        if (bkrx_active()) {
            bkrx_stop();
            si_volume(SI_VOLUME);
            si_retune();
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

uint32_t radio_tx_wait_ms(int parity)
{
    uint64_t now = utc_ms();
    int32_t slot = (int32_t)(now / RX_SLOT_MS);
    uint32_t pos = (uint32_t)(now % RX_SLOT_MS), at;
    if ((slot & 1) == parity && tx_first_sym(pos, &at) <= TX_LAST_SYM) {
        return 0;
    }
    int32_t next = slot + 1 + (((slot + 1) & 1) != parity);
    return (uint32_t)((uint64_t)next * RX_SLOT_MS + TX_SYM0_MS - now);
}

bool radio_busy(void) { return rs.state == RS_TX || rs.state == RS_CAL; }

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

static void si_retune(void)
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

static bool rx_path(void)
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
        set_state(RS_ERROR, "BK4829 chip 1 absent");
    }
    if (path_set(PATH_SI_AM) != PATH_OK) {
        set_state(RS_ERROR, "path si-am");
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
        set_state(RS_ERROR, si_strerror(e));
        return false;
    }
    si_retune();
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
    set_state(RS_CAL, NULL);
    /* not decoded: this slot, and the next one if the calibration runs into it */
    rx_skip_slots(slot, slot + ((utc_ms() % RX_SLOT_MS) + CAL_LONG_MS >= RX_SLOT_MS ? 1 : 0));
    int32_t err_mhz[CAL_REPS];
    int good = 0;
    int32_t tone_mhz = (int32_t)(TONE_B * (1.0f + (float)CAL_M / 256.0f) * 1000.0f + 0.5f);
    speaker_set(false);
    if (cal_drive >= 0 && path_set(PATH_HF) != PATH_OK) {
        set_state(RS_RX, "calibration: relay");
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
        rx_path();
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
        xSemaphoreTake(lock, portMAX_DELAY);
        for (int k = 0; k < CAL_REPS; k++) {
            rs.cal_hz[k] = (err_mhz[k] + (err_mhz[k] >= 0 ? 500 : -500)) / 1000;
        }
        xSemaphoreGive(lock);
        si_retune();
        clear_state(RS_RX);
    } else {
        set_state(RS_RX, "calibration: no tone");
    }
    cal_tick[b] = xTaskGetTickCount();
}

/* ---- transmit ---- */
/* NULL: ready to send; else why not */
/* The message's symbols; NULL if ready, else why not. Also called by the decode task (radio_tx_recheck). */
static const char *tx_encode(const char *text, uint8_t *sym)
{
    ftx_message_t msg;
    if (!cfg.call[0]) {
        return "TX: set your callsign";
    }
    if (ft8msg_encode(&msg, &rx_hash_if, text) != FTX_MESSAGE_RC_OK) {
        return "TX: message not encodable";
    }
    /* ft8_lib packs some calls it cannot represent (e.g. 4 letters after the digit) without an error: decode our
     * own payload and send only what reads back as the text */
    char back[40];
    ftx_message_offsets_t offs;
    if (ftx_message_decode(&msg, &rx_hash_if, back, &offs) != FTX_MESSAGE_RC_OK || strcmp(back, text) != 0) {
        return "TX: message not encodable";
    }
    ft8_encode(msg.payload, sym);
    return NULL;
}

static const char *tx_params(const char *text, uint16_t hz, ft8tx_t *p, uint8_t *sym)
{
    const char *why = tx_encode(text, sym);
    if (why) {
        return why;
    }
    /* carrier on a 10 Hz step: tone 0 = carrier + 55.5..65.5 Hz */
    uint32_t want = band_dial(cfg.band) + hz; /* tone 0, Hz */
    uint32_t c = (want - 56u) / 10u * 10u;
    float off = (float)(want - c);             /* 56..65 Hz */
    float m0 = (off / TONE_B - 1.0f) * 256.0f;
    float step = 6.25f / TONE_B * 256.0f;
    p->hz = c;
    p->drive = power_drive(cfg.power, c);
    p->exp = 2;
    p->m0_x16 = (uint32_t)(m0 * 16.0f + 0.5f);
    p->step_x16 = (uint32_t)(step * 16.0f + 0.5f);
    p->sym = sym;
    p->first = 0;
    return txleak_ham_band(c) && txleak_ham_band(c + 120u) ? NULL : "TX refused: RX-only band";
}

/* The first symbol a message can start with if it is keyed at `pos` ms into the slot (+ TX_PREP_MS), and when
 * (ms into the slot) that symbol starts. */
static uint32_t tx_first_sym(uint32_t pos, uint32_t *at_ms)
{
    uint32_t t = pos + TX_PREP_MS; /* the earliest symbol 0 */
    if (t <= TX_SYM0_MS) {
        *at_ms = TX_SYM0_MS;
        return 0;
    }
    if (t <= TX_SYM0_MS + TX_SLIP_MS) {
        *at_ms = t; /* the whole message, a little late */
        return 0;
    }
    uint32_t k = (t - TX_SYM0_MS + TX_SYM_MS - 1u) / TX_SYM_MS;
    *at_ms = TX_SYM0_MS + k * TX_SYM_MS;
    return k;
}

/* A decode that comes in after our transmission started (late, or the sequencer moved on) may change what we
 * should be sending: the decode task re-encodes it here and the rest of the message is swapped (ft8tx_swap). In a QSO
 * only the end differs (report, R, RR73, 73, CRC: from about symbol 26, 4.7 s), so this works for most of the
 * message. */
static uint8_t swap_sym[FT8_SYMBOLS];
static char swap_text[36];
static volatile bool swap_posted;

void radio_tx_recheck(int32_t decoded_slot)
{
    radio_status_t s = radio_status();
    if (s.state != RS_TX || s.tx_slot != decoded_slot + 1 || swap_posted || !strcmp(s.tx_text, "TUNE")) {
        return;
    }
    char text[36];
    if (!qso_text_now(s.tx_slot, text) || !strcmp(text, s.tx_text)) {
        return;
    }
    if (tx_encode(text, swap_sym) != NULL) {
        return;
    }
    /* post it only to the transmission it was made for: transmit() clears any swap when it starts the next one */
    xSemaphoreTake(lock, portMAX_DELAY);
    bool same = rs.state == RS_TX && rs.tx_slot == s.tx_slot && !swap_posted;
    if (same) {
        strcpy(swap_text, text);
        swap_posted = true;
        ft8tx_swap(swap_sym);
    }
    xSemaphoreGive(lock);
    if (same && cfg.uart_log) {
        console_printf("T swap asked: %s\r\n", text);
    }
}

static void transmit(int32_t slot, const char *text_in, uint16_t hz)
{
    static uint8_t sym[FT8_SYMBOLS];
    char text[36];
    strncpy(text, text_in, sizeof text - 1u);
    text[sizeof text - 1u] = 0;
    ft8tx_t p;
    /* state and slot together: radio_tx_recheck looks at both. A swap left from an earlier transmission is dropped,
     * and BACK (ft8tx_abort) counts from here on: the UI sees RS_TX from this point. */
    xSemaphoreTake(lock, portMAX_DELAY);
    ft8tx_swap_clear();
    swap_posted = false;
    ft8tx_abort = false;
    rs.tx_slot = slot;
    strncpy(rs.tx_text, text, sizeof rs.tx_text - 1u);
    rs.tx_ms = 0;
    rs.tx_first = 0;
    rs.state = RS_TX;
    xSemaphoreGive(lock);
    const char *why = tx_params(text, hz, &p, sym);
    if (why) {
        set_state(RS_RX, why);
        qso_tx_done(slot, text, -100, 0, false);
        return;
    }
    rx_skip_slot(slot);
    int rc = -101;
    uint32_t first = 0;
    speaker_set(false);
    if (path_set(PATH_HF) == PATH_OK) {
        vTaskDelay(pdMS_TO_TICKS(20)); /* relay settle */
        uint64_t s0 = (uint64_t)slot * RX_SLOT_MS;
        int64_t pos_ms = (int64_t)utc_ms() - (int64_t)s0; /* < 0 if the clock was just set back a little */
        uint32_t pos = pos_ms < 0 ? 0u : (uint32_t)pos_ms;
        uint32_t at;
        first = tx_first_sym(pos > 20u ? pos - 20u : 0u, &at); /* the relay's 20 ms are already spent */
        if (first > TX_LAST_SYM) {
            rc = RADIO_TX_TOO_LATE; /* too late for this slot after all */
        } else {
            uint32_t t_sym = utc_tick_of(s0 + at);
            int32_t wait = (int32_t)(t_sym - (uint32_t)TX_GLIDE_MS - xTaskGetTickCount());
            if (wait > 0) {
                vTaskDelay((TickType_t)wait);
            }
            int32_t start = (int32_t)(utc_ms() - s0) + TX_GLIDE_MS;
            uint32_t held = 0;
            p.sym = sym;
            p.first = first;
            /* BACK between qso_tx_for() and RS_TX turned TX off before ft8tx_abort counted: check it here too */
            if (!ft8tx_abort && qso_get().tx_enabled) {
                rc = ft8tx_run(&p, &held);
            } else {
                rc = -102;
            }
            xSemaphoreTake(lock, portMAX_DELAY);
            rs.tx_ms = held;
            rs.tx_rc = rc;
            rs.tx_start_ms = start;
            rs.tx_first = (uint8_t)first;
            xSemaphoreGive(lock);
            if (cfg.uart_log) {
                console_printf("T slot+%ld ms, from symbol %lu, rc %d\r\n", (long)start, (unsigned long)first, rc);
            }
        }
    }
    /* a swap asked for during the run: what actually went out */
    bool swapped = false;
    if (swap_posted) {
        int r = ft8tx_swap_result();
        swapped = r == FT8TX_SWAP_DONE && strcmp(swap_text, text) != 0;
        if (swapped) {
            strcpy(text, swap_text);
        }
        if (cfg.uart_log) {
            console_printf("T swap %s\r\n", r == FT8TX_SWAP_DONE ? "done" : r == FT8TX_SWAP_LATE ? "too late" : "not reached");
        }
    }
    ft8tx_swap_clear();
    swap_posted = false;
    rx_path();
    si_retune();
    if (rc == 0 || rc == RADIO_TX_TOO_LATE) {
        clear_state(RS_RX); /* too late for this slot, the next one will do */
    } else {
        set_state(RS_RX, "TX cut or refused");
    }
    qso_tx_done(slot, text, rc, (uint8_t)first, swapped);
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
        set_state(RS_RX, NULL);
        if (cfg.cal_auto != CAL_OFF) {
            calibrate(utc_slot()); /* first thing, not waiting for a slot: nothing is sent yet */
        }
    }
    int32_t tx_checked = INT32_MIN;
    TickType_t rsq_tick = 0;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
        if (call_fn) {
            radio_fn_t f = call_fn;
            f(call_arg);
            call_fn = NULL;
            xTaskNotifyGive(call_waiter);
        }
        if (rs.state == RS_ERROR || rs.state == RS_INIT) {
            continue;
        }
        speaker_set(spk_ready && !cfg.spk_off && rs.state == RS_RX && !tune_on);
        if (bkrx_active()) {
            continue; /* (test) receiving on a BK4829: nothing else until it is stopped */
        }
        if (rs.state == RS_RX && !tune_on && (TickType_t)(xTaskGetTickCount() - rsq_tick) >= pdMS_TO_TICKS(1000)) {
            rsq_tick = xTaskGetTickCount();
            si_rsq_t q;
            if (si_rsq(&q) == SI_OK) {
                rs.rssi = q.rssi;
                rs.rx_snr = q.snr;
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
            si_retune();
            /* 10 s after the last change: someone stepping through the bands is not keyed on every one */
            cal_band_wait = cfg.cal_auto != CAL_OFF && !bandcal[cfg.band].valid;
            cal_band_at = xTaskGetTickCount() + pdMS_TO_TICKS(CAL_BAND_MS);
        }
        uint64_t now = utc_ms();
        int32_t slot = (int32_t)(now / RX_SLOT_MS);
        uint32_t pos = (uint32_t)(now % RX_SLOT_MS);
        /* transmit in this slot? Checked again and again until it is too late, so a reply chosen in the middle of
         * our slot still goes out (from the symbol due by then); but only after the previous slot's decode, so the
         * sequencer answers what it heard */
        if (slot != tx_checked) {
            uint32_t at;
            if (tx_first_sym(pos, &at) > TX_LAST_SYM) {
                tx_checked = slot; /* too late: the next slot */
            } else {
                rx_stat_t s = rx_stats();
                bool decoded = s.seq_slot >= slot - 1 || rx_slot_skipped(slot - 1) || rs.tx_slot == slot - 1 ||
                               pos > TX_DEC_WAIT_MS;
                char text[36];
                uint16_t hz;
                /* the off time after the last key (calibration): wait for it */
                if (decoded && txleak_pause_left_ms() == 0 && qso_tx_for(slot, text, &hz)) {
                    tx_checked = slot;
                    transmit(slot, text, hz);
                    continue;
                }
            }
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
            qso_t q = qso_get();
            bool sending = q.active && q.tx_enabled;
            bool tx_here = sending && (slot & 1) == q.parity;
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
    lock = xSemaphoreCreateMutex();
    rs.state = RS_INIT;
    rs.tx_slot = INT32_MIN;
    xTaskCreate(radio_task, "radio", 640, NULL, PRIO_RADIO, &radio_task_h);
}
