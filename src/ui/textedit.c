/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The keypad text editor shared by every text field (see textedit.h). */
#include "textedit.h"

#include <string.h>

static const char *const taps[10] = {" 0", "1-/.", "ABC2", "DEF3", "GHI4", "JKL5", "MNO6", "PQRS7", "TUV8", "WXYZ9"};

/* key k's letters that the field allows, in the key's order */
static size_t letters(const tedit_t *t, int k, char *out)
{
    size_t n = 0;
    for (const char *c = taps[k]; *c; c++) {
        if (strchr(t->set, *c)) {
            out[n++] = *c;
        }
    }
    out[n] = 0;
    return n;
}

void tedit_start(tedit_t *t, char *s, size_t cap, const char *set, size_t pos)
{
    size_t len = strlen(s);
    if (len > cap) {
        s[cap] = 0; /* longer than the field takes (set from the console): cut to it */
        len = cap;
    }
    t->s = s;
    t->set = set;
    t->cap = (uint8_t)cap;
    t->pos = (uint8_t)(pos < len ? pos : len);
    t->tap_key = -1;
    t->tap_n = 0;
    t->tap_ms = 0;
    t->fixed = false;
}

/* put c at i, padding with spaces up to it */
static void put(tedit_t *t, size_t i, char c)
{
    size_t len = strlen(t->s);
    while (len < i) {
        t->s[len++] = ' ';
    }
    t->s[i] = c;
    if (i >= len) {
        t->s[i + 1] = 0;
    }
}

bool tedit_digit(tedit_t *t, int k, uint32_t now_ms)
{
    char l[8];
    size_t n = k >= 0 && k <= 9 ? letters(t, k, l) : 0;
    if (!n) {
        return false;
    }
    if (n > 1 && k == t->tap_key && now_ms - t->tap_ms < TEDIT_TAP_MS && t->pos > 0) {
        t->tap_n = (uint8_t)((t->tap_n + 1u) % n); /* the same key again: its next letter */
        t->s[t->pos - 1] = l[t->tap_n];
    } else if (t->pos < t->cap) {
        t->tap_n = 0;
        put(t, t->pos, l[0]);
        t->pos++;
    } else {
        return false; /* full: no new letter, and the last one stays as it is */
    }
    t->tap_key = (int8_t)k;
    t->tap_ms = now_ms;
    return true;
}

void tedit_turn(tedit_t *t, int d)
{
    size_t at = t->pos < t->cap ? t->pos : (size_t)t->cap - 1u;
    size_t len = strlen(t->s);
    const char *p = at < len && t->s[at] ? strchr(t->set, t->s[at]) : NULL;
    int n = (int)strlen(t->set);
    /* a new or foreign letter starts from the set's first one (forward) or its last (back) */
    int k = p ? (int)(p - t->set) + d : d > 0 ? d - 1 : n + d;
    put(t, at, t->set[(k % n + n) % n]);
    t->tap_key = -1;
}

void tedit_left(tedit_t *t)
{
    if (t->pos > 0) {
        t->pos--;
    }
    t->tap_key = -1;
}

void tedit_right(tedit_t *t)
{
    if (t->pos < strlen(t->s) && t->pos < t->cap) {
        t->pos++;
    }
    t->tap_key = -1;
}

void tedit_del(tedit_t *t)
{
    if (t->fixed) {
        tedit_left(t);
    } else if (t->pos > 0) {
        memmove(t->s + t->pos - 1, t->s + t->pos, strlen(t->s + t->pos) + 1u);
        t->pos--;
    }
    t->tap_key = -1;
}
