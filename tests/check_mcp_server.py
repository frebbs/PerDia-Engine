#!/usr/bin/env python3
"""tests/check_mcp_server.py: the engine's MCP server (tools/perdia_mcp.py) spoken to as a client would.

A small client of the Model Context Protocol over pipes: it starts the server, writes JSON-RPC lines to its
stdin and reads its stdout, and checks the answers. Four ways to run it:

  check_mcp_server.py quick --work DIR      (ctest engine.mcp_server; no window, no GPU, about two seconds)
      A FAKE game repository in DIR (a game.cmake, a CMakeCache.txt, a program that is a small Python script
      answering --playtest, --dump, --why, --diff, --replay and a snapshot run) and stub cmake and ctest first
      on the server's PATH. Checks: both openings of the protocol (initialize, and per-request _meta with
      server/discover), tools/list, a malformed line, a batch, an unknown method and tool, a request with no
      version, an unsupported version (-32022), arguments refused (unknown, wrong type, a path outside, a
      symbolic link out, a program or a lab that does not exist, an env variable the server owns), every tool
      on the fake, a build's progress notifications, a time-out and a cancellation (each stub's process gone),
      and that a caller's PERDIA_APPROVE and PERDIA_TAPE never reach a program.
  check_mcp_server.py halls --build BUILD   (ctest engine.mcp_server_halls; slow: the real halls, headless)
      list (programs, labs, playtest), a dump with a filter, why, dump_diff, a playtest of one seed and the
      replay of its tape.
  check_mcp_server.py snapshot --build BUILD   (ctest engine.mcp_server_snapshot; slow, a hidden GPU run)
      one picture of a lab, returned as an image. Exit 77 (skipped) when the program cannot draw here.
  check_mcp_server.py call TOOL 'JSON' [--root R] [--images DIR]
      one tools/call by hand: the answer's text printed, its pictures written to DIR.

Python 3, standard library only.
"""
import argparse
import base64
import json
import os
import pathlib
import queue
import shutil
import subprocess
import sys
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
SERVER = ROOT / "tools" / "perdia_mcp.py"
MODERN = "2026-07-28"
META = {"io.modelcontextprotocol/protocolVersion": MODERN, "io.modelcontextprotocol/clientCapabilities": {},
        "io.modelcontextprotocol/clientInfo": {"name": "check_mcp_server", "version": "1"}}
FAILURES = []


LAST = {"text": ""}   # the text of the last tools/call, printed under a check that fails


def check(ok, what):
    print(("ok    " if ok else "FAIL  ") + what)
    if not ok:
        FAILURES.append(what)
        print("      the last answer: " + LAST["text"][:1500].replace("\n", "\n      "))
    return ok


