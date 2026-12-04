#!/usr/bin/env python3
"""
tools/upscale.py: enlarge a generated image 4x with Real-ESRGAN (M12: 4K art)

Run with ComfyUI's Python (torch + spandrel, the same upscaler ComfyUI uses):
    ~/ai/ComfyUI/.venv/bin/python -I tools/upscale.py IN.png OUT.png [--model PATH] [--tile 512]

The generator makes 1280x720 (backgrounds) or 1024x1024 (sprites) images.
Real-ESRGAN redraws them at 4x (5120x2880 / 4096x4096) with real detail
instead of the blur a plain resize gives; the processing tools then shrink
that master to exactly 3840x2160 (4K) AND 1920x1080, so the 1080p version
is sharper too (it's made from more pixels, not stretched up from 720p).

The image is upscaled in overlapping TILES so a big image never needs all
of the GPU's memory at once (ComfyUI may be holding some of it); the overlap
is cut away when the tiles are put back together, so no seams show.
Input and output are 16-bit (the generator's 16-bit output read with
ImageMagick, as in process_background.py), so faint glows don't band.
"""
import argparse
import os
import subprocess
import numpy as np
import torch
import spandrel

# Where ComfyUI is installed: the COMFYUI_DIR environment variable, or ~/ai/ComfyUI.
COMFYUI_DIR = os.environ.get("COMFYUI_DIR", os.path.expanduser("~/ai/ComfyUI"))
DEFAULT_MODEL = os.path.join(COMFYUI_DIR, "models/upscale_models/RealESRGAN_x4.pth")


def load(path):
    size = subprocess.run(["magick", "identify", "-format", "%w %h", path],
                          check=True, capture_output=True, text=True).stdout.split()
    w, h = int(size[0]), int(size[1])
    raw = subprocess.run(["magick", path, "-depth", "16", "-endian", "MSB", "rgb:-"],
                         check=True, capture_output=True).stdout
    return np.frombuffer(raw, dtype=">u2").reshape(h, w, 3).astype(np.float32) / 65535.0


def save16(path, rgb):
    h, w, _ = rgb.shape
    raw = (np.clip(rgb, 0.0, 1.0) * 65535.0 + 0.5).astype(">u2").tobytes()
    subprocess.run(["magick", "-size", f"{w}x{h}", "-depth", "16", "-endian", "MSB", "rgb:-", path],
                   input=raw, check=True)


def upscale(model, rgb, tile, pad, device):
    h, w, _ = rgb.shape
    s = model.scale
    out = np.zeros((h * s, w * s, 3), dtype=np.float32)
    for y0 in range(0, h, tile):
        for x0 in range(0, w, tile):
            y1, x1 = min(y0 + tile, h), min(x0 + tile, w)
            # The tile plus 'pad' pixels of context on every side (clamped to the image).
            py0, px0 = max(y0 - pad, 0), max(x0 - pad, 0)
            py1, px1 = min(y1 + pad, h), min(x1 + pad, w)
            part = torch.from_numpy(np.ascontiguousarray(rgb[py0:py1, px0:px1].transpose(2, 0, 1)))[None].to(device)
            with torch.no_grad():
                res = model(part)[0].clamp(0, 1).permute(1, 2, 0).float().cpu().numpy()
            # Keep only the tile's own area (drop the context border).
            oy, ox = (y0 - py0) * s, (x0 - px0) * s
            out[y0 * s:y1 * s, x0 * s:x1 * s] = res[oy:oy + (y1 - y0) * s, ox:ox + (x1 - x0) * s]
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("--model", default=DEFAULT_MODEL)
    ap.add_argument("--tile", type=int, default=384)
    ap.add_argument("--pad", type=int, default=16)
    a = ap.parse_args()
    device = "cuda" if torch.cuda.is_available() else "cpu"   # ROCm shows up as "cuda" in torch
    model = spandrel.ModelLoader().load_from_file(a.model).eval().to(device)
    rgb = load(a.src)
    big = upscale(model, rgb, a.tile, a.pad, device)
    save16(a.dst, big)
    print(f"{a.dst}: {rgb.shape[1]}x{rgb.shape[0]} -> {big.shape[1]}x{big.shape[0]} on {device}")


if __name__ == "__main__":
    main()
