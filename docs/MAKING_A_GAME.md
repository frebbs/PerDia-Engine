# Making a game on PerDia Engine

A guide for a developer, or an AI coding agent, starting a new game on the engine. [ARCHITECTURE.md](../ARCHITECTURE.md) is the
reference for the layout and the contract; [the API reference](reference/README.md) lists every public header of `src/`;
this guide is the route through them. Read `CLAUDE.md` first for the working rules. Games are written in C (C17).

## What kind of game
PerDia Engine is the lit 3D engine (decided 2026-12-04; the 2D and projected half is PerDia Arcade Engine, in its own
repository). Every new game starts from the same blank starter, a walk through one lit room, and builds on the **3D
depth** kind: the engine's lit, depth-buffered pass (`render3d/depth3d.h`), solid shapes with a sun, shadows, point
lights and fog, usually in first person. Levels of brushes, Quake's player movement, and the world toolset's trees, rocks,
crates, barrels, doors, pickups and walkers. Example: `halls/`. The game shares everything round the play (the screens,
input, sound, saves, scores, achievements, tuning, tests) with every other game on the engine.

| | 3D depth |
|---|---|
| How it draws | its own GPU passes (sun shadows, a lit HDR pass with a depth buffer and 4x MSAA), handed to the 2D batch as one picture |
| What it costs | GPU objects for the run (`depth3_init`, freed by `GAME_GPU_SHUTDOWN`), shadow maps, a bigger World (the walking map is about 4 MB) |
| Layers and headers | `render3d/depth3d.h`, `shape3d.h`, `props3d.h`, `physics/brush3d.h`, `mover3d.h`, `pmove3d.h`, `systems/nav3d.h`, `doors3d.h`, `pickups3d.h`, `hazards3d.h`, `walker3d.h`, `events3d.h` |
| Example | `halls/` |
| Cookbook | [3D depth](guide/cookbook-depth.md) |
| Choose it when | walking through rooms and yards seen from inside; solid lit things; a first-person shooter |

**The HUD and the interface.** A 3D game whose picture should stay clear builds its HUD, its options and its help
from the interface's pieces (`ui/ui.h`: panels, readouts, buttons, sliders and lists, used with the pointer, the
keys or a pad), drawn after the post-effects in a real font; labels pinned to things and picking work over
the lit pass (`render/uiview.h`). The screens round the game (title, pause,
settings and the rest) are each a table of parts the game may move, restyle and add to (`ui/screen_layout.h`, the
`GAME_SCREEN_LAYOUT` hook). [Screens and
HUD](guide/05-screens-and-hud.md) has "Which HUD to use" and the recipes; camera rigs (first person, third person,
orbit, top) are in [3D recipes](guide/07-3d-recipes.md).

What every game shares is in [the cookbook for every game](guide/cookbook-shared.md). The engine as parts (core, 2d, 3d,
the first-person part) is drawn in [the parts](diagrams/parts.md).