class Client:
    """The server as a child process; one JSON message a line each way."""

    def __init__(self, root, env=None):
        self.proc = subprocess.Popen([sys.executable, str(SERVER), "--root", str(root)], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
        self.lines = queue.Queue()
        self.notes = []
        self.next_id = 0
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for raw in self.proc.stdout:
            self.lines.put(raw.decode("utf-8"))
        self.lines.put(None)

    def write(self, line):
        self.proc.stdin.write((line + "\n").encode("utf-8"))
        self.proc.stdin.flush()

    def send(self, message):
        self.write(json.dumps(message))

    def receive(self, timeout=60):
        """The next message that is not a notification (notifications are kept in self.notes)."""
        end = time.monotonic() + timeout
        while True:
            line = self.lines.get(timeout=max(0.1, end - time.monotonic()))
            if line is None:
                raise EOFError("the server closed its output")
            msg = json.loads(line)
            if "id" in msg:
                return msg
            self.notes.append(msg)

    def request(self, method, params=None, modern=True, timeout=120):
        self.next_id += 1
        params = dict(params or {})
        if modern:
            params["_meta"] = dict(META, **params.get("_meta", {}))
        self.send({"jsonrpc": "2.0", "id": self.next_id, "method": method, "params": params})
        msg = self.receive(timeout)
        if msg.get("id") != self.next_id:
            raise AssertionError(f"answer to {msg.get('id')}, not {self.next_id}")
        return msg

    def call(self, tool, args, modern=True, timeout=600, meta=None):
        """(text of all text blocks, the image blocks, isError) of a tools/call."""
        msg = self.request("tools/call", {"name": tool, "arguments": args, "_meta": meta or {}}, modern, timeout)
        if "error" in msg:
            return f"protocol error {msg['error']}", [], True
        content = msg["result"]["content"]
        textual = "\n".join(c["text"] for c in content if c["type"] == "text")
        LAST["text"] = textual
        return textual, [c for c in content if c["type"] == "image"], msg["result"]["isError"]

    def close(self):
        self.proc.stdin.close()
        try:
            self.proc.wait(timeout=20)
        except subprocess.TimeoutExpired:
            self.proc.kill()
        return self.proc.returncode


# ---- the fake game repository ----------------------------------------------------------------------

FAKE_PROGRAM = r'''#!/usr/bin/env python3
# A fake game program: just enough of a real one's command line for the server's tests.
import json, os, pathlib, struct, sys, zlib
a = sys.argv[1:]
def flag(name, default=None):
    return a[a.index(name) + 1] if name in a else default
if a[:2] == ["--playtest", "--list"]:
    print("levels:\n  hall         the one hall\ngoals:\n  exit         reach the door (at most 60 s)\nagents:\n"
          "  bot          the game's attract-mode bot\n  idle         nothing held")
elif a[:1] == ["--playtest"]:
    out = pathlib.Path(flag("--out")); out.mkdir(parents=True, exist_ok=True)
    seed = flag("--seed", "1")
    (out / "summary.txt").write_text("runs 1, met 1\n")
    (out / f"exit-{flag('--agent', 'bot')}-{seed}.txt").write_text("goal exit met at tick 90\nroute hall\n")
    (out / f"exit-{flag('--agent', 'bot')}-{seed}.tape").write_text("tape\n")
    print("runs 1, met 1")
elif a[:1] == ["--replay"]:
    print("replay    90 ticks, print 00000000000000AB; the tape's 00000000000000AB: the same World")
elif a[:1] == ["--dump"]:
    out = pathlib.Path(a[1]); out.mkdir(parents=True, exist_ok=True)
    for t in flag("--at").split(","):
        (out / f"world-{t}.txt").write_text(f"tick = {t}\nwalkers.items[3].state = WALKER3_IDLE\nscore = {t}\n")
        (out / f"why-{t}.txt").write_text(f"tick {t} walker 3 mind: WALKER3_IDLE because ARRIVED\n")
    print(f"PRINT 00000000000000ab after {flag('--at').split(',')[-1]} ticks, seed 2027")
elif a[:1] == ["--why"]:
    print(f"WHY tick {a[3]} walker {a[2]} {a[1]}: WALKER3_IDLE because ARRIVED")
elif a[:1] == ["--diff"]:
    x, y = pathlib.Path(a[1]).read_text(), pathlib.Path(a[2]).read_text()
    print("# 0 differences" if x == y else "score: 1 -> 2\n# 1 differences"); sys.exit(0 if x == y else 1)
elif not a and os.environ.get("PERDIA_SNAP"):
    seen = {k: v for k, v in os.environ.items() if k.startswith(("PERDIA_", "SDL_"))}
    pathlib.Path(os.environ["PERDIA_SNAP"] + "_env.json").write_text(json.dumps(seen))
    w, h = 200, 100   # rows with filter 1 (Sub) and 4 (Paeth), so the server's reader meets both
    rows = b"".join(bytes([1 if y % 2 else 4]) + bytes((x * 3 + y) & 255 for x in range(w * 3)) for y in range(h))
    def chunk(k, b): return struct.pack(">I", len(b)) + k + b + struct.pack(">I", zlib.crc32(k + b))
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + \
          chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")
    for s in os.environ["PERDIA_SNAP_AT"].split(","):
        pathlib.Path(f"{os.environ['PERDIA_SNAP']}_{s}.png").write_bytes(png)
    print("Snap: saved")
else:
    print("fake: not understood:", a); sys.exit(2)
'''

STUB_CMAKE = r'''#!/usr/bin/env python3
import os, pathlib, sys, time
a = sys.argv[1:]
pathlib.Path(os.environ["MCP_CHECK_PIDS"], "cmake").write_text(str(os.getpid()))
if "--build" in a:
    if "--target" in a and a[a.index("--target") + 1] == "sleepy":
        time.sleep(60)
    print("[1/2] Building C object game/main.c.o", flush=True)
    print("../game/main.c:3:5: warning: unused variable 'x' [-Wunused-variable]")
    print("[2/2] Linking C executable fake_game")
else:
    print("-- Configuring done")
'''

STUB_CTEST = r'''#!/usr/bin/env python3
import sys
if "-N" in sys.argv:
    print("  Test #1: fake.one\n  Test #2: fake.two\n\nTotal Tests: 2")
else:
    print("1/1 Test #1: fake.one .........   Passed    0.01 sec\n\n100% tests passed, 0 tests failed out of 1")
'''

STUB_PICTURES = r'''#!/usr/bin/env python3
import os, sys
if "PERDIA_APPROVE" in os.environ:
    print("APPROVED: the server let PERDIA_APPROVE through"); sys.exit(3)
print("hall (2 s):\n  same"); sys.exit(0)
'''


def write_exe(path, body):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(body, encoding="utf-8")
    path.chmod(0o755)


def make_fake(work):
    """A fake game repository under 'work' and a folder of stub programs; returns (root, bin, pids)."""
    if work.exists():
        shutil.rmtree(work)
    root, stubs, pids = work / "fake", work / "bin", work / "pids"
    pids.mkdir(parents=True)
    root.mkdir()
    (root / "CMakeLists.txt").write_text("# a fake game repository for tests/check_mcp_server.py\n")
    (root / "game.cmake").write_text("set(PERDIA_GAME_ID fake)\nset(PERDIA_GAME_EXE fake_game)\n"
                                     "set(PERDIA_GAME_PICTURES pictures.cfg)\n")
    (root / "pictures.cfg").write_text("hall 2 PERDIA_SCENE=play\n")
    (root / "game").mkdir()
    (root / "game" / "dev.c").write_text("/* PERDIA_FAKE_VIEW=hall  the hall, from its door */\n")
    build = root / "build"
    build.mkdir()
    (build / "CMakeCache.txt").write_text(f"PERDIA_GAMES:STRING={root}\nPERDIA_ENGINE_DIR:PATH={ROOT}\n"
                                          "CMAKE_BUILD_TYPE:STRING=Debug\n")
    write_exe(build / "engine" / "fake" / "fake_game", FAKE_PROGRAM)
    write_exe(build / "engine" / "perdia_picture_check", STUB_PICTURES)
    write_exe(stubs / "cmake", STUB_CMAKE)
    write_exe(stubs / "ctest", STUB_CTEST)
    os.symlink("/etc/hostname", root / "outside_link.txt")
    return root, stubs, pids


def gone(pid_file):
    """True when the process whose id the stub wrote is no longer running."""
    pid = int(pid_file.read_text())
    time.sleep(0.3)
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return True
    status = pathlib.Path(f"/proc/{pid}/status")
    return status.exists() and "zombie" in status.read_text()


def quick(work):
    root, stubs, pids = make_fake(work)
    env = dict(os.environ, PATH=f"{stubs}{os.pathsep}{os.environ.get('PATH', '')}", MCP_CHECK_PIDS=str(pids),
               PERDIA_APPROVE="all", PERDIA_TAPE=str(work / "should-not-be-written.tape"))
    protocol_checks(root, env)
    c = Client(root, env)
    tool_checks(c, root, pids)
    check(c.close() == 0, "the server ends when its input ends")


def protocol_checks(root, env):
    # The legacy opening: initialize, then requests with no version.
    c = Client(root, env)
    r = c.request("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                 "clientInfo": {"name": "t", "version": "1"}}, modern=False)
    check(r["result"]["protocolVersion"] == "2025-06-18" and "tools" in r["result"]["capabilities"],
          "initialize 2025-06-18 is answered with the same version")
    c.send({"jsonrpc": "2.0", "method": "notifications/initialized"})
    r = c.request("tools/list", modern=False)
    names = [t["name"] for t in r["result"]["tools"]]
    check("resultType" not in r["result"] and names[:3] == ["build", "test", "list"] and len(names) == 11,
          f"legacy tools/list: 11 tools, no resultType ({', '.join(names)})")
    text, images, failed = c.call("list", {"what": "programs"}, modern=False)
    check(not failed and "fake" in text and "a game's repository" in text, "a legacy tools/call works")
    c.close()
    c = Client(root, env)
    r = c.request("initialize", {"protocolVersion": "1999-01-01", "capabilities": {}, "clientInfo": {}}, modern=False)
    check(r["result"]["protocolVersion"] == "2025-11-25", "an unknown initialize version is answered with 2025-11-25")
    c.close()
    # The modern opening: no handshake, _meta on every request.
    c = Client(root, env)
    r = c.request("tools/list", modern=False)
    check(r.get("error", {}).get("code") == -32602 and "initialize" in r["error"]["message"],
          "a request with no version and no initialize is refused (-32602)")
    r = c.request("server/discover")
    res = r.get("result", {})
    check(res.get("resultType") == "complete" and MODERN in res.get("supportedVersions", [])
          and "io.modelcontextprotocol/serverInfo" in res.get("_meta", {}), "server/discover answers (2026-07-28)")
    r = c.request("tools/list", {"_meta": {"io.modelcontextprotocol/protocolVersion": "1900-01-01"}})
    check(r.get("error", {}).get("code") == -32022 and r["error"]["data"]["requested"] == "1900-01-01",
          "an unsupported version is refused with -32022 and the versions supported")
    c.next_id += 1
    c.send({"jsonrpc": "2.0", "id": c.next_id, "method": "tools/list",
            "params": {"_meta": {"io.modelcontextprotocol/protocolVersion": MODERN}}})
    check(c.receive().get("error", {}).get("code") == -32602, "a modern request without clientCapabilities is refused")
    c.write("{this is not json")
    r = c.receive()
    check(r.get("error", {}).get("code") == -32700 and r.get("id") is None, "a malformed line: -32700, id null")
    c.write(json.dumps([{"jsonrpc": "2.0", "id": 99, "method": "ping"}]))
    check(c.receive().get("error", {}).get("code") == -32600, "a batch: -32600")
    check(c.request("no/such/method").get("error", {}).get("code") == -32601, "an unknown method: -32601")
    text, _, failed = c.call("no_such_tool", {})
    check(failed and "-32602" in text, "an unknown tool: -32602")
    text, _, failed = c.call("list", {"what": "programs", "colour": "red"})
    check(failed and "unknown argument 'colour'" in text, "an unknown argument is a tool error")
    text, _, failed = c.call("why", {"rule": "mind", "who": "three", "tick": 5})
    check(failed and "who must be an integer" in text, "an argument of the wrong type is a tool error")
    c.close()


def tool_checks(c, root, pids):
    text, _, failed = c.call("list", {"what": "playtest"})
    check(not failed and "hall" in text and "--playtest --list" in text, "list playtest runs the program's own listing")
    text, _, failed = c.call("list", {"what": "scenes"})
    check(not failed and "bot" in text and "PERDIA_FAKE_VIEW: hall" in text, "list scenes: the engine's and the game's own")
    text, _, failed = c.call("list", {"what": "tests"})
    check(not failed and "fake.two" in text, "list tests reads ctest -N")
    text, _, failed = c.call("list", {"what": "pictures"})
    check(not failed and "hall" in text, "list pictures reads the views file")
    text, _, failed = c.call("list", {"what": "labs"})
    check(not failed and "has no labs" in text, "a game without labs says so")
    text, _, failed = c.call("list", {"what": "playtest", "program": "rm -rf /"})
    check(failed and "plain word" in text, "a program name that is not a word is refused")
    text, _, failed = c.call("list", {"what": "playtest", "program": "nosuch"})
    check(failed and "no program 'nosuch'" in text, "a program that does not exist is refused")
    # build: configured already, so cmake --build only; its [n/m] lines become progress
    text, _, failed = c.call("build", {}, meta={"progressToken": "b1"})
    progress = [n for n in c.notes if n.get("method") == "notifications/progress"]
    check(not failed and "build: ok, 2 steps, 1 warnings" in text and "$ " in text and "unused variable" in text,
          "build answers with its command, its warning and one summary line")
    check(len(progress) == 2 and progress[0]["params"]["progressToken"] == "b1"
          and progress[1]["params"]["progress"] > progress[0]["params"]["progress"],
          "a build's progress notifications, increasing")
    text, _, failed = c.call("build", {"configure": True})
    check(not failed and "-S" in text and "Configuring done" not in text, "build configures when asked")
    text, _, failed = c.call("build", {"games": ["halls"]})
    check(failed and "a game's repository builds its own game only" in text, "a game's repository refuses games")
    text, _, failed = c.call("test", {"pattern": "fake"})
    check(not failed and "check: 1 tests, 0 failed" in text and "check.sh" in text, "test answers with check.sh's line")
    text, _, failed = c.call("dump", {"at": [5], "out": ".."})
    check(failed and "refused" in text, "out '..' is refused")
    text, _, failed = c.call("build", {"build": "../../elsewhere"})
    check(failed and "not inside the repository" in text, "a build folder outside the repository is refused")
    # dump, why, diff, playtest, replay on the fake program
    text, _, failed = c.call("dump", {"at": [300, 600], "match": "walkers", "out": "dumps"})
    check(not failed and "PRINT" in text and "walkers.items[3].state" in text and "score =" not in text
          and "--dump" in text, "dump: the print, the matching lines only, the command line")
    text, _, failed = c.call("why", {"rule": "mind", "who": 3, "tick": 600})
    check(not failed and "WHY tick 600 walker 3 mind" in text, "why answers with the program's WHY line")
    text, _, failed = c.call("dump_diff", {"a": "build/mcp/dumps/world-300.txt", "b": "build/mcp/dumps/world-600.txt"})
    check(not failed and "exit 1" in text and "# 1 differences" in text, "dump_diff: two dumps that differ (exit 1, no error)")
    text, _, failed = c.call("dump_diff", {"a": "/etc/hostname", "b": "build/mcp/dumps/world-600.txt"})
    check(failed and "outside the repository" in text, "a path outside the repository is refused")
    text, _, failed = c.call("dump_diff", {"a": "outside_link.txt", "b": "build/mcp/dumps/world-600.txt"})
    check(failed and "outside the repository" in text, "a symbolic link out of the repository is refused")
    text, _, failed = c.call("playtest", {"level": "nowhere"})
    check(failed and "no level 'nowhere'" in text and "hall" in text, "a level the program does not offer is refused")
    text, _, failed = c.call("playtest", {"level": "hall", "goal": "exit", "agent": "idle", "seeds": 1, "out": "pt"})
    check(not failed and "goal exit met at tick 90" in text and "exit-idle-1.tape" in text, "playtest: summary, report, tape")
    text, _, failed = c.call("replay", {"tape": "build/mcp/pt/exit-idle-1.tape"})
    check(not failed and "the same World" in text, "replay: the verdict")
    # snapshot: a picture back, the environment the program saw
    text, images, failed = c.call("snapshot", {"env": {"PERDIA_FAKE_VIEW": "hall"}, "at_ticks": [120], "out": "snap"})
    seen = json.loads((root / "build" / "mcp" / "snap" / "shot_env.json").read_text())
    check(not failed and len(images) == 1 and base64.b64decode(images[0]["data"])[:4] == b"\x89PNG"
          and "200 x 100" in text, "snapshot: the picture as an image, its path and size")
    check(seen.get("PERDIA_HIDDEN") == "1" and seen.get("SDL_AUDIO_DRIVER") == "dummy" and seen.get("PERDIA_SNAP_AT") == "2"
          and seen.get("PERDIA_FAKE_VIEW") == "hall" and "PERDIA_APPROVE" not in seen and "PERDIA_TAPE" not in seen,
          "a run is hidden and silent, ticks become seconds, the caller's PERDIA_ variables never reach it")
    text, images, failed = c.call("snapshot", {"at_seconds": [3], "out": "snap"})
    check(not failed and len(images) == 1 and "shot_3.png" in text and "shot_2.png" not in text,
          "a folder named again is emptied first: only this call's picture comes back")
    for env, why in (({"PERDIA_SNAP": "x"}, "server's own"), ({"PERDIA_TAPE": "a"}, "server's own"),
                     ({"PERDIA_FAKE_VIEW": "a/b"}, "a slash"), ({"HOME": "x"}, "not PERDIA_")):
        text, _, failed = c.call("snapshot", {"env": env})
        check(failed and "refused" in text, f"snapshot env refused ({why})")
    text, _, failed = c.call("snapshot", {"scene": "nowhere"})
    check(failed and "no scene 'nowhere'" in text, "a scene that does not exist is refused")
    text, _, failed = c.call("picture_check", {"views": ["hall"]})
    check(not failed and "same" in text and "APPROVED" not in text, "picture_check runs with no PERDIA_APPROVE")
    text, _, failed = c.call("picture_check", {"views": ["porch"]})
    check(failed and "no view 'porch'" in text, "a view that does not exist is refused")
    # a time-out, and a cancellation: the stub's whole process group is gone after each
    start = time.monotonic()
    text, _, failed = c.call("build", {"target": "sleepy", "timeout_s": 1})
    check(failed and "timed out" in text and time.monotonic() - start < 10 and gone(pids / "cmake"),
          "a run past its time is stopped, its process gone")
    (pids / "cmake").unlink()
    c.next_id += 1
    cancelled = c.next_id
    c.send({"jsonrpc": "2.0", "id": cancelled, "method": "tools/call",
            "params": {"name": "build", "arguments": {"target": "sleepy"}, "_meta": META}})
    for _ in range(100):   # the stub has started when it has written its process id
        if (pids / "cmake").is_file() and (pids / "cmake").read_text():
            break
        time.sleep(0.05)
    c.send({"jsonrpc": "2.0", "method": "notifications/cancelled", "params": {"requestId": cancelled, "reason": "test"}})
    r = c.request("ping")
    check(r.get("id") == c.next_id and gone(pids / "cmake"), "a cancelled call: no answer, its process gone, ping answered")


# ---- the real programs ----------------------------------------------------------------------------

def built(build, gid):
    return (build / gid / f"perdia_{gid}").is_file()


def outside(build):
    """True (and says so) when the build folder is not inside the repository: the server refuses it."""
    if ROOT not in build.parents:
        print("skipped: the build folder", build, "is not inside", ROOT, "(the server works on folders inside it)")
        return True
    return False


def halls(build):
    if outside(build):
        return 77
    if not built(build, "halls") or not built(build, "labs"):
        print("skipped: halls and labs are not built in", build)
        return 77
    c = Client(ROOT)
    rel = os.path.relpath(build, ROOT)
    text, _, failed = c.call("list", {"what": "programs", "build": rel})
    check(not failed and "halls" in text and "labs" in text, "list programs names halls and labs")
    text, _, failed = c.call("list", {"what": "labs", "program": "labs", "build": rel})
    check(not failed and "materials" in text and "lit" in text, "list labs reads the LAB_DEFINE lines")
    text, _, failed = c.call("list", {"what": "playtest", "program": "halls", "build": rel})
    check(not failed and "seeker" in text and "exit" in text, "list playtest: halls' levels, goals, agents")
    text, _, failed = c.call("dump", {"program": "halls", "build": rel, "at": [300, 600], "match": "walkers.items[3]",
                                      "out": "check-dumps"})
    check(not failed and "PRINT" in text and "walkers.items[3]" in text, "dump of halls at ticks 300 and 600")
    text, _, failed = c.call("why", {"program": "halls", "build": rel, "rule": "any", "who": 3, "tick": 600})
    check(not failed and "WHY" in text, "why of walker 3 at 600")
    mcp = os.path.join(rel, "mcp", "check-dumps")
    text, _, failed = c.call("dump_diff", {"program": "halls", "build": rel, "a": f"{mcp}/world-300.txt",
                                           "b": f"{mcp}/world-600.txt"})
    check(not failed and "differences" in text, "dump_diff of 300 and 600")
    text, _, failed = c.call("playtest", {"program": "halls", "build": rel, "level": "halls", "goal": "exit",
                                          "agent": "seeker", "seeds": 1, "seconds": 20, "out": "check-playtest"})
    check(not failed and ".tape" in text, "a playtest of one seed")
    tape = next((ROOT / rel / "mcp" / "check-playtest").glob("*.tape"), None)
    if check(tape is not None, "the playtest wrote a tape"):
        text, _, failed = c.call("replay", {"program": "halls", "build": rel, "tape": str(tape)})
        check(not failed and "exit 0" in text, "its replay ends in the same World")
    c.close()
    return 0


def snapshot(build):
    if outside(build):
        return 77
    if not built(build, "labs"):
        print("skipped: labs is not built in", build)
        return 77
    c = Client(ROOT)
    text, images, failed = c.call("snapshot", {"program": "labs", "lab": "hello", "build": os.path.relpath(build, ROOT),
                                               "at_seconds": [1], "out": "check-snapshot", "longest": 480})
    c.close()
    if failed and ("GPU" in text or "exit 77" in text):
        print("skipped: no picture can be made here\n" + text)
        return 77
    check(not failed and len(images) == 1, "a hidden snapshot of the hello lab comes back as one image")
    if failed:
        print(text)
    return 0


def call(args):
    c = Client(pathlib.Path(args.root))
    text, images, failed = c.call(args.tool, json.loads(args.json), timeout=3600)
    print(text)
    for i, img in enumerate(images):
        folder = pathlib.Path(args.images)
        folder.mkdir(parents=True, exist_ok=True)
        (folder / f"image_{i}.png").write_bytes(base64.b64decode(img["data"]))
        print(f"[image {i}: {folder / f'image_{i}.png'}]")
    c.close()
    return 1 if failed else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("mode", choices=["quick", "halls", "snapshot", "call"])
    parser.add_argument("tool", nargs="?")
    parser.add_argument("json", nargs="?", default="{}")
    parser.add_argument("--work", default=str(ROOT / "build" / "mcp_check"))
    parser.add_argument("--build", default=str(ROOT / "build"))
    parser.add_argument("--root", default=".")
    parser.add_argument("--images", default="mcp_images")
    args = parser.parse_args()
    if args.mode == "call":
        return call(args)
    code = {"quick": lambda: quick(pathlib.Path(args.work).resolve()), "halls": lambda: halls(pathlib.Path(args.build).resolve()),
            "snapshot": lambda: snapshot(pathlib.Path(args.build).resolve())}[args.mode]()
    if FAILURES:
        print(f"{len(FAILURES)} failed")
        return 1
    return code or 0


if __name__ == "__main__":
    sys.exit(main())
