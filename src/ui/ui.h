/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The GUI task: screens (pictures: docs/img/screens, from sim/build.sh), driven by key events. */
#ifndef UI_H
#define UI_H
void ui_start(void);
/* The screen shown and the app running (for the console and the hardware tests): "home", "rx", ...; "ft8" or "-". */
const char *ui_screen_name(void);
const char *ui_app_name(void);
const char *ui_ask_name(void); /* the app "Switch to X?" asks about, or "-" */
/* Run mode app id (src/core/apps.h) instead of the one running: the old one stops (FT8 <-> HF receiver). From the
 * Home screen's "Switch" and the console. */
void ui_run_app(int id);
#endif
