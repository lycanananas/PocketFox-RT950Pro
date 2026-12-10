#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Fetch the libraries the build needs, each at the exact commit the firmware is built and tested with.
#   tools/fetch_deps.sh [dir]        # default ../ref (the build's default REF_DIR); CI uses .deps
# Then: cmake -B build -DREF_DIR=<dir>. The same list is used by CI, so local and CI builds match.
set -e
dir=${1:-$(dirname "$0")/../../ref}
mkdir -p "$dir"

fetch() { # name url commit
    if [ "$(git -C "$dir/$1" rev-parse HEAD 2>/dev/null)" = "$3" ]; then
        echo "$1: $3 (already there)"
        return
    fi
    if [ -d "$dir/$1/.git" ]; then
        git -C "$dir/$1" fetch -q --depth 1 origin "$3"
    else
        git init -q "$dir/$1"
        git -C "$dir/$1" remote add origin "$2"
        git -C "$dir/$1" fetch -q --depth 1 origin "$3"
    fi
    git -C "$dir/$1" -c advice.detachedHead=false checkout -q FETCH_HEAD
    echo "$1: $3"
}

# name                            url                                                            commit
fetch AT32F403A_407_Firmware_Library https://github.com/ArteryTek/AT32F403A_407_Firmware_Library.git ff2e35beda7d96421754dc7c990cc53cd9e50fc9 # v2.2.3
fetch FreeRTOS-Kernel                https://github.com/FreeRTOS/FreeRTOS-Kernel.git                c47de1b5fa835d94dca33d393ff0cd9a24fa4945
fetch ft8_lib                        https://github.com/kgoba/ft8_lib.git                           9fec6ca39886edbf96f4f5e71edc76da5074e871
# Only for the receiver's SSB patch (tools/gen_ssb_patch.py), which is not part of this repository.
fetch pu2clr-SI4735                  https://github.com/pu2clr/SI4735.git                           123eccc730dc03c0ccc28526cbea6e305da7d2fc
