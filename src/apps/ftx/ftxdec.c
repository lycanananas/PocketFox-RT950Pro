/* SPDX-FileCopyrightText: 2018 Kārlis Goba
 * SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: MIT */
/* FT8 candidate search and demodulation over a 6-bit waterfall (rx.c): a modified copy of ft8_lib's
 * ft8/decode.c (https://github.com/kgoba/ft8_lib). Changes: the waterfall is read through MAG4() (6-bit values,
 * companded above a per-block floor, the 6.25 Hz plane a view of the 3.125 Hz one) instead of uint8_t pointers;
 * a faster FT8 candidate search; decoding with a-priori bits
 * (ftxdec_decode_ap, src/apps/ftx/ftxdec.h); subtraction of decoded signals (ftxdec_subtract).
 *
 * Original license:
 *
 * MIT License
 *
 * Copyright (c) 2018 Kārlis Goba
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include <ft8/decode.h>
#include <ft8/constants.h>
#include <ft8/crc.h>
#include <ft8/ldpc.h>
#include <ft8/encode.h>
#include "ftxdec.h"

#define LDPC ftxdec_ldpc /* integers (src/apps/ftx/ftxdec_ldpc.c) */

#include <stdbool.h>

/* The waterfall (ftxdec.h): 6-bit values in a ring of ftxdec_nring blocks; logical block b is ftxdec_ring[(ftxdec_base
 * + b) % ftxdec_nring]. A waterfall with freq_osr 2 reads the values themselves (index (time sub x 2 + plane) x
 * num_bins + bin); one with freq_osr 1 is the 6.25 Hz view, the larger of each pair (index time sub x num_bins +
 * bin). */
static const ftx_waterfall_t* g_wf;
/* Logical block -> its bytes and floor, set once per decode (ring_map). */
/* FTXDEC_MAXBLK: ftxdec.h */
static const uint8_t* blk_ptr[FTXDEC_MAXBLK] __attribute__((section(".ram2"))); /* set by ring_map */
static uint8_t blk_floor[FTXDEC_MAXBLK] __attribute__((section(".ram2")));
static int g_nb, g_osr = 2;

/* level (no floor) of value i of logical block b in the mapped view */
static inline int LVL(int b, int i)
{
    const uint8_t* p = blk_ptr[b];
    if (g_osr == 2)
        return ftxdec_level[ftxdec_get6(p, i)];
    int t = i / g_nb, j = i + t * g_nb; /* t x 2 nb + bin */
    unsigned a = ftxdec_get6(p, j), c = ftxdec_get6(p, j + g_nb);
    return ftxdec_level[a > c ? a : c];
}
#define VAL(b, i) (blk_floor[b] + LVL((b), (i)))

void ftxdec_unpack6(const uint8_t* p, int i0, int n, uint8_t* out, const uint8_t* map)
{
    int i = 0;
    for (; i < n && ((i0 + i) & 3); ++i) /* to a group boundary */
    {
        unsigned v = ftxdec_get6(p, i0 + i);
        out[i] = map ? map[v] : (uint8_t)v;
    }
    const uint8_t* q = p + 3 * ((i0 + i) >> 2);
    for (; i + 3 < n; i += 4, q += 3)
    {
        uint32_t g = q[0] | ((uint32_t)q[1] << 8) | ((uint32_t)q[2] << 16);
        unsigned a = g & 63u, b = (g >> 6) & 63u, c = (g >> 12) & 63u, d = g >> 18;
        if (map)
        {
            out[i] = map[a];
            out[i + 1] = map[b];
            out[i + 2] = map[c];
            out[i + 3] = map[d];
        }
        else
        {
            out[i] = (uint8_t)a;
            out[i + 1] = (uint8_t)b;
            out[i + 2] = (uint8_t)c;
            out[i + 3] = (uint8_t)d;
        }
    }
    for (; i < n; ++i)
    {
        unsigned v = ftxdec_get6(p, i0 + i);
        out[i] = map ? map[v] : (uint8_t)v;
    }
}

void ftxdec_pack6(uint8_t* p, int i0, int n, const uint8_t* in)
{
    int i = 0;
    for (; i < n && ((i0 + i) & 3); ++i)
        ftxdec_put6(p, i0 + i, in[i]);
    uint8_t* q = p + 3 * ((i0 + i) >> 2);
    for (; i + 3 < n; i += 4, q += 3)
    {
        uint32_t g = in[i] | ((uint32_t)in[i + 1] << 6) | ((uint32_t)in[i + 2] << 12) | ((uint32_t)in[i + 3] << 18);
        q[0] = (uint8_t)g;
        q[1] = (uint8_t)(g >> 8);
        q[2] = (uint8_t)(g >> 16);
    }
    for (; i < n; ++i)
        ftxdec_put6(p, i0 + i, in[i]);
}

static void ring_map(const ftx_waterfall_t* wf)
{
    for (int b = 0; b < wf->num_blocks && b < FTXDEC_MAXBLK; b++)
    {
        int pb = b + ftxdec_base;
        if (pb >= ftxdec_nring)
            pb -= ftxdec_nring;
        blk_ptr[b] = ftxdec_ring[pb];
        blk_floor[b] = ftxdec_floor[pb];
    }
    g_wf = wf;
    g_nb = wf->num_bins;
    g_osr = wf->freq_osr;
}

static inline int MAG4(int i)
{
    /* values per block: time_osr x freq_osr x num_bins */
    int st = g_wf->time_osr * g_osr * g_nb;
    int b = i / st;
    return VAL(b, i - b * st); /* ft8_lib units: 0.5 dB from -120 dB */
}

