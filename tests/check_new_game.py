#!/usr/bin/env python3
"""tests/check_new_game.py: tools/new_game.py makes a whole game repository from the starter.

Run by ctest as "engine.new_game" (the engine's CMakeLists.txt). It makes two
games from starter/ into folders of their own under --work, then checks:
  - the repository's files are there, the Claude Code subagents among them
    (and starter.cfg and LICENSE are not);
  - no name of the starter is left in any file or path (its id, exe, name,
    window and save_app as whole words, and its id anywhere), and no
    template @PLACEHOLDER@ is left unfilled;
  - the new id, exe and version are in game.cmake, the names in game_info.h, and every source it lists exists;
  - the text names none of the deleted 2D examples (sample, arena, rooms, orbit) or cookbooks, and the game draws
    through the lit pass (game/world_draw.c);
  - files the author put there first (notes.txt, .idea/) are kept, and a
    second run refuses (exit 2), lists the files, and changes nothing;
  - a title the font cannot draw is refused (exit 1) before anything is made;
  - an id that is the name of an engine test (read from PERDIA_ENGINE_TESTS: route,
    systems...) and a program name that is a CMake target already (test, all,
    tidy, perdia_core_<id>...) are refused (exit 1, nothing made) with a message
    saying which and what to give instead; the same title with another --exe
    is accepted;
  - save names another game already uses (a game_info.h beside the new
    folder, or an existing save folder) give a warning naming both, and the
    game is still made; the games above, with names of their own, get none;
  - CMake configures the new game against this engine (configure only).
One game is made with --id, --exe and --engine (so its CMakeLists.txt finds the
engine with no -DPERDIA_ENGINE_DIR) and without --no-git (so it gets a git
repository); the other with the defaults, the other way round. The two are
made and configured side by side.

    tests/check_new_game.py --work DIR [--cmake cmake] [--generator Ninja] [--make-program ninja] [--cc cc]
"""
import argparse
import concurrent.futures
import hashlib
import os
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
TOOL = ROOT / "tools" / "new_game.py"
sys.path.insert(0, str(ROOT / "tools"))
sys.dont_write_bytecode = True   # no __pycache__ folder left in the engine's tools/
import new_game  # noqa: E402  (the tool's own reading of starter.cfg and of the version)

# Words a new game's text must not use: the examples and cookbooks of the 2D half, which the engine no longer has
# (the starter is a lit 3D room; the example is halls; the cookbooks are cookbook-depth.md and cookbook-shared.md).
GONE = re.compile(r"cookbook-(2d|projected)|`(sample|arena|rooms|orbit)`|2D or 3D")

# The files every new repository has besides the starter's own.
REPO_FILES = [".gitignore", "CMakeLists.txt", "CMakePresets.json", "CLAUDE.md", "HANDOVER.md", "README.md",
              "CHANGELOG.md", "DESIGN.md", "TECH_DEBT.md", "ENGINE_CANDIDATES.md", "ABOUT.md", "game.cmake",
              "game/game_info.h", "game/actions.def", "game/world.c", "game/level.c", "game/world_draw.c",
              "data/tuning.cfg", "data/achievements.txt",
              ".claude/agents/gate-runner.md", ".claude/agents/Explore.md"]


def run(args, cwd=None, env=None):
    """Runs a command; returns (exit code, its output with stderr)."""
    p = subprocess.run(args, cwd=cwd, env=env, capture_output=True, text=True, check=False)
    return p.returncode, p.stdout + p.stderr


def snapshot(folder):
    """{path: hash of its bytes} for every file under folder but .git (to see that nothing changed)."""
    return {p.relative_to(folder).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(folder.rglob("*")) if p.is_file() and ".git" not in p.relative_to(folder).parts}


