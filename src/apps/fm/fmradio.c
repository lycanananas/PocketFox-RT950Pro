/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "fmradio.h"
#include "fmvfo.h"
#include "freq.h"
#include "fmtone.h"
#include "app.h"
#include "bk4829.h"
#include "console.h"
#include "keys.h"
#include "radio_app.h"
#include "rfpath.h"
#include "si4732.h"
#include "spiflash.h"
#include "txleak.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdio.h>
#include <string.h>

#define POLL_MS 30u
#define TAIL_MS 250u /* sub-tone phase turn at unkey: the other side's squelch closes before our carrier goes */

static volatile bool want_new, ptt_down, ptt_key, mon_on; /* ptt_key: the press came from the PTT key */
static bool on;              /* fm_enter .. fm_leave */
static bool run[2], ant[2], weak[2];  /* the chip receives; has an antenna; hears only the relay's leak */
static int8_t heard = -1;
static bool keyed;
static int key_v;          /* the VFO keyed and its sub-tone (the selection or the tone may change while PTT */
static uint16_t key_tone;  /* is held) */
static TickType_t key_t0, poll_t;
static uint8_t dev_ctcss = 0x46, dev_dcs = 0x3E; /* sub-tone deviation (REG_51 6:0), the radio's own from SPI */
static fm_stat_t st = {.dbm = {-200, -200}, .heard = -1};
static const char *err;
static bool ptt_latched; /* refused: wait for the release */

/* stock's default squelch table (levels 1-9): REG_78 open / close RSSI (half-dB units, dBm = v/2 - 160) */
static const uint8_t sq_open[9] = {0x59, 0x5B, 0x5D, 0x5F, 0x61, 0x63, 0x66, 0x69, 0x6B};
static const uint8_t sq_close[9] = {0x57, 0x59, 0x5B, 0x5D, 0x5F, 0x61, 0x63, 0x66, 0x69};

void fm_changed(void) { want_new = true; }
void fm_ptt(bool down)
{
    ptt_key = false;
    ptt_down = down;
}
void fm_ptt_key(bool down)
{
    ptt_key = true;
    ptt_down = down;
}

/* PTT held. A press from the key also needs the key down now: its release event can be lost (a full key queue), and
 * the transmitter must not stay keyed until the TOT then. */
static bool ptt_held(void) { return ptt_down && (!ptt_key || keys_ptt_down()); }
void fm_monitor(bool m) { mon_on = m; }
bool fm_audio(void) { return on && !keyed && heard >= 0; }

fm_stat_t fm_stat(void)
{
    taskENTER_CRITICAL();
    fm_stat_t s = st;
    taskEXIT_CRITICAL();
    return s;
}

static int vfo_band(int v) { return fm_band_of(cfg.fm.vfo[v].hz); }

static bool vfo_ok(int v) { return fmvfo_hz_ok(v, cfg.fm.vfo[v].hz); }

void fm_vfo_default(int v)
{
    fm_vfo_cfg_t *c = &cfg.fm.vfo[v & 1];
    int b = v ? FMB_70CM : FMB_2M;
    c->hz = fm_bands[b].dflt;
    c->shift_hz = 0;
    c->step = fm_bands[b].step;
    c->tone_rx = c->tone_tx = 0;
    c->squelch = FM_SQL_DEFAULT;
}

static int chip_of(int v) { return v; } /* A: chip 0, B: chip 1 */

static void subtone_rx(int chip, uint16_t t)
{
    if (!t) {
        return; /* bk_rx_tune left REG_51 at 0 */
    }
    if (t & FM_DCS) {
        uint32_t w = fm_dcs_word(t & 0x1FFu);
        bk_write(chip, 0x07, 0x0AD7); /* 134.4 Hz bit rate */
        bk_write(chip, 0x08, (uint16_t)(w & 0xFFFu));
        bk_write(chip, 0x08, (uint16_t)(0x8000u | ((w >> 12) & 0xFFFu)));
        txleak_subtone_rx(chip, (t & FM_DCS_INV) ? (uint16_t)(0x8000u | 51u) : (uint16_t)(0xA000u | 51u));
    } else {
        bk_write(chip, 0x51, 0x1000u | 74u);
        bk_write(chip, 0x07, fm_ctcss_rx_word(fm_ctcss_dhz[t - 1]));
        bk_write(chip, 0x52, 0x0292);
    }
}

static void tune_vfo(int v)
{
    const fm_vfo_cfg_t *c = &cfg.fm.vfo[v];
    int chip = chip_of(v);
    bk_rx_tune(chip, c->hz / 10u * 10u, BK_FM, !c->wide);
    int l = c->squelch;
    if (l >= 1 && l <= 9) {
        bk_write(chip, 0x78, (uint16_t)(sq_open[l - 1] << 8 | sq_close[l - 1]));
    }
    bk_write(chip, 0x4F, 0x2A28); /* noise: close above 0x2A, open below 0x28 */
    subtone_rx(chip, c->tone_rx);
}

/* the path for the VFOs that run. 2 m + 70 cm: vhf + uhf, both full. 2 m + 10 m: vhf + hf, the relay with the
 * selected VFO (A/B moves it), the other VFO ~29 dB down (weak) */
