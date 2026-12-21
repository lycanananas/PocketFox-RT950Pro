/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "spiflash.h"
#include "app.h"
#include "dsp.h"
#include "qlog.h"
#include "txleak.h"
#include "bandplan.h"

#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "task.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

const band_t bands[NBANDS] = {
    {"17m", 18100000u}, /* indices 0-3 as in older settings */
    {"15m", 21074000u},
    {"12m", 24915000u},
    {"10m", 28074000u},
    {"160m", 1840000u}, /* receive only below 18 MHz */
    {"80m", 3573000u},
    {"60m", 5357000u},
    {"40m", 7074000u},
    {"30m", 10136000u},
    {"20m", 14074000u},
};

const char *const cq_names[CQ_TYPES] = {"CQ", "CQ DX", "CQ POTA", "CQ TEST"};
const char *const pick_names[PICK_TYPES] = {"best", "farthest", "strongest", "first"};
const char *const power_names[PWR_LEVELS] = {"Low", "Medium", "High"};

/* HF PA drive per level (Low, Medium, High) and 5 MHz row from 15 MHz. SPI 0xF190 holds the rows High, Mid, Low,
 * 16 bytes each (documented stock layout; the bench radio has 0xFA / 0x96 / 0x64 in every entry). */
static uint8_t hf_pa[PWR_LEVELS][16];
static bool hf_pa_factory;

void power_table_load(void)
{
    static const uint8_t dflt[PWR_LEVELS] = {0x64, 0x96, 0xFA};
    uint8_t t[48];
    sf_read(0xF190u, t, sizeof t);
    bool ok = true;
    for (unsigned i = 0; i < sizeof t; i++) {
        if (t[i] < 0x30u || t[i] > 0xFAu) {
            ok = false; /* erased or out of range: keep the stock values */
        }
    }
    for (int l = 0; l < PWR_LEVELS; l++) {
        for (int k = 0; k < 16; k++) {
            hf_pa[l][k] = ok ? t[(PWR_LEVELS - 1 - l) * 16 + k] : dflt[l];
        }
    }
    hf_pa_factory = ok;
}

bool power_table_factory(void) { return hf_pa_factory; }

uint8_t power_drive(int level, uint32_t hz)
{
    if (level < 0 || level >= PWR_LEVELS) {
        level = PWR_LOW;
    }
    int row = hz > 15000000u ? (int)((hz - 15000000u) / 5000000u) : 0;
    if (row > 15) {
        row = 15;
    }
    uint8_t d = hf_pa[level][row];
    return d ? d : 0x64u;
}

settings_t cfg;
bandcal_t bandcal[NBAND_SEL];

bool band_custom(int b) { return b >= BAND_QRG && b < NBAND_SEL; }

/* the presets' frequencies in FT4 (160 m and 60 m have none: FT8's) and WSPR (the dial: signals at 1400-1600 Hz) */
static const uint32_t ft4_dial[NBANDS] = {18104000u, 21140000u, 24919000u, 28180000u, 1840000u,
                                          3575000u,  5357000u,  7047500u,  10140000u, 14080000u};
static const uint32_t wspr_dial[NBANDS] = {18104600u, 21094600u, 24924600u, 28124600u, 1836600u,
                                           3568600u,  5287200u,  7038600u,  10138700u, 14095600u};
static uint8_t dial_mode;

void band_set_mode(int m) { dial_mode = (uint8_t)m; }

uint32_t band_dial(int b)
{
    if (b == BAND_QRG) {
        return cfg.qrg_hz;
    }
    if (band_custom(b)) {
        return cfg.custom_hz[b - BAND_QRG - 1];
    }
    int i = b >= 0 && b < NBANDS ? b : NBANDS - 1;
    return dial_mode == BAND_FT4 ? ft4_dial[i] : dial_mode == BAND_WSPR ? wspr_dial[i] : bands[i].dial;
}

const char *band_name(int b)
{
    static const char *const custom[NCUSTOM] = {"Custom 1", "Custom 2", "Custom 3", "Custom 4"};
    return band_custom(b) ? custom[b - BAND_QRG] : bands[b >= 0 && b < NBANDS ? b : NBANDS - 1].name;
}

