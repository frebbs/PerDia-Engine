# PerDia Engine for developers

Everything for building, testing and working on the engine. The engine's front page is [README.md](README.md); making
a game on it is [docs/MAKING_A_GAME.md](docs/MAKING_A_GAME.md).

## ▸ Build from source

Needs Linux, CMake 3.26+, Ninja, a C17 compiler (GCC or Clang), SDL3, Python 3, and `glslc` (shaderc) or
`glslangValidator`. On macOS (Metal), `tools/setup_macos.sh` builds what is needed: [docs/BUILDING_ON_MACOS.md](docs/BUILDING_ON_MACOS.md).
```sh
git clone https://github.com/frebbs/PerDia-Engine.git perdia-engine
cd perdia-engine
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DPERDIA_GAMES=halls;labs;starter"   # the default: halls;labs
cmake --build build
./build/halls/perdia_halls                       # also ./build/labs/perdia_labs
                                               # and the starter: ./build/starter_game/perdia_starter_game
./build/view/perdia_view                         # the hosts, programs that are no game: the planet viewer, and ./build/gen/perdia_gen
ctest --test-dir build --output-on-failure     # the engine's tests and the two folders' (PERDIA_TESTS=engine)
```
Each game's program lands in `build/<folder>/` (the starter's in `build/starter_game/`). A Debug build
(`-DCMAKE_BUILD_TYPE=Debug`) has ASan and UBSan (`-DPERDIA_SANITIZE=OFF` turns them off; on macOS they are off unless `-DPERDIA_SANITIZE=ON`), the debug scenes and the
snapshot recorder; CLion opens the folder as it is (`CMakePresets.json`). A game in its own repository builds the
engine from a folder beside it (`../perdia-engine`, or `-DPERDIA_ENGINE_DIR=`); `PERDIA_GAMES` builds several games in one
folder (absolute paths). The default build is `halls` and `labs`; `-DPERDIA_GAMES="halls;labs;starter"` adds the
starter, and the gate (`tools/check_games.sh`) builds all of them with every test (`-DPERDIA_TESTS=full`).

**What the build makes before the engine.** Besides the shaders and each game's baked tuning, the build bakes the
real font (`render/sdffont.h`). `tools/bake_font.c` is a small program of its own (the C library and
`src/third_party/stb_truetype.h`: no SDL, no engine code), compiled first, for the machine doing the build, as the
host tool `perdia_bake_font`, always optimised and with no sanitizers. It is run once for each font file named in
`PERDIA_SDFFONT_FACES` (`assets/fonts/Inter-Regular.ttf` and `Inter-SemiBold.ttf`) and writes
`<build>/sdffont/sdffont_baked_<name>.c`: a distance-field atlas, a glyph table (ASCII and Latin-1), kerning pairs
and line measures as constant C data, compiled into the shared engine. So a program opens no font file while it
runs, a builder needs no font library or tool, and the bake runs again only when a font file or the tool changes; the
same font gives the same bytes on every run (test `engine.bake_font`). A cross build would need the tool built for the
build machine: the build does not do that yet. The font files are Inter 4.1, unchanged, under the SIL Open Font
License 1.1 (`assets/fonts/Inter-LICENSE.txt`, [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)): the one exception
to "no art files in this repository" (decided 2026-12-02). Another font or weight is a pair in `PERDIA_SDFFONT_FACES`
and an `SdfFace`; its licence goes beside it.

Two files in `src/` are written by scripts and never edited by hand, both checked in, so a build runs neither
script: the vector font's round face, `src/render/vecfont_glyphs_round.c`, by `tools/vecfont_round.py` (`--write`
after changing a glyph in the script; `--check` exits 1 when the table is out of date), and the reference pages in
`docs/reference/`, by `tools/api_index.py --write`. The interface's two built-in looks are also kept as text in
`assets/styles/` (`neon.style`, `clean.style`, beside a third look that exists only as text, `round.style`); the `ui_screen` test reads them from the source tree and holds them
to the styles built in code, byte for byte.

## ▸ The repository

