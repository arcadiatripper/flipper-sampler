# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
"""Synthetic test material. Everything here is generated from code, so it is free of sample rights."""
import numpy as np


def _env(n, sr, attack, decay):
    t = np.arange(n) / sr
    return np.minimum(t / max(attack, 1e-6), 1.0) * np.exp(-t / decay)


def kick(sr, length=0.45):
    n = int(sr * length)
    t = np.arange(n) / sr
    f = 45 + 110 * np.exp(-t / 0.035)
    return np.sin(2 * np.pi * np.cumsum(f) / sr) * _env(n, sr, 0.001, 0.18)


def snare(sr, length=0.3, seed=1):
    n = int(sr * length)
    t = np.arange(n) / sr
    noise = np.random.default_rng(seed).standard_normal(n)
    noise = np.diff(noise, prepend=0.0)          # brighter
    body = np.sin(2 * np.pi * 190 * t)
    return (0.55 * noise * _env(n, sr, 0.0005, 0.07) + 0.6 * body * _env(n, sr, 0.0005, 0.05)) * 0.8


def hat(sr, length=0.08, seed=2):
    n = int(sr * length)
    x = np.random.default_rng(seed).standard_normal(n)
    x = np.diff(np.diff(x, prepend=0.0), prepend=0.0) * 0.25
    return x * _env(n, sr, 0.0003, 0.02)


def epiano(sr, freqs, length):
    """Soft FM electric-piano chord (sustained, tonal: shows phasiness and pitch errors)."""
    n = int(sr * length)
    t = np.arange(n) / sr
    y = np.zeros(n)
    for i, f in enumerate(freqs):
        mod = 1.2 * np.exp(-t / 0.4) * np.sin(2 * np.pi * f * 1.0 * t)
        y += np.sin(2 * np.pi * f * t + mod + i) / len(freqs)
    return y * _env(n, sr, 0.004, 1.6)


def bass(sr, f, length):
    n = int(sr * length)
    t = np.arange(n) / sr
    y = np.tanh(2.0 * np.sin(2 * np.pi * f * t)) * 0.5
    return y * _env(n, sr, 0.003, 0.35)


def _mix_at(out, x, pos, gain=1.0, pan=0.0):
    end = min(len(out), pos + len(x))
    if end <= pos:
        return
    x = x[: end - pos].copy()
    fade = min(len(x), 240)                                   # 5 ms tail fade: no click where a hit is cut
    x[len(x) - fade:] *= np.linspace(1.0, 0.0, fade)
    l, r = np.sqrt(0.5 * (1 - pan)), np.sqrt(0.5 * (1 + pan))
    out[pos:end, 0] += gain * l * x
    out[pos:end, 1] += gain * r * x


def boom_bap_loop(sr=48000, bpm=90.0, bars=2):
    """A 4/4 drum + keys + bass loop with known onset times.

    Returns (stereo float32 array [n, 2], info dict with 'bpm', 'bars', 'onsets' (seconds, every hit),
    'drum_onsets' (kick/snare only)).
    """
    beat = 60.0 / bpm
    n = int(round(sr * beat * 4 * bars))
    out = np.zeros((n, 2))
    onsets, drum_onsets = set(), set()
    k, s, h = kick(sr), snare(sr), hat(sr)
    chords = [[220.0, 261.63, 329.63, 392.0], [146.83, 220.0, 261.63, 349.23]]   # Am7, Dm7
    roots = [55.0, 73.42]
    for bar in range(bars):
        b0 = bar * 4 * beat
        for step in range(16):                                    # 16th grid
            ts = b0 + step * beat / 4
            p = int(round(ts * sr))
            if step in (0, 7, 10):
                _mix_at(out, k, p, 0.9); onsets.add(ts); drum_onsets.add(ts)
            if step in (4, 12):
                _mix_at(out, s, p, 0.7, 0.1); onsets.add(ts); drum_onsets.add(ts)
            if step % 2 == 0:
                _mix_at(out, h, p, 0.35 if step % 4 else 0.5, -0.3); onsets.add(ts)
        c = chords[bar % 2]
        p = int(round(b0 * sr))
        _mix_at(out, epiano(sr, c, 4 * beat), p, 0.45, 0.2)
        _mix_at(out, bass(sr, roots[bar % 2], 1.5 * beat), p, 0.5)
        _mix_at(out, bass(sr, roots[bar % 2], 1.0 * beat), int(round((b0 + 2.5 * beat) * sr)), 0.45)
        onsets.add(b0)
    out *= 0.8 / max(1e-9, np.max(np.abs(out)))
    return out.astype(np.float32), {"bpm": bpm, "bars": bars, "onsets": sorted(onsets),
                                    "drum_onsets": sorted(drum_onsets)}


def sine(sr, f, seconds, amp=0.5, channels=2):
    t = np.arange(int(sr * seconds)) / sr
    x = amp * np.sin(2 * np.pi * f * t)
    return np.repeat(x[:, None], channels, axis=1).astype(np.float32)


def click_train(sr, period_s, seconds, channels=2):
    x = np.zeros((int(sr * seconds), channels), np.float32)
    x[:: int(period_s * sr)] = 1.0
    return x
