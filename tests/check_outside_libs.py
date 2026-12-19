#!/usr/bin/env python3
"""tests/check_outside_libs.py: a game links a library that is not the engine's (PLAN.md B12).

Run by ctest as "engine.outside_libs" (the engine's CMakeLists.txt, the slow tier). A game's game.cmake
may set PERDIA_GAME_LIBRARY_DIRS (folders of CMake projects built with the game), PERDIA_GAME_LIBRARIES
(what the game's program and tests link), PERDIA_GAME_INCLUDE_DIRS (more headers, as system headers) and
PERDIA_GAME_LIBRARY_NEEDS (a version asked of a folder). This makes games from the starter with
tools/new_game.py and checks:
  - a game that names a small library of this test's own (a stub: one function, a header with a
    conversion that warns under the engine's flags) builds, with no warning, and a test of the game that
    calls it passes; a folder is written relative to the game's folder; an include folder works;
  - a configure stops, with a message that names the game, the variable and the path, for a folder that
    is no CMake project, a target that does not exist, an include folder that is none, a version older
    than the one asked, a version pair that names no folder of the list, and a list of pairs left odd;
  - two games of one build that name the same folder add it once (the configure succeeds);
  - with --science (a game made with it): when a copy of PerDia Science is found (PERDIA_SCIENCE_DIR,
    else perdia-science beside the engine or beside the folder of its worktree) a game built with it
    calls its Doppler function in a test of its own; with none the step is skipped, and says so.

    tests/check_outside_libs.py --work DIR [--cmake cmake] [--generator Ninja] [--make-program ninja] [--cc cc]
"""
import argparse
import concurrent.futures
import os
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TOOL = ROOT / "tools" / "new_game.py"
sys.path.insert(0, str(ROOT / "tools"))
sys.dont_write_bytecode = True
import new_game  # noqa: E402

STUB_CMAKE = """cmake_minimum_required(VERSION 3.26)
project(outside_stub VERSION 1.2 LANGUAGES C)
# Its own flags (none of the engine's): the conversion in its header must not warn in the game.
add_library(stub_lib STATIC src/stub.c)
target_include_directories(stub_lib PUBLIC include)
"""
STUB_H = """#pragma once
int stub_answer(void);
/* -Wconversion (the engine's flags) warns here, unless the header is taken as a system header. */
static inline float stub_half(double d) { return d * 0.5; }
"""
STUB_C = '#include "stub.h"\nint stub_answer(void) { return 42; }\n'
EXTRA_H = """#pragma once
#define EXTRA_VALUE 7
static inline float extra_half(double d) { return d * 0.5; }
"""
STUB_TEST = """#include "test_common.h"
#include "stub.h"
#include "extra.h"

int main(void)
{
    CHECK(stub_answer() == 42);
    CHECK(stub_half(3.0) == 1.5f);
    CHECK(extra_half(5.0) == 2.5f && EXTRA_VALUE == 7);
    return test_finish();
}
"""
SCIENCE_TEST = """#include "test_common.h"
#include "science/doppler.h"

int main(void)
{
    /* a source coming at 34 against waves of 340: a listener ahead hears 100 * 340 / 306 */
    const double f = doppler_ideal(100.0, 340.0, 34.0);
    CHECK(f > 111.1 && f < 111.2);
    return test_finish();
}
"""
STUB_CONFIG = """
set(PERDIA_GAME_LIBRARY_DIRS ../stub)
set(PERDIA_GAME_LIBRARIES stub_lib)
set(PERDIA_GAME_INCLUDE_DIRS ../extra_inc)
set(PERDIA_GAME_LIBRARY_NEEDS ../stub 1.2)
list(APPEND PERDIA_GAME_TESTS outside)
"""


def run(args, cwd=None, env=None):
    p = subprocess.run(args, cwd=cwd, env=env, capture_output=True, text=True, check=False)
    return p.returncode, p.stdout + p.stderr


def make_stub(base):
    """The stub library (stub/) and a folder of one more header (extra_inc/) beside the games."""
    (base / "stub" / "include").mkdir(parents=True)
    (base / "stub" / "src").mkdir()
    (base / "extra_inc").mkdir()
    (base / "stub" / "CMakeLists.txt").write_text(STUB_CMAKE)
    (base / "stub" / "include" / "stub.h").write_text(STUB_H)
    (base / "stub" / "src" / "stub.c").write_text(STUB_C)
    (base / "extra_inc" / "extra.h").write_text(EXTRA_H)


