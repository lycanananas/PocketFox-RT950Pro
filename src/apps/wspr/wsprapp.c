/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "wsprapp.h"
#include "app.h"
#include "ftxapp.h"
#include "wsprrx.h"

static void wspr_app_start(void)
{
    ftxapp_path(BAND_WSPR);
    wspr_rx_start(); /* takes the receiver's audio */
    ftxapp_tune(BAND_WSPR);
}

static bool wspr_app_keep(void) { return ftxapp_keep(BAND_WSPR); }

const app_ops_t wspr_ops = {.start = wspr_app_start, .stop = wspr_rx_stop, .keep = wspr_app_keep};
