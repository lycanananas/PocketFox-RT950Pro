/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* WSPR messages: the 50-bit source encoding (types 1, 2 and 3), the K=32 rate 1/2 convolutional code, the
 * interleaver and the sync vector, and a soft-decision Fano sequential decoder. Written from the protocol
 * (K1JT, "The WSPR protocol"); the decoder is the classic Fano algorithm (Karn's formulation). */
#ifndef WSPRCODE_H
#define WSPRCODE_H

#include <stdbool.h>
#include <stdint.h>

#define WSPR_SYMBOLS 162
#define WSPR_BITS    81 /* 50 message bits and 31 zero tail bits */

extern const uint8_t wspr_sync[WSPR_SYMBOLS];

/* "K1ABC FN42 37" (type 1) to the 162 channel symbols (0-3: sync + 2 data). false: not a type 1 message. */
bool wspr_encode(const char *text, uint8_t sym[WSPR_SYMBOLS]);
/* The 11 message bytes (50 bits, MSB first) to their 162 symbols. */
void wspr_encode_bits(const uint8_t data[11], uint8_t sym[WSPR_SYMBOLS]);

/* Soft bits, deinterleaved: soft[i] > 0 means data bit i of the code stream is 1 more likely. The Fano metric comes
 * from a table over -127..127 (wspr_metric_scale sets how sure a value of 127 is). Returns true and the 11 bytes if
 * the decoder reached the end within max_cycles * 81 steps. */
bool wspr_fano(const int8_t soft[WSPR_SYMBOLS], uint8_t data[11], uint32_t max_cycles, int32_t *metric);
extern float wspr_metric_scale; /* log-likelihood ratio per soft unit (default 0.05: 127 is a sure bit) */
/* soft of the channel symbols (interleaved order) -> code order */
void wspr_deinterleave(const int8_t in[WSPR_SYMBOLS], int8_t out[WSPR_SYMBOLS]);

/* The 50 bits to text: "K1ABC FN42 37", "PJ4/K1ABC 37", "<K1ABC> FN42AX 37" (the call from the hash table of calls
 * decoded before; "<...>" if unknown). false: not a valid message (no text). */
bool wspr_unpack(const uint8_t data[11], char text[32]);
/* The 15-bit hash of a call as WSPR uses it (type 3 messages). */
uint32_t wspr_hash(const char *call);
void wspr_hash_clear(void);

#endif
