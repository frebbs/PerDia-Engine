#!/usr/bin/env python3
# =============================================================================
# tests/check_capture_media.py: the media tool's test (engine.capture_media)
#
# Needs no game, no display and no ffmpeg: it loads tools/capture_media.py as a
# module and checks that
#   - a good shots file is read as intended (kinds, times, tokens, the header),
#   - each kind of mistake is refused with a message naming its line,
#   - a throwaway profile's save.cfg is the profile's file with the shot's lines
#     over it (and fullscreen off), and a run is pointed at it by PERDIA_SAVE_DIR
#     (every system) and XDG_DATA_HOME, whatever the caller's own PERDIA_SAVE_DIR,
#   - the output checks read a JPEG's and a WebP's size, frames and playing
#     time from bytes made here, and refuse what is not one; a WebP clip that
#     plays for half its time or holds too many frames is refused, one with a
#     held frame (fewer frames, the full time) is accepted,
#   - the recorder's frame rate (rec_fps) reaches the game as PERDIA_SNAP_FPS, and
#     clip_fps follows it unless it is set too,
#   - a dry run plans one run per still and clip, two per pair, and starts nothing.
# Any shots files named on the command line (the example games') must read cleanly too.
#
#   python3 tests/check_capture_media.py [shots files...]
# =============================================================================

import importlib.util
import os
import struct
import sys
import tempfile

sys.dont_write_bytecode = True   # leave no __pycache__ folder in tools/
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("capture_media", os.path.join(HERE, "..", "tools", "capture_media.py"))
cm = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cm)

failures = 0


def expect(cond, what):
    global failures
    if not cond:
        failures += 1
        print(f"FAIL: {what}")


GOOD = """
# a comment
game = demo
save = perdia/neon-demo
clip_width = 640
clip  play   4   6   PERDIA_SCENE=bot PERDIA_WAVE=3 save:sprites=0 still:2
clip  w1     0   2   PERDIA_SCENE=bot part
clip  w2     0   2   PERDIA_SCENE=bot PERDIA_WAVE=4 part exe:../other/perdia_other
still title  3
still pad    2.5 PERDIA_SCENE=launch crop:560x400+1330+140
pair  looks  2   5   PERDIA_SCENE=bot | PERDIA_VECTORS=1
join  worlds w1 w2
"""

s = cm.parse("good.cfg", GOOD)
expect(s.header["game"] == "demo" and s.header["clip_width"] == 640 and s.header["still_width"] == 1280, "the header")
expect([x.kind for x in s.shots] == ["clip", "clip", "clip", "still", "still", "pair", "join"], "the kinds, in order")
play = s.shots[0]
expect(play.at == 4 and play.seconds == 6 and play.still_at == 2, "a clip's times")
expect(play.env == {"PERDIA_SCENE": "bot", "PERDIA_WAVE": "3"} and play.save == {"sprites": "0"}, "a clip's tokens")
expect(s.shots[1].part and not play.part, "part")
expect(s.shots[4].crop == (560, 400, 1330, 140), "crop")
expect(s.shots[5].env == {"PERDIA_SCENE": "bot"} and s.shots[5].right_env == {"PERDIA_VECTORS": "1"}, "a pair's two sides")
expect(s.shots[6].parts == ["w1", "w2"], "a join's clips")
expect(s.shots[2].exe == "../other/perdia_other" and s.shots[1].exe is None, "exe:")
cap = cm.Capture(s, "/b/sample/perdia_sample", "/tmp", "/tmp/w", 1, True)
expect(cap.program(s.shots[2]) == "/b/other/perdia_other" and cap.program(s.shots[1]) == "/b/sample/perdia_sample",
       "exe: is found from the game's folder")

