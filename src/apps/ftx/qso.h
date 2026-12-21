/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* QSO sequencer: Tx1-Tx6 messages, automatic sequencing from the decodes, TX enable and the slot we use. */
#ifndef QSO_H
#define QSO_H
#include <stdbool.h>
#include <stdint.h>
#include "rx.h"

#define QSO_PARTIAL_SYM 43 /* sent from this symbol on (both first sync blocks missed): not counted as a try */
#define QSO_REPEAT_MAX 6 /* the same QSO message without an answer: give up (CQ repeats until the watchdog) */

typedef struct {
    bool active;       /* a QSO (or CQ) is set up */
    bool tx_enabled;   /* the radio may transmit */
    bool cq;           /* calling CQ (Tx6) and waiting for an answer */
    uint8_t step;      /* 1-6: the message to send next */
    uint8_t parity;    /* slot parity we transmit in: 0 even (1st), 1 odd (2nd) */
    uint16_t hz;       /* our audio frequency */
    uint8_t repeats;   /* times the current step was sent */
    char dx[12];
    char dx_grid[8];
    int8_t rpt_sent, rpt_rcvd;
    bool have_rcvd;
    bool done;         /* 73s exchanged */
    bool from_cq;      /* this QSO answers our CQ (auto CQ returns to CQ after it) */
    bool tot_hit;      /* TX was stopped by the watchdog */
    uint8_t callers;   /* stations that answered our CQ in the slot of the last pick */
    char last_dx[12];  /* the last completed QSO */
    uint32_t t_on;     /* UTC seconds at the QSO's first message (0: date not set) */
} qso_t;

void qso_init(void);
qso_t qso_get(void);

/* From the decode task, every slot. */
void qso_on_slot(int32_t slot, const rx_msg_t *m, int n);

/* User actions (UI or console). */
void qso_call_cq(void);                 /* Tx6, our parity: the next slot */
bool qso_reply(const rx_msg_t *m);      /* answer this message (CQ or one that calls us) */
void qso_pick(uint8_t step);            /* 1-6 */
void qso_set_tx(bool on);
void qso_set_tx_quiet(bool on); /* the TX enable only (no radio_halt): for the radio's own tune key */
void qso_toggle_tx(void);
void qso_halt(void);                    /* TX off now (the radio stops a transmission) */
void qso_clear(void);
void qso_set_hz(uint16_t hz);
/* Our slot, 0 1st (even) or 1 2nd (odd), while calling CQ or idle; false in a QSO (its slot follows the other
 * station's). */
bool qso_set_parity(int parity);

/* TX watchdog: seconds left before TX goes off for lack of activity; -1 when off or not transmitting. */
int32_t qso_tot_left_s(void);

/* Text of message `step` for the current QSO (Tx1..Tx6). */
void qso_text(uint8_t step, char out[36]);

/* From the radio task: what to send in `slot`. False: nothing. Counts a repeat when it returns true. */
bool qso_tx_for(int32_t slot, char text[36], uint16_t *hz);
/* After a transmission: rc 0 sent; first = the first symbol sent (late start). */
void qso_tx_done(int32_t slot, const char *text, int rc, uint8_t first, bool swapped);
/* What we would send in `slot` now (no side effects); false if nothing. For a swap during a transmission. */
bool qso_text_now(int32_t slot, char text[36]);

#endif
