/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "wsprrx.h"
#include "wsprcode.h"
#include "rx.h"
#include "app.h"
#include "console.h"
#include "tables.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FS        12000u
#define DIV       20000u /* 240 MHz / 20000: 12000 S/s */
#define DEC       32u    /* -> 375 S/s */
#define HOP       128u   /* output samples per row: half a symbol (a symbol is 256) */
#define WIN       256u
#define NFFT      512u   /* bins of 0.732 Hz: half the tone spacing */
#define NBIN      300u   /* -150 .. +149 bins around 1500 Hz: +-110 Hz */
#define BIN0      150
#define NROWS     334u   /* 114 s: a start up to row 10 (3.4 s) and 162 symbols of 2 rows */
#define S0_MAX    10     /* start rows searched: 0 .. 3.4 s (DT -1.0 .. +2.4) */
#define NDRIFT    9      /* -4 .. +4 Hz over the transmission */
#define V0        80     /* a row's median is stored as this (0.5 dB units) */
#define BIN_HZ    (375.0f / (float)NFFT)
#define ROW_S     ((float)HOP / 375.0f)
#define SYNC_MIN  0.10f  /* coarse sync a candidate needs */
#define MAX_CANDS 40
#define BUDGET_MS 6000u
#define HARD_MAX  56     /* data bits of the decoded message against the received ones: more disagree -> false */
#define ENBW_DB   (-30.57f) /* 10 log(2.197 Hz / 2500 Hz): the Hann window's noise bandwidth against the reference */

/* ---- state shared with the audio task ---- */
static volatile bool on;
static volatile int32_t cur_period = INT32_MIN;
static volatile uint16_t rows;
static volatile bool collecting, decoding;
static uint32_t nin, dcnt, nout;
static uint64_t ii[3], iq[3], di[3], dq[3]; /* CIC integrators and comb delays, I and Q: they wrap (mod 2^64) */
static uint8_t *pool_hi, *pool_lo;
static uint32_t rows_hi;
static int32_t dec_period;

/* the work memory: the FT8 decoder's (rx_scratch), free while WSPR has the audio; built anew in each period */
typedef struct {
    float hist[2 * WIN];  /* the last WIN complex outputs, by nout % WIN */
    float buf[2 * NFFT];  /* FFT, re/im */
    float lin[256];       /* stored value -> power over the row median */
    float score[NBIN];    /* coarse search: best sync per base bin */
    uint8_t s0[NBIN];
    int8_t dr[NBIN];
    int8_t offs[NDRIFT][WSPR_SYMBOLS];
    int16_t dv[NBIN];
} work_t;
_Static_assert(sizeof(work_t) <= RX_SCRATCH, "WSPR work memory");
#define w (*(work_t *)rx_scratch())

static SemaphoreHandle_t lock;
static wspr_msg_t msgs[WSPR_MSGS] __attribute__((section(".ram2")));
static uint32_t msg_n;
static wspr_stat_t st = {INT32_MIN, 0, false, INT32_MIN, 0, 0, 0};

static uint8_t *row_at(uint32_t r) { return r < rows_hi ? pool_hi + r * NBIN : pool_lo + (r - rows_hi) * NBIN; }

/* ---- DSP ---- */
static float sin_n(uint32_t k) /* sin(2 pi k / 2048) */
{
    const float *s = dsp_sin_q;
    k &= 2047u;
    return k <= 512u ? s[k] : k <= 1024u ? s[1024u - k] : k <= 1536u ? -s[k - 1024u] : -s[2048u - k];
}
static float cos_n(uint32_t k) { return sin_n(k + 512u); }

static void fft512(float *z)
{
    for (uint32_t i = 1, j = 0; i < NFFT; i++) {
        uint32_t bit = NFFT >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j |= bit;
        if (i < j) {
            float t = z[2 * i];
            z[2 * i] = z[2 * j];
            z[2 * j] = t;
            t = z[2 * i + 1];
            z[2 * i + 1] = z[2 * j + 1];
            z[2 * j + 1] = t;
        }
    }
    for (uint32_t len = 2; len <= NFFT; len <<= 1) {
        uint32_t half = len >> 1, step = 2048u / len;
        for (uint32_t j = 0; j < half; j++) {
            float wr = cos_n(j * step), wi = -sin_n(j * step);
            for (uint32_t i = j; i < NFFT; i += len) {
                float *a = &z[2 * i], *b = &z[2 * (i + half)];
                float tr = wr * b[0] - wi * b[1], ti = wr * b[1] + wi * b[0];
                b[0] = a[0] - tr;
                b[1] = a[1] - ti;
                a[0] += tr;
                a[1] += ti;
            }
        }
    }
}

