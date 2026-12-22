/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The FT8 / FT4 decoder: the decode task (a slot's waterfall from the audio task's ring, rx.c), the call hashes, the
 * decoded messages. */
#include "rx_int.h"
#include "dedrift.h"
#include "radio.h"
#include "ftxradio.h"
#include "app.h"
#include "console.h"
#include "qso.h"
#include "tables.h"
#include "clock.h"

#include <ft8/constants.h>
#include <ft8/decode.h>
#include <ft8/encode.h>
#include <ft8/message.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static rx_msg_t msgs[RX_MSGS];
static uint32_t msg_n;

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

void decode_task(void *arg)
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

