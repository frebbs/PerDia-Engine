#!/usr/bin/env python3
# =============================================================================
# tools/budget.py: budgets as tests (the judging and recording half; the
# measuring half is the engine's budget run, src/core/budget.h)
#
#   tools/budget.py check  <build> <scene> [--file tools/budgets.cfg] [--times]
#   tools/budget.py record <build> [--file ...] [--headroom 15] [--times] [scene ...]
#   tools/budget.py list   [--file ...]
#
# A BUDGET FILE (tools/budgets.cfg) names scenes and the most each may cost:
#
#   headroom = 15                      # percent over the measured number that "record" writes
#   ticks = 240                        # measured ticks a run plays (PERDIA_BUDGET)
#   [scenes]
#   scene lab_buildings labs PERDIA_SCENE=bot PERDIA_LAB=buildings
#   [counts]                           # counts and bytes: deterministic, always judged
#   lab_buildings vertices 8760
#   lab_buildings gpu.depth3.mesh 417000000
#   [times]                            # milliseconds: judged only on the machine named here
#   machine = ryzen9-9950x-rx7900xt
#   lab_buildings frame_ms_avg 2.1
#
# "scene <name> <program> <variables...>": the program is a game folder of the
# build (labs, halls: <build>/<program>/perdia_<program>, run from that folder),
# the variables pick what it plays. A line "<scene> <part> <limit>" says the
# part may be at most the limit. The parts are the ones the budget run prints
# (src/core/budget.h): vertices, runs, pass_instances, heap_allocs,
# gpu_bytes, gpu.<owner>, frame_ms_avg and so on.
#
# CHECK runs the scene and compares. Counts and bytes are always judged. A
# part the run prints with bytes but the file has no limit for is a NEW owner
# of memory (limit 0): it fails too, and says so. Times (parts ending in
# "_ms_avg" or "_ms_p95") are judged only when --times is given and the
# environment variable PERDIA_BUDGET_MACHINE equals the file's machine name;
# otherwise they are printed and not judged. Each crossed limit is printed as
#   <scene> <part> <measured> <limit>
# so the part that grew is named. Exit codes: 0 passed, 1 crossed or failed,
# 77 skipped (no GPU or display, program not built, times not judged on this
# machine); ctest reads 77 as "skipped".
#
# Both run the scenes with PERDIA_HIDDEN=1 whatever the caller's environment says (a shown window has the
# display's size, and the GPU byte counts follow the picture size).
#
# RECORD runs the scenes and writes the measured numbers plus the headroom
# into the file (the counts; the times too with --times, and the machine name
# from PERDIA_BUDGET_MACHINE). It is never run by a test: a person decides
# that a bigger budget is right.
# =============================================================================
import argparse
import math
import os
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
DEFAULT_FILE = ROOT / "tools" / "budgets.cfg"
SKIP = 77
# The engine's startup failures (src/core/startup.h): no display, SDL, window, GPU, swapchain, renderer.
SKIP_EXITS = {10, 11, 12, 13, 14, 16}
RUN_SECONDS = 300
LINE = re.compile(r"BUDGET (\S+) (\S+)\s*$")


def is_time(part):
    return part.endswith("_ms_avg") or part.endswith("_ms_p95")


