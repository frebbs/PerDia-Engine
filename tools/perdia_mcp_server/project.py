"""perdia_mcp_server/project.py: what the server works on: the repository, its build folders and programs.

THE REPOSITORY (--root, default the folder the server is started in) is the engine's own or a game's.
THE ENGINE is the repository this server's file belongs to (tools/perdia_mcp.py's parent folder): a game's
.mcp.json starts the server by the same path its CMakeLists.txt finds the engine by (PERDIA_ENGINE_DIR;
tools/new_game/mcp.json.in), and a build folder's own PERDIA_ENGINE_DIR is compared with it (a warning when
they differ: the build uses another copy of the engine).

THE PROGRAMS come from a configured build folder, never from a list in this file: CMakeCache.txt's
PERDIA_GAMES names the game folders, each folder's game.cmake names its id and its program
(set(PERDIA_GAME_ID halls), set(PERDIA_GAME_EXE perdia_halls)), and CMake builds the program into
<build>/<id>/ (the engine's repository) or <build>/engine/<id>/ (a game's, which adds the engine as the
subfolder "engine"). A program is run from that folder, where its data is.

NAMES an agent may give are checked against what exists before anything runs: the labs from the LAB_DEFINE
lines of the program's game/lab_*.c (the same files labs/game.cmake globs), the scenes from
src/core/app_dev.c (SDL_strcmp(scene, "...")), a playtest's levels, goals and agents from the program's own
--playtest --list. PATHS are resolved (symbolic links followed) and must lie inside the repository or the
build folder; everything a tool writes goes under <build>/mcp/.
"""
import os
import pathlib
import re
import shutil
import tempfile
import time

ENGINE = pathlib.Path(__file__).resolve().parent.parent.parent
WORD = re.compile(r"^[A-Za-z0-9_][A-Za-z0-9_.:,+-]{0,63}$")   # a name or a value: no space, no slash, no quote
VAR = re.compile(r"^PERDIA_[A-Z0-9_]{1,48}$")


class Refused(Exception):
    """An argument the server will not act on (a path outside, a name that does not exist): said to the caller."""


def word(value, what):
    """'value' as a plain word (letters, digits, _ . : , + -), or Refused."""
    if not isinstance(value, str) or not WORD.match(value):
        raise Refused(f"{what} must be a plain word (letters, digits and _ . : , + -), not {value!r}")
    return value


def inside(path, bases):
    """True when the resolved 'path' is one of 'bases' or under one of them."""
    real = pathlib.Path(os.path.realpath(path))
    return any(real == b or b in real.parents for b in bases)


