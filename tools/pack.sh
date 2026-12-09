#!/bin/sh
# Pack the built image into a .btf file for the stock bootloader (ref/ferrite/tools/btf.py, used in place).
#   tools/pack.sh            # build/pocketfoxft8-rt950pro.bin -> build/pocketfoxft8-rt950pro.btf
set -e
cd "$(dirname "$0")/.."
BTF=../ref/ferrite/tools/btf.py
dir=build; img=pocketfoxft8-rt950pro
python3 "$BTF" pack "$dir/$img.bin" "$dir/$img.btf"
python3 "$BTF" info "$dir/$img.btf"
