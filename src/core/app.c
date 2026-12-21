/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "spiflash.h"
#include "app.h"
#include "dsp.h"
#include "qlog.h"
#include "txleak.h"
#include "bandplan.h"
#include "fmtone.h"

#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "task.h"

#include <ctype.h>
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
    {"2m", 144174000u},
    {"70cm", 432174000u},
};

const char *const cq_names[CQ_TYPES] = {"CQ", "CQ DX", "CQ POTA", "CQ TEST"};
const char *const pick_names[PICK_TYPES] = {"best", "farthest", "strongest", "first"};
const char *const power_names[PWR_LEVELS] = {"Low", "Medium", "High"};

/* HF PA drive per level (Low, Medium, High) and 5 MHz row from 15 MHz. SPI 0xF190 holds the rows High, Mid, Low,
 * 16 bytes each (documented stock layout; the bench radio has 0xFA / 0x96 / 0x64 in every entry). */
static uint8_t hf_pa[PWR_LEVELS][16];
static bool hf_pa_factory;
/* VHF / UHF PA drive: SPI 0xF000 + 0x40 x level (High, Mid, Low) + 0x10 x row + index; row 0 UHF from 400 MHz in
 * 10 MHz steps, row 1 VHF from 130 MHz in 3 MHz steps (documented stock layout). 0x00 / 0xFF: no TX there. */
static uint8_t vu_pa[PWR_LEVELS][2][16];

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
    for (int l = 0; l < PWR_LEVELS; l++) {
        for (int r = 0; r < 2; r++) {
            sf_read(0xF000u + 0x40u * (uint32_t)(PWR_LEVELS - 1 - l) + 0x10u * (uint32_t)r, vu_pa[l][r], 16);
        }
    }
}

bool power_table_factory(void) { return hf_pa_factory; }

uint8_t power_drive(int level, uint32_t hz)
{
    if (level < 0 || level >= PWR_LEVELS) {
        level = PWR_LOW;
    }
    if (hz >= 64000000u) {
        int r = hz >= 400000000u ? 0 : 1, i;
        if (r == 0) {
            i = (int)((hz - 400000000u) / 10000000u);
        } else if (hz >= 130000000u && hz < 200000000u) {
            i = (int)((hz - 130000000u) / 3000000u);
        } else {
            return 0;
        }
        i = i > 15 ? 15 : i;
        uint8_t d = vu_pa[level][r][i];
        return d == 0xFFu || d > TXPA_DRIVE_MAX ? 0 : d;
    }
    int row = hz > 15000000u ? (int)((hz - 15000000u) / 5000000u) : 0;
    if (row > 15) {
        row = 15;
    }
    uint8_t d = hf_pa[level][row];
    return d ? d : 0x64u;
}

settings_t cfg;
bandcal_t bandcal[NBAND_SEL] __attribute__((section(".ram2"))); /* zero at start (mem_init) */

bool band_custom(int b) { return b >= BAND_QRG && b < NBAND_SEL; }

/* the presets' frequencies in FT4 (160 m, 60 m and 70 cm have none: FT8's) and WSPR (the dial: signals at
 * 1400-1600 Hz) */
static const uint32_t ft4_dial[NBANDS] = {18104000u, 21140000u, 24919000u, 28180000u, 1840000u, 3575000u,
                                          5357000u,  7047500u,  10140000u, 14080000u, 144170000u, 432174000u};
static const uint32_t wspr_dial[NBANDS] = {18104600u, 21094600u, 24924600u, 28124600u, 1836600u,  3568600u,
                                           5287200u,  7038600u,  10138700u, 14095600u, 144489000u, 432300000u};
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
    static const uint8_t order[NBAND_SEL] = {4, 5, 6, 7, 8, 9, 0, 1, 2, 3, BAND_2M, BAND_70CM, BAND_QRG, BAND_QRG + 1,
                                             BAND_QRG + 2, BAND_QRG + 3};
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
const char *const cw_keyer_names[CWK_TYPES] = {"Off", "Iambic B", "Iambic A", "Straight"};

