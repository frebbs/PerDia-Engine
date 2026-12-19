#!/usr/bin/env python3
"""tests/check_optional_lists.py: a list a game adds to a built folder is picked up (TECH_DEBT TD-020).

Run by ctest as "engine.optional_lists" (the engine's CMakeLists.txt). The
optional lists (game/sfx.def, music.def, actions.def, settings.def, events.def,
stats.def, sounds.def, art.def, modes.def) reach
the engine's files through wrappers written into the build folder by
perdia_add_game, so a list that appears or goes away is noticed by the next
build. This test proves it on the one file that includes game/sfx.def most:
  1. copies the sample game (which has no game/sfx.def) into --work, and
     configures the engine with only that copy as its game;
  2. builds the object of src/audio/sfx.c: the game has no sound of its own,
     so the probe sound's name is not in it;
  3. adds a game/sfx.def with one sound, PROBE_NAME, to the copy and builds
     the same object again, in the SAME build folder: the name must now be in
     the object (it is a string in sfx.c's table of names), so the engine's
     file was compiled again with the game's list;
  4. removes the list and builds again: the name must be gone.
Only one object is built each time (a few seconds, not the whole engine).
Then the optional craft header (game/ship.h): a copy of the starter with its
game/ship.h and ship.c taken out (its world draws the player itself) is
configured in a second build folder and its program built whole: every
engine file that speaks of craft compiles and links against the default
(src/defaults/game/ship.h, one unnamed craft).
Last, a copy of the starter with GAME_DEV_NO_WAVES and GAME_DEV_NO_IMMORTAL defined and
its three cheat functions deleted is built as a Debug build (the cheat keys are Debug only).

    tests/check_optional_lists.py --work DIR [--cmake cmake] [--generator Ninja] [--make-program ninja] [--cc cc]
"""
import argparse
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
PROBE_NAME = b"optional_list_probe"
# One sound in the form audio/sfx.h describes: a short square-wave beep.
PROBE_LIST = """/* game/sfx.def: one sound, written by tests/check_optional_lists.py */
GAME_SFX(PROBE, "optional_list_probe", { .layer_count = 1, .layers = {
    { .wave = WAVE_SQUARE, .freq_start = 880, .freq_end = 440, .duration = 0.1f,
      .attack = 0.002f, .decay_power = 1, .volume = 0.5f, .duty = 0.5f,
      .filter_start = 1, .filter_end = 1, .steps = 0, .step_ratio = 1 } } })
"""


def run(args):
    """Runs a command; stops the test with its output if it fails."""
    p = subprocess.run(args, capture_output=True, text=True, check=False)
    if p.returncode != 0:
        sys.exit(f"FAIL: {' '.join(map(str, args))} (exit {p.returncode}):\n{p.stdout}{p.stderr}")
    return p.stdout


