#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# The HIL signal generators' helpers, built into $HIL_WORK/tools (default build-hil/tools):
#   ft4tones  FT4 tones of a message (ft8_lib: WSJT-X has no ft4code)
#   wsprtones WSPR symbols of a message (PocketFox's wsprcode.c, checked with WSJT-X's wsprd)
set -e
cd "$(dirname "$0")/../.."
FT8LIB=${FT8LIB:-$( [ -d ../ref/ft8_lib ] && echo ../ref/ft8_lib || echo .deps/ft8_lib )}
OUT=${HIL_WORK:-build-hil}/tools
mkdir -p "$OUT"
gcc -O2 -w -I"$FT8LIB" -o "$OUT/ft4tones" tests/hil/tools/ft4tones.c "$FT8LIB"/ft8/encode.c "$FT8LIB"/ft8/message.c \
    "$FT8LIB"/ft8/text.c "$FT8LIB"/ft8/constants.c "$FT8LIB"/ft8/crc.c -lm
gcc -O2 -Isrc/apps/wspr -o "$OUT/wsprtones" tests/hil/tools/wsprtones.c src/apps/wspr/wsprcode.c -lm
echo "$OUT: ft4tones wsprtones"
