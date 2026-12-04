#!/usr/bin/env python3
# =============================================================================
# tests/check_api_index.py: the API reference generator's test (engine.api_index_parse)
#
# Loads tools/api_index.py as a module and reads tests/data/api_fixture.h, a
# made-up header with one of each case the parser must handle, then checks:
#   - the opening block: its job, its prose, and its Example as code,
#   - each declaration's kind, names and comment (directly above, or none when
#     a blank line comes between; a group under one comment; // runs joined),
#   - a multi-line declaration on one line, a static inline function without
#     its body, #ifdef / #else around a declaration, a struct shown compactly,
#   - the macros a user may use (not the include guard, not one #undef'd),
#   - the three forms of the Example line ("Example:", "Example (from f):",
#     "Example: (from f)", a note running onto two lines), the source named on the page,
#   - a header written before the convention (no opening block, no comments),
#   - the page: its anchors, and '*' in prose not taken as Markdown,
#   - --write then --check on a copy of the tree: a changed header or a removed
#     one makes the check fail until the pages are written again.
#
#   python3 tests/check_api_index.py
# =============================================================================

import contextlib
import importlib.util
import io
import pathlib
import shutil
import sys
import tempfile

sys.dont_write_bytecode = True   # leave no __pycache__ folder in tools/
HERE = pathlib.Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("api_index", HERE.parent / "tools" / "api_index.py")
ai = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ai)

FAILURES = []
FENCE = "```"


def expect(ok, what):
    if not ok:
        FAILURES.append(what)


def entry(h, name):
    return next((e for e in h.entries if name in e.names), None)


def test_opening(h):
    expect(h.job == "a made-up header for the API reference's own test", f"job: {h.job!r}")
    expect(h.prose.startswith("Not part of the engine:"), f"prose start: {h.prose[:40]!r}")
    expect("A paragraph after the Example is prose again." in h.prose, "prose after the Example")
    expect("Example:" not in h.prose and "widget_init(&w" not in h.prose, "the Example is taken out of the prose")
    expect(h.example == "Widget w;\nwidget_init(&w, 3);\n\nif (widget_ready(&w)) { widget_poke(&w); }",
           f"example: {h.example!r}")


def test_types(h):
    w = entry(h, "Widget")
    expect(w is not None and w.kind == "type", "Widget is a type")
    expect(w and w.comment.startswith("A forward declaration"), "Widget keeps the forward declaration's comment")
    expect(w and "struct Widget {" in w.decls[0], "Widget is shown where it is defined")
    expect(sum(1 for e in h.entries if "Widget" in e.names) == 1, "Widget is listed once")
    expect(w and "int   size;      /* in cells, never 0 */" in w.decls[0], "a field's two-line comment on one line")
    expect(w and "/* A comment on its own line inside the struct, over two lines. */" in w.decls[0],
           "a comment inside a struct is pressed onto one line")
    expect(w and "} spot[WIDGET_MAX];" in w.decls[0], "a struct inside a struct")
    c = entry(h, "WIDGET_MAX")
    expect(c and c.kind == "constant" and c.names == ["WIDGET_MAX", "WIDGET_NAME_MAX"], "an enum of constants")
    expect(c and c.decls[0].endswith("/* both fixed: no malloc */"), "a trailing comment after a declaration")
    p = entry(h, "WidgetPoke")
    expect(p and p.kind == "type" and p.comment == "What a widget does when poked.", "a function pointer type")
    k = entry(h, "WidgetKind")
    expect(k and "KIND(ROUND)" in k.decls[0] and "#define KIND(id)" in k.decls[0], "an X-macro enum as written")
    expect(not any(e.kind == "function" and e.names[0] == "KIND" for e in h.entries), "an X-macro line is no function")


def test_functions(h):
    o = entry(h, "widget_orphan")
    expect(o and o.comment is None and not o.noted, "a comment a blank line away is not taken")
    g = entry(h, "widget_init")
    expect(g and g.names == ["widget_init", "widget_ready", "widget_poke"], f"a group: {g and g.names}")
    expect(g and len(g.decls) == 3 and g.decls[1].endswith("/* true once it has a size */"),
           "a group keeps each declaration, with its trailing comment")
    expect(any(e.kind == "section" and e.names == ["Making widgets"] for e in h.entries), "a section rule")
    n = entry(h, "widget_count")
    expect(n and n.comment == "Two line comments\nmake one comment.", f"// lines joined: {n and n.comment!r}")
    expect(n and n.decls == ["int widget_count(const Widget *pool, int capacity, bool active_only);"],
           f"a multi-line declaration on one line: {n and n.decls}")
    i = entry(h, "widget_label")
    expect(i and i.inline and i.decls == ["static inline const char *widget_label(const Widget *w) { ... }"],
           f"a static inline function: {i and i.decls}")
    d, q = entry(h, "widget_dump"), entry(h, "widget_quiet")
    expect(d and d.condition == "`#ifdef WIDGET_DEBUG`" and d.comment == "Only in debug builds.", "#ifdef")
    expect(q and q.condition == "`#else of #ifdef WIDGET_DEBUG`", f"#else: {q and q.condition}")
    expect(g and g.condition is None, "the include guard is no condition")
    v = entry(h, "widget_pool")
    expect(v and v.kind == "variable" and v.comment == "The widgets everyone shares.", "an extern variable")
    macros = [m[0] for m in h.macros]
    expect(macros == ["#define WIDGET_SPEED 2.5f"], f"macros: {macros}")
    expect(h.macros and h.macros[0][1] == "A tuning value as a macro.", "a macro's comment")


