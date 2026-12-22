/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "cwrx.h"
#include "cwdec.h"
#include "app.h"
#include "console.h"
#include "rx.h"

static cwdec_t dec;
static volatile bool on, clear_req;
static float dec_fs;
static int dec_pitch;
static uint32_t logged;

/* in the audio task */
static void tap(const int16_t *x, uint32_t n, float fs)
{
    if (clear_req || fs != dec_fs || cw_pitch_hz() != dec_pitch) {
        dec_fs = fs;
        dec_pitch = cw_pitch_hz();
        cwdec_init(&dec, fs, dec_pitch);
        clear_req = false;
        logged = 0;
    }
    cwdec_feed(&dec, x, n);
    if (cfg.uart_log && dec.count != logged && dec.text[(dec.count - 1u) % CWDEC_TEXT] == ' ') {
        /* a word at a time on the console */
        char t[CWDEC_TEXT];
        uint32_t k = dec.count - logged;
        cwdec_tail(&dec, t, (int)(k < CWDEC_TEXT - 1u ? k : CWDEC_TEXT - 1u));
        console_printf("K cwrx %s\r\n", t);
        logged = dec.count;
    }
}

void cwrx_start(void)
{
    if (!on) {
        clear_req = true;
        dec_fs = 0;
        on = true;
        rx_set_tap(tap);
    }
}

void cwrx_stop(void)
{
    rx_set_tap(NULL);
    on = false;
}

void cwrx_clear(void) { clear_req = true; }

int cwrx_text(char *out, int n, uint32_t *count)
{
    *count = on ? dec.count : 0;
    if (!on) {
        out[0] = 0;
        return 0;
    }
    return cwdec_tail(&dec, out, n);
}

int cwrx_trace(int16_t *len, int8_t *db, int max, float *dit)
{
    *dit = dec.dit;
    return on ? cwdec_trace(&dec, len, db, max) : 0;
}

int cwrx_blocks(int8_t *db, int8_t *thr, bool *key, int max) { return on ? cwdec_blocks(&dec, db, thr, key, max) : 0; }

int cwrx_wpm(void) { return on && dec.count ? cwdec_wpm(&dec) : 0; }
