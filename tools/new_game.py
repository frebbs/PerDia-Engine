#!/usr/bin/env python3
"""tools/new_game.py: makes a new game (or viewer) repository from one of the engine's starters.

A game on PerDia Engine lives in its own repository, beside the engine (../perdia-engine).
The engine ships one STARTER (starter/): a blank start, a first-person walk
and jump through one lit room (cut down from the example game halls), with
the engine's menus, settings, pause and attract demo round it. What the game
becomes is decided in its DESIGN.md and built from there
(docs/MAKING_A_GAME.md; the example game halls shows a bigger one).

This tool copies the starter into a new folder, gives it the new game's names,
and adds the files a repository needs round it (CMakeLists.txt that finds the
engine, CMakePresets.json, .gitignore, CLAUDE.md, HANDOVER.md, README.md,
CHANGELOG.md, DESIGN.md, TECH_DEBT.md, ENGINE_CANDIDATES.md, and the Claude
Code subagents in .claude/agents/; no LICENSE: the author chooses one). The
new game builds, tests and runs at once.

A project need not be a game (decided 2026-12-15): a VIEWER, a program that
shows something and lets the person look at it, has no menus, saves, scores
or World. With --host the tool copies the HOST STARTER instead
(host_starter/: one object lit by a sun, an orbit camera, a clock and a
readout, on the host runtime core/host.h), whose host.cmake the new
CMakeLists.txt includes after the engine, built with PERDIA_GAMES empty. The
repository's files are the same list, written for a viewer where a game's
wording would be wrong (tools/new_game/host/ holds those templates; a
template not there is the game's, shared).

Usage:

    tools/new_game.py "My Game" [--dir DIR] [--id my_game] [--exe my_game]
                      [--save-org mygame] [--save-app my-game] [--engine PATH] [--no-git]
                      [--science [PATH]]
    tools/new_game.py "My Viewer" --host [--dir DIR] [--id my_viewer] [--exe my_viewer]
                      [--engine PATH] [--no-git] [--science [PATH]]

    NAME        the game's title, as the window shows it ("My Game"). Upper-cased
                it is the logo on the title screen (GAME_NAME), drawn by the vector
                font, so it may use printable ASCII (no accented letters) but not " or a
                backslash
    --dir       the new repository's folder (default: the id with - for _, beside
                the engine: ../my-game). It may not exist yet (it is made) or may
                exist already: a .git, an .idea or other files of the author's are
                left alone. A file this tool would write is NEVER overwritten: if any
                exists, all of them are listed and nothing at all is written (exit
                code 2).
    --id        a short id: lower-case letters, digits and _, starting with a
                letter (default: the name's words joined by _: my_game). It names
                the game's build folder (build/engine/<id>/), its tests (<id>.*) and its
                test file (tests/test_<id>.c). Refused: "engine" (the engine's own
                tests are engine.*) and the name of any engine test (PERDIA_ENGINE_TESTS in
                the engine's CMakeLists.txt: route, input, sfx...), because the
                game's test program test_<id>_<id> would then be the engine's too.
    --exe       the program's name (default: the id). It is a CMake target, so a
                name CMake or the engine already uses is refused: all, test,
                install, help, clean..., tidy, perdia_shaders, perdia_core_<id>...
                (RESERVED_TARGETS and engine_targets below). When the id is such
                a word ("Test", "All"), keep the id and give another --exe.
    --save-org  --save-app   the two folders the game's saves go in
                (~/.local/share/<org>/<app>/; default: the id without _, and the id
                with - for _). Choose them once: changing them later hides the
                players' saves. The starter's own pair is refused. A WARNING is
                printed (the game is still made) when another game on this machine
                already uses the same pair: a game_info.h of a folder beside the
                new one, beside the engine or in it, with the same GAME_SAVE_ORG
                and GAME_SAVE_APP, or a save folder of that name that already
                exists (some game has saved there). Two games with one pair read
                and overwrite each other's settings, scores and unlocks.
    --engine PATH  the engine's folder, if it is not ../perdia-engine beside DIR: it becomes
                the default PERDIA_ENGINE_DIR of the new CMakeLists.txt.
    --no-git    do not run "git init" (otherwise a DIR that is not inside a git
                repository gets "git init -b main"; nothing is added or committed).
    --host      make a viewer from the host starter, not a game from the starter.
                --save-org and --save-app are refused with it (a host saves nothing).
                Its id names <build>/<id>/, the library <id>_core and the test
                program test_<id>, so an id the engine uses for its own ("engine",
                engine_...) is refused, and so is an --exe that is another target.
    --science [PATH]  link PerDia Science (a pure-C library of tested models of
                nature, its own repository) into the project. A game's game.cmake gets
                the engine's outside-library variables: PERDIA_GAME_LIBRARY_DIRS (its
                folder, built with the game), PERDIA_GAME_LIBRARIES (perdia_science) and
                PERDIA_GAME_LIBRARY_NEEDS (the version found now, major.minor). A host's
                new CMakeLists.txt adds it with add_subdirectory, checks its version
                (PERDIA_SCIENCE_NEEDED) and links perdia_science into the host's
                library (<id>_core). PATH is its folder; without one it is looked for beside the new folder, then beside
                the engine. Refused when it is not found there.

Exit codes: 0 done; 1 a name or option is refused (nothing written); 2 a file
already exists (nothing written; argparse also uses 2 for a malformed command).

What it does, step by step:
  1. reads starter/starter.cfg (key = value lines): the starter's own id,
     exe, name, window, save_org and save_app (with --host,
     host_starter/host_starter.cfg: id, exe and window);
  2. works out the new names and checks them (the title: printable ASCII, the
     vector font's characters, render/vecfont.h);
  3. plans every file: the starter's files (minus starter.cfg), with each of the
     starter's names replaced by the new one wherever it stands as a whole word,
     in the text and in the paths (the test file tests/test_<starter id>.c
     becomes tests/test_<id>.c), and PERDIA_GAME_NEEDS_ENGINE set to this engine's
     version (major.minor, from the project VERSION in the engine's
     CMakeLists.txt); then the templates in tools/new_game/ (*.in), their
     @PLACEHOLDERS@ filled (the list: template_values below); a template
     under claude/ is written under .claude/, gitignore and mcp.json as .gitignore and .mcp.json (the
     engine's Model Context Protocol server, tools/perdia_mcp.py, started from the engine beside it); with --host, those in
     tools/new_game/host/ take the place of the game's of the same name;
  4. refuses if any planned file exists, else looks for another game with
     the same save names (save_name_clashes) and writes them all;
  5. runs git init unless told not to, and prints the next steps.

Python 3, standard library only. Tested by ctest's engine.new_game
(tests/check_new_game.py), which makes games and configures them, and makes a
viewer and builds it.
"""
import argparse
import datetime
import os
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent   # the engine's folder (this file is in tools/)
STARTER = ROOT / "starter"
HOST_STARTER = ROOT / "host_starter"
TEMPLATES = ROOT / "tools" / "new_game"
HOST_TEMPLATES = TEMPLATES / "host"   # a viewer's own templates: each takes the place of the game's of its name

