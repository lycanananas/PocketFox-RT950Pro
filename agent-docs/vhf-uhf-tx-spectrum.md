<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# The BK4829 transmitter on 2 m and 70 cm: harmonics and nearby lines

Question: is the RT-950 Pro's VHF / UHF transmit path, keyed by this firmware, clean enough to allow transmission
on 2 m and 70 cm (`tx_hw` in `src/radio/bandplan.c`)? Measured on 2026-12-21.

**Answer: yes, at the same level as the 10 m path that already transmits.** Harmonics are 60-73 dB under the
carrier. The strongest nearby lines are about 41 dB under the carrier at +-40 kHz and 45-47 dB under it at +-66
kHz. Both bands and both power levels show the same pattern. The 10 m FT8 transmission shows the same +-40 kHz
lines at about -40 dBc.

## Set-up

- Radio with PocketFox 0.9.6 (dev build), FM app, `fm ptt on|off` from the console.
- Signal: an FM carrier with no sub-tone, narrow (12.5 kHz), microphone gain 8, no speech, about 1 s per key.
  Low power, then High. Short keys at High, because the first attenuator is rated 10 W.
- Antenna socket -> 60 dB of fixed attenuation -> HackRF One (pre-amp off). The HackRF is tuned 250 kHz below the
  frequency it measures and records 0.5 s at 2 MS/s.
- Carrier and nearby lines: LNA 8 dB, VGA 8 dB, 1 kHz bins, from -1.25 to +0.75 MHz around the carrier.
- Harmonics: the 2nd and 3rd harmonics, each in its own key, with 20 dB more HackRF gain (LNA 24, VGA 12). The
  20 dB is taken off at the gains' nominal steps, so these values are good to about +-3 dB. The response of the
  HackRF and the attenuators up to 1.3 GHz was not calibrated.
- The HackRF's own lines (a 250 kHz grid from its centre, steady in dBFS whatever the radio sends) are left out.
- HIL test `vu_tx_spectrum` (`tests/hil/hil.py --research --only vu_tx_spectrum`).

## Results (dB under the carrier)

| Band, power | Carrier offset | 2nd harmonic | 3rd harmonic | +-40 kHz | +-66 kHz | HackRF floor near the carrier |
|---|---|---|---|---|---|---|
| 145.500 MHz Low | 0 Hz (1 kHz bins) | -60.0 | -63.6 | -40.4 | -44.7 | -48.0 |
| 145.500 MHz High | 0 Hz | -71.9 | -73.2 | -41.3 | -47.4 | -56.7 |
| 433.500 MHz Low | 0 Hz | -63.3 | -67.0 | -41.0 | -45.7 | -49.8 |
| 433.500 MHz High | 0 Hz | -67.0 | -73.0 | -41.5 | -47.4 | -56.6 |

- At Low the 2nd and 3rd harmonics are only 3-6 dB above the HackRF's floor in that capture: they may be lower than
  listed.
- At High the carrier reached the same level in dBFS on both bands. The HackRF did not clip (0 samples at full scale).
- The MCU temperature (raw sensor mV) moved from 1358 to 1359 over the whole test (about 8 s keyed).
- The power table at SPI 0xF000 (read only): VHF Low 0x76 and High 0xE4 at 145.5 MHz, UHF Low 0x60 and High 0xDF
  at 433.5 MHz. All are under the firmware's 0xFA limit.

## Conclusion

2 m and 70 cm are marked `tx_hw` from 2026-12-21. The per-mode key limits and the region band plan stay as on HF.

## Open questions

- Are the +-40 / +-66 kHz lines the radio's own (the BK4829 synthesiser, or the PA supply), or partly the HackRF's?
  A second receiver, or the stock firmware measured the same way, would settle it.
- Output power in watts was not measured: no power meter at the bench.
