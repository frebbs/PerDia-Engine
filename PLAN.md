# Plan

## Why
PerDia Engine began as the engine two arcade games shared. In its first week the games built on it asked for a lit 3D
renderer, then for cities, planets, stations and skies made from a seed, then for people, routes, dialogue and
scripts. What it is used for is no longer arcade games: it is building worlds. This plan says what it is now and the
order of the work.

## An agentic engine (stated 2026-12-18)
PerDia Engine is meant to be the first engine on which a game or a world is built **entirely by AI agents**: designed,
written, tested, looked at, tuned and documented by agents, with a person deciding what is wanted and playing what is
made. This has been the reason behind it since it was split from the two games it began in, and it is why it is
written in C alone, kept as text, and has no editor and no scripting language: everything an agent needs to do the
work is a file it can read and write, and every result is something it can check for itself. It is an agentic engine
for building in 3D; PerDia Science is built on it on the same terms. Each part of the plan below is judged by one
question first: can an agent do this end to end, and know that it did it right?

**Linux first** (stated 2026-12-18): Linux has little native, open-source work of this kind, and the engine is built
for it first and runs on it alone for now. Windows and macOS come later (M11 below), without giving up Linux as the
platform every change is made and tested on.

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
| 7 | Players and agents | The players array in the world's update and one `Agent` interface that gives the same input as a person, a replay or a network peer; the generic replay and campaign harness. What network play and learning opponents both stand on. **First part done in 0.162:** the players array (`GAME_PLAYERS`, `world_update` given one `Input` each), the `Agent` interface (the person, a tape and the bot as three agents) and tapes in memory, with the run's fingerprint. **Tape files done in 0.168** (`input/tape_file.h`, `PERDIA_TAPE` / `PERDIA_REPLAY`, `--replay`). Remains: the campaign harness (a sequence of levels in one run, one report each). |
| 7b | One model of people | People with routines drawn in 2D or 3D, one pathfinder, limits sized for worlds. |
| 8 | A game shell for any kind of game | The App becomes one host among others on `core/host.h`; menus, settings, saves and controls stay for every game, and ships, waves, modes and high scores become a part a game may leave out (TECH_DEBT TD-002, TD-005), so a game that is not an arcade game carries none of them. |
| 9 | For other people | The name; a public repository; the guide and the new-game and new-world commands tried by someone who has not seen the engine, with an AI agent. |
| Later | Network play; opponents that learn | Deterministic lockstep or rollback on step 7's players array, with desync found by a state hash. Opponents for one-against-one games that adapt to a player, trained and replayed through the same `Agent` interface. |

Steps 1 and 2 were built in parallel on branches (engine 0.44 to 0.50). From step 4 on, a step that changes a seam of the engine is done one at a time.

## Closer to modern engines (listed 2026-12-18)
Set beside general-purpose engines of today, at 0.151 the engine is strong in clustered lighting, planet and cosmic
scale, science pictures, determinism and tests, and behind in the features below. They are for any game or host, so
they belong here; each is a branch under the usual rules (a lab, tests, the reference, a CHANGELOG entry), in roughly
this order of value for a lit first-person game. What stays decided: code first, with no editor of its own and no
scripting language (Direction); step 5's world document, watched and changed with sliders, is the engine's answer to an
editor.

