<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->

# Rules for agents working in this repository

## Writing (code, comments, UI, docs, web page)

- English everywhere in the repository.
- Plain words, no ham slang: "Frequency" not "QRG", "Locator" not "grid". **CQ, QSO and TOT are fine** and stay as
  they are (TOT: the longest single transmission, CW and FM; the maintainer, 2026-12-21).
- Neutral examples. Use made-up callsigns with real prefixes and an ABC-style suffix: `SP9ABC`, `DL1ABC`, `G4ABC`,
  `OZ1ABC`. Never use real people's callsigns (no names, no well-known calls) in docs, examples, comments, tests or
  mock-ups.
- No branding. Name a product or company only where it is needed to identify hardware or give credit (the radio
  model, chip names, libraries in the licence section). No manufacturer names in marketing text, no third-party
  logos, no "like program X" comparisons; describe the behaviour instead. Don't name other RT-950 firmware
  projects. Amateur radio activity programs (POTA, SOTA, IOTA...) are fine.
- Browser support for the web tool: desktop browsers with Web Serial, Firefox 151+ or Chromium-based 89+.
- The web page (docs/) uses a dark theme. Settings show the essentials first (callsign, locator, band, TX power);
  everything else goes under "Advanced". On the web page, link to `tools/README.md` instead of quoting terminal
  commands.
- In the manual, calling CQ comes before answering a CQ.
- Names and titles that belong together are written the same way everywhere (screens, web page, docs, console),
  punctuation included: `PocketFox memory tool`, `PocketFox memory error` (no colon after PocketFox). Before adding
  a title, look at the existing ones and copy their pattern; after a change, grep for the old spelling.
- Every user-visible change goes into CHANGELOG.md. The version is `project(... VERSION x.y.z)` in CMakeLists.txt
  plus `PF_PRERELEASE` ("rc1": `x.y.z-rc1`, a release candidate; `tools/version.sh` prints it); builds add the
  commit and `-dirty` (cmake/version.cmake).
- The manual is a page per topic (`docs/manual*.html`); `docs/js/manual.js` lists the pages (the side menu and
  previous / next) and sends old `manual.html#anchor` links on to the page that has the anchor now. A new page goes
  into that list; a moved anchor into its `MOVED` map.
- After a UI change run `sim/build.sh` and commit the new `docs/img/screens/*.png`; text must fit 30 columns.
  `tools/check_text.py` (CI runs it) measures every fixed message a screen row shows (toasts, refusals, errors,
  menu hints); a new kind of message shown on screen gets a pattern there.

## Replies to the maintainer (2026-12-22)

- Chat in Polish (English terms are fine); everything in the repository stays English.
- One list, numbered straight through (1, 2, 3 ... across all sections, never restarting), so the maintainer can
  answer by number ("1 ok, 2 no, 3-5 later").
- Short, concrete points: what, where, the result. No filler, no recap of what was already said.
- Short section headings are fine; a question for the maintainer is its own numbered point or the last line.

## Typing text on the radio (the maintainer, 2026-12-21)

- **Every text field in the whole UI is typed the same way**, through `src/ui/textedit.c` (`tedit_*`, and
  `tedit_key()` in ui.c for the key mapping): callsign, locator, Custom frequencies, the clock, FM memory names, the
  Log app's form, and any field added later. Never write a field's own key handling.
- The keys, everywhere: **0-9** letters as on a phone (the same key again within 1 s takes its next letter; only the
  characters the field allows are offered), **knob / UP / DOWN** step the character under the cursor, **LEFT /
  RIGHT** move the cursor (RIGHT also closes a letter), **\*** deletes the character before the cursor (in a fixed
  layout like the clock it only moves back), **OK** done, **BACK** back. The cursor is the underlined character.
- The chips while typing say so (`0-9 Letters`, `UD Char`, `LR Move`, `* Delete`). Quick number entry (the HF and FM
  frequency typed straight on their screens) keeps its digits and also takes `*` as delete.
- The manual's "Typing text" section describes it once; other sections link to it.

## Source layout

- `src/` folders by layer (README, Layout): platform, drivers, radio, services, apps, ui, core, memtool. New code
  goes where its layer is; a driver does not call an app, the radio does not depend on the UI. Each folder is in
  the include path (CMakeLists.txt `PF_INC`, `sim/build.sh`): include by file name.
- `apps/ftx/` is the FT8 / FT4 app (one receiver, decoder, transmitter and sequencer for both: `ftx` names, the
  mode from `rx_ft4()`); a new mode app gets its own `apps/<name>/`.
- `services/` holds system services any app or the UI may use, and that know no mode's rules: `qlog` (the QSO log:
  mode apps write it, the Log app and the console read and delete) and `console` (the cable console: `cmd.c` reads the
  lines and has the system commands; an app's commands are its own group, `apps/<name>/<name>_cmd.c`, the radio's in
  `console/cmd_radio.c`, all listed in `cmd.c`'s `groups`; the console reaches into every layer, as a debug tool
  may). The console switches apps only through the UI task (`ui_open_app`), as Home does.
