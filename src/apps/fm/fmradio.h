/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The FM app in the radio task (radio mode RM_FM): two VFOs on the two BK4829s, A = chip 0 (2 m), B = chip 1
 * (70 cm, or 10 m with the relay). Both receive at once when B is on 70 cm (vhf and uhf selects together); with B
 * on 10 m only the selected VFO has an antenna. The squelch (each VFO's, cfg.fm.vfo[].squelch: 0 open, 1-9 the chip's RSSI and
 * noise thresholds, stock's default table) and the sub-tone decide what is heard: the selected VFO first, the
 * other while the selected is quiet (dual watch); a muted VFO is received and shown but not heard. PTT keys the
 * selected VFO on RX + shift with its sub-tone, the radio's microphone (txleak_start_fm). */
#ifndef FMRADIO_H
#define FMRADIO_H
#include "radio_app.h"

#include <stdbool.h>
#include <stdint.h>

/* radio task */
void fm_enter(void);
void fm_leave(void);
void fm_poll(void);
bool fm_audio(void); /* something is heard: the speaker on */

extern const radio_client_t fm_client; /* RM_FM, run by the radio task */

/* any task */
void fm_changed(void);     /* cfg.fm changed: tuned again at the next pass */
void fm_ptt(bool down);     /* PTT pressed / released by the console (`fm ptt`) */
void fm_ptt_key(bool down); /* the PTT key pressed / released (the FM app's screen); fm_poll also reads the key */
void fm_monitor(bool on);  /* the selected VFO's squelch open while on */
void fm_vfo_default(int v); /* cfg.fm.vfo[v] to its first frequency (hz 0 or out of its range) */

typedef struct {
    int16_t dbm[2];     /* RSSI, dBm (-200 not received) */
    uint8_t noise[2];
    bool open[2];       /* squelch open (and the sub-tone heard) */
    bool ant[2];        /* has an antenna path now */
    bool weak[2];       /* 2 m + 10 m: the VFO not selected hears through the relay's leak, ~29 dB down */
    int8_t heard;       /* VFO heard, -1 none */
    bool tx;            /* keyed */
    uint32_t tx_ms;
    uint32_t tx_hz;
    const char *err;    /* the last refusal or error, NULL none */
} fm_stat_t;
fm_stat_t fm_stat(void);

#endif
