#!/usr/bin/env python3
"""tools/api_index.py: the API reference (docs/reference/), built from the headers.

Every public header of the engine (src/<layer>/*.h) is read for what a user of
it needs, and written out as one page per header (docs/reference/<layer>/<name>.md),
one index page per layer (docs/reference/<layer>.md) and a front page
(docs/reference/README.md, the layers and the engine's parts). The pages are
generated: change a header's comments, never a page.

    tools/api_index.py --write     write the pages again (after changing a header)
    tools/api_index.py --check     (the default) fail if any page differs from what the
                                   headers say: the reference cannot go stale
    tools/api_index.py --missing   list the public functions and types with no comment
                                   (a help for writing comments; never fails)

The check is ctest's "engine.api_reference"; the parser's own test is
tests/check_api_index.py ("engine.api_index_parse").

WHAT IS READ (the header convention, docs/MAKING_A_GAME.md):
  1. The opening block comment. Its first paragraph is "<layer>/<name>.h: <job>";
     the paragraphs after it are the header's prose (purpose, users, pattern,
     ownership).
  2. In that block, a paragraph starting with the line "Example:", followed by
     C code indented by 4 spaces: the page shows it as a code block. The
     line may name where the code comes from, before or after the colon:
     "Example (from halls/game/world.c):" or "Example: (from halls/game/level.c)".
  3. Each declaration (function, type, constant enum, variable) with the
     comment DIRECTLY above it (// or /* */, no blank line between). A
     comment covers the declarations that follow it with no blank line, so one
     comment can explain a group of functions.
  4. A struct's or enum's body is shown as written, each comment inside it
     pressed onto one line, blank lines dropped: the fields and their trailing
     comments, compactly.
A header not written to the convention still gets its page: what has no
comment says so, and a header with no Example has no Example section.

HOW: the text is scanned once (scan()) into code with the comments and
preprocessor lines blanked out (same length, so offsets and line numbers still
match the file), a list of comments and a list of preprocessor lines. The code
is cut into top-level declarations (chunks()); each is classified (classify())
and given the comment run above it. #if / #ifdef around a declaration is
noted on it. Plain Python, no libraries: it runs wherever the tests run.
"""
import bisect
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "src"
OUT = ROOT / "docs" / "reference"

# The layers, in the order of ARCHITECTURE.md's table, with one line on each.
LAYERS = [
    ("core", "the App and main loop, the event bus, randomness, maths, hashes and noise, paths, tuning, snapshots, the benchmark, the start-up checks"),
    ("render", "the GPU renderer and its post-effects, textures and shaders, the vector font, neon lines, sprites and pictures, a 2D camera, particles, backdrops"),
    ("render3d", "3D views drawn through the 2D renderer: vectors, cameras, painter's sorting, meshes, clipping, orientation, particles, fog, sky, lands; the lit depth pass, posed shapes and the world toolset's props"),
    ("physics", "world building that knows no game: land, blocks, tile maps, generated maps and lands, flow fields, aiming, 2D shots, 3D collisions, scattering"),
    ("input", "keyboard, gamepad and mouse turned into the game's actions and axes, rebinding"),
    ("audio", "the mixer, the synth, WAV and OGG music, events turned into sounds"),
    ("ui", "menus, toasts, the theme, HUD anchors and bars, inventory, speech, minimap, radar, reticle"),
    ("systems", "the save file, key-value files, score tables, achievements, stats, the weapon rack, the record of changes to a world, line parsing, the run's rules; the walking map and the world toolset's doors, pickups, barrels and walkers"),
    ("states", "the screens round the game: title, launch, play, pause, settings, controls, achievements, high scores, name entry, demo, how to play"),
]

# The engine's parts (docs/RESTRUCTURE_PLAN.md), each with one line on it. Which
# part a header is in comes from tools/check_parts.py --list (the same table the
# build's source lists and the layering test engine.parts use), so it is said once.
PARTS = [
    ("core", "the arcade shell every game uses: the App, input, sound, saves, menus and screens, the renderer"),
    ("2d", "side views, top-down rooms and fixed shooters: land, blocks, tile maps, flow fields, 2D shots, the 2D camera and shapes"),
    ("3d", "any game drawn in perspective: 3D views and meshes, painter's sorting, 3D collisions and aiming, height maps, radar and minimap"),
    ("fps", "the first-person part: the lit depth pass, posed solid shapes and props, brushes and traces, movers, the walking body, the walking map, doors, pickups, barrels, walkers"),
]
_PART_OF = None


