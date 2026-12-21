# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
"""FT8 slots for the HackRF (HIL): 10 stations, GFSK as WSJT-X sends them, in band-limited noise; complex baseband
2.4 MS/s int8, USB on DIAL (the HackRF tunes DIAL - SHIFT). Deterministic from a seed: the same slot every run.

    python3 ft8gen.py 3 /tmp/slot3.cs8     # writes the slot, prints its messages as JSON

Levels: 3 stations at +12 dB, 4 at 0 dB, 3 at -12 dB over the noise in 2500 Hz (as txrx/txw.py mode 99, the 0.9.5
and 0.9.6 runs), 0.3-0.7 s into the slot, 550-2600 Hz.
"""
import json
import os
import pathlib
import random
import re
import subprocess
import sys
from math import erf, log, pi, sqrt

import numpy as np
from scipy.signal import resample_poly

FA = 12000              # audio rate of the model
FS = 2_400_000          # HackRF rate
SHIFT = 100_000         # HackRF tuned DIAL - SHIFT (away from its DC spike)
PFX = ["SP", "SQ", "DL", "DK", "G", "M", "F", "EA", "I", "OK", "OM", "HA", "YO", "LZ", "UR", "ES", "YL", "LY", "OH",
       "SM", "LA", "OZ", "PA", "ON", "K", "W", "N", "VE", "JA", "VK", "ZL", "PY", "LU", "ZS", "9A", "S5"]


HERE = pathlib.Path(__file__).resolve().parent
# the helpers tests/hil/tools.sh builds: $HIL_WORK/tools (hil.py sets HIL_WORK from --work)
TOOLS = pathlib.Path(os.environ.get("HIL_WORK", HERE.parent.parent / "build-hil")) / "tools"


def tones4(msg):
    """FT4's 105 tones (tools/ft4tones, built from ft8_lib: WSJT-X has no ft4code)"""
    s = subprocess.run([str(TOOLS / "ft4tones"), msg], capture_output=True, text=True, check=True).stdout
    assert len(s.strip()) == 105, (msg, s)
    return [int(c) for c in s.strip()]


def gfsk4(sym, f0, fs=FA):
    """FT4: 48 ms symbols, BT 1, 20.83 Hz, the first and last symbol ramped (as WSJT-X)"""
    nsps = int(0.048 * fs)
    k = pi * sqrt(2 / log(2)) * 1.0
    t = (np.arange(3 * nsps) + 0.5) / nsps - 1.5
    pulse = 0.5 * (np.vectorize(erf)(k * (t + 0.5)) - np.vectorize(erf)(k * (t - 0.5)))
    d = np.zeros((len(sym) + 2) * nsps)
    s = [sym[0]] + list(sym) + [sym[-1]]
    for i, v in enumerate(s):
        a = (i - 1) * nsps
        lo, hi = max(a, 0), min(a + 3 * nsps, len(d))
        d[lo:hi] += v * pulse[lo - a:hi - a]
    d = d[nsps:nsps + len(sym) * nsps]
    ph = 2 * pi * np.cumsum(f0 + fs / nsps * d) / fs
    x = np.exp(1j * ph)
    w = np.ones(len(x))
    w[:nsps] = 0.5 * (1 - np.cos(pi * np.arange(nsps) / nsps))
    w[-nsps:] = w[:nsps][::-1]
    return x * w


def tones(msg):
    out = subprocess.run(["ft8code", msg], capture_output=True, text=True, check=True).stdout.splitlines()
    s = re.sub(r"\D", "", out[-1])
    assert len(s) == 79, (msg, s)
    return [int(c) for c in s]


_pulse = {}


def gfsk(sym, f0, fs=FA, bt=2.0):
    nsps = int(0.16 * fs)
    if nsps not in _pulse:
        k = pi * sqrt(2 / log(2)) * bt
        t = (np.arange(3 * nsps) + 0.5) / nsps - 1.5
        _pulse[nsps] = 0.5 * (np.vectorize(erf)(k * (t + 0.5)) - np.vectorize(erf)(k * (t - 0.5)))
    pulse = _pulse[nsps]
    d = np.zeros((len(sym) + 2) * nsps)
    s = [sym[0]] + list(sym) + [sym[-1]]
    for i, v in enumerate(s):
        a = (i - 1) * nsps
        lo, hi = max(a, 0), min(a + 3 * nsps, len(d))
        d[lo:hi] += v * pulse[lo - a:hi - a]
    d = d[nsps:nsps + len(sym) * nsps]
    ph = 2 * pi * np.cumsum(f0 + 6.25 * d) / fs
    x = np.exp(1j * ph)
    r = nsps // 8
    w = np.ones(len(x))
    w[:r] = np.sin(np.linspace(0, pi / 2, r)) ** 2
    w[-r:] = w[:r][::-1]
    return x * w


