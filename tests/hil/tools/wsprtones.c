/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* WSPR channel symbols of a message (162 digits 0-3), from PocketFox's wsprcode.c (checked with WSJT-X's wsprd). */
#include "wsprcode.h"
#include <stdio.h>

int main(int argc, char **argv)
{
    uint8_t s[WSPR_SYMBOLS];
    if (argc < 2 || !wspr_encode(argv[1], s)) {
        return 1;
    }
    for (int i = 0; i < WSPR_SYMBOLS; i++) {
        putchar('0' + s[i]);
    }
    putchar('\n');
    return 0;
}
