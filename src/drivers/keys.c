/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "keys.h"
#include "app.h"
#include "board.h"
#include "clock.h"

#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

#include <string.h>
#include <strings.h>

#define POLL_MS    2u
#define SCAN_MS    10u
#define LONG_MS    700u
#define PER_DETENT 2
#define SETTLE_US  10u  /* a driven row to the column read */
#define RECOVER_US 100u /* at most, for a released row to come back up */
#define MATRIX_KEYS ((1u << (K_VM + 1)) - 1u) /* K_0 .. K_VM */

static const pin_t drive[4] = {PIN(GPIOC, 0), PIN(GPIOC, 1), PIN(GPIOC, 2), PIN(GPIOC, 3)};
static const pin_t sense[4] = {PIN(GPIOD, 7), PIN(GPIOD, 6), PIN(GPIOD, 5), PIN(GPIOD, 4)};
#define PIN_PTT_A  PIN(GPIOE, 3)
#define PIN_PTT_B  PIN(GPIOE, 2)
#define PIN_PTT_X  PIN(GPIOE, 6)
#define PIN_SIDE1  PIN(GPIOE, 5)
#define PIN_SIDE2  PIN(GPIOA, 12)
#define PIN_ENC_A  PIN(GPIOB, 4)
#define PIN_ENC_B  PIN(GPIOB, 5)

/* Matrix rows (PC0..PC3 low) x columns (PD7..PD4), and the ground row (no row driven). */
static const uint8_t rows[4][4] = {
    {K_MENU, K_ABC, K_BACK, K_VM},
    {K_3, K_6, K_9, K_HASH},
    {K_2, K_5, K_8, K_0},
    {K_UP, K_DOWN, K_LEFT, K_RIGHT},
};
static const uint8_t ground[4] = {K_1, K_4, K_7, K_STAR};

static const char *const names[K_COUNT] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "star", "hash", "menu", "back", "up", "down", "left", "right",
    "abc", "vm", "ptt", "side1", "side2", "knob",
};

static QueueHandle_t q;
static volatile bool ptt_down;

const char *key_name(key_id_t k) { return k < K_COUNT ? names[k] : "?"; }

bool key_parse(const char *s, key_id_t *out)
{
    for (int i = 0; i < K_COUNT; i++) {
        if (!strcasecmp(s, names[i])) {
            *out = (key_id_t)i;
            return true;
        }
    }
    if (!strcasecmp(s, "ok")) {
        *out = K_MENU;
        return true;
    }
    if (!strcmp(s, "*")) {
        *out = K_STAR;
        return true;
    }
    if (!strcmp(s, "#")) {
        *out = K_HASH;
        return true;
    }
    return false;
}

bool keys_get(key_ev_t *e, uint32_t timeout_ms) { return xQueueReceive(q, e, pdMS_TO_TICKS(timeout_ms)) == pdTRUE; }

void keys_inject(key_ev_t e) { xQueueSend(q, &e, 0); }

bool keys_ptt_down(void) { return ptt_down; }

static void put(uint8_t k, uint8_t kind, int8_t v)
{
    key_ev_t e = {k, kind, v};
    xQueueSend(q, &e, 0);
}

static uint8_t cols_low(void)
{
    uint8_t m = 0;
    for (int c = 0; c < 4; c++) {
        if (!pin_read(sense[c])) {
            m |= (uint8_t)(1u << c);
        }
    }
    return m;
}

/* A released row is pulled back up only through the pressed key and its column's pull-up: measured 5-8 us
 * (2026-12-21, console kscan), longer than the old fixed 5 us, so the next rows saw the same key (3 read as 2, 3,
 * up). Wait for the columns instead; a line still low after RECOVER_US spoils the scan. */
static bool cols_back(uint8_t want)
{
    for (uint32_t us = 0; us < RECOVER_US; us++) {
        if (cols_low() == want) {
            return true;
        }
        delay_us(1);
    }
    return cols_low() == want;
}

/* One reading of every key into *out (1 << key_id_t). False: the matrix part is not to be trusted (a line did not
 * recover, or two rows in one column: one key bridging, or a ghost of three); *out then holds only the PTTs and the
 * side keys. */
