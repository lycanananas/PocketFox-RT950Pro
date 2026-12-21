<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Si4732 frequency calibration: kHz steps and the BFO

PocketFox corrects the Si4732's frequency error by sending a short, weak tone with BK4829 chip 1 and measuring it
with the Si4732 (`calibrate()` in `src/radio/radio.c`). This page records why repeated calibrations used to swing by
about 170 Hz, and the fix (2026-12-11, branch `feature/224kb+better-decoder`).

## How an SSB tune is built

`si_tune()` (src/drivers/si4732.c) splits the corrected zero-beat frequency into a whole-kHz `AM_TUNE` and the `SSB_BFO`
property (Hz). The correction is in ppb (`si_set_corr_ppb`); the default for this radio is 51000 ppb.

## What was measured

Set-up: one RT-950 Pro, 10 m (28.074 MHz) and 12 m (24.915 MHz), console `cal now` repeated without a restart,
readings from the `C <band> rep <n> tone <mHz>` lines. The expected tone is 1000.08 Hz (carrier 940 Hz above the
dial plus FT8 tone 22/256).

| Run | Correction (ppb) | Tune (kHz) | BFO (Hz) | Tone heard (Hz) |
|---|---|---|---|---|
| 10 m, 1 | 51210 | 28073 | +438 | 828.2 |
| 10 m, 2 | 57329 | 28072 | -397 | 1166.9 |
| 10 m, 3 | 51388 | 28073 | +443 | (as run 1) |
| 12 m, 1 | 51388 | 24914 | +280 | 763.8 |
| 12 m, 2 | 60484 | 24913 | -493 | 1020.1 |
| 12 m, 3 | 59680 | 24914 | +487 | 971.3 |

- Inside one kHz the BFO acts 1:1: 12 m runs 1 and 3 differ by 207 Hz of BFO and the tone moved 207.5 Hz.
- Moving to the next kHz adds an error of its own: +166 Hz at 28.073/28.072 MHz, +29 Hz at 24.914/24.913 MHz
  (the chip's error changes by up to about 140 Hz from one kHz to the next, as already noted in the README).
- A correction of about 170 Hz at 28 MHz moved the tune to the next kHz, so the next calibration measured a new
  error of the same size the other way: 174, 5, 177, 10 Hz in four runs, never settling.

## Fix

The kHz is picked with a fixed correction (`si_set_khz_ppb(SI_CORR_DEFAULT)`, set once at start); the calibrated
correction moves only the BFO (range ±16383 Hz). The same four runs on 10 m after the fix: -173, -1, +7, -6 Hz.

## Open questions

- The three readings of one calibration now spread by up to about 6 Hz (std 1-2.6 Hz per reading), more than the
  ±0.2 Hz noted earlier. Right after power-on the first reading can be about 10 Hz off. Warm-up drift of the
  Si4732's 32.768 kHz crystal is the likely cause; not measured yet.
- A correction taken over from another band (`si_retune` uses any calibrated band) does not carry the per-kHz error
  of the new frequency, which is why each band calibrates on its own.

## A calibration holds only at its dial (2026-12-21)

The ppb a calibration finds takes in the error of the kHz it was measured at (up to about ±10 ppm, half a grid step:
[si4732-khz-grid.md](si4732-khz-grid.md)). Reused at another kHz it adds that error. HIL `rx_wspr_10m` decoded
nothing: FT8's calibration on 10 m (28.074 MHz) gave 58449 ppb against the default 51000, and WSPR (28.1246 MHz,
same band entry) heard with it 268 Hz high (58 Hz with the default), its signals out of the decoder's 1390-1610 Hz.
Now `bandcal_t` keeps the dial it was measured at and `radio_cal_here()` uses it only there: FT8 and FT4 calibrate
at their own dials; WSPR (no calibration: it has the audio) and every band below 18 MHz use `SI_CORR_DEFAULT` (this
radio's crystal; another radio needs its own). The HF receiver and CW tune anywhere and keep the old estimate (this
band's calibration or another's): any single correction is a guess at another kHz. Measured at 10 m, one radio:
with FT8's calibration CW at 28.050 MHz was within 30 Hz and WSPR 268 Hz high; with the default CW was 228 Hz low
and WSPR 58-79 Hz high. Only a per-kHz correction (the `sigrid` table) or a calibration at the dial fixes both.

The HF receiver at 28.500 MHz (one radio, HackRF carrier): LSB is heard about 330 Hz lower than USB on the same kHz. At 7.100 MHz LSB was 84 Hz lower than USB: about 11.5 ppm of the frequency in both
cases (two points only, not explained). LSB is used below 10 MHz only.
