/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "dedrift.h"
#include "ftxdec.h"

#include <ft8/constants.h>
#include <ft8/encode.h>
#include <stdbool.h>
#include <string.h>

#define SEG_BLOCKS 10 /* 1.6 s (bench: 10 x 8 better than 16 x 5 or 13 x 6) */
#define NSEG       8
#define MAXLAG     12 /* fine bins: 37.5 Hz */
#define MAXFINE    (2 * 449)
#define DETREND    16 /* half width of the moving average taken off each profile */
#define Q_MIN      0.25f /* normalised correlation a segment needs to count */
#define SPAN_MIN   2.0f  /* fine bins at either end of the slot: the estimate leans ~0.3 Hz/s without a drift */

/* Work memory, in the decoder's scratch area (ftxdec.h: free while no candidate search runs). */
typedef struct {
    /* mode 0/1: mean level per fine bin over each segment; mode 2: the three arrays' sync rows (the same memory) */
    union {
        uint8_t prof[NSEG][MAXFINE];
        int16_t srow[3][MAXFINE];
    } buf;
    int16_t d_ref[MAXFINE], d_s[MAXFINE];
    uint16_t acc16[MAXFINE];
    uint8_t tmp[MAXFINE];
} work_t;
_Static_assert(sizeof(work_t) <= FTXDEC_SCRATCH, "ftxdec.h FTXDEC_SCRATCH: dedrift's work memory");
#define WK      ((work_t *)(void *)ftxdec_scratch)
#define prof    WK->buf.prof
#define det_ref WK->d_ref
#define det_s   WK->d_s
#define tmp     WK->tmp
#define tmp2    ((uint8_t *)WK->d_s) /* shift_block: the correlation is done by then */
int dedrift_mode = 2; /* 2: from the Costas arrays (the default); (test) 0: segments, a line; 1: segments, piecewise */

/* a profile minus its moving average: only the stations' shapes are left */
static void detrend(const uint8_t *p, int16_t *d, int nf)
{
    int32_t acc = 0;
    int n = 0, lo = 0, hi = 0;
    for (int k = 0; k < nf; k++) {
        while (hi < nf && hi <= k + DETREND) {
            acc += p[hi++];
            n++;
        }
        while (lo < k - DETREND) {
            acc -= p[lo++];
            n--;
        }
        d[k] = (int16_t)(((int32_t)p[k] * n - acc) * 8 / n); /* x8: keeps the fraction */
    }
}

/* fine bin k = 2b + p lives at value t*2*nb + p*nb + b of a block */
static inline int fidx(int t, int k, int nb) { return t * 2 * nb + (k & 1) * nb + (k >> 1); }

/* values n0 .. n0 + n - 1 of p to levels or raw values */
static void unpack_row(const uint8_t *p, int n0, int n, uint8_t *out, const uint8_t *map)
{
    ftxdec_unpack6(p, n0, n, out, map);
}

/* moves block b by o fine bins (rounded): new[k] = old[k + o]. false: nothing moved.
 * A row t is 2 nb values from value t*2*nb: plane 0 (fine bins 2c) then plane 1 (2c + 1). */
static bool shift_block(const dedrift_wf_t *w, int b, float o)
{
    const int nb = w->nbins, nf = 2 * nb;
    int sh = (int)(o >= 0 ? o + 0.5f : o - 0.5f);
    if (sh == 0) {
        return false;
    }
    if (sh > MAXLAG * 2) {
        sh = MAXLAG * 2;
    } else if (sh < -MAXLAG * 2) {
        sh = -MAXLAG * 2;
    }
    uint8_t *m2 = w->blk[b];
    /* new fine bin 2c + p = old fine bin 2c + p + sh: plane (p + sh) & 1, value c + (p + sh) >> 1 (floor) */
    const int sp[2] = {sh & 1, (1 + sh) & 1}, dc[2] = {sh >> 1, (1 + sh) >> 1};
    for (int t = 0; t < w->tsub; t++) {
        unpack_row(m2, t * nf, nf, tmp, NULL);
        for (int n = 0; n < nf; n++) {
            int p = n >= nb, c = n - p * nb, src = c + dc[p];
            tmp2[n] = (src >= 0 && src < nb) ? tmp[sp[p] * nb + src] : ftxdec_fill; /* edges: about the median */
        }
        ftxdec_pack6(m2, t * nf, nf, tmp2);
    }
    return true;
}

