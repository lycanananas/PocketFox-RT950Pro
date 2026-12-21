/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* CW decoder: receiver audio in, text out. The tone at the pitch is measured every 10 ms (Goertzel); a threshold
 * between the noise and the signal's power (each followed while the key is up or down) gives key down / up; the lengths, against a dit
 * length learned from the signal (5-40 WPM), give dits, dahs and the gaps between letters and words. No
 * dependencies but cwkey (the code table); tests/cwdec_test.c. */
#ifndef CWDEC_H
#define CWDEC_H
#include <stdbool.h>
#include <stdint.h>

#define CWDEC_TEXT 160u /* characters kept (a ring): five lines on the CW screen */

typedef struct {
    /* the tone measurement */
    float fs, coef;   /* sample rate, Goertzel coefficient */
    uint16_t blk, n;  /* samples per 10 ms block, samples in it so far */
    float s1, s2;     /* Goertzel state */
    /* levels (power): the noise (key up), the signal (key down), followed */
    float noise, sig;
    uint16_t warm;    /* blocks seen (the noise is learned first) */
    bool raw;         /* the last block over the threshold */
    bool key;         /* key down now (two blocks agree) */
    uint16_t run;     /* blocks of the current mark or space */
    float dit;        /* the dit learned, blocks (10 ms) */
    char sym[8];      /* the dots and dashes of the letter under way */
    uint8_t nsym;
    bool word_sent;   /* the space after the last word is written */
    /* the text */
    char text[CWDEC_TEXT];
    volatile uint32_t count; /* characters written since start */
} cwdec_t;

void cwdec_init(cwdec_t *d, float fs, int pitch_hz);
/* samples (any count); NULL: n samples lost (our own TX, a gap): the key reads up */
void cwdec_feed(cwdec_t *d, const int16_t *x, uint32_t n);
int cwdec_wpm(const cwdec_t *d); /* the speed learned */
/* the last n characters (n < CWDEC_TEXT) into out, NUL-terminated; returns how many */
int cwdec_tail(const cwdec_t *d, char *out, int n);

#endif
