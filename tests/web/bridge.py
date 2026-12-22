#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
# The serial port on stdin / stdout for the web page tests (tests/web): stdin bytes go to the radio, the radio's
# bytes come out on stdout. Usage: bridge.py /dev/ttyUSB0. Needs pyserial.
import sys, threading, serial
p = serial.Serial(sys.argv[1], 115200, timeout=0.05)
def rd():
    while True:
        b = p.read(4096)
        if b:
            sys.stdout.buffer.write(b); sys.stdout.buffer.flush()
threading.Thread(target=rd, daemon=True).start()
while True:
    b = sys.stdin.buffer.read1(4096)
    if not b:
        break
    p.write(b)
