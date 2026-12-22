/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "fmapp.h"
#include "app.h"
#include "fmradio.h"
#include "fmtone.h"
#include "radio.h"

static void fm_app_start(void)
{
    for (int v = 0; v < 2; v++) {
        int b = fm_band_of(cfg.fm.vfo[v].hz);
        if (v == 0 ? b != FMB_2M : b != FMB_70CM && b != FMB_10M) {
            fm_vfo_default(v); /* never used: its first frequency */
        }
    }
    fm_changed();
    radio_mode(RM_FM);
}

const app_ops_t fm_ops = {.start = fm_app_start};