// #define LOG_LEVEL LOG_DEBUG
// #include "debug.h"

// Lookup table for y = 10*log10(1 + 10^(x/10)), where
//   y - increase in signal level dB when adding a weaker independent signal
//   x - specific relative strength of the weaker signal in dB
// Table index corresponds to x in dB (index 0: 0 dB, index 1: -1 dB etc)

/// Compute log likelihood log(p(1) / p(0)) of 174 message bits for later use in soft-decision LDPC decoding
/// @param[in] wf Waterfall data collected during message slot
/// @param[in] cand Candidate to extract the message from
/// @param[in] code_map Symbol encoding map
/// @param[out] log174 Output of decoded log likelihoods for each of the 174 message bits

/// Packs a string of bits each represented as a zero/non-zero byte in bit_array[],
/// as a string of packed bits starting from the MSB of the first byte of packed[]
/// @param[in] plain Array of bits (0 and nonzero values) with num_bits entires
/// @param[in] num_bits Number of bits (entries) passed in bit_array
/// @param[out] packed Byte-packed bits representing the data in bit_array
static void pack_bits(const uint8_t bit_array[], int num_bits, uint8_t packed[]);

static void heapify_down(ftx_candidate_t heap[], int heap_size);
static void heapify_up(ftx_candidate_t heap[], int heap_size);


static int get_cand_mag(const ftx_waterfall_t* wf, const ftx_candidate_t* candidate)
{
    int offset = candidate->time_offset;
    offset = (offset * wf->time_osr) + candidate->time_sub;
    offset = (offset * wf->freq_osr) + candidate->freq_sub;
    offset = (offset * wf->num_bins) + candidate->freq_offset;
    g_wf = wf; /* both views read the same ring: only the indexing changes */
    g_nb = wf->num_bins;
    g_osr = wf->freq_osr;
    return offset;
}

static int ft8_sync_score(const ftx_waterfall_t* wf, const ftx_candidate_t* candidate)
{
    int score = 0;
    int num_average = 0;
    int o = (candidate->time_sub * wf->freq_osr + candidate->freq_sub) * wf->num_bins + candidate->freq_offset;

    // Compute average score over sync symbols (m+k = 0-7, 36-43, 72-79)
    for (int m = 0; m < FT8_NUM_SYNC; ++m)
    {
        for (int k = 0; k < FT8_LENGTH_SYNC; ++k)
        {
            int block = (FT8_SYNC_OFFSET * m) + k;          // relative to the message
            int block_abs = candidate->time_offset + block; // relative to the captured signal
            if (block_abs < 0)
                continue;
            if (block_abs >= wf->num_blocks)
                break;
            int sm = kFT8_Costas_pattern[k]; // Index of the expected bin
            int i = o + sm;
            int c = LVL(block_abs, i);
            if (sm > 0)
            {
                score += c - LVL(block_abs, i - 1);
                ++num_average;
            }
            if (sm < 7)
            {
                score += c - LVL(block_abs, i + 1);
                ++num_average;
            }
            int v = c + blk_floor[block_abs];
            if ((k > 0) && (block_abs > 0))
            {
                score += v - VAL(block_abs - 1, i);
                ++num_average;
            }
            if (((k + 1) < FT8_LENGTH_SYNC) && ((block_abs + 1) < wf->num_blocks))
            {
                score += v - VAL(block_abs + 1, i);
                ++num_average;
            }
        }
    }

    if (num_average > 0)
        score /= num_average;

    return score;
}

static int ft4_sync_score(const ftx_waterfall_t* wf, const ftx_candidate_t* candidate)
{
    int score = 0;
    int num_average = 0;

    // Get the pointer to symbol 0 of the candidate
    int mag_cand = get_cand_mag(wf, candidate);

    // Compute average score over sync symbols (block = 1-4, 34-37, 67-70, 100-103)
    for (int m = 0; m < FT4_NUM_SYNC; ++m)
    {
        for (int k = 0; k < FT4_LENGTH_SYNC; ++k)
        {
            int block = 1 + (FT4_SYNC_OFFSET * m) + k;
            int block_abs = candidate->time_offset + block;
            // Check for time boundaries
            if (block_abs < 0)
                continue;
            if (block_abs >= wf->num_blocks)
                break;

            // Get the pointer to symbol 'block' of the candidate
            int p4 = mag_cand + (block * wf->block_stride);

            int sm = kFT4_Costas_pattern[m][k]; // Index of the expected bin

            // score += (4 * p4[sm]) - p4[0] - p4[1] - p4[2] - p4[3];
            // num_average += 4;

            // Check only the neighbors of the expected symbol frequency- and time-wise
            if (sm > 0)
            {
                // look at one frequency bin lower
                score += MAG4(p4 + sm) - MAG4(p4 + sm - 1);
                ++num_average;
            }
            if (sm < 3)
            {
                // look at one frequency bin higher
                score += MAG4(p4 + sm) - MAG4(p4 + sm + 1);
                ++num_average;
            }
            if ((k > 0) && (block_abs > 0))
            {
                // look one symbol back in time
                score += MAG4(p4 + sm) - MAG4(p4 + sm - wf->block_stride);
                ++num_average;
            }
            if (((k + 1) < FT4_LENGTH_SYNC) && ((block_abs + 1) < wf->num_blocks))
            {
                // look one symbol forward in time
                score += MAG4(p4 + sm) - MAG4(p4 + sm + wf->block_stride);
                ++num_average;
            }
        }
    }

    if (num_average > 0)
        score /= num_average;

    return score;
}

