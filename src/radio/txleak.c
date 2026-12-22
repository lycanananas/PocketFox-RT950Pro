/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "txleak.h"
#include "bandplan.h"
#include "app.h"
#include "bk4829.h"
#include "board.h"
#include "clock.h"
#include "dac1.h"
#include "rfpath.h"
#include "FreeRTOS.h"
#include "task.h"

#include <math.h>

#if !POC_TXLEAK
#error "txleak.c belongs to the TXLEAK image only"
#endif

#define REG_POWER   0x30u
#define REG_PA      0x36u
#define REG_LDO     0x37u
#define REG_FREQ_LO 0x38u
#define REG_FREQ_HI 0x39u
#define REG_SUBTONE 0x51u
#define REG_TONE    0x70u
#define LDO_RX      0x9F1Fu
#define POWER_STEP  0x0200u
#define GAP_US      50u

static const uint16_t stage_power[] = {0xC3F2u, 0xC3FAu, 0xC1FEu}; /* B0, B1, B1M (B1 + mic ADC, AF DAC off: stock voice TX) */

#define PA_BIAS     0x57u /* REG_36 as stock's Low key-up: PACTL output off, gains 2 / 7 */
#define LDO_TX      0x9D1Fu /* stock's transmit set-up: RF LDO 2.4 V (documented stock value) */
#define UNKEY_WAIT  100u  /* ms between PA drive 0 and the chip leaving transmit, as stock */

static volatile bool armed;
static volatile bool pa_mode;
static uint8_t pa_now; /* DAC2 now: the key's ramp, txleak_pa_level */
static bool key_vu;    /* keyed on 2 m / 70 cm: key-up also turns the chip's own PA gains off (txleak_pa_level) */
static uint16_t pa_ldo = LDO_TX;
static uint8_t ramp_lo = 0x30; /* below the PA's turn-on (about 0x38 on this radio): the ramp starts here */
static uint8_t ramp_ms = 100; /* covers the 103 ms phase glide: no smear at the start (measured 2026-12-09) */

bool txleak_pa_config(int ldo, int lo, int ms)
{
    if (ldo >= 0 && ((uint32_t)ldo & ~0x0E00u) != 0x911Fu) { /* only bits 11:9 (2.4 / 2.7 V), no bypass */
        return false;
    }
    if (lo > (int)TXPA_DRIVE_MAX || ms > 100 || (ms >= 0 && ms < 1)) {
        return false;
    }
    if (ldo >= 0) {
        pa_ldo = (uint16_t)ldo;
    }
    if (lo >= 0) {
        ramp_lo = (uint8_t)lo;
    }
    if (ms >= 0) {
        ramp_ms = (uint8_t)ms;
    }
    return true;
}

void txleak_pa_get(uint16_t *ldo, uint8_t *lo, uint8_t *ms)
{
    *ldo = pa_ldo;
    *lo = ramp_lo;
    *ms = ramp_ms;
}

/* Raised-cosine drive from the ramp floor (or 0 below it) to `drive`, k of n. */
static uint8_t ramp_at(uint8_t drive, uint32_t k, uint32_t n)
{
    uint32_t lo = ramp_lo < drive ? ramp_lo : 0;
    float w = 0.5f * (1.0f - cosf(3.14159265f * (float)k / (float)n));
    return (uint8_t)(lo + (uint32_t)((float)(drive - lo) * w + 0.5f));
}
static volatile bool stopping; /* txleak_stop runs (the guard's time-out too): txleak_pa_level leaves the PA alone */
static uint32_t key_max_ms = TXLEAK_MAX_MS;
static uint32_t pause_ms = TXLEAK_PAUSE_MS;
static volatile int key_chip = -1;
static volatile TickType_t key_tick;
static TickType_t unkey_tick;
static bool ever_keyed;

bool txleak_armed(void) { return armed; }
bool txleak_keyed(void) { return key_chip >= 0; }
bool txleak_pa_keyed(void) { return key_chip >= 0 && pa_mode; }

bool txleak_ham_band(uint32_t hz)
{
    return bandplan_tx_ok(hz, hz, (region_t)settings_region()); /* amateur band of the region, keyed bands only, never CB */
}

