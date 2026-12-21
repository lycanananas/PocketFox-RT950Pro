/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The QSO log service: QSOs in the MCU's internal flash (bank 2, 0x080F8000-0x080FF7FF), a ring of 64-byte records,
 * the oldest sector erased when the ring is full. Mode apps write it (qlog_add: FT8 and FT4 today), the Log app and
 * the console read and delete ("log", "log adif"; tools/getlog.py). It knows no mode's rules, only the record. */
#ifndef QLOG_H
#define QLOG_H
#include <stdbool.h>
#include <stdint.h>

#define QLOG_F_TIME  0x01u /* t_on / t_off are real UTC (the date was set) */
#define QLOG_F_RCVD  0x02u /* the received report is there */
#define QLOG_F_NOSENT 0x04u /* no sent report (a QSO entered by hand without one) */
#define QLOG_F_HAND  0x08u /* entered by hand (Log app or console), not by a mode app */

typedef struct {
    uint32_t seq;      /* running QSO number, from 1; 0xFFFFFFFF in an empty record */
    uint32_t t_on;     /* UTC seconds since 1970 at the first message; 0 unknown */
    uint32_t t_off;    /* UTC seconds at the end */
    uint32_t dial;     /* Hz */
    uint16_t tx_hz;    /* our audio frequency (FT8 / FT4); 0 for the other modes */
    /* Reports (qlog_report): FT8 / FT4 the SNR in dB; the other modes RS (11-59) here and the T digit of RST in rsv
     * (low nibble sent, high nibble received; 0: RS only) */
    int8_t rst_sent, rst_rcvd;
    uint8_t flags;
    uint8_t band;
    uint8_t mode;      /* qlog_mode_t; records before 0.9.6 hold 0: FT8 */
    uint8_t rsv;       /* the T digits of RST (see above) */
    char call[12];
    char grid[8];
    char my_call[12];
    char my_grid[4];   /* not terminated */
    uint32_t crc;      /* CRC-32 of the bytes before it */
} qlog_rec_t;

/* The mode of a QSO (ADIF MODE / SUBMODE: qlog_adif_mode). New ones go at the end: the number is stored. */
typedef enum {
    QLOG_FT8 = 0, QLOG_FT4, QLOG_CW, QLOG_SSB, QLOG_FM, QLOG_AM, QLOG_RTTY, QLOG_PSK31, QLOG_JT65, QLOG_SSTV,
    QLOG_MODES
} qlog_mode_t;

/* qlogfmt.c: what a record means, no flash */
/* ADIF MODE and SUBMODE (NULL: none) of a record's mode; FT8 for an unknown one */
const char *qlog_adif_mode(uint8_t mode, const char **submode);
const char *qlog_mode_name(uint8_t mode); /* "FT8", "FT4", "CW", "SSB", "FM", "AM", "RTTY", "PSK31", ... */
bool qlog_digital(uint8_t mode);          /* reports in dB (FT8, FT4, JT65), not RST */
/* A report as text: "-12" / "+05" (dB) or "599" / "59" (RST); "" when there is none. */
void qlog_report(const qlog_rec_t *r, bool rcvd, char out[8]);
/* Store a report typed as text in r (its mode set first): "" none; dB -50..+49 for FT8 / FT4, RST or RS otherwise
 * (R 1-5, S 1-9, T 1-9). False if the text is not one. */
bool qlog_set_report(qlog_rec_t *r, bool rcvd, const char *s);
/* A mode by name ("cw", "FT8"... any case); -1 none */
int qlog_mode_parse(const char *name);
/* Start a QSO entered by hand: cleared, the mode, dial, time (UTC seconds, 0 unknown), my call and locator, the
 * usual reports for the mode; call, locator and reports are filled in afterwards. */
void qlog_hand(qlog_rec_t *r, uint8_t mode, uint32_t dial_hz, uint32_t utc_s, const char *my_call,
               const char *my_grid);
#define QLOG_KHZ_MIN 100u     /* a QSO entered by hand: its frequency, kHz (the Log form and the console alike) */
#define QLOG_KHZ_MAX 3000000u
/* The usual report a mode starts with, typed by hand: "599" CW / RTTY / PSK31, "59" phone / SSTV, "" dB modes */
const char *qlog_default_report(uint8_t mode);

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
