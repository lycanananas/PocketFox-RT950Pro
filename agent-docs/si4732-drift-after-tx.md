<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Si4732: frequency drift after our own transmission

Symptom: the slot right after our CQ decodes nothing, even FT8 at +12 dB that the same receiver decodes 10/10 without
a transmission before it. The waterfall shows the signals; the decoder finds candidates but LDPC fails. Measured on
10 m (28.074 MHz), 2026-12-11, HackRF One through 50 dB into the antenna socket, power High.

**Cause: the Si4732's local oscillator moves by about 30 Hz in the 20 s after a 13 s transmission and needs over a
minute to come back. The BK4829 receiving the same signals in the same slot, through the same ADC, firmware and decoder,
decodes everything.** The rest of the chain (ADC, waterfall, blanker, timing, decoder) is not the cause.

## Same slot, two receivers (variant C)

60 s cycle: even slot our CQ (or idle), odd slot 10 FT8 signals plus noise from the HackRF. After the CQ the receiver
is either the Si4732 (normal) or BK4829 chip 1 (`bkrx 1 28074000 fm`, REG_73 0x4692, REG_47 0x6540, REG_43 0x4008),
switched on at even+13.9 s. 2 slots per point, 10 signals each.

| Receiver | CQ before | +12 dB | 0 dB |
|---|---|---|---|
| Si4732 | yes | 0/20 | 0/20 |
| Si4732 | no | 19/20 | 19/20 |
| BK4829 | yes | 20/20 | 20/20 |
| BK4829 | no | 20/20 | 20/20 |

All 8 transmissions started on time (rc 0). Si4732 slots after a CQ: 32-61 candidates, no decodes.

## Steady carrier (test B)

Carrier at dial+1000 Hz, `tone 900 1100 12` (0.96 s) about every 1.6 s; CQ in the slot at t = 0..13 s.

| Time from the CQ slot's start | Si4732 tone | BK4829 tone |
|---|---|---|
| -30 s (still cooling from a CQ 60 s earlier) | 1061 Hz, falling about 0.5 Hz/s | 1043 Hz (Si4732 before the switch) |
| +16 s | 1053 Hz | 988.1 Hz |
| +20 s | 1063 Hz | |
| +25 s | 1075 Hz | 987.4 Hz |
| +35 s | 1083 Hz (peak) | 987.4 Hz |
| +60 s | 1070 Hz | 987.7 Hz |
| +90 s | 1051 Hz | 987.8 Hz |

- Si4732: +30 Hz (about 1.1 ppm) within about 20 s of the end of the transmission, about 2 Hz/s at its fastest, which
  is right in the slot after the CQ. Over a 12.6 s FT8 message that is 4 tone spacings. The tone moves in steps of
  4-9 Hz on top of the smooth change.
- BK4829: 0.7 Hz over 70 s.
- Direction and lag fit heating: a 32.768 kHz tuning-fork crystal runs slower when warmer, which moves the receiver's
  oscillator down and the audio tone up. The Si4732 clock comes only from that crystal.
- Even without a transmission in the same slot the Si4732 drifts 0.4-0.5 Hz/s for over a minute after one. That also
  lowers the reported SNR (Si4732 reported -6 to -8 dB for files at 0 and +12 dB, the BK4829 -1 and +7 dB).

## Pilot from the BK4829 without the PA (tried 2026-12-11)

Test build: console `pilot on [ref Hz]`. Chip 1 keyed (stage B1, no PA, Si4732 path) at dial+2750 Hz for about
1.5 s every 3.5 s (txleak limits: key at most 2 s, then at least as long off). The tone was measured and the BFO
trimmed (`si_bfo_trim`), with a drift rate from the last two measurements.

- Heard only with nothing else on the input: about 12 dB over the window's mean per 80 ms row, found at 2761-2765 Hz.
- With the HackRF connected and sending (a carrier, generator gain 0 or 14: noise 33-43 dB), the pilot was not
  found at all: random frequencies, peak 3-6 dB over the window's median.
- It does not stay at its frequency: slots with the pilot on show no narrow line at 2750 Hz but the whole audio band
  changes by 2-5 dB (most at the low and high edges). The keying itself spreads over the band: it would cover
  stations, exactly what the pilot must not do.

Result: as built, not usable. A stronger pilot needs the PA path (relay switching, a real emission) or keying
ramps; neither was tried.

## Drift taken out in the decoder, segments (2026-12-11; now *Drift fix: line*)