uint32_t txleak_keyed_ms(void)
{
    if (key_chip < 0) {
        return 0;
    }
    return (uint32_t)(xTaskGetTickCount() - key_tick) * portTICK_PERIOD_MS;
}

const char *txleak_strerror(txleak_err_t e)
{
    switch (e) {
    case TXLEAK_OK: return "ok";
    case TXLEAK_EARG: return "bad argument";
    case TXLEAK_EPATH: return "path must be si-am with the relay released";
    case TXLEAK_EPAUSE: return "pause after the last key not over";
    case TXLEAK_ECHIP: return "chip not present";
    case TXLEAK_EKEYED: return "already keyed";
    case TXLEAK_EREFUSED: return "interlock refused a write";
    case TXLEAK_EPAPATH: return "PA stage: path must be hf (relay energised), chip 1";
    case TXLEAK_EBAND: return "PA stage: 17/15/12/10 m amateur bands only";
    case TXLEAK_EDRIVE: return "PA stage: drive above TXPA_DRIVE_MAX";
    }
    return "?";
}

static void pa_paths_low(void)
{
    pin_clr(PIN_PA_DRIVE);
    pin_clr(PIN_VHF_TX);
    pin_clr(PIN_UHF_TX);
    pin_clr(PIN_HF_TX);
}

static void unkey_chip(int n)
{
    /* Both writes are allowed unarmed (neither keys). */
    bk_write(n, REG_PA, 0);
    bk_write(n, REG_POWER, 0);
}

static bool pause_over(void)
{
    return !ever_keyed || (uint32_t)(xTaskGetTickCount() - unkey_tick) * portTICK_PERIOD_MS >= pause_ms;
}

/* Every key starts so: the PA drive and every TX select low, the chip's audio muted and out of transmit, its LDO and
 * frequency, tone generators, the FSK modem (left on, it goes out on air), sub-tones and PACTL off. */
static void key_prep(int chip, uint32_t hz, uint16_t ldo)
{
    pa_paths_low();
    dac2_pa_off();
    bk_af(chip, BK_AF_MUTE);
    bk_write(chip, REG_POWER, 0);
    delay_us(GAP_US);
    bk_write(chip, REG_LDO, ldo);
    uint32_t w = hz / 10u;
    bk_write(chip, REG_FREQ_LO, (uint16_t)(w & 0xFFFFu));
    bk_write(chip, REG_FREQ_HI, (uint16_t)(w >> 16));
    bk_write(chip, REG_TONE, 0);
    bk_write(chip, 0x58, 0);
    bk_write(chip, REG_SUBTONE, 0);
    bk_write(chip, REG_PA, 0);
}

/* The key itself, the TX path already selected: the guard's state set (keyed from now, at most max_ms), the
 * interlock armed only for the writes that key (REG_30's stage word, the sub-tone with bit 15, the PA bias, read
 * back). False: a write was refused, unkeyed again. */
static bool key_now(int chip, bool pa, uint32_t max_ms, uint16_t power_word, uint16_t reg51)
{
    taskENTER_CRITICAL();
    key_chip = chip;
    pa_mode = pa;
    key_max_ms = max_ms;
    key_tick = xTaskGetTickCount();
    armed = true;
    taskEXIT_CRITICAL();
    bool ok = bk_write(chip, REG_POWER, power_word); /* 0 -> 1 of bit 15: VCO calibration */
    if (ok && reg51) {
        ok = bk_write(chip, REG_SUBTONE, reg51);
    }
    if (ok && pa) {
        ok = bk_write(chip, REG_PA, PA_BIAS) && bk_read(chip, REG_PA) == PA_BIAS;
    }
    armed = false;
    if (!ok) {
        txleak_stop();
        return false;
    }
    board_led(true, false);
    return true;
}

