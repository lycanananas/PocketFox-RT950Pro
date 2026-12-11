#!/bin/sh
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# Pack the built image into a .btf file for the stock bootloader.
#   tools/pack.sh            # build/pocketfox-rt950pro.bin -> .btf, build/pocketfox-memtool.bin -> .btf
set -e
cd "$(dirname "$0")/.."
python3 tools/pack.py build/pocketfox-rt950pro.bin build/pocketfox-rt950pro.btf
python3 tools/pack.py build/pocketfox-memtool.bin build/pocketfox-memtool.btf