# The keys every starter.cfg must have (the starter contract), and the host starter's host_starter.cfg.
STARTER_KEYS = ("id", "exe", "name", "window", "save_org", "save_app")
HOST_STARTER_KEYS = ("id", "exe", "window")
# Ids the engine itself uses: its own tests are named engine.*.
RESERVED_IDS = {"engine"}
# Target names CMake keeps for itself, whatever the generator (Ninja, Makefiles,
# an IDE's): a program of one of these names cannot be added. Compared in lower
# case, since some file systems do not tell "Test" from "test".
RESERVED_TARGETS = {"all", "all_build", "zero_check", "test", "run_tests", "install", "help", "clean", "depend",
                    "package", "package_source", "edit_cache", "rebuild_cache", "list_install_components",
                    "continuous", "experimental", "nightly", "nightlymemorycheck"}
# Targets the engine's CMakeLists.txt makes once, for every game.
ENGINE_TARGETS = {"tidy", "perdia_shaders", "perdia_sfx_dump"}
# ... and the libraries every host project has besides (the engine's and PerDia Science's).
HOST_ENGINE_TARGETS = ENGINE_TARGETS | {"perdia", "perdia_shared", "perdia_science"}


class Refused(Exception):
    """A name or option this tool will not use (exit code 1)."""


def read_cfg(path):
    """Reads 'key = value' lines (# starts a comment) into a dict of strings."""
    cfg = {}
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        if "=" not in line:
            raise Refused(f"{path}:{number}: expected 'key = value'")
        key, value = (part.strip() for part in line.split("=", 1))
        cfg[key] = value
    return cfg


def read_starter(host=False):
    """The starter's folder and its <folder>.cfg as a dict: the game starter's, or with 'host' the host starter's."""
    folder, keys = (HOST_STARTER, HOST_STARTER_KEYS) if host else (STARTER, STARTER_KEYS)
    cfg_path = folder / f"{folder.name}.cfg"
    if not cfg_path.is_file():
        raise Refused(f"{cfg_path}: not found")
    cfg = read_cfg(cfg_path)
    missing = [k for k in keys if not cfg.get(k)]
    if missing:
        raise Refused(f"{cfg_path}: missing {', '.join(missing)}")
    return folder, cfg


