<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Web page tests

`workbench_test.js` runs the Workbench page (`docs/workbench.html` with its scripts, unchanged) in jsdom against a
radio on its console cable: only the serial port is replaced, by `bridge.py`. It goes through every tab: reads all
settings, changes four and sets them back, checks that a value the radio refuses is shown, writes and deletes an FM
memory (10 m memory 16, only when it is empty), downloads the CSV, and adds, edits and deletes a QSO. The radio ends
as it was. Run it after a change to the Workbench or to the console commands it uses (`get`, `set`, `fm`,
`fm mem`, `log`); like the HIL tests, against the flashed build.

Needs Node.js 20 or newer and Python 3 with pyserial.

    npm install --prefix tests/web
    node tests/web/workbench_test.js /dev/ttyUSB0

Each check prints `ok` or `FAIL`; the exit code is 0 when all passed.