const uint16_t tx_tot_s[TX_TOTS] = {30, 60, 120, 180, 300, 600};
int tx_tot_index(uint8_t v, int dflt) { return v >= 1u && v <= TX_TOTS ? v - 1 : dflt; }
uint32_t cw_tot_ms(void) { return tx_tot_s[tx_tot_index(cfg.cw_tot, 1)] * 1000u; }
uint32_t fm_tot_ms(void) { return tx_tot_s[tx_tot_index(cfg.fm_tot, 3)] * 1000u; }
const char *const sidetone_names[ST_TYPES] = {"Medium", "Off", "Low", "High"};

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
#define SETTINGS_MAGIC    0x4654380Au /* "FT8" v10 (older layouts are not read: development) */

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
    cfg.bat_volts = 1; /* the battery in volts on the top line */
    cfg.uart_log = 1;
    cfg.cq_pick = PICK_AUTO;
    cfg.auto_cq = 0;
    cfg.tot_min = 6;
    cfg.qrg_hz = 27265000u; /* 11 m FT8 */
    cfg.cw_keyer = CWK_IAMBIC_B; /* the paddle on in the CW app (the console's pins only there) */
    for (int m = 0; m < 3; m++) {
        cfg.mode_band[m] = cfg.band;
    }
}

static uint32_t settings_crc(const settings_t *s) { return dsp_crc32(0, s, offsetof(settings_t, crc)); }

_Static_assert(sizeof(settings_t) <= 2048u, "settings: one flash page");

static bool settings_sane(const settings_t *s)
{
    return s->band < NBAND_SEL && s->power < PWR_LEVELS && s->cq_type < CQ_TYPES;
}

static bool custom_ok(uint32_t hz) { return hz >= QRG_MIN_HZ && hz <= QRG_MAX_HZ; }

/* a saved HF receiver / CW state: kept if it makes sense, else 0 (the app's default) */
static void hfrx_mend(hfrx_t *h, bool cw)
{
    int n = 0;
    if (h->hz < HFRX_MIN_HZ || h->hz > HFRX_MAX_HZ || h->mode >= HFRX_MODES || (h->mode == HFRX_CW) != cw) {
        memset(h, 0, sizeof *h);
        return;
    }
    hfrx_steps(h->mode, &n);
    if (h->step >= n) {
        h->step = 0;
    }
    if (h->rit > HFRX_RIT_MAX || h->rit < -HFRX_RIT_MAX || !cw) {
        h->rit = 0;
    }
}

