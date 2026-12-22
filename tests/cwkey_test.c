/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Host test of src/apps/cw/cwkey.c (tests/run.sh): PARIS timing, gaps, weight, prosigns; the paddle keyer (iambic A
 * and B, squeeze, memory, straight). */
#include "cwkey.h"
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

typedef struct {
    int n;
    bool on[400];
    uint32_t ms[400];
} rec_t;

static void put(void *ctx, bool on, uint32_t ms)
{
    rec_t *r = ctx;
    if (r->n < 400) {
        r->on[r->n] = on;
        r->ms[r->n] = ms;
        r->n++;
    }
}

/* the periods as a string of units: "1" on 1, "_" off 1 ... (unit ms u) */
static void units(const rec_t *r, uint32_t u, char *out, size_t n)
{
    size_t k = 0;
    for (int i = 0; i < r->n && k + 1 < n; i++) {
        for (uint32_t j = 0; j < r->ms[i] / u && k + 1 < n; j++) {
            out[k++] = r->on[i] ? '=' : '_';
        }
    }
    out[k] = 0;
}

/* the paddle keyer run for ms milliseconds with paddles(t); the key's runs as "+60-60+180..." */
static void paddle_run(int mode, unsigned (*paddles)(int t), int ms, char *out, size_t n)
{
    cwp_t k;
    cwp_init(&k, mode, 20, 50); /* unit 60 ms */
    bool cur = false;
    int run = 0;
    out[0] = 0;
    for (int t = 0; t < ms; t++) {
        bool on = cwp_tick(&k, paddles(t));
        if (on != cur && run) {
            snprintf(out + strlen(out), n - strlen(out), "%c%d", cur ? '+' : '-', run);
            run = 0;
        }
        cur = on;
        run++;
    }
    if (cur) {
        snprintf(out + strlen(out), n - strlen(out), "+%d", run);
    }
}
static unsigned dit_held(int t) { return t < 300 ? CWP_DIT : 0u; }
static unsigned dah_held(int t) { return t < 200 ? CWP_DAH : 0u; }
static unsigned squeeze(int t) { return t < 400 ? CWP_DIT | CWP_DAH : 0u; }
static unsigned squeeze_let_go(int t) { return t < 20 ? CWP_DIT : t < 40 ? CWP_DIT | CWP_DAH : 0u; } /* in the dit */
static unsigned dah_tap(int t) { return t < 10 ? CWP_DIT : t >= 20 && t < 30 ? CWP_DAH : 0u; }
/* dah first, then the dit added: Ultimatic sends dahs, then dits while both are held */
static unsigned dah_then_both(int t) { return t < 100 ? CWP_DAH : t < 600 ? CWP_DIT | CWP_DAH : 0u; }
static unsigned dit_and_dah(int t) { return t < 300 ? CWP_DIT : t >= 400 && t < 550 ? CWP_DAH : 0u; }

int main(void)
{
    char k[128];
    paddle_run(CWP_IAMBIC_B, dit_held, 1000, k, sizeof k);
    CHECK(!strcmp(k, "+60-60+60-60+60")); /* dits while held, the last one finished */
    paddle_run(CWP_IAMBIC_B, dah_held, 1000, k, sizeof k);
    CHECK(!strcmp(k, "+180"));
    paddle_run(CWP_IAMBIC_B, squeeze, 1000, k, sizeof k);
    CHECK(!strcmp(k, "+60-60+180-60+60-60+180")); /* dit dah dit dah: alternating, from the first paddle */
    paddle_run(CWP_IAMBIC_B, squeeze_let_go, 1000, k, sizeof k);
    CHECK(!strcmp(k, "+60-60+180")); /* B: one more element after the squeeze */
    paddle_run(CWP_IAMBIC_A, squeeze_let_go, 1000, k, sizeof k);
    CHECK(!strcmp(k, "+60")); /* A: no more */
    paddle_run(CWP_IAMBIC_B, dah_tap, 1000, k, sizeof k);
    CHECK(!strcmp(k, "+60-60+180")); /* the dah tapped during the dit is remembered */
    paddle_run(CWP_STRAIGHT, dah_held, 1000, k, sizeof k);
    CHECK(!strcmp(k, "+200"));
    paddle_run(CWP_ULTIMATIC, dah_then_both, 1000, k, sizeof k);
    CHECK(!strcmp(k, "+180-60+60-60+60-60+60")); /* the dit pressed last wins, repeated until let go */
    paddle_run(CWP_ULTIMATIC, squeeze, 1000, k, sizeof k);
    CHECK(!strcmp(k, "+60-60+60-60+60-60+60")); /* pressed together: dits, never alternating */
    paddle_run(CWP_BUG, dit_and_dah, 1000, k, sizeof k);
    CHECK(!strcmp(k, "+60-60+60-60+60-100+150")); /* automatic dits; the dah paddle keys by hand */

    rec_t r = {0};
    /* PARIS + one word gap is 50 units: at 20 WPM 60 ms each, 3000 ms */
    uint32_t t = cw_text("PARIS ", 20, 50, put, &r);
    CHECK(t == 50u * 60u - 6u * 60u); /* our text ends at the last element gap (1 unit), not the word gap (7) */
    char u[256];
    units(&r, 60, u, sizeof u);
    CHECK(!strcmp(u, "=_===_===_=___=_===___=_===_=___=_=___=_=_=_"));
    /* alternating on / off, starting on, ending off */
    CHECK(r.on[0] && !r.on[r.n - 1]);
    for (int i = 1; i < r.n; i++) {
        CHECK(r.on[i] != r.on[i - 1]);
    }
    /* word gap: 7 units, spaces count once */
    memset(&r, 0, sizeof r);
    cw_text("E  E", 20, 50, put, &r);
    CHECK(r.n == 4 && r.ms[1] == 7u * 60u);
    /* weight 60: dit 72 on, 48 off (sum 2 units); a dash 2 units more */
    memset(&r, 0, sizeof r);
    cw_text("A", 20, 60, put, &r);
    CHECK(r.n == 4 && r.ms[0] == 72 && r.ms[1] == 48 && r.ms[2] == 192 && r.ms[3] == 48);
    /* prosign: one character, no letter gap inside */
    memset(&r, 0, sizeof r);
    cw_text("<AR>", 20, 50, put, &r);
    units(&r, 60, u, sizeof u);
    CHECK(!strcmp(u, "=_===_=_===_=_"));
    /* unknown <XY>: its letters as text, the brackets skipped */
    CHECK(cw_text("<XY>", 20, 50, NULL, NULL) == cw_text("XY", 20, 50, NULL, NULL));
    /* clamping and lower case */
    CHECK(cw_text("e", 100, 50, NULL, NULL) == cw_text("E", CW_WPM_MAX, 50, NULL, NULL));
    CHECK(cw_text("E", 1, 99, NULL, NULL) == cw_text("E", CW_WPM_MIN, CW_WEIGHT_MAX, NULL, NULL));
    CHECK(cw_text("", 20, 50, put, &r) == 0 && cw_text("   #", 20, 50, NULL, NULL) == 0);
    CHECK(!strcmp(cw_code('/'), "-..-.") && !strcmp(cw_code('0'), "-----") && cw_code('#') == NULL);
    printf("cwkey: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
