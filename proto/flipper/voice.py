# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
"""One pad: a slice of the sample with its own time and pitch, rendered offline as the reference for
the real-time voice.

Time section (the v0.1 core), two modes:
    mode = "classic"  the old sampler way, no time-stretch at all: one rate, so pitch and length move
                      together. Key sets the rate and the display shows the tempo it lands on
                      (120 BPM at -5 -> 89.9 BPM); with sync on, the host tempo sets the rate and the
                      display shows the key it lands on. "repitch" is accepted as the same mode.
    mode = "stretch"  Key (semitones + cents) and Speed are independent. With sync on, Speed follows
                      host BPM / source BPM, and Key still does what it says.
kind = "loop" has a tempo; kind = "one_shot" has none, so no BPM is shown or used for sync.
The original sample is never changed; every setting is applied at playback.
"""
from dataclasses import dataclass

import numpy as np

from . import interp, stretch


@dataclass
class Pad:
    start: int = 0
    end: int = -1                 # -1 = end of sample
    mode: str = "stretch"         # "stretch" | "classic" ("repitch" = classic)
    kind: str = "loop"            # "loop" | "one_shot"
    key: float = 0.0              # semitones
    cents: float = 0.0
    speed: float = 1.0            # stretch mode, sync off
    sync: bool = False
    source_bpm: float = 0.0       # needed for sync
    reverse: bool = False
    loop: bool = False
    attack: float = 0.002         # seconds
    decay: float = 0.0
    sustain: float = 1.0          # 0..1
    release: float = 0.03
    gain: float = 1.0
    backend: str = "signalsmith"
    kernel: str = "sinc"          # repitch kernel
    keep_attack: float = 0.0      # stretch mode: play the first N seconds untouched, then crossfade (0 = off)

    def semitones(self):
        return self.key + self.cents / 100.0

    def time_ratio(self, host_bpm=None):
        """Playback speed relative to the source (2.0 = twice as fast)."""
        if self.sync and host_bpm and self.source_bpm > 0:
            return host_bpm / self.source_bpm
        if self.classic():
            return 2.0 ** (self.semitones() / 12.0)
        return self.speed

    def pitch_shift(self, host_bpm=None):
        """Resulting pitch change in semitones (what the pad display shows)."""
        if self.classic():
            return 12.0 * np.log2(self.time_ratio(host_bpm))
        return self.semitones()

    def classic(self):
        return self.mode in ("classic", "repitch")

    def result_bpm(self, host_bpm=None):
        """The tempo the pad plays at (what the display shows); None for a one-shot or an unknown tempo."""
        if self.kind != "loop" or self.source_bpm <= 0:
            return None
        return self.source_bpm * self.time_ratio(host_bpm)


def classic_bpm(source_bpm, semitones):
    """Classic mode: the tempo a loop lands on after a key change (one octave down halves it)."""
    return source_bpm * 2.0 ** (semitones / 12.0)


def classic_key_for(source_bpm, target_bpm):
    """Classic mode, the other way: the key that lands a loop on target_bpm, as (semitones, cents) with
    the semitones rounded to the nearest step and the cents in -50..+50 (120 -> 90 BPM is -5 st +2 ct)."""
    total = 12.0 * np.log2(target_bpm / source_bpm)
    semis = int(np.round(total))
    return semis, int(np.round((total - semis) * 100.0))


def adsr(n_hold, sr, pad):
    """Gain curve: attack, decay to sustain while held for n_hold samples, then release to exactly zero."""
    a = max(1, int(pad.attack * sr))
    d = int(pad.decay * sr)
    r = max(1, int(pad.release * sr))
    t = np.arange(n_hold, dtype=np.float64)
    held = np.where(t < a, t / a,
                    np.where(t < a + d, 1.0 - (1.0 - pad.sustain) * (t - a) / max(d, 1), pad.sustain))
    last = held[-1] if n_hold else 0.0
    rel = last * (1.0 - np.arange(1, r + 1) / r)
    return np.concatenate([held, rel])


def _keep_attack(dry, wet, sr, seconds, fade=0.005):
    """A pad usually starts on a hit. Phase-vocoder stretching blurs that first hit, so play the original
    attack as it is and crossfade (equal power) into the stretched sound after it."""
    k, f = int(seconds * sr), max(1, int(fade * sr))
    n = min(len(dry), len(wet), k + f)
    if n <= f:
        return wet
    out = wet.astype(np.float64).copy()
    g = np.ones(n)
    g[k:k + f] = np.cos(0.5 * np.pi * np.arange(f) / f)[: max(0, n - k)]
    g[k + f:] = 0.0
    g = g[:n, None]
    out[:n] = dry[:n] * g + out[:n] * np.sqrt(np.maximum(0.0, 1.0 - g * g))
    return out


def _attack_at_key(seg, sr, pad):
    """The kept attack has to sit at the pad's key too. Played untouched, a shifted hit starts at its old
    pitch and drops a moment later (round 2: hi-hats sounded high and low at once at -7). So the first
    few milliseconds are played faster or slower, the way an old sampler would, and the stretched body
    takes over from there."""
    st = pad.semitones()
    if st == 0.0:
        return seg
    rate = 2.0 ** (st / 12.0)
    need = int(np.ceil((pad.keep_attack + 0.01) * sr * rate)) + 64
    return interp.repitch(seg[:need], rate, pad.kernel)


def render(sample, sr, pad, hold_seconds=None, host_bpm=None):
    """Render one note: trigger, hold for hold_seconds (None = to the end of the slice), release.

    Returns [n, ch] float32.
    """
    x = stretch.sanitize(sample)
    if x.ndim == 1:
        x = x[:, None]
    end = len(x) if pad.end < 0 else min(pad.end, len(x))
    seg = x[pad.start:end]
    if pad.reverse:
        seg = seg[::-1]
    ratio = pad.time_ratio(host_bpm)
    if pad.classic() or (ratio == 1.0 and pad.semitones() == 0.0):
        body = interp.repitch(seg, ratio, pad.kernel) if ratio != 1.0 else seg.astype(np.float64)
    else:
        body = stretch.render(seg, sr, ratio, pad.semitones(), pad.backend)
        if pad.keep_attack > 0:
            body = _keep_attack(_attack_at_key(seg, sr, pad), body, sr, pad.keep_attack)
    if pad.loop and hold_seconds is not None:
        need = int(hold_seconds * sr)
        reps = int(np.ceil(need / max(1, len(body)))) + 1
        body = np.concatenate([body] * reps)[:need]
    n_hold = len(body) if hold_seconds is None else min(len(body), int(hold_seconds * sr))
    env = adsr(n_hold, sr, pad)
    body = np.pad(body, ((0, max(0, len(env) - len(body))), (0, 0)))[: len(env)]
    return (body * env[:, None] * pad.gain).astype(np.float32)
