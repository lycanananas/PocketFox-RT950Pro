/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host test of src/core/apps.c (tests/run.sh). */
#include "apps.h"
#include <stdio.h>

static int fails;
#define CHECK(c)                                                                                                   \
    do {                                                                                                           \
        if (!(c)) {                                                                                                \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                    \
            fails++;                                                                                               \
        }                                                                                                          \
    } while (0)

int main(void)
{
    /* every app once on the grid */
    int seen[APP_COUNT] = {0};
    for (int i = 0; i < HOME_CELLS; i++) {
        if (home_grid[i] >= 0) {
            seen[home_grid[i]]++;
        }
    }
    for (int a = 0; a < APP_COUNT; a++) {
        CHECK(seen[a] == (a != APP_WSPR)); /* WSPR off: its place empty */
    }
    /* nothing runs: the first mode app starts */
    CHECK(apps_running() == -1);
    CHECK(apps_open(APP_FT8) == APPS_START && apps_running() == -1);
    apps_switch(APP_FT8);
    CHECK(apps_running() == APP_FT8);
    /* tools open without stopping it */
    CHECK(apps_open(APP_SETTINGS) == APPS_OPEN && apps_running() == APP_FT8);
    CHECK(apps_open(APP_ABOUT) == APPS_OPEN && apps_running() == APP_FT8);
    CHECK(apps_open(APP_LOG) == APPS_OPEN && apps_running() == APP_FT8);
    /* every cell holds an app, but WSPR's */
    for (int i = 0; i < HOME_CELLS; i++) {
        CHECK(i == 2 ? home_grid[i] == -1 : home_grid[i] >= 0 && home_grid[i] < APP_COUNT);
    }
    /* the running one: back to it */
    CHECK(apps_open(APP_FT8) == APPS_OPEN);
    /* every app is built now, but WSPR (off for now, 2026-12-22: not on Home) */
    for (int i = 0; i < APP_COUNT; i++) {
        CHECK(app_info[i].ready == (i != APP_WSPR));
    }
    CHECK(apps_open(APP_WSPR) == APPS_NOT_READY && apps_running() == APP_FT8);
    CHECK(apps_open(APP_FM) == APPS_ASK && apps_running() == APP_FT8);
    CHECK(apps_open(APP_FT4) == APPS_ASK && apps_running() == APP_FT8); /* FT4: another mode */
    CHECK(apps_open(-1) == APPS_NOT_READY && apps_open(APP_COUNT) == APPS_NOT_READY);
    /* a tool is never "running" */
    apps_set_running(APP_SETTINGS);
    CHECK(apps_running() == -1);
    apps_set_running(APP_FT8);
    CHECK(apps_running() == APP_FT8);
    /* switching to something that is not a mode app changes nothing */
    apps_switch(APP_LOG);
    CHECK(apps_running() == APP_FT8);
    /* another mode app asks; the answer switches; FT8 then asks in turn */
    CHECK(apps_open(APP_HFRX) == APPS_ASK && apps_running() == APP_FT8);
    apps_switch(APP_HFRX);
    CHECK(apps_running() == APP_HFRX && apps_open(APP_HFRX) == APPS_OPEN);
    CHECK(apps_open(APP_CW) == APPS_ASK && apps_open(APP_FT8) == APPS_ASK);
    apps_switch(APP_CW);
    CHECK(apps_running() == APP_CW);
    printf("apps: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
