/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "fmtone.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const uint16_t fm_ctcss_dhz[FM_CTCSS_N] = {
    670,  693,  719,  744,  770,  797,  825,  854,  885,  915,  948,  974,  1000, 1035, 1072, 1109, 1148,
    1188, 1230, 1273, 1318, 1365, 1413, 1462, 1514, 1567, 1598, 1622, 1655, 1679, 1713, 1738, 1773, 1799,
    1835, 1862, 1899, 1928, 1966, 1995, 2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541,
};

#define O(a, b, c) (uint16_t)((a) * 64 + (b) * 8 + (c))
const uint16_t fm_dcs_codes[FM_DCS_N] = {
    O(0, 2, 3), O(0, 2, 5), O(0, 2, 6), O(0, 3, 1), O(0, 3, 2), O(0, 3, 6), O(0, 4, 3), O(0, 4, 7), O(0, 5, 1),
    O(0, 5, 3), O(0, 5, 4), O(0, 6, 5), O(0, 7, 1), O(0, 7, 2), O(0, 7, 3), O(0, 7, 4), O(1, 1, 4), O(1, 1, 5),
    O(1, 1, 6), O(1, 2, 2), O(1, 2, 5), O(1, 3, 1), O(1, 3, 2), O(1, 3, 4), O(1, 4, 3), O(1, 4, 5), O(1, 5, 2),
    O(1, 5, 5), O(1, 5, 6), O(1, 6, 2), O(1, 6, 5), O(1, 7, 2), O(1, 7, 4), O(2, 0, 5), O(2, 1, 2), O(2, 2, 3),
    O(2, 2, 5), O(2, 2, 6), O(2, 4, 3), O(2, 4, 4), O(2, 4, 5), O(2, 4, 6), O(2, 5, 1), O(2, 5, 2), O(2, 5, 5),
    O(2, 6, 1), O(2, 6, 3), O(2, 6, 5), O(2, 6, 6), O(2, 7, 1), O(2, 7, 4), O(3, 0, 6), O(3, 1, 1), O(3, 1, 5),
    O(3, 2, 5), O(3, 3, 1), O(3, 3, 2), O(3, 4, 3), O(3, 4, 6), O(3, 5, 1), O(3, 5, 6), O(3, 6, 4), O(3, 6, 5),
    O(3, 7, 1), O(4, 1, 1), O(4, 1, 2), O(4, 1, 3), O(4, 2, 3), O(4, 3, 1), O(4, 3, 2), O(4, 4, 5), O(4, 4, 6),
    O(4, 5, 2), O(4, 5, 4), O(4, 5, 5), O(4, 6, 2), O(4, 6, 4), O(4, 6, 5), O(4, 6, 6), O(5, 0, 3), O(5, 0, 6),
    O(5, 1, 6), O(5, 2, 3), O(5, 2, 6), O(5, 3, 2), O(5, 4, 6), O(5, 6, 5), O(6, 0, 6), O(6, 1, 2), O(6, 2, 4),
    O(6, 2, 7), O(6, 3, 1), O(6, 3, 2), O(6, 5, 4), O(6, 6, 2), O(6, 6, 4), O(7, 0, 3), O(7, 1, 2), O(7, 2, 3),
    O(7, 3, 1), O(7, 3, 2), O(7, 3, 4), O(7, 4, 3), O(7, 5, 4),
};
#undef O

static int dcs_index(uint16_t code9)
{
    for (int i = 0; i < FM_DCS_N; i++) {
        if (fm_dcs_codes[i] == code9) {
            return i;
        }
    }
    return -1;
}

/* position in the order none, CTCSS 1..50, DCS N, DCS I; -1 not a tone */
static int tone_pos(uint16_t t)
{
    if (t == 0) {
        return 0;
    }
    if (t & FM_DCS) {
        int i = (t & ~(FM_DCS | FM_DCS_INV)) <= 0x1FFu ? dcs_index((uint16_t)(t & 0x1FFu)) : -1;
        return i < 0 ? -1 : 1 + FM_CTCSS_N + ((t & FM_DCS_INV) ? FM_DCS_N : 0) + i;
    }
    return t <= FM_CTCSS_N ? (int)t : -1;
}

static uint16_t tone_at(int p)
{
    if (p <= FM_CTCSS_N) {
        return (uint16_t)p;
    }
    p -= 1 + FM_CTCSS_N;
    return (uint16_t)(FM_DCS | (p >= FM_DCS_N ? FM_DCS_INV : 0u) | fm_dcs_codes[p % FM_DCS_N]);
}

bool fm_tone_valid(uint16_t t) { return tone_pos(t) >= 0; }

