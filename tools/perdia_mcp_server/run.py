"""perdia_mcp_server/run.py: runs one program for a tool: no shell, a clean environment, a time limit.

Every tool of the server ends in run(): a list of words (never a shell line), a working folder, the
environment the server builds for it (clean_env), a time limit and a way to be stopped (a Job, which the
protocol's cancellation sets). The child is started in a NEW SESSION, so that on a time-out or a
cancellation the whole group (ninja and its compilers, ctest and its tests, a game) is killed, not only
the first program.

What the child may see of the caller's environment: everything but the PERDIA_ variables and SDL's choice
of video and audio driver, which are dropped (a person's shell may hold PERDIA_APPROVE, which would approve pictures, or PERDIA_TAPE, which
would write a tape somewhere). The server then sets what its runs always have: PERDIA_HIDDEN=1 (no
window on any screen: core/host.h, HIDDEN RUNS) and SDL_AUDIO_DRIVER=dummy (no sound), and each tool
adds its own variables.

The command line is returned as text a person could paste into a terminal (shell_line): the same
program, the same words, the same variables, so nothing a tool does is hidden.
"""
import os
import shlex
import signal
import subprocess
import threading
import time

# Variables every run gets, whatever the tool: no window, no sound.
ALWAYS = {"PERDIA_HIDDEN": "1", "SDL_AUDIO_DRIVER": "dummy"}
# SDL's choices of the caller's that are dropped too: a hidden run sets its video driver with override
# priority (core/host.c), but nothing of the caller's should pick a display or a sound device.
CALLER_DROPPED = {"SDL_VIDEODRIVER", "SDL_VIDEO_DRIVER", "SDL_AUDIODRIVER", "SDL_AUDIO_DRIVER", "SDL_AUDIO_DEVICE_NAME"}


class Stopped(Exception):
    """A run was cancelled by the client (notifications/cancelled): no answer is sent for it."""


class Job:
    """The handle of one tools/call: cancel() stops the program it is running now, and any it would start."""

    def __init__(self, progress=None):
        self.cancelled = threading.Event()
        self.progress = progress      # progress(done, total, message) or None: the client asked for none
        self._lock = threading.Lock()
        self._proc = None

    def attach(self, proc):
        with self._lock:
            self._proc = proc
            if self.cancelled.is_set():
                kill_group(proc)

    def detach(self):
        with self._lock:
            self._proc = None

    def cancel(self):
        self.cancelled.set()
        with self._lock:
            if self._proc is not None:
                kill_group(self._proc)


def kill_group(proc):
    """Ends the child's whole process group: SIGTERM, then SIGKILL after two seconds."""
    if proc.poll() is not None:
        return
    try:
        os.killpg(proc.pid, signal.SIGTERM)
    except (ProcessLookupError, PermissionError):
        return
    try:
        proc.wait(timeout=2)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except (ProcessLookupError, PermissionError):
            pass


def clean_env(extra=None):
    """The environment of a child: the server's own minus every PERDIA_ variable, plus ALWAYS and 'extra'."""
    env = {k: v for k, v in os.environ.items() if not k.startswith("PERDIA_") and k not in CALLER_DROPPED}
    env.update(ALWAYS)
    env.update(extra or {})
    return env


def shell_line(argv, cwd=None, env_extra=None):
    """The run as one line for a terminal: '(cd DIR &&) VAR=value ... program words'."""
    words = [f"{k}={shlex.quote(v)}" for k, v in sorted({**ALWAYS, **(env_extra or {})}.items())]
    words += [shlex.quote(str(a)) for a in argv]
    line = " ".join(words)
    return f"cd {shlex.quote(str(cwd))} && {line}" if cwd else line


def quiet(out):
    """The output without the sanitizers' "Suppressions used:" block, which a Debug build prints at every exit
    (src/core/sanitizer_suppressions.c): noise in an answer, kept in the log."""
    lines, kept, i = out.splitlines(keepends=True), [], 0
    while i < len(lines):
        if lines[i].startswith("-----") and i + 1 < len(lines) and lines[i + 1].startswith("Suppressions used:"):
            i += 2
            while i < len(lines) and not lines[i].startswith("-----"):
                i += 1
            i += 1
            continue
        kept.append(lines[i])
        i += 1
    return "".join(kept)


class Result:
    """What a run gave: its exit code (None when it was killed for its time), its output, its time."""

    def __init__(self, argv, cwd, env_extra, code, out, seconds, timed_out, log):
        self.argv, self.cwd, self.env_extra = argv, cwd, env_extra
        self.code, self.out, self.seconds, self.timed_out, self.log = code, out, seconds, timed_out, log

    @property
    def line(self):
        return shell_line(self.argv, self.cwd, self.env_extra)

    @property
    def ok(self):
        return self.code == 0 and not self.timed_out


def run(job, argv, cwd, timeout, env_extra=None, log=None, on_line=None, stdin_data=None):
    """Runs argv in cwd with clean_env(env_extra) for at most 'timeout' seconds.

    stdout and stderr are read together, line by line (on_line(line) is told of each: a build's progress),
    kept in memory and, when 'log' is a path, written there too. Raises Stopped when the job was
    cancelled; a time-out is not an exception: the Result says timed_out and its code is None.
    """
    if job.cancelled.is_set():
        raise Stopped()
    env = clean_env(env_extra)
    start = time.monotonic()
    try:
        proc = subprocess.Popen([str(a) for a in argv], cwd=str(cwd), env=env, stdin=subprocess.PIPE if stdin_data else subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True)
    except OSError as e:
        return Result(argv, cwd, env_extra, 127, f"cannot start {argv[0]}: {e}\n", 0.0, False, log)
    job.attach(proc)
    lines = []
    timed_out = threading.Event()

    def reader():
        for raw in proc.stdout:
            text = raw.decode("utf-8", errors="replace")
            lines.append(text)
            if on_line is not None:
                on_line(text.rstrip("\n"))

    t = threading.Thread(target=reader, daemon=True)
    t.start()
    if stdin_data:
        try:
            proc.stdin.write(stdin_data)
            proc.stdin.close()
        except OSError:
            pass
    try:
        proc.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        timed_out.set()
        kill_group(proc)
        proc.wait()
    t.join(timeout=5)
    job.detach()
    # A child that left grandchildren behind (a test's program) is not waited for: the group goes now.
    try:
        os.killpg(proc.pid, signal.SIGKILL)
    except (ProcessLookupError, PermissionError):
        pass
    if job.cancelled.is_set():
        raise Stopped()
    out = "".join(lines)
    if log is not None:
        os.makedirs(os.path.dirname(log), exist_ok=True)
        with open(log, "w", encoding="utf-8") as f:
            f.write(f"# {shell_line(argv, cwd, env_extra)}\n{out}")
    seconds = time.monotonic() - start
    return Result(argv, cwd, env_extra, None if timed_out.is_set() else proc.returncode, quiet(out), seconds,
                  timed_out.is_set(), log)