def part_of(rel):
    """The part a header (as "layer/name.h") belongs to, as tools/check_parts.py
    --list says; "core" for a header it does not name."""
    global _PART_OF
    if _PART_OF is None:
        _PART_OF = {}
        tool = ROOT / "tools" / "check_parts.py"
        if tool.exists():
            listing = subprocess.run([sys.executable, "-B", str(tool), "--list"], capture_output=True,
                                     text=True, check=True).stdout
            for ln in listing.splitlines():
                words = ln.split()
                if len(words) == 2:
                    _PART_OF[words[0]] = words[1]
    return _PART_OF.get(rel, "core")


# ---- Scanning ---------------------------------------------------------------

class Comment:
    """One comment: where it is, and its text without the comment markers.
    own_line is true when nothing but blanks comes before it on its line."""
    def __init__(self, start, end, line, end_line, text, own_line, slashes):
        self.start, self.end, self.line, self.end_line = start, end, line, end_line
        self.text, self.own_line, self.slashes = text, own_line, slashes


def comment_text(raw):
    """A comment's lines without '/*', '*/', '//' and the ' * ' margin."""
    if raw.startswith("//"):
        return re.sub(r"^//+ ?", "", raw).rstrip()
    body = raw[2:-2]
    lines = body.split("\n")
    out = []
    for i, ln in enumerate(lines):
        if i == 0:
            ln = re.sub(r"^\*+", "", ln)           # the second '*' of '/**'
            ln = ln[1:] if ln.startswith(" ") else ln
        else:
            ln = re.sub(r"^\s*\*(?!/) ?", "", ln) if re.match(r"^\s*\*", ln) else ln.strip() and ln
        out.append(ln.rstrip())
    out = [ln for ln in out if not re.fullmatch(r"\s*[=*]{3,}\s*", ln)]   # ==== rules
    while out and not out[0].strip():
        out.pop(0)
    while out and not out[-1].strip():
        out.pop()
    return "\n".join(out)


def scan(text):
    """(code, comments, pp): code is text with comments and preprocessor lines
    replaced by spaces (newlines kept); pp is a list of (line, directive text)."""
    code = list(text)
    comments, pp = [], []
    i, n = 0, len(text)
    line_start = True

    def blank(a, b):
        for k in range(a, b):
            if code[k] != "\n":
                code[k] = " "

    def take_comment(i):
        """Reads the comment starting at i; returns where it ends."""
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
        else:
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
        ls = text.rfind("\n", 0, i) + 1
        own = text[ls:i].strip() == ""
        comments.append(Comment(i, j, line_of(text, i), line_of(text, max(i, j - 1)),
                                comment_text(text[i:j]), own, text.startswith("//", i)))
        blank(i, j)
        return j

    while i < n:
        ch = text[i]
        if line_start and ch == "#":
            j, parts = i, []
            while j < n:
                if text.startswith("/*", j) or text.startswith("//", j):
                    j = take_comment(j)
                    continue
                if text[j] == "\n":
                    if text[j - 1] == "\\":
                        j += 1
                        continue
                    break
                parts.append(text[j])
                j += 1
            pp.append((line_of(text, i), " ".join("".join(parts).replace("\\\n", " ").split())))
            blank(i, j)
            i = j
            continue
        if ch == "\n":
            line_start = True
            i += 1
            continue
        if ch in " \t\r":
            i += 1
            continue
        line_start = False
        if text.startswith("/*", i) or text.startswith("//", i):
            i = take_comment(i)
            continue
        if ch in "\"'":
            j = i + 1
            while j < n and text[j] != ch and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            i = j + 1
            continue
        i += 1
    return "".join(code), comments, pp


_LINE_CACHE = {}


def line_of(text, offset):
    """The 1-based line of an offset in text."""
    key = id(text)
    if key not in _LINE_CACHE or _LINE_CACHE[key][0] is not text:
        _LINE_CACHE[key] = (text, [m.start() for m in re.finditer("\n", text)])
    return bisect.bisect_left(_LINE_CACHE[key][1], offset) + 1


