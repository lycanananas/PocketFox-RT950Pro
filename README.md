<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->

# PocketFox-RT950Pro

<p align="center"><img src="docs/img/logo.png" alt="PocketFox logo" width="128"></p>

A stand-alone firmware for the RT-950 Pro handheld: FT8 and FT4, CW, FM and an HF receiver, with
a QSO log. It works without a computer: the radio receives, decodes, shows the band and holds QSOs on its own
display, from its own keys. The apps start from a Home screen of tiles.

By **Adrian Grzeca, SQ5FOX** (Lycanananas), vibed with Claude.

<p align="center"><img src="docs/img/qso.gif" alt="A QSO, start to finish: CQ, two stations answer, reports, RR73, 73, back to CQ"></p>

| Receive | QSO | Waterfall |
|---|---|---|
| ![Receive: CQs in green, calls to you in red](docs/img/screens/rx.png) | ![QSO: the six messages, reports and automation](docs/img/screens/qso.png) | ![Waterfall: pick a free spot to transmit](docs/img/screens/waterfall.png) |
| **Message** | **Settings** | **Status** |
| ![Message: locator, distance and bearing](docs/img/screens/detail.png) | ![Settings, callsign first](docs/img/screens/menu.png) | ![Status: calibration, clock, battery](docs/img/screens/status.png) |

The screens come from the firmware's own drawing code, run on a PC (`sim/build.sh`).

- **RX** from 1.8 to 30 MHz through the radio's Si4732 (USB); below 18 MHz receive only and untested. The audio is sampled continuously at 6400 Hz and
  decoded on the radio's MCU, an AT32F403A at 240 MHz with 224 KB of RAM. The decoder is based on ft8_lib and works
  over a 6-bit waterfall. The Si4732's frequency drifts after each of our own transmissions; the drift is measured from
  the sync patterns of all FT8 signals in the slot and taken out before decoding, then refined on the stations
  already decoded (menu *FT8 / FT4, Receiver, Drift fix*).
- **TX** through the BK4829's PA stage: Low / Medium / High from the radio's own factory power tables (High is
  full power), inside the amateur bands only (17-10 m, 2 m, 70 cm). The FT8 tones come from the chip's own tone generator,
  phase-continuous and shaped (GFSK) as the protocol defines.
- **Calibration**: the radio measures its own transmit tone with its receiver and corrects the RX/TX frequency.
  This runs when FT8 or FT4 opens, at every band change and every 30 minutes. It uses short, low-power keys (about 1 s) and works
  anywhere from 18 to 30 MHz, also on frequencies where the radio does not transmit FT8.
- **Time**: from the radio's GPS (menu *GPS*, off by default), from the Workbench or the console, and kept in step
  from the DT of decoded signals.
- **QSO automation**: CQ, replying to a CQ or a caller, reports, RR73 and 73, with the standard Tx1–Tx6 messages.
  - When several stations answer our CQ in one slot, one is picked: *auto* (distance and SNR, stations already
    worked last), *farthest*, *strongest* or *first*. You can also pick a caller from the list by hand.
  - Replying to a message from someone else's QSO (`DL1ABC G4ABC -09`) calls the station that sent it (G4ABC).
  - *Auto CQ*: after a QSO that answered our CQ, the radio goes back to calling CQ.
  - *Idle stop*: TX turns off after 2–30 minutes (default 6) with no key press and no progress in a QSO.
- **Long callsigns** (`PJ4/SP9ABC`, `SP9ABC/MM`): sent in full or hashed the way the FT8 protocol defines.
- **Tune signal**: a steady carrier for up to 30 s (menu *Tune signal*); any key stops it.
- **FT4** on the same bands (key `2` on Home), **CW** (keyer, paddle, messages, decoder, RIT, 160-10 m receive),
  **FM** (two VFOs receiving together: 2 m + 70 cm, or 2 m + 10 m with the other VFO weaker; CTCSS and DCS,
  repeater shift, 16 memories per band), **HF receiver** (AM, USB, LSB, 150 kHz to 30 MHz).
