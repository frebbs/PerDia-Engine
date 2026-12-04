#!/usr/bin/env python3
"""
tools/make_loop.py: cut a seamless music loop out of a generated track.

    ~/ai/ComfyUI/.venv/bin/python -I tools/make_loop.py IN.flac OUT.ogg --bpm 128 --start-bar 8 --bars 16

The loop is bars [start, start + bars) of the track. To hide the seam, the
audio that FOLLOWS the loop (the next beat) is crossfaded into the loop's
first beat. When the game wraps from the loop's last sample back to its
first, it therefore hears the music carry on as it originally did, while
it fades into the loop's start. Cuts land on bar lines, so the beat stays
on time. The peak is normalised to -3 dBFS. Output: Ogg Vorbis (quality 5), 48 kHz stereo, which the game
decodes with stb_vorbis at start-up.
"""
import argparse
import os
import subprocess
import sys
import tempfile

import numpy as np
import soundfile as sf

PEAK_TARGET = 0.71   # -3 dBFS: Vorbis overshoots by up to ~2 dB on sharp drums


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--bpm", type=float, required=True)
    ap.add_argument("--start-bar", type=int, default=8)
    ap.add_argument("--bars", type=int, default=16)
    ap.add_argument("--xfade-beats", type=float, default=1.0)
    args = ap.parse_args()

    audio, rate = sf.read(args.src, dtype="float32", always_2d=True)
    if rate != 48000 or audio.shape[1] != 2:
        print(f"expected 48 kHz stereo, got {rate} Hz x {audio.shape[1]}", file=sys.stderr)
        return 1

    beat = 60.0 / args.bpm * rate                 # samples per beat (not a whole number)
    start = round(args.start_bar * 4 * beat)
    end = round((args.start_bar + args.bars) * 4 * beat)
    xf = round(args.xfade_beats * beat)
    if end + xf > len(audio):
        print(f"loop + crossfade ({end + xf}) runs past the track ({len(audio)})", file=sys.stderr)
        return 1

    loop = audio[start:end].copy()
    # Equal-power crossfade: the loop's start fades IN while the music that
    # followed the loop's end fades OUT (cos/sin keep the loudness steady).
    t = np.linspace(0.0, np.pi / 2, xf, dtype=np.float32)[:, None]
    loop[:xf] = loop[:xf] * np.sin(t) + audio[end:end + xf] * np.cos(t)

    # Generated tracks peak at full scale, and Vorbis encoding overshoots a
    # little, which would clip when decoded. Bring the peak to -3 dBFS.
    peak = float(np.abs(loop).max())
    if peak > PEAK_TARGET:
        loop *= PEAK_TARGET / peak

    with tempfile.TemporaryDirectory() as tmp:
        wav = os.path.join(tmp, "loop.wav")
        sf.write(wav, loop, rate, subtype="FLOAT")
        subprocess.run(["ffmpeg", "-y", "-v", "error", "-i", wav, "-c:a", "libvorbis",
                        "-q:a", "5", args.dst], check=True)
    print(f"{args.dst}: bars {args.start_bar}-{args.start_bar + args.bars} "
          f"({len(loop) / rate:.2f} s), crossfade {args.xfade_beats} beat")
    return 0


if __name__ == "__main__":
    sys.exit(main())
