/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Option B (TXLEAK image only): the BK4829 keyed without the PA, as a weak reference carrier for the Si4732.
 *
 * Safety:
 *  - B0/B1/B1M: PA drive (PA5) held low, TX selects (PB1, PE7, PE14) held low, before and during every key;
 *    the PA stage (txleak_start_pa, below) is the one exception;
 *  - only with the Si4732 path selected and the relay released;
 *  - 18.068-29.7 MHz only;
 *  - key at most 2 s (the guard task unkeys on its own at TXLEAK_MAX_MS), then at least 2 s off;
 *  - stage B0: REG_30 0xC3F2 (VCO, PLL, TX DSP; PA gain enable off), REG_36 = 0;
 *    stage B1: REG_30 0xC3FA (PA gain enable on), REG_36 = 0 (PACTL off, gains 0).
 *    Higher gain stages (B2) are not in this image: they come only after B0/B1 are measured on the tinySA.
 *    stage B1M: REG_30 0xC1FE (B1 plus the mic ADC, AF DAC off as stock voice TX), for FSK by DAC1 into the mic input (dac1.h).
 *  - tone generators (REG_70) and sub-tones (REG_51) off; the mic ADC only in B1M. txleak_stop() turns DAC1 off.
 */
#ifndef TXLEAK_H
#define TXLEAK_H

#include <stdbool.h>
#include <stdint.h>

#define TXLEAK_MAX_MS   2000u
#define TXLEAK_PAUSE_MS 2000u
#define TXLEAK_F_MIN    18000000u /* the HF range we tune (RX 18-30 MHz; calibration keys anywhere in it) */
#define TXLEAK_F_MAX    30010000u
#define TXLEAK_VU_MIN   64000000u /* PA keys from here up: 2 m (chip 0, VHF path) and 70 cm (chip 1, UHF path) */
#define TXPA_LONG_MAX_MS 15000u /* PA stage: an FT8 message (12.64 s), approved 2026-12-09 */
#define TXPA_FT4_MAX_MS 7000u   /* PA stage: an FT4 message (5.04 s) and a margin (TX timeouts, 2026-12-21) */
#define TXPA_TUNE_MAX_MS 30000u /* PA stage: a steady carrier for tuning an antenna tuner, asked for 2026-12-10 */
#define TXPA_CW_MAX_MS  600000u /* the longest CW timeout the settings offer (cw_tot_ms) */ /* PA stage: one CW transmission (the user: no CW TX limits, MCU temperature watched;
                                 * this only stops a stuck key) */
#define TXPA_WSPR_MAX_MS 112000u /* PA stage: a WSPR transmission (110.6 s), approved by the maintainer 2026-12-21 */
#define TXPA_FM_MAX_MS  600000u /* PA stage: one FM voice transmission, the longest timeout the settings offer
                                 * (fm_tot_ms; 3 minutes by default), the maintainer 2026-12-21 */
#define TXPA_DRIVE_MAX  0xFAu /* PA drive (DAC2, 8 bits) ceiling: the factory HF High level (user: full power, 2026-12-10) */

typedef enum { TXLEAK_B0 = 0, TXLEAK_B1 = 1, TXLEAK_B1M = 2 } txleak_stage_t;

typedef enum {
    TXLEAK_OK = 0,
    TXLEAK_EARG,     /* chip, frequency or stage out of range */
    TXLEAK_EPATH,    /* not on the Si4732 path, or the relay is energised */
    TXLEAK_EPAUSE,   /* less than TXLEAK_PAUSE_MS since the last unkey */
    TXLEAK_ECHIP,    /* chip not present */
    TXLEAK_EKEYED,   /* already keyed */
    TXLEAK_EREFUSED, /* the interlock refused a write */
    TXLEAK_EPAPATH,  /* PA stage: not on the hf path with the relay energised, or not chip 1 */
    TXLEAK_EBAND,    /* PA stage, key over TXLEAK_MAX_MS (FT8, tuning): outside the 17/15/12/10 m amateur bands */
    TXLEAK_EDRIVE,   /* PA stage: drive above TXPA_DRIVE_MAX, or a stage other than B1 */
} txleak_err_t;

const char *txleak_strerror(txleak_err_t e);

/* Keys and returns; the caller must txleak_stop() (the guard does it at TXLEAK_MAX_MS anyway). */
txleak_err_t txleak_start(int chip, uint32_t hz, txleak_stage_t stage);
/* Stage B1 without the PA, with the caller's tone generator set (REG_71 word71, REG_70 tone70) written right after
 * the key: ftxtx_cal_start's FT8 tone as a calibration reference. */