def engine_version(root):
    """'0.28' from 'project(PerDiaEngine VERSION 0.28 ...)' in the engine's CMakeLists.txt."""
    text = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"project\s*\(\s*PerDiaEngine\b[^)]*?\bVERSION\s+(\d+)\.(\d+)", text, re.S)
    if not m:
        raise Refused(f"{root}/CMakeLists.txt: no project(PerDiaEngine VERSION x.y)")
    return f"{m.group(1)}.{m.group(2)}"


def engine_tests(root):
    """The engine's own test names: the words of set(PERDIA_ENGINE_TESTS ...) in its CMakeLists.txt.

    Read from the file rather than listed here, so a test added to the engine is
    reserved from that day on with nothing to remember."""
    text = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"^set\s*\(\s*PERDIA_ENGINE_TESTS\b([^)]*)\)", text, re.M)
    if not m:
        raise Refused(f"{root}/CMakeLists.txt: no set(PERDIA_ENGINE_TESTS ...)")
    words = " ".join(line.split("#", 1)[0] for line in m.group(1).splitlines())   # a list may hold comments
    return set(words.split())


def engine_targets(gid, host=False):
    """The CMake targets the engine makes for the game 'gid' besides its program (perdia_add_game),
    and the prefixes of those it makes one of for each test and tool. With 'host': those a host
    project has besides its program (host.cmake and perdia_add_host), and no prefixes."""
    if host:
        return {f"{gid}_core", f"test_{gid}", f"{gid}_shaders", f"{gid}_own_shaders"} | HOST_ENGINE_TARGETS, ()
    return {f"perdia_core_{gid}", f"perdia_assets_{gid}", f"perdia_shaders_{gid}"}, (f"test_{gid}_", f"perdia_{gid}_")


def font_characters():
    """The characters a title may use: the vector font draws every printable ASCII character
    (render/vecfont.h), but the name is written into C strings, so no " or backslash."""
    return {chr(c) for c in range(32, 127)} - {'"', "\\"}


def default_id(name):
    """'My Game 2' -> 'my_game_2': the words, lower case, joined by _."""
    return "_".join(re.findall(r"[a-z0-9]+", name.lower()))


def work_out_names(args):
    """The new game's names, from the options and the defaults derived from --name."""
    name = " ".join(args.name.split())   # one space between words, none at the ends
    gid = args.id or default_id(name)
    return {
        "name": name.upper(),             # GAME_NAME: the logo, in the vector font
        "window": name,                   # GAME_WINDOW_NAME: the window's title
        "id": gid,
        "exe": args.exe or gid,
        "save_org": args.save_org or gid.replace("_", ""),
        "save_app": args.save_app or gid.replace("_", "-"),
    }


def check_exe(new, host=False):
    """Problems with the program's name as a CMake target (the name itself is well formed)."""
    exe = new["exe"].lower()
    exact, prefixes = engine_targets(new["id"], host)
    if exe in RESERVED_TARGETS:
        whose = "CMake keeps the target name for itself"
    elif exe in ENGINE_TARGETS or exe in exact or (prefixes and exe.startswith(prefixes)):
        whose = "the engine's build has, or may make, a target of that name"
    else:
        return []
    hint = f"--exe perdia_{new['id']}" if new["exe"] == new["id"] else "another --exe"
    return [f"exe '{new['exe']}': {whose}, so no program can be called that. Give {hint}"]


