/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The Si4732's SSB patch, added to the firmware image by the installer (never part of this repository or of a
 * release). The installers (docs/js/radio.js, tools/ssbpatch.py) place a bundle at the first 1 KB boundary after
 * the program in the MCU's flash:
 *
 *   0  "PFXSSB01"     8 bytes
 *   8  length         u32 LE, bytes of patch (whole 8-byte records)
 *  12  CRC-32         u32 LE, of the patch (zlib's)
 *  16  SHA-256        32 bytes, of the patch (for the installers and `info`)
 *  48  zeros          to 64
 *  64  the patch      8-byte records: command 0x15 (PATCH_ARGS) starts a block, 0x16 (PATCH_DATA) continues it
 *
 * Nothing is copied anywhere: the receiver reads the patch from there at every start. */
#ifndef PF_SSBPATCH_H
#define PF_SSBPATCH_H

#include <stdbool.h>
#include <stdint.h>

/* The patch, checked once (magic, size, record commands, CRC-32); false if there is none or it is damaged. */
bool ssbpatch_get(const uint8_t **patch, uint32_t *len);
/* The bundle's SHA-256 field (32 bytes), or NULL without a valid patch. */
const uint8_t *ssbpatch_sha256(void);

#endif
