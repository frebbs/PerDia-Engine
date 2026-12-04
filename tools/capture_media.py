#!/usr/bin/env python3
# =============================================================================
# tools/capture_media.py: records a game's README pictures and clips
#
# One tool for every game on the engine. A game describes its shots in a small
# text file of its own (docs/media/shots.cfg; the format is below and in
# docs/README_STANDARD.md), and this tool runs the game once per shot with the
# engine's snapshot recorder (PERDIA_SNAP, PERDIA_SNAP_REC: core/snap.h) and its
# scenes (PERDIA_SCENE and the rest: core/app_dev.c, plus the game's own
# variables through its GAME_DEV_SCENE hook), encodes every result the same
# way, and checks every file it wrote:
#
#   stills  JPEG, 1280 pixels wide           <game>-<shot>.jpg
#   clips   animated WebP, 800 wide, 30 fps   <game>-<shot>.webp   (or MP4: clip_format = mp4)
#
# Everything is recorded in GAME time with the clock fixed at 1/30 s a frame
# (rec_fps = 25: 1/25 s, PERDIA_SNAP_FPS), so the same shots file gives the same
# footage on every run. A still is the
# first frame of a recording that starts at its moment: game time too, not
# the wall clock.
#
# Each run gets a THROWAWAY profile in a temporary folder: the player's own
# settings, scores and achievements are never read or touched. The game is
# told through PERDIA_SAVE_DIR (systems/kvfile.h: its save folder is then
# <that folder>/<org>/<app>/ on every system); XDG_DATA_HOME is set to the same
# folder, which on Linux also keeps everything else away from ~/.local/share.
# (XDG_DATA_HOME alone would not do: macOS and Windows do not read it.) A
# snapshot run also reads no keyboard or gamepad (App.unattended).
#
# Raw frames are big (1920 x 1080 x 4 bytes = 8 MB a frame, about 250 MB a
# second): they go to CAPTURE_TMP (default ~/.cache/perdia_capture), never to a
# small /tmp, and each is deleted as soon as it is encoded.
#
#   tools/capture_media.py SHOTS GAME [--out DIR] [--only a,b] [--jobs N] [--dry-run]
#   tools/capture_media.py --check SHOTS [SHOTS...]      parse only: no game, no display
#
# GAME is the game's program in a build folder. It must keep the scenes and the
# recorder: a Debug build, or a Release build configured with -DPERDIA_MEDIA=ON
# (faster: no sanitizers). The tool needs Python 3 and ffmpeg (with libwebp,
# and libx264 for MP4 clips). PERDIA_DISPLAY in the environment picks the monitor
# the windows open on; every other PERDIA_ variable of the caller is dropped, so
# only the shots file decides a scene.
#
# ----- The shots file ---------------------------------------------------------
#   # a comment; blank lines are ignored
#   game = arena                  the first part of every file name (required)
#   save = perdia/perdia-arena     GAME_SAVE_ORG/GAME_SAVE_APP: where the profile's
#                                 save files go (needed for save: and profile)
#   profile = profile             a folder beside the shots file whose files
#                                 (save.cfg, scores.cfg...) start every profile
#   still_width = 1280, clip_width = 800, clip_fps = 30, clip_quality = 75,
#   clip_format = webp            the standard's sizes: change them only with a reason
#   rec_fps = 30                  the recorder's frames per game second (PERDIA_SNAP_FPS,
#                                 1..120); clip_fps follows it unless it is set too
#
#   still <name> <at>             [tokens]   one frame at <at> seconds of game time
#   clip  <name> <start> <secs>   [tokens]   <secs> seconds from <start>
#   pair  <name> <start> <secs>   [tokens] | [tokens]   two runs side by side, the
#                                 tokens after | added for the right-hand one
#   join  <name> <clip> <clip>... clips (usually marked part) one after another
#
#   tokens: VAR=value   an environment variable for the run (PERDIA_SCENE=bot,
#                       PERDIA_WAVE=5, the game's own PERDIA_...; a game with a GAME_SNAP_READY
#                       hook starts every time from the moment it says yes: core/snap.h)
#           save:key=value   a line of the profile's save.cfg (sprites=0...)
#           crop:WxH+X+Y     (still) that part of the 1920 x 1080 frame, at full size
#           still:T          (clip, pair) also a still T seconds into the clip
#                            (<name>.jpg; a pair: <name>-left.jpg and <name>-right.jpg)
#           part             (clip) recorded for a join only: no file of its own
#           args:A,B,C       a HOST program (one that records through core/host.h, not core/snap.h: perdia_view)
#                            is started with these command-line arguments, comma-separated, and the tool adds its
#                            own --rec, --rec-start, --rec-frames and --rec-fps; the frames come back as numbered
#                            BMP files, which are encoded the same way. No scene variables are read by such a
#                            program, so a host shot has args: and exe: and nothing else
#           exe:PATH         another program for this run, PATH relative to the folder of the
#                            GAME given on the command line (exe:../halls/perdia_halls): a join
#                            of clips from several games of one build, as the engine's showreel
# =============================================================================