static int dedrift_costas(const dedrift_wf_t *w, float rate_out[2]);
static int dedrift_costas4(const dedrift_wf_t *w, float rate_out[2]);
static void make_inv(uint8_t *inv);
static bool shift_frac(const dedrift_wf_t *w, int b, float o, const uint8_t *inv);

int dedrift(const dedrift_wf_t *w, float rate_out[2])
{
    if (w->ft4) {
        return dedrift_costas4(w, rate_out); /* the segment modes are FT8's (test) */
    }
    if (dedrift_mode == 2) {
        return dedrift_costas(w, rate_out);
    }
    const int nb = w->nbins, nf = 2 * nb, b0 = w->first;
    if (nf > MAXFINE || b0 + NSEG * SEG_BLOCKS > w->nblk) {
        return 0;
    }
    /* profiles: mean level per fine bin over each segment's blocks and time subs */
    uint16_t *acc16 = WK->acc16;
    const int rows = SEG_BLOCKS * w->tsub;
    for (int s = 0; s < NSEG; s++) {
        memset(acc16, 0, (size_t)nf * sizeof acc16[0]);
        for (int b = b0 + s * SEG_BLOCKS; b < b0 + (s + 1) * SEG_BLOCKS; b++) {
            const uint8_t *m = w->blk[b];
            for (int t = 0; t < w->tsub; t++) {
                for (int k = 0; k < nf; k++) {
                    acc16[k] += ftxdec_level[ftxdec_get6(m, fidx(t, k, nb))];
                }
            }
        }
        for (int k = 0; k < nf; k++) {
            prof[s][k] = (uint8_t)((acc16[k] + rows / 2) / rows);
        }
    }
    /* each segment against the middle one */
    const int ref = NSEG / 2;
    float off[NSEG], q[NSEG];
    detrend(prof[ref], det_ref, nf);
    int good = 0;
    for (int s = 0; s < NSEG; s++) {
        float c[2 * MAXLAG + 1], e1 = 0, e2 = 0;
        detrend(prof[s], det_s, nf);
        for (int k = MAXLAG; k < nf - MAXLAG; k++) {
            e1 += (float)det_s[k] * det_s[k];
            e2 += (float)det_ref[k] * det_ref[k];
        }
        int best = 0; /* c[] is filled in order: compare only with what is set */
        for (int l = -MAXLAG; l <= MAXLAG; l++) {
            int32_t a = 0;
            for (int k = MAXLAG; k < nf - MAXLAG; k++) {
                a += (int32_t)det_s[k] * det_ref[k - l];
            }
            c[l + MAXLAG] = (float)a;
            if (c[l + MAXLAG] > c[best]) {
                best = l + MAXLAG;
            }
        }
        float d = 0;
        if (best > 0 && best < 2 * MAXLAG) {
            float den = c[best - 1] - 2.0f * c[best] + c[best + 1];
            d = den < 0 ? 0.5f * (c[best - 1] - c[best + 1]) / den : 0.0f;
        }
        off[s] = (float)(best - MAXLAG) + d;
        q[s] = e1 > 0 && e2 > 0 ? c[best] / __builtin_sqrtf(e1 * e2) : 0.0f;
        if (s != ref && q[s] >= Q_MIN && best > 0 && best < 2 * MAXLAG) {
            good++;
        }
    }
    /* o(t) = a + b t + c t^2 through the good segments (least squares weighted by quality; the reference counts at
     * 0); a straight line when fewer than 3 segments besides the reference are good */
    float m[3][4] = {{0}};
    for (int s = 0; s < NSEG; s++) {
        if (s != ref && (q[s] < Q_MIN || off[s] <= -MAXLAG || off[s] >= MAXLAG)) {
            continue;
        }
        float wgt = s == ref ? 1.0f : q[s], t = (float)(s - ref), v[3] = {1.0f, t, t * t};
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                m[i][j] += wgt * v[i] * v[j];
            }
            m[i][3] += wgt * v[i] * off[s];
        }
    }
    int np = 2; /* a straight line: a quadratic fit was worse on the bench (noise, the ends) */
    if (good < 2) {
        if (rate_out) {
            rate_out[0] = rate_out[1] = 0;
        }
        return 0;
    }
    /* Gauss-Jordan on the np x np system */
    for (int i = 0; i < np; i++) {
        float pv = m[i][i];
        if (pv > -1e-6f && pv < 1e-6f) {
            return 0;
        }
        for (int j = i; j < 4; j++) {
            m[i][j] /= pv;
        }
        for (int r = 0; r < np; r++) {
            if (r != i) {
                float f = m[r][i];
                for (int j = i; j < 4; j++) {
                    m[r][j] -= f * m[i][j];
                }
            }
        }
    }
    float slope = m[1][3], curv = np == 3 ? m[2][3] : 0.0f; /* fine bins per segment, per segment^2 */
    if (rate_out) {
        rate_out[0] = slope * 3.125f / (SEG_BLOCKS * 0.16f); /* Hz/s at the middle */
        rate_out[1] = curv * 3.125f;
    }
    /* the fit's offsets at the slot's ends (from the middle): too small, leave the slot as it is */
    const float te = (float)NSEG / 2.0f;
    float e1 = slope * te + curv * te * te, e2 = -slope * te + curv * te * te;
    if (e1 < SPAN_MIN && e1 > -SPAN_MIN && e2 < SPAN_MIN && e2 > -SPAN_MIN) {
        return 0;
    }
    float po[NSEG];
    for (int s = 0; s < NSEG; s++) {
        float ln = slope * (float)(s - ref) + curv * (float)((s - ref) * (s - ref));
        bool ok = s == ref || (q[s] >= Q_MIN && off[s] > -MAXLAG && off[s] < MAXLAG);
        po[s] = ok && (off[s] - ln) < 3.0f && (off[s] - ln) > -3.0f ? off[s] : ln; /* far from the line: an outlier */
    }
    /* move each block back by the line's offset at its middle (in whole fine bins) */
    const float c0 = (float)b0 + (ref + 0.5f) * SEG_BLOCKS;
    int moved = 0;
    for (int b = 0; b < w->nblk; b++) {
        float tb = ((float)b + 0.5f - c0) / SEG_BLOCKS;
        float o = slope * tb + curv * tb * tb; /* the middle stays where it is */
        if (dedrift_mode == 1) {
            /* piecewise: between the segments' own offsets (the line where a segment did not correlate) */
            float u = tb + (float)ref;
            int s0 = (int)(u < 0 ? 0 : u >= NSEG - 1 ? NSEG - 2 : u);
            float f = u - (float)s0;
            if (u < 0 || u > NSEG - 1) {
                o = (u < 0 ? po[0] : po[NSEG - 1]) + slope * (u < 0 ? u : u - (float)(NSEG - 1));
            } else {
                o = po[s0] + f * (po[s0 + 1] - po[s0]);
            }
        }
        if (shift_block(w, b, o)) {
            moved++;
        }
    }
    return moved;
}