- FM's VFO and memory rules live in `apps/fm/fmvfo.c`; the FM screen and `fm_cmd.c` only call it.
- A setting that is a choice from a list goes in `core/setdesc.c`'s table (values in the menu's order, console
  names, default); the load check, `set` and the menu read it from there, never a range of their own.
- What a mode app does when it starts, stops and keeps its state is the app's own `app_ops_t` (`core/appops.h`,
  `apps/<name>/<name>app.c`); the UI switches apps through it (`ui_run_app`), never by the app's name. An app's
  screen and keys are `src/ui/ui_<app>.c` (what they share with `ui.c`: `ui_int.h`; listed as cold code in the
  linker script by `*ui_*.c.obj`).
- Every transmission opens and closes at the radio's TX gate (`radio_tx_open` / `radio_tx_close`, `radio_app.h`:
  amateur band, pause, power table, path, state) and keys with `txleak`; tones are keyed with `radio/tonetx.c`.
- Known exceptions, to be removed rather than added to: the radio uses the FT8 app for calibration and the tune
  signal (`rx` tone measurement and skipped slots, `qso_halt`; listed in `src/radio/radio.c`); the radio task runs
  the apps that transmit as clients (`radio_client_t` in `radio_app.h`: FT8 / FT4 `ftxradio`, the CW keyer `cwtx`, FM
  `fmradio`), registered by `main.c`, never by name; `rx.c` (in `apps/ftx/`, its decoder in `ftxdecode.c`, what both share in `rx_int.h`) is the audio service every receiver uses (`radio/agc.c`
  reads `rx_stats`, the CW and WSPR apps include `rx.h`); `core/app.h` includes `hfrx.h` and `core/app.c`
  `txleak.h` and `fmtone.h` (settings of those apps); `apps/fm/fm_cmd.c` includes `ui.h`; the CW console commands
  live in `console/cmd_radio.c`; `drivers/gps.c` reads and writes the settings (`app.h`: GPS mode, locator, clock)
  and `drivers/keys.c` includes `app.h` for a task priority only, and `gps.c` saves the locator only when
  `radio_busy()` is false; `platform/eopb0.c` refuses while `radio_busy()`;
  `drivers/dac1.c` asks `txleak_pa_keyed()` (radio) before it drives the PA (DAC2), a safety check;
  `platform/memsetup.c` draws the memory error screen and reads the keys (`lcd`, `keys`); the radio reads the
  settings (`app.h`, in `core/` with `main.c`). `console.h` (log and panic output) may be included from any layer.

## Licence headers (SPDX)

- Every file starts with SPDX tags, in the file's own comment style (after a `#!` line, after `<!DOCTYPE html>`):

      SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
      SPDX-License-Identifier: GPL-3.0-only

- Code from elsewhere keeps its own licence and copyright holder next to ours: `src/apps/ftx/ftxdec.c` is MIT (ft8_lib),
  `src/drivers/font8x16.c` is Terminus Font 4.20 (Dimitar Toshkov Zhekov; GPL-2.0-or-later, used under
  GPL-3.0-only). Files that cannot carry a header (images, `tools/logo.txt`) are
  listed in `REUSE.toml`. Licence texts live in `LICENSES/`.
- Generators write the tags into what they generate (`tools/gen_logo.py`, `tools/gen_font.py`).
- `reuse lint` must pass (CI runs it). No e-mail addresses in the tags.

## Branches and releases

- Work on `dev` (or a branch merged into `dev`).
- For now (the maintainer, 2026-12-22): `feature/v0.9.6` is the "predev" branch. Feature branches are cut from it
  and merged back into it; nothing is merged into `dev` until the maintainer says so.
- New features and research go on a `feature/<name>` branch cut from `dev` (for example `feature/BK4829-receiver`),
  pushed to GitHub and merged back into `dev` when done; small fixes may go straight to `dev`. Never commit or push to `main` directly, except a docs update (below):
  `main` holds "Release x.y.z" commits made by `tools/release.sh` (a push of one starts the release workflow) and
  "Docs update" commits.
- Only the maintainer starts a release. Agents may prepare one on `dev` (version in CMakeLists.txt, dated CHANGELOG
  section) when asked, but do not run `tools/release.sh`.
- **Docs update** (web page and documentation only, no release), when the maintainer asks for one:
  1. Fix the text on `dev`: `docs/` and documentation files (`*.md`, never `CHANGELOG.md`), nothing in `src/`.
     Text must describe the released firmware (the newest release, a release candidate included), not unreleased
     changes on `dev`.
     Commit on `dev` and push.
  2. Put the same files on `main`, as a commit on top of the last one (fast-forward, never force):
     ```sh
     git fetch origin
     git worktree add --detach ../pf-main origin/main
     cd ../pf-main
     git checkout origin/dev -- docs AGENTS.md            # the paths changed in step 1
     git diff --cached --stat                             # only those paths
     git commit -m "Docs update: <what>"                  # never starts with "Release "
     git push origin HEAD:main
     cd - && git worktree remove ../pf-main
     ```
  3. The push starts `release.yml`, which for a "Docs update" skips the firmware and runs only its `site` job (the
     same one a release uses): the web page (GitHub Pages) is always published from `main`, never from `dev`, with
     the releases' firmware (`tools/site.sh`: the latest stable and a newer release candidate; refused if `src/`
     differs from the newest release). Check the run and the live page.
     The next `tools/release.sh` still squashes `dev` on top of it.
