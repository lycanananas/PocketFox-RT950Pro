/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "ftxtx.h"
#include "radio_app.h"
#include "bk4829.h"
#include "txleak.h"
#include "tables.h"
#include "FreeRTOS.h"
#include "task.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

/* the chip that transmits: chip 1 (HF, 70 cm; the calibration always), chip 0 on 2 m (txleak_pa_chip) */
static int chip_now = 1;
#define CHIP chip_now
#define UPD_MS     2u
#define UPD_PER    (160u / UPD_MS) /* FT8: 80 updates per symbol */
#define UPD_PER4   (48u / UPD_MS)  /* FT4: 24 */
#define BT         2.0f
#define PHASE_WORD 0x19u /* 2.4215 Hz: a quarter turn (90 degrees) in 103 ms */
#define PHASE_MS   103u
#define TONE_ON    0xA000u /* tone 1 on, gain 32 */

/* Registers set up for the message and put back afterwards. */
static const uint8_t saved_regs[] = {0x29, 0x7E, 0x2B, 0x47, 0x7D, 0x40, 0x70, 0x71, 0x72};
/* TX filter bypass for a DC path through the tone generator: DC filters, HPF300/LPF/pre-emphasis, AF filters, ALC. */
static const struct { uint8_t r; uint16_t v; } bypass[] = {
    {0x29, 0xA000}, {0x7E, 0x3006}, {0x2B, 0x0007}, {0x47, 0x6043}, {0x7D, 0xE97F},
};

/* FT8's frequency pulse (3 symbols long), sampled every UPD_MS: [-1.5 T, 1.5 T): ftxtx_pulse (src/apps/ftx/tables.c). */
_Static_assert(3 * UPD_PER == sizeof ftxtx_pulse / sizeof ftxtx_pulse[0], "tools/gen_tables.py: UPD_PER");
_Static_assert(BT == 2.0f, "tools/gen_tables.py: BT");
_Static_assert(3 * UPD_PER4 == sizeof ftxtx_pulse4 / sizeof ftxtx_pulse4[0], "tools/gen_tables.py: UPD_PER4");

/* the message being sent: symbols, updates per symbol, the pulse */
static uint32_t nsym = FT8_SYMBOLS, per = UPD_PER;
static const float *pulse = ftxtx_pulse;

static uint16_t reg40(const ftxtx_t *p, float tone)
{
    float m = ((float)p->m0_x16 + (float)p->step_x16 * tone) / 16.0f;
    int mi = (int)(m + 0.5f);
    if (mi < 0) {
        mi = 0;
    } else if (mi > 255) {
        mi = 255;
    }
    return (uint16_t)(0x3000u | ((uint32_t)(p->exp & 7u) << 8) | (uint32_t)mi); /* bit 12: deviation on */
}

static uint8_t cur[FTX_SYMBOLS_MAX];         /* the message being sent (symbols may be swapped) */
static const uint8_t *volatile swap_req;     /* ftxtx_swap */
static volatile int swap_res;

void ftxtx_swap(const uint8_t *sym)
{
    swap_req = sym;
}

int ftxtx_swap_result(void) { return swap_res; }

void ftxtx_swap_clear(void)
{
    swap_req = NULL;
    swap_res = FTXTX_SWAP_NONE;
}

/* At the boundary before symbol s: take the asked-for message if nothing sent so far differs. */
static void swap_check(uint32_t s)
{
    const uint8_t *n = swap_req;
    if (!n) {
        return;
    }
    swap_req = NULL;
    uint32_t d = 0;
    while (d < nsym && n[d] == cur[d]) {
        d++;
    }
    if (d == nsym) {
        swap_res = FTXTX_SWAP_DONE; /* the same message */
    } else if (d >= s + 2u) {
        memcpy(cur + d, n + d, nsym - d);
        swap_res = FTXTX_SWAP_DONE;
    } else {
        swap_res = FTXTX_SWAP_LATE;
    }
}

/* The smoothed tone (0..7, fractional) at update j of the message: the first and last symbols extended. */
static float tone_at(const ftxtx_t *p, uint32_t j)
{
    int32_t s = (int32_t)(j / per);
    uint32_t r = j % per;
    float f = 0;
    for (int32_t d = -1; d <= 1; d++) {
        int32_t k = s + d;
        if (k < (int32_t)p->first) {
            k = (int32_t)p->first;
        } else if (k >= (int32_t)nsym) {
            k = (int32_t)nsym - 1;
        }
        /* this symbol's pulse, centred on symbol k: index from -1.5 T */
        int32_t i = (int32_t)r + (1 - d) * (int32_t)per;
        f += (float)cur[k] * pulse[i];
    }
    return f;
}