def make_game(base, gid, config, test_source, extra_args=()):
    """A game from the starter into base/<gid>, its game.cmake given 'config', and a test of its own
    (tests/test_outside.c) when test_source is not None. Returns (folder, problems)."""
    game = base / gid
    code, out = run([sys.executable, str(TOOL), f"Outside {gid}", "--id", gid, "--dir", str(game), "--no-git",
                     "--engine", str(ROOT), *extra_args], env=dict(os.environ, XDG_DATA_HOME=str(base / "xdg")))
    if code != 0:
        return game, [f"{gid}: new_game.py exit {code}:\n{out}"]
    with open(game / "game.cmake", "a") as f:
        f.write(config)
    if test_source is not None:
        (game / "tests" / "test_outside.c").write_text(test_source)
    return game, []


def configure(opts, game, build, extra=()):
    conf = [opts.cmake, "-S", str(game), "-B", str(build), "-G", opts.generator, "-DCMAKE_BUILD_TYPE=Debug",
            f"-DPERDIA_ENGINE_DIR={ROOT}", *extra]
    if opts.cc:
        conf.append(f"-DCMAKE_C_COMPILER={opts.cc}")
    if opts.make_program:
        conf.append(f"-DCMAKE_MAKE_PROGRAM={opts.make_program}")
    return run(conf)


def build_and_test(opts, gid, game, build, extra=()):
    """Configures, builds the game's test 'outside' (and what it links), runs it. Returns problems."""
    code, out = configure(opts, game, build, extra)
    if code != 0:
        return [f"{gid}: the configure failed (exit {code}):\n{out[-3000:]}"]
    code, out = run([opts.cmake, "--build", str(build), "--target", f"test_{gid}_outside", "-j", "6"])
    if code != 0 or re.search(r"warning[:\]]", out):
        return [f"{gid}: the build failed or warned (exit {code}):\n"
                + "\n".join(l for l in out.splitlines() if "warning" in l or "error" in l)[-3000:]]
    code, out = run(["ctest", "--test-dir", str(build), "-R", f"^{gid}\\.outside$", "--output-on-failure"])
    if code != 0 or "100% tests passed" not in out:
        return [f"{gid}: its test of the outside library failed (exit {code}):\n{out[-2000:]}"]
    return []


def check_stub(base, opts):
    """The stub library: a game builds with it and its test passes."""
    gid = "stub_game"
    game, problems = make_game(base, gid, STUB_CONFIG, STUB_TEST)
    if problems:
        return problems
    return build_and_test(opts, gid, game, base / "build_stub")


def check_refusals(base, opts):
    """Each mistake in the variables stops the configure with a message that says where."""
    problems = []
    cases = [
        ("no_project", "set(PERDIA_GAME_LIBRARY_DIRS ../nowhere)\n", ["PERDIA_GAME_LIBRARY_DIRS", "../nowhere", "CMakeLists.txt"]),
        ("no_target", "set(PERDIA_GAME_LIBRARIES no_such_lib)\n", ["PERDIA_GAME_LIBRARIES", "no_such_lib"]),
        ("no_include", "set(PERDIA_GAME_INCLUDE_DIRS ../nothing_here)\n", ["PERDIA_GAME_INCLUDE_DIRS", "../nothing_here"]),
        ("too_old", "set(PERDIA_GAME_LIBRARY_DIRS ../stub)\nset(PERDIA_GAME_LIBRARY_NEEDS ../stub 9.0)\n",
         ["needs ../stub 9.0 or later", "PERDIA_GAME_LIBRARY_NEEDS", "is 1.2"]),
        ("not_listed", "set(PERDIA_GAME_LIBRARY_DIRS ../stub)\nset(PERDIA_GAME_LIBRARY_NEEDS ../other 1.0)\n",
         ["PERDIA_GAME_LIBRARY_NEEDS", "../other"]),
        ("odd_pairs", "set(PERDIA_GAME_LIBRARY_DIRS ../stub)\nset(PERDIA_GAME_LIBRARY_NEEDS ../stub)\n",
         ["PERDIA_GAME_LIBRARY_NEEDS holds pairs"]),
    ]
    for gid, config, want in cases:
        game, made = make_game(base, f"refuse_{gid}", config, None)
        if made:
            problems += made
            continue
        code, out = configure(opts, game, base / f"build_{gid}")
        wanted = [f"refuse_{gid}"] + want   # the message names the game too
        missing = [w for w in wanted if w not in out]
        if code == 0 or missing:
            problems.append(f"{gid}: the configure should stop with a message holding {missing or wanted} "
                            f"(exit {code}):\n{out[-1500:]}")
    return problems


