/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "cwapp.h"
#include "cwrx.h"
#include "hfrxapp.h"

static void cw_app_start(void)
{
    hfrxapp_start(true);
    cwrx_start();
}

static bool cw_app_keep(void) { return hfrxapp_keep(true); }

const app_ops_t cw_ops = {.start = cw_app_start, .stop = cwrx_stop, .keep = cw_app_keep};
