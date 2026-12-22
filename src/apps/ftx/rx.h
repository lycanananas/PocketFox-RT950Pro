/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* Continuous FT8 receive: the receive audio (ADC PA2, 6400 Hz) streamed without gaps; every 15 s slot of UTC
 * goes into a ring of 6-bit waterfall blocks (3.125 Hz) and is decoded by its own task while the next slot is
 * coming in. Also keeps the GUI's waterfall history (25 Hz channels, 4 bits, one line per 160 ms) and a busy map. */
#ifndef RX_H
#define RX_H
#include <stdbool.h>
#include <stdint.h>

#define RX_SLOT_MS  rx_slot_ms() /* 15 s FT8, 7.5 s FT4 */
#define RX_MSGS     48u   /* decoded messages kept */
#define RX_WF_CH    112u  /* GUI channels: 25 Hz from 200 Hz */
#define RX_WF_LINES 99u   /* GUI history lines (160 ms each) rx_wf_line serves: the decoder ring (RING) - 2 */
#define RX_HZ_MIN   200u
#define RX_HZ_MAX   3000u

/* Message flags */
#define MSG_CQ    0x01u /* CQ ... */
#define MSG_TOME  0x02u /* first call is ours */
#define MSG_MINE  0x04u /* our own transmission (logged by the sequencer) */
#define MSG_RR73  0x08u /* ends with RR73, RRR or 73 */

typedef struct {
    int32_t slot;  /* UTC / 15 s */
    int8_t snr;    /* dB in 2500 Hz */
    int8_t dt10;   /* time offset, 0.1 s */
    uint16_t hz;   /* audio frequency of tone 0 */
    uint8_t flags;
    uint8_t score;
    char text[36];
} rx_msg_t;

typedef struct {
    uint32_t slots;      /* slots decoded */
    uint32_t lost;       /* audio chunks lost (task too slow) */
    uint32_t late;       /* decodes that ran past their deadline */
    uint32_t stream_err; /* stream timeouts */
    int32_t last_slot;
    int32_t seq_slot;    /* the last slot whose decodes the QSO sequencer has seen */
    uint16_t last_dec, last_cands, last_ms;
    int16_t dt_med_ms;   /* median DT of the last slot with decodes */
    uint16_t adc_rms;    /* raw ADC units, last slot */
    uint16_t adc_clip;   /* samples at the rails, last slot */
    int16_t peak_db;
    int32_t adc_slot;    /* the slot adc_rms, adc_clip, noise_db and adc_blank are from */
    uint8_t noise_db;    /* dB over 1 LSB rms: 20th percentile of the slot's 40 ms chunks (the noise under signals) */
    uint8_t adc_blank;   /* 40 ms chunks blanked for a key (rx_tx_hold); 0: a whole receive slot */
} rx_stat_t;

void rx_start(void); /* the audio and decode tasks */
/* The mode: FT8 (default) or FT4. Takes effect at the audio task's next chunk: the waterfall and the GUI history
 * start empty, the slot length changes (rx_slot_ms). */
void rx_set_ft4(bool on);
bool rx_ft4(void);
/* Another app takes the audio (WSPR): the stream at TMR_HZ / divider, every 256-sample chunk handed to f (in the
 * audio task: keep it short) with the UTC ms of its first sample; x NULL for a lost or blanked chunk. FT8 / FT4
 * stop until rx_set_sink(NULL, 0). Meanwhile the app may use the waterfall ring's bytes (rx_pool: two regions), the
 * decoder's work memory (rx_scratch: RX_SCRATCH bytes, 8-aligned; free only once the sink gets chunks, FT8's last
 * decode may still use it before) and run its long work in the decoder's task (rx_run_job: false while a job runs). */
#define RX_SCRATCH 13472u
typedef void (*rx_sink_t)(const int16_t *x, uint32_t n, uint64_t utc_ms);
void rx_set_sink(rx_sink_t f, uint32_t divider);
void rx_pool(uint8_t **hi, uint32_t *hi_n, uint8_t **lo, uint32_t *lo_n);
void *rx_scratch(void);
bool rx_run_job(void (*job)(void));
bool rx_sink_active(void); /* another app has the audio: no FT8 / FT4 (and no calibration: it measures here) */
/* A listener on the receiver audio alongside the waterfall (the CW decoder): every chunk, in the audio task (keep it
 * short), x NULL for a lost or blanked one (our own TX), fs the sample rate. NULL: none. */
