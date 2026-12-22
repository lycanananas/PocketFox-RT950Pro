/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "si4732.h"
#include "ssbpatch.h"
#include "board.h"
#include "clock.h"
#include "FreeRTOS.h"
#include "task.h"

#define ADDR_W 0x22u /* 7-bit 0x11 */
#define ADDR_R 0x23u

#define CMD_POWER_UP      0x01u
#define CMD_GET_REV       0x10u
#define CMD_POWER_DOWN    0x11u
#define CMD_SET_PROPERTY  0x12u
#define CMD_GET_INT       0x14u
#define CMD_FM_TUNE       0x20u
#define CMD_FM_TUNE_STAT  0x22u
#define CMD_FM_RSQ        0x23u
#define CMD_AM_TUNE       0x40u /* also SSB_TUNE_FREQ with the patch */
#define CMD_AM_TUNE_STAT  0x42u
#define CMD_AM_RSQ        0x43u
#define CMD_AM_AGC_STATUS 0x47u /* also SSB with the patch */
#define CMD_AM_AGC_OVR    0x48u

#define ST_CTS    0x80u
#define ST_ERR    0x40u
#define ST_STCINT 0x01u

#define PROP_SSB_BFO   0x0100u
#define PROP_SSB_MODE  0x0101u
#define PROP_RX_VOLUME 0x4000u

/* SSB_MODE measured best on this radio: AFC off, AVC on, sideband cutoff filter, 3.0 kHz audio. */
#define SSB_MODE_DEFAULT 0x9012u
#define SSB_MODE_AVCEN   0x1000u
#define VOLUME_DEFAULT   56u


static uint32_t half_us = 5u;
static si_mode_t mode = SI_OFF;
static uint32_t tuned_hz;
static bool avc_on = true;
static uint8_t ssb_bw = SI_BW_3000; /* SSB_MODE's AUDIOBW (si_ssb_bw) */

/* SSB_MODE as set: the measured default (AFC off), AVC on or off, the audio filter. AUDIOBW 0-3 are low-pass
 * (SBCUTFLT 1, as the default); 4 and 5 (0.5 / 1 kHz) are band-pass and need SBCUTFLT 0 (AN332). */
static uint16_t ssb_mode_word(void)
{
    uint16_t w = (uint16_t)(SSB_MODE_DEFAULT & ~0x00FFu);
    w |= ssb_bw >= SI_BW_500 ? ssb_bw : (uint16_t)(0x10u | ssb_bw);
    return avc_on ? w : (uint16_t)(w & ~SSB_MODE_AVCEN);
}
static bool usb = true;
static int32_t corr_ppb;
static int32_t khz_ppb; /* picks the kHz (see si_set_khz_ppb) */
static int16_t bfo_base; /* the last SSB tune's BFO, before bfo_trim */
static int16_t bfo_trim; /* Hz, added to the BFO (si_bfo_trim) */

const char *si_strerror(si_err_t e)
{
    switch (e) {
    case SI_OK: return "ok";
    case SI_ENACK: return "no ack";
    case SI_ETIMEOUT: return "timeout";
    case SI_ECHIP: return "chip error";
    case SI_ENOPATCH: return "no SSB patch: install again";
    case SI_ESTATE: return "wrong mode";
    case SI_ERANGE: return "out of range";
    }
    return "?";
}

/* Open-drain emulation: a 0 drives the pin low, a 1 releases it to the pull-up. */
static inline void scl_low(void) { pin_clr(PIN_SI_SCL); pin_mode(PIN_SI_SCL, PIN_CFG_OUT_PP); }
static inline void sda_low(void) { pin_clr(PIN_SI_SDA); pin_mode(PIN_SI_SDA, PIN_CFG_OUT_PP); }
static inline void sda_rel(void) { pin_input_pullup(PIN_SI_SDA); }
static inline void hdelay(void) { delay_us(half_us); }

static void scl_rel(void)
{
    pin_input_pullup(PIN_SI_SCL);
    for (uint32_t n = 0; !pin_read(PIN_SI_SCL) && n < 1000u; n++) { /* clock stretching, bounded */
        delay_us(1);
    }
}

void si_bus_init(void)
{
    pin_input_pullup(PIN_SI_SCL);
    pin_input_pullup(PIN_SI_SDA);
}

void si_set_half_us(uint32_t us) { half_us = us < 2u ? 2u : us; }

static void i2c_start(void)
{
    sda_rel();
    scl_rel();
    hdelay();
    sda_low();
    hdelay();
    scl_low();
    hdelay();
}

