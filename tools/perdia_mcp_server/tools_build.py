"""perdia_mcp_server/tools_build.py: the tools build, test and list.

build  configures a build folder when it is not yet (or when asked: games, configuration, test tier) and
       builds it with cmake --build; answers with the warnings and errors (the first 30 lines), one line
       of how it went, and the path of the whole log. Ninja's [n/m] lines become progress notifications.
test   runs tools/check.sh (the quiet check a person runs: build, then ctest, the failing tests' first
       lines and one summary line), with the tier (quick skips the tests labelled slow) and a -R pattern.
list   what there is to ask for: the programs of a build, the labs, a program's playtest levels, goals
       and agents, the scenes and views, the budget scenes, the approved pictures, the tests.
"""
import os
import re
import shutil
import sys
import time

from .common import (BUILD, MAX_LINES, PROGRAM, TIMEOUT, head, matching, refused, schema, tail, text, timeout_of,
                     trim)
from .project import Refused, read_cache, word
from .protocol import Tool
from .run import run

PROBLEM = re.compile(r"warning:|error:|FAILED:|CMake Error|CMake Warning")
STEP = re.compile(r"^\[(\d+)/(\d+)\]")


def jobs_of(args):
    return str(min(int(args.get("jobs", 8)), os.cpu_count() or 8))


