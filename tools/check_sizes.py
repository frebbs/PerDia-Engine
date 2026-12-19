#!/usr/bin/env python3
"""tools/check_sizes.py: keeps files and functions from growing into "god" code (M14).

The limits (also in CLAUDE.md):
  - a source file in src/, gen/ or view/ (.c or .h) at most 800 lines
  - a test file in tests/ (.c or .h) at most 1200 lines
  - a function in src/, gen/, view/ at most 80 lines (its opening '{' line to its
                                     closing '}' line, both counted; the signature
                                     line above the '{' is not)
The game's folder (given as the argument) is checked the same way: its game/
as src, its tests/ as tests. A host's folder (host.cmake: the host starter's,
or a project made from it) the same: its app/ as src, its tests/ as tests.
Third-party code (src/third_party) and generated files (boss_shapes.c) are
skipped. Run by ctest as the "sizes" test, so a change that breaks a limit
fails the build's tests: split the file or the function instead of raising
the number.

A function is found the simple way the code is written here: a line that
starts with a non-space character and ends in ')' (the signature), followed
by a line that is just '{', up to the next line that is just '}'.

KNOWN LIMIT (review T-03): only that house style is seen. A function with its
'{' on the signature line, a one-line function, or one made by a macro is
invisible to this check and could grow past the limit unnoticed. Keep to the
house style (see CLAUDE.md) and the check keeps working.
"""
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
FILE_LIMIT = {"src": 800, "tests": 1200}
FUNCTION_LIMIT = 80
SKIP = {"boss_shapes.c"}


def functions(lines):
    """Yields (name, first_line, length) for every top-level function."""
    i = 0
    while i < len(lines):
        if lines[i] == "{" and i > 0:
            sig = lines[i - 1]
            name = sig.split("(")[0].split()[-1].lstrip("*") if "(" in sig else "?"
            j = i + 1
            while j < len(lines) and lines[j] != "}":
                j += 1
            yield name, i, j - i + 1
            i = j
        i += 1


def main():
    problems = []
    # The engine's own folders, then the game's (its folder is the argument: its
    # game/ counts as src, its tests/ as tests).
    areas = [(ROOT / area, area) for area in FILE_LIMIT]
    areas.append((ROOT / "gen", "src"))   # the headless host's own code: engine rules
    areas.append((ROOT / "view", "src"))  # the viewer's, the same
    if len(sys.argv) > 1:
        game = pathlib.Path(sys.argv[1]).resolve()
        areas += [(game / "game", "src"), (game / "app", "src"), (game / "tests", "tests")]
    for folder, area in areas:
        limit = FILE_LIMIT[area]
        # Headers count too: a list header (tuning_list.h) is the file that grows with every feature.
        for path in sorted(p for p in folder.rglob("*") if p.suffix in (".c", ".h")):
            if "third_party" in path.parts or path.name in SKIP:
                continue
            # splitlines, not split("\n"): a file ends with a newline, and split would count the empty
            # text after it as one more line (a file of exactly 800 lines read as 801).
            lines = path.read_text(encoding="utf-8").splitlines()
            rel = path.relative_to(ROOT) if path.is_relative_to(ROOT) else path
            if len(lines) > limit:
                problems.append(f"{rel}: {len(lines)} lines (limit {limit})")
            if area == "src" and path.suffix == ".c":
                for name, line, length in functions(lines):
                    if length > FUNCTION_LIMIT:
                        problems.append(f"{rel}:{line}: {name}() is {length} lines (limit {FUNCTION_LIMIT})")
    for p in problems:
        print(p)
    print(f"check_sizes: {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