def check_names(new, starter_cfg, host=False):
    """A list of problems with the new names (empty when all is well). 'host': a viewer's, which has
    no title screen and no saves (its window's title and readout are written in C strings all the same)."""
    problems = []
    bad = sorted(set(new["name"]) - font_characters())
    if not new["name"].strip():
        problems.append("the name is empty")
    if bad and host:
        problems.append(f"the name: the window's title is written in C strings, which cannot hold "
                        f"{' '.join(repr(c) for c in bad)} here (printable ASCII, without \" or \\)")
    elif bad:
        problems.append(f"the name: the title screen's font cannot draw {' '.join(repr(c) for c in bad)} "
                        "(it has printable ASCII, without \" or \\)")
    if not re.fullmatch(r"[a-z][a-z0-9_]*", new["id"]):
        problems.append(f"id '{new['id']}': lower-case letters, digits and _, starting with a letter "
                        "(give one with --id)")
    elif new["id"] in RESERVED_IDS:
        problems.append(f"id '{new['id']}' is the engine's own (its tests are named {new['id']}.*): choose another")
    elif host and new["id"].startswith("engine_"):
        problems.append(f"id '{new['id']}': the engine's own test programs are test_engine_*, as this host's "
                        f"would be (test_{new['id']}): choose another")
    elif host:
        pass   # a host project builds none of the engine's tests: their names are free
    elif new["id"] in engine_tests(ROOT):
        problems.append(f"id '{new['id']}' is the name of one of the engine's tests (tests/test_{new['id']}.c): the game's "
                        f"own test would be built as test_{new['id']}_{new['id']}, as the engine's is. "
                        "Give another id with --id (the title can stay)")
    if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_-]*", new["exe"]):
        problems.append(f"exe '{new['exe']}': letters, digits, _ and -, starting with a letter")
    else:
        problems += check_exe(new, host)
    if host:
        return problems   # no saves
    for key in ("save_org", "save_app"):
        if not re.fullmatch(r"[a-z0-9][a-z0-9._-]*", new[key]):
            problems.append(f"{key.replace('_', '-')} '{new[key]}': lower-case letters, digits, . _ and -")
    if (new["save_org"], new["save_app"]) == (starter_cfg["save_org"], starter_cfg["save_app"]):
        problems.append("the save folders are the starter's own: give the game its own --save-app")
    return problems


def token_pattern(tokens):
    """One regex that finds any of the tokens as a whole word, the longest first.

    'Whole word' here means not inside a longer run of letters and digits; an _
    may touch a token, so the id is found in test_<id> and in <id>_tick, as it
    should be. Trying the longest first means the exe (perdia_<id>) wins over the
    id inside it."""
    alternatives = "|".join(re.escape(t) for t in sorted(tokens, key=len, reverse=True))
    # The second group: the closing quote and the spaces that line up a
    # comment after a value ("NAME"      /* ... */), kept lined up below.
    return re.compile(r"(?<![A-Za-z0-9])(" + alternatives + r")(?![A-Za-z0-9])(\"? {2,})?")


def renamer(starter_cfg, new, version):
    """A function text -> text that gives a starter's file the new game's names (or a host's: its
    host_starter.cfg has no name and no saves, so only id, exe and window are replaced)."""
    table = {starter_cfg[k]: new[k] for k in ("id", "exe", "name", "window", "save_app") if k in starter_cfg}
    if "save_org" in starter_cfg:
        # The save folder's path, as a comment may write it out ("<org>/<app>").
        table[starter_cfg["save_org"] + "/" + starter_cfg["save_app"]] = new["save_org"] + "/" + new["save_app"]
    pattern = token_pattern(table)
    # The organisation is often shared by many games, so it is replaced only
    # where it is the save folder: GAME_SAVE_ORG's value. (A host has none: a pattern that never matches.)
    org = re.compile(r'(GAME_SAVE_ORG\s+")' + re.escape(starter_cfg.get("save_org", "\0")) + r'"( {2,})?')
    needs = re.compile(r"(set\(\s*PERDIA_(?:GAME|HOST)_NEEDS_ENGINE\s+)[0-9.]+")

    def replace(m):
        old, new_text, pad = m.group(1), table[m.group(1)], m.group(2)
        if pad:   # the same column for what follows: as many fewer spaces as the name grew, at least one
            quote = pad[0] if pad[0] == '"' else ""
            pad = quote + " " * max(1, len(pad) - len(quote) + len(old) - len(new_text))
        return new_text + (pad or "")

    def rename(text):
        text = pattern.sub(replace, text)
        grow = len(new["save_org"]) - len(starter_cfg.get("save_org", ""))
        text = org.sub(lambda m: m.group(1) + new["save_org"] + '"'
                       + (" " * max(1, len(m.group(2)) - grow) if m.group(2) else ""), text)
        return needs.sub(lambda m: m.group(1) + version, text)
    return rename


def plan_starter(folder, rename):
    """The starter's files as {relative path in the new repository: (bytes, source path)}."""
    files = {}
    for src in sorted(folder.rglob("*")):
        rel = src.relative_to(folder)
        if not src.is_file() or rel.as_posix() == f"{folder.name}.cfg" or "__pycache__" in rel.parts:
            continue
        data = src.read_bytes()
        try:
            data = rename(data.decode("utf-8")).encode("utf-8")
        except UnicodeDecodeError:
            pass   # a picture or other binary file: copied as it is
        files[pathlib.PurePosixPath(rename(rel.as_posix()))] = (data, src)
    return files