def messages(seed):
    rnd = random.Random(seed)
    used = set()

    def call():
        while True:
            c = rnd.choice(PFX) + str(rnd.randint(0, 9)) + "".join(rnd.choice("ABCDEFGHIJKLMNOPQRSTUVWXYZ")
                                                                for _ in range(rnd.randint(2, 3)))
            if c not in used:
                used.add(c)
                return c

    def grid():
        return rnd.choice("ABCDEFGHIJKLMNOPQR") + rnd.choice("ABCDEFGHIJKLMNOPQR") + f"{rnd.randint(0, 99):02d}"

    C = [call() for _ in range(20)]
    out = []
    for i in range(10):
        out.append(rnd.choice([f"CQ {C[i]} {grid()}", f"{C[i]} {C[i + 10]} {grid()}",
                               f"{C[i]} {C[i + 10]} {rnd.randint(-24, 10):+03d}", f"{C[i]} {C[i + 10]} RR73"]))
    return out


def slot(seed, path, given=None, ft4=False):
    """Writes the slot (14 s; FT4 7 s) to path; returns [{msg, hz, db, dt}]. given: [(msg, hz, db)] instead of the
    10 stations made from the seed. FT4: 8 stations 300 Hz apart, +12 / 0 / -8 dB, DT 0.3-0.7 s."""
    rng = np.random.default_rng(seed)
    if given:
        msgs, freqs, snr = [g[0] for g in given], [g[1] for g in given], [g[2] for g in given]
    elif ft4:
        msgs = messages(seed)[:8]
        freqs = [int(500 + 300 * i + rng.uniform(-30, 30)) for i in range(8)]
        snr = list(rng.permutation([12, 12, 0, 0, 0, 0, -8, -8]))
    else:
        msgs = messages(seed)
        freqs = [int(550 + 228 * i + rng.uniform(-20, 20)) for i in range(10)]
        snr = list(rng.permutation([12, 12, 12, 0, 0, 0, 0, -12, -12, -12]))
    n = int((7.0 if ft4 else 14.0) * FA)
    Z = np.fft.fft(rng.normal(size=n) + 1j * rng.normal(size=n))
    fr = np.fft.fftfreq(n, 1 / FA)
    Z[(fr < 0) | (fr > 4000)] = 0
    noise = np.fft.ifft(Z)
    a = noise.copy()
    sigs = []
    for m, f0, sn in zip(msgs, freqs, snr):
        A = np.sqrt(10 ** (sn / 10) * np.mean(np.abs(noise) ** 2) / 4000 * 2500)
        dt = rng.uniform(0.3, 0.7)
        x = (gfsk4(tones4(m), f0) if ft4 else gfsk(tones(m), f0)) * A * np.exp(1j * rng.uniform(0, 2 * pi))
        s = int(dt * FA)
        a[s:s + len(x)] += x
        sigs.append(dict(msg=m, hz=f0, db=int(sn), dt=round(dt - 0.5, 2)))
    a *= 30 / np.sqrt(np.mean(np.abs(a) ** 2))
    y = resample_poly(a, FS // FA, 1)
    y *= np.exp(2j * pi * SHIFT * np.arange(len(y)) / FS)
    iq = np.empty(2 * len(y), np.int8)
    iq[0::2] = np.clip(np.round(y.real), -127, 127)
    iq[1::2] = np.clip(np.round(y.imag), -127, 127)
    iq.tofile(path)
    return sigs


if __name__ == "__main__":
    print(json.dumps(slot(int(sys.argv[1]), sys.argv[2], ft4=len(sys.argv) > 3 and sys.argv[3] == "ft4"), indent=1))
