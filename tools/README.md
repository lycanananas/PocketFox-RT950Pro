<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->

# Command-line tools

Everything the [Install](https://lycanananas.github.io/PocketFoxFT8-RT950Pro/install.html) and
[Workbench](https://lycanananas.github.io/PocketFoxFT8-RT950Pro/workbench.html) pages do can be done from a terminal,
without a browser and without internet access once you have the files.

You need Python 3 and pyserial (`pip install pyserial`), and the radio's programming cable. On Linux the cable
usually shows up as `/dev/ttyUSB0` (you may need to be in the `dialout` or `uucp` group), on macOS as
`/dev/cu.usbserial-*`, on Windows as `COM3` or similar. All tools talk at 115200 baud.

## 1. Get the firmware

Download `pocketfoxft8-rt950pro-<version>.btf` from the
[latest release](https://github.com/lycanananas/PocketFoxFT8-RT950Pro/releases/latest), and check it against the
`SHA256SUMS` file of the same release:

    sha256sum -c SHA256SUMS --ignore-missing

Or build it yourself: see [Building](../README.md#building).

## 2. Back up the factory data

    tools/backup.py /dev/ttyUSB0            # calibration area (4 KB at 0xF000), a few seconds
    tools/backup.py /dev/ttyUSB0 --all      # the whole 4 MB SPI flash, about 9 minutes

The radio keeps its factory calibration (transmit power, frequency trim, tone levels) in its SPI flash. PocketFoxFT8
only reads it, but a copy lets you or a service shop restore the radio if anything ever overwrites it. You get a
`.bin` file and a `.txt` with its CRC-32 and SHA-256.

This needs PocketFoxFT8 running. On a radio with the original firmware, install first and back up right after: the
install does not touch the SPI flash.

## 3. Install or update

    tools/flash.py /dev/ttyUSB0 pocketfoxft8-rt950pro-<version>.btf

The tool asks PocketFoxFT8 to restart into the radio's bootloader. If the radio runs other firmware, turn it off and
on when the tool says it is waiting for the bootloader, because the bootloader listens for a moment at every power-on. The install
takes about 15 seconds. Settings and the QSO log are kept.

Keep the cable connected until it says the radio restarted. If it stops halfway, the radio stays in its bootloader
(the screen stays dark): run the same command again. The bootloader and the factory calibration are never touched.

## 4. Download the QSO log

    tools/getlog.py /dev/ttyUSB0 mylog.adi

Writes an ADIF file for your logging program (default name `pocketfox-<time>.adi`).

## 5. Settings and the console

The firmware has a text console on the same cable. Open it with any serial terminal, for example:

    picocom -b 115200 --omap crlf /dev/ttyUSB0      # Linux
    python3 -m serial.tools.miniterm /dev/ttyUSB0 115200

Type `help` for the full list. The usual ones:

| Command | What it does |
|---|---|
| `get` | show all settings and the firmware version |
| `set call SP9ABC` | your callsign; `help` lists the other names (`grid`, `power`, `txhz`, `cq`, ...) |
| `band 10m` | change band (`17m`, `15m`, `12m`, `10m`, or `custom <kHz>`) |
| `save` | store the settings (nothing is kept until you save) |
| `time <ms>` | set the clock (UTC, milliseconds since 1970; `date +%s%3N` prints it) |
| `info` | battery, power table, calibration |
| `log adif` | print the QSO log as ADIF |
| `tune on` / `tune off` | steady tune signal, 30 s at most |

## Other files here

| File | Purpose |
|---|---|
| `pack.py`, `pack.sh` | turn a built `.bin` into a `.btf` for the bootloader (done by the build) |
| `gen_ssb_patch.py` | generate the receiver's SSB patch from the public PU2CLR library (see [Building](../README.md#building)) |
| `gen_logo.py`, `logo.txt` | the logo: edit `logo.txt`, run the script, get `src/logo.c` and `docs/img/logo.png` |
| `gen_font.py` | the 8x16 display font, rendered from Noto Sans Mono |
