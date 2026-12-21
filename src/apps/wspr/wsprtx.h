/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* WSPR transmit plan: while the WSPR app runs with cfg.wspr_tx_pct set, each coming 2-minute period is a
 * transmission with that chance (never two periods in a row, as WSPR beacons do), "CALL LOC4 dBm" at a random audio
 * frequency 1420-1580 Hz, keyed by the radio (radio_wspr_send). Called by the UI task about every 100 ms. */
#ifndef WSPRTX_H
#define WSPRTX_H
#include <stdbool.h>
#include <stdint.h>

void wsprtx_poll(void);
/* the reported power for a power level (dBm: Low 30, Medium 33, High 37, an estimate of the radio's output) */
int wsprtx_dbm(int power);
/* the state for the screen: the next period planned to transmit (-1 none), the last one sent, why not */
typedef struct {
    int32_t next;      /* period asked for, -1 none */
    int32_t last;      /* the last period asked for */
    const char *why;   /* NULL, or why it cannot transmit (callsign, locator, clock) */
} wsprtx_stat_t;
wsprtx_stat_t wsprtx_stats(void);

#endif
