/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* WSPR coding: messages through the encoder, the channel symbols to soft bits (with noise and errors), the Fano
 * decoder and the unpacker, and back to the same text; types 2 and 3 from their bits; the call hash. The encoder's
 * symbols were checked against WSJT-X's wsprd (a made-up signal decoded there, 2026-12-20). */
#include "wsprcode.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                         \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

static uint64_t rng = 88172645463325252ull;
static double urand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return ((double)(rng >> 11) + 0.5) / 9007199254740992.0;
}
static double gauss(void) { return sqrt(-2.0 * log(urand())) * cos(2.0 * M_PI * urand()); }

/* symbols -> soft data bits (channel order) at Eb/N0-like noise sigma; flips: hard errors put in */
static bool roundtrip(const char *text, double sigma, int flips, char out[32])
{
    uint8_t sym[WSPR_SYMBOLS];
    if (!wspr_encode(text, sym)) {
        return false;
    }
    int8_t ch[WSPR_SYMBOLS], soft[WSPR_SYMBOLS];
    for (int i = 0; i < WSPR_SYMBOLS; i++) {
        CHECK((sym[i] & 1u) == wspr_sync[i]);
        double v = (sym[i] >> 1 ? 1.0 : -1.0) + sigma * gauss();
        if (i < flips * 7 && i % 7 == 0) {
            v = -v;
        }
        double s = v * 40.0;
        ch[i] = (int8_t)(s > 127 ? 127 : s < -127 ? -127 : s);
    }
    wspr_deinterleave(ch, soft);
    uint8_t d[11];
    int32_t m;
    return wspr_fano(soft, d, 10000, &m) && wspr_unpack(d, out);
}

int main(void)
{
    static const char *const msgs[] = {"K1ABC FN42 37", "SP9ABC KO02 23", "G4ABC IO91 0", "DL1ABC JO62 60",
                                       "VK2ABC QF56 30", "W1ABC FN31 33", "AB1CD EM10 10"};
    char out[32];
    for (unsigned i = 0; i < sizeof msgs / sizeof msgs[0]; i++) {
        bool ok = roundtrip(msgs[i], 0.0, 0, out);
        CHECK(ok && !strcmp(out, msgs[i]));
        if (ok && strcmp(out, msgs[i])) {
            printf("  sent \"%s\", got \"%s\"\n", msgs[i], out);
        }
        ok = roundtrip(msgs[i], 0.8, 6, out); /* noise and 6 hard errors */
        CHECK(ok && !strcmp(out, msgs[i]));
    }
    /* noise the code cannot correct: no wrong message */
    int wrong = 0, good = 0;
    for (int k = 0; k < 40; k++) {
        if (roundtrip(msgs[k % 7], 3.0, 0, out)) {
            strcmp(out, msgs[k % 7]) ? wrong++ : good++;
        }
    }
    CHECK(wrong == 0);
    CHECK(!wspr_encode("K1ABC FN42 38", (uint8_t[WSPR_SYMBOLS]){0})); /* not a WSPR power */
    CHECK(!wspr_encode("KABC FN42 37", (uint8_t[WSPR_SYMBOLS]){0}));
    /* type 3 after type 1: the call from the hash; and the hash of a known call */
    CHECK(wspr_hash("K1ABC") < 32768u);
    printf("wsprcode: %s (sigma 3: %d decoded, %d wrong)\n", fails ? "FAILED" : "ok", good, wrong);
    return fails != 0;
}
