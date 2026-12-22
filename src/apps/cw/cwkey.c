/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "cwkey.h"

#include <stddef.h>
#include <string.h>

static const char *const letters[26] = {
    ".-",   "-...", "-.-.", "-..",  ".",   "..-.", "--.",  "....", "..",   ".---", "-.-",  ".-..", "--",
    "-.",   "---",  ".--.", "--.-", ".-.", "...",  "-",    "..-",  "...-", ".--",  "-..-", "-.--", "--..",
};
static const char *const digits[10] = {
    "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----.",
};
static const struct {
    char c;
    const char *code;
} punct[] = {
    {'/', "-..-."}, {'?', "..--.."}, {'.', ".-.-.-"}, {',', "--..--"}, {'=', "-...-"},
    {'+', ".-.-."}, {'-', "-....-"}, {'@', ".--.-."}, {'\'', ".----."}, {'(', "-.--."}, {')', "-.--.-"},
};
static const struct {
    const char *name;
    const char *code;
} prosigns[] = {
    {"AR", ".-.-."}, {"SK", "...-.-"}, {"BT", "-...-"}, {"KN", "-.--."}, {"AS", ".-..."},
};

const char *cw_code(char c)
{
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    if (c >= 'A' && c <= 'Z') {
        return letters[c - 'A'];
    }
    if (c >= '0' && c <= '9') {
        return digits[c - '0'];
    }
    for (size_t i = 0; i < sizeof punct / sizeof punct[0]; i++) {
        if (punct[i].c == c) {
            return punct[i].code;
        }
    }
    return NULL;
}

typedef struct {
    uint32_t dit_on, dit_off, unit, total;
    bool any;     /* an element sent: gaps go before the next one */
    uint32_t gap; /* the key-up owed before the next element (units) */
    cw_put_t put;
    void *ctx;
} cw_run_t;

static void emit(cw_run_t *r, bool on, uint32_t ms)
{
    if (r->put) {
        r->put(r->ctx, on, ms);
    }
    r->total += ms;
}

/* one character's elements; gap_units: the space owed before it (3 between letters, 7 between words) */
static void send_code(cw_run_t *r, const char *code)
{
    for (const char *p = code; *p; p++) {
        if (r->any) {
            /* the element gap is in dit_off; letter and word gaps add whole units */
            uint32_t extra = r->gap > 1u ? (r->gap - 1u) * r->unit : 0u;
            emit(r, false, r->dit_off + extra);
        }
        emit(r, true, *p == '-' ? 2u * r->unit + r->dit_on : r->dit_on);
        r->any = true;
        r->gap = 1;
    }
    r->gap = 3;
}

uint32_t cw_text(const char *text, int wpm, int weight, cw_put_t put, void *ctx)
{
    wpm = wpm < CW_WPM_MIN ? CW_WPM_MIN : wpm > CW_WPM_MAX ? CW_WPM_MAX : wpm;
    weight = weight < CW_WEIGHT_MIN ? CW_WEIGHT_MIN : weight > CW_WEIGHT_MAX ? CW_WEIGHT_MAX : weight;
    cw_run_t r = {0};
    r.unit = 1200u / (uint32_t)wpm;
    r.dit_on = 2u * r.unit * (uint32_t)weight / 100u; /* weight 50: one unit on, one off */
    r.dit_off = 2u * r.unit - r.dit_on;
    r.put = put;
    r.ctx = ctx;
    for (const char *p = text; *p; p++) {
        if (*p == ' ') {
            if (r.any) {
                r.gap = 7;
            }
            continue;
        }
        if (*p == '<') {
            const char *e = strchr(p, '>');
            bool found = false;
            for (size_t i = 0; e && i < sizeof prosigns / sizeof prosigns[0]; i++) {
                size_t n = strlen(prosigns[i].name);
                if ((size_t)(e - p - 1) == n && !strncmp(p + 1, prosigns[i].name, n)) {
                    send_code(&r, prosigns[i].code);
                    found = true;
                }
            }
            if (found) {
                p = e;
                continue;
            }
        }
        const char *c = cw_code(*p);
        if (c) {
            send_code(&r, c);
        }
    }
    if (r.any) {
        emit(&r, false, r.dit_off); /* the last element's gap: the key is up for at least that long */
    }
    return r.total;
}

void cwp_init(cwp_t *k, int mode, int wpm, int weight)
{
    wpm = wpm < CW_WPM_MIN ? CW_WPM_MIN : wpm > CW_WPM_MAX ? CW_WPM_MAX : wpm;
    weight = weight < CW_WEIGHT_MIN ? CW_WEIGHT_MIN : weight > CW_WEIGHT_MAX ? CW_WEIGHT_MAX : weight;
    uint32_t unit = 1200u / (uint32_t)wpm;
    *k = (cwp_t){0};
    k->mode = (uint8_t)mode;
    k->dit_on = (uint16_t)(2u * unit * (uint32_t)weight / 100u); /* as cw_text */
    k->gap = (uint16_t)(2u * unit - k->dit_on);
    k->dah_on = (uint16_t)(2u * unit + k->dit_on);
}

bool cwp_tick(cwp_t *k, unsigned p)
{
    p &= CWP_DIT | CWP_DAH;
    if (k->mode == CWP_STRAIGHT) {
        k->on = p != 0u;
        return k->on;
    }
    if (k->mode == CWP_BUG) {
        if (!k->elem) {
            k->on = (p & CWP_DAH) != 0u; /* the dah paddle: a straight key, between the automatic dits */
            if (k->on) {
                return true;
            }
        }
        p &= CWP_DIT; /* the dits: automatic */
    }
    if (k->mode == CWP_ULTIMATIC) {
        unsigned pressed = p & ~(unsigned)k->held;
        k->held = (uint8_t)p;
        if (pressed == CWP_DIT || pressed == CWP_DAH) {
            k->newest = (uint8_t)pressed;
        }
        if (p == (CWP_DIT | CWP_DAH)) {
            p = k->newest ? k->newest : CWP_DIT; /* the one pressed last wins, repeated */
        }
    }
    if (k->elem) {
        unsigned other = k->elem == CWP_DIT ? CWP_DAH : CWP_DIT;
        if (p & other) {
            k->mem = (uint8_t)other;
        }
        if (k->left) {
            k->left--;
        }
        if (!k->left) {
            if (k->on) {
                k->on = false;
                k->left = k->gap;
            } else {
                k->last = k->elem;
                k->elem = 0;
            }
        }
    }
    if (!k->elem) {
        if (k->mode == CWP_IAMBIC_A && !p) {
            k->mem = 0; /* mode A: let go, nothing more */
        }
        uint8_t next = k->mem;
        if (!next && p == (CWP_DIT | CWP_DAH)) {
            next = k->last == CWP_DIT ? CWP_DAH : CWP_DIT;
        } else if (!next) {
            next = (p & CWP_DIT) ? CWP_DIT : (p & CWP_DAH) ? CWP_DAH : 0;
        }
        k->mem = 0;
        if (next) {
            k->elem = next;
            k->on = true;
            k->left = next == CWP_DIT ? k->dit_on : k->dah_on;
        }
    }
    return k->on;
}

bool cwp_idle(const cwp_t *k) { return !k->elem && !k->on; }
