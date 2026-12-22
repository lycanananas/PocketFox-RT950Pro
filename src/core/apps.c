/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The apps on the Home screen (apps.h). */
#include "apps.h"

const signed char home_grid[HOME_CELLS] = {
    APP_FT8, APP_FT4, -1, /* WSPR's place, empty while it is off */
    APP_CW, APP_FM, APP_HFRX,
    APP_LOG, APP_SETTINGS, APP_ABOUT,
};

const app_info_t app_info[APP_COUNT] = {
    [APP_FT8] = {"FT8", true, true},
    [APP_FT4] = {"FT4", true, true},
    [APP_WSPR] = {"WSPR", true, false}, /* off for now (2026-12-22): not on Home, `app wspr` refused */
    [APP_CW] = {"CW", true, true},
    [APP_FM] = {"FM", true, true},
    [APP_HFRX] = {"HF receiver", true, true},
    [APP_LOG] = {"Log", false, true},
    [APP_SETTINGS] = {"Settings", false, true},
    [APP_ABOUT] = {"About", false, true},
};

static int running = -1;

int apps_running(void) { return running; }

void apps_set_running(int id) { running = id >= 0 && id < APP_COUNT && app_info[id].mode ? id : -1; }

apps_result_t apps_open(int id)
{
    if (id < 0 || id >= APP_COUNT || !app_info[id].ready) {
        return APPS_NOT_READY;
    }
    if (!app_info[id].mode || id == running) {
        return APPS_OPEN;
    }
    return running >= 0 ? APPS_ASK : APPS_START;
}

void apps_switch(int id)
{
    if (id >= 0 && id < APP_COUNT && app_info[id].mode && app_info[id].ready) {
        running = id;
    }
}
