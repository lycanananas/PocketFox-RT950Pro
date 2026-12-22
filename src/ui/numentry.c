/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
#include "numentry.h"
#include "keys.h"

#include <stdlib.h>
#include <string.h>

void ne_open(numentry_t *n, int max)
{
    n->on = true;
    n->max = (uint8_t)(max < 1 ? 1 : max > NUMENTRY_MAX ? NUMENTRY_MAX : max);
    n->d[0] = 0;
}

void ne_close(numentry_t *n)
{
    n->on = false;
    n->d[0] = 0;
}

int ne_len(const numentry_t *n) { return (int)strlen(n->d); }

uint32_t ne_value(const numentry_t *n) { return (uint32_t)strtoul(n->d, NULL, 10); }

bool ne_dot(const numentry_t *n) { return strchr(n->d, '.') != NULL; }

uint32_t ne_scaled(const numentry_t *n, int frac)
{
    uint32_t v = ne_value(n);
    const char *p = strchr(n->d, '.');
    for (int k = 0; k < frac; k++) {
        char c = p && p[1 + k] ? p[1 + k] : '0';
        if (p && !p[1 + k]) {
            p = NULL; /* past the digits typed: zeros */
        }
        v = v * 10u + (uint32_t)(c - '0');
    }
    return v;
}

ne_result_t ne_key(numentry_t *n, int key, int max)
{
    bool digit = key >= K_0 && key <= K_9;
    if (!n->on) {
        if (!digit || key == K_0) {
            return NE_NOT_MINE; /* no frequency starts with 0 */
        }
        ne_open(n, max);
    }
    int len = ne_len(n);
    const char *dot = strchr(n->d, '.');
    if (digit) {
        bool room = dot ? (int)(n->d + len - dot - 1) < n->frac : len < n->max;
        if (room && (len || key != K_0)) {
            n->d[len] = (char)('0' + (key - K_0));
            n->d[len + 1] = 0;
        }
        return NE_TYPED;
    }
    if (key == K_HASH && len && !dot && n->frac) {
        n->d[len] = '.';
        n->d[len + 1] = 0;
        return NE_TYPED;
    }
    if (!len || key == K_BACK) {
        ne_close(n); /* anything but a digit before the first one ends it */
        return NE_CANCEL;
    }
    if (key == K_MENU) {
        return NE_DONE;
    }
    if (key == K_STAR) {
        n->d[len - 1] = 0; /* delete the last digit, as in every text field */
    }
    return NE_TYPED;
}
