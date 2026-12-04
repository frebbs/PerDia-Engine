#!/usr/bin/env python3
"""
tools/video_to_atlas.py: bake a short video clip into ONE frame atlas the game can draw.

    ~/ai/ComfyUI/.venv/bin/python -I tools/video_to_atlas.py FRAMES_DIR_OR_VIDEO assets/video/NAME \
        --size 384x216 --step 1 --frames 48 --loop 12 --fps 12

The game ships no video decoder (TECH_DEBT.md TD-004): a generated clip is
cut into frames at asset time, and the frames are packed into one PNG, the
"atlas". The game loads that PNG as one texture and draws one cell of it at
a time. Two files come out:

    NAME.png   the frames in a grid, row-major: frame 0 is the top-left cell,
               frame 1 the cell to its right, and so on, row after row
    NAME.txt   one line: "<cols> <rows> <frames> <fps> <frame_w> <frame_h>"

So the game finds frame i at column (i % cols), row (i / cols), without
knowing anything else about the clip. The last row may have empty (black)
cells when the frame count doesn't fill the grid.

Why the limits: a texture costs width x height x 4 bytes of video memory
however well the PNG compresses on disk, and 4096 x 4096 is a size every
GPU the game targets can load. So frames are kept small and few, and the
tool stops when the grid would not fit; it prints both costs at the end.

--loop N makes a clip repeat without a jump (TD-005: the video model can't
be told "end where you started"). The tool reads N frames MORE than it
keeps. Those N extra frames are what followed the loop's last frame, and
they are crossfaded into the loop's first N frames: frame 0 is almost all
"what came next", frame N-1 almost all "the start". When the game wraps
from the last frame to frame 0, the picture therefore carries on as it
originally did while it fades into the beginning (the same trick as
tools/make_loop.py uses for music). The extra frames are then dropped.
It only hides well when the camera is still and the motion is slow.

--fade-in N ramps the first N frames up from black (for a clip that plays
once and should appear out of darkness). --gain multiplies every pixel
(under 1 darkens). --gamma G raises every pixel (as 0..1) to the power G:
the game's backdrops are nearly black, which the video model handles badly,
so a clip is generated from a start image lifted with the power 1/G, and
--gamma G undoes exactly that lift on the way into the atlas.

Needs Pillow and numpy (ComfyUI's Python has both) and, for a video file
as input, ffmpeg on the PATH.
"""
import argparse
import math
import os
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

MAX_SIDE = 4096          # the largest atlas side the game accepts
IMAGE_TYPES = (".png", ".jpg", ".jpeg", ".webp")


def list_frames(src: str, tmp: str) -> list[str]:
    """Returns the clip's frame files in order. A video is first unpacked into tmp."""
    if os.path.isdir(src):
        names = sorted(n for n in os.listdir(src) if n.lower().endswith(IMAGE_TYPES))
        return [os.path.join(src, n) for n in names]
    # A video file: let ffmpeg write every frame as a PNG. "-fps_mode passthrough"
    # keeps the clip's own frames (no duplicating or dropping to reach a frame rate).
    subprocess.run(["ffmpeg", "-loglevel", "error", "-i", src, "-fps_mode", "passthrough",
                    os.path.join(tmp, "f_%05d.png")], check=True)
    return [os.path.join(tmp, n) for n in sorted(os.listdir(tmp))]


def load_frame(path: str, w: int, h: int) -> np.ndarray:
    """One frame as float RGB (h, w, 3), cropped to the target shape and scaled down."""
    im = Image.open(path).convert("RGB")
    # Crop the centre to the target aspect ratio first, so nothing is squashed.
    want = w / h
    if im.width / im.height > want:                    # too wide: trim the sides
        new_w = round(im.height * want)
        left = (im.width - new_w) // 2
        im = im.crop((left, 0, left + new_w, im.height))
    else:                                              # too tall: trim top and bottom
        new_h = round(im.width / want)
        top = (im.height - new_h) // 2
        im = im.crop((0, top, im.width, top + new_h))
    im = im.resize((w, h), Image.LANCZOS)
    return np.asarray(im, dtype=np.float32)


def close_loop(frames: list[np.ndarray], n: int) -> list[np.ndarray]:
    """Crossfades the last n frames into the first n and drops them (see the top of the file)."""
    keep = len(frames) - n
    out = frames[:keep]
    for i in range(n):
        # t runs from just above 0 to just under 1: never exactly 0 or 1, so
        # no frame of the blend is a plain copy of a frame next to it.
        t = (i + 1) / (n + 1)
        out[i] = frames[keep + i] * (1.0 - t) + frames[i] * t
    return out


