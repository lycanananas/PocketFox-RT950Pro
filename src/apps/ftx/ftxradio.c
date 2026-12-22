/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The FT8 app's transmitter, run by the radio task (radio.c asks ftxradio_poll every 10 ms): when a message goes
 * out in the slot, its symbols and tone frequencies, the late start, and the swap when a late decode changes what
 * should be sent. Moved from radio.c (2026-12-11): the radio no longer decides when or what FT8 sends. It still
 * uses the FT8 code for calibration and the tune signal (AGENTS.md, Source layout). */
#include "ftxradio.h"
#include "app.h"
#include "console.h"
#include "ftxmsg.h"
#include "ftxtx.h"
#include "qso.h"
#include "radio_app.h"
#include "rfpath.h"
#include "rx.h"
#include "txleak.h"
#include "bandplan.h"

#include "FreeRTOS.h"
#include "task.h"

#include <ft8/constants.h>
#include <ft8/encode.h>
#include <ft8/message.h>
#include <string.h>

#define TX_GLIDE_MS 103   /* ftxtx_run: from the key to symbol 0 */
#define TX_SYM0_MS  500u  /* symbol 0 after the slot start (the FT8 convention) */
/* Late in the slot: the whole message may start up to TX_SLIP_MS late (the other station sees DT up to +0.5 s, FT4
 * +0.3 s, and still has its time to decode); later than that it starts on the symbol that is due by the clock, the
 * ones before it left out (like a message that started on time but was not heard at first). The last symbol always
 * ends on time. TX_LAST_SYM: the latest first symbol: FT8 at least the last sync block (7 symbols, ~1.1 s) goes out,
 * FT4 the last two of its four. */
typedef struct {
    uint32_t sym_ms, slip_ms, last_sym, nsym;
} txmode_t;
static const txmode_t tx8 = {160u, 500u, 72u, FT8_SYMBOLS}, tx4 = {48u, 300u, 66u, FT4_SYMBOLS};
static const txmode_t *txm(void) { return rx_ft4() ? &tx4 : &tx8; }
#define TX_SYM_MS   (txm()->sym_ms)
#define TX_SLIP_MS  (txm()->slip_ms)
#define TX_LAST_SYM (txm()->last_sym)
#define TX_PREP_MS  (20u + TX_GLIDE_MS + 10u) /* relay settle, the glide, margin */
/* Wait for the previous slot's decode (and the sequencer's answer to it) only as long as the whole message can still
 * start: later, start with what the sequencer has and let a late decode swap the rest (ftxradio_recheck). */
#define TX_DEC_WAIT_MS (TX_SYM0_MS + TX_SLIP_MS - TX_PREP_MS)

extern ftx_callsign_hash_interface_t rx_hash_if;

/* The message's symbols; NULL if ready, else why not. Also called by the decode task (ftxradio_recheck). */
static const char *tx_encode(const char *text, bool ft4, uint8_t *sym)
{
    ftx_message_t msg;
    if (!cfg.call[0]) {
        return "TX: set your callsign";
    }
    if (ftxmsg_encode(&msg, &rx_hash_if, text) != FTX_MESSAGE_RC_OK) {
        return "TX: message not encodable";
    }
    /* ft8_lib packs some calls it cannot represent (e.g. 4 letters after the digit) without an error: decode our
     * own payload and send only what reads back as the text */
    char back[40];
    ftx_message_offsets_t offs;
    if (ftx_message_decode(&msg, &rx_hash_if, back, &offs) != FTX_MESSAGE_RC_OK || strcmp(back, text) != 0) {
        return "TX: message not encodable";
    }
    if (ft4) {
        ft4_encode(msg.payload, sym);
    } else {
        ft8_encode(msg.payload, sym);
    }
    return NULL;
}

static const char *tx_params(const char *text, uint16_t hz, bool ft4, ftxtx_t *p, uint8_t *sym)
{
    const char *why = tx_encode(text, ft4, sym);
    if (why) {
        return why;
    }
    /* carrier on a 10 Hz step: tone 0 = carrier + 55.5..65.5 Hz. FT4's tones (3 x 20.83 Hz) need more than the
     * mantissa's 256 steps at exponent 2: exponent 3 (twice the deviation per step), tone 0 = carrier + 112..121 Hz */
    float b = ft4 ? 2.0f * FTXTX_TONE_B : FTXTX_TONE_B;
    uint32_t lo = ft4 ? 112u : 56u;
    uint32_t want = band_dial(cfg.band) + hz; /* tone 0, Hz */
    uint32_t c = (want - lo) / 10u * 10u;
    float off = (float)(want - c);             /* lo .. lo + 9 Hz */
    float m0 = (off / b - 1.0f) * 256.0f;
    float step = (ft4 ? 20.8333f : 6.25f) / b * 256.0f;
    p->hz = c;
    p->drive = 0; /* the TX gate's (transmit) */
    p->exp = ft4 ? 3 : 2;
    p->ft4 = ft4;
    p->m0_x16 = (uint32_t)(m0 * 16.0f + 0.5f);
    p->step_x16 = (uint32_t)(step * 16.0f + 0.5f);
    p->sym = sym;
    p->first = 0;
    return NULL;
}