def read_cache(build):
    """{name: value} of a build folder's CMakeCache.txt, {} when it has none."""
    try:
        text = (build / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return {}
    cache = {}
    for line in text.splitlines():
        m = re.match(r"^([A-Za-z0-9_.-]+):[A-Z]+=(.*)$", line)
        if m:
            cache[m.group(1)] = m.group(2)
    return cache


class Program:
    """One game program of a build: its id ("halls"), file name, source folder and built file."""

    def __init__(self, gid, exe, folder, path):
        self.id, self.exe, self.folder, self.path = gid, exe, folder, path

    @property
    def dir(self):
        return self.path.parent

    def built(self):
        return self.path.is_file() and os.access(self.path, os.X_OK)


class Project:
    def __init__(self, root):
        self.root = pathlib.Path(os.path.realpath(root))
        self.engine = ENGINE
        self.is_engine = self.root == self.engine
        self._lists = {}   # {(program path, mtime): parsed --playtest --list}

    # ---- build folders ------------------------------------------------------------------------

    def build(self, name):
        """The build folder 'name' (relative to the repository; default "build"), which must lie inside it."""
        name = name or "build"
        if not isinstance(name, str) or "\0" in name:
            raise Refused("build must be a folder name")
        path = pathlib.Path(name)
        path = path if path.is_absolute() else self.root / path
        real = pathlib.Path(os.path.realpath(path))
        if real == self.root or self.root not in real.parents:
            raise Refused(f"the build folder {name} is not inside the repository {self.root}")
        return real

    def configured(self, build):
        return (build / "CMakeCache.txt").is_file()

    def engine_warning(self, build):
        """A line when the build folder uses another copy of the engine than this server's, else ''."""
        cache = read_cache(build)
        other = cache.get("PERDIA_ENGINE_DIR")
        if other and pathlib.Path(os.path.realpath(other if os.path.isabs(other) else self.root / other)) != self.engine:
            return f"note: {build} builds the engine at {other}; this server is {self.engine}\n"
        return ""

    # ---- programs -----------------------------------------------------------------------------

    def programs(self, build):
        """The game programs the build folder makes, in PERDIA_GAMES's order ([] when not configured)."""
        cache = read_cache(build)
        games = [g for g in cache.get("PERDIA_GAMES", "").split(";") if g]
        found = []
        for g in games:
            folder = pathlib.Path(g)
            if not folder.is_absolute():
                folder = self.engine / folder   # the engine's CMakeLists.txt reads relative folders from itself
            try:
                text = (folder / "game.cmake").read_text(encoding="utf-8", errors="replace")
            except OSError:
                continue
            gid = re.search(r"set\(\s*PERDIA_GAME_ID\s+([A-Za-z0-9_]+)\s*\)", text)
            exe = re.search(r"set\(\s*PERDIA_GAME_EXE\s+([A-Za-z0-9_.-]+)\s*\)", text)
            if not gid or not exe:
                continue
            gid, exe = gid.group(1), exe.group(1)
            path = (build / gid / exe) if self.is_engine else (build / "engine" / gid / exe)
            found.append(Program(gid, exe, folder.resolve(), path))
        return found

    def program(self, build, name):
        """The program named by its id, its file name or its folder's name (the first one when name is empty)."""
        progs = self.programs(build)
        if not progs:
            raise Refused(f"{build} is not a configured build folder of games (run the build tool first)")
        if not name:
            chosen = progs[0]
        else:
            word(name, "program")
            chosen = next((p for p in progs if name in (p.id, p.exe, p.folder.name)), None)
            if chosen is None:
                raise Refused(f"no program {name!r} in {build}; there are: " + ", ".join(p.id for p in progs))
        if not chosen.built():
            raise Refused(f"{chosen.path} is not built yet (the build tool makes it)")
        return chosen

    # ---- names a program offers ---------------------------------------------------------------

    def labs(self, program):
        """[(name, title, line, group)] from the LAB_DEFINE lines of the program's game/lab_*.c ([] for a game)."""
        labs = []
        for f in sorted((program.folder / "game").glob("lab_*.c")):
            m = re.search(r'^LAB_DEFINE\(\s*(\w+)\s*,\s*\w+\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"',
                          f.read_text(encoding="utf-8", errors="replace"), re.M)
            if m:
                labs.append(m.groups())
        return sorted(labs)

    def scenes(self):
        """The engine's PERDIA_SCENE values, read from src/core/app_dev.c."""
        try:
            text = (self.engine / "src" / "core" / "app_dev.c").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return []
        return sorted(set(re.findall(r'SDL_strcmp\(scene,\s*"([a-z_]+)"\)', text)))

    def engine_vars(self):
        """Every PERDIA_ variable the engine's src/ reads (SDL_getenv("PERDIA_...") and the like)."""
        names = set()
        for f in (self.engine / "src").rglob("*.[ch]"):
            names.update(re.findall(r'getenv\("(PERDIA_[A-Z0-9_]+)"\)', f.read_text(encoding="utf-8", errors="replace")))
        return names

    def game_vars(self, program):
        """{VARIABLE: [values]} the program's own code documents in its comments (PERDIA_HALLS_VIEW=store)."""
        engine = self.engine_vars()
        found = {}
        for f in sorted(list((program.folder / "game").glob("*.[ch]")) + list(program.folder.glob("*.cfg"))):
            for name, value in re.findall(r"\b(PERDIA_[A-Z0-9_]+)=([A-Za-z0-9_.:,+-]+)",
                                          f.read_text(encoding="utf-8", errors="replace")):
                if name not in engine:
                    found.setdefault(name, [])
                    if value not in found[name]:
                        found[name].append(value)
        return found

    def tick_rate(self):
        """GAME_TICK_RATE from the engine's src/core/config.h (60 when it cannot be read)."""
        try:
            m = re.search(r"GAME_TICK_RATE\s*=\s*(\d+)", (self.engine / "src/core/config.h").read_text(encoding="utf-8"))
            return int(m.group(1)) if m else 60
        except OSError:
            return 60

    def playtest_list(self, program, runner):
        """{"levels": [...], "goals": [...], "agents": [...], "text": the listing} from '<program> --playtest --list'.
        runner(argv, cwd) gives a Result; the answer is kept while the program's file is unchanged."""
        key = (str(program.path), program.path.stat().st_mtime)
        if key not in self._lists:
            res = runner([program.path, "--playtest", "--list"], program.dir)
            lists, section = {"levels": [], "goals": [], "agents": [], "text": res.out, "ok": res.ok}, None
            for line in res.out.splitlines():
                head = line.rstrip(":")
                if head in ("levels", "goals", "agents") and line.endswith(":"):
                    section = head
                elif section and line.startswith("  ") and line.split():
                    lists[section].append(line.split()[0])
            self._lists[key] = lists
        return self._lists[key]

    # ---- paths --------------------------------------------------------------------------------

    def input_path(self, build, value, what):
        """A file the caller names (relative to the repository), resolved; Refused outside it and the build."""
        if not isinstance(value, str) or not value or "\0" in value:
            raise Refused(f"{what} must be a path")
        path = pathlib.Path(value)
        path = path if path.is_absolute() else self.root / path
        if not inside(path, [self.root, build]):
            raise Refused(f"{what} {value} is outside the repository and its build folder")
        real = pathlib.Path(os.path.realpath(path))
        if not real.is_file():
            raise Refused(f"{what} {value}: no such file")
        return real

    def scratch(self, build, tool, name=None):
        """A folder under <build>/mcp/ for one call, empty: <name> when given (emptied first, so no file of an
        earlier call is taken for this one's), else a new <tool>-<date>-<time>-<random> folder."""
        base = build / "mcp"
        base.mkdir(parents=True, exist_ok=True)
        if not name:
            return pathlib.Path(tempfile.mkdtemp(prefix=f"{tool}-{time.strftime('%Y-%m-%d-%H%M%S')}-", dir=base))
        word(name, "out")
        if name.strip(".") == "" or name == "logs":
            raise Refused(f"out {name!r} is not a folder name of its own")
        folder = base / name
        if folder.is_symlink() or (folder.exists() and not folder.is_dir()):
            raise Refused(f"out {name!r} is not a folder")
        if folder.exists():
            shutil.rmtree(folder)
        folder.mkdir()
        return folder

    def picture_tool(self, build):
        for p in (build / "perdia_picture_check", build / "engine" / "perdia_picture_check"):
            if p.is_file():
                return p
        return None

    def shown(self, path):
        """A path as the answers print it: relative to the repository when inside it."""
        path = pathlib.Path(path)
        try:
            return str(path.relative_to(self.root))
        except ValueError:
            return str(path)
