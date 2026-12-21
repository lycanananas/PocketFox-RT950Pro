/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "rx.h"
#include "dedrift.h"
#include "radio.h"
#include "ftxradio.h"
#include "app.h"
#include "capture.h"
#include "console.h"
#include "qso.h"
#include "tables.h"
#include "mem.h"
#include "clock.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#include <ft8/constants.h>
#include <ft8/decode.h>
#include <ft8/encode.h>
#include <ft8/message.h>
#include "ftxdec.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The receiver's mode: FT8 or FT4. A block is one symbol (TSUB rows half a symbol apart), a row one FFT of the
 * newest WIN samples zero-padded to NFFT: bins of half a tone spacing, stored in pairs ("6.25 Hz" below: a tone
 * spacing, FT4's 20.83 Hz). Both modes share the ring's bytes (rx_mode_t.ring blocks of their own size). */
typedef struct {
    uint8_t proto;        /* FTX_PROTOCOL_* */
    uint32_t div;         /* ADC timer period, 240 MHz ticks: the sample rate exactly */
    float rate;           /* S/s */
    uint32_t chunk_ms;    /* CHUNK samples */
    uint32_t cpr;         /* chunks per row */
    uint32_t slot_ms;
    uint32_t sym_ms;      /* a block */
    uint32_t nfft, win;
    uint32_t min_bin, max_bin; /* tone bins (pairs of FFT bins) */
    uint32_t blocks;      /* rows stored per slot / TSUB */
    uint32_t ring;        /* blocks */
    uint32_t dec_blocks;  /* decoded when this many blocks of the slot are in */
    uint32_t gui_blk;     /* blocks per GUI history line */
    uint32_t budget_ms;   /* decode time */
    uint32_t bin_mhz;     /* a tone bin, mHz */
    int dt0_ms;
    float snr_bw_db;
} rx_mode_t;

static const rx_mode_t modes[2] = {
    /* FT8: 6400 S/s, 40 ms chunks, a row every 80 ms (half a symbol); bins 3.125 Hz from 200 Hz to 3 kHz.
     * Ring: DEC_BLOCKS + 12 (1.92 s for the decoder, which needs up to the 1.3 s budget plus the search: ~0.3 s at
     * 240 MHz). Decoded after block 88 (14.24 s): signals with DT up to +0.9 s are whole, and the answer is ready
     * about 1.5 s into the next slot. DT: a signal starting 0.5 s into the slot is reported at t = 540 ms by the
     * decoder (window centre lag). SNR: signal-to-median in a 6.25 Hz bin, scaled to the 2500 Hz reference
     * bandwidth: 10 log(2500 / 6.25) - 1 dB, + 0.75 dB for the 1536 window (checked live: file -14 dB). */
    {FTX_PROTOCOL_FT8, 37500u, 6400.0f, 40u, 2u, 15000u, 160u, 2048u, 1536u, 32u, 481u, 93u, 101u, 89u, 1u, 1300u,
     6250u, 540, 25.75f},
    /* FT4: 240 MHz / 22500 = 10666.67 S/s, so a symbol (48 ms) is 512 samples and a chunk (256) half of one: a row
     * per chunk; bins 10.42 Hz (NFFT 1024, the same window shape). Decoded after block 133 (6.43 s): DT up to
     * +0.9 s, the answer ready before the next slot's key at 8.0 s. The ring also keeps 3 x 99 blocks for the GUI
     * history (a line per 144 ms). DT and SNR as FT8, scaled. */
    {FTX_PROTOCOL_FT4, 22500u, 10666.667f, 24u, 1u, 7500u, 48u, 1024u, 896u, 10u, 145u, 156u, 299u, 134u, 3u, 1000u,
     20833u, 512, 19.0f},
};
static const rx_mode_t *md = &modes[0];
/* mode 2: another app's sink (rx_set_sink): the stream at its rate, the audio handed over, no waterfall */
static rx_mode_t ext_mode;
static uint32_t sink_div;
static volatile uint8_t want_mode; /* applied by the audio task */
static uint8_t cur_mode;
static volatile rx_sink_t sink_fn;
static volatile rx_tap_t tap_fn;
static void (*volatile job_fn)(void); /* rx_run_job */

#define CHUNK       256u                  /* the stream's half buffer: 40 ms FT8, 24 ms FT4 */
#define RATE        (md->rate)
#define CHUNK_MS    (md->chunk_ms)
#define CPR         (md->cpr)
#define SLOT_CHUNKS (md->slot_ms / md->chunk_ms) /* 375; FT4 312 */
#define NFFT        (md->nfft)
#define WIN         (md->win)
#define NCPX        (NFFT / 2u)
#define MIN_BIN     (md->min_bin)
#define MAX_BIN     (md->max_bin)
#define NUM_BINS    (MAX_BIN - MIN_BIN)   /* 449; FT4 135 */
#define TSUB        2u                    /* rows per symbol, half a symbol apart */
#define ROW         (TSUB * NUM_BINS)     /* values per block */
#define ROWS        (md->blocks * TSUB)
#define RING        (md->ring)
#define DEC_BLOCKS  (md->dec_blocks)
#define DRIFT_PRE   4u /* blocks before the slot that dedrift moves too */
#define NFFT_MAX    2048u
#define WIN_MAX     1536u
#define BINS_MAX    449u
#define RING_MAX    299u
#define DEC_MAX     134u
_Static_assert(DEC_MAX <= FTXDEC_MAXBLK, "ftxdec.c maps at most FTXDEC_MAXBLK blocks of a slot");
_Static_assert(RX_WF_LINES == 101u - 2u, "rx.h RX_WF_LINES: the lines rx_wf_line serves (FT8's ring - 2)");
_Static_assert(BINS_MAX <= FTXDEC_MAXBINS, "ftxdec.c: the search's row cache");
_Static_assert(RX_HZ_MAX == (481u - 1u) * 25u / 4u && RX_HZ_MIN == 32u * 25u / 4u, "rx.h: the band");
_Static_assert(RX_WF_CH * 4u <= BINS_MAX, "GUI channels: 4 bins each");

uint32_t rx_slot_ms(void) { return md->slot_ms; }
bool rx_ft4(void) { return md->proto == FTX_PROTOCOL_FT4; }

#define MIN_SCORE  7    /* 6-bit waterfall, host bench: as sensitive as 6 with 4 bits, 20 % fewer LDPC runs */
#define DEC_BUDGET_MS (rx_budget_ms ? rx_budget_ms : md->budget_ms) /* stop trying candidates (best first) after
                                                                        * this: the answer must fit the next slot */
#define MAX_CANDS  100
#define LDPC_ITERS 25
#define AP_MAX_HARD 28 /* host bench: true a-priori decodes overrule 8-26 received bits; a false one had 30 */
#define OSD_MAX_D   2500 /* host bench: true OSD decodes 1242-3103, false ones on noise from 1809 (only odd types) */
#define OSD_CANDS   30   /* OSD (a few ms each) for the best candidates only */
#define MAXDEC     24

#define DT0_MS    (md->dt0_ms)
#define SNR_BW_DB (md->snr_bw_db)

static struct {
    int16_t hist[WIN_MAX];       /* the last WIN samples (the window; the FFT's other NFFT - WIN are zeros) */
    float buf[NFFT_MAX];         /* FFT, re/im interleaved */
    uint8_t row[TSUB * BINS_MAX]; /* the 6.25 Hz rows of the block being built (the larger of each pair), 8-bit */
} ws;
/* the floor of the 6.25 Hz view of each ring block: the median of ws.row - 4 dB (GUI, busy map, SNR) */
static uint8_t floor_view[RING_MAX] __attribute__((section(".ram2")));

/* The waterfall: 3.125 Hz bins (both FFT bins of each 6.25 Hz pair: [time sub][freq sub][bin]), 6 bits a value
 * (ftxdec.h), companded above the block's floor (median - 4 dB): 1 dB steps up to 40 dB, then 2 dB steps up to
 * 87 dB. Host bench against the 4-bit companding (2 dB steps growing to 26 dB at the top): with the Si4732's wide
 * skirts (a tone's neighbour only ~4 dB down) +12 dB stations after our TX 73 % -> 93 %, weak ones as before
 * (agent-docs/waterfall-6bit.md). Value q is ftxdec_level[q]; quant6() is the inverse. The 6.25 Hz plane the search
 * reads is the larger of each pair (ftxdec.c), not stored. */
const uint8_t ftxdec_level[FTXDEC_NLEV] = {
    1,   3,   5,   7,   9,   11,  13,  15,  17,  19,  21,  23,  25,  27,  29,  31,  33,  35,  37,  39,  41,  43,
    45,  47,  49,  51,  53,  55,  57,  59,  61,  63,  65,  67,  69,  71,  73,  75,  77,  79,  82,  86,  90,  94,
    98,  102, 106, 110, 114, 118, 122, 126, 130, 134, 138, 142, 146, 150, 154, 158, 162, 166, 170, 174};
const uint8_t ftxdec_fill = 4; /* level 9: about the noise median (floor + 8) */
#define WF_TX_LINE 18u         /* level 37: our own tones during a key (store_blank) */
static inline unsigned quant6(int d)
{
    return d < 0 ? 0u : d < 80 ? (unsigned)d >> 1 : d < 172 ? 40u + ((unsigned)(d - 80) >> 2) : 63u;
}
const uint8_t *ftxdec_floor;

/* The ring: RING blocks of BLK6 bytes in one byte pool of two regions, RAM2 first, then RAM1, each block whole in
 * one region (and each region followed by the byte ftxdec_get6 may read past a block). The mode decides the block
 * size and count: ring_layout() sets the block pointers. FT8: 68 blocks of 1347 bytes in RAM2 (about what the 4-bit
 * 3.125 Hz ring took), 33 in RAM1 (where the 4-bit 6.25 Hz ring was); FT4: 299 blocks of 405 bytes. */
#define ROW2      (TSUB * 2u * NUM_BINS)
#define BLK6      FTXDEC_BYTES6(ROW2)
#define ROW2_MAX  (TSUB * 2u * BINS_MAX)
#define BLK6_MAX  FTXDEC_BYTES6(ROW2_MAX)
#define POOL_HI   (68u * BLK6_MAX)
#define POOL_LO   (33u * BLK6_MAX)
_Static_assert(ROW2_MAX % 4u == 0u && (TSUB * 2u * 135u) % 4u == 0u, "ftxdec.h: whole groups of 4 values per block");
_Static_assert((POOL_HI / FTXDEC_BYTES6(TSUB * 2u * 135u)) + (POOL_LO / FTXDEC_BYTES6(TSUB * 2u * 135u)) >= RING_MAX,
               "the FT4 ring fits the FT8 ring's bytes");
static struct {
    uint8_t row[ROW2_MAX]; /* the block being built, 8-bit (0.5 dB from -120 dB) */
    uint8_t mag[POOL_HI + 4u];
    uint8_t floor_[RING_MAX];
} ws2 __attribute__((section(".ram2")));
static uint8_t mag_lo[POOL_LO + 4u];
uint8_t *ftxdec_ring[RING_MAX] __attribute__((section(".ram2")));
static volatile uint8_t fosr = 2; /* PocketFox runs only with 224 KB */

static inline uint8_t *blk6(uint32_t phys) { return ftxdec_ring[phys]; }

int rx_fosr(void) { return fosr; }

bool rx_set_fosr(int f)
{
    if (f != 1 && f != 2) {
        return false;
    }
    if (f == 2 && !mem_big()) {
        return false;
    }
    fosr = (uint8_t)f;
    return true;
}
int ftxdec_base, ftxdec_nring = 101;
uint32_t rx_budget_ms; /* (test) console: budget; 0: the mode's */

static SemaphoreHandle_t lock; /* messages, stats, GUI history, call hashes */
static TaskHandle_t dec_task;
static volatile uint32_t dec_req_base;
static volatile int32_t dec_req_slot;
static volatile int32_t dec_req_resid; /* ms: slot start error of the first chunk */
static volatile bool dec_busy;
static volatile int32_t skip_lo = INT32_MAX, skip_hi = INT32_MIN; /* slots not decoded: skip_lo..skip_hi */
static volatile bool frozen;          /* debug dump: the ring is not written */
static volatile uint32_t last_base;   /* ring block of the last decoded slot's block 0 */
static volatile int32_t last_dec_slot = INT32_MIN;
static volatile uint32_t last_g0, dec_req_g0; /* wf_n count of that slot's block 0 (rx_dump4) */
static float peak_db;
/* impulse blanker: running mean square x 2048 (acc += y2 - acc/2048: no rounding bias, also at low audio levels),
 * the sum of squares over a run of loud samples */
static uint64_t nb_acc = 2048ull * 230u * 230u;
static uint32_t nb_hold, nb_run, nb_sum;

/* rx_tx_hold */
#define RX_SETTLE_MS 400u /* after the key: the FFT window (240 ms) full of receiver audio again, and margin */
#define NOISE_DB_N   96u  /* noise_db histogram: 1 dB steps */
static volatile bool tx_hold, dsp_reset;
static volatile uint32_t hold_end;           /* tick: blank until then */
static volatile uint16_t tx_k0 = 0xFFFFu;    /* NUM_BINS index of our tone 0; 0xFFFF none */
static struct {
    uint16_t n[NOISE_DB_N];
} noise_h __attribute__((section(".ram2")));

void rx_tx_hold(bool on, uint16_t hz)
{
    if (on) {
        uint32_t k = (uint32_t)hz * 1000u / md->bin_mhz; /* tone bins */
        tx_k0 = hz && k >= MIN_BIN && k + 8u < MAX_BIN ? (uint16_t)(k - MIN_BIN) : 0xFFFFu;
        tx_hold = true;
    } else if (tx_hold) {
        hold_end = xTaskGetTickCount() + pdMS_TO_TICKS(RX_SETTLE_MS);
        dsp_reset = true;
        tx_hold = false;
    }
}

static unsigned db_of(uint64_t ms) /* 10 log10(mean square), 0..NOISE_DB_N-1 */
{
    float d = 10.0f * log10f((float)ms + 1.0f);
    return d < (float)(NOISE_DB_N - 1u) ? (unsigned)d : NOISE_DB_N - 1u;
}

static uint8_t noise_pct20(void)
{
    uint32_t tot = 0;
    for (unsigned i = 0; i < NOISE_DB_N; i++) {
        tot += noise_h.n[i];
    }
    uint32_t acc = 0;
    unsigned i = 0;
    while (i < NOISE_DB_N - 1u && (acc += noise_h.n[i]) * 5u < tot) {
        i++;
    }
    return (uint8_t)i;
}

/* A block for the time of a key: the previous floor, every value at the noise median, a line on our tones. */
static void store_blank(uint32_t phys)
{
    uint32_t prev = (phys + RING - 1u) % RING;
    uint16_t k0 = tx_k0;
    floor_view[phys] = floor_view[prev];
    ws2.floor_[phys] = ws2.floor_[prev];
    memset(ws2.row, ftxdec_fill, ROW2);
    for (uint32_t r = 0; k0 != 0xFFFFu && r < TSUB * 2u; r++) {
        memset(ws2.row + r * NUM_BINS + k0, WF_TX_LINE, md->proto == FTX_PROTOCOL_FT4 ? 4u : 8u);
    }
    ftxdec_pack6(blk6(phys), 0, (int)ROW2, ws2.row);
}

/* ---- messages ---- */
static rx_msg_t msgs[RX_MSGS];
static uint32_t msg_n;
static rx_stat_t st;

uint32_t rx_msg_count(void) { return msg_n; }

bool rx_msg_get(uint32_t seq, rx_msg_t *out)
{
    bool ok = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (seq < msg_n && msg_n - seq <= RX_MSGS) {
        *out = msgs[seq % RX_MSGS];
        ok = true;
    }
    xSemaphoreGive(lock);
    return ok;
}

void rx_msg_add(const rx_msg_t *m)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    msgs[msg_n % RX_MSGS] = *m;
    msg_n++;
    xSemaphoreGive(lock);
}

