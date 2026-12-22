/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "cwdec.h"
#include "cwkey.h"

#include <math.h>
#include <string.h>

#define BLK_MS     10.0f
#define DIT_MIN    3.0f  /* blocks: 40 WPM */
#define DIT_MAX    24.0f /* 5 WPM */
#define HYST       1.6f  /* x power around the threshold */
#define SIG_MIN    5.0f  /* the threshold at least this over the noise (7 dB; keyed 9 dB over it) */
#define SIG_MAX    10.0f /* and at most this (10 dB) */
#define WARM       30u   /* blocks of noise learned before keying */

void cwdec_init(cwdec_t *d, float fs, int pitch_hz)
{
    memset(d, 0, sizeof *d);
    d->fs = fs;
    d->blk = (uint16_t)(fs * BLK_MS / 1000.0f + 0.5f);
    d->coef = 2.0f * cosf(2.0f * 3.14159265f * (float)pitch_hz / fs);
    d->dit = 5.0f; /* 24 WPM until learned */
}

int cwdec_wpm(const cwdec_t *d) { return (int)(120.0f / d->dit + 0.5f); }

static void put(cwdec_t *d, char c)
{
    d->text[d->count % CWDEC_TEXT] = c;
    d->count++;
}

int cwdec_tail(const cwdec_t *d, char *out, int n)
{
    uint32_t c = d->count;
    if (n >= (int)CWDEC_TEXT) {
        n = (int)CWDEC_TEXT - 1;
    }
    uint32_t k = c < (uint32_t)n ? c : (uint32_t)n;
    for (uint32_t i = 0; i < k; i++) {
        out[i] = d->text[(c - k + i) % CWDEC_TEXT];
    }
    out[k] = 0;
    return (int)k;
}

int cwdec_trace(const cwdec_t *d, int16_t *len, int8_t *db, int max)
{
    uint32_t c = d->tr_n, k = c < CWDEC_TRACE ? c : CWDEC_TRACE;
    if (k > (uint32_t)max) {
        k = (uint32_t)max;
    }
    for (uint32_t i = 0; i < k; i++) {
        len[i] = d->tr_len[(c - k + i) % CWDEC_TRACE];
        db[i] = d->tr_db[(c - k + i) % CWDEC_TRACE];
    }
    return (int)k;
}

int cwdec_blocks(const cwdec_t *d, int8_t *db, int8_t *thr, bool *key, int max)
{
    uint32_t c = d->bl_n, k = c < CWDEC_BLOCKS ? c : CWDEC_BLOCKS;
    if (k > (uint32_t)max) {
        k = (uint32_t)max;
    }
    for (uint32_t i = 0; i < k; i++) {
        uint32_t j = (c - k + i) % CWDEC_BLOCKS;
        db[i] = d->bl_db[j];
        thr[i] = (int8_t)(d->bl_thr[j] & ~1);
        key[i] = d->bl_thr[j] & 1;
    }
    return (int)k;
}

static int8_t db_of(float x)
{
    float v = x > 0.0f ? 10.0f * log10f(x) : -127.0f;
    return (int8_t)(v > 126.0f ? 126.0f : v < -126.0f ? -126.0f : v);
}

