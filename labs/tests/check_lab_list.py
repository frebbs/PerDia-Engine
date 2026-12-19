#!/usr/bin/env python3
"""labs/tests/check_lab_list.py: `perdia_labs --labs` prints the labs and exits 0 headless.

Usage: check_lab_list.py <perdia_labs> <labs folder>

The list is the program's own table (game/lab.h), so this checks it against the files
(game/lab_<name>.c, one per lab) and the groups of game.cmake: one line a lab, three
tab-separated fields (name, group, title), HELLO first, the rest in alphabetical order,
and no window opened (the run has no display, and no GPU device is made).
"""
import os
import re
import subprocess
import sys


def main():
    exe, folder = sys.argv[1], sys.argv[2]
    env = {k: v for k, v in os.environ.items() if k not in ("DISPLAY", "WAYLAND_DISPLAY")}
    run = subprocess.run([exe, "--labs"], env=env, capture_output=True, text=True, timeout=60)
    if run.returncode != 0:
        sys.exit(f"--labs exited {run.returncode}: {run.stderr.strip()[:300]}")
    rows = [line.split("\t") for line in run.stdout.splitlines()]
    bad = [r for r in rows if len(r) != 3 or not all(r)]
    if bad:
        sys.exit(f"lines that are not name<TAB>group<TAB>title: {bad[:3]}")
    names = [r[0] for r in rows]
    files = sorted(re.fullmatch(r"lab_(\w+)\.c", f).group(1)
                   for f in os.listdir(os.path.join(folder, "game")) if re.fullmatch(r"lab_\w+\.c", f))
    if sorted(names) != files:
        sys.exit(f"names differ from the lab_*.c files: only listed {sorted(set(names) - set(files))}, "
                 f"only files {sorted(set(files) - set(names))}")
    if names[0] != "hello" or names[1:] != sorted(n for n in names if n != "hello"):
        sys.exit("hello is not first, or the rest is not alphabetical")
    cmake = open(os.path.join(folder, "game.cmake")).read()
    groups = re.search(r"set\(PERDIA_LAB_GROUPS ([^)]*)\)", cmake).group(1).split()
    wrong = [r[0] for r in rows if r[1] not in groups]
    if wrong:
        sys.exit(f"labs in no group of game.cmake: {wrong}")
    print(f"{len(rows)} labs listed")


main()