/* FT8 sync scores of the 6.25 Hz view for one start (time sub, time offset) and every frequency, as
 * ft8_sync_score() would give them (the same integers), but fast: the rows the Costas arrays and their neighbours
 * read are unpacked once into a cache of levels (3 arrays x 9 blocks; the next start reuses 8 of each 9), and a
 * score is a sum of row bytes, +1 for each tone x its weight and -1 for each neighbour, over four frequencies at a
 * time. */
#define CROW_N 9 /* blocks per array: the 7 symbols and one either side */
#define CROW_LEN (FTXDEC_MAXBINS + 8)
typedef struct
{
    uint8_t row[3][CROW_N][CROW_LEN];
    uint8_t tmp[2][FTXDEC_MAXBINS];
    int16_t blk[3][CROW_N];
} crow_t;
uint8_t ftxdec_scratch[FTXDEC_SCRATCH] __attribute__((aligned(8)));
_Static_assert(sizeof(crow_t) <= FTXDEC_SCRATCH, "FTXDEC_SCRATCH: the search's row cache");
#define CR ((crow_t*)(void*)ftxdec_scratch)
#define crow CR->row
#define crow_blk CR->blk
#define crow_tmp CR->tmp

static const uint8_t* coarse_row(int m, int b, int ts)
{
    int k = b % CROW_N;
    uint8_t* r = crow[m][k];
    if (crow_blk[m][k] != b)
    {
        const uint8_t* p = blk_ptr[b];
        int nb = g_nb, j0 = ts * 2 * nb;
        ftxdec_unpack6(p, j0, nb, crow_tmp[0], NULL);
        ftxdec_unpack6(p, j0 + nb, nb, crow_tmp[1], NULL);
        for (int c = 0; c < nb; ++c)
        {
            unsigned x = crow_tmp[0][c], y = crow_tmp[1][c];
            r[c] = ftxdec_level[x > y ? x : y];
        }
        crow_blk[m][k] = (int16_t)b;
    }
    return r;
}

#define SYNC_TERMS (FT8_NUM_SYNC * FT8_LENGTH_SYNC * 4)
static int sync_rows(const ftx_waterfall_t* wf, int ts, int to, const uint8_t* pos[], const uint8_t* neg[], int n[2],
                     int* k_out)
{
    int np = 0, nn = 0, num = 0, k0 = 0;
    for (int m = 0; m < FT8_NUM_SYNC; ++m)
    {
        for (int k = 0; k < FT8_LENGTH_SYNC; ++k)
        {
            int b = to + FT8_SYNC_OFFSET * m + k;
            if (b < 0)
                continue;
            if (b >= wf->num_blocks)
                break;
            int sm = kFT8_Costas_pattern[k], w = 0;
            const uint8_t* r = coarse_row(m, b, ts) + sm;
            if (sm > 0)
            {
                neg[nn++] = r - 1;
                w++;
            }
            if (sm < 7)
            {
                neg[nn++] = r + 1;
                w++;
            }
            if (k > 0 && b > 0)
            {
                neg[nn++] = coarse_row(m, b - 1, ts) + sm;
                k0 += blk_floor[b] - blk_floor[b - 1];
                w++;
            }
            if (k + 1 < FT8_LENGTH_SYNC && b + 1 < wf->num_blocks)
            {
                neg[nn++] = coarse_row(m, b + 1, ts) + sm;
                k0 += blk_floor[b] - blk_floor[b + 1];
                w++;
            }
            for (int x = 0; x < w; ++x)
                pos[np++] = r;
            num += w;
        }
    }
    n[0] = np;
    n[1] = nn;
    *k_out = k0;
    return num;
}

#if defined(__ARM_FEATURE_DSP) && __ARM_FEATURE_DSP
#include <arm_acle.h>
#endif

/* sums of the rows' bytes f .. f + 3: out[j] = sum pos[x][f + j] - sum neg[x][f + j] */
static inline void sync4(const uint8_t* const pos[], const uint8_t* const neg[], const int n[2], int f, int out[4])
{
#if defined(__ARM_FEATURE_DSP) && __ARM_FEATURE_DSP
    uint32_t pe = 0, po = 0, ne = 0, no = 0; /* 16-bit lanes: bytes 0 and 2, 1 and 3 (at most 84 x 255) */
    for (int x = 0; x < n[0]; ++x)
    {
        uint32_t v;
        memcpy(&v, pos[x] + f, 4);
        pe = __uxtab16(pe, v);
        po = __uxtab16(po, __ror(v, 8));
    }
    for (int x = 0; x < n[1]; ++x)
    {
        uint32_t v;
        memcpy(&v, neg[x] + f, 4);
        ne = __uxtab16(ne, v);
        no = __uxtab16(no, __ror(v, 8));
    }
    out[0] = (int)(pe & 0xFFFFu) - (int)(ne & 0xFFFFu);
    out[1] = (int)(po & 0xFFFFu) - (int)(no & 0xFFFFu);
    out[2] = (int)(pe >> 16) - (int)(ne >> 16);
    out[3] = (int)(po >> 16) - (int)(no >> 16);
#else
    for (int j = 0; j < 4; ++j)
    {
        int a = 0;
        for (int x = 0; x < n[0]; ++x)
            a += pos[x][f + j];
        for (int x = 0; x < n[1]; ++x)
            a -= neg[x][f + j];
        out[j] = a;
    }
#endif
}

