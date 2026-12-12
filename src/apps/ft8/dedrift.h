/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Common frequency drift of a slot (the Si4732's oscillator after our own TX moves every station together, up to
 * about 2 Hz/s): measured from the waterfall and taken out before the decoder reads it. */
#ifndef DEDRIFT_H
#define DEDRIFT_H

#include <stdint.h>

typedef struct {
    uint8_t **blk;         /* 3.125 Hz blocks, decoder order: [time sub][bin parity][bin], 6-bit values (ft8dec.h) */
    int nblk, nbins, tsub;
    int first;             /* the first block of the slot itself (the decoder's window starts earlier) */
} dedrift_wf_t;

/* Measures the drift from the slot's waterfall and, if it is clear, moves the blocks back in place.
 * rate_out (may be NULL): Hz/s, and the offset at the middle (Hz). Returns the blocks moved. */
extern int dedrift_mode; /* 2: from the Costas arrays (the default); (test) 0: segments, a line; 1: piecewise */
int dedrift(const dedrift_wf_t *w, float rate_out[2]);

#endif