- **Battery** voltage in the top line (or percent, menu *General, Battery*), on the Status screen too.
- **QSO log** in the MCU's internal flash, about 480 QSOs in a ring. Each entry has the date and time once the clock
  has a date (from the GPS, the Workbench, the console or the Clock screen); otherwise the time is marked unknown and
  the running number keeps the order. Download it
  as ADIF from the web tool (below), with `tools/getlog.py [port] [file.adi]`, or type `log adif` in the console.
- **Frequency**: the FT8 frequencies of 160 to 10 m, 2 m and 70 cm, or up to four custom dial frequencies. FT8 is
  transmitted only inside the 17 / 15 / 12 / 10 m, 2 m and 70 cm amateur bands; elsewhere the radio only receives. 12 m and 10 m work best;
  17 m and 15 m may work noticeably worse and still need more testing and measurements.
- **GUI**: Home with app tiles, band and clock header, waterfall, message list with a filter (all / CQ only, key
  `0`; messages to and from you always show), QSO screen, detail view (distance, azimuth), settings (text typed as on
  a phone), status, About, and a help screen for each screen (key `#`). The LED is green on RX and red on TX.
- **Web pages** ([docs/](docs/), https://lycanananas.github.io/PocketFox-RT950Pro/), desktop browsers with Web
  Serial: **Install** (the beta, chosen by default, or the stable release; a backup of the radio's factory data from its
  SPI flash, the memory tool) and **Workbench** (every setting, the FM memories with CSV, the QSO log: edit, add,
  ADIF; console). With a manual, a page per app, that shows every screen.
- **Debug console** on the programming cable (115200 8N1). Type `help` for the command list, `get` for all settings.

**Status: beta.** See [CHANGELOG.md](CHANGELOG.md) for the version and what changed. Builds carry the git commit in
their version (`1.0.0-rc1-1a2b3c4`, `-dirty` with uncommitted changes). RX, TX, calibration and full QSOs in both directions are tested against an SDR transceiver and an
independent reference decoder.

## Measured on the bench

| | |
|---|---|
| RX: half of the signals decoded, 10 signals per slot, file-defined SNR (2500 Hz noise bandwidth) | about −16 dB |
| RX: decoded at −13 / −14 / −15 / −16 / −17 / −18 dB | 95 / 90 / 82 / 60 / 25 / 5 % |
| Same decoder on a PC, same signals, clean audio | about −18.7 dB |
| Decode time per slot | under the 1.3 s limit, also on busy slots (240 MHz) |
| Calibration repeatability | ±0.2 Hz |
| Own TX, decoded by a reference decoder | DT 0.0 s, tones on the 6.25 Hz grid |

The radio's receiver has about 1 Hz rms of fast frequency jitter, seen on a clean carrier and on its own transmitter.
This costs about 2 dB against clean audio and is a hardware limit. A 1536-sample FFT window, instead of the usual
2048-sample one that spans two symbols, wins back about 1 dB.

## FAQ

**Why is the sensitivity lower than on other FT8 receivers?**
Two reasons. The first is the processor: the radio has an AT32F403A, a single core at 240 MHz with 224 KB of RAM
(PocketFox switches it on; the factory setting is 96 KB). A PC has far more processing power and memory. To fit, the audio is sampled at 6400 Hz, the waterfall is kept at 6 bits, and the decoder has less
memory and time per slot for weak signals. The second is the receiver itself: the Si4732 is a broadcast receiver chip
that does SSB only with a patch, and its frequency jitter (about 1 Hz rms) costs about 2 dB on its own (see
[Measured on the bench](#measured-on-the-bench)).

**Why does the slot right after my own transmission decode fewer stations?**
Heat. Transmitting warms the radio, and the Si4732 receiver takes its frequency from a small clock crystal that
moves with temperature. In the 20 seconds after one of our transmissions the receiver drifts by up to about 30 Hz
(up to 2-3 Hz per second), which smears each FT8 tone into its neighbours, and it takes over a minute to settle.
The decoder measures this drift from the stations in the slot and takes it out before decoding (menu *FT8 / FT4,
Receiver, Drift fix*). After the first decodes, what is left of the drift is measured again on those stations' own tones
and taken out before a second search. In bench tests (a test signal of 10 stations a slot, from +12 to -12 dB)
about 96 % of the stations are decoded in the slot after our CQ, against about 98 % without a transmission before
it; the weakest ones still lose a little more there (85 % against 95 %).

**Does it work on 2 m and 70 cm?**
Yes, from 1.0.0-rc1. On HF the Si4732 receives FT8 (single sideband). It does not tune 2 m or 70 cm, so there the
radio's BK4829 chips receive and transmit. They receive both sidebands, so the band noise counts twice (about 3 dB
worse than a single-sideband receiver). The transmitter's harmonics were measured 60-73 dB down
(agent-docs/vhf-uhf-tx-spectrum.md).

**Why does the signal level read so high?**
The level on the screen is the receiver chip's own reading and it is not calibrated. On the test radio it shows about −45 dBm (S9+25) on plain band noise, where a calibrated
receiver would show S3 or less. It is useful to compare (antenna or none, band to band), not as a real level. What
decides whether a station decodes is its own signal-to-noise ratio, shown next to each decoded message.

**Why do 17 m and 15 m work worse than 12 m and 10 m?**
The radio's HF filters are made mainly for CB (27 MHz). 12 m and 10 m are close to it and work well; 17 m and 15 m
are further away, so they may work noticeably worse and still need more testing and measurements.

**Do I need a computer or a phone?**
Only to install the firmware and to enter your callsign. The clock (and, if you want, the locator) can come from the
radio's GPS, or from the Workbench. After that
the radio receives, decodes, makes QSOs and logs them on its own.

**What is the factory calibration, and why back it up?**
Every radio is adjusted at the factory, and the settings are stored in its SPI flash (4 KB): transmit power levels,
frequency trim and tone levels. They are measured on that one radio, so another radio's file will
not do, and they cannot be downloaded anywhere. Without them the radio may transmit at the wrong power or off frequency.
PocketFox only reads this data (it takes its HF power levels from it) and never writes it, but a bad flash with
another tool or a fault can overwrite it. With a backup, you or a service shop can put it back. Keep the file safe,
also off your computer.

This is not the same as PocketFox's own calibration of the Si4732 (next question): that one is done again
while the radio runs and needs no backup.

**What does the calibration at boot do?**
The Si4732 receiver is not exact: on the test radio it runs about 50 ppm fast (about 1.4 kHz at 28 MHz), and the
error also changes by up to about ±140 Hz from one kHz to the next. FT8 tones are 6.25 Hz apart, so this has to be
corrected. PocketFox does it while it runs: the BK4829 sends a short tone at low power (about 1 s), the Si4732
receives it, and the firmware measures the offset and corrects both the RX and the TX frequency. It does this
first thing at boot, 10 s after a band change and every 30 minutes (menu: off, start, 15, 30 or 60 min; side key 1
held: now), at the frequency in use, because the error depends on the
frequency. Repeated measurements agree within ±0.2 Hz. It works anywhere from 18 to 30 MHz, also where the radio
does not transmit FT8. The result is on the Status screen. Nothing is written to the radio's factory data.

**Does it use the radio's GPS?**
Yes, if you turn it on: menu *GPS*, *time* or *time+locator* (off by default: the module draws current, and
indoors it often finds no satellites). With a fix it sets the clock (date and time) with no computer, and with
*time+locator* it also keeps your locator. The radio's GPS sends only time messages (NMEA), with no
pulse-per-second line to the processor, so the clock it sets is within a few tenths of a second; Follow signals
does the rest. For the same reason it does not help the frequency calibration.

**What may come later?**
Ideas, not promises. PocketFox stays on HF; the aim is to do more there:

- CW and FM on the same HF bands as FT8;
- SSB voice reception on the same bands.

**Can I go back to the original firmware?**
Yes. The radio's bootloader and factory calibration are never changed. PocketFox runs only with 224 KB of RAM and
selects it in the radio's processor at its first start; the original firmware was made for 96 KB. So first install the
memory tool (Install page, or `tools/flash.py` with `pocketfox-memtool-<version>.btf`): it sets 96 KB back and says
*Now you may install stock firmware back*. Then install the original firmware with the manufacturer's tool.

## Building

You need `arm-none-eabi-gcc` (with newlib), CMake ≥ 3.20, git and Python 3. The libraries are fetched at the exact
commits CI uses:

    tools/fetch_deps.sh            # into ../ref (the build's default REF_DIR)

| Directory | Source |
|---|---|
| `AT32F403A_407_Firmware_Library` | Artery AT32F403A/407 firmware library |
| `FreeRTOS-Kernel` | FreeRTOS kernel (MIT) |
| `ft8_lib` | [kgoba/ft8_lib](https://github.com/kgoba/ft8_lib) (MIT) |

Other locations: `tools/fetch_deps.sh <dir>` and `cmake -B build -DREF_DIR=<dir>`.

Build:

    cmake -B build
    cmake --build build        # build/pocketfox-rt950pro.bin
    tools/pack.sh              # build/pocketfox-rt950pro.btf, for the radio's stock bootloader

The Si4732 needs Silicon Labs' SSB patch to receive FT8 (USB). It is not part of this repository or of any release:
`tools/flash.py` and the Install page add it after the program while installing, from the public PU2CLR SI4735
library (`tools/ssbpatch.py`, firmware side `src/drivers/ssbpatch.c`). Without it the radio starts but cannot receive.

Branches, versions, CI and releases: [CONTRIBUTING.md](CONTRIBUTING.md).

## Flashing, backup and log without the web page

    tools/backup.py /dev/ttyUSB0                                    # factory calibration, read only
    tools/flash.py /dev/ttyUSB0 build/pocketfox-rt950pro.btf      # install or update
    tools/getlog.py /dev/ttyUSB0 mylog.adi                          # QSO log as ADIF

**Back up the factory calibration before anything else, and keep the file safe** (also off this computer: a USB
stick, cloud storage). It belongs to your radio alone: another radio's file will not do, and it cannot be
downloaded anywhere.

See [tools/README.md](tools/README.md) for the details, the serial console and the other scripts. The
[Install](https://lycanananas.github.io/PocketFox-RT950Pro/install.html) and
[Workbench](https://lycanananas.github.io/PocketFox-RT950Pro/workbench.html) pages do the same from a desktop
browser with Web Serial (Firefox 151+ or Chromium-based 89+).

## Safety

The image is loaded by the radio's own bootloader, which stays untouched. Nothing in this firmware writes the radio's
calibration data. The SPI flash is only read. The only MCU option byte it changes is the RAM size (EOPB0,
96 KB or 224 KB): to 224 KB at the first start, back to 96 KB from the memory tool; read protection and the other
option bytes stay as they are. Settings are kept in the last 2 KB of the MCU's internal flash (0x080FF800), the
QSO log just below it (0x080F8000–0x080FF7FF) and the FM memories below that (0x080F7800–0x080F7FFF); they survive
firmware updates (a development version may reset the settings once when their layout changes). A counter of RAM size tries uses
0x080EF800–0x080EFFFF. The program stays below 0x080EF800.

You need an amateur radio licence to transmit. The firmware transmits only inside the amateur bands it keys (17 /
15 / 12 / 10 m, 2 m, 70 cm; never CB), with a limit per mode: an FT8 message 15 s, FT4 7 s, the tune signal 30 s,
CW and FM a TOT set in the menu (30 s to 10 minutes). Calibration keys last about 1 s at low drive, with 2 s off
after each.

## Layout

`src/` is split by layer; each folder is an include directory:

| Folder | Contents |
|---|---|
| `src/platform/` | start-up, clocks, board pins, RAM size (224 KB), faults |
| `src/drivers/` | chips and peripherals: Si4732, BK4829, RF relays, display, keys, ADC capture, GPS, battery, SPI flash |
| `src/radio/` | the radio itself: band, receiver tuning, calibration, keying the transmitter |
| `src/services/` | system services: the QSO log (`qlog/`), the cable console (`console/`) |
| `src/apps/ftx/` | the FT8 / FT4 app: waterfall and decoder, encoder and tones, QSO sequencing |
| `src/apps/wspr/`, `src/apps/cw/`, `src/apps/fm/`, `src/apps/hfrx/` | the WSPR receiver, the CW app (keyer and decoder), the FM app (tones, memories), the HF receiver app; each app's start / stop in `<name>app.c` |
| `src/ui/` | the GUI: `ui.c` the frame, FT8 / FT4, menus and Home; each app's screen in `ui_<app>.c` (`ui_int.h`) |
| `src/core/` | `main.c`, settings, bands, clock, the apps' list (`apps.c`, `appops.c`) |
| `src/memtool/` | the memory tool (a separate image) |

| Path | Contents |
|---|---|
| `src/apps/ftx/rx.c`, `src/apps/ftx/ftxdecode.c` | audio stream, waterfall, slot timing (the audio service); the FT8 / FT4 decode task and messages |
| `src/apps/ftx/ftxdec.c` | candidate search and demodulation (modified ft8_lib `decode.c`, MIT) |
| `src/radio/radio.c`, `src/radio/radio_app.h` | radio task: band, receiver, calibration, tune signal, the TX gate; what it offers an app (the apps it runs are its clients) |
| `src/apps/ftx/ftxradio.c` | the FT8 / FT4 app's transmitter in the radio task: slot timing, late start, swap |
| `src/apps/ftx/qso.c` | QSO sequencing, caller pick, auto CQ, idle stop |
| `src/services/qlog/qlog.c` | the QSO log service, in flash |
| `src/apps/ftx/ftxtx.c`, `src/radio/tonetx.c`, `src/radio/txleak.c` | FT8 / FT4 tone generation, the tone keying (also calibration and tune), BK4829 keying and PA path |
| `src/ui/ui.c`, `src/drivers/lcd.c`, `src/drivers/keys.c` | GUI, ST7789 display, keypad and encoder |
| `src/services/console/cmd.c` | debug console |
| `src/drivers/si4732.c`, `src/drivers/bk4829.c`, `src/drivers/rfpath.c`, `src/platform/board.c` | chip drivers and board support |
| `tools/` | command-line flasher, backup and log download, image packer, SSB patch tool, logo and font generators ([tools/README.md](tools/README.md)) |
| `docs/` | the web page: Install, Workbench, manual (static HTML, CSS and JavaScript); `docs/img/screens/` from the simulator |
| `sim/` | UI simulator: `sim/build.sh` builds `src/ui/ui.c` on a PC and renders every screen to PNG |

## License

Copyright (C) 2026 Adrian Grzeca, SQ5FOX (Lycanananas). GNU General Public License v3.0 (GPL-3.0-only), see
[LICENSE](LICENSE).

`src/apps/ftx/ftxdec.c` is a modified copy of ft8_lib's `decode.c` and keeps its MIT notice. The ft8_lib and FreeRTOS code linked
in at build time is MIT-licensed. The bitmap font in `src/drivers/font8x16.c` is the Linux console's Terminus 8x16, bold
(Terminus Font 4.20 by Dimitar Toshkov Zhekov, GPL-2.0-or-later, used under GPL-3.0-only).

## Notes

Hardware facts (pins, chip register sequences, RF path rules) were collected from public documentation and from other
open RT-950 projects, and checked on the radio.
