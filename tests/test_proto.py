# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
import sys
from pathlib import Path

import numpy as np
import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "proto"))
from flipper import interp, measure, slicer, stretch, tempo, testsignals, voice  # noqa: E402

SR = 48000
STRETCHERS = stretch.BACKENDS


# --- chopping -------------------------------------------------------------------------------------

def test_equal_slices_cover_the_sample():
    starts = slicer.equal(100_000, 16)
    bounds = slicer.slice_bounds(starts, 100_000)
    assert len(bounds) == 16
    assert bounds[0][0] == 0 and bounds[-1][1] == 100_000
    assert all(b - a in (6250, 6249, 6251) for a, b in bounds)


@pytest.mark.parametrize("bpm,bars", [(90, 2), (120, 4), (75, 1), (100, 8)])
def test_transient_slices_start_just_before_each_hit(bpm, bars):
    x, info = testsignals.boom_bap_loop(SR, bpm, bars)
    truth = np.array(info["onsets"]) * SR
    starts = np.array(slicer.transients(x, SR, sensitivity=0.5))
    # every slice start is a real hit, never after its attack, and at most a few ms before it
    d = np.array([(s - truth[np.argmin(np.abs(truth - s))]) / SR * 1000 for s in starts])
    assert d.max() <= 0.5
    assert d.min() >= -8.0
    assert np.mean((d >= -3.0) & (d <= 0.5)) >= 0.9
    # and almost every hit got a slice
    found = [np.min(np.abs(starts - t)) / SR * 1000 < 8 for t in truth]
    assert np.mean(found) >= 0.95


def test_sensitivity_controls_how_many_hits():
    x, _ = testsignals.boom_bap_loop(SR, 140, 2)
    few = slicer.transients(x, SR, sensitivity=0.1)
    many = slicer.transients(x, SR, sensitivity=0.9)
    assert len(few) <= len(many)


def test_silence_and_hard_cut_end_are_not_hits():
    x = np.zeros((SR, 2), np.float32)
    assert slicer.transients(x, SR) == [0]
    y, _ = testsignals.boom_bap_loop(SR, 90, 1)
    starts = slicer.transients(y, SR)
    assert max(starts) < len(y) - int(0.03 * SR)


# --- tempo ----------------------------------------------------------------------------------------

@pytest.mark.parametrize("bpm,bars", [(90, 2), (120, 4), (75, 1), (140, 2), (100, 8), (85, 4)])
def test_tempo_from_loop_length(bpm, bars):
    x, _ = testsignals.boom_bap_loop(SR, bpm, bars)
    est, est_bars, ranked = tempo.estimate(x, SR)
    assert est == pytest.approx(bpm, abs=0.05)
    assert est_bars == bars


def test_tempo_gives_up_on_impossible_lengths():
    assert tempo.estimate(np.zeros((int(0.05 * SR), 2)), SR)[0] is None


# --- stretch: the v0.1 core ---------------------------------------------------------------------

@pytest.mark.parametrize("backend", STRETCHERS)
@pytest.mark.parametrize("speed", [0.75, 1.0, 1.33])
def test_length_follows_speed_only(backend, speed):
    x, _ = testsignals.boom_bap_loop(SR, 90, 1)
    for semis in (-5, 0, 3):
        y = stretch.render(x, SR, speed, semis, backend)
        assert abs(len(y) - len(x) / speed) <= 2


@pytest.mark.parametrize("backend", ["signalsmith", "signalsmith-lite", "rb-finer"])
def test_key_follows_semitones_only(backend):
    # rb-faster (Rubber Band R2) is left out on purpose: it measured up to 32 cents off (speed 1.33,
    # key -5), which is one reason it is not a candidate for pads.
    tol = 6                                                    # cents
    for speed in (0.75, 1.0, 1.33):
        for semis in (-5, -3, 4):
            assert abs(measure.pitch_error_cents(backend, semis, speed)) < tol


def test_repitch_moves_pitch_and_length_together():
    x = testsignals.sine(SR, 440.0, 1.0)
    y = stretch.render(x, SR, 1.0, -12, "repitch")
    assert abs(len(y) - 2 * len(x)) <= 2
    assert abs(measure.cents(measure.peak_freq(y, SR), 220.0)) < 2


@pytest.mark.parametrize("backend", STRETCHERS)
def test_bad_input_stays_finite(backend):
    x, _ = testsignals.boom_bap_loop(SR, 90, 1)
    x = x.copy()
    x[1000:1010] = np.nan
    x[2000] = np.inf
    x[3000] = 1e9
    y = stretch.render(x, SR, 0.8, -3, backend)
    assert np.all(np.isfinite(y))


# --- repitch kernels ------------------------------------------------------------------------------

def test_sinc_kernel_does_not_alias_when_pitching_up():
    assert measure.alias_db("sinc") < -60


def test_drop_kernel_keeps_its_grit():
    assert measure.alias_db("drop") > -6          # on purpose: the vintage sound needs it


@pytest.mark.parametrize("kernel", interp.KERNELS)
def test_kernels_are_exact_at_unity(kernel):
    x = testsignals.sine(SR, 1000.0, 0.1)[:, 0].astype(np.float64)
    y = interp.repitch(x, 1.0, kernel)
    assert np.max(np.abs(y[64:-64] - x[64:len(y) - 64])) < 1e-6


# --- pads -----------------------------------------------------------------------------------------