# A host program's shot: args:, and its frames are BMP files the Raw knows how to remove.
h = cm.parse("host.cfg", "game = d\nclip tour 0 2 exe:../view/perdia_view args:--tour,orbit,--lat,-20\n")
expect(h.shots[0].args == ["--tour", "orbit", "--lat", "-20"] and s.shots[0].args is None, "args:")
with tempfile.TemporaryDirectory() as folder:
    pattern = os.path.join(folder, "f_%05d.bmp")
    for n in range(3):
        open(pattern % n, "wb").close()
    cm.Raw(pattern, 1920, 1080, 30, "bmp", 3, 3).remove()
    expect(os.listdir(folder) == [], "a host recording's BMP files are removed")

# The recorder's frame rate: 30 by default, clip_fps following rec_fps unless set too.
expect(s.header["rec_fps"] == 30 and s.header["clip_fps"] == 30, "the default frame rates")
r = cm.parse("fps.cfg", "game = d\nrec_fps = 25\nstill t 3\n")
expect(r.header["rec_fps"] == 25 and r.header["clip_fps"] == 25, "clip_fps follows rec_fps")
r = cm.parse("fps.cfg", "game = d\nrec_fps = 25\nclip_fps = 30\nstill t 3\n")
expect(r.header["rec_fps"] == 25 and r.header["clip_fps"] == 30, "a clip_fps of its own is kept")


class FakeRun:
    """Stands in for subprocess.run: keeps the environment a run was given."""
    env = None

    def __call__(self, args, **kw):
        FakeRun.env = kw.get("env")
        return type("Done", (), {"returncode": 0, "stdout": "", "stderr": ""})()


with tempfile.TemporaryDirectory() as tmp:
    real_run, cm.subprocess.run = cm.subprocess.run, FakeRun()
    try:
        cap = cm.Capture(r, sys.executable, tmp, os.path.join(tmp, "work"), 1, False)
        os.makedirs(cap.tmp)
        try:
            cap.record("t", 3, 0.05, {"PERDIA_SCENE": "bot"}, {})
        except RuntimeError as e:
            expect("recorded nothing" in str(e), f"a fake run records nothing: {e}")
    finally:
        cm.subprocess.run = real_run
    env = FakeRun.env or {}
    expect(env.get("PERDIA_SNAP_FPS") == "25" and env.get("PERDIA_SNAP_REC") == "3,0.05" and env.get("PERDIA_SCENE") == "bot",
           f"a run's environment: {({k: v for k, v in env.items() if k.startswith('PERDIA_')})}")

