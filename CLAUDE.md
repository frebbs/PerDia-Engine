# CLAUDE.md: PerDia Engine

Guidance for Claude (and anyone else) working in this repository.

## Project
An engine for building worlds and games in code, in **C17 + SDL3** (SDL_GPU: Vulkan on Linux, Metal on macOS), built with CMake. It began as an engine
for arcade games and is becoming three layers (decided 2026-12-02, [PLAN.md](PLAN.md)): a **runtime** (window, GPU, input, audio, the lit pass), **generators** that turn a seed into data (planets, terrain, shapes, cities, people), and **hosts** that use both (a game, a viewer, a headless tool that exports).
[PLAN.md](PLAN.md) is the plan and its steps. The IDE is **CLion**. The code doubles as a way to learn C memory and pointers:
comments are written for a reader with basic C experience.
**Forked 2026-12-03 ([MIGRATION.md](MIGRATION.md)):** this repository is the lit 3D engine, and its aim is the quality and the speed of lit 3D worlds. The 2D and projected half lives on as **PerDia Arcade Engine** ([its own repository](https://github.com/frebbs/PerDia-Arcade-Engine)), a clone of the tag `split-base` (0.62); it is not edited from here. The 2D and projected examples (`sample`, `arena`, `rooms`, `orbit`) and their labs were removed on 2026-12-04 (MIGRATION.md step 2); the 2D and projected library code in `src/` is still in the tree until a later step removes it: do not add to it.
**Status: the engine's version is the `VERSION` argument of `project()` in CMakeLists.txt (0.54 and later; CHANGELOG.md says what each version changed, newest first). The work follows PLAN.md's "The steps from here".**
**Layout:** the engine (`src/`) names no game and takes the words its screens print from the game (`core/words.h`, the `.def` lists; the `engine.words` test checks); a game is its own folder, and CMake builds the engine once with each folder in `PERDIA_GAMES`: `halls/` (3D on foot: a first-person walk through brush rooms and a courtyard, the example of the 3D world toolset, and the game the engine's own tests are built with; with `labs/`, the two folders a default build makes), `labs/` (no game: one program, `perdia_labs`, with a small world for each engine feature, to see, play and test it alone), and one **starter** (`starter/`: a first-person walk through one lit room, nothing else decided; the 2D starter went with the 2D half on 2026-12-04), which `tools/new_game.py "My Game"` copies into a new game's repository, with the Claude Code subagents; what the game becomes is settled in conversation and written into its DESIGN.md (`engine.new_game` tests it). Beside it, a blank **host starter** (`host_starter/`: a viewer on the host runtime, one lit object, an orbit camera, a clock, a readout; built and tested in the default build), which `tools/new_game.py --host "My Viewer"` copies into a viewer's repository (`--science` links PerDia Science into a game or a viewer); a new project is a game or a viewer (decided 2026-12-15; the guide's part "Hosts" in docs/guide/01-start.md). **Starting or changing a game: follow [docs/MAKING_A_GAME.md](docs/MAKING_A_GAME.md)** (the contents; the chapters are in `docs/guide/`) and keep it current. Read [ARCHITECTURE.md](ARCHITECTURE.md) before moving code between the two.

## Hardware
On macOS, follow [docs/BUILDING_ON_MACOS.md](docs/BUILDING_ON_MACOS.md) (it sets the `PATH` cmake needs). A long build can throttle a small machine: build only what a change needs (`-DPERDIA_GAMES="halls;labs"` builds the engine with two games, not three). Releases are checked on the Linux machine of [docs/HARDWARE.md](docs/HARDWARE.md).

## Working rules
- **The engine ships vectors and basic logic only.** No image, music or other art files in this repository's games: art is a game's own business while it is being built. Every thing drawn has a vector shape; a picture is an optional line in the game's `art.def`.
- **New functionality goes into the engine** (`src/`) whenever another game could use it, so a game gains it by moving to a newer build. **The contract may change** (decided 2026-11-30): no compatibility shims, no old function names or flags kept for old behaviour; change what is wrong and delete the old path. A change that alters what a game supplies or calls gets one line in CHANGELOG.md's migration notes (what an older game does to build on it) and changes the example games and the starter in the same branch. **Only a merge to `main` raises `VERSION`** (the `VERSION` argument of `project()` in CMakeLists.txt)**:** on a branch, the CHANGELOG entry goes under `## Unreleased` and the merge gives it its number (PLAN.md). **1.0 is kept for a release** (decided 2026-12-06): until then the numbers go on past 0.99 as 0.100, 0.101 ... (CMake's VERSION_GREATER compares each part as a whole number, so 0.100 is newer than 0.99).
- **The engine names no game built on it** (decided 2026-12-05): no game's name, pictures or shots in the code, the comments, the tests or the documents, CHANGELOG.md included. The engine does not care which games run on it; a game says which engine version it needs (`PERDIA_GAME_NEEDS_ENGINE`) in its own repository. Write "a game", and name only the engine's own programs (halls, labs, the starter, the hosts). **The one exception is README.md** (decided 2026-12-05): it is the showcase of what the engine can do, and may show and name games built on it.
- **GPU first** (decided 2026-12-08): new work runs on the GPU wherever it can (compute shaders for what is simulated or generated, drawing straight from GPU buffers, nothing listed by the CPU per item per frame), with the CPU working beside it where that helps (what the headless tests check, orchestration, small sets). The aim is all the performance the hardware gives. When a CPU-side limit would cap a feature, the missing GPU feature is added to the engine first.
- **Features are added on purpose:** when halls or a new game needs one, with a test and a line in ARCHITECTURE.md. Code-first: no editor, no scripting language.
- **Every new engine feature comes with a lab** (decided 2026-12-01): a small world in `labs/` where it can be seen, played and tested without a game. ONE file of its own (`labs/game/lab_<name>.c`, copied from `lab_hello`, ending in one `LAB_DEFINE` line with its group and an optional self-check) and no list to edit (`labs/game.cmake` globs `game/lab_*.c`); its group's test (`ctest -R labs.<group>`) then plays, replays and draws it and runs its check (the recipe: docs/guide/09-engine-work.md, "An engine feature's lab").
- **The test bed is the engine's own** (decided 2026-12-02): new functionality is tried in a lab and in the examples; games built on the engine are throwaway and live in their own repositories. `tools/check_games.sh` (the engine, the examples and the starter as it is and as a generated game, with ASan) is the gate before a RELEASE, not a step of every change. Keep the starter blank: it decides nothing a conversation about a new game should decide.
- **Comment for a learner:** every file starts with a block saying its job; explain ownership, lifetimes, `const`, `sizeof`, arrays vs pointers.
- **Every file in `src/` belongs to one part** (core, 2d, 3d, fps: the `PERDIA_ENGINE_PART_*` lists in CMakeLists.txt); a new file goes in one list, and includes follow the parts (`engine.parts`, ARCHITECTURE.md "Parts").
- Size limits (enforced by a test): a `src/` or game file (`.c` or `.h`) at most 800 lines, a test file 1200, a function 80.
- A change is **done** when the short check passes, once, when its code is finished (decided 2026-12-02): the build has zero warnings and `ctest` passes. The short check is the default build: `halls` and `labs`, `PERDIA_TESTS=engine` (decided 2026-12-03); the starter and the slow checks are the gate's (`PERDIA_TESTS=full`). In a game's own repository `ctest` runs the game's own tests only. Not part of a change: sanitizer builds, clang-tidy, soak runs, replay fingerprints and `tools/check_games.sh`; they are run when asked for, or before a release. Do not build and test over and over while a change is being written. The check is `./build/halls/perdia_halls --playtest --level halls --goal exit --agent seeker --seeds 3 --out /tmp/pt   # an agent plays headless, no window: a text and a JSON report and a tape for each seed, and summary.txt (--list: the levels, goals and agents; exit codes in core/playtest.h)
./build/halls/perdia_halls --replay /tmp/pt/exit-seeker-1.tape   # plays a tape headless and says whether it ended in the same World (exit 0 same, 1 another, 3 files, 4 refused)
./build/halls/perdia_halls --dump /tmp/run --at 600,1200   # headless: the World at those ticks as text and JSON (world-T.txt, .json, why-T.txt) and its print; --why mind 3 1200 says why walker 3 decided what it did (exit 4: the game describes no World)
./build/halls/perdia_halls --diff /tmp/run/world-600.txt /tmp/run/world-1200.txt   # what differs between two dumps (exit 0 the same, 1 different); --playtest ... --dumps writes each run's last World too
PERDIA_DUMP=/tmp/run PERDIA_DUMP_AT=300 ./build/halls/perdia_halls   # a Debug window run writes the same dump at tick 300 (core/world_open.h)
PERDIA_TAPE=/tmp/run.tape ./build/halls/perdia_halls   # records the runs played in the window (the last in the file); PERDIA_REPLAY=/tmp/run.tape opens straight into a tape's run (a refused tape exits 4; core/app_tape.h)
tools/check.sh build quick` while writing (build, then every test not labelled `slow`, on all cores, one summary line) and `tools/check.sh build full` once when the change is finished (decided 2026-12-04; docs/guide/08-testing.md, "Test tiers").

## What goes in the repository
Everything tracked is written to be read by the public: code, comments and documents are **impersonal**. No records of
conversations between people or with an AI agent, no "who asked for what", no private circumstances. State decisions and
their reasons as facts ("Decided 2026-11-28: ..."). Session notes that are not meant for the public stay out of the repository
(a gitignored `NOTES.local.md`).

## Documentation
**With every change** (decided 2026-12-02; before, every document was kept up with every change, and the documents cost as much as the code): the header comments (every public header opens with its job, pattern, ownership and an ` * Example (from <file>):`; every public function and type has a comment directly above it; behaviour kept on purpose says "On purpose:"), docs/reference/ (a page per public header, made by `tools/api_index.py --write`; the `engine.api_reference` test fails when a page differs from its header), one CHANGELOG.md entry (what the version changes for a game, with its migration line), README.md's version and, where the change makes it wrong, its "Status and roadmap" (decided 2026-12-06: with every merge that raises `VERSION`; `engine.docs` checks the version; the rest of the README changes when asked), and whatever the `engine.docs` test checks (the cookbooks' snippets are verbatim copies marked `<!-- from: path -->`).
**At a milestone, not before:** ARCHITECTURE.md, docs/MAKING_A_GAME.md and the chapters in docs/guide/, the starter and `tools/new_game/`, TECH_DEBT.md, the rest of README.md (to [docs/README_STANDARD.md](docs/README_STANDARD.md), with fresh pictures: `tools/capture_media.py docs/media/shots-<game>.cfg <program>`) and PLAN.md (decisions are written when they are made).

## The maintainer's review (important)
The maintainer plays the builds and looks for bugs during the work and at its end; what is found is fixed on a new
branch. In any document, never describe merged work as untried, unfinished or waiting for a look.

## Git workflow
- **Never work on `main` directly.** Each milestone or feature gets its own branch (`feature/k1-import`, ...).
- **A branch that passes the short check and whose diff was read is merged to `main` at once** (decided 2026-12-02; no go-ahead is waited for). The merge raises `VERSION` when a game could notice the change, writes the CHANGELOG entry and the README's version, and deletes the branch and its worktree; open branches are then rebased.
- Commit messages end with the Co-Authored-By attribution line.
- Don't push anywhere unless asked.

## Subagents (Claude Code)
`.claude/agents/` holds three subagents for a session started in this folder: **gate-runner** (Haiku: builds, runs
ctest and reports only failures, verbatim), **Explore** (Sonnet: read-only searches) and **docs-checker** (Sonnet: lists
stale documents). They report and never edit. Use them when they save time, not as a step of every change.

**Work in parallel (decided 2026-12-02):** independent changes are built at once, each by an agent on its own branch in
its own worktree (`git worktree add ../wt/<name> -b feature/<name>`, its own build folder inside it). Design, the
engine's seams (the App, the lit pass's internals) and the reading of every diff stay in the main session, which also
does every merge. So that parallel branches merge without conflicts, **a branch does not edit CHANGELOG.md
or `VERSION`**: it hands its CHANGELOG entry over in its report and the merge writes it. No more than eight agents at
once (fewer on a smaller machine).

An agent started in this folder (or in a game made by `tools/new_game.py`) has the `perdia` MCP server through `.mcp.json` (`tools/perdia_mcp.py`): it prefers the server's tools to raw builds, environment variables and file reads. Approving pictures and recording budgets stay a person's steps.

## Assets
The engine ships no art. Art for a game is generated with a local ComfyUI (the tools find it through `COMFYUI_DIR`); every prompt, seed and model licence is recorded beside it.

## Build and run
```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug   # halls and labs; "-DPERDIA_GAMES=halls;labs;starter" adds the starter
cmake --build build
./build/halls/perdia_halls                      # also ./build/labs/perdia_labs, and the hosts ./build/view/perdia_view, ./build/gen/perdia_gen and the host starter ./build/starter_host/perdia_starter_host (its test: ctest -R starter_host); no art ships yet: vectors, and a log of the missing files
tools/check.sh build quick                    # the quiet check: build, quick tier (ctest -LE slow), failures and one summary line; "full" adds the slow tests
ctest --test-dir build --output-on-failure    # 248 tests (PERDIA_TESTS=engine, the default here): the engine's tests built once with the first game of PERDIA_GAMES, halls (PERDIA_ENGINE_TESTS in CMakeLists.txt), the quick checks of the repository (engine.docs, .api_reference, .parts, .describe_names, .words, .tuning_*, .gen_planet, .host, the host kit's `.ui_names`, `.smear3d`, `.orbitcam3d`, `.ballcam3d`, `.tone_note`, `.material3d`, `.narration_text`, `.narration_bake`, the `budget` tests of each scene, the `pictures` tests (slow) of halls and labs, ...), and each folder's own tests, .tuning_bake_rejects and .sizes. PERDIA_TESTS=full (the gate, a release) adds the tests that read a game's lists (PERDIA_ENGINE_TESTS_PER_GAME) for every other game and the slow checks (engine.new_game, .optional_lists, .needs_engine_refuses, .bake_text): 289 with halls, labs and the starter. A game's own repository defaults to PERDIA_TESTS=game: its own tests only
cd build/halls && PERDIA_SCENE=bot PERDIA_SNAP=/tmp/shot PERDIA_SNAP_AT=4,12 ./perdia_halls   # Debug: the bot plays, two PNG pictures saved (core/snap.h); such a run reads no input and writes no player files
cd build/labs && PERDIA_SCENE=bot PERDIA_LAB=hello PERDIA_SNAP=/tmp/shot PERDIA_SNAP_AT=2,6 ./perdia_labs   # one lab alone (`./perdia_labs --labs` prints the labs, one a line, `name<TAB>group<TAB>title`, headless; `PERDIA_LAB=list` opens the list in a window); a saved frame takes the scene alone: PERDIA_SNAP_HUD=ui adds what is drawn in the interface's layer (core/snap.h)
cd build/labs && PERDIA_LAB=block_world ./perdia_labs   # the BLOCK WORLD lab alone: a ring of land, lit and meshed, walked in first person (PERDIA_SCENE=bot lets the bot play it)
python3 tools/perdia_mcp.py                   # the engine's MCP server for an agent (.mcp.json starts it): tools build, test, list, snapshot, dump, why, dump_diff, playtest, replay, picture_check, budget_check; files under build/mcp/; one call by hand: python3 tests/check_mcp_server.py call <tool> '<json>'
cmake --build build --target tidy             # clang-tidy, must print no warnings
tools/capture_media.py docs/media/shots-halls.cfg build/halls/perdia_halls   # the README's pictures and clips (docs/README_STANDARD.md; -DPERDIA_MEDIA=ON keeps them in a Release build)
tools/check_games.sh <build> [<before>]       # the engine change gate: the engine's tests and halls and labs, the starter as it is and as a generated game in one build, one ctest (PERDIA_CHECK_GAMES adds an outside game; its replay fingerprints compared with <before>)
```
Debug builds use ASan + UBSan on Linux (off by default on macOS; `-DPERDIA_SANITIZE=ON` turns them on). A change is done when the short check under "Working rules" passes.