/* ---- mode 2: the drift from the FT8 Costas arrays ----
 * Every FT8 message carries the same 7-symbol Costas array three times (symbols 0, 36, 72). The Si4732 moves all
 * stations together, so one hypothesis serves the whole slot: the stations' tone at the first array is a0 fine bins
 * off their tone at the middle array, at the last array a2. For each hypothesis the three arrays' sync scores are
 * added with those offsets over every start time and frequency; the hypothesis with the most sync wins. A straight
 * line (a2 = -a0) first, then a0 and a2 on their own around it (a bend). Then every block is moved back along the
 * parabola through (first array, a0), (middle, 0), (last, a2). */
#define CD      8   /* fine bins searched at the first and the last array (25 Hz: 4.3 Hz/s) */
#define CR      2   /* the bend: a0, a2 around the line */
#define T0_LO   (-6) /* signal start searched, blocks from the slot's start: -0.96 s */
#define T0_HI   18   /* +2.88 s */
#define WIN_MIN 1.04f /* the best hypothesis must beat no drift by this much */
static const uint8_t costas7[7] = {3, 1, 4, 0, 6, 5, 2};

/* sync of array k (0..2) for a signal starting at sub s0, every base bin f (tone 0) */
static void sync_row(const dedrift_wf_t *w, int s0, int k, int16_t *out, int nf)
{
    uint8_t *lv = tmp; /* free until the blocks are moved: the row's levels, plane 0 then plane 1 */
    const int nb = w->nbins;
    memset(out, 0, (size_t)nf * sizeof out[0]);
    for (int j = 0; j < 7; j++) {
        int s = s0 + (36 * k + j) * w->tsub, b = s / w->tsub, t = s % w->tsub;
        if (s < 0 || b >= w->nblk) {
            continue;
        }
        unpack_row(w->blk[b], t * 2 * nb, 2 * nb, lv, ftxdec_level);
        /* fine bin f = 2c + p: plane p's c. The 8 tones of a group at f: f, f+2 .. f+14 (c .. c+7 of the same
         * plane); the expected one against their sum (x8) */
        const int cj = costas7[j];
        for (int p = 0; p < 2; p++) {
            const uint8_t *L = lv + p * nb;
            int g = 0;
            for (int i = 0; i < 8; i++) {
                g += L[i];
            }
            for (int c = 0, f = p; f + 14 < nf; c++, f += 2) {
                if (c > 0) {
                    g += L[c + 7] - L[c - 1];
                }
                out[f] = (int16_t)(out[f] + 8 * L[c + cj] - g);
            }
        }
    }
}

