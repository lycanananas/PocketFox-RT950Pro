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

## Procedure (src/eopb0.c; the console command was `eopb0` until 2026-12-11, now `sram`)

1. Refuse unless: USDERR 0, FAP stored as `FF/FF`, sLib off, every other byte at a default value, battery at
   7.10 V or more (40 % until 2026-12-11), no transmission.
2. `sram 224 dry`: unlock the flash and the option bytes, check the unlock flag, lock again. Nothing is written.
3. `sram 224 yes`: interrupts off; erase the option bytes; program `0x01FE` at `0x1FFFF810` (EOPB0 `0xFE` with its
   inverse); lock; check the readback (FAP still `FFFF`, EOPB0 `01FE`); reset.
4. Going back to 96 KB: `sram 96 yes` (erase only: EOPB0 becomes `FF/FF`, the default).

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
- Time-critical code (`.text`: decoder, DSP, FreeRTOS, interrupts) is linked first and must end below
  `0x08020000` (a linker assert checks it); the user interface and console code (`.text_cold`) follow. On
  2026-12-11 the hot code ended at `0x080139BC`.

## How PocketFox handles the RAM size (src/mem.c, src/memsetup.c, from 2026-12-11)

PocketFox runs **only with 224 KB**. There is no 96 KB fallback for the receiver or the decoder.

- **At every start**, before anything allocates memory (`mem_init()`): in 224 KB mode RAM2 gets one march pass and one
  address pass (a few ms), then the static `.ram2` section is cleared like `.bss`.
- **Started with 96 KB** (the first start after installing, or after the memory tool): instead of the program, the
  *memory setup* runs (screen, keys, console; no radio chip is set up, nothing keys). It switches to 224 KB and
  restarts.
- **Battery below 7.10 V** (20 % on the battery scale): the screen says BATTERY LOW and asks to connect the charger or
  charge the battery; it switches by itself once the battery reads 7.10 V. `*` offers to switch anyway; a second
  screen explains the risk and asks again (`OK` yes, `BACK` no). Console: `sram force`.
- **One write per power-on**: a marker in a RAM section that a reset keeps (`.noinit`) says a switch was written. If
  the size did not change after that restart, the screen reports it instead of writing again (no restart loop, no
  wear on the option bytes). Turning the radio off and on allows one more try.
- **RAM2 fails its test**: the screen says PocketFox cannot run on this radio and points to the memory tool.
- **Going back to the original firmware**: the *memory tool* (`pocketfox-memtool-<version>.btf`, src/memtool.c) is a
  small image installed like PocketFox (install page, or `tools/flash.py`). It runs the same memory setup with 96 KB
  as the goal, then reports on its screen and on the console (`sram` answers `... ready for the original
  firmware`) that the original firmware can be installed with its own tool. The install page installs the tool and
  waits for that answer. The original firmware is not installed by the page (it takes PocketFox images only).
- Console in PocketFox: `sram` (size, RAM2, heap). `sram 96 yes` is a test: back to 96 KB; the next start runs the
  memory setup, which switches to 224 KB again.
- Going back writes EOPB0 as `FF/FF` (erased), where the factory had `FF/00`. Both read as `0xFF` without a load
  error, so the processor behaves the same. Rewriting the other bytes as `FF/00` too would make the option bytes
  identical to the factory state, but it means programming more than EOPB0; not done.

## What the extra RAM buys (first use)

A second decoder waterfall with 3.125 Hz frequency steps (FT8 `freq_osr` 2, 4 bits, 92.6 KB in `.ram2`), switched
at run time with `wfosr 1|2`. Live sensitivity on 10 m (HackRF signal + noise, 30 signals per point):
3.125 Hz gave about +0.8 dB on the Si4732 (50 % decodes at -14.9 instead of -14.1 dB file SNR) and about
+1.2 dB on the BK4829. Decoding then takes about 1300 ms per slot (the time budget), against about 700 ms.

## Open questions

- Long-term behaviour (weeks), and behaviour after a full battery discharge, in 224 KB mode.
- Whether the stock firmware runs correctly in 224 KB mode (not tested; go back to 96 KB before installing it).
