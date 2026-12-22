<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->

# Changelog

Versions are `x.y.z`; a build adds the git commit it was made from (`0.9.0-1a2b3c4`), and `-dirty` when the tree had
uncommitted changes. The full version shows on the start screen, in About, in `info` and in ADIF exports.

## 1.0.0-rc1 (2026-12-22)

Tested on the radio (hardware-in-the-loop, every TX at High into a HackRF):
[HIL reports](https://github.com/lycanananas/PocketFox-RT950Pro/tree/main/tests/hil/reports/1.0.0-rc1).

### Fixed
- CW (and FT8, FT4, the tuning carrier, FM) on a band where the radio may not transmit said "CW: not in an amateur
  band we key", too long for the screen; it says "CW: TX not possible here". Every message the screen shows was
  checked: those longer than its 30 columns are shorter now, and CI checks them (`tools/check_text.py`).
- Custom 1 could not be cleared (it was always set, 27.265 MHz at first). None of Custom 1-4 is set at first, and
  each can be cleared: `*` on it in the menu, 00000, or `set freq 0` (not the one in use).
- The CW sidetone's top was one step above the DAC's full scale (a click at each peak).
- Console `log add` kept the call as typed (small letters went into the log and ADIF); it upper-cases it and takes
  letters, digits and / only, as the Log form does.
- Home: the FM tile showed the FT8 frequency while FM ran; it shows the selected VFO's frequency.
- After a screen's key help (the first time an app opens, or #) the app's lower chip row (OK Setup, ...) stayed
  blank: the chips thought they were still drawn.
- A calibration key keyed the PA and was followed by no pause, so FT8, CW or the tuning carrier could key right
  after it. Every calibration key (at most 2 s) is now followed by 2 s off again, as the safety rules say.
- On 2 m / 70 cm, a frequency the radio's power table has no value for keyed FT8, FT4, WSPR or the tuning carrier
  with the PA at 0 (and said "sent"). It is refused now, as FM already did: "TX: no power value for this frequency".
- FM: a lost PTT release (the key queue full, e.g. while the knob turns) kept the transmitter keyed until the TOT.
  FM now also reads the PTT key itself and unkeys as soon as it is up.
- Console `bkreg` could write a BK4829 register while a transmitter was keyed (its frequency or LDO among them). It
  refuses writes while transmitting now.
- Callsign and locator were changed in the settings letter by letter while typed: a QSO running meanwhile sent the
  half-typed call, and BACK kept the change. They change now only on OK; BACK cancels (Custom frequencies too).
- The locator was not checked: any letters were taken and went out in CQ as a report ("+00"). The menu and the
  console take a locator of 4 or 6 characters (JO90, JO90AB, small letters made capital); FT8 / FT4 messages carry
  its first 4, and a saved one that is not a locator is dropped. Console `set call` takes what the menu does (up to
  10 letters, digits and /).
- Settings saved while another task changed one of them could be written with a wrong checksum, and the next start
  then read no settings (callsign included). They are saved from a copy taken at once. FM memories and the
  settings page are now read under the flash lock too (reading that flash while a sector is erased can stop the CPU).
- CW TOT: the guard's ramp-down could race the keyer's ramp-up, holding up to full power for a moment after the time
  limit. The keyer leaves the PA alone once a stop has begun.
- Turning automatic calibration off (`calauto 0`) within 10 s of a band change still calibrated that band when
  the 10 s were up (3 keys). The pending band calibration now follows the setting at that moment.
- Memory tool (also in 0.9.4 and 0.9.5): it set 96 KB but then stopped with "FAULT malloc failed" (red LED, no
  screen) instead of saying so: its tasks did not fit PocketFox's 2 KB heap. It has its own 12 KB heap now. Its `ram`
  said "96 KB" whatever the processor was set to; it reads the size from EOPB0 now.
- The clock went back after 49.7 days of uptime (the millisecond tick wraps); it no longer does.
- Workbench showed 2 m as Custom 1 and saving then changed the band (it counted bands by number, and 2 m / 70 cm
  had moved the Custom ones). The console's `get` now names the band (`bandname=2m`), the Workbench reads that,
  and its list has 2 m and 70 cm.
- Workbench: a 6-character locator could not be saved (it took 4); the settings carry the menu's names (Idle stop,
  After QSO, Chip preference, Follow signals); the Speaker setting, gone from the firmware, is gone here too; WSPR
  decode lines no longer mix into command replies.
- V/M or the console's `app` while a field was being typed left the radio "typing" for good: # (help) and OK long
  did nothing on any screen. Typing now ends with its screen.
- Status (V/M) went back to the FT8 list on BACK from every app, even when FT8 did not run; it goes back to the
  screen it was opened from.
- A QSO added by hand took 29 February in any year (it became 1 March), and a 7-digit frequency overflowed. Dates
  are checked for leap years (2000-2099), the frequency is 100 kHz to 3 GHz, and the locator must be one; the
  console's `log add` takes the same and, as the Log form, needs your callsign.
- Clock: setting the time before 00:00 UTC and pressing OK after it put the date a day back; only a date typed in
  changes the date now.
- Log: the knob in a QSO's details did not scroll the list behind it (BACK showed another part), and a QSO logged
  while the list was open moved the selection to another QSO. Both follow now.
- Log: after deleting the newest QSO and a restart, the next QSO got its number again.
- FT8 / FT4: a partner answering our R-report with 73 (no RR73) made us repeat the report 6 times and end without
  logging. We send our 73 once and log the QSO.
- Custom frequencies: * while typing the kHz moved the digits along; it moves back one digit now, as in the clock.
- Console `set tot` took any minutes 0-60; it takes the menu's choices (0, 2, 4, 6, 10, 15, 30).
- Console `tone` during a calibration spoiled the calibration's measurement (one shared state); a second measurement
  is refused now. `tone` with 1 row no longer divides by zero. The drift correction's Line / Piecewise modes read
  an unset value.
- WSPR on 10 m decoded nothing after FT8 had calibrated the band: the calibration takes in the Si4732's error at
  FT8's frequency, and WSPR, on another kHz, heard 270 Hz off, outside its window. A calibration now holds only
  where it was measured: FT8 and FT4 calibrate at their own frequencies, WSPR uses the default correction
  (agent-docs/si4732-calibration.md). The Status screen shows the calibration of the frequency in use only.
- CW: the waterfall was yellow on a quiet band. Its colours started from the noise of the whole 200-3000 Hz, most
  of which the CW filter cuts away; they now start from the noise inside the filter's window.
