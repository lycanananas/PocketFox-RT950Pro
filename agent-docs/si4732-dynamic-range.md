<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Si4732 receive chain: a strong signal near the FT8 window costs weak decodes

Measured on 10 m on 2026-12-11 with the firmware's decoder (HackRF source, 50 dB attenuation, FT8 file at -14 dB
SNR, Gaussian noise +-6 kHz around the dial, plus one steady carrier; carrier level given above the total noise
power in 12 kHz, so it is about 7 dB higher against the noise in 2500 Hz).

| Carrier | Decodes (of 30) |
|---|---|
| none | 22 |
| in the window (+1350 Hz), +15 dB | 20 |
| in the window (+1350 Hz), +30 dB | 6 (reported SNR 4 dB lower) |
| +4 kHz (above the 3 kHz filter), +15 dB | 20 |
| +4 kHz, +30 dB | 8 |
| +3.4 kHz, +30 dB | 11 |
| -1.5 kHz (opposite sideband), +30 dB | 12 |
| -300 Hz (opposite sideband), +30 dB | 16 |

## Why

- The audio level at the ADC stays the same with and without the carrier (rms about 210 ADC units): the Si4732's
  AGC keeps the total audio constant, so a strong carrier in its passband pushes the noise and the weak signals down.
- The ADC's own noise, with every audio source muted, is about 2 ADC units rms; normal band noise from the Si4732
  is about 200, i.e. 40 dB above it. A carrier about 37 dB above the noise in the passband uses up that margin: the
  noise from the band falls to the ADC's own noise and the effective SNR drops by about 3-4 dB.
- Off-window carriers still reach the audio: +4 kHz aliases into the band (6400 Hz sampling, the 3 kHz filter only
  attenuates it), the opposite sideband is not rejected well enough; both then act like an in-window carrier.

So the limit is the dynamic range between the Si4732's AGC and the 12-bit ADC, not the decoder itself.

## Ideas (not tested)

- Sample faster and average (e.g. 16x oversampling, about +12 dB of ADC dynamic range).
- Limit or fix the Si4732's AGC so a single strong signal cannot push the band noise down to the ADC floor.
- Slightly more audio gain (Si4732 volume 56 of 63 today) where the ADC does not clip.