def template_sources(host=False):
    """{the template's path under its folder: its file}: tools/new_game/'s (not host/), and with 'host'
    tools/new_game/host/'s over them, each in the place of the game's of the same name."""
    sources = {src.relative_to(TEMPLATES).as_posix(): src for src in sorted(TEMPLATES.rglob("*.in"))
               if HOST_TEMPLATES not in src.parents}
    if host:
        sources.update({src.relative_to(HOST_TEMPLATES).as_posix(): src for src in sorted(HOST_TEMPLATES.rglob("*.in"))})
    return sources


def plan_templates(values, host=False):
    """The repository's own files from tools/new_game/*.in (template_sources), @PLACEHOLDERS@ filled."""
    files = {}
    for name, src in sorted(template_sources(host).items()):
        rel = name[:-len(".in")]
        if rel == "gitignore":
            rel = ".gitignore"   # kept without its dot in tools/, so it does not act on the engine
        elif rel == "mcp.json":
            rel = ".mcp.json"    # likewise: the engine's own .mcp.json is at its top
        elif rel.startswith("claude/"):
            rel = "." + rel      # .claude/agents/...: the same, so the engine's own agents stay its own
        text = re.sub(r"@([A-Z_]+)@", lambda m: values.get(m.group(1), m.group(0)), src.read_text(encoding="utf-8"))
        left = sorted(set(re.findall(r"@[A-Z_]+@", text)))
        if left:
            raise Refused(f"{src}: no value for {' '.join(left)} (a fault in the template)")
        files[pathlib.PurePosixPath(rel)] = (text.encode("utf-8"), None)
    return files


def engine_paths(dest, engine, folder="perdia-engine"):
    """How the new CMakeLists.txt finds the engine (or another repository beside it, 'folder'), and how
    the documents name its folder."""
    beside = (dest.parent / folder).resolve()
    if engine is None or engine.resolve() == beside:
        return "${CMAKE_CURRENT_SOURCE_DIR}/../" + folder, "../" + folder
    rel = os.path.relpath(engine.resolve(), dest)
    if rel.count("..") <= 3:   # near: kept relative, so the two folders can move together
        return "${CMAKE_CURRENT_SOURCE_DIR}/" + rel, rel
    return engine.resolve().as_posix(), engine.resolve().as_posix()


SCIENCE_FOLDER = "perdia-science"   # PerDia Science's repository, as it is named beside the engine


def science_version(folder):
    """'0.4' from 'project(perdia_science VERSION 0.4 ...)' in PerDia Science's CMakeLists.txt, or None."""
    try:
        text = (folder / "CMakeLists.txt").read_text(encoding="utf-8")
    except OSError:
        return None
    m = re.search(r"project\s*\(\s*perdia_science\b[^)]*?\bVERSION\s+(\d+)\.(\d+)", text, re.S)
    return f"{m.group(1)}.{m.group(2)}" if m else None


def find_science(given, dest):
    """PerDia Science's folder and version for --science: 'given' ("" for none named: beside the new
    folder, then beside the engine). Refused when none is found."""
    places = [pathlib.Path(given)] if given else [dest.parent / SCIENCE_FOLDER, ROOT.parent / SCIENCE_FOLDER]
    for place in places:
        version = science_version(place)
        if version is not None:
            return place.resolve(), version
    raise Refused("--science: no PerDia Science (a CMakeLists.txt with project(perdia_science VERSION x.y)) at "
                  + " or ".join(str(p) for p in places) + "; name its folder: --science PATH")


def science_game_cmake(science, dest):
    """The lines --science adds to a GAME's game.cmake: PerDia Science's folder (a cache entry, so
    -DPERDIA_SCIENCE_DIR= names another), built with the game and linked into it (the engine's
    PERDIA_GAME_LIBRARY_DIRS, PERDIA_GAME_LIBRARIES and PERDIA_GAME_LIBRARY_NEEDS)."""
    folder, version = science
    cmake_dir, doc_dir = engine_paths(dest, folder, SCIENCE_FOLDER)
    cmake_dir = cmake_dir.replace("${CMAKE_CURRENT_SOURCE_DIR}", "${PERDIA_GAME_DIR}")   # game.cmake: the game's folder
    return f"""

# PerDia Science: tested models of nature (time scales, frames, orbits, the
# Sun, the Moon and the planets...), in pure C. The engine draws; the science
# library computes. It lives in its own repository, expected at {doc_dir}
# (or named with -DPERDIA_SCIENCE_DIR=). The engine builds it with this game
# and links it into the game's program and its tests, so the code includes
# "science/<name>.h". Its own tests are not built here (PERDIA_SCIENCE_TESTS
# stays OFF): they are run in its repository. An older version than the one
# in PERDIA_GAME_LIBRARY_NEEDS stops the configure.
set(PERDIA_SCIENCE_DIR "{cmake_dir}" CACHE PATH "The folder of PerDia Science")
set(PERDIA_GAME_LIBRARY_DIRS "${{PERDIA_SCIENCE_DIR}}")
set(PERDIA_GAME_LIBRARIES perdia_science)
set(PERDIA_GAME_LIBRARY_NEEDS "${{PERDIA_SCIENCE_DIR}}" {version})
"""


