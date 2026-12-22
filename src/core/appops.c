/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "appops.h"
#include "apps.h"
#include "cwapp.h"
#include "fmapp.h"
#include "ftxapp.h"
#include "hfrxapp.h"
#include "wsprapp.h"

#include <stddef.h>

const app_ops_t *app_ops(int id)
{
    switch (id) {
    case APP_FT8: return &ft8_ops;
    case APP_FT4: return &ft4_ops;
    case APP_WSPR: return &wspr_ops;
    case APP_CW: return &cw_ops;
    case APP_FM: return &fm_ops;
    case APP_HFRX: return &hfrx_ops;
    default: return NULL;
    }
}
