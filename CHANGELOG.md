# Changelog

Versions are `x.y.z`; a build adds the git commit it was made from (`0.9.0-1a2b3c4`), and `-dirty` when the tree had
uncommitted changes. The full version shows on the start screen, in About, in `info` and in ADIF exports.

## 0.9.0 (unreleased)

### Added
- Long and compound callsigns (`PJ4/SP9ABC`, `SP9ABC/MM`): sent in full or as a hash the way the FT8 protocol
  defines, for your own call and for the other station's. Messages with a hashed call are recognised as yours.
- Tuning an antenna tuner: a steady carrier for up to 30 s (menu *Tune ATU*, console `tune on|off`); any key stops
  it. Amateur bands only, at the TX power setting.
- Battery level in the top line (percent, coloured), the voltage on the Status screen and in `info`.
- Version with the git commit and `-dirty`, generated at every build; `PROGRAMVERSION` in ADIF exports.
- Workbench (web page, desktop browsers with Web Serial): flasher, settings, QSO log as ADIF, console. Manual with
  pictures of every screen.
- UI simulator (`sim/build.sh`): builds the firmware's UI code on a PC and renders every screen to PNG.
- Own image packer and flasher (`tools/pack.py`, `tools/flash.py`).
- Console: `get` (all settings), `set freq`, `tune`.

### Changed
- Calibration works anywhere from 18 to 30 MHz (short, low-power keys); FT8 and tuning stay inside the amateur
  bands.
- Plain wording in the UI and docs (Frequency, Locator, TX timeout...); per-screen help on `#`.
- Settings menu starts with Callsign and Locator; the web settings show callsign, locator and band first, the rest
  under *Advanced*. Power level "QRP" is now "Lowest".
- Logo redrawn; dark web page.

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