static uint16_t cal_old[sizeof saved_regs];
static bool cal_on;

/* Calibration reference: FT8 tone `m` (REG_40 mantissa at exp 2; 22 = 60.08 Hz above hz) held, keyed exactly as
 * ftxtx_run keys a message but in stage B1 without the PA (path si-am). Returns the tone's offset in mHz, < 0 on error. */
static int32_t key_tone(uint32_t hz, uint8_t m, int drive, uint32_t max_ms)
{
    if (cal_on) {
        return -1;
    }
    chip_now = drive >= 0 ? txleak_pa_chip(hz) : 1; /* tune: the band's chip; calibration: chip 1 */
    for (size_t i = 0; i < sizeof saved_regs; i++) {
        cal_old[i] = bk_read(CHIP, saved_regs[i]);
    }
    for (size_t i = 0; i < sizeof bypass / sizeof bypass[0]; i++) {
        bk_write(CHIP, bypass[i].r, bypass[i].v);
    }
    bk_write(CHIP, 0x40, (uint16_t)(0x3000u | (2u << 8) | m));
    cal_on = true;
    TickType_t t_key = xTaskGetTickCount();
    txleak_err_t e = drive >= 0 ? txleak_start_pa(hz, (uint8_t)drive, max_ms, TONE_ON, PHASE_WORD)
                                : txleak_start_tone(CHIP, hz, TONE_ON, PHASE_WORD);
    if (e != TXLEAK_OK) {
        ftxtx_cal_stop();
        return -100 - (int32_t)e; /* -100 - txleak_err_t */
    }
    vTaskDelayUntil(&t_key, pdMS_TO_TICKS(PHASE_MS));
    bk_write(CHIP, 0x71, 0);
    return (int32_t)(13.8f * 4.0f * (1.0f + (float)m / 256.0f) * 1000.0f + 0.5f);
}

int32_t ftxtx_cal_start(uint32_t hz, uint8_t m, int drive) { return key_tone(hz, m, drive, TXLEAK_MAX_MS); }

int32_t ftxtx_tune_start(uint32_t hz, uint8_t drive) { return key_tone(hz, 0, drive, TXPA_TUNE_MAX_MS); }

void ftxtx_cal_stop(void)
{
    txleak_stop();
    if (cal_on) {
        static const uint8_t order[] = {6, 7, 8, 0, 1, 2, 3, 4, 5};
        for (size_t k = 0; k < sizeof order; k++) {
            bk_write(CHIP, saved_regs[order[k]], cal_old[order[k]]);
        }
        cal_on = false;
    }
}

/* WSPR: each symbol's tone held for 8192 / 12000 s, set at the symbol's start (time kept from the key, not added up) */
static int wspr_run(const ftxtx_t *p, uint32_t *keyed_ms)
{
    if (p->first || p->exp > 6) {
        return -1;
    }
    chip_now = txleak_pa_chip(p->hz);
    uint16_t old[sizeof saved_regs];
    for (size_t i = 0; i < sizeof saved_regs; i++) {
        old[i] = bk_read(CHIP, saved_regs[i]);
    }
    for (size_t i = 0; i < sizeof bypass / sizeof bypass[0]; i++) {
        bk_write(CHIP, bypass[i].r, bypass[i].v);
    }
    bk_write(CHIP, 0x40, reg40(p, (float)p->sym[0]));
    bk_write(CHIP, 0x71, 0);
    int rc = 0;
    TickType_t t_key = xTaskGetTickCount();
    txleak_err_t e = txleak_start_pa(p->hz, p->drive, TXPA_WSPR_MAX_MS, TONE_ON, PHASE_WORD);
    if (e != TXLEAK_OK) {
        rc = -2 - (int)e;
    } else {
        vTaskDelayUntil(&t_key, pdMS_TO_TICKS(PHASE_MS));
        bk_write(CHIP, 0x71, 0);
        TickType_t t0 = xTaskGetTickCount();
        for (uint32_t s = 0; s < WSPR_TX_SYMBOLS; s++) {
            if (!txleak_keyed()) {
                rc = -1;
                break;
            }
            if (ftxtx_abort) {
                rc = -50;
                break;
            }
            bk_write(CHIP, 0x40, reg40(p, (float)p->sym[s]));
            /* the next symbol's start: s + 1 symbols of 8192 / 12000 s after the first */
            TickType_t next = t0 + pdMS_TO_TICKS((uint32_t)(((uint64_t)(s + 1u) * 8192u * 1000u + 6000u) / 12000u));
            while ((int32_t)(next - xTaskGetTickCount()) > 0) {
                if (ftxtx_abort || !txleak_keyed()) {
                    break;
                }
                TickType_t left = next - xTaskGetTickCount();
                vTaskDelay(left > pdMS_TO_TICKS(20) ? pdMS_TO_TICKS(20) : left); /* PTT stops within 20 ms */
            }
        }
        *keyed_ms = txleak_keyed_ms();
        txleak_stop();
    }
    static const uint8_t order[] = {6, 7, 8, 0, 1, 2, 3, 4, 5};
    for (size_t k = 0; k < sizeof order; k++) {
        bk_write(CHIP, saved_regs[order[k]], old[order[k]]);
    }
    return rc;
}

