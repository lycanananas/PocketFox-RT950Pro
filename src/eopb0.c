/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "eopb0.h"
#include "radio.h"
#include "at32f403a_407.h"

#include <stddef.h>
#include <stdint.h>

#define USD_HW    ((const volatile uint16_t *)0x1FFFF800u)
#define EOPB0_ADR 0x1FFFF810u /* the only address this file programs */
#define KEY1      0x45670123u
#define KEY2      0xCDEF89ABu
#define EOPB0_224 0x01FEu /* EOPB0 0xFE (bit 0 = 0) with its inverse 0x01 */

_Static_assert(EOPB0_ADR == 0x1FFFF800u + 0x10u, "EOPB0 is the 9th half-word of the user system data");

static bool loaded_big;
static bool loaded;

bool eopb0_big(void)
{
    if (!loaded) {
        /* as loaded at reset: the stored pair, if consistent and without a load error */
        uint16_t v = USD_HW[8];
        loaded_big = (FLASH->usd & 1u) == 0 && (uint8_t)(v >> 8) == (uint8_t)~v && (v & 1u) == 0;
        loaded = true;
    }
    return loaded_big;
}

static bool wait_idle(void)
{
    for (uint32_t n = 0; n < 100000000u; n++) {
        if (!FLASH->sts_bit.obf) {
            return true;
        }
    }
    return false;
}

static void usd_lock(void)
{
    FLASH->ctrl_bit.usdprgm = FALSE;
    FLASH->ctrl_bit.usders = FALSE;
    FLASH->ctrl_bit.usdulks = FALSE;
    FLASH->ctrl_bit.oplk = TRUE;
}

const char *eopb0_set(bool big, bool dry)
{
    /* preconditions: FAP stays exactly as it is (stored FF/FF: protection on, the erased state), nothing else that
     * changes besides EOPB0. A load error (USDERR) is allowed: it is what a write cut short by a power loss leaves
     * (pairs half erased), and erasing and programming again repairs it. */
    bool usderr = (FLASH->usd & 1u) != 0;
    if (USD_HW[0] != 0xFFFFu || (!usderr && ((FLASH->usd >> 1) & 1u) != 1u)) {
        return "FAP is not the factory FF/FF: refusing";
    }
    if (FLASH->slib_sts0 != 0) {
        return "security library on";
    }
    for (int i = 1; i < 24 && !usderr; i++) {
        uint16_t v = USD_HW[i];
        if (v != 0x00FFu && v != 0xFFFFu && !(i == 8 && v == EOPB0_224)) {
            return "a user system data byte is not default";
        }
    }
    if (radio_busy()) {
        return "radio transmitting";
    }

    const char *err = NULL;
    __disable_irq();
    if (!wait_idle()) {
        __enable_irq();
        return "flash busy";
    }
    FLASH->sts = (1u << 2) | (1u << 4) | (1u << 5); /* clear PRGMERR, EPPERR, ODF */
    if (FLASH->ctrl_bit.oplk) {
        FLASH->unlock = KEY1;
        FLASH->unlock = KEY2;
    }
    FLASH->usd_unlock = KEY1;
    FLASH->usd_unlock = KEY2;
    for (uint32_t n = 0; n < 100000u && !FLASH->ctrl_bit.usdulks; n++) {
    }
    if (!FLASH->ctrl_bit.usdulks) {
        err = "usd did not unlock";
    } else if (!dry) {
        /* erase: every byte FF/FF (FAP FF/FF = enabled, as now) */
        FLASH->ctrl_bit.usders = TRUE;
        FLASH->ctrl_bit.erstr = TRUE;
        if (!wait_idle()) {
            err = "erase timeout";
        }
        FLASH->ctrl_bit.usders = FALSE;
        if (!err && big) {
            FLASH->ctrl_bit.usdprgm = TRUE;
            *(volatile uint16_t *)EOPB0_ADR = EOPB0_224;
            if (!wait_idle()) {
                err = "program timeout";
            } else if (FLASH->sts_bit.prgmerr) {
                err = "program error";
            }
            FLASH->ctrl_bit.usdprgm = FALSE;
        }
    }
    usd_lock();
    __enable_irq();
    if (!err && !dry) {
        if (USD_HW[0] != 0xFFFFu) {
            err = "FAP readback changed (should be impossible)";
        } else if (USD_HW[8] != (big ? EOPB0_224 : 0xFFFFu)) {
            err = "EOPB0 readback wrong";
        }
    }
    return err;
}
