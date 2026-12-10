#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Pack the built image into a .btf file for the stock bootloader.
#   tools/pack.sh            # build/pocketfoxft8-rt950pro.bin -> build/pocketfoxft8-rt950pro.btf
set -e
cd "$(dirname "$0")/.."
python3 tools/pack.py build/pocketfoxft8-rt950pro.bin build/pocketfoxft8-rt950pro.btf
