#!/usr/bin/env python3
"""tools/check_parts.py: the engine's parts stay apart (ctest "engine.parts").

The engine's files are cut into four PARTS (ARCHITECTURE.md, "Parts"):

    core   the arcade shell every game needs        needs nothing else
    2d     flat worlds: land, tiles, 2D camera...   needs core
    3d     perspective through the 2D batch         needs core
    fps    the first-person part: the lit depth      needs core and 3d
           pass, brushes, movement, the world toolset

The parts are the source lists PERDIA_ENGINE_PART_CORE, PERDIA_ENGINE_PART_2D,
PERDIA_ENGINE_PART_3D and PERDIA_ENGINE_PART_FPS in the top-level CMakeLists.txt (and
PERDIA_ENGINE_PART_CORE_PROGRAM: core's two files compiled into each program).
This script reads THOSE lists, so there is one table and CMake and the check
cannot disagree: the list that compiles a file is the list that gives its part.

It fails when:
  - a file in src/ (.c or .h; not third_party/, not defaults/, which holds the
    game's optional lists) is in no part's list, or in two;
  - a list names a file that does not exist;
  - a file #includes a header of a part its own part does not need (a core
    file a 2d, 3d or fps header; a 2d file a 3d or fps one; a 3d file a 2d or
    fps one), unless the pair is in ALLOWED below with its reason;
  - an entry of ALLOWED is no longer needed (the list only ever gets shorter);
  - PERDIA_ENGINE_SOURCES is not the union of the four parts (every game gets
    every part, for now).

    tools/check_parts.py           the check (the default)
    tools/check_parts.py --list    one line per header in src/: "<header> <part>",
                                   the header as a game includes it
                                   (core/app.h core), sorted; for the API reference

An #include that names no file in src/ (a game's list such as game/world.h,
a generated header, a system header) is not the engine's and is skipped.
Python 3, standard library only.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "src"
CMAKE = ROOT / "CMakeLists.txt"

# Each CMake list and the part it fills. A new PERDIA_ENGINE_PART_ list must be
# added here too (the check refuses one it does not know).
LISTS = {
    "PERDIA_ENGINE_PART_CORE": "core",
    "PERDIA_ENGINE_PART_CORE_PROGRAM": "core",
    "PERDIA_ENGINE_PART_2D": "2d",
    "PERDIA_ENGINE_PART_3D": "3d",
    "PERDIA_ENGINE_PART_FPS": "fps",
}
# The parts whose headers a file of each part may include.
NEEDS = {
    "core": {"core"},
    "2d": {"core", "2d"},
    "3d": {"core", "3d"},
    "fps": {"core", "3d", "fps"},
}
# Includes that cross the parts' lines, each with its reason. The cure is to
# move a function, not to add a line here: each entry is work to do
# (docs/RESTRUCTURE_PLAN.md). Keys are (the file, the header), from src/,
# values the reason, e.g.
#     ("src/a/one.h", "src/b/two.h"): "one.h needs two_thing; cure: move it to core",
# Empty since 2026-11-29 (TD-026): render3d/math3d.h is core, and the 3D sky
# hashes by core/hash.h.
ALLOWED = {
}

BLOCK_COMMENT = re.compile(r"/\*.*?\*/", re.S)
INCLUDE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.M)


def read_lists():
    """The part of each file named in CMakeLists.txt's part lists, and the
    problems found reading them."""
    text = CMAKE.read_text(encoding="utf-8")
    part_of, problems, seen = {}, [], set()
    # set(PERDIA_ENGINE_PART_X ...): up to the first ')'. The lists hold no ')'.
    for name, body in re.findall(r"set\(\s*(PERDIA_ENGINE_PART_\w+)\b([^)]*)\)", text):
        if name not in LISTS:
            problems.append(f"CMakeLists.txt: {name} is not a part this check knows: add it to LISTS in tools/check_parts.py")
            continue
        seen.add(name)
        body = re.sub(r"#[^\n]*", "", body)
        for item in body.split():
            path = ROOT / item
            if not path.is_file():
                problems.append(f"CMakeLists.txt: {name} names {item}, which does not exist")
            elif item in part_of:
                problems.append(f"CMakeLists.txt: {item} is in two part lists ({part_of[item]} and {LISTS[name]}): keep it in one")
            else:
                part_of[item] = LISTS[name]
    for name in sorted(set(LISTS) - seen):
        problems.append(f"CMakeLists.txt: no list {name}")
    m = re.search(r"set\(\s*PERDIA_ENGINE_SOURCES\b([^)]*)\)", text)
    used = set(re.findall(r"\$\{(PERDIA_ENGINE_PART_\w+)\}", m.group(1))) if m else set()
    for name in sorted(n for n in LISTS if not n.endswith("_PROGRAM")):
        if name not in used:
            problems.append(f"CMakeLists.txt: PERDIA_ENGINE_SOURCES does not take ${{{name}}}: every game gets every part")
    return part_of, problems


def engine_files():
    """Every .c and .h of the engine, from the repository's top (src/...)."""
    files = []
    for path in sorted(SRC.rglob("*")):
        rel = path.relative_to(SRC)
        if path.suffix in (".c", ".h") and rel.parts[0] not in ("third_party", "defaults"):
            files.append(path.relative_to(ROOT).as_posix())
    return files


