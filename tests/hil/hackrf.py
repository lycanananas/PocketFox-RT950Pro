# SPDX-FileCopyrightText: 2026 Adrian Grzeca SQ5FOX (Lycanananas)
# SPDX-License-Identifier: GPL-3.0-only
"""HackRF capture for the HIL tests: power of a carrier at a frequency, through the attenuators.

    python3 hackrf.py 28075444            # one capture, prints peak near the frequency and the noise floor

The HackRF tunes 250 kHz below the target (away from its DC spike), records 2 Msps for a short time with the
pre-amp off and low gains, and reports the strongest 1 kHz-wide line within +-3 kHz of the target in dBFS, with
the median of the band as the floor.
"""
import subprocess
import sys
import tempfile

import numpy as np

FS = 2_000_000
OFFSET = 250_000


def capture(f_hz, seconds=0.25, lna=8, vga=8):
    with tempfile.NamedTemporaryFile(suffix=".iq") as t:
        n = int(FS * seconds)
        subprocess.run(["hackrf_transfer", "-r", t.name, "-f", str(int(f_hz - OFFSET)), "-s", str(FS),
                        "-n", str(n), "-a", "0", "-l", str(lna), "-g", str(vga)],
                       check=True, capture_output=True, timeout=20)
        raw = np.fromfile(t.name, dtype=np.int8)
    iq = (raw[0::2].astype(np.float32) + 1j * raw[1::2].astype(np.float32)) / 128.0
    return iq[FS // 20:]  # skip the first 50 ms (settling)


class Carrier:
    """A steady carrier from the HackRF (CW mode: a DC value to the DAC), until stop()."""

    def __init__(self, f_hz, amp=40, vga=24):
        self.p = subprocess.Popen(["hackrf_transfer", "-c", str(amp), "-f", str(int(f_hz)), "-s", str(FS),
                                   "-x", str(vga), "-a", "0"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def stop(self):
        self.p.terminate()
        try:
            self.p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.p.kill()


def carrier(f_hz, **kw):
    return Carrier(f_hz, **kw)


def tone(f_hz, seconds=0.25, span=3000, **kw):
    """(peak dBFS within +-span of f_hz, floor dBFS, peak offset Hz, clipped fraction)"""
    iq = capture(f_hz, seconds, **kw)
    clip = float(np.mean((np.abs(iq.real) > 0.99) | (np.abs(iq.imag) > 0.99)))
    nfft = 2000  # 1 kHz bins
    m = len(iq) // nfft
    x = iq[:m * nfft].reshape(m, nfft) * np.hanning(nfft)
    p = np.mean(np.abs(np.fft.fftshift(np.fft.fft(x, axis=1), axes=1)) ** 2, axis=0) / (nfft * np.sum(np.hanning(nfft) ** 2) / nfft)
    db = 10 * np.log10(p / nfft + 1e-20)
    freqs = (np.arange(nfft) - nfft // 2) * FS / nfft
    sel = np.abs(freqs - OFFSET) <= span
    i = np.argmax(np.where(sel, db, -999))
    band = np.abs(freqs - OFFSET) <= 100_000
    return float(db[i]), float(np.median(db[band])), float(freqs[i] - OFFSET), clip


if __name__ == "__main__":
    f = float(sys.argv[1])
    pk, fl, off, clip = tone(f)
    print(f"{f/1e6:.6f} MHz: peak {pk:.1f} dBFS at {off:+.0f} Hz, floor {fl:.1f} dBFS, above floor {pk-fl:.1f} dB, clip {clip:.4f}")


class Play:
    """An IQ file (int8, 2.4 MS/s) sent once at f_hz, started now; wait() for its end."""

    def __init__(self, path, f_hz, fs=2_400_000, vga=24):
        self.p = subprocess.Popen(["hackrf_transfer", "-t", str(path), "-f", str(int(f_hz)), "-s", str(fs),
                                   "-x", str(vga), "-a", "0"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def wait(self, timeout=30):
        try:
            self.p.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            self.p.kill()

    stop = wait


def play(path, f_hz, **kw):
    return Play(path, f_hz, **kw)


class Record:
    """Records n seconds at f_hz (2 MS/s int8 IQ) into path, started now; wait() for the end. t0: the time the
    process was started (the first sample comes about 0.3 s later)."""

    def __init__(self, path, f_hz, seconds, lna=8, vga=8):
        self.path, self.t0 = path, None
        import time
        self.t0 = time.time()
        self.p = subprocess.Popen(["hackrf_transfer", "-r", str(path), "-f", str(int(f_hz)), "-s", str(FS),
                                   "-n", str(int(FS * seconds)), "-a", "0", "-l", str(lna), "-g", str(vga)],
                                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def wait(self, timeout=40):
        self.p.wait(timeout=timeout)


def record(path, f_hz, seconds, **kw):
    return Record(path, f_hz, seconds, **kw)


def usb_audio(iq_path, shift_hz, skip_s=0.0, fa=12000):
    """USB audio (fa, float) from a Record file tuned shift_hz below the dial: 0-3000 Hz above the dial."""
    from scipy.signal import firwin, lfilter, resample_poly
    raw = np.fromfile(iq_path, dtype=np.int8)
    iq = (raw[0::2].astype(np.float32) + 1j * raw[1::2].astype(np.float32)) / 128.0
    iq = iq[int(skip_s * FS):]
    n = np.arange(len(iq))
    x = iq * np.exp(-2j * np.pi * (shift_hz + 1500) * n / FS)  # the dial + 1500 Hz to 0
    x = resample_poly(x, 3, 500)  # 2 MS/s -> 12 kS/s (low-pass included)
    h = firwin(255, 1550, fs=fa)  # +-1550 Hz: the dial + 0..3100 Hz
    x = lfilter(h, 1.0, x)
    t = np.arange(len(x)) / fa
    return np.real(x * np.exp(2j * np.pi * 1500 * t))


def spurs(iq_path, shift_hz, sig_hz, skip_s=0.0, secs=10.0, span=50_000, guard=300):
    """(strongest line within +-span of the dial outside +-guard of sig_hz above the dial, in dB under the signal;
    the floor there, dB under the signal). 50 Hz bins over secs of a Record file tuned shift_hz below the dial."""
    raw = np.fromfile(iq_path, dtype=np.int8)
    iq = (raw[0::2].astype(np.float32) + 1j * raw[1::2].astype(np.float32)) / 128.0
    iq = iq[int(skip_s * FS):int((skip_s + secs) * FS)]
    nfft = FS // 50
    m = len(iq) // nfft
    w = np.hanning(nfft)
    p = np.zeros(nfft)
    for k in range(m):
        p += np.abs(np.fft.fftshift(np.fft.fft(iq[k * nfft:(k + 1) * nfft] * w))) ** 2
    f = (np.arange(nfft) - nfft // 2) * FS / nfft - shift_hz  # Hz from the dial
    db = 10 * np.log10(p + 1e-20)
    sig = np.max(db[np.abs(f - sig_hz) <= guard])
    near = (np.abs(f) <= span) & (np.abs(f - sig_hz) > guard)
    idx = np.where(near)[0]
    top = idx[np.argsort(db[idx])[::-1]]
    lines = []  # the strongest lines, 1 kHz apart: (Hz from the dial, dB under the signal)
    for i in top:
        if all(abs(f[i] - x) > 1000 for x, _ in lines):
            lines.append((float(f[i]), round(float(db[i] - sig), 1)))
        if len(lines) == 5:
            break
    spurs.lines = lines
    return float(np.max(db[near]) - sig), float(np.median(db[near]) - sig)


def cw_envelope(iq_path, shift_hz, ms=1.0):
    """The carrier's level (dB) every `ms` from a Record file tuned shift_hz below it: mixed down, 1 kHz wide."""
    raw = np.fromfile(iq_path, dtype=np.int8)
    iq = (raw[0::2].astype(np.float32) + 1j * raw[1::2].astype(np.float32)) / 128.0
    n = np.arange(len(iq))
    iq = iq * np.exp(-2j * np.pi * shift_hz * n / FS)
    step = int(FS * ms / 1000)
    m = len(iq) // step
    p = np.abs(iq[:m * step].reshape(m, step).mean(axis=1)) ** 2  # a 1 ms mean: about 1 kHz wide
    return 10 * np.log10(p + 1e-20)


def cw_width(iq_path, shift_hz, t0_s, t1_s, below_db=40):
    """Width (Hz) of the spectrum within `below_db` of its peak, 5 Hz bins, between t0_s and t1_s of the file."""
    raw = np.fromfile(iq_path, dtype=np.int8)
    iq = (raw[0::2].astype(np.float32) + 1j * raw[1::2].astype(np.float32)) / 128.0
    iq = iq[int(t0_s * FS):int(t1_s * FS)]
    n = np.arange(len(iq))
    iq = iq * np.exp(-2j * np.pi * shift_hz * n / FS)
    dec = 400  # to 5 kS/s: +-2.5 kHz
    m = len(iq) // dec
    x = iq[:m * dec].reshape(m, dec).mean(axis=1)
    nfft = 1000  # 5 Hz bins
    k = len(x) // nfft
    w = np.hanning(nfft)
    p = np.zeros(nfft)
    for i in range(k):
        p += np.abs(np.fft.fftshift(np.fft.fft(x[i * nfft:(i + 1) * nfft] * w))) ** 2
    db = 10 * np.log10(p + 1e-20)
    f = (np.arange(nfft) - nfft // 2) * 5.0
    on = f[db >= db.max() - below_db]
    return float(on.max() - on.min()), float(f[np.argmax(db)])
