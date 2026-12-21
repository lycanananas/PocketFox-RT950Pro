<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Technical findings

Measured facts about the RT-950 Pro hardware and this firmware, written down as we find them.

| Topic | File |
|---|---|
| BK4829 as an HF receiver (DSB, not SSB) | [bk4829-receiver.md](bk4829-receiver.md) |
| The BK4829 transmitter on 2 m and 70 cm: harmonics and nearby lines | [vhf-uhf-tx-spectrum.md](vhf-uhf-tx-spectrum.md) |
| Keypad matrix: row recovery time (one key read as a whole column) | [keypad-scan.md](keypad-scan.md) |
| 224 KB RAM (EOPB0) on the RT-950 Pro | [ram-224k.md](ram-224k.md) |
| Decoder at 3.125 Hz: search coarse, decode fine | [decoder-3125hz.md](decoder-3125hz.md) |
| Decoder waterfall: 6 bits instead of 4 | [waterfall-6bit.md](waterfall-6bit.md) |
| Residual drift from the decoded signals | [drift-from-decodes.md](drift-from-decodes.md) |
| Si4732 calibration: kHz steps and the BFO | [si4732-calibration.md](si4732-calibration.md) |
| Si4732 chain: strong signals near the window vs the ADC's range | [si4732-dynamic-range.md](si4732-dynamic-range.md) |
| Si4732 gain: AGC, AVC and volume | [si4732-agc.md](si4732-agc.md) |
| Si4732 drift after our own transmission | [si4732-drift-after-tx.md](si4732-drift-after-tx.md) |
| Si4732: the frequency error of each tuned kHz (a grid) | [si4732-khz-grid.md](si4732-khz-grid.md) |
| Si4732 SSB audio filters (CW receive) | [si4732-ssb-filters.md](si4732-ssb-filters.md) |
| CW decoder and the receiver's gain after a pause | [cw-decoder-agc.md](cw-decoder-agc.md) |
