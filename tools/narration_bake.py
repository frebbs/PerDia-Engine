#!/usr/bin/env python3
"""narration_bake.py: bakes the clips a program reads aloud, for any host project.

A host program that speaks has a list of texts to read aloud: grouped (a group
is, say, one screen or one world), each group with an intro, tour steps or
chapters. The clips are made here, OFFLINE, and kept in the host's repository
(by default under assets/narration/); the program only plays them. This tool
needs Python's standard library and /usr/bin/ffmpeg, nothing else (the speech
model is behind a BACKEND: see BACKENDS below).

    narration_bake.py [--root DIR] --program PATH list   [--group NAME] [--changed] [--rules] [--json]
    narration_bake.py ... status
    narration_bake.py ... bake   --all | --group NAME ...  [--backend tone] [--prune] [--force]
                                 [--remote] [--listen DIR | --no-listen]
    narration_bake.py ... check                          (the host's ctest check of its clips)
    narration_bake.py vectors                            (needs no program: the engine's own ctest)

Before the command: --root DIR (the host project's root, default the current
directory), --program PATH (the host program, asked for --narration-list: no
default, needed by list, status, bake and check), --clips DIR (default
<root>/assets/narration), --voice DIR (default <root>/voice). A relative
folder is taken from the root.

HOW A CLIP IS FOUND (the engine's src/audio/narration_name.h has the same
rule). The text on the screen is the single source of truth: a clip's file
name is the FNV-1a 64-bit hash of that text's bytes, as 16 hex digits, with
.ogg. A changed sentence has no clip until it is baked; a tour step put in the
middle renames nothing; a text many groups share is one file. What there is to
narrate comes from the program itself (--narration-list: one JSON object a
line), so this tool never reads the host's C sources.

WHAT IS SPOKEN. Screen text is written for the eye ("3:1", "L4", "1s + 2p",
capital labels). The SPEECH TEXT is made from it by <voice>/lexicon.txt
(ordered rules, documented there), unless the text carries an override written
beside it in C (the program's list gives it as "say"), which is spoken as it
stands. Either way the file name stays the SCREEN text's hash.

THE MANNER. The one narrator has more than one manner of speaking: the usual
one, and others named in voice.txt (reference.<name>: say, "teaching"). The
program's list says which each text is to be spoken in ("voice": null for the
usual, or a manner's name), the worker is asked for it, and the manifest
records it.

THE CUES. A step may light a thing as the narrator says a phrase; the program
finds the phrase among the clip's timed words (the transcript baked beside it:
<hash>.json). The list gives each step's phrases ("cues"), and check holds
every one of them to the words that are SPOKEN: the transcript's when the clip
is baked, else the speech text's. The words are compared as the program
compares them (cue_words below; the engine's src/audio/transcript.h,
transcript_find), and tests/data/cue_vectors.txt in the engine holds both to
the same answers.

THE LIST. One JSON object a line:
    {"group": "hydrogen", "kind": "intro"|"tour"|"chapter", "step": 0, "hash": "...",
     "text": "...", "say": null|"...", "cues": [...], "voice": null|"<manner>"}

WHEN A CLIP IS STALE. <clips>/manifest has one line a clip:

    <file hash> <speech-text hash> <voice version> <keys using it> <seconds> [<manner>]

(the manner is left out for the usual one: a line of five fields is a clip in
the usual manner). A clip is BAKED when its file is there and its line's
speech-text hash, voice version and manner are today's; STALE when the file
is there but the speech text (a lexicon rule, an override), the voice's
version (voice.txt) or the manner asked for has changed since, or the
line is missing; MISSING when there is no file. bake
synthesises only the missing and the stale. An ORPHAN is a clip no text asks
for any more (its sentence was changed): bake --prune removes those.

THE SOUND. A backend turns (speech text, seed, the voice folder) into a WAV.
ffmpeg then trims the silence at both ends, brings every clip to ONE loudness
(voice.txt: loudness, in LUFS; a plain gain, so the voice's dynamics are not
squeezed) and writes mono Ogg Vorbis, 48 kHz, quality 4. Each clip is then
JUDGED before it is kept: its length against its word count, not silent, not
clipped, no long hole in the middle, and (when a speech recogniser is
installed) heard back and compared with the words asked for. A clip that
fails is put in <clips>/rejected/ to be listened to, not installed.

THE FILLERS. A speech text (a 'say') may hold "[breath]" and "..." where the
narrator should breathe or trail off; the screen text never does. What the
model is given for each, and why, is under "The fillers" below; the checks
judge a clip by its words alone.

THE REMOTE BAKE. bake --remote speaks on the GPU of the machine voice.txt
names (host, remote_root; remote_dtype), through a job folder there, and
finishes and judges every take here as a local bake does; stopped and started
again it makes only what is not made yet ("The remote bake" below). As each
clip is kept, a readable copy can go to a folder to listen to (--listen DIR,
or voice.txt's listen.<manner>).

Exit codes: 0 fine; 1 a check failed or a clip could not be baked; 2 bad use.
"""

import argparse
import array
import json
import math
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
import wave
from pathlib import Path

ENGINE = Path(__file__).resolve().parent.parent
ROOT = Path.cwd()   # the host project's root: --root sets it (main)
HASH_VECTORS = ENGINE / "tests" / "data" / "narration_hashes.txt"
CUE_VECTORS = ENGINE / "tests" / "data" / "cue_vectors.txt"   # where a cue's phrase is found: the C test reads it too
FFMPEG = "/usr/bin/ffmpeg"

# What a voice can say: letters, spaces and the punctuation that only shapes
# the phrasing. EVERYTHING else left in a speech text is UNSAYABLE and fails
# the check: digits (the lexicon spells every number, so none is left to the
# model's own guess), and symbols such as  / + = ^ * < > ( ) [ ] { } % " _ @
# # & ~ | \ $  and any byte past ASCII.
SAYABLE = re.compile(r"[A-Za-z .,;:?!'\-]")


# A manner's name (voice.txt: reference.<name>; the list's "voice"; the manifest's sixth field).
MANNER = re.compile(r"[a-z][a-z0-9_-]{0,23}")


class Problem(Exception):
    """Something the person must put right; the message says what."""


# ---- The hash (the same as narration_name_hash in the engine's src/audio/narration_name.c) -----------------

