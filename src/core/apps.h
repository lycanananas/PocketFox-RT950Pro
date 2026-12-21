/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The apps on the Home screen and which one runs. One mode app (FT8, FT4, WSPR, CW, FM, HF receiver) runs at a time; leaving it
 * for Home or Settings keeps it running; opening another one asks first, and the answer stops the old one.
 * No dependencies (tests/apps_test.c). */
#ifndef APPS_H
#define APPS_H
#include <stdbool.h>

/* The Home tiles in screen order (3 x 3: row by row; -1 cells are empty). */
/* HF receiver: the Si4732 as a plain receiver (AM / SSB, long wave to 30 MHz), no transmitting. Log: the QSO log. */
typedef enum {
    APP_FT8 = 0, APP_FT4, APP_WSPR,
    APP_CW, APP_FM, APP_HFRX,
    APP_LOG, APP_SETTINGS, APP_ABOUT,
    APP_COUNT
} app_id_t;
#define HOME_CELLS 9
extern const signed char home_grid[HOME_CELLS];

typedef struct {
    const char *label; /* "FT8": a mode app's first word shows big (4 letters at most), the rest small under it */
    bool mode;         /* a mode app: it runs, one at a time */
    bool ready;        /* built in this version (else the tile says "Coming later") */
} app_info_t;
extern const app_info_t app_info[APP_COUNT];

typedef enum {
    APPS_OPEN = 0,  /* show it (a tool, or the running app) */
    APPS_START,     /* no mode app runs: start this one (apps_switch), then show it */
    APPS_ASK,       /* another mode app runs: ask "Switch to X? Y will stop." */
    APPS_NOT_READY, /* not in this version */
} apps_result_t;

int apps_running(void);                 /* app_id_t, or -1 */
void apps_set_running(int id);          /* (tests) the app that runs; -1 none (at start nothing runs) */
apps_result_t apps_open(int id);        /* a tile was opened */
void apps_switch(int id);               /* the user said yes: the old one stops, id runs */

#endif
