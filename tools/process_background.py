#!/usr/bin/env python3
"""
tools/process_background.py: make a generated space image a game background
that MATCHES the others (M10: a background per wave, crossfading).

Run with ComfyUI's Python (numpy + Pillow):
    ~/ai/ComfyUI/.venv/bin/python -I tools/process_background.py IN.png OUT.png --ref assets/backgrounds/nebula.png

Backgrounds change every wave, so none may be much brighter, more contrasty
or more colourful than the others (user: "not a dark background and the next
a light one"). Working in YCbCr (brightness + two colour axes) so the hue never
shifts:
  1. BRIGHTNESS: scale Y so the mean matches the reference.
  2. HIGHLIGHTS: compress Y above a knee with a soft curve, so a bright
     nebula core can't get much brighter than the reference's brightest parts.
  3. COLOUR: scale the chroma (Cb, Cr) so the average saturation moves HALF
     way to the reference's: themes keep their colour, but none is louder.
  4. Resize to 1920x1080 (or --size, M12: 3840x2160 for 4K; Lanczos, in float),
     dither to 8-bit RGB.
"""
import argparse
import subprocess
import numpy as np
from PIL import Image

KNEE = 0.14     # Y above this is compressed...
CEILING = 0.30  # ...and approaches (never passes) this


def load(path):
    """The generator writes 16-bit PNGs. Pillow turns 16-bit RGB into 8-bit
    badly (the faint glows came out as hard contour bands), so ImageMagick
    hands over the raw 16-bit samples instead (big-endian, 3 per pixel)."""
    size = subprocess.run(["magick", "identify", "-format", "%w %h", path],
                          check=True, capture_output=True, text=True).stdout.split()
    w, h = int(size[0]), int(size[1])
    raw = subprocess.run(["magick", path, "-depth", "16", "-endian", "MSB", "rgb:-"], check=True, capture_output=True).stdout
    return np.frombuffer(raw, dtype=">u2").reshape(h, w, 3).astype(np.float32) / 65535.0


def to_ycc(rgb):
    y = 0.299 * rgb[..., 0] + 0.587 * rgb[..., 1] + 0.114 * rgb[..., 2]
    return y, rgb[..., 2] - y, rgb[..., 0] - y   # Y, (B-Y), (R-Y)


def from_ycc(y, cb, cr):
    r = cr + y
    b = cb + y
    g = (y - 0.299 * r - 0.114 * b) / 0.587
    return np.clip(np.stack([r, g, b], axis=-1), 0.0, 1.0)


def chroma(cb, cr):
    return float(np.sqrt(cb * cb + cr * cr).mean())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--ref", required=True)
    ap.add_argument("--size", default="1920x1080", help="output size, e.g. 3840x2160 for the 4K version (M12)")
    a = ap.parse_args()
    out_w, out_h = (int(v) for v in a.size.split("x"))
    ry, rcb, rcr = to_ycc(load(a.ref))
    y, cb, cr = to_ycc(load(a.src))

    scale = ry.mean() / max(y.mean(), 1e-5)
    y = y * scale
    over = np.maximum(y - KNEE, 0.0)
    room = CEILING - KNEE
    y = np.where(y > KNEE, KNEE + room * over / (over + room), y)   # soft knee, asymptote CEILING

    # Chroma: same brightness scale first (keeps the hue), then half way to the ref's saturation.
    cb, cr = cb * scale, cr * scale
    target = 0.5 * chroma(cb, cr) + 0.5 * chroma(rcb, rcr)
    k = target / max(chroma(cb, cr), 1e-6)
    out = from_ycc(y, cb * k, cr * k)

    # Resize in float (one channel at a time, Pillow's 32-bit float mode), THEN
    # dither to 8 bits: a dark gradient only spans ~20 of the 256 levels, so
    # plain rounding shows steps; +-0.5 level of triangular noise hides them.
    chans = [np.asarray(Image.fromarray(out[..., c], mode="F").resize((out_w, out_h), Image.LANCZOS)) for c in range(3)]
    big = np.stack(chans, axis=-1)
    rng = np.random.default_rng(1)   # fixed seed: the same file every run
    noise = rng.random(big.shape) - rng.random(big.shape)
    img = Image.fromarray(np.clip(big * 255.0 + noise + 0.5, 0, 255).astype(np.uint8))
    img.save(a.dst)
    print(f"{a.dst}: brightness x{scale:.2f}, colour x{k:.2f}")


if __name__ == "__main__":
    main()
