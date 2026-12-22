/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* FT8 and FT4 as apps (appops.h); WSPR (src/apps/wspr/wsprapp.c) starts the same way. */
#ifndef FTXAPP_H
#define FTXAPP_H
#include "appops.h"

extern const app_ops_t ft8_ops, ft4_ops;
/* The digital modes share the receive path: its mode (BAND_FT8 / FT4 / WSPR) and the presets' frequencies (path),
 * then the band that mode used last and the radio in RM_FTX (tune). */
void ftxapp_path(int mode);
void ftxapp_tune(int mode);
bool ftxapp_keep(int mode); /* the band into cfg.mode_band[mode] */

#endif
