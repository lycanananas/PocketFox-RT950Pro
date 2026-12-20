/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: MIT */
#ifndef FT8DEC_H
#define FT8DEC_H

#include <ft8/decode.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* The waterfall the decoder reads (rx.c): one plane of 3.125 Hz bins, a ring of blocks (one FT8 symbol each), block
 * pointers in ft8dec_ring[] (the ring spans two RAM regions). A block holds 2 rows (time subs) x 2 planes (even and
 * odd FFT bins) x num_bins values of 6 bits, packed 4 in 3 bytes: value i is bits 6 (i & 3) .. of the little-endian
 * 24-bit group i >> 2. Value q stands for ft8dec_level[q] (0.5 dB units) above the block's floor ft8dec_floor[].
 * Each block is followed by at least one readable byte (ft8dec_get6 reads 4 bytes). The 6.25 Hz plane the
 * candidate search reads is not stored: it is the larger of each pair (a waterfall with freq_osr 1 is that view). */
#define FT8DEC_NLEV 64
#define FT8DEC_MAXBINS 449 /* bins per row the search's row cache holds */
#define FT8DEC_BYTES6(n) ((n) / 4 * 3) /* bytes of n values (n a multiple of 4) */
#ifndef FT8DEC_TABLE_CONST
#define FT8DEC_TABLE_CONST const /* the host bench builds the tables at run time */
#endif
extern FT8DEC_TABLE_CONST uint8_t ft8dec_level[FT8DEC_NLEV];
extern FT8DEC_TABLE_CONST uint8_t ft8dec_fill; /* the value a subtracted signal's cells get: about the noise median */
extern const uint8_t* ft8dec_floor;
extern uint8_t* ft8dec_ring[];
extern int ft8dec_base, ft8dec_nring;

static inline unsigned ft8dec_get6(const uint8_t* p, int i)
{
    uint32_t g;
    memcpy(&g, p + 3 * (i >> 2), 4); /* little-endian, unaligned: one LDR on Cortex-M4 */
    return (g >> (6 * (i & 3))) & 63u;
}

static inline void ft8dec_put6(uint8_t* p, int i, unsigned v)
{
    uint8_t* q = p + 3 * (i >> 2);
    uint32_t g = q[0] | ((uint32_t)q[1] << 8) | ((uint32_t)q[2] << 16), s = 6u * (unsigned)(i & 3);
    g = (g & ~(63u << s)) | ((v & 63u) << s);
    q[0] = (uint8_t)g;
    q[1] = (uint8_t)(g >> 8);
    q[2] = (uint8_t)(g >> 16);
}

/* Work memory of the candidate search (its row cache), lent to dedrift.c between searches: the decode task uses
 * both, one after the other. */
#define FT8DEC_SCRATCH 13472
extern uint8_t ft8dec_scratch[FT8DEC_SCRATCH];

/* values i0 .. i0 + n - 1 of block p, raw (map NULL) or through map[] */
void ft8dec_unpack6(const uint8_t* p, int i0, int n, uint8_t* out, const uint8_t* map);
/* in[0 .. n - 1] (each < 64) to values i0 .. i0 + n - 1 of block p */
void ft8dec_pack6(uint8_t* p, int i0, int n, const uint8_t* in);

/* A-priori knowledge for one decode attempt: payload bits (77, most significant bit of byte 0 first, as
 * ftx_message_t.payload) that are known, and their values. */
typedef struct {
    uint8_t bits[10];
    uint8_t mask[10];
} ft8dec_ap_t;

/* Decode a candidate with the masked bits forced to the known values. max_hard: at most this many of the other
 * received bits may be overruled by the answer (a check against false decodes). */
bool ft8dec_decode_ap(const ftx_waterfall_t* wf, const ftx_candidate_t* cand, int max_iterations, const ft8dec_ap_t* ap,
                      int max_hard, ftx_message_t* message, ftx_decode_status_t* status);
extern int ft8dec_last_hard;

/* Remove a decoded signal from the waterfall (its tone cells set to ft8dec_fill), so a second candidate search
 * finds what it covered: rows row0..row0+rows-1 from each symbol's first row, tone bin +-bins (of the plane, i.e.
 * 6.25 Hz), both planes. Writes the ring the last ft8dec_map or ftx_find_candidates mapped. */
void ft8dec_subtract(const ftx_waterfall_t* wf, const ftx_candidate_t* cand, const uint8_t payload[10], int row0, int rows,
                     int bins); /* the last ft8dec_decode_ap's overruled bits (for tuning) */

/* FT8's LDPC decoder in integers (src/apps/ft8/ft8dec_ldpc.c): LLRs > 0 mean bit 1, in FT8DEC_LQ units. */
#define FT8DEC_LQ 32 /* LLR units per nat */
void ft8dec_ldpc(const int16_t llr[], int max_iters, uint8_t plain[], int* errors_out);

/* Ordered statistics decoding (order 1) of 174 LLRs: the nearest codeword it finds, and its distance (sum of
 * |LLR| x 64 over the bits it overrules), or -1. The caller checks the CRC. ~2.5 KB of stack. */
int ft8dec_osd(const int16_t llr[], uint8_t plain[]);
extern int ft8dec_ldpc_early; /* stop LDPC early on a candidate that will not converge (as WSJT-X) */
extern int ft8dec_side;        /* after a failed LDPC, retry with each tone + the bins half a tone off (0: no) */
#if FT8DEC_TRACK
extern int ft8dec_track;       /* follow a signal within +-half a tone, symbol by symbol (not built by default) */
#endif
extern int ft8dec_nsync_min;  /* skip candidates with this many or fewer of 21 Costas symbols right (0: no check) */
/* Search at 6.25 Hz, decode at 3.125 Hz: ftx_find_candidates on the 6.25 Hz view (freq_osr 1), then ft8dec_map(wf2)
 * and ft8dec_refine on each candidate: it becomes the best of the four 3.125 Hz positions around it in wf2
 * (freq_osr 2, the same blocks and bins), by sync score. */
void ft8dec_map(const ftx_waterfall_t* wf); /* the ring the next calls read (ftx_find_candidates maps its own) */
void ft8dec_refine(const ftx_waterfall_t* wf2, ftx_candidate_t* c);
#define FT8DEC_MAXBLK 144 /* blocks of one slot the decoder maps (rx.c dec_blocks must fit: FT4 136) */
/* (test) time per stage, in ft8dec_clk() units (the target: DWT cycles); ft8dec_clk 0: not measured */
typedef struct { uint32_t sync, extract, ldpc, osd; uint16_t n_gate, n_ldpc, n_osd, n_ok; } ft8dec_prof_t;
extern ft8dec_prof_t ft8dec_prof;
extern uint32_t (*ft8dec_clk)(void);
extern int ft8dec_osd_max; /* ft8dec.c: try OSD when the LDPC fails and accept up to this distance; 0: off */
extern int ft8dec_last_osd;  /* the last OSD distance (for tuning) */

#endif
