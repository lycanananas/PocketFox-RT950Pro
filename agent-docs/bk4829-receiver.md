<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# The BK4829 as an HF (FT8) receiver: DSB, not SSB

Question: can the RT-950 Pro's second BK4829 (chip 1, which reaches HF through the band relay) receive FT8 on
17-10 m instead of, or next to, the Si4732? Measured on 10 m (28.074 MHz) on 2026-12-10/11.

**Answer: it receives, but only as DSB (both sidebands on top of each other). No register setting found makes it
single-sideband. On a real band that costs about 5 dB, which leaves it about 2-3 dB behind the Si4732, so the BK4829 is not useful for FT8 on HF
as it is.** Its local oscillator is much cleaner than the Si4732's, which would make it about 2 dB *better* than the
Si4732 if the other sideband were empty.

## Set-up

- Radio with PocketFox test build (branch `feature/BK4829-receiver`), console commands `bkrx`, `bkreg`, `bkst`
  (test only). One receiver at a time: the audio of both BK4829s and of the Si4732 reaches the MCU on the same ADC
  pin (PA2, sampled at 6400 Hz), so the BK4829 can only replace the Si4732, never run beside it.
- HackRF One as the signal source, 50 dB of fixed attenuation to the antenna socket. Carriers, or 15 s FT8 files
  (10 signals + Gaussian noise, SNR in WSJT-X's 2500 Hz definition) played in the UTC slot.
- Audio spectra from the firmware's own waterfall (`wf` dump, 6.25 Hz bins), tone frequency and peak level from
  `tone`, decodes from the firmware's FT8 decoder (D lines).

## What makes it receive

| Set-up | Result |
|---|---|
| "USB" profile used on BK4819 radios (AF route 5, 19 registers incl. AGC table, filters) | almost no audio (ADC rms 1-2) |
| Stock FM receive set-up, AF route 1 (normal) | FM demodulator: a carrier gives no tone |
| Stock FM set-up + **REG_73 bit 4 = 1 (AFC off)** + **REG_47 route 4, 5, 13 or 15** (e.g. `0x6540`) | product detector: a carrier at dial+f gives a clean tone at f |

The datasheet lists REG_47 routes 0, 1, 2, 3, 6 and 8 only; 4, 5, 13 and 15 are "reserved" but all give the same
beat output. Without AFC off the beat does not appear.

## Why it is DSB

- A carrier at dial+1000 Hz and one at dial-1000 Hz give the same audio tone (988 and 1013 Hz: the local oscillator
  sits about 13 Hz above the dial) at the **same level**: 0 dB opposite-sideband rejection. The same at +-2500 Hz.
- The receiver is zero-IF; its channel filter (REG_43 bits 14:12) is symmetric around the local oscillator.
- REG_1D (default 0x2AAB in the datasheet table, 0xE555 after the stock start-up) moves the local oscillator
  (bit 1 is about 5.5 Hz, bit 15 about 2.1 kHz) but both sides still pass equally. An earlier note here called this
  sideband selection: that was wrong, the "missing" sideband had only moved outside the measured audio range.
- A bit-by-bit search (each of the 16 bits of 39 undocumented and 44 documented receive registers flipped one at a
  time, with carriers on both sides at once) found no setting that attenuates one side by more than 3 dB. Bits in
  REG_17, 1B, 1C, 1E and 41 stop the receiver; REG_1D moves the oscillator; nothing else changes the balance.
  Transmit-related registers were not touched (the firmware's interlock refuses keying writes anyway).

## Audio bandwidth and aliasing

The BK4829 audio is not limited to 3 kHz, and the MCU samples at 6400 Hz, so anything from 3.2 to 6.4 kHz folds
back into the FT8 range.

| REG_43 | Carrier at +3.5 kHz | Carrier at +5 kHz | Carrier at +7 kHz |
|---|---|---|---|
| 0x3028 (stock wide) | alias at 2894 Hz, full level | alias at 1406 Hz, -6.5 dB | -20 dB or less |
| 0x4008 (narrow) | alias at 2894 Hz, -8.6 dB | gone (< -23 dB) | gone |

## Sensitivity (10 m, decodes of 30 FT8 signals per point, firmware decoder)

Noise in the file on both sides of the dial (as on a real band) unless noted; generator level chosen so that the
file's noise, not the receivers' own noise, sets the SNR (checked: the Si4732 result does not change from +14 to
+40 dB of HackRF gain, the BK4829 result does not either).

| Receiver | 50 % decodes at (file SNR) |
|---|---|
| Si4732 (USB), 6.25 Hz waterfall | about -16.1 dB (second run: about -14.7 dB; both runs together about -15.1 dB) |
| Si4732 (USB), 3.125 Hz waterfall | about -16.2 dB (second run; +1 to +1.5 dB over 6.25 Hz) |
| BK4829 DSB, narrow, 6.25 Hz | about -13.2 dB |
| BK4829 DSB, narrow, 3.125 Hz waterfall | about -14.4 dB |
| BK4829 with noise **only on the upper side** (what an SSB BK4829 would get) | about -18.1 dB |

The DSB penalty (noise from the lower side plus aliased noise from 3.2-4 kHz) is about 5 dB. In theory the lower
side alone doubles the noise (3 dB); the rest is aliasing.

## Local oscillator quality

A steady carrier received by the BK4829 shows 0.1-0.2 Hz spread of the tone frequency over 80 ms rows (2 s), against
about 1 Hz fast jitter plus 4-5 Hz slow wander on the Si4732 (its oscillator runs from a 32.768 kHz crystal). This is
why the BK4829 is better than the Si4732 when the opposite sideband carries no noise.

## Other observations

- The BK4829 needs about 12 dB more signal than the Si4732 to rise above its own floor (RSSI floor about -96 dBm).
- With a strong carrier the BK4829 audio shows a comb at 506 Hz and its harmonics, whatever the carrier offset.
- Its absolute frequency error does not matter for FT8 reception (the decoder searches the whole audio band).

## The band relay: 2 m and 10 m at the same time (2026-12-22)

The FM app listens on 2 m (chip 0, VHF LNA select PB0) and 10 m (chip 1, HF select PE13) at once. The band relay
gives the antenna to one side only. Measured with a steady HackRF carrier through the bench attenuators (the same
level each time), the `fm` console status (`dbm`, chip RSSI):

| Path | 2 m carrier, VFO A | 10 m carrier, VFO B |
|---|---|---|
| VHF only, relay released | -79 dBm | - |
| HF only, relay energised | - | -80 dBm |
| VHF + HF selects, relay energised | -108 dBm | -80 dBm |
| VHF + HF selects, relay released | -79 dBm | -108 dBm (no change from no carrier) |
| VHF + UHF, relay released (2 m + 70 cm) | -79 dBm | - |

Selecting the second side costs the first nothing. The side without the relay hears through its leak, about 29 dB
down. The no-signal floor is -112 to -115 dBm on 2 m and -102 to -109 dBm on 10 m. So 2 m + 10 m works as one
full receiver plus one for strong local signals only. The firmware moves the relay with the selected VFO (paths
`vhf-hf` and `hf-vhf`) and marks the other VFO *weak*.

## Open questions

- Multi-bit fields (not only single bits) of the receive registers were not searched exhaustively.
- 2 m and 70 cm: the BK4829 is the only receiver there, so DSB is acceptable there if the band below the dial is
  quiet; not measured yet.
