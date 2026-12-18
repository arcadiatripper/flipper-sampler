# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
"""Numbers that go next to the renders: pitch accuracy, transient smear, aliasing, speed."""
import time

import numpy as np

from . import interp, stretch, testsignals


def peak_freq(x, sr, lo=20.0, hi=None):
    """Frequency of the strongest partial (parabolic interpolation on a long Hann FFT)."""
    m = x.mean(axis=1) if x.ndim == 2 else x
    n = 1 << int(np.floor(np.log2(len(m))))
    seg = m[(len(m) - n) // 2:(len(m) + n) // 2] * np.hanning(n)
    mag = np.abs(np.fft.rfft(seg))
    f = np.fft.rfftfreq(n, 1 / sr)
    band = (f >= lo) & (f <= (hi or sr / 2))
    k = int(np.argmax(np.where(band, mag, 0)))
    a, b, c = np.log(mag[k - 1] + 1e-20), np.log(mag[k] + 1e-20), np.log(mag[k + 1] + 1e-20)
    off = 0.5 * (a - c) / (a - 2 * b + c)
    return (k + off) * sr / n


def cents(f, ref):
    return 1200.0 * np.log2(f / ref)


def pitch_error_cents(backend, semitones, speed, sr=48000, f0=440.0):
    x = testsignals.sine(sr, f0, 2.0)
    y = stretch.render(x, sr, speed, semitones, backend)
    return cents(peak_freq(y, sr), f0 * 2 ** (semitones / 12))


def pre_echo_db(backend, speed, semitones, sr=48000):
    """Snare-like hits every 250 ms through the stretcher. For each hit: energy in the 25 ms before the
    attack relative to the 25 ms after it. A clean attack is very low (the input itself is about -100 dB);
    phase-vocoder smearing shows up as pre-echo, a "fff-TAK" before every hit."""
    hit = testsignals.snare(sr, 0.12)
    x = np.zeros((int(3.0 * sr), 2), np.float32)
    for p in range(0, len(x) - len(hit), int(0.25 * sr)):
        x[p:p + len(hit)] += hit[:, None]
    y = stretch.render(x, sr, speed, semitones, backend).mean(axis=1)
    w = int(0.025 * sr)
    period = 0.25 / speed * sr
    res = []
    for k in range(2, int(len(y) / period) - 1):
        c = int(round(k * period))
        look = y[c - w // 2:c + w // 2]                     # a stretcher may move a hit by a few ms
        c = c - w // 2 + int(np.argmax(np.abs(look) > 0.3 * np.abs(look).max()))
        pre, post = np.sum(y[c - w:c - int(0.001 * sr)] ** 2), np.sum(y[c:c + w] ** 2)
        if post > 0:
            res.append(10 * np.log10(pre / post + 1e-12))
    return float(np.median(res)) if res else float("nan")


def realtime_factor(backend, sr=48000, seconds=8.0):
    x, _ = testsignals.boom_bap_loop(sr, 90, 4)
    x = x[: int(seconds * sr)]
    t0 = time.perf_counter()
    y = stretch.render(x, sr, 0.8, -3, backend)
    return len(y) / sr / (time.perf_counter() - t0)


def alias_db(kernel, rate=2.0, f0=15000.0, sr=48000):
    """Repitch a 15 kHz tone up an octave. The result belongs above Nyquist, so a perfect sampler outputs
    silence; whatever comes out folded back is aliasing. Level relative to the input tone, in dB."""
    x = testsignals.sine(sr, f0, 1.0)[:, 0].astype(np.float64)
    y = interp.repitch(x, rate, kernel)
    y = y[len(y) // 8: 7 * len(y) // 8]
    return float(10 * np.log10(np.mean(y ** 2) / np.mean(x ** 2) + 1e-30))
