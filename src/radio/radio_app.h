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
extern volatile bool ftxtx_abort; /* radio_halt(): stop the key now (read by ftxtx_run, ftxradio.c) */

void radio_set_state(radio_state_t s, const char *err); /* err NULL: keep the last error */
void radio_clear_state(radio_state_t s);                /* after a success: the last error no longer applies */
void radio_speaker(bool on);                            /* off before every key */
bool radio_rx_path(void);   /* back to the receiver's path after a key (si-am; hf when the BK4829 receives) */
path_t radio_dial_path(uint32_t dial); /* the TX (and BK4829 RX) path of a dial: hf, vhf (2 m) or uhf (70 cm) */
void radio_rx_retune(void); /* the receiver (cfg.rx) on the band; the Si4732 with its correction */
void radio_tx_begin(uint16_t hz); /* before a key: the waterfall blanked (our tone 0 at hz), the chip's AGC held */
void radio_tx_end(void);          /* after radio_rx_path and radio_rx_retune */

#endif
