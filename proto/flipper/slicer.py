# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
"""Chop points: equal slices and transient slices.

Transient detection is log-compressed spectral flux (positive changes only), an adaptive threshold
(local median + a margin set by `sensitivity`), a minimum gap, and a backtrack to the quiet point just
before each hit so the slice starts before the attack, not in the middle of it.
"""
import numpy as np

HOP = 256
FFT = 1024


def equal(n_samples, count):
    """`count` slice starts, evenly spaced."""
    return [int(round(i * n_samples / count)) for i in range(count)]


def mono(x):
    x = np.asarray(x, np.float64)
    return x.mean(axis=1) if x.ndim == 2 else x


def novelty(x, sr):
    """Onset strength per hop (spectral flux on log magnitude). Returns (curve, hop)."""
    m = mono(x)
    pad = np.concatenate([np.zeros(FFT), m, np.zeros(FFT)])
    frames = 1 + (len(pad) - FFT) // HOP
    idx = np.arange(FFT)[None, :] + HOP * np.arange(frames)[:, None]
    spec = np.abs(np.fft.rfft(pad[idx] * np.hanning(FFT), axis=1))
    logm = np.log1p(1000.0 * spec)
    flux = np.maximum(np.diff(logm, axis=0), 0.0).sum(axis=1)
    flux = np.concatenate([[0.0], flux])
    return flux, HOP


def transients(x, sr, sensitivity=0.5, min_gap=0.05):
    """Slice starts (samples) at detected hits. sensitivity 0..1: higher finds quieter hits."""
    flux, hop = novelty(x, sr)
    if flux.max() <= 0:
        return [0]
    flux = flux / flux.max()
    w = max(3, int(0.25 * sr / hop)) | 1                      # ~250 ms median window
    padded = np.pad(flux, w // 2, mode="edge")
    med = np.array([np.median(padded[i:i + w]) for i in range(len(flux))])
    margin = 0.02 + 0.5 * (1.0 - sensitivity) ** 2
    peaks = [i for i in range(1, len(flux) - 1)
             if flux[i] > med[i] + margin and flux[i] >= flux[i - 1] and flux[i] > flux[i + 1]]
    gap = int(min_gap * sr / hop)
    kept = []
    for p in peaks:                                           # strongest wins inside the gap
        if kept and p - kept[-1] < gap:
            if flux[p] > flux[kept[-1]]:
                kept[-1] = p
            continue
        kept.append(p)
    m = mono(x)
    tail = len(m) - int(0.03 * sr)                             # a hard cut at the loop end is not a hit
    starts = sorted({_refine(m, p * hop - FFT // 2, sr) for p in kept if p * hop - FFT // 2 < tail})
    if not starts or starts[0] > int(0.01 * sr):
        starts = [0] + starts
    return starts


def _refine(m, pos, sr):
    """Spectral flux finds a hit to within a hop or two. Look around it on a 2.5 ms envelope for where the
    level starts to climb, then step back to a zero crossing, so the slice begins just before the attack."""
    a = max(0, pos - int(0.025 * sr))
    b = min(len(m), pos + int(0.02 * sr))
    if b - a < 16:
        return int(np.clip(pos, 0, len(m) - 1))
    w = max(1, int(0.0025 * sr))
    seg = m[a:b]
    hp = np.diff(seg, prepend=seg[0])                          # tilt up: a held bass note must not look like a hit
    env = np.sqrt(np.convolve(hp * hp, np.ones(w) / w, mode="same"))
    top = int(np.argmax(env))
    floor = float(env[: top + 1].min())
    thr = floor + 0.15 * (env[top] - floor)
    i = top
    while i > 0 and env[i - 1] > thr:                          # back to where this rise began
        i -= 1
    onset = max(0, a + i - w // 4)
    z, limit = onset, max(0, onset - int(0.001 * sr))
    while z > limit and m[z] != 0 and np.sign(m[z]) == np.sign(m[z - 1]):
        z -= 1
    return z


def slice_bounds(starts, n_samples):
    """[(start, end), ...] from slice starts."""
    s = sorted(set(int(v) for v in starts if 0 <= v < n_samples))
    return [(a, b) for a, b in zip(s, s[1:] + [n_samples])]
