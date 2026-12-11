/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* FT8's LDPC (174, 91) decoder in integers: layered sum-product with the check-node function
 * phi(x) = -ln(tanh(x / 2)) from a table. LLRs and messages are int16 in 1/32 nat (FT8DEC_LQ). It replaces ft8_lib's float
 * bp_decode (which keeps 4.4 KB of float messages on the stack; here 1.5 KB), using its code tables
 * (kFTX_LDPC_Nm / Mn / Num_rows). */
#include "ft8dec.h"
#include "tables.h"

#include <ft8/constants.h>
#include <stdint.h>

#define LLR_MAX   30000

static int16_t sat16(int32_t v) { return (int16_t)(v > LLR_MAX ? LLR_MAX : v < -LLR_MAX ? -LLR_MAX : v); }

static int phi(int32_t a) { return a >= FT8DEC_PHI_N ? 0 : ft8dec_phi[a]; }

static int parity_errors(const uint8_t plain[])
{
    int errors = 0;
    for (int m = 0; m < FTX_LDPC_M; ++m)
    {
        uint8_t x = 0;
        for (int i = 0; i < kFTX_LDPC_Num_rows[m]; ++i)
        {
            x ^= plain[kFTX_LDPC_Nm[m][i] - 1];
        }
        errors += x;
    }
    return errors;
}

/* WSJT-X's early stop (decode174_91.f90): unsatisfied checks above EARLY_CHECKS that have not gone down for
 * EARLY_FLAT iterations, after EARLY_ITERS: a candidate that will not converge */
#define EARLY_ITERS  10
#define EARLY_FLAT   5
#define EARLY_CHECKS 15
int ft8dec_ldpc_early = 1;

void ft8dec_ldpc(const int16_t llr[], int max_iters, uint8_t plain[], int* errors_out)
{
    int last_errors = FTX_LDPC_M, flat = 0;
    int16_t post[FTX_LDPC_N];   /* posterior LLR of every bit */
    int16_t r[FTX_LDPC_M][7];   /* check-to-bit messages */
    for (int n = 0; n < FTX_LDPC_N; ++n)
    {
        post[n] = llr[n];
    }
    for (int m = 0; m < FTX_LDPC_M; ++m)
    {
        for (int k = 0; k < 7; ++k)
        {
            r[m][k] = 0;
        }
    }
    int min_errors = FTX_LDPC_M;
    for (int iter = 0; iter <= max_iters; ++iter)
    {
        int sum = 0;
        for (int n = 0; n < FTX_LDPC_N; ++n)
        {
            plain[n] = post[n] > 0;
            sum += plain[n];
        }
        if (sum == 0)
        {
            break; /* all zeros: not a message */
        }
        int errors = parity_errors(plain);
        if (errors < min_errors)
        {
            min_errors = errors;
        }
        if (errors == 0 || iter == max_iters)
        {
            break;
        }
        if (iter > 0)
        {
            flat = errors < last_errors ? 0 : flat + 1;
            if (ft8dec_ldpc_early && flat >= EARLY_FLAT && iter >= EARLY_ITERS && errors > EARLY_CHECKS)
            {
                break;
            }
        }
        last_errors = errors;
        for (int m = 0; m < FTX_LDPC_M; ++m)
        {
            int deg = kFTX_LDPC_Num_rows[m];
            int16_t t[7];
            uint8_t f[7];
            int32_t s = 0;
            int neg = 0;
            for (int k = 0; k < deg; ++k)
            {
                int n = kFTX_LDPC_Nm[m][k] - 1;
                t[k] = sat16((int32_t)post[n] - r[m][k]);
                int32_t a = t[k] < 0 ? -t[k] : t[k];
                f[k] = (uint8_t)phi(a);
                s += f[k];
                neg ^= t[k] < 0;
            }
            for (int k = 0; k < deg; ++k)
            {
                int32_t v = phi(s - f[k]);
                /* LLR > 0 means bit 1 here (as ft8_lib), so the parity rule carries (-1)^deg */
                if (neg ^ (t[k] < 0) ^ (deg & 1))
                {
                    v = -v;
                }
                r[m][k] = (int16_t)v;
                post[kFTX_LDPC_Nm[m][k] - 1] = sat16((int32_t)t[k] + v);
            }
        }
    }
    *errors_out = min_errors;
}

/* ---- ordered statistics decoding (OSD), tried after the LDPC decoder gives up ----
 * The 91 most reliable independent bits are taken as the message (Gaussian elimination of the generator matrix
 * with its columns in order of reliability), re-encoded, and so are the variants with one of those bits flipped
 * (order 1); the codeword nearest to the received one (sum of |LLR| over the disagreeing bits) wins. */
