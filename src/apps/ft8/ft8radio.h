/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The FT8 app's part of the radio task: transmitting in its slots. The radio task asks it every 10 ms. */
#ifndef FT8RADIO_H
#define FT8RADIO_H

#include <stdbool.h>
#include <stdint.h>

/* Transmit in this slot if the sequencer has a message and it is not too late; true if it did (the radio task then
 * starts its loop again). slot: UTC slot number, pos: ms into it. */
bool ft8radio_poll(int32_t slot, uint32_t pos);
/* A QSO is sending (TX on); *here: in this slot. Calibration keeps out of our slots. */
bool ft8radio_sending(int32_t slot, bool *here);

#endif