import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field

REC_FPS = 30                     # SNAP_REC_FPS in core/snap.h: the recorder's default frames per game second
REC_FPS_MAX = 120                # SNAP_FPS_MAX in core/snap.h
WAIT_SECONDS = 120               # SNAP_WAIT_MAX_SECONDS in core/snap.h: the longest wait for a game's moment
MAX_SECONDS = 30.0               # longest clip: 30 s is 7.5 GB of raw frames
HEADER_KEYS = {
    "game": None, "save": None, "profile": None,
    "still_width": 1280, "clip_width": 800, "clip_fps": 30, "clip_quality": 75, "clip_format": "webp",
    "rec_fps": REC_FPS,
}
KINDS = ("still", "clip", "pair", "join")
NAME_RE = re.compile(r"^[a-z0-9][a-z0-9-]*$")              # file-name safe: arena-<name>.jpg
VAR_RE = re.compile(r"^([A-Z][A-Z0-9_]*)=(.*)$")
CROP_RE = re.compile(r"^(\d+)x(\d+)\+(\d+)\+(\d+)$")
RESERVED_VARS = {"PERDIA_SNAP", "PERDIA_SNAP_AT", "PERDIA_SNAP_REC", "PERDIA_SNAP_FPS", "PERDIA_SAVE_DIR", "XDG_DATA_HOME", "HOME", "PATH"}


class ShotsError(Exception):
    """A mistake in a shots file, with the file and line it is on."""


@dataclass
class Shot:
    kind: str
    name: str
    line: int
    at: float = 0.0               # still: the moment; clip and pair: the start
    seconds: float = 0.0          # clip and pair: how long
    env: dict = field(default_factory=dict)
    save: dict = field(default_factory=dict)
    right_env: dict = field(default_factory=dict)    # pair: added for the right-hand run
    right_save: dict = field(default_factory=dict)
    crop: tuple = None            # still: (w, h, x, y)
    still_at: float = None        # clip and pair: also a still this far into the clip
    part: bool = False            # clip: only for a join
    parts: list = field(default_factory=list)        # join: the clips' names
    exe: str = None               # exe:PATH: another program, relative to GAME's folder
    args: list = None             # args:A,B: a host program's command line (recorded by --rec, as BMP files)


@dataclass
class Shots:
    path: str
    header: dict
    shots: list


# ----- Reading the shots file -------------------------------------------------

def _number(text, what, where, positive=False):
    try:
        value = float(text)
    except ValueError:
        raise ShotsError(f"{where}: {what} '{text}' is not a number") from None
    if value < 0 or (positive and value == 0) or value != value:   # (NaN is the one value not equal to itself)
        raise ShotsError(f"{where}: {what} must be {'more than' if positive else 'at least'} 0")
    return value


