<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# Keypad matrix: row recovery time

## Set-up

The keypad is a 4x4 matrix plus a ground row. The rows PC0-PC3 are open-drain outputs, driven low one at a time.
The rows have no pull-up of their own. The columns PD7-PD4 are inputs with the MCU's internal pull-up. Keys 1, 4,
7 and * short a column to ground, so they read with no row driven.

Measured on 2026-12-21 with the console test `kscan [seconds] [settle us]`. It prints the columns that read low
(bit 0 = PD7 .. bit 3 = PD4) with no row driven (`g`), with each row driven (`r`) and with all rows driven (`all`).
Then it gives the time after each row is released until the columns read as they did with no row driven (`rec`,
in us: a 1 us delay loop, so a little longer in real time). The last field is what the key scan reads from it.

## Results

- One key pressed shows in one row and one column only, for example 3: `r 0 1 0 0` (row PC1, column PD7); 1:
  `g 1`. The wiring and the key table are right.
- A released row with a key pressed on it comes back up in **5-8 us** (`rec`). Only the column's pull-up charges
  it, through the key. With nothing pressed it reads 0.
- The old scan waited a fixed 5 us after driving each row, and none after releasing it. The next row then still
  saw the previous row's key in the same column: 3 read as 2, 3 and Up, 6 as 5, 6 and Down, 0 as 0 and Right. All
  of them came in the same scan.

## Conclusion

After each row the scan now waits until the columns read as they did with no row driven (at most 100 us). The
driven row settles for 10 us before its columns are read. A scan where a line does not come back, or where two
rows show in one column (two keys in that column, or a ghost of three keys), is thrown away. With this, each of
the 20 keys gives exactly one press and one release, and long presses work. The HIL test `keys_idle` checks the
idle matrix (no line low, recovery at most 50 us).

## Open questions

- Two keys held in one column are not read at all. The radio's own keys never need that.
