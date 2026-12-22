/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host test of src/apps/cw/cwdec.c (tests/run.sh): text keyed by cwkey at 12, 20 and 30 WPM into a 600 Hz tone with
 * noise, decoded back; also with a receiver's AGC lifting the noise after each gap; a gap (our own TX) and noise
 * alone give no text.
 *
 * run.sh: deps src/apps/cw/cwkey.c
 */
#include "cwdec.h"
#include "cwkey.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL line %d: ", __LINE__);                                                                        \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

#define FS 6400.0f
typedef struct {
    cwdec_t *d;
    float amp, noise, ph;
    uint32_t seed;
} gen_t;

static float gauss(uint32_t *s)
{
    float a = 0;
    for (int i = 0; i < 12; i++) {
        *s = *s * 1664525u + 1013904223u;
        a += (float)(*s >> 8) / 16777216.0f;
    }
    return a - 6.0f;
}

static void put(void *ctx, bool on, uint32_t ms)
{
    gen_t *g = ctx;
    int16_t x[64];
    uint32_t n = (uint32_t)(ms * FS / 1000.0f);
    while (n) {
        uint32_t k = n < 64u ? n : 64u;
        for (uint32_t i = 0; i < k; i++) {
            float v = g->noise * gauss(&g->seed);
            if (on) {
                v += g->amp * sinf(g->ph);
            }
            g->ph += 2.0f * 3.14159265f * 600.0f / FS;
            x[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        cwdec_feed(g->d, x, k);
        n -= k;
    }
}

static void run(const char *text, int wpm, float snr_db, char *out)
{
    static cwdec_t d;
    cwdec_init(&d, FS, 600);
    gen_t g = {&d, 3000.0f, 3000.0f / powf(10.0f, snr_db / 20.0f), 0, 1};
    put(&g, false, 500);
    cw_text(text, wpm, 50, put, &g);
    put(&g, false, 2000);
    cwdec_tail(&d, out, 60);
}

/* a receiver's AGC: after a word gap the noise is up (the gain rose in the quiet) and comes down over seconds, the
 * tone no stronger (measured on the radio: 38 dB over the noise, 18 dB after a gap, back in about 3 s). A guard only:
 * the radio's failure also needs the tone's slow rise after a pause (agent-docs/cw-decoder-agc.md). */
static void put_agc(void *ctx, bool on, uint32_t ms)
{
    gen_t *g = ctx;
    static float lift = 1.0f; /* the noise's amplitude over its quiet level */
    int16_t x[64];
    uint32_t n = (uint32_t)(ms * FS / 1000.0f);
    while (n) {
        uint32_t k = n < 64u ? n : 64u;
        for (uint32_t i = 0; i < k; i++) {
            /* up 20 dB within about 0.3 s of quiet, down again over about 1 s of signal */
            lift += on ? (1.0f - lift) / (FS * 0.8f) : (10.0f - lift) / (FS * 0.3f);
            float v = g->noise * lift * gauss(&g->seed);
            if (on) {
                v += g->amp * sinf(g->ph);
            }
            g->ph += 2.0f * 3.14159265f * 600.0f / FS;
            x[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        cwdec_feed(g->d, x, k);
        n -= k;
    }
}

int main(void)
{
    char out[64];
    const char *msg = "CQ CQ DE SP9ABC SP9ABC K";
    run(msg, 20, 10.0f, out);
    CHECK(strstr(out, "CQ CQ DE SP9ABC SP9ABC K") != NULL, "20 WPM: '%s'", out);
    run("TU 5NN 73", 30, 10.0f, out);
    CHECK(strstr(out, "TU 5NN 73") != NULL, "30 WPM: '%s'", out);
    run("TEST DL1ABC", 12, 10.0f, out);
    CHECK(strstr(out, "TEST DL1ABC") != NULL, "12 WPM: '%s'", out);
    run("PARIS PARIS", 20, 0.0f, out); /* weaker: most of it */
    CHECK(strstr(out, "PARIS") != NULL, "0 dB: '%s'", out);
    /* the receiver's AGC after word gaps (the radio read "FQ CQ DE SL1ABC"): every letter after a gap right */
    {
        static cwdec_t da;
        cwdec_init(&da, FS, 600);
        gen_t ga = {&da, 3000.0f, 3000.0f / powf(10.0f, 22.0f / 20.0f), 0, 3}; /* 38 dB in a 10 ms block */
        put(&ga, false, 500);
        cw_text("PARIS", 20, 50, put, &ga); /* the levels learned */
        put_agc(&ga, false, 420);           /* a word gap: the noise comes up */
        cw_text("CQ DE DL1ABC DL1ABC K", 20, 50, put_agc, &ga);
        put(&ga, false, 2000);
        cwdec_tail(&da, out, 60);
        CHECK(strstr(out, "CQ DE DL1ABC DL1ABC K") != NULL, "AGC after gaps: '%s'", out);
    }
    /* noise alone */
    static cwdec_t d;
    cwdec_init(&d, FS, 600);
    gen_t g = {&d, 0.0f, 3000.0f, 0, 7};
    put(&g, false, 5000);
    cwdec_tail(&d, out, 60);
    CHECK(strlen(out) <= 2u, "noise gave '%s'", out);
    /* a gap (NULL) is a space, not letters */
    cwdec_init(&d, FS, 600);
    cwdec_feed(&d, NULL, 6400);
    CHECK(d.count == 0, "a gap gave text");
    printf("cwdec: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
