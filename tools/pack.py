#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
"""Pack a firmware image (.bin, linked at 0x08003000) into a .btf file for the radio's stock bootloader.

    tools/pack.py build/pocketfox-rt950pro.bin build/pocketfox-rt950pro.btf

The .btf layout the bootloader takes: the image's first 1 KB, a 1 KB key block, then the rest of the image. With an
all-zero key the bootloader's descrambling changes nothing, so the image goes in as it is. The file is padded with
0xFF to whole 1 KB blocks. The bootloader checks the model tag "RT-950      " at image offset 0x3E0 (and, at every
power-on, at 0x7E0).
"""
import sys

BLOCK = 0x400
TAG = b"RT-950      "
LIMIT = 946 * 1024  # the program must stay below 0x080EF800 (the RAM size counter sector, then 0x080F0000)


def pack(img: bytes) -> bytes:
    if img[0x3E0:0x3EC] != TAG or img[0x7E0:0x7EC] != TAG:
        raise ValueError("model tag 'RT-950      ' missing at 0x3E0 / 0x7E0: not an RT-950 Pro image")
    if len(img) > LIMIT:
        raise ValueError(f"image is {len(img)} bytes, over {LIMIT}")
    raw = img[:BLOCK] + bytes(BLOCK) + img[BLOCK:]
    return raw + b"\xFF" * (-len(raw) % BLOCK)


def unpack(btf: bytes) -> bytes:
    """The image inside a .btf made by pack() (all-zero key block), with its 0xFF padding."""
    if len(btf) % BLOCK or len(btf) < 3 * BLOCK or btf[BLOCK:2 * BLOCK] != bytes(BLOCK):
        raise ValueError("not a PocketFox .btf (it must have an all-zero key block)")
    return btf[:BLOCK] + btf[2 * BLOCK:]


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    img = open(sys.argv[1], "rb").read()
    out = pack(img)
    open(sys.argv[2], "wb").write(out)
    print(f"{sys.argv[2]}: {len(out)} bytes, {len(out) // BLOCK} blocks")


if __name__ == "__main__":
    main()
