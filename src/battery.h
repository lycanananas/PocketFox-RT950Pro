/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Battery voltage: PA1 through the radio's divider, read with ADC2 (ADC1 samples the audio). */
#ifndef BATTERY_H
#define BATTERY_H

#include <stdint.h>

void battery_init(void);
/* Read now (about 0.2 ms) and return the battery in mV; 0 before battery_init. Call from one task only. */
uint16_t battery_read_mv(void);
/* The last reading in mV (any task). */
uint16_t battery_mv(void);
/* 0-100 % of a 2-cell Li-ion pack, linear 6.8 V (empty) to 8.3 V (full). */
uint8_t battery_pct(uint16_t mv);

#endif
