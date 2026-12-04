#!/usr/bin/env python3
"""
tools/clean_corners.py: paint out the stray glyph a generator leaves in a corner.

    ~/ai/ComfyUI/.venv/bin/python -I tools/clean_corners.py IN.png OUT.png

Z-Image-Turbo sometimes draws a faint "pill" or watermark-like mark in a
corner of the image (usually the bottom right). tools/process_sprite.py trims
to ALL visible content, so such a mark stretches the crop and pushes the
sprite off centre. This tool finds every separate blob of light (a "connected
component" of pixels brighter than the trim level) and blacks out the ones
that lie ENTIRELY inside a small box in one of the four corners. The sprite
itself is never in such a box, so it is left alone. Run it before
process_sprite.py; it prints what it removed (nothing, for most images).
"""
import sys

import numpy as np
from PIL import Image
from scipy import ndimage

LEVEL = 0.04          # brightness that counts as content (as process_sprite.py's TRIM_ALPHA)
BOX_W, BOX_H = 0.14, 0.10   # the corner box, as a fraction of the image's width and height


def main() -> int:
    src, dst = sys.argv[1], sys.argv[2]
    img = Image.open(src).convert("RGB")
    rgb = np.asarray(img).copy()
    peak = rgb.max(axis=2).astype(np.float32) / 255.0
    H, W = peak.shape
    labels, count = ndimage.label(peak > LEVEL)
    bw, bh = int(W * BOX_W), int(H * BOX_H)
    removed = []
    # find_objects gives each blob's bounding box as a pair of slices (rows, columns).
    for i, box in enumerate(ndimage.find_objects(labels), start=1):
        y0, y1, x0, x1 = box[0].start, box[0].stop, box[1].start, box[1].stop
        in_x = x1 <= bw or x0 >= W - bw
        in_y = y1 <= bh or y0 >= H - bh
        if in_x and in_y:
            rgb[labels == i] = 0
            removed.append((x0, y0, x1, y1))
    Image.fromarray(rgb, "RGB").save(dst)
    print(f"{dst}: removed {len(removed)} corner blob(s) {removed}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
