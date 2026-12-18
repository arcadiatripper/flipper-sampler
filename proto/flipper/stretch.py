# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
"""Time-stretch / pitch-shift backends behind one call:

    render(x, sr, speed, semitones) -> y

speed 0.5 = half as fast (twice as long), semitones = key change, and the two are independent.
The Python packages here wrap the same C++ libraries the plugin will link:
    signalsmith      Signalsmith Stretch (MIT)            python-stretch
    signalsmith-lite Signalsmith Stretch, cheaper preset
    rb-finer         Rubber Band R3 "finer" (GPL-2+)      pylibrb
    rb-faster        Rubber Band R2 "faster", crisp transients
    rb-short         Rubber Band R3 with the short window, run in real-time mode block by block (a live-pad
                     candidate: about 20x real time against 8x for rb-finer)
    repitch          no stretch: tape-style varispeed, speed and pitch move together (reference)
"""
import numpy as np

from . import interp

BACKENDS = ("signalsmith", "signalsmith-lite", "rb-finer", "rb-faster", "rb-short")


def _signalsmith(x, sr, speed, semitones, cheaper):
    import python_stretch as ps
    s = ps.Signalsmith.Stretch(0)                 # fixed seed: renders are repeatable
    s.preset(x.shape[1], float(sr), cheaper)
    s.setTimeFactor(float(speed))
    s.setTransposeSemitones(float(semitones))
    return np.ascontiguousarray(s.process(np.ascontiguousarray(x.T, np.float32)).T)


def _rubberband(x, sr, speed, semitones, finer):
    import pylibrb as rb
    O = rb.Option
    opts = (O.PROCESS_OFFLINE | O.CHANNELS_TOGETHER | O.THREADING_NEVER
            | (O.ENGINE_FINER if finer else O.ENGINE_FASTER | O.TRANSIENTS_CRISP))
    st = rb.RubberBandStretcher(int(sr), x.shape[1], opts, 1.0 / speed, 2.0 ** (semitones / 12.0))
    xin = np.ascontiguousarray(x.T, np.float32)
    n, block = xin.shape[1], 4096
    st.set_expected_input_duration(n)
    st.set_max_process_size(block)
    for i in range(0, n, block):
        st.study(xin[:, i:i + block], final=i + block >= n)
    out = []
    for i in range(0, n, block):
        st.process(xin[:, i:i + block], final=i + block >= n)
        if st.available() > 0:
            out.append(np.asarray(st.retrieve(st.available())))
    while not st.is_done() or st.available() > 0:
        k = st.available()
        if k <= 0:
            break
        out.append(np.asarray(st.retrieve(k)))
    return np.ascontiguousarray(np.concatenate(out, axis=1).T)


def _rubberband_realtime_short(x, sr, speed, semitones, block=512):
    """The way a plugin voice would run it: real-time mode, fixed blocks, start delay dropped."""
    import pylibrb as rb
    O = rb.Option
    opts = O.PROCESS_REALTIME | O.CHANNELS_TOGETHER | O.THREADING_NEVER | O.ENGINE_FINER | O.WINDOW_SHORT
    st = rb.RubberBandStretcher(int(sr), x.shape[1], opts, 1.0 / speed, 2.0 ** (semitones / 12.0))
    st.set_max_process_size(block)
    xin = np.ascontiguousarray(x.T, np.float32)
    pad, delay = st.get_preferred_start_pad(), st.get_start_delay()
    xin = np.concatenate([np.zeros((xin.shape[0], pad), np.float32), xin,
                          np.zeros((xin.shape[0], block * 64), np.float32)], axis=1)
    out = []
    for i in range(0, xin.shape[1] - block + 1, block):
        st.process(xin[:, i:i + block], final=False)
        if st.available() > 0:
            out.append(np.asarray(st.retrieve(st.available())))
    y = np.concatenate(out, axis=1)[:, delay:]
    return np.ascontiguousarray(y[:, :int(round(x.shape[0] / speed))].T)


def render(x, sr, speed=1.0, semitones=0.0, backend="signalsmith"):
    """x: [n, ch] float. Returns [m, ch] float32 with m ≈ n / speed."""
    x = sanitize(x)
    if x.ndim == 1:
        x = x[:, None]
    if backend == "signalsmith":
        y = _signalsmith(x, sr, speed, semitones, False)
    elif backend == "signalsmith-lite":
        y = _signalsmith(x, sr, speed, semitones, True)
    elif backend == "rb-finer":
        y = _rubberband(x, sr, speed, semitones, True)
    elif backend == "rb-faster":
        y = _rubberband(x, sr, speed, semitones, False)
    elif backend == "rb-short":
        y = _rubberband_realtime_short(x, sr, speed, semitones)
    elif backend == "repitch":
        y = interp.repitch(x, speed * 2.0 ** (semitones / 12.0), "sinc")
    else:
        raise ValueError(backend)
    return np.asarray(y, np.float32)


def sanitize(x):
    """NaN/Inf → 0 and clamp to ±1000 (the mallang lesson: one bad sample must not poison state)."""
    x = np.nan_to_num(np.asarray(x, np.float32), nan=0.0, posinf=0.0, neginf=0.0)
    return np.clip(x, -1000.0, 1000.0)