int ftxtx_run(const ftxtx_t *p, uint32_t *keyed_ms)
{
    *keyed_ms = 0;
    if (p->wspr) {
        return wspr_run(p, keyed_ms);
    }
    nsym = p->ft4 ? FT4_SYMBOLS : FT8_SYMBOLS;
    per = p->ft4 ? UPD_PER4 : UPD_PER;
    pulse = p->ft4 ? ftxtx_pulse4 : ftxtx_pulse;
    if (p->first >= nsym || p->exp > 6) {
        return -1;
    }
    chip_now = txleak_pa_chip(p->hz);
    memcpy(cur, p->sym, nsym);
    uint16_t old[sizeof saved_regs];
    for (size_t i = 0; i < sizeof saved_regs; i++) {
        old[i] = bk_read(CHIP, saved_regs[i]);
    }
    for (size_t i = 0; i < sizeof bypass / sizeof bypass[0]; i++) {
        bk_write(CHIP, bypass[i].r, bypass[i].v);
    }
    bk_write(CHIP, 0x40, reg40(p, (float)cur[p->first]));
    bk_write(CHIP, 0x71, 0);

    int rc = 0;
    TickType_t t_key = xTaskGetTickCount();
    /* The tone on (offset 0: the key resets its phase) and turning before the PA ramp, so nothing goes out at the
     * bare carrier: a 103 ms glide up to tone sym[0] while the PA comes up. */
    txleak_err_t e = txleak_start_pa(p->hz, p->drive, p->ft4 ? TXPA_FT4_MAX_MS : TXPA_LONG_MAX_MS, TONE_ON, PHASE_WORD);
    if (e != TXLEAK_OK) {
        rc = -2 - (int)e;
    } else {
        vTaskDelayUntil(&t_key, pdMS_TO_TICKS(PHASE_MS)); /* a quarter turn since the word went in */
        bk_write(CHIP, 0x71, 0);
        TickType_t wake = xTaskGetTickCount();
        uint16_t last = 0;
        for (uint32_t j = p->first * per; j < nsym * per; j++) {
            if (j % per == 0) {
                swap_check(j / per);
            }
            if (!txleak_keyed()) {
                rc = -1; /* cut by the guard (key time, power) */
                break;
            }
            if (ftxtx_abort) {
                rc = -50; /* halted: radio_halt() (PTT, the TX key, console, watchdog) */
                break;
            }
            uint16_t v = reg40(p, tone_at(p, j));
            if (v != last) {
                bk_write(CHIP, 0x40, v);
                last = v;
            }
            vTaskDelayUntil(&wake, pdMS_TO_TICKS(UPD_MS));
        }
        *keyed_ms = txleak_keyed_ms();
        txleak_stop();
    }
    /* Old values back: tones off first. */
    static const uint8_t order[] = {6, 7, 8, 0, 1, 2, 3, 4, 5};
    for (size_t k = 0; k < sizeof order; k++) {
        bk_write(CHIP, saved_regs[order[k]], old[order[k]]);
    }
    return rc;
}
