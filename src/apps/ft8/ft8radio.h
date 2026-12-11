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
/* When the next transmission in a slot of `parity` can start, in ms from now (0: in the current slot, late if need
 * be); for the TX bar's countdown. */
uint32_t ft8radio_tx_wait_ms(int parity);
/* Decode task, after the sequencer has seen slot `decoded_slot`: if we are already sending in the next slot and
 * the sequencer now wants another message, swap the rest of it (as far as it can still be). */
void ft8radio_recheck(int32_t decoded_slot);

#endif
