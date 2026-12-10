/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Measurements on captured audio (12-bit ADC samples in cap_buf).
 *
 * Results are integers in fixed units so the console can print them without float printf.
 */
#ifndef DSP_H
#define DSP_H

#include <stdint.h>

typedef struct {
    int32_t mean_mlsb;  /* mean, milli-LSB */
    int32_t rms_mlsb;   /* RMS of (x - mean), milli-LSB */
    uint16_t min, max;
    uint32_t clipped;   /* samples at <= 8 or >= 4087 */
} dsp_stats_t;

dsp_stats_t dsp_stats(const uint16_t *x, uint32_t n);

/* Amplitude (peak, milli-LSB) of the component at f_mhz (milli-Hz), Hann window, mean removed. */
int32_t dsp_tone_amp(const uint16_t *x, uint32_t n, uint32_t rate_num, uint32_t rate_den, uint32_t f_mhz);

typedef struct {
    int32_t f_mhz;      /* estimated frequency, milli-Hz; 0 if none found */
    int32_t amp_mlsb;   /* tone peak amplitude, milli-LSB */
    int32_t snr_cb;     /* tone power over the rest of the AC power, centi-dB */
    int32_t spread_mhz; /* RMS residual of the phase fit, as a frequency, milli-Hz (quality) */
} dsp_tone_t;

/* Finds the strongest tone between fmin_hz and fmax_hz and measures its frequency.
 * Sample rate = rate_num / rate_den Hz (pass TMR_HZ and the capture divider for the exact rate).
 * Method: coarse DFT grid on a decimated prefix, fine Goertzel search on the whole buffer, then the phase slope
 * across segments (linear fit of unwrapped phase against time). */
dsp_tone_t dsp_tone(const uint16_t *x, uint32_t n, uint32_t rate_num, uint32_t rate_den, uint32_t fmin_hz,
                    uint32_t fmax_hz);

uint32_t dsp_crc32(uint32_t crc, const void *buf, uint32_t len); /* IEEE 802.3, start with 0 */

#endif
