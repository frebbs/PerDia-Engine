#!/usr/bin/env python3
"""
tools/make_calm.py: make the CALM layer of a music loop for the adaptive
music, with plain signal processing (no separation model: TECH_DEBT TD-003).

    ~/ai/ComfyUI/.venv/bin/python -I tools/make_calm.py assets/music/glasswood.ogg assets/music/glasswood_calm.ogg

The game blends a calm and a full layer of the SAME track by how intense the
moment is (audio_mix). Here the calm layer is the loop itself through a
LOW-PASS filter: the drums' snap, the hats and the bright leads fall away and
the track sounds muffled and far off; as the pressure rises the game opens it
up to the full track. Same tune, sample for sample in sync.

The loop is laid end to end three times, filtered FORWARDS AND BACKWARDS
(zero phase: no delay, so it stays in sync with the full layer) and only the
middle copy is kept: the filter hears across the loop seam, so the calm
layer loops as cleanly as the original.
"""
import argparse

import numpy as np
import soundfile as sf
from scipy.signal import butter, sosfiltfilt


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--cutoff", type=float, default=650.0, help="low-pass cutoff, Hz")
    ap.add_argument("--order", type=int, default=4)
    ap.add_argument("--gain", type=float, default=0.85, help="level of the calm layer against the full one")
    a = ap.parse_args()

    audio, rate = sf.read(a.src, dtype="float32", always_2d=True)   # (frames, channels)
    n = audio.shape[0]
    tiled = np.concatenate([audio, audio, audio], axis=0)
    sos = butter(a.order, a.cutoff, btype="low", fs=rate, output="sos")
    calm = sosfiltfilt(sos, tiled, axis=0)[n:2 * n] * a.gain
    peak = float(np.max(np.abs(calm)))
    if peak > 0.98:
        calm *= 0.98 / peak
    sf.write(a.dst, calm, rate, format="OGG", subtype="VORBIS")
    print(f"{a.dst}: {n / rate:.2f} s, low-pass {a.cutoff:.0f} Hz, peak {20 * np.log10(max(peak, 1e-9)):.1f} dBFS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