def _tokens(words, shot, where, header, right=False):
    """Reads a shot's tokens into it ('right': the tokens after a pair's |)."""
    env = shot.right_env if right else shot.env
    save = shot.right_save if right else shot.save
    for w in words:
        if w == "part":
            if shot.kind != "clip":
                raise ShotsError(f"{where}: 'part' is for a clip")
            shot.part = True
        elif w.startswith("save:"):
            m = re.match(r"^save:([a-z0-9_]+)=(\S+)$", w)
            if not m:
                raise ShotsError(f"{where}: '{w}' is not save:key=value")
            if header["save"] is None:
                raise ShotsError(f"{where}: '{w}' needs a 'save =' line (the game's save folder)")
            save[m.group(1)] = m.group(2)
        elif w.startswith("exe:"):
            if right or not re.match(r"^[A-Za-z0-9._/-]+$", w[4:]) or w[4:].startswith("/"):
                raise ShotsError(f"{where}: '{w}': exe:PATH is a relative path to a program, on the left of a pair")
            shot.exe = w[4:]
        elif w.startswith("args:"):
            if right or shot.kind not in ("still", "clip") or not re.match(r"^args:[A-Za-z0-9._=/+-]+(,[A-Za-z0-9._=/+-]+)*$", w):
                raise ShotsError(f"{where}: '{w}': args:A,B,C is a comma-separated command line for a still or a clip")
            shot.args = w[5:].split(",")
        elif w.startswith("crop:"):
            m = CROP_RE.match(w[5:])
            if shot.kind != "still" or not m:
                raise ShotsError(f"{where}: '{w}': crop:WxH+X+Y is for a still")
            cw, ch, cx, cy = (int(g) for g in m.groups())
            if cw < 16 or ch < 16 or cx + cw > 1920 or cy + ch > 1080:
                raise ShotsError(f"{where}: '{w}' is not inside the 1920 x 1080 frame")
            shot.crop = (cw, ch, cx, cy)
        elif w.startswith("still:"):
            if shot.kind not in ("clip", "pair"):
                raise ShotsError(f"{where}: '{w}' is for a clip or a pair")
            shot.still_at = _number(w[6:], "still:", where)
            if shot.still_at >= shot.seconds:
                raise ShotsError(f"{where}: '{w}' is past the clip's end ({shot.seconds:g} s)")
        else:
            m = VAR_RE.match(w)
            if not m:
                raise ShotsError(f"{where}: '{w}' is not VAR=value, save:, crop:, still:, exe: or part")
            if m.group(1) in RESERVED_VARS or m.group(1).startswith("LD_"):
                raise ShotsError(f"{where}: {m.group(1)} is set by the tool, not the shots file")
            env[m.group(1)] = m.group(2)


def _header_line(header, key, value, where):
    if key not in HEADER_KEYS:
        raise ShotsError(f"{where}: unknown setting '{key}' (known: {', '.join(HEADER_KEYS)})")
    if key == "game" and not NAME_RE.match(value):
        raise ShotsError(f"{where}: game '{value}' must be lower-case letters, digits and -")
    if key == "save" and not re.match(r"^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$", value):
        raise ShotsError(f"{where}: save '{value}' must be <GAME_SAVE_ORG>/<GAME_SAVE_APP>")
    if key == "clip_format" and value not in ("webp", "mp4"):
        raise ShotsError(f"{where}: clip_format must be webp or mp4")
    if key in ("still_width", "clip_width", "clip_fps", "clip_quality", "rec_fps"):
        if not value.isdigit() or not 1 <= int(value) <= 1920 or (key == "clip_quality" and int(value) > 100) \
                or (key == "rec_fps" and int(value) > REC_FPS_MAX):
            raise ShotsError(f"{where}: {key} '{value}' is not a whole number in range")
        if key.endswith("width") and int(value) % 2:
            raise ShotsError(f"{where}: {key} must be even (video encoders need it)")
        value = int(value)
    header[key] = value


