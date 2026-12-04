# Plan

## Why
PerDia Engine began as the engine two arcade games shared. In its first week the games built on it asked for a lit 3D
renderer, then for cities, planets, stations and skies made from a seed, then for people, routes, dialogue and
scripts. What it is used for is no longer arcade games: it is building worlds. This plan says what it is now and the
order of the work.

## The goal (stated 2026-12-02)
A base for exploring games and worlds in code, so that the same code is never written twice:

1. **Worlds from a description.** A world imagined and written down as text (a planet like this, a station there, a
   city, its people) is generated from that text and a seed, looked at, changed, saved and exported.
2. **Games of many kinds, 2D and 3D, on the same engine:** not only arcade games and platformers. A game is one host
   of the runtime; what it shows may be a generated world or a hand-made one.
3. **Later:** play over a network, and small AI opponents for one-against-one games that grow harder and learn how a
   player plays. Both rest on what the engine already holds to: a deterministic world, and every player (a person, a
   bot, a replay, a network peer) giving the same kind of input.
4. **For other people, with an AI coding agent as the usual way of working:** everything is text, tested and
   documented so that a stranger and their agent can make a world or a game from it.

## Direction (decided 2026-12-02)
PerDia Engine is **an engine of generators with a runtime**, in three layers:

- **The runtime:** the window, the GPU, input, audio, the 2D batch and the lit pass. It draws and plays what it is
  given and knows no game.
- **Generators:** code that turns a seed and a few numbers into DATA (a planet's patches, terrain, lathed and swept
  shapes, a city, people and their routines). A generator opens no window and needs no GPU; the same seed gives the
  same data on every machine.
- **Hosts:** programs that use both. A game is one host; a viewer that regenerates while numbers are changed is
  another; a headless command that writes a generated world to a file (glTF, a height map) is a third.

What is kept from the arcade engine: plain C17, a deterministic world (a pure function of its seed and its inputs),
fixed memory with noted ownership, everything testable without a window, code-first (no editor of its own, no
scripting language), the labs, and the size and part limits. What changes: the arcade shell (ships, waves, modes, high
scores) becomes an optional part and stops being the core, and the runtime becomes a library a host links against,
where today it is compiled into each game.

**The test bed is the engine's own** (decided 2026-12-02): new functionality is tried in a lab (`labs/`) and in the
examples; the games once built on the engine were throwaway and are gone. A new project starts from the starter.

## The name (decided 2026-12-02)
The project is **PerDia Engine** (it was Neon Kit up to 0.54), renamed in full in 0.55, and "the engine" is the
word for it everywhere: "kit" is gone with the old name.
- The short forms: `perdia` and `PERDIA_` in code and the build (`PERDIA_ENGINE_*` where the old name said `NEON_KIT_*`);
  the library `perdia`; the project `PerDiaEngine`; the folder `perdia-engine`, which games find through
  `PERDIA_ENGINE_DIR`. The engine's own tests are `engine.*`.
- The example programs and the hosts take the prefix (`perdia_orbit`, `perdia_view`, PerDia Orbit), and their save
  folders `perdia/perdia-<name>`: they have no players whose saves would be orphaned.
- Kept on purpose: the words of the LOOK (`render/neon.h`, `neon_line`, `ui_style_neon`, `neon.style`), which name a
  drawing style and not the project; and CHANGELOG.md's entries before 0.55, which are history.
- The repository itself is renamed on the host's side.