def chunks(code):
    """The top-level declarations of code, as (start, end) offsets: each ends at
    a ';' outside braces, or at the '}' that ends a function's body."""
    out, depth, start = [], 0, None
    i, quote = -1, None
    while i + 1 < len(code):
        i += 1
        ch = code[i]
        if quote:   # inside a string or character literal: nothing counts
            if ch == "\\":
                i += 1
            elif ch == quote or ch == "\n":
                quote = None
            continue
        if start is None and not ch.isspace():
            start = i
        if ch in "\"'":
            quote = ch
        elif ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                head = code[start:i].split("{", 1)[0]
                if ")" in head and not re.match(r"\s*(typedef|struct|enum|union)\b", head) and "=" not in head:
                    out.append((start, i + 1))
                    start = None
        elif ch == ";" and depth == 0:
            out.append((start, i + 1))
            start = None
    return out


# ---- Reading one header ----------------------------------------------------

class Entry:
    """One item of a header's page: a declaration (or a group of them under one
    comment), or a section rule ("---- Name ----") that heads what follows.
    comment is the text directly above (None: none); noted is true when a
    trailing comment on the declaration's line explains it instead."""
    def __init__(self, kind, names, decls, comment, line, end_line, condition=None, inline=False):
        self.kind, self.names, self.decls, self.comment = kind, names, decls, comment
        self.line, self.end_line, self.condition, self.inline = line, end_line, condition, inline
        self.noted = False


class Header:
    """What a header says: its job, prose, Example, entries and macros."""
    def __init__(self, rel):
        self.rel, self.job, self.prose, self.example = rel, None, "", None
        self.example_source = None   # the Example line's note in brackets ("from halls/game/level.c")
        self.entries, self.macros = [], []


def flat(s):
    """A declaration on one line, the way it would be written on one line."""
    s = " ".join(s.split())
    return re.sub(r"\s+\)", ")", re.sub(r"\(\s+", "(", s))


def paragraphs(lines):
    """Lists of lines, split at blank lines."""
    paras, cur = [], []
    for ln in lines:
        if ln.strip():
            cur.append(ln)
        elif cur:
            paras.append(cur)
            cur = []
    if cur:
        paras.append(cur)
    return paras


def split_opening(text, rel):
    """(job, prose, example) from an opening block's text."""
    lines = text.split("\n")
    paras = paragraphs(lines)
    if not paras:
        return None, "", None, None
    job = " ".join(ln.strip() for ln in paras[0])
    job = re.sub(r"^" + re.escape(rel) + r"\s*:\s*", "", job)
    job = re.sub(r"^[\w/.]+\.h\s*:\s*", "", job)   # a path written another way
    # The rest, line by line, with the Example paragraph taken out.
    i = 0
    while i < len(lines) and not lines[i].strip():
        i += 1
    while i < len(lines) and lines[i].strip():
        i += 1
    rest, example, source = [], None, None
    while i < len(lines):
        if example is None and EXAMPLE_LINE.match(lines[i]):
            head, i = [lines[i].strip()], i + 1
            while i < len(lines) and lines[i].strip() and not lines[i].startswith("    ") and head[-1].count("(") > head[-1].count(")"):
                head.append(lines[i].strip())   # a note in brackets that runs onto more lines
                i += 1
            source = example_note(" ".join(head))
            code = []
            while i < len(lines) and (not lines[i].strip() or lines[i].startswith("    ")):
                code.append(lines[i][4:])
                i += 1
            while code and not code[-1].strip():
                code.pop()
            example = "\n".join(code) or None
            continue
        rest.append(lines[i])
        i += 1
    return job or None, "\n".join(rest).strip("\n"), example, source


# The line that opens the Example paragraph, in each form a header uses:
# "Example:", "Example: (from halls/game/level.c)", "Example (from halls/game/world.c):",
# a note in brackets running onto the next lines.
EXAMPLE_LINE = re.compile(r"Example\s*[:(]")


def example_note(head):
    """The note in brackets of an Example line ('from halls/game/world.c'), or None."""
    m = re.search(r"\((.*)\)", head)
    return " ".join(m.group(1).split()) if m else None


def conditions(pp):
    """[(line, stack)]: the #if stack in force from each directive's line on.
    The include guard (#ifndef X then #define X, outside any #if) is left out."""
    out, stack = [], []
    for k, (line, d) in enumerate(pp):
        m = re.match(r"#\s*(\w+)\s*(.*)", d)
        if not m:
            continue
        word, arg = m.group(1), m.group(2).strip()
        if word in ("if", "ifdef", "ifndef"):
            guard = (word == "ifndef" and not stack and k + 1 < len(pp)
                     and re.fullmatch(r"#\s*define\s+" + re.escape(arg), pp[k + 1][1]) is not None)
            stack.append(None if guard else d)
        elif word == "elif" and stack:
            stack[-1] = d
        elif word == "else" and stack and stack[-1] is not None:
            stack[-1] = "#else of " + stack[-1]
        elif word == "endif" and stack:
            stack.pop()
        out.append((line, tuple(s for s in stack if s is not None)))
    return out