rx_stat_t rx_stats(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    rx_stat_t s = st;
    xSemaphoreGive(lock);
    return s;
}

void rx_skip_slots(int32_t first, int32_t last)
{
    skip_lo = INT32_MAX; /* empty while the two change */
    skip_hi = last;
    skip_lo = first;
}

void rx_skip_slot(int32_t slot) { rx_skip_slots(slot, slot); }

bool rx_slot_skipped(int32_t slot) { return slot >= skip_lo && slot <= skip_hi; }

void rx_pause(bool on)
{
    if (on) {
        rx_skip_slots(INT32_MIN, INT32_MAX);
    } else {
        int32_t now = (int32_t)(utc_ms() / RX_SLOT_MS);
        rx_skip_slots(now, now); /* the slot under way began with other audio */
    }
}

/* ---- GUI history and busy map ---- */
static volatile uint32_t wf_n;     /* blocks stored since start: block g sits at ring block g % RING */
static uint8_t busy_cnt[RX_WF_CH];    /* blocks with signal, this slot */
static uint8_t busy_lvl[2][RX_WF_CH]; /* last even / odd slot */

uint32_t rx_wf_count(void) { return wf_n / md->gui_blk; }

/* GUI levels 0..15: the 4-bit companding of earlier versions over the 6.25 Hz view's floor (the palette and the busy
 * map's thresholds stay) */
static const uint8_t gui_lo[16] = {0, 4, 8, 12, 16, 20, 24, 28, 34, 40, 48, 56, 68, 84, 106, 134};