bool custom_set(int i, uint32_t hz)
{
    if (i < 0 || i >= NCUSTOM || (hz && (hz < QRG_MIN_HZ || hz > QRG_MAX_HZ)) || (!hz && i == 0)) {
        return false;
    }
    if (i == 0) {
        cfg.qrg_hz = hz;
    } else {
        cfg.custom_hz[i - 1] = hz;
    }
    return true;
}

int band_step(int b, int d)
{
    static const uint8_t order[NBAND_SEL] = {4, 5, 6, 7, 8, 9, 0, 1, 2, 3, BAND_QRG, BAND_QRG + 1, BAND_QRG + 2,
                                             BAND_QRG + 3};
    int i = 0;
    while (i < NBAND_SEL - 1 && order[i] != b) {
        i++;
    }
    for (int k = 0; k < NBAND_SEL; k++) {
        i = ((i + (d < 0 ? -1 : 1)) % NBAND_SEL + NBAND_SEL) % NBAND_SEL;
        if (band_dial(order[i])) {
            return order[i]; /* a Custom one that is not set is passed over */
        }
    }
    return b;
}

int settings_region(void) { return cfg.region < REGIONS ? cfg.region : REGION_1; }

bool dial_tx_ok(uint32_t d) { return bandplan_tx_ok(d + 200u, d + 3000u, (region_t)settings_region()); }

bool band_tx_ok(int b) { return dial_tx_ok(band_dial(b)); }

const char *const cw_filter_names[CWF_TYPES] = {"500 Hz", "1.0 kHz", "1.2 kHz", "2.2 kHz", "3.0 kHz"};

static const int16_t cw_filter_w[CWF_TYPES] = {500, 1000, 1200, 2200, 3000};

int cw_filter_by_hz(int hz)
{
    for (int i = 0; i < CWF_TYPES; i++) {
        if (cw_filter_w[i] == hz) {
            return i;
        }
    }
    return -1;
}

int cw_filter_hz(void) { return cw_filter_w[cfg.cw_filter < CWF_TYPES ? cfg.cw_filter : 0]; }

int cw_pitch_hz(void)
{
    int p = cfg.cw_pitch10 * 10;
    return p >= CW_PITCH_MIN && p <= CW_PITCH_MAX ? p : CW_PITCH_DEFAULT;
}

/* ---- settings page: the last 2 KB sector of the MCU flash (bank 2), outside the program (linker limit) ---- */
#define SETTINGS_ADDR  0x080FF800u
#define SETTINGS_MAGIC    0x46543806u /* "FT8" v6: v5 + Custom 2-4 */
#define SETTINGS_MAGIC_V5 0x46543805u /* v5: v4 + drift, region and 2 reserved bytes; the CRC at Custom 2's place */
#define SETTINGS_V5_SIZE  offsetof(settings_t, custom_hz)
_Static_assert(offsetof(settings_t, custom_hz) == 52u, "v5's CRC was at offset 52");
#define SETTINGS_MAGIC_V4 0x46543804u /* v4: v3's layout, 10 preset bands (Custom 4 -> 10); the CRC at drift's place */
#define SETTINGS_V4_SIZE  offsetof(settings_t, drift)
_Static_assert(offsetof(settings_t, drift) == 48u, "v4's CRC was at offset 48");
#define SETTINGS_MAGIC_V3 0x46543803u
#define SETTINGS_MAGIC_V2 0x46543802u /* v2: the same up to qrg_hz, the CRC at offset 44 */
#define SETTINGS_V2_SIZE  44u
#define SETTINGS_MAGIC_V1 0x46543801u /* v1: the same up to uart_log, then rsv[2] and the CRC at offset 36 */
#define SETTINGS_V1_SIZE  36u

void settings_defaults(void)
{
    memset(&cfg, 0, sizeof cfg);
    cfg.magic = SETTINGS_MAGIC;
    strcpy(cfg.grid, "JO90");
    cfg.band = 3;
    cfg.power = PWR_LOW;
    cfg.tx_hz = 0;
    cfg.cq_type = CQ_PLAIN;
    cfg.auto_seq = 1;
    cfg.cal_auto = CAL_30;
    cfg.time_auto = 1;
    cfg.backlight = 1;
    cfg.uart_log = 1;
    cfg.cq_pick = PICK_AUTO;
    cfg.auto_cq = 0;
    cfg.tot_min = 6;
    cfg.qrg_hz = 27265000u; /* 11 m FT8 */
}