def make_tools(project):
    def log_path(build, what):
        return str(build / "mcp" / "logs" / f"{what}-{time.strftime('%Y-%m-%d-%H%M%S')}.txt")

    def configure_argv(build, args):
        cmake = shutil.which("cmake") or "cmake"
        argv = [cmake, "-S", str(project.root), "-B", str(build)]
        if not project.configured(build) and shutil.which("ninja"):
            argv += ["-G", "Ninja"]
        argv.append(f"-DCMAKE_BUILD_TYPE={args.get('config', read_cache(build).get('CMAKE_BUILD_TYPE') or 'Debug')}")
        if args.get("games"):
            if not project.is_engine:
                raise Refused("a game's repository builds its own game only (its CMakeLists.txt sets PERDIA_GAMES)")
            for g in args["games"]:
                if not (project.root / word(g, "games") / "game.cmake").is_file():
                    raise Refused(f"games: {g} is not a game folder of the repository (no {g}/game.cmake)")
            argv.append("-DPERDIA_GAMES=" + ";".join(args["games"]))
        if args.get("tests"):
            argv.append(f"-DPERDIA_TESTS={args['tests']}")
        return argv

    def build_tool(job, args):
        try:
            build = project.build(args.get("build"))
            target = word(args["target"], "target") if args.get("target") else None
            wants_configure = args.get("configure") or any(k in args for k in ("games", "config", "tests"))
            cfg_argv = configure_argv(build, args) if wants_configure or not project.configured(build) else None
        except Refused as e:
            return refused("build", e)
        limit = timeout_of(args, 1800, 3600)
        answer, start = [], time.monotonic()
        if cfg_argv:
            res = run(job, cfg_argv, project.root, limit, log=log_path(build, "configure"))
            answer.append(head(project, res))
            if not res.ok:
                answer.append(trim(matching(res.out, "CMake Error") or tail(res.out, 20), 30))
                return [text("\n".join(answer))], True
        argv = [shutil.which("cmake") or "cmake", "--build", str(build), "-j", jobs_of(args)]
        if target:
            argv += ["--target", target]

        def on_line(line):
            m = STEP.match(line)
            if m and job.progress:
                job.progress(int(m.group(1)), int(m.group(2)), line[:120])

        left = max(1, limit - int(time.monotonic() - start))
        res = run(job, argv, project.root, left, log=log_path(build, "build"), on_line=on_line)
        answer.append(head(project, res))
        problems = [line for line in res.out.splitlines() if PROBLEM.search(line)]
        warnings = sum(1 for line in problems if "warning:" in line)
        if problems:
            answer.append(trim("\n".join(problems), 30, project.shown(res.log)))
        elif not res.ok:
            answer.append(tail(res.out, 10))
        steps = [STEP.match(line) for line in res.out.splitlines()]
        done = sum(1 for m in steps if m)
        answer.append(f"build: {'ok' if res.ok else 'FAILED'}, {done} steps, {warnings} warnings, "
                      f"{time.monotonic() - start:.1f} s")
        answer.append(project.engine_warning(build).rstrip())
        return [text("\n".join(a for a in answer if a))], not res.ok

    def test_tool(job, args):
        try:
            build = project.build(args.get("build"))
            if not project.configured(build):
                raise Refused(f"{project.shown(build)} is not configured (the build tool configures it)")
        except Refused as e:
            return refused("test", e)
        argv = [str(project.engine / "tools" / "check.sh"), str(build), args.get("tier", "quick"), "-j", jobs_of(args)]
        for flag, key in (("-R", "pattern"), ("-E", "exclude"), ("-L", "label")):
            if args.get(key):
                if "\n" in args[key] or len(args[key]) > 200:
                    return refused("test", f"{key} is one line of at most 200 characters")
                argv += [flag, args[key]]
        res = run(job, argv, project.root, timeout_of(args, 1800, 3600), log=log_path(build, "test"))
        summary = [line for line in res.out.splitlines() if line.startswith("check:")]
        body = "\n".join(line for line in res.out.splitlines() if not line.startswith("check:"))
        answer = [head(project, res, {0: "the build worked and no test failed", 1: "a build error or a failed test",
                                      2: "not a configured build folder"})]
        answer += summary
        if body.strip():
            answer.append(trim(body, int(args.get("max_lines", 80)), project.shown(res.log)))
        return [text("\n".join(answer))], not res.ok

    def list_tool(job, args):
        what = args.get("what", "programs")
        try:
            build = project.build(args.get("build"))
            if what == "programs":
                return [text(list_programs(build))], False
            if what == "tests":
                res = run(job, [shutil.which("ctest") or "ctest", "--test-dir", str(build), "-N"]
                          + (["-R", args["pattern"]] if args.get("pattern") else []), project.root, 60)
                names = [m.group(1) for m in re.finditer(r"Test +#\d+: (\S+)", res.out)]
                return [text(head(project, res) + "\n" + trim("\n".join(names), int(args.get("max_lines", 400))))], not res.ok
            if what == "budgets":
                res = run(job, [sys.executable, str(project.engine / "tools" / "budget.py"), "list"] + budget_file(), project.root, 60)
                return [text(head(project, res) + "\n" + trim(res.out, int(args.get("max_lines", 200))))], not res.ok
            if what == "scenes":
                return [text(list_scenes(build, args))], False
            program = project.program(build, args.get("program"))
            if what == "labs":
                labs = project.labs(program)
                if not labs:
                    return [text(f"{program.id} has no labs (labs live in the labs program: program=labs)")], False
                group = args.get("group")
                rows = [f"{n:<16} {g:<10} {t} — {line.lower()}" for n, t, line, g in labs if not group or g == group]
                return [text(f"{len(rows)} labs of {program.id} (name, group, title — what it shows), from the LAB_DEFINE "
                             f"lines of {project.shown(program.folder / 'game')}/lab_*.c; snapshot: lab=<name>\n"
                             + trim("\n".join(rows), int(args.get("max_lines", 200))))], False
            if what == "playtest":
                lists = project.playtest_list(program, lambda a, c: run(job, a, c, 60))
                return [text(f"$ cd {program.dir} && {program.path} --playtest --list\n" + lists["text"].rstrip())], not lists["ok"]
            if what == "pictures":
                return [text(list_pictures(program))], False
        except Refused as e:
            return refused("list", e)
        return refused("list", f"nothing to list as {what!r}")

    def budget_file():
        own = project.root / "tools" / "budgets.cfg"
        return ["--file", str(own)] if not project.is_engine and own.is_file() else []

    def list_programs(build):
        progs = project.programs(build)
        if not progs:
            return f"{project.shown(build)} is not a configured build folder of games: the build tool configures it"
        rows = [f"{'id':<16} {'built':<6} file"]
        for p in progs:
            rows.append(f"{p.id:<16} {'yes' if p.built() else 'no':<6} {project.shown(p.path)}")
        kind = "the engine's repository" if project.is_engine else f"a game's repository (engine {project.engine})"
        return f"{kind}, build folder {project.shown(build)}:\n" + "\n".join(rows)

    def list_scenes(build, args):
        lines = ["scene (PERDIA_SCENE, the engine's, from src/core/app_dev.c): " + ", ".join(project.scenes()),
                 "view (PERDIA_VIEW=<word>): a camera a game offers by name (core/snap.h, snap_view_is)",
                 "hud (PERDIA_SNAP_HUD): none (the world alone), show, ui, all"]
        try:
            program = project.program(build, args.get("program"))
        except Refused:
            return "\n".join(lines)
        own = project.game_vars(program)
        if own:
            lines.append(f"{program.id}'s own variables, as its code documents them (snapshot: env):")
            lines += [f"  {k}: {', '.join(v)}" for k, v in sorted(own.items())]
        return "\n".join(lines)

    def list_pictures(program):
        cfg, approved = pictures_of(program)
        if cfg is None:
            return f"{program.id} checks no pictures (no PERDIA_GAME_PICTURES in its game.cmake)"
        lines = [f"views of {program.id} ({project.shown(cfg)}; approved in {project.shown(approved)}):"]
        backends = sorted(p.name for p in approved.iterdir() if p.is_dir()) if approved.is_dir() else []
        for name, rest in views_of(cfg):
            have = [b for b in backends if (approved / b / f"{name}.png").is_file()]
            lines.append(f"  {name:<12} {rest}   approved: {', '.join(have) or 'none'}")
        return "\n".join(lines)

    tools = [
        Tool("build", "Build", "Configure (when needed or asked) and build a build folder with CMake and Ninja. Answers "
             "with the command lines, the warnings and errors (at most 30 lines), one summary line and the log's path. "
             "Example: {\"build\": \"build\"} -> \"build: ok, 12 steps, 0 warnings, 41.2 s\".",
             schema({"build": BUILD, "target": {"type": "string", "description": "one CMake target (default: all)"},
                     "configure": {"type": "boolean", "description": "configure again before building"},
                     "games": {"type": "array", "items": {"type": "string"}, "maxItems": 16,
                               "description": "game folders to build (the engine's repository: halls, labs, starter)"},
                     "config": {"type": "string", "enum": ["Debug", "Release", "RelWithDebInfo"]},
                     "tests": {"type": "string", "enum": ["game", "engine", "full"], "description": "PERDIA_TESTS"},
                     "jobs": {"type": "integer", "minimum": 1, "maximum": 64, "description": "parallel jobs (8)"},
                     "timeout_s": TIMEOUT}), build_tool),
        Tool("test", "Test", "Build, then run the tests with tools/check.sh: the quick tier (no test labelled slow) or the "
             "full one, or the tests a -R pattern names. Answers with the one summary line and only the failing tests' "
             "first lines; the whole log stays in a file. Example: {\"pattern\": \"engine.words\"} -> \"check: 1 tests, 0 "
             "failed, build 0.4s, tests 0.2s\".",
             schema({"build": BUILD, "tier": {"type": "string", "enum": ["quick", "full"]},
                     "pattern": {"type": "string", "description": "ctest -R: the tests whose names match"},
                     "exclude": {"type": "string", "description": "ctest -E"},
                     "label": {"type": "string", "description": "ctest -L"},
                     "jobs": {"type": "integer", "minimum": 1, "maximum": 64, "description": "tests at once (8)"},
                     "max_lines": MAX_LINES, "timeout_s": TIMEOUT}), test_tool),
        Tool("list", "List", "What there is to ask for. what=programs (the build's games), labs (the labs program's labs, "
             "by group), playtest (a program's levels, goals and agents), scenes (scenes, views and a game's own "
             "variables), budgets (the budget scenes), pictures (the views checked against approved pictures), tests "
             "(ctest's names). Example: {\"what\": \"playtest\", \"program\": \"halls\"}.",
             schema({"what": {"type": "string", "enum": ["programs", "labs", "playtest", "scenes", "budgets", "pictures",
                                                         "tests"]},
                     "build": BUILD, "program": PROGRAM, "group": {"type": "string", "description": "labs of one group"},
                     "pattern": {"type": "string", "description": "tests: ctest -R"}, "max_lines": MAX_LINES}),
             list_tool),
    ]
    return tools


def pictures_of(program):
    """(the views file, the approved folder) a game's game.cmake names, or (None, None)."""
    text_ = (program.folder / "game.cmake").read_text(encoding="utf-8", errors="replace")
    cfg = re.search(r"set\(\s*PERDIA_GAME_PICTURES\s+(\S+)\s*\)", text_)
    if not cfg:
        return None, None
    approved = re.search(r"set\(\s*PERDIA_GAME_APPROVED\s+(\S+)\s*\)", text_)
    folder = program.folder / (approved.group(1) if approved else "approved")
    return program.folder / cfg.group(1), folder.resolve()


def views_of(cfg):
    """[(name, the rest of its line)] of a views file (tests/picture_run.c's format)."""
    views = []
    for line in cfg.read_text(encoding="utf-8", errors="replace").splitlines():
        words = line.split("#", 1)[0].split()
        if len(words) >= 2:
            views.append((words[0], " ".join(words[1:])))
    return views
