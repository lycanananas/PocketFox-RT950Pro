#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Host tests (no radio): build and run each tests/<name>_test.c against src/*/<name>.c with gcc.
set -e
cd "$(dirname "$0")/.."
mkdir -p build-sim/tests
for t in tests/*_test.c; do
    n=$(basename "$t" _test.c)
    src=$(ls src/*/"$n.c")
    gcc -std=gnu11 -O1 -Wall -Wextra -Wshadow -Werror -I"$(dirname "$src")" "$t" "$src" -o "build-sim/tests/$n"
    "build-sim/tests/$n"
done
