/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The CW app's decoder on the receiver audio (rx_set_tap): started with the app, at the pitch setting. */
#ifndef CWRX_H
#define CWRX_H
#include <stdbool.h>
#include <stdint.h>

void cwrx_start(void);
void cwrx_stop(void);
void cwrx_clear(void);
/* the last n characters (NUL-terminated); returns how many; *count: characters since start (for redraws) */
int cwrx_text(char *out, int n, uint32_t *count);
int cwrx_wpm(void); /* the speed it reads, 0 when not running */
/* the decoder's last elements (cwdec_trace), 0 when not running */
int cwrx_trace(int16_t *len, int8_t *db, int max, float *dit);
int cwrx_blocks(int8_t *db, int8_t *thr, bool *key, int max); /* cwdec_blocks, 0 when not running */

#endif
