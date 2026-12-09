#include "app.h"
#include "dsp.h"

#include "at32f403a_407.h"
#include "FreeRTOS.h"
#include "task.h"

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
const char *const power_names[PWR_LEVELS] = {"Low", "QRP"};
const uint8_t power_drive[PWR_LEVELS] = {0x64, 0x50}; /* PA drive; 0x64 = factory HF Low, the ceiling */

settings_t cfg;
bandcal_t bandcal[NBANDS];

/* ---- settings page: the last 2 KB sector of the MCU flash (bank 2), outside the program (linker limit) ---- */
#define SETTINGS_ADDR  0x080FF800u
#define SETTINGS_MAGIC 0x46543801u /* "FT8" v1 */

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
}

static uint32_t settings_crc(const settings_t *s) { return dsp_crc32(0, s, offsetof(settings_t, crc)); }

bool settings_load(void)
{
    const settings_t *f = (const settings_t *)SETTINGS_ADDR;
    if (f->magic != SETTINGS_MAGIC || f->crc != settings_crc(f) || f->band >= NBANDS || f->power >= PWR_LEVELS ||
        f->cq_type >= CQ_TYPES) {
        settings_defaults();
        return false;
    }
    cfg = *f;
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
static volatile bool utc_ok;

uint64_t utc_ms(void) { return (uint64_t)((int64_t)xTaskGetTickCount() + utc_off); }

void utc_set(uint64_t ms)
{
    utc_off = (int64_t)ms - (int64_t)xTaskGetTickCount();
    utc_ok = true;
}

void utc_adjust(int32_t ms)
{
    utc_off += ms;
    utc_ok = true;
}

bool utc_valid(void) { return utc_ok; }

int32_t utc_slot(void) { return (int32_t)(utc_ms() / 15000u); }

uint64_t utc_at_tick(uint32_t tick) { return (uint64_t)((int64_t)tick + utc_off); }

uint32_t utc_tick_of(uint64_t ms) { return (uint32_t)((int64_t)ms - utc_off); }

void utc_hms(uint64_t ms, char out[9])
{
    uint32_t s = (uint32_t)((ms / 1000u) % 86400u);
    snprintf(out, 9, "%02lu:%02lu:%02lu", (unsigned long)(s / 3600u), (unsigned long)(s / 60u % 60u),
             (unsigned long)(s % 60u));
}