def condition_at(conds, line):
    """The #if conditions around a line, as Markdown, or None."""
    k = bisect.bisect_right([c[0] for c in conds], line) - 1
    if k < 0 or not conds[k][1]:
        return None
    return " and ".join("`" + s + "`" for s in conds[k][1])


def is_rule(c):
    """A section rule: a one-line comment like '---- Services ----'."""
    return (c.own_line and "\n" not in c.text
            and re.fullmatch(r"[-=]{2,}\s*\S.*?\s*[-=]{2,}", c.text.strip()) is not None)


def rule_title(c):
    return re.sub(r"^[-=]+\s*|\s*[-=]+$", "", c.text.strip())


def comment_above(comments, lines, line, floor):
    """The run of own-line comments directly above 'line' (no blank line in
    between), none starting before offset 'floor'; their text, or None."""
    run, want = [], line - 1
    for c in reversed(comments):
        if c.start < floor:
            break
        if c.line >= line or not c.own_line:
            continue
        gap = lines[c.end_line:want]   # the lines between (0-based slice)
        if any(not g.strip() for g in gap) or is_rule(c):
            break
        run.insert(0, c)
        want = c.line - 1
    text = ""
    for k, c in enumerate(run):
        if c.text.strip():   # '//' lines run together; separate comments are paragraphs
            sep = "\n" if k and c.slashes and run[k - 1].slashes else "\n\n"
            text += (sep if text else "") + c.text
    return text or None


def pressed(text, comments, start, end):
    """text[start:end] as written, each comment in it on one line, blank lines
    dropped: a struct or an enum shown compactly."""
    out, pos = [], start
    for c in comments:
        if c.start < start or c.start >= end:
            continue
        out.append(text[pos:c.start])
        body = " ".join(c.text.split())
        out.append(("// " + body) if c.slashes else ("/* " + body + " */"))
        pos = c.end
    out.append(text[pos:end])
    return "\n".join(ln.rstrip() for ln in "".join(out).split("\n") if ln.strip())


def classify(t):
    """(kind, names) of one top-level declaration (on one line), or None to
    leave it out. kind: type, constant (an enum with no name), function, variable."""
    if re.match(r"(_Static_assert|static_assert)\b", t):
        return None
    if t.startswith("typedef"):
        if "{" in t:
            m = re.match(r"\}\s*\**\s*(\w+)", t[t.rfind("}"):])   # the last '}': a struct may hold one
            return ("type", [m.group(1)]) if m else None
        m = re.search(r"\(\s*\*\s*(\w+)\s*\)", t)
        if m:
            return "type", [m.group(1)]
        m = re.search(r"(\w+)\s*(\[[^\]]*\]\s*)*;$", t)
        return ("type", [m.group(1)]) if m else None
    m = re.match(r"enum\s*\{(.*)\}", t)
    if m:
        body = re.sub(r"\([^()]*\)", "", m.group(1))
        return "constant", re.findall(r"(?:^|,)\s*([A-Za-z_]\w*)", body)
    m = re.match(r"(?:struct|union|enum)\s+(\w+)\s*\{", t)
    if m:
        return "type", [m.group(1)]
    if re.match(r"(struct|union|enum)\s+\w+\s*;$", t):
        return None   # a bare forward declaration
    before_eq = t.split("=", 1)[0]
    if "(" in before_eq:
        head = t.split("{", 1)[0]
        m = re.match(r"[^(]*\(\s*\*\s*(\w+)\s*\)\s*\(", head)
        if m:
            return "variable", [m.group(1)]
        before = head.split("(", 1)[0].strip()
        if re.fullmatch(r"[A-Z0-9_]+", before):
            return None   # a macro used as a list (an X-macro line), not a function
        m = re.search(r"(\w+)\s*$", before)
        return ("function", [m.group(1)]) if m else None
    m = re.match(r"[^=;\[]*?(\w+)\s*(\[[^\]]*\]\s*)*(=|;)", t)
    return ("variable", [m.group(1)]) if m else None


