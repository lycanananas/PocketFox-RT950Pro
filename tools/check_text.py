#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
"""Check that the messages the radio shows fit its 30-column screen.

Reads the C sources and measures every fixed message that reaches a screen row: toasts, the radio's state notes,
the TX gate's refusals (with the longest "<who>: " in front), the TX key errors, the CW and FM errors and the
settings menu's hints. A message with a printf format (%) is measured with its fixed part only. Exit 1 when one is
too long. CI and tests/run.sh run it.
"""
import pathlib
import re
import sys

COLS = 30
SRC = pathlib.Path(__file__).resolve().parent.parent / "src"
LIT = r'"((?:[^"\\]|\\.)*)"'


def strings(text, call):
    """The string literals passed as the last argument of call(... "text")."""
    return re.findall(r"\b" + call + r"\s*\([^;]*?" + LIT + r"\s*\)", text)


def fixed(s):
    return re.sub(r"%[-+ #0-9.]*[a-z]", "", s.replace('\\"', '"'))


def main():
    bad = []
    files = {p: p.read_text() for p in SRC.rglob("*.c")}

    def need(p, s, room, why):
        t = fixed(s)
        if len(t) > room:
            bad.append(f"{p.relative_to(SRC.parent)}: {len(t)} > {room} ({why}): \"{s}\"")

    # who names the gate's refusals start with: radio_tx_t t = {"Tune", ...}
    who = max((len(w) for t in files.values() for w in re.findall(r"radio_tx_t\s+\w+\s*=\s*\{" + LIT, t)), default=0)
    for p, t in files.items():
        for s in strings(t, "toast"):
            need(p, s, COLS - 1, "toast, after its space")
        for s in re.findall(r"radio_set_state\s*\(\s*RS_\w+\s*,\s*" + LIT, t):
            need(p, s, COLS - 1, "radio state note")
        for s in re.findall(r"tx_refuse\s*\(\s*\w+\s*,\s*" + LIT, t):
            need(p, s, COLS - 1 - who - 2, "TX gate refusal after '<who>: '")
        for s in re.findall(r"\b(?:cw_err|err|why)\s*=\s*" + LIT, t):
            need(p, s, COLS - 1, "error shown on a row")
        if p.name == "fmvfo.c":
            for s in re.findall(r"return\s+" + LIT, t):
                need(p, s, COLS - 1, "FM refusal")
        if p.name == "txleak.c":
            body = re.search(r"txleak_strerror\s*\([^)]*\)\s*\{(.*?)\n\}", t, re.S)
            for s in re.findall(r"return\s+" + LIT, body.group(1) if body else ""):
                need(p, s, COLS - 1, "TX key error")
        hints = re.search(r"menu_hints\[[^]]*\]\s*=\s*\{(.*?)\};", t, re.S)
        for s in re.findall(LIT, hints.group(1) if hints else ""):
            need(p, s, COLS, "menu hint")
    for b in bad:
        print(b)
    print(f"check_text: {len(bad)} too long" if bad else "check_text: ok")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