static unsigned chan_max(uint32_t phys, uint32_t c)
{
    const uint8_t *m = blk6(phys);
    unsigned q = 0;
    /* the tone bins over the channel's 25 Hz (FT8: 4) */
    uint32_t k0 = (RX_HZ_MIN + c * 25u) * 1000u / md->bin_mhz, k1 = (RX_HZ_MIN + c * 25u + 25u) * 1000u / md->bin_mhz;
    k0 = k0 > MIN_BIN ? k0 - MIN_BIN : 0u;
    k1 = k1 > MIN_BIN ? k1 - MIN_BIN : 0u;
    k1 = k1 > NUM_BINS ? NUM_BINS : k1 > k0 ? k1 : k0 + 1u;
    for (uint32_t t = 0; t < TSUB; t++) {
        uint32_t i0 = t * 2u * NUM_BINS + k0;
        for (uint32_t k = 0; k < k1 - k0; k++) {
            unsigned a = ftxdec_get6(m, (int)(i0 + k)), b = ftxdec_get6(m, (int)(i0 + NUM_BINS + k));
            a = a > b ? a : b;
            q = a > q ? a : q;
        }
    }
    int d = (int)ws2.floor_[phys] + ftxdec_level[q] - (int)floor_view[phys];
    unsigned g = 0;
    while (g < 15u && d >= (int)gui_lo[g + 1u]) {
        g++;
    }
    return g;
}

bool rx_wf_line(uint32_t n, uint8_t out[RX_WF_CH])
{
    uint32_t have = wf_n, g = md->gui_blk, b0 = n * g; /* a line: the max of g blocks */
    if (n >= have / g || have - b0 > RING - 2u) {
        return false;
    }
    for (uint32_t c = 0; c < RX_WF_CH; c++) {
        unsigned v = 0;
        for (uint32_t i = 0; i < g; i++) {
            unsigned q = chan_max((b0 + i) % RING, c);
            v = q > v ? q : v;
        }
        out[c] = (uint8_t)v;
    }
    return true;
}

void rx_busy(int parity, uint8_t out[RX_WF_CH]) { memcpy(out, busy_lvl[parity & 1], RX_WF_CH); }

uint16_t rx_free_hz(int parity)
{
    const uint8_t *b = busy_lvl[parity & 1];
    /* widest run of quiet channels between 300 and 2400 Hz (channels 4..87), at least 3 (75 Hz) */
    int best = -1, best_len = 0, run = 0;
    for (int i = 4; i <= 88; i++) {
        bool quiet = i < 88 && b[i] <= 1u;
        if (quiet) {
            run++;
        } else {
            if (run > best_len) {
                best_len = run;
                best = i - run;
            }
            run = 0;
        }
    }
    if (best < 0 || best_len < 3) {
        return 0;
    }
    /* tone 0 at the start of the run's middle 50 Hz */
    uint32_t mid = (uint32_t)best * 2u + (uint32_t)best_len - 2u; /* in 12.5 Hz units, start of the signal */
    return (uint16_t)(RX_HZ_MIN + mid * 25u / 2u);
}

static void gui_block(uint32_t phys)
{
    for (uint32_t c = 0; c < RX_WF_CH; c++) {
        if (chan_max(phys, c) >= 6u && busy_cnt[c] < 255u) {
            busy_cnt[c]++;
        }
    }
    wf_n++;
}

static void busy_slot_end(int32_t slot)
{
    uint8_t *l = busy_lvl[slot & 1];
    for (uint32_t c = 0; c < RX_WF_CH; c++) {
        /* 79 symbols of a signal: about 70 blocks lit in its channels (FT4: 105) */
        unsigned v = busy_cnt[c] / (md->proto == FTX_PROTOCOL_FT4 ? 12u : 8u);
        l[c] = (uint8_t)(v > 7u ? 7u : v);
        busy_cnt[c] = 0;
    }
}

/* ---- DSP ---- */
static float sin_k(uint32_t k)
{
    const float *s = dsp_sin_q; /* a quarter of 2048 points */
    k = (k * (NFFT_MAX / NFFT)) & (NFFT_MAX - 1u);
    if (k <= NFFT_MAX / 4u) {
        return s[k];
    }
    if (k <= NFFT_MAX / 2u) {
        return s[NFFT_MAX / 2u - k];
    }
    if (k <= 3u * NFFT_MAX / 4u) {
        return -s[k - NFFT_MAX / 2u];
    }
    return -s[NFFT_MAX - k];
}

static float cos_k(uint32_t k) { return sin_k(k + NFFT / 4u); }

