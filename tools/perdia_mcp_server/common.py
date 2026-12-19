"""perdia_mcp_server/common.py: what every tool's answer is made of.

An answer is MCP content: text blocks and image blocks. Every answer starts with the command line it ran
("$ cd ... && PERDIA_... program words"), so a person can run the same thing; then the exit code and its
meaning; then as little output as says what happened (trim: the first lines and where the rest is). Long
output stays in a file under <build>/mcp/ and the answer names it.
"""
import base64
import re
import threading

from . import png
from .project import Refused

# One run on the GPU at a time from this server (a snapshot, a picture check, a budget run): the
# machine's GPU is shared with the desktop, and two hidden windows at once only make both slower.
GPU = threading.Lock()

# The GPU guard of the machine (or a person) closed the program: said in plain words.
GUARD = "Quit requested from outside"


def text(s):
    return {"type": "text", "text": s}


def image(project, path, longest):
    """[an image block of the picture at 'path' shrunk to 'longest' pixels, and a line naming the file]."""
    try:
        data, w, h, ow, oh = png.small_copy(path, longest)
    except (OSError, ValueError) as e:
        return [text(f"{project.shown(path)}: cannot be read ({e})")]
    size = f"{w} x {h}" if (w, h) == (ow, oh) else f"{w} x {h}, shrunk from {ow} x {oh}"
    return [text(f"picture {project.shown(path)} ({size})"),
            {"type": "image", "data": base64.b64encode(data).decode("ascii"), "mimeType": "image/png"}]


def trim(s, max_lines, where=None):
    """The first max_lines lines of 's'; a last line says how many were left out (and where they are)."""
    lines = s.rstrip("\n").splitlines()
    if len(lines) <= max_lines:
        return "\n".join(lines)
    more = f"... {len(lines) - max_lines} more lines" + (f" in {where}" if where else " (ask for more: max_lines)")
    return "\n".join(lines[:max_lines] + [more])


def tail(s, n):
    return "\n".join(s.rstrip("\n").splitlines()[-n:])


def head(project, res, meanings=None):
    """The first lines of an answer: the command line, and how it ended (with the code's meaning)."""
    lines = [f"$ {res.line}"]
    if res.timed_out:
        lines.append(f"timed out after {res.seconds:.0f} s: the program and its children were stopped")
    else:
        meaning = (meanings or {}).get(res.code, "")
        lines.append(f"exit {res.code}{': ' + meaning if meaning else ''} ({res.seconds:.1f} s)")
    if res.out and GUARD in res.out:
        lines.append("note: the program was closed from outside: the machine's GPU guard closes programs when video "
                     "memory runs low. Wait for the GPU to be free and try once more.")
    if res.log:
        lines.append(f"log: {project.shown(res.log)}")
    return "\n".join(lines)


def timeout_of(args, default, most):
    return min(int(args.get("timeout_s", default)), most)


def refused(name, e):
    return [text(f"{name}: refused: {e}")], True


def matching(s, pattern):
    """The lines of 's' with 'pattern' in them (a plain substring, not a pattern language)."""
    return "\n".join(line for line in s.splitlines() if pattern in line)


def schema(props, required=()):
    return {"type": "object", "properties": props, "required": list(required), "additionalProperties": False}


# Arguments several tools take, written once.
BUILD = {"type": "string", "description": "the build folder, relative to the repository (default build)"}
PROGRAM = {"type": "string", "description": "the program: a game's id (halls, labs, starter_game, a game's own), its "
           "file name or its folder's name; default the build's first game (the list tool: what=programs)"}
TIMEOUT = {"type": "integer", "minimum": 1, "maximum": 3600, "description": "seconds before the run is stopped"}
MAX_LINES = {"type": "integer", "minimum": 1, "maximum": 5000, "description": "the most lines of output in the answer"}
SEED = {"type": "integer", "minimum": 0, "maximum": 2 ** 53, "description": "the setup's seed"}
OUT = {"type": "string", "description": "a folder name for the files, made under <build>/mcp/ (default: a new one)"}

PART = re.compile(r"^[A-Za-z0-9_.\[\]]{1,128}$")


def part_path(value):
    if not PART.match(value):
        raise Refused("part is a path into the World such as walkers.items[7] (letters, digits, _ . [ ])")
    return value
