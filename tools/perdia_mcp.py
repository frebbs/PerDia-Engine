#!/usr/bin/env python3
"""tools/perdia_mcp.py: the engine's tools for an agent, as a Model Context Protocol server over stdio.

An agent's client (Claude Code and the like) starts this server and calls its tools in place of builds,
environment variables and file reads. Every tool runs the SAME command line a person could type (a build,
tools/check.sh, the game's program in its headless or hidden modes, tools/budget.py, the picture check)
and its answer starts with that line, so nothing an agent does is hidden from a person.

STARTING IT. A session started in the engine's repository finds it in .mcp.json:

    {"mcpServers": {"perdia": {"command": "python3", "args": ["tools/perdia_mcp.py"]}}}

and a game made by tools/new_game.py has the same file pointing at the engine beside it
(../perdia-engine/tools/perdia_mcp.py --root .). By hand (it then waits for JSON-RPC on stdin):

    python3 tools/perdia_mcp.py [--root REPOSITORY]      # default: the current folder
    python3 tests/check_mcp_server.py call list '{"what": "programs"}'   # one call through the test client

The repository is the engine's or a game's (how each is read: perdia_mcp_server/project.py). Python 3 with
the standard library only: nothing to install. The protocol (perdia_mcp_server/protocol.py) is the
2026-07-28 revision and the legacy ones (2025-11-25 back to 2024-11-05) through "initialize".

THE TOOLS (each with an example call and the start of its answer):

  build          {"build": "build"}
                 $ cmake --build /…/build -j 8 / exit 0: … / build: ok, 3 steps, 0 warnings, 2.1 s
  test           {"tier": "quick"} or {"pattern": "engine.words"}
                 $ /…/tools/check.sh /…/build quick -j 8 -R engine.words / check: 1 tests, 0 failed, …
  list           {"what": "programs" | "labs" | "playtest" | "scenes" | "budgets" | "pictures" | "tests", "program": "halls"}
  snapshot       {"program": "labs", "lab": "materials", "at_seconds": [2]}
                 $ cd /…/build/labs && PERDIA_HIDDEN=1 PERDIA_LAB=materials … /…/perdia_labs / exit 0: done
                 picture build/mcp/snapshot-…/shot_2.png (480 x 270, shrunk from 960 x 540)  [the picture]
  dump           {"program": "halls", "at": [600, 1200], "match": "walkers.items[3]"}
                 PRINT 88d4f098ca58b510 after 1200 ticks, seed 2027 / files … / the matching lines of world-1200.txt
  why            {"program": "halls", "rule": "mind", "who": 3, "tick": 1200}
                 WHY tick 694 walker 3 mind: WALKER3_DEAD because KILLED (damage 25, health -15)
  dump_diff      {"a": "build/mcp/dump-1/world-600.txt", "b": "build/mcp/dump-1/world-1200.txt"}
                 message_age: 5.00001001 -> 3.63333058 / … / # 88 differences
  playtest       {"program": "halls", "goal": "exit", "agent": "seeker", "seeds": 1, "seconds": 60}
                 the summary, each run's report, the tapes
  replay         {"tape": "build/mcp/playtest-…/exit-seeker-1.tape"}
                 exit 0: the same World / replay 2400 ticks, print …
  picture_check  {"program": "labs", "views": ["hello"]}
                 which views changed and by how many tiles, the difference pictures
  budget_check   {"scenes": ["lab_hello"]}
                 which parts cross their budgets, by how much

WHAT IT KEEPS TO: no shell (a list of words, each name checked against what exists: programs from the
build's CMakeCache.txt and game.cmake files, labs from their LAB_DEFINE lines, scenes from app_dev.c, a
playtest's names from the program's own --playtest --list); paths inside the repository or its build folder
only; everything written under <build>/mcp/; every run with a time limit (its whole process group killed at
the end of it, or when the client cancels the call), hidden (PERDIA_HIDDEN=1), silent
(SDL_AUDIO_DRIVER=dummy), with none of the caller's PERDIA_ variables. One GPU run at a time. NO TOOL
APPROVES A PICTURE OR RECORDS A BUDGET: those are a person's steps, and the answers say how to take them.
"""
import argparse
import pathlib
import re
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

from perdia_mcp_server import project as project_mod  # noqa: E402
from perdia_mcp_server import tools_build, tools_look, tools_world  # noqa: E402
from perdia_mcp_server.protocol import Server  # noqa: E402

INSTRUCTIONS = (
    "Tools for PerDia Engine and the games built on it. Each runs the command a person would and starts its answer "
    "with that command line. Start with list (what=programs, then labs, playtest or scenes). build and test use "
    "tools/check.sh's quiet answers; dump, why, dump_diff, playtest and replay run the game headless; snapshot makes "
    "pictures from a hidden run. Files go under <build>/mcp/. Approving pictures and recording budgets are a person's "
    "steps: no tool does them.")


def engine_version(engine):
    try:
        m = re.search(r"project\(\s*\w+\s+VERSION\s+([0-9.]+)", (engine / "CMakeLists.txt").read_text(encoding="utf-8"))
        return m.group(1) if m else "unknown"
    except OSError:
        return "unknown"


def make_server(root, out=None, log=None):
    project = project_mod.Project(root)
    tools = tools_build.make_tools(project) + tools_world.make_tools(project) + tools_look.make_tools(project)
    info = {"name": "perdia-engine", "title": "PerDia Engine tools", "version": engine_version(project.engine)}
    return Server(tools, info, INSTRUCTIONS, out=out, log=log)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", default=".", help="the repository worked on: the engine's or a game's (default: here)")
    args = parser.parse_args(argv)
    root = pathlib.Path(args.root)
    if not (root / "CMakeLists.txt").is_file():
        sys.exit(f"perdia_mcp: {root.resolve()} is not a repository with a CMakeLists.txt (--root names it)")
    make_server(root).serve()


if __name__ == "__main__":
    main()