def test_stretch_pad_key_and_speed_are_independent():
    x = testsignals.sine(SR, 440.0, 2.0)
    slow = voice.render(x, SR, voice.Pad(key=-3, speed=0.75))
    fast = voice.render(x, SR, voice.Pad(key=-3, speed=1.25))
    f1, f2 = measure.peak_freq(slow, SR), measure.peak_freq(fast, SR)
    assert abs(measure.cents(f1, f2)) < 3
    assert len(slow) > len(fast)


def test_sync_sets_speed_from_host_tempo():
    pad = voice.Pad(sync=True, source_bpm=90.0, key=-5)
    assert pad.time_ratio(host_bpm=72.0) == pytest.approx(0.8)
    assert pad.pitch_shift(host_bpm=72.0) == pytest.approx(-5.0)
    rp = voice.Pad(mode="repitch", sync=True, source_bpm=90.0)
    assert rp.pitch_shift(host_bpm=72.0) == pytest.approx(12 * np.log2(0.8))


def test_classic_mode_shows_the_tempo_it_lands_on():
    assert voice.classic_bpm(120.0, -5) == pytest.approx(89.9, abs=0.05)
    assert voice.classic_bpm(140.0, -12) == pytest.approx(70.0)
    assert voice.classic_key_for(120.0, 90.0) == (-5, 2)
    assert voice.classic_key_for(90.0, 90.0) == (0, 0)
    semis, cents = voice.classic_key_for(93.0, 84.0)
    assert voice.classic_bpm(93.0, semis + cents / 100.0) == pytest.approx(84.0, abs=0.05)
    pad = voice.Pad(mode="classic", key=-5, source_bpm=120.0)
    assert pad.result_bpm() == pytest.approx(89.9, abs=0.05)
    assert voice.Pad(mode="stretch", speed=0.75, source_bpm=120.0).result_bpm() == pytest.approx(90.0)
    assert voice.Pad(mode="classic", key=-5, source_bpm=120.0, kind="one_shot").result_bpm() is None


def test_classic_mode_is_plain_repitch():
    x = testsignals.sine(SR, 440.0, 1.0)
    y = voice.render(x, SR, voice.Pad(mode="classic", key=-12, release=0.001))
    assert measure.peak_freq(y, SR) == pytest.approx(220.0, rel=0.01)
    assert len(y) == pytest.approx(2 * len(x), rel=0.01)


def test_loop_or_one_shot_guess():
    assert tempo.guess_kind(SR * 2, SR, "Kick 01") == "one_shot"
    assert tempo.guess_kind(SR * 3, SR, "dusty keys 92 bpm") == "loop"
    assert tempo.guess_kind(int(SR * 0.6), SR, "thing") == "one_shot"
    assert tempo.guess_kind(int(SR * 240 / 90 * 2), SR, "thing") == "loop"


def test_envelope_starts_and_ends_at_zero():
    x = testsignals.sine(SR, 220.0, 1.0, amp=0.9)
    y = voice.render(x, SR, voice.Pad(attack=0.005, release=0.02), hold_seconds=0.5)
    assert abs(y[0]).max() < 1e-3
    assert abs(y[-1]).max() < 1e-3
    assert np.max(np.abs(np.diff(y[:, 0]))) < 0.05             # no click anywhere


def test_reverse_plays_the_slice_backwards():
    x = np.linspace(-1, 1, 4800, dtype=np.float32)[:, None].repeat(2, axis=1)
    pad = voice.Pad(reverse=True, attack=1e-6, release=1e-6)
    y = voice.render(x, SR, pad)
    assert y[10, 0] > 0.9 and y[-10, 0] < -0.9


def test_keep_attack_removes_pre_echo_on_a_pad():
    hit = testsignals.snare(SR, 0.25)
    x = np.concatenate([np.zeros(int(0.03 * SR)), hit])[:, None].repeat(2, axis=1).astype(np.float32)
    start = int(0.03 * SR) - 48
    plain = voice.render(x, SR, voice.Pad(start=start, speed=0.75, key=-3, attack=1e-6))
    kept = voice.render(x, SR, voice.Pad(start=start, speed=0.75, key=-3, attack=1e-6, keep_attack=0.012))
    pre = slice(0, 40)                                         # before the hit inside the slice
    assert np.sum(kept[pre] ** 2) <= np.sum(plain[pre] ** 2) + 1e-12
    attack = interp.repitch(x[start:start + 2000], 2.0 ** (-3 / 12), "sinc")     # the hit, at the pad's key
    assert np.allclose(kept[48:200], attack[48:200], atol=1e-6)


def test_keep_attack_follows_the_key():
    # an untouched attack on a shifted pad starts at the old pitch and drops (round 2, hi-hats at -7)
    x = np.sin(2 * np.pi * 1000 * np.arange(SR) / SR)[:, None].repeat(2, axis=1).astype(np.float32)
    y = voice.render(x, SR, voice.Pad(key=-12, attack=1e-6, keep_attack=0.04))[:, 0]
    head = y[:int(0.03 * SR)]
    crossings = np.sum(np.diff(np.signbit(head).astype(int)) != 0)
    hz = crossings / 2 / (len(head) / SR)
    assert abs(hz - 500) < 40


def test_guess_drums_from_names():
    assert tempo.guess_drums("Packs/Soul Breaks/Break 04 90 bpm.wav")
    assert tempo.guess_drums("LO-BAP/HAT LOOPS/TRAP/Very Special 140 bpm.wav")
    assert tempo.guess_drums("Kit/Loops/OS_JR_92_Ghost_Snare_Groove.wav")
    assert not tempo.guess_drums("Jamz/Music_Loops/Melodics/OS_70_G#m_Rhodes.wav")
    assert not tempo.guess_drums("Illmind/Synth Samples/Dusk 67 bpm.wav")