int ftx_find_candidates(const ftx_waterfall_t* wf, int num_candidates, ftx_candidate_t heap[], int min_score)
{
    bool ft8 = wf->protocol != FTX_PROTOCOL_FT4 && wf->freq_osr == 1 && wf->num_bins <= FTXDEC_MAXBINS;
    static const uint8_t *pos[SYNC_TERMS], *neg[SYNC_TERMS];
    int nt[2] = {0, 0}, k0 = 0, num = 0, sc4[4] = {0, 0, 0, 0};
    int (*sync_fun)(const ftx_waterfall_t*, const ftx_candidate_t*) = (wf->protocol == FTX_PROTOCOL_FT4) ? ft4_sync_score : ft8_sync_score;
    int num_tones = (wf->protocol == FTX_PROTOCOL_FT4) ? 4 : 8;

    int heap_size = 0;
    ftx_candidate_t candidate;
    ring_map(wf);

    // Here we allow time offsets that exceed signal boundaries, as long as we still have all data bits.
    // I.e. we can afford to skip the first 7 or the last 7 Costas symbols, as long as we track how many
    // sync symbols we included in the score, so the score is averaged.
    for (candidate.time_sub = 0; candidate.time_sub < wf->time_osr; ++candidate.time_sub)
    {
        for (int m = 0; m < 3; ++m)
            for (int k = 0; k < CROW_N; ++k)
                crow_blk[m][k] = -1; /* rows of the other time sub, or of an older waterfall */
        for (candidate.freq_sub = 0; candidate.freq_sub < wf->freq_osr; ++candidate.freq_sub)
        {
            /* FT8: -1.6 .. +3.2 s of 160 ms symbols; FT4: -0.48 .. +1.44 s of 48 ms (slot start + 0.5 s is block 10) */
            int t_hi = wf->protocol == FTX_PROTOCOL_FT4 ? 30 : 20;
            for (candidate.time_offset = -10; candidate.time_offset < t_hi; ++candidate.time_offset)
            {
                if (ft8)
                    num = sync_rows(wf, candidate.time_sub, candidate.time_offset, pos, neg, nt, &k0);
                for (candidate.freq_offset = 0; (candidate.freq_offset + num_tones - 1) < wf->num_bins; ++candidate.freq_offset)
                {
                    if (!ft8)
                        candidate.score = sync_fun(wf, &candidate);
                    else
                    {
                        int j = candidate.freq_offset & 3;
                        if (j == 0)
                            sync4(pos, neg, nt, candidate.freq_offset, sc4);
                        candidate.score = num > 0 ? (k0 + sc4[j]) / num : 0;
                    }

                    if (candidate.score < min_score)
                        continue;

                    // If the heap is full AND the current candidate is better than
                    // the worst in the heap, we remove the worst and make space
                    if ((heap_size == num_candidates) && (candidate.score > heap[0].score))
                    {
                        --heap_size;
                        heap[0] = heap[heap_size];
                        heapify_down(heap, heap_size);
                    }

                    // If there's free space in the heap, we add the current candidate
                    if (heap_size < num_candidates)
                    {
                        heap[heap_size] = candidate;
                        ++heap_size;
                        heapify_up(heap, heap_size);
                    }
                }
            }
        }
    }

    // Sort the candidates by sync strength - here we benefit from the heap structure
    int len_unsorted = heap_size;
    while (len_unsorted > 1)
    {
        // Take the top (index 0) element which is guaranteed to have the smallest score,
        // exchange it with the last element in the heap, and decrease the heap size.
        // Then restore the heap property in the new, smaller heap.
        // At the end the elements will be sorted in descending order.
        ftx_candidate_t tmp = heap[len_unsorted - 1];
        heap[len_unsorted - 1] = heap[0];
        heap[0] = tmp;
        len_unsorted--;
        heapify_down(heap, len_unsorted);
    }

    return heap_size;
}

void ftxdec_map(const ftx_waterfall_t* wf) { ring_map(wf); }

void ftxdec_refine(const ftx_waterfall_t* wf2, ftx_candidate_t* c)
{
    /* coarse bin f covers FFT bins 2f and 2f+1; one either side too, in case the pair's max hid the better half */
    ftx_candidate_t t = *c, best = *c;
    int f2 = 2 * c->freq_offset, top = -(1 << 30);
    for (int fine = f2 - 1; fine <= f2 + 2; ++fine)
    {
        t.freq_offset = fine >> 1; /* fine >= -1: -1 >> 1 is -1, skipped below */
        t.freq_sub = fine & 1;
        bool ft4 = wf2->protocol == FTX_PROTOCOL_FT4;
        if (fine < 0 || t.freq_offset + (ft4 ? 3 : 7) >= wf2->num_bins)
            continue;
        int s = ft4 ? ft4_sync_score(wf2, &t) : ft8_sync_score(wf2, &t);
        if (s > top)
        {
            top = s;
            best = t;
        }
    }
    best.score = c->score; /* the order stays the coarse search's */
    *c = best;
}

/* The LDPC result to a message: CRC check, payload. */
static bool finish(const ftx_waterfall_t* wf, const uint8_t plain174[], ftx_message_t* message, ftx_decode_status_t* status)
{
    // Extract payload + CRC (first FTX_LDPC_K bits) packed into a byte array
    uint8_t a91[FTX_LDPC_K_BYTES];
    pack_bits(plain174, FTX_LDPC_K, a91);

    // Extract CRC and check it
    status->crc_extracted = ftx_extract_crc(a91);
    // [1]: 'The CRC is calculated on the source-encoded message, zero-extended from 77 to 82 bits.'
    a91[9] &= 0xF8;
    a91[10] &= 0x00;
    status->crc_calculated = ftx_compute_crc(a91, 96 - 14);

    if (status->crc_extracted != status->crc_calculated)
    {
        return false;
    }

    // Reuse CRC value as a hash for the message (TODO: 14 bits only, should perhaps use full 16 or 32 bits?)
    message->hash = status->crc_calculated;

    if (wf->protocol == FTX_PROTOCOL_FT4)
    {
        // '[..] for FT4 only, in order to avoid transmitting a long string of zeros when sending CQ messages,
        // the assembled 77-bit message is bitwise exclusive-OR’ed with [a] pseudorandom sequence before computing the CRC and FEC parity bits'
        for (int i = 0; i < 10; ++i)
        {
            message->payload[i] = a91[i] ^ kFT4_XOR_sequence[i];
        }
    }
    else
    {
        for (int i = 0; i < 10; ++i)
        {
            message->payload[i] = a91[i];
        }
    }
    return true;
}

