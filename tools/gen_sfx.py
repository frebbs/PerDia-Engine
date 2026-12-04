#!/usr/bin/env python3
"""
tools/gen_sfx.py: generate sound-effect candidates with Stable Audio Open 1.0
on the local ComfyUI and turn them into game-ready WAV files.

    ~/ai/ComfyUI/.venv/bin/python -I tools/gen_sfx.py [--only NAME] [--variants abc]

For every sound in SOUNDS below and every variant letter, it:
  1. sends a Stable Audio Open graph to http://127.0.0.1:8188 (seed = BASE_SEED
     + sound index * 10 + variant index, so every file is reproducible),
  2. trims the silence before the sound starts (-40 dB threshold),
  3. cuts it to the sound's maximum length and fades the last quarter out
     (generated sounds often don't decay by themselves),
  4. mixes to mono, resamples 44.1 -> 48 kHz, normalises its LOUDNESS (RMS
     to -18 dBFS) with the peak capped at -1 dBFS, so one loud click can't
     leave the rest of the sound quiet,
  5. writes assets/sfx/<variant>/<name>.wav (16-bit).
The raw generations stay in ComfyUI/output/audio/perdia_sfx_<name>_<v>_00001.flac
and are reused (only re-processed) unless --regen is given.
"""
import argparse
import json
import os
import sys
import time
import urllib.request

import numpy as np
import soundfile as sf
from scipy.signal import resample_poly

COMFY = "http://127.0.0.1:8188"
# Where ComfyUI is installed: the COMFYUI_DIR environment variable, or ~/ai/ComfyUI.
COMFYUI_DIR = os.environ.get("COMFYUI_DIR", os.path.expanduser("~/ai/ComfyUI"))
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASE_SEED = 4000
RMS_TARGET = 0.126   # -18 dBFS
PEAK_LIMIT = 0.89    # -1 dBFS
NEGATIVE = "music, melody, speech, voice, singing, low quality, muffled, hum, background noise"

# name (matches sfx_name() in src/audio/sfx.c), seconds to generate, max length kept, prompt
SOUNDS = [
    ("player_shot", 2.0, 0.35,
     "retro sci-fi laser blaster shot, short sharp zap, single shot, clean, punchy, arcade space shooter"),
    ("enemy_shot", 2.0, 0.45,
     "alien plasma gun shot, low pitched descending zap, single shot, sci-fi weapon, ominous"),
    ("enemy_explode", 3.0, 0.8,
     "small sci-fi explosion, short crunchy digital blast, alien ship destroyed, arcade game"),
    ("player_explode", 5.0, 2.2,
     "big spaceship explosion, deep rumbling boom with crackling debris, sci-fi, dramatic"),
    ("bullet_clash", 2.0, 0.3,
     "short sci-fi energy impact, two lasers colliding, bright metallic spark zap"),
    ("ground_fizzle", 2.0, 0.45,
     "short electric fizzle, energy bolt dissipating with a sizzle, sci-fi, soft"),
    ("wave_start", 4.0, 1.6,
     "sci-fi alert, dark rising synth whoosh, futuristic warning, alien attack incoming"),
    ("wave_clear", 4.0, 2.0,
     "sci-fi success sound, bright synth power up chime, arcade level complete"),
]


def post(path, payload):
    req = urllib.request.Request(COMFY + path, data=json.dumps(payload).encode(),
                                 headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req) as r:
        return json.load(r)


def get(path):
    with urllib.request.urlopen(COMFY + path) as r:
        return json.load(r)