static int64_t hyp_score(const int16_t *s0, const int16_t *s1, const int16_t *s2, int nf, int a0, int a2)
{
    int64_t acc = 0;
    int lo = CD, hi = nf - 15 - CD;
    for (int f = lo; f < hi; f++) {
        int32_t c = (int32_t)s0[f + a0] + s1[f] + s2[f + a2];
        if (c > 0) {
            acc += (int64_t)c * c;
        }
    }
    return acc;
}

static int dedrift_costas(const dedrift_wf_t *w, float rate_out[2])
{
    int16_t (*srow)[MAXFINE] = WK->buf.srow;
    const int nf = 2 * w->nbins;
    if (nf > MAXFINE) {
        return 0;
    }
    int64_t lin[2 * CD + 1] = {0}, bend[2 * CR + 1][2 * CR + 1] = {{0}}, zero = 0;
    /* signal starts on whole symbols (a half-symbol miss still leaves most of the sync) */
    int b_lo = w->first + T0_LO, b_hi = w->first + T0_HI;
    if (b_lo < 0) {
        b_lo = 0;
    }
    static int64_t per_s[T0_HI - T0_LO];
    /* pass 1: the straight lines */
    for (int bs = b_lo; bs < b_hi; bs++) {
        int s = bs * w->tsub;
        for (int k = 0; k < 3; k++) {
            sync_row(w, s, k, srow[k], nf);
        }
        int64_t mx = 0;
        for (int d = -CD; d <= CD; d++) {
            int64_t v = hyp_score(srow[0], srow[1], srow[2], nf, d, -d);
            lin[d + CD] += v;
            mx = v > mx ? v : mx;
        }
        per_s[bs - b_lo] = mx;
    }
    /* pass 2 only where the stations start: the starts with at least a quarter of the best one's sync */
    int64_t smax = 0;
    for (int bs = b_lo; bs < b_hi; bs++) {
        smax = per_s[bs - b_lo] > smax ? per_s[bs - b_lo] : smax;
    }
    int best = CD;
    for (int i = 0; i < 2 * CD + 1; i++) {
        if (lin[i] > lin[best]) {
            best = i;
        }
    }
    int a0 = best - CD, a2 = -a0;
    /* pass 2: the bend around the best line (no drift: the same starts, for the comparison) */
    zero = 0;
    for (int bs = b_lo; bs < b_hi; bs++) {
        if (per_s[bs - b_lo] * 4 < smax) {
            continue;
        }
        int s = bs * w->tsub;
        for (int k = 0; k < 3; k++) {
            sync_row(w, s, k, srow[k], nf);
        }
        for (int i = -CR; i <= CR; i++) {
            for (int j = -CR; j <= CR; j++) {
                int x0 = a0 + i, x2 = a2 + j;
                if (x0 >= -CD && x0 <= CD && x2 >= -CD && x2 <= CD) {
                    bend[i + CR][j + CR] += hyp_score(srow[0], srow[1], srow[2], nf, x0, x2);
                }
            }
        }
        zero += (a0 == 0 && a2 == 0) ? 0 : hyp_score(srow[0], srow[1], srow[2], nf, 0, 0);
    }
    if (a0 == 0 && a2 == 0) {
        zero = bend[CR][CR];
    }
    int bi = CR, bj = CR;
    for (int i = 0; i < 2 * CR + 1; i++) {
        for (int j = 0; j < 2 * CR + 1; j++) {
            if (bend[i][j] > bend[bi][bj]) {
                bi = i;
                bj = j;
            }
        }
    }
    int64_t top = bend[bi][bj];
    a0 += bi - CR;
    a2 += bj - CR;
    /* in symbols from the middle array's centre: o(-36) = a0, o(0) = 0, o(36) = a2 */
    const float lin_k = (float)(a2 - a0) / 72.0f, quad_k = (float)(a2 + a0) / (2.0f * 36.0f * 36.0f);
    if (rate_out) {
        rate_out[0] = lin_k * 3.125f / 0.16f; /* Hz/s at the middle */
        rate_out[1] = (float)(a0 + a2) * 3.125f; /* the bend: Hz the ends sit off the straight line, summed */
    }
    if ((a0 == 0 && a2 == 0) || (float)top < WIN_MIN * (float)zero) {
        return 0;
    }
    /* the middle array's centre: signals start about 0.5 s into the slot (block first + 3) */
    const float mid = (float)w->first + 3.0f + 39.0f;
    int moved = 0;
    for (int b = 0; b < w->nblk; b++) {
        float x = (float)b + 0.5f - mid;
        x = x < -40.0f ? -40.0f : x > 40.0f ? 40.0f : x; /* held past the arrays */
        if (shift_block(w, b, lin_k * x + quad_k * x * x)) {
            moved++;
        }
    }
    return moved;
}

