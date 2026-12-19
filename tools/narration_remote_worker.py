#!/usr/bin/env python3
"""narration_remote_worker.py: THE NARRATOR'S VOICE ON ANOTHER MACHINE, serving a job folder.

tools/narration_bake.py bake --remote copies this file, the voice's reference clips
and a setup into a JOB FOLDER on the machine named in the voice folder's voice.txt ('host',
'remote_root'), then starts it there through the server's tts/run.sh (which
takes the server's GPU lock and asks ComfyUI to free its memory first). It
needs only the server's Python (voice.txt: remote_python) with the speech
model's packages; it never talks to the workstation: the two meet in files.

THE JOB FOLDER (all paths below are inside it):
    setup.json     {"model": PATH, "dtype": "fp32"|"bf16", "idle_minutes": 10,
                    "manners": {"": ["ref/usual.wav", "ref/usual.txt"], "journey": [...]}}
    jobs.jsonl     one take a line, appended by the workstation while this runs:
                   {"id": "...", "text": "...", "seed": 2, "manner": "journey"}
    out/<id>.wav   a finished take (written as out/<id>.part, then renamed: a
                   file with the .wav ending is always whole)
    out/<id>.err   a take that could not be made, with the reason
    end            the workstation's "nothing more": the worker stops once the
                   jobs are done
    worker.log     one line a take (seconds of sound, seconds taken)

THE LOOP: read jobs.jsonl; make the first take that has neither its .wav nor
its .err; when none is left, stop if 'end' is there or nothing new came for
'idle_minutes' (so the GPU lock is never held for long by an idle worker),
else look again in two seconds. A take already made is never made again, so a
bake interrupted at any point resumes from what is done.

The seed fixes the take (torch's generator, also on the device): the same id
gives the same file on the same machine and model.

Ownership: the model lives in this process and dies with it.
"""
import json
import os
import sys
import time
import warnings

warnings.filterwarnings("ignore")


def log(folder, text):
    with open(os.path.join(folder, "worker.log"), "a", encoding="utf-8") as f:
        f.write(time.strftime("%H:%M:%S ") + text + "\n")


def read_jobs(folder):
    """The jobs asked for so far, in their order (a half-written last line is left for the next look)."""
    jobs = []
    try:
        with open(os.path.join(folder, "jobs.jsonl"), encoding="utf-8") as f:
            for line in f:
                try:
                    jobs.append(json.loads(line))
                except ValueError:
                    pass
    except OSError:
        pass
    return jobs


def main():
    folder = os.path.abspath(sys.argv[1])
    setup = json.load(open(os.path.join(folder, "setup.json"), encoding="utf-8"))
    out = os.path.join(folder, "out")
    os.makedirs(out, exist_ok=True)

    import torch
    import soundfile as sf
    from qwen_tts import Qwen3TTSModel

    if hasattr(torch, "xpu") and torch.xpu.is_available():
        device, gen = "xpu:0", torch.xpu
    elif torch.cuda.is_available():
        device, gen = "cuda:0", torch.cuda
    else:
        device, gen = "cpu", None
    dtype = torch.float32 if setup.get("dtype", "fp32") == "fp32" or device == "cpu" else torch.bfloat16
    t0 = time.time()
    model = Qwen3TTSModel.from_pretrained(setup["model"], device_map=device, dtype=dtype)
    log(folder, f"model loaded on {device} ({dtype}) in {time.time() - t0:.1f} s")
    prompts = {}

    def prompt_for(manner):
        if manner not in prompts:
            wav, words = setup["manners"][manner]
            with open(os.path.join(folder, words), encoding="utf-8") as f:
                prompts[manner] = model.create_voice_clone_prompt(ref_audio=os.path.join(folder, wav), ref_text=f.read().strip())
        return prompts[manner]

    idle_since = time.time()
    while True:
        pending = [j for j in read_jobs(folder)
                   if not os.path.exists(os.path.join(out, j["id"] + ".wav")) and not os.path.exists(os.path.join(out, j["id"] + ".err"))]
        if not pending:
            if os.path.exists(os.path.join(folder, "end")):
                log(folder, "end: all done")
                return
            if time.time() - idle_since > 60.0 * float(setup.get("idle_minutes", 10)):
                log(folder, "idle: stopping")
                return
            time.sleep(2.0)
            continue
        job = pending[0]
        t = time.time()
        try:
            torch.manual_seed(int(job["seed"]))
            if gen is not None:
                gen.manual_seed_all(int(job["seed"]))
            wavs, rate = model.generate_voice_clone(text=job["text"], language="English",
                                                    voice_clone_prompt=prompt_for(job.get("manner", "")))
            part = os.path.join(out, job["id"] + ".part")
            sf.write(part, wavs[0], rate, format="WAV")
            os.replace(part, os.path.join(out, job["id"] + ".wav"))
            log(folder, f"{job['id']}: {len(wavs[0]) / rate:.1f} s of sound in {time.time() - t:.1f} s")
        except Exception as e:   # one bad take must not end the bake
            with open(os.path.join(out, job["id"] + ".err"), "w", encoding="utf-8") as f:
                f.write(type(e).__name__ + ": " + str(e)[:400])
            log(folder, f"{job['id']}: FAILED {type(e).__name__}: {str(e)[:200]}")
        idle_since = time.time()


if __name__ == "__main__":
    main()
