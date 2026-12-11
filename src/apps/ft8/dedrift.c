/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "dedrift.h"

#include <stdbool.h>
#include <string.h>

#define SEG_BLOCKS 10 /* 1.6 s (bench: 10 x 8 better than 16 x 5 or 13 x 6) */
#define NSEG       8
#define MAXLAG     12 /* fine bins: 37.5 Hz */
#define MAXFINE    (2 * 449)
#define DETREND    16 /* half width of the moving average taken off each profile */
#define Q_MIN      0.25f /* normalised correlation a segment needs to count */
#define SPAN_MIN   2.0f  /* fine bins at either end of the slot: the estimate leans ~0.3 Hz/s without a drift */

extern const uint8_t ft8dec_level[16];

/* mode 0/1: mean level per fine bin over each segment; mode 2: the three arrays' sync rows (the same memory) */
static union {
    uint8_t prof[NSEG][MAXFINE];
    int16_t srow[3][MAXFINE];
} buf;
#define prof buf.prof
static int16_t det_ref[MAXFINE], det_s[MAXFINE];
static uint8_t tmp[MAXFINE];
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

static inline unsigned nib(const uint8_t *p, int i) { return (i & 1) ? (p[i >> 1] >> 4) : (p[i >> 1] & 15u); }
static inline void setnib(uint8_t *p, int i, unsigned v)
{
    p[i >> 1] = (i & 1) ? (uint8_t)((p[i >> 1] & 0x0Fu) | (v << 4)) : (uint8_t)((p[i >> 1] & 0xF0u) | v);
}

static unsigned quant4(int d, const uint8_t lvl_lo[16])
{
    unsigned q = 0;
    while (q < 15u && d >= (int)lvl_lo[q + 1u]) {
        q++;
    }
    return q;
}

/* fine bin k = 2b + p lives at nibble t*2*nb + p*nb + b of a block */
static inline int fidx(int t, int k, int nb) { return t * 2 * nb + (k & 1) * nb + (k >> 1); }

/* nibbles n0 .. n0 + n - 1 of p (n0 even) to levels or raw values, a byte at a time */
static void unpack_row(const uint8_t *p, int n0, int n, uint8_t *out, const uint8_t *map)
{
    const uint8_t *q = p + (n0 >> 1);
    int i = 0;
    for (; i + 1 < n; i += 2) {
        uint8_t by = *q++;
        out[i] = map ? map[by & 15u] : (uint8_t)(by & 15u);
        out[i + 1] = map ? map[by >> 4] : (uint8_t)(by >> 4);
    }
    if (i < n) {
        out[i] = map ? map[*q & 15u] : (uint8_t)(*q & 15u);
    }
}

/* moves block b by o fine bins (rounded): new[k] = old[k + o]; rebuilds its coarse plane. false: nothing moved.
 * A row t is 2 nb nibbles from nibble t*2*nb (even): plane 0 (fine bins 2c) then plane 1 (2c + 1). */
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
    uint8_t *m2 = w->blk2[b], *m1 = w->blk1[b];
    /* the coarse plane's value of each fine value: the larger of a pair, on the coarse plane's floor */
    uint8_t cq[16];
    for (unsigned q = 0; q < 16u; q++) {
        cq[q] = (uint8_t)quant4((int)w->fl2[b] + ft8dec_level[q] - (int)w->fl1[b], w->lvl_lo);
    }
    /* new fine bin 2c + p = old fine bin 2c + p + sh: plane (p + sh) & 1, nibble c + (p + sh) >> 1 (floor) */
    const int sp[2] = {sh & 1, (1 + sh) & 1}, dc[2] = {sh >> 1, (1 + sh) >> 1};
    for (int t = 0; t < w->tsub; t++) {
        unpack_row(m2, t * nf, nf, tmp, NULL);
        uint8_t *row = m2 + t * nb; /* byte t*nf/2 */
        uint8_t prev = 0;
        for (int n = 0; n < nf; n++) {
            int p = n >= nb, c = n - p * nb, src = c + dc[p];
            uint8_t v = (src >= 0 && src < nb) ? tmp[sp[p] * nb + src] : 2u; /* edges: about the median */
            if (n & 1) {
                row[n >> 1] = (uint8_t)(prev | (v << 4));
            } else {
                prev = v;
            }
        }
        /* the coarse plane: from the new row, now in place */
        unpack_row(m2, t * nf, nf, tmp, NULL);
        for (int c = 0; c < nb; c++) {
            unsigned qq = tmp[c] > tmp[nb + c] ? tmp[c] : tmp[nb + c];
            setnib(m1, t * nb + c, cq[qq]);
        }
    }
    return true;
}

static int dedrift_costas(const dedrift_wf_t *w, float rate_out[2]);

int dedrift(const dedrift_wf_t *w, float rate_out[2])
{
    if (dedrift_mode == 2) {
        return dedrift_costas(w, rate_out);
    }
    const int nb = w->nbins, nf = 2 * nb, b0 = w->first;
    if (nf > MAXFINE || b0 + NSEG * SEG_BLOCKS > w->nblk) {
        return 0;
    }
    /* profiles: mean level per fine bin over each segment's blocks and time subs */
    static uint16_t acc16[MAXFINE];
    const int rows = SEG_BLOCKS * w->tsub;
    for (int s = 0; s < NSEG; s++) {
        memset(acc16, 0, (size_t)nf * sizeof acc16[0]);
        for (int b = b0 + s * SEG_BLOCKS; b < b0 + (s + 1) * SEG_BLOCKS; b++) {
            const uint8_t *m = w->blk2[b];
            for (int t = 0; t < w->tsub; t++) {
                for (int k = 0; k < nf; k++) {
                    acc16[k] += ft8dec_level[nib(m, fidx(t, k, nb))];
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
        int best = MAXLAG;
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
        unpack_row(w->blk2[b], t * 2 * nb, 2 * nb, lv, ft8dec_level);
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
    int16_t (*srow)[MAXFINE] = buf.srow;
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