- The keypad read one key as a whole column: 3 came as 2, 3 and Up, 6 as 5, 6 and Down. On Home, 6 opened FM and
  Back and OK did the wrong thing. The scan now waits for each row to come back up before it reads the next one,
  and throws away readings that cannot be right (two rows in one column). Console test `kscan` shows the raw
  matrix; HIL test `keys_idle` (agent-docs/keypad-scan.md).
- CW decoder: the first dah after a word gap was read as a dit ("SL1ABC" for "DL1ABC"): the receiver lifts its
  noise in every pause and the threshold stayed too high. It is now at most 10 dB over the noise, and a weak signal
  is keyed from 9 dB over it (it had to be 12 dB) (agent-docs/cw-decoder-agc.md). The first character after a long
  pause can still be misread.

### Added
- Console `ver`: the build (version, commit, branch, commit date), the settings layout, what the console takes
  (`caps`, one word each) and the apps.
- Settings, General, **Start app**: the app opened at power-on (Home, the last app used, FT8, FT4, CW, FM, HF
  receiver); console `set start`.
- CW keyer: **Ultimatic** (both paddles held: the one pressed last repeats) and **Bug** (automatic dits, the dah
  paddle keys by hand); **Paddle swap** swaps the dit and dah contacts (console `set cwswap on`).
- Settings, CW, **Messages**: the four messages side key 2 sends, shown with your callsign.
- Release candidates: this version is 1.0.0-rc1 (CMakeLists.txt `PF_PRERELEASE`, `tools/version.sh`). The web
  page offers the latest stable release and the release candidate side by side (Install: *Stable* / *Release
  candidate*), the memory tool from the newer one; every page's footer names both. The release workflow makes a
  GitHub pre-release of an `-rcN` and builds the page with `tools/site.sh`.
- Workbench: every setting, in the radio's own groups (FT8 / FT4, CW, FM with both VFOs, the HF receiver's filters,
  General, Advanced); only what changed is sent, and a value the radio refuses is shown with its reason. A new **FM
  memories** tab: the 16 memories of 2 m, 70 cm or 10 m as a table to edit, save and delete, and a CSV download /
  upload of all three bands; a sub-tone is picked as its kind (Off, CTCSS, DCS, DCS inverted) and then the tone,
  width and step read 12.5k / 25k. The **QSO log** tab edits a QSO (call, locator, mode, frequency, reports, date
  and time, your call and locator) and adds one with its own date and time; on older firmware **Add a QSO** is
  hidden. A radio with an older version gets a note saying which and what needs the update. Tested against 0.9.5 too (`tests/web/workbench_old_test.js`). **Developer** is in the site's top menu. Page test `tests/web/workbench_test.js` (jsdom, against the radio).
