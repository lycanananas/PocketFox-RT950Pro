/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The GUI task: screens (pictures: docs/img/screens, from sim/build.sh), driven by key events. */
#ifndef UI_H
#define UI_H

#include <stdbool.h>

void ui_start(void);
/* The screen shown and the app running (for the console and the hardware tests): "home", "rx", ...; "FT8" or "-". */
const char *ui_screen_name(void);
const char *ui_app_name(void);
const char *ui_menu_name(void); /* the settings level shown: "main", "ft8", "cw", "fm", ...; "-" off the menu */
int ui_fm_mem(int v); /* the FM screen: the memory VFO v shows (1-16), 0 in VFO mode */
void ui_fm_mem_set(int v, int m); /* VFO v tuned elsewhere (the console): memory m shown (1-16), 0 VFO mode */
const char *ui_ask_name(void); /* the app "Switch to X?" asks about, or "-" */
/* The console: open an app (app_id_t, or UI_APP_HOME) as Home + OK would, without the question: a mode app runs (the
 * old one stops), its screen opens. Done by the UI task; false if the app is not ready or the UI did not answer. */
#define UI_APP_HOME (-2)
bool ui_open_app(int id);
/* Run mode app id (src/core/apps.h) instead of the one running: the old one stops (FT8 <-> HF receiver). Only on
 * the UI task (Home's "Switch", ui_open_app). */
void ui_run_app(int id);
#endif
