/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Si4732 broadcast receiver: bit-banged I2C on PB6/PB7, reset PA6, analog audio out (reaches PA2).
 * Commands and properties: Silicon Labs AN332.
 *
 * SSB needs the patch (PU2CLR / V. Afonkin's public "patch_init"), which the installer adds after the program
 * (ssbpatch.h); without it the receiver cannot start in SSB.
 */
#ifndef SI4732_H
#define SI4732_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { SI_OFF = 0, SI_FM, SI_AM, SI_SSB } si_mode_t;

/* Errors: 0 = OK. */
typedef enum {
    SI_OK = 0,
    SI_ENACK,     /* no acknowledge on the bus */
    SI_ETIMEOUT,  /* CTS or STC never came */
    SI_ECHIP,     /* the chip reported ERR */
    SI_ENOPATCH,  /* SSB asked for, no patch after the program */
    SI_ESTATE,    /* wrong mode for the command */
    SI_ERANGE,
} si_err_t;

const char *si_strerror(si_err_t e);

void si_bus_init(void);
void si_set_half_us(uint32_t us);

si_err_t si_power_up(si_mode_t mode);
void si_power_down(void);
si_mode_t si_mode(void);
bool si_have_patch(void);

si_err_t si_get_rev(uint8_t rev[9]); /* status, PN, FW maj/min, patch id hi/lo, component maj/min, chip rev */
si_err_t si_set_prop(uint16_t prop, uint16_t value);
si_err_t si_volume(uint8_t v); /* 0-63 */

/* FM: hz in 10 kHz steps. AM: hz in 1 kHz steps. SSB: the zero-beat (dial) frequency in Hz, split into a kHz tune
 * and the BFO; the correction (ppb, see si_set_corr_ppb) is applied. */
si_err_t si_tune(uint32_t hz);
uint32_t si_tuned_hz(void);
si_err_t si_ssb_sideband(bool usb);
si_err_t si_bfo(int16_t hz); /* raw SSB_BFO property */
/* SSB: the chip's kHz and BFO as given, no correction (the radio's smooth tuning, sivfo.h). full: the kHz changed,
 * a tune (a short audio break); else only the BFO (no break). The BFO trim is added as for si_tune. */
si_err_t si_ssb_set(int32_t khz, int32_t bfo, bool full);
/* A trim added to every SSB tune's BFO, applied now without a tune (BFO only). +1 Hz moves the audio up 1 Hz. */
si_err_t si_bfo_trim(int16_t hz);
int16_t si_bfo_trim_get(void);

/* Correction for the Si4732's own frequency error, parts per billion (its synthesiser runs fast by this much).
 * Applied by every SSB tune: dial_cmd = dial * (1 - corr). */
void si_set_corr_ppb(int32_t ppb);
int32_t si_corr_ppb(void);
/* The correction that picks the kHz of an SSB tune (the BFO takes the rest of si_set_corr_ppb). The chip's error
 * changes by up to about 140 Hz from one kHz to the next, so a calibration must not move the tune to another kHz:
 * set this once, to a fixed value. */
void si_set_khz_ppb(int32_t ppb);

typedef struct {
    uint8_t rssi; /* dBuV */
    uint8_t snr;  /* dB */
    bool valid;
} si_rsq_t;
si_err_t si_rsq(si_rsq_t *out);

/* AGC (AM and SSB): manual holds the gain at index idx (0 the most gain, higher more attenuation); not manual: the
 * chip's own AGC. si_agc_get reads the mode and the index in use. */
si_err_t si_agc_get(bool *manual, uint8_t *idx);
si_err_t si_agc_set(bool manual, uint8_t idx);
/* SSB AVC (the chip's automatic audio level, SSB_MODE bit 12): on by default; kept over a power-up. */
si_err_t si_avc(bool on);
bool si_avc_on(void);
/* SSB audio filter (SSB_MODE AUDIOBW), kept over a power-up. Measured on this radio with a swept carrier (2026-12-21,
 * agent-docs/si4732-ssb-filters.md): 3.0 / 2.2 / 1.2 kHz pass 300 Hz up to that; 1 kHz passes 500-1500 Hz, 0.5 kHz
 * 300-850 Hz. */
enum { SI_BW_1200 = 0, SI_BW_2200 = 1, SI_BW_3000 = 2, SI_BW_4000 = 3, SI_BW_500 = 4, SI_BW_1000 = 5 };
si_err_t si_ssb_bw(uint8_t bw);

/* Raw command: cmd bytes out, then wait for CTS and read `rn` reply bytes (reply[0] = status). */
si_err_t si_command(const uint8_t *cmd, int n, uint8_t *reply, int rn, uint32_t timeout_ms);

#endif