class Budgets:
    """The parsed file: settings, scenes, count limits, the time section."""

    def __init__(self, path):
        self.path = pathlib.Path(path)
        self.settings = {"headroom": "15", "ticks": "240"}
        self.scenes = {}      # name -> (program, [variables])
        self.counts = {}      # (scene, part) -> limit
        self.times = {}       # (scene, part) -> limit
        self.machine = ""
        self.preface = []     # the lines before [counts], kept as they are when recording
        self.time_notes = []  # comment lines of the time section, kept
        self.count_notes = {}  # scene -> the comment and blank lines just before its first count line, kept
        self.count_tail = []   # comment lines after the last count line, kept
        pending = []           # comment and blank lines of [counts] not yet given to a scene
        section = ""
        for number, raw in enumerate(self.path.read_text().splitlines(), 1):
            line = raw.split("#", 1)[0].strip()   # a comment runs to the end of the line
            if line.startswith("["):
                if section == "counts":
                    self.count_tail = pending
                    while self.count_tail and not self.count_tail[-1].strip():
                        self.count_tail.pop()
                    pending = []
                section = line.strip("[]").strip()
                if section not in ("scenes", "counts", "times"):
                    self.fail(number, "unknown section " + line)
            if section in ("", "scenes"):
                self.preface.append(raw)   # kept as it is when the file is written again
            elif section == "times" and raw.lstrip().startswith("#"):
                self.time_notes.append(raw)
            if not line and section == "counts":
                pending.append(raw)
            if not line or line.startswith("["):
                continue
            words = line.split()
            if section == "":
                key, _, value = line.partition("=")
                if not _:
                    self.fail(number, "expected 'name = value'")
                self.settings[key.strip()] = value.strip()
            elif section == "scenes":
                if words[0] != "scene" or len(words) < 3:
                    self.fail(number, "expected 'scene <name> <program> <variables...>'")
                self.scenes[words[1]] = (words[2], words[3:])
            elif section == "times" and words[0] == "machine":
                self.machine = line.partition("=")[2].strip()
            else:
                if len(words) != 3:
                    self.fail(number, "expected '<scene> <part> <limit>'")
                if words[0] not in self.scenes:
                    self.fail(number, "no scene named " + words[0])
                try:
                    limit = float(words[2])
                except ValueError:
                    self.fail(number, "the limit is not a number: " + words[2])
                (self.times if section == "times" else self.counts)[(words[0], words[1])] = limit
                if section == "counts" and pending:
                    self.count_notes.setdefault(words[0], []).extend(pending)
                    pending = []
        self.ticks = int(self.settings["ticks"])
        self.headroom = float(self.settings["headroom"])

    def fail(self, number, why):
        sys.exit("%s:%d: %s" % (self.path, number, why))


def run_scene(build, budgets, scene):
    """Runs the scene's budget run. Returns (measured {part: float}, exit code, log text)."""
    program, variables = budgets.scenes[scene]
    folder = pathlib.Path(build).resolve() / program
    exe = folder / ("perdia_" + program)
    if not exe.exists():
        return None, SKIP, "%s is not built" % exe
    env = dict(os.environ)
    with tempfile.TemporaryDirectory() as profile:   # a throwaway profile: nothing of a player's is read or written
        env["PERDIA_SAVE_DIR"] = profile
        env["XDG_DATA_HOME"] = profile
        env["PERDIA_BUDGET"] = str(budgets.ticks)
        env["PERDIA_HIDDEN"] = "1"   # a shown window has the display's size, and the GPU byte counts follow the picture size
        for v in variables:
            key, _, value = v.partition("=")
            env[key] = value
        try:
            done = subprocess.run([str(exe)], cwd=folder, env=env, capture_output=True, text=True, timeout=RUN_SECONDS)
        except subprocess.TimeoutExpired:
            return None, 1, "%s: no answer in %d s" % (scene, RUN_SECONDS)
    log = done.stdout + done.stderr
    measured, finished = {}, False
    for text in log.splitlines():
        m = LINE.search(text)
        if not m:
            continue
        if m.group(1) == "done":
            finished = True
        else:
            measured[m.group(1)] = float(m.group(2))
    if not finished:
        if done.returncode in SKIP_EXITS:
            return None, SKIP, "no GPU or display to run on (exit %d)" % done.returncode
        return None, 1, "%s: the run did not finish (exit %d); last lines:\n%s" % (scene, done.returncode, "\n".join(log.splitlines()[-12:]))
    return measured, 0, log


def fmt(value):
    """A whole number as it is, a time with three decimals."""
    return "%d" % value if float(value).is_integer() else "%.3f" % value


