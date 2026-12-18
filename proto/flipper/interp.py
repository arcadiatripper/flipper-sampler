# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
"""Repitch playback (varispeed): read a sample at a fractional rate with one of four kernels.

    drop    zero-order hold: no interpolation, the gritty vintage way (kept on purpose for later engines)
    linear  cheap, dull highs, some aliasing
    hermite 4-point cubic, the usual sampler default
    sinc    windowed sinc whose cutoff follows the rate (min(1, 1/rate)), so pitching up does not alias
"""
import numpy as np

KERNELS = ("drop", "linear", "hermite", "sinc")
SINC_HALF = 16          # taps on each side
_KAISER_BETA = 8.0


def positions(n_in, rate, start=0.0, n_out=None):
    if n_out is None:
        n_out = int(np.floor((n_in - 1 - start) / rate)) + 1
    return start + rate * np.arange(max(n_out, 0))


def _at(x, idx):
    """x[idx] with zeros outside the sample."""
    idx = np.asarray(idx)
    ok = (idx >= 0) & (idx < len(x))
    out = np.zeros(idx.shape + x.shape[1:], x.dtype)
    out[ok] = x[idx[ok]]
    return out


def read(x, pos, kernel="hermite", rate=1.0):
    """Read x ([n] or [n, ch]) at fractional positions pos. Returns float64."""
    x = np.asarray(x, np.float64)
    pos = np.asarray(pos, np.float64)
    i = np.floor(pos).astype(np.int64)
    f = pos - i
    if x.ndim == 2:
        f = f[:, None]
    if kernel == "drop":
        return _at(x, i)
    if kernel == "linear":
        return _at(x, i) * (1 - f) + _at(x, i + 1) * f
    if kernel == "hermite":
        xm1, x0, x1, x2 = _at(x, i - 1), _at(x, i), _at(x, i + 1), _at(x, i + 2)
        c1 = 0.5 * (x1 - xm1)
        c2 = xm1 - 2.5 * x0 + 2 * x1 - 0.5 * x2
        c3 = 0.5 * (x2 - xm1) + 1.5 * (x0 - x1)
        return ((c3 * f + c2) * f + c1) * f + x0
    if kernel == "sinc":
        return _sinc_read(x, i, pos - i, rate)
    raise ValueError(kernel)


def _sinc_read(x, i, frac, rate, chunk=4096):
    fc = min(1.0, 1.0 / max(rate, 1e-9))                    # cutoff relative to Nyquist
    half = int(np.ceil(SINC_HALF / fc))                      # keep the kernel's zero crossings when the cutoff drops
    k = np.arange(-half + 1, half + 1)
    out = np.zeros((len(i),) + x.shape[1:])
    for a in range(0, len(i), chunk):
        ii, ff = i[a:a + chunk], frac[a:a + chunk]
        d = ff[:, None] - k[None, :]                         # distance from each tap
        w = np.kaiser(2 * half + 1, _KAISER_BETA)
        win = np.interp(d, np.arange(-half, half + 1), w, left=0.0, right=0.0)
        h = fc * np.sinc(fc * d) * win
        taps = _at(x, ii[:, None] + k[None, :])
        out[a:a + chunk] = np.einsum("nk,nk...->n...", h, taps)
    return out


def repitch(x, rate, kernel="hermite"):
    """Play the whole sample at `rate` (2.0 = one octave up and half as long)."""
    return read(x, positions(len(x), rate), kernel, rate)
