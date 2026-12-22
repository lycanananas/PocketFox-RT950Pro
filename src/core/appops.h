/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* What a mode app does when it starts and stops, apart from its screens: the radio's mode and the app's services
 * (src/apps/NAME/NAMEapp.c). The UI task switches apps (ui_run_app) and calls these, never the app by name. */
#ifndef APPOPS_H
#define APPOPS_H
#include <stdbool.h>

typedef struct {
    void (*start)(void); /* its radio mode, frequency and services on */
    void (*stop)(void);  /* its services off (the next app sets the radio's mode) */
    bool (*keep)(void);  /* its state into the settings (cfg); true: something changed (saved a little later) */
    bool (*paddle)(void); /* true: the CW paddle has the console's pins now; NULL: never */
} app_ops_t;

const app_ops_t *app_ops(int id); /* app_id_t; NULL: a tool (Log, Settings, About) or none */

#endif
