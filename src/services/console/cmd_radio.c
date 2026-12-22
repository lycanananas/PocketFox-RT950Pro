/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Console commands of the radio: band, tuning carrier, calibration, the receivers' tests, the HF receiver and the
 * CW keyer (src/services/console/cmd.h). */
#include "cmd.h"
#include "agc.h"
#include "app.h"
#include "apps.h"
#include "bandplan.h"
#include "bk4829.h"
#include "bkrx.h"
#include "hfrx.h"
#include "cwtx.h"
#include "radio.h"
#include "cwrx.h"
#include "cwdec.h"
#include "rx.h"
#include "si4732.h"
#include "sivfo.h"
#include "txleak.h"

#include "FreeRTOS.h"
#include "task.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* A band's name as typed: case and spaces ignored ("custom2" is Custom 2). */
static bool name_is(const char *typed, const char *name)
{
    while (*typed || *name) {
        if (*name == ' ') {
            name++;
            continue;
        }
        if (tolower((unsigned char)*typed) != tolower((unsigned char)*name)) {
            return false;
        }
        typed++;
        name++;
    }
    return true;
}

/* band [160m..10m|custom1-4|0-13] | band custom [1-4] <kHz> */
static void cmd_band(const args_t *a)
{
    if (a->argc > 2 && (!strcasecmp(a->argv[1], "custom") || !strcasecmp(a->argv[1], "qrg"))) {
        int i = a->argc > 3 ? atoi(a->argv[2]) - 1 : 0;
        uint32_t khz = (uint32_t)strtoul(a->argv[a->argc > 3 ? 3 : 2], NULL, 10);
        if (i < 0 || i >= NCUSTOM || khz < QRG_MIN_HZ / 1000u || khz > QRG_MAX_HZ / 1000u) {
            cmd_err("band custom [1-4] <1800-30000 kHz> (TX from 18000)");
            return;
        }
        radio_set_custom(i, khz * 1000u, true);
        vTaskDelay(pdMS_TO_TICKS(100));
    } else if (a->argc > 1) {
        int b = -1;
        for (int i = 0; i < NBAND_SEL; i++) {
            if (name_is(a->argv[1], band_name(i)) || (i == BAND_QRG && !strcasecmp(a->argv[1], "custom"))) {
                b = i;
            }
        }
        if (b < 0 && a->argv[1][0] >= '0' && a->argv[1][0] <= '9') {
            b = atoi(a->argv[1]);
        }
        if (b < 0 || b >= NBAND_SEL || !band_dial(b)) {
            cmd_err("band <160m|80m|60m|40m|30m|20m|17m|15m|12m|10m|2m|70cm|custom1-4|0-15> | band custom [1-4] <kHz>");
            return;
        }
        radio_set_band(b);
        /* taken when the radio is free (a calibration key or a transmission ends first): the reply shows it */
        for (int i = 0; i < 200 && cfg.band != b; i++) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
    OUT("band %u %s %lu tx %s%s\r\n", cfg.band, band_name(cfg.band), (unsigned long)band_dial(cfg.band),
        band_tx_ok(cfg.band) ? "ok" : "no (receive-only band)", band_dial(cfg.band) < QRG_TESTED_HZ ? " untested" : "");
    cmd_ok();
}

/* tune [on|off]: steady carrier for an antenna tuner, 30 s at most */
static void cmd_tune(const args_t *a)
{
    const char *v = cmd_arg(a, 1);
    if (!strcmp(v, "on")) {
        radio_tune(true);
    } else if (!strcmp(v, "off")) {
        radio_tune(false);
    } else if (v[0]) {
        cmd_err("tune [on|off]");
        return;
    }
    vTaskDelay(pdMS_TO_TICKS(300));
    /* asked for: keyed when the radio is free (a calibration's last 2 s off are waited out), up to 10 s */
    for (int i = 0; i < 100 && radio_tx_pending() && radio_tune_left_ms() < 0; i++) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    int32_t left = radio_tune_left_ms();
    if (left >= 0) {
        OUT("tune on, %ld ms left\r\n", (long)left);
    } else {
        OUT("tune off\r\n");
    }
    cmd_ok();
}

static void cmd_cal(const args_t *a)
{
    if (!strcmp(cmd_arg(a, 1), "now")) {
        radio_calibrate();
    } else if (!strcmp(cmd_arg(a, 1), "mode")) {
        int d = (int)strtol(cmd_arg(a, 2), NULL, 0);
        if (d > 0x64) {
            cmd_err("cal mode <-1 | PA drive <= 0x64>");
            return;
        }
        radio_cal_mode(d);
    }
    for (int b = 0; b < NBAND_SEL; b++) {
        OUT("cal %s valid %u here %u dial %lu ppb %ld hz %d when %lu\r\n", band_name(b), bandcal[b].valid,
            radio_cal_here(b), (unsigned long)bandcal[b].dial, (long)bandcal[b].ppb, bandcal[b].hz,
            (unsigned long)bandcal[b].when_s);
    }
    radio_status_t rs = radio_status();
    OUT("cal last_err_hz %ld %ld %ld\r\n", (long)rs.cal_hz[0], (long)rs.cal_hz[1], (long)rs.cal_hz[2]);
    cmd_ok();
}

/* agc [<index> [<volume>] | run]: (test) the receiver gain. <index> holds the Si4732 at that AGC index (0 the most
 * gain) and <volume> (0-63, else the control's), the per-slot control paused; run: the control on again. Runs on
 * the radio task, like every Si4732 call. */
typedef struct {
    int force; /* -2 keep, -1 run, 0..: index */
    int vol;
    bool ok;
    agc_info_t i;
    si_rsq_t q;
} agc_req_t;

static void agc_call(void *arg)
{
    agc_req_t *r = arg;
    if (r->force >= -1) {
        agc_force(r->force, r->vol);
    }
    r->ok = agc_info(&r->i) && si_rsq(&r->q) == SI_OK;
}

static void cmd_agc(const args_t *a)
{
    static agc_req_t r; /* static: a late call (after a timeout) must not write a dead stack frame */
    r = (agc_req_t){.force = -2, .vol = -1};
    const char *s = cmd_arg(a, 1);
    if (!strcmp(s, "run")) {
        r.force = -1;
    } else if (*s >= '0' && *s <= '9') {
        r.force = atoi(s);
        r.vol = *cmd_arg(a, 2) ? atoi(cmd_arg(a, 2)) : -1;
    } else if (*s) {
        cmd_err("agc [<index 0-36> [<volume 0-63>] | run]");
        return;
    }
    if (!radio_call(agc_call, &r, 2000) || !r.ok) {
        cmd_err("radio busy, or no answer");
        return;
    }
    rx_stat_t st = rx_stats();
    OUT("agc mode %s, chip %s index %u, volume %u%s, avc %s\r\n", cfg.agc == AGC_CHIP ? "chip" : "slot",
        r.i.manual ? "held" : "own", r.i.idx, r.i.vol, r.i.forced ? " (fixed by agc)" : "", r.i.avc ? "on" : "off");
    OUT("last slot noise %u dB clip %u step %d; adc rms %u, blanked %u; rssi %u dBuV snr %u dB\r\n", r.i.noise_db,
        r.i.last_clip, r.i.last_step, st.adc_rms, st.adc_blank, r.q.rssi, r.q.snr);
    cmd_ok();
}

/* siprop <prop hex> <value hex>: (test) set a Si4732 property (on the radio task, like every Si4732 call) */
typedef struct {
    uint16_t prop, val;
    si_err_t e;
} siprop_req_t;

static void siprop_call(void *arg)
{
    siprop_req_t *r = arg;
    r->e = si_set_prop(r->prop, r->val);
}

static void cmd_siprop(const args_t *a)
{
    static siprop_req_t r; /* static: a late call (after a timeout) must not write a dead stack frame */
    if (a->argc < 3) {
        cmd_err("siprop <prop hex> <value hex>");
        return;
    }
    r.prop = (uint16_t)strtoul(cmd_arg(a, 1), NULL, 16);
    r.val = (uint16_t)strtoul(cmd_arg(a, 2), NULL, 16);
    if (!radio_call(siprop_call, &r, 2000) || r.e != SI_OK) {
        cmd_err("si4732");
        return;
    }
    OUT("prop %04X = %04X\r\n", r.prop, r.val);
    cmd_ok();
}

typedef struct {
    uint32_t hz;
    int32_t rit, khz, bfo;
    bool full;
    int e;
} siv_req_t;

static void siv_call(void *arg)
{
    siv_req_t *r = arg;
    r->e = radio_si_vfo(r->hz, r->rit, &r->full, &r->khz, &r->bfo);
}

/* siv <Hz> [rit Hz]: (test) smooth SSB tuning of the Si4732 */
static void cmd_siv(const args_t *a)
{
    static siv_req_t r; /* static: a late call (after a timeout) must not write a dead stack frame */
    if (a->argc < 2) {
        cmd_err("siv <Hz> [rit Hz]");
        return;
    }
    r.hz = (uint32_t)strtoul(cmd_arg(a, 1), NULL, 10);
    r.rit = a->argc > 2 ? (int32_t)atol(cmd_arg(a, 2)) : 0;
    if (!radio_call(siv_call, &r, 2000) || r.e != SI_OK) {
        cmd_err("si4732");
        return;
    }
    OUT("siv %lu khz %ld bfo %ld %s\r\n", (unsigned long)r.hz, (long)r.khz, (long)r.bfo, r.full ? "tune" : "bfo");
    cmd_ok();
}

typedef struct {
    int32_t khz, hi, err;
    bool measure;
    int r;
} sigrid_req_t;

static void sigrid_call(void *arg)
{
    sigrid_req_t *q = arg;
    q->r = q->measure ? radio_si_grid_learn(q->khz, q->hi) : radio_si_grid(q->khz, &q->err);
}

/* sigrid [clear | <lo kHz> <hi kHz>]: (test) the Si4732's error at each grid point: list / forget / measure */
static void cmd_sigrid(const args_t *a)
{
    static sigrid_req_t q; /* static: a late call (after a timeout) must not write a dead stack frame */
    if (!strcmp(cmd_arg(a, 1), "clear")) {
        q = (sigrid_req_t){.khz = -1};
        radio_call(sigrid_call, &q, 2000);
        cmd_ok();
        return;
    }
    if (a->argc > 2) {
        q = (sigrid_req_t){.khz = atol(cmd_arg(a, 1)), .hi = atol(cmd_arg(a, 2)), .measure = true};
        int32_t n = (q.hi - q.khz) / SIVFO_GRID_KHZ + 2;
        if (!radio_call(sigrid_call, &q, (uint32_t)(n > 0 ? n : 1) * 9000u) || q.r < 0) {
            cmd_err("radio busy, relay, or no answer");
            return;
        }
        OUT("grid %d measured\r\n", q.r);
        cmd_ok();
        return;
    }
    for (int32_t k = 18000 / SIVFO_GRID_KHZ * SIVFO_GRID_KHZ; k <= 30000; k += SIVFO_GRID_KHZ) {
        q = (sigrid_req_t){.khz = k};
        if (!radio_call(sigrid_call, &q, 2000)) {
            cmd_err("radio busy, or no answer");
            return;
        }
        if (q.r == 0 && q.err != SIVFO_UNKNOWN) {
            OUT("grid %ld %+ld Hz\r\n", (long)k, (long)q.err);
        }
    }
    cmd_ok();
}

extern float rx_meas_std;

/* tone <lo> <hi> <rows>: the strongest tone (mean, spread of the 80 ms rows); ui hold|run */
static void cmd_tone(const args_t *a)
{
    uint32_t f = rx_measure_tone((uint32_t)atoi(cmd_arg(a, 1)), (uint32_t)atoi(cmd_arg(a, 2)), (uint32_t)atoi(cmd_arg(a, 3)));
    extern float rx_meas_pk_db;
    OUT("tone %lu mHz std %.2f Hz pk %.1f dB\r\n", (unsigned long)f, (double)rx_meas_std, (double)rx_meas_pk_db);
    cmd_ok();
}

/* (test) pilot on [ref Hz] | off: the BK4829 pilot that holds the Si4732's BFO on frequency */
static void cmd_pilot(const args_t *a)
{
    if (!strcmp(cmd_arg(a, 1), "on")) {
        radio_pilot(true, (uint16_t)atoi(cmd_arg(a, 2)));
    } else if (!strcmp(cmd_arg(a, 1), "off")) {
        radio_pilot(false, 0);
    } else {
        cmd_err("on [ref Hz] | off");
        return;
    }
    cmd_ok();
}

/* (test) bkrx off | <chip> <hz> [fm|ssb|raw|r13|r15|dsb] [gain12 hex]: receive on a BK4829 */
static void cmd_bkrx(const args_t *a)
{
    const char *e;
    if (!strcmp(cmd_arg(a, 1), "off")) {
        e = radio_bkrx(-1, 0, 0, 0);
    } else if (a->argc >= 3) {
        int prof = a->argc > 3 ? cmd_choice(cmd_arg(a, 3), BKRX_PROFILES, "fm|ssb|raw|r13|r15|dsb") : BKRX_SSB;
        uint16_t g = a->argc > 4 ? (uint16_t)strtoul(cmd_arg(a, 4), NULL, 16) : 0x2B8u;
        if (prof < 0) {
            cmd_err("profile");
            return;
        }
        e = radio_bkrx(atoi(cmd_arg(a, 1)), (uint32_t)strtoul(cmd_arg(a, 2), NULL, 10), prof, (uint16_t)(g & 0xFFFu));
    } else {
        OUT("bkrx chip %d\r\n", bkrx_chip());
        cmd_ok();
        return;
    }
    if (e) {
        cmd_err(e);
    } else {
        cmd_ok();
    }
}

/* (test) bkreg <chip> <reg hex> [value hex]: read / write a BK4829 register (the TX interlock still applies). No
 * writes while a transmitter is keyed: a frequency (0x38/0x39) or LDO (0x37) write would move or change it. */
static void cmd_bkreg(const args_t *a)
{
    int n = atoi(cmd_arg(a, 1));
    uint8_t r = (uint8_t)strtoul(cmd_arg(a, 2), NULL, 16);
    if (a->argc > 3 && txleak_keyed()) {
        cmd_err("refused while transmitting");
        return;
    }
    if (a->argc > 3 && !bk_write(n, r, (uint16_t)strtoul(cmd_arg(a, 3), NULL, 16))) {
        cmd_err("refused");
        return;
    }
    OUT("bk%d %02X = %04X\r\n", n, r, bk_read(n, r));
    cmd_ok();
}

/* (test) bkst <chip>: RSSI, noise, glitch */
static void cmd_bkst(const args_t *a)
{
    int n = atoi(cmd_arg(a, 1));
    bk_status_t st = bk_status(n);
    OUT("bk%d rssi %d.%d dBm noise %u glitch %u freq %lu\r\n", n, st.rssi_half_dbm / 2, (st.rssi_half_dbm & 1) * 5,
        st.noise, st.glitch, (unsigned long)bk_freq(n));
    cmd_ok();
}

/* hf <Hz> [am|usb|lsb|cw] [step Hz]: tune the HF receiver (am|usb|lsb, `app hf`) or the CW app (cw, amateur bands
 * only, `app cw`), as their screens do; hf: show it */
static void cmd_hf(const args_t *a)
{
    hfrx_t s = radio_hfrx_get();
    if (a->argc > 2 && !strcmp(a->argv[1], "bw")) { /* the HF receiver's filter for its mode now */
        unsigned long want = strtoul(a->argv[2], NULL, 10);
        uint8_t bw = hfrx_bw_set(cfg.hf_bw, s.mode, want);
        if (s.mode == HFRX_CW || hfrx_bw_hz(bw, s.mode) != want) {
            cmd_err("hf bw: SSB 500|1000|1200|2200|3000|4000, AM 1000|1800|2000|2500|3000|4000|6000 (CW: set cwfilter)");
            return;
        }
        cfg.hf_bw = bw;
        radio_hfrx_set(&s); /* applied with the tuning */
        vTaskDelay(pdMS_TO_TICKS(50));
    } else if (a->argc > 1) {
        bool cwapp = apps_running() == APP_CW;
        unsigned long hz = strtoul(a->argv[1], NULL, 10);
        if (hz < HFRX_MIN_HZ || hz > HFRX_MAX(cwapp)) {
            cmd_err(cwapp ? "hf <Hz in a CW band> [cw] [step Hz]" : "hf <150000-30000000 Hz> [am|usb|lsb] [step Hz]");
            return;
        }
        for (int m = 0; a->argc > 2 && m < HFRX_MODES; m++) {
            if (!strcasecmp(a->argv[2], hfrx_mode_name(m))) {
                if ((m == HFRX_CW) != cwapp) {
                    cmd_err(cwapp ? "hf: the CW app is CW only" : "hf: am|usb|lsb (CW: app cw)");
                    return;
                }
                hfrx_set_mode(&s, m);
            }
        }
        s.hz = (uint32_t)hz;
        if (a->argc > 4 && !strcmp(a->argv[3], "step")) {
            int n;
            const uint32_t *t = hfrx_steps(s.mode, &n);
            for (int i = 0; i < n; i++) {
                if (t[i] == strtoul(a->argv[4], NULL, 10)) {
                    s.step = (uint8_t)i;
                }
            }
        }
        if (!radio_hfrx_set(&s)) {
            cmd_err("hf: CW in the amateur bands only");
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    radio_status_t rs = radio_status();
    int b = hfrx_band_of(s.hz);
    OUT("hf %s %lu %s step %lu bw %u band %s rssi %u snr %u err %d\r\n", radio_hfrx_on() ? "on" : "off",
        (unsigned long)s.hz, hfrx_mode_name(s.mode), (unsigned long)hfrx_step_hz(&s),
        s.mode == HFRX_CW ? (unsigned)cw_filter_hz() : hfrx_bw_hz(cfg.hf_bw, s.mode), b >= 0 ? hfrx_bands[b].name : "-",
        rs.rssi, rs.rx_snr, radio_hfrx_err());
    cmd_ok();
}

/* cw send <text> | cw wpm <5-40> | cw weight <30-70> | cw: the test keyer (HF receiver in CW mode) */
static void cmd_cw(const args_t *a)
{
    if (a->argc > 2 && !strcmp(a->argv[1], "send")) {
        char t[64] = "";
        for (int i = 2; i < a->argc; i++) {
            size_t n = strlen(t);
            snprintf(t + n, sizeof t - n, "%s%s", i > 2 ? " " : "", a->argv[i]);
        }
        if (!cwtx_send(t)) {
            cmd_err(radio_hfrx_on() ? "cw: still sending" : "cw: run the CW app (app cw)");
            return;
        }
    } else if (a->argc > 2 && !strcmp(a->argv[1], "wpm")) {
        cwtx_speed(atoi(a->argv[2]), 0);
    } else if (a->argc > 2 && !strcmp(a->argv[1], "weight")) {
        cwtx_speed(0, atoi(a->argv[2]));
    } else if (a->argc > 2 && !strcmp(a->argv[1], "rit")) {
        hfrx_t h = radio_hfrx_get();
        if (h.mode != HFRX_CW) {
            cmd_err("cw: run the CW app (app cw)");
            return;
        }
        h.rit = (int16_t)(atoi(a->argv[2]) / HFRX_RIT_STEP * HFRX_RIT_STEP); /* clamped to +-HFRX_RIT_MAX */
        radio_hfrx_set(&h);
        vTaskDelay(pdMS_TO_TICKS(50)); /* the radio task retunes */
    } else if (a->argc > 1 && !strcmp(a->argv[1], "cal")) {
        hfrx_t h = radio_hfrx_get();
        if (h.mode != HFRX_CW) {
            cmd_err("cw: run the CW app (app cw)");
            return;
        }
        radio_cw_calibrate();
        vTaskDelay(pdMS_TO_TICKS(300));
        for (int i = 0; i < 100 && radio_status().state == RS_CAL; i++) { /* three keys: about 5 s */
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        radio_status_t rs = radio_status();
        if (rs.err) {
            cmd_err(rs.err);
            return;
        }
    } else if (a->argc > 1 && !strcmp(a->argv[1], "clear")) {
        cwrx_clear();
    } else if (a->argc > 1 && !strcmp(a->argv[1], "trace")) {
        /* the decoder's last elements: blocks of 10 ms (+ mark, - space) / dB over the noise, 12 a line */
        static int16_t len[CWDEC_TRACE];
        static int8_t db[CWDEC_TRACE];
        float dit;
        int n = cwrx_trace(len, db, (int)CWDEC_TRACE, &dit);
        OUT("cwtrace %d dit %d.%d\r\n", n, (int)dit, (int)(dit * 10.0f) % 10);
        for (int i = 0; i < n; i += 12) {
            char line[12 * 12 + 4]; /* " -32768/-128" at most */
            size_t p = 0;
            for (int j = i; j < n && j < i + 12 && p < sizeof line; j++) {
                p += (size_t)snprintf(line + p, sizeof line - p, " %+d/%d", len[j], db[j]);
            }
            OUT("ct%s\r\n", line);
        }
    } else if (a->argc > 1 && !strcmp(a->argv[1], "blocks")) {
        /* the decoder's last blocks (10 ms): power / threshold in dB (absolute), + key down, 16 a line */
        static int8_t db[CWDEC_BLOCKS], thr[CWDEC_BLOCKS];
        static bool key[CWDEC_BLOCKS];
        int n = cwrx_blocks(db, thr, key, (int)CWDEC_BLOCKS);
        OUT("cwblocks %d\r\n", n);
        for (int i = 0; i < n; i += 16) {
            char line[16 * 11 + 4]; /* " -126/-126+" at most */
            size_t p = 0;
            for (int j = i; j < n && j < i + 16 && p < sizeof line; j++) {
                p += (size_t)snprintf(line + p, sizeof line - p, " %d/%d%s", db[j], thr[j], key[j] ? "+" : "");
            }
            OUT("cb%s\r\n", line);
        }
    } else if (a->argc > 1) {
        cmd_err("cw send <text> | wpm <5-40> | weight <30-70> | rit <Hz> | cal | clear | trace | blocks  (set cwpitch / cwfilter / "
                "cwkeyer / sidetone)");
        return;
    }
    int wpm, weight;
    bool busy;
    const char *e;
    cwtx_get(&wpm, &weight, &busy, &e);
    hfrx_t h = radio_hfrx_get();
    int32_t fix;
    bool fixed = radio_cw_fix(&fix);
    OUT("cw wpm %d weight %d %s last %s pitch %d filter %d rit %d fix %s%ld keyer %s sidetone %s\r\n", wpm, weight,
        busy ? "sending" : "idle", e ? e : "ok", cw_pitch_hz(), cw_filter_hz(), h.mode == HFRX_CW ? h.rit : 0,
        fixed ? "" : "none ", (long)fix, cw_keyer_names[cfg.cw_keyer % CWK_TYPES], sidetone_names[cfg.sidetone % ST_TYPES]);
    char t[CWDEC_TEXT];
    uint32_t cnt;
    cwrx_text(t, CWDEC_TEXT - 1, &cnt);
    OUT("cwrx wpm %d chars %lu text %s\r\n", cwrx_wpm(), (unsigned long)cnt, t);
    cmd_ok();
}

static const cmd_t cmds[] = {
    {"band", cmd_band, "[160m..10m|2m|70cm|custom1-4|0-15] | custom [1-4] <kHz>  change band (TX 17-10 m, 2 m, 70 cm)"},
    {"tune", cmd_tune, "[on|off]  steady carrier for an antenna tuner (30 s at most, any key stops)"},
    {"cal", cmd_cal, "[now | mode <drive>]  frequency calibration, per band"},
    {"agc", cmd_agc, "[<index> [<volume>] | run]  receiver gain: state; (test) hold it, or the control on again"},
    {"hf", cmd_hf, "[<Hz> [am|usb|lsb|cw] [step Hz] | bw <Hz>]  the HF receiver (am|usb|lsb) / CW app (cw): tune it, show it"},
    {"cw", cmd_cw, "send <text> | wpm <n> | weight <n> | rit <Hz>  CW: keyer (test), receive offset; on the CW app's frequency (app cw)"},
    {"tone", cmd_tone, "<lo Hz> <hi Hz> <rows>  (test) strongest tone, mean and spread"},
    {"siv", cmd_siv, "<Hz> [rit Hz]  (test) smooth SSB tuning of the Si4732: BFO only, the kHz moves (28 kHz grid) at +-16 kHz"},
    {"sigrid", cmd_sigrid, "[clear | <lo kHz> <hi kHz>]  (test) Si4732 error per grid point (28 kHz): list, forget, measure with a calibration key (17-10 m)"},
    {"siprop", cmd_siprop, "<prop> <value>  (test) set a Si4732 property (hex)"},
    {"pilot", cmd_pilot, "on [ref Hz] | off  (test) BK4829 pilot at dial+2750 Hz holds the Si4732 on frequency"},
    {"bkrx", cmd_bkrx, "off | <chip> <hz> [fm|ssb|raw|r13|r15|dsb] [gain hex]  (test) receive on a BK4829"},
    {"bkreg", cmd_bkreg, "<chip> <reg> [val]  (test) BK4829 register (hex)"},
    {"bkst", cmd_bkst, "<chip>  (test) BK4829 RSSI / noise"},
};
CMD_GROUP(cmd_group_radio, "Radio, HF receiver, CW", cmds);
