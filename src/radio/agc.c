/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "agc.h"
#include "app.h"
#include "console.h"
#include "rx.h"
#include "si4732.h"

/* Noise at the ADC (20th percentile of the slot's 40 ms chunks, dB over 1 LSB rms): between these. 32-37 dB is
 * 40-70 LSB rms: about 26 dB of headroom to a full-scale sine (63 dB) for strong stations, and still far above
 * the ADC's own noise. The chip's AGC and AVC kept it near 46 dB (rms ~210) and pulled the gain down on every strong
 * signal and on our own PA. Without AVC the chip's audio is loud (measured: rms ~950, clipping, on its own noise),
 * so the level is set with RX_VOLUME (about 1 dB a step); the AGC index (RF attenuation) only when the volume is
 * at its least and the ADC still clips. */
#define NOISE_LO_DB 32u
#define NOISE_HI_DB 37u
#define CLIP_MAX    20u /* samples at the rails in a slot: more and the gain drops 3 steps */
#define VOL_MIN     8u
#define VOL_MAX     63u
#define VOL_START   34u
#define VOL_CHIP    56u /* with the chip's AGC (as before) */

static uint8_t idx, vol = VOL_START;
static int forced = -1, forced_vol = -1;
static uint8_t mode_set = 0xFFu; /* cfg.agc last applied */
static int32_t seen_slot = INT32_MIN;
static uint8_t last_noise, last_clip;
static int8_t last_step;
static bool tx_held;

void agc_apply(void)
{
    mode_set = cfg.agc;
    if (cfg.agc == AGC_CHIP) {
        si_avc(true);
        si_agc_set(false, 0);
        si_volume(VOL_CHIP);
    } else {
        si_avc(false);
        si_agc_set(true, forced >= 0 ? (uint8_t)forced : idx);
        si_volume(forced_vol >= 0 ? (uint8_t)forced_vol : vol);
    }
}

void agc_force(int i, int v)
{
    forced = i > (int)AGC_IDX_MAX ? (int)AGC_IDX_MAX : i;
    forced_vol = v > (int)VOL_MAX ? (int)VOL_MAX : v;
    agc_apply();
}

void agc_tx(bool on)
{
    if (cfg.agc != AGC_CHIP) {
        return; /* the gain is ours: nothing moves it */
    }
    if (on) {
        bool m;
        uint8_t i;
        tx_held = si_agc_get(&m, &i) == SI_OK && si_agc_set(true, i) == SI_OK;
    } else if (tx_held) {
        tx_held = false;
        si_agc_set(false, 0);
    }
}

void agc_poll(void)
{
    if (mode_set != cfg.agc) {
        agc_apply();
    }
    rx_stat_t s = rx_stats();
    if (s.adc_slot == seen_slot) {
        return;
    }
    seen_slot = s.adc_slot;
    last_noise = s.noise_db;
    last_clip = s.adc_clip > 255u ? 255u : (uint8_t)s.adc_clip;
    last_step = 0;
    /* only whole receive slots: not one with a key in it (TX, tuning) */
    if (cfg.agc == AGC_CHIP || forced >= 0 || forced_vol >= 0 || s.adc_blank) {
        return;
    }
    int step = 0; /* + less gain */
    if (s.adc_clip > CLIP_MAX) {
        step = 3;
    } else if (s.noise_db > NOISE_HI_DB) {
        step = s.noise_db > NOISE_HI_DB + 6u ? 3 : 1;
    } else if (s.noise_db < NOISE_LO_DB) {
        step = s.noise_db + 6u < NOISE_LO_DB ? -3 : -1;
    }
    int v = (int)vol - step, i = (int)idx;
    if (v < (int)VOL_MIN) {
        i += (int)VOL_MIN - v; /* the rest as RF attenuation */
        v = (int)VOL_MIN;
    } else if (v > (int)VOL_MAX) {
        v = (int)VOL_MAX;
    } else if (step < 0 && i > 0) {
        i += step; /* less attenuation first */
        v = (int)vol;
        if (i < 0) {
            v -= i;
            i = 0;
        }
    }
    i = i < 0 ? 0 : i > (int)AGC_IDX_MAX ? (int)AGC_IDX_MAX : i;
    if (v != (int)vol || i != (int)idx) {
        last_step = (int8_t)step;
        if (i != (int)idx) {
            idx = (uint8_t)i;
            si_agc_set(true, idx);
        }
        if (v != (int)vol) {
            vol = (uint8_t)v;
            si_volume(vol);
        }
    }
    if (cfg.uart_log) {
        console_printf("A noise %u dB clip %u volume %u index %u\r\n", s.noise_db, s.adc_clip, vol, idx);
    }
}

bool agc_info(agc_info_t *o)
{
    o->forced = forced >= 0 || forced_vol >= 0;
    o->avc = si_avc_on();
    o->noise_db = last_noise;
    o->last_clip = last_clip;
    o->last_step = last_step;
    o->vol = cfg.agc == AGC_CHIP ? VOL_CHIP : forced_vol >= 0 ? (uint8_t)forced_vol : vol;
    return si_agc_get(&o->manual, &o->idx) == SI_OK;
}