/* The first symbol a message can start with if it is keyed at `pos` ms into the slot (+ TX_PREP_MS), and when
 * (ms into the slot) that symbol starts. */
static uint32_t tx_first_sym(uint32_t pos, uint32_t *at_ms)
{
    uint32_t t = pos + TX_PREP_MS; /* the earliest symbol 0 */
    if (t <= TX_SYM0_MS) {
        *at_ms = TX_SYM0_MS;
        return 0;
    }
    if (t <= TX_SYM0_MS + TX_SLIP_MS) {
        *at_ms = t; /* the whole message, a little late */
        return 0;
    }
    uint32_t k = (t - TX_SYM0_MS + TX_SYM_MS - 1u) / TX_SYM_MS;
    *at_ms = TX_SYM0_MS + k * TX_SYM_MS;
    return k;
}

/* A decode that comes in after our transmission started (late, or the sequencer moved on) may change what we
 * should be sending: the decode task re-encodes it here and the rest of the message is swapped (ftxtx_swap). In a QSO
 * only the end differs (report, R, RR73, 73, CRC: from about symbol 26, 4.7 s), so this works for most of the
 * message. */
static uint8_t swap_sym[FTX_SYMBOLS_MAX];
static char swap_text[36];
static volatile bool swap_posted;
static volatile bool tx_ft4; /* the mode of the transmission on air (read once per transmission: a swap keeps it) */

void ftxradio_recheck(int32_t decoded_slot)
{
    radio_status_t s = radio_status();
    if (s.state != RS_TX || s.tx_slot != decoded_slot + 1 || swap_posted || !strcmp(s.tx_text, "TUNE")) {
        return;
    }
    char text[36];
    if (!qso_text_now(s.tx_slot, text) || !strcmp(text, s.tx_text)) {
        return;
    }
    if (tx_encode(text, tx_ft4, swap_sym) != NULL) {
        return;
    }
    /* post it only to the transmission it was made for: transmit() clears any swap when it starts the next one */
    xSemaphoreTake(radio_lock, portMAX_DELAY);
    bool same = radio_rs.state == RS_TX && radio_rs.tx_slot == s.tx_slot && !swap_posted;
    if (same) {
        strcpy(swap_text, text);
        swap_posted = true;
        ftxtx_swap(swap_sym);
    }
    xSemaphoreGive(radio_lock);
    if (same && cfg.uart_log) {
        console_printf("T swap asked: %s\r\n", text);
    }
}