| Folder | What it holds |
|---|---|
| `src/` | The engine, in layers (`core`, `render`, `render3d`, `physics`, `input`, `audio`, `ui`, `systems`, `states`) and four parts a game takes (core, 2d, 3d, fps): [ARCHITECTURE.md](ARCHITECTURE.md) |
| `starter/` | The blank start: a first-person walk through one lit room, with the engine's menus around it; what `tools/new_game.py` copies |
| `halls/` | The example game |
| `labs/` | The labs: one program with a small world for each engine feature (docs/guide/09-engine-work.md) |
| `gen/`, `view/` | The hosts: `perdia_gen` (a seeded planet to a glTF file, no window) and `perdia_view` (the same planet live); they link the library `perdia` and no game |
| `assets/` | The engine's shaders (`shaders/`), the real font's files and licence (`fonts/`), the interface's three looks as text (`styles/`) |
| `tests/` | The engine's tests: those that read a game's lists run once per game, the rest once |
| `tools/` | `new_game.py`, `check_games.sh` (the gate), `capture_media.py` (README media), `release/`, the size, docs, parts and words checks, `api_index.py` (the reference pages), `bake_font.c` (the real font's atlas, at build time), `vecfont_round.py` (the vector font's round face), `narration_bake.py` (the speech bake for a host that narrates; with `narration_voice.py` and `narration_remote_worker.py`), tuning and asset tools |
| `docs/` | The guide (`MAKING_A_GAME.md`, `guide/`), the reference (`reference/`, made from the headers), diagrams, media |

## ▸ Tests, checks and the gate

```sh
ctest --test-dir build --output-on-failure      # the engine's tests with the first game, every game's own (PERDIA_TESTS)
cmake --build build --target tidy               # clang-tidy, must print no warnings
tools/check_games.sh <build> [<before>]         # the gate, once at the end of an engine change
```
**The gate** (decided 2026-11-30): the engine's tests and the example; the one starter, as it is and as a game
generated from it by `tools/new_game.py` (the starter is the compatibility surface; the lit paths stay tested by halls
and the labs). A game outside the repository is added with `PERDIA_CHECK_GAMES`, and its replay fingerprints, if it
has a replay tool, are compared against `<before>`. About 40 seconds on 12 threads (`PERDIA_CHECK_JOBS`, 12 unless
set). A game outside the repository is allowed to lag.