## Two engines (decided 2026-12-03)
The repository is forked at 0.62 (the tag `split-base`). The 2D and projected half is **PerDia Arcade Engine**, a
clone in [its own repository](https://github.com/frebbs/PerDia-Arcade-Engine), left as it was at the cut until work on it begins. This repository goes on as
**PerDia Engine**, and its aim is the quality and the speed of lit 3D worlds; its 2D part and arcade examples are
removed in steps. [MIGRATION.md](MIGRATION.md) has what was decided, what is done and the steps left on each side.

## Definition of done
1. **One command makes a world with no window:** a headless host runs a generator from a seed and writes a file another
   program opens (the direction test, step 3 below).
2. **The runtime is a library:** a host links it without supplying a game's `World`, and the arcade shell is a part a
   host may leave out. A windowed host that is no game (a viewer) proves it.
3. **A generated world has a document:** stable ids for what is in it, saved, loaded and exported.
4. A README and a guide a stranger can follow to make a world and a game from it.

## The steps from here
| # | Step | Outcome |
|---|---|---|
| 1 ✅ | Foundations | A job queue in core; 3D noise in doubles; lathe and sweep shapes; a game's configure fails on an engine older than it needs and the build records the engine's commit; compile-time checks on every C struct that mirrors a shader's uniforms. |
| 2 ✅ | Planet scale | The planet renderer on the engine's job queue; one orbit code (the integrator and the planet's shadow beside `kepler.h`); a floating origin and a pattern origin for the lit pass. |
| 3 ✅ | **The direction test** (2026-12-02, engine 0.51) | A headless host: `perdia_gen planet --seed N --out file.glb`, opened in Blender. **Decided 2026-12-02: the direction holds.** PerDia Engine is a world-building engine that games are one use of. |
| 4 | Hosts that are not games | Found at step 3: 118 of the engine's 166 files already depend on no game (the whole renderer, the lit pass, the generators); the 48 that do ARE the arcade shell (the App, the screens, saves, scores, sound, the actions). So the shell is not cut out of the App first: the shared files become a real library (`perdia`), a small host runtime (`core/host.h`: a window, the GPU, a loop, raw input) joins them, and the first windowed host that is no game is built on it: `perdia_view`, a viewer that regenerates a planet as its numbers change and exports it. |
| 5 | The world document | Stable ids for what a generator makes, one place that answers "what is here?", a world saved, loaded and exported; `perdia_gen` and `perdia_view` read and write it. The target (decided 2026-12-02): `perdia_view` watches a world's text file and regenerates what changed on save, so a world is seen while it is built; what is in it is listed by name, picked in the picture and changed with sliders that write back to the file. |
| 6 | More generators as data | Stations and shapes (lathe, sweep), terrain, a city, each a pure function of a seed that outputs data a host draws or exports; generators' numbers in files, not in C. |
| 7 | Players and agents | The players array in the world's update and one `Agent` interface that gives the same input as a person, a replay or a network peer; the generic replay and campaign harness. What network play and learning opponents both stand on. |
| 7b | One model of people | People with routines drawn in 2D or 3D, one pathfinder, limits sized for worlds. |
| 8 | A game shell for any kind of game | The App becomes one host among others on `core/host.h`; menus, settings, saves and controls stay for every game, and ships, waves, modes and high scores become a part a game may leave out (TECH_DEBT TD-002, TD-005), so a game that is not an arcade game carries none of them. |
| 9 | For other people | The name; a public repository; the guide and the new-game and new-world commands tried by someone who has not seen the engine, with an AI agent. |
| Later | Network play; opponents that learn | Deterministic lockstep or rollback on step 7's players array, with desync found by a state hash. Opponents for one-against-one games that adapt to a player, trained and replayed through the same `Agent` interface. |

Steps 1 and 2 were built in parallel on branches (engine 0.44 to 0.50). From step 4 on, a step that changes a seam of the engine is done one at a time.

## The interface (designed 2026-12-02)
What a person reads and acts through, in a game, a viewer or a world: the HUD, the screens round it (options,
settings, help) and their backdrops. One set of pieces, taken as a project needs them, over any of the renderers.

**Decisions**
- **The world's renderers stay three, with no single call over them.** The 2D batch, the projected view
  (`render/eyeview.h`) and the lit 3D pass (`render3d/depth3d.h`) take different things (shapes, a map and an eye, a
  scene of meshes and lights); one call over all three would be the least of each. What is standard is the FRAME: the
  world's layers, then the post-effects, then the interface. And one seam between them, a `UiView`: "where on screen
  is this world point" and "what ray is under this screen point", filled by whichever renderer drew the world. Labels
  pinned to things and picking go through it, so the interface never asks which renderer is in use.
- **The interface has its own pass, after the post-effects, at the window's own pixels.** It is not bloomed or graded
  and stays sharp when the world is drawn smaller than the window (the scene capped at 1080p under a 4K window).
  The bloomed look is kept as a choice of the style: a piece drawn "in the scene" goes through the 2D batch as today,
  which is what an arcade game wants.