static inline int imax2(int a, int b) { return a > b ? a : b; }
static inline int imax4(int a, int b, int c, int d) { return imax2(imax2(a, b), imax2(c, d)); }

static uint32_t isqrt64(uint64_t v)
{
    uint64_t r = 0, b = (uint64_t)1 << 62;
    while (b > v)
    {
        b >>= 2;
    }
    while (b)
    {
        if (v >= r + b)
        {
            v -= r + b;
            r = (r >> 1) + b;
        }
        else
        {
            r >>= 1;
        }
        b >>= 2;
    }
    return (uint32_t)r;
}

/* The 174 bit LLRs of a candidate, in integers: for each of the 58 data symbols, the best tone with the bit set
 * minus the best without (0.5 dB units, Gray coded), then scaled to a variance of 24 (as ft8_lib) in 1/32 nat
 * units (FTXDEC_LQ). FT8 only. */
int ftxdec_side = 2; /* after a failed LDPC: again with each tone = its bin x side + the bins half a tone off (0: no) */
static int tone_val(const ftx_waterfall_t* wf, const ftx_candidate_t* c, int sym, int tone, int a)
{
    int n = 2 * (c->freq_offset + tone) + c->freq_sub + a, plane = n & 1, bin = n >> 1;
    if (n < 0 || bin >= wf->num_bins)
    {
        return 0;
    }
    int block = c->time_offset + sym;
    return MAG4(((block * wf->time_osr + c->time_sub) * wf->freq_osr + plane) * wf->num_bins + bin);
}

#ifndef FTXDEC_TRACK
#define FTXDEC_TRACK 0
#endif
#if FTXDEC_TRACK
/* Tone tracking (freq_osr 2), not built (FTXDEC_TRACK 0). Tried on 2026-12-11: on radio dumps after TX it decoded
 * fewer messages than plain extraction (136 -> ~129); the half-tone retry (ftxdec_side) helps instead. Kept because
 * the idea may pay off with a finer waterfall (6 bit). Build with -DFTXDEC_TRACK=1 and set ftxdec_track.
 *
 * A signal half a tone (one 3.125 Hz bin) off the candidate's grid puts each tone
 * between two of the grid's, at about -4 dB in both; strong ones then fell on the same 4-bit level (the top steps were
 * ~10 dB) and the symbol was a tie. A residual drift of a bin over the slot does that to part of a message. So each
 * data symbol is read on the grid shifted by -1, 0 or +1 bin, whichever has the strongest tone over the symbols
 * around it (TRACK_W either side; the drift is slow). On a signal that sits on its grid that is 0. */
#define TRACK_W 2
int ftxdec_track = 0;

static void track(const ftx_waterfall_t* wf, const ftx_candidate_t* cand, int8_t shift[FT8_ND])
{
    int16_t mx[3][FT8_ND];
    for (int k = 0; k < FT8_ND; ++k)
    {
        int sym = k + ((k < 29) ? 7 : 14), block = cand->time_offset + sym;
        for (int a = 0; a < 3; ++a)
        {
            int m = 0;
            for (int t = 0; t < 8 && block >= 0 && block < wf->num_blocks; ++t)
            {
                int v = tone_val(wf, cand, sym, t, a - 1);
                m = v > m ? v : m;
            }
            mx[a][k] = (int16_t)m;
        }
    }
    for (int k = 0; k < FT8_ND; ++k)
    {
        int sc[3] = {0, 0, 0};
        for (int i = k - TRACK_W; i <= k + TRACK_W; ++i)
        {
            if (i >= 0 && i < FT8_ND)
            {
                for (int a = 0; a < 3; ++a)
                {
                    sc[a] += mx[a][i];
                }
            }
        }
        shift[k] = (int8_t)(sc[0] > sc[1] && sc[0] >= sc[2] ? -1 : sc[2] > sc[1] ? 1 : 0);
    }
}

#endif

/* FT4: 87 data symbols (5-33, 38-66, 71-99) of 4 tones, 2 bits each (Gray coded) */
static void extract4(const ftx_waterfall_t* wf, const ftx_candidate_t* cand, int16_t* log174, int side,
                     int64_t* sum, int64_t* sum2)
{
    int mag = get_cand_mag(wf, cand);
    for (int k = 0; k < FT4_ND; ++k)
    {
        int sym_idx = k + 5 + 4 * (k / 29);
        int block = cand->time_offset + sym_idx;
        int16_t* l = log174 + 2 * k;
        if ((block < 0) || (block >= wf->num_blocks))
        {
            l[0] = l[1] = 0;
            continue;
        }
        int w = mag + sym_idx * wf->block_stride;
        int s2[4];
        for (int j = 0; j < 4; ++j)
        {
            int t = kFT4_Gray_map[j];
            if (side && wf->freq_osr == 2)
                s2[j] = (side * tone_val(wf, cand, sym_idx, t, 0) + tone_val(wf, cand, sym_idx, t, -1) +
                         tone_val(wf, cand, sym_idx, t, 1)) / (side + 2);
            else
                s2[j] = MAG4(w + t);
        }
        l[0] = (int16_t)(imax2(s2[2], s2[3]) - imax2(s2[0], s2[1]));
        l[1] = (int16_t)(imax2(s2[1], s2[3]) - imax2(s2[0], s2[2]));
        for (int i = 0; i < 2; ++i)
        {
            *sum += l[i];
            *sum2 += (int32_t)l[i] * l[i];
        }
    }
}

