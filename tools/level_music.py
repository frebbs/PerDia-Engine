#!/usr/bin/env python3
"""
tools/level_music.py: make a loop with make_loop.py at the SAME LOUDNESS as a
reference track, so every grove's music sits at one level in the game.

    ~/ai/ComfyUI/.venv/bin/python -I tools/level_music.py IN.flac OUT.ogg --ref assets/music/glasswood.ogg \
        --bpm 134 [--start-bar 8 --bars 16]

Why a separate tool: make_loop.py only brings the PEAK to -3 dBFS. Two tracks
with the same peak can sound very different in level (a track with a few
sharp drum hits is much quieter than a dense one), so the peak says little
about loudness. Loudness is measured here the broadcast way (EBU R128
"integrated loudness", in LUFS, with ffmpeg's ebur128 filter).

How: the loop is cut by make_loop.py itself (no copy of its logic here).
  1. Cut the loop once and measure it.
  2. If it is LOUDER than the reference, scale the source FLAC down by the
     difference and cut again: make_loop.py leaves a loop whose peak is
     already under -3 dBFS alone, so the gain goes straight through.
  3. If it is QUIETER, it stays as it is: make_loop.py has already brought
     its peak to the -3 dBFS ceiling, and raising it further would need a
     limiter (which squashes the drums). What is missing is printed as
     "short by N dB": pick another candidate, or accept it.
The line printed is a small report: loudness, peak, how far it was turned down.
"""
import argparse
import os
import re
import subprocess
import sys
import tempfile

import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
PEAK_CEILING = 0.71    # make_loop.py's PEAK_TARGET (-3 dBFS)
TOLERANCE_DB = 0.15    # close enough to the reference


def loudness(path: str) -> float:
    """Integrated loudness of a file in LUFS (ffmpeg prints it on stderr)."""
    out = subprocess.run(["ffmpeg", "-hide_banner", "-nostats", "-i", path, "-af", "ebur128", "-f", "null", "-"],
                         capture_output=True, text=True).stderr
    return float(re.findall(r"I:\s+(-?[0-9.]+) LUFS", out)[-1])


def peak(path: str) -> float:
    audio, _ = sf.read(path, dtype="float32", always_2d=True)
    return float(abs(audio).max())


def cut(src: str, dst: str, a) -> None:
    subprocess.run([sys.executable, "-I", os.path.join(HERE, "make_loop.py"), src, dst, "--bpm", str(a.bpm),
                    "--start-bar", str(a.start_bar), "--bars", str(a.bars)], check=True, stdout=subprocess.DEVNULL)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--ref", required=True, help="the track whose loudness to match")
    ap.add_argument("--bpm", type=float, required=True)
    ap.add_argument("--start-bar", type=int, default=8)
    ap.add_argument("--bars", type=int, default=16)
    a = ap.parse_args()

    target = loudness(a.ref)
    audio, rate = sf.read(a.src, dtype="float32", always_2d=True)
    gain_db = 0.0            # never above 0: this tool only turns a loop DOWN
    with tempfile.TemporaryDirectory() as tmp:
        scaled = os.path.join(tmp, "scaled.flac")
        cut(a.src, a.dst, a)
        base = first_scale(a, audio, rate)
        for _ in range(4):
            diff = target - loudness(a.dst)          # > 0: the loop is too quiet
            if abs(diff) <= TOLERANCE_DB or (diff > 0 and gain_db == 0.0):
                break
            gain_db = min(0.0, gain_db + diff)
            sf.write(scaled, audio * base * 10.0 ** (gain_db / 20.0), rate, subtype="PCM_24")
            cut(scaled, a.dst, a)
    final = loudness(a.dst)
    short_db = max(0.0, target - final)
    print(f"{a.dst}: {final:.2f} LUFS (reference {target:.2f}), peak {peak(a.dst):.3f}, "
          f"turned down {-gain_db:.2f} dB, short by {short_db:.2f} dB")
    return 0


def first_scale(a, audio, rate) -> float:
    """Roughly the factor make_loop.py applied on the first cut: its peak ceiling
    over the loop region's own peak (1 when the region was already under it)."""
    beat = 60.0 / a.bpm * rate
    start = round(a.start_bar * 4 * beat)
    end = round((a.start_bar + a.bars) * 4 * beat)
    region_peak = float(abs(audio[start:end + round(beat)]).max())
    # Slightly under the ceiling, so make_loop.py's own scaling does not kick
    # in again on the crossfaded start (two signals summed can peak higher).
    return min(1.0, 0.97 * PEAK_CEILING / max(region_peak, 1e-6))


if __name__ == "__main__":
    sys.exit(main())