def pick_grid(count: int, w: int, h: int, cols: int) -> tuple[int, int]:
    """Columns and rows for count cells of w x h, as square as fits in MAX_SIDE."""
    max_cols = MAX_SIDE // w
    if cols == 0:
        # The squarest grid in pixels: cols * w is about rows * h.
        cols = max(1, min(max_cols, round(math.sqrt(count * h / w))))
        # Prefer a column count that leaves no empty cells, when one is close by.
        for c in (cols, cols + 1, cols - 1, cols + 2):
            if 1 <= c <= max_cols and count % c == 0:
                cols = c
                break
    rows = math.ceil(count / cols)
    if cols * w > MAX_SIDE or rows * h > MAX_SIDE:
        sys.exit(f"{count} frames of {w}x{h} need {cols * w}x{rows * h}: over {MAX_SIDE}x{MAX_SIDE}. "
                 "Use fewer or smaller frames.")
    return cols, rows


def step_size(a: np.ndarray, b: np.ndarray) -> float:
    """How different two frames are: the mean absolute pixel difference (0-255)."""
    return float(np.abs(a - b).mean())


def main() -> int:
    ap = argparse.ArgumentParser(description="Bake video frames into one atlas PNG + a one-line text file.")
    ap.add_argument("src", help="a folder of frame images (sorted by name) or a video file")
    ap.add_argument("dst", help="output path without extension: writes DST.png and DST.txt")
    ap.add_argument("--size", default="480x270", help="frame size in the atlas, WxH (default 480x270)")
    ap.add_argument("--start", type=int, default=0, help="first source frame to use (default 0)")
    ap.add_argument("--step", type=int, default=1, help="use every STEP-th source frame (default 1)")
    ap.add_argument("--frames", type=int, default=0, help="frames to keep in the atlas (default: all there are)")
    ap.add_argument("--loop", type=int, default=0, help="crossfade N extra frames into the first N (seamless loop)")
    ap.add_argument("--fade-in", type=int, default=0, help="ramp the first N frames up from black")
    ap.add_argument("--gain", type=float, default=1.0, help="multiply every pixel (under 1 darkens)")
    ap.add_argument("--gamma", type=float, default=1.0, help="raise every pixel (0..1) to this power (over 1 darkens)")
    ap.add_argument("--fps", type=int, default=12, help="playback rate written to the text file (default 12)")
    ap.add_argument("--cols", type=int, default=0, help="force the number of columns (default: squarest grid)")
    args = ap.parse_args()

    w, h = (int(v) for v in args.size.lower().split("x"))
    dst = args.dst[:-4] if args.dst.lower().endswith(".png") else args.dst

    # The temporary folder (only used for a video input) is removed again when
    # the "with" block ends, so every frame is loaded inside it.
    with tempfile.TemporaryDirectory() as tmp:
        paths = list_frames(args.src, tmp)[args.start::args.step]
        available = len(paths) - args.loop
        count = args.frames if args.frames > 0 else available
        if count < 1 or count > available or args.loop > count:
            sys.exit(f"asked for {count} frames + {args.loop} to crossfade, "
                     f"but the source has {len(paths)} (after --start/--step)")
        frames = [load_frame(p, w, h) for p in paths[:count + args.loop]]

    if args.loop:
        frames = close_loop(frames, args.loop)
    if args.gamma != 1.0:
        frames = [255.0 * np.power(np.clip(f, 0, 255) / 255.0, args.gamma) for f in frames]
    if args.gain != 1.0:
        frames = [f * args.gain for f in frames]
    for i in range(min(args.fade_in, len(frames))):
        frames[i] = frames[i] * ((i + 1) / (args.fade_in + 1))

    # Paste the frames into the grid. The atlas starts black, so unused cells
    # in the last row stay black.
    cols, rows = pick_grid(count, w, h, args.cols)
    atlas = np.zeros((rows * h, cols * w, 3), dtype=np.uint8)
    for i, f in enumerate(frames):
        x, y = (i % cols) * w, (i // cols) * h
        atlas[y:y + h, x:x + w] = np.clip(f + 0.5, 0, 255).astype(np.uint8)
    Image.fromarray(atlas).save(dst + ".png", optimize=True)
    with open(dst + ".txt", "w", encoding="ascii") as fh:
        fh.write(f"{cols} {rows} {count} {args.fps} {w} {h}\n")

    # Report what it costs, and how well the loop closes: the step from the
    # last frame back to the first should be no bigger than an ordinary step.
    steps = [step_size(frames[i], frames[i + 1]) for i in range(count - 1)]
    seam = step_size(frames[-1], frames[0])
    lum = [float(f.mean()) for f in frames]
    disk = os.path.getsize(dst + ".png")
    vram = cols * w * rows * h * 4
    print(f"{dst}.png: {cols}x{rows} cells of {w}x{h} = {cols * w}x{rows * h}, {count} frames at {args.fps} fps "
          f"({count / args.fps:.2f} s)")
    print(f"  disk {disk / 1e6:.2f} MB, VRAM {vram / 1e6:.1f} MB (RGBA8)")
    print(f"  brightness (mean of 0-255): first {lum[0]:.1f}, lowest {min(lum):.1f}, highest {max(lum):.1f}")
    if steps:
        print(f"  frame-to-frame step: mean {sum(steps) / len(steps):.2f}, largest {max(steps):.2f}; "
              f"last-to-first step {seam:.2f}" + (" (the loop seam)" if args.loop else " (not a loop)"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
