<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Decoder waterfall: 6 bits instead of 4

Up to 0.9.4 the decoder's waterfall stored each value in 4 bits. From 0.9.5 it stores 6. Measured 2026-12-11/12,
branch `feature/wf-6bit`.

## Why

After our own transmission the Si4732 drifts, and the drift fix ([si4732-drift-after-tx.md](si4732-drift-after-tx.md))
takes it out in whole 3.125 Hz bins. Even so, strong stations (+12 dB) were lost in the slot after our CQ, although
their sync scores were the best in the slot: LDPC ended with 4-5 errors because neighbouring tones tied. With AVC on,
the Si4732's receive audio has wide skirts. Around a +12 dB tone the neighbouring tone is only about 4 dB down.
The 4-bit companding had steps of 8-16 dB above about 30 dB, so the peak and its neighbour often got the same
value.

## Synthetic signals with the radio's skirts

Dumps from the radio are already 4-bit, so they cannot show what 6 bits would give. The host bench (a replica of
`rx.c`'s waterfall, built against the repository's decoder and drift fix) therefore got a new kind of synthetic
slot. The whole audio, signals and noise, is frequency-modulated by band-limited Gaussian noise. This models the
wander of the Si4732's oscillator, measured on a steady carrier at about 4-5 Hz rms with a rate of 5-8 Hz.

Mean level around a tone of a +12 dB signal, in dB above the row median, on the unquantized 3.125 Hz waterfall:

| | Peak | +-1 tone | +-2 tones |
|---|---|---|---|
| Radio (4-bit dumps) | 33 | 29 | 21 |
| Synthetic, clean | 38 | 26 | 12 |
| Synthetic, wander 4.5 Hz rms at 5-8 Hz | 36.5 | 30 | 21 |

With the wander, the synthetic signal falls off about as slowly as the radio's. Corpora (10 signals per file,
30 files):

- `wmix`: wander 4.5 Hz rms (5-8 Hz), SNR +12 / 0 / -12 dB mixed;
- `wtx`: the same plus the drift measured after our CQ (+27 Hz over the slot), the S slots' case;
- `wstr`: wander, +12 / +20 / +30 dB (20 files).

## Levels

64 values over the block's floor (median - 4 dB): 1 dB steps up to 40 dB, then 2 dB steps up to 87 dB (the 4-bit
top was 76 dB). Others tried on the bench were about as good: 0.5 dB steps to 12 dB, then 1.5 dB (top 70.5 dB);
1.5 dB steps throughout (94 dB); 1 dB to 30 dB, then 2 dB. The values are a formula (`quant6()` in
`src/apps/ft8/rx.c`), not a search.

With finer levels the sync scores on noise come out higher, so twice as many noise candidates passed the minimum
score of 6. The minimum is now 7: as sensitive as 6 was with 4 bits, with fewer LDPC runs.

## Host bench (% decoded; drift fix on, decoder settings as on the radio)

| Corpus | 4-bit | 6-bit |
|---|---|---|
| `wmix` +12 / 0 / -12 dB | 94 / 94 / 75 | 98 / 97 / 75 |
| `wtx` +12 / 0 / -12 dB | 73 / 83 / 47 | 93 / 85 / 53 |
| `wstr` +12 / +20 / +30 dB | 88 / 86 / 88 | 99 / 97 / 99 |
| `strong` (no wander, +4 to +38 dB) | 297 of 360 | 328 |
| `dense` (busy band) | 551 of 750 | 550 |
| `edge` -20 / -19 / -18 / -17 dB | 8 / 31 / 81 / 99 | 9 / 36 / 81 / 100 |
| `c2` (-20 / -18 dB) | 19 / 83 | 21 / 83 |
| Noise only, 300 files | 0 false | 0 false |
| Radio dumps (4-bit, read as 6-bit) | 346 of 460 | 341 |

No false decodes anywhere. On the old 4-bit radio dumps the levels can only be translated; the 5 decodes lost there
were marginal LDPC cases (two strong signals of one slot after our CQ went from 0 to 5 errors with values moved by
0.5 dB).