static void extract(const ftx_waterfall_t* wf, const ftx_candidate_t* cand, int16_t* log174, int side)
{
    int mag = get_cand_mag(wf, cand);
    int64_t sum = 0, sum2 = 0;
    if (wf->protocol == FTX_PROTOCOL_FT4)
        extract4(wf, cand, log174, side, &sum, &sum2);
#if FTXDEC_TRACK
    int8_t shift[FT8_ND];
    bool trk = ftxdec_track && wf->freq_osr == 2;
    if (trk)
    {
        track(wf, cand, shift);
    }
#endif
    for (int k = 0; wf->protocol != FTX_PROTOCOL_FT4 && k < FT8_ND; ++k)
    {
        int sym_idx = k + ((k < 29) ? 7 : 14); /* the data symbols, around the Costas arrays */
        int bit_idx = 3 * k;
        int block = cand->time_offset + sym_idx;
        int16_t* l = log174 + bit_idx;
        if ((block < 0) || (block >= wf->num_blocks))
        {
            l[0] = l[1] = l[2] = 0;
            continue;
        }
        int w = mag + sym_idx * wf->block_stride;
        int s2[8];
        for (int j = 0; j < 8; ++j)
        {
            if (side && wf->freq_osr == 2)
            {
                int t = kFT8_Gray_map[j];
                s2[j] = (side * tone_val(wf, cand, sym_idx, t, 0) + tone_val(wf, cand, sym_idx, t, -1) +
                         tone_val(wf, cand, sym_idx, t, 1)) / (side + 2);
            }
            else
            {
#if FTXDEC_TRACK
                s2[j] = trk ? tone_val(wf, cand, sym_idx, kFT8_Gray_map[j], shift[k]) : MAG4(w + kFT8_Gray_map[j]);
#else
                s2[j] = MAG4(w + kFT8_Gray_map[j]);
#endif
            }
        }
        l[0] = (int16_t)(imax4(s2[4], s2[5], s2[6], s2[7]) - imax4(s2[0], s2[1], s2[2], s2[3]));
        l[1] = (int16_t)(imax4(s2[2], s2[3], s2[6], s2[7]) - imax4(s2[0], s2[1], s2[4], s2[5]));
        l[2] = (int16_t)(imax4(s2[1], s2[3], s2[5], s2[7]) - imax4(s2[0], s2[2], s2[4], s2[6]));
        for (int i = 0; i < 3; ++i)
        {
            sum += l[i];
            sum2 += (int32_t)l[i] * l[i];
        }
    }
    /* variance x N^2 = N sum2 - sum^2; scale = LQ sqrt(24 / variance), applied in 1/4096 */
    int64_t vn = (int64_t)FTX_LDPC_N * sum2 - sum * sum;
    if (vn <= 0)
    {
        for (int i = 0; i < FTX_LDPC_N; ++i)
        {
            log174[i] = 0;
        }
        return;
    }
    /* f = 4096 LQ sqrt(24 N^2 / vn) */
    uint64_t num = (uint64_t)24u * FTXDEC_LQ * FTXDEC_LQ * FTX_LDPC_N * FTX_LDPC_N;
    uint32_t f = isqrt64((num << 24) / (uint64_t)vn);
    for (int i = 0; i < FTX_LDPC_N; ++i)
    {
        int32_t v = (int32_t)(((int64_t)log174[i] * f + 2048) >> 12);
        log174[i] = (int16_t)(v > 30000 ? 30000 : v < -30000 ? -30000 : v);
    }
}

int ftxdec_osd_max, ftxdec_last_osd;
ftxdec_prof_t ftxdec_prof;
uint32_t (*ftxdec_clk)(void);
#define CLK() (ftxdec_clk ? ftxdec_clk() : 0u)

/* WSJT-X's hard sync check (ft8b.f90): in how many of the 21 Costas symbols the strongest of the 8 tones is the
 * expected one; at or below ftxdec_nsync_min the candidate is not decoded at all (0: no check) */
int ftxdec_nsync_min = 6; /* as WSJT-X; host bench: half the decode time, no loss */
static int hard_sync(const ftx_waterfall_t* wf, const ftx_candidate_t* cand);
static int hard_sync4(const ftx_waterfall_t* wf, const ftx_candidate_t* cand)
{
    int mag = get_cand_mag(wf, cand), n = 0;
    for (int m = 0; m < FT4_NUM_SYNC; ++m)
    {
        for (int k = 0; k < FT4_LENGTH_SYNC; ++k)
        {
            int sym = 1 + FT4_SYNC_OFFSET * m + k, block = cand->time_offset + sym;
            if (block < 0 || block >= wf->num_blocks)
                continue;
            int w = mag + sym * wf->block_stride, best = 0, bv = -1;
            for (int j = 0; j < 4; ++j)
            {
                int v = MAG4(w + j);
                if (v > bv)
                {
                    bv = v;
                    best = j;
                }
            }
            n += best == kFT4_Costas_pattern[m][k];
        }
    }
    return n;
}

