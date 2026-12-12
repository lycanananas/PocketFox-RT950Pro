<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Residual drift from the decoded signals

## Why

After our own transmission the Si4732's oscillator drifts (see
[si4732-drift-after-tx.md](si4732-drift-after-tx.md)). The decoder first estimates that drift from the Costas
arrays of the whole slot (`dedrift()` in `src/apps/ft8/dedrift.c`) and moves the waterfall's blocks back by whole
3.125 Hz bins. On 6-bit waterfalls recorded on the radio ([waterfall-6bit.md](waterfall-6bit.md)) the host replica
still lost 23 of 180 decodes in such slots ("S" slots: our CQ in the slot before), and 5 of 180 in slots without a
transmission before them ("Q"). The lost ones were mostly -12 dB stations. In one slot the estimate picked a bend
that won by only 0.7 % over the straight line and 3 of 10 stations decoded; with the line forced, 9 of 10.

## What it does

`dedrift_refine()` runs before the second search (pass 2), while the signals decoded in passes 0 and 1 are still in
the waterfall:

1. For each decoded signal the tone sequence is known (`ft8_encode` of its payload). At every symbol it reads the
   3.125 Hz bins within +-3 of where the candidate puts the tone, takes the highest within +-2, and fits a parabola
   through it and its neighbours (levels are logarithmic). A peak must be about 6 dB over the median; its weight
   is its height, capped.
2. Each signal's weighted mean offset is taken off (its own place on the grid), so only the change over time is
   left.
3. The offsets of all signals are averaged per block (one symbol), over +-1 block, and held at the nearest measured
   block where too little was seen.
4. Every block is moved by that offset, fractions included: the new level is interpolated between the two nearest
   bins and stored back as the nearest 6-bit code.

Then the decoded signals are subtracted (as before) and the search runs again. Pass 0's failed candidates are not
skipped in pass 2 when blocks moved: they see a different waterfall.

It costs no RAM (the work arrays sit in the decoder's scratch area, free between the passes) and about 1.5 KB of
flash. On the host it takes 0.2-0.3 ms a slot against 2-3 ms for the two candidate searches; on the radio that
suggested 20-35 ms; on the radio it is 13-53 ms, median 35 ms (the `P` console line: `resid <ms>/<blocks moved>`).

## Results (host replica, `bench6` in the bench, the same code as the firmware)

Radio waterfalls (`wf6` dumps, 18 S and 18 Q slots, 10 stations each at +12, 0 and -12 dB from a HackRF):

| | S: -12 / 0 / +12 dB | S total | Q total |
|---|---|---|---|
| Costas only | 38 / 68 / 51 | 157 / 180 | 175 / 180 |
| + residual, whole bins | 44 / 72 / 54 | 170 | 178 |
| + residual, fractions | 51 / 71 / 54 | 176 | 180 |
| + fractions, smoothing +-1 block | 52 / 72 / 54 | 178 | 180 |

Older 4-bit radio dumps (46 slots, read into 6-bit): 341 -> 375 decodes. Synthetic corpora: with transmitter-like
FM wander (`wtx`) 232 -> 262 of 300, the mixed one 268 -> 274, the others (weak edge, two at once, dense, strong,
no drift) equal or better, 0 false decodes in all of them and in 300 noise-only files.

Smoothing over +-1 block was better than 0, 2, 3, 4 or 7: what the Costas estimate leaves changes within a second,
not only slowly. Peak threshold, weight cap and leaving out symbols whose neighbours had a nearby tone made no
difference beyond one or two decodes.

## Results on the radio

Set-up as in [waterfall-6bit.md](waterfall-6bit.md): HackRF through an attenuator, 10 stations a slot at +12, 0 and
-12 dB, our CQ in the slot before each S slot. Two builds alternated
(flashed in turn, 4 sessions each, 8 Q and 8 S slots a session), counted from the full console log:

| | Q | S | S: +12 / 0 / -12 dB |
|---|---|---|---|
| 6-bit, Costas only | 304 / 320 (95 %) | 257 / 320 (80 %) | 93 / 90 / 55 % |
| + residual from the decodes | 315 / 320 (98 %) | 306 / 320 (96 %) | 100 / 100 / 85 % |

No false decodes in either. Sessions without it varied (S 72-84 %), with it they did not (94-98 %). Slot decode
time: median 775 -> 849 ms, the longest 1155 -> 1058 ms (budget 1300 ms; pass 2 decodes more, the residual itself
is 35 ms).

## Open

- A second round (measure again after pass 2's decodes) if the budget allows.