BAD = [
    ("still t 3\n", "no 'game ="),
    ("game = Demo\nstill t 3\n", "lower-case"),
    ("game = d\n", "no shots"),
    ("game = d\nspeed = 3\nstill t 3\n", "unknown setting"),
    ("game = d\nclip_width = 801\nstill t 3\n", "even"),
    ("game = d\nclip_format = gif\nstill t 3\n", "webp or mp4"),
    ("game = d\nrec_fps = 121\nstill t 3\n", "not a whole number in range"),
    ("game = d\nrec_fps = 0\nstill t 3\n", "not a whole number in range"),
    ("game = d\nstill t 3 PERDIA_SNAP_FPS=25\n", "set by the tool"),
    ("game = d\nstill t 3\ngame = e\n", "before the first shot"),
    ("game = d\nshot t 3\n", "not a kind"),
    ("game = d\nstill T 3\n", "lower-case"),
    ("game = d\nstill t 3\nstill t 4\n", "already on line 2"),
    ("game = d\nstill t soon\n", "not a number"),
    ("game = d\nstill t -1\n", "at least 0"),
    ("game = d\nclip c 1 0\n", "more than 0"),
    ("game = d\nclip c 1 31\n", "longer than"),
    ("game = d\nclip c 1\n", "<start> <seconds>"),
    ("game = d\nstill t 3 PERDIA_SNAP=/x\n", "set by the tool"),
    ("game = d\nstill t 3 LD_PRELOAD=x.so\n", "set by the tool"),
    ("game = d\nstill t 3 perdia_scene=bot\n", "not VAR=value"),
    ("game = d\nstill t 3 save:sprites=0\n", "needs a 'save ='"),
    ("game = d\nclip c 1 2 crop:10x10+0+0\n", "is for a still"),
    ("game = d\nstill t 3 crop:600x400+1500+0\n", "inside the 1920"),
    ("game = d\nstill t 3 still:1\n", "for a clip or a pair"),
    ("game = d\nclip c 1 2 still:3\n", "past the clip's end"),
    ("game = d\nstill t 3 part\n", "'part' is for a clip"),
    ("game = d\npair p 1 2 PERDIA_SCENE=bot\n", "needs |"),
    ("game = d\npair p 1 2 PERDIA_SCENE=bot |\n", "must differ"),
    ("game = d\nclip c 1 2 | PERDIA_X=1\n", "| is for a pair"),
    ("game = d\nclip a 0 1\njoin j a\n", "two clips or more"),
    ("game = d\nclip a 0 1\njoin j a b\n", "'b' is not a clip above"),
    ("game = d\nprofile = p\nstill t 3\n", "needs a 'save ='"),
    ("game = d\nstill t 3 exe:/usr/bin/x\n", "relative path"),
    ("game = d\nstill t 3 exe:\n", "relative path"),
    ("game = d\npair p 1 2 PERDIA_SCENE=bot | exe:../x/y\n", "left of a pair"),
    ("game = d\nstill t 3 args:\n", "comma-separated command line"),
    ("game = d\npair p 1 2 args:--x | PERDIA_X=1\n", "for a still or a clip"),
]
for text, message in BAD:
    try:
        cm.parse("bad.cfg", text)
        expect(False, f"refused: {text!r}")
    except cm.ShotsError as e:
        expect(message in str(e) and str(e).startswith("bad.cfg"), f"{text!r}: '{message}' in '{e}'")

# A throwaway profile: the profile folder's save.cfg with the shot's lines over it.
with tempfile.TemporaryDirectory() as tmp:
    os.makedirs(os.path.join(tmp, "prof"))
    with open(os.path.join(tmp, "prof", "save.cfg"), "w", encoding="utf-8") as f:
        f.write("sprites = 1\nbloom = 1\n")
    with open(os.path.join(tmp, "prof", "scores.cfg"), "w", encoding="utf-8") as f:
        f.write("initials = KAT\n")
    shots_path = os.path.join(tmp, "shots.cfg")
    s = cm.parse(shots_path, "game = d\nsave = org/app\nprofile = prof\nstill t 3 save:sprites=0\n")
    cap = cm.Capture(s, "/bin/true", tmp, os.path.join(tmp, "work"), 1, True)
    root = cap.profile("t", s.shots[0].save)
    with open(os.path.join(root, "org", "app", "save.cfg"), encoding="utf-8") as f:
        cfg = f.read()
    expect(cfg == "sprites = 0\nbloom = 1\nfullscreen = 0\n", f"save.cfg merged: {cfg!r}")
    expect(os.path.exists(os.path.join(root, "org", "app", "scores.cfg")), "the profile's other files copied")
    # A run's environment names that profile, and nothing of the caller's PERDIA_ variables but the display.
    os.environ["PERDIA_SAVE_DIR"] = "/the/callers/own"
    os.environ["PERDIA_SCENE"] = "left-over"
    env = cap.run_env("t", 3, 1, {"PERDIA_WAVE": "5"}, s.shots[0].save)
    del os.environ["PERDIA_SAVE_DIR"], os.environ["PERDIA_SCENE"]
    expect(env.get("PERDIA_SAVE_DIR") == root and env.get("XDG_DATA_HOME") == root,
           f"a run's save folder is its throwaway profile: {env.get('PERDIA_SAVE_DIR')}, {env.get('XDG_DATA_HOME')}")
    expect("PERDIA_SCENE" not in env and env.get("PERDIA_WAVE") == "5", "the caller's PERDIA_ variables dropped, the shot's kept")
    expect(os.path.exists(os.path.join(root, "org", "app", "save.cfg")), "the profile is made with the environment")

