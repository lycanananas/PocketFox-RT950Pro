#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
"""Download the radio's QSO log as an ADIF file over the programming cable (debug console, 115200 8N1).

    tools/getlog.py [port] [out.adi]        # defaults: /dev/ttyUSB0, pocketfox-YYYYMMDD-HHMMSS.adi
"""
import sys
import time

import serial


def main():
    port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyUSB0"
    out = sys.argv[2] if len(sys.argv) > 2 else time.strftime("pocketfox-%Y%m%d-%H%M%S.adi")
    p = serial.Serial(port, 115200, timeout=0.2)
    p.reset_input_buffer()
    p.write(b"log adif\r\n")
    buf = b""
    end = time.time() + 30
    while time.time() < end and b"ADIF end" not in buf:
        buf += p.read(4096)
    text = buf.decode(errors="replace")
    if "ADIF end" not in text or "<EOH>" not in text:
        sys.exit("no ADIF from the radio (wrong port, or old firmware?)")
    a = text.index("ADIF export")
    body = text[a:text.index("ADIF end")]
    # console lines that are not ADIF (decodes printed meanwhile) are dropped
    keep = [l for l in body.splitlines() if l.startswith("ADIF export") or "<EOH>" in l or "<EOR>" in l]
    with open(out, "w") as f:
        f.write("\n".join(keep) + "\n")
    print(f"{sum('<EOR>' in l for l in keep)} QSOs -> {out}")


if __name__ == "__main__":
    main()
