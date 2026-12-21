# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
"""WSPR periods for the HackRF (HIL): 6 stations, 2-minute WSPR as WSJT-X sends it (4-FSK, 1.4648 Hz, 0.683 s
symbols, phase-continuous), in band-limited noise; complex baseband 2.4 MS/s int8, USB on DIAL (the HackRF tunes
DIAL - SHIFT). The file starts at the period's start; the signals 0.5-1.5 s in (WSPR's nominal start: 1 s).
Deterministic from a seed.

    python3 wsprgen.py 1 /tmp/w1.cs8 [/tmp/w1.wav]   # the period; the wav (12000 S/s) for a check with wsprd

Levels: -12, -16, -20, -22, -24, -26 dB over the noise in 2500 Hz, 1420-1580 Hz, 26 Hz apart or more.
"""
import json
import subprocess
import sys
from math import pi

import numpy as np
from scipy.signal import resample_poly

from ft8gen import FA, FS, SHIFT, TOOLS

SECONDS = 113
CALLS = ["SP9ABC KO02 23", "DL1ABC JO62 30", "G4ABC IO91 37", "OZ1ABC JO55 27", "K1ABC FN42 37", "VK2ABC QF56 33",
         "OK1ABC JO70 20", "F5ABC JN18 33", "EA4ABC IN80 27", "JA1ABC PM95 37", "PY2ABC GG66 30", "ZL1ABC RF72 23"]


def symbols(msg):
    out = subprocess.run([str(TOOLS / "wsprtones"), msg], capture_output=True, text=True, check=True)
    return [int(c) for c in out.stdout.strip()]


def wspr(sym, f0, n, start, fs=FA):
    """the phase-continuous 4-FSK signal (complex, unit amplitude) of n samples, starting at sample start"""
    ns = 8192 * fs // 12000
    f = np.repeat([f0 + (s - 1.5) * 12000 / 8192 for s in sym], ns)
    ph = 2 * pi * np.cumsum(f) / fs
    x = np.zeros(n, complex)
    m = min(len(ph), n - start)
    x[start:start + m] = np.exp(1j * ph[:m])
    return x


def period(seed, path, wav=None):
    rng = np.random.default_rng(seed)
    msgs = list(rng.permutation(CALLS)[:6])
    freqs = sorted(rng.permutation(np.arange(1420, 1581, 32))[:6] + rng.integers(-3, 4, 6))
    snr = list(rng.permutation([-12, -16, -20, -22, -24, -26]))
    n = SECONDS * FA
    Z = np.fft.fft(rng.normal(size=n) + 1j * rng.normal(size=n))
    fr = np.fft.fftfreq(n, 1 / FA)
    Z[(fr < 0) | (fr > 4000)] = 0
    noise = np.fft.ifft(Z)
    a = noise.copy()
    sigs = []
    for m, f0, sn in zip(msgs, freqs, snr):
        A = np.sqrt(10 ** (sn / 10) * np.mean(np.abs(noise) ** 2) / 4000 * 2500)
        dt = rng.uniform(0.5, 1.5)
        a += wspr(symbols(m), f0, n, int(dt * FA)) * A * np.exp(1j * rng.uniform(0, 2 * pi))
        sigs.append(dict(msg=m, hz=int(f0), db=int(sn), dt=round(dt - 1.0, 2)))
    a *= 30 / np.sqrt(np.mean(np.abs(a) ** 2))
    if wav:
        import wave
        with wave.open(wav, "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(FA)
            w.writeframes(np.clip(a.real * 200, -32767, 32767).astype("<i2").tobytes())
    # to 2.4 MS/s a second at a time (the whole period would take gigabytes), with margins against the edges
    up, pad = FS // FA, 64
    k0 = 0
    with open(path, "wb") as f:
        for s in range(0, n, FA):
            lo, hi = max(0, s - pad), min(n, s + FA + pad)
            y = resample_poly(a[lo:hi], up, 1)[(s - lo) * up:(s - lo + min(FA, n - s)) * up]
            y = y * np.exp(2j * pi * SHIFT * (k0 + np.arange(len(y))) / FS)
            k0 += len(y)
            iq = np.empty(2 * len(y), np.int8)
            iq[0::2] = np.clip(np.round(y.real), -127, 127)
            iq[1::2] = np.clip(np.round(y.imag), -127, 127)
            iq.tofile(f)
    return sigs


if __name__ == "__main__":
    print(json.dumps(period(int(sys.argv[1]), sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else None), indent=1))
