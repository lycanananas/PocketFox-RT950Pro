/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Receiver gain. cfg.agc AGC_CHIP (the default): the chip's own AGC and AVC (as before 0.9.4), held at its index
 * while we transmit. AGC_SLOT (test): the Si4732's AGC and AVC off; its volume (and, past that, its AGC index) held
 * through each slot and moved only between slots, from the last receive slot's noise and clipping at the ADC. On
 * the bench of 2026-12-11 it lost the weak stations next to strong ones (0 of 9 at -12 dB, chip's AGC 8 of 9). All calls on the radio task. */
#ifndef AGC_H
#define AGC_H

#include <stdbool.h>
#include <stdint.h>

#define AGC_IDX_MAX 36u /* AM/SSB gain index: 0 the most gain, 36 the most attenuation */

void agc_apply(void);    /* after the Si4732's power-up and every tune: the mode and index again */
void agc_poll(void);     /* the radio task's loop: a new slot's figures in, the index for the next */
void agc_tx(bool on);    /* around a key: AGC_CHIP holds the chip's index (it would hear our own PA) */
/* (test, console) idx / vol >= 0: that AGC index / RX volume, the per-slot control paused; both -1: on again */
void agc_force(int idx, int vol);
typedef struct {
    bool manual;     /* the chip's AGC overridden */
    uint8_t idx;     /* the chip's index in use */
    bool forced;     /* agc_force */
    bool avc;
    uint8_t vol;     /* RX_VOLUME */
    uint8_t noise_db, last_clip; /* the last slot it looked at */
    int8_t last_step;
} agc_info_t;
bool agc_info(agc_info_t *out); /* false: the chip did not answer */

#endif
