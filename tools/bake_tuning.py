#!/usr/bin/env python3
"""tools/bake_tuning.py: the tuning files -> <build>/generated/tuning_values.h (M15)

The build runs this (CMakeLists.txt) whenever a tuning file or list changes.
There are two lists of numbers and two files of values:

  the engine's   src/core/tuning_engine_list.h   src/core/tuning_engine.cfg  (defaults)
  the game's     <game>/game/tuning_list.h    <game>/data/tuning.cfg

A game with many numbers may SPLIT its list: game/tuning_list.h then holds
'#include "game/tuning_list_<part>.h"' lines, each part a file of the same
TF / TI lines, and this tool reads them in place (the C compiler does the
same when the list is included). Keep to that name: the build watches
game/tuning_list*.h for changes.

The engine's file must give every number in the engine's list, and nothing
else. The game's file must give every number in the game's list, and MAY give
any of the engine's: its value then replaces the default for that game. Every
name must be in a list and every value a number inside its min..max. Anything
wrong stops the build with a message naming the line, so a typo can't slip
into a release.

Usage: bake_tuning.py <game list .h> <game .cfg> <output .h> <engine list .h> <engine .cfg>
"""
import pathlib
import re
import sys

LIST_LINE = re.compile(r'^\s*(TF|TI)\(\s*(\w+)\s*,\s*([-\d.e]+)f?\s*,\s*([-\d.e]+)f?\s*,', re.M)
# M16: per-type rows, TFA(name, count, min, max, ...) / TIA(...)
ARRAY_LINE = re.compile(r'^\s*(TFA|TIA)\(\s*(\w+)\s*,\s*(\d+)\s*,\s*([-\d.e]+)f?\s*,\s*([-\d.e]+)f?\s*,', re.M)


INCLUDE_LINE = re.compile(r'^[ \t]*#[ \t]*include[ \t]+"(game/[^"]+)"[^\n]*$', re.M)


def list_text(path, depth=0):
    """The list's text with every '#include "game/..."' line replaced by that file's text."""
    text = path.read_text(encoding="utf-8")
    if depth > 4:
        return text   # (a part that includes itself: stop; the C compiler will complain)
    root = path.parent.parent   # the folder that holds game/
    return INCLUDE_LINE.sub(lambda m: list_text(root / m.group(1), depth + 1), text)


def read_list(path):
    """name -> (kind "TF"/"TI", min, max, count; count 0 = a single number), in the list's order."""
    text = list_text(path)
    found = [(m.start(), m.group(2), (m.group(1), float(m.group(3)), float(m.group(4)), 0)) for m in LIST_LINE.finditer(text)]
    found += [(m.start(), m.group(2), (m.group(1)[:2], float(m.group(4)), float(m.group(5)), int(m.group(3))))
              for m in ARRAY_LINE.finditer(text)]
    return {name: spec for _, name, spec in sorted(found)}


def read_values(cfg_path, spec, where, errors):
    """The 'name = value' lines of one file, checked against 'spec': name -> the value as C text
    (the number as it was read and checked, written anew: not the file's own spelling of it)."""
    values = {}
    for n, line in enumerate(cfg_path.read_text(encoding="utf-8").splitlines(), 1):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        if "=" not in line:
            errors.append(f"{cfg_path}:{n}: expected 'name = value'")
            continue
        name, text = (s.strip() for s in line.split("=", 1))
        if name not in spec:
            errors.append(f"{cfg_path}:{n}: unknown name '{name}' (not in {where})")
            continue
        kind, lo, hi, count = spec[name]
        parts = text.split()
        if len(parts) != max(count, 1):
            errors.append(f"{cfg_path}:{n}: {name} needs {max(count, 1)} number(s), has {len(parts)}")
            continue
        out, bad = [], False
        for part in parts:
            try:
                value = float(part) if kind == "TF" else int(part)
            except ValueError:
                errors.append(f"{cfg_path}:{n}: {name}: {part} is not a{'' if kind == 'TF' else ' whole'} number")
                bad = True
                continue
            if not lo <= value <= hi:
                errors.append(f"{cfg_path}:{n}: {name}: {part} is outside {lo:g} .. {hi:g}")
            # The VALUE just checked is written, not the file's text: Python and C read some spellings
            # differently. "010" is ten here but octal 8 to a C compiler; "08" and "1_000" are numbers
            # here and errors there. str() of a whole number and repr() of a float ("5.0", "1e-05": the
            # shortest text that reads back as the same value) are spellings C reads as that value.
            out.append(str(value) if kind == "TI" else repr(value) + "f")
        if bad:
            continue
        if name in values:
            errors.append(f"{cfg_path}:{n}: {name} is set twice")
        values[name] = out[0] if count == 0 else "{ " + ", ".join(out) + " }"
    return values


def main():
    list_path, cfg_path, out_path, engine_list_path, engine_cfg_path = map(pathlib.Path, sys.argv[1:6])
    engine_spec, game_spec = read_list(engine_list_path), read_list(list_path)
    errors = [f"{list_path}: '{name}' is the engine's number ({engine_list_path.name}): a game's list can't have it too"
              for name in game_spec if name in engine_spec]
    # The engine's defaults: exactly its own list.
    values = read_values(engine_cfg_path, engine_spec, engine_list_path.name, errors)
    errors += [f"{engine_cfg_path}: no value for '{name}' (add '{name} = ...')" for name in engine_spec if name not in values]
    # The game's file: all of its own numbers, and any of the engine's it wants to change.
    both = {**engine_spec, **game_spec}
    game_values = read_values(cfg_path, both, f"{list_path.name} or {engine_list_path.name}", errors)
    errors += [f"{cfg_path}: no value for '{name}' (add '{name} = ...')" for name in game_spec if name not in game_values]
    values.update(game_values)
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    out_path.parent.mkdir(parents=True, exist_ok=True)
    lines = ["/* GENERATED by tools/bake_tuning.py from the tuning files: don't edit, edit those. */"]
    lines += [f"TV({name}, {values[name]})" for name in both]
    text = "\n".join(lines) + "\n"
    if not out_path.exists() or out_path.read_text(encoding="utf-8") != text:
        out_path.write_text(text, encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
