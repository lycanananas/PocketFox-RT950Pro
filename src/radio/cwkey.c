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
