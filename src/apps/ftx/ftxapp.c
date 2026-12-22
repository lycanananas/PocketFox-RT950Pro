/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "ftxapp.h"
#include "app.h"
#include "radio.h"
#include "rx.h"

void ftxapp_path(int mode)
{
    band_set_mode(mode);
    rx_set_ft4(mode == BAND_FT4);
}

void ftxapp_tune(int mode)
{
    radio_set_band(cfg.mode_band[mode]);
    radio_mode(RM_FTX);
}

bool ftxapp_keep(int mode)
{
    if (radio_band_pending() || cfg.mode_band[mode] == cfg.band) {
        return false;
    }
    cfg.mode_band[mode] = cfg.band;
    return true;
}

static void ft8_app_start(void)
{
    ftxapp_path(BAND_FT8);
    ftxapp_tune(BAND_FT8);
}

static bool ft8_app_keep(void) { return ftxapp_keep(BAND_FT8); }
static void ft4_app_start(void)
{
    ftxapp_path(BAND_FT4);
    ftxapp_tune(BAND_FT4);
}

static bool ft4_app_keep(void) { return ftxapp_keep(BAND_FT4); }

const app_ops_t ft8_ops = {.start = ft8_app_start, .keep = ft8_app_keep};
const app_ops_t ft4_ops = {.start = ft4_app_start, .keep = ft4_app_keep};
