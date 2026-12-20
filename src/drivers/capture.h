/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Audio capture: ADC1 (PA2 = channel 2, the receive audio; PA3 = channel 3, the spare pin), triggered by TMR4
 * channel 4's compare event at any rate from about 2 kHz to 240 kHz, DMA1 channel 1 into a RAM buffer.
 * One burst at a time (blocking). TMR4 CH4's pin (PB9, Bluetooth power) stays a GPIO: the channel output never
 * reaches it. */
#ifndef CAPTURE_H
#define CAPTURE_H

#include <stdint.h>

#define CAP_MAX 512u   /* longest capture (the stream's two halves) */
#define CAP_BUF_N 512u

extern uint16_t cap_buf[CAP_BUF_N];

typedef struct {
    uint32_t n;       /* samples in cap_buf */
    uint32_t rate_hz; /* actual rate, rounded (exact: 240 MHz / divider) */
    uint32_t divider; /* TMR4 period in 240 MHz ticks */
    uint8_t channel;  /* ADC channel: 2 = PA2, 3 = PA3 */
} cap_info_t;

void capture_init(void);
/* Returns 0 on success, negative on error (-1 bad args, -2 timeout). */
int capture_run(uint32_t n, uint32_t rate_hz, uint8_t channel);
cap_info_t capture_info(void);

/* Continuous capture: DMA in a loop over 2 * half_n samples of cap_buf, at rate_hz on `channel`.
 * capture_stream_next() waits for the next full half and returns it (NULL on timeout); *lost counts halves the
 * reader was too slow for. */
int capture_stream_start(uint32_t rate_hz, uint8_t channel, uint32_t half_n);
/* The same at an exact rate TMR_HZ / divider (FT4: 22500, 10666.67 Hz); divider 0: rate_hz. */
int capture_stream_start_div(uint32_t divider, uint32_t rate_hz, uint8_t channel, uint32_t half_n);
const uint16_t *capture_stream_next(uint32_t timeout_ms, uint32_t *lost);
void capture_stream_stop(void);
/* Index of the chunk (half buffer) last returned by capture_stream_next, from 1; and the tick at which the
 * stream started (chunk n covers ticks [t0 + T(n-1), t0 + Tn), T = half_n / rate). */
uint32_t capture_stream_index(void);
uint32_t capture_stream_t0(void);

/* The MCU's own temperature sensor (ADC1 channel 16) as mV, the mean of 16 preempt conversions: they run between
 * the audio samples' ordinary ones and do not touch the capture setup. -1 before capture_init. The sensor's offset
 * varies from chip to chip (V25 1.19-1.37 V, -4.26 mV per degree C): compare with the same radio's cold reading. */
int capture_temp_mv(void);

#endif
