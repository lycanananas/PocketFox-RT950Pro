<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Host tests

`tests/run.sh` builds and runs every `tests/<name>_test.c` on the PC with gcc, against `src/*/<name>.c`, with the
address and undefined-behaviour sanitizers. CI runs it on every push. It needs ft8_lib from `tools/fetch_deps.sh`
(`../ref` or `.deps`).

| Test | What it checks |
| --- | --- |
| `app` | the settings page: every older layout read, damaged pages refused, values mended, saves; locators; dates |
| `apps` | the Home grid: every app in one cell, the order |
| `bandplan` | band limits, TX allowed only inside the amateur bands of the region, never CB |
| `sivfo` | the Si4732 smooth tuning: chip kHz on a fixed grid, the BFO window, retunes per MHz |
| `ftxmsg` | message encoding: the 79 tones of 22 messages against WSJT-X's (five pinned where PocketFox sends other bits that decode to the same text) |
| `rx` | the FT8 receiver, `rx.c` as it is, on made-up slots (below) |
| `qso` | the QSO sequencer and the QSO log on an emulated flash (below) |
| `rx4` | the FT4 receiver, `rx.c` in its FT4 mode, on made-up 7.5 s slots (baseline `rx4_baseline.txt`) |
| `cwkey` | the CW keyer: PARIS timing, gaps, weight, prosigns |
| `hfrx` | the HF receiver: bands, steps, tuning |
| `wsprcode` | WSPR coding: encoder, Fano decoder, unpacking (types 1-3), the call hash |
| `wsprrx` | the WSPR receiver on 2-minute periods down to -26 dB: frequency, DT, SNR |
| `cwdec` | the CW decoder: keyed text at several speeds and levels read back |
| `fmtone` | FM sub-tones: CTCSS and DCS codes, the FM bands and steps |
| `qlogfmt` | QSO log formats: modes, reports, ADIF lines, QSOs entered by hand |
| `textedit` | typing text: letters as on a phone, cursor, delete, fixed layouts |

On the radio: `tests/hil` (hardware-in-the-loop, README there).

## rx: the receiver

`rx.c` runs with its two tasks on host stand-ins (`tests/host/`): FreeRTOS on pthreads, the ADC stream from a
buffer, a clock that moves only when the audio task takes the next 40 ms. A decode runs at a frozen clock, so the
decodes are the same on every PC. The slots are FT8 signals (GFSK, as WSJT-X sends them) in white noise from a fixed
seed, rounded to the ADC's 12 bits: mixed levels, noise only, a common drift of 12 Hz in a slot, a strong
neighbour, a crowded slot, overlapping pairs, weak messages to us (a-priori decoding), and 80 weak signals at -18
and -19 dB, where a small loss of sensitivity shows.

It fails on any false decode, on a signal down to -16 dB not decoded or reported at the wrong frequency, time or
SNR, and on any message in `rx_baseline.txt` not decoded again. More decodes are reported; after a change that
decodes more, write the new baseline and commit it with the change:

    UPDATE=1 build-sim/tests/rx

`VERBOSE=1 build-sim/tests/rx` prints the receiver's console log (the `D` and `S` lines).

## qso: the sequencer and the log

Scripted slots: answering a CQ to the end, calling CQ with two callers, RR73 sent twice without a 73, a station
that stops answering, a 73 heard after the end (logged once), a non-standard call, the TX timeout, a refused and a
late transmission. The log runs on the MCU flash emulated at its own address: the ring of 15 sectors wrapping round,
a deleted record, the log found again after a restart. A flash write outside the pages the firmware may use stops
the test.