def parse(path, text=None):
    """Reads a shots file (or 'text' as if it were that file). Returns Shots;
    raises ShotsError on the first mistake, naming its line."""
    if text is None:
        with open(path, encoding="utf-8") as f:
            text = f.read()
    header = dict(HEADER_KEYS)
    shots, names, seen_shot, given = [], {}, False, set()
    for number, raw in enumerate(text.splitlines(), start=1):
        where = f"{path}:{number}"
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        words = line.split()
        if "=" in words[0] or (len(words) > 1 and words[1] == "="):          # a setting: key = value
            if seen_shot:
                raise ShotsError(f"{where}: settings come before the first shot")
            key, _, value = line.partition("=")
            _header_line(header, key.strip(), value.strip(), where)
            given.add(key.strip())
            continue
        seen_shot = True
        kind = words[0]
        if kind not in KINDS:
            raise ShotsError(f"{where}: '{kind}' is not a kind of shot ({', '.join(KINDS)})")
        if len(words) < 3:
            raise ShotsError(f"{where}: a {kind} needs a name and {'its clips' if kind == 'join' else 'its times'}")
        name = words[1]
        if not NAME_RE.match(name):
            raise ShotsError(f"{where}: name '{name}' must be lower-case letters, digits and -")
        if name in names:
            raise ShotsError(f"{where}: '{name}' is already on line {names[name]}")
        names[name] = number
        shot = Shot(kind, name, number)
        if kind == "still":
            shot.at = _number(words[2], "the moment", where)
            _tokens(words[3:], shot, where, header)
        elif kind == "join":
            shot.parts = words[2:]
            if len(shot.parts) < 2:
                raise ShotsError(f"{where}: a join needs two clips or more")
        else:
            if len(words) < 4:
                raise ShotsError(f"{where}: a {kind} needs <start> <seconds>")
            shot.at = _number(words[2], "the start", where)
            shot.seconds = _number(words[3], "the length", where, positive=True)
            if shot.seconds > MAX_SECONDS:
                raise ShotsError(f"{where}: {shot.seconds:g} s is longer than {MAX_SECONDS:g} s")
            rest = words[4:]
            if kind == "pair":
                if "|" not in rest:
                    raise ShotsError(f"{where}: a pair needs | between the left's tokens and the right's")
                bar = rest.index("|")
                _tokens(rest[:bar], shot, where, header)
                _tokens(rest[bar + 1:], shot, where, header, right=True)
                if not shot.right_env and not shot.right_save:
                    raise ShotsError(f"{where}: a pair's right-hand side must differ (tokens after |)")
            else:
                if "|" in rest:
                    raise ShotsError(f"{where}: | is for a pair")
                _tokens(rest, shot, where, header)
        shots.append(shot)
    if header["game"] is None:
        raise ShotsError(f"{path}: no 'game =' line")
    if "clip_fps" not in given:
        header["clip_fps"] = header["rec_fps"]      # a clip at the rate it was recorded at
    if header["profile"] is not None and header["save"] is None:
        raise ShotsError(f"{path}: 'profile =' needs a 'save =' line")
    by_name = {s.name: s for s in shots}
    for s in shots:
        for p in s.parts:
            if p not in by_name or by_name[p].kind != "clip" or by_name[p].line > s.line:
                raise ShotsError(f"{path}:{s.line}: '{p}' is not a clip above this join")
    if not shots:
        raise ShotsError(f"{path}: no shots")
    return Shots(path, header, shots)


# ----- Checking what was written ----------------------------------------------

def jpeg_size(data):
    """(width, height) of a JPEG, from its first start-of-frame marker; None if it is not one."""
    if data[:2] != b"\xff\xd8":
        return None
    i = 2
    while i + 9 < len(data):
        if data[i] != 0xFF:
            return None
        marker = data[i + 1]
        length = struct.unpack(">H", data[i + 2:i + 4])[0]
        if marker in (0xC0, 0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF):
            height, width = struct.unpack(">HH", data[i + 5:i + 9])
            return width, height
        i += 2 + length
    return None


def webp_info(data):
    """(width, height, frames, milliseconds) of a WebP: an animated one counts
    its ANMF chunks (one per frame) and adds up how long each is shown; a still
    one is 1 frame and 0 ms. None if it is not WebP."""
    if data[:4] != b"RIFF" or data[8:12] != b"WEBP":
        return None
    width = height = None
    frames = shown = 0
    i = 12
    while i + 8 <= len(data):
        tag, size = data[i:i + 4], struct.unpack("<I", data[i + 4:i + 8])[0]
        body = data[i + 8:i + 8 + size]
        if tag == b"VP8X" and len(body) >= 10:
            width = 1 + int.from_bytes(body[4:7], "little")    # 24-bit "canvas width minus one"
            height = 1 + int.from_bytes(body[7:10], "little")
        elif tag == b"ANMF":
            frames += 1
            if len(body) >= 15:                             # x, y, width, height (3 bytes each), then
                shown += int.from_bytes(body[12:15], "little")   # 24 bits: this frame's time in ms
        elif tag in (b"VP8 ", b"VP8L") and frames == 0 and width is None:
            frames = 1
        i += 8 + size + (size & 1)                          # chunks are padded to an even size
    if width is None:
        return None
    return width, height, max(frames, 1), shown