/* ---- FT4: the drift from its four Costas arrays ----
 * An FT4 message carries four different 4-symbol arrays (symbols 1, 34, 67, 100 of 105, 48 ms each). The same idea
 * as FT8's: one hypothesis for the slot, the tone offsets a0 at the first array and a3 at the last (fine bins of
 * 10.4 Hz) against the middle of the message, the two inner arrays on the parabola through them; every hypothesis's
 * summed sync over all starts and frequencies, the best one wins. The message lasts only 5 s, so a drift of 2 Hz/s
 * moves its ends by about half a fine bin: the blocks are moved by fractions (shift_frac), not whole bins. */
#define CD4     4     /* fine bins searched at the first and the last array: 41 Hz over 4.75 s */
#define T4_LO   0     /* signal start searched, blocks from the slot's start: 0 s (DT -0.5 s) */
#define T4_HI   32    /* 1.54 s (DT +1.0 s) */
#define T4_SIG  10.4f /* blocks: a signal starts 0.5 s into the slot */
#define C4_X    49.5f /* symbols from the message's middle to the first and last array's centre */
#define C4_IN   16.5f /* ... to the inner arrays' */

/* sync of FT4 array m (0..3) for a signal starting at block s0 (row t), every base bin f (tone 0: f, f+2, f+4, f+6) */
static void sync_row4(const dedrift_wf_t *w, int s0, int m, int16_t *out, int nf)
{
    uint8_t *lv = tmp;
    const int nb = w->nbins;
    memset(out, 0, (size_t)nf * sizeof out[0]);
    for (int j = 0; j < FT4_LENGTH_SYNC; j++) {
        int s = s0 + (1 + FT4_SYNC_OFFSET * m + j) * w->tsub, b = s / w->tsub, t = s % w->tsub;
        if (s < 0 || b >= w->nblk) {
            continue;
        }
        unpack_row(w->blk[b], t * 2 * nb, 2 * nb, lv, ftxdec_level);
        const int cj = kFT4_Costas_pattern[m][j];
        for (int p = 0; p < 2; p++) {
            const uint8_t *L = lv + p * nb;
            int g = L[0] + L[1] + L[2] + L[3];
            for (int c = 0, f = p; f + 6 < nf; c++, f += 2) {
                if (c > 0) {
                    g += L[c + 3] - L[c - 1];
                }
                out[f] = (int16_t)(out[f] + 8 * L[c + cj] - 2 * g);
            }
        }
    }
}

