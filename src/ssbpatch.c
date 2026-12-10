/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The SSB patch bundle after the program (see ssbpatch.h). */
#include "ssbpatch.h"

#include <string.h>

extern const uint8_t _eimage[]; /* linker: end of the program's load image in flash */

#define BUNDLE_HDR   64u
#define PATCH_MIN    (500u * 8u)
#define PATCH_MAX    (16u * 1024u)
#ifndef FLASH_LIMIT
#define FLASH_LIMIT 0x080F0000u /* the program area ends here (settings and log above) */
#endif

static int state; /* 0 not looked yet, 1 valid, -1 none */
static const uint8_t *bundle;

static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) {
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
        }
    }
    return ~c;
}

static bool check(const uint8_t *b)
{
    if ((uintptr_t)b + BUNDLE_HDR > FLASH_LIMIT || memcmp(b, "PFXSSB01", 8) != 0) {
        return false;
    }
    uint32_t len = le32(b + 8);
    if (len % 8u || len < PATCH_MIN || len > PATCH_MAX || (uintptr_t)b + BUNDLE_HDR + len > FLASH_LIMIT) {
        return false;
    }
    const uint8_t *p = b + BUNDLE_HDR;
    if (p[0] != 0x15) {
        return false;
    }
    for (uint32_t i = 0; i < len; i += 8u) {
        if (p[i] != 0x15 && p[i] != 0x16) {
            return false;
        }
    }
    return crc32(p, len) == le32(b + 12);
}

static bool find(void)
{
    if (state == 0) {
        const uint8_t *b = (const uint8_t *)(((uintptr_t)_eimage + 0x3FFu) & ~(uintptr_t)0x3FFu);
        state = check(b) ? 1 : -1;
        bundle = b;
    }
    return state > 0;
}

bool ssbpatch_get(const uint8_t **patch, uint32_t *len)
{
    if (!find()) {
        return false;
    }
    *patch = bundle + BUNDLE_HDR;
    *len = le32(bundle + 8);
    return true;
}

const uint8_t *ssbpatch_sha256(void) { return find() ? bundle + 16 : NULL; }
