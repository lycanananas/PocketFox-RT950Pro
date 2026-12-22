/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The settings that are a choice from a list, described once: the values allowed (in the menu's order), their
 * console names and the default. The settings page's check at start (an unknown value: the default), the console's
 * `set` and the menu's steps all go by this table, so their ranges cannot drift apart. What each choice does when it
 * changes (QSO parity, backlight) stays with the caller. Free-form settings (callsign, locator, frequencies, TX
 * audio, CW pitch, filter and speed) keep their own checks. Tested: tests/setdesc_test.c. */
#ifndef SETDESC_H
#define SETDESC_H
#include <stdbool.h>
#include <stdint.h>

#define SD_MAX 7 /* values one setting has at most */

typedef struct {
    const char *key;     /* the console's name (set / get) */
    uint16_t off;        /* the uint8_t field in settings_t (offsetof) */
    uint8_t n;           /* values allowed */
    uint8_t def;         /* the default (settings_defaults; an unknown value read at start) */
    bool names_only;     /* the console takes only the names (they are numbers themselves), not a stored value */
    uint8_t val[SD_MAX]; /* the values allowed, in the menu's order */
    const char *names;   /* their console names in that order, space-separated; '|' adds another name */
} setdesc_t;

const setdesc_t *setdesc_find(const char *key); /* NULL: not a choice setting */
const setdesc_t *setdesc_at(int i);             /* the table, NULL past its end */
uint8_t setdesc_get(const setdesc_t *d);        /* the value in cfg */
int setdesc_pos(const setdesc_t *d);            /* its place in val[] (an unknown value: the default's) */
void setdesc_step(const setdesc_t *d, int dir); /* the menu: the next / previous value, round */
/* The console: a name, or (unless names_only) a stored value that is allowed; false: neither, cfg unchanged. */
bool setdesc_parse(const setdesc_t *d, const char *v);
void setdesc_usage(const setdesc_t *d, char *b, int n); /* "<key> name|name|..." for an error line */
void setdesc_defaults(void);                    /* every choice setting to its default */
void setdesc_mend(void);                        /* every unknown value to its default (settings read at start) */

#endif