def check_shared(base, opts):
    """Two games in one build naming the same folder: it is added once, the configure succeeds."""
    problems = []
    config = "set(PERDIA_GAME_LIBRARY_DIRS ../stub)\nset(PERDIA_GAME_LIBRARIES stub_lib)\n"
    for gid in ("shared_a", "shared_b"):
        _, made = make_game(base, gid, config, None)
        problems += made
    if problems:
        return problems
    top = base / "two_games"
    top.mkdir()
    (top / "CMakeLists.txt").write_text(
        'cmake_minimum_required(VERSION 3.26)\nproject(TwoGames VERSION 0.1.0 LANGUAGES C)\n'
        f'set(PERDIA_GAMES "{base / "shared_a"};{base / "shared_b"}" CACHE STRING "" FORCE)\n'
        f'enable_testing()\nadd_subdirectory("{ROOT}" engine)\n')
    code, out = configure(opts, top, base / "build_two", extra=["-UPERDIA_ENGINE_DIR"])
    if code != 0:
        problems.append(f"two games naming one folder: the configure failed (exit {code}):\n{out[-3000:]}")
    return problems


def science_folder():
    places = [pathlib.Path(os.environ["PERDIA_SCIENCE_DIR"])] if os.environ.get("PERDIA_SCIENCE_DIR") else []
    places += [ROOT.parent / new_game.SCIENCE_FOLDER, ROOT.parent.parent / new_game.SCIENCE_FOLDER]
    return next((p.resolve() for p in places if new_game.science_version(p) is not None), None)


def check_science(base, opts):
    """A game made with --science: its game.cmake names the library and its test calls it."""
    science = science_folder()
    if science is None:
        print("engine.outside_libs: no copy of PerDia Science found: the PerDia Science case was skipped")
        return []
    gid = "sci_outside"
    game, problems = make_game(base, gid, "list(APPEND PERDIA_GAME_TESTS outside)\n", SCIENCE_TEST,
                               ["--science", str(science)])
    if problems:
        return problems
    text = (game / "game.cmake").read_text()
    for want in ("set(PERDIA_GAME_LIBRARY_DIRS", "set(PERDIA_GAME_LIBRARIES perdia_science)",
                 f"{new_game.science_version(science)})"):
        if want not in text:
            problems.append(f"{gid}: game.cmake has no {want}")
    if "PERDIA_SCIENCE" in (game / "CMakeLists.txt").read_text():
        problems.append(f"{gid}: CMakeLists.txt still adds PerDia Science (it is game.cmake's now)")
    return problems + build_and_test(opts, gid, game, base / "build_science", [f"-DPERDIA_SCIENCE_DIR={science}"])


def main():
    parser = argparse.ArgumentParser(description="Tests a game's outside libraries.")
    parser.add_argument("--work", required=True, type=pathlib.Path, help="a folder for the games made (emptied)")
    parser.add_argument("--cmake", default="cmake")
    parser.add_argument("--generator", default="Ninja")
    parser.add_argument("--make-program", default="")
    parser.add_argument("--cc", default="")
    opts = parser.parse_args()
    shutil.rmtree(opts.work, ignore_errors=True)
    opts.work.mkdir(parents=True)
    make_stub(opts.work)
    problems = []
    with concurrent.futures.ThreadPoolExecutor() as pool:
        jobs = [pool.submit(f, opts.work, opts) for f in (check_stub, check_refusals, check_shared, check_science)]
        for job in jobs:
            problems += job.result()
    for p in problems:
        print(p)
    print(f"engine.outside_libs: a stub library, six refusals, a shared folder, PerDia Science; {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
