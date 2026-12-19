#!/usr/bin/env python3
"""narration_voice.py: THE NARRATOR'S VOICE, as a worker tools/narration_bake.py talks to.

The speech model (Qwen3-TTS, the 1.7B "Base" model: it CLONES a voice from a
reference clip) needs PyTorch and an older 'transformers' than the rest of
this machine uses, so it lives in a Python environment of its own
(the voice folder's voice.txt: 'python'). tools/narration_bake.py itself stays on the standard
library and starts THIS file with that Python, once for a whole bake: the
model takes half a minute to load and a clip a few seconds to speak.

THE VOICE IS THE REFERENCE CLIP. the voice folder's reference.wav (and the words spoken in
it, reference.txt) is turned ONCE into a "voice prompt"; every clip is
then spoken from that same prompt, so all of them are one narrator. The seed
(from the clip's file name) fixes the take: the same text gives the same
take on this machine and this model.

THE TALK is one JSON object a line on stdin, one answer a line on stdout
(everything the libraries print goes to stderr):
    {"cmd": "speak", "text": "...", "seed": 123, "out": "/tmp/take.wav", "manner": "teaching"}
        -> {"ok": true, "seconds": 12.3}
    {"cmd": "hear", "path": "/tmp/take.ogg"}
        -> {"ok": true, "text": "...", "words": [["far", 0.12, 0.40], ...]}
    a failure -> {"ok": false, "error": "..."}
'manner' (left out: the narrator's usual one) names another reference clip of
the same narrator (voice.txt: reference.<name>): a teaching voice, say.
Each manner's voice prompt is made the first time it is asked for.
'hear' is a speech recogniser (Whisper) with a time for every word: the
bake compares what it hears with what was asked for, and keeps the times as
the clip's transcript.

HEAR ONLY: with "hear_only": true in the setup no speech model is loaded and
'hear' runs on the CPU ("device" may name another). bake --remote uses it: the
voice speaks on the server, the clips are heard back here, beside the GPU, not
on it.

Ownership: the models live in this process and die with it (stdin closed).
"""
import json
import os
import sys
import warnings

warnings.filterwarnings("ignore")
OUT = sys.stdout
sys.stdout = sys.stderr   # the libraries' chatter must not land in the answers


def answer(obj):
    OUT.write(json.dumps(obj) + "\n")
    OUT.flush()


def main():
    setup = json.loads(sys.argv[1])
    import torch

    if setup.get("hear_only"):
        device, model = setup.get("device", "cpu"), None
    else:
        import soundfile as sf
        from qwen_tts import Qwen3TTSModel
        device = "cuda:0" if torch.cuda.is_available() else "cpu"
        model = Qwen3TTSModel.from_pretrained(setup["model"], device_map=device,
                                              dtype=torch.bfloat16 if device != "cpu" else torch.float32)
    prompts = {}

    def prompt_for(manner):
        """The voice prompt of a manner ("": the usual one), made once."""
        if manner not in prompts:
            wav, words = setup["manners"][manner]
            with open(words, encoding="utf-8") as f:
                prompts[manner] = model.create_voice_clone_prompt(ref_audio=wav, ref_text=f.read().strip())
        return prompts[manner]

    if model is not None:
        prompt_for("")
    recogniser = None
    answer({"ok": True, "ready": True, "device": device})
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            ask = json.loads(line)
            if ask["cmd"] == "speak" and model is None:
                answer({"ok": False, "error": "this worker only hears"})
            elif ask["cmd"] == "speak":
                seed = int(ask["seed"])
                torch.manual_seed(seed)
                if device != "cpu":
                    torch.cuda.manual_seed_all(seed)
                wavs, rate = model.generate_voice_clone(text=ask["text"], language="English", voice_clone_prompt=prompt_for(ask.get("manner", "")))
                sf.write(ask["out"], wavs[0], rate)
                answer({"ok": True, "seconds": len(wavs[0]) / rate})
            elif ask["cmd"] == "hear":
                if recogniser is None:
                    import whisper
                    recogniser = whisper.load_model(setup.get("recogniser", "small.en"), device=device)
                heard = recogniser.transcribe(ask["path"], language="en", word_timestamps=True, fp16=False,
                                              condition_on_previous_text=False)
                words = [[w["word"].strip(), round(float(w["start"]), 3), round(float(w["end"]), 3)]
                         for s in heard["segments"] for w in s.get("words", [])]
                answer({"ok": True, "text": heard["text"].strip(), "words": words})
            else:
                answer({"ok": False, "error": "unknown cmd " + str(ask.get("cmd"))})
        except Exception as e:   # one bad clip must not end the bake
            answer({"ok": False, "error": type(e).__name__ + ": " + str(e)[:400]})


if __name__ == "__main__":
    main()
