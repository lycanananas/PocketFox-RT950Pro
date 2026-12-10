#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
"""Back up the radio's factory data (SPI flash, read only) over the programming cable. Needs PocketFoxFT8 running.

    tools/backup.py [port]              # calibration area, 4 KB at 0xF000, a few seconds
    tools/backup.py [port] --all        # the whole 4 MB SPI flash, about 9 minutes
    tools/backup.py [port] ADDR LEN     # any range, e.g. 0xF000 0x1000

Writes rt950pro-<name>-<time>.bin and a .txt with its CRC-32 and SHA-256. The radio's `sfread` command checks the
data with a CRC-32 that this tool verifies; the SPI flash driver in the firmware has no write command.
"""
import base64
import hashlib
import sys
import time
import zlib

import serial


def sfread(p, addr, length):
    p.reset_input_buffer()
    p.write(f"sfread {addr} {length}\r\n".encode())
    out = bytearray()
    crc_line = None
    buf = b""
    last = time.time()
    t0 = time.time()
    while True:
        chunk = p.read(4096)
        if chunk:
            last = time.time()
            buf += chunk
        elif time.time() - last > 5:
            sys.exit("\nthe radio stopped answering (wrong port, or not running PocketFoxFT8?)")
        *lines, buf = buf.split(b"\n")
        for raw in lines:
            line = raw.decode(errors="replace").strip()
            if line.startswith("F "):
                _, a, b64 = line.split(" ")
                if int(a, 16) - addr != len(out):
                    sys.exit(f"\ndata out of order at 0x{a}")
                out += base64.b64decode(b64)
                s = time.time() - t0
                x = len(out) / length
                print(f"\r{x * 100:5.1f} %  about {s / x - s:4.0f} s left", end="", flush=True)
            elif line.startswith("crc32 "):
                crc_line = line
            elif line.startswith("ERR"):
                sys.exit("\n" + line)
            elif line == "OK":
                print()
                if len(out) != length or not crc_line:
                    sys.exit("incomplete read")
                want = int(crc_line.split()[1], 16)
                if zlib.crc32(out) != want:
                    sys.exit("CRC mismatch: the cable dropped data, try again")
                return bytes(out)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    port = args.pop(0) if args and not args[0][:1].isdigit() else "/dev/ttyUSB0"
    if "--all" in sys.argv:
        addr, length, name = 0, 4 * 1024 * 1024, "spiflash-full"
    elif len(args) == 2:
        addr, length = int(args[0], 0), int(args[1], 0)
        name = f"spiflash-0x{addr:X}-0x{length:X}"
    else:
        addr, length, name = 0xF000, 0x1000, "calibration-0xF000"
    p = serial.Serial(port, 115200, timeout=0.2)
    p.reset_input_buffer()
    p.write(b"get\r\n")
    time.sleep(0.5)
    fw = next((l.split("=", 1)[1] for l in p.read(8192).decode(errors="replace").splitlines()
               if l.startswith("fw=")), "?")
    data = sfread(p, addr, length)
    base = f"rt950pro-{name}-{time.strftime('%Y%m%dT%H%M%S')}"
    with open(base + ".bin", "wb") as f:
        f.write(data)
    crc = f"{zlib.crc32(data):08x}"
    with open(base + ".txt", "w") as f:
        f.write(f"{base}.bin\nSPI flash 0x{addr:x}, {length} bytes\ncrc32 {crc}\n"
                f"sha256 {hashlib.sha256(data).hexdigest()}\nfirmware {fw}\n"
                f"read {time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())}\n")
    print(f"{base}.bin: {length} bytes, CRC-32 {crc}. Keep it somewhere safe.")


if __name__ == "__main__":
    main()
