/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* The keypad text editor: phone letters, the knob, cursor moves, delete, a full field, digit-only fields. */
#include "textedit.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c)                                                                                                   \
    do {                                                                                                           \
        if (!(c)) {                                                                                                \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                    \
            fails++;                                                                                               \
        }                                                                                                          \
    } while (0)

static const char call_set[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/";
static const char digits[] = "0123456789";

/* type keys as a string of digits, each tap `gap` ms after the last; '|' waits past the tap time */
static uint32_t type(tedit_t *t, const char *keys, uint32_t ms, uint32_t gap)
{
    for (; *keys; keys++) {
        if (*keys == '|') {
            ms += TEDIT_TAP_MS;
        } else {
            tedit_digit(t, *keys - '0', ms);
            ms += gap;
        }
    }
    return ms;
}

int main(void)
{
    char s[12] = "";
    tedit_t t;

    /* SQ5FOX by phone letters: S = 7777, Q = 77, 5 = 5555, F = 333, O = 666, X = 99 */
    tedit_start(&t, s, 10, call_set, 99);
    type(&t, "7777|77|5555|333|666|99", 0, 100);
    CHECK(!strcmp(s, "SQ5FOX"));
    CHECK(t.pos == 6);

    /* RIGHT closes a letter, so the same key starts a new one */
    s[0] = 0;
    tedit_start(&t, s, 10, call_set, 0);
    tedit_digit(&t, 2, 0);
    tedit_right(&t);
    tedit_digit(&t, 2, 10);
    CHECK(!strcmp(s, "AA"));

    /* the callsign has no '-' or '.': key 1 gives 1 then / */
    s[0] = 0;
    tedit_start(&t, s, 10, call_set, 0);
    type(&t, "11", 0, 100);
    CHECK(!strcmp(s, "/"));
    type(&t, "|1", 1000, 100);
    CHECK(!strcmp(s, "/1"));

    /* the knob steps the letter under the cursor; LEFT moves back to it */
    strcpy(s, "SQ5FOX");
    tedit_start(&t, s, 10, call_set, 99);
    CHECK(t.pos == 6);
    tedit_left(&t);
    tedit_turn(&t, 1); /* X -> Y */
    CHECK(!strcmp(s, "SQ5FOY"));
    tedit_turn(&t, -2);
    CHECK(!strcmp(s, "SQ5FOW"));
    /* at the end the knob adds a letter: forward from A, back from / */
    tedit_right(&t);
    tedit_turn(&t, 1);
    CHECK(!strcmp(s, "SQ5FOWA"));
    tedit_turn(&t, -2); /* wraps */
    CHECK(!strcmp(s, "SQ5FOW9"));
    tedit_right(&t);
    tedit_turn(&t, -1);
    CHECK(!strcmp(s, "SQ5FOW9/"));
    /* a name with spaces: key 0 is a space first */
    char nm[10] = "";
    tedit_start(&t, nm, 8, " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-/.", 0);
    type(&t, "777|8|0|1", 0, 100);
    CHECK(!strcmp(nm, "RT 1"));
    type(&t, "|11", 2000, 100);
    CHECK(!strcmp(nm, "RT 1-"));

    /* * deletes the letter before the cursor and closes the letter */
    strcpy(s, "SQ5FOX");
    tedit_start(&t, s, 10, call_set, 3);
    tedit_del(&t);
    CHECK(!strcmp(s, "SQFOX"));
    CHECK(t.pos == 2);
    tedit_del(&t);
    tedit_del(&t);
    tedit_del(&t);
    CHECK(!strcmp(s, "FOX"));
    CHECK(t.pos == 0);

    /* a full field: no new letter, the last one is not changed by a repeat of a key that added nothing */
    strcpy(s, "ABCDEFGH");
    tedit_start(&t, s, 8, call_set, 99);
    CHECK(!tedit_digit(&t, 3, 0));
    CHECK(!tedit_digit(&t, 3, 10));
    CHECK(!strcmp(s, "ABCDEFGH"));
    /* but the letter typed last into the full field still takes its next one */
    strcpy(s, "ABCDEFG");
    tedit_start(&t, s, 8, call_set, 99);
    type(&t, "44", 0, 100);
    CHECK(!strcmp(s, "ABCDEFGH"));
    CHECK(!tedit_digit(&t, 5, 300));
    CHECK(!strcmp(s, "ABCDEFGH"));

    /* typing overwrites in the middle */
    strcpy(s, "SQ5FOX");
    tedit_start(&t, s, 10, call_set, 2);
    type(&t, "99999", 0, 100);
    CHECK(!strcmp(s, "SQ9FOX"));
    CHECK(t.pos == 3);

    /* a frequency: digits only, every press a new digit even on the same key */
    strcpy(s, "28074");
    tedit_start(&t, s, 5, digits, 0);
    type(&t, "21074", 0, 100);
    CHECK(!strcmp(s, "21074"));
    type(&t, "1", 600, 100);
    CHECK(!strcmp(s, "21074")); /* full */
    tedit_start(&t, s, 5, digits, 0);
    type(&t, "1122", 0, 100);
    CHECK(!strcmp(s, "11224"));
    CHECK(!tedit_digit(&t, -1, 0) && !tedit_digit(&t, 10, 0));

    /* a locator: no space or '/', so 0 is 0 at once */
    char g[8] = "";
    tedit_start(&t, g, 6, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", 0);
    type(&t, "55|666|0|2222", 0, 100);
    CHECK(!strcmp(g, "KO02"));

    /* a fixed field (a date): * only moves back */
    char dt[16] = "202612211205";
    tedit_start(&t, dt, 12, digits, 12);
    t.fixed = true;
    tedit_del(&t);
    tedit_del(&t);
    CHECK(!strcmp(dt, "202612211205") && t.pos == 10);
    type(&t, "30", 0, 100);
    CHECK(!strcmp(dt, "202612211230") && t.pos == 12);

    if (fails) {
        printf("textedit: %d failed\n", fails);
        return 1;
    }
    printf("textedit: ok\n");
    return 0;
}