typedef void (*rx_tap_t)(const int16_t *x, uint32_t n, float fs);
void rx_set_tap(rx_tap_t f);
uint32_t rx_slot_ms(void);
int rx_fosr(void);       /* (test) decoder frequency oversampling: 1 (6.25 Hz) or 2 (3.125 Hz) */
bool rx_set_fosr(int f); /* 2 needs 224 KB of SRAM */

/* Messages: seq counts every message ever stored; the last RX_MSGS stay readable. */
uint32_t rx_msg_count(void);
bool rx_msg_get(uint32_t seq, rx_msg_t *out);
void rx_msg_add(const rx_msg_t *m); /* our own TX lines go in the list too */

rx_stat_t rx_stats(void);

/* Around a key (FT8, tuning; not calibration, which measures its own tone): on, before the key, with our tone 0's
 * audio frequency (0: none); off once the receiver is back. Meanwhile and RX_SETTLE_MS after, the waterfall gets
 * plain noise blocks with one line where we sent (not our own signal, which the next slot's decoder window would
 * see), and the ADC figures skip it; at off the DC filter and the impulse blanker start again. */
void rx_tx_hold(bool on, uint16_t hz);

/* GUI waterfall: line n (0 = first since start); values 0-15 */
uint32_t rx_wf_count(void);
bool rx_wf_line(uint32_t n, uint8_t out[RX_WF_CH]);
/* The waterfall's colours start from the noise between lo_hz and hi_hz (audio): the CW app shows only its filter's
 * pass band, and the noise outside it (filtered away) must not count. 0, 0: the whole band (FT8 / FT4, HF). */
void rx_wf_floor_band(uint16_t lo_hz, uint16_t hi_hz);

/* Busy map from the last slot of this parity: level 0-7 per 25 Hz channel. Free = the middle of the widest quiet
 * gap (advice only). */
void rx_busy(int parity, uint8_t out[RX_WF_CH]);
uint16_t rx_free_hz(int parity);

/* Slots we transmit in are not decoded. */
void rx_skip_slot(int32_t slot);
void rx_skip_slots(int32_t first, int32_t last); /* a calibration that runs over into the next slot */
bool rx_slot_skipped(int32_t slot); /* the slot was not decoded on purpose (we sent or calibrated in it) */
/* Another app (the HF receiver) uses the receiver: no slot decoded until off (the one under way neither). */
void rx_pause(bool on);

/* Calibration: the strongest tone between lo and hi Hz, averaged over the rows of the next `rows` rows (80 ms
 * each). Blocks; returns the tone in mHz, or 0 if none. */
uint32_t rx_measure_tone(uint32_t lo_hz, uint32_t hi_hz, uint32_t rows);
/* (test) the strongest bin of the power summed over all rows (a weak steady tone); rx_meas_pk_db: its level over
 * the window's median. mHz, 0 if none. */
extern uint32_t rx_budget_ms; /* (test) the decoder's time per slot, ms (1300) */
uint32_t rx_measure_sum(uint32_t lo_hz, uint32_t hi_hz, uint32_t rows);
extern float rx_meas_std; /* Hz: row spread of the last rx_measure_tone */
extern float rx_meas_pk_db; /* (test) mean peak power over the window's mean power, dB */

/* Debug: the last decoded slot's waterfall (89 blocks x 738 bytes, 0.5 dB from -120 dB); returns its slot. While
 * it runs the ring is not written (that slot is lost). */
int32_t rx_dump_last(void (*put)(const uint8_t *b, uint32_t n));
void rx_dump_dims(uint32_t *blocks, uint32_t *row); /* the dump's size: blocks x row bytes */
/* as stored (6-bit, src/apps/ftx/ftxdec.h), no freeze; returns the first bad block */
uint32_t rx_dump6(void (*put)(const uint8_t *b, uint32_t n), int32_t *slot);
void rx_dump6_dims(uint32_t *blocks, uint32_t *bytes, uint32_t *values); /* values per block (bytes: 6 bits each) */

/* decoder knobs for tests (console `dectune`) */
extern int rx_dec_min, rx_dec_osd, rx_dec_sub, rx_dec_ap, rx_dec_skip;

#endif
