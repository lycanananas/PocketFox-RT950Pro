<!-- SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
     SPDX-License-Identifier: GPL-3.0-only -->
# 224 KB SRAM on the RT-950 Pro (EOPB0)

The RT-950 Pro's MCU (Artery AT32F403A, 1024 KB flash) has 224 KB of SRAM, but only 96 KB is usable until the
EOPB0 option byte selects the larger size. This page records how it was switched on one radio, what was checked
before and after, and what it costs. Status: done on one radio on 2026-12-10, experimental (test branch only).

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

## Procedure (`eopb0` console command, src/eopb0.c)

1. Refuse unless: USDERR 0, FAP stored as `FF/FF`, sLib off, every other byte at a default value, battery >= 40 %,
   no transmission.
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
| Upper 128 KB (`ramtest`, march + address test) | - | 1000 passes, 0 errors |
| Stock bootloader updates the firmware | yes | yes |

## Firmware layout for 224 KB

- Everything the program needs still fits in the first 96 KB, so the same image runs in both modes. The upper
  128 KB (`0x20018000`-`0x20037FFF`) holds only the `.ram2` section, which is used only when `eopb0_big()` says
  224 KB is present.
- Time-critical code (`.text`: decoder, DSP, FreeRTOS, interrupts) is linked first and must end below
  `0x08020000` (a linker assert checks it); the user interface and console code (`.text_cold`) follow. On
  2026-12-10 the hot code ended at `0x0801360C`.

## What the extra RAM buys (first use)

A second decoder waterfall with 3.125 Hz frequency steps (FT8 `freq_osr` 2, 4 bits, 92.6 KB in `.ram2`), switched
at run time with `wfosr 1|2`. Live sensitivity on 10 m (HackRF signal + noise, 30 signals per point):
3.125 Hz gave about +0.8 dB on the Si4732 (50 % decodes at -14.9 instead of -14.1 dB file SNR) and about
+1.2 dB on the BK4829. Decoding then takes about 1300 ms per slot (the time budget), against about 700 ms.

## Open questions

- Long-term behaviour (weeks), and behaviour after a full battery discharge, in 224 KB mode.
- Whether the stock firmware runs correctly in 224 KB mode (not tested; go back to 96 KB before installing it).
