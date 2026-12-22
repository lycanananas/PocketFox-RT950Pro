/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Inside the receiver: what the audio task (rx.c: the stream, the rows, the ring) and the FT8 / FT4 decoder
 * (ftxdecode.c: the decode task, the messages) share. Not for anyone else: they use rx.h. */
#ifndef RX_INT_H
#define RX_INT_H
#include "rx.h"
#include "ftxdec.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#include <stdbool.h>
#include <stdint.h>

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
extern const rx_mode_t *md; /* the mode in force */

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
#define ROW2      (TSUB * 2u * NUM_BINS)
#define ROW2_MAX  (TSUB * 2u * BINS_MAX)
#define BLK6_MAX  FTXDEC_BYTES6(ROW2_MAX)
#define POOL_HI   (68u * BLK6_MAX)
#define POOL_LO   (33u * BLK6_MAX)

typedef struct {
    uint8_t row[ROW2_MAX]; /* the block being built, 8-bit (0.5 dB from -120 dB) */
    uint8_t mag[POOL_HI + 4u];
    uint8_t floor_[RING_MAX];
} rx_ws2_t;
extern rx_ws2_t ws2;              /* .ram2 */
extern volatile uint8_t fosr;     /* rx_fosr */
extern uint8_t floor_view[];      /* the floor of the 6.25 Hz view of each ring block */
static inline uint8_t *blk6(uint32_t phys) { return ftxdec_ring[phys]; }

extern SemaphoreHandle_t lock; /* messages, stats, GUI history, call hashes */
extern rx_stat_t st;
/* the slot the audio task hands to the decoder */
extern TaskHandle_t dec_task;
extern volatile uint32_t dec_req_base;
extern volatile int32_t dec_req_slot;
extern volatile int32_t dec_req_resid; /* ms: slot start error of the first chunk */
extern volatile bool dec_busy;
extern volatile bool frozen;
extern volatile uint32_t last_base;
extern volatile int32_t last_dec_slot;
extern volatile uint32_t last_g0, dec_req_g0;
extern void (*volatile job_fn)(void); /* rx_run_job */

extern const uint8_t ftxdec_level[];
/* Value of logical block b, row t, 6.25 Hz bin k of the slot being decoded (0.5 dB units from -120 dB): the larger
 * of the pair. */
static inline int wf_val(uint32_t base, int b, int t, int k)
{
    uint32_t phys = (base + (uint32_t)b) % RING;
    int i = (int)((uint32_t)t * 2u * NUM_BINS + (uint32_t)k);
    unsigned q0 = ftxdec_get6(blk6(phys), i), q1 = ftxdec_get6(blk6(phys), i + (int)NUM_BINS);
    return ws2.floor_[phys] + ftxdec_level[q0 > q1 ? q0 : q1];
}

void decode_task(void *arg); /* ftxdecode.c */

#endif
