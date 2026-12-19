"""perdia_mcp_server/tools_look.py: pictures and budgets: snapshot, picture_check, budget_check.

snapshot       a HIDDEN snapshot run of a program (core/snap.h): PERDIA_SCENE, PERDIA_LAB, PERDIA_VIEW, a game's
               own variables, PERDIA_SNAP_AT (seconds, or ticks turned into seconds at GAME_TICK_RATE), STEADY
               (game time, so the same run gives the same frames), PERDIA_SNAP_SIZE, PERDIA_SNAP_HUD, and
               PERDIA_REPLAY for a moment of a tape. A throwaway profile (PERDIA_SAVE_DIR) in its folder: a
               person's settings never reach the picture and nothing of theirs is written. The pictures come
               back as images (shrunk when large), each with its file's path.
picture_check  the game's views against its approved pictures (tests/picture_run.c, the ctest <id>.pictures),
               all or the ones named: which changed, by how many tiles, and the difference pictures.
budget_check   tools/budget.py check: which budgets a scene crosses, by how much.

APPROVING A PICTURE OR RECORDING A BUDGET IS A PERSON'S STEP: this server offers no tool for either (and drops
PERDIA_APPROVE from every run's environment); the answers say how a person does it.
"""
import os
import re
import sys

from . import tools_build
from .common import (BUILD, GPU, MAX_LINES, OUT, PROGRAM, TIMEOUT, head, image, refused, schema, tail, text, timeout_of,
                     trim)
from .project import VAR, Refused, read_cache, word
from .protocol import Tool
from .run import run

# Engine variables a snapshot may set through 'env' (they choose what is shown; none names a file or a
# folder). Every other variable the engine reads is the server's to set, or not set at all.
ENGINE_SAFE = {"PERDIA_MODE", "PERDIA_WAVE", "PERDIA_STATS", "PERDIA_CONTROLS_PAD", "PERDIA_HOWTO_PAGE",
               "PERDIA_COLOUR_AID", "PERDIA_CRT", "PERDIA_VECTORS", "PERDIA_HIRES", "PERDIA_NO_DEMO_LABEL"}
IMAGE_BUDGET = 1_500_000   # base64 characters of pictures in one answer; later pictures are named, not sent
SIZE = re.compile(r"^(\d{3,4})x(\d{3,4})$")
SNAP_CODES = {0: "done", 5: "the snapshot run failed (core/snap.h, SNAP_EXIT_FAILED)"}
PICTURE_CODES = {0: "every view the same", 1: "a view changed or could not be made",
                 77: "skipped: no picture can be made here (no GPU, no snapshot runs, or no approved folder for this backend)"}
BUDGET_CODES = {0: "within its budgets", 1: "a budget crossed, or the run failed",
                77: "skipped (no GPU or display, the program not built, or times not judged on this machine)"}


