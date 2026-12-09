#!/bin/sh
# Pack the built image into a .btf file for the stock bootloader.
#   tools/pack.sh            # build/pocketfoxft8-rt950pro.bin -> build/pocketfoxft8-rt950pro.btf
set -e
cd "$(dirname "$0")/.."
python3 tools/pack.py build/pocketfoxft8-rt950pro.bin build/pocketfoxft8-rt950pro.btf
