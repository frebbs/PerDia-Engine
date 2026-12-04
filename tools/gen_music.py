#!/usr/bin/env python3
"""
tools/gen_music.py: generate a music loop with ACE-Step 1.5 on the local ComfyUI.

    /usr/bin/python3 tools/gen_music.py NAME --bpm 128 --bars 32 --seed 1 [--key "A minor"] [--tags "..."]

Sends the "ACE-Step 1.5 split 4B" workflow (the ComfyUI template, as an API
graph) to http://127.0.0.1:8188, waits for it, and prints the FLAC path it
wrote under ComfyUI/output/audio/. The duration is a whole number of bars
(bars x 4 beats x 60 / bpm seconds), which makes a clean loop point easier.
Seed + tags + bpm + key + duration reproduce a track: record them in
assets/SOURCES.md.
"""
import argparse
import json
import os
import sys
import time
import urllib.request

COMFY = "http://127.0.0.1:8188"
# Where ComfyUI is installed: the COMFYUI_DIR environment variable, or ~/ai/ComfyUI.
COMFYUI_DIR = os.environ.get("COMFYUI_DIR", os.path.expanduser("~/ai/ComfyUI"))

DEFAULT_TAGS = (
    "retro video game music with a modern twist: chiptune 8-bit square wave lead melody "
    "and fast arpeggios over modern synthwave production, punchy electronic drums, deep "
    "sidechained bass, lush analog synth pads, energetic arcade space shooter soundtrack, "
    "instrumental, seamless loop"
)


def post(path, payload):
    req = urllib.request.Request(COMFY + path, data=json.dumps(payload).encode(),
                                 headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req) as r:
        return json.load(r)


def get(path):
    with urllib.request.urlopen(COMFY + path) as r:
        return json.load(r)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("name")
    ap.add_argument("--bpm", type=int, default=128)
    ap.add_argument("--bars", type=int, default=32)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--key", default="A minor")
    ap.add_argument("--tags", default=DEFAULT_TAGS)
    args = ap.parse_args()

    seconds = round(args.bars * 4 * 60.0 / args.bpm, 3)
    graph = {
        "1": {"class_type": "UNETLoader",
              "inputs": {"unet_name": "acestep_v1.5_turbo.safetensors", "weight_dtype": "default"}},
        "2": {"class_type": "ModelSamplingAuraFlow", "inputs": {"model": ["1", 0], "shift": 3}},
        "3": {"class_type": "DualCLIPLoader",
              "inputs": {"clip_name1": "qwen_0.6b_ace15.safetensors",
                         "clip_name2": "qwen_4b_ace15.safetensors", "type": "ace", "device": "default"}},
        "4": {"class_type": "VAELoader", "inputs": {"vae_name": "ace_1.5_vae.safetensors"}},
        "5": {"class_type": "TextEncodeAceStepAudio1.5",
              "inputs": {"clip": ["3", 0], "tags": args.tags, "lyrics": "[Instrumental]",
                         "seed": args.seed, "bpm": args.bpm, "duration": seconds,
                         "timesignature": "4", "language": "en", "keyscale": args.key,
                         "generate_audio_codes": True, "cfg_scale": 2.0, "temperature": 0.85,
                         "top_p": 0.9, "top_k": 0, "min_p": 0.0}},
        "6": {"class_type": "ConditioningZeroOut", "inputs": {"conditioning": ["5", 0]}},
        "7": {"class_type": "EmptyAceStep1.5LatentAudio", "inputs": {"seconds": seconds, "batch_size": 1}},
        "8": {"class_type": "KSampler",
              "inputs": {"model": ["2", 0], "positive": ["5", 0], "negative": ["6", 0],
                         "latent_image": ["7", 0], "seed": args.seed, "steps": 8, "cfg": 1.0,
                         "sampler_name": "euler", "scheduler": "simple", "denoise": 1.0}},
        "9": {"class_type": "VAEDecodeAudio", "inputs": {"samples": ["8", 0], "vae": ["4", 0]}},
        "10": {"class_type": "SaveAudioAdvanced",
               "inputs": {"audio": ["9", 0], "filename_prefix": "audio/perdia_" + args.name,
                          "format": "flac"}},
    }
    t0 = time.time()
    prompt_id = post("/prompt", {"prompt": graph})["prompt_id"]
    while True:
        time.sleep(2)
        hist = get("/history/" + prompt_id)
        if prompt_id in hist:
            entry = hist[prompt_id]
            if entry.get("status", {}).get("status_str") == "error":
                print(json.dumps(entry["status"], indent=1), file=sys.stderr)
                return 1
            for out in entry.get("outputs", {}).values():
                for a in out.get("audio", []):
                    print(f"{COMFYUI_DIR}/output/{a['subfolder']}/{a['filename']}"
                          f"  ({time.time() - t0:.0f}s, seed {args.seed}, {args.bpm} bpm, "
                          f"{seconds}s, {args.key})")
            return 0
        if time.time() - t0 > 900:
            print("timed out", file=sys.stderr)
            return 1


if __name__ == "__main__":
    sys.exit(main())