def test_page(h):
    page, anchors, toc = ai.header_page(h, "core")
    expect(anchors.get("widget_ready") == "widget_init-widget_ready-widget_poke", f"anchor: {anchors.get('widget_ready')}")
    expect(anchors.get("Widget") == "widget", "a type's anchor")
    expect("[`widget_count`](#widget_count)" in page, "the contents link to the entries")
    expect("int widget_count(const Widget *pool, int capacity, bool active_only);" in page, "a declaration on the page")
    expect(FENCE + "c\nWidget w;" in page, "the Example is a C block")
    expect("*No comment in the header.*" in page, "an entry with no comment says so")
    expect([n for n, _ in toc["function"]][:2] == ["widget_orphan", "widget_init"], "the functions in order")


def test_example_forms():
    for line, note in (("Example:", None), ("Example (from halls/game/world.c):", "from halls/game/world.c"),
                       ("Example: (from halls/game/level.c)", "from halls/game/level.c"),
                       ("Example (from halls/game/level.c, a ball,\n * and halls/game/combat.c):",
                        "from halls/game/level.c, a ball, and halls/game/combat.c")):
        block = "/* core/x.h: a job\n *\n * Prose.\n *\n * " + line + "\n *     x_go(1);\n *\n * After.\n */\nvoid x_go(int n);\n"
        h = ai.read_header(block, "core/x.h")
        expect(h.example == "x_go(1);" and h.example_source == note and h.prose == "Prose.\n\nAfter.",
               f"example line {line!r}: {h.example!r} {h.example_source!r} {h.prose!r}")
        page = ai.header_page(h, "core")[0]
        if note and "," not in note:
            path = note[5:]
            expect(f"From [`{path}`](../../../{path}):" in page, f"the page links {path}")
        elif note:
            expect("*(" + note + ")*" in page, f"the page shows the note {note!r}")


def test_unconverted():
    old = "#pragma once\nint plain(int x);\ntypedef struct P { int a; } P;\n"
    h = ai.read_header(old, "core/plain.h")
    expect(h.job is None and h.example is None and h.prose == "", "no opening block")
    expect([e.names for e in h.entries] == [["plain"], ["P"]], f"still read: {[e.names for e in h.entries]}")
    page = ai.header_page(h, "core")[0]
    expect("no opening comment" in page, "the page says the opening comment is missing")
    expect(ai.md_prose("App *app and Foo *f") == "App \\*app and Foo \\*f", "a '*' in prose is escaped")


def run_quiet(fn):
    with contextlib.redirect_stdout(io.StringIO()):
        return fn()


def test_check_and_write():
    with tempfile.TemporaryDirectory() as tmp:
        src = pathlib.Path(tmp) / "src"
        (src / "core").mkdir(parents=True)
        shutil.copy(HERE / "data" / "api_fixture.h", src / "core" / "api_fixture.h")
        saved = ai.ROOT, ai.SRC, ai.OUT
        ai.ROOT, ai.SRC, ai.OUT = pathlib.Path(tmp), src, pathlib.Path(tmp) / "docs" / "reference"
        try:
            expect(run_quiet(ai.check) == 1, "no pages yet: the check fails")
            run_quiet(ai.write)
            expect((ai.OUT / "core" / "api_fixture.md").exists(), "a page per header")
            expect(run_quiet(ai.check) == 0, "just written: the check passes")
            header = src / "core" / "api_fixture.h"
            header.write_text(header.read_text().replace("Sets a widget up.", "Sets a widget up, now."))
            expect(run_quiet(ai.check) == 1, "a changed comment makes the page stale")
            run_quiet(ai.write)
            expect(run_quiet(ai.check) == 0, "written again: the check passes")
            header.unlink()
            expect(run_quiet(ai.check) == 1, "a page with no header fails")
            run_quiet(ai.write)
            expect(not (ai.OUT / "core" / "api_fixture.md").exists(), "--write removes a page with no header")
            expect(run_quiet(ai.check) == 0, "and passes again")
        finally:
            ai.ROOT, ai.SRC, ai.OUT = saved


def main():
    h = ai.read_header((HERE / "data" / "api_fixture.h").read_text(encoding="utf-8"), "core/api_fixture.h")
    test_opening(h)
    test_types(h)
    test_functions(h)
    test_page(h)
    test_example_forms()
    test_unconverted()
    test_check_and_write()
    for f in FAILURES:
        print("FAIL:", f)
    print(f"check_api_index: {len(FAILURES)} failure(s)")
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
