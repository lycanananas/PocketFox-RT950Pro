/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "hfrxapp.h"
#include "app.h"
#include "bandplan.h"
#include "hfrx.h"
#include "radio.h"

#include <string.h>

void hfrxapp_start(bool cw)
{
    hfrx_t h = cw ? cfg.hf_cw : cfg.hf_rx;
    if (!h.hz) {
        h = hfrx_default();
        if (cw) {
            hfrx_set_mode(&h, HFRX_CW);
            h.hz = 28050000u; /* 10 m: where we may transmit */
        }
    }
    if (cw && bandplan_hf_find(h.hz, (region_t)settings_region()) < 0) {
        h.hz = bandplan_cw_start(HB_10M, (region_t)settings_region()); /* CW: amateur bands only */
    }
    radio_hfrx_set(&h);
    radio_mode(RM_HF);
}

bool hfrxapp_keep(bool cw)
{
    hfrx_t h = radio_hfrx_get(), *c = cw ? &cfg.hf_cw : &cfg.hf_rx;
    if ((h.mode == HFRX_CW) != cw || !memcmp(&h, c, sizeof h)) {
        return false;
    }
    *c = h;
    return true;
}

static void hfrx_app_start(void) { hfrxapp_start(false); }
static bool hfrx_app_keep(void) { return hfrxapp_keep(false); }

const app_ops_t hfrx_ops = {.start = hfrx_app_start, .keep = hfrx_app_keep};
