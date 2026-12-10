<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->

# Changelog

Versions are `x.y.z`; a build adds the git commit it was made from (`0.9.0-1a2b3c4`), and `-dirty` when the tree had
uncommitted changes. The full version shows on the start screen, in About, in `info` and in ADIF exports.

## 0.9.1 (unreleased)

### Added
- Battery in the top line as a percentage or a voltage (`8.0V`): menu *Battery*, the Workbench's Settings tab,
  console `set bat percent|volts`. Old settings keep the percentage.

### Fixed
- Long and compound callsigns: the other station's call stays known through a QSO on a busy band, instead of
  turning into `<...>` after a few slots (the list of recent calls keeps the ones still in use).
- Menu *About* shows the full build version with the commit (`v0.9.1-1a2b3c4`, `*` for uncommitted changes), the
  same as the start screen, so a test build is not mistaken for a release.
- Console `tone`: a frequency range or row count out of bounds is refused instead of reading past the FFT buffer.

## 0.9.0 (2026-12-10)

First public test release. Tested on one radio; please report how it works on yours (issue template "Test report").

### Added
- Long and compound callsigns (`PJ4/SP9ABC`, `SP9ABC/MM`): sent in full or as a hash the way the FT8 protocol
  defines, for your own call and for the other station's. Messages with a hashed call are recognised as yours.
- Tune signal: a steady carrier for up to 30 s (menu *Tune signal*, console `tune on|off`); any key stops it.
  Amateur bands only, at the TX power setting.
- TX power Low / Medium / High from the radio's own factory HF power table (SPI 0xF190); High is full power.
- Factory data backup: console `sfread` (read only) and the Install page save the calibration (4 KB) or the whole
  SPI flash (4 MB) with CRC-32 and SHA-256.
- Battery level in the top line (percent, coloured), the voltage on the Status screen and in `info`.
- Version with the git commit and `-dirty`, generated at every build; `PROGRAMVERSION` in ADIF exports.
- Web pages for desktop browsers with Web Serial: Install (flasher, factory data backup) and Workbench (QSO log as
  ADIF, settings, console). Manual with pictures of every screen.
- UI simulator (`sim/build.sh`): builds the firmware's UI code on a PC and renders every screen to PNG, plus an
  animated QSO (`docs/img/qso.gif`).
- Command-line tools for everything the web pages do: `tools/flash.py`, `tools/backup.py` (factory data),
  `tools/getlog.py`, documented in `tools/README.md`. Own image packer (`tools/pack.py`).
- Install page offers the latest release (checked by SHA-256) as well as a local file; every page shows the release
  it belongs to.
- Console: `get` (all settings), `set freq`, `tune`.
- CI on GitHub (firmware, simulator, checks) and a release workflow: tag, GitHub release with the `.btf` and
  checksums, and the web page published with the same firmware. Libraries pinned in `tools/fetch_deps.sh`;
  releases made with `tools/release.sh` (CONTRIBUTING.md).
- The receiver's SSB patch is added while installing instead of being built in: `tools/flash.py` and the Install
  page download it from the PU2CLR library once (pinned, SHA-256 checked) or take it from a file; offline:
  `tools/ssbpatch.py fetch`. Release files can be published without it. `info` shows whether it is there.
- SPDX licence headers on every file (REUSE 3.3); issue and pull request templates.

### Changed
- Calibration works anywhere from 18 to 30 MHz (short, low-power keys); FT8 and tuning stay inside the amateur
  bands.
- Plain wording in the UI and docs (Frequency, Locator, TX timeout...); per-screen help on `#`.
- Settings menu starts with Callsign and Locator; the web settings show callsign, locator, band and TX power first,
  the rest under *Advanced*.
- New logo; dark web page; author and credits in About.

### Fixed
- The pause between calibration keys follows the length of the last key, so a slow measurement no longer gets the
  next key refused.
- The last error clears after a successful calibration or transmission; refusals say why (e.g. "not an amateur
  band" instead of "message not encodable").
- Header, TX bar and help texts fit the 30-column screen.

## 0.1 (2026-12-09)

First version: stand-alone FT8 receive and transmit on 17 / 15 / 12 / 10 m or a custom frequency from 18 to 30 MHz,
self-calibration, clock from decoded signals, QSO automation with caller pick, auto CQ and TX timeout, list filter,
QSO log in flash with ADIF export, splash and About screens.