def make_entry(text, code, comments, lines, conds, start, end, floor):
    """The Entry of the declaration at text[start:end], or None."""
    flat_raw = flat(code[start:end])
    kind_names = classify(flat_raw)
    if kind_names is None:
        return None
    kind, names = kind_names
    line, end_line = line_of(text, start), line_of(text, end - 1)
    comment = comment_above([c for c in comments if c.end <= start], lines, line, floor)
    trailing = [c for c in comments if c.start >= end and c.line == end_line and not c.own_line]
    if kind in ("type", "constant"):
        decl = pressed(text, comments, start, end)
        if trailing:
            decl += "   /* " + " ".join(trailing[0].text.split()) + " */"
    else:
        body = kind == "function" and "{" in flat_raw
        decl = flat(code[start:end].split("{", 1)[0]) if body else flat_raw
        if not body and any(start <= c.start < end for c in comments):
            decl = pressed(text, comments, start, end)   # comments among the parameters
        if body:
            decl += " { ... }"
        if trailing:
            decl += "   /* " + " ".join(trailing[0].text.split()) + " */"
    inline = kind == "function" and ("inline" in flat_raw.split("(", 1)[0] or "{" in flat_raw)
    e = Entry(kind, names, [decl], comment, line, end_line, condition_at(conds, line), inline)
    e.noted = bool(trailing)   # a trailing comment explains it, in the code block
    return e


def joins_group(last, e, lines):
    """Whether e (no comment above it) belongs to the explained group 'last'
    right above it: same kind, no blank line between, same #if."""
    return (e.comment is None and last is not None and last.kind == e.kind
            and e.kind in ("function", "variable") and (last.comment is not None or last.noted)
            and last.condition == e.condition
            and all(g.strip() for g in lines[last.end_line:e.line - 1]))


def read_header(text, rel):
    """Parses one header's text into a Header (rel: its path from src/)."""
    h = Header(rel)
    code, comments, pp = scan(text)
    lines = text.split("\n")
    floor = 0
    if comments and not comments[0].slashes and text[:comments[0].start].strip() == "":
        floor = comments[0].end
        h.job, h.prose, h.example, h.example_source = split_opening(comments[0].text, rel)
    conds = conditions(pp)
    spans = chunks(code)
    rules = [Entry("section", [rule_title(c)], [], None, c.line, c.line)
             for c in comments if c.start >= floor and is_rule(c)]
    decls, prev_end = [], floor
    for start, end in spans:
        e = make_entry(text, code, comments, lines, conds, start, end, max(prev_end, floor))
        prev_end = end
        if e is None:
            continue
        last = decls[-1] if decls else None
        if joins_group(last, e, lines) and not any(last.line < r.line < e.line for r in rules):
            last.names += e.names
            last.decls += e.decls
            last.end_line = e.end_line
            last.noted = last.noted or e.noted
            continue
        decls.append(e)
    h.entries = sorted(merge_types(decls) + rules, key=lambda x: x.line)
    h.macros = read_macros(text, comments, pp, conds, lines, spans, floor)
    return h


def merge_types(items):
    """A type named twice (a forward 'typedef struct X X;' and the struct
    later) is shown once: where it is defined, with whichever comment it has."""
    out, seen = [], {}
    for e in items:
        if e.kind == "type" and e.names[0] in seen:
            first = seen[e.names[0]]
            if "{" in e.decls[0] or "{" not in first.decls[0]:
                first.decls, first.line = e.decls, e.line
                first.comment = e.comment or first.comment
                first.condition = e.condition
            continue
        if e.kind == "type":
            seen[e.names[0]] = e
        out.append(e)
    return out


def read_macros(text, comments, pp, conds, lines, spans, floor):
    """[(definition, comment, condition)] for each #define a user may use:
    not the include guard, not inside a declaration, not #undef'd later."""
    undone = set(re.findall(r"#\s*undef\s+(\w+)", "\n".join(d for _, d in pp)))
    out, starts = [], [0]
    for ln in lines:
        starts.append(starts[-1] + len(ln) + 1)
    for k, (line, d) in enumerate(pp):
        m = re.match(r"#\s*define\s+(\w+)", d)
        if not m or m.group(1) in undone:
            continue
        g = re.match(r"#\s*ifndef\s+(\w+)$", pp[k - 1][1]) if k > 0 else None
        if g and g.group(1) == m.group(1):
            continue   # the include guard
        offset = starts[line - 1]
        if any(s <= offset < e for s, e in spans):
            continue
        above = comment_above([c for c in comments if c.end <= offset], lines, line, floor)
        trail = [c for c in comments if c.line == line and not c.own_line]
        comment = " ".join((above or (trail[0].text if trail else "")).split()) or None
        definition = d if len(d) <= 120 else d[:117] + "..."
        out.append((definition, comment, condition_at(conds, line)))
    return out