static void transmit(int32_t slot, const char *text_in, uint16_t hz)
{
    static uint8_t sym[FTX_SYMBOLS_MAX];
    char text[36];
    strncpy(text, text_in, sizeof text - 1u);
    text[sizeof text - 1u] = 0;
    ftxtx_t p;
    /* state and slot together: ftxradio_recheck looks at both. A swap left from an earlier transmission is dropped,
     * and radio_halt() (radio_abort) counts from here on: the UI sees RS_TX from this point. */
    xSemaphoreTake(radio_lock, portMAX_DELAY);
    ftxtx_swap_clear();
    swap_posted = false;
    radio_abort = false;
    tx_ft4 = rx_ft4();
    radio_rs.tx_slot = slot;
    strncpy(radio_rs.tx_text, text, sizeof radio_rs.tx_text - 1u);
    radio_rs.tx_ms = 0;
    radio_rs.tx_first = 0;
    radio_rs.state = RS_TX;
    xSemaphoreGive(radio_lock);
    const char *why = tx_params(text, hz, tx_ft4, &p, sym);
    if (why) {
        radio_set_state(RS_RX, why);
        qso_tx_done(slot, text, -100, 0, false);
        return;
    }
    rx_skip_slot(slot);
    int rc = -101;
    uint32_t first = 0;
    uint32_t held = 0;
    radio_tx_t gate = {"TX", p.hz, p.hz + (tx_ft4 ? 200u : 120u), p.hz, radio_dial_path(band_dial(cfg.band)), hz, text};
    if (radio_tx_open(&gate, &p.drive)) {
        qso_tx_done(slot, text, -100, 0, false);
        return;
    }
    xSemaphoreTake(radio_lock, portMAX_DELAY);
    radio_rs.tx_slot = slot; /* the gate wrote the slot it opened in: this is the one the message is for */
    xSemaphoreGive(radio_lock);
    { /* the key, timed to the slot */
        uint64_t s0 = (uint64_t)slot * RX_SLOT_MS;
        int64_t pos_ms = (int64_t)utc_ms() - (int64_t)s0; /* < 0 if the clock was just set back a little */
        uint32_t pos = pos_ms < 0 ? 0u : (uint32_t)pos_ms;
        uint32_t at;
        first = tx_first_sym(pos > 20u ? pos - 20u : 0u, &at); /* the relay's 20 ms are already spent */
        if (first > TX_LAST_SYM) {
            rc = RADIO_TX_TOO_LATE; /* too late for this slot after all */
        } else {
            uint32_t t_sym = utc_tick_of(s0 + at);
            int32_t wait = (int32_t)(t_sym - (uint32_t)TX_GLIDE_MS - xTaskGetTickCount());
            if (wait > 0) {
                vTaskDelay((TickType_t)wait);
            }
            int32_t start = (int32_t)(utc_ms() - s0) + TX_GLIDE_MS;
            p.sym = sym;
            p.first = first;
            /* TX turned off (PTT, the TX key, console) between qso_tx_for() and RS_TX, before radio_abort counted:
             * check it here too */
            if (!radio_abort && qso_get().tx_enabled) {
                rc = ftxtx_run(&p, &held);
            } else {
                rc = -102;
            }
            xSemaphoreTake(radio_lock, portMAX_DELAY);
            radio_rs.tx_rc = rc;
            radio_rs.tx_start_ms = start;
            radio_rs.tx_first = (uint8_t)first;
            xSemaphoreGive(radio_lock);
            if (cfg.uart_log) {
                console_printf("T slot+%ld ms, from symbol %lu, rc %d\r\n", (long)start, (unsigned long)first, rc);
            }
        }
    }
    /* a swap asked for during the run: what actually went out */
    bool swapped = false;
    if (swap_posted) {
        int r = ftxtx_swap_result();
        swapped = r == FTXTX_SWAP_DONE && strcmp(swap_text, text) != 0;
        if (swapped) {
            strcpy(text, swap_text);
        }
        if (cfg.uart_log) {
            console_printf("T swap %s\r\n", r == FTXTX_SWAP_DONE ? "done" : r == FTXTX_SWAP_LATE ? "too late" : "not reached");
        }
    }
    ftxtx_swap_clear();
    swap_posted = false;
    radio_rx_path();
    radio_rx_retune();
    /* too late for this slot: no error, the next one will do */
    radio_tx_close(held, rc == 0 || rc == RADIO_TX_TOO_LATE ? NULL : "TX cut or refused");
    qso_tx_done(slot, text, rc, (uint8_t)first, swapped);
}

uint32_t ftxradio_tx_wait_ms(int parity)
{
    uint64_t now = utc_ms();
    int32_t slot = (int32_t)(now / RX_SLOT_MS);
    uint32_t pos = (uint32_t)(now % RX_SLOT_MS), at;
    if ((slot & 1) == parity && tx_first_sym(pos, &at) <= TX_LAST_SYM) {
        return 0;
    }
    int32_t next = slot + 1 + (((slot + 1) & 1) != parity);
    return (uint32_t)((uint64_t)next * RX_SLOT_MS + TX_SYM0_MS - now);
}

bool ftxradio_sending(int32_t slot, bool *here)
{
    qso_t q = qso_get();
    bool sending = q.active && q.tx_enabled;
    *here = sending && (slot & 1) == q.parity;
    return sending;
}

bool ftxradio_poll(int32_t slot, uint32_t pos)
{
    static int32_t tx_checked = INT32_MIN;
    /* transmit in this slot? Checked again and again until it is too late, so a reply chosen in the middle of
     * our slot still goes out (from the symbol due by then); but only after the previous slot's decode, so the
     * sequencer answers what it heard */
    if (slot != tx_checked) {
        uint32_t at;
        if (tx_first_sym(pos, &at) > TX_LAST_SYM) {
            tx_checked = slot; /* too late: the next slot */
        } else {
            rx_stat_t s = rx_stats();
            bool decoded = s.seq_slot >= slot - 1 || rx_slot_skipped(slot - 1) || radio_rs.tx_slot == slot - 1 ||
                           pos > TX_DEC_WAIT_MS;
            char text[36];
            uint16_t hz;
            /* the off time after the last key (calibration): wait for it */
            if (decoded && txleak_pause_left_ms() == 0 && qso_tx_for(slot, text, &hz)) {
                tx_checked = slot;
                transmit(slot, text, hz);
                return true;
            }
        }
    }
    return false;
}

const radio_client_t ftxradio_client = {.poll = ftxradio_poll, .sending = ftxradio_sending};