def check(args):
    budgets = Budgets(args.file)
    if args.scene not in budgets.scenes:
        sys.exit("budget: no scene named %s in %s" % (args.scene, args.file))
    measured, code, log = run_scene(args.build, budgets, args.scene)
    if measured is None:
        print("budget %s: %s" % (args.scene, log))
        return code
    judge_times = args.times
    if judge_times and os.environ.get("PERDIA_BUDGET_MACHINE", "") != budgets.machine:
        print("budget %s: times not judged: PERDIA_BUDGET_MACHINE is '%s', the file's machine is '%s'"
              % (args.scene, os.environ.get("PERDIA_BUDGET_MACHINE", ""), budgets.machine))
        for part in sorted(p for p in measured if is_time(p)):
            print("%s %s %s" % (args.scene, part, fmt(measured[part])))
        return SKIP
    crossed = []
    table = budgets.times if judge_times else budgets.counts
    for part, value in measured.items():
        if is_time(part) != judge_times:
            continue
        key = (args.scene, part)
        if key in table:
            if value > table[key]:
                crossed.append((part, value, table[key]))
        elif not judge_times and part.startswith("gpu.") and value > 0:
            crossed.append((part, value, 0.0))   # an owner the budget does not know: new memory
    for (scene, part), limit in table.items():
        if scene == args.scene and part not in measured:
            crossed.append((part, float("nan"), limit))   # a limit for something the run no longer prints
    for part in sorted(p for p in measured if is_time(p) == judge_times):
        limit = table.get((args.scene, part))
        print("measured %s %s %s (limit %s)" % (args.scene, part, fmt(measured[part]), "none" if limit is None else fmt(limit)))
    if judge_times and not any(s == args.scene for (s, _) in table):
        print("budget %s: no time limits recorded yet (record them on a quiet machine: tools/budget.py record --times)" % args.scene)
    if crossed:
        print("budget %s: %d part(s) crossed. Lines are: scene part measured limit" % (args.scene, len(crossed)))
        for part, value, limit in crossed:
            print("%s %s %s %s" % (args.scene, part, "missing" if value != value else fmt(value), fmt(limit)))
        return 1
    print("budget %s: within budget" % args.scene)
    return 0


def with_headroom(value, percent):
    """The measured number plus the headroom, rounded up; a zero stays zero (a count that was none must stay none)."""
    return math.ceil(value * (1.0 + percent / 100.0) - 1e-9)


def record(args):
    budgets = Budgets(args.file)
    percent = args.headroom if args.headroom is not None else budgets.headroom
    names = args.scene or list(budgets.scenes)
    for scene in names:
        if scene not in budgets.scenes:
            sys.exit("budget: no scene named %s" % scene)
        measured, code, log = run_scene(args.build, budgets, scene)
        if measured is None:
            sys.exit("budget %s: %s" % (scene, log))
        for key in [k for k in budgets.counts if k[0] == scene]:
            del budgets.counts[key]   # the scene's limits are made again, so a gone owner leaves the file
        if args.times:
            for key in [k for k in budgets.times if k[0] == scene]:
                del budgets.times[key]
        for part, value in measured.items():
            if is_time(part):
                if args.times:
                    budgets.times[(scene, part)] = round(value * (1.0 + percent / 100.0), 3)
            else:
                budgets.counts[(scene, part)] = with_headroom(value, percent)
        print("recorded %s: %d parts, headroom %g %%" % (scene, len(measured), percent))
    if args.times:
        budgets.machine = os.environ.get("PERDIA_BUDGET_MACHINE", "") or sys.exit("budget: --times needs PERDIA_BUDGET_MACHINE (the machine's name)")
    write(budgets)


def write(b):
    """Writes the file again: the preface as it was, the generated sections after it."""
    out = list(b.preface)
    while out and not out[-1].strip():
        out.pop()
    out.append("")
    out.append("[counts]")
    for scene in b.scenes:
        out.extend(b.count_notes.get(scene, []))
        rows = sorted((p, v) for (s, p), v in b.counts.items() if s == scene)
        for part, limit in rows:
            out.append("%s %s %d" % (scene, part, limit))
    out.extend(b.count_tail)
    out.append("")
    out.append("[times]")
    out.extend(b.time_notes)
    out.append("machine = %s" % b.machine)
    for scene in b.scenes:
        for part, limit in sorted((p, v) for (s, p), v in b.times.items() if s == scene):
            out.append("%s %s %s" % (scene, part, ("%.3f" % limit).rstrip("0").rstrip(".")))
    b.path.write_text("\n".join(out) + "\n")


def list_scenes(args):
    b = Budgets(args.file)
    for name, (program, variables) in b.scenes.items():
        print(name, program, *variables)
    return 0


def main():
    p = argparse.ArgumentParser(description="budgets as tests (see the top of this file)")
    sub = p.add_subparsers(dest="command", required=True)
    for name in ("check", "record", "list"):
        s = sub.add_parser(name)
        s.add_argument("--file", default=str(DEFAULT_FILE))
        if name != "list":
            s.add_argument("build", help="the build folder")
            s.add_argument("--times", action="store_true", help="the times, not the counts")
        if name == "check":
            s.add_argument("scene")
        if name == "record":
            s.add_argument("--headroom", type=float, help="percent over the measured number (default: the file's)")
            s.add_argument("scene", nargs="*")
    args = p.parse_args()
    if args.command == "check":
        return check(args)
    if args.command == "record":
        record(args)
        return 0
    return list_scenes(args)


if __name__ == "__main__":
    sys.exit(main())
