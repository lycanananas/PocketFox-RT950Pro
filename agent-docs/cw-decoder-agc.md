<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# CW decoder and the receiver's gain after a pause

## What was wrong

The HIL test `rx_cw_decode_10m` plays "CQ CQ DE DL1ABC DL1ABC K" at 20 WPM from the HackRF (60 dB of attenuators,
10 m, CW app, 500 Hz filter, chip AGC and AVC). On 2026-12-21 the radio read it in every run as
"FQ CQ DE SL1ABC SL1ABC K" or "FQ CQ DE SL1ABC DL1ABC K". The first C (`-.-.`) became F (`..-.`), and the D
(`-..`) after the word gap became S (`...`). In both cases the first dah after a pause was read as a dit.

## How it was measured

Console `cw trace` lists the decoder's last marks and spaces: their length in 10 ms blocks and the loudest block
over the noise estimate. `cw blocks` lists the last 512 blocks: tone power and threshold (absolute dB), and
whether the key is down. Both are test aids (src/apps/cw/cwdec.c, `cwdec_trace`, `cwdec_blocks`).

- Before the bad D: the space read 51 blocks (a word gap is 42) and the dah 9 blocks (a dah is 18). The level over
  the noise fell from about 36 dB before the gap to 17-18 dB after it, then came back over about 3 s. During the
  gap the noise estimate followed the receiver's noise up (the gain rises in the quiet). The threshold sat halfway
  in dB between the signal and the noise, so it was then too high for the start of the next mark.
- At the start of the message, after 1 s of quiet, the tone at the decoder rises over 5-12 blocks (0, 2, 4, then
  12 dB over the noise) while the noise drops 4-6 dB. That is the receiver's gain moving when the signal appears
  (AGC / AVC), not the decoder. The HackRF's own carrier starts cleanly (5 ms edges).

## The change

The threshold is now never more than 10 dB over the noise (it was the geometric mean of signal and noise, up to
about 20 dB over the noise for a strong signal). Noise alone almost never passes 10 dB in a 10 ms block (power
of noise in a Goertzel bin is exponential: e^-10 per block). Result on the radio: the D after the gap read right
in 3 of 3 runs ("CQ DE DL1ABC DL1ABC K"). Host test `tests/cwdec_test.c` has a case with the noise lifted 20 dB
after each gap (a guard only: it passes with the old threshold too; the change was checked on the radio).

## Still open

- The first character after a long quiet (1 s) can still lose its first dah ("FQ" for "CQ"): the tone rises
  over up to about 120 ms at the receiver's output. Tried without success, each a single run: Si4732 property
  0x3302 (soft mute) 0, 0x3705 (IF AGC release) 0x14, AVC off (SSB_MODE 0x8004), AGC held at index 0 with volume
  34 or 46. With AVC off the audio was too quiet or clipped for the decoder. Some runs of each try decoded
  nothing at all, without a change as well: the first HackRF playback after a pause is sometimes empty. So these
  tries do not prove much.
- A real station's first character after a pause is affected the same way.

## AVC off in CW: tried and dropped (2026-12-21)

With AVC off (SSB_MODE 0x8004) and the chip's AGC on, the tone at the decoder stayed at 78-79 dB (volume 44) for
HackRF amplitudes 5, 20 and 60, while the noise between the marks fell as the signal grew (pct10 64, 61, 50 dB):
the chip's audio clips before RX_VOLUME, so volume cannot fix it. On the waterfall that is splatter around every
signal. AVC stays on in CW. Same play with AVC on: tone 74-77 dB, noise 28-37 dB, "FQ CQ DE DL1ABC DL1ABC K".
Also tried with AVC on, no change to the text (3 runs each): 0x3705 (IF AGC release) 0x14 and 0xFF, 0x3302 (soft
mute) 0. 0x3706 is refused by the chip.

The decoder's threshold now has a floor as well: at least 5x the noise (keyed at 8x, 9 dB), at most 10x. Before,
a signal whose level was not learned yet had to be 12 dB over the noise; a weak tone under it was counted into the
noise and lifted the threshold over itself. The noise estimate counts a block 6 dB over it at a lower rate (0.02
instead of 0.05) for the same reason.
