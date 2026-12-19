<h1 align="center">P E R D I A &nbsp; E N G I N E</h1>

<p align="center"><b>A lit 3D engine in C, written by AI agents from plain text, steered by one person.</b><br>
First-person games, block worlds, planets, towns and skies, drawn live in one lit, depth-buffered pass.</p>

<p align="center">
  <a href="docs/media/engine-hero.webp"><img src="docs/media/engine-hero.webp" alt="Four stretches of footage: first person in a sandy courtyard with trees, an arch and walkers, a dark hall lit by coloured lamps, a generated planet coming closer until its snow-capped mountains and a lake fill the view, and a black hole bending the stars behind it" width="100%"></a><br>
  <sub>Four stretches of one engine, all drawn live: the courtyard and the lit halls of its example, a generated planet from the planet viewer, and a black hole in the labs.</sub>
</p>

<p align="center"><sub>C17 &middot; SDL3 &middot; SDL_GPU on Vulkan &middot; Linux &middot; no editor, no scripting language, no hand-drawn art &middot; engine 0.192</sub></p>

<p align="center"><sub>Published from a private working repository in my own GitLab, which keeps the full history from the very first commit. This public copy is squashed at each release, so <a href="CHANGELOG.md">CHANGELOG.md</a> is the history here.</sub></p>

---

PerDia Engine is a game engine for lit 3D worlds, and an experiment in a way of making software. Nearly everything in
this repository (the C, the shaders, the tests, the tools, the documents, this page) was written by AI coding agents
working in a terminal. The input is text: ideas, descriptions, rules and decisions, written in plain English by one
person. The output is code that builds with zero warnings, passes its tests and can be read by someone who knows a
little C.

It is not magic, and it is not autopilot. The agents are fast and tireless; the person decides what is worth
building, in what order, what "good" looks like and when something is wrong. This page shows both halves: what the
engine can do, and how it gets made.

```text
started          28 November 2026, from the code of an earlier arcade game
version          0.192 (1.0 is kept for a real release)
engine source    about 209,000 lines of C in src/, every file opening with what it is for
labs             119 small worlds, one for each feature, each played and replayed by a test
tests            251 in the default build (28 of them marked slow)
commits          1,172 in the private history
art              none in its games: everything on screen is vectors, light and code
```

Its sibling, **[PerDia Arcade Engine](https://github.com/frebbs/PerDia-Arcade-Engine)**, is the engine for 2D and projected-3D arcade and space games (side views,
top-down rooms, shooters, flight in a projected 3D); this one is the engine for lit 3D with a depth buffer.

## ▸ One day, one block game: PerDia Strata

The clearest way to show what the engine and the method do together is a timeline. **PerDia Strata** is an open-world
survival horror game in a world made of blocks, built on this engine in its own repository. Here is 19 December 2026
(times in UTC, from the two repositories' git logs):

| Time | Engine | Game |
|---|---|---|
| 07:12 | 0.160 merged | |
| 07:31 | | The repository opens with the design so far and the engine work it needs first: a read-only survey of the engine at 0.160 lists twelve gaps, B1 to B12 ([PLAN.md](PLAN.md), "Block worlds") |
| 11:35 to 12:11 | | The design, settled in conversation and written down as dated decisions: the genre, the world's heights, the underworld, crafting by skills, material tiers |
| 12:00 to 12:13 | 0.178 to 0.181: a day clock and a spawner, the block grid, binary saves, items and recipes | |
| 12:41 | | **Step 1:** the repository made from the engine's starter by `tools/new_game.py`, with the engine's MCP server attached |
| 12:49 to 13:29 | 0.182 to 0.185: a world without an edge, rays and bodies in the grid, light in the grid, chunk meshes in the lit pass | |
| 12:56 | | Front screen, menus, settings |
| 13:48 | | **Step 2:** a block world from a seed: walk, look, break, place |
| 14:06 to 14:12 | 0.186 and 0.187: paths through blocks, a floating origin | |
| 14:14 | | **Step 3:** the world without an edge, kept on disk in up to eight named worlds |
| 14:41 | | The floating origin, so the player can walk thousands of kilometres from the start |
| 14:27 to 15:14 | 0.188 to 0.191: a hook when play is left, per-face block looks, swimming, shaded block edges | |
| 15:16 | | **Step 4, the look:** per-face looks, rock bands, weathering, plants, a day clock with moonlit nights, fog from the view distance, lamps to place, shaded edges |
| 15:28 | 0.192: the Debug cheat keys follow the game | |

<p align="center">
  <a href="docs/media/strata-land.jpg"><img src="docs/media/strata-land.jpg" alt="Rolling hills of grass blocks dotted with round dark trees, seen from above at noon and fading into a pale haze" width="100%"></a><br>
  <sub><b>PerDia Strata at 15:30:</b> the land round the start from above, at noon (seed 7)</sub>
</p>

<p align="center">
  <a href="docs/media/strata-valley.jpg"><img src="docs/media/strata-valley.jpg" alt="First person on a grassy ledge of blocks at morning, a curved valley of terraced blocks with trees falling away to the left into haze" width="100%"></a><br>
  <sub><b>On the ground:</b> a valley at 09:00, with per-face looks, tufts and fog from the view distance (seed 3)</sub>
</p>

<p align="center">
  <a href="docs/media/strata-moonlit.jpg"><img src="docs/media/strata-moonlit.jpg" alt="A night view of block hills under a bright moon, pale tufts of grass and dark trees lit only by the sky" width="100%"></a><br>
  <sub><b>A moonlit night:</b> no lamp, only the sky's light (seed 7)</sub>
</p>

From an empty starter to a lit, endless, saved block world with day and night took **about two and a half hours** of
the game's own work. By 15:30 Strata stood at about 6,200 lines of C with 10 tests, a 470-line design document and a
387-line story.

To be exact about what that is: it is steps 1 to 4 of a first vertical slice, not a finished game. There are no
creatures yet and no crafting screen in the game. The engine's B-pieces were built
in parallel branches; the times above are when each was **merged**. And it was fast because of everything that came
before it: the engine already had a lit pass, a walking body, saves, menus, a test runner and a starter, and the block
work was planned from the game's survey and built first, so the game found the pieces waiting when it reached for them.

## ▸ Who does what

| The person | The agents |
|---|---|
| Has the ideas: what the engine is for, what a game is about | Turn a description into a plan of branches, each small enough to check |
| Decides the order of the work ([PLAN.md](PLAN.md)) | Write the code, the shaders, the tests, the lab and the reference page of each feature |
| Writes the rules everyone works under ([CLAUDE.md](CLAUDE.md)) | Read each other's diffs; merge what passes; write the CHANGELOG entry |
| Plays the builds and looks for what is wrong | Find and fix what was found, on a new branch |
| Approves the pictures and accepts the performance budgets | Take the pictures and measure the budgets; no tool approves a picture or records a budget |
| Says no | Stop and ask when a task turns out to need a decision |

In practice: one main session plans the work, reads every diff and does every merge. Independent pieces are built at
once by agents in their own git worktrees, up to eight at a time, each on its own branch with its own build folder.
Work that needs design judgment (a renderer change, a save format, the maths of a ray walk) goes to the strongest model;
work that follows a clear pattern goes to a faster one; "where is X?" goes to a small, read-only search agent. Three
helpers live in this repository's `.claude/agents/`: gate-runner (builds and reports only failures), Explore (read-only
searches) and docs-checker (lists stale documents); they report and never edit. A branch
does not touch the CHANGELOG or the version, so parallel branches merge without conflicts.