# ---- Writing the pages -------------------------------------------------------

def slugger():
    """A function giving each heading of a page its anchor, the way GitHub and
    GitLab make them (lower case, punctuation dropped, spaces to '-', a repeat
    numbered -1, -2...)."""
    used = {}

    def slug(heading):
        s = re.sub(r"[^\w\- ]", "", heading.lower()).replace(" ", "-")
        n = used.get(s, 0)
        used[s] = n + 1
        return s if n == 0 else f"{s}-{n}"
    return slug


def escape(s):
    """Prose made safe for Markdown: a '*' or '<' in C prose is not markup."""
    return s.replace("&", "&amp;").replace("<", "&lt;").replace("*", "\\*")


def md_prose(text):
    """A comment's prose as Markdown. A paragraph of plain lines is joined; a
    paragraph starting '- ' stays a list; one with indented or aligned lines (a
    table, code) is kept exactly, in a text block."""
    out = []
    for para in paragraphs(text.split("\n")):
        if re.match(r"(- |\d+\. )", para[0]):
            out.append("\n".join(escape(ln.rstrip()) for ln in para))
            continue
        # Runs of plain lines and of laid-out lines (indented, or aligned in columns).
        runs = []
        for ln in para:
            pre = ln.startswith(" ") or re.search(r"\S   +\S", ln) is not None
            if runs and runs[-1][0] == pre:
                runs[-1][1].append(ln)
            else:
                runs.append((pre, [ln]))
        for pre, run in runs:
            if pre:
                cut = min(len(ln) - len(ln.lstrip(" ")) for ln in run)
                out.append("```text\n" + "\n".join(ln[cut:].rstrip() for ln in run) + "\n```")
            else:
                joined = escape(" ".join(ln.strip() for ln in run))
                out.append(("\\" + joined) if joined[0] in "#>+=" else joined)
    return "\n\n".join(out)


KIND_TITLE = {"type": "Types", "constant": "Constants", "function": "Functions", "variable": "Variables"}


def entry_heading(e):
    names = e.names if len(e.names) <= 4 else e.names[:3] + ["..."]
    return ", ".join("`" + n + "`" if n != "..." else n for n in names)


def header_page(h, layer):
    """The Markdown page of one parsed header, and {name: anchor} for its names."""
    slug = slugger()
    name = h.rel.split("/")[1]
    title = f"# `{h.rel}`: {escape(h.job)}" if h.job else f"# `{h.rel}`"
    slug(title[2:])
    body, anchors, toc = [], {}, {k: [] for k in KIND_TITLE}
    if h.prose:
        body += ["## About", "", md_prose(h.prose), ""]
        slug("About")
    if h.example:
        body += ["## Example", ""]
        m = re.fullmatch(r"from ([\w./-]+\.[ch])", h.example_source or "")
        # A source named from the repository's top (halls/game/world.c, tests/...)
        # or, for the engine's own files, from src/ (core/app.c).
        target = None
        if m:
            target = m.group(1) if (ROOT / m.group(1)).exists() else (
                "src/" + m.group(1) if (SRC / m.group(1)).exists() else None)
        if target:
            body += [f"From [`{m.group(1)}`](../../../{target}):", ""]
        elif m:
            body += [f"From `{m.group(1)}`:", ""]
        elif h.example_source:
            body += [f"*({escape(h.example_source)})*", ""]
        body += ["```c", h.example, "```", ""]
        slug("Example")
    if any(e.kind != "section" for e in h.entries):
        body += ["## Declarations", ""]
        slug("Declarations")
    for e in h.entries:
        if e.kind == "section":
            body += [f"**{escape(e.names[0])}**", ""]
            continue
        heading = entry_heading(e)
        anchor = slug(heading)
        for n in e.names:
            anchors.setdefault(n, anchor)
            toc[e.kind].append((n, anchor))
        body += [f"### {heading}", ""]
        if e.comment:
            body += [md_prose(e.comment), ""]
        elif not e.noted:
            body += ["*No comment in the header.*", ""]
        notes = []
        if e.inline:
            notes.append("static inline: its body is in the header")
        if e.condition:
            notes.append("only under " + e.condition)
        if notes:
            body += ["*(" + "; ".join(notes) + ")*", ""]
        body += ["```c", "\n".join(e.decls), "```", ""]
    if h.macros:
        body += ["## Macros", ""]
        slug("Macros")
        for definition, comment, condition in h.macros:
            line = f"- `{definition}`"
            if condition:
                line += f" (only under {condition})"
            if comment:
                line += ": " + escape(comment)
            body.append(line)
        body.append("")
    head = [title, "",
            f"[Source](../../../src/{h.rel}) · layer [`{layer}`](../{layer}.md) · part `{part_of(h.rel)}` · "
            f"[the reference](../README.md). Generated by `tools/api_index.py --write` from the header: change the "
            f"header, not this page.", ""]
    contents = [("About", "about")] if h.prose else []
    contents += [("Example", "example")] if h.example else []
    lines = ["- " + " · ".join(f"[{t}](#{a})" for t, a in contents)] if contents else []
    for kind, title_ in KIND_TITLE.items():
        if toc[kind]:
            lines.append(f"- {title_}: " + ", ".join(f"[`{n}`](#{a})" for n, a in toc[kind]))
    if h.macros:
        lines.append("- [Macros](#macros): " + ", ".join(
            "`" + re.match(r"#\s*define\s+(\w+)", d).group(1) + "`" for d, _, _ in h.macros))
    if lines:
        head += ["**Contents**", ""] + lines + [""]
    if not h.job:
        head += ["*This header has no opening comment saying its job.*", ""]
    return "\n".join(head + body).rstrip() + "\n", anchors, toc