def generate(prefix, prompt, seconds, seed):
    graph = {
        "1": {"class_type": "CheckpointLoaderSimple",
              "inputs": {"ckpt_name": "stable-audio-open-1.0.safetensors"}},
        "2": {"class_type": "CLIPLoader",
              "inputs": {"clip_name": "t5_base.safetensors", "type": "stable_audio", "device": "default"}},
        "3": {"class_type": "CLIPTextEncode", "inputs": {"clip": ["2", 0], "text": prompt}},
        "4": {"class_type": "CLIPTextEncode", "inputs": {"clip": ["2", 0], "text": NEGATIVE}},
        "5": {"class_type": "ConditioningStableAudio",
              "inputs": {"positive": ["3", 0], "negative": ["4", 0],
                         "seconds_start": 0.0, "seconds_total": seconds}},
        "6": {"class_type": "EmptyLatentAudio", "inputs": {"seconds": seconds, "batch_size": 1}},
        "7": {"class_type": "KSampler",
              "inputs": {"model": ["1", 0], "positive": ["5", 0], "negative": ["5", 1],
                         "latent_image": ["6", 0], "seed": seed, "steps": 100, "cfg": 7.0,
                         "sampler_name": "dpmpp_3m_sde_gpu", "scheduler": "exponential",
                         "denoise": 1.0}},
        "8": {"class_type": "VAEDecodeAudio", "inputs": {"samples": ["7", 0], "vae": ["1", 2]}},
        "9": {"class_type": "SaveAudioAdvanced",
              "inputs": {"audio": ["8", 0], "filename_prefix": "audio/" + prefix, "format": "flac"}},
    }
    pid = post("/prompt", {"prompt": graph})["prompt_id"]
    t0 = time.time()
    while time.time() - t0 < 600:
        time.sleep(1)
        hist = get("/history/" + pid)
        if pid in hist:
            entry = hist[pid]
            if entry.get("status", {}).get("status_str") == "error":
                raise RuntimeError(json.dumps(entry["status"])[:2000])
            for out in entry.get("outputs", {}).values():
                for a in out.get("audio", []):
                    return f"{COMFYUI_DIR}/output/{a['subfolder']}/{a['filename']}"
    raise RuntimeError("timed out")


def process(src, dst, max_len):
    audio, rate = sf.read(src, dtype="float32", always_2d=True)
    mono = audio.mean(axis=1)
    peak = np.abs(mono).max()
    if peak < 1e-4:
        raise RuntimeError("silent")
    # Start where the sound first rises above -40 dB of its peak (a few ms early).
    above = np.nonzero(np.abs(mono) > peak * 0.01)[0]
    start = max(0, above[0] - int(0.003 * rate))
    mono = mono[start:start + int(max_len * rate)]
    # Also end early if it has died away (last point above -50 dB).
    above = np.nonzero(np.abs(mono) > peak * 0.003)[0]
    mono = mono[:above[-1] + 1]
    fade = len(mono) // 4
    mono[-fade:] *= np.linspace(1.0, 0.0, fade, dtype=np.float32) ** 2
    mono = resample_poly(mono, 160, 147).astype(np.float32)   # 44100 * 160/147 = 48000
    rms = float(np.sqrt(np.mean(mono ** 2)))
    gain = min(RMS_TARGET / max(rms, 1e-6), PEAK_LIMIT / float(np.abs(mono).max()))
    mono *= gain
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    sf.write(dst, mono, 48000, subtype="PCM_16")
    return len(mono) / 48000


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--only")
    ap.add_argument("--variants", default="abc")
    ap.add_argument("--regen", action="store_true", help="generate again even if the raw file exists")
    args = ap.parse_args()
    for si, (name, gen_s, max_len, prompt) in enumerate(SOUNDS):
        if args.only and name != args.only:
            continue
        for vi, v in enumerate(args.variants):
            seed = BASE_SEED + si * 10 + "abcdefgh".index(v)
            t0 = time.time()
            raw = f"{COMFYUI_DIR}/output/audio/perdia_sfx_{name}_{v}_00001.flac"
            if args.regen or not os.path.exists(raw):
                raw = generate(f"perdia_sfx_{name}_{v}", prompt, gen_s, seed)
            dst = os.path.join(ROOT, "assets", "sfx", v, name + ".wav")
            length = process(raw, dst, max_len)
            print(f"{v}/{name}.wav  seed {seed}  {length:.2f}s  ({time.time() - t0:.0f}s)  <- {raw}",
                  flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
