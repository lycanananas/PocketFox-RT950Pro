/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* FT8 message encoding with non-standard (long or compound) callsigns.
 *
 * A standard call fits FT8's 28-bit call field. A non-standard one (PJ4/K1ABC, SP9ABCD) is sent in full only in a
 * type 4 message, which carries one full call, one 12-bit hash of the other and at most RRR / RR73 / 73; messages
 * with a grid or a report carry it as a 22-bit hash. The text form marks hashed calls with <>: "<PJ4/K1ABC> SP9ABC -05".
 * ft8msg_encode sends the call in <> as the hash and the other one in full. */
#ifndef FT8MSG_H
#define FT8MSG_H

#include <stdbool.h>
#include "ft8/message.h"

/* true: the call fits the standard 28-bit field (with an optional /P or /R) */
bool ft8msg_std_call(const char *call);

/* Encode a message text that may contain <call> marks. */
ftx_message_rc_t ft8msg_encode(ftx_message_t *msg, ftx_callsign_hash_interface_t *hif, const char *text);

/* Strip the <> around a resolved hashed call in place ("<PJ4/K1ABC>" -> "PJ4/K1ABC"; "<...>" stays). */
void ft8msg_unhash(char *w);

#endif
