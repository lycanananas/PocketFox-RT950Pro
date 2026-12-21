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
#define SIG_MIN    10.0f /* the signal at least this over the noise (10 dB) to be keyed */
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
        /* the threshold: halfway (in dB) between the noise and the signal; before any signal, well over the noise */
        float thr = d->sig > SIG_MIN * d->noise ? sqrtf(d->sig * d->noise) : SIG_MIN * d->noise;
        on = d->key ? p > thr / HYST : p > thr * HYST;
        if (on) {
            d->sig = d->sig > 0.0f && d->key ? d->sig + 0.2f * (p - d->sig) : (p > d->sig ? p : d->sig);
        } else {
            d->noise += 0.05f * (p - d->noise);
            d->sig += 0.002f * (d->noise - d->sig); /* a signal gone: its level falls back in some seconds */
        }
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