static void fft_cpx(float *z)
{
    for (uint32_t i = 1, j = 0; i < NCPX; i++) {
        uint32_t bit = NCPX >> 1;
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
    for (uint32_t len = 2; len <= NCPX; len <<= 1) {
        uint32_t half = len >> 1, step = NFFT / len;
        for (uint32_t j = 0; j < half; j++) {
            float wr = cos_k(j * step), wi = -sin_k(j * step);
            for (uint32_t i = j; i < NCPX; i += len) {
                float *a = &z[2 * i], *b = &z[2 * (i + half)];
                float tr = wr * b[0] - wi * b[1];
                float ti = wr * b[1] + wi * b[0];
                b[0] = a[0] - tr;
                b[1] = a[1] - ti;
                a[0] += tr;
                a[1] += ti;
            }
        }
    }
}

/* |X[k]|^2 of the real NFFT-point transform from the packed complex one (k in 1..NCPX-1). */
static float mag2_k(const float *z, uint32_t k)
{
    float ar = z[2 * k], ai = z[2 * k + 1];
    float br = z[2 * (NCPX - k)], bi = -z[2 * (NCPX - k) + 1];
    float er = 0.5f * (ar + br), ei = 0.5f * (ai + bi);
    float dr = 0.5f * (ar - br), di = 0.5f * (ai - bi);
    float or_ = di, oi = -dr;
    float c = cos_k(k), s = -sin_k(k);
    float xr = er + c * or_ - s * oi;
    float xi = ei + c * oi + s * or_;
    return xr * xr + xi * xi;
}

static void do_fft(void)
{
    /* Hann over the newest WIN samples, zero-padded to NFFT: the 2048 window spans two symbols and
     * smears adjacent tones; 1536 decodes better on the host bench, more so with the Si LO jitter. */
    const float g = 2.0f / (float)WIN / (float)NFFT;
    uint32_t z = NFFT - WIN;
    for (uint32_t i = 0; i < z; i++) {
        ws.buf[i] = 0.0f;
    }
    const float dc = cosf(2.0f * 3.14159265f / (float)WIN), ds = sinf(2.0f * 3.14159265f / (float)WIN);
    float c = 1.0f, sn = 0.0f;
    for (uint32_t j = 0; j < WIN; j++) {
        if ((j & 255u) == 0) { /* refresh from exact values: no drift in the rotation */
            c = cosf(2.0f * 3.14159265f * (float)j / (float)WIN);
            sn = sinf(2.0f * 3.14159265f * (float)j / (float)WIN);
        }
        ws.buf[z + j] = (float)ws.hist[j] * g * 0.5f * (1.0f - c);
        float t = c * dc - sn * ds;
        sn = sn * dc + c * ds;
        c = t;
    }
    fft_cpx(ws.buf);
}

static inline uint8_t to_u8(float p)
{
    int s = (int)(20.0f * log10f(1e-12f + p) + 240.0f);
    return (uint8_t)(s < 0 ? 0 : s > 255 ? 255 : s);
}

/* One waterfall row (time sub t), 0.5 dB units: both 3.125 Hz bins of each pair into ws2.row, the larger into ws.row
 * (its median is the 6.25 Hz view's floor). */
static void do_row(uint32_t t)
{
    uint8_t *r = ws.row + t * NUM_BINS;
    uint8_t *e = ws2.row + t * 2u * NUM_BINS, *o = e + NUM_BINS;
    for (uint32_t b = MIN_BIN; b < MAX_BIN; b++) {
        float p1 = mag2_k(ws.buf, 2 * b), p2 = mag2_k(ws.buf, 2 * b + 1);
        uint8_t v1 = to_u8(p1), v2 = to_u8(p2), v = v1 > v2 ? v1 : v2;
        *r++ = v;
        *e++ = v1;
        *o++ = v2;
        float db = 0.5f * (float)v - 120.0f;
        if (db > peak_db) {
            peak_db = db;
        }
    }
}

/* median - 8 (4 dB) of the n values counted in h */
static int floor_hist(const uint16_t *h, uint32_t n)
{
    uint32_t acc = 0, med = 0;
    while (med < 255u && (acc += h[med]) <= n / 2u) {
        med++;
    }
    return med < 8u ? 0 : (int)med - 8;
}

/* median - 8 (4 dB) of n 8-bit values */
static uint16_t hist[256]; /* floor_of, floor_view_of: the audio task only */

static int floor_of(const uint8_t *v, uint32_t n)
{
    uint16_t *h = hist;
    memset(hist, 0, sizeof hist);
    for (uint32_t i = 0; i < n; i++) {
        h[v[i]]++;
    }
    return floor_hist(h, n);
}

/* The GUI's colours start from the noise between these audio frequencies (rx_wf_floor_band; 0: the whole band). */
static volatile uint16_t view_lo_hz, view_hi_hz;

void rx_wf_floor_band(uint16_t lo_hz, uint16_t hi_hz)
{
    view_lo_hz = lo_hz;
    view_hi_hz = hi_hz;
}

/* the 6.25 Hz view's floor: the median - 4 dB of ws.row, over the band asked for */
static int floor_view_of(void)
{
    uint32_t lo = view_lo_hz, hi = view_hi_hz;
    uint32_t k0 = lo * 1000u / md->bin_mhz, k1 = hi * 1000u / md->bin_mhz;
    k0 = k0 > MIN_BIN ? k0 - MIN_BIN : 0u;
    k1 = k1 > MIN_BIN ? k1 - MIN_BIN : 0u;
    k1 = k1 > NUM_BINS ? NUM_BINS : k1;
    if (!hi || k1 < k0 + 8u) { /* the whole band, or too few bins for a median */
        return floor_of(ws.row, ROW);
    }
    uint16_t *h = hist;
    memset(hist, 0, sizeof hist);
    for (uint32_t t = 0; t < TSUB; t++) {
        for (uint32_t k = k0; k < k1; k++) {
            h[ws.row[t * NUM_BINS + k]]++;
        }
    }
    return floor_hist(h, TSUB * (k1 - k0));
}

static void store_block(uint32_t phys)
{
    floor_view[phys] = (uint8_t)floor_view_of();
    int lo = floor_of(ws2.row, ROW2);
    ws2.floor_[phys] = (uint8_t)lo;
    for (uint32_t i = 0; i < ROW2; i++) {
        ws2.row[i] = (uint8_t)quant6((int)ws2.row[i] - lo);
    }
    ftxdec_pack6(blk6(phys), 0, (int)ROW2, ws2.row);
}

/* ---- calibration tone measurement (in the audio task, from the rows' FFT) ---- */
static volatile uint32_t meas_rows; /* rows still to measure */
static uint32_t meas_lo, meas_hi;   /* 3.125 Hz bins */
static float meas_acc, meas_acc2;
static uint32_t meas_n;
float rx_meas_std; /* Hz: spread of the last measurement's rows */
float rx_meas_pk_db; /* (test) mean peak power over the mean power of the window, dB */
static float meas_pk, meas_avg;

#define MEAS_SUM_BINS 128u
static bool meas_sum; /* rx_measure_sum: power per bin over all rows, not a peak per row */
static float meas_bin[MEAS_SUM_BINS] __attribute__((section(".ram2")));

static void measure_row(void)
{
    if (meas_sum) {
        for (uint32_t k = meas_lo; k <= meas_hi; k++) {
            meas_bin[k - meas_lo] += mag2_k(ws.buf, k);
        }
        meas_rows--;
        return;
    }
    float best = 0, sum = 0;
    uint32_t bk = 0;
    for (uint32_t k = meas_lo; k <= meas_hi; k++) {
        float p = mag2_k(ws.buf, k);
        sum += p;
        if (p > best) {
            best = p;
            bk = k;
        }
    }
    meas_pk += best;
    meas_avg += sum / (float)(meas_hi - meas_lo + 1u);
    if (bk > meas_lo && bk < meas_hi && best > 0) {
        /* parabolic interpolation on log power (Hann: accurate to a few % of a bin) */
        float a = logf(mag2_k(ws.buf, bk - 1) + 1e-20f), b = logf(best), c = logf(mag2_k(ws.buf, bk + 1) + 1e-20f);
        float d = a - 2.0f * b + c;
        float off = d < 0 ? 0.5f * (a - c) / d : 0.0f;
        float fhz = ((float)bk + off) * ((float)RATE / (float)NFFT);
        meas_acc += fhz;
        meas_acc2 += fhz * fhz;
        meas_n++;
    }
    meas_rows--;
}

#define MEAS_MAX_ROWS 750u /* 60 s */

static int cmp_f(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

static uint32_t measure_sum(uint32_t lo_hz, uint32_t hi_hz, uint32_t rows)
{
    uint32_t lo = lo_hz * NFFT / RATE, hi = hi_hz * NFFT / RATE;
    if (lo < 1u || hi >= NCPX || lo + 4u > hi || hi - lo + 1u > MEAS_SUM_BINS || rows == 0 || rows > MEAS_MAX_ROWS) {
        return 0;
    }
    uint32_t n = hi - lo + 1u;
    memset(meas_bin, 0, sizeof meas_bin);
    meas_lo = lo;
    meas_hi = hi;
    meas_sum = true;
    __asm volatile("" ::: "memory");
    meas_rows = rows;
    TickType_t t0 = xTaskGetTickCount();
    while (meas_rows && (xTaskGetTickCount() - t0) < pdMS_TO_TICKS(rows * CHUNK_MS * CPR + 1000u)) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    bool done = meas_rows == 0;
    meas_rows = 0;
    __asm volatile("" ::: "memory");
    meas_sum = false;
    rx_meas_pk_db = 0;
    rx_meas_std = 0;
    if (!done) {
        return 0;
    }
    uint32_t bk = 0;
    for (uint32_t i = 1; i < n; i++) {
        if (meas_bin[i] > meas_bin[bk]) {
            bk = i;
        }
    }
    float best = meas_bin[bk];
    float a = bk > 0 ? meas_bin[bk - 1] : 0, c = bk + 1 < n ? meas_bin[bk + 1] : 0;
    float off = 0;
    if (bk > 0 && bk + 1 < n && best > 0) {
        float la = logf(a + 1e-20f), lb = logf(best), lc = logf(c + 1e-20f), d = la - 2.0f * lb + lc;
        off = d < 0 ? 0.5f * (la - lc) / d : 0.0f;
    }
    qsort(meas_bin, n, sizeof meas_bin[0], cmp_f); /* the median: the noise */
    float med = meas_bin[n / 2];
    rx_meas_pk_db = med > 0 ? 10.0f * log10f(best / med) : 0.0f;
    float fhz = ((float)(lo + bk) + off) * ((float)RATE / (float)NFFT);
    return (uint32_t)(fhz * 1000.0f + 0.5f);
}

static uint32_t measure_tone(uint32_t lo_hz, uint32_t hi_hz, uint32_t rows)
{
    /* mag2_k is valid for bins 1..NCPX-1, and measure_row reads one bin either side of the peak */
    uint32_t lo = lo_hz < RATE / 2u ? lo_hz * NFFT / RATE : NCPX;
    uint32_t hi = hi_hz < RATE / 2u ? hi_hz * NFFT / RATE : NCPX - 1u;
    if (lo < 1u) {
        lo = 1u;
    }
    if (rows == 0 || rows > MEAS_MAX_ROWS || lo + 2u > hi) {
        return 0;
    }
    meas_lo = lo;
    meas_hi = hi;
    meas_acc = 0;
    meas_acc2 = 0;
    meas_n = 0;
    meas_pk = 0;
    meas_avg = 0;
    __asm volatile("" ::: "memory"); /* the settings above are in place before the audio task sees meas_rows */
    meas_rows = rows;
    /* polled: the caller's task notifications belong to others (console RX, radio_call) */
    TickType_t t0 = xTaskGetTickCount();
    while (meas_rows && (xTaskGetTickCount() - t0) < pdMS_TO_TICKS(rows * CHUNK_MS * CPR + 1000u)) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (meas_rows) {
        meas_rows = 0;
        return 0;
    }
    rx_meas_pk_db = meas_avg > 0 ? 10.0f * log10f(meas_pk / meas_avg + 1e-12f) : 0.0f;
    if (meas_n == 0 || meas_n < rows / 2u) {
        return 0;
    }
    float mean = meas_acc / (float)meas_n;
    float var = meas_acc2 / (float)meas_n - mean * mean;
    rx_meas_std = var > 0 ? sqrtf(var) : 0.0f;
    return (uint32_t)(mean * 1000.0f + 0.5f);
}

/* One measurement at a time: the calibration and the console's `tone` share the meas_* state (a second caller is
 * refused: 0, as a failed measurement). */
static bool meas_busy;
static bool meas_take(void)
{
    taskENTER_CRITICAL();
    bool ok = !meas_busy;
    meas_busy = true;
    taskEXIT_CRITICAL();
    return ok;
}

uint32_t rx_measure_sum(uint32_t lo_hz, uint32_t hi_hz, uint32_t rows)
{
    if (!meas_take()) {
        return 0;
    }
    uint32_t r = measure_sum(lo_hz, hi_hz, rows);
    meas_busy = false;
    return r;
}

uint32_t rx_measure_tone(uint32_t lo_hz, uint32_t hi_hz, uint32_t rows)
{
    if (!meas_take()) {
        return 0;
    }
    uint32_t r = measure_tone(lo_hz, hi_hz, rows);
    meas_busy = false;
    return r;
}

/* ---- audio task ---- */
/* ticks from the stream's start to the end of chunk n: exact in timer periods (FT4's chunk is 24.0 ms, FT8's 40) */
static uint32_t chunk_tick(uint32_t n) { return (uint32_t)((uint64_t)n * CHUNK * md->div / 240000u); }

/* The block pointers of the current mode over the byte pool: RAM2's region first, then RAM1's. */
static void ring_layout(void)
{
    uint32_t hi = POOL_HI / BLK6;
    for (uint32_t i = 0; i < RING; i++) {
        ftxdec_ring[i] = i < hi ? ws2.mag + i * BLK6 : mag_lo + (i - hi) * BLK6;
    }
    ftxdec_nring = (int)RING;
}

/* Switches the mode, with the stream stopped and no decode running: the ring starts empty (the noise level). */
static void set_mode(uint8_t m)
{
    while (dec_busy) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    cur_mode = m;
    if (m == 2) {
        ext_mode = modes[0];
        md = &ext_mode;
        ext_mode.div = sink_div;
    } else {
        md = &modes[m];
    }
    ring_layout();
    memset(ws2.row, ftxdec_fill, ROW2);
    for (uint32_t i = 0; i < RING; i++) {
        ftxdec_pack6(blk6(i), 0, (int)ROW2, ws2.row);
        floor_view[i] = 0;
        ws2.floor_[i] = 0;
    }
    memset(ws.hist, 0, sizeof ws.hist);
    memset(busy_cnt, 0, sizeof busy_cnt);
    memset(busy_lvl, 0, sizeof busy_lvl);
    wf_n = (wf_n / 3u + 1u) * 3u; /* the GUI's lines go on from a whole line of either mode */
    last_dec_slot = INT32_MIN;
}

void rx_set_ft4(bool on) { want_mode = on ? 1u : 0u; }

void rx_set_sink(rx_sink_t f, uint32_t divider)
{
    if (f) {
        sink_div = divider;
        sink_fn = f;
        want_mode = 2;
    } else {
        want_mode = 0;
        while (cur_mode == 2) { /* the audio task has left the sink before it goes */
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        sink_fn = NULL;
    }
}

bool rx_sink_active(void) { return cur_mode == 2 || want_mode == 2; }

void rx_set_tap(rx_tap_t f) { tap_fn = f; }

_Static_assert(RX_SCRATCH <= FTXDEC_SCRATCH, "rx_scratch");
void *rx_scratch(void) { return ftxdec_scratch; }

void rx_pool(uint8_t **hi, uint32_t *hi_n, uint8_t **lo, uint32_t *lo_n)
{
    *hi = ws2.mag;
    *hi_n = POOL_HI;
    *lo = mag_lo;
    *lo_n = POOL_LO;
}

bool rx_run_job(void (*job)(void))
{
    if (dec_busy || cur_mode != 2) {
        return false;
    }
    job_fn = job;
    dec_busy = true;
    xTaskNotifyGive(dec_task);
    return true;
}

static void audio_task(void *arg)
{
    (void)arg;
    static int16_t x[CHUNK];
    for (;;) {
        if (want_mode != cur_mode) {
            set_mode(want_mode);
        }
        if (capture_stream_start_div(md->div, (uint32_t)RATE, 2, CHUNK) != 0) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        uint32_t lost = 0, last_idx = 0;
        int32_t dc = -1;
        int32_t slot = INT32_MIN;  /* slot being built */
        uint32_t first = 0;        /* chunk index of that slot's first chunk */
        uint32_t pre = 0;          /* chunks before it (display only) */
        int32_t resid = 0;
        uint32_t base = 0;         /* ring block of the slot's block 0 */
        uint64_t sq = 0;
        uint32_t nsq = 0, clip = 0, blanked = 0;
        bool blk_blank = false; /* the block being built had a blanked chunk */
        for (;;) {
            if (want_mode != cur_mode) {
                break; /* the other mode: restart the stream at its rate */
            }
            const uint16_t *b = capture_stream_next(500, &lost);
            if (!b) {
                st.stream_err++;
                break; /* restart the stream */
            }
            uint32_t idx = capture_stream_index();
            uint32_t t0 = capture_stream_t0();
            st.lost = lost;
            uint32_t todo = last_idx ? idx - last_idx : 1u;
            last_idx = idx;
            bool blank = tx_hold || (int32_t)(xTaskGetTickCount() - hold_end) < 0;
            if (dsp_reset && !tx_hold) {
                /* the receiver is back: the DC filter and the blanker start from its audio, not the key's */
                dsp_reset = false;
                dc = -1;
                nb_acc = 0;
                nb_run = 0;
                nb_sum = 0;
                nb_hold = 0;
                memset(ws.hist, 0, sizeof ws.hist);
            }
            if (blank) {
                blk_blank = true;
                blanked++;
            }
            if (dc < 0) {
                uint32_t sum = 0;
                for (uint32_t i = 0; i < CHUNK; i++) {
                    sum += b[i];
                }
                dc = (int32_t)(sum / CHUNK) << 8;
            }
            uint64_t csq = 0;
            uint32_t cclip = 0;
            for (uint32_t i = 0; i < CHUNK; i++) {
                int32_t v = (int32_t)b[i];
                if (v < 8 || v > 4087) {
                    cclip++;
                }
                dc += v - (dc >> 8);
                int32_t y = ((v << 8) - dc) >> 8;
                csq += (uint64_t)((int64_t)y * y);
                /* impulse blanker (clicks from power lines, ignition, switching): a sample above 4x the running
                 * rms is zeroed with the 2 after it. Host bench: clicks at -12 dB 56 -> 94 % decoded, no loss on
                 * clean or crowded slots (3x costs a little on crowded ones). */
                uint32_t y2 = (uint32_t)(y * y);
                /* y2 > 16 x mean square; at least 16 (|y| > 4) so a silent input never blanks */
                uint64_t thr = nb_acc >> 7;
                if (y2 > (thr > 16u ? thr : 16u) && nb_run < 32u) {
                    nb_hold = 3u;
                    nb_run++; /* longer than 5 ms is no click: a new level (signal back after TX, a strong station) */
                    nb_sum += y2;
                } else {
                    if (nb_run >= 32u) {
                        nb_acc = (uint64_t)(nb_sum / nb_run) << 11; /* the new level: the run's mean */
                    }
                    nb_run = 0;
                    nb_sum = 0;
                    nb_acc += y2 - (nb_acc >> 11);
                }
                if (nb_hold) {
                    nb_hold--;
                    y = 0;
                }
                x[i] = (int16_t)y;
            }
            if (!blank) {
                /* the slot's figures from receiver audio only */
                sq += csq;
                clip += cclip;
                nsq += CHUNK;
                noise_h.n[db_of(csq / CHUNK)]++;
            }
            rx_tap_t tf = tap_fn;
            for (uint32_t c = 0; tf && c < todo; c++) {
                tf(c + 1u == todo && !blank ? x : NULL, CHUNK, (float)TMR_HZ / (float)md->div);
            }
            if (cur_mode == 2) {
                /* another app's audio: each chunk with the UTC of its first sample (lost ones as NULL) */
                rx_sink_t f = sink_fn;
                for (uint32_t c = 0; f && c < todo; c++) {
                    uint32_t n = idx - todo + 1u + c;
                    f(c + 1u == todo && !blank ? x : NULL, CHUNK, utc_at_tick(t0 + chunk_tick(n - 1u)));
                }
                continue;
            }
            /* chunks lost: zeros keep the timing */
            for (uint32_t c = 0; c < todo; c++) {
                uint32_t n = idx - todo + 1u + c; /* this chunk's index; it covers ticks [t0+T(n-1), t0+Tn) */
                memmove(ws.hist, ws.hist + CHUNK, (WIN - CHUNK) * sizeof ws.hist[0]);
                if (c + 1u == todo) {
                    memcpy(ws.hist + WIN - CHUNK, x, sizeof x);
                } else {
                    memset(ws.hist + WIN - CHUNK, 0, sizeof x);
                }
                if (first == 0) {
                    /* the next slot starting from this chunk on (from UTC now: follows any time change) */
                    uint32_t tc = t0 + chunk_tick(n - 1u); /* this chunk's start tick */
                    uint64_t uc = utc_at_tick(tc);
                    /* a slot that started up to 1 s ago is still taken (late; DT corrected by resid) */
                    slot = (int32_t)((uc + RX_SLOT_MS - 1000u) / RX_SLOT_MS);
                    uint32_t ts = utc_tick_of((uint64_t)slot * RX_SLOT_MS);
                    int32_t d = (int32_t)(ts - tc);
                    uint32_t q = d > -(int32_t)CHUNK_MS / 2 ? (uint32_t)(d + (int32_t)CHUNK_MS / 2) / CHUNK_MS : 0u;
                    first = n + q;
                    resid = (int32_t)(t0 + chunk_tick(n - 1u + q) - ts);
                    pre = 0;
                }
                if (n < first) {
                    /* before the slot (start-up, clock change): rows for the waterfall only, not decoded */
                    pre++;
                    if (pre % CPR == 0 && meas_rows) {
                        do_fft();
                        measure_row(); /* a calibration right after start-up, before the first slot */
                    } else if (pre % CPR == 0) {
                        uint32_t r = pre / CPR - 1u;
                        do_fft();
                        do_row(r & 1u);
                        if ((r & 1u) && !frozen) {
                            if (blk_blank) {
                                store_blank(wf_n % RING);
                            } else {
                                store_block(wf_n % RING);
                            }
                            blk_blank = false;
                            wf_n++;
                        }
                    }
                    continue;
                }
                uint32_t p = n - first + 1u; /* chunks of the slot done */
                if (meas_rows && p % CPR == 0) {
                    do_fft();
                    measure_row();
                } else if (p % CPR == 0 && p / CPR <= ROWS) {
                    uint32_t r = p / CPR - 1u;
                    do_fft();
                    do_row(r & 1u);
                    if (r & 1u) {
                        uint32_t blk = r / 2u, phys = wf_n % RING;
                        if (blk == 0) {
                            base = phys;
                        }
                        if (!frozen) {
                            if (blk_blank) {
                                store_blank(phys);
                                wf_n++; /* not in the busy map: our own line is no other station */
                            } else {
                                store_block(phys);
                                gui_block(phys);
                            }
                            blk_blank = false;
                        }
                        if (blk == DEC_BLOCKS - 1u) {
                            if (dec_busy) {
                                st.late++;
                            } else if (!rx_slot_skipped(slot)) {
                                dec_req_base = base;
                                dec_req_g0 = wf_n - blk;
                                dec_req_slot = slot;
                                dec_req_resid = resid;
                                dec_busy = true;
                                xTaskNotifyGive(dec_task);
                            }
                        }
                    }
                }
                bool end = p >= SLOT_CHUNKS;
                if (!end && p >= DEC_BLOCKS * CPR * TSUB) {
                    /* a late slot ends early: at the next slot's start */
                    uint32_t ts_next = utc_tick_of((uint64_t)(slot + 1) * RX_SLOT_MS);
                    end = (int32_t)(t0 + chunk_tick(n) - ts_next) >= -(int32_t)CHUNK_MS / 2;
                }
                if (end) {
                    busy_slot_end(slot);
                    xSemaphoreTake(lock, portMAX_DELAY);
                    st.adc_rms = (uint16_t)sqrtf((float)sq / (float)(nsq ? nsq : 1u));
                    st.adc_clip = (uint16_t)(clip > 65535u ? 65535u : clip);
                    st.peak_db = (int16_t)peak_db;
                    st.adc_slot = slot;
                    st.noise_db = noise_pct20();
                    st.adc_blank = (uint8_t)(blanked > 255u ? 255u : blanked);
                    xSemaphoreGive(lock);
                    memset(&noise_h, 0, sizeof noise_h);
                    blanked = 0;
                    sq = 0;
                    nsq = 0;
                    clip = 0;
                    peak_db = -120.0f;
                    first = 0;
                }
            }
        }
        capture_stream_stop();
    }
}

/* ---- decode task ---- */
/* Calls by 22-bit hash, for messages that carry a call as a hash ("<PJ4/K1ABC>"). ft8_lib saves every call it
 * decodes, so on a busy band the table turns over in a few slots: entries are replaced least recently used, and a
 * call seen or looked up again is refreshed, so the station being worked stays. Used by the decode task and the
 * radio task (encoding), under lock. */
#define HASH_N 64u
static uint32_t hash_clock;
static struct {
    char call[12];
    uint32_t hash;
    uint32_t used; /* hash_clock when last saved or found; 0: empty */
} htab[HASH_N];

static void hash_save(const char *call, uint32_t hash)
{
    xSemaphoreTake(lock, portMAX_DELAY);
    unsigned old = 0;
    for (unsigned i = 0; i < HASH_N; i++) {
        if (htab[i].used && htab[i].hash == hash && strcmp(htab[i].call, call) == 0) {
            htab[i].used = ++hash_clock;
            xSemaphoreGive(lock);
            return;
        }
        if (htab[i].used < htab[old].used) {
            old = i;
        }
    }
    strncpy(htab[old].call, call, sizeof htab[0].call - 1u);
    htab[old].call[sizeof htab[0].call - 1u] = '\0';
    htab[old].hash = hash;
    htab[old].used = ++hash_clock;
    xSemaphoreGive(lock);
}

static bool hash_lookup(ftx_callsign_hash_type_t type, uint32_t hash, char *call)
{
    unsigned shift = type == FTX_CALLSIGN_HASH_10_BITS ? 12u : type == FTX_CALLSIGN_HASH_12_BITS ? 10u : 0u;
    bool found = false;
    xSemaphoreTake(lock, portMAX_DELAY);
    /* the most recently used match: the shorter hashes can match more than one call */
    unsigned best = 0;
    for (unsigned i = 0; i < HASH_N; i++) {
        if (htab[i].used && (htab[i].hash >> shift) == hash && (!found || htab[i].used > htab[best].used)) {
            best = i;
            found = true;
        }
    }
    if (found) {
        strcpy(call, htab[best].call);
        htab[best].used = ++hash_clock;
    }
    xSemaphoreGive(lock);
    return found;
}

ftx_callsign_hash_interface_t rx_hash_if = {.lookup_hash = hash_lookup, .save_hash = hash_save};

/* Value of logical block b, row t, 6.25 Hz bin k of the slot being decoded (0.5 dB units from -120 dB): the larger
 * of the pair. */
static int wf_val(uint32_t base, int b, int t, int k)
{
    uint32_t phys = (base + (uint32_t)b) % RING;
    int i = (int)((uint32_t)t * 2u * NUM_BINS + (uint32_t)k);
    unsigned q0 = ftxdec_get6(blk6(phys), i), q1 = ftxdec_get6(blk6(phys), i + (int)NUM_BINS);
    return ws2.floor_[phys] + ftxdec_level[q0 > q1 ? q0 : q1];
}

static int snr_of(uint32_t base, const ftx_candidate_t *c, const ftx_message_t *msg)
{
    uint8_t tones[FT4_NN];
    int nn = FT8_NN;
    if (md->proto == FTX_PROTOCOL_FT4) {
        ft4_encode(msg->payload, tones);
        nn = FT4_NN;
    } else {
        ft8_encode(msg->payload, tones);
    }
    float s = 0;
    int n = 0;
    for (int k = 0; k < nn; k++) {
        int b = c->time_offset + k;
        int bin = c->freq_offset + tones[k];
        if (b < 0 || b >= (int)DEC_BLOCKS || bin >= (int)NUM_BINS) {
            continue;
        }
        uint32_t phys = (base + (uint32_t)b) % RING;
        int med = floor_view[phys] + 8;
        s += powf(10.0f, (float)(wf_val(base, b, c->time_sub, bin) - med) / 20.0f);
        n++;
    }
    if (n == 0) {
        return -30;
    }
    s /= (float)n;
    float snr = (s > 1.05f ? 10.0f * log10f(s - 1.0f) : -13.0f) - SNR_BW_DB;
    int r = (int)lrintf(snr);
    return r < -30 ? -30 : r > 49 ? 49 : r;
}

static bool is_end(const char *t)
{
    const char *sp = strrchr(t, ' ');
    sp = sp ? sp + 1 : t;
    return !strcmp(sp, "RR73") || !strcmp(sp, "RRR") || !strcmp(sp, "73");
}

static uint8_t flags_of(const char *t)
{
    uint8_t f = 0;
    if (!strncmp(t, "CQ ", 3)) {
        f |= MSG_CQ;
    }
    size_t cl = strlen(cfg.call);
    if (cl && ((!strncmp(t, cfg.call, cl) && t[cl] == ' ') ||
               (t[0] == '<' && !strncmp(t + 1, cfg.call, cl) && t[cl + 1] == '>' && t[cl + 2] == ' '))) {
        f |= MSG_TOME; /* also "<CALL> ...": our non-standard call as a hash */
    }
    if (is_end(t)) {
        f |= MSG_RR73;
    }
    return f;
}

static ftx_candidate_t cands[MAX_CANDS];

/* decoder knobs (console `dectune`, for tests): minimum sync score, OSD on, subtraction pass on, a-priori on */
int rx_dec_min = MIN_SCORE, rx_dec_osd = 1, rx_dec_sub = 1, rx_dec_ap = 1, rx_dec_skip = 1;

/* A-priori patterns for this slot: [our call] ... and, in a QSO, [our call] [partner] .... Only for standard calls
 * (message type 1/2). Returns how many. */
static int make_ap(ftxdec_ap_t ap[2])
{
    int n = 0;
    if (!cfg.call[0]) {
        return 0;
    }
    qso_t q = qso_get();
    for (int k = 0; k < 2; k++) {
        bool both = k == 0;
        if (both && !(q.active && q.dx[0])) {
            continue;
        }
        char t[40];
        snprintf(t, sizeof t, "%s %s RR73", cfg.call, both ? q.dx : "AA1AA");
        ftx_message_t m;
        if (ftx_message_encode(&m, NULL, t) != FTX_MESSAGE_RC_OK) {
            continue;
        }
        unsigned i3 = (m.payload[9] >> 3) & 7u;
        if (i3 != 1u && i3 != 2u) {
            continue;
        }
        memset(&ap[n], 0, sizeof ap[n]);
        memcpy(ap[n].bits, m.payload, sizeof ap[n].bits);
        int last = both ? 57 : 28; /* call 1 + its suffix bit, and call 2 + its suffix bit */
        for (int i = 0; i < 77; i++) {
            if (i <= last || i >= 74) {
                ap[n].mask[i >> 3] |= (uint8_t)(0x80u >> (i & 7));
            }
        }
        n++;
    }
    return n;
}

/* A candidate on a decoded signal (within 6.25 Hz and a symbol: the same signal found again) is not decoded: it
 * gives the same message again or, more often, a full LDPC run that fails. Host bench: half the LDPC runs, no decode
 * lost. Bins of 3.125 Hz, times in half symbols. */
static bool near_decoded(int f, int t, const ftx_candidate_t *dc, int nd)
{
    for (int j = 0; j < nd; j++) {
        int df = f - (dc[j].freq_offset * 2 + dc[j].freq_sub), dt = t - (dc[j].time_offset * 2 + dc[j].time_sub);
        if (df >= -2 && df <= 2 && dt >= -2 && dt <= 2) {
            return true;
        }
    }
    return false;
}

/* Pass 2: the candidate was tried in pass 0 (with OSD then, or without it now: OSD goes by place in the list) and no
 * subtracted signal (8 tones, 16 bins, +-2 filled) reaches it */
static bool tried_before(int f, int t, bool osd, const int16_t *tf, const int16_t *tt, const uint8_t *tosd, int ntried,
                         const ftx_candidate_t *dc, int nsub)
{
    bool same = false;
    for (int j = 0; j < ntried && !same; j++) {
        same = tf[j] == f && tt[j] == t && (tosd[j] || !osd);
    }
    for (int j = 0; j < nsub && same; j++) {
        int fj = dc[j].freq_offset * 2 + dc[j].freq_sub;
        if (f + 18 >= fj && f <= fj + 18) {
            return false;
        }
    }
    return same;
}

static void decode_task(void *arg)
{
    (void)arg;
    static ftx_waterfall_t wf;
    static uint8_t seen[MAXDEC][FTX_PAYLOAD_LENGTH_BYTES];
    static rx_msg_t out[MAXDEC];
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (job_fn) {
            /* another app's work (rx_run_job), in this task's stack and time */
            job_fn();
            job_fn = NULL;
            dec_busy = false;
            continue;
        }
        uint32_t base = dec_req_base;
        int32_t slot = dec_req_slot, resid = dec_req_resid;
        TickType_t t0 = xTaskGetTickCount();
        ftxdec_base = (int)base;
        wf.max_blocks = DEC_BLOCKS;
        wf.num_blocks = DEC_BLOCKS;
        wf.num_bins = NUM_BINS;
        wf.time_osr = TSUB;
        wf.freq_osr = 1;
        wf.mag = ws2.mag; /* not read: the decoder reads ftxdec_ring */
        wf.block_stride = (int)ROW;
        wf.protocol = (ftx_protocol_t)md->proto;
        /* freq_osr 2: search at 6.25 Hz (wf, the view of the larger of each pair), then each candidate to the best
         * 3.125 Hz position and the decode in wf2 (the same ring). Host bench: as sensitive as a full 3.125 Hz
         * search (50 % at -18.6 dB against -18.0 at 6.25 Hz), no slower than 6.25 Hz alone (the full search took
         * 2.3x) */
        bool two = fosr == 2;
        static ftx_waterfall_t wf2;
        wf2 = wf;
        wf2.freq_osr = 2;
        wf2.block_stride = (int)ROW2;
        ftx_waterfall_t *wd = two ? &wf2 : &wf; /* the one decoded */
        ftxdec_floor = ws2.floor_;
        /* a-priori: messages to us (our call known), and in a QSO from our partner (both calls known) */
        static ftxdec_ap_t ap[2];
        int nap = rx_dec_ap ? make_ap(ap) : 0;
        static ftx_candidate_t dc[MAXDEC]; /* the decoded ones, for the subtraction */
        static uint8_t ok_bits[(MAX_CANDS + 7) / 8];
        /* pass 0's candidates (3.125 Hz bin, half symbol), for pass 2: one at the same place, away from every
         * subtracted signal, sees the same waterfall and fails again (host bench: no decode lost) */
        static int16_t tried_f[MAX_CANDS], tried_t[MAX_CANDS];
        static uint8_t tried_osd[MAX_CANDS];
        int n = 0, nd = 0, ntried = 0, nd_sub = 0, nskip = 0;
        uint32_t ms_cand = 0;
        /* (test) cycles per stage: candidate search, the move to 3.125 Hz, the residual drift, subtraction, each
         * pass's decodes */
        uint32_t cy_find = 0, cy_refine = 0, cy_resid = 0, cy_sub = 0, cy_pass[3] = {0, 0, 0}, cy_t;
        memset(&ftxdec_prof, 0, sizeof ftxdec_prof);
        ftxdec_clk = clock_cycles;
        /* a drift common to the whole slot (the Si4732 after our own TX: agent-docs/si4732-drift-after-tx.md) out of
         * both planes first. Blocks -4..88: the previous slot's decode moved its own up to -5. */
        float drift[2] = {0, 0};
        int drift_moved = 0;
        uint32_t ms_drift = 0;
        dedrift_mode = cfg.drift == DRIFT_LINE ? 0 : cfg.drift == DRIFT_PIECE ? 1 : 2;
        static uint8_t *p2[DEC_MAX + DRIFT_PRE];
        for (uint32_t b = 0; b < DEC_BLOCKS + DRIFT_PRE; b++) {
            p2[b] = blk6((base + RING - DRIFT_PRE + b) % RING);
        }
        const dedrift_wf_t dw = {p2, (int)(DEC_BLOCKS + DRIFT_PRE), (int)NUM_BINS, (int)TSUB, (int)DRIFT_PRE,
                                 md->proto == FTX_PROTOCOL_FT4};
        int refined = 0; /* blocks moved by the residual from the decodes, before pass 2 */
        if (two && cfg.drift != DRIFT_OFF) {
            TickType_t td = xTaskGetTickCount();
            drift_moved = dedrift(&dw, drift);
            ms_drift = (uint32_t)((xTaskGetTickCount() - td) * portTICK_PERIOD_MS);
        }
        /* pass 0: every candidate; pass 1: the a-priori patterns on those that failed; pass 2 (time left): a new
         * search after removing the decoded signals from the waterfall */
        for (int pass = 0; pass < 3 && nd < MAXDEC; pass++) {
            uint32_t used = (uint32_t)(xTaskGetTickCount() - t0);
            if (used > pdMS_TO_TICKS(DEC_BUDGET_MS) || (pass == 1 && nap == 0) ||
                (pass == 2 && (!rx_dec_sub || used + pdMS_TO_TICKS(250u) > pdMS_TO_TICKS(DEC_BUDGET_MS)))) {
                continue;
            }
            if (pass != 1) {
                nd_sub = nd;
                if (pass == 2 && two && cfg.drift != DRIFT_OFF) {
                    /* what the Costas estimate left, from the decoded signals' own tones (they are still in) */
                    cy_t = clock_cycles();
                    refined = dedrift_refine(&dw, dc, (const uint8_t(*)[FTX_PAYLOAD_LENGTH_BYTES])seen, nd, NULL);
                    cy_resid = clock_cycles() - cy_t;
                }
                cy_t = clock_cycles();
                for (int j = 0; pass == 2 && j < nd; j++) {
                    /* +-1 6.25 Hz bin around each tone, both planes: the search's view sees it too */
                    ftxdec_map(wd);
                    ftxdec_subtract(wd, &dc[j], seen[j], 0, 2, 1);
                }
                cy_sub += clock_cycles() - cy_t;
                TickType_t ts = xTaskGetTickCount();
                cy_t = clock_cycles();
                n = ftx_find_candidates(&wf, MAX_CANDS, cands, rx_dec_min);
                cy_find += clock_cycles() - cy_t;
                cy_t = clock_cycles();
                if (two) {
                    ftxdec_map(&wf2);
                    for (int i = 0; i < n; i++) {
                        ftxdec_refine(&wf2, &cands[i]);
                    }
                }
                cy_refine += clock_cycles() - cy_t;
                ms_cand += (uint32_t)(xTaskGetTickCount() - ts);
                memset(ok_bits, 0, sizeof ok_bits);
            }
            ftxdec_map(wd);
            cy_t = clock_cycles();
            for (int i = 0; i < n && nd < MAXDEC; i++) {
                if ((uint32_t)(xTaskGetTickCount() - t0) > pdMS_TO_TICKS(DEC_BUDGET_MS)) {
                    break;
                }
                if (ok_bits[i >> 3] & (1u << (i & 7))) {
                    continue;
                }
                int fi = cands[i].freq_offset * 2 + cands[i].freq_sub, ti = cands[i].time_offset * 2 + cands[i].time_sub;
                /* moved blocks: pass 0's failures see a new waterfall */
                if (rx_dec_skip && (near_decoded(fi, ti, dc, nd) ||
                                    (pass == 2 && !refined &&
                                     tried_before(fi, ti, i < OSD_CANDS, tried_f, tried_t, tried_osd, ntried, dc,
                                                  nd_sub)))) {
                    nskip++;
                    continue;
                }
                if (pass == 0 && ntried < MAX_CANDS) {
                    tried_f[ntried] = (int16_t)fi;
                    tried_osd[ntried] = i < OSD_CANDS;
                    tried_t[ntried++] = (int16_t)ti;
                }
                ftx_message_t msg;
                ftx_decode_status_t ds;
                bool okd = false;
                ftxdec_osd_max = rx_dec_osd && i < OSD_CANDS ? OSD_MAX_D : 0;
                ftxdec_last_osd = -1;
                if (pass != 1) {
                    okd = ftx_decode_candidate(wd, &cands[i], LDPC_ITERS, &msg, &ds);
                } else {
                    for (int k = 0; k < nap && !okd; k++) {
                        okd = ftxdec_decode_ap(wd, &cands[i], LDPC_ITERS, &ap[k], AP_MAX_HARD, &msg, &ds);
                    }
                }
                if (!okd) {
                    continue;
                }
                ok_bits[i >> 3] |= (uint8_t)(1u << (i & 7));
                bool dup = false;
                for (int j = 0; j < nd && !dup; j++) {
                    dup = memcmp(seen[j], msg.payload, sizeof msg.payload) == 0;
                }
                if (dup) {
                    continue;
                }
                rx_msg_t *m = &out[nd];
                ftx_message_offsets_t offs;
                if (ftx_message_decode(&msg, &rx_hash_if, m->text, &offs) != FTX_MESSAGE_RC_OK) {
                    continue;
                }
                if (ftxdec_last_osd >= 0) {
                    /* OSD finds a codeword in noise now and then: keep only standard messages with known calls */
                    unsigned i3 = (msg.payload[9] >> 3) & 7u;
                    if ((i3 != 1u && i3 != 2u) || strstr(m->text, "<...>")) {
                        continue;
                    }
                }
                memcpy(seen[nd], msg.payload, sizeof msg.payload);
                dc[nd] = cands[i];
                int t_ms = (cands[i].time_offset * (int)TSUB + cands[i].time_sub) * (int)md->sym_ms / (int)TSUB;
                int dt = t_ms - DT0_MS + resid;
                m->slot = slot;
                m->dt10 = (int8_t)(dt >= 0 ? (dt + 50) / 100 : (dt - 50) / 100);
                m->hz = (uint16_t)(((MIN_BIN + (uint32_t)cands[i].freq_offset) * 2u + cands[i].freq_sub) * md->bin_mhz /
                                   2000u);
                m->snr = (int8_t)snr_of(base, &cands[i], &msg);
                m->score = (uint8_t)(cands[i].score > 255 ? 255 : cands[i].score);
                m->flags = flags_of(m->text);
                nd++;
            }
            cy_pass[pass] += clock_cycles() - cy_t;
        }
        uint32_t ms = (uint32_t)(xTaskGetTickCount() - t0);
        last_base = base;
        last_g0 = dec_req_g0;
        last_dec_slot = slot;
        /* time from the decodes: median DT */
        int16_t med = 0;
        if (nd > 0) {
            int8_t d[MAXDEC];
            for (int i = 0; i < nd; i++) {
                d[i] = out[i].dt10;
            }
            for (int i = 1; i < nd; i++) {
                for (int j = i; j > 0 && d[j] < d[j - 1]; j--) {
                    int8_t t = d[j];
                    d[j] = d[j - 1];
                    d[j - 1] = t;
                }
            }
            med = (int16_t)(d[nd / 2] * 100);
        }
        xSemaphoreTake(lock, portMAX_DELAY);
        for (int i = 0; i < nd; i++) {
            msgs[msg_n % RX_MSGS] = out[i];
            msg_n++;
        }
        st.slots++;
        st.last_slot = slot;
        st.last_dec = (uint16_t)nd;
        st.last_cands = (uint16_t)n;
        st.last_ms = (uint16_t)ms;
        if (nd) {
            st.dt_med_ms = med;
        }
        xSemaphoreGive(lock);
        /* a decode that ran into the next slot's writes may have read overwritten blocks */
        dec_busy = false;
        if (cfg.time_auto && nd >= 2 && med != 0) {
            utc_adjust_auto(-med / 2); /* half a step a slot: robust against one odd slot; limited (app.h) */
        }
        qso_on_slot(slot, out, nd);
        xSemaphoreTake(lock, portMAX_DELAY);
        st.seq_slot = slot; /* the radio decides its next message only after this */
        xSemaphoreGive(lock);
        ftxradio_recheck(slot);
        /* the console log last: a slow cable must not delay the sequencer (late replies, wrong swaps) */
        if (cfg.uart_log) {
            char hms[9];
            utc_hms((uint64_t)slot * RX_SLOT_MS, hms);
            for (int i = 0; i < nd; i++) {
                console_printf("D %s %3d %+4.1f %4u %s\r\n", hms, out[i].snr, (double)out[i].dt10 / 10.0, out[i].hz,
                               out[i].text);
            }
            console_printf("S %s dec %d cand %d ms %lu search %lu drift %d/%d/%lums dt %d\r\n", hms, nd, n,
                           (unsigned long)ms, (unsigned long)ms_cand, (int)(drift[0] * 10.0f), drift_moved,
                           (unsigned long)ms_drift, med);
#define CMS(c) ((unsigned long)((c) / (SYSCLK_HZ / 1000u)))
            const ftxdec_prof_t *pf = &ftxdec_prof;
            console_printf("P find %lu refine %lu resid %lu/%d sub %lu pass %lu/%lu/%lu | sync %lu extract %lu "
                           "ldpc %lu/%u ok %u osd %lu/%u gated %u skip %d\r\n",
                           CMS(cy_find), CMS(cy_refine), CMS(cy_resid), refined, CMS(cy_sub), CMS(cy_pass[0]),
                           CMS(cy_pass[1]), CMS(cy_pass[2]), CMS(pf->sync), CMS(pf->extract), CMS(pf->ldpc),
                           pf->n_ldpc, pf->n_ok, CMS(pf->osd), pf->n_osd, pf->n_gate, nskip);
#undef CMS
        }
    }
}

/* Debug: the last decoded slot's waterfall, DEC_BLOCKS x ROW bytes (0.5 dB units), written by `put`. */
void rx_dump_dims(uint32_t *blocks, uint32_t *row)
{
    *blocks = DEC_BLOCKS;
    *row = ROW;
}

int32_t rx_dump_last(void (*put)(const uint8_t *b, uint32_t n))
{
    frozen = true;
    vTaskDelay(pdMS_TO_TICKS(100));
    static uint8_t line[TSUB * BINS_MAX];
    for (uint32_t b = 0; b < DEC_BLOCKS; b++) {
        for (uint32_t i = 0; i < ROW; i++) {
            unsigned v = (unsigned)wf_val(last_base, (int)b, (int)(i / NUM_BINS), (int)(i % NUM_BINS));
            line[i] = (uint8_t)(v > 255u ? 255u : v);
        }
        put(line, ROW);
    }
    frozen = false;
    return last_dec_slot;
}

/* Debug: the last decoded slot as stored (6-bit, ftxdec.h), without stopping the waterfall: DEC_BLOCKS floors, then
 * DEC_BLOCKS blocks of BLK6 bytes, sent straight from the ring. Sending a block (~120 ms at 115200) is quicker than
 * storing one (160 ms), so the dump stays ahead of the writer when it starts within ~1.5 s of the decode. Returns
 * the first block the writer may have reached before it was sent (DEC_BLOCKS: none). Decoded signals are already
 * subtracted (pass 2). */
uint32_t rx_dump6(void (*put)(const uint8_t *b, uint32_t n), int32_t *slot)
{
    uint32_t base = last_base, g0 = last_g0, bad = DEC_BLOCKS;
    *slot = last_dec_slot;
    for (uint32_t b = 0; b < DEC_BLOCKS; b++) {
        put(&ws2.floor_[(base + b) % RING], 1u);
    }
    for (uint32_t b = 0; b < DEC_BLOCKS; b++) {
        put(blk6((base + b) % RING), BLK6);
        /* the writer stores over block b when wf_n gets to g0 + b + RING */
        if (bad == DEC_BLOCKS && wf_n + 1u >= g0 + b + RING) {
            bad = b;
        }
    }
    return bad;
}

void rx_dump6_dims(uint32_t *blocks, uint32_t *bytes, uint32_t *values)
{
    *blocks = DEC_BLOCKS;
    *bytes = BLK6;
    *values = ROW2;
}

void rx_start(void)
{
    cur_mode = want_mode == 1u ? 1u : 0u; /* a sink: the audio task switches at its start */
    md = &modes[cur_mode];
    ring_layout();
    lock = xSemaphoreCreateMutex();
    peak_db = -120.0f;
    xTaskCreate(decode_task, "dec", 2048, NULL, PRIO_DECODE, &dec_task);
    xTaskCreate(audio_task, "audio", 512, NULL, PRIO_AUDIO, NULL);
}
