/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* DAC1 (PA4) into the BK4829 microphone input through PC12, TXLEAK image only: FSK by DC-coupled FM.
 *
 * Channel 2 (PA5, the PA drive) only while txleak's PA stage is keyed (txleak_pa_keyed), at most TXPA_DRIVE_MAX;
 * otherwise PA5 is a low GPIO, and channel 2 found on unkeyed is a fault. Off = PC12 low first, then the channel
 * off; with both channels off the DAC goes back in reset. */
#ifndef DAC1_H
#define DAC1_H

#include <stdbool.h>
#include <stdint.h>

#define DAC1_MAX 4095u

void dac1_set(uint16_t code); /* on (if off) and the 12-bit code; PC12 high */
void dac1_off(void);
bool dac1_on(void);
uint16_t dac1_code(void);

void dac2_pa_set(uint8_t v); /* PA drive, 8 bits; refused (zero) unless the PA stage is keyed */
void dac2_pa_off(void);

#endif
