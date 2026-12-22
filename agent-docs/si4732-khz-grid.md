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
(|BFO| <= 10 kHz at the time). `tone 200 2900 12` measures the tone heard (about 1 s). The calibration was off (`set calauto 0`).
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
moves by 1000 mod q. Short sweeps (11-15 kHz, one run each) at more frequencies, the band edges included, each fit
`error = ((1000 K + c) mod q) + d` with q = 32768 / D for a whole number D, within 2-7 Hz:

| Frequency (MHz) | D | f x D (MHz) |
|---|---|---|
| 1.815, 1.84 | 929 | 1686-1709 |
| 1.995 | 824 | 1644 |
| 3.573 | 480 | 1715 |
| 3.995 | 396 | 1582 |
| 5.355, 5.357 | 320 | 1714 |
| 7.005, 7.074 | 240 | 1681-1698 |
| 7.295 | 216 | 1576 |
| 10.105-10.145 | 160 | 1617-1623 |
| 14.005-14.345 | 120 | 1681-1721 |
| 18.073, 18.100 | 96 | 1735-1738 |
| 18.165 | 88 | 1599 |
| 21.005-21.445 | 80 | 1680-1716 |
| 24.895-24.985 | 64 | 1593-1599 |
| 28.005-29.695 | 56 | 1568-1663 |

(3.505 and 3.795 MHz did not fit cleanly.) So the Si4732 looks like an integer-N synthesiser on its 32.768 kHz
crystal: a VCO of about 1.57-1.74 GHz in steps of 32768 Hz, divided by D, with D changing inside some bands (17 m
near 18.12 MHz, 40 m near 7.25 MHz, 80 m). The grid step q is about 270 Hz at 14 MHz and 585 Hz at 28 MHz.

- The same kHz gives the same error whatever the chip was tuned to before (approach from 30 kHz above, 30 kHz
  below, 200 kHz above: within ±4 Hz).
- The grid's phase could not be pinned to one formula: one phase fits 20 of 24 sweeps, and fits per D region are
  ambiguous with sweeps this short (they fit the measured points, but not reliably between them).

## What it means

- FT8 is not affected: it stays on one kHz per band and the calibration measures that kHz
  ([si4732-calibration.md](si4732-calibration.md)).
- Smooth tuning (`siv`, test): the BFO takes up to ±16 kHz (window 16000 Hz, the chip's limit 16383 less the drift
  trim) with no loss: tone level 25.6 dB at a BFO near -16 kHz, 25.3 dB near 0. Inside the window dial + tone stays
  within ±4 Hz (100 Hz steps at 28.09 MHz); RIT +200 Hz moved the tone by -200.0 Hz. Every 32 kHz of tuning or so
  the kHz moves and the heard frequency jumps by the grid difference of the two kHz (202 Hz in that run; up to
  about q, 585 Hz at 28 MHz, 270 Hz at 14 MHz).
- No correction table is used: a wrong one would be worse than none.

## A fixed grid and measured corrections (test, 2026-12-20)

Like other Si4732 receivers' firmware, the smooth tuning now puts the chip's kHz on a fixed grid (every 28 kHz, BFO
up to ±16 kHz, 2 kHz of hysteresis), so a frequency always uses the same kHz. Each grid point's error can then be
measured once and taken off the BFO. Console `sigrid <lo> <hi>` (test) measures 17-10 m grid points with the
calibration key (BK4829 PA at drive 0x40, 940 Hz above the zero-beat, median of three keys, the relay switched once
for the whole range); the table lives in RAM until a restart.

Check (`si_grid` HIL test, 28.000-28.196 MHz): one HackRF carrier heard through the kHz on either side of each grid
boundary; the difference is the jump a tuning knob hears there.

| Boundary (kHz) | 28000 | 28028 | 28056 | 28084 | 28112 | 28140 | 28168 |
|---|---|---|---|---|---|---|---|
| Jump without the table (Hz) | 84.7 | 95.1 | 84.9 | -491.6 | 87.1 | 93.2 | 86.7 |
| Jump with the table (Hz) | 3.8 | 6.7 | 8.1 | -48.8 | 59.8 | 8.0 | 8.1 |

The two boundaries left come from one grid point (28112 kHz): the key measures +330 Hz there (three runs: 326,
329, 330), the HackRF about +380 Hz. The key itself is on frequency (the HackRF saw every key within ±0.5 Hz of
the others, 28.0-28.2 MHz), but what the Si4732 hears of it depends on the drive: at 0x20 the grid point 28084
measured +198 Hz instead of -100 Hz, and stage B1 without the PA shifted every point. The Si4732 hearing our own
transmitter (by leakage, a strong signal next to its own synthesiser) is not exact to a few Hz at every kHz.

## Open questions

- The exact formula (the grid's phase for each D, where D changes): longer sweeps (100+ kHz per D region) would
  pin the phase; the same table may then hold for every Si4732.
- Why the key measures some grid points about 50 Hz off (pulling of the Si4732 by our own PA, or a spur); a weaker
  or farther key, or several offsets per point, may avoid it.
- Keeping the table: a flash page would be needed (not decided).