def check_output(path, kind, want_width, want_frames=0, fps=0):
    """Raises RuntimeError if 'path' is not what was asked for: its width and,
    for a clip, 'want_frames' frames at 'fps' a second, give or take one frame
    (the same allowance for WebP and MP4)."""
    if not os.path.isfile(path) or os.path.getsize(path) < 1000:
        raise RuntimeError(f"{path}: missing or nearly empty")
    with open(path, "rb") as f:
        data = f.read()
    if kind == "jpg":
        size = jpeg_size(data)
        if size is None or size[0] != want_width:
            raise RuntimeError(f"{path}: not a JPEG {want_width} wide ({size})")
    elif kind == "webp":
        info = webp_info(data)
        if info is None or info[0] != want_width:
            raise RuntimeError(f"{path}: not a WebP {want_width} wide ({info})")
        # A WebP is measured by its PLAYING TIME, not by counting frames alone: the encoder may fold
        # a frame equal to the one before it into that one (a still moment: one frame shown for
        # longer), so a good clip can hold fewer frames than were recorded, never more. Dropped
        # frames, though, shorten the time (each frame recorded is 1/fps s of the clip), and that is
        # held to one frame's length, as the MP4's count is below.
        if want_frames and fps:
            frame_ms = 1000.0 / fps
            if info[2] > want_frames + 1 or abs(info[3] - want_frames * frame_ms) > frame_ms + 1:
                raise RuntimeError(f"{path}: {info[2]} frames playing {info[3]} ms, "
                                   f"{want_frames} frames ({want_frames * frame_ms:.0f} ms) expected")
    else:
        out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-count_packets",
                              "-show_entries", "stream=width,nb_read_packets", "-of", "csv=p=0", path],
                             capture_output=True, text=True, check=False).stdout.strip().split(",")
        if len(out) != 2 or int(out[0]) != want_width or abs(int(out[1]) - want_frames) > 1:
            raise RuntimeError(f"{path}: not an MP4 {want_width} wide with {want_frames} frames ({out})")


# ----- Recording ----------------------------------------------------------------

SNAP_LOG = re.compile(r"Snap: recording .* (\d+)x(\d+) at (\d+) fps, byte order (\w+)")


@dataclass
class Raw:
    """A recording on disk: its file and what the game's log said about it."""
    path: str
    width: int
    height: int
    fps: int
    fmt: str
    frames: int
    count: int = 0                # a host's recording: BMP files PREFIX_00000.bmp ... (path is the pattern)

    def remove(self):
        """Deletes the recording from disk (one raw file, or every BMP of a host's)."""
        if self.fmt == "bmp":
            for n in range(self.count):
                if os.path.exists(self.path % n):
                    os.remove(self.path % n)
        elif os.path.exists(self.path):
            os.remove(self.path)