def science_values(science, new, dest, host):
    """The @SCIENCE@ placeholders of a HOST (a game's go to game.cmake: science_game_cmake): the CMake that
    adds PerDia Science and the line of CLAUDE.md that says so, or nothing at all when 'science' is None
    (the files then read as they did before --science)."""
    if science is None:
        return {"SCIENCE": "", "SCIENCE_CLAUDE": ""}
    folder, version = science
    cmake_dir, doc_dir = engine_paths(dest, folder, SCIENCE_FOLDER)
    block = f"""

# PerDia Science: tested models of nature (time scales, frames, orbits, the
# Sun, the Moon and the planets...), in pure C. The engine draws; the science
# library computes. It lives in its own repository, expected at {doc_dir}
# (or named with -DPERDIA_SCIENCE_DIR=), and is linked PUBLIC into the host's
# library of its code (host.cmake), so the program and its tests can include
# "science/<name>.h". Its own tests are not built here (PERDIA_SCIENCE_TESTS
# stays OFF): they are run in its repository. An older version than
# PERDIA_SCIENCE_NEEDED is refused.
set(PERDIA_SCIENCE_DIR "{cmake_dir}" CACHE PATH "The folder of PerDia Science")
set(PERDIA_SCIENCE_NEEDED {version})
if(NOT EXISTS "${{PERDIA_SCIENCE_DIR}}/CMakeLists.txt")
    message(FATAL_ERROR "PerDia Science was not found at ${{PERDIA_SCIENCE_DIR}}. Put it beside this folder, or pass -DPERDIA_SCIENCE_DIR=/path/to/perdia-science.")
endif()
add_subdirectory("${{PERDIA_SCIENCE_DIR}}" perdia-science)
get_directory_property(perdia_science_version DIRECTORY "${{PERDIA_SCIENCE_DIR}}" DEFINITION PROJECT_VERSION)
if(NOT perdia_science_version OR perdia_science_version VERSION_LESS PERDIA_SCIENCE_NEEDED)
    message(FATAL_ERROR "{new['window']} needs PerDia Science ${{PERDIA_SCIENCE_NEEDED}} or later; ${{PERDIA_SCIENCE_DIR}} is ${{perdia_science_version}}.")
endif()
message(STATUS "PerDia Science ${{perdia_science_version}} at ${{PERDIA_SCIENCE_DIR}}")
target_link_libraries({new['id']}_core PUBLIC perdia_science)"""
    adds = (f"`CMakeLists.txt` adds it and refuses a version older than `PERDIA_SCIENCE_NEEDED` (now {version})." if host else
            f"`game.cmake` names it (`PERDIA_GAME_LIBRARY_DIRS`, `PERDIA_GAME_LIBRARIES`) and refuses a version older than "
            f"`PERDIA_GAME_LIBRARY_NEEDS` (now {version}).")
    claude = (f"\n\n**PerDia Science** (`{doc_dir}`, its own repository: tested models of nature in pure C, no "
              f"drawing) is linked in: the code and its tests include `\"science/<name>.h\"`. {adds} A model of nature another "
              "project could use goes into PerDia Science, as engine work goes into the engine: logged in "
              "`ENGINE_CANDIDATES.md` first, then added there under that repository's rules.")
    return {"SCIENCE": block, "SCIENCE_CLAUDE": claude}


def template_values(new, version, engine_cmake, engine_doc):
    """The values of the templates' @PLACEHOLDERS@ (science_values adds the @SCIENCE@ ones)."""
    return {
        "NAME": new["window"],                 # the title as written ("My Game")
        "NAME_UPPER": new["name"],             # GAME_NAME ("MY GAME")
        "NAME_SPACED": " &nbsp; ".join(" ".join(word) for word in new["name"].split()),   # the README's title
        "PROJECT": "".join(w.capitalize() for w in new["id"].split("_") if w),        # CMake's project name
        "ID": new["id"],
        "EXE": new["exe"],
        "SAVE_ORG": new["save_org"],
        "SAVE_APP": new["save_app"],
        "ENGINE_VERSION": version,
        "DATE": datetime.date.today().isoformat(),
        "ENGINE_PATH": engine_cmake,                 # PERDIA_ENGINE_DIR's default, a CMake expression
        "ENGINE_DIR": engine_doc,                    # the engine's folder as the documents name it
    }


