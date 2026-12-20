/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* QSO log in the MCU's internal flash (bank 2, 0x080F8000-0x080FF7FF): a ring of 64-byte records, the oldest
 * sector erased when the ring is full. Read back over the console ("log", "log adif"; tools/getlog.py). */
#ifndef QLOG_H
#define QLOG_H
#include <stdbool.h>
#include <stdint.h>

#define QLOG_F_TIME  0x01u /* t_on / t_off are real UTC (the date was set) */
#define QLOG_F_RCVD  0x02u /* rst_rcvd is valid */
#define QLOG_F_FT4   0x04u /* an FT4 QSO (else FT8) */

typedef struct {
    uint32_t seq;      /* running QSO number, from 1; 0xFFFFFFFF in an empty record */
    uint32_t t_on;     /* UTC seconds since 1970 at the first message; 0 unknown */
    uint32_t t_off;    /* UTC seconds at the end */
    uint32_t dial;     /* Hz */
    uint16_t tx_hz;    /* our audio frequency */
    int8_t rst_sent, rst_rcvd;
    uint8_t flags;
    uint8_t band;
    uint8_t rsv[2];
    char call[12];
    char grid[8];
    char my_call[12];
    char my_grid[4];   /* not terminated */
    uint32_t crc;      /* CRC-32 of the bytes before it */
} qlog_rec_t;

void qlog_init(void);
bool qlog_add(qlog_rec_t *r);                /* sets seq and crc; false on a flash error */
uint32_t qlog_count(void);                   /* records held */
bool qlog_get(uint32_t i, qlog_rec_t *r);    /* i = 0 the oldest */
uint32_t qlog_last_seq(void);
bool qlog_clear(void);                       /* erases the whole log */
bool qlog_delete(uint32_t seq);              /* deletes the QSO with this number; false if none or a flash error */
/* One lock for every flash write (log and settings, both in bank 2): a task that unlocks the flash controller
 * must not be preempted by another one doing the same. No-ops before qlog_init(). */
void flash_write_begin(void);
void flash_write_end(void);

#endif