def make_tools(project):
    def snapshot_tool(job, args):
        try:
            build = project.build(args.get("build"))
            program = project.program(build, args.get("program"))
            cache = read_cache(build)
            if cache.get("CMAKE_BUILD_TYPE", "Debug") != "Debug" and cache.get("PERDIA_MEDIA", "OFF").upper() not in ("ON", "1", "TRUE"):
                raise Refused("this build has no snapshot runs (a Debug build has them, or one configured with "
                              "-DPERDIA_MEDIA=ON): in it PERDIA_SNAP does nothing and the program would just play")
            env = snapshot_env(build, program, args)
            out = project.scratch(build, "snapshot", args.get("out"))
            env.update({"PERDIA_SNAP": str(out / "shot"), "PERDIA_SAVE_DIR": str(out / "profile")})
            if args.get("replay"):
                env["PERDIA_REPLAY"] = str(project.input_path(build, args["replay"], "replay"))
        except Refused as e:
            return refused("snapshot", e)
        with GPU:
            res = run(job, [program.path], program.dir, timeout_of(args, 240, 1800), env_extra=env,
                      log=str(out / "run.log"))
        shots = sorted(out.glob("shot_*.png"), key=lambda p: float(p.stem.split("_", 1)[1]))
        answer = [text(head(project, res, SNAP_CODES))]
        if not res.ok or not shots:
            answer.append(text("the run's log ends:\n" + tail(res.out, 15)))
        longest, sent = int(args.get("longest", 480)), 0
        for shot in shots:
            if longest > 0 and sent < IMAGE_BUDGET:
                blocks = image(project, shot, longest)
                sent += sum(len(b.get("data", "")) for b in blocks)
                answer += blocks
            else:
                answer.append(text(f"picture {project.shown(shot)}" + (" (not sent: the answer holds about 1.5 MB of "
                                   "pictures already; ask for fewer moments or a smaller 'longest')" if longest > 0 else "")))
        if not shots:
            answer.append(text("no picture was saved"))
        return answer, not res.ok or not shots

    def snapshot_env(build, program, args):
        env = {"PERDIA_SNAP_STEADY": "1" if args.get("steady", True) else "0",
               "PERDIA_SNAP_SIZE": args.get("size", "960x540"), "PERDIA_SNAP_HUD": args.get("hud", "none")}
        m = SIZE.match(env["PERDIA_SNAP_SIZE"])
        if not m or not all(160 <= int(v) <= 3840 for v in m.groups()):
            raise Refused("size is WIDTHxHEIGHT, each side 160 to 3840 (960x540 by default)")
        scene = args.get("scene", "play")
        if scene not in project.scenes():
            raise Refused(f"no scene {scene!r}; the scenes: {', '.join(project.scenes())}")
        env["PERDIA_SCENE"] = scene
        if args.get("lab"):
            labs = project.labs(program)
            names = {n for n, *_ in labs}
            groups = {g for *_, g in labs}
            lab = args["lab"]
            if not labs:
                raise Refused(f"{program.id} has no labs (program=labs)")
            if lab not in names and not (lab.startswith("group:") and lab[6:] in groups):
                raise Refused(f"no lab {lab!r} (the list tool, what=labs, names them; group:<g> pins a group)")
            env["PERDIA_LAB"] = lab
        if args.get("view"):
            env["PERDIA_VIEW"] = word(args["view"], "view")
        engine = project.engine_vars()
        for name, value in (args.get("env") or {}).items():
            if not VAR.match(name):
                raise Refused(f"env: {name} is not a PERDIA_ variable")
            if name in engine and name not in ENGINE_SAFE or name in env or name == "PERDIA_APPROVE":
                raise Refused(f"env: {name} is set by the server or by an argument of its own, not through env")
            env[name] = word(value, f"env {name}")
        if args.get("at_ticks"):
            rate = project.tick_rate()
            seconds = [t / rate for t in args["at_ticks"]]
        else:
            seconds = args.get("at_seconds") or [2]
        if not seconds or len(seconds) > 8 or min(seconds) <= 0:
            raise Refused("at_seconds or at_ticks: one to eight moments after the start")
        env["PERDIA_SNAP_AT"] = ",".join(f"{s:g}" for s in sorted(seconds))
        return env

    def picture_tool(job, args):
        try:
            build = project.build(args.get("build"))
            program = project.program(build, args.get("program"))
            cfg, approved = tools_build.pictures_of(program)
            if cfg is None:
                raise Refused(f"{program.id} checks no pictures (no PERDIA_GAME_PICTURES in its game.cmake)")
            checker = project.picture_tool(build)
            if checker is None:
                raise Refused("perdia_picture_check is not built (the build tool: target perdia_picture_check)")
            work = project.scratch(build, "pictures", args.get("out"))
            views = cfg
            if args.get("views"):
                known = dict(tools_build.views_of(cfg))
                for v in args["views"]:
                    if v not in known:
                        raise Refused(f"no view {v!r}; {program.id}'s views: {', '.join(known)}")
                views = work / "views.cfg"   # the chosen lines only, as the game's file writes them
                views.write_text("".join(f"{v} {known[v]}\n" for v in args["views"]), encoding="utf-8")
        except Refused as e:
            return refused("picture_check", e)
        with GPU:
            res = run(job, [checker, views, program.path, approved, work], work, timeout_of(args, 900, 3600),
                      log=str(work / "check.log"))
        answer = [text(head(project, res, PICTURE_CODES) + "\n" + trim(res.out, int(args.get("max_lines", 80)),
                                                                      project.shown(res.log)))]
        sent = 0
        for d in sorted(work.glob("*_difference.png")):
            if sent < IMAGE_BUDGET and int(args.get("longest", 960)) > 0:
                blocks = image(project, d, int(args.get("longest", 960)))
                sent += sum(len(b.get("data", "")) for b in blocks)
                answer += blocks
            else:
                answer.append(text(f"difference picture {project.shown(d)} (not sent)"))
        if res.code == 1:
            answer.append(text("Approving is a person's step, after looking at the difference: "
                               f"PERDIA_APPROVE=<view>[,<view>] ctest --test-dir {project.shown(build)} -R '^{program.id}"
                               r"\.pictures$'. This server approves nothing."))
        return answer, res.code not in (0, 77)

    def budget_tool(job, args):
        try:
            build = project.build(args.get("build"))
            budget_build = build if project.is_engine else build / "engine"
            files = tools_build_budget_file()
            scenes = budget_scenes(job, files)
            chosen = args.get("scenes") or scenes
            for s in chosen:
                if s not in scenes:
                    raise Refused(f"no budget scene {s!r}; the scenes: {', '.join(scenes)}")
        except Refused as e:
            return refused("budget_check", e)
        env = {}
        if args.get("times") and os.environ.get("PERDIA_BUDGET_MACHINE"):
            env["PERDIA_BUDGET_MACHINE"] = os.environ["PERDIA_BUDGET_MACHINE"]   # the machine's name, for times only
        answer, failed = [], False
        with GPU:
            for s in chosen:
                argv = [sys.executable, project.engine / "tools" / "budget.py", "check", budget_build, s] + files
                if args.get("times"):
                    argv.append("--times")
                res = run(job, argv, project.root, timeout_of(args, 300, 1800), env_extra=env)
                failed = failed or res.code not in (0, 77)
                answer.append(head(project, res, BUDGET_CODES) + "\n" + trim(res.out, int(args.get("max_lines", 30))))
        answer.append("Recording a budget is a person's step (a bigger budget is a decision): tools/budget.py record "
                      f"{project.shown(budget_build)} <scene>. This server records nothing.")
        return [text("\n\n".join(answer))], failed

    def tools_build_budget_file():
        own = project.root / "tools" / "budgets.cfg"
        if project.is_engine:
            return []
        if not own.is_file():
            raise Refused("this game has no budgets (tools/budgets.cfg in its repository)")
        return ["--file", str(own)]

    def budget_scenes(job, files):
        res = run(job, [sys.executable, project.engine / "tools" / "budget.py", "list"] + files, project.root, 60)
        return [line.split()[0] for line in res.out.splitlines() if line.split()]

    return [
        Tool("snapshot", "Snapshot", "Pictures of a program at given moments, from a hidden run (no window on any screen, no "
             "sound, a throwaway profile): a scene, a lab, a named view, a game's own variables (env), the interface "
             "layers (hud), or a moment of a tape (replay). Answers with each picture (shrunk to 'longest' pixels; the "
             "full file's path beside it) and the command line. Example: {\"program\": \"labs\", \"lab\": \"materials\", "
             "\"at_seconds\": [2]}; {\"program\": \"halls\", \"env\": {\"PERDIA_HALLS_VIEW\": \"store\"}}.",
             schema({"program": PROGRAM, "build": BUILD,
                     "scene": {"type": "string", "description": "PERDIA_SCENE (default play; the list tool, what=scenes)"},
                     "lab": {"type": "string", "description": "the labs program's lab (or group:<g>)"},
                     "view": {"type": "string", "description": "PERDIA_VIEW: a camera the game offers by name"},
                     "env": {"type": "object", "description": "more PERDIA_ variables of the game's own, e.g. "
                             "{\"PERDIA_HALLS_VIEW\": \"store\"}; values are plain words"},
                     "at_seconds": {"type": "array", "items": {"type": "number"}, "maxItems": 8,
                                    "description": "moments, seconds of game time (default [2])"},
                     "at_ticks": {"type": "array", "items": {"type": "integer"}, "maxItems": 8,
                                  "description": "moments as ticks (turned into seconds at the engine's tick rate)"},
                     "steady": {"type": "boolean", "description": "game time, the same frames every run (default true)"},
                     "size": {"type": "string", "description": "WIDTHxHEIGHT rendered (default 960x540)"},
                     "hud": {"type": "string", "enum": ["none", "show", "ui", "all"]},
                     "replay": {"type": "string", "description": "a tape to play (PERDIA_REPLAY)"},
                     "longest": {"type": "integer", "minimum": 0, "maximum": 3840,
                                 "description": "the longest side of the pictures sent (480; 0 sends paths only)"},
                     "out": OUT, "timeout_s": TIMEOUT}), snapshot_tool),
        Tool("picture_check", "Picture check", "Render a game's views and compare them with the approved pictures (the "
             "ctest <id>.pictures): which views changed, by how many tiles, the worst tiles and the difference pictures. "
             "Approving is a person's step; the answer says how. Example: {\"program\": \"labs\", \"views\": [\"hello\"]}.",
             schema({"program": PROGRAM, "build": BUILD,
                     "views": {"type": "array", "items": {"type": "string"}, "maxItems": 32},
                     "longest": {"type": "integer", "minimum": 0, "maximum": 3840}, "out": OUT,
                     "max_lines": MAX_LINES, "timeout_s": TIMEOUT}), picture_tool),
        Tool("budget_check", "Budget check", "Run budget scenes (tools/budgets.cfg) and say which parts cross their budgets "
             "and by how much (counts and bytes; times only with times=true on the machine the file names). Recording is "
             "a person's step; the answer says how. Example: {\"scenes\": [\"lab_hello\"]}.",
             schema({"build": BUILD, "scenes": {"type": "array", "items": {"type": "string"}, "maxItems": 64},
                     "times": {"type": "boolean"}, "max_lines": MAX_LINES, "timeout_s": TIMEOUT}), budget_tool),
    ]