def headers(layer):
    """The public headers of a layer, in name order."""
    return sorted((SRC / layer).glob("*.h"))


def cell(s):
    return escape(s or "").replace("|", "\\|")


def layer_page(layer, about, parsed):
    """The index page of a layer: a table of its headers, then each header's names."""
    out = [f"# `src/{layer}/`: {about}", "",
           "Generated by `tools/api_index.py --write` from the headers: change a header, then run it. Each header has "
           "its own page; [the reference's front page](README.md) lists the layers and the parts, and "
           "[ARCHITECTURE.md](../../ARCHITECTURE.md) says how they fit.", "",
           "| Header | Part | Its job |", "|---|---|---|"]
    for h, _, _ in parsed:
        page = h.rel.replace(".h", ".md")
        out.append(f"| [`{h.rel}`]({page}) | {part_of(h.rel)} | {cell(h.job)} |")
    out.append("")
    for h, _, toc in parsed:
        page = h.rel.replace(".h", ".md")
        out += [f"## [`{h.rel}`]({page})", ""]
        if h.job:
            out += [escape(h.job), ""]
        for kind, title in KIND_TITLE.items():
            if toc[kind]:
                out.append(f"- {title}: " + ", ".join(f"[`{n}`]({page}#{a})" for n, a in toc[kind]))
        if any(toc.values()):
            out.append("")
    return "\n".join(out).rstrip() + "\n"


PART_NEEDS = {"core": "nothing", "2d": "core", "3d": "core", "fps": "core, 3d"}


def index_page(all_parsed):
    """The front page: the layers, then the same headers by part."""
    out = ["# The API reference", "",
           "Every public header of the engine (`src/`), read from its comments: its job and prose, its Example, and "
           "each type, constant and function with its declaration and the comment above it. One page per header "
           "(`docs/reference/<layer>/<name>.md`), one index page per layer. Generated by `tools/api_index.py "
           "--write`; ctest's `engine.api_reference` fails when a page differs from what the headers say.", "",
           "To find a function: `grep -rn 'fog3_linear' docs/reference/` (each declaration is on one line, in a "
           "`c` block), or open the layer's page. How to use the parts together is in "
           "[the guide](../MAKING_A_GAME.md); how the layers depend on each other in "
           "[ARCHITECTURE.md](../../ARCHITECTURE.md).", "",
           "## By layer", "",
           "| Layer | Headers | Functions | What it holds |", "|---|---|---|---|"]
    for layer, about in LAYERS:
        parsed = all_parsed[layer]
        funcs = sum(len(toc["function"]) for _, _, toc in parsed)
        out.append(f"| [`{layer}`]({layer}.md) | {len(parsed)} | {funcs} | {about} |")
    out += ["", "## By part", "",
            "The engine's parts (docs/RESTRUCTURE_PLAN.md): what a kind of game reads. A part needs only the parts "
            "named beside it. Which part a header is in comes from `tools/check_parts.py --list`.", "",
            "| Part | Needs | What it is for | Headers |", "|---|---|---|---|"]
    for part, about in PARTS:
        names = [h.rel for layer, _ in LAYERS for h, _, _ in all_parsed[layer] if part_of(h.rel) == part]
        links = ", ".join(f"[`{r}`]({r.replace('.h', '.md')})" for r in names)
        out.append(f"| **{part}** | {PART_NEEDS[part]} | {about} | {links} |")
    return "\n".join(out) + "\n"


