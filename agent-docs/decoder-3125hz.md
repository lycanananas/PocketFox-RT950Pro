<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Decoder at 3.125 Hz: search coarse, decode fine

The waterfall's FFT has 3.125 Hz bins. Up to 0.9.3 the decoder saw 6.25 Hz bins (the larger of each pair). With
224 KB of RAM a second ring keeps both halves of each pair (`ws2` in src/apps/ft8/rx.c, `freq_osr` 2 in the decoder). This
page records what that gains and how the cost was removed (2026-12-11, branch `feature/224kb+better-decoder`).

## Method

- **Host bench:** a replica of rx.c's waterfall (6400 Hz, 1536-sample Hann window in a 2048 FFT, rows every 512
  samples, 4-bit companding over the block median - 4 dB) and its decode loop, built against the repository's
  `src/apps/ft8/ft8dec.c`. Corpus: 440 slots of 10 FT8 signals each at random frequencies, SNR -22 to -12 dB (WSJT-X 2500 Hz
  definition), 40 slots per level. Minimum sync score 6, OSD for the best 30 candidates, one subtraction pass.
- **Radio:** the HackRF plays one slot of 10 signals plus noise through 50 dB of attenuators on 28.074 MHz, aligned
  to the UTC slot; the console's decodes are counted. The same files for both settings.

## Host bench

| Mode | 50 % decoded at | At -18 dB | Search, ms | Total, ms |
|---|---|---|---|---|
| 1: search and decode at 6.25 Hz | -18.0 dB | 50 % | 1.7 | 6.2 |
| 2: search and decode at 3.125 Hz | -18.7 dB | 78 % | 3.1 | 14.1 |
| 3: search at 6.25 Hz, refine to 3.125 Hz, decode at 3.125 Hz | -18.6 dB | 74 % | 1.8 | 5.3 |

Times are per slot on the PC (relative only). No false decodes in any mode. Mode 3 (`ft8dec_refine`): each
candidate of the coarse search is moved to the best of the four 3.125 Hz positions around it (FFT bins 2f-1 to
2f+2) by sync score on the fine ring; the LLRs come from the fine ring.

## On the radio (mode 3 is `wfosr 2`, now the default)

| SNR | `wfosr 1` | `wfosr 2` |
|---|---|---|
| -12 dB | 27/30 | 29/30 |
| -15 dB | 18/30 | 18/20 (one slot lost at the start) |
| -17 dB | 7/30 | 7/30 |
| -19 dB | 1/30 | 0/30 |

Search about 200 ms in both; whole decode 480-980 ms with `wfosr 2`, 480-1090 ms with `wfosr 1`. No false
decodes. Three slots per level are few: the gain shows at -15 dB and agrees with the host's 0.6 dB.

## Sensitivity on the radio, current decoder (2026-12-12)

6-bit waterfall, Costas drift fix and the residual from the decodes ([drift-from-decodes.md](drift-from-decodes.md)),
Q slots (no transmission before), 10 stations a slot all at the same file SNR, 4 slots per level, levels shuffled;
HackRF through 50 dB of attenuators on 28.074 MHz, counted from the console log:

| File SNR | -13 | -14 | -15 | -16 | -17 | -18 | -19 |
|---|---|---|---|---|---|---|---|
| Decoded | 38/40 | 36/40 | 33/40 | 24/40 | 10/40 | 2/40 | 0/40 |
| Reported SNR (mean) | -13.9 | -15.1 | -15.9 | -16.4 | -18.0 | -18.0 | |

50 % at about -16.3 dB, no false decodes. The host bench with the same decoder gets 50 % at about -18.7 dB (`edge`
corpus), so the radio is about 2.4 dB behind it; the Si4732's own frequency jitter (README) is most of that.

## Open questions

- The radio is still about 2.4 dB behind the host bench (the Si4732's own tone wander, see the README).
