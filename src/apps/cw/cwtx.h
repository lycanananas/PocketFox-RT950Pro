/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The CW app's transmitter (src/apps/cw/cwtx.c). */
#ifndef CWTX_H
#define CWTX_H
#include "radio_app.h"

#include <stdbool.h>

/* Send text on the HF receiver's frequency when it is in CW mode (the TX gate's checks: an amateur band we key),
 * at cfg.power. False: one is being sent, or the HF receiver is not running. */
bool cwtx_send(const char *text);
void cwtx_speed(int wpm, int weight); /* <= 0 keeps a value */
void cwtx_get(int *wpm, int *weight, bool *busy, const char **err);

extern const radio_client_t cwtx_client; /* the HF receiver's client: CW text, the paddle */

#endif
