/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "rfpath.h"
#include "bk4829.h"
#include "board.h"
#include "FreeRTOS.h"
#include "task.h"

#include <string.h>

#define RELAY_SETTLE_MS  10u
#define GUARD_SWITCHES   60u /* a minute: once a second on average (the maintainer, 2026-12-22; was 10) */
#define GUARD_WINDOW_MS  60000u

static path_t cur = PATH_OFF;
static uint32_t switch_times[GUARD_SWITCHES];
static uint32_t switch_count;

static const char *const names[PATH_COUNT] = {"off", "vhf", "uhf", "hf", "both", "si-am", "si-fm", "vhf-r", "uhf-r", "hf-nr", "hf-vhf", "vhf-hf"};

const char *path_name(path_t p) { return p < PATH_COUNT ? names[p] : "?"; }

bool path_parse(const char *s, path_t *out)
{
    for (int i = 0; i < PATH_COUNT; i++) {
        if (strcmp(s, names[i]) == 0) {
            *out = (path_t)i;
            return true;
        }
    }
    return false;
}

path_t path_get(void) { return cur; }
bool path_relay(void) { return pin_out_level(PIN_RELAY); }
uint32_t path_relay_switches(void) { return switch_count; }

static uint32_t now_ms(void) { return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS; }

static bool guard_allows(void)
{
    if (switch_count < GUARD_SWITCHES) {
        return true;
    }
    uint32_t oldest = switch_times[switch_count % GUARD_SWITCHES];
    return (uint32_t)(now_ms() - oldest) >= GUARD_WINDOW_MS;
}

static void guard_note(void)
{
    switch_times[switch_count % GUARD_SWITCHES] = now_ms();
    switch_count++;
}

static void selects_off(void)
{
    pin_clr(PIN_VHF_RX);
    pin_clr(PIN_UHF_RX);
    pin_clr(PIN_HF_RX);
    /* Set only by txleak.c while keyed; cleared again on every change. */
    pin_clr(PIN_VHF_TX);
    pin_clr(PIN_UHF_TX);
    pin_clr(PIN_HF_TX);
    pin_clr(PIN_PA_DRIVE);
}

path_err_t path_set(path_t p)
{
    if (p >= PATH_COUNT) {
        return PATH_EARG;
    }
    bool want_relay = (p == PATH_HF || p == PATH_VHF_R || p == PATH_UHF_R || p == PATH_HF_VHF);
    if (want_relay != path_relay() && !guard_allows()) {
        return PATH_ETOOOFTEN;
    }

    /* 1. Both chips' AF muted (the caller unmutes what it wants heard). */
    for (int n = 0; n < BK_CHIPS; n++) {
        if (bk_present(n)) {
            bk_af(n, BK_AF_MUTE);
        }
    }
    /* 2. Break: every select off. */
    selects_off();
    /* 3. Relay, then settle. */
    if (want_relay != path_relay()) {
        pin_write(PIN_RELAY, want_relay);
        guard_note();
        vTaskDelay(pdMS_TO_TICKS(RELAY_SETTLE_MS));
    }
    /* 4. Make. Si4732 input selects as stock: FM 0/0, AM/SW/SSB 1/1, back to the BK4829 1/0, off 0/0. */
    switch (p) {
    case PATH_VHF:
    case PATH_VHF_R:
        pin_write(PIN_SI_IN0, true); pin_write(PIN_SI_IN1, false);
        pin_set(PIN_VHF_RX);
        break;
    case PATH_UHF:
    case PATH_UHF_R:
        pin_write(PIN_SI_IN0, true); pin_write(PIN_SI_IN1, false);
        pin_set(PIN_UHF_RX);
        break;
    case PATH_HF:
    case PATH_HF_NR:
        pin_write(PIN_SI_IN0, true); pin_write(PIN_SI_IN1, false);
        pin_set(PIN_HF_RX);
        break;
    case PATH_BOTH:
        pin_write(PIN_SI_IN0, true); pin_write(PIN_SI_IN1, false);
        pin_set(PIN_VHF_RX);
        pin_set(PIN_UHF_RX);
        break;
    case PATH_HF_VHF:
    case PATH_VHF_HF:
        pin_write(PIN_SI_IN0, true); pin_write(PIN_SI_IN1, false);
        pin_set(PIN_VHF_RX);
        pin_set(PIN_HF_RX);
        break;
    case PATH_SI_AM:
        pin_write(PIN_SI_IN0, true); pin_write(PIN_SI_IN1, true);
        break;
    case PATH_SI_FM:
        pin_write(PIN_SI_IN0, false); pin_write(PIN_SI_IN1, false);
        break;
    case PATH_OFF:
    default:
        pin_write(PIN_SI_IN0, false); pin_write(PIN_SI_IN1, false);
        break;
    }
    cur = p;
    return PATH_OK;
}
