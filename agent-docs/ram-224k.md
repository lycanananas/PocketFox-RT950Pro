<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# 224 KB SRAM on the RT-950 Pro (EOPB0)

The RT-950 Pro's MCU (Artery AT32F403A, 1024 KB flash) has 224 KB of SRAM, but only 96 KB is usable until the
EOPB0 option byte selects the larger size. This page records how it was switched on one radio, what was checked
before and after, what it costs, and how the firmware handles both sizes. Status: done on one radio on 2026-12-10;
since 2026-12-11 (branch `feature/224kb+better-decoder`) PocketFox needs 224 KB and switches by itself at its
first start.

## Facts from the reference manual (RM_AT32F403A_407 v2.06)

- User system data (option bytes): 48 bytes at `0x1FFFF800`, each byte followed by its inverse. Changing any byte
  means erasing all of them and programming the new values. Changes take effect after a reset.
- EOPB0 is at `0x1FFFF810`: bit 0 = 0 gives 224 KB of SRAM, 1 (default) gives 96 KB. The 1-to-0 change works only
  with the security library (sLib) disabled.
- In 224 KB mode only the first 128 KB of flash run without wait states (256 KB in 96 KB mode).
- FAP (read protection) is the byte at `0x1FFFF800`: `0xA5` = off, `0xFF` = on (the erased state). Writing `0xA5`
  while protection is on, followed by a reset, mass-erases the whole flash **including the bootloader**: without SWD
  that is a dead radio. Writing other values than `0xA5` there is not allowed.
- A byte whose inverse does not match sets USDERR and reads as `0xFF`, except when both bytes are `0xFF` (the erased
  state), which is accepted without an error.

## What this radio had (read with the `usd` console command)

- FAP `FF/FF`: read protection already **on** from the factory.
- Every other byte `FF/00` (default values), USDERR 0, sLib off, hardware watchdog off, EOPB0 = 96 KB.

Because FAP is already `FF/FF`, erasing the option bytes leaves it exactly as it is. The only way to brick the radio
is to program `0xA5` into FAP, so the firmware has no code path that writes that address.

## Procedure (src/platform/eopb0.c; the console command was `eopb0` on 2026-12-10)

1. Refuse unless: FAP stored as `FF/FF`, sLib off, every other byte at a default value (or USDERR set: a write cut
   short, repaired by the erase), no transmission. Until 2026-12-11 also USDERR 0 and the battery at 40 %.
2. `eopb0 224 dry`: unlock the flash and the option bytes, check the unlock flag, lock again. Nothing is written.
3. `eopb0 224 yes`: interrupts off; erase the option bytes; program `0x01FE` at `0x1FFFF810` (EOPB0 `0xFE` with its
   inverse); lock; check the readback (FAP still `FFFF`, EOPB0 `01FE`); reset.
4. Going back to 96 KB: `eopb0 96 yes` (erase only: EOPB0 becomes `FF/FF`, the default).

The library function `flash_user_system_data_erase()` is not used: when FAP is off it programs `0xA5` itself.

## Result

| Check | Before | After |
|---|---|---|
| FAP | FF/FF (on) | FF/FF (on, unchanged) |
| EOPB0 | FF/00 (96 KB) | FE/01 (224 KB) |
| Other bytes | FF/00 | FF/FF (erased, no USDERR) |
| USDERR | 0 | 0 |
| Upper 128 KB (`ramtest` command of the test build, march + address test) | - | 1000 passes, 0 errors |
| Stock bootloader updates the firmware | yes | yes |

## Firmware layout for 224 KB

- `.data`, `.bss`, the main stack and a FreeRTOS heap block stay in the first 96 KB, so the memory setup can run
  with 96 KB. The upper 128 KB (`0x20018000`-`0x20037FFF`, RAM2) holds the static `.ram2` section (the 3.125 Hz
  waterfall, 92.6 KB); what it leaves (about 37.6 KB) joins the FreeRTOS heap (heap_5, two regions). Only code that
  runs after the memory setup may use RAM2.
- The heap block in the first 96 KB is 2 KB (was 20 KB until 2026-12-11). The heap as a whole used about 20 KB (task
  stacks, queues), and 38 KB of it was never touched: RAM2's part alone holds it. The memory error screen runs
  without the scheduler and needs only the console's mutex.
- Time-critical code (`.text`: decoder, DSP, FreeRTOS, interrupts) is linked first and must end below
  `0x08020000` (a linker assert checks it); the user interface and console code (`.text_cold`) follow. On
  2026-12-11 the hot code ended at `0x080139BC`.

## How PocketFox handles the RAM size (src/platform/memsetup.c, src/platform/mem.c, from 2026-12-11)