/* offsets of the four arrays for (a0, a3): the parabola through (-C4_X, a0), (0, 0), (C4_X, a3) */
static void offs4(int a0, int a3, int8_t o[4])
{
    float lin = (float)(a3 - a0) / (2.0f * C4_X), quad = (float)(a3 + a0) / (2.0f * C4_X * C4_X);
    float i1 = -lin * C4_IN + quad * C4_IN * C4_IN, i2 = lin * C4_IN + quad * C4_IN * C4_IN;
    o[0] = (int8_t)a0;
    o[1] = (int8_t)(i1 >= 0 ? i1 + 0.5f : i1 - 0.5f);
    o[2] = (int8_t)(i2 >= 0 ? i2 + 0.5f : i2 - 0.5f);
    o[3] = (int8_t)a3;
}

static int dedrift_costas4(const dedrift_wf_t *w, float rate_out[2])
{
    /* the four sync rows: three in srow, the fourth in d_ref */
    int16_t *sr[4] = {WK->buf.srow[0], WK->buf.srow[1], WK->buf.srow[2], WK->d_ref};
    const int nf = 2 * w->nbins;
    if (rate_out) {
        rate_out[0] = rate_out[1] = 0;
    }
    if (nf > MAXFINE) {
        return 0;
    }
    static int64_t hyp[2 * CD4 + 1][2 * CD4 + 1] __attribute__((section(".ram2")));
    memset(hyp, 0, sizeof hyp);
    static int8_t o[2 * CD4 + 1][2 * CD4 + 1][4] __attribute__((section(".ram2")));
    for (int i = 0; i <= 2 * CD4; i++) {
        for (int j = 0; j <= 2 * CD4; j++) {
            offs4(i - CD4, j - CD4, o[i][j]);
        }
    }
    int b_lo = w->first + T4_LO, b_hi = w->first + T4_HI;
    b_lo = b_lo < 0 ? 0 : b_lo;
    for (int bs = b_lo; bs < b_hi; bs++) {
        for (int m = 0; m < 4; m++) {
            sync_row4(w, bs * w->tsub, m, sr[m], nf);
        }
        for (int i = 0; i <= 2 * CD4; i++) {
            for (int j = 0; j <= 2 * CD4; j++) {
                const int8_t *oo = o[i][j];
                int64_t acc = 0;
                for (int f = CD4; f < nf - 7 - CD4; f++) {
                    int32_t c = (int32_t)sr[0][f + oo[0]] + sr[1][f + oo[1]] + sr[2][f + oo[2]] + sr[3][f + oo[3]];
                    if (c > 0) {
                        acc += (int64_t)c * c;
                    }
                }
                hyp[i][j] += acc;
            }
        }
    }
    int bi = CD4, bj = CD4;
    for (int i = 0; i <= 2 * CD4; i++) {
        for (int j = 0; j <= 2 * CD4; j++) {
            if (hyp[i][j] > hyp[bi][bj]) {
                bi = i;
                bj = j;
            }
        }
    }
    int a0 = bi - CD4, a3 = bj - CD4;
    const float lin_k = (float)(a3 - a0) / (2.0f * C4_X), quad_k = (float)(a3 + a0) / (2.0f * C4_X * C4_X);
    if (rate_out) {
        rate_out[0] = lin_k * 10.4167f / 0.048f;
        rate_out[1] = (float)(a0 + a3) * 10.4167f;
    }
    if ((a0 == 0 && a3 == 0) || (float)hyp[bi][bj] < WIN_MIN * (float)hyp[CD4][CD4]) {
        return 0;
    }
    uint8_t *inv = (uint8_t *)WK->acc16;
    make_inv(inv);
    const float mid = (float)w->first + T4_SIG + 52.5f; /* the message's middle symbol */
    int moved = 0;
    for (int b = 0; b < w->nblk; b++) {
        float x = (float)b + 0.5f - mid;
        x = x < -C4_X - 3.0f ? -C4_X - 3.0f : x > C4_X + 3.0f ? C4_X + 3.0f : x; /* held past the arrays */
        if (shift_frac(w, b, lin_k * x + quad_k * x * x, inv)) {
            moved++;
        }
    }
    return moved;
}