- **Pieces are calls, not objects.** `ui_panel`, `ui_label`, `ui_value`, `ui_bar`, `ui_button`, `ui_slider`,
  `ui_list`, `ui_prompt`: each draws itself and returns what the person did to it this tick. No tree of widgets is
  kept; the only state is one fixed `Ui` (the pointer, the piece in focus, the layout's stack), owned by the host.
  Decided: the older pieces (radar, minimap, reticle, cockpit, inventory, speech, toast) are placed by the same
  layout. Built so far: they are drawn as before, each with its own layout numbers, and are not yet placed by the
  new layout (TECH_DEBT TD-042).
- **One input for every piece:** a small `UiInput` (the pointer, confirm, back, the four directions, adjust), made
  from a host's raw `HostInput` or from a game's `Input` actions by two small adapters. Pointer and keys come first;
  the directions are in the struct from the start so that a pad's navigation is added without changing a piece.
- **Layout: the nine anchors, and rows and columns inside a panel.** Units are 1/1080 of the picture's height, so
  1080p is the plain case and 4K is the same layout with twice the pixels. The picture stays 16:9 (letterboxed
  otherwise, as now); other shapes are not designed for.
- **Style is apart from layout:** a `UiStyle` (the font and its sizes, colours by role, a panel's shape and
  opacity, in the scene or after it). The engine carries `neon` (the arcade look, the vector font, bloomed) and
  `clean` (for worlds: a real font, dark panels, no bloom); a project makes its own from either.
- **Two kinds of font.** The vector font (`render/vecfont.h`) stays the arcade face. Beside it, a real font under an
  open licence (SIL OFL), baked at build time into a distance-field atlas so one atlas is sharp at 1080p and 4K. The
  font file and its licence are the one exception to "no art files in this repository".
- **Layers, and what a recording takes.** Every piece is drawn into a layer: WORKING (what the person uses) or SHOW
  (made for a clip). A host or a game says once what a snapshot or a recording takes: the world alone (the default),
  the world with SHOW, or everything. A show HUD is a separate, optional thing a project adds; nothing makes one from
  the working HUD. This replaces `perdia_view`'s `--no-hud`.
- **Screens are panels over the world, or over a backdrop.** Options, settings and help are built from the same
  pieces. A backdrop is drawn in code, still or moving (a colour, a vector picture, stars, a parallax, a world on a
  slow tour). The arcade screens in `states/` are not touched until step 8, and `ui/hud.h` stays while a 2D game
  uses it: every example game keeps building.
- **The title screen is a table of parts** (decided 2026-12-02): the backdrop, the logo, the line under it, the
  menu, the hi-score line, the hint, and parts of a game's own, each with a place, an alignment and a way its words
  are drawn. The default is the arcade title exactly as it was; a game moves, restyles, removes and adds parts through
  a hook (`GAME_SCREEN_LAYOUT`, one for every screen), as it already chooses the menu's rows, and the engine carries a few other layouts to
  start from. The other arcade screens (pause, settings, controls, how to play, high scores, achievements, name
  entry, launch) are tables of the same parts, each with its default unchanged (decided 2026-12-02: now, not at
  step 8); one hook serves every screen.
- **Speed is part of done.** Below 60 frames a second is a failure, judged on the Linux machine
  ([docs/HARDWARE.md](docs/HARDWARE.md)) at 1080p and at 4K. The macOS machine the work is done on for now is not held
  to 60 frames a second at 4K (decided 2026-12-02). The interface's pass has a budget of 0.5 ms a frame at 4K, a few
  draw calls (one per atlas), no allocation in a frame. Decided: its lab shows its time and a test counts its
  vertices. Built: the UI lab shows its pieces and their vertices, and tests bound them; the pass's time is not
  measured yet (TECH_DEBT TD-035).
- **Views of a world** (first person, third person, an orbiting or a map view) are camera rigs, not interface: a
  small part of their own, switched from the HUD.

**The order of building** (each with a lab and a test on the collecting pass)
| # | Piece | Shows as |
|---|---|---|
| 1 | The interface pass, the layers and the recorder's choice | `perdia_view`'s lines drawn sharp after the post-effects; a recording without them |
| 2 | The real font: the bake, the atlas, the text call | the same lines in the `clean` style at 1080p and 4K |
| 3 | `Ui`, `UiInput` and its two adapters, the layout, the style, the reading pieces (panel, label, value, bar) | `perdia_view`'s readout on the same code; `view/view_hud.c` (planned: deleted) rewritten as the viewer's composition of the pieces |
| 4 | The acting pieces (button, slider, list, prompt) with pointer and keys | the UI lab: a switch flipped and a number changed from the interface |
| 5 | `UiView`, labels pinned to the world, picking | a lab: a body picked, its readout shown |
| 6 | Camera rigs | a lab: first and third person, switched from the interface |
| 7 | Backdrops and an options and help overlay | a screen over a moving backdrop made in code |
| 8 | Pad navigation | every piece reached without a pointer |
| 9 | The title screen as parts | the default unchanged; a 3D example with its own layout |
| 10 | The other arcade screens as parts | every default unchanged; one screen restyled in an example |

**The font is Inter** (decided 2026-12-02; SIL Open Font License), regular and semibold, with digits of one width
for numbers that change. **Open:** the interface's pass measured at 4K on the Linux machine.

## How the work is checked (decided 2026-12-02)
A change is done when the build has zero warnings and `ctest` passes: once, when the code is finished. A branch that
passes is merged to `main` at once. Sanitizer builds, clang-tidy, soak runs, replay fingerprints and
`tools/check_games.sh` are for a release, or when asked for. Before this date every
change ran all of them, and every document was brought up to date with every change; both cost more than the code.

## Hardware
Work is done on a macOS machine through Metal ([docs/BUILDING_ON_MACOS.md](docs/BUILDING_ON_MACOS.md)); releases are
checked on the Linux machine of [docs/HARDWARE.md](docs/HARDWARE.md).
