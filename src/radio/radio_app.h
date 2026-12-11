/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* What the radio offers an app that transmits from the radio task (src/apps/ft8/ft8radio.c): the shared status
 * and its lock, the state, the speaker, the receive path. For apps only; the UI and the console use radio.h. */
#ifndef RADIO_APP_H
#define RADIO_APP_H

#include "radio.h"

#include "FreeRTOS.h"
#include "semphr.h"

#include <stdbool.h>

extern SemaphoreHandle_t radio_lock; /* guards radio_rs */
extern radio_status_t radio_rs;
extern volatile bool ft8tx_abort; /* radio_halt(): stop the key now (read by ft8tx_run, ft8radio.c) */

void radio_set_state(radio_state_t s, const char *err); /* err NULL: keep the last error */
void radio_clear_state(radio_state_t s);                /* after a success: the last error no longer applies */
void radio_speaker(bool on);                            /* off before every key */
bool radio_rx_path(void);                               /* back to the receiver after a key */
void radio_si_retune(void);                             /* the receiver on the band, with its correction */

#endif
