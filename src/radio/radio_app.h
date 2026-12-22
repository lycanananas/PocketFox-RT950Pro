/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* What the radio offers an app that transmits from the radio task (src/apps/ftx/ftxradio.c): the shared status
 * and its lock, the state, the speaker, the receive path. For apps only; the UI and the console use radio.h. */
#ifndef RADIO_APP_H
#define RADIO_APP_H

#include "radio.h"
#include "rfpath.h"

#include "FreeRTOS.h"
#include "semphr.h"

#include <stdbool.h>

extern SemaphoreHandle_t radio_lock; /* guards radio_rs */
extern radio_status_t radio_rs;
extern volatile bool radio_abort; /* radio_halt(): stop the key now (every mode's key loop reads it) */

void radio_set_state(radio_state_t s, const char *err); /* err NULL: keep the last error */
void radio_clear_state(radio_state_t s);                /* after a success: the last error no longer applies */
void radio_speaker(bool on);                            /* off before every key */
bool radio_rx_path(void);   /* back to the receiver's path after a key (si-am; hf when the BK4829 receives) */
path_t radio_dial_path(uint32_t dial); /* the TX (and BK4829 RX) path of a dial: hf, vhf (2 m) or uhf (70 cm) */
void radio_rx_retune(void); /* the receiver (cfg.rx) on the band; the Si4732 with its correction */
void radio_tx_begin(uint16_t hz); /* before a key: the waterfall blanked (our tone 0 at hz), the chip's AGC held */
void radio_tx_end(void);          /* after radio_rx_path and radio_rx_retune */

/* The TX gate: every transmission (tune, FT8 / FT4, CW, FM) opens and closes here, in the radio task, and keys with
 * txleak (txleak.h) in between. Open checks, in this order: the whole channel lo..hi inside an amateur band of the
 * region we key (never CB), the pause after a calibration key, a power-table value at hz. Then the speaker off, the
 * receiver held (audio_hz >= 0: the waterfall blanked at our tone, the AGC held; < 0: not, FM), the TX path and the
 * relay's 20 ms, RS_TX with `text`. Returns NULL and *drive, or why not ("<who>: ...", also the radio's last error;
 * RS_RX). */
typedef struct {
    const char *who;  /* "Tune", "TX", "CW", ...: the error's prefix */
    uint32_t lo, hi;  /* the channel, Hz */
    uint32_t hz;      /* the power table's frequency */
    path_t path;      /* the TX path */
    int32_t audio_hz; /* our tone in the receiver's audio; < 0: the receiver not held */
    const char *text; /* radio_rs.tx_text */
} radio_tx_t;
const char *radio_tx_open(const radio_tx_t *t, uint8_t *drive);
/* An app the radio task runs (radio_client_set, from main): FT8 / FT4 / WSPR on RM_FTX, the CW keyer on RM_HF, FM on
 * RM_FM. Every hook may be NULL. enter / leave: when its mode comes in / goes (leave before the radio's own idle
 * state); poll: every turn of the radio task in its mode (slot and ms into it), true when the turn was its own (it
 * transmitted); sending: whether it transmits in this slot (here: in this very slot), for the calibration's timing;
 * pending: a TX request not yet keyed; audio: whether the speaker may be on (NULL: yes). */
typedef struct {
    void (*enter)(void);
    void (*leave)(void);
    bool (*poll)(int32_t slot, uint32_t pos);
    bool (*sending)(int32_t slot, bool *here);
    bool (*pending)(void);
    bool (*audio)(void);
} radio_client_t;
void radio_client_set(radio_mode_t m, const radio_client_t *c);

hfrx_t radio_hf_now(void);   /* the HF receiver as tuned now */
void radio_hf_retune(void);  /* tune it again in full (after our TX) */
void radio_si_mute(bool mute); /* the Si4732's volume 0 (a sidetone instead) or back */
uint32_t radio_halts(void);  /* radio_halt() calls so far: a request made before a halt is not keyed */

/* After the key (txleak_stop) and the receive path back: the time keyed, the receiver released, RS_RX with err
 * (NULL: success, the last error cleared). */
void radio_tx_close(uint32_t held_ms, const char *err);

#endif