/* ---- the residual, from the decoded signals ----
 * Each decoded signal's tone sequence is known, so at every symbol the tone's peak can be read off the waterfall
 * (fine bins around where the candidate puts it, a parabola through the top three). Taken off each signal's own
 * mean (its place on the 3.125 Hz grid), averaged over the signals per block and smoothed a little, that is the
 * drift the Costas estimate left (bench: the radio's S slots 157 -> 178 of 180 decodes, its Q slots 175 -> 180).
 * Blocks then move by that much, fractions included. */
#define RF_MAXB   140 /* blocks (FT4 134 + 4) */
#define RF_SMOOTH 1  /* half width of the smoothing, blocks (bench: 1 better than 0, 2, 4 or 7) */
#define RF_PEAK   22 /* level a peak needs (median 10: about 6 dB above it) */
#define RF_WMAX   40 /* weight cap: one strong station does not outvote the rest */
#define RF_SIG    200 /* weight a signal needs in all (a few symbols are not enough) */
#define RF_BLK    100 /* weight a smoothed block needs, otherwise its neighbour's value */

typedef struct {
    float num[RF_MAXB], den[RF_MAXB], r[RF_MAXB];
    float sd[FT4_NN], sw[FT4_NN];
} rf_work_t;
_Static_assert(sizeof(rf_work_t) <= sizeof WK->buf, "dedrift_refine's work memory: free while blocks move");
#define RF ((rf_work_t *)(void *)&WK->buf) /* shift_frac uses tmp and d_s only, make_inv acc16 */

/* level of fine bin k, row t of block b (out of range: the fill) */
static inline int lv_at(const dedrift_wf_t *w, int b, int t, int k)
{
    if (k < 0 || k >= 2 * w->nbins) {
        return ftxdec_level[ftxdec_fill];
    }
    return ftxdec_level[ftxdec_get6(w->blk[b], fidx(t, k, w->nbins))];
}

/* level -> the code whose level is nearest, for every level a byte holds (built per call: the table may change) */
static void make_inv(uint8_t *inv)
{
    int q = 0;
    for (int v = 0; v < 256; v++) {
        while (q + 1 < FTXDEC_NLEV && ftxdec_level[q + 1] - v <= v - ftxdec_level[q]) {
            q++;
        }
        inv[v] = (uint8_t)q;
    }
}

/* moves block b by o fine bins, fractions too: new[k] = old[k + o], levels between the two nearest bins */
static bool shift_frac(const dedrift_wf_t *w, int b, float o, const uint8_t *inv)
{
    const int nb = w->nbins, nf = 2 * nb;
    if (o < 0.25f && o > -0.25f) {
        return false;
    }
    o = o > MAXLAG ? MAXLAG : o < -MAXLAG ? -MAXLAG : o;
    const int i0 = (int)(o + MAXLAG) - MAXLAG; /* floor */
    const int fr = (int)((o - (float)i0) * 256.0f + 0.5f), fl = ftxdec_level[ftxdec_fill];
    uint8_t *m2 = w->blk[b], *lv = tmp, *q = tmp2;
    for (int t = 0; t < w->tsub; t++) {
        unpack_row(m2, t * nf, nf, lv, ftxdec_level); /* fine bin 2c + p at p * nb + c */
        for (int n = 0; n < nf; n++) {
            int p = n >= nb, k = 2 * (n - p * nb) + p + i0;
            int a = k >= 0 && k < nf ? lv[(k & 1) * nb + (k >> 1)] : fl;
            int z = k + 1 >= 0 && k + 1 < nf ? lv[((k + 1) & 1) * nb + ((k + 1) >> 1)] : fl;
            q[n] = inv[(a * (256 - fr) + z * fr + 128) >> 8];
        }
        ftxdec_pack6(m2, t * nf, nf, q);
    }
    return true;
}