uint16_t fm_tone_step(uint16_t t, int d)
{
    int p = tone_pos(t);
    p = p < 0 ? 0 : p;
    p = ((p + d) % FM_TONES + FM_TONES) % FM_TONES;
    return tone_at(p);
}

const char *fm_tone_name(uint16_t t, char *b, int n)
{
    int p = tone_pos(t);
    if (p <= 0) {
        snprintf(b, (size_t)n, "Off");
    } else if (t & FM_DCS) {
        snprintf(b, (size_t)n, "D%03o%c", (unsigned)(t & 0x1FFu), (t & FM_DCS_INV) ? 'I' : 'N');
    } else {
        unsigned v = fm_ctcss_dhz[t - 1];
        snprintf(b, (size_t)n, "%u.%u", v / 10u, v % 10u);
    }
    return b;
}

bool fm_tone_parse(const char *s, uint16_t *t)
{
    if (!strcasecmp(s, "off") || !strcmp(s, "0")) {
        *t = 0;
        return true;
    }
    if (s[0] == 'D' || s[0] == 'd') {
        char *e;
        long c = strtol(s + 1, &e, 8);
        uint16_t inv = (*e == 'I' || *e == 'i') ? FM_DCS_INV : 0u;
        if (e == s + 1 || (*e && *e != 'N' && *e != 'n' && !inv) || c < 0 || c > 0777 || dcs_index((uint16_t)c) < 0) {
            return false;
        }
        *t = (uint16_t)(FM_DCS | inv | (uint16_t)c);
        return true;
    }
    char *e;
    double hz = strtod(s, &e);
    if (e == s || *e) {
        return false;
    }
    int d = (int)(hz * 10.0 + 0.5);
    for (int i = 0; i < FM_CTCSS_N; i++) {
        if (fm_ctcss_dhz[i] == d) {
            *t = (uint16_t)(i + 1);
            return true;
        }
    }
    return false;
}

uint16_t fm_ctcss_tx_word(uint16_t dhz) { return (uint16_t)((uint32_t)dhz * 103244u / 100000u); }
uint16_t fm_ctcss_rx_word(uint16_t dhz) { return (uint16_t)(((uint32_t)dhz * 2064888u + 500000u) / 1000000u); }

/* Golay (23,12): the remainder of data x^11 divided by the generator x^11+x^10+x^6+x^5+x^4+x^2+1 (0xC75). */
uint32_t fm_dcs_word(uint16_t code9)
{
    uint32_t data = 0x800u | (code9 & 0x1FFu);
    uint32_t r = data << 11;
    for (int b = 22; b >= 11; b--) {
        if (r & (1u << b)) {
            r ^= 0xC75u << (b - 11);
        }
    }
    return data | (r & 0x7FFu) << 12;
}

const fm_band_info_t fm_bands[FM_BANDS] = {
    [FMB_10M] = {"10m", 28000000u, 29700000u, 29600000u, -100000, 4},
    [FMB_2M] = {"2m", 136000000u, 174000000u, 145500000u, -600000, 5},
    [FMB_70CM] = {"70cm", 400000000u, 480000000u, 433500000u, -7600000, 5},
};

int fm_band_of(uint32_t hz)
{
    for (int b = 0; b < FM_BANDS; b++) {
        if (hz >= fm_bands[b].lo && hz <= fm_bands[b].hi) {
            return b;
        }
    }
    return -1;
}

const uint32_t fm_steps[FM_STEPS] = {1000u, 2500u, 5000u, 6250u, 10000u, 12500u, 20000u, 25000u};

int32_t fm_shift_dflt(uint32_t hz, int region)
{
    switch (fm_band_of(hz)) {
    case FMB_10M:
        return hz >= 29620000u && hz <= 29690000u ? -100000 : 0;
    case FMB_2M:
        if (region == 1) { /* Region 2: 146-147 MHz minus, 147-148 plus, 145.1-145.5 minus */
            if (hz >= 147000000u && hz < 148000000u) {
                return 600000;
            }
            return (hz >= 146000000u && hz < 147000000u) || (hz >= 145100000u && hz < 145500000u) ? -600000 : 0;
        }
        return hz >= 145600000u && hz < 145800000u ? -600000 : 0;
    case FMB_70CM:
        if (region == 0) {
            return hz >= 438650000u && hz <= 439425000u ? -7600000 : 0;
        }
        if (hz >= 442000000u && hz < 445000000u) {
            return 5000000;
        }
        return hz >= 447000000u && hz < 450000000u ? -5000000 : 0;
    default:
        return 0;
    }
}
