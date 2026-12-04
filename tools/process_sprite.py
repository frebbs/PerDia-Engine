#!/usr/bin/env python3
"""
tools/process_sprite.py: turn a generated "neon on black" image into a game sprite.

Run it with ComfyUI's Python (it has numpy + Pillow):
    ~/ai/ComfyUI/.venv/bin/python -I tools/process_sprite.py IN.png OUT.png [--size 256]

What it does, and why:
  1. ALPHA FROM BRIGHTNESS. Neon art on a black background needs no cut-out
     model: how bright a pixel is IS how opaque it is. alpha = the pixel's
     brightest channel (minus a small noise floor, so the "black" really is
     transparent). The colour is then stored at full brightness ("straight"
     alpha). The game premultiplies on load (render/texture.c), which gives
     back the original glow on any background, and adds light rather than
     painting black boxes.
  2. TRIM to the visible content plus a small margin, centred horizontally on
     the content (the designs are symmetrical).
  3. RESIZE so the longest side is --size pixels (Lanczos). 256 px covers an
     ~110-unit sprite even at 4K (110 * 2 = 220 px).
"""
import argparse
import sys

import numpy as np
from PIL import Image

NOISE_FLOOR = 0.035   # brightness treated as pure black (generator noise)
TRIM_ALPHA = 0.04     # alpha that counts as "content" when trimming
MARGIN = 0.04         # margin around the content, as a fraction of its size


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--size", type=int, default=256)
    args = ap.parse_args()

    # Pillow reads 16-bit RGB PNGs poorly, so normalise to 8-bit RGB first.
    rgb = np.asarray(Image.open(args.src).convert("RGB"), dtype=np.float32) / 255.0

    peak = rgb.max(axis=2)                                  # brightest channel
    alpha = np.clip((peak - NOISE_FLOOR) / (1.0 - NOISE_FLOOR), 0.0, 1.0)
    straight = rgb / np.maximum(peak, 1e-4)[..., None]      # colour at full brightness

    ys, xs = np.nonzero(alpha > TRIM_ALPHA)
    if len(xs) == 0:
        print("no content found", file=sys.stderr)
        return 1
    x0, x1, y0, y1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
    w, h = x1 - x0, y1 - y0
    m = int(max(w, h) * MARGIN)
    # Symmetric around the content's centre, so the sprite's middle is the ship's middle.
    cx = (x0 + x1) // 2
    half_w = w // 2 + m
    x0, x1 = cx - half_w, cx + half_w
    y0, y1 = y0 - m, y1 + m
    H, W = alpha.shape
    # Content that TOUCHES the image's edge was cut off by the generator:
    # refuse it. Content that is merely close (only the margin runs off the
    # image) is fine: pad with transparent black so the margin fits. (The moth
    # was refused here before 2026-11-28 and never reached the game.)
    raw_x0, raw_x1, raw_y0, raw_y1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
    if raw_x0 == 0 or raw_y0 == 0 or raw_x1 == W or raw_y1 == H:
        print(f"content touches the edge: {raw_x0},{raw_y0} {raw_x1},{raw_y1}", file=sys.stderr)
        return 1
    pad = max(0, -x0, -y0, x1 - W, y1 - H)
    if pad > 0:
        alpha = np.pad(alpha, pad)
        straight = np.pad(straight, ((pad, pad), (pad, pad), (0, 0)))
        x0, x1, y0, y1 = x0 + pad, x1 + pad, y0 + pad, y1 + pad

    rgba = np.dstack([straight, alpha])[y0:y1, x0:x1]
    img = Image.fromarray((rgba * 255.0 + 0.5).astype(np.uint8), "RGBA")
    scale = args.size / max(img.size)
    new_size = (max(1, round(img.size[0] * scale)), max(1, round(img.size[1] * scale)))
    img = img.resize(new_size, Image.LANCZOS)
    img.save(args.dst, optimize=True)
    print(f"{args.dst}: crop ({x0},{y0})-({x1},{y1}) of {W}x{H} -> {new_size[0]}x{new_size[1]}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
