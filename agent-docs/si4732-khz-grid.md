<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Si4732: the frequency error of each tuned kHz (a grid)

Smooth SSB tuning (src/radio/sivfo.c) moves only the BFO and changes the chip's kHz once the BFO reaches ±10 kHz. On
the radio the first such move made the heard frequency jump. This page measures why (2026-12-20, branch
`feature/multimode`).

## Set-up

One RT-950 Pro, PocketFox 0.9.6 (dev build). A HackRF sends a steady carrier (CW mode, `-x 24`) through 60 dB of
attenuators into the antenna socket. The console command `siv <Hz>` (test) tunes the Si4732: first 30 kHz away and
back, which forces a chosen kHz K, then a fixed dial 1500 Hz below the carrier, reached by the BFO alone
(|BFO| <= 10 kHz). `tone 200 2900 12` measures the tone heard (about 1 s). The calibration was off (`set calauto 0`).
Every kHz from K-10 to K+10 around the carrier; at 28 MHz twice.

## Result

The heard frequency depends on the tuned kHz by up to ±300 Hz, and repeats within ±3 Hz (two runs at 28 MHz). The
table gives the tone minus the mean of all kHz (Hz; + means the chip hears lower, the tone is higher).

| 28 MHz kHz | error (run 1/2) | 21 MHz kHz | error | 14 MHz kHz | error |
|---|---|---|---|---|---|
| 28077 | -246.0/-244.6 | 21078 | +139.3 | 14078 | +101.6 |
| 28078 | +176.1/+175.3 | 21079 | -85.7 | 14079 | +5.5 |
| 28079 | -0.8/+2.3 | 21080 | +94.4 | 14080 | -87.0 |
| 28080 | -174.3/-171.6 | 21081 | -136.4 | 14081 | +96.0 |
| 28081 | +246.2/+248.0 | 21082 | +42.8 | 14082 | +6.5 |
| 28082 | +76.0/+75.4 | 21083 | -179.4 | 14083 | -84.3 |
| 28083 | -91.9/-88.0 | 21084 | -3.4 | 14084 | +92.3 |
| 28084 | -261.9/-263.9 | 21085 | +176.6 | 14085 | -3.0 |
| 28085 | +147.6/+147.9 | 21086 | -52.1 | 14086 | -89.7 |
| 28086 | -16.5/-16.7 | 21087 | +133.3 | 14087 | +89.6 |
| 28087 | -191.4/-190.5 | 21088 | -100.7 | 14088 | -2.9 |
| 28088 | +220.5/+222.1 | 21089 | +78.5 | 14089 | -96.5 |
| 28089 | +48.8/+52.8 | 21090 | -152.7 | 14090 | +79.1 |
| 28090 | -120.8/-119.3 | 21091 | +34.7 | 14091 | -10.8 |
| 28091 | +299.9/+300.2 | 21092 | -198.5 | 14092 | -100.3 |
| 28092 | +124.9/+125.0 | 21093 | -18.7 | 14093 | +73.9 |
| 28093 | -48.2/-48.0 | 21094 | +161.0 | 14094 | -12.4 |
| 28094 | -215.8/-212.9 | 21095 | -66.1 | 14095 | -106.1 |
| 28095 | +196.3/+197.8 | 21096 | +115.2 | 14096 | +71.5 |
| 28096 | +23.3/+23.1 | 21097 | -114.7 | 14097 | -18.5 |

The pattern is a saw: the chip tunes to the nearest point of a grid of step q, so from one kHz to the next the error
moves by 1000 mod q. Fitting `error = ((1000 K + c) mod q) + d` per band leaves at most 6 Hz:

| Band | q (Hz) | f / q | Largest residual |
|---|---|---|---|
| 28.09 MHz | 585.3 | about 48 000 | 6.0 Hz |
| 21.09 MHz | 409.8 | about 51 500 | 4.9 Hz |
| 14.09 MHz | 273.2 | about 51 600 | 4.6 Hz |

The step grows with the frequency (about f / 48 000 to f / 51 600), so it looks like a relative resolution of the
synthesiser (about 20 ppm) rather than a fixed step in Hz; 28 MHz may use another divider than 14 and 21 MHz.

## What it means

- FT8 is not affected: it stays on one kHz per band and the calibration measures that kHz
  ([si4732-calibration.md](si4732-calibration.md)).
- Smooth tuning: inside the BFO window the tuning is clean (a 100 Hz step sweep: dial + tone within ±3 Hz, RIT
  +200 Hz moved the tone by -198 Hz). Each kHz move jumps by the grid error difference (up to about 550 Hz at 28 MHz).
  Measured once by the `si_smooth` test: +57 Hz at the move.

## Open questions

- An exact formula (q and the grid's phase from the chip's synthesiser) would correct every kHz without measuring;
  the fit is not precise enough over more than some tens of kHz.
- Otherwise: a quick measurement of the new kHz after a move (the BK4829 tone the calibration already uses), or the
  widest BFO window (±16 kHz) to make moves rarer.