/* the letter of the dots and dashes so far */
static void letter(cwdec_t *d)
{
    if (!d->nsym) {
        return;
    }
    d->sym[d->nsym] = 0;
    char c = '*'; /* not a known code */
    static const char cand[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/?=.,+-";
    for (const char *p = cand; *p; p++) {
        const char *code = cw_code(*p);
        if (code && !strcmp(code, d->sym)) {
            c = *p;
            break;
        }
    }
    put(d, c);
    d->nsym = 0;
    d->word_sent = false;
}

/* one 10 ms block's tone power (p < 0: lost) */
static void block(cwdec_t *d, float p)
{
    bool on = false;
    if (p >= 0.0f && d->warm < WARM) {
        d->warm++;
        d->noise += (p + 1.0f - d->noise) / (float)d->warm; /* the mean */
        p = -1.0f;
    }
    if (p >= 0.0f) {
        /* the threshold: halfway (in dB) between the noise and the signal, but never more than SIG_MAX over the
         * noise, and at least SIG_MIN (a weak signal whose level is not learned yet: keyed 9 dB over the noise; the
         * noise passes 8x its mean in 0.03 % of the blocks, and an element needs two). A receiver's AGC lifts the
         * noise in every gap and brings it down over seconds while the tone stays where it was: a threshold kept
         * near the signal then misses the start of the next mark (measured: 38 dB over the noise, 18 dB after a word
         * gap; a dah read as a dit, "FQ" for "CQ"). */
        float thr = sqrtf(d->sig * d->noise);
        if (thr > SIG_MAX * d->noise) {
            thr = SIG_MAX * d->noise;
        } else if (thr < SIG_MIN * d->noise) {
            thr = SIG_MIN * d->noise;
        }
        on = d->key ? p > thr / HYST : p > thr * HYST;
        d->bl_db[d->bl_n % CWDEC_BLOCKS] = db_of(p);
        d->bl_thr[d->bl_n % CWDEC_BLOCKS] = (int8_t)((db_of(d->key ? thr / HYST : thr * HYST) & ~1) | (d->key ? 1 : 0));
        d->bl_n++;
        if (on) {
            d->sig = d->sig > 0.0f && d->key ? d->sig + 0.2f * (p - d->sig) : (p > d->sig ? p : d->sig);
        } else {
            /* the noise: the mean of the quiet blocks. One 6 dB over it (a mark the key missed, the tail of one)
             * counts less: noise passes 4x its mean in 2 % of the blocks, a weak tone not keyed sits there all the
             * time and would lift the noise, and with it the threshold, over itself (measured: tone 78 dB, noise
             * 65 dB, threshold 87 dB, nothing keyed). Not too little: an AGC lifting the noise must be followed. */
            d->noise += (p < 4.0f * d->noise ? 0.05f : 0.02f) * (p - d->noise);
            d->sig += 0.002f * (d->noise - d->sig); /* a signal gone: its level falls back in some seconds */
        }
    }
    if (p > d->peak) {
        d->peak = p;
    }
    /* a change counts when two blocks agree (one block of noise or fading is no element) */
    bool raw = on;
    on = raw == d->raw ? raw : d->key;
    d->raw = raw;
    if (on == d->key) {
        if (d->run < 60000u) {
            d->run++;
        }
        /* a long space ends the letter and then the word */
        if (!on && d->nsym && d->run >= 2.0f * d->dit) {
            letter(d);
        }
        if (!on && !d->nsym && !d->word_sent && d->count && d->run > 5.0f * d->dit) {
            put(d, ' ');
            d->word_sent = true;
        }
        return;
    }
    float len = (float)d->run;
    float db = d->noise > 0.0f && d->peak > 0.0f ? 10.0f * log10f(d->peak / d->noise) : 0.0f;
    d->tr_len[d->tr_n % CWDEC_TRACE] = (int16_t)(d->key ? d->run : -(int)d->run);
    d->tr_db[d->tr_n % CWDEC_TRACE] = (int8_t)(db > 127.0f ? 127.0f : db < -127.0f ? -127.0f : db);
    d->tr_n++;
    d->peak = 0.0f;
    if (d->key) {
        /* a mark ended: a dit or a dah; the dit learned from both */
        bool dah = len >= 2.0f * d->dit;
        float est = dah ? len / 3.0f : len;
        if (len >= 1.0f) {
            d->dit += 0.25f * (est - d->dit);
            d->dit = d->dit < DIT_MIN ? DIT_MIN : d->dit > DIT_MAX ? DIT_MAX : d->dit;
            if (d->nsym < sizeof d->sym - 1u) {
                d->sym[d->nsym++] = dah ? '-' : '.';
            } else {
                d->nsym = 0; /* too long for a letter: noise */
            }
        }
    }
    d->key = on;
    d->run = 1;
}

void cwdec_feed(cwdec_t *d, const int16_t *x, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        float v = x ? (float)x[i] : 0.0f;
        float s0 = v + d->coef * d->s1 - d->s2;
        d->s2 = d->s1;
        d->s1 = s0;
        if (++d->n >= d->blk) {
            float p = d->s1 * d->s1 + d->s2 * d->s2 - d->coef * d->s1 * d->s2;
            d->s1 = d->s2 = 0.0f;
            d->n = 0;
            block(d, x ? p : -1.0f);
        }
    }
}