The half-tone retry stays: without it `dense` drops to 541. Tone tracking (`FT8DEC_TRACK`) with 6 bits: +2 and +3
decodes on `wtx` and `wmix`, but -30 on `edge` (weak signals); it stays off.

## RAM and time

- One 6-bit plane of 3.125 Hz bins, 4 values in 3 bytes: 1347 bytes per block, 101 blocks. 68 blocks are in RAM2
  (where the 4-bit 3.125 Hz ring was), 33 in RAM1 (where the 4-bit 6.25 Hz ring was). 136 KB in all, the same as
  the two 4-bit planes.
- The 6.25 Hz plane the candidate search reads is no longer stored: it is the larger of each pair, read from the
  6-bit plane (`ft8dec.c`). The search unpacks the rows its sync needs into a cache (3 Costas arrays x 9 blocks;
  the next start time reuses 8 of each 9) and sums row bytes for four frequencies at a time (`UXTAB16` on the
  Cortex-M4). Same scores as before, bit for bit, checked on the host.
- The cache (13 KB) shares its memory with the drift fix, which runs before the search in the same task. RAM1 use is
  376 bytes lower than in 0.9.4, `.ram2` 904 bytes higher (the FreeRTOS heap keeps about 16 KB free).

On the radio (console `budget 8000`, `P` line, 10 stations per slot):

| | 4-bit (0.9.4) | 6-bit |
|---|---|---|
| Candidate search (both passes) | 192-206 ms | 149-154 ms |
| Q slot | 746-892 ms | 775-880 ms |
| S slot (after our CQ) | 886-977 ms | 812-903 ms |

## On the radio

Set-up as in [si4732-drift-after-tx.md](si4732-drift-after-tx.md): HackRF through 50 dB into the antenna socket,
28.074 MHz, 60 s cycles, 10 stations per slot (3 at +12, 4 at 0, 3 at -12 dB), decode budget 1300 ms. Q: no
transmission before the slot; S: our CQ (13 s, High) in the slot before. Five sessions of 8 + 8 slots per
firmware, the two firmwares alternating through one night (2026-12-11/12), the same radio and signals.

| | Q all | Q +12 / 0 / -12 dB | S all | S +12 / 0 / -12 dB |
|---|---|---|---|---|
| 4-bit (as 0.9.4) | 363/400, 91 % | 92 / 96 / 82 % | 288/400, 72 % | 79 / 88 / 44 % |
| 6-bit | 364/400, 91 % | 96 / 96 / 79 % | 317/400, 79 % | 91 / 91 / 52 % |

No decode that was not sent, in either. One session against another varies a lot (S: 51-85 % per session), so
only the totals mean something: strong stations after our CQ 95 -> 109 of 120, weak ones 53 -> 63, Q unchanged.

The counts are taken from the whole console log. The test script's own count missed decodes printed after its
window closed, mostly in Q slots (10 of 4-bit's, 21 of 6-bit's); the tables in
[si4732-drift-after-tx.md](si4732-drift-after-tx.md) were counted that way and may be a little low.

Waterfall dumps taken on the radio (`wf6`, drift fix and subtraction off, 6 + 6 slots) decode on the host exactly as
on the radio with the same settings (bit for bit). With the drift fix and subtraction the host decodes 59/60 of the Q
slots and 47/60 of the S slots. In the S slots every +12 dB station lost is in one slot, where the Costas drift
estimate picked a bend (1.90 Hz/s) that beat the straight line (2.49 Hz/s) by under 1 %; with the line, that slot
decodes 9/10 instead of 3/10. What is left after our CQ is now mostly the drift estimate, not the waterfall; the
residual measured on the decoded stations takes most of it out ([drift-from-decodes.md](drift-from-decodes.md)).

## Tools

Console `wf6` (was `wf4 [2]`): the last slot's stored waterfall, `DUMP6 <blocks> <bytes> <values> <64 levels>`,
then the floors and the blocks (6 bits a value, 4 values in 3 bytes, little-endian).