SAVE_DEFINE = re.compile(r'#define\s+(GAME_SAVE_ORG|GAME_SAVE_APP)\s+"([^"]*)"')


def save_names_of(info_path):
    """(org, app) from a game's game/game_info.h, or None if it names no pair."""
    try:
        found = dict(SAVE_DEFINE.findall(info_path.read_text(encoding="utf-8", errors="replace")))
    except OSError:
        return None
    if "GAME_SAVE_ORG" not in found or "GAME_SAVE_APP" not in found:
        return None
    return found["GAME_SAVE_ORG"], found["GAME_SAVE_APP"]


def pref_folders(org, app):
    """Where SDL_GetPrefPath(org, app) puts a game's saves on this machine (what may exist).

    Linux and the BSDs: $XDG_DATA_HOME/<org>/<app>, else ~/.local/share/<org>/<app>;
    Windows: %APPDATA%\\<org>\\<app>; macOS: ~/Library/Application Support/<org>/<app>.
    Each is only looked at, never made."""
    folders = []
    xdg = os.environ.get("XDG_DATA_HOME")
    folders.append(pathlib.Path(xdg) if xdg else pathlib.Path.home() / ".local" / "share")
    if os.environ.get("APPDATA"):
        folders.append(pathlib.Path(os.environ["APPDATA"]))
    if sys.platform == "darwin":
        folders.append(pathlib.Path.home() / "Library" / "Application Support")
    return [base / org / app for base in folders]


def save_name_clashes(new, dest, engine):
    """Warnings for other games on this machine that use the new game's save names.

    Cheap on purpose: it reads the game/game_info.h of each folder beside the new
    one, beside the engine and inside it (its examples and starter), and looks
    whether the save folder exists already. A game elsewhere on the disk is not
    found; the warning is a help, not a guarantee."""
    pair = (new["save_org"], new["save_app"])
    places = {dest.parent, ROOT, ROOT.parent}
    if engine is not None:
        places |= {engine.resolve(), engine.resolve().parent}
    warnings = []
    seen = set()
    for place in sorted(places):
        for info in sorted(place.glob("*/game/game_info.h")):
            game = info.parent.parent.resolve()
            if game == dest or game in seen:
                continue
            seen.add(game)
            if save_names_of(info) == pair:
                warnings.append(f"{game} already saves in {pair[0]}/{pair[1]}: the two games would share "
                                "settings, scores and unlocks (give this one its own --save-org / --save-app)")
    for folder in pref_folders(*pair):
        if folder.is_dir():
            warnings.append(f"the save folder {folder} exists already: a game has saved there "
                            "(if it is not this one, give this one its own --save-org / --save-app)")
    return warnings


def write_all(dest, files):
    """Writes every planned file; "x" mode refuses to replace a file, even one made meanwhile."""
    for rel, (data, src) in sorted(files.items()):
        path = dest / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        with open(path, "xb") as out:
            out.write(data)
        if src is not None:
            os.chmod(path, src.stat().st_mode & 0o777)   # keeps a script runnable


def git_init(dest):
    """git init -b main, unless dest is already inside a git repository. Returns what was done."""
    try:
        inside = subprocess.run(["git", "-C", str(dest), "rev-parse", "--show-toplevel"],
                                capture_output=True, text=True, check=False)
    except FileNotFoundError:
        return "git was not found: no repository made (run git init -b main later)"
    if inside.returncode == 0:
        return f"already inside the git repository {inside.stdout.strip()}: no git init"
    subprocess.run(["git", "-C", str(dest), "init", "-q", "-b", "main"], check=True)
    return "git init -b main (nothing added or committed)"


def next_steps(dest, new, engine_doc, engine_flag, git_note, host=False):
    """Prints the commands and documents to start with, with this project's own names."""
    run = f"./build/{new['id']}/{new['exe']}" if host else f"./build/engine/{new['id']}/{new['exe']}"
    then = ("""Then start Claude Code in that folder (or read CLAUDE.md yourself) and say what the viewer
is to show: what is seen, what moves, what the person can do. DESIGN.md is written first;
{0}/docs/MAKING_A_GAME.md is the guide (its part on hosts), and {0}/src/core/host.h
the runtime.""" if host else """Then start Claude Code in that folder (or read CLAUDE.md yourself) and say what the game
is to be: what the player does, what makes it hard. DESIGN.md is written first;
{0}/docs/MAKING_A_GAME.md is the guide.""").format(engine_doc)
    print(f"""
Made {new['window']} ({new['id']}) in {dest}
{git_note}

Next steps:
  cd {dest}
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug{engine_flag}   # or: cmake --preset debug
  cmake --build build
  {run}                # Esc quits; a Debug build has ASan and UBSan
  ctest --test-dir build --output-on-failure

{then}""")


