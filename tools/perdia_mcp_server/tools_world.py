"""perdia_mcp_server/tools_world.py: the World laid open (core/world_open.h) and playtests (core/playtest.h).

Each tool runs the game's own program in its headless modes (no window, no GPU, no sound), from the
program's folder, writing under <build>/mcp/:

dump       <program> --dump DIR --at T1,T2 [--ticks N] [--seed S] [--part P] [--all]
           the run's fingerprint and the dump of one tick (filtered by a substring when asked), the files.
why        <program> --why RULE WHO TICK [--seed S]: the newest decision of RULE for WHO at or before TICK.
dump_diff  <program> --diff A B: the difference of two dumps, field by field.
playtest   <program> --playtest --level L --goal G --agent A --seeds N --seed S --seconds T --out DIR [--dumps]
           the summary, each run's report (its first lines), the tapes.
replay     <program> --replay TAPE: whether the tape ends in the same World, and its report again.
"""
from .common import (BUILD, MAX_LINES, OUT, PROGRAM, SEED, TIMEOUT, head, matching, part_path, refused, schema, text,
                     timeout_of, trim)
from .project import Refused
from .protocol import Tool
from .run import run

# Exit codes of the headless World tools (core/world_open.h) and of --playtest / --replay (core/playtest.h).
WORLD_CODES = {0: "done", 1: "the dumps differ", 2: "a word not understood (usage on stderr)",
               3: "a file not written or read", 4: "the game describes no World"}
PLAYTEST_CODES = {0: "done", 1: "the replay ended in another World", 2: "a word not understood",
                  3: "files not written or read", 4: "refused (the game offers no playtest, or the tape does not fit)"}