/* the gate scaled to the sync symbols: FT8 6 of 21, FT4 4 of 16 */
static bool sync_gate(const ftx_waterfall_t* wf, const ftx_candidate_t* cand)
{
    if (!ftxdec_nsync_min)
        return true;
    if (wf->protocol == FTX_PROTOCOL_FT4)
        return hard_sync4(wf, cand) > ftxdec_nsync_min * 16 / 21;
    return hard_sync(wf, cand) > ftxdec_nsync_min;
}

static int hard_sync(const ftx_waterfall_t* wf, const ftx_candidate_t* cand)
{
    int mag = get_cand_mag(wf, cand), n = 0;
    for (int m = 0; m < 3; ++m)
    {
        for (int k = 0; k < 7; ++k)
        {
            int sym = 36 * m + k, block = cand->time_offset + sym;
            if (block < 0 || block >= wf->num_blocks)
            {
                continue;
            }
            int w = mag + sym * wf->block_stride, best = 0, bv = -1;
            for (int j = 0; j < 8; ++j)
            {
                int v = MAG4(w + j);
                if (v > bv)
                {
                    bv = v;
                    best = j;
                }
            }
            n += best == kFT8_Costas_pattern[k];
        }
    }
    return n;
}

/* After a failed LDPC: OSD, accepted below ftxdec_osd_max (a check against false decodes) and with a good CRC. */
static bool osd_try(const ftx_waterfall_t* wf, const int16_t log174[], uint8_t plain174[], ftx_message_t* message,
                    ftx_decode_status_t* status)
{
    if (!ftxdec_osd_max)
    {
        return false;
    }
    uint32_t c0 = CLK();
    int d = ftxdec_osd(log174, plain174);
    ftxdec_prof.osd += CLK() - c0;
    ftxdec_prof.n_osd++;
    ftxdec_last_osd = d;
    if (d < 0 || d > ftxdec_osd_max)
    {
        return false;
    }
    return finish(wf, plain174, message, status);
}

bool ftx_decode_candidate(const ftx_waterfall_t* wf, const ftx_candidate_t* cand, int max_iterations, ftx_message_t* message, ftx_decode_status_t* status)
{
    int16_t log174[FTX_LDPC_N]; // message bits encoded as likelihood (FTXDEC_LQ units)
    uint32_t c0 = CLK();
    if (!sync_gate(wf, cand))
    {
        ftxdec_prof.sync += CLK() - c0;
        ftxdec_prof.n_gate++;
        status->ldpc_errors = FTX_LDPC_M;
        return false;
    }
    uint32_t c1 = CLK();
    extract(wf, cand, log174, 0);
    uint32_t c2 = CLK();

    uint8_t plain174[FTX_LDPC_N]; // message bits (0/1)
    LDPC(log174, max_iterations, plain174, &status->ldpc_errors);
    uint32_t c3 = CLK();
    ftxdec_prof.sync += c1 - c0;
    ftxdec_prof.extract += c2 - c1;
    ftxdec_prof.ldpc += c3 - c2;
    ftxdec_prof.n_ldpc++;
    ftxdec_prof.n_ok += status->ldpc_errors == 0;

    if (status->ldpc_errors > 0 && ftxdec_side && wf->freq_osr == 2)
    {
        /* again with each tone read with its half-tone neighbours (ftxdec_side): a strong signal whose tone and the
         * next one are close (the receiver's wide skirts) */
        int16_t l2[FTX_LDPC_N];
        uint8_t p2[FTX_LDPC_N];
        int e2;
        extract(wf, cand, l2, ftxdec_side);
        uint32_t c4 = CLK();
        LDPC(l2, max_iterations, p2, &e2);
        ftxdec_prof.ldpc += CLK() - c4;
        ftxdec_prof.n_ldpc++;
        if (e2 == 0 && finish(wf, p2, message, status))
        {
            status->ldpc_errors = 0;
            return true;
        }
    }
    if (status->ldpc_errors > 0)
    {
        return osd_try(wf, log174, plain174, message, status);
    }
    return finish(wf, plain174, message, status);
}

void ftxdec_subtract(const ftx_waterfall_t* wf, const ftx_candidate_t* cand, const uint8_t payload[10], int row0, int rows,
                     int bins)
{
    uint8_t tones[FT4_NN];
    bool ft4 = wf->protocol == FTX_PROTOCOL_FT4;
    int nn = ft4 ? FT4_NN : FT8_NN;
    if (ft4)
    {
        uint8_t a77[10]; /* ft4_encode scrambles the payload itself */
        memcpy(a77, payload, sizeof a77);
        ft4_encode(a77, tones);
    }
    else
        ft8_encode(payload, tones);
    for (int k = 0; k < nn; ++k)
    {
        for (int dr = row0; dr < row0 + rows; ++dr)
        {
            int r = (cand->time_offset + k) * wf->time_osr + cand->time_sub + dr;
            if (r < 0)
            {
                continue;
            }
            int b = r / wf->time_osr, sub = r % wf->time_osr;
            if (b >= wf->num_blocks || b >= FTXDEC_MAXBLK)
            {
                continue;
            }
            for (int db = -bins; db <= bins; ++db)
            {
                int bin = cand->freq_offset + tones[k] + db;
                if (bin < 0 || bin >= wf->num_bins)
                {
                    continue;
                }
                /* both planes, whatever the view: the ring itself (also the GUI waterfall and `wf`: they show the
                 * slot after subtraction). Filled with the typical noise level, not the darkest one: a hole below
                 * the noise would give its neighbours false sync. */
                for (int fs = 0; fs < 2; ++fs)
                {
                    ftxdec_put6((uint8_t*)blk_ptr[b], (sub * 2 + fs) * wf->num_bins + bin, ftxdec_fill);
                }
            }
        }
    }
}

