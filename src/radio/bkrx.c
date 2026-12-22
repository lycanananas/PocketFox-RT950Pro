/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "bkrx.h"
#include "bk4829.h"
#include "rfpath.h"
#include "si4732.h"

#include <stddef.h>

static int active = -1; /* chip, or -1 */

static const char *const names[BKRX_PROFILES] = {"fm", "ssb", "raw", "r13", "r15", "dsb"};

const char *bkrx_prof_name(int p) { return p >= 0 && p < BKRX_PROFILES ? names[p] : "?"; }

/* SSB profile: register, mask, value (the "USB" set-up used on BK4819 radios; 3 kHz bandwidth, normal AGC,
 * RX gate and compander off). */
static const uint16_t ssb[][3] = {
    {0x3D, 0xFFFF, 0x0000}, {0x73, 0x0010, 0x0010}, {0x31, 0x0009, 0x0000}, {0x42, 0xFFFF, 0x6B5A},
    {0x2A, 0xFFFF, 0x7400}, {0x2B, 0x0700, 0x0000}, {0x2F, 0x3F00, 0x1800}, {0x54, 0xFFFF, 0x9009},
    {0x55, 0xFFFF, 0x31A9}, {0x43, 0x7E30, 0x2400}, {0x10, 0xFFFF, 0x007A}, {0x11, 0xFFFF, 0x027B},
    {0x12, 0xFFFF, 0x037B}, {0x13, 0xFFFF, 0x03BE}, {0x14, 0xFFFF, 0x0019}, {0x49, 0x3FFF, 0x2A38},
    {0x7B, 0xFFFF, 0x8420}, {0x7E, 0xF000, 0x3000}, {0x28, 0x0100, 0x0000},
};
static const uint16_t raw_extra[][3] = {{0x2B, 0x0700, 0x0700}, {0x7E, 0xF007, 0x3000}, {0x28, 0x0F00, 0x0000}};

static void modify(int n, uint8_t reg, uint16_t mask, uint16_t value)
{
    uint16_t v = bk_read(n, reg);
    bk_write(n, reg, (uint16_t)((v & ~mask) | (value & mask)));
}

const char *bkrx_start(int chip, uint32_t hz, bkrx_prof_t prof, uint16_t gain12)
{
    if (chip < 0 || chip >= BK_CHIPS || !bk_present(chip)) {
        return "no such chip";
    }
    if (prof >= BKRX_PROFILES || hz < 18000000u || hz > 580000000u) {
        return "bad argument";
    }
    path_t p = rf_chip_path(chip, hz);
    if (chip == 0 && hz < RF_VU_HZ) {
        return "chip 0 has no HF path";
    }
    if (active >= 0 && active != chip) {
        bk_off(active);
    }
    si_volume(0);
    if (path_get() != p && path_set(p) != PATH_OK) {
        si_volume(56);
        return "path (relay too often?)";
    }
    bk_rx_tune(chip, hz / 10u * 10u, BK_FM, false);
    if (prof == BKRX_SSB || prof == BKRX_RAW) {
        for (unsigned i = 0; i < sizeof ssb / sizeof ssb[0]; i++) {
            modify(chip, (uint8_t)ssb[i][0], ssb[i][1], ssb[i][2]);
        }
        if (prof == BKRX_RAW) {
            for (unsigned i = 0; i < sizeof raw_extra / sizeof raw_extra[0]; i++) {
                modify(chip, (uint8_t)raw_extra[i][0], raw_extra[i][1], raw_extra[i][2]);
            }
        }
        bk_write(chip, 0x47, 0x6540);
    } else if (prof == BKRX_DSB) {
        /* measured 2026-12-11 (agent-docs/si4732-drift-after-tx.md, variant C): 10 FT8 signals 20/20 at 0 dB */
        bk_write(chip, 0x43, 0x4008);
        modify(chip, 0x73, 0xFFFF, 0x4692);
        bk_write(chip, 0x47, 0x6540);
    } else {
        bk_af(chip, prof == BKRX_R13 ? 13u : prof == BKRX_R15 ? 15u : BK_AF_NORMAL);
    }
    modify(chip, 0x48, 0x0FFF, gain12);
    active = chip;
    return NULL;
}

bool bkrx_retune(uint32_t hz)
{
    if (active < 0 || rf_chip(hz) != active) {
        return false;
    }
    uint32_t w = hz / 10u;
    uint16_t pw = bk_read(active, 0x30);
    bk_write(active, 0x38, (uint16_t)w);
    bk_write(active, 0x39, (uint16_t)(w >> 16));
    bk_write(active, 0x30, 0); /* the synthesizer locks again on the new frequency; the profile's registers stay */
    bk_write(active, 0x30, pw);
    return true;
}

void bkrx_stop(void)
{
    if (active < 0) {
        return;
    }
    bk_off(active);
    active = -1;
    path_set(PATH_SI_AM);
}

bool bkrx_active(void) { return active >= 0; }
int bkrx_chip(void) { return active; }