def make(args):
    """Plans, checks, writes. Returns the exit code."""
    host = args.host
    folder, cfg = read_starter(host)
    new = work_out_names(args)
    problems = check_names(new, cfg, host)
    if host and (args.save_org or args.save_app):
        problems.append("--save-org and --save-app: a host saves nothing (they are a game's)")
    if args.engine is not None and not (args.engine / "CMakeLists.txt").is_file():
        problems.append(f"--engine {args.engine}: no engine there (no CMakeLists.txt)")
    if problems:
        raise Refused("refused:\n  " + "\n  ".join(problems))
    dest = pathlib.Path(args.dir).resolve() if args.dir else (ROOT.parent / new["id"].replace("_", "-")).resolve()
    if dest.exists() and not dest.is_dir():
        raise Refused(f"{dest} is a file, not a folder")
    science = find_science(args.science, dest) if args.science is not None else None
    version = engine_version(ROOT)
    engine_cmake, engine_doc = engine_paths(dest, args.engine)
    files = plan_starter(folder, renamer(cfg, new, version))
    values = template_values(new, version, engine_cmake, engine_doc)
    values.update(science_values(science, new, dest, host))
    if not host:
        values["SCIENCE"] = ""   # a game's PerDia Science is in game.cmake, not in CMakeLists.txt
    files.update(plan_templates(values, host))
    if science is not None and not host:
        key = pathlib.PurePosixPath("game.cmake")
        files[key] = (files[key][0] + science_game_cmake(science, dest).encode("utf-8"), files[key][1])

    # The one check before anything is written: no planned file may exist.
    existing = [rel for rel in sorted(files) if os.path.lexists(dest / rel)]
    if existing:
        print(f"new_game.py: {len(existing)} of the files it would write already exist in {dest}; "
              "nothing was written:", file=sys.stderr)
        for rel in existing:
            print(f"  {rel}", file=sys.stderr)
        return 2

    warnings = []
    if dest == ROOT or ROOT in dest.parents:
        warnings.append(f"this folder is inside the engine's: a {'viewer' if host else 'game'} is meant to be its "
                        "own repository beside it")
    if args.engine is not None and engine_version(args.engine) != version:
        warnings.append(f"--engine is PerDia Engine {engine_version(args.engine)}; the starter is from {version}")
    if not host:
        warnings += save_name_clashes(new, dest, args.engine)
    write_all(dest, files)
    git_note = "no git init (--no-git)" if args.no_git else git_init(dest)
    engine_flag = ""
    if args.engine is None and (dest.parent / "perdia-engine").resolve() != ROOT:
        engine_flag = f" -DPERDIA_ENGINE_DIR={ROOT}"   # this engine is not beside the new folder
    next_steps(dest, new, engine_doc, engine_flag, git_note, host)
    for w in warnings:
        print(f"warning: {w}")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Makes a new game repository from PerDia Engine's starter, or with --host a viewer's from its "
                    "host starter.",
        epilog="The full usage is this file's opening comment (tools/new_game.py).")
    parser.add_argument("name", help='the game\'s (or viewer\'s) title, e.g. "My Game"')
    parser.add_argument("--dir", help="the new repository's folder (default: ../<id with - for _> beside the engine)")
    parser.add_argument("--id", help="short id: a-z, 0-9, _ (default: from the name)")
    parser.add_argument("--exe", help="the program's name (default: the id)")
    parser.add_argument("--save-org", help="the saves' first folder (default: the id without _; not with --host)")
    parser.add_argument("--save-app", help="the saves' second folder (default: the id with - for _; not with --host)")
    parser.add_argument("--engine", type=pathlib.Path, help="the engine's folder, if not ../perdia-engine beside the new one")
    parser.add_argument("--no-git", action="store_true", help="do not git init")
    parser.add_argument("--host", action="store_true", help="a viewer from the host starter, not a game")
    parser.add_argument("--science", nargs="?", const="", metavar="PATH",
                        help="link PerDia Science (default PATH: ../perdia-science beside the new folder, then the engine)")
    args = parser.parse_args(argv)
    try:
        return make(args)
    except Refused as e:
        print(f"new_game.py: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
