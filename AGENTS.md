# Rules for agents working in this repository

## Writing (code, comments, UI, docs, web page)

- English everywhere in the repository.
- Plain words, no ham slang: "Frequency" not "QRG", "Locator" not "grid", "TX timeout" not "TOT". **CQ and QSO are
  fine** and stay as they are.
- Neutral examples. Use made-up callsigns with real prefixes and an ABC-style suffix: `SP9ABC`, `DL1ABC`, `G4ABC`,
  `OZ1ABC`. Never use real people's callsigns (no names, no well-known calls) in docs, examples, comments, tests or
  mock-ups.
- No branding. Name a product or company only where it is needed to identify hardware or give credit (the radio
  model, chip names, libraries in the licence section). No manufacturer names in marketing text, no third-party
  logos, no "like program X" comparisons; describe the behaviour instead. Don't name other RT-950 firmware
  projects. Amateur radio activity programs (POTA, SOTA, IOTA...) are fine.
- Browser support for the web tool: desktop browsers with Web Serial, Firefox 151+ or Chromium-based 89+.
- The web page (docs/) uses a dark theme. Settings show the essentials first (callsign, locator, band); everything
  else goes under "Advanced".
- In the manual, calling CQ comes before answering a CQ.
- Every user-visible change goes into CHANGELOG.md. The version base is `project(... VERSION x.y.z)` in
  CMakeLists.txt; builds add the commit and `-dirty` (cmake/version.cmake).
- After a UI change run `sim/build.sh` and commit the new `docs/img/screens/*.png`; text must fit 30 columns.

## Hardware safety (never relax these)

- Never write the radio's calibration data, the MCU option bytes or the SPI flash (SPI is read-only).
- Never touch the bootloader area 0x08000000-0x08003000; never redistribute the stock bootloader.
- MCU flash the firmware may write: settings page 0x080FF800 and QSO log 0x080F8000-0x080FF7FF. Leave the page at
  0x080F0000 alone. The program stays below 0x080F0000 (linker LENGTH 948K).
- RF relay: switch only when muted, 10 ms settle, at most 10 switches per minute.
- PA: drive <= 0xFA (the factory HF High level; Low / Medium / High come from the radio's table at SPI 0xF190);
  FT8 messages (key <= 15 s) and the tuning carrier (key <= 30 s) only inside the
  17/15/12/10 m amateur bands; short calibration keys (<= 2 s) anywhere 18-30 MHz; pause after a key >= the key
  length.

## What must not be committed

- Stock firmware, flash dumps, the Si4732 SSB patch (`patch/*.c`), prebuilt images that contain it.
- Code copied from projects with incompatible licences. Other RT-950 projects may be studied for hardware facts,
  but our code is written from those facts. The project is GPL-3.0-only.