| # | Feature | What is missing now | The likely way |
|---|---|---|---|
| M1 | **Shadows from lamps** | Merged in 0.170: spots and point lamps cast from one depth atlas within a budget, picked by importance and cached while nothing moves near them. What is left: terrain receives but does not cast; blended quads, particles, water, fields and volumes get no lamp shadows; a frame at 4K is not timed; no check reads the atlas back from the GPU | (as built: one atlas of tiles, a point lamp six faces with a guard band, not cube maps) |
| M2 | **GPU particles in the lit pass** | Smoke, sparks, blood and muzzle flashes are blended quads or shapes placed by the CPU | Particles simulated in a compute shader (emitters, forces, collision with the depth buffer), drawn lit and soft-blended; the CPU only sends emitters |
| M3 | **Full material model on models** | Merged in 0.174: glTF's metallic-roughness material on models (three pictures: colour, finish, light; vertex colours; tangents; MASK and BLEND as a screen door; the PBR lab). What is left: BLEND through the blended sub-pass, a multiple-scattering term, sRGB when the pass has a transfer curve, reflections of the world from probes | A metallic-roughness model as glTF defines it, normal maps with tangents (computed when a file has none), occlusion and emissive pictures; brush surfaces keep their own relief pictures |
| M4 | **Decals** | Merged in 0.173: marks laid on any surface the lit pass draws, models included, read in the lit shaders before lighting (a box in the world; profiles worked out with no picture; a ring of 4096, 1024 shown a frame; the DECALS lab). What is left: a mark laid on a joint of a bending model, a picture atlas of a game's own, halls laying marks (its pictures would need approving again) | (as built: clustered decals binned with the lamps' boxes, riding in the lamps' storage buffers, read in `engine_decals3d.glsl`) |
| M5 | **3D positional sound** | Sound has a volume and a pan from a screen position; no fall with distance, no occlusion, no reverb | A listener and emitters in world space: distance fall-off, stereo or HRTF panning, a low-pass when a wall is between (a trace), and reverb zones in a level |
| M6 | **Global illumination** | Both halves are merged: irradiance probes baked from a level (0.171: a CPU bake on the job queue and a GPU bake held to it, layers per switching source, a cached file, a CPU reader, the PROBES lab) and read by the lit pass (0.177: one readers' buffer, `pr3_lit` in place of the ambient, grid edges blended, lamps mapped to layers and mixed on the GPU in a frame a weight changed, the PROBE LIGHT lab). A level with probes has no black corners and a coloured wall tints its floor | Left: terrain and models neither block nor reflect in the bake; doors are not in halls' bake (light passes a shut door; halls binds the probes only behind `PERDIA_HALLS_PROBES=1`); a larger level needs a tree over the brushes and a chunked, asynchronous GPU bake; screen-space GI later |
| M7 | **Animation beyond clips** | Clips, crossfades and joint attachment (0.149), since 0.163 layers, masks, two-bone IK, aiming and root motion, and since 0.167 morph targets (read, written, animated and drawn on the GPU, still or skinned); complete | Additive and masked layers (the upper body aims while the legs walk), two-bone IK for feet and hands, morph targets for faces and wounds, root motion read from clips |
| M8 | **Rigid bodies** | Collision is game-style (brushes, the walking body, movers); no tumbling, stacking or joints | A small deterministic rigid-body solver (boxes, spheres, capsules, convex hulls; contacts, friction, sleeping; a few joints), fixed step, the same on every machine. **Done in 0.166** (`physics/rigid3d.h`, the RIGID BODIES lab): boxes, balls, pills and hulls; static, kinematic and dynamic bodies; contacts with friction and bounce; sleeping; ball, hinge, distance and fixed joints; rays; the walking body among them. Left: no gyroscopic term, no continuous collision past a 2 m speculative cap, the player's weight is not applied to what it stands on, doors are not kinematic bodies, CPU only on purpose |
| M9 | **Level of detail and streaming** | Large levels are chunked and culled; models and textures have one level of detail and load whole | Model LODs and impostors, compressed textures (BC7 / BC5) with mip streaming, and a level streamed in sections round the player |
| M10 | **Tools for building** | Levels are text read again when saved; nothing is placed in the picture | Step 5's world document: pick, move and tune things in a running host, written back to the text file |
| M11 | **More platforms** | Linux on Vulkan only | Windows first (SDL_GPU on Vulkan or Direct3D 12), then macOS (Metal through SDL_GPU); the engine's own code stays portable C17 |
| M12 | **Network play** | None | As "Later" above: lockstep or rollback on step 7's players array |

Each item lists in a game's ENGINE_CANDIDATES.md as a gap when a game first needs it; one that a game is waiting for
goes first.

## Agent-first work (listed 2026-12-18)
What an agent already has here and the big engines lack: everything as text, a deterministic world tested headless,
pictures from any camera on demand (`PERDIA_SCENE`, `PERDIA_VIEW`, snapshots), a reference page for every header and a
lab for every feature, and assets made by recorded generators. What would let an agent go the rest of the way, from
"the code works" to "the game is good", in no fixed order beside M1 to M12:

| # | Feature | What it gives an agent | The likely way |
|---|---|---|---|
| A1 | **Agents that play** | Playtests of balance, difficulty and pacing without a person; a level found too hard or too empty before anyone plays it | Step 7's `Agent` interface: a bot gives the same input a person does, with goals (reach the exit, survive, find the secrets) and a report of what happened (deaths, time, routes, where it got stuck). **In 0.168:** tape files, `GAME_PLAYTEST` (levels, goals, agents), `--playtest` and `--replay` with text and JSON reports, the first-person seeker (`systems/seeker3d.h`), the PLAYTEST lab. Remains: the campaign harness, a seeded variation so that seeds explore, and A7's calls (`--playtest --list`, `--playtest ...`, `--replay`) as tools |
| A2 | **The world laid open** | An answer to "what is the state, and why did that happen?" without guessing | A readable dump of a game's World at any tick (named fields, pools by slot) and "why" traces for the rules that decide things (a walker's choice, a path not found: `nav3d_why` is the start), asked for from the command line or a test. **In 0.169:** `core/describe.h` (a World described once by a table beside its structs, halls' in `halls/game/world_desc.c`, the hook `GAME_WORLD_DESC`), `core/dump.h` (text and JSON dumps, the difference of two, `dump_hash` and the one print), `core/why.h` (the notes the walkers and path finding write), `--dump`, `--why`, `--diff`, `--ticks`, `PERDIA_DUMP`, `--playtest ... --dumps`, the WORLD OPEN lab. Remains: a key in a Debug build, the playtest report naming its dump folder, a ring written out every tick, and a way to find the first tick where a part changes |
| A3 | **Pictures checked against approved ones** | Noticing when a change makes something look worse, which today needs a person's eye | Snapshots compared with approved pictures under a tolerance (per region, by structure rather than exact pixels), with the difference written as a picture; approving a new one is a deliberate step |
| A4 | **Budgets as tests** | Large worlds that stay fast as agents add to them | Frame time, GPU time, memory and draw counts per named scene, recorded on the reference machine; a test fails when a budget is crossed, saying which part grew |
| A5 | **Models from concept art** | Monsters, weapons and props made, rigged and animated by agents like the textures and sounds already are | A recorded pipeline: concept picture, a 3D model, a rig and clips, a glTF file the engine reads (0.149), each step's source, seed and licence written beside it |
| A6 | **The engine's own record of decisions** | A new session that starts where the last stopped and does not undo a decision it cannot see | Decisions written as they are made with their reasons (as games keep DESIGN.md and ENGINE_CANDIDATES.md), kept short, read first by every agent |
| A7 | **An MCP server for the engine** (in 0.172; remains: hosts as programs of the server, a check from a live client session, a tool for the first tick where a part changes, structured content if clients want it) | Direct tools in place of builds, environment variables and file reads: the coarse loop today | A host-side server (Model Context Protocol) offering build and test, a snapshot from a named camera at a given tick, a World dump and a "why" trace (A2), a playtest by an agent (A1), a picture check (A3) and a budget check (A4), each answering in text and pictures; it drives the same programs a person runs, so nothing an agent does is hidden from one |
| A8 | **A live session for an agent** (listed 2026-12-19, from the block game's planning) | Looking, changing and looking again without starting a program each time | An MCP tool that keeps a game running hidden: step it by ticks, give it input, move the camera, snapshot, dump, all in one run, ended by the agent or a time limit |
| A9 | **A camera anywhere** | Pictures of places a seed made, which no named scene or view knows | `snapshot` given a position, a direction and a time of day (and a tick), not only a scene's view |
| A10 | **Short clips** | Movement, animation and light judged, which a still cannot show | Frames at a rate over a span, returned as a strip or a small animation, written where the person reviews them |
| A11 | **Before and after** | A change approved by a person at a glance | The same views from two builds or two commits, side by side in one sheet |
| A12 | **Crashes made readable** | A crash answered with its cause, not a dead program | A run under the sanitisers returning the stack trace and an A2 dump of the World just before |
| A13 | **Bots with styles** | Different players finding different problems | A1's agents given a style (cautious, greedy, rushing), each a set of weights on its goals |
| A14 | **Live tuning** | A number changed and its effect seen without a build | A tool that sets values of a game's `data/tuning.cfg` in a running game (A8) or for one run |
| A15 | **A game's own tools** | A game's checks (maps from a seed, recipe checks, its playtest numbers) reached as tools | The MCP server lists a game's headless words (`GAME_HEADLESS_WORD`) as tools of their own, with their help as the description |

## Block worlds (listed 2026-12-19)
A survival game in a world made of blocks is planned in its own repository (its ENGINE_CANDIDATES.md lists these
gaps), and the engine work below is to be done **before that game starts**, when the maintainer asks for it. Found by
a read-only survey at 0.160: the engine has no block grid, no renderer for one, no ray walk through a grid, no
streaming of a world without an edge, and saves too small for one. All of it is for any block or grid world, so it
belongs here; each item is a branch under the usual rules (a lab, tests, the reference, a CHANGELOG entry), and a
BLOCKS lab grows with them. The game's own decisions it must allow: heights from bedrock at -256 to
mountains at +256 and sky above (a top chosen by the game), blocks of one metre, a vector look first (colours, patterns, glow) with optional picture packs later.

| # | Feature | What is missing now | The likely way |
|---|---|---|---|
| B1 | **A block grid** | Nothing stores a world of cells; `physics/blocks.h` is 2D boxes | Chunks as columns of 16 x 16 x 16 sections, a height range a game chooses (512 for the first game), section palettes so empty sky and solid rock cost little; a table of block kinds a game fills (solid, see-through, cutout, light given off); fixed pools, no allocation in the loop. **In 0.179** (`physics/block3d.h`, `block3d_blob.h`, `block3d_kinds.h`, `block3d_gen.h`; lab BLOCKS). The height is the game's setting: any bottom, up to 64 sections (1024 cells). Left: B2 to B5 and B8 build on it; a blob loads in about 0.3 ms a column on the main thread |
| B2 | **Rays and bodies in the grid** | `collide3d` has rays against shapes only; `pmove3d` and `mover3d` need a trace | A grid ray walk (Amanatides and Woo: the first solid cell and the face it was entered by), and a box swept through the grid offered as a `Pmove3TraceFn`, so the walking body works in a block world unchanged. **In 0.183** (`physics/block3d_ray.h`, `block3d_sweep.h`, `block3d_trace.h`; lab BLOCK RAYS). Left: rigid bodies against the grid (a row of its own to come), lifts made of world blocks, and kinds that are not whole cubes (slabs, stairs); swimming in 0.190 (walkers stay dry) |
| B3 | **A world without an edge** | No chunk loading and unloading; `jobs` exists | A ring of chunks round a point, made by the game's generator (a pure function of seed and chunk position) and meshed on `jobs`, nearest first, with a budget a frame; unloaded behind; edits kept. **In 0.182** (the ring, the store interface and its two stores, hooks for B4 and B5, saves, the BLOCK STREAM lab); what remains is the meshing and light jobs on it (B4, B5) and a game choosing its radii and budgets |
| B4 | **Chunk meshes in the lit pass** | `Depth3Vertex` is 56 bytes (a block world wants about 8 to 16); no alpha cutout (the only `discard` is the screen-door dither); the sorted see-through pass holds 8192 quads, too few for lakes | A compact chunk vertex with its own shader in the lit pass (shadows, fog, clustered lights as now); hidden faces removed, corner shading per vertex, faces merged; a cutout material (leaves, glass, flowers); see-through chunk meshes sorted by chunk (water, glass). Inside the lit pass: one branch at a time with batch 2's. Measured as an A4 budget **In 0.185** (`render3d/block3d_mesh.h`, `depth3d_blocks.h`; labs BLOCK MESHES and BLOCK WORLD): built as described, with the grid's light read into the meshes and the meshes on the ring. Left: per-face looks in 0.189; flowing water, slabs and stairs, picture packs (B11), a lake's surface seen from below, sorting two clear kinds in one section, particles drawn before clear sections, aliased cutout edges, Metal unproven for a vertex shader's buffer length |
| B5 | **Light in the grid** | None | Sky light and block light spread through the grid and mended on each edit, read by the mesher (B4) and by a game (spawning in the dark). **In 0.184** (`physics/blocklight3d.h`, `blocklight3d_stream.h`; lab BLOCK LIGHT): two lights a cell, 0 to 15, spread at load and mended on each edit under a budget of cell steps, the same at every tick with any number of workers; the ring's hooks and the spawner's callback are in. Left: coloured light (one channel of block light now); the mesher reads the light from 0.185 (B4). **From B10:** the spawner's `light` callback returns `{sky, block}`, each 0 to 1 (sky = the cell's sky level / 15, not times the hour; block = block level / 15), and the spawner multiplies sky by the clock's `daylight` itself; the meshes' sky term has a daylight factor of its own (`depth3_blocks_set_daylight`, 1 by default: beside `day3_apply` the scene's ambient already follows the hour), so nothing is mended or meshed again at dusk |
| B6 | **Binary saves** | A slot is 6 KB of text (`systems/slots.h`); `worldchanges` holds 4096 edits | Binary files in the save folder, written safely as `save.h` writes text; region files of chunks; compression (LZ4 or zlib, vendored, licence in THIRD-PARTY-NOTICES.md). **In 0.180** (`core/compress.h` with vendored LZ4, `systems/savefs.h`, `binfile.h`, `regions.h`, `chunkstore.h`, `worldrec.h`; lab CHUNK STORE). Regions are copy-on-write with two index copies, not rewritten in place, because a torn rewrite in place would lose both the old and the new blob; a crash loses at most the writes since the last commit. A World is saved from its description. Left: not run on macOS; a region with both index copies damaged is refused whole |
| B7 | **Far from the origin on foot** | Positions are single precision floats; only `vast3d` and the planets draw round a moving anchor | The lit pass drawn relative to a moving origin for a game on foot, positions kept in doubles (or chunk and offset) so a world can go on for thousands of kilometres. **In 0.187** (`physics/block3d_origin.h`; lab FAR WALK). Left: the sky's cloud deck jumps at a rebase; projectiles, particles, decals, rigid bodies and lamps are moved by the game; a smooth noise has a seam every 4096 m; no budget scene for FAR WALK. |
| B8 | **Paths through blocks** | `nav3d` is a fixed grid (at most 255 x 255 columns) built once | A local A* search over the grid, mended as blocks change, that `walker3d` can follow. **In 0.186** (`systems/blockpath3d.h`, `walker3d_blocks.c`; lab BLOCK PATHS). Left: bodies wider than one cell are not planned for (a walker is planned as one cell wide); a retreat takes the straight way back; paths are not saved (asked again after a load); a broken path is searched again, not repaired; no why notes for block paths; one search a walker (a flow field shared over the grid would serve a crowd) |
| B9 | **Inventory and crafting** | `pack` holds 12 stacks, `inventory` 12 items; no crafting | A larger pack with a hotbar; a crafting grid with recipes read from a data file, matched by shape or by count. **In 0.181** (`systems/items.h`, `recipes.h`, `ui/hotbar.h`, `item_screen.h`, `item_draw.h`; lab ITEMS; the engine's old `pack` is gone, `inventory` stays). Recipes are read from a text file; a block's drop and an item's block are numbers in the two tables. Left: drags and the keys' cursor never under a real hand (TD-052) |
| B10 | **Time of day and spawning** | No clock (a game moves the sun itself); no spawner | A day clock giving the sun, the sky's colour and the ambient light by the hour; a spawner with rules (light from B5, distance, caps). **In 0.178** (`systems/dayclock.h`, `daylight.h`, `daylight3d.h`, `spawn3d.h`; labs DAY and SPAWNER). Left: stars on the ground sky (a lit-pass change; `DayLight.stars` is supplied), rules from a text list (now C structs), the spawner's light callback answered by B5 |
| B11 | **Picture packs** (after the game starts) | Textured surfaces hold 32 layers | A texture array of block pictures chosen per face, so a pack can replace the vector look |
| B12 | **Outside libraries** | `game.cmake` has no variable for a library a game links; PerdiaEarth links PerDia Science as a host instead | A `game.cmake` variable naming outside libraries and their include folders (PerDia Science first, from `../perdia-science` or a path given), built with the game |

B12 is built (0.175): `PERDIA_GAME_LIBRARY_DIRS`, `PERDIA_GAME_LIBRARIES`, `PERDIA_GAME_INCLUDE_DIRS` and `PERDIA_GAME_LIBRARY_NEEDS` in `game.cmake`, and `tools/new_game.py --science` writes them for a game.

The likely order: B1 and B12 first; then B2, B3, B5, B6 in parallel; B4 one at a time inside the lit pass; B7 to B10 in
parallel; B11 when the game asks for it. The game starts on B1 to B6 and B12 (B7 to B10 can arrive while it is built); all of them are merged (0.175 to 0.185).

## The order of the work (decided 2026-12-19)
What a game waits for goes first. Work inside the lit pass is done one branch at a time; the rest runs in parallel.
A3 and A4 come first so that later picture and frame-time work is checked by a test, not by eye.

| Batch | How | Work |
|---|---|---|
| 1 | Parallel | A3, A4, M5 with an event at a 3D point, levels that respond (links, live lights, lifts), the small gaps |
| 2 | One at a time | M2 (merged in 0.161), exposure in `Depth3Scene` (merged in 0.164) M1 (merged in 0.170) and a scene's own glow (merged in 0.176): all merged |
| 3 | Parallel | M3 (materials on models, merged in 0.174), M4 (merged in 0.173) and M7 (merged: layers, IK and root motion in 0.163, morph targets in 0.167) |
| 4 | Parallel | M8 (merged in 0.166); M6's bake (merged in 0.171) and M6's read in the lit pass (merged in 0.177): all merged |
| 5 | In order | Step 7's `Agent` interface (merged in 0.162), A1 (merged in 0.168), A2 (merged in 0.169) and A7 (the MCP server, merged in 0.172) |
| When asked | As "Block worlds" says | B1 to B10 and B12, before the block game starts; B4 waits its turn inside the lit pass |
| With the block game | Parallel, as it needs them | A8 to A15, built while the block game is made, each when the game first wants it (A9 and A15 first) |
| Later | | M9, M10 with step 5, M11, M12, and the rest of MIGRATION.md step 2 |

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