**Agents that play.** A first-person game can offer playtests: the optional `GAME_PLAYTEST` hook names the game's levels,
goals and agents (the engine's seeker walks to a goal and shoots what the game says), and the game's program then answers
`--playtest` (many seeds, headless, a text and a JSON report and a tape each) and `--replay`; `PERDIA_TAPE` and
`PERDIA_REPLAY` record and replay runs in the window. Copy `halls/game/playtest.c`; [testing](guide/08-testing.md) has
the recipe. A game without the hook loses nothing.

**The World laid open.** A game can describe its World once (`core/describe.h`, the optional hook `GAME_WORLD_DESC`; copy
`halls/game/world_desc.c`) and its program then answers `--dump`, `--why` and `--diff`, its print covers every field, and
the walkers say why they decided what they did; [testing](guide/08-testing.md), "Dumps and why", has the recipe.

## Make the game
[`tools/new_game.py`](../tools/new_game.py) makes a new game's repository from [the starter](../starter/): a first-person walk
through one lit room, with the engine's menus, settings, pause, high scores and demo round it. Nothing about the
game is decided yet.
```sh
tools/new_game.py "My Game"      # makes ../my-game beside the engine
```
`--dir DIR` puts it elsewhere (a folder that may already exist; nothing is overwritten). `--id`, `--exe`, `--save-org`
and `--save-app` change the names derived from the title (a warning names any other game on the machine with the same
save names); `--engine PATH` says where the engine is; `--no-git` skips `git init`. Besides the starter's code it writes
`CMakeLists.txt`, `CMakePresets.json`, `.gitignore`, `.mcp.json` (starts the engine's MCP server, `tools/perdia_mcp.py`: [testing](guide/08-testing.md)), `CLAUDE.md`, `HANDOVER.md`, a README, `CHANGELOG.md`, `DESIGN.md`,
`TECH_DEBT.md`, `ENGINE_CANDIDATES.md` and two Claude Code subagents in `.claude/agents/` (gate-runner: builds and tests,
reports only failures; Explore: searches the game and the engine). The new game builds with `cmake -S . -B build` and
runs as `build/engine/<id>/<exe>`.

**Then the game is shaped in conversation** (decided 2026-12-01): the kind, the player, the world, what makes it hard
and how a run ends are settled one by one and written into the game's `DESIGN.md`; the game is then built from the
starter a piece at a time, its tests passing after each, borrowing from the closest example game and its cookbook. The
new game's `CLAUDE.md` ("Starting the game") says the same to an AI agent working in it. The build model, the steps by
hand and the example games are in [starting a game](guide/01-start.md); the picture is [making a new
game](diagrams/new-game.md).

## Hosts: a viewer instead of a game
Decided 2026-12-15: a new project starts as a **game** or as a **viewer**. A game has the engine's App round it (menus,
settings, saves, scores, a World and rules). A **host** is a program that is no game: it runs on the engine's host runtime
(`core/host.h`) and the library `perdia`, and draws, plays sound and reads input itself, as `view/` and `gen/` do. Choose a
host when the project shows or computes something and has nothing to win or save: a viewer of a world, a lab bench, a tool.
Everything else (a walk through rooms, a score, a run) is a game.
```sh
tools/new_game.py --host "My Viewer"             # a viewer repository in ../my-viewer, from host_starter/
tools/new_game.py --host --science "My Viewer"   # the same, with PerDia Science linked in
```
`--science [PATH]` also works for a game (it writes the variables `PERDIA_GAME_LIBRARY_DIRS`, `PERDIA_GAME_LIBRARIES` and `PERDIA_GAME_LIBRARY_NEEDS` into its `game.cmake`: [starting a game](guide/01-start.md)). The host starter is described in [starting a game](guide/01-start.md), "Hosts: a
viewer instead of a game": its `host.cmake`, its files, its keys and its unattended runs.

### Many bodies on orbits
Decided 2026-12-15: a host that shows thousands of small bodies on orbits (and the orbits as lines) uses
`render3d/kepler_cloud3d.h` and `kepler_lines3d.h`; the places are worked out on the GPU from the date, never stepped.
1. Pack each body as a `KeplerBody3` (the orbit's axes from `kepler_axes_from_elements`, the mean anomaly and the epoch,
   a brightness and a kind). An orbit with e >= 0.99 is refused: place it on the CPU in doubles, as a set of its own.
2. Once: `kepler_cloud3_init`, `kepler_cloud3_set_look` (a palette by kind; a brightness `slope` smaller than the true one
   must be said on the screen), `kepler_cloud3_upload`.
3. Each frame, before `depth3_begin`: `kepler_cloud3_place(&c, renderer_frame_commands(r), days)`, with the date as days in
   a double. Between begin and end: `kepler_cloud3_points`, then set `offset` (the centre relative to the eye, from doubles),
   `scale` (view units per distance unit) and `min_pixels`, and call `depth3_points`. A galaxy-sized view splits the set
   into chunks.
4. Orbits: `kepler_lines3_init`, `kepler_lines3_set` for each orbit (cheap when unchanged), `kepler_lines3_upload`,
   `kepler_lines3_points`, `min_pixels` from `kepler_lines3_half_pixels`, `depth3_points`. An orbit round a moving body
   takes a chunk table with one row an orbit.
5. Release both in the GPU shutdown, before the pass. The KEPLER CLOUD lab is a worked example.

## Reading routes
**Every game** starts the same way: [starting a game](guide/01-start.md), [the files of a game and a
tick](guide/02-files-and-tick.md), then the starter's code (a few short files) and [the cookbook for every
kind](guide/cookbook-shared.md). Keep [testing](guide/08-testing.md) at hand from the first day.

