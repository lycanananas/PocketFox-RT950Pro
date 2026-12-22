/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The radio's GPS module (NMEA at 9600 baud on USART3): the clock and the locator from it. */
#ifndef GPS_H
#define GPS_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { GPS_OFF = 0, GPS_TIME, GPS_TIME_GRID, GPS_MODES } gps_mode_t;
extern const char *const gps_mode_names[GPS_MODES];

typedef struct {
    bool on;          /* the module is powered */
    bool heard;       /* NMEA came in the last 3 s */
    bool fix;         /* a position in the last 3 s */
    uint8_t sats;     /* satellites in use */
    char grid[7];     /* 6-character locator of the last fix, "" none */
    uint32_t sets;    /* times the clock was set from GPS */
    int32_t last_ms;  /* the last correction it made (GPS minus the clock), ms */
    uint32_t overruns; /* UART overruns since the start (a byte lost, the sentence dropped) */
} gps_status_t;

void gps_poll(void); /* often (every 100 ms or so): power by cfg.gps, the clock and the locator */
gps_status_t gps_status(void);

#endif