static uint32_t settings_crc(const settings_t *s) { return dsp_crc32(0, s, offsetof(settings_t, crc)); }

_Static_assert(offsetof(settings_t, cq_pick) == 34u, "settings v1 prefix");
_Static_assert(offsetof(settings_t, qrg_hz) == 40u && offsetof(settings_t, gps) == SETTINGS_V2_SIZE, "settings v2 prefix");
_Static_assert(sizeof(settings_t) == 68u, "settings v6 layout");

static bool settings_sane(const settings_t *s)
{
    return s->band < NBAND_SEL && s->power < PWR_LEVELS && s->cq_type < CQ_TYPES;
}

static bool custom_ok(uint32_t hz) { return hz >= QRG_MIN_HZ && hz <= QRG_MAX_HZ; }

bool settings_load(void)
{
    const settings_t *f = (const settings_t *)SETTINGS_ADDR;
    if ((f->magic == SETTINGS_MAGIC && f->crc == settings_crc(f)) ||
        (f->magic == SETTINGS_MAGIC_V5 && *(const uint32_t *)(SETTINGS_ADDR + SETTINGS_V5_SIZE) ==
                                              dsp_crc32(0, (const void *)SETTINGS_ADDR, SETTINGS_V5_SIZE))) {
        /* v6, or v5 (Custom 2-4 not set: saved as v6 on the next save) */
        if (!(settings_sane(f) && f->band < (f->magic == SETTINGS_MAGIC ? NBAND_SEL : BAND_QRG + 1u) &&
              f->cq_pick < PICK_TYPES && custom_ok(f->qrg_hz))) {
            settings_defaults();
            return false;
        }
        settings_defaults();
        memcpy(&cfg, f, f->magic == SETTINGS_MAGIC ? sizeof cfg : SETTINGS_V5_SIZE);
        cfg.magic = SETTINGS_MAGIC;
        if (cfg.agc >= AGC_TYPES) {
            cfg.agc = AGC_CHIP;
        }
        if (cfg.cq_slot > 2u) {
            cfg.cq_slot = 0;
        }
    } else if ((f->magic == SETTINGS_MAGIC_V4 || f->magic == SETTINGS_MAGIC_V3) &&
               *(const uint32_t *)(SETTINGS_ADDR + SETTINGS_V4_SIZE) ==
                   dsp_crc32(0, (const void *)SETTINGS_ADDR, SETTINGS_V4_SIZE) &&
               f->band <= (f->magic == SETTINGS_MAGIC_V3 ? NBANDS_V3 : BAND_QRG) && settings_sane(f) &&
               f->cq_pick < PICK_TYPES) {
        /* v4 (and v3): all of it, the new fields at their defaults (saved as v5 on the next save) */
        bool v3 = f->magic == SETTINGS_MAGIC_V3;
        settings_defaults();
        memcpy(&cfg, f, SETTINGS_V4_SIZE);
        cfg.magic = SETTINGS_MAGIC;
        if (v3 && cfg.band == NBANDS_V3) {
            cfg.band = BAND_QRG;
        }
        if (cfg.qrg_hz < QRG_MIN_HZ || cfg.qrg_hz > QRG_MAX_HZ) {
            cfg.qrg_hz = 27265000u;
        }
        if (cfg.agc >= AGC_TYPES) {
            cfg.agc = AGC_CHIP;
        }
        if (cfg.cq_slot > 2u) {
            cfg.cq_slot = 0;
        }
    } else if (f->magic == SETTINGS_MAGIC_V2 && settings_sane(f) && f->cq_pick < PICK_TYPES &&
               *(const uint32_t *)(SETTINGS_ADDR + SETTINGS_V2_SIZE) ==
                   dsp_crc32(0, (const void *)SETTINGS_ADDR, SETTINGS_V2_SIZE)) {
        /* v2: all of it, the GPS off (saved as v4 on the next save) */
        settings_defaults();
        memcpy(&cfg, f, SETTINGS_V2_SIZE);
        cfg.magic = SETTINGS_MAGIC;
        if (cfg.band == NBANDS_V3) {
            cfg.band = BAND_QRG;
        }
        if (cfg.qrg_hz < QRG_MIN_HZ || cfg.qrg_hz > QRG_MAX_HZ) {
            cfg.qrg_hz = 27265000u;
        }
    } else if (f->magic == SETTINGS_MAGIC_V1 && f->band < NBANDS_V3 && settings_sane(f) &&
               *(const uint32_t *)(SETTINGS_ADDR + SETTINGS_V1_SIZE) ==
                   dsp_crc32(0, (const void *)SETTINGS_ADDR, SETTINGS_V1_SIZE)) {
        /* v1: keep what it has, defaults for the rest (saved as v4 on the next save) */
        settings_defaults();
        memcpy(&cfg, f, offsetof(settings_t, cq_pick));
        cfg.magic = SETTINGS_MAGIC;
    } else {
        settings_defaults();
        return false;
    }
    if (cfg.rx >= RX_CHIPS) {
        cfg.rx = RX_SI4732;
    }
    if (cfg.drift >= DRIFT_TYPES) {
        cfg.drift = DRIFT_COSTAS;
    }
    if (cfg.region >= REGIONS) {
        cfg.region = REGION_1;
    }
    if (cfg.cw_filter >= CWF_TYPES) {
        cfg.cw_filter = CWF_500;
    }
    if (cfg.cw_pitch10 && (cfg.cw_pitch10 < CW_PITCH_MIN / 10 || cfg.cw_pitch10 > CW_PITCH_MAX / 10)) {
        cfg.cw_pitch10 = 0;
    }
    for (int i = 0; i < NCUSTOM - 1; i++) {
        if (cfg.custom_hz[i] && !custom_ok(cfg.custom_hz[i])) {
            cfg.custom_hz[i] = 0;
        }
    }
    if (!band_dial(cfg.band)) {
        cfg.band = BAND_QRG; /* a Custom frequency that is not set */
    }
    cfg.call[sizeof cfg.call - 1] = 0;
    cfg.grid[sizeof cfg.grid - 1] = 0;
    return true;
}