- [The depth cookbook](guide/cookbook-depth.md), then the 3D chapters in this order: [the first-person
  quick start](guide/3d-quick-start.md), [the lit pass](guide/3d-lit-pass.md), [solids and
  movement](guide/3d-solids-and-movement.md), [walkers and their way](guide/3d-walkers-nav.md), [the world
  engine](guide/3d-world-toolset.md), [block worlds](guide/block-worlds.md); [3D recipes](guide/07-3d-recipes.md) for collisions and what a lit game shares with views and orbits. Read `halls/`, from `world.c`, `level.c` and `scene_draw.c`.

Then: [when the engine needs something new](guide/09-engine-work.md) and [releasing a
game](guide/10-releases.md).

**To see one engine feature on its own,** run the labs: `labs/` is one program, `perdia_labs`, with a small world for
each engine feature (Tab: the next lab, L: the list). A new engine feature adds its lab there ([an engine feature's
lab](guide/09-engine-work.md#an-engine-features-lab)).

## Diagrams
[The diagrams](diagrams/README.md): [the layers](diagrams/layers.md), [the parts](diagrams/parts.md), [a game and the
engine](diagrams/contract.md), [one tick](diagrams/tick.md), [one frame](diagrams/frame.md), [the three drawing
paths](diagrams/drawing-paths.md), [making a new game](diagrams/new-game.md). A diagram is a `mermaid` code block, checked
by `engine.docs` for its structure (a known type, paired quotes and brackets, every `subgraph` closed by `end`); a changed
diagram is also rendered once before it is committed (`npx -y @mermaid-js/mermaid-cli -i diagram.mmd -o diagram.png`)
and looked at.

## The chapters
The guide is in chapters, in `docs/guide/`. The first two are read in order; the cookbooks are tables and code to copy; the other chapters are RECIPES, one paragraph or section each, for one engine feature: what it is, how a
game uses it, a short example and the game that does it. A new engine feature adds its recipe to the chapter it belongs
in (and its title to the list below). `tools/check_docs.py` (ctest `engine.docs`) checks that each row lists its chapter's
titles, that every link resolves, that every snippet marked `<!-- from: path -->` is verbatim in that file, and that every
Mermaid diagram is well formed.

| Chapter | What is in it |
|---|---|
| [Starting a game](guide/01-start.md) | How a game is built; What you get, and what you write; The engine gives you; You write; Vectors first; New functionality goes into the engine; Make the game; The save names; Then the game is shaped in conversation; Inside this repository; One game, several kinds of view; Hosts: a viewer instead of a game; Make a viewer; `host.cmake`; The files of a viewer project; Keys; Unattended runs; The example games; By hand |
| [The files of a game, and how a tick works](guide/02-files-and-tick.md) | The files of a game; How a tick works |
| [Cookbook: what every game has](guide/cookbook-shared.md) | I want ... (the table); The World and the engine; An event; A sound for an event; The interface's sounds: a set of your own; A tuned number; A lifetime stat; An achievement; Score, extra lives and a combo; Cheats and slowed runs; Actions and keys; A setting of the game's own; The game's names and hooks; The craft the player chooses; HOW TO PLAY; Pictures with a vector fallback; Music; A text file of the game's own; A test of the rules; A Debug scene to look at; A journal kept in the save |
| [Cookbook: a 3D depth game](guide/cookbook-depth.md) | I want ... (the table); The World of a depth game; A level of brushes; Sweeping a box through the level; Fast traces in a big level; Drawing the brushes; The player's movement; The view between ticks; The lit pass, once a run; A frame of the lit pass; The sun, the sky, fog and shadows; A black hole in the sky; Point lights; A sea with a boat bobbing on it; Models from glTF files; Trees, bushes, grass, mushrooms and rocks; Crates, pillars, wall panels, an arch and lamp posts; Doors and keys; Pickups: health, ammo and keys; Explosive barrels; Walkers: monsters that wander, chase and attack; The engine's events as the game's; Walking figures and their poses; The walking map; Starting a level: the pools filled from a list of things; A hitscan gun; A gun in hand, tracers and fireballs; The HUD over the lit pass; A demo bot in first person |
| [The rules, the lists and the numbers](guide/03-rules-and-lists.md) | The engine's numbers; The engine's words; A bigger game: its own sounds, music and big pictures; A game in its own repository; A tuned number; An event; A sound for it; A sound struck twice, or a layer that starts late; Score, extra lives and a combo; A lifetime stat; An achievement; An enemy kind; Timed effects; Collected weapons; Keeping score; Marked scores; A craft opened by an achievement; A campaign; A text file of your own; A text file baked into the program; Small shared helpers: use them instead of writing your own; The craft, and what the engine reads of them; How long a save file may grow; Streamed pictures by what is on screen; A one-time step at start-up; Sound at a point in the world; Files between ticks; Leaving play; The Daily run's day; Save slots: a story's progress; Snapshots: checkpoints and saving mid-level; Dialogue, choices and cut-scenes as text |
| [Controls, settings and the mouse](guide/04-controls-and-settings.md) | The mouse wheel; The trackpad: scrolling both ways and pinching; Your own actions and controls; An analog control; The engine's own settings: the frame rate; Your own settings; Mouse-look; Mouse-look between ticks; The mouse; Steering by the pointer's place; Mouse-look switched while running; When the default controls change; RENDER starts on NATIVE; Back closes a screen of the World's own |
| [The screens round the game, and the HUD](guide/05-screens-and-hud.md) | Which HUD to use; The HUD somewhere else; The menus' backdrop of drifting lights; The performance overlay, and lines of your own; The launch screen's lines under a craft; Words on screen; Styled words: weight, slant, a gradient, a shadow; A real font: Inter, sharp at any size; The screens' colours: a theme; The screens' words, rows and kind; Text wrapped in a box; A dialogue box over the scene; A front end for a story: your own title menu; A screen as a table of parts; The layers of a frame; A HUD from the pieces; The contract for values the draw must not write; Shown but not live: a readout; A style of your own, in code or as a text file; Labels pinned to the world, and picking from the HUD; An options and help screen over the world; Key names that follow the bindings; What lies behind a screen: a backdrop in code; Recording with and without the interface |
| [3D recipes: views, meshes, collisions and lands](guide/07-3d-recipes.md) | A world in 3D perspective; Pictures in a 3D world; A GPU pass of your own: a depth buffer, your own shaders; Things that reach past the camera (first-person views); A thing that banks, loops or tumbles; Things that collide in 3D; Effects in a 3D world; Falling shots that hit; A land of hills, sea and landing pads that wraps round; Fog in a 3D scene; Trees, rocks or ruins scattered over the land; A map of the whole world, and a radar; Homing: turning towards a target; A sky round a 3D view; A camera that chases a craft; Camera rigs: first person, third person, orbit and top, switched with a blend; A world bigger than a float holds; Orbits from the clock, and gravity wells; Orbits flown by hand: a body stepped under a planet's gravity; Planets: lit spheres and their rings; A tilted map, and picking with the pointer; Traffic on routes: far movers by time, near ones steered; Speed: a wider view and a jump tunnel; Planets and moons at the scale of a solar system; A cockpit round the eye: a canopy frame and dash gauges |
| [A first-person game: the quick start](guide/3d-quick-start.md) | 1. Copy the template into a repository of its own; 2. Say it is a mouse-look game; 3. List the controls; 4. The player in the World; 5. Walls, floors and shots; 6. Draw it from the eye; 7. Give the menus the game's look; 8. Test it and look at it; Next chapters |
| [3D: a lit, depth-buffered pass](guide/3d-lit-pass.md) | What it is; How a game uses it; Meshes kept on the GPU (instancing); Geometry that changes now and then: a pool of refilled meshes; Patterns that ride with a mesh: anchoring; Shapes from a few numbers: lathes, sweeps and rows of windows; A whole planet, finer where the eye is; A planet's air, from orbit to the street; Exposure: how bright the picture is seen; The glow; The sky; The sky by the hour; Many lights: points and spots, clustered; Shadows from lamps; Decals: marks on any lit surface; Irradiance probes: light that bounces, baked; Textured surfaces: walls, floors and ceilings from pictures; A model's material from glTF; Ground kept on the GPU (a height field drawn in rings); Culling; Water: a sea round the eye, its waves shared with the rules; The shapes; Blended things: smoke, fire, beams, glass; Pictures for a pass of your own; A GPU pass of your own; Shaders; Tests; Debug speed |
| [3D: solids and movement](guide/3d-solids-and-movement.md) | How a trace works; Using them; Rigid bodies: things that tumble |
| [3D: walkers and their way](guide/3d-walkers-nav.md) | What it is; The map and the search state; How a game uses it; A door that opens or shuts at runtime; Notes |
| [3D: the world toolset](guide/3d-world-toolset.md) | Props: draw a thing; Rigs: a walking figure; Something in a figure's hand; Doors and keys; Pickups; Explosive barrels; Walkers; The engine's events as the game's (`systems/events3d.h`); Levels that respond: links, switches, lifts, lamps and areas; Time of day and spawning (`systems/dayclock.h`, `daylight.h`, `spawn3d.h`); Testing |
| [Block worlds: a grid of cells](guide/block-worlds.md) | The grid; What reads and writes the grid; Saving a block world; A world without an edge; Rays and bodies in the grid; Looking at, digging and placing; Walking; Light in the grid; Items and blocks; Meshes in the lit pass; Paths through blocks; Far from the origin; Putting it together; Costs |
| [Testing, looking and measuring](guide/08-testing.md) | Test it, and look at it; Testing what your drawing code draws; A screen changed, and proven unchanged for everyone else; Measure the game; Is it the CPU or the GPU?; Which pass takes the time?; Memory: the GPU ledger, churn and leaks; Soak: does anything grow?; Budgets: a test fails when a scene costs more; Picture checks: a test fails when a view no longer looks as approved; Playtests: an agent plays, and a report says what happened; Dumps and why: what is the World, and why did that happen; The print; Why; The MCP server: an agent's tools for the same programs; Test tiers, and a quiet check; Done means |
| [When the engine needs something new, and moving to a newer engine](guide/09-engine-work.md) | When the engine needs something new; Put each new file in one part; Keep it away from the game's headers where it can be; Describe a struct a World holds; The contract may change; keep no shim; An engine feature's lab; A lab that draws through the lit pass; A lab with an interface, a baked file, or something to release when it is left; A program that is not a game: a host; A host in a project of its own; Compute shaders; A host's options; A host's sound; The host kit; Moving a game to a newer engine |
| [Releasing a game, and its README](guide/10-releases.md) | Releasing a game for Linux; The README and its media |

[CHANGELOG.md](../CHANGELOG.md) says what each engine version changes for a game; [RESTRUCTURE_PLAN.md](RESTRUCTURE_PLAN.md)
is a plan for splitting the engine into optional parts.
