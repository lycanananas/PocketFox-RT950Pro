/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "ftxtx.h"
#include "radio_app.h"
#include "tonetx.h"
#include "tables.h"
#include "FreeRTOS.h"
#include "task.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#define UPD_MS     2u
#define UPD_PER    (160u / UPD_MS) /* FT8: 80 updates per symbol */
#define UPD_PER4   (48u / UPD_MS)  /* FT4: 24 */
#define BT         2.0f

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

int ftxtx_run(const ftxtx_t *p, uint32_t *keyed_ms)
{
    *keyed_ms = 0;
    nsym = p->ft4 ? FT4_SYMBOLS : FT8_SYMBOLS;
    per = p->ft4 ? UPD_PER4 : UPD_PER;
    pulse = p->ft4 ? ftxtx_pulse4 : ftxtx_pulse;
    if (p->first >= nsym || p->exp > 6) {
        return -1;
    }
    memcpy(cur, p->sym, nsym);
    int rc = 0;
    /* a 103 ms glide up to tone sym[first] while the PA comes up (tonetx_begin) */
    txleak_err_t e = tonetx_begin(p->hz, p->drive, p->ft4 ? TXPA_FT4_MAX_MS : TXPA_LONG_MAX_MS,
                                  reg40(p, (float)cur[p->first]));
    if (e != TXLEAK_OK) {
        return -2 - (int)e;
    }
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
        if (radio_abort) {
            rc = -50; /* halted: radio_halt() (PTT, the TX key, console, watchdog) */
            break;
        }
        uint16_t v = reg40(p, tone_at(p, j));
        if (v != last) {
            tonetx_reg40(v);
            last = v;
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(UPD_MS));
    }
    *keyed_ms = txleak_keyed_ms();
    tonetx_end();
    return rc;
}