### The decisions behind it

Everything the agents write rests on decisions a person made. They are written into the repository as plain, dated
facts, so the next session (human or agent) knows them without being told. A few that shaped the engine:

- **2026-11-30: the contract may change.** No compatibility shims, no old names kept for old behaviour; change what is wrong, delete the old path, and write one migration line in the CHANGELOG.
- **2026-12-01: every feature gets a lab.** A small world of its own where it can be seen, played and tested without a game. There are 119 now.
- **2026-12-02: done means the short check passes, once.** Zero warnings and a green `ctest` when the code is finished; not a build after every line.
- **2026-12-02: a branch whose diff was read and that passes the check is merged at once.** No waiting.
- **2026-12-03: the fork.** The 2D half went off to become PerDia Arcade Engine, so this one could aim only at the quality and speed of lit 3D.
- **2026-12-05: the engine names no game built on it.** It takes the words its screens print from the game, and a test checks.
- **2026-12-06: 1.0 is kept for a release.** Until then the versions go 0.99, 0.100, 0.101...
- **2026-12-08: GPU first.** New work runs on the GPU wherever it can, with the CPU beside it where that helps.
- **2026-12-19: block worlds before the block game.** The engine builds what any block world needs, so the game starts on it.

## ▸ How an agent sees what it built

An agent cannot glance at a screen. So the engine was built to be read: every program can run headless, describe
itself as text and prove it did the same thing twice. That is what makes the method work at this speed.

- **The World as text.** `--dump` writes the whole game state at given ticks as text and JSON; `--diff` says what changed between two dumps; `--why` says why a walker decided what it did (`core/dump.h`, `core/why.h`).
- **Agents that play.** `--playtest` lets an agent (a seeker, a bot) play a level headless towards a goal and writes a report and a tape for each seed; `--replay` plays a tape back and says whether it ended in the same World, byte for byte (`core/playtest.h`).
- **Pictures, checked.** Any scene or lab can save frames from a hidden run; a picture check compares them against approved ones (`core/snap.h`, `perdia_picture_check`).
- **Budgets as tests.** A scene's heap allocations, GPU memory and object counts are recorded once by a person and checked by every run after (`tools/budget.py`).
- **Documents that cannot drift.** Code in the guides is checked against the files it was copied from; every public header has a reference page generated from it, and a test fails when they differ.
- **Rules a script enforces.** Include rules between the engine's parts, file and function sizes, no game's words in the engine: each is a test, not a hope.