def includes(rel):
    """The engine files 'rel' includes: (line number, the file from the top)."""
    text = (ROOT / rel).read_text(encoding="utf-8")
    text = BLOCK_COMMENT.sub(lambda m: "\n" * m.group(0).count("\n"), text)
    found = []
    for m in INCLUDE.finditer(text):
        line = text.count("\n", 0, m.start()) + 1
        for base in (SRC, (ROOT / rel).parent):   # from src/ first, then beside the file
            target = (base / m.group(1)).resolve()
            if target.is_file() and SRC in target.parents:
                found.append((line, target.relative_to(ROOT).as_posix()))
                break
    return found


def where_to_add(rel):
    return (f"{rel} is in no part: add it to one of the PERDIA_ENGINE_PART_ lists in CMakeLists.txt "
            "(core, 2d, 3d or fps: ARCHITECTURE.md, \"Parts\"; a .c is compiled from there, a .h only listed)")


def check():
    part_of, problems = read_lists()
    files = engine_files()
    for rel in files:
        if rel not in part_of:
            problems.append(where_to_add(rel))
    used, count = set(), 0
    for rel in files:
        mine = part_of.get(rel)
        if mine is None:
            continue
        for line, target in includes(rel):
            theirs = part_of.get(target)
            count += 1
            if theirs is None or theirs in NEEDS[mine]:
                continue
            if (rel, target) in ALLOWED:
                used.add((rel, target))
                continue
            problems.append(f"{rel}:{line}: a {mine} file includes {target} ({theirs}); "
                            f"{mine} needs only {', '.join(p for p in NEEDS if p in NEEDS[mine])}. Move the function, "
                            "or add the pair to ALLOWED in tools/check_parts.py with its reason")
    for pair in sorted(set(ALLOWED) - used):
        problems.append(f"tools/check_parts.py: ALLOWED {pair[0]} -> {pair[1]} is no longer needed: remove it")
    for p in problems:
        print(p)
    if problems:
        print(f"engine.parts: {len(problems)} problem(s)")
        return 1
    totals = {p: sum(1 for f in files if part_of[f] == p) for p in NEEDS}
    print(f"engine.parts: {len(files)} files in {len(NEEDS)} parts "
          f"({', '.join(f'{p} {n}' for p, n in totals.items())}), {count} includes, "
          f"{len(ALLOWED)} written exception(s)")
    return 0


def list_headers():
    part_of, problems = read_lists()
    if problems:
        for p in problems:
            print(p, file=sys.stderr)
        return 1
    for rel in engine_files():
        if rel.endswith(".h"):
            if rel not in part_of:
                print(where_to_add(rel), file=sys.stderr)
                return 1
            print(f"{rel[len('src/'):]} {part_of[rel]}")
    return 0


def main(argv):
    if argv == ["--list"]:
        return list_headers()
    if argv:
        print(__doc__, file=sys.stderr)
        return 2
    return check()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
