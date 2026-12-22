/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The HF receiver as an app (appops.h); the CW app (src/apps/cw/cwapp.c) tunes the same receiver in CW. */
#ifndef HFRXAPP_H
#define HFRXAPP_H
#include "appops.h"

extern const app_ops_t hfrx_ops;
/* The receiver as the app left it (cfg.hf_cw or cfg.hf_rx; first time: its default, CW on 10 m inside the band),
 * the radio in RM_HF. */
void hfrxapp_start(bool cw);
bool hfrxapp_keep(bool cw); /* the receiver's tuning into cfg.hf_cw or cfg.hf_rx */

#endif