- Console for it: `log edit <no.> call|loc|mode|khz|sent|rcvd|mycall|myloc <value> ... | time <YYYYMMDD> <HHMM>`
  (the QSO is stored again under the next number), `log` lines end with your call and locator, `fm mem list|put|del <band> ...` (any band, not only the selected VFO's),
  `fm a|b step <Hz>`, `set hfssb|hfam <Hz>`, `set cwweight`, and `get` has `cwweight`, `hfssb`, `hfam`, `fmactive`,
  `fmmic`. HIL test `workbench_cmds`; `fm_mem` covers the band commands.
- Manual: a page per topic (start and the apps, installing, keys, FT8 / FT4, CW, paddle cable, FM, HF receiver, log,
  settings, Workbench, safety) with a side menu; links to the old one-page anchors still arrive. A new page,
  **Paddle cable**, shows how to make a CW paddle cable from a programming cable: the side connector's pins
  (Radtel's numbering: 11 TXD dit, 4 RXD dah, 10 ground) and a schematic. The console's
  commands moved out of the manual to a **Developer** page (every command, every `set` name and its values).
- Site: **Good to know** says what 2 m and 70 cm DSB reception means; the FAQ was gone through.
- HF receiver: the filter, UP / DOWN wider / narrower (USB and LSB 0.5-4.0 kHz, AM 1.0-6.0 kHz), each mode its own,
  shown under the frequency and kept over a restart; console `hf bw <Hz>`. UP / DOWN no longer tune (the knob does).
- CW on 2 m and 70 cm: ABC steps 160 m ... 10 m, then 2 m (144.050) and 70 cm (432.050). They receive on the band's
  BK4829 in DSB (a station a pitch above the frequency shown is heard too: no sideband; no CW filter there, the
  title says "DSB, no filter" and the waterfall shows the whole audio), and transmit on the same
  chip, so no calibration is needed (`cw cal` stays 18-30 MHz). The RIT takes up the crystal's error. A kHz typed
  in the CW app takes 6 digits (144050). Key-up turns the BK4829's own PA gains off too: the carrier between the
  elements is 52-57 dB down (was 34 dB through the unbiased PA).
- WSPR: a waterfall of 1390-1610 Hz (the decoder's own spectrogram) for the period being received, over the list.
- QSO log: QSOs added by hand, in FT8, FT4, CW, SSB, FM, AM, RTTY, PSK31, JT65 or SSTV: 0 on the Log list opens
  a form (call, mode, frequency, reports, locator, UTC; your call and locator shown read only; it starts from the
  app last used and the time now), and the console has `log add <call> <mode> <kHz> [sent] [rcvd] [locator]`.
  Reports are RST (599 CW / RTTY / PSK31, 59 phone / SSTV) or dB (FT8, FT4, JT65). The log, the ADIF export (MODE
  and SUBMODE, comment "entered by hand") and the Workbench list show the mode. HIL test `log_add`.

### Changed
- The settings menu is grouped by app: Advanced is gone. Chip pref., Calibration, Drift fix and RX gain (all for
  FT8 / FT4) are in Settings, FT8 / FT4, **Receiver**; Console log is in General. FM has **VFO A** and **VFO B**,
  each with its own squelch, shift, sub-tones, width and step (OK on the FM screen opens the VFO in use); Mic gain
  and TOT stay in FM. The Workbench follows the same groups.
- CW sidetone: Off and levels 1-5 (5, full scale, the default, much louder than before); console `set sidetone`
  takes `off` or `0`-`5`.
- Backlight on / off is now **Brightness**, 10, 25, 50, 75 or 100 % (dimmed by PWM at 20 kHz, 100 % without PWM);
  console `set light` takes the percent.
- GPS is on (time and locator) by default; TX power High by default; both FM VFOs start with squelch 3.
- FM with B on 10 m: both VFOs receive. The antenna relay goes with the selected VFO (A/B moves it); the other VFO
  hears through the relay about 30 dB weaker (measured: 2 m -79 dBm on its own, -108 dBm with the relay on 10 m) and
  says "weak". Before, the other VFO had no antenna at all. `fm` prints `weak 0|1`; the paths `hf-vhf` / `vhf-hf`.
  HIL test `rx_fm_dual_10m`.
- The RF relay may switch 60 times a minute (was 10): FM's A/B with B on 10 m ran out of it.
- FM: the chips show "LR Mute/Off" (the selected VFO Active, Muted or Off) in place of "knob Tune".
- Home: WSPR is gone from the grid while it is off (its place 3 is empty; it said "later").
- FM screen: the RX and TX lines keep their columns with a frequency like 145.51250; the big frequency has MHz
  after it.
- The CW keyer setting is called Keyer (was Paddle).
- The settings layout changed again: the first start of this version begins from the defaults.
- Home: every tile has an icon over its name (FT8, FT4 and WSPR a small waterfall, CW "CQ" in its elements, FM a
  handheld, the HF receiver "HF RX" a hexbeam seen from above, open on one side); a running app's frequency is centred on its strip.
- The TX status line starts at the left edge (no space before its text).
- FM: with VFO B selected the chips show "0 10m/70cm", its two bands.
- The start screen says "Weak signal and POTA / SOTA" (was "FT8 for RT-950 Pro").
- FM: a frequency typed on the wrong VFO says that VFO's bands ("VFO B: 10m and 70cm only").
- A frequency typed in the HF receiver, CW and FM takes a point with # (7074.5 kHz, 145.5 MHz).
- Settings > Advanced: "Chip pref." (the long name pushed its value off the column).
- CW: side key 2 opens the messages (CQ, your call, TU 5NN, TU 73 SK, clear the decoded text), each shown in full;
  OK or 1-5 sends. The digits type a frequency straight away (before: 1-4 sent, 5 cleared, 0 started typing).
- Tuning steps and band stepping are one implementation (`radio/tuning.c`) for the HF receiver, CW and FM. FM's
  knob now lands on the step grid first when the frequency is off it, as the HF receiver does.
- Typing a frequency on the keypad works the same on the HF receiver, CW and FM screens (one implementation). A
  Custom frequency typed in the menu outside 1800-30000 kHz is refused, as the console refuses it (it was moved to
  the nearest edge).
- Frequencies are written as text by one function (`core/freq.c`) on every screen, in FM and in the console.
- FM: the VFO and memory rules are in one place (`apps/fm/fmvfo.c`), used by the screen and the console alike.
  The console's `fm a|b <hz>` now also forgets the memory left with V/M (so * no longer offers to overwrite it), and
  `fm mem store` cleans the name as the screen does (upper case, A-Z 0-9 - / . and space, no trailing spaces).
- Which BK4829 and which RF path a frequency uses (2 m on the VHF chip, HF and 70 cm on the other) is decided in one
  place for receive and transmit, FM included (`rf_chip` / `rf_path`); the 64 MHz split is defined once.
- CW: one rule for where the CW app may be, kept by the radio for the screen, the console and the start alike:
  inside an amateur band (the whole band, held at its edges); outside one, a band's CW segment. The CW app starts on
  28.030 MHz the first time (10 m's CW segment; was 28.050).
- WSPR is off for now: its Home tile is grey ("Coming later") and `app wspr` is refused; the code stays.
- Console `app ft8|ft4|wspr` and `band` reply once the band is taken (the radio takes it when free, after a
  calibration key): `info band` right after is the app's, not the one before. `tune on` waits out the 2 s after a
  calibration key instead of being refused, and replies once keyed.
- Console: the cable's bytes are received by DMA. With an interrupt per byte the UART overran now and then (about
  one line in 300) and a command was lost without a reply (HIL saw `app ft4` after CW time out). `info` has a new
  line `console lines N rx_err N`: the lines taken and the overruns seen.
- Settings, FM memories and the QSO log are written to the MCU's flash by one module (`platform/iflash.c`: erase,
  write, read back, one lock) instead of three copies of the same code.
- One TX gate for every transmission (tune, FT8 / FT4, CW, FM): the amateur-band, pause and power-table checks, the
  path and the state in one place (`radio_tx_open` / `radio_tx_close`). The refusals read alike in every mode
  ("<mode>: not in an amateur band we key", "... wait, pause after TX", "... no power value for this frequency").
  FM now holds a channel's whole width inside the band also at the gate. Tone keying (FT8 / FT4, calibration, tune)
  is the radio's own (`radio/tonetx.c`); the three calibrations (band, CW, grid) count their keys alike; every key
  turns the BK4829's FSK modem off (only FM did).
- The radio runs the apps that transmit (FT8 / FT4, the CW keyer, FM) as clients registered at start, not by name;
  the CW keyer and its timing moved from the radio to the CW app (`apps/cw/cwtx.c`, `cwkey.c`).
- The receiver's audio service (`rx.c`) and the FT8 / FT4 decoder (`ftxdecode.c`: the decode task, call hashes, the
  messages) are separate files.
- Each mode app starts, stops and keeps its state through its own operations (`app_ops_t`, `apps/<name>/<name>app.c`,
  the HF receiver's in `apps/hfrx/`); the UI no longer starts the apps by name. The WSPR, FM and HF receiver / CW
  screens are files of their own (`ui/ui_wspr.c`, `ui_fm.c`, `ui_hfrx.c`).
- The settings that are a choice from a list (power, CQ, calibration, Idle stop, GPS, CW keyer, TX timeouts and the
  rest: 22) are described once (`core/setdesc.c`): the check at start, the console's `set` and the menu use the same
  values, names and defaults. A value the menu does not offer is refused by `set` too (`tot` only 0, 2, 4, 6, 10,
  15, 30); a setting read at start with a value not on its list gets its default (before: only some were checked,
  and a bad power, CQ or caller pick reset every setting). `set power` and the others take the names or the stored
  value as before; `set cq` also takes plain, dx, pota, test; `set tot` also off.
- `info`: the GPS line ends with `rx_err N`, the UART overruns seen (a byte lost drops its sentence).
- The battery shows in volts on the top line by default (Settings, General, Battery: percent still there).
- HF receiver: AM, USB and LSB only; CW belongs to the CW app (OK no longer steps into CW). Console `hf` takes
  am|usb|lsb in the HF receiver and cw in the CW app, where it also keeps to the amateur bands as the screen does.
- HF receiver: the key line fits the screen (BACK Home was cut off); # is still help.
- WSPR receives only, marked beta: its transmitter is gone (key 0 in WSPR, the TX share setting, console `wsprtx`
  and `set wsprtx`, WSPR TX on 10 m / 2 m / 70 cm and its HIL tests). WSPR needs a frequency held to well under
  1 Hz for 2 minutes, more than the radio gives reliably.
- One way to type text everywhere: callsign, locator, Custom frequencies, the clock and FM memory names all take
  letters from 0-9 as on a phone, the knob or UP/DOWN step the character under the cursor, LEFT/RIGHT move it and *
  deletes the character before it. The callsign and locator could only be stepped with the knob before, and LEFT
  deleted in an FM name. Typing a frequency on the HF, CW and FM screens: * deletes a digit. Manual: "Typing text".
- CW: amateur bands only (160 m to 10 m, the region's edges). A/B/C goes to the next one at the start of its CW
  segment (it went through broadcast bands and CB), the knob stops at the band edge, a typed frequency outside one
  is refused.
- CW: the waterfall's scale counts Hz from the frequency shown (-250 ... 0 ... +250 with the 500 Hz filter; 0 is
  where you transmit, the RIT added), not the audio frequency.
- HF receiver and CW: no SNR on the screen (the chip's figure said nothing useful there).
- FM: * in memory mode deletes the memory shown (asks first). In VFO mode * stores, starting on the memory V/M
  left (to store it back after changing its tones or shift) unless a new frequency was set since.
- One way to reach settings in every app: OK held opens the settings of the app on screen (FT8 / FT4, CW, FM;
  elsewhere all of them), and BACK returns to the app. OK alone does the same on the CW and FM screens, and on the
  FT8 / FT4 list with nothing selected. # is help on every screen, Home and the apps included.
- Settings reorganised: the first page holds what every mode uses (Callsign, Locator, Region, TX power), then
  FT8 / FT4 (now with Frequency and Custom freqs), CW, FM, General (Clock, GPS, Tune signal, display) and Advanced.
  Gone: QSO log (the Log tile opens it), Speaker, Waterfall (key 1 in FT8 / FT4), Save now (leaving the menu saves),
  WSPR TX (WSPR receives only) and FM power.
- One TX power for the whole radio: FM uses Settings > TX power too (the per-VFO FM power is gone; FM memories no
  longer keep a power). The settings are reset once (new layout).
- "TX time limit" (CW, FM) is now "TOT", described as the longest single transmission; the FT8 / FT4 "TX timeout"
  is now "Idle stop".
- FM Width shows "Narrow (12.5k)" / "Wide (25k)"; steps show one way everywhere (10 Hz, 500 Hz, 1k, 6.25k, 12.5k).
- CW screen: the waterfall shows the filter's width around the pitch, smaller, with a scale that marks the
  filter and the pitch; five rows of decoded text, wrapped at words. LEFT / RIGHT choose the step (10 Hz to 5k),
  * zeroes on the strongest signal in the filter (and turns the RIT off), OK opens Settings > CW.
- FM: 0 switches VFO B between 70 cm and 10 m (was #), and deletes a memory while storing.
- FM: each VFO has its own squelch (Settings > FM, SQL in the VFO's RX row; console `fm a|b squelch N`). The
  selected VFO has a yellow header and bar; the header shows VFO or the memory (M05) and the width by name and kHz
  (Narrow 12.5k, Wide 25k). Console `fm` shows each VFO's memory (`mem 5`, 0: VFO mode).
- FM memories get a name on the radio: * chooses the memory, OK, then the name typed as on a phone (a key again
  within a second: its next letter; RIGHT keeps the letter, LEFT deletes), OK stores. Stored back to itself, a memory
  keeps its name to edit (it was cleared). Deleting another memory no longer leaves memory mode.
- Console `cw trace` / `cw blocks` (test): the CW decoder's last marks and spaces (10 ms blocks) and their level
  over the noise, or its last 512 blocks with the threshold (absolute dB).
- FM: a VFO shows RX and TX rows the same way (frequency, squelch or offset, sub-tone);
  a loaded memory shows its name big and the frequency small. Tones are named Sub-tone TX / RX and show as
  "88.5 Hz" or "DCS 023N". The settings are reset once (new layout).
- Console: `set call -` / `set grid -` clear the callsign / locator; `info` shows the settings page on screen
  (`menu ft8`, `menu cw`, ...; `-` off the menu).
- HIL tests follow tests/hil/MATRIX.md (RX and TX by band and mode, plus system tests): one test per cell
  (`rx_ft8_10m`, `tx_fm_2m`, ...), quick and full made from the cells, `report.md` starts with the same tables.
  Every transmit test keys at High; a radio without a callsign gets SP9ABC for the run. New: 40 m receive (FT8,
  FT4, WSPR, CW, SSB / AM), FT4 / WSPR on 2 m and 70 cm, FM per band with DCS (receive and transmit), the tune
  signal per band, TOT, Low / Medium / High, quick menu and help, FM by its keys (`fm_keys`).
- TX time limits per mode: FT8 15 s, FT4 7 s, tune 30 s (fixed); CW 1 minute and FM 3 minutes by default, set in
  Settings > CW / FM > TOT (30 s to 10 minutes; console `set cwtot` / `set fmtot`, seconds).
- FT8 and FT4 on 2 m (144.174 / 144.170 MHz) and FT8 on 70 cm (432.174 MHz), WSPR on 2 m (144.489) and 70 cm
  (432.300): the BK4829s receive (both sidebands) and transmit there, no calibration (one chip does both). The bands
  follow 10 m in the band list. The settings are reset once (new layout). HIL cells `rx_ft8_2m`, `tx_ft8_2m` and
  their FT4 / 70 cm neighbours.
- FM transmits on 2 m and 70 cm too (within your region's band), after a spectrum measurement of the VHF / UHF
  path into attenuators: harmonics 60-73 dB down (agent-docs/vhf-uhf-tx-spectrum.md). HIL test `vu_tx_spectrum`.
- Settings > Advanced: "Receiver" is now "Chip preference" (Si4732 or BK4829 for 18-30 MHz).
- About: the band hint (best on 12 m and 10 m) is gone.
- CW Paddle is Iambic B by default (the cable console is off only while the CW app runs).
- No forced pause after a transmission any more (it was as long as the transmission): each mode keeps its own
  limit (FT8 15 s, FT4 7 s, tune 30 s; CW and FM their TOT). Calibration keys keep 2 s off.
- The display font is now the Linux console's Terminus 8x16 (bold): easier to read than the old one.
- One band plan (IARU regions 1, 2 and 3, 160 m to 70 cm) decides where the radio may transmit: inside an amateur
  band of the region, only on the bands this firmware keys (17, 15, 12 and 10 m, and 2 m / 70 cm), and never on CB
  (26-28 MHz). On 17-10 m all three regions give the same result as before.
- New setting Region (menu, under Locator; console `set region 1|2|3`, `get` shows `region=`): the IARU region whose
  band edges apply. Saved settings from older versions start with region 1.
- ADIF export leaves out BAND for a frequency outside the amateur bands (it said `11m`).
- The radio starts on a Home screen with app tiles (3 x 3): FT8, FT4, WSPR, CW, FM, HF receiver, Log, Settings and
  About. Knob or arrows choose, OK or the digit 1-9 opens. Nothing runs at start; a mode app runs from its tile and
  keeps running on Home and in Settings (its tile shows the frequency, red while transmitting). BACK on the
  receive screen clears the selection, then goes to Home; leaving Settings goes to Home.
- Console `temp`: the MCU's temperature sensor (mV, about C, and the change since the first reading).
- Console `siv <Hz> [rit Hz]` (test): smooth SSB tuning of the Si4732 (only the BFO moves; the kHz on a fixed
  28 kHz grid, moved at ±16 kHz). `sigrid` (test) measures each grid point's error on 17-10 m with the calibration
  key and takes it off (RAM only): the jump at a kHz move falls from up to 490 Hz to under 10 Hz at most points
  (agent-docs/si4732-khz-grid.md).
- Console commands that take long (`sigrid`) no longer return early when a character arrives on the console.
- Host tests (`tests/run.sh`, also in CI).
- Four Custom frequencies instead of one (Custom 1-4, 1800-30000 kHz; Custom 2-4 may be "not used"). The menu item
  Frequency (was Band) goes through the presets and the Custom ones set, as do A/B/C; Settings, Custom freqs edits
  them. Console: `band custom1`..`custom4`, `band custom [1-4] <kHz>`, `set custom1-4 <kHz|0>` (`set freq` is
  Custom 1), `get` shows `custom2=`..`custom4=`. The Workbench has the four. Saved settings from older versions keep
  their Custom frequency as Custom 1.
- The menu is now Settings, in groups: Custom freqs, FT8 (Tune signal moved here), General (Region, Clock, GPS and
  the former Display group) and Advanced.
- The status screen's calibration list shows the Custom frequency in use (or Custom 1).
- HF receiver (Home tile 6): the Si4732 as a plain receiver, AM / USB / LSB from 150 kHz to 30 MHz, with long and
  medium wave, the short-wave broadcast bands, the amateur bands and CB as bands (A/B/C), tuning steps, the
  frequency typed in kHz, the signal level and the audio waterfall. FT8 stops while it runs (no decoding, TX or
  calibration) and starts again when you switch back; switching asks first. Console `app hf`,
  `hf <Hz> [am|usb|lsb] [step Hz]`. Receive only.
- The top line shows a Custom frequency as "Cust1 27.265" (the name did not fit).
- CW (Home tile 4, a first version): the HF receiver in CW mode (a station on the frequency shown is heard at
  700 Hz) and a keyer: keys 1-4 send CQ, your call, TU 5NN, TU 73 SK; PTT stops. 17-10 m amateur bands only, at the
  TX power setting; raised-cosine keying (5 ms edges). Console `cw send <text>`, `cw wpm`, `cw weight`, and
  `hf <Hz> cw`. Sidetone, paddle and decoder came later (below).
- FT4 (Home tile 2): the FT8 app with 7.5 s slots, on the FT4 frequencies (17 m 18.104, 15 m 21.140, 12 m 24.919,
  10 m 28.180 MHz; receive only 80 m 3.575, 40 m 7.0475, 30 m 10.140, 20 m 14.080). The same screens, QSOs, a-priori
  decoding and the drift correction after our own transmission (from FT4's four sync arrays, then from the decoded
  signals). Decodes down to about -14 dB (FT8 about -19). Switching between FT8 and FT4 asks first; the waterfall
  starts empty. FT4 QSOs go in the same log (the QSO details show the mode), exported in ADIF as MODE MFSK, SUBMODE
  FT4. Console `mode [ft8|ft4]`.
- WSPR receive (Home tile 3): 2-minute periods starting at each even UTC minute, decoded about 114 s in (down to
  about -26 dB in 2500 Hz, drift up to 4 Hz). The screen lists the decodes, newest first (time, dB, audio Hz,
  message: callsign, locator, power in dBm, also the compound-callsign types); A/B/C changes band. The presets are
  the WSPR frequencies (160 m 1.8366 to 10 m 28.1246 MHz). Receive only. FT8 / FT4 and the
  automatic calibration pause while WSPR runs. Console `mode wspr` (and the stats); a decode prints `W` lines.
- Switching apps (Home or console) stops any transmission first: an FT8 / FT4 QSO, a CW message or the tuning
  carrier no longer goes on into the next app (FT8 to FT4 kept the QSO with the wrong slots).
- A stop (PTT, `halt`, Tune off) also cancels a tuning carrier or CW message asked for but not keyed yet; before, a
  stop in that moment was lost and the key went out. The tuning carrier is refused while WSPR runs.
- Console `info`: the `ui` line also shows the app Home asks about (`ask FT4`, `-` for none); app names are one word
  (`HF_receiver`). The WSPR screen is named `wspr` (was `?`).
- Hardware-in-the-loop tests in `tests/hil` (radio on its console cable, a HackRF through attenuators).
- The receive screen's top line names the mode: `FT8 28.074`, `FT4 28.180`, `WSPR 28.124` (it showed the band, so
  FT4 looked like FT8); a Custom frequency shows as `FT8 C1 27.265`.
- Console: apps as on Home. `app ft8|ft4|wspr|cw|hf|log|settings|about|home` opens one (a mode app starts, the one
  before stops, its screen opens), `app` shows the one running; `mode` and `hfrx on|off` are gone. `hf <Hz>
  [am|usb|lsb|cw] [step Hz]` tunes the HF receiver or, with cw, the CW app (was `hfrx`), `wspr [n]` shows the WSPR receiver and its last n
  decodes. `help` lists the commands by group (System, FT8 / FT4, WSPR, Radio).
- CW receive: the pitch is a setting (400-800 Hz, default 600; was a fixed 700), the receive filter is chosen from
  the Si4732's own (500 Hz, 1.0, 1.2, 2.2, 3.0 kHz; default 500 Hz; USB and LSB keep 3.0 kHz), and a RIT (±2 kHz in
  10 Hz steps) moves the receiver only. CW screen: UP/DOWN RIT, # RIT off, OK the next filter; the top lines show the
  filter and the RIT. Settings, CW (Pitch, Filter); console `set cwpitch <Hz>`, `set cwfilter <Hz>`, `cw rit <Hz>`,
  `get` shows `cwpitch=` and `cwfilter=`. Saved settings from older versions start with 600 Hz and 500 Hz.
- Nothing runs at start: the radio starts on Home with no app (no tuning, calibration or decoding, the speaker
  off; the top line says `Home`). FT8, FT4 or WSPR starts when you open it, and calibrates then if the band has no
  correction yet. Console `info` shows `app -` until an app runs.
- Each app comes back as you left it: FT8, FT4 and WSPR each keep their own band, the HF receiver its frequency,
  mode and step, the CW app its frequency and RIT. Saved 5 s after the last change (not while transmitting), also
  across a restart.
- Home tiles show their key (1-9) in the top left corner.
- **Settings are reset once** by this version (a new layout for the apps' state; development builds do not carry
  older settings over): set Callsign and Locator again.
- With the console log on, each key prints a `K key <name> press|long|release screen <screen>` line.
- CW decoder: the CW app shows the CW it hears at the pitch (two rows under the waterfall, the speed read, 5-40
  WPM); `5` clears it. Console `cw` shows it (`cwrx ... text`), `cw clear`; with the console log on, each word as a
  `K cwrx` line.
- CW sidetone: your keying heard from the speaker (DAC1, Off / Low / Medium / High), the receiver silent meanwhile.
- CW paddle: Iambic B, Iambic A or Straight on the programming cable's data lines (PC10 dit, PC11 dah); the console
  is off while the CW app runs with a keyer set. One transmission until the paddle is quiet for 10 dits.
- CW calibration: side key 1 held in the CW app (console `cw cal`) measures the receiver against our own transmitter
  with three short calibration keys and corrects it within 10 kHz (shown as `Cal +35`).
- Settings, CW: Speed, Paddle, Sidetone, Filter, Pitch, Weight (the speed is saved; console `set cwwpm`,
  `set cwkeyer`, `set sidetone`; `get` shows `cwwpm=`, `cwkeyer=`, `sidetone=`).

## 0.9.5 (2026-12-12)

### Changed
- The decoder's waterfall has 6 bits per value instead of 4 (1 dB steps up to 40 dB over the noise, then 2 dB steps
  up to 87 dB). In the slot after our own transmission more stations decode: measured on the radio with a test
  signal of 10 stations a slot, +12 dB ones 79 % -> 91 %, -12 dB ones 44 % -> 52 %; slots without a transmission
  before them as before. The receiver's wide skirts put a tone's neighbour only a few dB down, and the old coarse
  top levels gave both the same value. It needs no more RAM, and the candidate search is faster.
- After the first decodes of a slot, the drift that is left is measured on the decoded stations' own tones and
  taken out (in fractions of 3.125 Hz) before the second search. Measured on the radio with a test signal of 10
  stations a slot (320 slots each way): in the slot after our own transmission 80 % -> 96 % of the stations decode
  (-12 dB ones 55 % -> 85 %), in other slots 95 % -> 98 %; no false decodes. It takes about 35 ms a slot.
- Console `wf4 [2]` (test) is now `wf6`: the stored 6-bit waterfall (`DUMP6 ...`).

## 0.9.4 (2026-12-11)

### Added
- FM app (Home tile 5): two VFOs (A 2 m; B 70 cm or 10 m), both received at once on 2 m + 70 cm, each Active,
  Muted or Off; squelch 0-9, CTCSS (50 tones) and DCS (104 codes, normal / inverted) for TX and RX, repeater offset
  from the band plan, width 12.5 / 25 kHz, step, power, microphone gain; S-meter with a scale (S units and dBm);
  frequency typed in MHz; monitor on side key 1, squelch on side key 2;
  16 memories per band (10 m, 2 m, 70 cm) in their own flash page. PTT talks on the selected VFO (the radio's
  microphone), from any screen while FM runs; at most 3 minutes per transmission. Settings > FM; console `fm`. HIL tests `fm_rx`, `fm_ctcss`,
  `fm_mem`, `fm_tx`, `fm_shift`.
- WSPR transmit: in the WSPR app key 0 (or Settings > FT8 > WSPR TX, console `set wsprtx`) chooses the share of
  2-minute periods sent: off, 10, 20, 33 or 50 %; never two periods in a row. "CALL LOC4 dBm" (power: Low 30,
  Medium 33, High 37 dBm, an estimate) at a random audio frequency 1420-1580 Hz; the key lasts 110.6 s. Console
  `wsprtx [Hz|off]` sends in the next period. HIL test `wspr_tx_decode` (WSJT-X's wsprd).
- PocketFox now runs only with 224 KB of RAM. At its first start, before the screen lights up, it sets the radio's
  processor from 96 KB (the factory setting) to 224 KB and restarts. The extra memory is tested at every start. If
  either fails, the screen says *PocketFox memory error* (after 10 tries, counted in flash; `OK` tries again).
  Console `ram`.
- Memory tool (`pocketfox-memtool-<version>.btf`): sets the radio back to 96 KB before going back to the original
  firmware; it then says *Now you may install stock firmware back*. Install page: *Install the memory tool*;
  `tools/flash.py` takes it too. Manual, home page and README explain going back.
- Side key 1 held: calibrate now.
- CQ slot: menu *FT8, CQ slot* (the next one, 1st, 2nd); side key 2 switches 1st / 2nd, also while calling CQ.
  Console `set cqslot next|1st|2nd`; a list in the Workbench.
- Key `1` on the receive and QSO screens: the big waterfall with the cursor on your TX freq (knob, `OK`); key `3`:
  TX freq back to auto (a free spot).
- Menu *Advanced, Calibration*: *off*, *start* (start-up and band change only), *15*, *30* (the default, as the old
  *auto*) or *60 min*. Console `set calauto off|start|15|30|60`; a list in the Workbench.
- Menu *Advanced, RX gain*: *chip's AGC* (the default, as before; now held while we transmit) or *per slot* (a
  test: the receiver's own AGC and automatic audio level off, the gain set between slots from the last slot's noise;
  it loses weak stations next to strong ones). Console `set agc chip|slot` and `agc` (state; for tests a fixed
  gain); a list in the Workbench.
- Menu *Advanced, Receiver*: *Si4732 (SSB)* (the default, as before) or *BK4829 (DSB)*, experimental,
  18-30 MHz. The Si4732's clock drifts after each of our transmissions and the next slot decodes less; the BK4829
  hears both sidebands (about 2-3 dB more noise) but stays on frequency, and needs no calibration. The screen explains it under the list.
  Console `set rx si|bk`; a list in the Workbench.
- Menu *Advanced, Drift fix*: the receiver's drift in each slot (the Si4732 after our own TX, up to 2-3 Hz/s and
  100 Hz over minutes) is measured from the FT8 sync patterns of all stations in the slot together and taken out
  before decoding (*Costas*, the default). Slots right after our CQ decode about 70 % of the stations instead of
  about 47 %. *Line* and *piecewise* (the older segment methods) and *off* stay for tests. Console
  `set drift costas|line|piecewise|off`; a list in the Workbench.
- Console `wf4` (test): the last slot's waterfall as the decoder stores it, without stopping the waterfall; `wf4 2`
  the 3.125 Hz plane.
- Console (tests): `siprop` sets a Si4732 property; `dectune` takes the sync gate, LDPC early stop, repeat skip and
  half-tone retry; after each slot a `P` line gives the decoder's time per stage.

### Changed
- The decoder is about twice as fast (a slot with 10 stations: about 0.6-0.9 s instead of 2 s, after our CQ 0.9-1 s
  instead of 2.4 s), so it no longer runs out of time before the weaker candidates. It drops candidates with too
  few sync symbols right (as WSJT-X), stops LDPC early on a candidate that will not converge, does not try the same
  position again after subtracting the decoded signals, and runs above the screen. The search after subtraction now
  runs if 250 ms of the budget are left (was 500 ms).
- The decoder works at 3.125 Hz (was 6.25 Hz): it searches at 6.25 Hz, moves each candidate to the best 3.125 Hz
  position and decodes there. About 0.6 dB more sensitive (host bench), no slower. Console `wfosr 1` goes back.
- *Tune signal* moved from *Advanced* to the main menu, between *TX power* and *FT8*.
- Calibration at start-up runs first thing, without waiting for the start of a slot. After a band change (band key
  or leaving the menu) it waits 10 s after the last change, so stepping through the bands no longer calibrates too
  early. A calibration that runs into the next slot skips decoding that slot too.
- While we transmit, the receiver gain is held and the click blanker starts again 0.4 s after receiving resumes.
- While we transmit, the waterfall shows plain dark lines with one line where we send, not our own (much too
  strong) signal.
- *Follow signals* moves the clock at most 0.1 s a slot, and at most 1 s in all from a time set by the PC, GPS or
  hand. Stations with a bad clock had pulled it a second back.
- README and home page: a FAQ on the slot after our own transmission (the receiver's drift from heat); 224 KB
  of RAM in the FAQ, the RAM size option byte and the flash used in Safety; 2 m and
  70 cm are no longer planned (PocketFox stays on HF).
- Manual: a warning that the BK4829 receiver is experimental; the Status screen line by line; the manual, the README and the FAQ explain why the signal level reads
  far too high.

### Fixed
- The slot after our own transmission decoded nothing, even stations at +12 dB: our transmitter warms the receiver's
  clock crystal and its frequency then moves by about 30 Hz in 20 s, so every FT8 tone smears across several others.
  The decoder now measures that drift from the slot's waterfall and takes it out first (see *Drift fix* above).
- Strong stations between two 3.125 Hz bins, where their tones blur into the next ones, were often lost after our
  CQ: a candidate that fails is now tried once more with each tone read together with the bins half a tone either
  side. After our CQ, +12 dB stations went from 63 % to 83 % decoded (radio test, 8-10 slots).
- Very strong stations (about +40 dB SNR and up) were often not decoded: the waterfall stored for the decoder
  topped out 60 dB above the noise. It now goes to 76 dB.
- Calibration no longer swings by about 170 Hz from one run to the next on 10 m (less on other bands): a new
  correction moved the receiver to the next kHz, which has an error of its own. Now it moves only the fine tuning.
- A calibration right after start-up, before the first slot, measured nothing (no tone).

## 0.9.3 (2026-12-10)

### Added
- QSO log on the radio (menu *QSO log*, `OK`): the list newest first, each QSO in full (locator with distance and
  bearing, date and time, frequency, reports), deleting one QSO (`*` in its details) or the whole log (`*` on the
  list), each after a question. Console `log del <number>`; in the Workbench, a *Delete* button on each QSO of
  *Show log*.

### Changed
- `PTT` turns TX off from any screen: a transmission on the air stops at once, a message waiting for its slot is
  cancelled, and the tune signal stops. It never starts a transmission. The receive screen shows `PTT Stop TX`
  while a message waits or goes out, and the TX line says it every few seconds on every screen (`PTT` drawn as a key).
- Band and frequency chosen in the menu take effect when you leave the menu, with one retune and one calibration,
  instead of at every step while scrolling through the bands.
- `BACK` no longer stops a transmission: it only goes back, so leaving the menu during a QSO does not end it.
- Web pages: body text is justified and as wide as the notes and tables; the tab icon is the fox alone.

### Fixed
- Counting the QSOs (menu) no longer reads the log's flash while a sector of it is being erased, which can
  stop the processor.
- Console `wf` (test): the size in its header is the real one (`DUMP <bytes> <blocks>x<row>`); it still said the
  size from before the decoder went up to 3000 Hz.

## 0.9.2 (2026-12-10)

0.9.1 was never released: its changes are listed here, with 0.9.2's.

### Added
- Battery in the top line as a percentage or a voltage (`8.0V`): menu *Battery*, the Workbench's Settings tab,
  console `set bat percent|volts`. Old settings keep the percentage.
- Late replies: a transmission chosen after its slot started still goes out in that slot, in step with the slot,
  from the symbol that is due (the part already past is left out, as if the message had started on time). Up to
  half a second late the whole message goes out. Before, a reply had about half a second after the decode, and
  otherwise waited 30 seconds. A reply that started very late does not count as one of the 6 tries.
- The line above the keys counts down to the next transmission (`DL1ABC msg 1 in 12s`, `CQ now, 1500 Hz`).
- Clock screen (menu *Clock*): the time in UTC, the date, who set it, and setting date and time by hand; the clock
  starts when OK is pressed. *Follow signals* (was menu *Clock*) moved there.
- Speaker (menu *Display*, Workbench, console `set speaker off|on`): the received audio on the speaker, level by the
  radio's volume knob; silent while transmitting, calibrating and tuning. On by default.
- Weaker signals decode: on the bench, half the stations decode at about -17 dB (was -15 dB), and messages to
  you a little lower still:
  - messages to you, and in a QSO from your partner, are tried again with the known calls filled in;
  - a second, slower decoding method for the strongest candidates that the first one misses (checked for false
    decodes on 1200 slots of noise: none);
  - the decoded stations are taken out of the waterfall and the slot searched again for weaker ones under them;
  - clicks (power lines, ignition, switching) are blanked before decoding;
  - the candidate search is 3 times faster, so all of this fits before the next slot.
- GPS (menu *GPS*, console `set gps off|time|locator`, off by default): the radio's GPS module sets the clock
  (date and time) with no computer, and with *time+locator* keeps your locator (4 or 6 characters, as entered).
  The Clock screen shows the GPS state; `info` too. Without a pulse-per-second line the clock it sets is within a
  few tenths of a second; Follow signals fine-tunes it.
- Receive-only presets 160 m (1.840), 80 m (3.573), 60 m (5.357), 40 m (7.074), 30 m (10.136) and 20 m
  (14.074 MHz), in the menu, on `A/B/C`, in the Workbench and on the console (`band 40m`); bands go in order of
  frequency. Old settings keep their band.
- Receive from 1.8 MHz on the Custom band (was 18 MHz), untested. Below 18 MHz nothing transmits or calibrates:
  *RX only below 18 MHz* shows on the receive screen and while the frequency is chosen, and replying or calling
  CQ there says so at once. The receiver's correction comes from a band calibrated above 18 MHz.
- Console `dectune` and `usd` (test commands): decoder settings for measurements, and the MCU option bytes and
  flash protection (read only).

### Changed
- New name: PocketFox (firmware PocketFox-RT950Pro, files `pocketfox-rt950pro-x.y.z.btf`; the repository and the
  web pages moved to github.com/lycanananas/PocketFox-RT950Pro). The installers still take older PocketFoxFT8
  firmware files.
- Signals are decoded from 200 to 3000 Hz above the dial (was 200-2500 Hz): stations in the upper part of the
  FT8 window were never decoded. The waterfall shows the same range.
- The processor runs at 240 MHz (was 120 MHz, as the original firmware): decoding a busy slot takes about half the
  time, so strong slots no longer run out of decoding time.
- Signal level in dBm on the receive screen (line under the band) and on the Status screen; console `stat` shows
  it too (`rssi`). Shown as dBm or S units (S9 = −73 dBm): menu *Display*, *Signal*, the Workbench, console
  `set signal dbm|s`. It is the receiver chip's own reading, not calibrated against a signal generator yet. Its
  colour says how loud the band noise is: green S3 or less, yellow S4-S5, orange S6-S7, red S8 and up.
- *TX audio* is now *TX freq* (menu, Workbench, QSO screen, waterfall): how far above the dial you transmit.
- The clock shows UTC with a `Z` (`12:34:56Z`) in the top line, on the list and on the other screens.
- Two lines of key hints at the bottom of every screen (receive screen: `0 Filter: All`, `* Call CQ`, `OK Reply`,
  `OK long Menu`, `# Help`); the TX line moved one row up.
- Receive screen: `OK` replies to the selected message at once and you stay on the list (calling CQ too);
  `RIGHT` opens the message details, `LEFT` the QSO screen. Filter `0`: all / CQ only (messages to and from you
  always show).
- A short press of `OK` acts when the key is released, so holding it for the menu does nothing else.
- Menu: the essentials first (Callsign, Locator, Band, Frequency, TX power), then the groups *FT8* (TX freq, CQ
  type, Pick caller, After QSO, Auto reply, TX timeout), *Display* (Signal, Battery, Backlight, Speaker, the big
  waterfall) and *Advanced* (Calibration, Tune signal, Console log, Save now), then *Clock*, *GPS*, *QSO log*, *About*.
- `A/B/C` changes the band only on the receive screen and shows which band.

### Removed
- `PTT` and the side keys do nothing any more (they turned TX on and off). `BACK` stops a transmission.
- Number keys `1`-`6` (chose the next message and opened the QSO screen); on the QSO screen `UP`/`DOWN` choose.
- `BACK` on the receive screen no longer turns TX off; it only unselects.

### Fixed
- `V/M` on the Status screen goes back to the receive screen (it opened Status again).
- Console `set`: out-of-range numbers (`set power`, `set cq`, `set pick`) are refused instead of breaking the
  stored settings, which were then reset at the next power-on; the switches also take words (`set speaker on`,
  `set bat volts`, `set power high`).
- TX freq is 200-2400 Hz everywhere (the menu started at 300 Hz, the Workbench said 2500 Hz).
- The QSO line on the receive screen fits the 30 columns with long callsigns.
- Calibration is skipped in the top kilohertz below 30 MHz, where its key would go over 30 MHz.
- A late decode corrects the message being sent: the same report was sent again after the other station's RR73,
  because the radio picked its next message just before the sequencer had read the slot (worst with the console
  log on). It now waits for the sequencer, at most until the whole message can still start on time; if the decode
  comes later, the rest of the message being sent is swapped for the right one. In a QSO only the end of a message
  differs (from about 4.7 s into the slot), so the swap still makes a clean message.
- Long and compound callsigns: the other station's call stays known through a QSO on a busy band, instead of
  turning into `<...>` after a few slots (the list of recent calls keeps the ones still in use).
- Menu *About* shows the full build version with the commit (`v0.9.2-1a2b3c4`, `*` for uncommitted changes), the
  same as the start screen, so a test build is not mistaken for a release.
- Console `tone`: a frequency range or row count out of bounds is refused instead of reading past the FFT buffer.
- The waterfall starts right after power-on, instead of at the start of the first slot (up to 15 s later).
- The speaker stays silent until the start screen is gone.
- Installing (tools/flash.py, the Install page): the SSB patch could be left out when the firmware itself
  happened to hold the patch's marker at a 1 KB boundary, so the radio could not receive. The patch is now
  recognised only by its length and checksum.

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
