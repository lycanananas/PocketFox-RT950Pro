/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host test harness (tests/host/rtos.c): the ADC stream from a buffer, and a wait until it is used up. */
#ifndef HOST_RTOS_H
#define HOST_RTOS_H
#include <stdint.h>
/* The samples (12-bit, as the ADC gives them) capture_stream_next hands out, one half buffer at a time. */
void host_stream_set(const uint16_t *s, uint32_t n);
/* Returns once all of it was taken and every task waits for work. */
void host_stream_wait(void);
#endif
