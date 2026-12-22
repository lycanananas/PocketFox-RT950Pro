/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* FM tones: the lists, stepping, names, parsing, BK4829 words and the DCS Golay code. */
#include "fmtone.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c)                                                                                                   \
    do {                                                                                                           \
        if (!(c)) {                                                                                                \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                    \
            fails++;                                                                                               \
        }                                                                                                          \
    } while (0)

/* the DCS word by the shift-register form of the same division (an independent way to the parity) */
static uint32_t golay_lfsr(uint32_t data)
{
    uint32_t r = 0;
    for (int b = 11; b >= 0; b--) {
        uint32_t fb = ((data >> b) & 1u) ^ ((r >> 10) & 1u);
        r = (r << 1) & 0x7FFu;
        if (fb) {
            r ^= 0x475u; /* the generator without x^11 */
        }
    }
    return data | r << 12;
}

static int weight(uint32_t v)
{
    int n = 0;
    for (; v; v &= v - 1u) {
        n++;
    }
    return n;
}

int main(void)
{
    /* lists sorted, sizes */
    for (int i = 1; i < FM_CTCSS_N; i++) {
        CHECK(fm_ctcss_dhz[i] > fm_ctcss_dhz[i - 1]);
    }
    for (int i = 1; i < FM_DCS_N; i++) {
        CHECK(fm_dcs_codes[i] > fm_dcs_codes[i - 1]);
    }
    CHECK(fm_ctcss_dhz[8] == 885);
    CHECK(fm_dcs_codes[0] == 023 && fm_dcs_codes[FM_DCS_N - 1] == 0754);
    /* stepping round the whole list comes back, every step a valid tone */
    uint16_t t = 0;
    for (int i = 0; i < FM_TONES; i++) {
        t = fm_tone_step(t, 1);
        CHECK(fm_tone_valid(t));
    }
    CHECK(t == 0);
    CHECK(fm_tone_step(0, -1) == (FM_DCS | FM_DCS_INV | 0754));
    CHECK(fm_tone_step(0, 1) == 1);
    CHECK(fm_tone_step(FM_CTCSS_N, 1) == (FM_DCS | 023));
    char b[12];
    CHECK(!strcmp(fm_tone_name(9, b, sizeof b), "88.5"));
    CHECK(!strcmp(fm_tone_name(FM_DCS | 023, b, sizeof b), "D023N"));
    CHECK(!strcmp(fm_tone_name(FM_DCS | FM_DCS_INV | 0754, b, sizeof b), "D754I"));
    CHECK(!strcmp(fm_tone_name(0, b, sizeof b), "Off"));
    CHECK(!fm_tone_valid(51) && !fm_tone_valid(FM_DCS | 024));
    uint16_t p;
    CHECK(fm_tone_parse("88.5", &p) && p == 9);
    CHECK(fm_tone_parse("D023N", &p) && p == (FM_DCS | 023));
    CHECK(fm_tone_parse("d754i", &p) && p == (FM_DCS | FM_DCS_INV | 0754));
    CHECK(fm_tone_parse("D023", &p) && p == (FM_DCS | 023));
    CHECK(fm_tone_parse("off", &p) && p == 0 && fm_tone_parse("Off", &p) && p == 0);
    CHECK(!fm_tone_parse("88.6", &p) && !fm_tone_parse("D024", &p) && !fm_tone_parse("x", &p));
    /* words */
    CHECK(fm_ctcss_tx_word(885) == 913); /* 88.5 x 10.32444 = 913.7 */
    CHECK(fm_ctcss_rx_word(885) == 1827); /* 885 x 2.064888 = 1827.4 */
    for (int i = 0; i < FM_DCS_N; i++) {
        uint32_t w = fm_dcs_word(fm_dcs_codes[i]);
        CHECK(w == golay_lfsr(0x800u | fm_dcs_codes[i]));
        CHECK((w & 0xFFFu) == (0x800u | fm_dcs_codes[i]) && w < (1u << 23));
    }
    /* the code is linear with minimum distance 7: any two codewords differ in at least 7 bits */
    int dmin = 23;
    for (uint32_t a = 0; a < 4096u; a += 7u) {
        for (uint32_t c = a + 1u; c < 4096u; c += 131u) {
            int d = weight(golay_lfsr(a) ^ golay_lfsr(c));
            dmin = d < dmin ? d : dmin;
        }
    }
    CHECK(dmin >= 7);
    /* bands and shifts */
    CHECK(fm_band_of(145500000u) == FMB_2M && fm_band_of(433500000u) == FMB_70CM && fm_band_of(29600000u) == FMB_10M);
    CHECK(fm_band_of(100000000u) < 0);
    CHECK(fm_shift_dflt(145650000u, 0) == -600000 && fm_shift_dflt(145500000u, 0) == 0);
    CHECK(fm_shift_dflt(439100000u, 0) == -7600000 && fm_shift_dflt(433500000u, 0) == 0);
    CHECK(fm_shift_dflt(146940000u, 1) == -600000 && fm_shift_dflt(147120000u, 1) == 600000);
    CHECK(fm_shift_dflt(442100000u, 1) == 5000000 && fm_shift_dflt(29640000u, 0) == -100000);
    printf("fmtone: %s\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
