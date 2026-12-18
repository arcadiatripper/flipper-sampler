# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
"""Loop tempo from its length, checked against where the hits fall.

A loop that was cut on the bar holds a whole number of bars, so its length gives a short list of
candidate tempos (1, 2, 4, 8 or 16 bars of 4/4 inside 60–200 BPM). Each candidate is scored by how
well the onset curve lines up with its 8th-note grid, times a gentle preference for 75–150 BPM
(half/double tempo is the usual confusion). v0.1 shows the best guess and lets the user type over it.
"""
import numpy as np

from . import slicer

BAR_COUNTS = (1, 2, 4, 8, 16)
LO, HI = 60.0, 200.0


def candidates(n_samples, sr, beats_per_bar=4):
    secs = n_samples / sr
    out = []
    for bars in BAR_COUNTS:
        bpm = 60.0 * bars * beats_per_bar / secs
        if LO <= bpm <= HI:
            out.append((bpm, bars))
    return out


def _prior(bpm):
    # log-normal bump centred near 105 BPM, wide enough that 70 and 150 still score well
    return float(np.exp(-0.5 * (np.log2(bpm / 105.0) / 0.6) ** 2))


def _grid_score(flux, hop, sr, n_samples, bpm):
    """Mean onset strength on the 8th-note grid minus the mean off it."""
    step = 60.0 / bpm / 2 * sr                                      # 8th note in samples
    t = np.arange(len(flux)) * hop - slicer.FFT // 2                # sample position of each hop
    phase = (t % step) / step
    on = (np.minimum(phase, 1 - phase) < 0.08) & (t >= 0) & (t < n_samples)
    off = (np.abs(phase - 0.5) < 0.2) & (t >= 0) & (t < n_samples)
    if not on.any() or not off.any():
        return 0.0
    return float(flux[on].mean() - flux[off].mean())


def estimate(x, sr, beats_per_bar=4):
    """Returns (bpm, bars, ranked list of (bpm, bars, score)). bpm is None when no candidate fits."""
    n = len(x)
    cands = candidates(n, sr, beats_per_bar)
    if not cands:
        return None, None, []
    flux, hop = slicer.novelty(x, sr)
    if flux.max() > 0:
        flux = flux / flux.max()
    ranked = []
    for bpm, bars in cands:
        s = max(_grid_score(flux, hop, sr, n, bpm), 0.0) + 1e-3
        ranked.append((bpm, bars, s * _prior(bpm)))
    ranked.sort(key=lambda r: -r[2])
    return ranked[0][0], ranked[0][1], ranked


ONE_SHOT_WORDS = ("one shot", "oneshot", "one-shot", "one_shot", "hit", "kick", "snare", "clap", "stab")


def guess_kind(n_samples, sr, name=""):
    """"loop" or "one_shot" as a first guess the user can change: words in the file name first
    ("loop", a BPM number, or one-shot words), then the length (under 1.5 s is a one-shot), then
    whether the length fits whole bars at a sensible tempo."""
    import re
    low = name.lower()
    if re.search(r"loop|\d{2,3}\s*-?\s*bpm|bpm\s*-?\s*\d{2,3}", low):
        return "loop"
    if any(w in low for w in ONE_SHOT_WORDS):
        return "one_shot"
    if n_samples / sr < 1.5:
        return "one_shot"
    return "loop" if candidates(n_samples, sr) else "one_shot"


DRUM_WORDS = (r"drum|break|perc|groove|top ?loop|tops|hi-?hats?|\bhats?\b|kick|snare|shaker|clap|cymbal|\brides?\b"
              r"|\brim|\btoms?\b|conga|bongo|tamb|드럼|브레이크")


def guess_drums(path):
    """First guess for the per-sample drum switch (stretch by slices, attack kept): drum words in the file
    name or its two parent folders. Only a starting point; the user flips it."""
    import re
    import unicodedata
    # macOS hands Finder's names over decomposed (NFD); the Korean words are matched composed
    parts = unicodedata.normalize("NFC", str(path)).lower().replace("_", " ").replace("\\", "/").split("/")
    return bool(re.search(DRUM_WORDS, " ".join(parts[-3:])))