def fnv1a64(data: bytes) -> int:
    """FNV-1a, 64 bits: XOR each byte in, multiply by the prime, wrap at 64 bits."""
    h = 0xCBF29CE484222325
    for byte in data:
        h = ((h ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def text_hash(text: str) -> str:
    return f"{fnv1a64(text.encode('utf-8')):016x}"


def hash_vectors() -> list:
    """tests/data/narration_hashes.txt: (hash, text) pairs the C test reads too."""
    out = []
    for line in HASH_VECTORS.read_text(encoding="utf-8").splitlines():
        if line.startswith("#") or not line:
            continue
        digest, _, text = line.partition(" ")
        out.append((digest, text))
    return out


# ---- The cues: a phrase among the words spoken (the same as transcript_find in the engine's src/audio/transcript.c) --

def cue_words(text: str) -> list:
    """The PLAIN words of a text, as transcript.c makes them: letters and
    digits in lower case; an apostrophe is dropped; any other character ends
    a word; a word is cut at 19 characters."""
    return [w.lower()[:19] for w in re.findall(r"[A-Za-z0-9]+", text.replace("'", ""))]


def cue_find(words: list, phrase: str, start: int = 0) -> int:
    """Where the phrase's words follow one another among 'words', at 'start'
    or later: the index of its first word, or -1 (also for a phrase with no
    word, or more than 16)."""
    want = cue_words(phrase)
    if not want or len(want) > 16:
        return -1
    for at in range(max(start, 0), len(words) - len(want) + 1):
        if words[at:at + len(want)] == want:
            return at
    return -1


def cue_vectors() -> list:
    """tests/data/cue_vectors.txt: (index, from, phrase, text) the C test reads too."""
    out = []
    for line in CUE_VECTORS.read_text(encoding="utf-8").splitlines():
        if line.startswith("#") or not line:
            continue
        numbers, phrase, text = line.split(" | ", 2)
        index, start = numbers.split()
        out.append((int(index), int(start), phrase, text))
    return out


def spoken_words(clip, folder: Path) -> list:
    """The plain words the clip speaks: its transcript's (what the program
    times the cues by) when one is there for these very words, else those of
    its speech text."""
    try:
        t = json.loads((folder / (clip.hash + ".json")).read_text(encoding="utf-8"))
        if t.get("speech") == clip.speech:
            return [p for w in t["words"] for p in cue_words(w["word"])]
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        pass
    return cue_words(heard_text(clip.speech))


def cue_vector_faults() -> list:
    """A cue vector this tool finds elsewhere than the file says."""
    faults = []
    for index, start, phrase, text in cue_vectors():
        got = cue_find(cue_words(text), phrase, start)
        if got != index:
            faults.append(f"cue '{phrase}' from word {start} of '{text}': found at {got}, but {CUE_VECTORS.name} says {index}")
    return faults


def cue_faults(clips, folder: Path) -> list:
    """What is wrong with the cues: a vector (cue_vector_faults); a phrase that is not spoken in its step, in order."""
    faults = []
    faults += cue_vector_faults()
    for clip in clips:
        for key, phrases in clip.cues:
            words, start = spoken_words(clip, folder), 0
            for phrase in phrases:
                at = cue_find(words, phrase, start)
                if at < 0:
                    faults.append(f"{key}: the cue \"{phrase}\" is not among the words spoken after the cue before it "
                                  f"(write it as spoken; the cues in the order said): \"{clip.speech}\"")
                else:
                    start = at + len(cue_words(phrase))
    return faults


# ---- Numbers as words ---------------------------------------------------------

ONES = ("zero one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen "
        "seventeen eighteen nineteen").split()
TENS = "zero ten twenty thirty forty fifty sixty seventy eighty ninety".split()


def spell_whole(n: int) -> str:
    """A whole number the British way: 165 is 'one hundred and sixty-five'."""
    if n < 20:
        return ONES[n]
    if n < 100:
        return TENS[n // 10] + ("-" + ONES[n % 10] if n % 10 else "")
    if n < 1000:
        rest = n % 100
        return ONES[n // 100] + " hundred" + (" and " + spell_whole(rest) if rest else "")
    for size, name in ((10 ** 12, "trillion"), (10 ** 9, "billion"), (10 ** 6, "million"), (1000, "thousand")):
        if n >= size:
            rest = n % size
            joint = "" if rest == 0 else (" and " if rest < 100 else " ")
            return spell_whole(n // size) + " " + name + joint + (spell_whole(rest) if rest else "")
    raise ValueError(n)


def spell_number(text: str) -> str:
    """'100,000' -> 'one hundred thousand'; '2.27' -> 'two point two seven'."""
    whole, _, fraction = text.replace(",", "").partition(".")
    words = spell_whole(int(whole)) if whole else "zero"
    if fraction:
        words += " point " + " ".join(ONES[int(d)] for d in fraction)
    return words


def spell_year(text: str) -> str:
    """'1905' -> 'nineteen oh five'; '2000' -> 'two thousand'; '2017' -> 'twenty seventeen'."""
    y = int(text)
    if not 1000 <= y <= 2999:
        return spell_whole(y)
    high, low = divmod(y, 100)
    if low == 0:
        return spell_whole(y) if high % 10 == 0 else spell_whole(high) + " hundred"
    if high == 20 and low < 10:
        return "two thousand and " + ONES[low]
    return spell_whole(high) + (" oh " + ONES[low] if low < 10 else " " + spell_whole(low))


# ---- The lexicon (the voice folder's lexicon.txt) ------------------------------------------

class Rule:
    def __init__(self, line_no, kind, pattern, replace, source):
        self.line_no, self.kind, self.pattern, self.replace, self.source = line_no, kind, pattern, replace, source
        self.hits = 0


def _unquote(text: str) -> str:
    text = text.strip()
    return text[1:-1] if len(text) >= 2 and text[0] == text[-1] == '"' else text


class Lexicon:
    """The ordered rules that turn screen text into speech text. The file
    itself documents the kinds; each rule is applied to the whole text, in
    the file's order, so an earlier rule's output is a later rule's input."""

    def __init__(self, path: Path):
        self.rules = []
        for line_no, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            kind, _, rest = line.partition(" ")
            rest = rest.strip()
            try:
                if kind in ("say", "word", "regex"):
                    if " => " not in rest and not rest.endswith(" =>"):
                        raise Problem("needs  FROM => TO")
                    left, _, right = rest.partition(" =>")
                    left, right = _unquote(left), _unquote(right)
                    if left == "":
                        raise Problem("nothing to look for")
                    if kind == "say":
                        pattern, right = re.compile(re.escape(left)), right.replace("\\", "\\\\")
                    elif kind == "word":
                        pattern = re.compile(r"(?<![A-Za-z0-9])" + re.escape(left) + r"(?![A-Za-z0-9])")
                        right = right.replace("\\", "\\\\")
                    else:
                        pattern = re.compile(left)
                    self.rules.append(Rule(line_no, kind, pattern, right, line))
                elif kind in ("lower", "number", "year"):
                    self.rules.append(Rule(line_no, kind, re.compile(_unquote(rest)), None, line))
                else:
                    raise Problem(f"unknown kind '{kind}' (say, word, regex, lower, number, year)")
            except re.error as e:
                raise Problem(f"{path}:{line_no}: bad pattern: {e}") from e
            except Problem as e:
                raise Problem(f"{path}:{line_no}: {e}") from e

    def speak(self, text: str) -> str:
        for rule in self.rules:
            if rule.kind == "lower":
                text, n = rule.pattern.subn(lambda m: m.group(0).lower(), text)
            elif rule.kind == "number":
                text, n = rule.pattern.subn(lambda m: spell_number(m.group(0)), text)
            elif rule.kind == "year":
                text, n = rule.pattern.subn(lambda m: re.sub(r"\d{4}", lambda y: spell_year(y.group(0)), m.group(0)), text)
            else:
                text, n = rule.pattern.subn(rule.replace, text)
            rule.hits += n
        return tidy(text)


def tidy(text: str) -> str:
    """After the rules: one space between words, none before punctuation, no
    doubled commas where a bracket met a comma or a full stop, and a capital
    at the start of every sentence."""
    text = re.sub(r"\s+", " ", text).strip()
    text = re.sub(r" +(?!\.\.\.)([.,;:?!])", r"\1", text)   # (" ..." between sentences is a filler: kept)
    text = re.sub(r",(?:\s*,)+", ",", text)
    text = re.sub(r",\s*([.;:?!])", r"\1", text)
    text = re.sub(r"([.;:?!])\s*,", r"\1", text)   # "(A whole sentence.)" leaves ".,"
    text = text.rstrip(",").strip()
    # A label in capitals that opened a sentence was lowered: its capital back.
    # (Not after an ellipsis: "is... empty" goes on the same sentence.)
    return re.sub(r"(^|(?<!\.\.)[.?!] )([a-z])", lambda m: m.group(1) + m.group(2).upper(), text)


# ---- The fillers: a breath and a trailing pause, in speech text only ----------
# A speech text (a 'say' beside the text in C) may hold two FILLERS the screen
# text never has: "[breath]", a breath between phrases, and "...", a pause
# that trails off. Decided 2026-12-09 from takes of Qwen3-TTS 1.7B Base on
# the B580 (two seeds each, heard back by Whisper, pauses measured):
#   "[breath]" as written is READ ALOUD (Whisper hears "Breath"; so is
#              "(breath)"); the model makes no breath sound of its own for any
#              tag. It is given to the model as "...", which it speaks as a
#              longer pause: about 0.6 s between two sentences against 0.4 s
#              with nothing there.
#   "..."      is never read aloud: given as it is. Inside a sentence ("is...
#              empty") it leaves a pause of about 0.35 s where there was none.
# Everything that JUDGES a clip (its word count and pace, the recogniser's
# round trip, the transcript, the cues) looks at the words with the fillers
# taken out (heard_text): none of them is a word, and the pace limit allows a
# second for each.

BREATH = "[breath]"
FILLER = re.compile(r"\[breath\]|\.\.\.")


def model_text(speech: str) -> str:
    """What the speech model is given: every "[breath]" spoken as the model's own pause, "..."."""
    if BREATH not in speech:
        return speech   # (every text with no breath is given exactly as before)
    text = re.sub(r"\s*\[breath\]\s*", " ... ", speech)
    text = re.sub(r"\.\.\.(?:\s*\.\.\.)+", "...", text)   # a breath beside a pause: one pause
    return re.sub(r"\s+", " ", text).strip()


def heard_text(speech: str) -> str:
    """The words a clip should be heard to say: the speech text with its fillers taken out."""
    if not FILLER.search(speech):
        return speech
    text = re.sub(r"(?<=[.?!])\s*\.\.\.", "", speech)   # "confirmed. ... What": a pause between sentences
    text = FILLER.sub(" ", text)
    return re.sub(r"\s+", " ", text).strip()


def count_fillers(speech: str) -> int:
    return len(FILLER.findall(speech))


def unsayable(speech: str) -> str:
    """The characters of a speech text a voice cannot say, each once, sorted ("[breath]" is a filler, not text)."""
    return "".join(sorted({c for c in speech.replace(BREATH, " ") if not SAYABLE.fullmatch(c)}))


def count_words(speech: str) -> int:
    return len(re.findall(r"[A-Za-z][A-Za-z'\-]*", speech.replace(BREATH, " ")))


# Examples the fillers are held to (check runs them): (speech, model_text, heard_text).
FILLER_VECTORS = (
    ("A bead. [breath] Across the leaf.", "A bead. ... Across the leaf.", "A bead. Across the leaf."),
    ("None confirmed. ... What you see.", "None confirmed. ... What you see.", "None confirmed. What you see."),
    ("Almost all of an atom is... empty.", "Almost all of an atom is... empty.", "Almost all of an atom is empty."),
    ("It stops. [breath] ... And here.", "It stops. ... And here.", "It stops. And here."),
    ("No filler here, at all.", "No filler here, at all.", "No filler here, at all."),
)


def filler_faults() -> list:
    faults = []
    for speech, model, heard in FILLER_VECTORS:
        if tidy(speech) != speech:
            faults.append(f"fillers: tidy({speech!r}) is {tidy(speech)!r}: it must leave the fillers as written")
        if model_text(speech) != model:
            faults.append(f"fillers: model_text({speech!r}) is {model_text(speech)!r}, not {model!r}")
        if heard_text(speech) != heard:
            faults.append(f"fillers: heard_text({speech!r}) is {heard_text(speech)!r}, not {heard!r}")
        if count_words(speech) != count_words(heard):
            faults.append(f"fillers: {speech!r} counts {count_words(speech)} words, not {count_words(heard)}")
    return faults


# ---- The voice (the voice folder's voice.txt) ----------------------------------------------

VOICE_DEFAULTS = {"version": "0", "backend": "qwen", "loudness": "-19", "peak": "-1.5", "pace_slowest": "100",
                  "pace_fastest": "230", "attempts": "3", "recognise_max_error": "0.15", "loudness_tolerance": "2"}


def load_voice(folder: Path) -> dict:
    """voice.txt: 'key = value' lines, '#' comments. Everything is kept as text."""
    voice = dict(VOICE_DEFAULTS)
    path = folder / "voice.txt"
    if not path.is_file():
        raise Problem(f"no {path}")
    for line_no, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        key, eq, value = line.partition("=")
        if not eq:
            raise Problem(f"{path}:{line_no}: needs  key = value")
        voice[key.strip()] = value.strip()
    if not re.fullmatch(r"[A-Za-z0-9._-]+", voice["version"]) or voice["version"] == "tone":
        raise Problem(f"{path}: version must be one word of letters, digits, '.', '_' or '-' (and not 'tone')")
    return voice


# ---- What there is to narrate -------------------------------------------------

class Clip:
    """One text read aloud: its screen text, what is spoken, in which manner, and who uses it."""

    def __init__(self, digest, text, say, speech, manner=""):
        self.hash, self.text, self.say, self.speech = digest, text, say, speech
        self.manner = manner   # "" the narrator's usual manner, or a name voice.txt has (reference.<name>)
        self.speech_hash = text_hash(speech)
        self.words = count_words(speech)
        self.keys = []         # "hydrogen:intro", "hydrogen:tour:3", "x:chapter:1": every place that shows this text
        self.cues = []         # (key, its phrases in order) for every place that has cues (ExpCue)
        self.groups = []  # their names, in the list's order, each once
        self.places = []       # (group, kind, step) of every place: a readable copy is numbered by the first


def read_records(args) -> list:
    """The program's own list (--narration-list), parsed and checked line by line."""
    if args.list_file:
        text = Path(args.list_file).read_text(encoding="utf-8")
    else:
        if not args.program:
            raise Problem("--program PATH is required (the host program, asked for --narration-list; it has no default)")
        program = Path(args.program)
        if not program.is_file():
            raise Problem(f"no program at {program}: build it or give --program PATH")
        done = subprocess.run([str(program), "--narration-list"], capture_output=True, timeout=60)
        if done.returncode != 0:
            raise Problem(f"{program} --narration-list failed ({done.returncode}): {done.stderr.decode(errors='replace')[-300:]}")
        text = done.stdout.decode("utf-8")
    records = []
    for n, line in enumerate(text.splitlines(), 1):
        if not line.strip():
            continue
        try:
            r = json.loads(line)
        except json.JSONDecodeError as e:
            raise Problem(f"narration list, line {n}: not JSON ({e})") from e
        if not (isinstance(r, dict) and isinstance(r.get("group"), str) and r.get("kind") in ("intro", "tour", "chapter")
                and isinstance(r.get("step"), int) and isinstance(r.get("hash"), str)
                and re.fullmatch(r"[0-9a-f]{16}", r["hash"]) and isinstance(r.get("text"), str)
                and (r.get("say") is None or isinstance(r["say"], str))
                and (r.get("voice") is None or (isinstance(r["voice"], str) and MANNER.fullmatch(r["voice"])))
                and (r.get("cues") is None or (isinstance(r["cues"], list) and all(isinstance(p, str) for p in r["cues"])))):
            raise Problem(f"narration list, line {n}: not a record this tool knows")
        records.append(r)
    if not records:
        raise Problem("the narration list is empty")
    return records


def record_manner(r: dict) -> str:
    """The manner a record asks for: "" for the usual one (no "voice", or null)."""
    return r.get("voice") or ""


def record_key(r: dict) -> str:
    """Where a text is shown: "hydrogen:intro", "hydrogen:tour:3", or a world's chapter "cyclic:chapter:2"."""
    return f"{r['group']}:intro" if r["kind"] == "intro" else f"{r['group']}:{r['kind']}:{r['step']}"


def build_clips(records: list, lexicon: Lexicon):
    """The records grouped by text. Returns (clips by hash, in first-seen
    order; the faults found: a hash the C side got differently, two texts
    with one hash, one text with two overrides)."""
    clips, faults = {}, []
    for r in records:
        digest = text_hash(r["text"])
        if digest != r["hash"]:
            faults.append(f"{record_key(r)}: the program's hash {r['hash']} is not this tool's {digest}")
        clip = clips.get(digest)
        if clip is None:
            speech = tidy(r["say"]) if r["say"] is not None else lexicon.speak(r["text"])
            clip = clips[digest] = Clip(digest, r["text"], r["say"], speech, record_manner(r))
        elif clip.text != r["text"]:
            faults.append(f"{record_key(r)}: its text and {clip.keys[0]}'s share the hash {digest} (change a word)")
        elif clip.say != r["say"]:
            faults.append(f"{record_key(r)}: the same text as {clip.keys[0]} with a different 'say' (one clip, one reading)")
        elif clip.manner != record_manner(r):
            faults.append(f"{record_key(r)}: the same text as {clip.keys[0]} in another manner (one clip, one manner: change a word)")
        clip.keys.append(record_key(r))
        clip.places.append((r["group"], r["kind"], r["step"]))
        if r.get("cues"):
            clip.cues.append((record_key(r), r["cues"]))
        if r["group"] not in clip.groups:
            clip.groups.append(r["group"])
    return clips, faults


# ---- The manifest (assets/narration/manifest) ---------------------------------

MANIFEST_HEAD = """# The narrator's clips: one line a clip, written by narration_bake.py bake.
#   <file hash> <speech-text hash> <voice version> <keys using it> <seconds> [<manner>]
# The file is <file hash>.ogg: the FNV-1a 64 hash of the text on the screen
# (the engine's src/audio/narration_name.h). <manner> is the narrator's manner the clip was spoken in
# (the voice folder's voice.txt: reference.<manner>), left out for the usual one. A clip is
# stale when the speech text's hash, the voice's version (the voice folder's voice.txt) or
# the manner is no longer what its line says.
"""


def read_manifest(folder: Path) -> dict:
    """{file hash: {"speech", "voice", "keys", "seconds", "manner"}}; a missing file is an empty manifest.
    A line of five fields (every line written before the manners) is a clip in the usual manner: ""."""
    path = folder / "manifest"
    lines = {}
    if not path.is_file():
        return lines
    for n, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not raw.strip() or raw.startswith("#"):
            continue
        parts = raw.split()
        ok = (len(parts) in (5, 6) and re.fullmatch(r"[0-9a-f]{16}", parts[0]) and re.fullmatch(r"[0-9a-f]{16}", parts[1])
              and re.fullmatch(r"[A-Za-z0-9._-]+", parts[2]) and re.fullmatch(r"\d+\.\d\d", parts[4])
              and (len(parts) == 5 or MANNER.fullmatch(parts[5])))
        if not ok:
            raise Problem(f"{path}:{n}: not  <hash> <hash> <voice> <keys> <seconds> [<manner>]")
        if parts[0] in lines:
            raise Problem(f"{path}:{n}: {parts[0]} is listed twice")
        lines[parts[0]] = {"speech": parts[1], "voice": parts[2], "keys": parts[3], "seconds": float(parts[4]),
                           "manner": parts[5] if len(parts) == 6 else ""}
    return lines


def write_manifest(folder: Path, lines: dict) -> None:
    body = "".join(f"{h} {m['speech']} {m['voice']} {m['keys']} {m['seconds']:.2f}"
                   f"{' ' + m['manner'] if m.get('manner') else ''}\n" for h, m in sorted(lines.items()))
    tmp = folder / "manifest.tmp"
    tmp.write_text(MANIFEST_HEAD + body, encoding="utf-8")
    os.replace(tmp, folder / "manifest")   # whole or not at all: an interrupted bake loses no line


def clip_files(folder: Path) -> set:
    return {p.stem for p in folder.glob("*.ogg")} if folder.is_dir() else set()


def clip_state(clip: Clip, files: set, manifest: dict, voice_version: str) -> str:
    """'baked', 'stale' or 'missing' (the module's opening comment defines them)."""
    if clip.hash not in files:
        return "missing"
    line = manifest.get(clip.hash)
    if line is None or line["speech"] != clip.speech_hash or line["voice"] != voice_version or line.get("manner", "") != clip.manner:
        return "stale"
    return "baked"


# ---- The backends: speech text -> a WAV ---------------------------------------
# A backend is one function:
#
#     backend(speech, seed, voice_dir, voice, out_wav, manner)
#
# 'manner' is the narrator's manner for the clip ("": the usual; else a name
# voice.txt has: reference.<name>).
# 'speech' is the speech text (letters and plain punctuation only); 'seed' is
# derived from the clip's file hash, so baking the same clip twice asks the
# model for the same take (a retry after a failed quality check adds 1);
# 'voice_dir' is the voice folder (the reference clip lives there) and 'voice' is
# voice.txt as a dict (model, settings, the tone line). It writes a WAV of any
# sample rate and channel count at 'out_wav', or raises Problem. Trimming,
# loudness and the Ogg file are NOT its work: encode() does those alike for
# every backend.

def backend_tone(speech: str, seed: int, voice_dir: Path, voice: dict, out_wav: Path, manner: str = "") -> None:
    """THE TEST BACKEND: no voice, a beep for every word (150 words a minute),
    with silence at both ends for the trim to remove. It lets the whole
    pipeline run with no speech model. Its clips are never committed: bake
    refuses to put them in assets/narration."""
    rate, beep, gap, edge = 24000, 0.26, 0.14, 0.3   # 0.26 + 0.14 s a word = 150 words a minute
    pitch = 170.0 + seed % 60 + (120.0 if manner else 0.0)   # the seed is heard: a different note for each clip (and a
                                                             # manner: higher)
    samples = array.array("h", bytes(2 * int(edge * rate)))
    one = array.array("h")
    n = int(beep * rate)
    for i in range(n):
        fade = min(1.0, i / (0.01 * rate), (n - i) / (0.01 * rate))   # 10 ms in and out: no click
        one.append(int(0.2 * 32767 * fade * math.sin(2.0 * math.pi * pitch * i / rate)))
    silence = array.array("h", bytes(2 * int(gap * rate)))
    for _ in range(max(1, count_words(speech))):
        samples.extend(one)
        samples.extend(silence)
    samples.extend(array.array("h", bytes(2 * int(edge * rate))))
    with wave.open(str(out_wav), "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(rate)
        f.writeframes(samples.tobytes())


class VoiceWorker:
    """THE REAL VOICE: tools/narration_voice.py, started once with the Python
    voice.txt names ('python': an environment that has the speech model),
    and asked one JSON line at a time (that file's opening comment has the
    talk). Started at the first clip, stopped when the bake ends. With
    hear_only it loads no speech model and only hears, on the CPU (the remote
    bake's round trip)."""

    def __init__(self, hear_only: bool = False):
        self.proc = None
        self.hear_only = hear_only

    def start(self, voice_dir: Path, voice: dict) -> None:
        if self.proc is not None:
            return
        for key in ("python",) if self.hear_only else ("python", "model"):
            if not voice.get(key) or not Path(voice[key]).exists():
                raise Problem(f"voice.txt: '{key}' names nothing that exists ({voice.get(key)})")
        # The manners of the one narrator: "" (the usual) and every reference.<name> of voice.txt.
        manners = {"": (voice.get("reference", "reference.wav"), voice.get("reference_text", "reference.txt"))}
        for key, value in voice.items():
            if key.startswith("reference.") :
                name = key[len("reference."):]
                manners[name] = (value, voice.get("reference_text." + name, ""))
        setup = {"model": voice["model"], "recogniser": voice.get("recogniser", "small.en"),
                 "manners": {name: [str(voice_dir / wav), str(voice_dir / words)] for name, (wav, words) in manners.items()}}
        if self.hear_only:
            setup = {"hear_only": True, "device": "cpu", "recogniser": setup["recogniser"], "manners": {}}
        for name, pair in setup["manners"].items():
            for path in pair:
                if not Path(path).is_file():
                    raise Problem(f"the voice's reference for the manner '{name or 'usual'}' is missing: {path}")
        log = open(Path(tempfile.gettempdir()) / "narration_voice.log", "w", encoding="utf-8")   # the libraries' chatter
        self.proc = subprocess.Popen([voice["python"], str(Path(__file__).with_name("narration_voice.py")), json.dumps(setup)],
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log, text=True)
        ready = self._read()
        if not ready.get("ready"):
            raise Problem("the voice did not start: " + str(ready.get("error", ready)))
        print(f"the voice is loaded ({ready.get('device')})")

    def _read(self) -> dict:
        line = self.proc.stdout.readline()
        if not line:
            raise Problem(f"the voice stopped (its log: {Path(tempfile.gettempdir()) / 'narration_voice.log'})")
        return json.loads(line)

    def ask(self, request: dict) -> dict:
        self.proc.stdin.write(json.dumps(request) + "\n")
        self.proc.stdin.flush()
        reply = self._read()
        if not reply.get("ok"):
            raise Problem("the voice: " + str(reply.get("error")))
        return reply

    def stop(self) -> None:
        if self.proc is not None:
            self.proc.stdin.close()
            self.proc.wait(timeout=60)
            self.proc = None


VOICE = VoiceWorker()


def backend_qwen(speech: str, seed: int, voice_dir: Path, voice: dict, out_wav: Path, manner: str = "") -> None:
    """THE REAL BACKEND: Qwen3-TTS cloning the voice folder's reference.wav, or the manner's reference clip (VoiceWorker)."""
    VOICE.start(voice_dir, voice)
    ask = {"cmd": "speak", "text": speech, "seed": seed, "out": str(out_wav)}
    if manner:
        ask["manner"] = manner   # (left out for the usual one: tools/narration_voice.py)
    VOICE.ask(ask)


BACKENDS = {"tone": backend_tone, "qwen": backend_qwen}


# ---- ffmpeg: trim, one loudness, Ogg Vorbis; then the measurements ------------

# Silence cut from the front, then (the sound reversed) from the back; 20 ms
# and 60 ms of it are kept so a word's first and last breath are not clipped.
TRIM = ("silenceremove=start_periods=1:start_threshold=-50dB:start_silence=0.02:detection=peak,areverse,"
        "silenceremove=start_periods=1:start_threshold=-50dB:start_silence=0.06:detection=peak,areverse")


def run_ffmpeg(arguments: list, want_stdout: bool = False):
    if not Path(FFMPEG).is_file():
        raise Problem(f"no {FFMPEG}")
    done = subprocess.run([FFMPEG, "-hide_banner", "-nostdin", "-nostats", "-y"] + arguments, capture_output=True)
    log = done.stderr.decode("utf-8", errors="replace")
    if done.returncode != 0:
        raise Problem("ffmpeg failed: " + log.strip()[-400:])
    return (done.stdout, log) if want_stdout else log


def loudness_of(log: str):
    """From the ebur128 filter's summary: (integrated loudness in LUFS, true
    peak in dBFS); None for one it could not measure (silence, or too short)."""
    summary = log[log.rfind("Summary:"):] if "Summary:" in log else ""
    i = re.search(r"\bI:\s*(-?[\d.]+|-?inf|nan) LUFS", summary)
    peak = re.search(r"\bPeak:\s*(-?[\d.]+|-?inf|nan) dBFS", summary)

    def number(m):
        try:
            v = float(m.group(1)) if m else None
        except ValueError:
            return None
        return v if v is not None and math.isfinite(v) and v > -69.0 else None   # (-70 LUFS is the meter's floor)
    return number(i), number(peak)


def encode(wav: Path, ogg: Path, voice: dict) -> None:
    """The backend's WAV, trimmed, brought to the voice's loudness, as mono Ogg Vorbis."""
    target, ceiling = float(voice["loudness"]), float(voice["peak"])
    loud, peak = loudness_of(run_ffmpeg(["-i", str(wav), "-af", TRIM + ",ebur128=peak=true:framelog=quiet", "-f", "null", "-"]))
    if loud is None or peak is None:
        raise Problem("the synthesiser's sound is silent (nothing to measure)")
    # A plain gain to the target; less of it if the loudest peak would pass
    # the ceiling (the clip then stays a little quiet, and the check says so).
    gain = min(target - loud, ceiling - peak)
    run_ffmpeg(["-i", str(wav), "-af", f"{TRIM},volume={gain:.2f}dB", "-ac", "1", "-ar", "48000", "-c:a", "libvorbis",
                "-q:a", "4", "-map_metadata", "-1", "-fflags", "+bitexact", "-flags:a", "+bitexact", str(ogg)])


def measure(ogg: Path) -> dict:
    """The finished clip decoded once: its length, loudness, peak, how many
    samples sit at full scale, and its longest inner silence."""
    raw, log = run_ffmpeg(["-i", str(ogg), "-af", "ebur128=peak=true:framelog=quiet,silencedetect=noise=-45dB:d=0.5",
                           "-f", "s16le", "-ac", "1", "-ar", "48000", "-"], want_stdout=True)
    samples = array.array("h")
    samples.frombytes(raw[:len(raw) // 2 * 2])
    if sys.byteorder == "big":
        samples.byteswap()
    loud, peak = loudness_of(log)
    return {"seconds": len(samples) / 48000.0, "loudness": loud, "peak": peak,
            "full_scale": samples.count(32767) + samples.count(-32768) if samples else 0,
            "hole": max([float(x) for x in re.findall(r"silence_duration: ([\d.]+)", log)], default=0.0)}


def quality(clip: Clip, m: dict, voice: dict) -> list:
    """What is wrong with a clip (nothing: an empty list)."""
    wrong = []
    words = max(clip.words, 1)
    shortest = words * 60.0 / float(voice["pace_fastest"]) - 0.3
    longest = words * 60.0 / float(voice["pace_slowest"]) + 1.0 + 1.0 * count_fillers(clip.speech)   # a second a filler
    if not shortest <= m["seconds"] <= longest:
        wrong.append(f"{m['seconds']:.1f} s for {words} words (expected {max(shortest, 0):.1f} to {longest:.1f}: "
                     "words dropped, repeated or made up?)")
    if m["loudness"] is None:
        wrong.append("silent")
    elif abs(m["loudness"] - float(voice["loudness"])) > float(voice["loudness_tolerance"]):
        wrong.append(f"loudness {m['loudness']:.1f} LUFS, not {voice['loudness']} (its peaks leave no room: a click or a shout?)")
    if m["full_scale"] > 3 or (m["peak"] is not None and m["peak"] > -0.1):
        wrong.append(f"clipped ({m['full_scale']} samples at full scale, peak {m['peak']} dBFS)")
    if m["hole"] > 2.0:
        wrong.append(f"a silence of {m['hole']:.1f} s inside it")
    return wrong


# ---- The speech-recogniser round trip (optional) ------------------------------
# Heard back by a recogniser and compared with the words asked for, a clip
# shows a dropped sentence or an invented one that its length alone would not.
# It runs only when a recogniser is installed; 'status' says which is found.
# The place looked in first is the VOICE'S ENVIRONMENT (voice.txt: python), the
# one the worker hears with: this script's own Python rarely has Whisper.
# Looking costs no model: find_spec only asks whether the module can be imported.

VOICE_RECOGNISERS = (("whisper", "whisper (openai-whisper, in the voice's environment)"),
                     ("faster_whisper", "faster-whisper (in the voice's environment)"))

def voice_recogniser(voice: dict):
    """(name, function(ogg) -> words heard) for a recogniser in the voice's own Python, or (None, None)."""
    python = (voice or {}).get("python")
    if not python or not Path(python).is_file():
        return None, None
    for module, name in VOICE_RECOGNISERS:
        probe = subprocess.run([python, "-c", f"import importlib.util, sys; sys.exit(importlib.util.find_spec('{module}') is None)"],
                               capture_output=True)
        if probe.returncode != 0:
            continue

        def heard(ogg: Path, module=module) -> str:
            # One short Python run a clip: loads the model each time (slow, but this path is
            # only for a backend with no worker of its own; the qwen backend hears in its worker).
            code = ("import sys\n"
                    f"m = '{module}'\n"
                    "name, path = sys.argv[1], sys.argv[2]\n"
                    "if m == 'whisper':\n"
                    "    import whisper\n"
                    "    print(whisper.load_model(name).transcribe(path, language='en', fp16=False)['text'])\n"
                    "else:\n"
                    "    from faster_whisper import WhisperModel\n"
                    "    print(' '.join(s.text for s in WhisperModel(name).transcribe(path, language='en')[0]))\n")
            out = subprocess.run([python, "-c", code, voice.get("recogniser", "small.en"), str(ogg)], capture_output=True, text=True, check=True)
            return out.stdout
        return name, heard
    return None, None


def find_recogniser(voice: dict = None):
    """(name, function(ogg) -> the words heard) or (None, None). The voice's environment first, then this Python, then the command."""
    name, heard = voice_recogniser(voice)
    if name:
        return name, heard
    try:
        import faster_whisper   # noqa: PLC0415 (optional: only if installed)
    except ImportError:
        faster_whisper = None
    if faster_whisper is not None:
        model = None

        def heard(ogg: Path) -> str:
            nonlocal model
            if model is None:
                model = faster_whisper.WhisperModel(os.environ.get("NARRATION_WHISPER_MODEL", "small.en"))
            segments, _ = model.transcribe(str(ogg), language="en")
            return " ".join(s.text for s in segments)
        return "faster-whisper (Python module)", heard
    whisper = shutil.which("whisper")
    if whisper is not None:
        def heard_cli(ogg: Path) -> str:
            with tempfile.TemporaryDirectory() as tmp:
                subprocess.run([whisper, str(ogg), "--language", "en", "--model", os.environ.get("NARRATION_WHISPER_MODEL", "small.en"),
                                "--output_format", "txt", "--output_dir", tmp], capture_output=True, check=True)
                return (Path(tmp) / (ogg.stem + ".txt")).read_text(encoding="utf-8")
        return "whisper (command)", heard_cli
    return None, None


def word_error(asked: str, heard: str) -> float:
    """The word error rate: the fewest words to change, add or drop to turn
    what was heard into what was asked for, over the words asked for. A
    recogniser writes "29", "1,500" and "1859" where the voice said the words:
    they are spelt here as the lexicon spells them, a four-digit one both as a
    count and as a YEAR ("eighteen fifty-nine"), and the better reading counts,
    or every number would be an error."""
    def spelt(as_year: bool) -> str:
        def one(m):
            digits = m.group(0).replace(",", "")
            if as_year and re.fullmatch(r"[12]\d\d\d", digits):
                return " " + spell_year(digits) + " "
            return " " + spell_number(digits) + " "
        return re.sub(r"\d[\d,]*(?:\.\d+)?", one, heard)
    return min(_word_error(asked, spelt(False)), _word_error(asked, spelt(True)))


def _word_error(asked: str, heard: str) -> float:
    """The word error rate of one reading. A hyphened word is read both ways,
    split and joined ("counter-clockwise" against a recogniser's
    "counterclockwise"), and the better reading counts."""
    return min(_word_error_split(asked, heard, joined) for joined in (False, True))


def _words_compared(text: str, joined: bool) -> list:
    """The words of a text as the round trip compares them: lower case, a hyphen
    joining or splitting, and a run of spelt-out letters as one word (the voice
    says "C C W", a recogniser writes "CCW")."""
    words = re.findall(r"[a-z']+", text.lower().replace("-", "" if joined else " "))
    out, run = [], []
    for w in words + [""]:
        if len(w) == 1 and w.isalpha():
            run.append(w)
            continue
        out.extend(["".join(run)] if len(run) >= 2 else run)
        run = []
        if w:
            out.append(w)
    return out


# The round trip's comparison held to known answers (cmd_check runs them): what
# the voice said, what a recogniser wrote, and the error rate that must come out.
WORD_ERROR_CASES = [
    ("the swing turns counter-clockwise: C C W in the readout.", "the swing turns counterclockwise, CCW in the readout.", 0.0),
    ("turns counter-clockwise", "turns counter clockwise", 0.0),
    ("I see a cat", "I see a cat", 0.0),
    ("one two three", "one two four", 1 / 3),
    ("in eighteen fifty-nine", "in 1859", 0.0),
]


def word_error_faults() -> list:
    """One line for each WORD_ERROR_CASES answer the comparison gets wrong."""
    return [f"word_error({asked!r}, {heard!r}) is {word_error(asked, heard):.3f}, not {want:.3f}"
            for asked, heard, want in WORD_ERROR_CASES if abs(word_error(asked, heard) - want) > 1e-9]


def _word_error_split(asked: str, heard: str, joined: bool) -> float:
    a = _words_compared(asked, joined)
    b = _words_compared(heard, joined)
    row = list(range(len(b) + 1))
    for i, wa in enumerate(a, 1):
        last, row[0] = row[0], i
        for j, wb in enumerate(b, 1):
            last, row[j] = row[j], min(row[j] + 1, row[j - 1] + 1, last + (wa != wb))
    return row[len(b)] / max(len(a), 1)


# ---- The transcript: the clip's words, each with its time ---------------------
# Kept beside every clip as <file hash>.json, for whatever later follows the
# voice (a caption that lights the word being said, a guide that points at a
# control as it is named). The recogniser gives a time to every word it HEARD;
# the words ASKED FOR are laid along them (the longest run of matching words,
# difflib), and a word it misheard takes its time from its neighbours.

def transcript(clip: Clip, heard_words: list, seconds: float) -> dict:
    import difflib   # noqa: PLC0415
    asked = re.findall(r"[A-Za-z']+(?:-[A-Za-z']+)*[.,;:?!]*", heard_text(clip.speech))
    plain = lambda w: re.sub(r"[^a-z']", "", w.lower())   # noqa: E731
    a, b = [plain(w) for w in asked], [plain(w[0]) for w in heard_words]
    times = [None] * len(asked)
    for block in difflib.SequenceMatcher(None, a, b, autojunk=False).get_matching_blocks():
        for k in range(block.size):
            times[block.a + k] = (heard_words[block.b + k][1], heard_words[block.b + k][2])
    # A word with no time: spread evenly between the timed words round it.
    i = 0
    while i < len(times):
        if times[i] is not None:
            i += 1
            continue
        j = i
        while j < len(times) and times[j] is None:
            j += 1
        start = times[i - 1][1] if i > 0 else 0.0
        end = times[j][0] if j < len(times) else seconds
        step = (end - start) / (j - i)
        for k in range(i, j):
            times[k] = (start + (k - i) * step, start + (k - i + 1) * step)
        i = j
    words = [{"word": w, "start": round(t[0], 3), "end": round(t[1], 3)} for w, t in zip(asked, times)]
    sentences, first = [], 0
    for n, w in enumerate(asked):
        if w[-1] in ".?!" or n == len(asked) - 1:
            sentences.append({"text": " ".join(asked[first:n + 1]), "start": words[first]["start"], "end": words[n]["end"]})
            first = n + 1
    matched = sum(1 for x in difflib.SequenceMatcher(None, a, b, autojunk=False).get_matching_blocks() for _ in range(x.size))
    return {"file": clip.hash + ".ogg", "seconds": round(seconds, 3), "text": clip.text, "speech": clip.speech,
            "words_timed_by_ear": matched, "sentences": sentences, "words": words}



# ---- The commands -------------------------------------------------------------

def load_all(args):
    voice = load_voice(Path(args.voice))
    lexicon = Lexicon(Path(args.voice) / "lexicon.txt")
    clips, faults = build_clips(read_records(args), lexicon)
    return voice, lexicon, clips, faults


def manners_of(voice: dict) -> set:
    """The manners voice.txt has: "" (the usual) and every reference.<name>."""
    return {""} | {key[len("reference."):] for key in voice if key.startswith("reference.")}


def unknown_manners(clips, voice: dict) -> list:
    """What is wrong with the manners asked for: one line for each clip whose manner voice.txt does not have."""
    known = manners_of(voice)
    return [f"{c.keys[0]}: the manner '{c.manner}' is not in voice.txt (reference.{c.manner} and reference_text.{c.manner})"
            for c in clips if c.manner not in known]


def wanted(clips: dict, names: list) -> list:
    """The clips of the groups named (all of them when none is)."""
    if not names:
        return list(clips.values())
    known = {e for c in clips.values() for e in c.groups}
    for name in names:
        if name not in known:
            raise Problem(f"no group '{name}' (see the program's --narration-list)")
    return [c for c in clips.values() if any(e in names for e in c.groups)]


def totals(chosen: list) -> str:
    words = sum(c.words for c in chosen)
    return f"{len(chosen)} clips, {words} words, about {words / 150.0:.0f} minutes at 150 words a minute"


def cmd_list(args) -> int:
    voice, lexicon, clips, faults = load_all(args)
    chosen = wanted(clips, args.group)
    if args.changed:
        chosen = [c for c in chosen if c.speech != tidy(c.text)]
    if args.json:
        for c in chosen:
            print(json.dumps({"hash": c.hash, "keys": c.keys, "text": c.text, "speech": c.speech, "words": c.words,
                              "override": c.say is not None, "unsayable": unsayable(c.speech), "manner": c.manner}))
        return 0
    for c in chosen:
        used = c.keys[0] + (f" (+{len(c.keys) - 1} more)" if len(c.keys) > 1 else "")
        print(f"{c.hash}  {used}  {c.words} words{'  OVERRIDE' if c.say is not None else ''}"
              f"{'  MANNER ' + c.manner if c.manner else ''}")
        print(f"  screen: {c.text}")
        print(f"  speech: {c.speech}")
        if unsayable(c.speech):
            print(f"  UNSAYABLE: {unsayable(c.speech)}")
        print()
    print(totals(chosen))
    if args.rules:
        print("\nThe lexicon's rules, and how often each fired over every text:")
        for rule in lexicon.rules:
            print(f"  {rule.hits:5d}  line {rule.line_no:3d}  {rule.source}")
    for fault in faults:
        print("FAULT: " + fault)
    return 1 if faults else 0


def cmd_status(args) -> int:
    voice, _, clips, faults = load_all(args)
    folder = Path(args.clips)
    files, manifest = clip_files(folder), read_manifest(folder)
    state = {h: clip_state(c, files, manifest, voice["version"]) for h, c in clips.items()}
    groups = []
    for c in clips.values():
        groups += [e for e in c.groups if e not in groups]
    print(f"{'group':24s} clips baked missing stale")
    for e in groups:
        mine = [c for c in clips.values() if e in c.groups]
        n = {s: sum(state[c.hash] == s for c in mine) for s in ("baked", "missing", "stale")}
        print(f"{e:24s} {len(mine):5d} {n['baked']:5d} {n['missing']:7d} {n['stale']:5d}")
    n = {s: sum(v == s for v in state.values()) for s in ("baked", "missing", "stale")}
    print(f"{'ALL (each text once)':24s} {len(clips):5d} {n['baked']:5d} {n['missing']:7d} {n['stale']:5d}")
    orphans = sorted((files | set(manifest)) - set(clips))
    print(f"\n{totals(list(clips.values()))}")
    baked_s = sum(manifest[h]["seconds"] for h, s in state.items() if s == "baked")
    print(f"clips in {folder}: {len(files)} files, {baked_s / 60.0:.1f} minutes baked; "
          f"{len(orphans)} no text uses any more{' (bake --prune removes them)' if orphans else ''}")
    print(f"voice: version {voice['version']}, backend {voice['backend']}"
          f"{'' if voice['backend'] in BACKENDS else ' (unknown)'}, model {voice.get('model', '?')}")
    if voice.get("host"):
        print(f"remote voice (bake --remote): {voice['host']}:{voice.get('remote_root', '?')}, {voice.get('remote_dtype', 'fp32')}")
    print(f"ffmpeg: {FFMPEG if Path(FFMPEG).is_file() else 'NOT FOUND'}")
    name, _ = find_recogniser(voice)
    print(f"speech recogniser for the round trip: {name or 'none installed (that check is off)'}")
    for fault in faults:
        print("FAULT: " + fault)
    return 1 if faults else 0


def take_seed(clip: Clip, attempt: int, voice: dict) -> int:
    """The seed of a take: from the clip's name (the same take every bake), or the
    first seed voice.txt fixes for its manner (seed.<manner>); a retry adds one."""
    first = voice.get(f"seed.{clip.manner}") if clip.manner else voice.get("seed")
    base = int(first) if first is not None else int(clip.hash, 16)
    return (base + attempt) & 0x7FFFFFFF


def judge_take(clip: Clip, wav: Path, ogg: Path, voice: dict, hear, heard_cli):
    """A take made into a finished clip and judged (the same for every backend
    and for the remote bake): trimmed, brought to one loudness, measured, heard
    back. Returns (what is wrong: [] if nothing, the measurements, the
    transcript or None). 'hear' is a worker that hears with word times (or
    None); 'heard_cli' a plain recogniser (or None)."""
    try:
        encode(wav, ogg, voice)
    except Problem as e:
        return [str(e)], None, None
    m = measure(ogg)
    wrong = quality(clip, m, voice)
    script = None
    asked = heard_text(clip.speech)   # the fillers are no words: never counted against a clip
    if not wrong and hear is not None:
        reply = hear.ask({"cmd": "hear", "path": str(ogg)})
        error = word_error(asked, reply["text"])
        if error > float(voice["recognise_max_error"]):
            wrong.append(f"heard back with {error:.0%} of the words wrong: {reply['text'][:160]}")
        script = transcript(clip, reply["words"], m["seconds"])
    if not wrong and heard_cli is not None:
        error = word_error(asked, heard_cli(ogg))
        if error > float(voice["recognise_max_error"]):
            wrong.append(f"heard back with {error:.0%} of the words wrong")
    return wrong, m, script


# ---- Listening as they come: a readable copy of every clip kept ---------------
# For a manner voice.txt gives a folder (listen.<manner> = DIR, from the
# host's root), or for every clip with --listen DIR, each clip kept is
# also written as DIR/NN_<slug>.flac (lossless, opens in any player) with
# DIR/NN_<slug>.txt (its words): someone can listen while a long bake runs.
# NN is the clip's place in its group: a chapter's or a tour step's
# number ("tour03_"), "intro_" for an intro.

def listen_name(clip: Clip, order: int) -> str:
    slug = "-".join(re.findall(r"[a-z0-9]+", clip.text.lower())[:6])[:48] or clip.hash
    if clip.places:
        _, kind, step = clip.places[0]
        lead = f"{step:02d}" if kind == "chapter" else f"tour{step:02d}" if kind == "tour" else "intro"
    else:
        lead = f"{order:02d}"
    return f"{lead}_{slug}"


def listen_folder(args, clip: Clip, voice: dict):
    if args.no_listen:
        return None
    if args.listen:
        return Path(args.listen)
    where = voice.get(f"listen.{clip.manner}") if clip.manner else None
    return (ROOT / where) if where else None


def listen_copy(folder: Path, clip: Clip, ogg: Path, order: int) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    name = listen_name(clip, order)
    run_ffmpeg(["-i", str(ogg), "-c:a", "flac", str(folder / (name + ".flac"))])
    words = f"{clip.text}\n" + (f"\nspoken as: {clip.speech}\n" if clip.speech != clip.text else "")
    (folder / (name + ".txt")).write_text(words, encoding="utf-8")
    return folder / (name + ".flac")


# ---- The remote bake: the voice on the server's GPU ---------------------------
# voice.txt names a machine (host) and a folder on it (remote_root) where the
# speech model and the server's GPU runner live. bake --remote then:
#   1. makes a JOB FOLDER there (remote_root/jobs/narration-<name>) with
#      tools/narration_remote_worker.py, the manners' reference clips and a
#      setup (model, precision: remote_dtype), and a local twin of it in
#      ~/.cache/perdia-narration/<name>/;
#   2. appends a line to jobs.jsonl for every take wanted (the speech model's
#      text, the seed, the manner) and copies the file across;
#   3. starts the worker through the server's tts/run.sh (its GPU lock, and
#      ComfyUI asked to free its memory), with a lock of the folder's own so
#      only one worker serves it;
#   4. every few seconds pulls the finished takes back (rsync) and finishes and
#      judges each one HERE exactly as a local bake does (judge_take); a take
#      that fails asks for the next seed, up to 'attempts';
#   5. when every clip is kept or given up, leaves the file 'end' for the
#      worker, which then stops.
# The job folder's name comes from the clips' folder and the voice's version,
# and a take's id from its clip, text, manner, precision and seed: a bake
# stopped at any point and started again finds the takes already made (there
# or here) and makes only the rest. Nothing asks a question: ssh runs with
# BatchMode, so it is safe to leave running for hours.

SSH = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=20", "-o", "ServerAliveInterval=30", "-o", "ServerAliveCountMax=6"]
WORKER_BUSY = 75   # the exit code of 'flock -n' when another worker already serves the folder


class RemoteVoice:
    def __init__(self, voice: dict, voice_dir: Path, clips_dir: Path):
        for key in ("host", "remote_root"):
            if not voice.get(key):
                raise Problem(f"voice.txt has no '{key}': the remote bake needs host and remote_root")
        self.voice, self.host = voice, voice["host"]
        root = voice["remote_root"].rstrip("/")
        self.python = voice.get("remote_python", root + "/tts/venv/bin/python")
        self.model = voice.get("remote_model", root + "/models/Qwen3-TTS/Qwen3-TTS-12Hz-1.7B-Base")
        self.run = voice.get("remote_run", root + "/tts/run.sh")
        self.dtype = voice.get("remote_dtype", "fp32")
        if self.dtype not in ("fp32", "bf16"):
            raise Problem(f"voice.txt: remote_dtype is fp32 or bf16, not {self.dtype}")
        name = "narration-" + text_hash(str(clips_dir) + " " + voice["version"])[:12]
        self.job = f"{root}/jobs/{name}"
        self.local = Path(os.path.expanduser("~/.cache/perdia-narration")) / name
        (self.local / "out").mkdir(parents=True, exist_ok=True)
        (self.local / "ref").mkdir(exist_ok=True)
        self.voice_dir = voice_dir
        self.proc, self.launched, self.failures = None, 0.0, 0
        self.ids = {json.loads(l)["id"] for l in self._jobs_path().read_text(encoding="utf-8").splitlines() if l.strip()} \
            if self._jobs_path().is_file() else set()

    def _jobs_path(self) -> Path:
        return self.local / "jobs.jsonl"

    def _sh(self, command: str, timeout: float = 120) -> str:
        done = subprocess.run(SSH + [self.host, command], capture_output=True, text=True, timeout=timeout)
        if done.returncode != 0:
            raise Problem(f"ssh {self.host} '{command[:80]}' failed ({done.returncode}): {done.stderr.strip()[-300:]}")
        return done.stdout

    def _rsync(self, *arguments) -> None:
        done = subprocess.run(["rsync", "-a", "-e", " ".join(SSH)] + list(arguments), capture_output=True, text=True, timeout=600)
        if done.returncode not in (0, 24):   # 24: a file vanished meanwhile (a .part renamed): harmless
            raise Problem(f"rsync failed ({done.returncode}): {done.stderr.strip()[-300:]}")

    def prepare(self, manners: set) -> None:
        """The job folder, here and there: the worker, the references of the manners wanted, the setup."""
        pairs = {"": (self.voice.get("reference", "reference.wav"), self.voice.get("reference_text", "reference.txt"))}
        for name in manners - {""}:
            pairs[name] = (self.voice[f"reference.{name}"], self.voice.get(f"reference_text.{name}", ""))
        setup = {"model": self.model, "dtype": self.dtype, "idle_minutes": 10, "manners": {}}
        for name, (wav, words) in pairs.items():
            stem = name or "usual"
            for src, ext in ((wav, ".wav"), (words, ".txt")):
                if not (self.voice_dir / src).is_file():
                    raise Problem(f"the voice's reference for the manner '{name or 'usual'}' is missing: {self.voice_dir / src}")
                shutil.copyfile(self.voice_dir / src, self.local / "ref" / (stem + ext))
            setup["manners"][name] = ["ref/" + stem + ".wav", "ref/" + stem + ".txt"]
        (self.local / "setup.json").write_text(json.dumps(setup, indent=1) + "\n", encoding="utf-8")
        shutil.copyfile(Path(__file__).with_name("narration_remote_worker.py"), self.local / "worker.py")
        self._jobs_path().touch()
        self._sh(f"mkdir -p {shlex.quote(self.job)}/out && rm -f {shlex.quote(self.job)}/end")
        self._rsync(str(self.local / "setup.json"), str(self.local / "worker.py"), str(self.local / "jobs.jsonl"),
                    str(self.local / "ref"), f"{self.host}:{self.job}/")

    def take_id(self, clip: Clip, text: str, seed: int) -> str:
        return f"{clip.hash}-{text_hash(text + '|' + clip.manner + '|' + self.dtype)[:8]}-{seed}"

    def ask(self, clip: Clip, text: str, seed: int) -> str:
        """Asks for a take (once: a take asked before, in this bake or an earlier one, is not asked again)."""
        take = self.take_id(clip, text, seed)
        if take not in self.ids:
            with open(self._jobs_path(), "a", encoding="utf-8") as f:
                f.write(json.dumps({"id": take, "text": text, "seed": seed, "manner": clip.manner}) + "\n")
            self.ids.add(take)
        return take

    def push(self) -> None:
        self._rsync(str(self._jobs_path()), f"{self.host}:{self.job}/jobs.jsonl")

    def pull(self) -> None:
        self._rsync("--include=*.wav", "--include=*.err", "--exclude=*", f"{self.host}:{self.job}/out/", str(self.local / "out") + "/")

    def result(self, take: str):
        """('wav', path), ('err', reason) or None while it is not made yet."""
        wav, err = self.local / "out" / (take + ".wav"), self.local / "out" / (take + ".err")
        if wav.is_file():
            return "wav", wav
        if err.is_file():
            return "err", err.read_text(encoding="utf-8", errors="replace")
        return None

    def keep_running(self) -> None:
        """Starts the worker if none runs for this folder (or it stopped, idle); gives up after
        three starts in a row that fail for another reason (the reason: its log, worker.out)."""
        if self.proc is not None and self.proc.poll() is None:
            return
        if self.proc is not None:
            code = self.proc.returncode
            self.proc = None
            if code not in (0, WORKER_BUSY):
                self.failures += 1
                tail = subprocess.run(SSH + [self.host, f"tail -n 15 {shlex.quote(self.job)}/worker.out"], capture_output=True,
                                      text=True, timeout=60).stdout
                print(f"the remote worker stopped ({code}); its log ends:\n{tail}", flush=True)
                if self.failures >= 3:
                    raise Problem(f"the remote worker failed three times in a row ({self.host}:{self.job}/worker.out)")
            if code == WORKER_BUSY and time.time() - self.launched < 60:
                return   # another worker serves the folder (an earlier bake's): look again in a minute
        job = shlex.quote(self.job)
        command = (f"cd {job} && exec flock -n -E {WORKER_BUSY} {job}/worker.lock {shlex.quote(self.run)} "
                   f"{shlex.quote(self.python)} {job}/worker.py {job} >> {job}/worker.out 2>&1")
        self.proc = subprocess.Popen(SSH + [self.host, command], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                     stderr=subprocess.DEVNULL)
        self.launched = time.time()

    def made_one(self) -> None:
        self.failures = 0

    def finish(self) -> None:
        """'end' for the worker (it stops once its jobs are done); the ssh is waited for a while."""
        try:
            self._sh(f"touch {shlex.quote(self.job)}/end")
        except (Problem, subprocess.TimeoutExpired) as e:
            print(f"could not leave 'end' for the remote worker ({e}); it stops by itself when idle")
        if self.proc is not None:
            try:
                self.proc.wait(timeout=120)
            except subprocess.TimeoutExpired:
                self.proc.terminate()


def bake_remote(todo: list, voice: dict, args, folder: Path, keep, reject, hear) -> None:
    """The remote bake's loop (see RemoteVoice): every clip's first take asked for at once,
    then the takes judged as they come back, a failed one replaced by the next seed."""
    remote = RemoteVoice(voice, Path(args.voice), folder)
    remote.prepare({c.manner for c in todo})
    print(f"remote: {remote.host}:{remote.job} ({remote.dtype}); takes kept here in {remote.local}", flush=True)
    state = {}   # clip hash -> [attempt, take id, what was wrong]
    for clip in todo:
        state[clip.hash] = [0, remote.ask(clip, model_text(clip.speech), take_seed(clip, 0, voice)), ["never tried"]]
    remote.push()
    attempts = max(1, int(voice["attempts"]))
    left, started = list(todo), time.time()
    with tempfile.TemporaryDirectory(prefix="narration-") as tmp:
        ogg = Path(tmp) / "take.ogg"
        while left:
            remote.pull()
            changed = False
            for clip in list(left):
                attempt, take, _ = state[clip.hash]
                got = remote.result(take)
                if got is None:
                    continue
                remote.made_one()
                if got[0] == "err":
                    wrong, m, script = [f"the remote voice: {got[1]}"], None, None
                else:
                    wrong, m, script = judge_take(clip, got[1], ogg, voice, hear, None)
                if not wrong:
                    keep(clip, ogg, m, script)
                    left.remove(clip)
                elif attempt + 1 < attempts:
                    state[clip.hash] = [attempt + 1, remote.ask(clip, model_text(clip.speech), take_seed(clip, attempt + 1, voice)), wrong]
                    print(f"  {clip.hash} {clip.keys[0]}: take {attempt + 1} failed ({'; '.join(wrong)}): another", flush=True)
                    changed = True
                else:
                    reject(clip, ogg if ogg.is_file() and got[0] == "wav" else None, wrong)
                    left.remove(clip)
            if changed:
                remote.push()
            if left:
                remote.keep_running()
                time.sleep(3.0)
    remote.finish()
    print(f"remote: {len(todo)} clips in {time.time() - started:.0f} s", flush=True)


def cmd_bake(args) -> int:
    voice, _, clips, faults = load_all(args)
    if faults:
        raise Problem("the list has faults (narration_bake.py check shows them): nothing baked")
    if not args.all and not args.group:
        raise Problem("bake what? --all, or --group NAME (more than once for several)")
    backend_name = args.backend or voice["backend"]
    if backend_name not in BACKENDS:
        raise Problem(f"no backend '{backend_name}' ({', '.join(sorted(BACKENDS))})")
    if args.remote and backend_name != "qwen":
        raise Problem("--remote runs the real voice (qwen) on the server: not with another backend")
    folder = Path(args.clips).resolve()
    if backend_name == "tone" and folder == (ROOT / "assets" / "narration").resolve():
        raise Problem("the tone backend makes beeps, which are never committed: give --clips DIR (somewhere else)")
    # What a line records as the voice: the version in voice.txt, or "tone"
    # for the test backend, so a beep can never pass for a baked clip.
    voice_version = "tone" if backend_name == "tone" else voice["version"]
    folder.mkdir(parents=True, exist_ok=True)
    files, manifest = clip_files(folder), read_manifest(folder)
    chosen = wanted(clips, [] if args.all else args.group)
    bad_text = [c for c in chosen if unsayable(c.speech)]
    if bad_text:
        raise Problem(f"{len(bad_text)} texts still hold characters a voice cannot say, the first at {bad_text[0].keys[0]} "
                      f"({unsayable(bad_text[0].speech)}): a lexicon rule or a 'say' is needed (narration_bake.py check)")
    bad_manner = unknown_manners(chosen, voice)
    if bad_manner:
        raise Problem(bad_manner[0])
    todo = [c for c in chosen if args.force or clip_state(c, files, manifest, voice_version) != "baked"]
    recogniser_name, heard = (None, None) if backend_name == "tone" or args.no_recogniser else find_recogniser(voice)
    by_voice = backend_name == "qwen" and not args.no_recogniser   # the voice's own worker hears, with a time for every word
    hear = None
    if by_voice:
        heard = None
        if args.remote:   # the voice speaks on the server; a worker here only hears (on the CPU: the GPU stays free)
            recogniser_name, hear = "whisper, here, on the CPU", VoiceWorker(hear_only=True)
        else:
            recogniser_name, hear = "whisper, in the voice's worker", VOICE
    print(f"baking {len(todo)} of {len(chosen)} clips with backend '{backend_name}'{' on ' + voice.get('host', '?') if args.remote else ''}"
          f" into {folder} (round trip: {recogniser_name or 'off'})")
    count = {"kept": 0, "failed": 0}

    def keep(clip, ogg, m, script):
        shutil.copyfile(ogg, folder / f"{clip.hash}.ogg.tmp")
        os.replace(folder / f"{clip.hash}.ogg.tmp", folder / f"{clip.hash}.ogg")
        if script is not None:
            (folder / f"{clip.hash}.json").write_text(json.dumps(script, indent=1) + "\n", encoding="utf-8")
        manifest[clip.hash] = {"speech": clip.speech_hash, "voice": voice_version, "keys": ",".join(clip.keys),
                               "seconds": m["seconds"], "manner": clip.manner}
        write_manifest(folder, manifest)
        count["kept"] += 1
        n = count["kept"] + count["failed"]
        print(f"[{n}/{len(todo)}] {clip.hash} {clip.keys[0]}: {m['seconds']:.1f} s, {clip.words} words "
              f"({clip.words * 60.0 / m['seconds']:.0f} a minute{', ' + clip.manner if clip.manner else ''}), "
              f"{m['loudness']:.1f} LUFS, peak {m['peak']:.1f} dBFS", flush=True)
        where = listen_folder(args, clip, voice)
        if where is not None:
            print(f"    to listen: {listen_copy(where, clip, ogg, n)}", flush=True)

    def reject(clip, ogg, wrong):
        count["failed"] += 1
        (folder / "rejected").mkdir(exist_ok=True)
        if ogg is not None and ogg.is_file():
            shutil.copyfile(ogg, folder / "rejected" / f"{clip.hash}.ogg")
        print(f"[{count['kept'] + count['failed']}/{len(todo)}] FAILED {clip.hash} {clip.keys[0]}: {'; '.join(wrong)}", flush=True)

    if args.remote:
        if todo:
            if hear is not None:
                hear.start(Path(args.voice), voice)
            bake_remote(todo, voice, args, folder, keep, reject, hear)
    else:
        with tempfile.TemporaryDirectory(prefix="narration-") as tmp:
            for clip in todo:
                wav, ogg = Path(tmp) / "take.wav", Path(tmp) / "take.ogg"
                wrong, m, script = ["never tried"], None, None
                for attempt in range(max(1, int(voice["attempts"]))):
                    BACKENDS[backend_name](model_text(clip.speech), take_seed(clip, attempt, voice), Path(args.voice), voice, wav,
                                           clip.manner)
                    wrong, m, script = judge_take(clip, wav, ogg, voice, hear, heard)
                    if not wrong:
                        break
                if wrong:
                    reject(clip, ogg, wrong)
                else:
                    keep(clip, ogg, m, script)
    # The keys of every line follow the texts as they are now (a step put in
    # the middle moves them; no clip is baked again for that).
    for h, line in manifest.items():
        if h in clips:
            line["keys"] = ",".join(clips[h].keys)
    orphans = sorted((clip_files(folder) | set(manifest)) - set(clips))
    if args.prune:
        for h in orphans:
            (folder / f"{h}.ogg").unlink(missing_ok=True)
            (folder / f"{h}.json").unlink(missing_ok=True)
            manifest.pop(h, None)
        print(f"pruned {len(orphans)} clips no text uses any more")
    elif orphans:
        print(f"{len(orphans)} clips are used by no text any more (--prune removes them)")
    write_manifest(folder, manifest)
    if hear is not None:
        hear.stop()
    VOICE.stop()
    print(f"{count['kept']} baked, {count['failed']} failed")
    return 1 if count["failed"] else 0


def own_faults() -> list:
    """The self-checks that need neither a program nor clips: the hash
    vectors, the cue vectors, the fillers and the word-error cases."""
    failures = []
    for digest, text in hash_vectors():
        if text_hash(text) != digest:
            failures.append(f"hash of {text!r}: {text_hash(text)}, but {HASH_VECTORS.name} says {digest}")
    failures += cue_vector_faults()
    failures += filler_faults()
    failures += word_error_faults()
    return failures


def cmd_vectors(args) -> int:
    """The engine's ctest: only the checks that need no program, clips or
    voice folder. One summary line; 0 when all pass, 1 otherwise."""
    failures = own_faults()
    for f in failures:
        print("FAIL: " + f)
    print("narration_bake vectors: " + (f"{len(failures)} failed" if failures
          else f"all passed ({len(hash_vectors())} hashes, {len(cue_vectors())} cues, fillers, word errors)"))
    return 1 if failures else 0


def cmd_check(args) -> int:
    """What ctest runs. FAILS on: the two hashes disagreeing, a cue's phrase
    that its step does not speak (or found elsewhere than the C side finds it), a manifest that
    does not parse, a clip file without a line or a line without its file, a clip file without its
    transcript (.json), a
    STALE clip (its speech text, the voice's version or its manner changed), a
    text left with unsayable characters, a manner voice.txt does not have.
    Reports, and passes:
    clips still missing (they are baked in stages), clips no text uses."""
    failures = [f for f in own_faults() if not f.startswith("cue '")]
    voice, _, clips, faults = load_all(args)
    failures += faults
    failures += unknown_manners(clips.values(), voice)
    for c in clips.values():
        if unsayable(c.speech):
            failures.append(f"{c.keys[0]}: the speech text still holds {unsayable(c.speech)!r}: \"{c.speech}\" "
                            f"(a rule in the voice folder's lexicon.txt, or a 'say' beside the text)")
        if c.words == 0:
            failures.append(f"{c.keys[0]}: nothing to say")
    folder = Path(args.clips)
    files, manifest = clip_files(folder), read_manifest(folder)
    failures += cue_faults(clips.values(), folder)
    for h in sorted(files - set(manifest)):
        failures.append(f"{h}.ogg has no line in the manifest (bake wrote neither: remove it, or bake it)")
    for h in sorted(set(manifest) - files):
        failures.append(f"the manifest lists {h} but {h}.ogg is not there")
    # A baked clip's transcript (its timed words: the cues and the subtitles read them) is baked beside it.
    for h in sorted(files):
        if not (folder / f"{h}.json").is_file():
            failures.append(f"{h}.ogg has no transcript ({h}.json) beside it: bake it again")
    state = {h: clip_state(c, files, manifest, voice["version"]) for h, c in clips.items()}
    for h, s in state.items():
        if s == "stale" and h in manifest:
            line = manifest[h]
            why = (f"baked with voice '{line['voice']}', the voice is now version {voice['version']}" if line["voice"] != voice["version"]
                   else f"baked in the {line.get('manner') or 'usual'} manner, its text now asks for the {clips[h].manner or 'usual'} one"
                   if line.get("manner", "") != clips[h].manner
                   else "what is spoken for its text has changed (the lexicon, or its 'say')")
            failures.append(f"{h}.ogg ({clips[h].keys[0]}) is STALE: {why}. Bake it again.")
    n = {s: sum(v == s for v in state.values()) for s in ("baked", "missing", "stale")}
    orphans = sorted((files | set(manifest)) - set(clips))
    print(f"narration: {totals(list(clips.values()))}")
    print(f"narration: {n['baked']} baked, {n['missing']} missing (not a failure: baked in stages), {n['stale']} stale; "
          f"{len(orphans)} clips no text uses")
    print(f"narration: {sum(len(p) for c in clips.values() for _, p in c.cues)} cues in {sum(len(c.cues) for c in clips.values())} "
          f"steps, each phrase looked for among the words spoken")
    for f in failures:
        print("FAIL: " + f)
    if not failures:
        print("narration: all passed")
    return 1 if failures else 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Bakes the narrator's clips (see this file's opening comment).")
    parser.add_argument("--root", default=".", help="the host project's root (default: the current directory)")
    parser.add_argument("--program", help="the host program, asked for --narration-list (required by list, status, bake, check)")
    parser.add_argument("--list-file", help="read the list from a file instead of running the program")
    parser.add_argument("--clips", default="assets/narration", help="the clips' folder (default <root>/assets/narration)")
    parser.add_argument("--voice", default="voice", help="the voice's folder: voice.txt, lexicon.txt (default <root>/voice)")
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("list", help="what would be spoken: screen text and speech text side by side")
    p.add_argument("--group", action="append", default=[])
    p.add_argument("--changed", action="store_true", help="only the texts the lexicon or an override changed")
    p.add_argument("--rules", action="store_true", help="and how often each lexicon rule fired")
    p.add_argument("--json", action="store_true", help="one JSON object a line")
    sub.add_parser("status", help="baked / missing / stale for each group, and what is installed")
    p = sub.add_parser("bake", help="synthesise the missing and the stale clips")
    p.add_argument("--group", action="append", default=[])
    p.add_argument("--all", action="store_true")
    p.add_argument("--backend", help="instead of voice.txt's: " + ", ".join(sorted(BACKENDS)))
    p.add_argument("--prune", action="store_true", help="remove the clips no text uses any more")
    p.add_argument("--force", action="store_true", help="bake the chosen clips even if they are up to date")
    p.add_argument("--no-recogniser", action="store_true", help="skip the round trip even if a recogniser is installed")
    p.add_argument("--remote", action="store_true", help="speak on the server voice.txt names (host, remote_root): resumable")
    p.add_argument("--listen", help="a readable copy (.flac + .txt) of every clip kept, into this folder")
    p.add_argument("--no-listen", action="store_true", help="no readable copies (not even a manner's listen.<manner>)")
    sub.add_parser("check", help="the quick test (the host's ctest check of its clips)")
    sub.add_parser("vectors", help="the self-checks that need no program or clips (the engine's ctest)")
    args = parser.parse_args()
    global ROOT
    ROOT = Path(args.root).resolve()
    args.clips = str(ROOT / args.clips)     # an absolute path stays as it is
    args.voice = str(ROOT / args.voice)
    if args.program:
        args.program = str(Path(args.program).resolve())
    try:
        if args.command != "vectors" and not (args.program or args.list_file):
            raise Problem("--program PATH is required (the host program, asked for --narration-list; it has no default)")
        return {"list": cmd_list, "status": cmd_status, "bake": cmd_bake, "check": cmd_check,
                "vectors": cmd_vectors}[args.command](args)
    except Problem as e:
        print(f"narration_bake.py: {e}", file=sys.stderr)
        return 2 if args.command != "check" else 1
    except BrokenPipeError:
        return 0
    except KeyboardInterrupt:
        print("narration_bake.py: interrupted (a bake started again goes on from what is made)", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
