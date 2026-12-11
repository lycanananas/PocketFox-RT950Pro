#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
"""Flash PocketFox into the RT-950 Pro over the programming cable, through the radio's stock bootloader.

    pip install pyserial
    tools/flash.py /dev/ttyUSB0 pocketfox-rt950pro.btf           # or the .bin (packed on the fly)
    tools/flash.py /dev/ttyUSB0 firmware.btf --ssb patch.bin        # offline: the SSB patch from a file
    tools/flash.py /dev/ttyUSB0 firmware.btf --no-ssb               # as it is (the radio won't receive FT8)
    tools/flash.py /dev/ttyUSB0 pocketfox-memtool.btf               # before the original firmware: 96 KB of RAM

The receiver's SSB patch is added on the way (tools/ssbpatch.py): from --ssb, else the cached copy, else a
download from the PU2CLR library. A file that already has the patch is installed as it is.

The radio is asked to restart ("reboot" on the PocketFox console). If it runs other firmware, power-cycle it
while this waits: the bootloader listens for about 200 ms at every power-on. The bootloader itself, the radio's
calibration and the settings / QSO log pages are not touched.

Bootloader protocol: frames AA cmd seq(2, BE) len(2, BE) data crc16(cmd..data, XMODEM, BE) 55; replies are
9 bytes AA cmd 00 result 00 00 crc crc 55, result 06 = OK. Commands: 42 probe, 0A hello, 02 model tag (32 bytes
from file offset 0x3E0), 04 block count (blocks - 1), 03 one 1 KB block (seq = block number), 45 end and restart.
"""
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pack import BLOCK, pack, unpack  # noqa: E402
import ssbpatch  # noqa: E402

PROBE, HELLO, MODEL, COUNT, DATA, END = 0x42, 0x0A, 0x02, 0x04, 0x03, 0x45
OK = 0x06
ERRORS = {0xE1: "bad frame", 0xE2: "block out of order", 0xE3: "flash write failed", 0xE5: "not valid now",
          0xE6: "model tag rejected"}


def crc16(data):
    c = 0
    for x in data:
        c ^= x << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def frame(cmd, seq=0, data=b""):
    body = bytes([cmd]) + struct.pack(">HH", seq, len(data)) + data
    return b"\xAA" + body + struct.pack(">H", crc16(body)) + b"\x55"


def reply(port, timeout):
    buf, end = b"", time.monotonic() + timeout
    while time.monotonic() < end:
        buf += port.read(port.in_waiting or 1)
        while len(buf) >= 9:
            i = buf.find(b"\xAA")
            if i < 0:
                buf = b""
                break
            buf = buf[i:]
            if len(buf) < 9:
                break
            f = buf[:9]
            if f[8] == 0x55 and crc16(f[1:6]) == struct.unpack(">H", f[6:8])[0]:
                return f[1], f[3]
            buf = buf[1:]
    return None


def command(port, cmd, seq=0, data=b"", timeout=2.0):
    for _ in range(3):
        port.reset_input_buffer()
        port.write(frame(cmd, seq, data))
        r = reply(port, timeout)
        if r and r[1] != 0xE1:
            return r[1]
    return None


def main():
    args = sys.argv[1:]
    ssb_src, no_ssb = None, "--no-ssb" in args
    if "--ssb" in args:
        i = args.index("--ssb")
        if i + 1 >= len(args):
            sys.exit(__doc__)
        ssb_src = args.pop(i + 1)
        args.pop(i)
    args = [x for x in args if x != "--no-ssb"]
    if len(args) != 2:
        sys.exit(__doc__)
    port_name, path = args
    try:
        img = ssbpatch.image_of(open(path, "rb").read(), path)
        if b"PocketFox" not in img:
            sys.exit("this file is not PocketFox firmware: refused")
        if b"PocketFox memory tool" in img:
            print("memory tool: sets the processor back to 96 KB of RAM (no SSB patch needed)")
        elif no_ssb:
            print("without the SSB patch: the radio will not receive FT8")
        elif ssb_src or ssbpatch.find(img) is None:
            img = ssbpatch.add(img, ssbpatch.load(ssb_src))
        else:
            print("SSB patch: already in the file")
        data = pack(img)
    except (OSError, ValueError) as e:
        sys.exit(f"flash: {e}")
    blocks = [data[i:i + BLOCK] for i in range(0, len(data), BLOCK)]
    import serial
    with serial.Serial(port_name, 115200, timeout=0.01) as port:
        port.write(b"\r\nreboot\r\n")
        print("waiting for the bootloader (power-cycle the radio if it does not restart)...")
        t0 = time.monotonic()
        while True:
            if time.monotonic() - t0 > 60:
                sys.exit("no answer from the bootloader")
            port.write(frame(PROBE))
            r = reply(port, 0.05)
            if r and r[0] == PROBE:
                break
        time.sleep(0.1)
        for cmd, payload in ((HELLO, b""), (MODEL, data[0x3E0:0x400]), (COUNT, struct.pack(">H", max(len(blocks) - 1, 1)))):
            r = command(port, cmd, 0, payload)
            if r != OK:
                sys.exit(f"command {cmd:02X}: {ERRORS.get(r, 'no reply')}")
        for i, b in enumerate(blocks):
            r = command(port, DATA, i, b, 3.0)
            if r != OK:
                sys.exit(f"\nblock {i}: {ERRORS.get(r, 'no reply')}; the radio stays in the bootloader: run this again")
            print(f"\r{(i + 1) * 100 // len(blocks):3d}%", end="", flush=True)
        r = command(port, END)
        print(f"\ndone in {time.monotonic() - t0:.0f} s; the radio restarts" + ("" if r == OK else " (no reply to end)"))


if __name__ == "__main__":
    main()
