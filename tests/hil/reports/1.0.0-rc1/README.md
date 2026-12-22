<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# HIL reports: 1.0.0-rc1

Hardware-in-the-loop runs of `tests/hil/hil.py` on a real RT-950 Pro, 2026-12-22. A HackRF transmits the test
signals and listens to the radio's transmissions through at least 60 dB of attenuators. Every transmission is at
High power. The MCU temperature sensor's reading (mV) is logged before and after each test. What each cell checks:
[MATRIX.md](../../MATRIX.md).

| Run | Build | Result |
|---|---|---|
| [full-7639f61.md](full-7639f61.md) | 1.0.0-rc1-7639f61 | PASS 58, FAIL 1, ERROR 1, SKIP 4 (WSPR, off) |
| [rerun-7639f61.md](rerun-7639f61.md) | 1.0.0-rc1-7639f61 | PASS 3: the two that failed, and `new_settings` |
| [quick-554600c.md](quick-554600c.md) | 1.0.0-rc1-554600c | PASS 35 |

The full run's failure and error were in the tests, not the firmware. `custom_freqs` still expected Custom 1 to be
uncleared (this version allows clearing it). `app_state` gave `band` 3 s while FT4's start calibration takes longer.
Both tests were fixed and passed on the rerun.

554600c differs from 7639f61 only in where code sits in flash (the linker script: more code in the part with wait
states) and in the tests. The quick suite was run on it. The release's firmware is built by CI from the same sources.
