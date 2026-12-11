/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* FT8 message encoding with non-standard callsigns (see ft8msg.h). */
#include "ft8msg.h"

#include <string.h>

/* no-op hash table: ft8msg_std_call must not fill the receiver's table */
static bool nolookup(ftx_callsign_hash_type_t t, uint32_t h, char *c)
{
    (void)t;
    (void)h;
    (void)c;
    return false;
}
static void nosave(const char *c, uint32_t n22)
{
    (void)c;
    (void)n22;
}
static ftx_callsign_hash_interface_t nohash = {.lookup_hash = nolookup, .save_hash = nosave};

bool ft8msg_std_call(const char *call)
{
    if (strlen(call) < 3 || strlen(call) > 11 || strchr(call, '<')) {
        return false;
    }
    /* "CQ <call>" packs a standard call as itself and a non-standard one as a hash: decode and compare */
    ftx_message_t m;
    if (ftx_message_encode_std(&m, &nohash, "CQ", call, "") != FTX_MESSAGE_RC_OK) {
        return false;
    }
    char to[14], de[14], ex[20];
    ftx_field_t ft[FTX_MAX_MESSAGE_FIELDS];
    if (ftx_message_decode_std(&m, &nohash, to, de, ex, ft) != FTX_MESSAGE_RC_OK) {
        return false;
    }
    return strcmp(de, call) == 0;
}

void ft8msg_unhash(char *w)
{
    size_t n = strlen(w);
    if (n > 2 && w[0] == '<' && w[n - 1] == '>' && strcmp(w, "<...>") != 0) {
        memmove(w, w + 1, n - 2);
        w[n - 2] = 0;
    }
}

static bool is_end_word(const char *x)
{
    return !x[0] || !strcmp(x, "RRR") || !strcmp(x, "RR73") || !strcmp(x, "73");
}

ftx_message_rc_t ft8msg_encode(ftx_message_t *msg, ftx_callsign_hash_interface_t *hif, const char *text)
{
    char w[4][16];
    int n = 0;
    const char *t = text;
    while (*t && n < 4) {
        while (*t == ' ') {
            t++;
        }
        if (!*t) {
            break;
        }
        int k = 0;
        while (*t && *t != ' ') {
            if (k < 15) {
                w[n][k++] = *t;
            }
            t++;
        }
        w[n][k] = 0;
        n++;
    }
    while (*t == ' ') {
        t++;
    }
    bool hashed[4] = {false, false, false, false};
    for (int i = 0; i < n; i++) {
        size_t l = strlen(w[i]);
        if (l > 2 && w[i][0] == '<' && w[i][l - 1] == '>') {
            hashed[i] = true;
            ft8msg_unhash(w[i]);
        }
    }
    if (n >= 2 && !*t && !strcmp(w[0], "CQ") && n == 2 && !ft8msg_std_call(w[1])) {
        /* CQ with a non-standard call: type 4, no grid and no modifier possible */
        return ftx_message_encode_nonstd(msg, hif, "CQ", w[1], "");
    }
    if (n >= 2 && n <= 3 && !*t && strcmp(w[0], "CQ") != 0 && (hashed[0] || hashed[1])) {
        const char *x = n == 3 ? w[2] : "";
        if (hashed[0] != hashed[1] && is_end_word(x)) {
            /* type 4: the full call is the one without <>. ftx_message_encode_nonstd sends call_de in full and
             * call_to as the hash, in that text order; for "FULL <HASH>" encode swapped and set the flip bit. */
            if (hashed[0]) {
                return ftx_message_encode_nonstd(msg, hif, w[0], w[1], x);
            }
            ftx_message_rc_t rc = ftx_message_encode_nonstd(msg, hif, w[1], w[0], x);
            if (rc == FTX_MESSAGE_RC_OK) {
                msg->payload[8] ^= 0x02u;
            }
            return rc;
        }
        /* grid or report: type 1, the non-standard call as its 22-bit hash */
        return ftx_message_encode_std(msg, hif, w[0], w[1], x);
    }
    return ftx_message_encode(msg, hif, text);
}