def check_game(kind, cfg, work, opts, version):
    """Makes and checks one game ('kind' only names it: "custom" or "plain"). Returns a list of problems."""
    problems = []
    base = work / kind
    shutil.rmtree(base, ignore_errors=True)
    game = base / "game"
    first = kind == "custom"   # this one: its own --id and --exe, --engine, and git
    title = f"Test {kind} Game"
    gid = "custom_one" if first else new_game.default_id(title)
    exe = "perdia_custom" if first else gid
    # The author's own files, made first: they must be left alone.
    (game / ".idea").mkdir(parents=True)
    (game / ".idea" / "misc.xml").write_text("<project/>\n")
    (game / "notes.txt").write_text("the author's notes\n")

    cmd = [sys.executable, str(TOOL), title, "--dir", str(game)]
    cmd += ["--id", gid, "--exe", exe, "--engine", str(ROOT)] if first else ["--no-git"]
    # The work folder is usually in a build folder inside the engine's own git checkout, where the
    # tool would rightly see "already inside a git repository" and skip git init: git is told to
    # look no higher than this kind's folder, as for a game made in a folder of its own.
    # XDG_DATA_HOME: an empty folder, so no save folder of the developer's is seen.
    env = dict(os.environ, GIT_CEILING_DIRECTORIES=str(base.resolve()), XDG_DATA_HOME=str(base / "xdg"))
    code, out = run(cmd, env=env)
    if code != 0:
        return [f"{kind}: new_game.py exit {code}:\n{out}"]
    if "already saves in" in out or "save folder" in out:
        problems.append(f"{kind}: a save-name warning for a game with names of its own:\n{out}")

    for rel in REPO_FILES + [f"tests/test_{gid}.c"]:
        if not (game / rel).is_file():
            problems.append(f"{kind}: {rel} is missing")
    for rel in ("starter.cfg", "LICENSE"):
        if (game / rel).exists():
            problems.append(f"{kind}: {rel} should not be written")
    if (game / "notes.txt").read_text() != "the author's notes\n" or not (game / ".idea" / "misc.xml").is_file():
        problems.append(f"{kind}: the author's own files were changed")
    if first != (game / ".git").is_dir():
        problems.append(f"{kind}: .git should {'' if first else 'not '}be made")

    tokens = [cfg[k] for k in ("id", "exe", "name", "window", "save_app")]
    left = new_game.token_pattern(tokens)
    for path in sorted(game.rglob("*")):
        rel = path.relative_to(game).as_posix()
        if ".git" in path.relative_to(game).parts:
            continue
        if left.search(rel) or cfg["id"] in rel.lower():
            problems.append(f"{kind}: the path {rel} keeps the starter's name")
        if not path.is_file():
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for number, line in enumerate(text.splitlines(), 1):
            if left.search(line) or cfg["id"] in line.lower():
                problems.append(f"{kind}: {rel}:{number} keeps the starter's name: {line.strip()[:100]}")
            if GONE.search(line):
                problems.append(f"{kind}: {rel}:{number} names something the engine no longer has: {line.strip()[:100]}")
            if re.search(r"@[A-Z_]+@", line):
                problems.append(f"{kind}: {rel}:{number} has an unfilled placeholder: {line.strip()[:100]}")

    # Every source the game.cmake lists is a file of the new game, and the game is the lit one.
    cmake_text = (game / "game.cmake").read_text()
    for src in re.findall(r"^\s+(game/\S+\.c)\s*$", cmake_text, re.M):
        if not (game / src).is_file():
            problems.append(f"{kind}: game.cmake lists {src}, which is missing")
    if "render3d/depth3d.h" not in (game / "game" / "world_draw.c").read_text():
        problems.append(f"{kind}: game/world_draw.c does not draw through the lit pass")
    for want in (rf"set\(PERDIA_GAME_ID {gid}\)", rf"set\(PERDIA_GAME_EXE {exe}\)",
                 rf"set\(PERDIA_GAME_NEEDS_ENGINE {re.escape(version)}\)"):
        if not re.search(want, cmake_text):
            problems.append(f"{kind}: game.cmake has no {want}")
    info = (game / "game" / "game_info.h").read_text()
    names = {"GAME_NAME": title.upper(), "GAME_WINDOW_NAME": title,
             "GAME_SAVE_ORG": gid.replace("_", ""), "GAME_SAVE_APP": gid.replace("_", "-")}
    for define, value in names.items():
        if not re.search(rf'#define {define}\s+"{re.escape(value)}"', info):
            problems.append(f'{kind}: game_info.h has no {define} "{value}"')

    # The second run must refuse, list the files, and change nothing.
    before = snapshot(game)
    code, out = run(cmd)
    if code != 2 or "game.cmake" not in out or "CMakeLists.txt" not in out:
        problems.append(f"{kind}: a second run should refuse with exit 2 and list the files; exit {code}:\n{out}")
    if snapshot(game) != before:
        problems.append(f"{kind}: the refused second run changed files")

    # Configure only: the new CMakeLists.txt, game.cmake and lists against this engine.
    conf = [opts.cmake, "-S", str(game), "-B", str(base / "build"), "-G", opts.generator,
            "-DCMAKE_BUILD_TYPE=Debug"]
    if opts.cc:
        conf.append(f"-DCMAKE_C_COMPILER={opts.cc}")
    if opts.make_program:   # the build tool the outer build uses: an IDE's (CLion's ninja) need not be on the PATH
        conf.append(f"-DCMAKE_MAKE_PROGRAM={opts.make_program}")
    if not first:
        conf.append(f"-DPERDIA_ENGINE_DIR={ROOT}")
    code, out = run(conf)
    if code != 0 or f"PerDia Engine {version} at" not in out:
        problems.append(f"{kind}: the CMake configure failed (exit {code}):\n{out[-3000:]}")
    return problems