static int cmp_i16(const void *a, const void *b) { return *(const int16_t *)a - *(const int16_t *)b; }

/* row r: the newest WIN outputs, Hann, zero-padded; levels over the row's median */
static void make_row(uint32_t r)
{
    for (uint32_t j = 0; j < WIN; j++) {
        uint32_t k = (nout - WIN + j) % WIN;
        float h = 0.5f * (1.0f - cos_n(j * (2048u / WIN)));
        w.buf[2 * j] = w.hist[2 * k] * h;
        w.buf[2 * j + 1] = w.hist[2 * k + 1] * h;
    }
    memset(&w.buf[2 * WIN], 0, sizeof(float) * 2u * (NFFT - WIN));
    fft512(w.buf);
    static int16_t srt[NBIN] __attribute__((section(".ram2")));
    for (uint32_t b = 0; b < NBIN; b++) {
        uint32_t k = ((int32_t)b - BIN0 + (int32_t)NFFT) % NFFT;
        float p = w.buf[2 * k] * w.buf[2 * k] + w.buf[2 * k + 1] * w.buf[2 * k + 1];
        w.dv[b] = (int16_t)(20.0f * log10f(p + 1e-20f));
        srt[b] = w.dv[b];
    }
    qsort(srt, NBIN, sizeof srt[0], cmp_i16);
    int med = srt[NBIN / 2];
    uint8_t *o = row_at(r);
    for (uint32_t b = 0; b < NBIN; b++) {
        int v = w.dv[b] - med + V0;
        o[b] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
}

static void decode_job(void);

/* the audio task: every chunk */
static void sink(const int16_t *x, uint32_t n, uint64_t utc)
{
    static const int16_t lo_c[8] = {256, 181, 0, -181, -256, -181, 0, 181}; /* 1500 Hz at 12000 S/s, x256 */
    int32_t p = (int32_t)(utc / WSPR_PERIOD_MS);
    if (p != cur_period) {
        cur_period = p;
        nout = 0;
        rows = 0;
        /* a period from its start only, and not while the last one is still being decoded (its rows) */
        collecting = !decoding && utc % WSPR_PERIOD_MS < 1000u;
    }
    if (!collecting) {
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        int32_t v = x ? x[i] : 0;
        uint32_t ph = nin++ & 7u;
        int64_t a = (int64_t)v * lo_c[ph], b = -(int64_t)v * lo_c[(ph + 6u) & 7u]; /* x cos, -x sin */
        ii[0] += (uint64_t)a;
        ii[1] += ii[0];
        ii[2] += ii[1];
        iq[0] += (uint64_t)b;
        iq[1] += iq[0];
        iq[2] += iq[1];
        if (++dcnt < DEC) {
            continue;
        }
        dcnt = 0;
        uint64_t ci = ii[2], cq = iq[2];
        for (int s = 0; s < 3; s++) {
            uint64_t t = ci - di[s];
            di[s] = ci;
            ci = t;
            t = cq - dq[s];
            dq[s] = cq;
            cq = t;
        }
        uint32_t k = nout % WIN;
        w.hist[2 * k] = (float)(int64_t)ci * (1.0f / 8388608.0f);
        w.hist[2 * k + 1] = (float)(int64_t)cq * (1.0f / 8388608.0f);
        nout++;
        if (nout % HOP == 0 && nout >= WIN) {
            uint32_t r = nout / HOP - 2u;
            if (r < NROWS) {
                make_row(r);
                rows = (uint16_t)(r + 1u);
                if (r + 1u == NROWS) {
                    dec_period = p;
                    decoding = true;
                    if (!rx_run_job(decode_job)) {
                        decoding = false;
                    }
                }
            }
        }
    }
}

/* ---- decoder ---- */
static inline float pw(uint32_t r, int b) { return b < 0 || b >= (int)NBIN ? 1.0f : w.lin[row_at(r)[b]]; }

static float sync_score(int f, int s0, int d)
{
    float num = 0, den = 0;
    const int8_t *o = w.offs[d];
    for (int k = 0; k < WSPR_SYMBOLS; k++) {
        uint32_t r = (uint32_t)(s0 + 2 * k);
        int b = f + o[k];
        float p0 = pw(r, b), p1 = pw(r, b + 2), p2 = pw(r, b + 4), p3 = pw(r, b + 6);
        float e = (p1 + p3) - (p0 + p2);
        num += wspr_sync[k] ? e : -e;
        den += p0 + p1 + p2 + p3;
    }
    return den > 0 ? num / den : 0;
}

/* soft symbols, the decode, the check; true and the message filled */
static bool try_decode(int f, int s0, int d, wspr_msg_t *m)
{
    int8_t ch[WSPR_SYMBOLS], soft[WSPR_SYMBOLS];
    float e[WSPR_SYMBOLS], ss = 0;
    const int8_t *o = w.offs[d];
    for (int k = 0; k < WSPR_SYMBOLS; k++) {
        uint32_t r = (uint32_t)(s0 + 2 * k);
        int b = f + o[k] + 2 * wspr_sync[k];
        e[k] = pw(r, b + 4) - pw(r, b); /* data 1 against data 0, on the sync tone's pair */
        ss += e[k] * e[k];
    }
    float rms = sqrtf(ss / WSPR_SYMBOLS);
    if (rms <= 0) {
        return false;
    }
    float mu = 0;
    for (int k = 0; k < WSPR_SYMBOLS; k++) {
        float v = e[k] / rms * 40.0f;
        ch[k] = (int8_t)(v > 127 ? 127 : v < -127 ? -127 : v);
        mu += fabsf(v);
    }
    mu /= WSPR_SYMBOLS;
    /* LLR per unit from the values' spread (two Gaussians at +-mu): 2 mu / var */
    float var = 1600.0f - mu * mu;
    float sc = var > 1.0f ? 2.0f * mu / var : 0.2f;
    wspr_metric_scale = sc < 0.01f ? 0.01f : sc > 0.2f ? 0.2f : sc;
    wspr_deinterleave(ch, soft);
    uint8_t data[11];
    int32_t met;
    if (!wspr_fano(soft, data, 10000, &met)) {
        return false;
    }
    char text[32];
    if (!wspr_unpack(data, text) || strlen(text) >= sizeof m->text) {
        return false;
    }
    uint8_t sym[WSPR_SYMBOLS];
    wspr_encode_bits(data, sym);
    int bad = 0;
    float sig = 0;
    for (int k = 0; k < WSPR_SYMBOLS; k++) {
        bad += (sym[k] >> 1) != (ch[k] > 0);
        uint32_t r = (uint32_t)(s0 + 2 * k);
        sig += pw(r, f + o[k] + 2 * sym[k]) - 1.4427f; /* minus the noise's mean (median / ln 2) */
    }
    if (bad > HARD_MAX) {
        return false;
    }
    sig /= WSPR_SYMBOLS;
    float snr = (sig > 0.01f ? 10.0f * log10f(sig / 1.4427f) : -20.0f) + ENBW_DB;
    m->snr = (int8_t)(snr < -40 ? -40 : snr > 40 ? 40 : lrintf(snr));
    m->dt10 = (int8_t)lrintf(((float)s0 * ROW_S - 1.0f) * 10.0f);
    m->drift = (int8_t)(d - NDRIFT / 2);
    m->hz = (uint16_t)lrintf(1500.0f + ((float)(f - BIN0) + 3.0f) * BIN_HZ);
    memcpy(m->text, text, strlen(text) + 1u);
    return true;
}

static void decode_job(void)
{
    TickType_t t0 = xTaskGetTickCount();
    int32_t period = dec_period;
    for (int v = 0; v < 256; v++) {
        w.lin[v] = powf(10.0f, (float)(v - V0) / 20.0f);
    }
    for (int d = 0; d < NDRIFT; d++) {
        float hz = (float)(d - NDRIFT / 2);
        for (int k = 0; k < WSPR_SYMBOLS; k++) {
            w.offs[d][k] = (int8_t)lrintf(hz / BIN_HZ * ((float)k - 80.5f) / (float)WSPR_SYMBOLS);
        }
    }
    /* coarse search: every base bin, start and drift */
    for (int f = 0; f < (int)NBIN; f++) {
        w.score[f] = -1;
    }
    for (int f = 3; f < (int)NBIN - 9; f++) {
        for (int s0 = 0; s0 <= S0_MAX; s0++) {
            for (int d = 0; d < NDRIFT; d++) {
                float s = sync_score(f, s0, d);
                if (s > w.score[f]) {
                    w.score[f] = s;
                    w.s0[f] = (uint8_t)s0;
                    w.dr[f] = (int8_t)d;
                }
            }
        }
    }
    /* candidates: local maxima over +-2 bins, best first */
    static int16_t cf[MAX_CANDS] __attribute__((section(".ram2")));
    int nc = 0;
    for (int f = 3; f < (int)NBIN - 9; f++) {
        float s = w.score[f];
        if (s < SYNC_MIN) {
            continue;
        }
        bool peak = true;
        for (int j = -2; j <= 2 && peak; j++) {
            peak = j == 0 || f + j < 0 || f + j >= (int)NBIN || w.score[f + j] < s || (w.score[f + j] == s && j > 0);
        }
        if (!peak) {
            continue;
        }
        int i = nc < MAX_CANDS ? nc++ : MAX_CANDS - 1;
        if (i == MAX_CANDS - 1 && nc == MAX_CANDS && w.score[cf[i]] >= s) {
            continue;
        }
        cf[i] = (int16_t)f;
        while (i > 0 && w.score[cf[i - 1]] < w.score[cf[i]]) {
            int16_t t = cf[i];
            cf[i] = cf[i - 1];
            cf[i - 1] = t;
            i--;
        }
    }
    static wspr_msg_t out[WSPR_MSGS] __attribute__((section(".ram2")));
    int nd = 0;
    for (int c = 0; c < nc && nd < (int)WSPR_MSGS; c++) {
        if ((xTaskGetTickCount() - t0) > pdMS_TO_TICKS(BUDGET_MS)) {
            break;
        }
        int f = cf[c];
        wspr_msg_t m;
        bool ok = false;
        static const int8_t tryf[3] = {0, -1, 1};
        for (int t = 0; t < 3 && !ok; t++) {
            ok = try_decode(f + tryf[t], w.s0[f], w.dr[f], &m);
        }
        if (!ok) {
            continue;
        }
        bool dup = false;
        for (int j = 0; j < nd && !dup; j++) {
            dup = !strcmp(out[j].text, m.text);
        }
        if (!dup) {
            m.period = period;
            out[nd++] = m;
        }
    }
    uint32_t ms = (uint32_t)((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS);
    xSemaphoreTake(lock, portMAX_DELAY);
    for (int i = 0; i < nd; i++) {
        msgs[msg_n % WSPR_MSGS] = out[i];
        msg_n++;
    }
    st.last_period = period;
    st.last_dec = (uint16_t)nd;
    st.last_cands = (uint16_t)nc;
    st.last_ms = (uint16_t)ms;
    xSemaphoreGive(lock);
    decoding = false;
    if (cfg.uart_log) {
        char hms[9];
        utc_hms((uint64_t)period * WSPR_PERIOD_MS, hms);
        for (int i = 0; i < nd; i++) {
            console_printf("W %s %3d %+4.1f %4u %+d %s\r\n", hms, out[i].snr, (double)out[i].dt10 / 10.0, out[i].hz,
                           out[i].drift, out[i].text);
        }
        console_printf("WS %s dec %d cand %d ms %lu\r\n", hms, nd, nc, (unsigned long)ms);
    }
}

void wspr_decode_now(void) { decode_job(); }

/* ---- API ---- */
void wspr_rx_start(void)
{
    if (on) {
        return;
    }
    if (!lock) {
        lock = xSemaphoreCreateMutex();
    }
    uint32_t hn, ln;
    rx_pool(&pool_hi, &hn, &pool_lo, &ln);
    rows_hi = hn / NBIN;
    if (rows_hi + ln / NBIN < NROWS) {
        return; /* cannot happen: the pool holds 453 rows */
    }
    cur_period = INT32_MIN;
    collecting = false;
    decoding = false;
    nin = dcnt = nout = 0;
    memset(ii, 0, sizeof ii);
    memset(iq, 0, sizeof iq);
    memset(di, 0, sizeof di);
    memset(dq, 0, sizeof dq);
    on = true;
    rx_set_sink(sink, DIV);
}

void wspr_rx_stop(void)
{
    if (!on) {
        return;
    }
    rx_set_sink(NULL, 0);
    while (decoding) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    on = false;
}

bool wspr_rx_on(void) { return on; }

uint32_t wspr_msg_count(void) { return msg_n; }

bool wspr_msg_get(uint32_t seq, wspr_msg_t *out)
{
    bool ok = false;
    if (!lock) {
        return false;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    if (seq < msg_n && msg_n - seq <= WSPR_MSGS) {
        *out = msgs[seq % WSPR_MSGS];
        ok = true;
    }
    xSemaphoreGive(lock);
    return ok;
}

uint16_t wspr_wf_rows(void) { return on && collecting ? rows : 0u; }

bool wspr_wf_row(uint32_t r, uint8_t *out, int n)
{
    if (!on || !collecting || r >= rows || n <= 0) {
        return false;
    }
    const uint8_t *v = row_at(r); /* a finished row: the audio task writes only later ones */
    for (int c = 0; c < n; c++) {
        uint32_t b0 = (uint32_t)c * NBIN / (uint32_t)n, b1 = (uint32_t)(c + 1) * NBIN / (uint32_t)n;
        unsigned m = 0;
        for (uint32_t b = b0; b < b1 || b == b0; b++) {
            m = v[b] > m ? v[b] : m;
        }
        out[c] = (uint8_t)(m > V0 ? m - V0 : 0u);
    }
    return true;
}

wspr_stat_t wspr_stats(void)
{
    wspr_stat_t s = st;
    s.period = cur_period;
    s.rows = rows;
    s.decoding = decoding;
    return s;
}
