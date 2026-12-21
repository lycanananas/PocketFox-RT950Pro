/* SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
 * SPDX-License-Identifier: GPL-3.0-only */
/* FT4 tones of a message (105 digits), from ft8_lib: ft4gen.py's stand-in for WSJT-X's missing ft4code. */
#include <ft8/encode.h>
#include <ft8/message.h>
#include <stdio.h>

int main(int argc, char **argv)
{
    ftx_message_t m;
    if (argc < 2 || ftx_message_encode(&m, NULL, argv[1]) != FTX_MESSAGE_RC_OK) {
        return 1;
    }
    uint8_t t[105];
    ft4_encode(m.payload, t);
    for (int i = 0; i < 105; i++) {
        putchar('0' + t[i]);
    }
    putchar('\n');
    return 0;
}