static void i2c_stop(void)
{
    sda_low();
    hdelay();
    scl_rel();
    hdelay();
    sda_rel();
    hdelay();
}

static bool i2c_write_byte(uint8_t b)
{
    for (int i = 7; i >= 0; i--) {
        if ((b >> i) & 1u) {
            sda_rel();
        } else {
            sda_low();
        }
        hdelay();
        scl_rel();
        hdelay();
        scl_low();
    }
    sda_rel();
    hdelay();
    scl_rel();
    hdelay();
    bool ack = !pin_read(PIN_SI_SDA);
    scl_low();
    hdelay();
    return ack;
}

static uint8_t i2c_read_byte(bool ack)
{
    uint8_t b = 0;
    sda_rel();
    for (int i = 0; i < 8; i++) {
        hdelay();
        scl_rel();
        hdelay();
        b = (uint8_t)((b << 1) | (pin_read(PIN_SI_SDA) ? 1u : 0u));
        scl_low();
    }
    if (ack) {
        sda_low();
    } else {
        sda_rel();
    }
    hdelay();
    scl_rel();
    hdelay();
    scl_low();
    sda_rel();
    return b;
}

static si_err_t bus_write(const uint8_t *p, int n)
{
    i2c_start();
    bool ok = i2c_write_byte(ADDR_W);
    for (int i = 0; ok && i < n; i++) {
        ok = i2c_write_byte(p[i]);
    }
    i2c_stop();
    return ok ? SI_OK : SI_ENACK;
}

static si_err_t bus_read(uint8_t *p, int n)
{
    i2c_start();
    if (!i2c_write_byte(ADDR_R)) {
        i2c_stop();
        return SI_ENACK;
    }
    for (int i = 0; i < n; i++) {
        p[i] = i2c_read_byte(i + 1 < n);
    }
    i2c_stop();
    return SI_OK;
}

static uint32_t now_ms(void) { return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS; }

static void sleep_ms(uint32_t ms)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
        vTaskDelay(pdMS_TO_TICKS(ms) ? pdMS_TO_TICKS(ms) : 1);
    } else {
        delay_us(ms * 1000u);
    }
}

static si_err_t wait_cts(uint32_t timeout_ms, bool fast)
{
    uint32_t t0 = now_ms();
    for (;;) {
        uint8_t st;
        si_err_t e = bus_read(&st, 1);
        if (e == SI_OK && (st & ST_CTS)) {
            return (st & ST_ERR) ? SI_ECHIP : SI_OK;
        }
        if ((uint32_t)(now_ms() - t0) > timeout_ms) {
            return e != SI_OK ? e : SI_ETIMEOUT;
        }
        if (!fast) {
            sleep_ms(1);
        }
    }
}

si_err_t si_command(const uint8_t *cmd, int n, uint8_t *reply, int rn, uint32_t timeout_ms)
{
    si_err_t e = bus_write(cmd, n);
    if (e != SI_OK) {
        return e;
    }
    e = wait_cts(timeout_ms, false);
    if (e != SI_OK) {
        return e;
    }
    if (rn > 0) {
        e = bus_read(reply, rn);
    }
    return e;
}

si_err_t si_set_prop(uint16_t prop, uint16_t value)
{
    uint8_t c[6] = {CMD_SET_PROPERTY, 0, (uint8_t)(prop >> 8), (uint8_t)prop, (uint8_t)(value >> 8), (uint8_t)value};
    return si_command(c, 6, 0, 0, 50);
}

si_err_t si_volume(uint8_t v) { return si_set_prop(PROP_RX_VOLUME, v > 63 ? 63 : v); }

si_err_t si_get_rev(uint8_t rev[9])
{
    uint8_t c = CMD_GET_REV;
    return si_command(&c, 1, rev, 9, 50);
}

bool si_have_patch(void)
{
    const uint8_t *p;
    uint32_t n;
    return ssbpatch_get(&p, &n);
}

si_mode_t si_mode(void) { return mode; }

uint32_t si_tuned_hz(void) { return tuned_hz; }

void si_power_down(void)
{
    if (mode != SI_OFF) {
        uint8_t c = CMD_POWER_DOWN;
        (void)si_command(&c, 1, 0, 0, 50);
    }
    pin_clr(PIN_SI_RST);
    mode = SI_OFF;
    tuned_hz = 0;
}