All of it is offered to an agent through an **MCP server** (`tools/perdia_mcp.py`, Python's standard library only),
which a game made by `tools/new_game.py` gets too:

| Tool | Runs |
|---|---|
| `build`, `test` | The build, and the quick or full test tier: a summary line, then only what failed |
| `list` | The programs, labs, playtest levels and agents, scenes, budgets, pictures and tests |
| `snapshot` | A hidden run that saves pictures of a scene, a lab or a moment of a tape |
| `dump`, `why`, `dump_diff` | The World at a tick, why something happened, what changed |
| `playtest`, `replay` | An agent plays; a tape is played back and compared |
| `picture_check`, `budget_check` | Pictures against approved ones; a scene against its recorded budget |

Every answer starts with the exact command line it ran, so nothing an agent does is hidden from the person reading
along. No shell is used, every path must lie inside the repository, and **no tool approves a picture or records a
budget**: the answer says how a person does it.

The same things by hand, from a shell:
```sh
./build/halls/perdia_halls --playtest --level halls --goal exit --agent seeker --seeds 3 --out /tmp/pt
./build/halls/perdia_halls --replay /tmp/pt/exit-seeker-1.tape   # exit 0: the same World, to the byte
./build/halls/perdia_halls --dump /tmp/run --at 600,1200         # the World at two ticks, as text and JSON
./build/halls/perdia_halls --diff /tmp/run/world-600.txt /tmp/run/world-1200.txt
tools/check.sh build quick                                       # build, quick tests, one summary line
```

## ▸ From a description to a game

```mermaid
flowchart LR
    A["An idea, in words"] --> B["tools/new_game.py: a repository that builds and passes its tests"]
    B --> C["DESIGN.md: decisions settled one by one, each dated"]
    C --> D["A survey: what the engine lacks"]
    D --> E["Engine branches: a lab, tests, docs each"]
    C --> F["Game steps: one branch each, tests passing"]
    E --> F
    F --> G["Playtests, dumps and pictures"]
    G --> H["A person plays it and decides what next"]
    H --> C
```

1. **One command** makes a new game in its own repository: the starter's code under the game's own names, a CMake build, a `CLAUDE.md` with the working rules, a blank `DESIGN.md`, a `HANDOVER.md`, helper agents and the MCP server. It builds, runs and passes its tests before a line of its own.
2. **The game is shaped in conversation.** The player, the world, what makes it hard, how a run ends: each settled and written into `DESIGN.md` as a dated fact. Nothing about the game is decided by the starter.
3. **Gaps go where they belong.** What another game could use is built in the engine, with a lab and tests, and the game raises the engine version it needs. What is only the game's stays in the game.
4. **The game grows a step at a time,** each a branch whose tests pass, each looked at through dumps, playtests and pictures before a person plays it.

```sh
tools/new_game.py "My Game"              # a game in ../my-game, beside the engine
tools/new_game.py --host "My Viewer"     # or a viewer: an orbit camera, one lit object, a readout
cd ../my-game && cmake --preset debug && cmake --build build && ./build/engine/my_game/my_game
```
<p align="center">
  <a href="docs/media/new-game-title.jpg"><img src="docs/media/new-game-title.jpg" alt="The title screen of a game just made by new_game.py: the name MY GAME above the menu of the engine" width="100%"></a><br>
  <sub>A game seconds old: its name on the title, its own save folder, ready to play.</sub>
</p>

What a game draws, in the code of the starter (`starter/game/world_draw.c`): every face of every brush into the lit
pass. The comments are written for someone learning C; ownership, lifetimes and the stack are said out loud.

<!-- from: starter/game/world_draw.c -->
```c
/* The faces of every visible brush: each face of a convex solid is a convex polygon. */
static void draw_brushes(Depth3 *d, const Level *l)
{
    static const Color COLORS[MAT_COUNT] = { { 0.30f, 0.31f, 0.34f, 1 }, { 0.42f, 0.44f, 0.48f, 1 }, { 0, 0, 0, 1 } };
    static const Depth3Pattern PATTERNS[MAT_COUNT] = { DEPTH3_PATTERN_GRATING, DEPTH3_PATTERN_PANELS, DEPTH3_PATTERN_PLAIN };
    for (int i = 0; i < l->brush_count; i++) {
        const Brush3 *b = &l->brushes[i];
        if (b->material == MAT_CLIP || b->material < 0 || b->material >= MAT_COUNT) continue;
        for (int p = 0; p < b->plane_count; p++) {
            Vec3 pts[BRUSH3_MAX_FACE_POINTS];   /* the face's corners: on the stack */
            const int n = brush3_face(b, p, pts);
            if (n >= 3) depth3_polygon(d, pts, n, b->planes[p].normal, COLORS[b->material], 0.0f, PATTERNS[b->material]);
        }
    }
}
```

[docs/MAKING_A_GAME.md](docs/MAKING_A_GAME.md) is the guide: [starting a game](docs/guide/01-start.md),
[the files of a game and a tick](docs/guide/02-files-and-tick.md), the cookbooks [for every game](docs/guide/cookbook-shared.md)
and [for a lit 3D game](docs/guide/cookbook-depth.md), [block worlds](docs/guide/block-worlds.md),
[testing](docs/guide/08-testing.md), [engine work](docs/guide/09-engine-work.md); [the reference](docs/reference/README.md)
has every public function.

## ▸ What it can do

Everything below is drawn by the engine's own programs: its example `halls/`, the planet viewer and the labs. Each part
names the headers that do it and the labs that show it alone.

<p align="center">
  <a href="docs/media/halls-courtyard.webp"><img src="docs/media/halls-courtyard.webp" alt="First person through a red door into a courtyard of sand with trees, lamp posts, an arch and walkers, then to a glowing exit" width="100%"></a><br>
  <sub><b>The courtyard:</b> brush rooms, doors, walkers, sun shadows (the example, halls)</sub>
</p>

<p align="center">
  <a href="docs/media/halls-lights.webp"><img src="docs/media/halls-lights.webp" alt="A walk through dark halls lit by hundreds of small coloured lamps" width="100%"></a><br>
  <sub><b>Many lights:</b> hundreds of lamps shaded in one pass (halls)</sub>
</p>

### Light: one pass for everything

`render3d/depth3d.h` draws the world in one depth-buffered HDR pass: sun shadows in two cascades, shadows from lamps,
up to 4,096 clustered point and spot lights a frame, fog, a sky with clouds, bloom and tone mapping, ambient occlusion,
decals, and irradiance probes baked on the GPU for the light that bounces. Surfaces carry colour, relief, shine and
glow pictures; models carry glTF's full metallic-roughness material, skinning, animation layers, IK and morph targets.
Smoke, fire and glass are sorted, soft-edged quads; sparks and dust are particles simulated on the GPU.
Labs: `LOOK`, `LAMP SHADOWS`, `PROBES`, `PROBE LIGHT`, `DECALS`, `PBR`, `ANIMATION`, `MORPH`, `PARTICLES`, `BLEND`.
Guide: [the lit pass](docs/guide/3d-lit-pass.md).

<p align="center">
  <a href="docs/media/labs-surface.jpg"><img src="docs/media/labs-surface.jpg" alt="A brick wall, a concrete ramp and a tiled floor in the lit pass, with sunlight raking across the bricks so that every mortar line catches the light" width="100%"></a><br>
  <sub><b>Surfaces:</b> relief, shine and glow found from the world, no unwrapping (SURFACE)</sub>
</p>

<p align="center">
  <a href="docs/media/labs-reflect.jpg"><img src="docs/media/labs-reflect.jpg" alt="Five faceted spheres in a row on a dark floor under a starry sky, from a plain matte one on the left to a mirror on the right that shows the sky in each facet" width="100%"></a><br>
  <sub><b>Reflections:</b> from matte to mirror, the sky in each facet (REFLECTIONS)</sub>
</p>

<p align="center">
  <a href="docs/media/labs-blend.webp"><img src="docs/media/labs-blend.webp" alt="A walled yard with a small fire and a column of dark smoke rising behind a crate, a sweeping beam of light, and a pane of glass with the beam seen through it" width="100%"></a><br>
  <sub><b>Smoke, fire, beams and glass</b> in a second sub-pass (BLEND)</sub>
</p>

<p align="center">
  <a href="docs/media/halls-water.webp"><img src="docs/media/halls-water.webp" alt="A beach at dusk with a bright low sun glittering on a rough sea; red buoys, crates and a boat ride the waves" width="100%"></a><br>
  <sub><b>A sea:</b> waves made on the GPU, the same height worked out on the CPU so a boat bobs on it (halls)</sub>
</p>

### Block worlds

The newest part, and the one PerDia Strata stands on. A grid of one-metre cells in chunks of 16 x 16 x 16 sections
with palettes (`physics/block3d.h`); a world without an edge, streamed round the player and saved in copy-on-write
region files with LZ4 (`physics/block3d_stream.h`, `systems/regions.h`); a ray walk and a swept box so the engine's
walking body works in blocks unchanged (`physics/block3d_trace.h`); sky and block light spread through the grid and
mended on each edit (`physics/blocklight3d.h`); compact chunk meshes in the lit pass with hidden faces removed, corner
shading, cutouts and per-face looks (`render3d/block3d_mesh.h`); paths for walkers through the blocks
(`systems/blockpath3d.h`); a floating origin for walks of thousands of kilometres (`physics/block3d_origin.h`);
swimming; items, recipes, a hotbar and a crafting screen (`systems/items.h`, `systems/recipes.h`); a day clock and a
spawner (`systems/dayclock.h`, `systems/spawn3d.h`).
Labs: `BLOCKS`, `BLOCK STREAM`, `BLOCK RAYS`, `BLOCK LIGHT`, `BLOCK MESHES`, `BLOCK WORLD`, `BLOCK PATHS`, `FAR WALK`, `FACE LOOKS`, `SWIM`, `ITEMS`, `DAY`, `SPAWNER`.
Guide: [block worlds](docs/guide/block-worlds.md), with how the pieces call each other.

### Worlds from a seed

A whole planet is a cube sphere of patches refined round the eye and built on worker threads from 3D noise in
doubles, so the same code draws it from orbit and from a few metres up, the same on every machine (`render3d/planet3d.h`).
Near the ground it goes on: air with night lights, a cloud deck, a sea down to the beach, ground detail, forests and
fields. A town comes from a seed too: its plan, its buildings, traffic and people on its streets. `perdia_view` shows a
planet live; `perdia_gen` writes the same planet to a glTF file with no window and no GPU.
Labs: `PLANET 3D`, `PLANET AIR`, `CLOUDS`, `PLANET SEA`, `FOREST`, `CITY PLAN`, `TOWN`, `PEOPLE`.

<p align="center">
  <a href="docs/media/view-descent.webp"><img src="docs/media/view-descent.webp" alt="A generated planet with blue seas and white mountains seen from far away, then coming closer until a lake with a sandy shore and snow-capped mountains fill the view" width="100%"></a><br>
  <sub><b>From orbit to the shore</b> in one camera move (the planet viewer)</sub>
</p>

<p align="center">
  <a href="docs/media/view-orbit.jpg"><img src="docs/media/view-orbit.jpg" alt="A small generated planet against stars and the Milky Way: blue seas, green lowland, brown highland and white snowy peaks, lit from one side" width="100%"></a><br>
  <sub><b>A planet from orbit:</b> made from a seed and a few numbers</sub>
</p>

<p align="center">
  <a href="docs/media/view-coast.jpg"><img src="docs/media/view-coast.jpg" alt="The same kind of planet from a few tens of metres up: snow-capped mountains above green slopes and a blue lake with a sandy shore, the readout of the viewer at the bottom left" width="100%"></a><br>
  <sub><b>The same planet, 60 m up:</b> eight levels finer below the camera</sub>
</p>

<p align="center">
  <a href="docs/media/labs-wormhole.jpg"><img src="docs/media/labs-wormhole.jpg" alt="A sphere in a starry sky showing the sky of another galaxy through it, with a thin bright ring and stars bent round its edge" width="100%"></a><br>
  <sub><b>A wormhole:</b> another sky seen through a sphere (WORMHOLE)</sub>
</p>

### Black holes, and other excuses for maths

A black hole in the sky has its rays traced through the Schwarzschild orbit equation in the sky's shader: the shadow,
the photon ring, the disc bent over the top and under the bottom, the approaching side brighter and bluer. The same
physics is in C (`render3d/blackhole3d.h`) so the tests can check the shader's sums.

<p align="center">
  <a href="docs/media/labs-black-hole.webp"><img src="docs/media/labs-black-hole.webp" alt="A black hole with a bright accretion disc bent over its top and under its bottom against a starfield, then the same black hole against a daytime sky and a night sky" width="100%"></a><br>
  <sub><b>A black hole</b> against space, a day sky and a night sky (BLACK HOLE)</sub>
</p>

### GPU compute, drawn where it lies

Compute shaders run on the frame's command buffer (`render/gpu_compute.h`). Built on them: a Fourier transform in 1D,
2D and 3D with a Poisson solver for gravity, a neighbour grid rebuilt every frame, meshes written on the GPU. What a
compute shader writes is drawn from where it lies: point sets of a million spots in one draw call, volumes ray-marched
in the lit pass, isosurfaces, height fields drawn as water with refraction and caustics. A camera spans hundreds of
megaparsecs down to a planet (`render3d/vast3d.h`).
Labs: `COMPUTE`, `FFT`, `NEIGHBOURS`, `GPU WRITTEN`, `POINTS`, `VOLUME`, `ISOSURFACE`, `FIELD`, `VAST SCALE`.

<p align="center">
  <a href="docs/media/labs-neighbours.jpg"><img src="docs/media/labs-neighbours.jpg" alt="A glass box full of soft spheres coloured blue where a sphere is alone and red where it is crowded, a splash of them thrown up one side" width="100%"></a><br>
  <sub><b>A neighbour grid:</b> 262,144 spheres found by their neighbours on the GPU</sub>
</p>

<p align="center">
  <a href="docs/media/labs-field.jpg"><img src="docs/media/labs-field.jpg" alt="A square tank of rippling water on legs over a lined screen, bright caustic rings spread on the screen below it" width="100%"></a><br>
  <sub><b>Water in a tank:</b> refraction and caustics from one GPU buffer</sub>
</p>

<p align="center">
  <a href="docs/media/labs-points.jpg"><img src="docs/media/labs-points.jpg" alt="A spiral galaxy of four hundred thousand stars in pink, white and gold, with a dark cube in front of it, under a starry sky" width="100%"></a><br>
  <sub><b>Point sets:</b> 400,000 stars, one draw call</sub>
</p>

<p align="center">
  <a href="docs/media/labs-fft.jpg"><img src="docs/media/labs-fft.jpg" alt="Three squares side by side: a turning square, its spectrum as a bright cross with a hot centre, and the potential of four masses drawn as nested contour lines with deep wells" width="100%"></a><br>
  <sub><b>The Fourier transform:</b> a field, its spectrum and the potential of four masses</sub>
</p>

<p align="center">
  <a href="docs/media/labs-gpu-written.jpg"><img src="docs/media/labs-gpu-written.jpg" alt="A disc of twenty thousand small crates laid in spiral rows on a dark green sea, all of it written by compute shaders" width="100%"></a><br>
  <sub><b>Written on the GPU:</b> a sea and its crates, from compute shaders</sub>
</p>

<p align="center">
  <a href="docs/media/labs-vast-scale.jpg"><img src="docs/media/labs-vast-scale.jpg" alt="A faint cube of blue dots round a glowing orange point in black space, a scale bar of 200 thousand light years at the lower right" width="100%"></a><br>
  <sub><b>Vast scale:</b> a camera from a box of 10^23 m down to a planet</sub>
</p>

### On foot: a first-person toolkit

Levels written as text and read again when saved; Quake-style movement; brushes, doors, lifts, switches and lamps that
respond; props and fittings; machines from rigid parts; walkers, turrets and drones that find their way and fight back;
rigid bodies; a weapon in hand with sway, bob and kick; sound at a point in the world; save slots, checkpoints and
quick saves.
Labs: `LEVEL TEXT`, `LINKS`, `MACHINES`, `WALKERS`, `RIGID BODIES`, `WEAPON VIEW`, `SOUND 3D`, `SAVE SLOTS`.
Guide: [the 3D quick start](docs/guide/3d-quick-start.md), [solids and movement](docs/guide/3d-solids-and-movement.md), [walkers](docs/guide/3d-walkers-nav.md), [the world toolset](docs/guide/3d-world-toolset.md).

<p align="center">
  <a href="docs/media/labs-machines.webp"><img src="docs/media/labs-machines.webp" alt="A walker, a crawler, a turret, a drone and a strider on a grey plain: legs plant their feet, heads and guns turn to a target" width="100%"></a><br>
  <sub><b>Machines from rigid parts:</b> legs plant their feet, heads and guns turn to a target (MACHINES)</sub>
</p>

<p align="center">
  <a href="docs/media/halls-store.jpg"><img src="docs/media/halls-store.jpg" alt="First person in a lit store room: a green-faced walker with glowing eyes stands close, a red door and a pillar behind it, a pistol at the lower right" width="100%"></a><br>
  <sub><b>A walker close up</b> in the store room (halls)</sub>
</p>

<p align="center">
  <a href="docs/media/labs-level-text.jpg"><img src="docs/media/labs-level-text.jpg" alt="A level seen from above with its ceilings left out: a hall, a store and a yard of rooms with doorways, steps, a ramp, a glowing light with a yellow cell, crates and a spawn marker" width="100%"></a><br>
  <sub><b>A level as text,</b> seen from above with its ceilings left out (LEVEL TEXT)</sub>
</p>

<p align="center">
  <a href="docs/media/labs-props-skin.jpg"><img src="docs/media/labs-props-skin.jpg" alt="Crates, rolling and hazard-striped barrels, a pillar, a wall panel, rocks, pickups and lamp posts standing in front of a brick wall on a tiled floor, some plain and some wearing textured skins" width="100%"></a><br>
  <sub><b>Props,</b> plain and in skins (PROPS SKIN)</sub>
</p>

<p align="center">
  <a href="docs/media/labs-snapshot.jpg"><img src="docs/media/labs-snapshot.jpg" alt="Three panels: a world of five bouncing dots, a checkpoint kept in memory as 193 bytes, and a save as 195 bytes of a world of 1156 bytes, each drawn as a grid of dots" width="100%"></a><br>
  <sub><b>Snapshots:</b> a checkpoint and a save, drawn as their bytes (SNAPSHOT)</sub>
</p>

### Interfaces that teach, and hosts that are no game

The interface has its own pass at the window's own pixels: panels, graphs, numbers that can be scrubbed and typed,
typeset maths, hover tips and guided tours with an arrow to what they light. A **host** is a program on the engine that
is no game (`core/host.h`): it gets settings, a mixer with narration, hidden runs for recording and tests, and a kit of
cameras, names in the world and materials.
Labs: `UI SCREEN`, `GRAPH`, `FORMULA`, `UI TEACH`, `NARRATION`, `ORBIT CAMERA`. Guide: [screens and HUD](docs/guide/05-screens-and-hud.md).

<p align="center">
  <a href="docs/media/labs-ui-screen.jpg"><img src="docs/media/labs-ui-screen.jpg" alt="A settings panel with three tabs, a switch, a slider and a stepper in a neon style, over a dark world with labels pinned to circling bodies and arrows at the edge" width="100%"></a><br>
  <sub><b>A settings screen</b> over a world with labels pinned to it (UI SCREEN)</sub>
</p>

<p align="center">
  <a href="docs/media/labs-graph.jpg"><img src="docs/media/labs-graph.jpg" alt="A panel with a graph of a damped spring's position and velocity over time and, under it, its phase portrait as a fading spiral" width="100%"></a><br>
  <sub><b>A graph:</b> a spring in time and in phase (GRAPH)</sub>
</p>

<p align="center">
  <a href="docs/media/labs-formula.jpg"><img src="docs/media/labs-formula.jpg" alt="A page of typeset equations in three columns, with a large fraction in the middle whose denominator is lit in blue" width="100%"></a><br>
  <sub><b>Typeset maths,</b> parts lit by name (FORMULA)</sub>
</p>

<p align="center">
  <a href="docs/media/labs-ui-teach.jpg"><img src="docs/media/labs-ui-teach.jpg" alt="A small panel of controls, a readout with a lit frame and a blue arrow pointing at it from a coach card that says step 4 of 6" width="100%"></a><br>
  <sub><b>A guided tour:</b> a lit piece and an arrow from the card (UI TEACH)</sub>
</p>

### Built on it

**PerDia Physics** is a host on the engine: thirty-nine experiments in lit 3D, each showing one law of nature, with
spoken maths lessons, guided tours and narration. Most of versions 0.100 to 0.131 were built for it, and each such
feature went into the engine with a lab of its own. **PerDia Strata** (above) is the block game, a few hours old at
version 0.192. Both live in repositories of their own.

<p align="center">
  <a href="docs/media/physics-hydrogen.jpg"><img src="docs/media/physics-hydrogen.jpg" alt="A hydrogen orbital as a faint glowing cloud of orange, pink and blue lobes meeting at a red nucleus among stars" width="100%"></a><br>
  <sub><b>Hydrogen:</b> an orbital cloud ray-marched by compute shaders</sub>
</p>

<p align="center">
  <a href="docs/media/physics-milky-way-earth.jpg"><img src="docs/media/physics-milky-way-earth.jpg" alt="The Earth seen from space with Australia and New Zealand in orange and green and the seas in deep blue" width="100%"></a><br>
  <sub><b>The Earth:</b> a world turning in the Milky Way world</sub>
</p>

<p align="center">
  <a href="docs/media/physics-kilonova.jpg"><img src="docs/media/physics-kilonova.jpg" alt="A great blue cloud of debris thrown out round a bright point with a narrow white jet through it, among stars" width="100%"></a><br>
  <sub><b>A kilonova:</b> two neutron stars merging, drawn from GPU buffers</sub>
</p>

## ▸ In the box

### The labs: 119 small worlds

One program, `perdia_labs`, holds a lab for each engine feature. Each is one file, `labs/game/lab_<name>.c`, ending in
one `LAB_DEFINE` line; its group's test starts it, lets its bot play for ten seconds, replays it from the same seed,
compares the two byte for byte, draws it and runs its own check. [labs/README.md](labs/README.md) says what each shows.

| Group | Labs |
|---|---|
| `lit` | AMBIENT OCCLUSION, ANCHORED, ANIMATION, BALL CAMERA, BLACK HOLE, BLEND, BLOCK MESHES, CLOUDS, COMPUTE, DAY, DECALS, EXPOSURE, FACE LOOKS, FACETED SHAPES, FFT, FIELD, GLTF, GPU BUDGET, GPU WRITTEN, GROUND DETAIL, ISOSURFACE, KEPLER CLOUD, LAMP SHADOWS, LATHE 3D, LOOK, MATERIALS, MESH REFILL, MODEL, MORPH, NEIGHBOURS, NOISE 3D, ORBIT CAMERA, PARTICLES, PBR, PLANET 3D, PLANET AIR, PLANET CAMERA, PLANET LAKE, PLANET SEA, PLANET SURFACE, POINTS, PROBE LIGHT, PROBES, PROPS SKIN, REFLECTIONS, SMEARS, SPINNING HABITAT, SURFACE, VAST SCALE, VOLUME, VOLUME LIGHT, WEAPON VIEW, WORMHOLE |
| `world` | BLOCK LIGHT, BLOCK PATHS, BLOCK RAYS, BLOCK STREAM, BLOCK WORLD, BLOCKS, BUILDINGS, CITY PLAN, FAR WALK, FOREST, ITEMS, LEVEL TEXT, LINKS, MACHINES, PEOPLE, PROJECTILES, REPEATING TRACK, RIGID BODIES, SPAWNER, STREETS, SWIM, TOWN, TOWN CAMERA, UNITS, WALKERS, WORLD OPEN |
| `ui` | DIALOGUE, FORMULA, GRAPH, HOST SETTINGS, JOURNAL, LAYERS, MENU ROWS, NAMES, SCREEN LAYOUT, SCRIPT, SDF FONT, STORY FRONT END, THEME FACE, TITLE LAYOUT, UI, UI DRAG, UI NUMBERS, UI PANELS, UI SCREEN, UI SCROLL, UI TEACH, VECFONT |
| `save` | CHUNK STORE, SAVE SLOTS, SLOT LIST, SNAPSHOT |
| `controls`, `sound` | AGENTS, PLAYTEST, POINTER STICK, WANTS BACK; HOST AUDIO, MUSIC, NARRATION, SOUND 3D, SYNTH, TONES |
| `basics` | BAKE TEXT, EFFECTS, HELLO, JOBS |

<p align="center">
  <a href="docs/media/labs-model.jpg"><img src="docs/media/labs-model.jpg" alt="A textured sphere with brown and blue panels and a glowing cyan band beside a plain grey sphere on a tiled floor" width="100%"></a><br>
  <sub><b>Model:</b> detail from pictures, beside a plain mesh</sub>
</p>

<p align="center">
  <a href="docs/media/labs-facet.jpg"><img src="docs/media/labs-facet.jpg" alt="A wall of raised silver panels, a lathed column with a glowing band and a curved parapet with a yellow rail under a starry sky" width="100%"></a><br>
  <sub><b>Faceted shapes:</b> panels, chamfers, a bent arc, a finish by colour</sub>
</p>

<p align="center">
  <a href="docs/media/labs-lathe3d.jpg"><img src="docs/media/labs-lathe3d.jpg" alt="A tank, a dome with lit windows, an upright blue ring and a tapering pylon on a tiled floor" width="100%"></a><br>
  <sub><b>Lathe 3D:</b> shapes from a profile and a path</sub>
</p>

<p align="center">
  <a href="docs/media/labs-habitat.jpg"><img src="docs/media/labs-habitat.jpg" alt="The inside of a spinning ring habitat: the floor climbs up and over ahead and behind, with pillars and a wall of tiles" width="100%"></a><br>
  <sub><b>Spinning habitat:</b> walk a flat deck, the picture bends</sub>
</p>

<p align="center">
  <a href="docs/media/labs-items.jpg"><img src="docs/media/labs-items.jpg" alt="A crafting table with a grid and its result, a furnace with fuel, a chest, a pack and a hotbar of stacks of items, counters below" width="100%"></a><br>
  <sub><b>Items:</b> containers, recipes from a file, a hotbar, a held stack</sub>
</p>

<p align="center">
  <a href="docs/media/labs-slot-list.jpg"><img src="docs/media/labs-slot-list.jpg" alt="A NEW GAME screen with four save slots, one marked record damaged and one complete, in a neon style" width="100%"></a><br>
  <sub><b>Slot list:</b> new asks before it overwrites, load refuses what the game refuses</sub>
</p>

<p align="center">
  <a href="docs/media/labs-sdffont.jpg"><img src="docs/media/labs-sdffont.jpg" alt="The same words in two weights of a real font and in the vector font, at sizes from 12 to 96, with kerning pairs and tabular digits" width="100%"></a><br>
  <sub><b>SDF font:</b> Inter from a distance-field atlas, beside the vector face</sub>
</p>

<p align="center">
  <a href="docs/media/labs-weapon-view.jpg"><img src="docs/media/labs-weapon-view.jpg" alt="A white gun in first person over a floor of tiles with a cube beside it and a tracer flying away" width="100%"></a><br>
  <sub><b>Weapon view:</b> sway, bob, kick and raise from a few numbers</sub>
</p>

<p align="center">
  <a href="docs/media/labs-volume.jpg"><img src="docs/media/labs-volume.jpg" alt="A glowing blue and orange cloud rising from a tiled floor beside a grey post, under stars" width="100%"></a><br>
  <sub><b>Volume:</b> a cloud ray-marched in the lit pass</sub>
</p>

<p align="center">
  <a href="docs/media/labs-isosurface.jpg"><img src="docs/media/labs-isosurface.jpg" alt="A blue shiny drop above and below an orange ring on a grey tiled floor, lit as a solid" width="100%"></a><br>
  <sub><b>Isosurface:</b> the skin of a field at one level, lit as a solid</sub>
</p>

### Examples, hosts and tools

| What | Where | For |
|---|---|---|
| **halls** | `halls/` | The example game: a first-person walk through brush rooms and a courtyard, and the game the engine's tests are built with |
| **The starter** | `starter/` | A blank first-person walk through one lit room, which `tools/new_game.py` copies into a new game |
| **The host starter** | `host_starter/` | A blank viewer: one lit object, an orbit camera, a clock, a readout (`tools/new_game.py --host`) |
| **perdia_view**, **perdia_gen** | `view/`, `gen/` | A planet live in a window; the same planet written to a file with no window and no GPU |
| `tools/perdia_mcp.py` | | The MCP server above |
| `tools/check.sh` | | The quiet check: build, tests, only failures, one summary line |
| `tools/check_games.sh` | | The gate before a release: the engine, the examples and the starter, as they are and as a generated game, with sanitizers |
| `tools/capture_media.py` | | Every picture and clip on this page, from the shots files in `docs/media/`, on a fixed clock |
| `tools/api_index.py` | | The reference pages in `docs/reference/`, from the public headers |
| `tools/check_docs.py`, `check_parts.py`, `check_sizes.py`, `check_words.py` | | The documents, the include rules, the size limits and the game-free words, each as a test |
| `tools/release/` | | A Linux release of a game, with its own SDL3 and a launcher that says what is missing |

### Tests

| Tier | Command | What it runs |
|---|---|---|
| Quick | `tools/check.sh build quick` | Builds, then the 223 tests not marked `slow`; for while a change is written |
| Full | `tools/check.sh build full` | All 251, once, when a change is finished |
| Gate | `tools/check_games.sh <build>` | Everything, the starter as a generated game too; before a release |

Most of the engine is tested with no GPU: the renderers can record what they would draw, so tests check vertices and
draw runs. A Debug build adds AddressSanitizer and UBSan, and a ledger counts every GPU object and fails the run on a leak.

## ▸ How it is organised

The engine is a library plus the games and hosts built on it. `src/` is in layers (`core`, `render`, `render3d`,
`physics`, `input`, `audio`, `ui`, `systems`, `states`) and in **parts** that a game takes by including their headers:

| Part | Holds | May include |
|---|---|---|
| `core` | The window and GPU, input, audio, the interface, fonts, saves, tuning, the job queue | itself |
| `fps` | The lit pass, props, brushes and movement, walkers, doors and pickups | `3d`, `core` |
| `3d` | 3D physics and maths (the block grid among them), and the projected renderer of the arcade kind | `core` |
| `2d` | The 2D renderer and physics of the arcade kind, being cut out | `core` |

**The contract.** A game supplies lists as headers the engine includes (actions, events, sounds, stats, tuning, words)
and a few functions: `world_update`, the rules, 60 times a second with a fixed step and pure (it never draws, plays or
reads a file), and `world_draw`, a frame from the World and the fraction of a tick. Because the World is a function of
its seed and its inputs, tests run it headless, bots and agents play it, tapes replay it to the byte, and recordings
take the same frames on every run. Nothing in the game loop allocates; work a frame cannot afford goes to a fixed job
queue. [ARCHITECTURE.md](ARCHITECTURE.md) has the layers, the contract and the diagrams.

## ▸ Build and run

Linux with a Vulkan GPU. Needs CMake 3.26 or newer, Ninja, a C17 compiler (GCC or Clang), SDL3, Python 3 and `glslc`
(or `glslangValidator`). On macOS (Metal) `tools/setup_macos.sh` installs what is needed
([docs/BUILDING_ON_MACOS.md](docs/BUILDING_ON_MACOS.md)), though releases are checked on the Linux machine of
[docs/HARDWARE.md](docs/HARDWARE.md).
```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug     # halls and labs
cmake --build build
./build/halls/perdia_halls          # the example game
./build/labs/perdia_labs            # the labs: Tab next, L the list
./build/view/perdia_view            # the planet viewer
tools/check.sh build quick          # the quiet check
```
In a Debug build `PERDIA_LAB=<name>` opens one lab; `PERDIA_SCENE=bot` lets the bot play and
`PERDIA_SNAP=<path> PERDIA_SNAP_AT=4,12` saves frames, so a picture can be taken with no keyboard. A Release build is
for measuring (F12 shows the performance overlay). [DEVELOPERS.md](DEVELOPERS.md) has everything for working on the
engine. The pictures on this page were recorded on a Ryzen 9 9950X with a Radeon RX 7900 XT under Linux (Vulkan, Mesa RADV).

## ▸ Status and roadmap

**Version 0.192.** Solid: everything under "What it can do" has a header, a reference page, tests and a lab, and the
default build passes its tests on the Linux machine.

Not solid, said plainly:
- It is pre-1.0 and its contract changes; each [CHANGELOG.md](CHANGELOG.md) entry says what a game must do to follow.
- It is checked on Linux with Vulkan only. The macOS and Metal path is documented, not part of the current checks.
- Some features have been driven only by bots and tests, never by a real hand: dragging, scrubbed numbers, sound on a real device. What a person finds is fixed on a new branch.
- The block world has open edges: one channel of block light (no coloured light yet), no slabs or stairs, no rigid bodies against the grid, the cloud deck jumps when the origin moves, and the ring's leading row lags at very high speed.
- Several GPU costs are measured on a busy GPU only, and 4K is not measured for the newest passes.
- The `2d` and `3d` parts of the arcade kind are still in `src/`, being cut out piece by piece.

Next: PerDia Strata grows, and what it needs goes into the engine first; picture packs for blocks when the game asks
for them; a campaign harness for agents (a run through several levels with one report); a viewer for a world being
built. [PLAN.md](PLAN.md) has the steps and [TECH_DEBT.md](TECH_DEBT.md) the debts.

Its sibling, **[PerDia Arcade Engine](https://github.com/frebbs/PerDia-Arcade-Engine)** (1.0), is the engine for 2D and projected-3D arcade and space games.

## ▸ Licence and credits

Code: MIT ([LICENSE](LICENSE)). Third-party code (LZ4, for compressed saves) and the font: [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)
(Inter, in `assets/fonts/`, is under the SIL Open Font License 1.1). The engine ships vectors and code, not art: the
pictures on this page are its own drawing, recorded by `tools/capture_media.py`. The code was written by AI coding
agents (Claude Code) under one person's direction, review and decisions.
