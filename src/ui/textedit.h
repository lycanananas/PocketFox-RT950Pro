/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* One way to type text on the keypad, for every text field (callsign, locator, frequency, memory name):
 *  - 0-9: letters as on a phone; the same key again within TEDIT_TAP_MS takes the key's next letter
 *  - knob / UP / DOWN: the letter under the cursor steps through the field's characters
 *  - LEFT / RIGHT: move the cursor; *: delete the letter before the cursor
 * A key's letters are only those the field allows (a frequency takes digits only). Typing overwrites the letter under
 * the cursor and moves on. OK and BACK belong to the caller. */
#ifndef PF_TEXTEDIT_H
#define PF_TEXTEDIT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TEDIT_TAP_MS 1000u

typedef struct {
    char *s;          /* the text, NUL-terminated, at most cap characters */
    const char *set;  /* the characters allowed (a space only where it means something) */
    uint8_t cap;
    uint8_t pos;      /* cursor: 0..cap (cap: after a full field) */
    int8_t tap_key;   /* the key whose letter is still open, -1 none */
    uint8_t tap_n;    /* that letter's index in the key's letters */
    uint32_t tap_ms;  /* when it was pressed */
    bool fixed;       /* a fixed layout (a date): * moves back instead of deleting; set after tedit_start */
} tedit_t;

/* Start editing s (cap characters at most; a longer s is cut) with the cursor at pos (clamped to the text's end). */
void tedit_start(tedit_t *t, char *s, size_t cap, const char *set, size_t pos);
/* Digit key k (0-9) at now_ms; false when the key has no letter allowed here or the field is full. */
bool tedit_digit(tedit_t *t, int k, uint32_t now_ms);
/* Step the letter under the cursor by d through the field's characters. */
void tedit_turn(tedit_t *t, int d);
void tedit_left(tedit_t *t);
void tedit_right(tedit_t *t);
/* Delete the letter before the cursor (backspace); in a fixed field only move back. */
void tedit_del(tedit_t *t);

#endif
