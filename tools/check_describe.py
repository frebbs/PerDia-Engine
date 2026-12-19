#!/usr/bin/env python3
"""tools/check_describe.py: every description names every field of its struct (ctest "engine.describe_names").

A DESCRIPTION (src/core/describe.h) is a table of a struct's fields, written by hand beside the code:

    static const DescField PICKUP3_FIELDS[] = {
        DESC_FIELD(Pickup3, active),
        ...
    };
    const DescType desc_pickup3 = DESC_TYPE(Pickup3, PICKUP3_FIELDS);

desc_check (core/describe.c, run by the tests) holds a table to its struct's layout: the offsets in order and no
bytes left over but padding. A small field added where padding already was (a bool after a bool) changes no
offset and no size, so it cannot see that one. This script reads the NAMES instead: for every DESC_TYPE(T, TABLE)
in the engine and its programs, the fields the table names must be exactly the fields "typedef struct T { ... } T;"
declares, in the same order. It fails when:
  - a field of the struct is not in the table (added to the struct, forgotten in its description);
  - the table names a field the struct does not have, or names one twice, or out of the struct's order;
  - a line of the table names another struct than T;
  - the struct T cannot be found (looked for in the description's own folder first, then in src/).

Scanned: src/ and the program folders (halls, labs, starter, host_starter, view, gen), not tests/ (a test may
describe a struct wrongly on purpose). Python 3, standard library only.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
FOLDERS = ["src", "halls", "labs", "starter", "host_starter", "view", "gen"]

TABLE = re.compile(r"static\s+const\s+DescField\s+(\w+)\s*\[\s*\]\s*=\s*\{(.*?)\n\};", re.S)
TYPE = re.compile(r"DESC_TYPE\(\s*(\w+)\s*,\s*(\w+)\s*\)")
ENTRY = re.compile(r"\bDESC_[A-Z_]+\(\s*(\w+)\s*,\s*(\w+)")
STRUCT = re.compile(r"typedef\s+struct\s+(\w+)\s*\{(.*?)\n\}\s*(\w+)\s*;", re.S)


def strip_comments(text):
    """The text with its comments blanked, its newlines kept (so line numbers hold)."""
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n") or " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", " ", text)


def field_names(body):
    """The names a struct's body declares, in order; None when it holds what this script cannot read."""
    body = strip_comments(body)
    if "{" in body:
        return None   # a struct or union declared inside: not read here
    names = []
    for statement in body.split(";"):
        statement = re.sub(r"\[[^\]]*\]", "", statement).strip()
        statement = re.sub(r":\s*\d+\s*$", "", statement)   # a bit-field's width
        if not statement:
            continue
        pointer = re.search(r"\(\s*\*\s*(\w+)\s*\)", statement)
        if pointer:
            names.append(pointer.group(1))
            continue
        for i, part in enumerate(statement.split(",")):
            words = re.findall(r"\w+", part)
            if words:
                names.append(words[-1])
    return names


def sources():
    for folder in FOLDERS:
        base = ROOT / folder
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            if path.suffix in (".c", ".h") and "third_party" not in path.parts:
                yield path


def top_folder(path):
    return path.relative_to(ROOT).parts[0]


def main():
    files = {path: strip_comments(path.read_text(encoding="utf-8", errors="replace")) for path in sources()}
    structs = {}   # name -> [(folder, path, names)]
    for path, text in files.items():
        for m in STRUCT.finditer(text):
            if m.group(1) == m.group(3):
                structs.setdefault(m.group(1), []).append((top_folder(path), path, field_names(m.group(2))))
    faults = []
    checked = 0
    for path, text in files.items():
        tables = {m.group(1): (m.group(2), text[: m.start()].count("\n") + 1) for m in TABLE.finditer(text)}
        for m in TYPE.finditer(text):
            type_name, table = m.group(1), m.group(2)
            where = f"{path.relative_to(ROOT)}"
            if table not in tables:
                continue   # a DESC_TYPE in a comment or a macro's definition
            body, line = tables[table]
            entries = ENTRY.findall(strip_comments(body))
            described = []
            for struct, field in entries:
                if struct != type_name:
                    faults.append(f"{where}:{line}: {table} describes {type_name} but a line names {struct}.{field}")
                described.append(field)
            found = structs.get(type_name, [])
            same = [s for s in found if s[0] == top_folder(path)] or [s for s in found if s[0] == "src"] or found
            if not same:
                faults.append(f"{where}:{line}: no 'typedef struct {type_name} {{ ... }} {type_name};' found for {table}")
                continue
            declared = same[0][2]
            if declared is None:
                faults.append(f"{where}:{line}: {type_name} ({same[0][1].relative_to(ROOT)}) holds a nested struct or union: not read")
                continue
            checked += 1
            missing = [n for n in declared if n not in described]
            extra = [n for n in described if n not in declared]
            twice = sorted({n for n in described if described.count(n) > 1})
            for n in missing:
                faults.append(f"{where}:{line}: {type_name}.{n} is not described in {table}")
            for n in extra:
                faults.append(f"{where}:{line}: {table} names {type_name}.{n}, which {type_name} does not have")
            for n in twice:
                faults.append(f"{where}:{line}: {table} names {type_name}.{n} twice")
            if not missing and not extra and not twice and described != declared:
                faults.append(f"{where}:{line}: {table} names {type_name}'s fields in another order than the struct")
    for fault in faults:
        print(fault)
    if faults:
        print(f"check_describe: {len(faults)} fault(s) in {checked} description(s)")
        return 1
    print(f"check_describe: {checked} descriptions name every field of their structs")
    return 0


if __name__ == "__main__":
    sys.exit(main())
