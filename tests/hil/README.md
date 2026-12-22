<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Hardware-in-the-loop tests

`hil.py` drives a radio on its console cable (CH340, 115200) and a HackRF connected to the antenna socket through
attenuators (at least 60 dB, the first one rated for the radio's full power). The HackRF plays generated signals
(FT8, FT4, WSPR slots, carriers) and records what the radio sends; WSJT-X's `jt9` decodes the recordings.

What the tests cover, band by band and mode by mode: [MATRIX.md](MATRIX.md). `hil.py` holds the same tables
(`RX_ROWS`, `TX_ROWS`, `RX_MORE`, `TX_SAFETY`, `SYSTEM`): each cell names its tests and its suite, the suites are
made from them, and `report.md` starts with the tables, a result in every cell. A new test goes into its cell (the
runner refuses a test that is in no cell, except `--research` ones). Test names say the cell: `rx_ft8_10m`,
`tx_fm_2m`.

Needs: Python 3 with numpy, scipy, pyserial; `hackrf_transfer`; WSJT-X's `jt9`, `ft8code` (and `wsprd` to check new
WSPR files); `tools.sh` once (builds `ft4tones` and `wsprtones`).

    tests/hil/tools.sh
    python3 tests/hil/hil.py --dry --hackrf --tx --atten-db 60 --suite full   # the runner on a fake radio (seconds)
    python3 tests/hil/hil.py --port /dev/ttyUSB0 --hackrf --tx --atten-db 60 --suite quick

| Option | |
| --- | --- |
| `--hackrf` | tests where the HackRF transmits to the radio |
| `--tx --atten-db 60` | tests where the radio transmits into the HackRF (refused below 60 dB) |
| `--suite quick` | the Q cells, after every change (FT8 / FT4 receive: 4 slots) |
| `--suite full` | every cell, before a merge to `dev` (8 slots; WSPR, 40 m, 70 cm, TOT, power, QSO) |
| `--research` | the Si4732 tuning measurements (`si_smooth`, `si_grid`) |
| `--only a,b` | some tests |
| `--update-baseline` | store this run's numbers in `baseline.json` (commit it with the change that moved them) |
| `--work DIR` | generated slots (`.cache`, up to 1 GB), `results/`, `tools/`; default `$HIL_WORK` or `build-hil` |

Flash the build under test first: `tools/pack.sh && python3 tools/flash.py /dev/ttyUSB0 build/pocketfox-rt950pro.btf`
(the build alone does not remake the `.btf`; the runner's warning about HEAD catches a stale one).

Every transmit test keys at High. With `--tx`, a radio without a callsign gets `SP9ABC` (and `JO90` without a
locator) for the run; both are cleared again at the end.

Rules the runner keeps: before each test TX off, FT8 running, Home; after it `halt`, and every setting compared with
the one before the test (a test that leaves one changed fails, and the value is set back). The MCU temperature is
logged before and after each test. The runner warns when the radio does not run the repository's HEAD.

`--dry` uses `hilfake.py` (a model of the console, the HackRF and a fake clock): it checks the tests' own logic, not
the radio. Tests that need a recording end as TODO there.

Results: `<work>/results/<date>/<time>/report.md`, `results.json`, `console.log` (every console line).
The reports of the runs behind each release are published in `tests/hil/reports/<version>/` (report.md only; the
console log stays local).