# The output checks, on bytes made here.
jpeg = b"\xff\xd8" + b"\xff\xe0" + struct.pack(">H", 16) + b"JFIF\0" + bytes(9) \
       + b"\xff\xc0" + struct.pack(">HBHHB", 11, 8, 720, 1280, 3) + bytes(6)
expect(cm.jpeg_size(jpeg) == (1280, 720), "a JPEG's size")
expect(cm.jpeg_size(b"\x89PNG....") is None, "not a JPEG")


def chunk(tag, body):
    return tag + struct.pack("<I", len(body)) + body + (b"\0" if len(body) % 2 else b"")


vp8x = chunk(b"VP8X", bytes([0x12, 0, 0, 0]) + (799).to_bytes(3, "little") + (449).to_bytes(3, "little"))
anim = chunk(b"ANIM", bytes(6))


def webp_clip(times):
    """An animated WebP of len(times) frames, each shown for that many ms (no picture data: zeros)."""
    frames = b"".join(chunk(b"ANMF", bytes(12) + ms.to_bytes(3, "little") + bytes(300)) for ms in times)
    body = b"WEBP" + vp8x + anim + frames
    return b"RIFF" + struct.pack("<I", len(body)) + body


def clip_refused(times, want_frames, fps):
    """True if check_output refuses a WebP of these frame times as a clip of want_frames at fps."""
    with tempfile.TemporaryDirectory() as folder:
        path = os.path.join(folder, "clip.webp")
        with open(path, "wb") as f:
            f.write(webp_clip(times))
        try:
            cm.check_output(path, "webp", 800, want_frames, fps)
        except RuntimeError:
            return True
    return False


THIRD = [33, 33, 34]   # 30 frames a second in whole ms, as the encoder writes them
expect(cm.webp_info(webp_clip([33, 33, 34, 33, 33])) == (800, 450, 5, 166), "a WebP's size, frames and playing time")
expect(cm.webp_info(b"RIFF\0\0\0\0WAVE") is None, "not a WebP")
expect(not clip_refused(THIRD * 10, 30, 30), "a WebP clip of every frame is accepted")
expect(not clip_refused(THIRD * 10 + [33], 30, 30), "one frame more is allowed")
expect(not clip_refused(THIRD * 9 + [33, 33], 30, 30), "one frame fewer is allowed")
expect(not clip_refused(THIRD * 5 + [500], 30, 30), "a held frame (fewer frames, the full time) is accepted")
expect(clip_refused(THIRD * 5, 30, 30), "a WebP clip of half the frames (half the time) is refused")
expect(clip_refused(THIRD * 9, 30, 30), "a WebP clip three frames short is refused")
expect(clip_refused([16] * 60, 30, 30), "a WebP clip of twice the frames is refused")

# A dry run plans the runs and starts nothing (the 'game' is never run).
with tempfile.TemporaryDirectory() as tmp:
    shots_path = os.path.join(tmp, "shots.cfg")
    with open(shots_path, "w", encoding="utf-8") as f:
        f.write(GOOD)
    os.environ["CAPTURE_TMP"] = os.path.join(tmp, "work")
    code = cm.main([shots_path, sys.executable, "--dry-run", "--out", os.path.join(tmp, "out")])
    expect(code == 0, "a dry run")
    expect(not os.listdir(os.path.join(tmp, "out")), "a dry run writes no media")
    expect(cm.main([shots_path, sys.executable, "--only", "nothing", "--dry-run"]) == 1, "--only with an unknown shot")
    expect(cm.main(["--check", shots_path]) == 0, "--check of a good file")
    with open(shots_path, "w", encoding="utf-8") as f:
        f.write("game = d\nstill t soon\n")
    expect(cm.main(["--check", shots_path]) == 1, "--check of a bad file")

for path in sys.argv[1:]:
    try:
        cm.parse(path)
    except cm.ShotsError as e:
        expect(False, str(e))

print(f"check_capture_media: {failures} failure(s)")
sys.exit(1 if failures else 0)
