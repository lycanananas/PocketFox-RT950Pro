#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Host tests (no radio): build and run each tests/*_test.c with gcc.
set -e
cd "$(dirname "$0")/.."
mkdir -p build-sim/tests
gcc -std=gnu11 -O1 -Wall -Wextra -Wshadow -Werror -Isrc/radio tests/bandplan_test.c src/radio/bandplan.c -o build-sim/tests/bandplan
build-sim/tests/bandplan