The first method, kept as `set drift line`. `src/apps/ft8/dedrift.c`, before the candidate search: the slot (blocks -4..88) in 8 segments of 10 blocks (1.6 s);
each segment's mean spectrum on the 3.125 Hz plane, minus its moving average (33 bins), cross-correlated with the
middle segment over +-12 bins; a straight line through the segments that correlate (normalised peak >= 0.25); if it
moves either end of the slot by 2 bins (6.25 Hz) or more, every block is moved back by the line, in whole 3.125 Hz
bins, and the 6.25 Hz plane is rebuilt from it (the larger of each pair). The middle of the slot stays put. RAM
about 11 KB. Console `set drift line` (this method), the S line shows `drift <0.1 Hz/s>/<blocks moved>/<ms>`.

Host bench (the firmware's waterfall and decoder; 10 signals per file, 6 files per point, % decoded):

| Corpus | -16 dB | -12 dB | -8 dB | -4 dB | 0 dB |
|---|---|---|---|---|---|
| no drift, off | 98 | 100 | 100 | 100 | 100 |
| no drift, on | 98 | 100 | 100 | 100 | 100 |
| drift as after our CQ (measured curve), off | 0 | 0 | 0 | 0 | 0 |
| the same, on | 47-67 | 98 | 100 | 100 | 100 |
| -2 Hz/s straight, off | 0 | 0 | 0 | 0 | 0 |
| the same, on | 68-85 | 100 | 100 | 100 | 100 |

No false decodes. Without a drift the estimate leans 0.2-0.7 Hz/s, hence the 2-bin threshold; a quadratic fit and
segments of 16 x 5 or 13 x 6 blocks were worse.

On the radio (variant C set-up, CQ before the slot, 2 slots per point):

| | +12 dB | 0 dB | -12 dB |
|---|---|---|---|
| Si4732 after our CQ, before | 0/20 | 0/20 | |
| Si4732 after our CQ, drift on | 16/20 | 10/20 | 4/20 |
| Si4732 without a CQ before | 20/20 | 20/20 | 6/20 |

Measured drift in the slots after the CQ: 1.1-2.0 Hz/s; without a CQ 0.1-0.3 (nothing moved). What is left: the drift
is not straight (fast at the start, slower later), and those slots use the whole 1.3 s decode budget.

## Drift taken out from the Costas arrays (the default, *Drift fix: Costas*)

Every FT8 message carries the same 7-symbol Costas array three times (symbols 0, 36 and 72). The Si4732 moves every
station in the slot together, so one hypothesis serves them all: the tones at the first array are `a0` fine bins
(3.125 Hz) off the tones at the middle array, the tones at the last array `a2`. For each hypothesis the three
arrays' sync scores are added with those offsets over every start time (-0.96..+2.88 s) and frequency, and the
hypothesis with the most sync wins: first a straight line (`a2 = -a0`, +-8 bins, 25 Hz, about 4 Hz/s), then `a0`
and `a2` on their own within +-2 bins of it (a bend). It must beat "no drift" by 4 %. Every block is then moved back
along the parabola through the three points, in whole fine bins, and the 6.25 Hz plane is rebuilt. Console
`set drift costas`; the S line shows `drift <0.1 Hz/s>/<blocks moved>/<ms>`.

It takes 93-150 ms per slot on the radio (the line method: 102-129 ms before both were made faster).

## Decoding after our CQ: what is left (2026-12-11)

Set-up as above (variant C, 10 signals per slot, SNR mixed +12 / 0 / -12 dB, 3 / 4 / 3 signals), decode budget
1300 ms. Q: no transmission before the slot; S: our CQ in the slot before. Session 1: 10 slots of each, session 2: 8.

| Session | Q +12 | Q 0 | Q -12 | Q all | S +12 | S 0 | S -12 | S all |
|---|---|---|---|---|---|---|---|---|
| 1 (Costas, no half-tone retry) | 87 % | 85 % | 87 % | 86 % | 63 % | 90 % | 50 % | 70 % |
| 2 (with the half-tone retry) | 96 % | 91 % | 88 % | 91 % | 83 % | 84 % | 38 % | 70 % |

Two different losses:

- **Weak stations** (-12 dB) after the CQ: what remains after the drift fix is about +-1 fine bin (3 Hz) over the
  slot, and the dedrift moves blocks only in whole bins. The weak signals do not survive that. Fixed since
  (2026-12-12) by measuring the residual on the decoded stations' tones and moving blocks by fractions of a bin:
  [drift-from-decodes.md](drift-from-decodes.md), S slots 80 % -> 96 % on the radio, -12 dB 55 % -> 85 %.
- **Strong stations** (+12 dB) that fail have the best sync scores in the slot, but LDPC ends with 4-5 errors: the
  tones tie. Waterfall dumps (`wf4 2`, drift fix off, no subtraction) show why. Around a +12 dB tone the radio's
  waterfall falls off only slowly. A synthetic signal on the host, at the same SNR, falls off much faster:

  | Level above the median (dB) | Peak | +-1 tone | +-2 tones |
  |---|---|---|---|
  | Radio, +12 dB | 33 | 29 | 21 |
  | Synthetic, +12 dB | 40 | 25 | 10 |

  The neighbouring tone is only about 4 dB down. The waterfall's 4-bit levels are 8-16 dB apart above about
  30 dB, so peak and neighbour often store the same level. The radio puts every +12 dB peak at about 33 dB, which is
  level 12. The HackRF's samples do not clip (peak 79.5 of 127).
  Since 0.9.5 the waterfall has 6 bits (1-2 dB steps): +12 dB stations after our CQ 79 % -> 91 % on the radio
  ([waterfall-6bit.md](waterfall-6bit.md)).

Receiver settings tried, Q slots, the same signals:

| Setting | +12 dB | 0 dB | -12 dB | Skirts |
|---|---|---|---|---|
| A: AGC and AVC on (the default) | 9/9 | 12/12 | 8/9 | wide |
| B: AVC off, the gain set per slot | | | 0/12 | narrower |
| AVC off at a fixed volume (28 or 44) | | | 0/9 | |
| HackRF 10 dB lower | as A | | | |
| Si4732 volume lower | | | fewer | slightly narrower |

With AVC off every station loses about 10 dB of SNR, so AVC stays on. The skirts may partly be the Si4732's own
FM wander: about 4-5 Hz rms at a 5-8 Hz rate, seen on a steady carrier.

**Half-tone retry** (in the firmware, console `dectune ... side`, default 2): when LDPC fails, the candidate is
read again with each tone taken as 2 x its own bin plus the two bins half a tone either side, divided by 4, and
LDPC runs once more (OSD still uses the first reading). Host bench:

| Corpus | Before | With the retry |
|---|---|---|
| Radio dumps after the CQ | 136 | 142 |
| Dense corpus | 534 (71.2 %) | 551 (73.5 %) |
| Edge -18 / -17 dB | 79 / 97 % | 81 / 99 % |

It made no false decodes and needed 60 % more LDPC calls. Using that reading for every candidate, rather than only
for a retry, lost weak signals (-19 dB: 31 % to 21 %).

**Tone tracking** was tried too and is not built (`FT8DEC_TRACK` in `ft8dec.c`). It read each data symbol on the
grid shifted by -1, 0 or +1 fine bin, whichever had the strongest tones over the symbols around it. On radio dumps
it decoded fewer messages (136 to about 129).

## Decoder time (2026-12-11)

These times were measured on the radio with the console's `P` line (DWT cycle counter), budget raised to 8 s, 10
stations per slot:

| | Start of the day | Sync gate + LDPC early stop | + repeats skipped, faster dedrift | + half-tone retry |
|---|---|---|---|---|
| Q slot | about 2000 ms | 870-1080 ms | 536-714 ms | 746-892 ms |
| S slot (after our CQ) | about 2400 ms | 1084-1322 ms | 712-937 ms | 886-977 ms |

What each change does:

- **Sync gate:** a candidate needs more than 6 of its 21 Costas symbols right (hard decision), as in WSJT-X.
- **LDPC early stop:** a candidate that does not converge is dropped after 10 iterations.
- **Repeats skipped:** the search after subtracting the decoded signals no longer retries a position the first
  pass already tried, unless a subtracted signal is within 18 fine bins. On the radio this gave 65/70 against 66/70
  decoded, and on the host corpora nothing was lost.
- **Faster dedrift:** the waterfall is unpacked a byte at a time, with the same result (212 files, bit-exact).
- **Priority:** the decoder task now runs above the UI.

The search after subtraction runs only if the first two passes left at least 250 ms of the 1300 ms budget (was 500
ms).

## What could fix it

1. Pilot (tried, see above; not usable as is): during receive, the BK4829 (no PA) sends a weak steady carrier at
   the edge of the audio band
   (e.g. dial+2750 Hz); its oscillator is stable, so the pilot's audio frequency tracks the Si4732's drift. Then move
   the Si4732's BFO, or correct in the decoder. To check: leakage level without the PA, relay position,
   the pilot hiding a station.
2. Drift search in the decoder: done for the whole slot at once (Costas arrays, above), then refined below one
   3.125 Hz bin from the decoded stations ([drift-from-decodes.md](drift-from-decodes.md)). Done.
3. A heat model from our own TX duty: fragile.