bool settings_save(void)
{
    cfg.magic = SETTINGS_MAGIC;
    cfg.crc = settings_crc(&cfg);
    if (memcmp((const void *)SETTINGS_ADDR, &cfg, sizeof cfg) == 0) {
        return true;
    }
    const uint32_t *w = (const uint32_t *)(const void *)&cfg;
    _Static_assert(sizeof(settings_t) % 4u == 0, "settings: whole words");
    bool ok = true;
    flash_write_begin();
    flash_unlock();
    if (flash_sector_erase(SETTINGS_ADDR) != FLASH_OPERATE_DONE) {
        ok = false;
    }
    for (uint32_t i = 0; ok && i < sizeof cfg / 4u; i++) {
        if (flash_word_program(SETTINGS_ADDR + 4u * i, w[i]) != FLASH_OPERATE_DONE) {
            ok = false;
        }
    }
    flash_lock();
    flash_write_end();
    return ok && memcmp((const void *)SETTINGS_ADDR, &cfg, sizeof cfg) == 0;
}

/* ---- UTC ---- */
/* utc_off is 64-bit: written by several tasks (PC, GPS, by hand, decodes) and read by the radio loop, so every
 * access goes through a critical section (a 64-bit load or store is two instructions on the Cortex-M4). */
static volatile int64_t utc_off; /* UTC ms = tick + utc_off */
static volatile bool utc_ok, utc_date;
static volatile uint8_t utc_src; /* utc_src_t */
static int32_t utc_auto_sum; /* ms moved from decodes since the last set */

static int64_t utc_off_get(void)
{
    taskENTER_CRITICAL();
    int64_t o = utc_off;
    taskEXIT_CRITICAL();
    return o;
}

uint64_t utc_ms(void) { return (uint64_t)((int64_t)xTaskGetTickCount() + utc_off_get()); }

void utc_set_at(uint64_t ms, uint32_t tick, utc_src_t src)
{
    taskENTER_CRITICAL();
    utc_off = (int64_t)ms - (int64_t)tick;
    utc_ok = true;
    utc_date = ms > 1600000000000ull; /* after 2020: a real date */
    utc_src = (uint8_t)src;
    utc_auto_sum = 0;
    taskEXIT_CRITICAL();
}

void utc_set(uint64_t ms) { utc_set_at(ms, xTaskGetTickCount(), UTC_SRC_PC); }

