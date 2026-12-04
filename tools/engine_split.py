#!/usr/bin/env python3
"""tools/engine_split.py: which engine files can be compiled once for every game.

Most of the engine never sees a game: its maths, renderer, physics and 3D engine
compile to the same object file whatever game they go into. The rest include
a game's headers (game/world.h, game/game_info.h, the lists, the baked tuning
values), directly or through another engine header (core/tuning.h,
core/app.h, states/state.h...), and so must be compiled once for each game.

The engine's CMakeLists.txt runs this script when it configures. The files it
prints are compiled ONCE, into the object library perdia_shared, whose include
path holds src/ only: a shared file that comes to include a game header fails
to compile there ("game/world.h: file not found"), and configuring again moves
it to the per-game side. The rest are compiled into each game's library.

    tools/engine_split.py SRC_DIR FILE...    prints the FILEs (paths relative to the
                                          engine's folder, "src/..." ) that depend
                                          on no game, ';'-separated, for CMake

A file depends on the game when it includes "game/..." or "baked/..." (a
game's baked text), or "tuning_values.h" (the game's baked numbers), or an
engine header that does, at any depth. Includes are read as written
(#include "x"), resolved against src/; a system header (<...>) never depends
on the game. Python 3, standard library only.
"""
import pathlib
import re
import sys

INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)
GAME_PREFIXES = ("game/", "baked/")
GAME_FILES = {"tuning_values.h"}


def includes(path, cache):
    """The quoted includes of one file, read once."""
    if path not in cache:
        try:
            cache[path] = INCLUDE.findall(path.read_text(encoding="utf-8", errors="replace"))
        except OSError:
            cache[path] = []
    return cache[path]


def depends_on_game(path, src, cache, memo, stack=()):
    """True if the file, or anything it includes from src/, includes a game's file."""
    if path in memo:
        return memo[path]
    if path in stack:   # an include cycle (guarded by #pragma once): no new information
        return False
    result = False
    for name in includes(path, cache):
        if name.startswith(GAME_PREFIXES) or name in GAME_FILES:
            result = True
            break
        target = src / name
        if not target.is_file():
            target = path.parent / name   # "x.h" beside the file
        if target.is_file() and depends_on_game(target, src, cache, memo, stack + (path,)):
            result = True
            break
    memo[path] = result
    return result


def main(argv):
    if len(argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    src = pathlib.Path(argv[0]).resolve()
    root = src.parent
    cache, memo = {}, {}
    shared = [f for f in argv[1:] if f.endswith(".c") and not depends_on_game(root / f, src, cache, memo)]
    print(";".join(shared), end="")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