#define OSD_W ((FTX_LDPC_N + 31) / 32)

static int gen_bit(int col, int j) /* generator matrix: row j (message bit), column col (codeword bit) */
{
    if (col < FTX_LDPC_K)
    {
        return col == j;
    }
    return (kFTX_LDPC_generator[col - FTX_LDPC_K][j >> 3] >> (7 - (j & 7))) & 1;
}

int ft8dec_osd(const int16_t llr[], uint8_t plain[])
{
    uint32_t a[FTX_LDPC_K][OSD_W];
    uint8_t perm[FTX_LDPC_N];
    uint16_t rel[FTX_LDPC_N]; /* reliability, in permuted order */
    uint32_t hard[OSD_W] = {0};
    for (int n = 0; n < FTX_LDPC_N; ++n)
    {
        perm[n] = (uint8_t)n;
    }
    /* most reliable first (insertion sort on |LLR|) */
    for (int i = 1; i < FTX_LDPC_N; ++i)
    {
        uint8_t p = perm[i];
        int v = llr[p] < 0 ? -llr[p] : llr[p];
        int j = i;
        for (; j > 0; --j)
        {
            int u = llr[perm[j - 1]] < 0 ? -llr[perm[j - 1]] : llr[perm[j - 1]];
            if (u >= v)
            {
                break;
            }
            perm[j] = perm[j - 1];
        }
        perm[j] = p;
    }
    for (int c = 0; c < FTX_LDPC_N; ++c)
    {
        int v = llr[perm[c]];
        rel[c] = (uint16_t)((v < 0 ? -v : v) * 2); /* 1/64 nat, as the float version's |LLR| x 64 */
        if (v > 0)
        {
            hard[c >> 5] |= 1u << (c & 31);
        }
    }
    for (int j = 0; j < FTX_LDPC_K; ++j)
    {
        for (int w = 0; w < OSD_W; ++w)
        {
            a[j][w] = 0;
        }
        for (int c = 0; c < FTX_LDPC_N; ++c)
        {
            if (gen_bit(perm[c], j))
            {
                a[j][c >> 5] |= 1u << (c & 31);
            }
        }
    }
    /* reduce to systematic form on the most reliable independent columns */
    uint8_t piv[FTX_LDPC_K];
    int r = 0;
    for (int c = 0; c < FTX_LDPC_N && r < FTX_LDPC_K; ++c)
    {
        uint32_t bit = 1u << (c & 31);
        int w = c >> 5, k = r;
        while (k < FTX_LDPC_K && !(a[k][w] & bit))
        {
            ++k;
        }
        if (k == FTX_LDPC_K)
        {
            continue;
        }
        if (k != r)
        {
            for (int x = 0; x < OSD_W; ++x)
            {
                uint32_t t = a[k][x];
                a[k][x] = a[r][x];
                a[r][x] = t;
            }
        }
        for (int i = 0; i < FTX_LDPC_K; ++i)
        {
            if (i != r && (a[i][w] & bit))
            {
                for (int x = 0; x < OSD_W; ++x)
                {
                    a[i][x] ^= a[r][x];
                }
            }
        }
        piv[r++] = (uint8_t)c;
    }
    if (r < FTX_LDPC_K)
    {
        return -1;
    }
    /* order 0: the hard decisions on the pivots, re-encoded */
    uint32_t cw[OSD_W] = {0};
    for (int i = 0; i < FTX_LDPC_K; ++i)
    {
        if (hard[piv[i] >> 5] & (1u << (piv[i] & 31)))
        {
            for (int x = 0; x < OSD_W; ++x)
            {
                cw[x] ^= a[i][x];
            }
        }
    }
    int32_t best = -1, best_d = INT32_MAX;
    for (int f = -1; f < FTX_LDPC_K; ++f) /* f: the flipped pivot, -1 none */
    {
        int32_t d = 0;
        for (int x = 0; x < OSD_W; ++x)
        {
            uint32_t diff = cw[x] ^ hard[x] ^ (f >= 0 ? a[f][x] : 0u);
            while (diff)
            {
                int b = __builtin_ctz(diff);
                diff &= diff - 1u;
                d += rel[x * 32 + b];
            }
        }
        if (d < best_d)
        {
            best_d = d;
            best = f;
        }
    }
    for (int c = 0; c < FTX_LDPC_N; ++c)
    {
        uint32_t v = cw[c >> 5] ^ (best >= 0 ? a[best][c >> 5] : 0u);
        plain[perm[c]] = (uint8_t)((v >> (c & 31)) & 1u);
    }
    return (int)best_d;
}