def check_clash(work):
    """Save names already in use: a game beside the new one, and a save folder that exists."""
    base = work / "clash"
    shutil.rmtree(base, ignore_errors=True)
    other = base / "other_game" / "game"
    other.mkdir(parents=True)
    (other / "game_info.h").write_text('#define GAME_SAVE_ORG     "clashorg"\n'
                                       '#define GAME_SAVE_APP     "clash-app"   /* the same pair */\n')
    (base / "xdg" / "clashorg" / "clash-app").mkdir(parents=True)   # as if a game had saved there
    env = dict(os.environ, XDG_DATA_HOME=str(base / "xdg"))
    code, out = run([sys.executable, str(TOOL), "Clash Game", "--dir", str(base / "new_one"), "--save-org", "clashorg", "--save-app", "clash-app", "--no-git"],
                    env=env)
    problems = []
    if code != 0 or not (base / "new_one" / "game" / "game_info.h").is_file():
        problems.append(f"a save-name clash should warn, not refuse; exit {code}:\n{out}")
    if not re.search(r"warning: .*other_game already saves in clashorg/clash-app", out):
        problems.append(f"no warning naming the game beside with the same save names:\n{out}")
    if not re.search(r"warning: the save folder .*clashorg.clash-app exists already", out):
        problems.append(f"no warning for the save folder that exists:\n{out}")
    info = (base / "new_one" / "game" / "game_info.h")
    if info.is_file() and new_game.save_names_of(info) != ("clashorg", "clash-app"):
        problems.append(f"--save-org / --save-app not written to game_info.h: {new_game.save_names_of(info)}")
    return problems


def check_reserved(work):
    """Ids and program names the build could not use: refused before anything is made."""
    problems = []
    base = work / "reserved"
    shutil.rmtree(base, ignore_errors=True)
    tests = new_game.engine_tests(ROOT)
    for name in ("systems", "route"):   # one old test and one newer one: the list is really the engine's
        if name not in tests:
            problems.append(f"engine_tests() does not find the engine test '{name}': {sorted(tests)}")
    # (the name and options, a piece of the message that must be there)
    refused = [(["Route"], "one of the engine's tests"),
               (["My Game", "--id", "systems"], "one of the engine's tests"),
               (["Test"], "--exe perdia_test"),
               (["All"], "--exe perdia_all"),
               (["My Game", "--exe", "tidy"], "another --exe"),
               (["My Game", "--exe", "Install"], "another --exe"),
               (["My Game", "--exe", "perdia_core_my_game"], "another --exe"),
               (["My Game", "--exe", "test_my_game_extra"], "another --exe")]
    for number, (options, want) in enumerate(refused):
        dest = base / f"refused_{number}"
        code, out = run([sys.executable, str(TOOL), *options, "--dir", str(dest), "--no-git"])
        if code != 1 or dest.exists() or want not in out:
            problems.append(f"{' '.join(options)} should be refused (exit 1, no folder, '{want}' in the message); "
                            f"exit {code}:\n{out}")
    # The word is only refused as a program's name: the same title with another --exe is a game.
    dest = base / "accepted"
    env = dict(os.environ, XDG_DATA_HOME=str(base / "xdg"))
    code, out = run([sys.executable, str(TOOL), "Test", "--dir", str(dest), "--no-git",
                     "--exe", "perdia_test"], env=env)
    if code != 0 or not (dest / "game.cmake").is_file():
        problems.append(f"Test --exe perdia_test should be accepted; exit {code}:\n{out}")
    return problems


def main():
    parser = argparse.ArgumentParser(description="Tests tools/new_game.py on the starter.")
    parser.add_argument("--work", required=True, type=pathlib.Path, help="a folder for the games made (emptied)")
    parser.add_argument("--cmake", default="cmake")
    parser.add_argument("--generator", default="Ninja")
    parser.add_argument("--make-program", default="", help="the build tool for the configure (default: CMake finds one on the PATH)")
    parser.add_argument("--cc", default="", help="the C compiler for the configure (default: CMake's choice)")
    opts = parser.parse_args()

    _, cfg = new_game.read_starter()
    problems = []
    version = new_game.engine_version(ROOT)

    # A title the font cannot draw: refused, nothing made.
    bad = opts.work / "refused"
    shutil.rmtree(bad, ignore_errors=True)
    code, out = run([sys.executable, str(TOOL), "Café № 1", "--dir", str(bad), "--no-git"])
    if code != 1 or bad.exists():
        problems.append(f"a title the font cannot draw should be refused (exit 1, no folder); exit {code}:\n{out}")

    problems += check_clash(opts.work)
    problems += check_reserved(opts.work)

    opts.work.mkdir(parents=True, exist_ok=True)
    kinds = ("custom", "plain")
    with concurrent.futures.ThreadPoolExecutor() as pool:
        jobs = [pool.submit(check_game, kind, cfg, opts.work, opts, version) for kind in kinds]
        for job in jobs:
            problems += job.result()

    for p in problems:
        print(p)
    print(f"engine.new_game: {len(kinds)} games ({', '.join(kinds)}), {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
