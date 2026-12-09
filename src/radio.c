#include "radio.h"
#include "app.h"
#include "bk4829.h"
#include "board.h"
#include "console.h"
#include "ft8tx.h"
#include "qso.h"
#include "rfpath.h"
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
#define CAL_EVERY_MS   (30u * 60u * 1000u)

/* TX: tone k at carrier + B (1 + m/256) Hz, REG_40 exponent 2 (measured with the HackRF). */
#define TONE_B      55.33f
#define TX_GLIDE_MS 103   /* ft8tx_run: from the key to symbol 0 */
#define TX_LATE_MS  2000  /* latest start of symbol 0 after the slot start (decoders accept DT up to 2.5 s) */

extern ftx_callsign_hash_interface_t rx_hash_if;

static SemaphoreHandle_t lock;
static radio_status_t rs;
static volatile int band_req = -1;
static volatile bool cal_req;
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

void radio_cal_mode(int drive) { cal_drive = drive; }

void radio_halt(void)
{
    ft8tx_abort = true;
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

/* Outside the ham bands we may not key the PA, not even for calibration: take the correction (ppb, a property
 * of the Si4732's crystal) from the most recent band that was measured. */
static void calibrate_borrow(int b)
{
    int src = -1;
    for (int i = 0; i < NBAND_SEL; i++) {
        if (i != b && bandcal[i].valid && (src < 0 || bandcal[i].when_s > bandcal[src].when_s)) {
            src = i;
        }
    }
    bandcal[b].ppb = src >= 0 ? bandcal[src].ppb : SI_CORR_DEFAULT;
    bandcal[b].hz = (int16_t)(((int64_t)bandcal[b].ppb - SI_CORR_DEFAULT) * band_dial(b) / 1000000000);
    bandcal[b].valid = 1;
    bandcal[b].when_s = src >= 0 ? bandcal[src].when_s : 0;
    cal_tick[b] = xTaskGetTickCount();
    si_retune();
    if (cfg.uart_log) {
        console_printf("C %s borrowed ppb %ld from %s (no TX here)\r\n", band_name(b), (long)bandcal[b].ppb,
                       src >= 0 ? band_name(src) : "default");
    }
}

static void calibrate(int32_t slot)
{
    int b = cfg.band;
    uint32_t dial = band_dial(b);
    if (!band_tx_ok(b)) {
        calibrate_borrow(b);
        return;
    }
    uint32_t fref = dial + CAL_OFFSET_HZ;
    set_state(RS_CAL, NULL);
    rx_skip_slot(slot);
    int32_t err_mhz[CAL_REPS];
    int good = 0;
    int32_t tone_mhz = (int32_t)(TONE_B * (1.0f + (float)CAL_M / 256.0f) * 1000.0f + 0.5f);
    if (cal_drive >= 0 && path_set(PATH_HF) != PATH_OK) {
        set_state(RS_RX, "calibration: relay");
        return;
    }
    if (cal_drive >= 0) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    for (int k = 0; k < CAL_REPS; k++) {
        if (k > 0) {
            vTaskDelay(pdMS_TO_TICKS(TXLEAK_PAUSE_MS + 100u)); /* txleak's pause after a key (keys last ~1 s) */
        }
        int32_t tm = ft8tx_cal_start(fref, CAL_M, cal_drive);
        if (tm < 0) {
            ft8tx_cal_stop();
            if (cfg.uart_log) {
                console_printf("C key failed %ld\r\n", (long)tm);
            }
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(CAL_SETTLE_MS));
        uint32_t f = rx_measure_tone(CAL_OFFSET_HZ - 300u, CAL_OFFSET_HZ + 400u, CAL_ROWS);
        ft8tx_cal_stop();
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
        set_state(RS_RX, NULL);
    } else {
        set_state(RS_RX, "calibration: no tone");
    }
    cal_tick[b] = xTaskGetTickCount();
}

/* ---- transmit ---- */
static bool tx_params(const char *text, uint16_t hz, ft8tx_t *p, uint8_t *sym)
{
    ftx_message_t msg;
    if (!cfg.call[0] || ftx_message_encode(&msg, &rx_hash_if, text) != FTX_MESSAGE_RC_OK) {
        return false;
    }
    /* ft8_lib packs some calls it cannot represent (e.g. 4 letters after the digit) without an error: decode our
     * own payload and send only what reads back as the text */
    char back[40];
    ftx_message_offsets_t offs;
    if (ftx_message_decode(&msg, &rx_hash_if, back, &offs) != FTX_MESSAGE_RC_OK || strcmp(back, text) != 0) {
        return false;
    }
    ft8_encode(msg.payload, sym);
    /* carrier on a 10 Hz step: tone 0 = carrier + 55.5..65.5 Hz */
    uint32_t want = band_dial(cfg.band) + hz; /* tone 0, Hz */
    uint32_t c = (want - 56u) / 10u * 10u;
    float off = (float)(want - c);             /* 56..65 Hz */
    float m0 = (off / TONE_B - 1.0f) * 256.0f;
    float step = 6.25f / TONE_B * 256.0f;
    p->hz = c;
    p->drive = power_drive[cfg.power];
    p->exp = 2;
    p->m0_x16 = (uint32_t)(m0 * 16.0f + 0.5f);
    p->step_x16 = (uint32_t)(step * 16.0f + 0.5f);
    p->sym = sym;
    p->n = FT8_SYMBOLS;
    return txleak_ham_band(c) && txleak_ham_band(c + 120u);
}

static void transmit(int32_t slot, const char *text, uint16_t hz)
{
    static uint8_t sym[FT8_SYMBOLS];
    ft8tx_t p;
    xSemaphoreTake(lock, portMAX_DELAY);
    rs.tx_slot = slot;
    strncpy(rs.tx_text, text, sizeof rs.tx_text - 1u);
    rs.tx_ms = 0;
    xSemaphoreGive(lock);
    if (!tx_params(text, hz, &p, sym)) {
        set_state(RS_RX, cfg.call[0] ? "TX: message not encodable" : "TX: set your callsign");
        qso_tx_done(slot, text, -100);
        return;
    }
    rx_skip_slot(slot);
    ft8tx_abort = false;
    set_state(RS_TX, NULL);
    int rc = -101;
    if (path_set(PATH_HF) == PATH_OK) {
        vTaskDelay(pdMS_TO_TICKS(20)); /* relay settle */
        uint32_t t_sym0 = utc_tick_of((uint64_t)slot * RX_SLOT_MS + 500u);
        int32_t wait = (int32_t)(t_sym0 - (uint32_t)TX_GLIDE_MS - xTaskGetTickCount());
        if (wait > 0) {
            vTaskDelay((TickType_t)wait);
        }
        int32_t start = (int32_t)(utc_ms() % RX_SLOT_MS) + TX_GLIDE_MS;
        uint32_t held = 0;
        if (!ft8tx_abort) {
            rc = ft8tx_run(&p, &held);
        } else {
            rc = -102;
        }
        xSemaphoreTake(lock, portMAX_DELAY);
        rs.tx_ms = held;
        rs.tx_rc = rc;
        rs.tx_start_ms = start;
        xSemaphoreGive(lock);
    }
    rx_path();
    si_retune();
    set_state(RS_RX, rc == 0 ? NULL : "TX cut or refused");
    qso_tx_done(slot, text, rc);
}

static void radio_task(void *arg)
{
    (void)arg;
    if (radio_init()) {
        set_state(RS_RX, NULL);
        if (cfg.cal_auto) {
            cal_req = true;
        }
    }
    int32_t tx_checked = INT32_MIN;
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
        if (band_req >= 0) {
            cfg.band = (uint8_t)band_req;
            band_req = -1;
            si_retune();
            if (cfg.cal_auto && !bandcal[cfg.band].valid) {
                cal_req = true;
            }
        }
        uint64_t now = utc_ms();
        int32_t slot = (int32_t)(now / RX_SLOT_MS);
        uint32_t pos = (uint32_t)(now % RX_SLOT_MS);
        /* transmit in this slot? Decided as late as the decode of the slot before allows */
        if (slot != tx_checked && pos < (uint32_t)(TX_LATE_MS - TX_GLIDE_MS - 50)) {
            rx_stat_t s = rx_stats();
            bool decoded = s.last_slot >= slot - 1 || rs.tx_slot == slot - 1 || pos > 1500u;
            char text[36];
            uint16_t hz;
            /* the off time after the last key: this slot cannot be used (keeps the sequencer's state) */
            uint32_t sym0 = (uint32_t)(500 > (int32_t)pos ? 500 - (int32_t)pos : 0) + 20u;
            bool paused = txleak_pause_left_ms() > sym0;
            if (decoded) {
                tx_checked = slot;
                if (!paused && qso_tx_for(slot, text, &hz)) {
                    transmit(slot, text, hz);
                    continue;
                }
            }
        }
        /* calibration: at the start of a slot we do not transmit in */
        bool due = cfg.cal_auto && bandcal[cfg.band].valid &&
                   (uint32_t)(xTaskGetTickCount() - cal_tick[cfg.band]) > pdMS_TO_TICKS(CAL_EVERY_MS);
        if ((cal_req || due) && pos > 200u && pos < 1500u) {
            qso_t q = qso_get();
            bool tx_here = q.active && q.tx_enabled && (slot & 1) == q.parity;
            if (!tx_here) {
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
    xTaskCreate(radio_task, "radio", 768, NULL, PRIO_RADIO, &radio_task_h);
}
