#!/usr/bin/env python3
"""
tools/cutout.py: cut a space object (planet, moon) out of its black background
into a 4x-detail RGBA image at two sizes (M12: living space, 4K art)

Run with ComfyUI's Python:
    ~/ai/ComfyUI/.venv/bin/python -I tools/cutout.py GENERATED.png OUT_1080.png OUT_4K.png \
        --master UPSCALED_X4.png --size1080 768 --size4k 1536

Alpha is the MAXIMUM of two masks:
  * BiRefNet's foreground mask (run on the CPU: it has no GPU kernel on this
    ROCm build): solid over the whole body, so the planet's night side hides
    the stars behind it instead of letting them shine through;
  * the image's own brightness (as tools/process_sprite.py does for the
    neon sprites): keeps faint glows, atmospheres and thin rings that the
    segmenter misses.
The colour comes from the 4x master (tools/upscale.py) for detail; the mask
is computed on the original and scaled up smoothly. Then: trim to the
object with a small margin, square it, and write the two sizes (longest
side --size1080 / --size4k), premultiplication is the game's job.
"""
import argparse
import os
import subprocess
import sys
import numpy as np
from PIL import Image

# Where ComfyUI is installed: the COMFYUI_DIR environment variable, or ~/ai/ComfyUI.
COMFYUI_DIR = os.environ.get("COMFYUI_DIR", os.path.expanduser("~/ai/ComfyUI"))
BIREFNET = os.path.join(COMFYUI_DIR, "models/background_removal/birefnet.safetensors")


def load16(path):
    size = subprocess.run(["magick", "identify", "-format", "%w %h", path],
                          check=True, capture_output=True, text=True).stdout.split()
    w, h = int(size[0]), int(size[1])
    raw = subprocess.run(["magick", path, "-depth", "16", "-endian", "MSB", "rgb:-"],
                         check=True, capture_output=True).stdout
    return np.frombuffer(raw, dtype=">u2").reshape(h, w, 3).astype(np.float32) / 65535.0


def birefnet_mask(rgb):
    sys.path.insert(0, COMFYUI_DIR)
    import comfy.cli_args
    comfy.cli_args.args.cpu = True          # before anything else from comfy
    import torch
    import comfy.bg_removal_model
    model = comfy.bg_removal_model.load(BIREFNET)
    t = torch.from_numpy(np.ascontiguousarray(rgb))[None]
    with torch.no_grad():
        m = model.encode_image(t)[0]
    m = m.float().cpu().numpy()
    while m.ndim > 2:
        m = m[..., 0] if m.shape[-1] in (1, 3) else m[0]
    # The mask must mark the object (the centre) as foreground, not the corners.
    h, w = m.shape
    if m[h // 2 - 8:h // 2 + 8, w // 2 - 8:w // 2 + 8].mean() < m[:16, :16].mean():
        m = 1.0 - m
    return np.clip(m, 0.0, 1.0)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("out1080")
    ap.add_argument("out4k")
    ap.add_argument("--master", required=True)
    ap.add_argument("--size1080", type=int, default=768)
    ap.add_argument("--size4k", type=int, default=1536)
    a = ap.parse_args()

    small = load16(a.src)
    mask = birefnet_mask(small)
    if mask.shape != small.shape[:2]:
        mask = np.asarray(Image.fromarray(mask, mode="F").resize((small.shape[1], small.shape[0]), Image.BILINEAR))
    lum = small.max(axis=-1)
    glow = np.clip((lum - 0.04) / 0.10, 0.0, 1.0)          # faint light: partly opaque (above the noise floor)
    # Only light NEAR the object counts (its bounding box plus 15 %), so stray
    # background noise can't stretch the trim to the whole frame.
    ys, xs = np.where(mask > 0.3)
    hy, hx = int((ys.max() - ys.min()) * 0.15) + 4, int((xs.max() - xs.min()) * 0.15) + 4
    near = np.zeros_like(mask)
    near[max(ys.min() - hy, 0):ys.max() + hy, max(xs.min() - hx, 0):xs.max() + hx] = 1.0
    alpha_small = np.maximum(mask, glow * near)
    cover = float((mask > 0.5).mean())
    corners = float(max(mask[:32, :32].mean(), mask[:32, -32:].mean(), mask[-32:, :32].mean(), mask[-32:, -32:].mean()))
    print(f"mask: covers {cover * 100:.1f}% of the image, corners {corners:.3f}")
    if not (0.002 < cover < 0.95) or corners > 0.1:
        print("mask looks wrong: refusing", file=sys.stderr)
        sys.exit(1)

    big = load16(a.master)
    H, W = big.shape[:2]
    alpha = np.asarray(Image.fromarray(alpha_small.astype(np.float32), mode="F").resize((W, H), Image.BICUBIC))
    alpha = np.clip(alpha, 0.0, 1.0)

    # Trim to the object (alpha > 2 %) with a 3 % margin, then square it.
    ys, xs = np.where(alpha > 0.05)
    y0, y1, x0, x1 = ys.min(), ys.max() + 1, xs.min(), xs.max() + 1
    side = int(max(y1 - y0, x1 - x0) * 1.06)
    cy, cx = (y0 + y1) // 2, (x0 + x1) // 2
    rgba = np.zeros((side, side, 4), dtype=np.float32)
    sy0, sx0 = cy - side // 2, cx - side // 2
    yy0, xx0 = max(sy0, 0), max(sx0, 0)
    yy1, xx1 = min(sy0 + side, H), min(sx0 + side, W)
    rgba[yy0 - sy0:yy1 - sy0, xx0 - sx0:xx1 - sx0, :3] = big[yy0:yy1, xx0:xx1]
    rgba[yy0 - sy0:yy1 - sy0, xx0 - sx0:xx1 - sx0, 3] = alpha[yy0:yy1, xx0:xx1]

    for size, out in ((a.size4k, a.out4k), (a.size1080, a.out1080)):
        chans = [np.asarray(Image.fromarray(rgba[..., c], mode="F").resize((size, size), Image.LANCZOS)) for c in range(4)]
        img = np.clip(np.stack(chans, axis=-1), 0.0, 1.0)
        Image.fromarray((img * 255.0 + 0.5).astype(np.uint8), mode="RGBA").save(out)
        print(f"{out}: {size}x{size}")


if __name__ == "__main__":
    main()
