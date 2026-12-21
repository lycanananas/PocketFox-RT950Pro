<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Si4732 SSB audio filters (CW receive)

## Why

CW needs a narrow receive filter. The RT-950 Pro's audio from the Si4732 goes to the speaker as an analogue
signal, so the filter is the chip's own: `SSB_MODE` (property 0x0101) AUDIOBW, bits 3:0, with SBCUTFLT (bits 7:4)
choosing a low-pass or a band-pass shape. This file has what each setting passes on this radio, measured.

## Set-up

- PocketFox 0.9.6 (dev), CW app, `hf 28050000 usb` (USB with the dial at 28.050 MHz, no pitch offset).
- HackRF carrier through 60 dB of attenuators at a low level (`hackrf_transfer -c 8 -x 0`): about 25 dB over the
  noise in the firmware's waterfall, well under its ceiling (the waterfall is 6 bits: a strong carrier saturates and
  every filter then looks the same).
- The carrier stepped from dial +100 Hz to +3000 Hz (100 Hz steps to 1500, then 1800, 2200, 2600, 3000); at each
  step the console `tone 50 3500 8` gives the strongest audio tone and its peak in dB over the median of the
  spectrum. `siprop 0101 <value>` sets the property between the sweeps (AFC off, AVC on, as PocketFox runs).
- "Passed" below: the tone found is the carrier (within 40 Hz) and at least 18 dB over the median; noise alone
  reads 12-16 dB.

## Measured (2026-12-21)

| `SSB_MODE` | AUDIOBW, SBCUTFLT | Passes (audio Hz) | Peak in the pass band |
|---|---|---|---|
| 0x9012 | 3.0 kHz, low-pass | 300-3000 (20 dB at 3000) | 21-23 dB |
| 0x9011 | 2.2 kHz, low-pass | 300-1800; 2200 at 15 dB (edge) | 22-24 dB |
| 0x9010 | 1.2 kHz, low-pass | 300-1300 (19 dB at 1400) | 22-25 dB |
| 0x9005 | 1.0 kHz, band-pass | 500-1500 (16 dB at 400) | 20-25 dB |
| 0x9004 | 0.5 kHz, band-pass | 300-850 (18 dB at 900) | 23-25 dB |
| 0x9014 | 0.5 kHz, SBCUTFLT 1 | the same as 0x9004 | 23-25 dB |

Below 300 Hz nothing passes with any setting (the chip's own high-pass). The 0.5 kHz filter is centred near 600 Hz,
the 1.0 kHz one near 1000 Hz. The tones read 15-30 Hz above the carrier's offset (the receiver's coarse calibration;
`rx_hf_40m` / `rx_hf_10m` allow 250 Hz).

## What PocketFox does

- CW filter setting (Settings, CW, Filter; `set cwfilter`): 500 Hz = 0x9004, 1.0 kHz = 0x9005, 1.2 kHz = 0x9010,
  2.2 kHz = 0x9011, 3.0 kHz = 0x9012; USB and LSB always 3.0 kHz. AVC off clears bit 12 as before.
- Pitch 400-800 Hz (default 600): inside the 500 Hz filter's pass band, so a station on the frequency shown is
  heard whichever filter is chosen. With the 1.0 kHz filter a 400 Hz pitch is at its lower edge (16 dB).
- The HIL test `cw_rx` checks it on the bench: a weak carrier on the frequency shown is heard at the pitch (400,
  600, 800 Hz) and at pitch -/+ 200 Hz with RIT +/-200; every filter passes the pitch; the 500 Hz, 1.0 and 1.2 kHz
  filters stop a carrier 1.2 kHz up (an 1800 Hz tone), the 2.2 and 3.0 kHz ones pass it. First run (f0f2edb):
  tones 15-17 Hz under the expected one (the RIT and pitch exact relative to each other), the pitch 21-25 dB, the
  1800 Hz tone 23 dB through 2.2 / 3.0 kHz and not found through the narrow ones.

## Open questions

- The filters' attenuation in dB: the waterfall measurement shows passed or not, not how deep the stop band is.
  An audio capture (the ADC at 6400 samples/s, `capture`) would give the shape.
- A digital filter (narrower, with a sidetone) would need the audio on the MCU and out again; not planned
  (decided 2026-12-21: analogue audio, the chip's filters).
