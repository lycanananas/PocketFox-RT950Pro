/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "dsp.h"

#include <math.h>

#define TWO_PI 6.283185307179586

#define CLIP_LO 8u
#define CLIP_HI 4087u

#define COARSE_LEN 1024u /* prefix used for the coarse search */
#define FINE_STEPS 4     /* fine grid: quarter of a full-buffer bin */
#define PHASE_SEGS 8u    /* segments for the phase slope */

dsp_stats_t dsp_stats(const uint16_t *x, uint32_t n)
{
    dsp_stats_t s = {0, 0, 0xFFFFu, 0, 0};
    if (n == 0) {
        s.min = 0;
        return s;
    }
    uint64_t sum = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint16_t v = x[i];
        sum += v;
        if (v < s.min) s.min = v;
        if (v > s.max) s.max = v;
        if (v <= CLIP_LO || v >= CLIP_HI) s.clipped++;
    }
    double mean = (double)sum / n;
    double acc = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        double d = x[i] - mean;
        acc += d * d;
    }
    s.mean_mlsb = (int32_t)lround(mean * 1000.0);
    s.rms_mlsb = (int32_t)lround(sqrt(acc / n) * 1000.0);
    return s;
}

static float mean_of(const uint16_t *x, uint32_t n)
{
    uint64_t sum = 0;
    for (uint32_t i = 0; i < n; i++) {
        sum += x[i];
    }
    return n ? (float)((double)sum / n) : 0.0f;
}

/* Hann-windowed DFT of x[start .. start+len) at f (cycles per sample), phase referenced to sample 0.
 * The oscillator and the window run as float rotations; each call starts them from exact values. */
static void dft(const uint16_t *x, uint32_t start, uint32_t len, float mean, double f, float *re, float *im)
{
    double ph0 = f * (double)start;
    ph0 -= floor(ph0);
    float c = (float)cos(TWO_PI * ph0), s = (float)-sin(TWO_PI * ph0); /* e^{-j 2 pi f t} */
    float dc = (float)cos(TWO_PI * f), ds = (float)-sin(TWO_PI * f);
    float wc = 1.0f, ws = 0.0f; /* cos/sin of 2 pi i / len, for the window */
    float wdc = (float)cos(TWO_PI / len), wds = (float)sin(TWO_PI / len);
    float ar = 0.0f, ai = 0.0f;
    for (uint32_t i = 0; i < len; i++) {
        float v = ((float)x[start + i] - mean) * (0.5f - 0.5f * wc);
        ar += v * c;
        ai += v * s;
        float t = c * dc - s * ds;
        s = c * ds + s * dc;
        c = t;
        t = wc * wdc - ws * wds;
        ws = wc * wds + ws * wdc;
        wc = t;
        if ((i & 255u) == 255u) { /* keep the rotators on the unit circle */
            float g = 1.5f - 0.5f * (c * c + s * s);
            c *= g;
            s *= g;
            g = 1.5f - 0.5f * (wc * wc + ws * ws);
            wc *= g;
            ws *= g;
        }
    }
    *re = ar;
    *im = ai;
}

static float dft_pow(const uint16_t *x, uint32_t start, uint32_t len, float mean, double f)
{
    float re, im;
    dft(x, start, len, mean, f, &re, &im);
    return re * re + im * im;
}

int32_t dsp_tone_amp(const uint16_t *x, uint32_t n, uint32_t rate_num, uint32_t rate_den, uint32_t f_mhz)
{
    if (n < 16 || rate_num == 0) {
        return 0;
    }
    double rate = (double)rate_num / rate_den;
    double f = (f_mhz / 1000.0) / rate;
    float p = dft_pow(x, 0, n, mean_of(x, n), f);
    /* Hann: |X| = A * n / 4 */
    return (int32_t)lround(sqrt((double)p) * 4.0 / n * 1000.0);
}

/* Peak of a parabola through three equally spaced points; offset in steps, -0.5..0.5. */
static double parabolic(float a, float b, float c)
{
    float den = a - 2.0f * b + c;
    if (den >= 0.0f) {
        return 0.0;
    }
    double d = 0.5 * (double)(a - c) / (double)den;
    return d < -0.5 ? -0.5 : (d > 0.5 ? 0.5 : d);
}