int dedrift_refine(const dedrift_wf_t *w, const ftx_candidate_t *c, const uint8_t (*payload)[FTX_PAYLOAD_LENGTH_BYTES],
                   int n, float *res_out)
{
    rf_work_t *rw = RF;
    if (res_out) {
        *res_out = 0;
    }
    if (w->nblk > RF_MAXB || n <= 0) {
        return 0;
    }
    memset(rw, 0, sizeof *rw);
    const int nn = w->ft4 ? FT4_NN : FT8_NN;
    for (int i = 0; i < n; i++) {
        uint8_t tones[FT4_NN];
        if (w->ft4) {
            ft4_encode(payload[i], tones);
        } else {
            ft8_encode(payload[i], tones);
        }
        const int k0 = 2 * c[i].freq_offset + c[i].freq_sub, t = c[i].time_sub;
        float m = 0, mw = 0;
        for (int s = 0; s < nn; s++) {
            rw->sw[s] = 0;
            int b = c[i].time_offset + s + w->first, kk = k0 + 2 * tones[s];
            if (b < 0 || b >= w->nblk) {
                continue;
            }
            int L[7];
            for (int d = -3; d <= 3; d++) {
                L[d + 3] = lv_at(w, b, t, kk + d);
            }
            int p = 1; /* the peak within +-2, a parabola through it and its neighbours */
            for (int d = 2; d <= 5; d++) {
                if (L[d] > L[p]) {
                    p = d;
                }
            }
            if (L[p] < RF_PEAK) {
                continue;
            }
            int cv = L[p - 1] - 2 * L[p] + L[p + 1];
            float dl = cv < 0 ? 0.5f * (float)(L[p - 1] - L[p + 1]) / (float)cv : 0;
            dl = dl > 0.5f ? 0.5f : dl < -0.5f ? -0.5f : dl;
            int wt = L[p] - RF_PEAK + 4;
            rw->sd[s] = (float)(p - 3) + dl;
            rw->sw[s] = (float)(wt > RF_WMAX ? RF_WMAX : wt);
            m += rw->sd[s] * rw->sw[s];
            mw += rw->sw[s];
        }
        if (mw < RF_SIG) {
            continue;
        }
        m /= mw;
        for (int s = 0; s < nn; s++) {
            if (rw->sw[s] > 0) {
                int b = c[i].time_offset + s + w->first;
                rw->num[b] += (rw->sd[s] - m) * rw->sw[s];
                rw->den[b] += rw->sw[s];
            }
        }
    }
    /* smoothed per block; where too little was seen, the nearest block before it that was (the first one's at the
     * start) */
    int first_ok = -1;
    for (int b = 0; b < w->nblk; b++) {
        float a = 0, d = 0;
        for (int j = b - RF_SMOOTH; j <= b + RF_SMOOTH; j++) {
            if (j >= 0 && j < w->nblk) {
                a += rw->num[j];
                d += rw->den[j];
            }
        }
        bool ok = d >= RF_BLK;
        rw->r[b] = ok ? a / d : 0;
        if (ok && first_ok < 0) {
            first_ok = b;
            for (int j = 0; j < b; j++) {
                rw->r[j] = rw->r[b];
            }
        } else if (!ok && first_ok >= 0) {
            rw->r[b] = rw->r[b - 1];
        }
    }
    if (first_ok < 0) {
        return 0;
    }
    uint8_t *inv = (uint8_t *)WK->acc16;
    make_inv(inv);
    float big = 0;
    int moved = 0;
    for (int b = 0; b < w->nblk; b++) {
        float a = rw->r[b] < 0 ? -rw->r[b] : rw->r[b];
        big = a > big ? a : big;
        if (shift_frac(w, b, rw->r[b], inv)) {
            moved++;
        }
    }
    if (res_out) {
        *res_out = big;
    }
    return moved;
}
