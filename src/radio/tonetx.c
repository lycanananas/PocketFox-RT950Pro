/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "tonetx.h"
#include "bk4829.h"
#include "rfpath.h"
#include "FreeRTOS.h"
#include "task.h"

#include <stdbool.h>
#include <stddef.h>

#define PHASE_WORD 0x19u   /* 2.4215 Hz: a quarter turn (90 degrees) in 103 ms */
#define PHASE_MS   103u
#define TONE_ON    0xA000u /* tone 1 on, gain 32 */

/* Registers set up for the key and put back afterwards. */
static const uint8_t saved_regs[] = {0x29, 0x7E, 0x2B, 0x47, 0x7D, 0x40, 0x70, 0x71, 0x72};
/* TX filter bypass for a DC path through the tone generator: DC filters, HPF300/LPF/pre-emphasis, AF filters, ALC. */
static const struct { uint8_t r; uint16_t v; } bypass[] = {
    {0x29, 0xA000}, {0x7E, 0x3006}, {0x2B, 0x0007}, {0x47, 0x6043}, {0x7D, 0xE97F},
};

static int chip = 1;
static uint16_t old[sizeof saved_regs];
static bool begun;

static void restore(void)
{
    static const uint8_t order[] = {6, 7, 8, 0, 1, 2, 3, 4, 5}; /* tones off first */
    for (size_t k = 0; k < sizeof order; k++) {
        bk_write(chip, saved_regs[order[k]], old[order[k]]);
    }
    begun = false;
}

txleak_err_t tonetx_begin(uint32_t hz, int drive, uint32_t max_ms, uint16_t reg40)
{
    if (begun) {
        return TXLEAK_EKEYED;
    }
    chip = drive >= 0 ? rf_chip(hz) : 1;
    for (size_t i = 0; i < sizeof saved_regs; i++) {
        old[i] = bk_read(chip, saved_regs[i]);
    }
    for (size_t i = 0; i < sizeof bypass / sizeof bypass[0]; i++) {
        bk_write(chip, bypass[i].r, bypass[i].v);
    }
    bk_write(chip, 0x40, reg40);
    bk_write(chip, 0x71, 0);
    begun = true;
    TickType_t t_key = xTaskGetTickCount();
    /* the tone on (offset 0: the key resets its phase) before the PA ramp, so nothing goes out at the bare carrier */
    txleak_err_t e = drive >= 0 ? txleak_start_pa(hz, (uint8_t)drive, max_ms, TONE_ON, PHASE_WORD)
                                : txleak_start_tone(chip, hz, TONE_ON, PHASE_WORD);
    if (e != TXLEAK_OK) {
        txleak_stop();
        restore();
        return e;
    }
    vTaskDelayUntil(&t_key, pdMS_TO_TICKS(PHASE_MS)); /* a quarter turn since the word went in */
    bk_write(chip, 0x71, 0);
    return TXLEAK_OK;
}

void tonetx_reg40(uint16_t v) { bk_write(chip, 0x40, v); }

void tonetx_end(void)
{
    txleak_stop();
    if (begun) {
        restore();
    }
}

int32_t tonetx_cal_start(uint32_t hz, uint8_t m, int drive)
{
    txleak_err_t e = tonetx_begin(hz, drive, TXLEAK_MAX_MS, (uint16_t)(0x3000u | (2u << 8) | m));
    if (e != TXLEAK_OK) {
        return -100 - (int32_t)e;
    }
    return (int32_t)(13.8f * 4.0f * (1.0f + (float)m / 256.0f) * 1000.0f + 0.5f);
}

int32_t tonetx_tune_start(uint32_t hz, uint8_t drive)
{
    txleak_err_t e = tonetx_begin(hz, drive, TXPA_TUNE_MAX_MS, (uint16_t)(0x3000u | (2u << 8)));
    return e == TXLEAK_OK ? 0 : -100 - (int32_t)e;
}