bool settings_load(void)
{
    const settings_t *f = (const settings_t *)SETTINGS_ADDR;
    if (!(f->magic == SETTINGS_MAGIC && f->crc == settings_crc(f) && settings_sane(f) && f->cq_pick < PICK_TYPES &&
          custom_ok(f->qrg_hz))) {
        settings_defaults();
        return false;
    }
    memcpy(&cfg, f, sizeof cfg);
    if (cfg.agc >= AGC_TYPES) {
        cfg.agc = AGC_CHIP;
    }
    if (cfg.cq_slot > 2u) {
        cfg.cq_slot = 0;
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
    for (int m = 0; m < 3; m++) {
        if (cfg.mode_band[m] >= NBAND_SEL || !band_dial(cfg.mode_band[m])) {
            cfg.mode_band[m] = cfg.band;
        }
    }
    hfrx_mend(&cfg.hf_rx, false);
    hfrx_mend(&cfg.hf_cw, true);
    if (cfg.cw_keyer >= CWK_TYPES) {
        cfg.cw_keyer = CWK_OFF;
    }
    if (cfg.cw_tot > TX_TOTS) {
        cfg.cw_tot = 0;
    }
    if (cfg.fm_tot > TX_TOTS) {
        cfg.fm_tot = 0;
    }
    if (cfg.sidetone >= ST_TYPES) {
        cfg.sidetone = ST_MID;
    }
    if (cfg.cw_wpm && (cfg.cw_wpm < 5u || cfg.cw_wpm > 40u)) {
        cfg.cw_wpm = 0;
    }
    if (cfg.cw_weight && (cfg.cw_weight < 30u || cfg.cw_weight > 70u)) {
        cfg.cw_weight = 0;
    }
    if (cfg.wspr_tx_pct > 50u) {
        cfg.wspr_tx_pct = 0;
    }
    for (int v = 0; v < 2; v++) {
        if (cfg.fm.vfo[v].state >= FMV_STATES || cfg.fm.vfo[v].step >= FM_STEPS || cfg.fm.vfo[v].squelch > 9u ||
            !fm_tone_valid(cfg.fm.vfo[v].tone_rx) || !fm_tone_valid(cfg.fm.vfo[v].tone_tx)) {
            memset(&cfg.fm.vfo[v], 0, sizeof cfg.fm.vfo[v]); /* the FM app's default */
        }
    }
    cfg.fm.active &= 1u;
    if (cfg.fm.mic > 9u) {
        cfg.fm.mic = 0;
    }
    cfg.call[sizeof cfg.call - 1] = 0;
    cfg.grid[sizeof cfg.grid - 1] = 0;
    if (!locator_norm(cfg.grid)) {
        cfg.grid[0] = 0; /* not a locator: none, never sent as one */
    }
    return true;
}

/* the page written: a copy of cfg taken at once, so a field another task changes meanwhile cannot spoil the CRC (a bad
 * CRC reads as no settings at the next start) */
static settings_t cfg_snap __attribute__((section(".ram2")));

bool settings_save(void)
{
    flash_write_begin(); /* one flash user at a time; the page is also read under it (qlog.c: bank 2 errata) */
    taskENTER_CRITICAL();
    cfg.magic = SETTINGS_MAGIC;
    cfg_snap = cfg;
    taskEXIT_CRITICAL();
    cfg_snap.crc = settings_crc(&cfg_snap);
    cfg.crc = cfg_snap.crc;
    if (memcmp((const void *)SETTINGS_ADDR, &cfg_snap, sizeof cfg_snap) == 0) {
        flash_write_end();
        return true;
    }
    const uint32_t *w = (const uint32_t *)(const void *)&cfg_snap;
    _Static_assert(sizeof(settings_t) % 4u == 0, "settings: whole words");
    bool ok = true;
    flash_unlock();
    if (flash_sector_erase(SETTINGS_ADDR) != FLASH_OPERATE_DONE) {
        ok = false;
    }
    for (uint32_t i = 0; ok && i < sizeof cfg_snap / 4u; i++) {
        if (flash_word_program(SETTINGS_ADDR + 4u * i, w[i]) != FLASH_OPERATE_DONE) {
            ok = false;
        }
    }
    flash_lock();
    ok = ok && memcmp((const void *)SETTINGS_ADDR, &cfg_snap, sizeof cfg_snap) == 0;
    flash_write_end();
    return ok;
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

/* The 32-bit ms tick made 64-bit, so UTC does not jump back after 49.7 days of uptime (called in a critical section;
 * utc_ms runs far more often than once per wrap). */
static uint32_t tick_last, tick_wraps;
static int64_t tick64_locked(uint32_t now)
{
    if (now < tick_last) {
        tick_wraps++;
    }
    tick_last = now;
    return ((int64_t)tick_wraps << 32) | now;
}

uint64_t utc_ms(void)
{
    taskENTER_CRITICAL();
    int64_t t = tick64_locked(xTaskGetTickCount()) + utc_off;
    taskEXIT_CRITICAL();
    return (uint64_t)t;
}

void utc_set_at(uint64_t ms, uint32_t tick, utc_src_t src)
{
    taskENTER_CRITICAL();
    uint32_t now = xTaskGetTickCount();
    utc_off = (int64_t)ms - (tick64_locked(now) - (int64_t)(uint32_t)(now - tick)); /* tick: a moment just past */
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

uint64_t utc_at_tick(uint32_t tick)
{
    taskENTER_CRITICAL();
    uint32_t now = xTaskGetTickCount();
    int64_t t = tick64_locked(now) - (int32_t)(now - tick) + utc_off; /* tick: a moment near now, past or ahead */
    taskEXIT_CRITICAL();
    return (uint64_t)t;
}

uint32_t utc_tick_of(uint64_t ms) { return (uint32_t)((int64_t)ms - utc_off_get()); }

void utc_hms(uint64_t ms, char out[9])
{
    uint32_t s = (uint32_t)((ms / 1000u) % 86400u);
    snprintf(out, 9, "%02lu:%02lu:%02lu", (unsigned long)(s / 3600u), (unsigned long)(s / 60u % 60u),
             (unsigned long)(s % 60u));
}

/* ---- locator ---- */
bool locator_norm(char *g)
{
    size_t n = strlen(g);
    for (size_t i = 0; i < n; i++) {
        g[i] = (char)toupper((unsigned char)g[i]);
    }
    if (n != 4 && n != 6) {
        return false;
    }
    if (g[0] < 'A' || g[0] > 'R' || g[1] < 'A' || g[1] > 'R' || !isdigit((unsigned char)g[2]) ||
        !isdigit((unsigned char)g[3])) {
        return false;
    }
    return n == 4 || (g[4] >= 'A' && g[4] <= 'X' && g[5] >= 'A' && g[5] <= 'X');
}

const char *my_locator4(void)
{
    static char g4[5];
    char g[sizeof cfg.grid];
    memcpy(g, cfg.grid, sizeof g);
    g[sizeof g - 1] = 0;
    if (!locator_norm(g)) {
        return "";
    }
    memcpy(g4, g, 4);
    g4[4] = 0;
    return g4;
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
