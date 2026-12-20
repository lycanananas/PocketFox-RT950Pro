/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Common frequency drift of a slot (the Si4732's oscillator after our own TX moves every station together, up to
 * about 2 Hz/s): measured from the waterfall and taken out before the decoder reads it. */
#ifndef DEDRIFT_H
#define DEDRIFT_H

#include <stdint.h>

#include <ft8/decode.h>

typedef struct {
    uint8_t **blk;         /* 3.125 Hz blocks, decoder order: [time sub][bin parity][bin], 6-bit values (ft8dec.h) */
    int nblk, nbins, tsub;
    int first;             /* the first block of the slot itself (the decoder's window starts earlier) */
    int ft4;               /* FT4: 4 tones, 105 symbols, 4 Costas arrays of 4 */
} dedrift_wf_t;

/* Measures the drift from the slot's waterfall and, if it is clear, moves the blocks back in place.
 * rate_out (may be NULL): Hz/s, and the offset at the middle (Hz). Returns the blocks moved. */
extern int dedrift_mode; /* 2: from the Costas arrays (the default); (test) 0: segments, a line; 1: piecewise */
int dedrift(const dedrift_wf_t *w, float rate_out[2]);

/* What is left of the drift after dedrift(), measured on the decoded signals (their tones are known: the peak of
 * each tone against where the candidate puts it), and taken out of the blocks before the next search. c: the
 * decoded candidates and their payloads, in the decoder's blocks (block j is w block j + first). The decoded
 * signals are still in the waterfall (before the subtraction). res_out (may be NULL): the largest residual, fine
 * bins. Returns the blocks moved. */
int dedrift_refine(const dedrift_wf_t *w, const ftx_candidate_t *c, const uint8_t (*payload)[FTX_PAYLOAD_LENGTH_BYTES],
                   int n, float *res_out);

#endif
