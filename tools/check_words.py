#!/usr/bin/env python3
"""tools/check_words.py: the engine keeps no game's words in its strings.

The engine (src/) is shared by every game, so the words its own screens print
must come from the game (game/game_info.h, core/words.h, the .def lists), not
be written into the engine. This looks at every STRING LITERAL in src/ (not
comments: they may talk about games freely) for the words in WORDS, and fails
if one is found outside ALLOWED.

ALLOWED is the list of places that may still say them, each with its reason.
It should only ever get shorter.

THE SCREENS' OWN WORDS are checked the same way: a heading, a row, a key
hint, a label. Every one is a GAME_WORD_* macro of core/words.h, which a game
may define first in its game/game_info.h. So in the files that print them
(src/states/ and SCREEN_FILES) a string literal holding a word in capitals
("SETTINGS", "ESC: BACK") is a problem, outside SCREEN_ALLOWED; every
GAME_WORD_* the engine reads must have its default in core/words.h, inside
an #ifndef (or the game could not replace it); and a default nothing reads
is a word a game would set for nothing.
Run by ctest as "engine.words".
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
WORDS = re.compile(r"\b(WAVES?|CRAFT|SHIPS?|ENEM(Y|IES)|ROOMS?|HERO|CRAWLERS?|PODS?)\b")
ALLOWED = {
    "src/core/words.h": "the default words, which a game replaces",
}
# The files outside src/states/ that print a screen's words. (Not src/ui/ui_settings.c: its
# words are a table the caller hands it, UiSettingsWords, which a host may replace whole;
# the English set it offers when handed none is an optional part, as ui_help's layout is.)
SCREEN_FILES = ("src/ui/front_menu.c", "src/ui/slot_list.c", "src/ui/slot_list_draw.c", "src/ui/toast.c", "src/systems/stats.c", "src/core/pacing.c", "src/core/project.c",
                "src/input/actions.c")
SCREEN_WORD = re.compile(r"[A-Z]{2,}")
# Literals in capitals that are not a screen's words: (file, literal or None for the whole file) and the reason.
SCREEN_ALLOWED = {
    ("src/states/play.c", None): "the developer's keys and their list (Debug builds: F1), not a player's screen",
    ("src/ui/front_menu.c", "NOTHING"): "front_route_name: a route's name for a lab and the log",
    ("src/ui/front_menu.c", "PLAY"): "front_route_name",
    ("src/ui/front_menu.c", "LAUNCH SCREEN"): "front_route_name",
    ("src/ui/front_menu.c", "HOW TO PLAY"): "front_route_name",
    ("src/ui/front_menu.c", "HIGH SCORES"): "front_route_name",
    ("src/ui/front_menu.c", "ACHIEVEMENTS"): "front_route_name",
    ("src/ui/front_menu.c", "SETTINGS"): "front_route_name",
    ("src/ui/front_menu.c", "TITLE SCREEN"): "front_route_name",
    ("src/ui/front_menu.c", "QUIT"): "front_route_name",
    ("src/ui/front_menu.c", "SLOT LIST"): "front_route_name",
    ("src/ui/front_menu.c", "ASK"): "front_route_name",
    ("src/core/project.c", "VER"): "the corner label's word by the project's kind, when the game gives no GAME_WORD_VERSION",
    ("src/core/project.c", "WORLD"): "the same, for a world",
}
# Words the kind of project chooses (core/project.c): no default in core/words.h.
WORDS_WITHOUT_DEFAULT = {"GAME_WORD_VERSION"}
NOT_A_PRINT = re.compile(r"SDL_getenv|SDL_Log|#\s*error|_Static_assert")
COMMENT = re.compile(r"/\*.*?\*/", re.S)
STRING = re.compile(r'"((?:[^"\\\n]|\\.)*)"')


def screen_words(problems):
    """The screens' own words: none written into the files that print them,
    and every GAME_WORD_* defaulted in core/words.h and read somewhere."""
    words_h = (ROOT / "src/core/words.h").read_text(encoding="utf-8")
    guarded = set(re.findall(r"^#ifndef (GAME_WORD_\w+)\n#define \1 ", words_h, re.M))
    defined = set(re.findall(r"^#define (GAME_WORD_\w+)", words_h, re.M))
    for name in sorted(defined - guarded):
        problems.append(f"src/core/words.h: {name} is defined outside '#ifndef {name}': a game could not replace it")
    used = set()
    for path in sorted(p for p in (ROOT / "src").rglob("*") if p.suffix in (".c", ".h")):
        rel = path.relative_to(ROOT).as_posix()
        if "third_party" in path.parts:
            continue
        text = COMMENT.sub(lambda m: "\n" * m.group(0).count("\n"), path.read_text(encoding="utf-8"))
        if rel == "src/core/words.h":
            # A default made from another word reads it: what stands after a #define's name.
            used |= set(re.findall(r"GAME_WORD_\w+", " ".join(re.findall(r"^#define GAME_WORD_\w+ (.*)$", text, re.M))))
            continue
        used |= set(re.findall(r"\bGAME_WORD_\w+", text))
        if not (rel.startswith("src/states/") and rel.endswith(".c")) and rel not in SCREEN_FILES:
            continue
        if (rel, None) in SCREEN_ALLOWED:
            continue
        for number, line in enumerate(text.split("\n"), 1):
            if line.lstrip().startswith("#include") or NOT_A_PRINT.search(line):
                continue
            for literal in STRING.findall(line):
                if SCREEN_WORD.search(literal) and (rel, literal) not in SCREEN_ALLOWED:
                    problems.append(f'{rel}:{number}: "{literal}" is a screen\'s word: make it a GAME_WORD_* of core/words.h')
    for name in sorted(used - defined - WORDS_WITHOUT_DEFAULT):
        problems.append(f"{name} is read in src/ and has no default in src/core/words.h")
    for name in sorted(defined - used):
        problems.append(f"src/core/words.h: {name} is read by nothing in src/")


def main():
    problems = []
    screen_words(problems)
    for path in sorted(p for p in (ROOT / "src").rglob("*") if p.suffix in (".c", ".h")):
        rel = path.relative_to(ROOT).as_posix()
        if "third_party" in path.parts or rel in ALLOWED:
            continue
        text = COMMENT.sub(lambda m: "\n" * m.group(0).count("\n"), path.read_text(encoding="utf-8"))
        for number, line in enumerate(text.split("\n"), 1):
            if line.lstrip().startswith("#include"):
                continue
            for literal in STRING.findall(line):
                if WORDS.search(literal):
                    problems.append(f'{rel}:{number}: "{literal}" is a game\'s word: take it from the game (core/words.h)')
    # A second check of the same boundary: a game names its optional hooks as
    # GAME_... macros in its game/game_info.h, and the engine asks "#ifdef
    # GAME_...". A file that asks without including that header (directly or
    # through core/words.h) would find every hook switched off, silently.
    for path in sorted(p for p in (ROOT / "src").rglob("*") if p.suffix in (".c", ".h")):
        rel = path.relative_to(ROOT).as_posix()
        text = path.read_text(encoding="utf-8")
        if "third_party" in path.parts or "defaults" in path.parts or rel == "src/core/words.h":
            continue
        if re.search(r"^\s*#\s*ifn?def\s+GAME_", text, re.M) and not re.search(r'#include "(game/game_info\.h|core/words\.h)"', text):
            problems.append(f"{rel}: asks '#ifdef GAME_...' without including game/game_info.h: the game's hooks would be off")
    for p in problems:
        print(p)
    print(f"check_words: {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