static inline int ap_bit(const uint8_t* v, int i) { return (v[i >> 3] >> (7 - (i & 7))) & 1; }

int ftxdec_last_hard;

bool ftxdec_decode_ap(const ftx_waterfall_t* wf, const ftx_candidate_t* cand, int max_iterations, const ftxdec_ap_t* ap,
                      int max_hard, ftx_message_t* message, ftx_decode_status_t* status)
{
    int16_t log174[FTX_LDPC_N];
    uint32_t c0 = CLK();
    if (!sync_gate(wf, cand))
    {
        ftxdec_prof.sync += CLK() - c0;
        ftxdec_prof.n_gate++;
        status->ldpc_errors = FTX_LDPC_M;
        return false;
    }
    extract(wf, cand, log174, 0);
    ftxdec_prof.extract += CLK() - c0;
    /* the received hard decisions, before the known bits are forced */
    uint8_t hard[(FTX_LDPC_N + 7) / 8] = {0};
    int mx = 0;
    for (int i = 0; i < FTX_LDPC_N; ++i)
    {
        if (log174[i] > 0)
        {
            hard[i >> 3] |= (uint8_t)(0x80u >> (i & 7));
        }
        int a = log174[i] < 0 ? -log174[i] : log174[i];
        mx = a > mx ? a : mx;
    }
    mx += mx / 100 + 1;
    /* known bits: certain, a little stronger than the strongest received one (as WSJT-X does) */
    for (int i = 0; i < FTX_LDPC_K - 14; ++i)
    {
        if (ap_bit(ap->mask, i))
        {
            int v = ap_bit(ap->bits, i) ^ (wf->protocol == FTX_PROTOCOL_FT4 && i < 80 ? ap_bit(kFT4_XOR_sequence, i) : 0);
            log174[i] = (int16_t)(v ? mx : -mx);
        }
    }
    uint8_t plain174[FTX_LDPC_N];
    uint32_t c2 = CLK();
    LDPC(log174, max_iterations, plain174, &status->ldpc_errors);
    ftxdec_prof.ldpc += CLK() - c2;
    ftxdec_prof.n_ldpc++;
    if (status->ldpc_errors > 0)
    {
        /* the same distance gate as without known bits: false a-priori OSD decodes on noise come out at 3300-5700
         * (host bench), above OSD_MAX_D */
        if (!ftxdec_osd_max)
        {
            return false;
        }
        uint32_t c4 = CLK();
        int d = ftxdec_osd(log174, plain174);
        ftxdec_prof.osd += CLK() - c4;
        ftxdec_prof.n_osd++;
        ftxdec_last_osd = d;
        if (d < 0 || d > ftxdec_osd_max)
        {
            return false;
        }
    }
    /* how many received bits the answer overrules (the forced ones not counted): a false decode needs many */
    int nh = 0;
    for (int i = 0; i < FTX_LDPC_N; ++i)
    {
        bool forced = i < FTX_LDPC_K - 14 && ap_bit(ap->mask, i);
        if (!forced && ap_bit(hard, i) != plain174[i])
        {
            ++nh;
        }
    }
    ftxdec_last_hard = nh;
    if (nh > max_hard)
    {
        return false;
    }
    return finish(wf, plain174, message, status);
}

static void heapify_down(ftx_candidate_t heap[], int heap_size)
{
    // heapify from the root down
    int current = 0; // root node
    while (true)
    {
        int left = 2 * current + 1;
        int right = left + 1;

        // Find the smallest value of (parent, left child, right child)
        int smallest = current;
        if ((left < heap_size) && (heap[left].score < heap[smallest].score))
        {
            smallest = left;
        }
        if ((right < heap_size) && (heap[right].score < heap[smallest].score))
        {
            smallest = right;
        }

        if (smallest == current)
        {
            break;
        }

        // Exchange the current node with the smallest child and move down to it
        ftx_candidate_t tmp = heap[smallest];
        heap[smallest] = heap[current];
        heap[current] = tmp;
        current = smallest;
    }
}

static void heapify_up(ftx_candidate_t heap[], int heap_size)
{
    // heapify from the last node up
    int current = heap_size - 1;
    while (current > 0)
    {
        int parent = (current - 1) / 2;
        if (!(heap[current].score < heap[parent].score))
        {
            break;
        }

        // Exchange the current node with its parent and move up
        ftx_candidate_t tmp = heap[parent];
        heap[parent] = heap[current];
        heap[current] = tmp;
        current = parent;
    }
}

// Compute unnormalized log likelihood log(p(1) / p(0)) of 2 message bits (1 FSK symbol)
// Compute unnormalized log likelihood log(p(1) / p(0)) of 3 message bits (1 FSK symbol)
// Compute unnormalized log likelihood log(p(1) / p(0)) of bits corresponding to several FSK symbols at once
// Packs a string of bits each represented as a zero/non-zero byte in plain[],
// as a string of packed bits starting from the MSB of the first byte of packed[]
static void pack_bits(const uint8_t bit_array[], int num_bits, uint8_t packed[])
{
    int num_bytes = (num_bits + 7) / 8;
    for (int i = 0; i < num_bytes; ++i)
    {
        packed[i] = 0;
    }

    uint8_t mask = 0x80;
    int byte_idx = 0;
    for (int i = 0; i < num_bits; ++i)
    {
        if (bit_array[i])
        {
            packed[byte_idx] |= mask;
        }
        mask >>= 1;
        if (!mask)
        {
            mask = 0x80;
            ++byte_idx;
        }
    }
}