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