void utc_set_manual(uint64_t ms)
{
    if (ms < 86400000ull && utc_date) {
        ms += utc_ms() / 86400000ull * 86400000ull; /* time only: keep the known date */
    }
    utc_set_at(ms, xTaskGetTickCount(), UTC_SRC_HAND);
}

int32_t utc_adjust_auto(int32_t ms)
{
    if (ms > UTC_AUTO_STEP_MS) {
        ms = UTC_AUTO_STEP_MS;
    } else if (ms < -UTC_AUTO_STEP_MS) {
        ms = -UTC_AUTO_STEP_MS;
    }
    /* a time from the PC, GPS or hand is right to well under a second: decodes only trim it (stations with a bad
     * clock, or our own echo, once walked it a second back) */
    if (utc_src == UTC_SRC_PC || utc_src == UTC_SRC_GPS || utc_src == UTC_SRC_HAND) {
        if (utc_auto_sum + ms > UTC_AUTO_MAX_MS) {
            ms = UTC_AUTO_MAX_MS - utc_auto_sum;
        } else if (utc_auto_sum + ms < -UTC_AUTO_MAX_MS) {
            ms = -UTC_AUTO_MAX_MS - utc_auto_sum;
        }
    }
    if (ms) {
        utc_adjust(ms);
        utc_auto_sum += ms;
    }
    return ms;
}

const char *utc_source_name(void)
{
    static const char *const n[] = {"nobody", "the PC", "hand", "signals", "GPS"};
    return n[utc_src <= UTC_SRC_GPS ? utc_src : 0];
}

void utc_adjust(int32_t ms)
{
    taskENTER_CRITICAL();
    utc_off += ms;
    utc_ok = true;
    if (utc_src == UTC_SRC_NONE) {
        utc_src = UTC_SRC_SIGNALS;
    }
    taskEXIT_CRITICAL();
}

bool utc_valid(void) { return utc_ok; }

bool utc_date_known(void) { return utc_date; }

int32_t utc_slot(void) { return (int32_t)(utc_ms() / 15000u); }

uint64_t utc_at_tick(uint32_t tick) { return (uint64_t)((int64_t)tick + utc_off_get()); }

uint32_t utc_tick_of(uint64_t ms) { return (uint32_t)((int64_t)ms - utc_off_get()); }

void utc_hms(uint64_t ms, char out[9])
{
    uint32_t s = (uint32_t)((ms / 1000u) % 86400u);
    snprintf(out, 9, "%02lu:%02lu:%02lu", (unsigned long)(s / 3600u), (unsigned long)(s / 60u % 60u),
             (unsigned long)(s % 60u));
}

/* ---- grid distance ---- */
static bool grid_ll(const char *g, float *lat, float *lon)
{
    if (strlen(g) < 4 || g[0] < 'A' || g[0] > 'R' || g[1] < 'A' || g[1] > 'R' || g[2] < '0' || g[2] > '9' ||
        g[3] < '0' || g[3] > '9') {
        return false;
    }
    *lon = (float)(g[0] - 'A') * 20.0f - 180.0f + (float)(g[2] - '0') * 2.0f + 1.0f;
    *lat = (float)(g[1] - 'A') * 10.0f - 90.0f + (float)(g[3] - '0') * 1.0f + 0.5f;
    return true;
}

bool grid_dist(const char *a, const char *b, int *km, int *az)
{
    float la1, lo1, la2, lo2;
    if (!grid_ll(a, &la1, &lo1) || !grid_ll(b, &la2, &lo2)) {
        return false;
    }
    const float d2r = 3.14159265f / 180.0f;
    la1 *= d2r;
    lo1 *= d2r;
    la2 *= d2r;
    lo2 *= d2r;
    float c = sinf(la1) * sinf(la2) + cosf(la1) * cosf(la2) * cosf(lo2 - lo1);
    c = c > 1.0f ? 1.0f : c < -1.0f ? -1.0f : c;
    *km = (int)(6371.0f * acosf(c) + 0.5f);
    float y = sinf(lo2 - lo1) * cosf(la2), x = cosf(la1) * sinf(la2) - sinf(la1) * cosf(la2) * cosf(lo2 - lo1);
    *az = (int)(atan2f(y, x) / d2r + 360.5f) % 360;
    return true;
}