/* The PA drive up along the raised cosine to drive */
static void ramp_up(uint8_t drive)
{
    for (uint32_t k = 0; drive > 0 && k <= ramp_ms; k++) {
        dac2_pa_set(ramp_at(drive, k, ramp_ms));
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    pa_now = drive;
}

static txleak_err_t start(int chip, uint32_t hz, txleak_stage_t stage, int drive, uint32_t max_ms, uint16_t tone70,
                          uint16_t word71)
{
    bool pa = drive >= 0;
    bool vu = pa && hz >= RF_VU_HZ; /* 2 m / 70 cm: the PA only, inside a keyed amateur band (no calibration) */
    if (chip < 0 || chip >= BK_CHIPS || (!vu && (hz < TXLEAK_F_MIN || hz > TXLEAK_F_MAX)) || hz % 10u ||
        (unsigned)stage > TXLEAK_B1M) {
        return TXLEAK_EARG;
    }
    if (key_chip >= 0) {
        return TXLEAK_EKEYED;
    }
    if (!bk_present(chip)) {
        return TXLEAK_ECHIP;
    }
    pin_t rx = PIN_HF_RX, tx = PIN_HF_TX;
    if (pa) {
        if (vu && !txleak_ham_band(hz)) {
            return TXLEAK_EBAND;
        }
        if (!vu && (chip != 1 || path_get() != PATH_HF || !path_relay())) {
            return TXLEAK_EPAPATH;
        }
        if (vu) {
            path_t want = chip == 0 ? PATH_VHF : PATH_UHF;
            if (chip != rf_chip(hz) || path_get() != want || path_relay()) {
                return TXLEAK_EPAPATH;
            }
            rx = chip == 0 ? PIN_VHF_RX : PIN_UHF_RX;
            tx = chip == 0 ? PIN_VHF_TX : PIN_UHF_TX;
        }
        if (max_ms > TXPA_CW_MAX_MS) {
            return TXLEAK_EARG;
        }
        if (max_ms > TXLEAK_MAX_MS && !txleak_ham_band(hz)) {
            return TXLEAK_EBAND; /* FT8 messages and tuning: amateur bands only. Short keys (calibration, <= 2 s):
                                  * 18-30 MHz, allowed by the user 2026-12-10 */
        }
        if (drive > (int)TXPA_DRIVE_MAX || stage != TXLEAK_B1) {
            return TXLEAK_EDRIVE;
        }
    } else if (path_get() != PATH_SI_AM || path_relay()) {
        return TXLEAK_EPATH;
    }
    if (!pause_over()) {
        return TXLEAK_EPAUSE;
    }
    key_vu = vu;

    key_prep(chip, hz, pa ? pa_ldo : LDO_RX);
    if (pa) {
        pin_clr(rx);
        pin_set(tx); /* the TX path before the chip keys (order: path, chip, then the PA) */
    }
    bk_write(chip, REG_POWER, POWER_STEP);
    delay_us(GAP_US);
    if (!key_now(chip, pa, (pa && max_ms > TXLEAK_MAX_MS) ? max_ms : TXLEAK_MAX_MS, stage_power[stage], 0)) {
        return TXLEAK_EREFUSED;
    }
    if (tone70) { /* the caller's tone generator set-up, started before the PA comes up */
        bk_write(chip, 0x71, word71);
        bk_write(chip, 0x70, tone70);
    }
    if (pa) {
        ramp_up((uint8_t)drive);
    }
    return TXLEAK_OK;
}

bool txleak_pa_level(uint8_t drive, uint32_t rise_us)
{
    if (!pa_mode || key_chip < 0 || stopping || drive > TXPA_DRIVE_MAX) {
        return false;
    }
    if (key_vu && drive > 0 && pa_now == 0) { /* key down on 2 m / 70 cm: the chip's PA gains on again first */
        int chip = key_chip;
        taskENTER_CRITICAL();
        armed = !stopping && chip >= 0;
        taskEXIT_CRITICAL();
        bool on = armed && bk_write(chip, REG_PA, PA_BIAS) && bk_read(chip, REG_PA) == PA_BIAS;
        armed = false;
        if (!on) {
            return false;
        }
    }
    uint8_t from = pa_now, top = drive > from ? drive : from;
    uint32_t lo = ramp_lo < top ? ramp_lo : 0;
    uint32_t a = from > lo ? from : lo, b = drive > lo ? drive : lo; /* below the floor nothing goes out */
    uint32_t n = rise_us / 250u;
    for (uint32_t k = 1; k <= n; k++) {
        if (stopping || key_chip < 0) {
            return false; /* the stop ramps down from pa_now */
        }
        float w = 0.5f * (1.0f - cosf(3.14159265f * (float)k / (float)n));
        uint8_t d = (uint8_t)((float)a + ((float)b - (float)a) * w + 0.5f);
        dac2_pa_set(d);
        pa_now = d;
        delay_us(250);
    }
    taskENTER_CRITICAL();
    bool ok = !stopping && key_chip >= 0;
    if (ok) {
        dac2_pa_set(drive);
        pa_now = drive;
    }
    taskEXIT_CRITICAL();
    if (ok && key_vu && drive == 0) {
        /* key up on 2 m / 70 cm: the unbiased PA still lets the chip's carrier through (about -34 dBc), so the chip's
         * own PA gains go off too (REG_36 0: allowed unarmed, it never keys) */
        bk_write(key_chip, REG_PA, 0);
    }
    return ok;
}

txleak_err_t txleak_start_fm(const txleak_fm_t *f)
{
    int chip = f->chip;
    uint32_t hz = f->hz, half = f->narrow ? 6000u : 8000u;
    if (chip < 0 || chip >= BK_CHIPS || hz % 10u || !f->drive || f->drive > TXPA_DRIVE_MAX || f->mic > 0x3Fu) {
        return f->drive > TXPA_DRIVE_MAX ? TXLEAK_EDRIVE : TXLEAK_EARG;
    }
    if (key_chip >= 0) {
        return TXLEAK_EKEYED;
    }
    if (!bk_present(chip)) {
        return TXLEAK_ECHIP;
    }
    pin_t rx, tx;
    if (chip == 0 && path_get() == PATH_VHF && !path_relay() && hz >= 136000000u && hz <= 174000000u) {
        rx = PIN_VHF_RX;
        tx = PIN_VHF_TX;
    } else if (chip == 1 && path_get() == PATH_UHF && !path_relay() && hz >= 400000000u && hz <= 480000000u) {
        rx = PIN_UHF_RX;
        tx = PIN_UHF_TX;
    } else if (chip == 1 && path_get() == PATH_HF && path_relay() && hz >= TXLEAK_F_MIN && hz <= TXLEAK_F_MAX) {
        rx = PIN_HF_RX;
        tx = PIN_HF_TX;
    } else {
        return TXLEAK_EPAPATH;
    }
    if (!bandplan_tx_ok(hz - half, hz + half, (region_t)settings_region())) {
        return TXLEAK_EBAND;
    }
    if (!pause_over()) {
        return TXLEAK_EPAUSE;
    }

    key_prep(chip, hz, pa_ldo);
    bk_write(chip, 0x43, f->narrow ? 0x4008u : 0x3028u);
    bk_write(chip, 0x7D, (uint16_t)((bk_read(chip, 0x7D) & ~0x3Fu) | f->mic));
    bk_write(chip, 0x40, (uint16_t)((bk_read(chip, 0x40) & 0xF000u) | 0x050Au)); /* deviation; narrow halves it (REG_43) */
    bk_write(chip, 0x50, 0x3B18);  /* bit 15 (TX mute) clear */
    if (f->reg51) {
        bk_write(chip, 0x07, f->reg07);
        if (f->dcs) {
            bk_write(chip, 0x08, (uint16_t)(f->dcs & 0xFFFu));
            bk_write(chip, 0x08, (uint16_t)(0x8000u | ((f->dcs >> 12) & 0xFFFu)));
        }
    }
    bk_af(chip, BK_AF_NORMAL); /* as stock's voice TX (REG_47 0x6142) */
    pin_clr(rx);
    pin_set(tx); /* the TX path before the chip keys (path, chip, then the PA) */
    bk_write(chip, REG_POWER, f->narrow ? 0u : POWER_STEP);
    delay_us(GAP_US);
    /* 0xC1FE: the microphone ADC on */
    if (!key_now(chip, true, f->max_ms && f->max_ms < TXPA_FM_MAX_MS ? f->max_ms : TXPA_FM_MAX_MS,
                 stage_power[TXLEAK_B1M], f->reg51)) {
        return TXLEAK_EREFUSED;
    }
    ramp_up(f->drive);
    return TXLEAK_OK;
}

bool txleak_subtone_rx(int chip, uint16_t reg51)
{
    if (chip < 0 || chip >= BK_CHIPS || key_chip >= 0 || (bk_read(chip, REG_POWER) & 0x000Eu)) {
        return false;
    }
    taskENTER_CRITICAL();
    armed = key_chip < 0;
    taskEXIT_CRITICAL();
    bool ok = armed && bk_write(chip, REG_SUBTONE, reg51);
    armed = false;
    return ok;
}

txleak_err_t txleak_start(int chip, uint32_t hz, txleak_stage_t stage)
{
    return start(chip, hz, stage, -1, TXLEAK_MAX_MS, 0, 0);
}

txleak_err_t txleak_start_tone(int chip, uint32_t hz, uint16_t tone70, uint16_t word71)
{
    return start(chip, hz, TXLEAK_B1, -1, TXLEAK_MAX_MS, tone70, word71);
}


txleak_err_t txleak_start_pa(uint32_t hz, uint8_t drive, uint32_t max_ms, uint16_t tone70, uint16_t word71)
{
    return start(rf_chip(hz), hz, TXLEAK_B1, drive, max_ms, tone70, word71);
}

void txleak_stop(void)
{
    int n;
    bool pa;
    taskENTER_CRITICAL();
    armed = false;
    stopping = true;
    pa = pa_mode && key_chip >= 0;
    taskEXIT_CRITICAL();
    if (pa) {
        /* PA drive down along the same raised cosine from where it is (0 after a CW key-up: no ramp), then 0 and
         * stock's wait, still keyed. */
        bool sched = xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
        for (uint32_t k = ramp_ms; sched && pa_now && k-- > 0;) {
            dac2_pa_set(ramp_at(pa_now, k, ramp_ms));
            vTaskDelay(pdMS_TO_TICKS(1));
        }
        dac2_pa_off();
        if (sched) {
            vTaskDelay(pdMS_TO_TICKS(UNKEY_WAIT));
        }
    }
    taskENTER_CRITICAL();
    n = key_chip;
    key_chip = -1;
    pa_mode = false;
    taskEXIT_CRITICAL();
    dac2_pa_off();
    pa_now = 0;
    dac1_off(); /* PC12 low first, DAC1 off and in reset */
    if (n >= 0) {
        unkey_chip(n); /* the chip out of transmit before the TX path opens (chip to RX, then the path off) */
    }
    pa_paths_low();
    if (n >= 0) {
        if (pa && path_get() == PATH_HF) {
            pin_set(PIN_HF_RX); /* the hf path's receive select back */
        } else if (pa && path_get() == PATH_VHF) {
            pin_set(PIN_VHF_RX);
        } else if (pa && path_get() == PATH_UHF) {
            pin_set(PIN_UHF_RX);
        }
        uint32_t held = (uint32_t)(xTaskGetTickCount() - key_tick) * portTICK_PERIOD_MS;
        (void)held;
        /* after a mode's PA key (FT8, FT4, WSPR, CW, FM, tune) no pause: the maintainer dropped the "off as long as
         * on" rule on 2026-12-21 (each mode keeps its own key limit). A short key (the calibration keys, PA or not,
         * at most TXLEAK_MAX_MS) keeps 2 s off (AGENTS.md: "short calibration keys (<= 2 s) ..., then 2 s off"). */
        pause_ms = (pa && key_max_ms > TXLEAK_MAX_MS) ? 0u : TXLEAK_PAUSE_MS;
        unkey_tick = xTaskGetTickCount();
        ever_keyed = true;
        board_led(false, false);
    }
    stopping = false;
}

uint32_t txleak_pause_left_ms(void)
{
    if (!ever_keyed) {
        return 0;
    }
    uint32_t since = (uint32_t)(xTaskGetTickCount() - unkey_tick) * portTICK_PERIOD_MS;
    return since >= pause_ms ? 0u : pause_ms - since;
}

void txleak_poll(void)
{
    if (key_chip >= 0 && txleak_keyed_ms() >= key_max_ms) {
        txleak_stop();
    }
}