dsp_tone_t dsp_tone(const uint16_t *x, uint32_t n, uint32_t rate_num, uint32_t rate_den, uint32_t fmin_hz,
                    uint32_t fmax_hz)
{
    dsp_tone_t r = {0, 0, 0, 0};
    if (n < 256 || rate_num == 0 || rate_den == 0 || fmax_hz <= fmin_hz) {
        return r;
    }
    double rate = (double)rate_num / rate_den;
    if (fmax_hz > rate / 2.0) {
        fmax_hz = (uint32_t)(rate / 2.0);
    }
    float mean = mean_of(x, n);

    /* 1. Coarse: half-bin grid on the prefix. */
    uint32_t lc = n < COARSE_LEN ? n : COARSE_LEN;
    double cstep = 0.5 / lc;
    double f = fmin_hz / rate, fend = fmax_hz / rate, best_f = f;
    float best = -1.0f;
    for (; f <= fend; f += cstep) {
        float p = dft_pow(x, 0, lc, mean, f);
        if (p > best) {
            best = p;
            best_f = f;
        }
    }

    /* 2. Fine: quarter-bin grid over the whole buffer, +-1 coarse step around the coarse peak. */
    double fstep = 1.0 / ((double)n * FINE_STEPS);
    int half = (int)ceil(cstep / fstep) + 1;
    float pp = 0, pb = -1.0f, pn = 0;
    float prev = dft_pow(x, 0, n, mean, best_f - half * fstep);
    float cur = dft_pow(x, 0, n, mean, best_f - (half - 1) * fstep);
    double fine_f = best_f;
    for (int k = -half + 1; k < half; k++) {
        float next = dft_pow(x, 0, n, mean, best_f + (k + 1) * fstep);
        if (cur > pb) {
            pb = cur;
            pp = prev;
            pn = next;
            fine_f = best_f + k * fstep;
        }
        prev = cur;
        cur = next;
    }
    fine_f += parabolic(pp, pb, pn) * fstep;

    /* 3. Phase slope across segments (only if long enough for it to beat the fine search). */
    double est = fine_f, se = 0.0;
    uint32_t seg = n / PHASE_SEGS;
    if (seg >= 256) {
        double t[PHASE_SEGS], ph[PHASE_SEGS];
        double last = 0.0;
        for (uint32_t k = 0; k < PHASE_SEGS; k++) {
            float re, im;
            dft(x, k * seg, seg, mean, fine_f, &re, &im);
            double a = atan2((double)im, (double)re);
            if (k > 0) { /* unwrap against the previous segment */
                while (a - last > M_PI) a -= TWO_PI;
                while (a - last < -M_PI) a += TWO_PI;
            }
            ph[k] = a;
            last = a;
            t[k] = k * (double)seg + (seg - 1) / 2.0;
        }
        double tm = 0, pm = 0;
        for (uint32_t k = 0; k < PHASE_SEGS; k++) {
            tm += t[k];
            pm += ph[k];
        }
        tm /= PHASE_SEGS;
        pm /= PHASE_SEGS;
        double sxy = 0, sxx = 0;
        for (uint32_t k = 0; k < PHASE_SEGS; k++) {
            sxy += (t[k] - tm) * (ph[k] - pm);
            sxx += (t[k] - tm) * (t[k] - tm);
        }
        /* Phase of X falls by 2 pi (f - f0) t for e^{-j...}: a tone above f0 gives a positive slope. */
        double slope = sxy / sxx;
        double rss = 0;
        for (uint32_t k = 0; k < PHASE_SEGS; k++) {
            double e = ph[k] - (pm + slope * (t[k] - tm));
            rss += e * e;
        }
        est = fine_f + slope / TWO_PI;
        se = sqrt(rss / (PHASE_SEGS - 2) / sxx) / TWO_PI;
    }

    /* Amplitude and SNR at the final estimate. */
    float p = dft_pow(x, 0, n, mean, est);
    double amp = sqrt((double)p) * 4.0 / n;
    double ac = 0.0;
    for (uint32_t i = 0; i < n; i++) {
        double d = x[i] - (double)mean;
        ac += d * d;
    }
    ac /= n;
    double pt = amp * amp / 2.0, rest = ac - pt;
    double snr = rest > 1e-9 ? 10.0 * log10(pt / rest) : 99.0;

    r.f_mhz = (int32_t)lround(est * rate * 1000.0);
    r.amp_mlsb = (int32_t)lround(amp * 1000.0);
    r.snr_cb = (int32_t)lround(snr * 100.0);
    r.spread_mhz = (int32_t)lround(se * rate * 1000.0);
    return r;
}

uint32_t dsp_crc32(uint32_t crc, const void *buf, uint32_t len)
{
    const uint8_t *p = buf;
    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}
