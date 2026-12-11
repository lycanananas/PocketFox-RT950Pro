<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Si4732 gain: AGC, AVC and volume (SSB with the patch)

## Why

With the chip's own AGC and AVC (the setting before 0.9.4) the receiver's gain moves inside a slot: on strong
stations and on our own transmission, which leaks into the Si4732 at about +56 dB over the band noise. On the bench
(HackRF through 50 dB of attenuation, 10 FT8 signals per slot at -12, 0 and +12 dB) the slot after each of our
transmissions (High power, CQ in the 1st slot) decoded 1 of 50 signals; without the transmission, +12 dB decoded
10/10. Candidates were found (100 per slot) but none decoded. The cause was not isolated further: the AGC, the
firmware's click blanker (it adapted to our signal for ~1.4 s) and the decoder window (from 1.6 s before the slot)
all saw our signal, and 0.9.4 removes all three.

## Commands

- `AM_AGC_STATUS` 0x47 and `AM_AGC_OVERRIDE` 0x48 work in SSB mode with the patch. Override: ARG1 bit 0 = AGC off,
  ARG2 = gain index. The status reply's bit 0 shows the override; its index byte read back 0 whatever index was
  set, yet the index works (below).
- AVC is bit 12 of `SSB_MODE` (0x0101); PocketFox uses 0x9012 (AFC off, AVC on, sideband cut-off filter, 3.0 kHz)
  and 0x8012 with AVC off.
- `RX_VOLUME` (0x4000), 0-63.

## Measured (10 m, no signal: RSSI 15 dBuV, the chip's own noise)

ADC: 12 bits, 6400 samples/s. "Noise" is the 20th percentile of 40 ms chunk levels, dB over 1 LSB rms.

| Setting | ADC rms | Clipped samples per slot |
|---|---|---|
| AGC and AVC on (chip), volume 56 | 224 | 0 |
| AGC index 0, AVC off, volume 56 | ~640-950 | thousands |
| index 0, AVC off, volume 36 | 256 | 0 |
| index 0, AVC off, volume 26 | 92 | 0 |
| index 20, AVC off, volume 36 | ~31 | 0 |

- Volume: about 0.9 dB a step (36 -> 26: -8.9 dB).
- AGC index 20: about -18 dB, also on the chip's own noise.
- Without AVC the audio at volume 56 overdrives the ADC even with no signal.

## What 0.9.4 does (src/radio/agc.c)

AGC and AVC off; volume (then, at volume 8, the AGC index) moved only between slots so that the noise sits at
32-37 dB (40-70 LSB rms, ~26 dB below a full-scale sine); 3 steps down when more than 20 samples clipped. Measured
settling with no signal: volume 37 -> 34 in three slots, noise 37 dB, rms 80.

## Open

- Behaviour with real band noise and strong stations on the antenna; whether index 0 overloads the chip on very
  strong signals (the index then takes over only after the volume).
- The slot after our transmission with this setting: not yet measured.
- The step size of the AGC index over its range.