static void apply(void)
{
    want_new = false;
    for (int v = 0; v < 2; v++) {
        if (!vfo_ok(v)) {
            fm_vfo_default(v);
        }
        run[v] = cfg.fm.vfo[v].state != FMV_OFF;
    }
    bool b_hf = vfo_band(1) == FMB_10M;
    path_t p;
    if (run[0] && run[1]) {
        p = !b_hf ? PATH_BOTH : (cfg.fm.active & 1) ? PATH_HF_VHF : PATH_VHF_HF;
    } else if (run[0]) {
        p = PATH_VHF;
    } else if (run[1]) {
        p = b_hf ? PATH_HF : PATH_UHF;
    } else {
        p = PATH_OFF;
    }
    bool both_hf = p == PATH_HF_VHF || p == PATH_VHF_HF;
    ant[0] = run[0] && (p == PATH_VHF || p == PATH_BOTH || both_hf);
    ant[1] = run[1] && (p == PATH_UHF || p == PATH_BOTH || p == PATH_HF || both_hf);
    weak[0] = p == PATH_HF_VHF;
    weak[1] = p == PATH_VHF_HF;
    if (path_get() != p && path_set(p) != PATH_OK) {
        err = "Relay busy: wait";
        want_new = true; /* again at the next pass */
        ant[0] = ant[1] = false;
    }
    for (int v = 0; v < 2; v++) {
        if (ant[v]) {
            tune_vfo(v);
        } else {
            bk_off(chip_of(v));
        }
    }
    heard = -1;
}

void fm_enter(void)
{
    si_power_down(); /* the Si4732 silent: the BK4829s receive */
    uint8_t d[2];
    sf_read(0xF211u, d, 2);
    dev_ctcss = d[0] >= 0x10u && d[0] <= 0x7Fu ? d[0] : 0x46u;
    dev_dcs = d[1] >= 0x10u && d[1] <= 0x7Fu ? d[1] : 0x3Eu;
    on = true;
    keyed = false;
    ptt_latched = false;
    err = NULL;
    apply();
}

static void unkey(void);

void fm_leave(void)
{
    if (!on) {
        return;
    }
    if (keyed) {
        unkey();
    }
    on = false;
    heard = -1;
    ptt_down = false; /* PTT and monitor reach the FM app only while it runs: their release may never come */
    mon_on = false;
    for (int n = 0; n < BK_CHIPS; n++) {
        bk_off(n);
    }
    taskENTER_CRITICAL();
    st.heard = -1;
    st.tx = false;
    taskEXIT_CRITICAL();
    /* the caller (idle_enter) puts the path back to si-am */
}

static uint8_t mic_word(void)
{
    int g = (int)fmvfo_mic();
    g = g < 1 ? 1 : g > 9 ? 9 : g;
    return (uint8_t)(0x3F - (9 - g) * 5);
}

static void key(void)
{
    int v = cfg.fm.active & 1, chip = chip_of(v);
    const fm_vfo_cfg_t *c = &cfg.fm.vfo[v];
    uint32_t hz = (uint32_t)((int32_t)c->hz + c->shift_hz) / 10u * 10u;
    err = NULL;
    if (c->state == FMV_OFF) {
        err = "TX: this VFO is off";
    } else if (fm_band_of(hz) != vfo_band(v)) {
        err = "TX: shift leaves the band";
    }
    txleak_fm_t f = {chip, hz, 0, mic_word(), !c->wide, 0, 0, 0, fm_tot_ms()};
    uint16_t t = c->tone_tx;
    if (t & FM_DCS) {
        f.reg51 = (uint16_t)(((t & FM_DCS_INV) ? 0x8000u : 0xA000u) | dev_dcs);
        f.reg07 = 0x0AD7;
        f.dcs = fm_dcs_word(t & 0x1FFu);
    } else if (t) {
        f.reg51 = (uint16_t)(0x9000u | dev_ctcss);
        f.reg07 = fm_ctcss_rx_word(fm_ctcss_dhz[t - 1]);
    }
    if (!err) {
        /* only the transmitting chip's path, the other chip asleep (as stock); the whole channel in the band */
        uint32_t half = c->wide ? 8000u : 6000u;
        char text[20];
        char fq[14];
        snprintf(text, sizeof text, "FM %s", freq_mhz(hz, 4, fq, sizeof fq));
        radio_tx_t g = {"TX", hz - half, hz + half, hz,
                        rf_chip_path(chip, hz), -1, text};
        bk_off(chip ^ 1);
        heard = -1;
        err = radio_tx_open(&g, &f.drive);
    }
    if (!err) {
        txleak_err_t e = txleak_start_fm(&f);
        if (e != TXLEAK_OK) {
            err = txleak_strerror(e);
            radio_tx_close(0, err);
        } else {
            keyed = true;
            key_v = v;
            key_tone = t;
            key_t0 = xTaskGetTickCount();
        }
    }
    taskENTER_CRITICAL();
    st.tx = keyed;
    st.tx_hz = hz;
    st.tx_ms = 0;
    st.err = err;
    taskEXIT_CRITICAL();
    if (cfg.uart_log) {
        console_printf("K fm tx %s %lu Hz drive %u tone %u%s%s\r\n", keyed ? "on" : "refused", (unsigned long)hz,
                       f.drive, t, err ? " " : "", err ? err : "");
    }
    if (!keyed) {
        ptt_latched = true;
        want_new = true; /* the receive set-up back */
    }
}