class Capture:
    def __init__(self, shots, game, out, tmp, jobs, dry_run):
        self.s, self.h = shots, shots.header
        self.game, self.out, self.tmp, self.jobs, self.dry = game, out, tmp, jobs, dry_run
        self.base = os.path.dirname(os.path.abspath(shots.path))

    def profile(self, tag, save):
        """A fresh data folder for one run; with 'save =', the game's save
        folder in it, started from the profile folder, with these save.cfg lines."""
        root = os.path.join(self.tmp, "profile-" + tag)
        shutil.rmtree(root, ignore_errors=True)
        os.makedirs(root)
        if self.h["save"] is None:
            return root
        folder = os.path.join(root, *self.h["save"].split("/"))
        if self.h["profile"] is not None:
            shutil.copytree(os.path.join(self.base, self.h["profile"]), folder)
        os.makedirs(folder, exist_ok=True)
        cfg = os.path.join(folder, "save.cfg")
        lines = {}
        if os.path.exists(cfg):
            with open(cfg, encoding="utf-8") as f:
                for line in f:
                    key, sep, value = line.partition("=")
                    if sep:
                        lines[key.strip()] = value.strip()
        lines.setdefault("fullscreen", "0")   # a window, not the whole screen
        lines.update(save)
        with open(cfg, "w", encoding="utf-8") as f:
            f.writelines(f"{k} = {v}\n" for k, v in lines.items())
        return root

    def program(self, shot):
        """The program a shot runs: GAME, or its exe:PATH from GAME's folder."""
        if shot.exe is None:
            return self.game
        return os.path.normpath(os.path.join(os.path.dirname(self.game), shot.exe))

    def run_env(self, tag, start, seconds, env, save):
        """The environment of one run: the caller's without its PERDIA_ variables
        (but PERDIA_DISPLAY), the shot's own, and what the tool decides: the
        throwaway profile (made here) and the recording."""
        run_env = {k: v for k, v in os.environ.items() if not k.startswith("PERDIA_") or k == "PERDIA_DISPLAY"}
        run_env.update(env)
        profile = self.profile(tag, save)
        # PERDIA_SAVE_DIR is what the engine reads, on every system; XDG_DATA_HOME says the same to anything
        # else in the run that follows the Linux convention.
        run_env.update({"PERDIA_SAVE_DIR": profile, "XDG_DATA_HOME": profile, "PERDIA_SNAP": os.path.join(self.tmp, tag),
                        "PERDIA_SNAP_REC": f"{start:g},{seconds:g}", "PERDIA_SNAP_FPS": str(self.h["rec_fps"]),
                        "PERDIA_NO_DIALOG": "1"})
        return run_env

    def record_host(self, tag, start, seconds, args, program, run_env):
        """Runs a HOST program (perdia_view) with 'args' and --rec: 'seconds' of numbered BMP frames from 'start'."""
        fps = self.h["rec_fps"]
        first, count = int(round(start * fps)), max(1, int(round(seconds * fps)))
        prefix = os.path.join(self.tmp, tag)
        cmd = [program, *args, "--rec", prefix, "--rec-start", str(first), "--rec-frames", str(count), "--rec-fps", str(fps)]
        limit = 90 + 6 * (start + seconds) + 2 * WAIT_SECONDS
        try:
            done = subprocess.run(cmd, cwd=os.path.dirname(program), env=run_env, capture_output=True,
                                  text=True, errors="replace", timeout=limit, check=False)
        except subprocess.TimeoutExpired:
            raise RuntimeError(f"{tag}: the program did not finish in {limit:g} s") from None
        log = done.stdout + done.stderr
        raw = Raw(prefix + "_%05d.bmp", 1920, 1080, fps, "bmp", count, count)
        if done.returncode != 0 or not all(os.path.exists(raw.path % n) for n in range(count)):
            raw.remove()
            raise RuntimeError(f"{tag}: the program exited with {done.returncode}, {count} frames expected. Its log ends:\n{log[-1200:]}")
        return raw

    def record(self, tag, start, seconds, env, save, program=None, args=None):
        """Runs the game (or 'program') once: 'seconds' of footage from 'start' into <tmp>/<tag>.raw."""
        program = program or self.game
        prefix = os.path.join(self.tmp, tag)
        run_env = self.run_env(tag, start, seconds, env, save)
        shown = " ".join(f"{k}={v}" for k, v in env.items())
        exe = "" if program == self.game else f" [{os.path.basename(program)}]"
        print(f"== {tag}{exe}: {start:g} s + {seconds:g} s {shown}", file=sys.stderr, flush=True)
        if self.dry:
            return None
        if not os.access(program, os.X_OK):
            raise RuntimeError(f"{tag}: {program} is not a program")
        if args is not None:
            return self.record_host(tag, start, seconds, args, program, run_env)
        limit = 90 + 6 * (start + seconds) + 2 * WAIT_SECONDS   # generous: ASan is slow, and a game may wait for its moment
        try:
            done = subprocess.run([program], cwd=os.path.dirname(program), env=run_env, capture_output=True,
                                  text=True, errors="replace", timeout=limit, check=False)
            log = done.stdout + done.stderr
        except subprocess.TimeoutExpired:
            raise RuntimeError(f"{tag}: the game did not finish in {limit:g} s") from None
        if done.returncode != 0:   # a crash, or a sanitizer's report in a Debug build
            raise RuntimeError(f"{tag}: the game exited with {done.returncode}. Its log ends:\n{log[-1200:]}")
        m = SNAP_LOG.search(log)
        if m is None:
            raise RuntimeError(f"{tag}: the game recorded nothing. Is it a Debug build, or Release with "
                               f"-DPERDIA_MEDIA=ON? Its log ends:\n{log[-600:]}")
        raw = Raw(prefix + ".raw", int(m.group(1)), int(m.group(2)), int(m.group(3)), m.group(4), 0)
        frame = raw.width * raw.height * 4
        size = os.path.getsize(raw.path) if os.path.exists(raw.path) else 0
        raw.frames = size // frame
        want = max(1, int(seconds * raw.fps) - 1)
        if size % frame or raw.frames < want:
            raise RuntimeError(f"{tag}: {raw.frames} frames recorded, {want} or more expected")
        return raw

    def rawin(self, raw):
        if raw.fmt == "bmp":
            return ["-framerate", str(raw.fps), "-i", raw.path]
        return ["-f", "rawvideo", "-pixel_format", raw.fmt, "-video_size", f"{raw.width}x{raw.height}",
                "-framerate", str(raw.fps), "-i", raw.path]

    def ffmpeg(self, args):
        subprocess.run(["ffmpeg", "-y", "-v", "error", *args], check=True)

    def still(self, raw, at, name, crop=None):
        path = os.path.join(self.out, f"{self.h['game']}-{name}.jpg")
        if crop:
            vf, width = f"crop={crop[0]}:{crop[1]}:{crop[2]}:{crop[3]}", crop[0]
        else:
            vf, width = f"scale={self.h['still_width']}:-2:flags=lanczos", self.h["still_width"]
        self.ffmpeg(["-ss", f"{at:g}", *self.rawin(raw), "-frames:v", "1", "-vf", vf, "-q:v", "3", path])
        check_output(path, "jpg", width)
        return path

    def video(self, inputs, filt, name, width, seconds):
        """Encodes 'inputs' (a list of Raw) through the filter graph 'filt' (its
        output labelled [v]) as the shots file's clip format."""
        fmt = self.h["clip_format"]
        path = os.path.join(self.out, f"{self.h['game']}-{name}.{fmt}")
        args = [a for r in inputs for a in self.rawin(r)] + ["-filter_complex", filt, "-map", "[v]", "-an"]
        if fmt == "webp":
            args += ["-c:v", "libwebp", "-lossless", "0", "-quality", str(self.h["clip_quality"]),
                     "-compression_level", "6", "-loop", "0"]
        else:
            args += ["-c:v", "libx264", "-pix_fmt", "yuv420p", "-crf", "20", "-preset", "slow", "-movflags", "+faststart"]
        self.ffmpeg(args + [path])
        check_output(path, fmt, width, round(seconds * self.h["clip_fps"]), self.h["clip_fps"])
        return path

    def scale(self, label, width):
        return f"fps={self.h['clip_fps']},scale={width}:-2:flags=lanczos{label}"

    def one(self, shot):
        """Records and encodes one still, clip or pair; returns the files written
        and, for a part of a join, the recording (kept until the join)."""
        if shot.kind == "still":
            raw = self.record(shot.name, shot.at, 1.0 / self.h["rec_fps"] + 0.01, shot.env, shot.save, self.program(shot), shot.args)
            if raw is None:
                return [], None
            try:
                return [self.still(raw, 0, shot.name, shot.crop)], None
            finally:
                raw.remove()
        if shot.kind == "clip":
            raw = self.record(shot.name, shot.at, shot.seconds, shot.env, shot.save, self.program(shot), shot.args)
            if raw is None or shot.part:
                return [], raw
            try:
                files = [self.video([raw], f"[0]{self.scale('[v]', self.h['clip_width'])}", shot.name,
                                    self.h["clip_width"], shot.seconds)]
                if shot.still_at is not None:
                    files.append(self.still(raw, shot.still_at, shot.name))
                return files, None
            finally:
                raw.remove()
        left = self.record(shot.name + "-left", shot.at, shot.seconds, shot.env, shot.save, self.program(shot))
        right = self.record(shot.name + "-right", shot.at, shot.seconds, {**shot.env, **shot.right_env},
                            {**shot.save, **shot.right_save}, self.program(shot))
        if left is None:
            return [], None
        try:
            half = self.h["clip_width"] * 5 // 8 // 2 * 2     # two halves, each even
            filt = f"[0]{self.scale('[l]', half)};[1]{self.scale('[r]', half)};[l][r]hstack[v]"
            files = [self.video([left, right], filt, shot.name, 2 * half, shot.seconds)]
            if shot.still_at is not None:
                files += [self.still(left, shot.still_at, shot.name + "-left"),
                          self.still(right, shot.still_at, shot.name + "-right")]
            return files, None
        finally:
            left.remove()
            right.remove()

    def run(self, only):
        wanted = [s for s in self.s.shots if only is None or s.name in only]
        needed = {p for s in wanted for p in s.parts}
        todo = [s for s in self.s.shots if s.kind != "join" and (s in wanted or s.name in needed)]
        os.makedirs(self.out, exist_ok=True)
        os.makedirs(self.tmp, exist_ok=True)
        written, parts, failures = [], {}, []
        try:
            with ThreadPoolExecutor(max_workers=self.jobs) as pool:
                for shot, future in [(s, pool.submit(self.one, s)) for s in todo]:
                    try:
                        files, raw = future.result()
                        written += files
                        if raw is not None:
                            parts[shot.name] = raw
                    except (RuntimeError, subprocess.CalledProcessError) as e:
                        failures.append(f"{shot.name}: {e}")
            for s in (s for s in wanted if s.kind == "join"):
                if self.dry or failures:
                    continue
                raws = [parts[p] for p in s.parts]
                n = len(raws)
                filt = "".join(f"[{k}]" for k in range(n)) + f"concat=n={n}:v=1:a=0,{self.scale('[v]', self.h['clip_width'])}"
                seconds = sum(r.frames for r in raws) / raws[0].fps
                written.append(self.video(raws, filt, s.name, self.h["clip_width"], seconds))
        finally:
            for raw in parts.values():
                raw.remove()
            shutil.rmtree(self.tmp, ignore_errors=True)
        return written, failures