def make_tools(project):
    def setup(args):
        build = project.build(args.get("build"))
        return build, project.program(build, args.get("program"))

    def dump_tool(job, args):
        try:
            build, program = setup(args)
            at = sorted(set(args["at"]))
            if not at or at[0] < 1:
                raise Refused("at names one tick or more, each 1 or later")
            out = project.scratch(build, "dump", args.get("out"))
            argv = [program.path, "--dump", out, "--at", ",".join(map(str, at))]
            if "ticks" in args:
                argv += ["--ticks", str(args["ticks"])]
            if "seed" in args:
                argv += ["--seed", str(args["seed"])]
            if args.get("part"):
                argv += ["--part", part_path(args["part"])]
            if args.get("all"):
                argv.append("--all")
            show = args.get("show_tick", at[-1])
            if show not in at:
                raise Refused(f"show_tick {show} is not one of at {at}")
        except Refused as e:
            return refused("dump", e)
        res = run(job, argv, program.dir, timeout_of(args, 300, 3600))
        answer = [head(project, res, WORLD_CODES), res.out.strip()]
        if res.ok:
            files = sorted(p.name for p in out.iterdir())
            answer.append(f"files in {project.shown(out)}: {', '.join(files)}")
            dump = out / f"world-{show}.txt"
            body = dump.read_text(encoding="utf-8", errors="replace") if dump.is_file() else ""
            if args.get("match"):
                body = matching(body, args["match"])
            answer.append(f"--- {project.shown(dump)}" + (f" (lines with {args['match']!r})" if args.get("match") else ""))
            answer.append(trim(body, int(args.get("max_lines", 120)), project.shown(dump)))
            why = out / f"why-{show}.txt"
            if why.is_file():
                notes = why.read_text(encoding="utf-8", errors="replace")
                answer.append(f"--- {project.shown(why)} (the decisions the ring holds at tick {show}, newest last)")
                answer.append(trim("\n".join(notes.splitlines()[-int(args.get("why_lines", 12)):]), 200))
        return [text("\n".join(a for a in answer if a))], not res.ok

    def why_tool(job, args):
        try:
            build, program = setup(args)
            argv = [program.path, "--why", args["rule"], str(args["who"]), str(args["tick"])]
            if "seed" in args:
                argv += ["--seed", str(args["seed"])]
        except Refused as e:
            return refused("why", e)
        res = run(job, argv, program.dir, timeout_of(args, 300, 3600))
        return [text(head(project, res, WORLD_CODES) + "\n" + trim(res.out, int(args.get("max_lines", 40))))], not res.ok

    def diff_tool(job, args):
        try:
            build, program = setup(args)
            a = project.input_path(build, args["a"], "a")
            b = project.input_path(build, args["b"], "b")
        except Refused as e:
            return refused("dump_diff", e)
        res = run(job, [program.path, "--diff", a, b], program.dir, timeout_of(args, 120, 600))
        failed = res.timed_out or res.code not in (0, 1)
        return [text(head(project, res, {**WORLD_CODES, 0: "the same values"}) + "\n"
                     + trim(res.out, int(args.get("max_lines", 120))))], failed

    def playtest_tool(job, args):
        try:
            build, program = setup(args)
            lists = project.playtest_list(program, lambda a, c: run(job, a, c, 60))
            if not lists["ok"]:
                raise Refused(f"{program.id} offers no playtest:\n{lists['text'].strip()}")
            argv = [program.path, "--playtest"]
            for key in ("level", "goal", "agent"):
                if args.get(key):
                    if args[key] not in lists[key + "s"]:
                        raise Refused(f"no {key} {args[key]!r}; {program.id} offers: {', '.join(lists[key + 's'])}")
                    argv += [f"--{key}", args[key]]
            for key in ("seeds", "seed", "seconds"):
                if key in args:
                    argv += [f"--{key}", str(args[key])]
            out = project.scratch(build, "playtest", args.get("out"))
            argv += ["--out", out]
            if args.get("dumps"):
                argv.append("--dumps")
        except Refused as e:
            return refused("playtest", e)
        res = run(job, argv, program.dir, timeout_of(args, 600, 3600))
        answer = [head(project, res, PLAYTEST_CODES), trim(res.out, int(args.get("max_lines", 60)))]
        reports = sorted(p for p in out.glob("*.txt") if p.name != "summary.txt")
        for r in reports[:int(args.get("reports", 4))]:
            answer.append(f"--- {project.shown(r)}")
            answer.append(trim(r.read_text(encoding="utf-8", errors="replace"), int(args.get("report_lines", 30)),
                               project.shown(r)))
        if len(reports) > int(args.get("reports", 4)):
            answer.append(f"... {len(reports) - int(args.get('reports', 4))} more reports in {project.shown(out)}")
        tapes = sorted(project.shown(p) for p in out.glob("*.tape"))
        if tapes:
            answer.append("tapes (replay: the replay tool; a picture of a moment: snapshot with replay=<tape>):\n  "
                          + "\n  ".join(tapes))
        return [text("\n".join(a for a in answer if a))], not res.ok

    def replay_tool(job, args):
        try:
            build, program = setup(args)
            tape = project.input_path(build, args["tape"], "tape")
        except Refused as e:
            return refused("replay", e)
        res = run(job, [program.path, "--replay", tape], program.dir, timeout_of(args, 600, 3600))
        return [text(head(project, res, {**PLAYTEST_CODES, 0: "the same World"}) + "\n"
                     + trim(res.out, int(args.get("max_lines", 60))))], not res.ok

    tick = {"type": "integer", "minimum": 0, "maximum": 10 ** 8}
    return [
        Tool("dump", "World dump", "Play the game headless (its bot plays every player from a fixed seed) and dump the "
             "World, field by field, at the ticks given, with the decisions noted until then (core/world_open.h). "
             "Answers with the run's fingerprint, the files and the dump of one tick (only the lines holding 'match' when "
             "given). Example: {\"program\": \"halls\", \"at\": [600, 1200], \"match\": \"walkers.items[3]\"}.",
             schema({"program": PROGRAM, "build": BUILD,
                     "at": {"type": "array", "items": {"type": "integer"}, "maxItems": 16, "description": "ticks to dump"},
                     "ticks": tick, "seed": SEED, "part": {"type": "string", "description": "one part or slot: walkers.items[7]"},
                     "all": {"type": "boolean", "description": "free slots, setup parts and caches too"},
                     "show_tick": tick, "match": {"type": "string", "description": "only the lines with this text"},
                     "why_lines": {"type": "integer", "minimum": 0, "maximum": 200}, "out": OUT,
                     "max_lines": MAX_LINES, "timeout_s": TIMEOUT}, ["at"]), dump_tool),
        Tool("why", "Why", "Why did WHO decide what it did at TICK: the newest decision of a rule (mind: a walker's change "
             "of mind; path: a way not found; reach; any) for WHO (a walker's slot) at or before TICK, in a headless run. "
             "Example: {\"program\": \"halls\", \"rule\": \"mind\", \"who\": 3, \"tick\": 1200} -> \"WHY tick 694 walker 3 "
             "mind: WALKER3_DEAD because KILLED (damage 25, health -15)\".",
             schema({"program": PROGRAM, "build": BUILD, "rule": {"type": "string", "enum": ["mind", "path", "reach", "any"]},
                     "who": {"type": "integer", "minimum": 0, "maximum": 100000}, "tick": tick, "seed": SEED,
                     "max_lines": MAX_LINES, "timeout_s": TIMEOUT}, ["rule", "who", "tick"]), why_tool),
        Tool("dump_diff", "Dump difference", "The difference of two dumps (world-T.txt files, inside the repository or the "
             "build folder): 'path: old -> new' a field, then the count. Exit 0 the same, 1 different. Example: {\"a\": "
             "\"build/mcp/dump-1/world-600.txt\", \"b\": \"build/mcp/dump-1/world-1200.txt\"}.",
             schema({"program": PROGRAM, "build": BUILD, "a": {"type": "string"}, "b": {"type": "string"},
                     "max_lines": MAX_LINES, "timeout_s": TIMEOUT}, ["a", "b"]), diff_tool),
        Tool("playtest", "Playtest", "Headless runs by an agent pursuing a goal from a level, over seeds (core/playtest.h): "
             "the summary, each run's report (goals met and when, deaths and causes, damage, route, where it got stuck and "
             "why), and the tapes. The list tool (what=playtest) names the levels, goals and agents. Example: {\"program\": "
             "\"halls\", \"level\": \"halls\", \"goal\": \"exit\", \"agent\": \"seeker\", \"seeds\": 1, \"seconds\": 60}.",
             schema({"program": PROGRAM, "build": BUILD, "level": {"type": "string"}, "goal": {"type": "string"},
                     "agent": {"type": "string"}, "seeds": {"type": "integer", "minimum": 1, "maximum": 256},
                     "seed": SEED, "seconds": {"type": "integer", "minimum": 1, "maximum": 3600},
                     "dumps": {"type": "boolean", "description": "each run's World and decisions where it ended"},
                     "out": OUT, "reports": {"type": "integer", "minimum": 0, "maximum": 256},
                     "report_lines": {"type": "integer", "minimum": 1, "maximum": 2000},
                     "max_lines": MAX_LINES, "timeout_s": TIMEOUT}), playtest_tool),
        Tool("replay", "Replay", "Play a tape headless (one a playtest wrote, or a person's PERDIA_TAPE) and say whether it "
             "ends in the same World (exit 0), another (1), or is refused (4, the reason given). Example: {\"tape\": "
             "\"build/mcp/playtest-1/exit-seeker-1.tape\"}.",
             schema({"program": PROGRAM, "build": BUILD, "tape": {"type": "string"}, "max_lines": MAX_LINES,
                     "timeout_s": TIMEOUT}, ["tape"]), replay_tool),
    ]
