#include "app.h"
#include "dsp.h"
#include "txleak.h"

#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "task.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

const band_t bands[NBANDS] = {
    {"17m", 18100000u},
    {"15m", 21074000u},
    {"12m", 24915000u},
    {"10m", 28074000u},
};

const char *const cq_names[CQ_TYPES] = {"CQ", "CQ DX", "CQ POTA", "CQ TEST"};
const char *const pick_names[PICK_TYPES] = {"best", "farthest", "strongest", "first"};
const char *const power_names[PWR_LEVELS] = {"Low", "Lowest"};
const uint8_t power_drive[PWR_LEVELS] = {0x64, 0x50}; /* PA drive; 0x64 = factory HF Low, the ceiling */

settings_t cfg;
bandcal_t bandcal[NBAND_SEL];

uint32_t band_dial(int b)
{
    if (b == BAND_QRG) {
        return cfg.qrg_hz;
    }
    return bands[b >= 0 && b < NBANDS ? b : NBANDS - 1].dial;
}

const char *band_name(int b) { return b == BAND_QRG ? "Custom" : bands[b >= 0 && b < NBANDS ? b : NBANDS - 1].name; }

bool band_tx_ok(int b)
{
    uint32_t d = band_dial(b);
    return txleak_ham_band(d + 200u) && txleak_ham_band(d + 3000u);
}

/* ---- settings page: the last 2 KB sector of the MCU flash (bank 2), outside the program (linker limit) ---- */
#define SETTINGS_ADDR  0x080FF800u
#define SETTINGS_MAGIC    0x46543802u /* "FT8" v2 */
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
    cfg.cal_auto = 1;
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

static bool settings_sane(const settings_t *s)
{
    return s->band < NBAND_SEL && s->power < PWR_LEVELS && s->cq_type < CQ_TYPES;
}

bool settings_load(void)
{
    const settings_t *f = (const settings_t *)SETTINGS_ADDR;
    if (f->magic == SETTINGS_MAGIC && f->crc == settings_crc(f) && settings_sane(f) && f->cq_pick < PICK_TYPES &&
        f->qrg_hz >= QRG_MIN_HZ && f->qrg_hz <= QRG_MAX_HZ) {
        cfg = *f;
    } else if (f->magic == SETTINGS_MAGIC_V1 && f->band < NBANDS && settings_sane(f) &&
               *(const uint32_t *)(SETTINGS_ADDR + SETTINGS_V1_SIZE) ==
                   dsp_crc32(0, (const void *)SETTINGS_ADDR, SETTINGS_V1_SIZE)) {
        /* v1: keep what it has, defaults for the rest (saved as v2 on the next save) */
        settings_defaults();
        memcpy(&cfg, f, offsetof(settings_t, cq_pick));
        cfg.magic = SETTINGS_MAGIC;
    } else {
        settings_defaults();
        return false;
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
    return ok && memcmp((const void *)SETTINGS_ADDR, &cfg, sizeof cfg) == 0;
}

/* ---- UTC ---- */
static volatile int64_t utc_off; /* UTC ms = tick + utc_off */
static volatile bool utc_ok, utc_date;

uint64_t utc_ms(void) { return (uint64_t)((int64_t)xTaskGetTickCount() + utc_off); }

void utc_set(uint64_t ms)
{
    utc_off = (int64_t)ms - (int64_t)xTaskGetTickCount();
    utc_ok = true;
    utc_date = ms > 1600000000000ull; /* after 2020: a real date */
}

void utc_adjust(int32_t ms)
{
    utc_off += ms;
    utc_ok = true;
}

bool utc_valid(void) { return utc_ok; }

bool utc_date_known(void) { return utc_date; }

int32_t utc_slot(void) { return (int32_t)(utc_ms() / 15000u); }

uint64_t utc_at_tick(uint32_t tick) { return (uint64_t)((int64_t)tick + utc_off); }

uint32_t utc_tick_of(uint64_t ms) { return (uint32_t)((int64_t)ms - utc_off); }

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