si_err_t si_power_up(si_mode_t m)
{
    if (m == SI_OFF) {
        si_power_down();
        return SI_OK;
    }
    const uint8_t *patch = 0;
    uint32_t patch_len = 0;
    if (m == SI_SSB && !ssbpatch_get(&patch, &patch_len)) {
        return SI_ENOPATCH;
    }
    si_power_down();
    sleep_ms(2);
    pin_set(PIN_SI_RST);
    sleep_ms(2);

    /* ARG1: PATCH (bit 5) | XOSCEN (bit 4) | FUNC (0 FM, 1 AM); ARG2 0x05: analog audio out. */
    uint8_t arg1 = (m == SI_FM) ? 0x10u : (m == SI_AM) ? 0x11u : 0x31u;
    uint8_t c[3] = {CMD_POWER_UP, arg1, 0x05};
    si_err_t e = si_command(c, 3, 0, 0, 300);
    if (e != SI_OK) {
        pin_clr(PIN_SI_RST);
        return e;
    }
    if (m == SI_SSB) {
        uint32_t keep = half_us;
        si_set_half_us(3); /* faster download; 3 us keeps the clock's low time above the chip's minimum */
        for (uint32_t off = 0; off + 8u <= patch_len && e == SI_OK; off += 8u) {
            e = bus_write(&patch[off], 8);
            if (e == SI_OK) {
                e = wait_cts(20, true);
            }
        }
        si_set_half_us(keep);
        if (e != SI_OK) {
            pin_clr(PIN_SI_RST);
            return e;
        }
    }
    sleep_ms(500); /* crystal oscillator settles (AN332) before tuning */
    mode = m;
    if (m == SI_SSB) {
        e = si_set_prop(PROP_SSB_MODE, ssb_mode_word());
    }
    if (e == SI_OK) {
        e = si_volume(VOLUME_DEFAULT);
    }
    return e;
}

static si_err_t wait_stc(uint8_t status_cmd)
{
    uint32_t t0 = now_ms();
    for (;;) {
        uint8_t c = CMD_GET_INT, st = 0;
        si_err_t e = si_command(&c, 1, &st, 1, 50);
        if (e != SI_OK) {
            return e;
        }
        if (st & ST_STCINT) {
            break;
        }
        if ((uint32_t)(now_ms() - t0) > 500u) {
            return SI_ETIMEOUT;
        }
        sleep_ms(2);
    }
    uint8_t ack[2] = {status_cmd, 0x01}, r[8];
    return si_command(ack, 2, r, 8, 50); /* INTACK */
}

void si_set_corr_ppb(int32_t ppb) { corr_ppb = ppb; }
void si_set_khz_ppb(int32_t ppb) { khz_ppb = ppb; }
int32_t si_corr_ppb(void) { return corr_ppb; }

si_err_t si_ssb_sideband(bool use_usb)
{
    usb = use_usb;
    return (mode == SI_SSB && tuned_hz) ? si_tune(tuned_hz) : SI_OK;
}

si_err_t si_bfo(int16_t hz)
{
    if (mode != SI_SSB) {
        return SI_ESTATE;
    }
    return si_set_prop(PROP_SSB_BFO, (uint16_t)hz);
}

si_err_t si_ssb_set(int32_t khz, int32_t bfo, bool full)
{
    if (mode != SI_SSB) {
        return SI_ESTATE;
    }
    if (khz < 149 || khz > 30000 || bfo < -16383 || bfo > 16383) {
        return SI_ERANGE;
    }
    si_err_t e = SI_OK;
    if (full) {
        uint8_t c[6] = {CMD_AM_TUNE, usb ? 0x80u : 0x40u, (uint8_t)(khz >> 8), (uint8_t)khz, 0, 0};
        e = si_command(c, 6, 0, 0, 50);
        if (e == SI_OK) {
            e = wait_stc(CMD_AM_TUNE_STAT);
        }
    }
    if (e == SI_OK) {
        bfo_base = (int16_t)bfo;
        tuned_hz = (uint32_t)(khz * 1000 - bfo); /* what the chip hears (a sideband change retunes here) */
        e = si_set_prop(PROP_SSB_BFO, (uint16_t)(int16_t)(bfo + bfo_trim));
    }
    return e;
}

si_err_t si_bfo_trim(int16_t hz)
{
    bfo_trim = hz;
    if (mode != SI_SSB || !tuned_hz) {
        return SI_OK; /* the next tune applies it */
    }
    return si_set_prop(PROP_SSB_BFO, (uint16_t)(int16_t)(bfo_base + hz));
}

int16_t si_bfo_trim_get(void) { return bfo_trim; }

