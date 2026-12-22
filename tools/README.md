<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->

# Command-line tools

Everything the [Install](https://lycanananas.github.io/PocketFox-RT950Pro/install.html) and
[Workbench](https://lycanananas.github.io/PocketFox-RT950Pro/workbench.html) pages do can be done from a terminal,
without a browser and without internet access once you have the files.

You need Python 3 and pyserial (`pip install pyserial`), and the radio's programming cable. On Linux the cable
usually shows up as `/dev/ttyUSB0` (you may need to be in the `dialout` or `uucp` group), on macOS as
`/dev/cu.usbserial-*`, on Windows as `COM3` or similar. All tools talk at 115200 baud.

## 1. Get the firmware

Download `pocketfox-rt950pro-<version>.btf` from the
[latest release](https://github.com/lycanananas/PocketFox-RT950Pro/releases/latest), and check it against the
`SHA256SUMS` file of the same release:

    sha256sum -c SHA256SUMS --ignore-missing

Or build it yourself: see [Building](../README.md#building).

The firmware file has no SSB patch: the receiver chip needs Silicon Labs' SSB patch to receive FT8, and it is not
part of PocketFox. `tools/flash.py` adds it while installing: from the PU2CLR library (the version PocketFox is
tested with, checked by SHA-256), downloaded once and kept in `~/.cache/pocketfox`.

**Installing on a computer without internet:** on any computer with internet, run

    tools/ssbpatch.py fetch ssb-patch.bin

and copy `ssb-patch.bin` with the firmware file and this `tools/` folder. A `patch_init.h` from the PU2CLR library
works as well.

## 2. Back up the factory data

    tools/backup.py /dev/ttyUSB0            # calibration area (4 KB at 0xF000), a few seconds
    tools/backup.py /dev/ttyUSB0 --all      # the whole 4 MB SPI flash, about 9 minutes

The radio keeps its factory calibration (transmit power, frequency trim, tone levels) in its SPI flash. PocketFox
only reads it, but a copy lets you or a service shop restore the radio if anything ever overwrites it. You get a
`.bin` file and a `.txt` with its CRC-32 and SHA-256.

**Keep the backup safe:** copy both files somewhere other than this computer too (a USB stick, cloud storage). The
calibration belongs to your radio alone: another radio's file will not do, and it cannot be downloaded anywhere.

This needs PocketFox running. On a radio with the original firmware, install first and back up right after: the
install does not touch the SPI flash.

## 3. Install or update

    tools/flash.py /dev/ttyUSB0 pocketfox-rt950pro-<version>.btf                     # patch from the cache or PU2CLR
    tools/flash.py /dev/ttyUSB0 pocketfox-rt950pro-<version>.btf --ssb ssb-patch.bin  # offline

The tool asks PocketFox to restart into the radio's bootloader. If the radio runs other firmware, turn it off and
on when the tool says it is waiting for the bootloader, because the bootloader listens for a moment at every power-on. The install
takes about 15 seconds. Settings and the QSO log are kept.

Keep the cable connected until it says the radio restarted. If it stops halfway, the radio stays in its bootloader
(the screen stays dark): run the same command again. The bootloader and the factory calibration are never touched.

PocketFox runs only with 224 KB of RAM. At its first start it sets the radio's processor from 96 KB (the factory
setting) to 224 KB and restarts, before the screen lights up. Before going back to
the original firmware, set 96 KB back with the memory tool (a small image, `pocketfox-memtool-<version>.btf` in each
release), then install the original firmware with its own tool:

    tools/flash.py /dev/ttyUSB0 pocketfox-memtool-<version>.btf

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
| `band 10m` | change band (`160m` ... `10m`, `2m`, `70cm`, `custom1`-`custom4`, or `custom <kHz>`) |
| `save` | store the settings (nothing is kept until you save) |
| `time <ms>` | set the clock (UTC, milliseconds since 1970; `date +%s%3N` prints it) |
| `ver` | the build: version, commit, branch, date, settings layout, console capabilities (`caps`), apps |
| `info` | version, clock, band, battery, power table, SSB patch, GPS, radio and UI state, console lines and overruns |
| `log adif` | print the QSO log as ADIF |
| `tune on` / `tune off` | steady tune signal, 30 s at most |

## Other files here

| File | Purpose |
|---|---|
| `pack.py`, `pack.sh` | turn a built `.bin` into a `.btf` for the bootloader (run it after a build; `flash.py` packs a `.bin` itself) |
| `ssbpatch.py` | the SSB patch: `fetch` (download, for offline use), `add` (a firmware file with the patch), `check` |
| `fetch_deps.sh` | the libraries the build needs, at pinned commits |
| `release.sh` | make a release (maintainer only, see [CONTRIBUTING.md](../CONTRIBUTING.md)) |
| `backup.py`, `flash.py`, `getlog.py` | described above |
| `gen_logo.py`, `logo.txt` | the logo: edit `logo.txt`, run the script, get `src/ui/logo.c` and `docs/img/logo.png` |
| `check_text.py` | checks that the messages the radio shows fit its 30-column screen (CI runs it) |
| `gen_font.py` | the 8x16 display font: the Linux console's Terminus 8x16 (`--bold`), or a TTF |
