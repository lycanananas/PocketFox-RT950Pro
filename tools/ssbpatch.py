#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
"""The receiver's SSB patch: get it and add it to a firmware file. PocketFoxFT8 needs it to receive FT8.

The patch (Silicon Labs' SSB patch for the Si4732, published by V. Afonkin, part of the PU2CLR SI4735 library) is
not part of this repository or of a release. tools/flash.py and the Install page add it while installing; this
tool does the same by hand, and gets the patch for installing offline.

    tools/ssbpatch.py fetch [patch.bin]          # download from PU2CLR (pinned, SHA-256 checked) into the cache,
                                                 # and optionally to a file to carry to an offline computer
    tools/ssbpatch.py add in.btf out.btf [SRC]   # firmware file with the patch added (.btf or .bin in)
    tools/ssbpatch.py check file.btf             # is the patch in it?

SRC (also tools/flash.py --ssb SRC): a saved patch (.bin), or PU2CLR's patch_init.h. Without SRC: the cached copy,
else a download from PU2CLR. The cache is ~/.cache/pocketfox (or $XDG_CACHE_HOME/pocketfox).

Where it goes: a 64-byte header ("PFXSSB01", length, CRC-32, SHA-256) and the patch at the first 1 KB boundary
after the program (src/ssbpatch.h). The firmware reads it from there; nothing else in the radio changes.
"""
import hashlib
import os
import re
import struct
import sys
import urllib.request
import zlib
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pack import BLOCK, LIMIT, pack, unpack  # noqa: E402

PU2CLR_COMMIT = "123eccc730dc03c0ccc28526cbea6e305da7d2fc"  # the patch PocketFoxFT8 is tested with; docs/js/radio.js too
PU2CLR_URL = f"https://raw.githubusercontent.com/pu2clr/SI4735/{PU2CLR_COMMIT}/src/patch_init.h"
TESTED_SHA256 = "5025288c6ded209db75625307f8fa1c88cacd0fae214a0d0b905a8934b926093"  # 8840 bytes, 1105 records
MAGIC = b"PFXSSB01"
HEADER = 64


def cache_file():
    base = Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache")
    return base / "pocketfox" / f"ssb-patch-{TESTED_SHA256[:12]}.bin"


def check_records(patch):
    """Raise ValueError unless this looks like an Si473x patch: whole 8-byte records, 0x15 first, 0x15/0x16 only."""
    if len(patch) % 8 or not 500 * 8 <= len(patch) <= 16 * 1024:
        raise ValueError(f"{len(patch)} bytes is not a patch size")
    if patch[0] != 0x15 or any(patch[i] not in (0x15, 0x16) for i in range(0, len(patch), 8)):
        raise ValueError("not Si473x patch records")
    return patch


def from_header(text):
    """The patch bytes from PU2CLR's patch_init.h."""
    m = re.search(r"ssb_patch_content\s*\[\s*\]\s*=\s*\{(.*?)\}\s*;", text, re.S)
    if not m:
        raise ValueError("ssb_patch_content not found")
    return check_records(bytes(int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]{1,2})", m.group(1))))


def load(src=None, quiet=False):
    """The patch: from SRC (file), else the cache, else a download. Says so when it is not the tested one."""
    say = (lambda *a: None) if quiet else print
    if src:
        data = Path(src).read_bytes()
        patch = from_header(data.decode(errors="replace")) if b"ssb_patch_content" in data else check_records(data)
        where = src
    else:
        c = cache_file()
        if c.exists() and hashlib.sha256(c.read_bytes()).hexdigest() == TESTED_SHA256:
            patch, where = c.read_bytes(), f"{c} (cached)"
        else:
            say(f"downloading the SSB patch from {PU2CLR_URL}")
            with urllib.request.urlopen(PU2CLR_URL, timeout=30) as r:
                patch = from_header(r.read().decode(errors="replace"))
            if hashlib.sha256(patch).hexdigest() != TESTED_SHA256:
                raise ValueError("the downloaded patch does not match its checksum")
            c.parent.mkdir(parents=True, exist_ok=True)
            c.write_bytes(patch)
            where = "PU2CLR library (saved in the cache)"
    sha = hashlib.sha256(patch).hexdigest()
    say(f"SSB patch: {len(patch)} bytes from {where}" +
        ("" if sha == TESTED_SHA256 else f"\n  warning: SHA-256 {sha} is not the patch PocketFoxFT8 was tested with"))
    return patch


def bundle(patch):
    h = MAGIC + struct.pack("<II", len(patch), zlib.crc32(patch)) + hashlib.sha256(patch).digest()
    return h + bytes(HEADER - len(h)) + patch


def find(img):
    """Offset of a whole patch bundle in an image (at a 1 KB boundary), or None. Length and CRC are checked: the
    program itself holds the magic text, and it can land on a 1 KB boundary."""
    for off in range(2 * BLOCK, len(img) - HEADER + 1, BLOCK):
        if img[off:off + 8] != MAGIC:
            continue
        n, crc = struct.unpack_from("<II", img, off + 8)
        p = img[off + HEADER:off + HEADER + n]
        if n % 8 == 0 and 500 * 8 <= n <= 16 * 1024 and len(p) == n and zlib.crc32(p) == crc:
            return off
    return None


def add(img, patch):
    """The image with the patch after the program (an old patch replaced)."""
    off = find(img)
    if off is not None:
        img = img[:off]
    img = img + b"\xFF" * (-len(img) % BLOCK) + bundle(patch)
    if len(img) > LIMIT:
        raise ValueError("image with the patch is too big")
    return img


def image_of(data, name):
    return unpack(data) if name.lower().endswith(".btf") else data


def main():
    a = sys.argv[1:]
    try:
        if a[:1] == ["fetch"] and len(a) <= 2:
            patch = load()
            if len(a) == 2:
                Path(a[1]).write_bytes(patch)
                print(f"{a[1]}: copy it with the firmware file; then: tools/flash.py <port> <firmware> --ssb {a[1]}")
        elif a[:1] == ["add"] and len(a) in (3, 4):
            img = image_of(Path(a[1]).read_bytes(), a[1])
            out = pack(add(img, load(a[3] if len(a) == 4 else None)))
            Path(a[2]).write_bytes(out)
            print(f"{a[2]}: {len(out)} bytes, with the SSB patch")
        elif a[:1] == ["check"] and len(a) == 2:
            img = image_of(Path(a[1]).read_bytes(), a[1])
            off = find(img)
            if off is None:
                sys.exit(f"{a[1]}: no SSB patch")
            n, crc = struct.unpack_from("<II", img, off + 8)
            p = img[off + HEADER:off + HEADER + n]
            ok = zlib.crc32(p) == crc
            sha = hashlib.sha256(p).hexdigest()
            print(f"{a[1]}: SSB patch {n} bytes, CRC {'OK' if ok else 'BAD'}" +
                  (", the tested one" if sha == TESTED_SHA256 else f", SHA-256 {sha}"))
            sys.exit(0 if ok else 1)
        else:
            sys.exit(__doc__)
    except (OSError, ValueError) as e:
        sys.exit(f"ssbpatch: {e}")


if __name__ == "__main__":
    main()