A change is **done** when the short check passes, once, when its code is finished (decided 2026-12-02, PLAN.md "How
the work is checked"): the build has zero warnings and `ctest` passes; new functionality is tried in a lab and the
examples. Sanitizer builds, clang-tidy, soak runs, replay fingerprints and the gate are run before a release, or when
asked for. Size limits are enforced by a test: a source file at most 800 lines, a test file 1200, a function 80. The
contract with games may change; no compatibility shim is kept, and each [CHANGELOG.md](CHANGELOG.md) entry's migration
line says what an older game does.

## ▸ Looking at a game without playing it

| Variable | What it does |
|---|---|
| `PERDIA_SCENE=play\|bot\|launch\|achievements\|howto\|scores` | Opens straight on a scene (Debug builds, or `-DPERDIA_MEDIA=ON`) |
| `PERDIA_SNAP=<path> PERDIA_SNAP_AT=<s,s>` | Saves the frames at those seconds as PNG pictures, `<path>_<seconds>.png` (1920 x 1080) |
| `PERDIA_SNAP_FORMAT=raw` | The stills as the GPU's raw bytes instead (`.raw`, 4 a pixel; the log says the byte order) |
| `PERDIA_VIEW=<name>` | A camera the game offers by that name, for pictures (Debug builds: `snap_view_is`, `snap_view_arg` in `core/snap.h`) |
| `PERDIA_SNAP_REC=<start,seconds>`, `PERDIA_SNAP_FPS=<n>` | Records every frame instead, on a fixed clock (30 a second unless set) |
| `PERDIA_SNAP_HUD=none\|show\|ui\|all` | Which of the interface's layers the saved frames take (`render/layer.h`); `none`, the default, is the world alone. A HUD drawn in the scene is always in the picture |
| `PERDIA_LAB=<name>` | The labs: opens that lab and keeps the demo on it (`list`: the list) |
| `perdia_view --frames N --snap FILE.bmp`, `--rec PREFIX`, `--capture none\|ui\|show\|all` | The viewer's own unattended runs: a snapshot, a recording on a fixed clock, and what a saved frame takes besides the world (view/README.md) |
| `--check`, `--version` | Tests the computer without playing (exit code 0: it runs); prints the versions |
| a game's own `PERDIA_<GAME>_...` | Its views and settings (`PERDIA_HALLS_VIEW`, `PERDIA_ORBIT_VIEW`, `PERDIA_HALLS_LIGHTS=n`...): each example's README |

Wayland gives no way to inject keys: scenes and snapshots are how frames are looked at.

## ▸ Measuring

| Tool | What it says |
|---|---|
| F12 (or `PERDIA_PERF=1`) | The performance overlay: fps, average, p99 and worst frame, CPU, swapchain and pacer waits, the depth pass's vertices, instances and lights, GPU memory; `PERDIA_PERF_GPU=1` the GPU's own ms, `PERDIA_PERF_LOG=1` once a second in the log |
| `PERDIA_BENCH=1` | The benchmark: each scene's frame times, CPU- or GPU-bound, the depth pass's peaks, culling, memory and allocations a frame |
| `PERDIA_BENCH_GPU=1`, `PERDIA_BENCH_PARTS=1`, `PERDIA_BENCH_SKIP=...` | The GPU's own time; where the time goes, part by part |
| `PERDIA_BENCH_SOAK=<minutes>` | A soak run: STABLE, GROWING or CHURNING (GPU objects, RSS, heap) |

Measure in a Release build. [docs/guide/08-testing.md](docs/guide/08-testing.md) has the details.

## ▸ The README's pictures and clips

Every picture and clip on the front page is made by `tools/capture_media.py` from a shots file in `docs/media/`
(`shots-<name>.cfg`), with a media build of this repository (the engine's own programs):
```sh
cmake -S . -B build-media -G Ninja -DCMAKE_BUILD_TYPE=Release -DPERDIA_MEDIA=ON
cmake --build build-media
tools/capture_media.py docs/media/shots-halls.cfg    build-media/halls/perdia_halls
tools/capture_media.py docs/media/shots-labs.cfg     build-media/labs/perdia_labs
tools/capture_media.py docs/media/shots-view.cfg     build-media/view/perdia_view       # a host: args: and its own --rec
tools/capture_media.py docs/media/shots-showreel.cfg build-media/labs/perdia_labs        # the hero: a join of parts from three programs
```
Each run plays on a throwaway profile, in game time, so the same shots file gives the same footage. A saved frame
takes the scene alone: a shot that should show a HUD drawn in the interface's layers adds the token
`PERDIA_SNAP_HUD=ui` (docs/README_STANDARD.md). The tool needs Python 3 and ffmpeg with libwebp.
[docs/README_STANDARD.md](docs/README_STANDARD.md) is how a game's own README is laid out.

## ▸ Releases

`tools/release/package.sh <game> --out <dir>` builds, tests and packs a Linux tarball with its own SDL 3 and a launcher
that says what is missing; GitHub Actions builds, tries it on five distributions and publishes it
([docs/guide/10-releases.md](docs/guide/10-releases.md)).

## ▸ The documents

| Document | What it is |
|---|---|
| [ARCHITECTURE.md](ARCHITECTURE.md) | The layers and parts, the contract between the engine and a game, the gate |
| [CHANGELOG.md](CHANGELOG.md) | What each version changed for a game: "Must" and "May" |
| [PLAN.md](PLAN.md) | Decisions and milestones |
| [TECH_DEBT.md](TECH_DEBT.md) | Shortcuts taken knowingly |
| [docs/MAKING_A_GAME.md](docs/MAKING_A_GAME.md) | The guide, with its chapters in [docs/guide/](docs/guide/) and the cookbooks |
| [docs/reference/](docs/reference/README.md) | Every public header and function, made from the headers' comments |
| [docs/diagrams/](docs/diagrams/) | The layers and flows as pictures |
| [CLAUDE.md](CLAUDE.md) | The working rules, for a person or an AI coding agent |
| [docs/HARDWARE.md](docs/HARDWARE.md) | The machine it is built and tested on |

## ▸ The feature list

| | |
|---|---|
| **Drawing** | An SDL_GPU renderer that batches shapes; HDR bloom and an optional CRT filter; layers of a frame (the scene, and an interface drawn after the post-effects at the window's own pixels); neon lines, rings, arcs and domes; round rectangles and lines with round ends; a vector font in three faces, with styled text (weight, slant, a gradient, a shadow); a real font, Inter, from a distance-field atlas baked at build time; particles; a camera that follows, clamps, zooms and shakes; parallax ridges; a layered starfield; menu backdrops of drifting lights; sprites, animation strips, video loops from one atlas, streamed and 4K images, each with a vector fallback |
| **3D** | A perspective camera, and one that rolls; a chase camera; quaternions and steering; far-to-near drawing with no depth buffer; 3D vector meshes, lit and turned any way round, with back-face culling; near-plane clipping; billboards; textured triangles in one draw run; 3D particles; stars and dust round the camera; fog; a lit, depth-buffered pass of a game's own (sun and shadows, point lights, fog, sky and clouds, patterned surfaces) and posed solids for it; camera rigs (first person, third person, orbit, top) switched with a blend; orbits from the clock and stepped by hand |
| **Lit 3D at scale** | Meshes and a height-field ground kept on the GPU, drawn by instancing (up to 32,768 copies a frame); culling of copies, ground blocks and shadow casters; up to 4,096 point and spot lights a frame, clustered; a copy's own glow and see-through; a frame-rate cap with vsync on or off; a GPU memory ledger with a leak check, allocation counts and a soak run; meshes refilled and drawn through shared indices; patterns anchored to a mesh; a whole planet refined round the eye, its patches built on a job queue; lathed and swept shapes; places in doubles for worlds larger than floats |
| **Worlds** | Land as a height map with water and bridges, generated chunk by chunk; a wrapping 3D height map with pads and outposts, scattered props and its drawing; wrapping worlds; noise, and 3D noise in doubles; solid blocks; walls of cells that chip and grow back; tile maps up to 128 x 72 cells, generated rooms and corridors, path-finding round the walls; a spreading grid (fire, blight, swarm); rooms of convex brushes, with doors and lifts that move; a walking map of a 3D world for monsters |
| **Physics** | Bodies with gravity, slopes and jumps; sliding along walls; 2D shot pools; 3D collisions (balls, boxes, capsules, cylinders, rays, swept balls); aiming a falling shot at a moving target, with a target lock; Quake's player movement (walk, run, jump, crouch, steps) through traces against brushes |
| **Controls** | Keyboard, gamepad and mouse (buttons and wheel); a game lists its own actions in its own words; rebinding on a controls screen built from that list; analog sticks and triggers; mouse-look; autofire |
| **Sound** | A mixer; a retro synth whose sounds are data; music streamed from OGG on its own thread; sounds played by the game's events, panned by where they happen |
| **Game engine** | A stack of screens; menus and toasts; an event bus; Classic, Endless, a Daily run and a Campaign of missions, four difficulties; the run's rules (points, combos, extra lives); a tuning file baked into the build and reloaded with a key while playing; save files; a game's own settings; an inventory, speech lines and labels for point and click; a weapon rack; a HUD with bars, a minimap, a radar and a lock sight; the screens round a game (title, launch, pause, settings, controls, high scores and the rest) each a table of parts a game moves, restyles, removes from and adds to, with menu rows in the vector font or the real one and backdrops drawn in code; an interface of pieces (panels, readouts, buttons, switches, sliders, steppers, choices, lists, labels pinned to the world that make room for each other) used with pointer, keys and pad, switched to a readout while a game takes no interface input, its key prompts named from the bindings, its look a style readable from a text file (three shipped), with an options and help overlay and backdrops drawn in code; a reader for a game's own text files; a 3D world toolset: props, doors and keys, pickups, explosive barrels, walkers |
| **Accessibility** | Reduced flashing, a colour aid (danger told by shape, not hue), a larger HUD, game speed, autofire |
| **Releases** | A Linux tarball of any game, with its own SDL 3 and a launcher that says why it did not start and what to install; `--check` and `--version`; built, tried on five distributions and published by GitHub Actions |
| **Hosts** | The engine files that depend on no game as a library, `perdia`; a host runtime with a fixed-step loop, raw input, snapshots and a recorder on a fixed clock; a fixed job queue; a glTF writer; `perdia_gen` (a planet to a file) and `perdia_view` (a viewer with tours) |
| **Tests and tools** | Rules that run headless and deterministic; a replay fingerprint that proves a refactor changed nothing; bots that play through the same input path as a person; a renderer that only collects vertices, for testing drawing; snapshot runs and recordings that take the world alone, or with the interface when asked, and one media tool for every game's README pictures and clips; a benchmark; zero warnings, clang-tidy, ASan and UBSan, and size limits on every file and function, all checked by the build |


## ▸ What's new

**0.54** (2026-12-02): the interface. Layers of a frame (the interface drawn after the post-effects), Inter beside
the vector font's three faces, the interface's pieces, an options and help overlay, styles from text, labels pinned
to a world, camera rigs, and every screen as a table of parts a game changes through one hook.
**0.53** (2026-12-02): a recorder for hosts on a fixed clock; `perdia_view`'s scripted tours; the front page's intro
clip.
**0.52** (2026-12-02): the runtime as a library, `perdia`; a host runtime with no game (`core/host.h`); `perdia_view`,
a window onto a generated planet.
**0.51** (2026-12-02): `perdia_gen`, the first headless host: a seeded planet written as a glTF file; a streaming glTF
writer.

[CHANGELOG.md](CHANGELOG.md) has every version back to 0.1.
