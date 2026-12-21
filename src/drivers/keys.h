/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Keys: the 4x4 matrix plus its ground row (PC0-PC3 driven open-drain low one at a time, PD7-PD4 sensed with
 * pull-ups; after each row the scan waits for the columns to come back up), the side keys, the PTTs and the knob
 * (PB4/PB5). An input task polls them and queues events; the console can inject events too. Pin facts from public
 * RT-950 documentation. */
#ifndef KEYS_H
#define KEYS_H
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    K_0 = 0, K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8, K_9,
    K_STAR, K_HASH,
    K_MENU, /* MENU/OK */
    K_BACK,
    K_UP, K_DOWN, K_LEFT, K_RIGHT,
    K_ABC,  /* A/B/C */
    K_VM,   /* V/M */
    K_PTT,  /* any PTT */
    K_SIDE1, K_SIDE2,
    K_KNOB, /* value: +1 / -1 per detent */
    K_COUNT
} key_id_t;

typedef enum { KE_PRESS = 0, KE_LONG, KE_RELEASE, KE_TURN } key_kind_t;

typedef struct {
    uint8_t key;  /* key_id_t */
    uint8_t kind; /* key_kind_t */
    int8_t value; /* knob steps */
} key_ev_t;

void keys_start(void);
bool keys_get(key_ev_t *e, uint32_t timeout_ms);
void keys_inject(key_ev_t e);
const char *key_name(key_id_t k);
bool key_parse(const char *s, key_id_t *out);
bool keys_ptt_down(void);
/* Without the input task (before the scheduler, src/platform/memsetup.c): set up the pins, then read the keys held now as a
 * bit mask (1 << key_id_t), not debounced. */
void keys_pins_init(void);
uint32_t keys_raw(void);

/* Test: the matrix read raw, one bit per column low (bit 0 = PD7 .. bit 3 = PD4): with no row driven, with each
 * row driven low in turn, and with all four low; how long the columns took to return to the no-row reading after
 * each row was released (us, 255 = still not); then what the key scan makes of it (keys, ok false: rejected). */
typedef struct {
    uint8_t ground, row[4], all, recover_us[4];
    bool ok;
    uint32_t keys;
} keys_matrix_t;
void keys_matrix(keys_matrix_t *out, uint32_t settle_us);

#endif