def main(argv):
    ap = argparse.ArgumentParser(description="Records a game's README pictures and clips from its shots file.")
    ap.add_argument("shots", nargs="+", help="the shots file (with --check: one or more)")
    ap.add_argument("--check", action="store_true", help="only read the shots files and say what is wrong")
    ap.add_argument("--out", help="where the files go (default: the shots file's folder)")
    ap.add_argument("--only", help="comma-separated shot names to make (default: all)")
    ap.add_argument("--jobs", type=int, default=int(os.environ.get("CAPTURE_JOBS", "4")),
                    help="games recording at once (default 4, or CAPTURE_JOBS)")
    ap.add_argument("--dry-run", action="store_true", help="print the runs without starting the game")
    args = ap.parse_args(argv)
    try:
        if args.check:
            for path in args.shots:
                s = parse(path)
                counts = {k: sum(1 for x in s.shots if x.kind == k) for k in KINDS}
                print(f"{path}: {s.header['game']}: " + ", ".join(f"{k} {v}" for k, v in counts.items() if v))
            return 0
        if len(args.shots) != 2:
            ap.error("give the shots file and the game's program (or --check)")
        shots = parse(args.shots[0])
    except (ShotsError, OSError) as e:
        print(f"capture_media: {e}", file=sys.stderr)
        return 1
    game = os.path.abspath(args.shots[1])
    if not os.access(game, os.X_OK):
        print(f"capture_media: {game} is not a program", file=sys.stderr)
        return 1
    for tool in ("ffmpeg", "ffprobe"):
        if shutil.which(tool) is None and not args.dry_run:   # a dry run starts neither
            print(f"capture_media: needs {tool}", file=sys.stderr)
            return 1
    only = set(args.only.split(",")) if args.only else None
    unknown = (only or set()) - {s.name for s in shots.shots}
    if unknown:
        print(f"capture_media: no shot named {', '.join(sorted(unknown))}", file=sys.stderr)
        return 1
    out = os.path.abspath(args.out or os.path.dirname(os.path.abspath(shots.path)))
    tmp_root = os.environ.get("CAPTURE_TMP", os.path.join(os.path.expanduser("~"), ".cache", "perdia_capture"))
    os.makedirs(tmp_root, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix=shots.header["game"] + "-", dir=tmp_root)
    written, failures = Capture(shots, game, out, tmp, max(1, args.jobs), args.dry_run).run(only)
    for path in written:
        shown = os.path.relpath(path) if path.startswith(os.getcwd() + os.sep) else path
        print(f"  {shown} ({os.path.getsize(path) // 1024} KB)")
    for f in failures:
        print(f"capture_media: FAILED {f}", file=sys.stderr)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
