#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Host tests (no radio): build and run each tests/<name>_test.c against src/*/<name>.c with gcc, with the address
# and undefined-behaviour sanitizers.
# A test of another unit names it in " * run.sh: unit <file>".
# A test that needs more names it in a line " * run.sh: deps <files>" (FT8LIB: ft8_lib, ../ref or .deps): those
# build with warnings off (others' code), the test and its unit with -Werror. Such tests see tests/host first
# (FreeRTOS, clock and ADC stand-ins) and every src/ folder.
set -e
# firmware objects (tasks, mutexes) live for good: no leak report
export ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=0}
fail=0
cd "$(dirname "$0")/.."
FT8LIB=${FT8LIB:-$( [ -d ../ref/ft8_lib ] && echo ../ref/ft8_lib || echo .deps/ft8_lib )}
mkdir -p build-sim/tests/gen
# app.h wants the generated version.h: a fixed one here
printf '#define FW_VERSION "test"\n#define FW_VERSION_BASE "test"\n' > build-sim/tests/gen/version.h
# address and undefined-behaviour checks on everything built here (SAN= turns them off)
SAN=${SAN--fsanitize=address,undefined -fno-sanitize-recover=undefined}
# stringop-truncation: strncpy cutting to the field on purpose (the ARM build, which rules, does not warn)
STRICT="-std=gnu11 -O1 -Wall -Wextra -Wshadow -Werror -Wno-stringop-truncation $SAN"
for t in tests/*_test.c; do
    n=$(basename "$t" _test.c)
    src=$(sed -n 's|^ \* run.sh: unit \(.*\)$|\1|p' "$t")
    [ -n "$src" ] || src=$(ls src/*/"$n.c" src/*/*/"$n.c" 2>/dev/null | head -1)
    deps=$(sed -n 's|^ \* run.sh: deps \(.*\)$|\1|p' "$t" | sed "s|FT8LIB|$FT8LIB|g")
    if [ -z "$deps" ]; then
        gcc $STRICT -I"$(dirname "$src")" "$t" "$src" -lm -o "build-sim/tests/$n"
    else
        inc="-Itests/host -Itests/host/freertos -Ibuild-sim/tests/gen -I$FT8LIB"
        for d in src/*/ src/*/*/; do inc="$inc -I$d"; done
        o=build-sim/tests/$n.o
        mkdir -p "$o"
        objs=""
        for d in $deps; do
            b=$o/$(echo "$d" | tr '/.' '__').o
            gcc -std=gnu11 -O2 -w $SAN $inc -c "$d" -o "$b"
            objs="$objs $b"
        done
        gcc $STRICT -O2 $inc "$t" "$src" $objs -lm -pthread -o "build-sim/tests/$n"
    fi
    "build-sim/tests/$n" || fail=1 # the others still run
done
exit $fail