static bool scan(uint32_t *out)
{
    uint32_t m = 0;
    bool ok = true;
    uint8_t gnd = cols_low(); /* the ground row: a column shorted with no row driven */
    for (int c = 0; c < 4; c++) {
        if (gnd & (1u << c)) {
            m |= 1u << ground[c];
        }
    }
    uint8_t seen = 0;
    for (int r = 0; r < 4 && ok; r++) {
        pin_clr(drive[r]);
        delay_us(SETTLE_US);
        uint8_t low = (uint8_t)(cols_low() & ~gnd);
        pin_set(drive[r]);
        if (low & seen) {
            ok = false;
        }
        seen |= low;
        for (int c = 0; c < 4; c++) {
            if (low & (1u << c)) {
                m |= 1u << rows[r][c];
            }
        }
        if (!cols_back(gnd)) {
            ok = false;
        }
    }
    if (!ok) {
        m = 0;
    }
    if (!pin_read(PIN_PTT_A) || !pin_read(PIN_PTT_B) || !pin_read(PIN_PTT_X)) {
        m |= 1u << K_PTT;
    }
    if (!pin_read(PIN_SIDE1)) {
        m |= 1u << K_SIDE1;
    }
    if (!pin_read(PIN_SIDE2)) {
        m |= 1u << K_SIDE2;
    }
    *out = m;
    return ok;
}

void keys_pins_init(void)
{
    for (int i = 0; i < 4; i++) {
        pin_mode(drive[i], PIN_CFG_OUT_OD);
        pin_set(drive[i]);
        pin_input_pullup(sense[i]);
    }
    pin_input_pullup(PIN_PTT_A);
    pin_input_pullup(PIN_PTT_B);
    pin_input_pullup(PIN_PTT_X);
    pin_input_pullup(PIN_SIDE1);
    pin_input_pullup(PIN_SIDE2);
    pin_input_pullup(PIN_ENC_A);
    pin_input_pullup(PIN_ENC_B);
}

uint32_t keys_raw(void)
{
    uint32_t m;
    (void)scan(&m);
    return m;
}

void keys_matrix(keys_matrix_t *out, uint32_t settle_us)
{
    vTaskSuspendAll(); /* the input task scans the same pins */
    out->ground = cols_low();
    for (int r = 0; r < 4; r++) {
        pin_clr(drive[r]);
        delay_us(settle_us);
        out->row[r] = cols_low();
        pin_set(drive[r]);
        uint32_t us = 0;
        while (cols_low() != out->ground && us < 255u) {
            delay_us(1);
            us++;
        }
        out->recover_us[r] = (uint8_t)us;
        delay_us(settle_us);
    }
    for (int r = 0; r < 4; r++) {
        pin_clr(drive[r]);
    }
    delay_us(settle_us);
    out->all = cols_low();
    for (int r = 0; r < 4; r++) {
        pin_set(drive[r]);
    }
    (void)cols_back(out->ground);
    out->ok = scan(&out->keys);
    xTaskResumeAll();
}

static void input_task(void *arg)
{
    (void)arg;
    keys_pins_init();
    static const int8_t gray[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
    uint8_t ab = (uint8_t)((pin_read(PIN_ENC_A) << 1) | pin_read(PIN_ENC_B));
    int acc = 0;
    uint32_t stable = 0, last_raw = 0, t = 0;
    uint32_t held_ms[K_COUNT];
    memset(held_ms, 0, sizeof held_ms);
    TickType_t wake = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(POLL_MS));
        uint8_t now = (uint8_t)((pin_read(PIN_ENC_A) << 1) | pin_read(PIN_ENC_B));
        if (now != ab) {
            acc += gray[(ab << 2) | now];
            ab = now;
            if (acc >= PER_DETENT) {
                acc = 0;
                put(K_KNOB, KE_TURN, 1);
            } else if (acc <= -PER_DETENT) {
                acc = 0;
                put(K_KNOB, KE_TURN, -1);
            }
        }
        t += POLL_MS;
        if (t < SCAN_MS) {
            continue;
        }
        t = 0;
        uint32_t raw;
        if (!scan(&raw)) {
            raw = (stable & MATRIX_KEYS) | (raw & ~MATRIX_KEYS); /* the matrix as it was; PTT and side keys read */
        }
        if (raw == last_raw) { /* two equal readings: debounced */
            uint32_t ch = raw ^ stable;
            for (int k = 0; k < K_COUNT; k++) {
                uint32_t b = 1u << k;
                if (ch & b) {
                    if (raw & b) {
                        held_ms[k] = 0;
                        put((uint8_t)k, KE_PRESS, 0);
                    } else {
                        put((uint8_t)k, KE_RELEASE, 0);
                    }
                } else if (raw & b) {
                    if (held_ms[k] < LONG_MS) {
                        held_ms[k] += SCAN_MS;
                        if (held_ms[k] >= LONG_MS) {
                            put((uint8_t)k, KE_LONG, 0);
                        }
                    }
                }
            }
            stable = raw;
            ptt_down = (raw >> K_PTT) & 1u;
        }
        last_raw = raw;
    }
}

void keys_start(void)
{
    q = xQueueCreate(16, sizeof(key_ev_t));
    xTaskCreate(input_task, "keys", 256, NULL, PRIO_GUARD, NULL);
}