txleak_err_t txleak_start_tone(int chip, uint32_t hz, uint16_t tone70, uint16_t word71);
void txleak_stop(void);

/* PA stage (approved 2026-12-09, QRP into 50 dB of attenuation): chip 1 on the hf path (relay energised), HF TX
 * select on, B1 key image with REG_36 = 0x57 (stock's Low), REG_37 stock's TX 0x9D1F (txleak_pa_config), the
 * caller's tone generator set (tone70/word71, 0: none), then DAC2 along a raised cosine to `drive` <= TXPA_DRIVE_MAX.
 * Unkey: DAC2 down the same ramp, 0, 100 ms, the chip out of transmit, HF TX select off. Keyed at most max_ms
 * (TXLEAK_MAX_MS .. TXPA_TUNE_MAX_MS; over TXLEAK_MAX_MS only inside the amateur bands); after any key at least
 * max(2 s, the key's length) off. */
int txleak_pa_chip(uint32_t hz); /* the chip a PA key at hz uses: 0 on 2 m (VHF), 1 on HF and 70 cm (UHF) */
txleak_err_t txleak_start_pa(uint32_t hz, uint8_t drive, uint32_t max_ms, uint16_t tone70, uint16_t word71);
/* PA stage settings: REG_37 while keyed (only bits 11:9 may differ from 0x911F: LDO 2.4/2.7 V, never bypass), the
 * raised-cosine ramp's floor and length in ms. -1 keeps a value; false (nothing changed) if one is out of range. */
bool txleak_pa_config(int ldo, int lo, int ms);
void txleak_pa_get(uint16_t *ldo, uint8_t *lo, uint8_t *ms);
bool txleak_pa_keyed(void);

/* FM voice (the FM app, 2026-12-21): the chip's own microphone input, keyed on its band's path with the PA:
 * chip 0 on the vhf path (TX select PB1), chip 1 on the uhf path (PE7) or the hf path with the relay energised
 * (PE14); the whole channel (hz +- 8 kHz wide, 6 kHz narrow) inside an amateur band we may key (bandplan_tx_ok);
 * drive 1..TXPA_DRIVE_MAX; keyed at most TXPA_FM_MAX_MS. Set-up as stock's voice
 * TX: REG_37 0x9D1F, tones and modem off, REG_43 the width, REG_7D microphone gain, REG_40 deviation 0x50A,
 * REG_50 0x3B18, REG_30 0xC1FE, REG_36 0x57, the sub-tone (reg51 with bit 15, reg07, the DCS word) written with
 * the key. txleak_stop() unkeys (REG_51 is left to the caller). */
typedef struct {
    int chip;
    uint32_t hz;
    uint8_t drive;
    uint8_t mic;    /* REG_7D bits 5:0 */
    bool narrow;
    uint16_t reg51; /* 0: no sub-tone */
    uint16_t reg07;
    uint32_t dcs;   /* 0, or the 23-bit DCS word (REG_08) */
    uint32_t max_ms; /* the TX timeout, at most TXPA_FM_MAX_MS (0: that) */
} txleak_fm_t;
txleak_err_t txleak_start_fm(const txleak_fm_t *f);
/* REG_51 for receiving with a sub-tone: DCS detection needs bit 15 (which the interlock guards: it enables the
 * sub-tone path, and keys nothing while the chip receives). Written only when not keyed and REG_30 is a receive
 * value. */
bool txleak_subtone_rx(int chip, uint16_t reg51);
/* PA stage keyed: DAC2 to `drive` (0: key up, the chip still keyed) along a raised cosine over rise_us (CW
 * elements: about 5 ms, in 250 us steps). From and to the ramp floor, as the key's own ramp. False: not keyed at
 * the PA stage, or drive above TXPA_DRIVE_MAX. */
bool txleak_pa_level(uint8_t drive, uint32_t rise_us);
bool txleak_ham_band(uint32_t hz);
bool txleak_keyed(void);
uint32_t txleak_keyed_ms(void); /* how long the current key has lasted, 0 if not keyed */

uint32_t txleak_pause_left_ms(void); /* until the next key is allowed (2 s after a calibration key, PA or not) */
/* Called by the guard task every few ms: enforces TXLEAK_MAX_MS. */
void txleak_poll(void);

#endif