def object_target(build, generator, game_id):
    """The build target that compiles only src/audio/sfx.c for the game, and the object's path."""
    rel = f"CMakeFiles/perdia_core_{game_id}.dir/src/audio/sfx.c.o"
    if generator == "Ninja" or generator.startswith("Ninja "):
        return rel, build / rel
    # Makefile generators name an object by its source's path, from the folder its target is in.
    return "src/audio/sfx.c.o", build / rel


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", required=True)
    ap.add_argument("--cmake", default="cmake")
    ap.add_argument("--generator", default="Ninja")
    ap.add_argument("--make-program", default=None)
    ap.add_argument("--cc", default=None)
    opts = ap.parse_args()

    work = pathlib.Path(opts.work).resolve()
    shutil.rmtree(work, ignore_errors=True)
    game = work / "game_copy"
    build = work / "build"
    shutil.copytree(ROOT / "halls", game)
    game_list = game / "game" / "sfx.def"
    if game_list.exists():
        sys.exit("FAIL: the halls game has a game/sfx.def: this test needs a game without one")

    configure = [opts.cmake, "-S", str(ROOT), "-B", str(build), "-G", opts.generator,
                 f"-DPERDIA_GAMES={game}", "-DCMAKE_BUILD_TYPE=Release"]
    if opts.cc:
        configure.append(f"-DCMAKE_C_COMPILER={opts.cc}")
    if opts.make_program:   # the build tool the outer build uses: an IDE's (CLion's ninja) need not be on the PATH
        configure.append(f"-DCMAKE_MAKE_PROGRAM={opts.make_program}")
    run(configure)
    target, obj = object_target(build, opts.generator, "halls")

    def build_object():
        run([opts.cmake, "--build", str(build), "--target", target])
        if not obj.exists():
            sys.exit(f"FAIL: no object at {obj} after building {target}")
        return obj.read_bytes()

    problems = []
    if PROBE_NAME in build_object():
        problems.append("the probe sound is in sfx.c before the game has a list")
    game_list.write_text(PROBE_LIST)
    if PROBE_NAME not in build_object():
        problems.append("a game/sfx.def added to a built folder was not picked up: sfx.c was not compiled again")
    game_list.unlink()
    if PROBE_NAME in build_object():
        problems.append("a game/sfx.def removed from a built folder is still in sfx.c")

    # A game without game/ship.h: the starter is one (it uses the engine's one-craft default).
    no_craft = work / "no_craft"
    shutil.copytree(ROOT / "starter", no_craft)
    if (no_craft / "game" / "ship.h").exists():
        sys.exit("FAIL: the starter has a game/ship.h: this test needs a game without one")
    build2 = work / "build_no_craft"
    configure2 = [a.replace(str(build), str(build2)).replace(f"-DPERDIA_GAMES={game}", f"-DPERDIA_GAMES={no_craft}")
                  for a in configure]
    run(configure2)
    p = subprocess.run([opts.cmake, "--build", str(build2), "--target", "perdia_starter_game"],
                       capture_output=True, text=True, check=False)
    if p.returncode != 0:
        problems.append(f"a game without game/ship.h did not build:\n{p.stdout[-4000:]}{p.stderr[-2000:]}")

    # A game with GAME_DEV_NO_WAVES and GAME_DEV_NO_IMMORTAL builds and links without
    # world_cheat_set_immortal / _skip_wave / _clear_wave. The cheat keys exist only in a
    # Debug build, so this one is configured as Debug.
    no_dev = work / "no_dev"
    shutil.copytree(ROOT / "starter", no_dev)
    with open(no_dev / "game" / "game_info.h", "a") as f:
        f.write("\n#define GAME_DEV_NO_WAVES\n#define GAME_DEV_NO_IMMORTAL\n")
    world_c = (no_dev / "game" / "world.c").read_text()
    cut = world_c.index("void world_cheat_set_immortal")
    for name in ("world_cheat_set_immortal", "world_cheat_skip_wave", "world_cheat_clear_wave"):
        if name not in world_c[cut:]:
            sys.exit(f"FAIL: the starter's world.c no longer defines {name}: update this test")
    (no_dev / "game" / "world.c").write_text(world_c[:cut])   # the three are the last functions of the file
    build3 = work / "build_no_dev"
    configure3 = [a.replace(str(build), str(build3)).replace(f"-DPERDIA_GAMES={game}", f"-DPERDIA_GAMES={no_dev}")
                  .replace("-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_BUILD_TYPE=Debug") for a in configure]
    run(configure3)
    p = subprocess.run([opts.cmake, "--build", str(build3), "--target", "perdia_starter_game"],
                       capture_output=True, text=True, check=False)
    if p.returncode != 0:
        problems.append(f"a game with GAME_DEV_NO_WAVES and GAME_DEV_NO_IMMORTAL, without the three cheat functions, did not build:\n"
                        f"{p.stdout[-4000:]}{p.stderr[-2000:]}")

    for p in problems:
        print("FAIL:", p)
    if problems:
        return 1
    print("optional lists: a list added to, then removed from, a built folder was picked up both times; "
          "a game without game/ship.h built; a game with GAME_DEV_NO_WAVES and GAME_DEV_NO_IMMORTAL "
          "built without the three cheat functions")
    shutil.rmtree(work, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