si_err_t si_tune(uint32_t hz)
{
    si_err_t e;
    if (mode == SI_FM) {
        uint32_t f10k = (hz + 5000u) / 10000u; /* 10 kHz units */
        if (f10k < 6400u || f10k > 10800u) {
            return SI_ERANGE;
        }
        uint8_t c[5] = {CMD_FM_TUNE, 0, (uint8_t)(f10k >> 8), (uint8_t)f10k, 0};
        e = si_command(c, 5, 0, 0, 50);
        if (e == SI_OK) {
            e = wait_stc(CMD_FM_TUNE_STAT);
        }
    } else if (mode == SI_AM) {
        uint32_t khz = (hz + 500u) / 1000u;
        if (khz < 149u || khz > 30000u) {
            return SI_ERANGE;
        }
        uint8_t c[6] = {CMD_AM_TUNE, 0, (uint8_t)(khz >> 8), (uint8_t)khz, 0, 0};
        e = si_command(c, 6, 0, 0, 50);
        if (e == SI_OK) {
            e = wait_stc(CMD_AM_TUNE_STAT);
        }
    } else if (mode == SI_SSB) {
        /* Zero-beat Z (Hz) after the correction; the chip hears kHz*1000 - BFO (sign measured for USB:
         * +100 Hz BFO lowers the zero-beat by 100 Hz). The kHz from the fixed khz_ppb: a new correction moves only
         * the BFO (measured: 1 Hz per Hz), never to the next kHz with its own error. */
        int64_t z = (int64_t)hz - ((int64_t)hz * corr_ppb) / 1000000000;
        int64_t khz = ((int64_t)hz - ((int64_t)hz * khz_ppb) / 1000000000 + 500) / 1000;
        int32_t bfo = (int32_t)(khz * 1000 - z);
        if (khz < 149 || khz > 30000 || bfo < -16383 || bfo > 16383) {
            return SI_ERANGE;
        }
        uint8_t c[6] = {CMD_AM_TUNE, usb ? 0x80u : 0x40u, (uint8_t)(khz >> 8), (uint8_t)khz, 0, 0};
        e = si_command(c, 6, 0, 0, 50);
        if (e == SI_OK) {
            e = wait_stc(CMD_AM_TUNE_STAT);
        }
        if (e == SI_OK) {
            bfo_base = (int16_t)bfo;
            e = si_set_prop(PROP_SSB_BFO, (uint16_t)(int16_t)(bfo + bfo_trim));
        }
    } else {
        return SI_ESTATE;
    }
    if (e == SI_OK) {
        tuned_hz = hz;
    }
    return e;
}

si_err_t si_agc_get(bool *manual, uint8_t *idx)
{
    if (mode != SI_AM && mode != SI_SSB) {
        return SI_ESTATE;
    }
    uint8_t c[1] = {CMD_AM_AGC_STATUS}, r[3] = {0};
    si_err_t e = si_command(c, 1, r, 3, 50);
    if (e == SI_OK) {
        *manual = (r[1] & 1u) != 0;
        *idx = r[2];
    }
    return e;
}

si_err_t si_agc_set(bool manual, uint8_t idx)
{
    if (mode != SI_AM && mode != SI_SSB) {
        return SI_ESTATE;
    }
    uint8_t c[3] = {CMD_AM_AGC_OVR, manual ? 1u : 0u, idx};
    return si_command(c, 3, 0, 0, 50);
}

si_err_t si_avc(bool on)
{
    avc_on = on;
    if (mode != SI_SSB) {
        return SI_OK;
    }
    return si_set_prop(PROP_SSB_MODE, ssb_mode_word());
}

si_err_t si_ssb_bw(uint8_t bw)
{
    if (bw > SI_BW_1000) {
        return SI_ERANGE;
    }
    if (bw == ssb_bw && mode == SI_SSB) {
        return SI_OK;
    }
    ssb_bw = bw;
    return mode == SI_SSB ? si_set_prop(PROP_SSB_MODE, ssb_mode_word()) : SI_OK;
}

bool si_avc_on(void) { return avc_on; }

si_err_t si_rsq(si_rsq_t *out)
{
    if (mode == SI_OFF) {
        return SI_ESTATE;
    }
    uint8_t c[2] = {mode == SI_FM ? CMD_FM_RSQ : CMD_AM_RSQ, 0}, r[8] = {0};
    si_err_t e = si_command(c, 2, r, 8, 50);
    if (e == SI_OK) {
        out->valid = (r[2] & 1u) != 0;
        out->rssi = r[4];
        out->snr = r[5];
    }
    return e;
}