def parse_all():
    """{layer: [(Header, anchors, toc)]} for every public header."""
    result = {}
    for layer, _ in LAYERS:
        result[layer] = []
        for path in headers(layer):
            h = read_header(path.read_text(encoding="utf-8"), f"{layer}/{path.name}")
            _, anchors, toc = header_page(h, layer)
            result[layer].append((h, anchors, toc))
    return result


def pages():
    """{path under docs/reference: text} of every page."""
    all_parsed = parse_all()
    out = {"README.md": index_page(all_parsed)}
    for layer, about in LAYERS:
        out[f"{layer}.md"] = layer_page(layer, about, all_parsed[layer])
        for h, _, _ in all_parsed[layer]:
            out[h.rel.replace(".h", ".md")] = header_page(h, layer)[0]
    return out, all_parsed


def existing():
    """The pages now in docs/reference/, as {relative path: text}."""
    if not OUT.exists():
        return {}
    return {p.relative_to(OUT).as_posix(): p.read_text(encoding="utf-8") for p in sorted(OUT.rglob("*.md"))}


def write():
    want, _ = pages()
    have = existing()
    for rel in sorted(set(have) - set(want)):
        (OUT / rel).unlink()
    changed = 0
    for rel, text in want.items():
        if have.get(rel) != text:
            (OUT / rel).parent.mkdir(parents=True, exist_ok=True)
            (OUT / rel).write_text(text, encoding="utf-8")
            changed += 1
    print(f"api_index: {len(want)} pages in {OUT.relative_to(ROOT)}, {changed} written, "
          f"{len(set(have) - set(want))} removed")
    return 0


def first_difference(a, b):
    al, bl = a.split("\n"), b.split("\n")
    for i, (x, y) in enumerate(zip(al, bl)):
        if x != y:
            return i + 1
    return min(len(al), len(bl)) + 1


def check():
    problems = []
    known = {layer for layer, _ in LAYERS}
    for d in sorted(p for p in SRC.iterdir() if p.is_dir()):
        if d.name not in known and d.name not in ("defaults", "third_party") and list(d.glob("*.h")):
            problems.append(f"src/{d.name}/: a layer api_index.py does not know (add it to LAYERS)")
    want, all_parsed = pages()
    have = existing()
    for rel in sorted(set(want) | set(have)):
        page = f"docs/reference/{rel}"
        if rel not in have:
            problems.append(f"{page}: missing")
        elif rel not in want:
            problems.append(f"{page}: no header makes it any more")
        elif have[rel] != want[rel]:
            problems.append(f"{page}: differs from the header from line {first_difference(have[rel], want[rel])}")
    for layer in all_parsed:
        for h, _, _ in all_parsed[layer]:
            if h.job is None:
                problems.append(f"src/{h.rel}: no opening comment saying its job")
    for p in problems:
        print(p)
    if problems:
        print("api_index: run tools/api_index.py --write (and give every header its opening comment)")
    print(f"api_index: {len(want)} pages, {len(problems)} problem(s)")
    return 1 if problems else 0


def missing():
    """Lists what a header leaves unexplained (a help, never a failure)."""
    count = 0
    for layer, _ in LAYERS:
        for path in headers(layer):
            rel = f"{layer}/{path.name}"
            h = read_header(path.read_text(encoding="utf-8"), rel)
            if h.job is None:
                print(f"src/{rel}:1: no opening comment saying its job")
                count += 1
            if h.example is None:
                print(f"src/{rel}:1: no Example in the opening comment")
                count += 1
            for e in h.entries:
                if e.kind != "section" and not e.comment and not e.noted:
                    print(f"src/{rel}:{e.line}: {e.kind} {', '.join(e.names)}: no comment")
                    count += 1
    print(f"api_index: {count} thing(s) without a comment")
    return 0


if __name__ == "__main__":
    args = sys.argv[1:]
    sys.exit(write() if "--write" in args else missing() if "--missing" in args else check())
