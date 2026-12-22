<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# HIL test matrix

What the hardware tests cover, band by band and mode by mode. The runner's report (`report.md`) starts with these
tables, a result in every cell. Edit this file first; the tests follow it.

**Q** quick and full (full runs everything quick does), **F** full only, **-** does not apply, **new** the firmware
cannot do it yet (the cell waits for the feature).

Bands: **40 m** receive only (below 18 MHz the radio never transmits), **10 m** receive and transmit, **2 m** receive
and transmit, **70 cm** full only. Receive on 40 m and 10 m is the Si4732 (FM on 10 m is the exception: the BK4829,
VFO B); on 2 m and 70 cm the BK4829. Transmit is always the BK4829 and the PA.

## RX: the HackRF transmits, the radio receives

| Band | FT8 | FT4 | CW | SSB / AM | FM |
|---|---|---|---|---|---|
| 40 m (RX only, Si4732) | F | F | F | F (USB, LSB, AM) | - |
| 10 m (Si4732) | Q | F | Q | F (USB, LSB, AM) | Q * |
| 2 m (BK4829) | Q | F | Q | - | Q |
| 70 cm (BK4829) | F | F | F | - | F |

\* FM on 10 m: the BK4829, VFO B. Also 2 m + 10 m together (`rx_fm_dual_10m`): the selected VFO hears in full,
the other one is marked weak and hears ~29 dB lower (the relay goes with the selected VFO).

| Mode | What a cell checks |
|---|---|
| FT8 / FT4 | Slots of 8-10 stations at +12 / 0 / -12 dB (FT4 -8): decodes not below the baseline, decode time within budget. Quick 4 slots, full 8. |
| CW | A carrier on the frequency shown heard at the pitch (400 / 600 / 800 Hz), RIT +-200 Hz moves it; the decoder reads a keyed text. 2 m / 70 cm (BK4829, no calibration): the RIT and a 100 Hz step move the tone (+-30 Hz); with the RIT taking up the crystal's error the decoder reads the text. |
| SSB / AM | HF receiver app: the tone where it should be (+-250 Hz), the AM carrier; ABC sets the band's mode; the step lands on its grid. The filter steps with UP / DOWN and cuts (1.0 kHz) or passes (3.0 kHz) a tone at 1800 Hz; in CW the digits type a frequency and side key 2 opens the messages (full: `hf_cw_keys`). |
| FM | Squelch opens on a signal and closes without, per VFO; CTCSS 88.5 opens, 100.0 does not; DCS 023N opens. |

| More receive tests | Suite | What it checks |
|---|---|---|
| First slot after our TX (10 m) | F | The Si4732 drift after a transmission is corrected: decodes do not drop. |
| Strong next to weak (10 m) | F | A +30 dB station next to a -15 dB one: the weak one still decodes (gain, clipping). |

## TX: the radio transmits into >= 60 dB of attenuators, the HackRF listens

Every transmit test keys at **High** power (the Power test alone steps Low, Medium, High). A test that keys sets a
callsign and locator for itself if the radio has none (`SP9ABC`, `JO90`: into the attenuators only) and sets them
back afterwards.

| Band | FT8 | FT4 | CW | FM | Tune |
|---|---|---|---|---|---|
| 10 m | Q  | F | Q | F  | Q |
| 2 m | Q | F | Q | Q (CTCSS + DCS) | Q  |
| 70 cm | F | F  | F | F | F  |

WSPR is off (2026-12-22: not on Home, not in the matrix); its four receive tests stay and report SKIP.

| Mode | What a cell checks |
|---|---|
| FT8 / FT4 | A CQ decoded by jt9: frequency +-25 Hz on HF, +-150 Hz on 2 m / 70 cm (the radio's crystal, uncorrected there), DT +-0.5 s, the key within its limit (FT8 15 s, FT4 7 s). |
| CW | The text's elements at the WPM asked (+-2 %); the key-up level well under the key-down level; the MCU's temperature. 2 m / 70 cm: one word (short). |
| FM | The carrier on frequency (+-2 kHz), the sub-tone (CTCSS or DCS), the repeater offset. |
| Tune | The carrier at the dial + 1500 Hz; it stops by itself after 30 s. |

| TX safety | Suite | What it checks |
|---|---|---|
| TX lock | Q | No RF where TX is refused (CB, 25 MHz, 20 m, above 10 m, 2 m outside the region's band); RF on 10 m and 2 m. |
| Band lock | Q | The band edges of IARU regions 1, 2 and 3: refused and allowed just inside and outside (console, no RF). |
| TX stop | Q | PTT, `halt` and switching apps end the RF within 0.25 s. |
| TOT | F | CW and FM with TOT 30 s stop by themselves (30 s +-1 s). |
| Power | F | Low < Medium < High on 10 m and 2 m, the ratios in the expected range. |
| QSO | F | A whole FT8 QSO with the HackRF as the other station. |

## System: no HackRF

| Test | Suite | What it checks |
|---|---|---|
| Version | Q | The radio runs the repository's HEAD. |
| MCU temperature | Q | The reading in range and steady. |
| Keys | Q | The key matrix at rest: no key read, the lines back up within 50 us. |
| Start | Q | After a restart: Home, nothing runs; `app ft8` decodes within 40 s. |
| Home and screens | Q | Every tile by its key, "Switch to X?", BACK; # opens help on every screen. |
| Quick menu | Q | OK held opens the app's settings (FT8 / FT4, CW, FM), BACK returns to the app. |
| FM keys | Q | By its keys: a frequency typed, * OK, a name typed as on a phone (* deletes a letter), OK stores it in a free memory, V/M to VFO and back, DOWN to the next memory, * OK in memory mode deletes it; A/B, 0 switches VFO B 70 cm / 10 m. |
| Apps | Q | Each app starts and opens its screen; each comes back as left (after switching and after a restart). |
| Settings | Q | Every setting back after a restart; Custom freqs; region; FM memories. |
| QSO log | Q | A QSO added by hand on the console (`log add`, CW, RST) and on the radio (Log, 0, the call typed as on a phone): listed, ADIF right; both deleted. |
| Update | F | 0.9.5, then this build: the log stays; settings as the layout rule says. |
| Memory tool | F | The memory tool flashed: it sets 96 KB (`ram` reads EOPB0) and answers; PocketFox flashed again: 224 KB, settings and log as before. |

## The report

`report.md` starts with the same tables, a result in every cell, then the details of each test:

| Band | FT8 | FT4 | CW | SSB / AM | FM |
|---|---|---|---|---|---|
| 10 m (Si4732) | PASS 40/40 | not run (full) | PASS | not run (full) | FAIL squelch B |
| 2 m (BK4829) | PASS 20/20 | not run (full) | no test yet | - | PASS |

A cell: **PASS** or **FAIL** with the number that decided it (decodes / baseline, an error in Hz, what failed),
**not run (full)** in a quick run, **no test yet** where the matrix asks for a test that does not exist, **-** where
nothing applies. A test that could not finish (console, HackRF) shows **ERROR** and why.

## Open questions

- Settings > FT8 / FT4 > Receiver > Chip pref. = BK4829 (HF receive on the BK4829, experimental): no receive test covers
  it here. Keep it untested or remove it?
- FT4 and the tune signal on 70 cm / 2 m: features to write before their cells can pass.
