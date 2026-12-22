/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* WSPR receive: the receiver's audio (12000 S/s, through rx_set_sink) mixed down from 1500 Hz and decimated to
 * 375 S/s, a spectrogram of +-110 Hz (0.73 Hz bins, rows half a symbol apart) of each even UTC minute's 2-minute
 * period kept in the waterfall ring's bytes, decoded in the decoder task once the period's 114 s are in. */
#ifndef WSPRRX_H
#define WSPRRX_H

#include <stdbool.h>
#include <stdint.h>

#define WSPR_PERIOD_MS 120000u
#define WSPR_MSGS      24u

typedef struct {
    int32_t period; /* UTC / 2 min */
    int8_t snr;     /* dB in 2500 Hz */
    int8_t dt10;    /* 0.1 s */
    int8_t drift;   /* Hz over the transmission */
    uint16_t hz;    /* audio frequency of the signal's centre (1400-1600) */
    char text[24];
} wspr_msg_t;

void wspr_rx_start(void); /* takes the receiver's audio */
void wspr_rx_stop(void);  /* gives it back to FT8 / FT4 */
bool wspr_rx_on(void);

uint32_t wspr_msg_count(void); /* messages ever decoded */
bool wspr_msg_get(uint32_t seq, wspr_msg_t *out);

typedef struct {
    int32_t period;     /* being received; INT32_MIN before the first */
    uint16_t rows;      /* of it so far */
    bool decoding;
    int32_t last_period;
    uint16_t last_dec, last_cands, last_ms;
} wspr_stat_t;
wspr_stat_t wspr_stats(void);

/* The waterfall (GUI): the rows of the period being received so far (0 when none; a row is half a symbol, 0.34 s),
 * and row r squeezed into n columns over 1390-1610 Hz: the strongest bin of each, 0.5 dB over the row's median
 * (0 at or under it, 255 at most). */
#define WSPR_WF_LO_HZ 1390u
#define WSPR_WF_HI_HZ 1610u
#define WSPR_ROW_MS   341u
uint16_t wspr_wf_rows(void);
bool wspr_wf_row(uint32_t r, uint8_t *out, int n);

/* (test) the decoder on the spectrogram in the pool */
void wspr_decode_now(void);

#endif