PocketFox runs **only with 224 KB**. There is no 96 KB fallback for the receiver or the decoder.

- **At every start, before the display** (`memsetup_boot(true)`, right after the clock, the pins and the console):
  if the processor has 96 KB, write EOPB0 and restart. No screen, no question, no battery limit (see below).
- **At most 10 writes, counted in flash**: each write programs one more half-word to `0x0000` in the 2 KB sector
  `0x080EF800` (outside every program image; the linker keeps the program below it). After 10 writes without the size
  changing, PocketFox stops and shows *PocketFox memory error* on the screen (and on the console, red LED) instead of
  writing again: no restart loop, no wear on the option bytes. The sector is erased once the size is right, and when
  the error is shown, so `OK` on the error screen (or turning the radio off and on) tries again. (A first version kept the count in RAM that a
  reset does not clear; dropped, because the stock bootloader runs after every reset and may use that RAM.)
- **Then** (`mem_init()`): RAM2 gets one march pass and one address pass (a few ms), the static `.ram2` section is
  cleared like `.bss`, and the FreeRTOS heap gets its two regions. A RAM2 failure shows the error screen.
- **Going back to the original firmware**: the *memory tool* (`pocketfox-memtool-<version>.btf`, src/memtool/memtool.c, about
  20 KB) is installed like PocketFox (install page, or `tools/flash.py`). It runs `memsetup_boot(false)`: sets 96 KB
  and restarts once (the same counter and error screen), then shows *Now you may install stock firmware back* and
  answers `ram` on the console with
  `ram 96 KB, ready for the original firmware`. The install page installs it and waits for that answer. The
  original firmware is then installed with its own tool (the page takes PocketFox images only).
- Console in PocketFox: `ram` (size, RAM2, heap). `ram 96 yes` is a test: it does not write the option byte while
  the program runs; it stores a request in the counter sector (half-word at offset `0x400`) and restarts. That start
  writes 96 KB before anything else runs (no race with a transmission or a calibration) and restarts; the next
  start switches back to 224 KB. (Until 2026-12-11 the command was `sram` and wrote at once.)

Tested on one radio on 2026-12-11: PocketFox at 224 KB starts normally (`ram`: heap 59976 bytes, 39432 free);
the memory tool set 96 KB and answered `ram 96 KB, ready for the original firmware`; PocketFox installed again
wrote 224 KB at its start (`# RAM 224 KB written (try 1), restarting`) and ran; `sram 96 yes` (the old immediate version) then the next start
showed `try 1` again (the counter was cleared). Not yet seen on the radio: the error screen and its `OK`.
After the change to a request: `ram 96 yes` printed `96 KB at the next start; restarting`, then
`# RAM 96 KB written (requested), restarting`, `# RAM 224 KB written (try 1), restarting` and PocketFox started at
224 KB (a requested write is not counted as a try).

### Why no battery limit and no warning

A power loss during the write (well under a second, interrupts off) leaves either the old bytes, or pairs that are
half erased: their inverse does not match, the processor sets the load error flag (USDERR) and reads them as `0xFF`,
the defaults, so the radio starts with 96 KB. Erasing can only set bits to 1; FAP is stored as `FF/FF` already, so
no interrupted erase can turn it into `0xA5` (the only value that would erase the flash with the bootloader).
`eopb0_set()` accepts the USDERR state (FAP still read as `FFFF`) and the next start repairs it by erasing and
programming again. The chance of a power loss inside that window is negligible; the result would not brick the
radio either way.

- Going back writes EOPB0 as `FF/FF` (erased), where the factory had `FF/00`. Both read as `0xFF` without a load
  error, so the processor behaves the same. Rewriting the other bytes as `FF/00` too would make the option bytes
  identical to the factory state, but it means programming more than EOPB0; not done.

## What the extra RAM buys (first use)

A second decoder waterfall with 3.125 Hz frequency steps (FT8 `freq_osr` 2, 4 bits, 92.6 KB in `.ram2`), switched
at run time with `wfosr 1|2`. (Since 0.9.5 there is one 6-bit 3.125 Hz waterfall, partly in `.ram2`, and the 6.25 Hz
plane is read from it: [waterfall-6bit.md](waterfall-6bit.md).) Live sensitivity on 10 m (HackRF signal + noise, 30 signals per point):
3.125 Hz gave about +0.8 dB on the Si4732 (50 % decodes at -14.9 instead of -14.1 dB file SNR) and about
+1.2 dB on the BK4829. Decoding then takes about 1300 ms per slot (the time budget), against about 700 ms.

## Open questions

- Long-term behaviour (weeks), and behaviour after a full battery discharge, in 224 KB mode.
- Whether the stock firmware runs correctly in 224 KB mode (not tested; go back to 96 KB before installing it).