- Library versions are pinned in `tools/fetch_deps.sh`; change a pin only on purpose, in its own commit.
- CI must stay green: no compiler warnings in our code, the simulator renders, `reuse lint` passes.
- Every change that runs on the radio: `tests/run.sh`, then on the bench `tests/hil/hil.py --suite quick` (with
  `--hackrf --tx --atten-db 60`) against the flashed build; `--suite full` before a merge to `dev`. A new feature
  brings its own HIL test (`tests/hil/README.md`). A test sets back every setting it changes (the runner checks).

## Technical findings (agent-docs/)

- Hardware and firmware findings (measurements, register behaviour, what works and what does not) go to
  `agent-docs/`, one Markdown file per topic, listed in `agent-docs/README.md`. Written for the public: plain English,
  what was measured, how (set-up, levels, commands), the numbers, the conclusion, and open questions. Corrections
  are made in place (say what was wrong), not appended as contradictions.
- Keep it factual and reproducible; no personal data, no third-party code or firmware dumps (register values and
  measured facts are fine, with the source named).

## Hardware safety (never relax these)

- Never write the radio's calibration data or the SPI flash (SPI is read-only).
- MCU option bytes (user system data, 0x1FFFF800): the only code that writes them is `eopb0_set()` in
  src/platform/eopb0.c (SRAM 96 KB <-> 224 KB), approved by the maintainer on 2026-12-10. Its callers: `memsetup_boot()` at
  start (PocketFox switches to 224 KB; the memory tool src/memtool/memtool.c sets 96 KB back), approved 2026-12-11, and the
  `ram 96` console test (it only stores a request and restarts: the write happens at the next start). It erases the user system data and programs EOPB0 (0x1FFFF810) only. Never write the FAP
  address 0x1FFFF800 (0xA5 there mass-erases the flash including the bootloader: a dead radio without SWD) and never
  call the library's `flash_user_system_data_erase()` (it may program FAP). FAP must read as stored `FFFF`; no
  transmission meanwhile; at most one write per power-on (no restart loop). No battery limit (decided 2026-12-11:
  a power loss mid-write cannot reach FAP). No other option byte, ever.
- Never touch the bootloader area 0x08000000-0x08003000; never redistribute the stock bootloader.
- MCU flash the firmware may write: settings page 0x080FF800, QSO log 0x080F8000-0x080FF7FF, FM memories page
  0x080F7800-0x080F7FFF (src/apps/fm/fmmem.c, approved 2026-12-21), and the RAM size
  counter sector 0x080EF800-0x080EFFFF (src/platform/memsetup.c, PocketFox and the memory tool). Leave the page at 0x080F0000
  alone. The program stays below 0x080EF800 (linker LENGTH 946K).
  Settings, log and FM memories are written only through src/platform/iflash.c, under its lock (`flash_write_begin`).
- RF relay: switch only when muted, 10 ms settle, at most 60 switches per minute (raised from 10 by the maintainer,
  2026-12-22).
- PA: drive <= 0xFA (the factory HF High level; Low / Medium / High come from the radio's table at SPI 0xF190);
  TX timeouts per mode (the maintainer, 2026-12-21): FT8 messages (key <= 15 s), FT4 (<= 7 s), the tuning carrier
  (<= 30 s), all fixed (WSPR receives only: its transmitter was removed on 2026-12-21); CW (one transmission, 1 minute by default) and FM voice (3 minutes by
  default) set in Settings, 30 s to 10 minutes; the MCU temperature logged in every TX test (FM with TX asked for
  2026-12-21; `txleak_start_fm`, VHF / UHF TX selects PB1 / PE7 only there) only inside the amateur
  bands `bandplan.c` marks `tx_hw` (17/15/12/10 m, and 2 m / 70 cm since their spectrum measurement of 2026-12-21,
  agent-docs/vhf-uhf-tx-spectrum.md); short calibration keys (<= 2 s) anywhere 18-30 MHz, then 2 s off. No pause after a PA key: the
  "off at least as long as on" rule was dropped by the maintainer on 2026-12-21; the per-mode key limits stay.

## What must not be committed

- Stock firmware, flash dumps, the Si4732 SSB patch, or any file that contains it (images with the patch added,
  CI artifacts, release files). The patch is added only on the user's computer, by the installers.
- Code copied from projects with incompatible licences. Other RT-950 projects may be studied for hardware facts,
  but our code is written from those facts. The project is GPL-3.0-only.