static void unkey(void)
{
    int chip = chip_of(key_v);
    uint16_t t = key_tone;
    if (txleak_keyed() && t) {
        /* the tail: CTCSS turned 180 degrees, DCS the 134.4 Hz turn-off code; the receivers close first */
        uint16_t r52 = bk_read(chip, 0x52);
        bk_write(chip, 0x52, (uint16_t)(r52 | 0x8000u | ((t & FM_DCS) ? 0u : 2u << 13)));
        vTaskDelay(pdMS_TO_TICKS(TAIL_MS));
        bk_write(chip, 0x52, (uint16_t)(r52 & 0x7FFFu));
    }
    uint32_t held = (uint32_t)(xTaskGetTickCount() - key_t0) * portTICK_PERIOD_MS;
    txleak_stop();
    bk_write(chip, 0x51, 0); /* sub-tone off (bit 15 clear: allowed) */
    keyed = false;
    radio_tx_close(held, NULL);
    taskENTER_CRITICAL();
    st.tx = false;
    st.tx_ms = held;
    taskEXIT_CRITICAL();
    if (cfg.uart_log) {
        console_printf("K fm tx off %lu ms\r\n", (unsigned long)held);
    }
    want_new = true; /* the receivers and the path back */
}

static void listen(void)
{
    int sel = cfg.fm.active & 1;
    bool open[2] = {false, false};
    for (int v = 0; v < 2; v++) {
        st.dbm[v] = -200;
        st.noise[v] = 0;
        if (!ant[v]) {
            continue;
        }
        int chip = chip_of(v);
        bk_status_t s = bk_status(chip);
        uint16_t r0c = bk_read(chip, 0x0C);
        uint16_t t = cfg.fm.vfo[v].tone_rx;
        bool sq = cfg.fm.vfo[v].squelch == 0 || (r0c & 2u) || (v == sel && mon_on);
        bool tone = !t || (v == sel && mon_on) ||
                    ((t & FM_DCS) ? (r0c & ((t & FM_DCS_INV) ? 0x8000u : 0x4000u)) != 0 : (r0c & 0x0400u) != 0);
        open[v] = sq && tone;
        taskENTER_CRITICAL();
        st.dbm[v] = (int16_t)(s.rssi_half_dbm / 2);
        st.noise[v] = s.noise;
        taskEXIT_CRITICAL();
    }
    int h = heard;
    if (h < 0 || !open[h] || cfg.fm.vfo[h].state != FMV_ACTIVE || !ant[h]) {
        h = -1;
        for (int k = 0; k < 2; k++) {
            int v = k ? sel ^ 1 : sel; /* the selected first */
            if (h < 0 && open[v] && cfg.fm.vfo[v].state == FMV_ACTIVE) {
                h = v;
            }
        }
    }
    if (h != heard) {
        for (int v = 0; v < 2; v++) {
            if (ant[v]) {
                bk_af(chip_of(v), v == h ? BK_AF_NORMAL : BK_AF_MUTE);
            }
        }
        heard = (int8_t)h;
    }
    taskENTER_CRITICAL();
    st.open[0] = open[0];
    st.open[1] = open[1];
    st.ant[0] = ant[0];
    st.ant[1] = ant[1];
    st.weak[0] = weak[0];
    st.weak[1] = weak[1];
    st.heard = heard;
    st.err = err;
    taskEXIT_CRITICAL();
}

void fm_poll(void)
{
    if (!on) {
        return;
    }
    if (keyed) {
        uint32_t held = (uint32_t)(xTaskGetTickCount() - key_t0) * portTICK_PERIOD_MS;
        st.tx_ms = held;
        if (!ptt_held() || !txleak_keyed() || radio_abort) {
            radio_abort = false;
            if (!txleak_keyed()) {
                err = "TOT: release PTT";
            }
            unkey();
            ptt_latched = ptt_held(); /* a time-out: release PTT first */
        }
        return;
    }
    if (!ptt_held()) {
        ptt_latched = false;
    } else if (!ptt_latched) {
        radio_abort = false; /* a halt from before this press (an app switch) does not cut it */
        key();
        return;
    }
    if (want_new) {
        apply();
    }
    if ((TickType_t)(xTaskGetTickCount() - poll_t) >= pdMS_TO_TICKS(POLL_MS)) {
        poll_t = xTaskGetTickCount();
        listen();
    }
}

static bool fm_client_poll(int32_t slot, uint32_t pos)
{
    (void)slot;
    (void)pos;
    fm_poll();
    return true;
}

const radio_client_t fm_client = {.enter = fm_enter, .leave = fm_leave, .poll = fm_client_poll, .audio = fm_audio};
