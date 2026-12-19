# Changelog: what each engine version changes for a game

For a game built on PerDia Engine (named Neon Kit up to 0.54; the entries before 0.55 keep the names of their time). The
engine's version is `VERSION` in `CMakeLists.txt`; a game names the version it needs as `PERDIA_GAME_NEEDS_ENGINE` in its
`game.cmake` (since 0.44 a newer one than the engine's stops the configure).

**The rule (decided 2026-11-30):** the contract may change, and no compatibility shim is kept. When a version changes what a
game supplies or calls, the entry below says exactly what to change ("Must"), the examples, the starter and the
outside game in the gate are changed in the same branch, and TECH_DEBT.md's migration notes say what an older game does.
Other games catch up when they are next worked on.

Newest first. "Must" = the game does not build or behaves differently until it is done. "May" = new and optional.
A branch writes its entry under `## Unreleased`; the merge to `main` gives it its number and date and raises `VERSION`
(PLAN.md, "Who gives out a version number").

## 0.192 (2026-12-19): the Debug cheat keys follow the game

- **Migration:** none for a game that keeps its waves and its immortal switch. A game without them may define the switches
  below and delete `world_cheat_skip_wave` and `world_cheat_clear_wave` (waves) or `world_cheat_set_immortal` (immortal).
- **May:** two optional switches in `game/game_info.h`. `GAME_DEV_NO_WAVES`: F6 and F10 are neither read nor listed in the
  F1 list, and `app_skip_to_wave` answers `wave <= 1` without asking the game. `GAME_DEV_NO_IMMORTAL`: F9 is neither read
  nor listed, the dev status line shows no IMMORTAL, and the engine does not read `World.cheat_immortal`.
- F8's line in the F1 list is shown only when the game has a launch screen (not with `GAME_FRONT_NO_LAUNCH`).
- `engine.optional_lists` builds a game with both switches and without the three functions.

## 0.191 (2026-12-19): shaded block edges

- **Migration:** none; off by default. `Block3Kind` is 32 bytes larger (two floats in its main look and in each of its three
  face looks).
- **May:** block faces may have a shaded edge, like cut stone: `Block3Look` and `Block3FaceLook` (`physics/block3d_kinds.h`)
  gain `edge_width` (the band's width as a share of the cell; 0 off, about 0.08 a chamfer, at most 0.5) and `edge_light`
  (0 to 1, about 0.15). The lit pass draws a face's upper edges lighter and its lower and side edges darker; up is the
  world's +y, so a top has a light rim all round and a bottom a dark one, and corners are mitred. The cell's outline stays
  square, and merged faces are shaded cell by cell. The edge is resolved apart from the colours: a face takes its own look's
  edge when its `edge_width` is not 0, else the main look's, and edge fields alone do not count as giving a face look.
  Liquids and plants take none. `block3_edge_shade` says on the CPU what the GPU draws. The FACE LOOKS lab shows it (view
  `edges`: shaded on the left, plain on the right).

## 0.190 (2026-12-19): swimming

- **Migration (none for movement):** a command with no liquid moves the body exactly as before. Tapes recorded before this
  version are refused (exit 4), because the body's description has three new fields; record them again.
- **May:** the walking body wades, swims, floats and climbs out (`physics/pmove3d.h`). The game says each tick how deep the body
  is in a liquid, `PmoveCmd.liquid` (the surface's height above the feet, metres; 0, below 0 or NaN: dry); in a block world
  `block3_liquid_depth` (`physics/block3d_sweep.h`) measures it from the column under the feet. Shallower than `swim_depth` it
  wades (slower, a fall braked); deeper it swims along the view with no gravity, floats with its eye just out when left alone,
  sinks slowly when swimming without JUMP, and is braked by drag so a fall into deep water is soft; JUMP and forward against an
  edge at most `swim_climb_height` above the surface jumps out. Nine new `PmoveTuning` fields with defaults, and
  `PmoveBody.swimming`, `.liquid` and `.water_jump`. New lab: SWIM; test `tests/test_pmove3d_swim.c`. Not yet: walkers stay dry
  (`walker3d` builds its own command), a liquid's level bits are not read.

## 0.189 (2026-12-19): a block's top, sides and bottom may look different

- **May:** a block kind may give its top, its sides and its bottom looks of their own (`Block3Look.top`, `.side`, `.bottom`, a
  `Block3FaceLook` each: colour, second colour, pattern, glow; `physics/block3d_kinds.h`). One left all zero takes the main look,
  so a kind that gives none looks exactly as before; one given replaces the main look whole on its faces. The top is +y, or the
  face a FACING kind faces; the bottom its opposite; the rest are the sides. `block3_face_group` and `block3_face_look` say on the
  CPU which look a face takes; the lit pass picks it on the GPU from the face each corner already carries (the kind table holds
  three looks a kind; the vertex and the mesher are unchanged). A CUTOUT kind's holes, a plant's look and whether a kind casts a
  shadow stay per kind. New lab: FACE LOOKS; test `test_face_looks` in `tests/test_block3d_mesh.c`.
- No migration: a kind table written with named fields builds as it is.

## 0.188 (2026-12-19): a hook when play is left

- **Migration (Must, for a game that saved on leaving play in `GAME_BETWEEN_TICKS`):** `app_between_ticks` is no longer called an
  extra time when play is left; the game names `GAME_PLAY_LEFT` in `game/game_info.h` and saves there.
- **May:** a new game hook `GAME_PLAY_LEFT(World *w, GamePlayLeft why)` (`states/play_back.h`, `core/app.h` `app_play_left`), called
  once a play when play ends: `GAME_PLAY_LEFT_TITLE` from the pause menu's QUIT TO TITLE and the game-over screen's way out,
  `GAME_PLAY_LEFT_QUIT` when the program closes with play (or its pause menu) on the stack: the window closed, a signal, or
  `app_quit`. A game writes its world there, so closing the window loses nothing since the last autosave. Test:
  `labs.labs_interface`.

## 0.187 (2026-12-19): far from the origin on foot (a floating origin of whole cells)

- **Migration (Must, for a game with a block world):** `depth3_blocks_set_origin(d, x, y, z)` becomes
  `depth3_blocks_set_origin(d, (Block3Pos){ x, y, z })`. A game with no moving origin changes nothing else (`Depth3Scene.origin`
  and `AudioScene.origin` default to zero, and with them zero every picture and sound is as before, to the bit).
- **May:** PLAN.md's B7, a block world walked thousands of kilometres from its start (`physics/block3d_origin.h`, part 3d; lab
  FAR WALK; test `halls.block3d_origin`).
  - **The origin:** a whole cell (`Block3Pos`) that follows the walker past a reach (`BLOCK3_ORIGIN_REACH`, 512 m), along x and z
    only (a grid is at most 1024 cells tall and the height fog reads y). Floats are measured from it; the grid, the ring, the light,
    the stores and `Block3Frame` already work in whole cells, so the walking body's contract is unchanged. A rebase moves the
    origin to the walker's own cell, an exact move.
  - **What a game does:** each tick `block3_origin_follow`; on a rebase `pmove3_shift`, `spawn3_shift` and `walkers3_shift` with the
    shift; each frame `depth3_blocks_set_origin(d, origin)` and `Depth3Scene.origin` and `AudioScene.origin` set to
    `block3_origin_world(origin, zero)`. Its own projectiles, particles, decals, rigid bodies and lamps it moves itself.
  - **The picture:** section places are summed in 64-bit cells; the block shaders draw patterns by the world place, wrapped every
    `BLOCK3_LOOK_PERIOD` (4096) cells, so a block looks the same after a rebase; the shadow maps' whole-texel steps are counted from
    the world's zero (in doubles), so shadows hold still. The same view drawn from origins a rebase apart differs in 567 of 1.5
    million pixels (97,914 without the shadow change). Sounds still playing move with the origin.
  - **Checked:** a 3,000-tick walk with more than 20 rebases matches bit for bit at home and 10,000 km east and west; walkers
    chasing through a block world across rebases match bit for bit with paths exactly 10,000 km apart; rays, mesh places and the
    pattern wrap are exact far out.
  - Left: the cloud deck jumps at a rebase (the lab sets no cloud cover); a smooth noise's seam every 4096 m; no budget scene for
    FAR WALK.

## 0.186 (2026-12-19): paths through blocks (walkers in a block world)

- **Migration:** `Walker3World` has two new fields, `paths` and `blocks`: a game that fills it with positional initialisers
  moves to designated ones; leaving both NULL keeps the nav map. `Walker3` gained three fields, so a World saved by an older
  build is read with another layout.
- **May:** PLAN.md's B8, walkers that find their way through a block grid (`systems/blockpath3d.h`, `walker3d_blocks.c`; part fps;
  lab BLOCK PATHS; test `halls.blockpath3d`).
  - **The search:** A* over whole cells round each walker, in whole-number costs (10 a step, 14 a diagonal, more to climb or drop),
    ties broken by the order cells were met, so the same world and request give the same path at any budget. A cell is walkable
    when it and the room above it for the body's height are clear and the cell under it is solid; the kinds a walker avoids come
    from the game's kinds table (`avoid_flags`, liquids by default, and `avoid_tags`). Diagonals are level only and cut no corner.
  - **Bodies:** the climb is the whole cells the body's `step_height` walks up, so at the engine's 0.55 m a walker climbs no block:
    a block game sets it (the BLOCK PATHS and BLOCK WORLD labs use 1.05 m). The height is the body's, rounded up to whole cells.
  - **Budget:** a search stays in a box of 32 cells round its start (at most 48) and 4096 cells; all searches share 2048 cells a tick,
    served round-robin; a `BlockPaths3` is plain data, about 150 KB, with one slot a walker and no allocation.
  - **Mending:** each step compares the column hashes under every kept path; a path an edit cuts is shortened to its first broken
    move and marked stale for its walker to ask again; a partial answer is stale on any change in its box, so a way dug open is
    found. Unloaded columns are not walkable.
  - **A failed search** gives a partial path to the nearest cell it met, with the reason (no way, the box, an unloaded column, the
    node cap, longer than the 128 cells a path keeps).
  - Left: bodies wider than one cell, a retreat's way back (straight now), paths kept in a save, why notes for block paths, and a
    shared flow field for a crowd chasing one target (each walker searches its own path now: 64 chasers took 8.6 ms a tick in a
    Debug build with sanitisers, bodies included).

## 0.185 (2026-12-19): chunk meshes in the lit pass (a block world drawn, lit and walked)

- **Migration:** none (nothing a game supplies or calls changed).
- **May:** PLAN.md's B4, a block world drawn by the lit pass from the grid, lit by the grid's light, attached to the ring. With it the
  pieces a block game starts on are all in (the grid, rays and bodies, a world without an edge, meshes, light, binary saves, outside
  libraries, items and recipes, a day clock and a spawner). Part 3d (the mesher) and fps (the pass); no `block3d*` or `blocklight3d*`
  file was edited. A game with no block world is unchanged.
  - **The mesher** (`render3d/block3d_mesh.h`): a padded section to quads, in three runs (opaque, cutout, clear). Hidden faces are
    removed. Faces are merged only where the four corners agree (kind, state, lowered height, corner shading and light), so merging
    changes no pixel; a test compares the unit faces of 2,000 seeded sections merged and unmerged. Corner shading uses the three
    neighbours of each corner (opaque cells only: leaves and water do not darken), and a quad is split along its brighter diagonal.
    A cutout kind that is not solid is a plant: two crossed quads, each for both sides, lit upward, not drawn when all six
    neighbours are opaque. A liquid's top is lowered by its level. A vertex is 8 bytes (position in 1/16 m local to the section, face,
    shade, kind, state, sky and block light). A section has at most 24,576 quads, which a three-dimensional checkerboard of two leaf
    kinds reaches exactly, so the mesher never refuses.
  - **The lit pass's side** (`render3d/depth3d_blocks.h`): `depth3_blocks_draw` between `depth3_begin` and `depth3_end` keeps a mesh a
    section up to date from the grid's change list (a section is meshed again only when the cells it reads, or its light, changed;
    the main thread waits for its own jobs only, on the caller's queue, and meshes on the spot any that no worker has started), in a
    GPU pool of 4 KB blocks. Sections are culled on the CPU (view, both shadow cascades, casting lamps) and each list is one indirect
    draw call. Six pipelines of their own and their own block shaders; a kind's vector look is worked out in the shader.
  - **Cutout** is `discard` on the kind's pattern, in the lit pass and both shadow passes (a leaf's shadow has holes); the cut adapts
    to distance, so far canopies are solid and do not shimmer. **Clear** sections (water, glass) are merged into the blended sub-pass's
    far-to-near order of quads and volumes. Blocks cast into the sun's cascades and the lamps' tiles; glowing and clear kinds cast
    nothing. An edit shows in the first frame drawn after it.
  - **The grid's light in the meshes.** Each corner reads the light's bytes (`blocklight3_near_padded`); `depth3_blocks_set_light`
    each frame. How the lights combine: the sky light replaces the ambient (the scene's ambient and sky by the normal, times
    0.8 to the power of 15 minus the sky light, times the pass's daylight factor), inside an irradiance-probe grid the probes take
    over, and corner shading darkens the result. The sun keeps its real shadows and is shut out where the sky light is below 3 (a cave
    beyond the shadow maps' reach is not sunlit). Block light is added, warm, with no shadows. Lamps (`Depth3Lamp`) are a light of their
    own: a lamp block given both a `Depth3Lamp` and block light is counted twice, by the game's choice. `depth3_blocks_set_daylight`
    is a uniform that defaults to 1: a game whose scene follows the hour through `day3_apply` leaves it at 1 (the scene's ambient
    already carries the hour, and moonlight), or the hour would count twice; a game with one ambient all day passes
    `DayLight.daylight`. A change of hour meshes nothing.
  - **On a ring:** `depth3_blocks_stream_attach` registers the pass with the streamer's hooks. A column is meshed once its eight
    neighbours are loaded and, with a light given, `blocklight3_ready` is true, so no column is meshed with unlit values and again a
    tick later. At that cost the ring's outermost columns, about 2 deep, are not drawn. Meshes are given back as a column unloads.
    A mesh refused for want of room in the pool is tried again when another gives blocks back; the upload budget is given out in a
    fixed order (nearest first, ties by position), so which sections wait a frame is the same on every run.
  - **Two labs.** BLOCK MESHES (group `lit`): a patch with trees, plants, a lake, glass, frames and a grating, lamp blocks with
    shadow-casting lamps, a cave; put and dug blocks; views of the quads (wireframe, merged and unmerged) and of corner shading off.
    BLOCK WORLD (group `world`): the pieces together and walked in first person: a ring of land made on jobs with its own trees,
    plants, a lamp post and a lit tunnel, the light and the meshes on the ring, a day of 240 s through `day3_apply`, a walker that
    climbs one block, and the eye's ray (FIRE digs, ALT places stone, the light mended at once). New budget scenes `lab_block_mesh`,
    `lab_block_ring16` and `lab_block_world`.
  - **What a game without a block world pays:** one pointer in `Depth3` and about eight tests for NULL a frame; no GPU object, binding
    or shader change for any other draw. `tools/budget.py record` now keeps the comment lines of the counts section.
- **Measured** (Debug build at 1080p; per-pass numbers are differences between whole-frame GPU times with passes switched off, not
  timers; 4K not measured). Land of plain terrain 512 cells tall, one section a 16 m cube:

  | Ring | Columns | Quads (faces) | Vertices merged / unmerged | Pool | Draw calls | Frame GPU |
  |---|---|---|---|---|---|---|
  | radius 8 | 289 | 45,253 (92,575) | 1.4 / 2.8 MB | 2.1 MB | 4 | 0.670 ms |
  | radius 16 | 1,089 | 171,411 (349,862) | 5.2 / 10.7 MB | 7.8 MB | 4 | 1.08 ms |

  At radius 16 the blocks' main pass costs about 0.60 ms, the shadow passes 0.08 ms and the clear run 0.07 ms, 0.72 ms for all of the
  block world. In the BLOCK WORLD lab (radius 8, first person, lit, by day) the frame is 0.655 ms: the main pass's blocks about
  0.07 ms, shadows 0.20 ms, 0.28 ms in all; the light costs nothing on the GPU (two bytes of each vertex that were already there).
  The mesher on one thread (gcc -O2, no sanitisers): air 3 us, a surface section 33 us (476 quads for 638 faces), a cave of 55 %
  random rock 383 us (6,075 quads), a checkerboard 338 us, the worst case 665 us (24,576 quads): about 30,000 surface sections a
  second a worker. In the Debug build a surface section is 80 us and 64 a frame cost the main thread 4.4 ms of waiting on 8
  workers. The radius-16 pool's ledger is 146 MB for the pass.
- **Open, as facts:** particles and point sets are drawn before the clear sections whatever their distance, so water covers sparks in
  front of it; two different clear kinds in one section are not sorted; a lake's surface is not seen from below; water at different
  levels side by side shows a gap; cutout edges are aliased (a discard is one decision a pixel); the vertex shaders read a buffer's
  length, unproven on Metal (compiled for SPIR-V only); there is no GPU read-back check; the noon view is bright and the undersides of
  leaves dark; per-face colours, flowing water, slabs and picture packs (B11) are not yet there.

## 0.184 (2026-12-19): light in the block grid

- **Migration:** none (nothing that exists changed).
- **May:** PLAN.md's B5, sky light and block light in a block world, and what lets a ring of columns and a spawner use it. Part 3d
  and fps; no `block3d*` file of the grid was edited (the light reads `physics/block3d_internal.h`: TD-065). A game that does not
  use it is unchanged.
  - **Two lights a cell** (`physics/blocklight3d.h`): sky light (15 in a cell open to the sky, falling by 1 plus the kind's `dims`
    a cell) and block light (a kind's `light`, passed on the same way), each 0 to 15, in one byte (sky high, block low). Opaque
    kinds, and kinds with `dims` 15, let nothing in. One channel of block light: coloured light is a follow-up.
  - **Storage:** a 4 KB page for each section that holds more than one value, from a fixed pool; a section whose cells all hold
    one value (open sky, rock, a cave no light reaches) keeps that byte in its header and no page. One block of the caller's,
    named by numbers and no pointers, keyed by the grid's column slots: a copy is a working light.
  - **Working it out:** a column's own light (its cells alone, its neighbours taken as dark) is a pure function and runs on a job
    (`BlockLight3Work`) or the main thread; it goes in at a fixed tick (`blocklight3_column_loaded`, then `delay` + 1 ticks). The
    borders between columns are joined, and every edit mended (`blocklight3_set`, `blocklight3_changed`), on the main thread by a
    remove queue and an add queue, under a budget counted in cell steps (`blocklight3_tick`, default 65536), not time.
  - **What a game may trust:** `blocklight3_ready(cx, cz)` is true when the column and its eight neighbours are lit, joined and
    have no queued step: the light there is then the true light of the world until an edit. While a mend runs the light is too
    dark, never too bright.
  - **Reads:** `blocklight3_get`, `_level` (0 to 1 each) and `_level_at` (a point in metres), `_seen` (the larger of the block
    light and the sky times a daylight); for a mesher `blocklight3_near_padded` (a section with a one-cell border, laid out as the
    grid's) and `blocklight3_next_change` (on the grid's change stamp, so one mark serves cells and light); `_hash`, `_usage`.
  - **On a ring** (`physics/blocklight3d_stream.h`): `blocklight3_stream_attach` registers the light with a `Block3Stream`'s hooks
    (`whole` lights the column, `unloading` finishes or cancels the jobs that read it and unpins it, takes back the light it gave
    and frees its pages); the game calls `blocklight3_tick` once a tick after `block3_stream_step`.
  - **For the spawner:** `blocklight3_spawn_light` has the shape of `Spawn3Game.light` and answers `{sky, block}`, each 0 to 1,
    the sky not multiplied by the hour (the spawner does that); a column not lit reads as dark, so a game refuses to spawn where
    `blocklight3_ready` is false.
  - `systems/describe3d.h` gains `desc_blocklight3_config` and `desc_blocklight3`. **The BLOCK LIGHT lab** (group `world`): a
    patch of block world cut through at one plane, both lights drawn on the faces, a lamp put and dug with the mend slowed to
    watch it spread.
- **Why two runs agree:** a column's own light depends on its cells alone, and goes in at a tick fixed by when it was loaded; a
  job that is late is waited for, and one not started is cancelled and the work done on the main thread. Joins and mends run on
  the main thread in a fixed order within a budget of steps, so the light's bytes at every tick depend on the calls and never on
  job timing.
- **Measured** (-O2, a shared machine): a column's own light 61 us on open land and 197 us in a cave system with a torch in 2,000
  cells (a stress case); 25 columns lit and joined 2.7 ms on open land, 9.8 ms in the caves. A block put on the surface 32 us
  (19 steps); a torch placed in a cave 44 us (1,295 steps), taken away 47 us (1,632 steps). The worst case, a cavern 481 cells
  tall and three columns wide opened to the sky through a shaft, 5.5 ms (202,535 steps; closed again 4.4 ms): four ticks at the
  default budget. Memory for a ring of radius 16 (1,089 columns): 6.0 MB on open land, 41.7 MB in the caves for a world 512
  cells tall (6.4 and 42.1 MB at 768), with the queues (2^18 entries, 2.3 MB) and one 1 MB scratch for each job in addition.
- **Tested:** every result equals a brute-force sweep of the rule, over 1,050 random worlds by default (1,000 of 2 x 2 columns and
  50 of 3 x 3 columns, two sections; `BLOCKLIGHT3_WORLDS=10000` runs 10,500, equal as well), in every load order, after edits,
  unloads and reloads; the same light at every tick with no job queue and 1, 4 and 8 workers and injected delays (the queue
  clamps a request for 16 workers to 8); pages too few, a queue too small and a full pool leave the light correct or put off, never
  too bright. On a ring flown out and back with edits, the light and the grid have the same hash at every tick with 0, 1 and 4
  workers, and the columns round the point are ready.
- **Open:** a pool far too small can put columns off again and again (counted, never wrong, never ready); the light of a column
  being unloaded runs the pending queues to the end first, with no budget (at worst one whole mend, about 5 ms); one channel of
  block light, coloured light is a follow-up; the light is not saved, it is worked out again at load (61 to 197 us a column).

## 0.183 (2026-12-19): rays and bodies in the block grid

- **Migration:** none (nothing that exists changed).
- **May:** PLAN.md's B2, looking at, digging, placing and walking in a block world. Parts 3d and fps; no `block3d*` file of the
  grid was edited. A game that does not use them is unchanged.
  - **A ray through the grid** (`physics/block3d_ray.h`): `block3_ray` walks a ray cell by cell and returns the first cell a filter
    accepts (solid, anything not air, kind flags or a kind mask), the face it was entered by, the exact point and distance, and
    the cell in front of that face (`before`, where a placed block goes). A `Block3Frame` names the grid, its kinds and the whole
    cell that float positions are measured from.
  - **A box swept through the grid** (`physics/block3d_sweep.h`): `block3_sweep` moves a box through the solid cells and says
    where it stops and which face stopped it. A solid cell's face counts only when the cell across it is not solid, so a body
    slides over the seams between blocks and never catches on them; no speed tunnels through a one-block wall.
  - **Questions about a box**: `block3_box_overlaps` and `block3_box_cells` (what a box is in), `block3_stand` (what the feet
    stand on and are in, what the eye is in, with liquid and solid flags) and `block3_free_place` (the nearest place within 8 m
    where a box fits, to rescue a body that a placed block or a teleport left inside the ground).
  - **Walking and shooting** (`physics/block3d_trace.h`): `block3_pmove_trace` is a `Pmove3TraceFn`, so `pmove3d` walks a block
    world unchanged; `block3_trace_clip` narrows a `Trace3` so a block grid, brushes and movers answer in one callback;
    `block3_point_trace` is the trace for `Projectiles3World`. `Trace3.hit` names the kind of the cell touched, so
    `PmoveBody.ground_hit` says what the body stands on (footsteps).
  - **The BLOCK RAYS lab** (group `world`): a course of single-block stairs, a platform and a wall of separate blocks, walked in
    first person; the ray lights the cell and face looked at; FIRE digs, ALT places.
- **Exactness:** positions are measured from the frame's whole-cell origin; the ray works from the start's own cell with whole
  cells (`Sint64`), so a ray gives the same cell, face and distance under any whole-cell shift (tested at +-2,147,472,000
  cells), and a sweep or a 900-tick walk gives the same bytes. A ray is exact for any start in the frame and stops at the edge of
  the cells the grid can name.
- **Limits:** a sweep longer than 4096 m on an axis is refused (it reports `start_solid` and `all_solid`, fraction 0, instead of
  walking about 1e8 walls); bodies must be within about 4 km of the frame's origin (a float holds 1/4096 m there), which a game
  keeps by moving the origin by whole cells with the player and shifting the body's positions by the same cells; inputs beyond
  1e9 m or not finite give no ray hit and a refused sweep. **The walking body's default step height of 0.55 m cannot climb a 1 m
  block: a game sets `PmoveTuning.step_height` (the lab uses 1.05 m, a tuned figure: one block and a margin over the 1/256 m
  gap) or the body must jump.** A ray that slips exactly between three solid cells has an accepted `before`: a placer checks that
  the cell is empty (the lab does). Solid cells are whole cubes.
- **Measured** (gcc -O2, Ryzen 9 9950X, load average about 4, only these files): rays of 8 m (13 cells each) through a world 10 %
  full, 6.0 million a second; rays of 200 m (143 cells), 1.0 million a second (about 7 ns a cell); box sweeps of the player's box,
  0.17 m moves on a floor, 7 to 8 million a second; a walking body's tick (about 3 sweeps), 0.33 us. In Debug with the sanitizers: 1.1
  million short rays and 1.15 million sweeps a second. `block3_free_place` is a rescue and not for every tick: deep in rock at
  its full reach it tries about 40,000 places (tens of ms).
- **Tested** (`tests/test_block3d_rays.c`): 4000 seeded rays against a brute-force walk (cell, face, before and distance equal
  bit for bit under four filters), 1500 seeded sweeps against a per-cell first-overlap time and a path in small steps, the seams
  (a box sunk a hair into a floor or a wall, across column borders, a ledge corner), 1000 m/s through a one-block wall, 6000
  walking ticks over a floor of separate cells, a climb with 1.05 m and a stop with 0.55 m, a fall and a ceiling, the queries.
- **Not done:** rigid bodies (`rigid3d`) do not collide with the grid (they need a query for the solid cells near a body and
  contacts from exposed faces only; a row of its own to come); lifts made of world blocks (the trace side composes with
  `mover3_clip`, the movement of cells into a mover and back is not built); kinds with their own shapes, slabs and stairs (the
  place is `layer_contact` in `block3d_sweep.c`); swimming (`block3_stand` reports liquid; `pmove3d` has no swim mode).
- **Doubtful:** `physics/block3d_read_internal.h` reads the grid's private section layout for speed (TECH_DEBT.md); nothing was
  run on macOS.

## 0.182 (2026-12-19): a world without an edge

- **Migration:** none (nothing that exists changed).
- **May:** PLAN.md's B3, columns made and loaded as a point moves. A game that streams nothing is unchanged. Part 3d, plus a
  small addition at the end of `physics/block3d_blob.h`.
  - **A ring of columns round each point** (`physics/block3d_stream.h`): up to 8 points (a player, a camera), each with a radius
    in columns, loaded as a disc, and a `keep` band outside it that unloads a column only past `radius + keep` (so a point
    standing on an edge does not make columns flicker). A `must` disc round a point (0: its own column) is always loaded when
    a step returns, because simulation reads there; a look-ahead (`ahead_x`, `ahead_z`) moves the priority centre the way the
    point is going, and columns load nearest first. A column comes from the store if it was edited and saved, otherwise from
    the game's generator, both on `core/jobs` and checked on the job, so the main thread only copies words into pages.
  - **STRICT and LOOSE:** in STRICT mode (the World's rule) which columns are loaded after each step depends only on the
    points' movement so far, never on how fast the jobs or the disk ran: a slow machine gets longer steps (counted in
    `machinery.waits`) and never a different World, so the World's hash is the same with no queue and with 0, 1, 4 or 8 workers.
    LOOSE mode is for viewers: it loads what is ready within a time cap and never waits, and two runs may differ.
  - **Budget:** a count of columns a tick (`loads_per_tick`), not a time, because a time cap would break the rule; step and
    load times are readouts. A full pool evicts the column farthest from every point, never one nearer than the one wanted.
    `block3_stream_ready` says whether a disc is whole.
  - **Hooks** (up to 4, main thread) for a mesher and a light pass: `unloading` (before a column goes: finish or wait for your
    jobs and unpin the slot), `loaded` (with the mask of neighbours present), `whole` (a column's 8 neighbours are present:
    mesh it, or spread light across its borders) and `settled` (every ring whole, nothing requested).
  - **Edits kept:** a column edited since it was loaded or last saved is saved before it unloads; save points
    (`block3_stream_save_begin`, `_done`) write a few columns a step (`saves_per_tick`) and `block3_stream_save_all` writes all
    and flushes, for quitting. Each column has a save mark, so a column read back and not touched is not written again.
  - **The store** (`physics/block3d_store.h`): a table of functions (`ask`, `answer`, `put`, `flush`) that may answer later, and a
    store in memory (`Block3MemStore`) for tests and labs. `physics/block3d_chunkstore.h` makes the table for the chunk store
    of 0.180 (region files, LZ4, a disk thread of its own): `block3_chunkstore(&chunkstore)`; a put that is BUSY makes the
    streamer flush and try again.
  - **A load checked on a job** (`physics/block3d_blob.h`): `block3_blob_check_seen` does the decode, the canonical rules and the
    hash on a job and keeps what a load needs; `block3_column_load_seen` then loads in about 5 us instead of about 186 us (64
    generated columns 512 cells tall, gcc -O2), with a byte-identical grid and the same hash. A blob that is not the one that
    was checked is loaded the slow, checking way.
  - **Described:** `desc_block3_stream_point` and `desc_block3_stream_state` (the points, the counts, the request table and the
    save marks; the works and the times are machinery and not described).
  - **The BLOCK STREAM lab** (group `world`): a camera flying over endless land, a map of the ring, three speeds, three radii,
    scribbles that are read back from the store after a fly-away. Budget scene `lab_block_stream` (`tools/budgets.cfg`).
- **Measured** (gcc -O2, 8 workers, Ryzen 9 9950X, load average 4 to 6, ticks paced at 60 Hz, `loads_per_tick` 12, `lead` 4,
  `keep` 2, `must` 1): 13,000 to 13,600 columns a second generated, checked and loaded unpaced in LOOSE mode at 512 cells tall
  (9,300 to 12,200 at 768). Filling from nothing in STRICT mode: radius 8, 225 columns in 22 ticks (0.35 s); radius 16, 861 in 75
  (1.23 s); radius 24, 1,885 in 161 (2.67 s; 1.37 s with 24 loads a tick). The worst step is the first, 4.8 to 6.2 ms, when
  the `must` disc is made on the main thread; the load part of a step is at most 0.24 ms. Flying at radius 24 with 40 works: at
  10 m/s 29 loads a second, mean step 0.11 ms; at 50 m/s 149 a second, 0.13 ms; at 200 m/s 605 a second, 0.49 ms, worst 5.8 ms
  and 108 waits (62 ms over 5 s), none with 96 works. Memory (512 cells tall): radius 8, 3.3 MB of grid in use of 6.8 MB
  pooled; radius 16, 12.5 of 19.0; radius 24, 27.2 of 37.6; the streamer 10.6 to 18 MB.
- **Limits:** at most 8 points, 4 hooks, a radius of 64 columns, 128 works (a fast point wants about `loads_per_tick` x
  (`lead` + 2) works: the default is 32) and 16384 requests; the streamer holds at most 32 of the job queue's 64 slots, so a
  mesher's and a light pass's jobs find room (they must still handle a full queue); the determinism test ran 0, 1, 4 and 8
  workers, which is the queue's limit. The ring's far edge lags: the half-radius disc was whole on every tick at every speed,
  but the full ring is whole 92 to 95 % of ticks at 10 m/s, 58 to 73 % at 50 and almost never at 200, where its leading row (74 to 86
  columns at radius 24) is still to come, the same on every run. Remedies: draw less than is loaded, a larger `loads_per_tick`,
  a smaller `lead`. A column that a hook leaves pinned is left loaded and counted (`pinned_unloads`), so runs may then part.
- **Tested:** the same flight with edits and a save point gives the same World hash at every tick over the store in memory (no
  queue) and over region files (0, 1 and 4 workers, `tests/test_block3d_chunkstore.c`), and over 0, 1, 4 and 8 workers with jobs
  and store answers slowed at random (`tests/test_block3d_stream.c`); edited columns survive a fly-away and a store closed
  and opened again; no work or job slot is left behind; a save point while jobs run writes each dirty column as it was; the
  steps allocate nothing. The stream test also ran under ThreadSanitizer with no report.
- **Doubtful:** saves are packed on the main thread (about 0.2 ms a column, 1 to 3 ms in Debug); the store in memory's compaction
  is quadratic in the blobs kept (fine for tests and labs); the lab draws four tiles a column and not blocks; nothing was run on
  macOS.

## 0.181 (2026-12-19): items, recipes and a crafting screen

- **Must (one case):** `ui/pack.h` and `ui/pack_draw.h` are gone (with the PACK lab and the `pack` test), replaced by the items
  below. A pack is a `Container` of `systems/items.h` (`container_init`, `container_add`, `container_take` and the rest);
  `PackSlot`'s kind, param and count are an `ItemStack`'s kind, tag and count; a stack limit is the kind's `ItemKind.stack` in
  the game's `ItemKinds` table (a key that never stacks is a kind with stack 1); its cursor and its use and drop are
  `ui/hotbar.h` (`hotbar_step`, `hotbar_held`) or `ui/item_screen.h`; its grid is `ui/item_draw.h`. An item lying as a pickup
  (`pack_code`) is `pickups3`'s kind set to the item kind and its amount to the count (a pickup does not carry wear). `ui/inventory.h`
  is unchanged. No game in the engine used the pack.
- **May:** PLAN.md's B9, a larger pack with a hotbar and crafting. A game that uses none of it is unchanged. All core.
  - **Items and containers** (`systems/items.h`): the game's table of item kinds (largest stack, wear, the block it places, flags,
    its own numbers, a vector look; row 0 is nothing), borrowed by each call. A stack is a kind, a count, a wear and a tag: only
    the same item (kind, wear and tag equal) stacks, so worn tools never merge; at the kind's wear one item breaks. A `Container`
    is World state of a fixed 64 slots and a size (1 KB each; a furnace's three slots waste the rest), with total, exact
    operations (add, take, put, put one, swap, split, move, shift-click transfer, merge, sort, count, room, wear) taking ranges so
    a hotbar row and the main rows are two areas of one container; an out-of-range slot, an unknown kind or a bad count changes
    nothing and the remainder is returned; `container_valid` states the invariant. `ItemLedger` counts what was made and used.
    `ItemKind.block` is the block kind an item places (0: none), the other half of `Block3Kind.drop` (physics/block3d_kinds.h)
    which names the item kind a dug block gives.
  - **Recipes** (`systems/recipes.h`): read from a game's text file, one line to a thing (station, group, shaped, shapeless, timed,
    fuel; comments with `#`, errors as "line N: ..."; groups are written `@name`; a station names a side, and "station table 3
    hand" makes a table serve the hand's recipes). Shaped recipes may be mirrored, shapeless ones take counts, an input may leave
    something (a bucket); a duplicate is refused, and overlaps only through groups are allowed (file order wins). Matched anywhere
    in a 2 x 2 or 3 x 3 grid by a sorted index and then cell by cell (shapeless by backtracking, so a group that overlaps a kind is
    handled), taken once or as often as the inputs last: "make all" works on copies and commits only when the result and every
    leftover fit. A timed station (`RecipeBurner`) lights a fuel only when there is work that fits; a fuel that leaves something
    burns only as the last of its stack. The limits: 512 recipes, 64 groups of 32 kinds, 16 stations, 64 fuels, 64 slots a
    container, 8 areas on a screen, 999 for "make all" (tuned, not derived).
  - **The hotbar and the item screen** (`ui/hotbar.h`, `ui/item_screen.h`, `ui/item_draw.h`): World state, with the logic a pure step
    of the state, a setup made anew for each call and a press. Pointer: primary picks, puts, merges or swaps; secondary takes
    half or puts one; a primary drag spreads evenly, a secondary drag puts one in each slot; shift and primary send (on a result:
    make all); primary outside every area drops the held stack. Keys and pad: the menu directions move a cursor to the nearest slot
    that way, confirm acts as primary, and the game's own actions give half, send, drop and close; one move a push, and keys do not
    spread. A held stack is never lost on closing: back to its own slot, then the pack, the rest in a drop list of 80 for the game to
    put into the world. The adapters that read a game's `Input` (`item_screen_input.c`) read only tape-recorded fields. Drawn with
    vector shapes (block, disc, diamond, rod, tool, blade, pot) or a game callback, in the look of a `UiStyle`; every word on it
    is the game's.
  - **Described:** `desc_item_stack`, `desc_container`, `desc_item_ledger`, `desc_recipe_burner`, `desc_hotbar`, `desc_item_screen`.
  - **The ITEMS lab** (group `world`) replaces PACK, with four actions (ITEMS, HALF A STACK, SEND A STACK, DROP AN ITEM) and a
    recipe file of 14 recipes (shaped and shapeless, two timed, four fuels).
- **Tested:** conservation over 20000 random container operations; 20000 random screen presses and 6 runs of 3000 with the furnace
  burning; the same presses give the same bytes.
- **Doubtful:** drags (spreading and one each) and the keys' cursor have been driven only by the bot and the tests, not by a hand
  (TD-052); very dark kinds (coal) are dim on the dark slot; the labs' Escape pauses the lab and does not close the screen
  (a game decides); a drag spreads in the order of the areas and slots and not the order they were crossed.

## 0.180 (2026-12-19): binary saves

- **May:** PLAN.md's B6, saves of worlds that are too big for text. All new; text saves, slots and `save.cfg` are as they were.
  A game that uses none is unchanged.
  - **Compression** (`core/compress.h`): LZ4 1.11.1 (BSD 2-Clause, vendored in `src/third_party/`, the licence and the file
    hashes in THIRD-PARTY-NOTICES.md) behind a method byte, `STORED` or `LZ4`, so a tighter method can be added later without
    breaking old files. The compressor's 16 KB table is lent by the caller, so a call uses no heap and little stack. LZ4 was
    chosen for unpacking speed, since chunks are read as the player moves: on 400 made-up block columns of about 50 KB it packs
    4.35 times smaller at 1256 MB/s and unpacks at 3942 MB/s, against zlib level 1 at 7.19 times, 320 and 742 MB/s, and level 6
    at 9.69 times, 77 and 942 MB/s.
  - **Files that reach the disk** (`systems/savefs.h`): read, write, `fsync` (`F_FULLFSYNC` on macOS), rename, hard link and folder
    sync, with a crash injector for tests (`savefs_fault_after`: stop after N operations, the last write whole or torn).
    POSIX only.
  - **Binary files** (`systems/binfile.h`): a head (magic, kind, format, game, game version, CRC) and records (a tag, a method,
    lengths, two CRC-32s), ending in `END `. A refusal has a name: not ours, wrong kind, newer format, another game, newer game
    version, damaged, cut short, does not fit (`BIN_MISMATCH`). `bin_load` falls back to the `.bak` file when the file is missing,
    damaged or cut short. An older game version is read and reported, and the migration is the game's.
  - **Regions** (`systems/regions.h`): chunk blobs in region files of 32 x 32 columns and 4096-byte sectors, up to 1 MB a blob
    and 1 GB a file, 16 files open at once. A blob is written into sectors the committed index does not name, and a commit
    syncs the blobs and then writes the whole index into the other of two index copies with a higher generation; a reader takes
    the valid copy with the higher generation. A crash at any point (a torn index write fails its CRC) leaves the previous commit
    and everything it names whole, and what can be lost is the writes since the last commit, each such chunk reading as it was at
    that commit. Space of replaced blobs is reused after the commit; compaction (a new file, then a rename) gives fragmented space
    back. Each blob carries its own head, so damage and a stale entry are named per chunk and the others read on. A region with
    both index copies damaged is refused whole.
  - **The chunk store** (`systems/chunkstore.h`): a bounded queue (1024 operations, 32 MB of bytes, 256 reads not yet collected)
    and a thread of its own (not `core/jobs`, which must not block on the disk): put, remove, ask and answer, `put_file`,
    compact, flush, list. A frame never waits: a full queue answers BUSY, and a put copies its bytes at once. A read sees what was
    put or removed and not yet written. It commits when its queue runs dry and every 64 writes. The store is about 250 KB, must
    not move while open, and takes 32 MB of ring and about 2 MB of region tables at open.
  - **A World's record** (`systems/worldrec.h`): written from the description (`core/describe.h`) as columns, one for each leaf
    path with its kind, element size and shape. Loading is by name in two passes (check everything, then write): fields removed
    are skipped, fields added keep their values, arrays may grow, numbers convert within their family when the value fits, texts
    may grow; a change of family or of array levels, an array that shrank below the file's length and a value that does not fit
    are refused with the column named. Enums are saved as numbers.
  - `systems/chunk_sample.h`: made-up block columns for tests, benchmarks and the lab. Also public: `chunkstore_hold`
    and `savefs_real_syncs` (tests and the lab).
  - **The CHUNK STORE lab** (group `save`).
- **Costs** (gcc `-O2`, Ryzen 9 9950X, NVMe, btrfs; a scratch benchmark, not kept): regions with a commit on every write 158
  chunks a second (two syncs of about 3 ms each); a commit every 64 writes 5865 chunks a second written (291 MB/s of raw
  blobs, the last commit 6.3 ms); a read from a warm cache 50717 chunks a second; 3000 columns (149 MB raw) take 38.2 MB on the
  disk; compacting 3000 chunks 65 ms. The chunk store over 3000 puts: a put costs 6 us on the calling thread on average (the
  copy of 50 KB), 161 us at worst (the first touch of the ring's pages); 346 were answered BUSY; all were committed after
  0.50 s; the final flush 116 ms, a flush with nothing waiting 0.008 ms.
- **Tested:** `tests/test_regions_crash.c` stops each sequence (rewrites larger and smaller, deletes, new chunks, two regions,
  two commits, a region's first file, a compaction) after every file operation, with the last write whole and torn in half:
  every chunk reads whole and each region is at one of its commits. The chunk store test built alone under ThreadSanitizer
  gave no warnings. The region, crash and store tests skip the system's sync (`savefs_real_syncs(false)`): a crash made by hand
  keeps what reached the operating system, so the result is the same; `test_binfile` keeps real syncs. The power-cut ordering
  rests on the argument above and not on a test.
- **Not done:** nothing was built or run on macOS (the `F_FULLFSYNC` path is untested). A lone put costs the disk thread two
  syncs (about 6 ms on btrfs): fine for the frame, but wear for a game that puts one chunk a second. A region with both index
  copies damaged could be rebuilt by a scan of the blobs' heads; it is not. When the newest index copy is damaged otherwise
  than by a crash, the older is used: chunks changed in the last commit read as before it, or STALE or DAMAGED if their old
  sectors were reused (the first case is tested). The lab's folder of a crashed run is left behind. `kv_write_file` (TD-033)
  still has no sync.
- **Migration:** none.

## 0.179 (2026-12-19): a block grid

- **May:** PLAN.md's B1, a world of cells. Four headers in `physics/` (part 3d); a game that uses none is unchanged.
  - **The grid** (`block3d.h`): a cell is a `Uint16`, 12 bits of kind (4096 kinds, 0 is air) and 4 bits of state (a facing, a
    growth stage, a water level: the kind says which). Cells live in 16 x 16 x 16 sections, stacked in columns of 1 to 64
    sections over a height the game sets (`y_min` is any whole number; tested at -256 to 255 and -256 to 511). A section keeps a
    palette and an index of 0, 1, 2, 4, 8 or 16 bits a cell, in a pool of 512-byte pages: an all-air or all-stone section costs
    its 152-byte header and no page, typical ground (2 bits) about 1.2 KB, busy ground (4 bits) 2.2 KB, the worst case (16 bits)
    8.3 KB. Columns are found by position (`block3_find`) in a table; coordinates are `Sint32` cells, a column is within
    +-2^27, and `block3_floor16` and `block3_mod16` turn a cell into a column and a place in it. Everything is in one block the
    caller owns (`BLOCK3_BYTES(columns, sections, pages)`), with offsets and no pointers, so a copy of the block is a working
    grid; a full pool refuses with a count (`refused_columns`, `refused_cells`) and leaves the grid unchanged. Calls: get and set
    (above and below the height range and in an unloaded column the config's kinds answer), neighbours, a section read or
    written, fill, a box copied out and in, and a section with its one-cell border (18 x 18 x 18, diagonals included) for
    meshing.
  - **The dirty record:** `block3_mark` returns an epoch and advances it; each section has a `version` (its own cells changed or
    its column was loaded) and a `near_version` (a cell of its border changed, or a neighbouring column came or went);
    `block3_next_change` lists the sections that changed since a consumer's own mark, so a mesher, a light pass and a saver each
    keep a mark. A column carries `BLOCK3_EDITED` once edited, and an `edit_version`.
  - **The hash** (`block3_hash`): a sum over every cell, order-free and updated on every edit in constant time, so it detects any
    single change; a game puts it into its fingerprint. A section's, a column's and the world's hashes are kept.
  - **The column blob** (`block3d_blob.h`): a column as canonical little-endian bytes (version 1, a 40-byte header), self-checking:
    a changed byte, a short blob, another version or a non-canonical layout is refused. An empty column of 32 sections is 232
    bytes. Only edited columns are meant to be saved, whole; a column never edited is generated again from the seed.
  - **The kinds table** (`block3d_kinds.h`): a runtime array a game fills (solid, liquid, replaceable; how it is seen: empty,
    opaque, clear or cutout; the light it gives and how much it dims light, 0 to 15 each; what the state bits mean; a look with
    colours, a pattern, a glow and a picture for each face, and game fields: hardness, drop, drop count, tags).
  - **The generator hook** (`block3d_gen.h`): `Block3GenerateFn` fills a `Block3Draft` on a job (one draft is 512 KB at the
    largest height); `block3_draft_pack` makes the blob; the main thread loads it with `block3_column_load`. A plain layered
    generator (grass over dirt and stone, ore flecks, ponds) is the example.
  - **Threads:** everything that changes the grid is main-thread only. A job may run a generator into a draft, pack it, check a
    blob (`block3_blob_check`), and read pinned columns through slots found on the main thread. Unloading a pinned column is
    refused; editing one is done and counted in `pinned_writes`.
  - **Described:** `systems/describe3d.h` gains `desc_block3_config`, `desc_block3_grid`, `desc_block3_look` and `desc_block3_kind`
    (only the grid's header is described; its `hash` stands for every cell).
  - **The BLOCKS lab** (group `world`): a patch of 3 x 3 columns of 512 cells, a cursor that digs and lights, and a readout of
    the grid. It draws a polygon a face, with no mesher.
- **Costs** (gcc `-O2`, `-ffp-contract=off`, taken on a machine under load average 30 to 45, so each varies by about 2x; the
  better figure is given): `block3_get` on random cells 55 to 113 million a second; `block3_set` with re-packs 16 to 27 million
  a second; a column of 512 cells made and packed on a job 385 to 850 us; a blob loaded on the main thread 260 to 430 us (checked,
  hash verified, pages copied). A Debug build with ASan: 2960 us to make and pack, 1344 us to load. Memory: a ring of radius 8
  (289 columns) of the plain land at 512 cells uses 4.1 MB; radius 16 (1089 columns) 15.4 MB in use (21088 pages) plus about
  5.3 MB of section headers set aside; with 48 sections a column the headers are 7.9 MB at radius 16. A column of 48 sections
  that is all sky above +16 spends 4.5 KB on its sky.
- **Limits:** a section at 16 bits shrinks again only after 512 changes (or at once when it is all air). The tallest world is
  64 sections (1024 cells); raising `BLOCK3_MAX_SECTIONS` costs 8 KB a section in each draft. A load costs about 0.3 ms of the main
  thread for each column; a game loads a few a frame. Cells hold a kind and 4 bits of state; larger data (a chest, a sign) is
  the game's own record keyed by position. The grid stores no light and no mesh.
- **Migration:** none.

## 0.178 (2026-12-19): a day clock and a spawner

- **May:** PLAN.md's B10, time of day and spawning. Three groups of calls, all in `systems/`; a game that uses none is
  unchanged.
  - **The clock** (`dayclock.h`): the time of day as World state, a day and a tick (whole numbers) at a length of day the game
    sets (`ticks_per_day`). It is paused, set, or run fast by an integer rate (0, 1, N), and `day_clock_skip_to` sleeps to an
    hour. The hour is worked out from the integers each time, so it is exact after any number of ticks (a million ticks in odd
    steps give the same hour as a clock set there). Up to 16 named hours (MIDNIGHT, DAWN, NOON and DUSK, and a game's own) are
    raised once each per step however large the step, with a count of passes; a jump (`day_clock_set`, a load) raises nothing.
  - **The light of an hour** (`daylight.h`): a pure function of the hour. The sun on an arc set by latitude, declination (a
    season: `day_declination`) and heading; a moon on its own period with its phase; colours keyed by the sun's height (the
    sun's light, the sky's zenith and horizon, the ambient light, the light from above), a stars amount, an exposure hint, and
    `daylight`, 0 to 1, on open ground (0 below about -6 degrees of the sun's height, 1 above about 15). The keys are a struct
    (`DayKeys`) with a built-in day a game may copy and change. `daylight3d.h`'s `day3_apply(light, scene, what)` writes it into a
    `Depth3Scene`: only the parts named in `what` (`DAY3_LIGHT`, `DAY3_SKY`, `DAY3_MOON`, `DAY3_EXPOSURE`), and nothing else of the
    scene or its lens (fog density, clouds, shadows, lamps, glow and an automatic exposure stay as the game set them). The moon is
    drawn as the scene's planet, so its phase follows the sun's direction.
  - **The spawner** (`spawn3d.h`): rules as data (`Spawn3Rule`): when (hours, daylight and light ranges), where (a distance band
    round each player, out of view, a ground the game finds, a zone), how many (a cap per rule, per area and in all; group
    sizes) and how often (a bounded number of attempts a tick), and despawning (too far from everyone for a time, burned by
    daylight, a full rule's oldest). The game's callbacks (`Spawn3Game`: stand on the ground, light at a point, zone, sees, make,
    where, remove) are passed to each call and never stored, so the state holds no pointer and a save holds it whole. Random
    numbers come from the World's seed, the spawner's tick and the rule, and the candidate positions use only additions,
    multiplications and square roots, so they are the same on every machine. Every outcome (spawn, refusal, wait, despawn) carries
    a "why" note (`core/why.h`, rule "spawn") with its numbers, is counted by reason, and the last eight different ones are kept
    in a ring a readout can show.
  - **Labs and descriptions:** DAY (group `lit`) and SPAWNER (group `world`); `desc_day_clock`, `desc_spawn3`, `desc_spawn3_rule`
    and `desc_spawn3_thing` in `systems/describe3d.h` describe the three for a World's description.
  - **Cost:** the spawner at its limits (512 things, 8 players, 64 attempts a tick, recycling, a rule burning things every tick)
    takes about 23 microseconds a tick in an optimised build (about 0.8 ms in the Debug build with sanitizers); a typical
    case (60 things, 2 players, 16 attempts) about 0.5 microseconds. A clock step costs a few divisions per named hour, whatever
    the step. `day_light` is two sets of sine and cosine and a search of at most 12 keys. `sizeof(Spawn3)` is 22,536 bytes.
  - **What a World may rely on:** the clock, the hour and the spawner's choices are exact and the same on every machine. The
    daylight's colours and the sun's direction use the C library's sine and cosine, so they may differ in the last bit between
    machines (always the same on one machine): a World must not branch on them where machines have to agree, and the spawner
    uses `daylight` only through its range tests.
  - **Not yet:** no stars on the ground sky (the lit pass's planet sky draws none; `DayLight.stars` is supplied for a later
    branch to use); the moon casts no shadows (its light goes into the ambient light); rules are C structs, not a text list yet;
    the moon's disc shows the planet shader's faint bands.
- **Migration:** none.

## 0.177 (2026-12-19): the lit pass reads the irradiance probes

- **May:** PLAN.md's M6, second half. A level with baked probes (0.171) is lit by them: light bounces, corners are no longer
  black, and a coloured wall tints what is beside it. The pass's calls are in `render3d/depth3d_probes.h`:
  `depth3_probes_bind(d, block, baked_level)` binds a baked block to a `Depth3` (`depth3_probes_unbind`, `depth3_probes_bound`),
  `depth3_probes_set_weight(d, layer, weight)` sets a layer's weight, `depth3_probes_set_strength(d, strength)` scales the
  probes' light (kept across binds; 0 is a dark level, not "off"), and `depth3_probes_stats(d)` reports what is bound.
  - **Lamps follow the bake:** `systems/lamps3d_probes.h` maps a `Lamps3` pool's lamps to the bake's layers by the level text's
    names, groups and patterns (`lamps3_probe_layers`; a patterned lamp alone, a named lamp alone, an unnamed group together,
    steady unnamed lamps static), and `lamps3_probes_feed(lamps, map, d, alpha)` is the one call a frame. A lamp that switches or
    flickers takes its bounced light with it. The layers are mixed on the GPU only in a frame where a weight changed; the sky's
    and the sun's weights follow the scene's colours (a moved sun needs a new bake).
  - **Who reads the probes:** every lit shader with an ambient term: brush faces, surfaces, meshes, skinned copies, the ground,
    textured models, blended quads and particles, where a grid holds the pixel. Water, the sea, volumes and height fields keep
    today's ambient, on purpose. A mirror or a metal reads the probes along the reflected ray in place of the sky where a grid
    holds the pixel: a soft, diffuse mirror (a metal in a closed room shows the room's light, never the open sky). Grid edges
    blend over one grid spacing into the next coarser grid and then into today's ambient (`pr3_lit`; `probe3_lit_at` is its CPU
    twin, held to the shader's read by `tests/test_probe3d_read.c`). Ambient occlusion is unchanged and still multiplies the
    picture after.
  - **A game that binds no probes** sees and pays: one more storage binding in each lit shader (a stand-in buffer, made at
    `depth3_init` and never read), the Scene block 16 bytes larger (1936 bytes), and one uniform branch per read; no extra
    buffer or pipeline. The lit pictures stay within the picture tests' tolerance (the picture tests pass as they were), but
    "unchanged to the bit" is not claimed: the compiled shaders changed.
  - **halls:** off by default; `PERDIA_HALLS_PROBES=1` bakes the level on the GPU at the first frame (about 310 ms in a Debug
    build; a cache file `halls_probes.prb3` beside the program is read when its hash matches) and binds it, which makes its
    rooms darker and its courtyard's shadows lighter, as the bounced light replaces the flat ambient. Doors are not in the bake,
    so light passes a shut door.
  - **Lab:** PROBE LIGHT (group `lit`, with a self-check) and its budget scene, `lab_probe_light`.
- **Cost** (the builder's measurements, to be confirmed): GPU time of halls' demo at 960 x 540 in a Debug build, from one
  pair taken while the GPU was quiet: 0.73 ms to 0.90 ms a frame (glow off: 0.67 ms to 0.86 ms); 4K was not measured. A mix of
  halls' 15 120 probes in 6 layers took 0.04 to 0.07 ms while the GPU was busy with other work (an upper bound). halls' GPU
  memory rises by 5.3 MB (134.5 MB to 139.8 MB). A bake of 765 probes (the lab) takes 19 to 24 ms and halls' 15 120 probes
  311 to 314 ms, on the GPU in a Debug build.
- **Not done:** no GPU read-back check of the lit read (the layout and the CPU twin are tested; the PROBES lab still checks the
  GPU mix against `probe3_mix`). Terrain and models neither block nor reflect in the bake, doors are not in halls' bake, and a
  larger level needs a tree over the brushes and a chunked GPU bake.
- **Migration:** `Probe3GpuBlock`'s `free`, `grids` and `mixed` buffers are now one buffer, `read` (the grids from row 0, the
  free rows from `PROBE3_GPU_FREE_ROW`, the mixed light from `light_row`); a game that read the mixed light back reads `read`
  at offset 16 x `light_row`. A game drawing with its own pipeline on `engine_depth3d.frag`, the model shaders or the blend
  shaders binds one more fragment storage buffer (`DEPTH3_LIT_FRAGMENT_STORAGE` is 4).

## 0.176 (2026-12-19): a lit scene's own glow

- **May:** the last piece of PLAN.md's batch 2. A scene chooses whose glow its lit 3D picture has
  (`Depth3Lens.glow`, a `Depth3Glow`, in `render3d/depth3d_lens.h`):
  - **RENDERER** (the zeroed lens, the default): the renderer's glow (`PostLook`) over the whole scene layer, as before.
  - **NONE:** the 3D picture glows not at all.
  - **LENS:** the lens's own glow, of the lit 3D picture alone, with `glow_share` (0 to 1, 0 is no glow) and `glow_spread`
    (0 to 0.95: how much goes out to the wider halos). `depth3_lens_glow(lens)` turns it on at `DEPTH3_LENS_GLOW_SHARE` (0.08)
    and `DEPTH3_LENS_GLOW_SPREAD` (0.75). Hosts get it through their `Depth3Scene` like any other lens field.
  - **The glow itself** (`render3d/depth3d_glow.c`, `assets/shaders/engine_lens3d_glow.glsl`): six half-size levels down and up
    (`DEPTH3_GLOW_LEVELS`, fewer when a level would fall below 8 px a side), a 13-tap filter down the chain with a weighting
    against fireflies on the first step, a tent up, mixed in by the share: light is moved, never made (checked to 1e-3 by
    `tests/test_depth3d_glow.c`), and there is no threshold. The weighting takes a little of a lone spark's light out of the
    glow, on purpose, so a spark or a glowing sign one pixel wide does not flash or crawl as it moves. It is worked out from
    the exposed picture, so a lamp in a dark room seen by an adapted eye glows as it looks.
  - **How the renderer's glow is kept off the 3D picture:** the scene layer's alpha marks it per pixel. The picture is handed
    over as a new draw kind, `RENDER_KIND_OWN_GLOW` (`render/layer.h`), which writes 0 into that alpha, and the renderer's glow
    (`bloom_down.frag`) takes each pixel's light times its alpha. 2D drawn over it in the scene layer puts its own coverage
    back, so opaque 2D (a HUD's text) keeps its renderer glow exactly. Hosts and games change nothing to get this.
  - **Lab:** EXPOSURE (UP steps the renderer's, none, a strong lens glow and the default lens glow; a bulb and a glowing
    sign were added) and its budget scene, `lab_exposure`.
- **Changes for every program:** the renderer's glow weights each pixel by the scene layer's alpha, which is 1 everywhere
  unless a scene chooses NONE or LENS, so a default picture is unchanged (the picture tests pass as they were). One pipeline
  (`Renderer.own_glow_pipeline`) is made when the renderer starts, and is used only by the new draw kind; `ui.frag` draws
  that kind as PLAIN in the interface's layers.
- **Limits** (in NONE and LENS, on purpose): 2D that only adds light (an alpha of 0) drawn over the 3D picture gets no
  renderer glow; and under translucent 2D (a header's dark panel) the renderer's glow sees that share of the 3D picture, while
  over the 3D picture translucent 2D and the soft edges of glyphs glow by their coverage (a 2D overlay of 50 % gives half its
  own glow).
- **Cost:** nothing for a scene that keeps the renderer's glow or chooses NONE (the lens's objects are made on the first frame
  that asks). The chain's GPU memory is 5 527 200 bytes at 1920 x 1080 and 22 112 160 bytes at 3840 x 2160, with two pipelines
  and a sampler; 6 down, 5 up and 1 mix render passes a frame. Measured on the RX 7900 XT in the Debug build with sanitisers
  (frame time, CPU and GPU together, two runs each, run to run about 0.15 ms): about +0.08 ms a frame at 1080p (1.31 ms with
  the renderer's glow, 1.39 ms with the lens's) and about +0.25 ms at 4K (5.4 ms and 5.6 ms). A Release build was not measured.
  Motion: a recorded 1.5 s turn with a spark shower showed the halo's energy round each tracked light changing at most 5.1 %
  frame to frame (medians 0.2 % to 0.4 %), and no flicker.
- **Migration:** none (a zeroed lens is unchanged). A game's own shader or draw code that writes the scene layer's alpha
  now also decides how much of a pixel the renderer's glow takes; the engine's own code keeps it 1 unless the scene chooses
  NONE or LENS.

## 0.175 (2026-12-19): outside libraries for a game

- **May:** PLAN.md's B12. A game links code that is not the engine's (PerDia Science, a library of its own or another
  repository's) by naming it in its `game.cmake`; the engine builds it with the game, and the game's program and its tests
  link it. The engine's own libraries (`perdia`, `perdia_shared`) never link one and the engine names none.
  - **The variables:** `PERDIA_GAME_LIBRARY_DIRS` (folders of CMake projects, relative to the game's folder or absolute, each
    added once with `add_subdirectory` however many games name it, built with its own flags), `PERDIA_GAME_LIBRARIES` (the
    targets to link, or the absolute path of a built library), `PERDIA_GAME_INCLUDE_DIRS` (more header folders, for a library
    already built) and `PERDIA_GAME_LIBRARY_NEEDS` (pairs: a folder as written in the list, the version its `project()` must
    have at least, checked as `PERDIA_GAME_NEEDS_ENGINE` is). The headers of all of them are system headers, so an outside
    library's warnings never reach the game's zero-warning build. A missing folder, target or version stops the configure with
    a message naming the game, the variable and the path.
  - **An example** (`game.cmake`):
    ```cmake
    set(PERDIA_GAME_LIBRARY_DIRS ../perdia-science)
    set(PERDIA_GAME_LIBRARIES perdia_science)
    set(PERDIA_GAME_LIBRARY_NEEDS ../perdia-science 0.7)
    ```
  - **`tools/new_game.py --science`** writes exactly these lines into a new game's `game.cmake` (with `PERDIA_SCIENCE_DIR`, a
    cache entry, so `-DPERDIA_SCIENCE_DIR=` names another copy); a viewer's `CMakeLists.txt` keeps adding the library itself.
  - **The check:** `engine.outside_libs` (slow) builds a game with a stub library and calls it from a test of the game, checks
    each refusal, a folder named by two games, and a game with PerDia Science when a copy is found.
- **Migration:** none for a game that links nothing. A game made with `--science` before this version builds as it did (its
  `CMakeLists.txt` adds the library itself); to follow the new route, delete that block from `CMakeLists.txt` and add the
  three lines above to `game.cmake`.

## 0.174 (2026-12-19): the full material model on models

- **May:** PLAN.md's M3. A textured model is drawn with glTF's metallic-roughness material, and a glTF file's materials are
  read and written whole (`render3d/depth3d_model.h`, `render3d/depth3d_gltf.h`, `systems/gltf_read.h`, `systems/gltf_write.h`).
  - **The material:** `Depth3Material` is glTF's model: a base colour and coverage (`base[4]`), `metallic`, `roughness`, `relief`
    (the normal's scale), `occlusion` (its strength), `glow[3]` (emissive, in the scene's light units, so it may pass 1),
    `alpha` (OPAQUE, MASK, BLEND), `cutoff`, `double_sided` and `wrap_u`, `wrap_v`. Its pictures are `Depth3ModelPictures`, three
    of them: **colour** (rgb the base colour, a the coverage), **finish** (r, g the normal's lean as the pass already stores it,
    b roughness, a metalness) and **light** (rgb glow, a occlusion), all of one size. A picture not given is a one-texel stand-in
    owned by the pass, so a colour-only material costs one texture. As made, roughness is 1 (glTF's default: chalk), metallic 1
    with a finish picture and 0 without, glow 1 with a light picture and 0 without. `Depth3MaterialPixels` is unchanged (brush
    surfaces and `material3d` still use it).
  - **Vertex colours:** `Depth3ModelVertex` gains `colour[4]` (52 bytes a vertex, from 48); a model whose colours are all 0 has
    none, so zeroed vertices stay white.
  - **The lighting:** `assets/shaders/engine_pbr3d.glsl` holds the pieces for the sun and every lamp (GGX highlight, Smith
    visibility, Schlick Fresnel with F0 mixed from 0.04 to the base colour by metalness), written times pi so that a white
    matt face gives n.l as the pass's other faces do, with energy kept: tested never to return more than fell, over every
    roughness and angle. Its sums are plain C as well and `engine.pbr3d` holds them to hand answers (a smooth metal head on
    returns its base colour within 0.02; a rough grey dielectric stays within 0.04 of a Lambert face). The scene's highlight
    ceiling and the specular anti-aliasing are kept.
  - **The environment, plainly approximate:** the matt layer takes the ambient and sky light by the normal's height as every
    face does; the mirror layer takes the sky's cube map (a mip chosen by roughness), plus the studio where it is on, and where
    the scene has neither, the sky's own two colours along the reflected ray with a dim ground below the horizon, blurred by
    roughness; both times the occlusion. **A metal mirrors the sky only, never the world** (no probe or reflection capture of
    a room), and rough reflections are a box-filtered mip of the cube, not a GGX-convolved one.
  - **Alpha:** MASK cuts a pixel below the cutoff, in the lit pass and in the sun's and the lamps' shadows alike (a leaf casts a
    leaf). BLEND is the pass's **screen door** (its 4 x 4 pattern, reproduced bit for bit and tested): no sorting, fogged and
    lit as the rest, and its shadow a dot grid; a pane of glass shows a halftone close up. Cut-out materials get pipelines of
    their own, made the first frame one is drawn, so opaque copies keep early depth testing.
  - **Normals:** a file's TANGENT is used; otherwise `depth3_model_tangents` computes them, now weighted by each triangle's angle
    at the corner, with the handedness by a weighted vote (faint seams are possible with a map baked against another tangent
    scheme, and on mirrored u, v). A double-sided material turns a back face's whole frame to the eye. One-sided back faces are
    lit as before.
  - **glTF files:** the reader takes every material number glTF has (and `KHR_materials_emissive_strength`), all five pictures
    (packed into the three by `depth3_gltf_pictures`), the samplers' wraps (nine samplers: clamp, repeat or mirror an axis,
    trilinear with 8x anisotropy), TANGENT and COLOR_0 (vec3 or vec4). A texture coordinate set other than 0 and
    `KHR_texture_transform` are logged and ignored. The writer writes the same: `GltfDesc` takes `material[p]` (`GltfMaterial`)
    and up to 8 shared `picture[]`, an optional TANGENT, and up to 24 primitives (from 16); a file with none of the new things
    is byte for byte as before. `png_write` gains `PNG_RGBA_ALPHA` (colour type 6) so a leaf's coverage survives; the default
    stays RGB.
  - **Decals on a model:** a mark's colour becomes the base colour (laid over or multiplied); its shine and gloss become
    roughness as `1 - min(shine, gloss)` (a wet pool, both high, is smooth; a matt mark, shine 0, is chalk; no decal leaves it
    alone); its glow is added with the material's glow after the light. Metalness under a mark is kept (blood on bare metal
    stays metal-tinted).
  - **The materials sample and the PBR lab:** `labs/models/materials.glb` (written by `tools/gltf_samples.c`: a grid of copper
    balls from plastic to metal and mirror to chalk, a brick panel with normal and occlusion pictures, an emissive strip, a leaf
    cut out by its coverage, a pane of glass) and the lab PBR (group `lit`, with a self-check); `engine.pbr3d` is the new test.
  - **What changes for an existing game's picture:** a colour-only material is matt: its rims a little darker (a matt layer loses
    `1 - F(n.v)`: 4 % head on, more at a grazing angle) and a trace of sky mirrored (F0 0.04). The old per-texel specular and
    glow-in-own-colour are gone. The approved pictures of halls and labs pass unchanged.
  - **Decided, and a reader must know:**
    - **Base colour and glow pictures are not sRGB-decoded.** The pass writes to an SDR swap chain with no transfer curve, so
      every colour in it is used as its number; decoding only the models' pictures would make models darker than the brushes
      and vertex colours beside them. When the pass gains a transfer curve, the colour and light textures become `*_UNORM_SRGB`:
      one line in `make_picture` (`depth3d_model_material.c`), by kind.
    - **BLEND is a screen door, not blending** (above). Routing models through the blended sub-pass would need a blending
      pipeline per kind, the copies sorted with the quads, real alpha written, the sub-pass begun when only models exist, and
      the shadows softened: a branch of its own.
    - **Rough metals are dark.** One bounce only, no multiple-scattering term: a white metal head on returns 97 % at roughness
      0.4, 92 % at 0.5, 70 % at 0.7 and 31 % at 1. Rough dielectrics lose up to 40 % at a grazing 0.15 (a silhouette rim). The
      matt layer uses `1 - F(n.v)`, not glTF's `1 - F(v.h)`, which sent back up to 40 % more light than fell.
    - **Metalness under a decal is kept**, as above.
  - **Cost:** 1 to 3 pictures a material at about 5.3 bytes a texel (22 MB a picture at 2048, 5.6 MB at 1024); the glTF bridge
    resamples a material's pictures to the largest one's power of two (up to 2048: 22 to 67 MB a material) and decodes a shared
    image once a slot. A pass with models gains 9 samplers, two one-texel textures and up to 12 model pipelines (3 kinds x
    opaque or cut-out x lit or shadow; the 6 cut-out ones only when a cut-out material or its shadow is used). Per lit pixel:
    three picture reads, one cube read when the scene has a cube map, and a GGX lobe for the sun and each lamp reaching it. The
    material's numbers travel as a 64-byte block a draw, clamped to their ranges on the CPU. The sample's balls have 32 x 16
    segments: at 16 x 8 the facets' shadows cut sharp lines across the light.
  - **Shaders:** the sky's first lines moved into `sky_air()` in `engine_sky3d.glsl` (the pictures are unchanged) and the
    models read it for the plain-sky mirror; `engine_depth3d_model.frag` is a thin wrapper over
    `engine_depth3d_model_shade.glsl`, with `engine_depth3d_model_cut.frag` and `engine_shadow3d_model_cut.frag` for cut-outs.
    No binding changed for decals.
  - **Open:** BLEND through the blended sub-pass, a multiple-scattering term, sRGB when the pass has a transfer curve,
    reflections of the world from probes, morph targets' tangent deltas (not read).
- **Migration (Must):**
  - `Depth3Material`'s numbers are now `base[4]`, `metallic`, `roughness`, `relief`, `occlusion`, `glow[3]`, `alpha`, `cutoff`,
    `double_sided`, `wrap_u`, `wrap_v` (`specular` and `gloss` are gone; glow is a colour). `depth3_material_init` and
    `_refill` take a `Depth3ModelPictures { size, colour, finish, light }`: finish = r, g the lean as before, b roughness, a
    metalness (was b specular, a glow); light = rgb glow, a occlusion. A game's old surface picture: keep r, g; put roughness
    (e.g. 255 minus its specular) in b and 0 in a; move its glow mask, times its colour, into the light picture's rgb.
  - `Depth3ModelVertex` has a `colour[4]` (52 bytes): zero it (all 0: none) or fill it.
  - `GltfModelMaterial`: `pixels`, `width` and `height` are replaced by `picture[GLTF_SLOTS]` (`GltfModelPicture`) and the new
    numbers; `GltfModelVertex` gains `tangent[4]` and `color[4]`; `GltfModelPart` gains `tangents` and `colours`.
  - `GltfDesc`: `base_color`, `textured`, `texture` and `texture_bytes` are replaced by `material[p]` (`GltfMaterial`: set
    `roughness` to 1 for the old look) and `pictures`/`picture[]` (`GltfPicture`); `GltfVertex` gains `tangent[4]` (last) and
    `GltfDesc` a `tangent` flag.
  - `depth3_gltf_pictures` takes `(mat, size, colour, finish, light)`; `depth3_gltf_material_numbers` fills the new numbers.
- Tests: the lamps' shadow test models a point lamp's six faces and checks that nothing round near the lamp shadows itself
  at a face's edge or corner. TD-064 is closed as not a fault: the seams were neighbouring balls' true shadows.

## 0.173 (2026-12-19): decals in the lit pass

- **May:** PLAN.md's M4. Marks that follow any surface the lit pass draws, models included (`render3d/depth3d_decals.h`). A
  decal is a box in the world (place, normal, turn, width, height, depth) read in the lit shaders: where a pixel's world point
  lies inside the box, the mark changes the surface's colour, shine and glow **before lighting**, so it is lit, shadowed and
  fogged as the surface is. There is no separate pass and no picture file.
  - **Looks:** worked out in the shader from a profile and a seed, with no picture: SPLAT, POOL, SCORCH, HOLE (a bullet
    hole), CRACKS, RING, GLYPH (arrow, cross, warning, no way) and SQUARE. A mark lays its colour OVER the surface's or
    MULTIPLIES it, may set the surface's shine and gloss (or make it matte), and may glow (added after lighting, so it blooms).
    It fades by the angle to the surface (back faces never show), by depth in the box, and by its life; it may grow over a few
    tenths of a second. On a textured surface (faces, meshes, the ground) a game's own colour picture may tint a mark; a
    textured model shows the profile alone.
  - **Calls:** `depth3_decals_clock` (once a frame, with the game's tick and the frame's alpha), `depth3_decal` (given while it
    is recent, made once at its tick), `depth3_decals_limit`, `depth3_decals_clear`, `depth3_decals_stats`; the ready-made
    `depth3_decal_blood`, `depth3_decal_scorch`, `depth3_decal_bullet` and `depth3_decal_preset` (BLOOD, POOL, SCORCH, BULLET,
    RUNE). Each mark lives and fades by the game's tick, so a replay shows the same marks.
  - **Limits:** a ring of 4096, where the oldest is replaced; up to 1024 shown a frame (the youngest in view); at most 32 reach a
    box of the view (the youngest are kept). Overlaps are ordered by age, the younger covering the older. Marks are binned with the
    lamps' boxes, and ride in the lamps' two storage buffers, so no shader gains a binding.
  - **A picture, never game state:** like particles, marks are given by the game at its tick and never read back by a World.
  - **Cost:** a game that gives no decal pays no memory and no CPU work, keeps the lamps' buffer sizes, and pays one uniform test
    a lit pixel (about 0.01 ms measured, within the runs' spread). With decals in view the buffers grow once, on the first frame
    a decal is in view: about 0.5 MB of GPU memory and about 0.7 MB of CPU memory. Measured on the RX 7900 XT in the Debug build
    with sanitisers, at 960 x 540, GPU time a frame: 0.45 ms with none, 0.51 ms with 16 shown over a 5 x 5 m patch of floor,
    0.55 ms with 256. 1080p and 4K were not measured.
  - **Does not happen:** blended quads, particles, water, height fields, volumes and the sky take no marks; a mark stays in the
    world when a model moves or bends away from it (no mark fixed to a joint yet); no picture atlas of a game's own yet; the lab
    has no GPU read-back check (the shader's sums are held to known answers headless).
  - **Shaders:** the two skies moved verbatim from `engine_depth3d.frag` into `assets/shaders/engine_sky3d.glsl` (no picture
    changes); `engine_lit3d.glsl` gains `cluster_box()`; the Scene's spare slots `ambient.a`, `sky_up.a` and `sun_dir.w` now carry
    the decals' count and offsets.
  - **Lab:** DECALS (group `lit`), with a budget scene, `lab_decals`.
- **Migration:** none. A game's own shader that includes `engine_lit3d.glsl` and reads `ambient.a`, `sky_up.a` or `sun_dir.w`
  (unused before) now finds the decals' numbers there.

## 0.172 (2026-12-19): an MCP server for the engine

- **May:** PLAN.md's A7. An agent drives the engine's loop through tools in place of raw builds, environment variables and
  file reads. `tools/perdia_mcp.py` (with the package `tools/perdia_mcp_server/`, standard library only: nothing to install) is
  a Model Context Protocol server over stdio. A project's `.mcp.json` starts it (`python3 tools/perdia_mcp.py --root .`);
  by hand, `python3 tools/perdia_mcp.py --help` lists every tool with an example call and answer, and
  `python3 tests/check_mcp_server.py call <tool> '<json>'` makes one call through the test client.
  - **Eleven tools:** `build` (configures when asked or not yet configured, then `cmake --build`; warnings and errors, a
    summary line, progress notifications); `test` (`tools/check.sh` quick or full, or by pattern, label or exclusion: its
    summary line, then the failing tests' lines); `list` (programs, labs, playtest levels, goals and agents, scenes, budgets,
    pictures or tests); `snapshot` (a hidden, steady run that saves pictures of a scene or lab at given seconds or ticks, from a
    view, or of a moment of a tape); `dump`, `why` and `dump_diff` (A2's `--dump`, `--why` and `--diff`); `playtest` (A1's
    `--playtest`, its level, goal and agent checked against `--playtest --list`); `replay` (a tape: the same World, another, or
    refused); `picture_check` (A3's check, difference pictures returned); `budget_check` (A4's check for a scene).
  - **Nothing hidden:** every answer begins with the exact command line it ran, with the folder and the variables, and the exit
    code and what it means. No shell is used: a program is started with its words. Names (programs, labs, scenes, levels, goals,
    agents) are checked against what the repository lists; paths must lie inside the repository (symlinks resolved first) and
    every file a tool writes goes under `<build>/mcp/`. Answers are trimmed (`max_lines`, `match`); the rest stays in files the
    answer names.
  - **Runs are bounded and quiet:** each tool has a time limit (build and test 1800 s, playtest and replay 600 s, snapshot
    240 s, picture check 900 s, dump and why 300 s; 3600 s at most); at the limit, or when the client cancels, the program's whole
    process group is ended (SIGTERM, then SIGKILL after 2 s). Programs run hidden (`PERDIA_HIDDEN=1`, no window) and silent
    (`SDL_AUDIO_DRIVER=dummy`). Every `PERDIA_` variable of the caller's is dropped before a program starts, so a shell's
    `PERDIA_APPROVE` or `PERDIA_TAPE` never reaches one; a game's own variables are passed only through a tool's `env` argument
    (a name `PERDIA_[A-Z0-9_]+` the engine does not read, with a plain word as its value). One GPU run (snapshot, picture check,
    budget check) goes at a time. Pictures come back at 480 px on the long side by default (`longest` sets it), recompressed, at
    most about 1.5 MB in one answer.
  - **A person's steps stay a person's:** no tool approves a picture or records a budget; the answers say how a person does it
    (`PERDIA_APPROVE=... ctest -R <id>.pictures`, `tools/budget.py record`).
  - **A new game or viewer gets the server:** `tools/new_game.py` writes `.mcp.json` from `tools/new_game/mcp.json.in`, pointing
    at the engine folder its CMakeLists.txt finds the engine by; `engine.new_game` checks it.
  - **Protocol:** both openings are served, as the specification allows. The 2026-07-28 revision (no `initialize`; every
    request carries the protocol version and the client's capabilities in `_meta`; `server/discover`; `resultType`) and the
    legacy lifecycle (`initialize`, answered with the client's version when it is 2025-11-25, 2025-06-18, 2025-03-26 or
    2024-11-05, else 2025-11-25). Served: `ping`, `tools/list`, `tools/call` (text and image content; a tool failure or a refused
    argument is an `isError` answer, an unknown tool a protocol error), cancellation, and progress notifications for a call that
    names a progress token. Left out: resources, prompts, completion, logging, subscriptions and list-changed notifications,
    input requests, tasks, structured content and output schemas, pagination, icons, cache hints.
  - **Open, as facts:** a client asks a person once before it trusts a project's server. `.mcp.json` names the server by a path
    relative to the project, so the client must start it in the project folder. Hosts (`perdia_view`, `perdia_gen`, the host
    starter) are not programs of the server: `build` and `test` cover them, `snapshot` does not. `budget_check` in a game's own
    repository needs that game's `tools/budgets.cfg`.
  - **Tests:** `engine.mcp_server` (quick: both openings, every error, refused arguments, every tool against a fake game
    repository and stub programs, time-out, cancellation, the clean environment), `engine.mcp_server_halls` (slow: list, dump,
    why, diff, a playtest and its replay on halls) and `engine.mcp_server_snapshot` (slow, pictures: a hidden snapshot of a lab).
    The default build has 212 tests (191 of them quick); the full build of halls, labs and the starter, 252.
- **May:** `perdia_labs --labs` prints the labs, one a line (`name`, `group`, `title`, tab-separated: the names `PERDIA_LAB=<name>`
  takes), with no window and no GPU device (test `labs.lab_list`). A game may name a headless word of its own the same way:
  `GAME_HEADLESS_WORD`, `GAME_HEADLESS_HELP` and `GAME_HEADLESS_MAIN` in its `game/game_info.h` (all optional;
  `startup_parse_args` answers `STARTUP_GAME_TOOL`, `main()` calls the hook).
- **Behaves differently:** a tape that `PERDIA_REPLAY` cannot read at all (no file, not a tape) now ends the program with exit
  code 3, as `--replay` does; a tape it refuses (another game, version or shape) still ends with 4. `APP_TAPE_EXIT_REFUSED` is
  gone: the codes are `TAPE_EXIT_FILES` (3) and `TAPE_EXIT_REFUSED` (4) in `input/tape_file.h`, shared by both.
- **May:** the host starter plays a quiet generated tune on the host's music channel (`host_audio_music_play` with
  `music_synth_pull`), so the music volume does something; it stays silent in a hidden or unattended run. A viewer made with
  `tools/new_game.py --host` replaces the tune with its own.
- **Migration:** none for a game. A game made before this version that wants the server copies `tools/new_game/mcp.json.in`
  to its own `.mcp.json`, with `@ENGINE_DIR@` replaced by the path of its engine folder (such as `../perdia-engine`).

## 0.171 (2026-12-19): irradiance probes and their bake

- **May:** PLAN.md's M6, first half. Light that bounces, baked from a level's brushes, lamps, sun and sky into grids of
  irradiance probes (`render3d/probe3d.h`, with `render3d/probe3d_gpu.h` for the GPU). **The lit pass does not read the probes
  yet, so no picture changes**: a game gains the bake, the file, a CPU reader and the data the lit pass will read, and the second
  half (the lit pass reading them) is a later version.
  - **What a probe holds:** only what the lit pass does not already add: the sky's light with what hides it (in place of the
    ambient and sky terms), the light of glowing faces, and lamp and sun light after at least one bounce. Direct light from a lamp
    or the sun is never stored, so it is not counted twice once the lit pass reads the probes. The unit is the lit pass's light
    (a white surface shows it as it is; colour is albedo times light). The light is first-order spherical harmonics with the
    cosine folded in, per colour channel: light for a normal `n` is `max(a + b.n, 0)`; 48 bytes a probe a layer. An unoccluded
    probe holds exactly today's ambient and sky terms, so an open scene keeps its brightness.
  - **Leaks:** a probe inside a solid (or within 5 cm of one) is invalid and weighs nothing; each valid probe keeps six free
    distances (along +-x, +-y, +-z, capped at 1.5 spacings), and a corner counts for a point only if the point lies within its
    free distance that way. A read has three answers: the light of a grid; black where a grid holds the point but no corner
    counts (so light does not shine through a wall); and none where no grid holds it (the lit pass keeps today's ambient).
  - **The bake:** every probe traces rays (96 by default, `ray_sets` 2 turned 48 ways each) against the brushes, and 3 bounces
    by default (4 passes, each reading the probes of the one before); albedo is clamped to 0.7 and each pass adds at most 0.98 of
    what the one before added. The grid starts half a spacing in from the level's blocking brushes, 1 m by default; a level names
    finer grids (up to 4, as areas: `probe3_settings_add_areas`).
  - **Layers:** one layer for each switching source (sky, sun, steady lamps and glow, then one for each group of lamps a game
    numbers, up to 16 layers in all, 13 lamp groups). The light now is the sum of each layer times its weight (`probe3_mix` on
    the CPU, `probe3_gpu_mix` on the GPU: probes times layers times 12 multiply-adds a frame, nothing traced again), so a lamp that
    flickers or is switched costs only the mix.
  - **On the CPU and the GPU:** `probe3_bake` runs on the job queue and is the reference; `probe3_bake_gpu` (`probe3d_gpu.h`,
    three compute shaders over the same shared sums as the CPU code) is held to it: a (probe, layer) pair counts as the same when
    no number differs by more than 2 % of its probe's light (or 1 % of the layer's brightest probe, if more), and 99.9 % must be the
    same. It waits for the GPU (for a level that changes while running, not every frame).
  - **The file:** `probe3_save` and `probe3_load` keep the block in one little-endian file (`PRB3`, a version, a 64-bit hash of
    everything the bake read: brush planes, materials, surfaces, lamps, sun, sky, settings). A file is refused as old (version),
    stale (hash: a comment edited in a level does not stale it), damaged or missing, and the game bakes again.
  - **The CPU reader:** `probe3_light_at` lights a thing by where it stands (a walker or a held weapon), by the very sampling
    rule the lit pass will run.
  - **The guarantee:** one level and one set of settings bake to the same bytes on every run, with any number of workers, on
    every machine whose floats follow IEEE 754 single precision (the bake uses only add, subtract, multiply, divide, square root
    and floor), with one exception: `probe3_lamp` turns a spot's cone angles into cosines with `cosf`, so make lamps once.
  - **The lab:** PROBES (group `lit`): two rooms, a lamp, a red wall, a skylight; bounces, the lamp and the invalid probes
    switched, a door shut and the level baked again on the GPU, with its readout of how near the GPU came.
- **Measured** (a Ryzen 9 9950X and a Radeon RX 7900 XT, Vulkan): the lab's level, 765 probes at 0.75 m, 192 rays, 4 layers, 167
  KB: the CPU in a Debug build (the bake's files at -O2, ASan on, 8 workers) 170 to 250 ms with 4 bounces; the GPU 26 to 30 ms
  (the whole call: uploads, waits, read-backs), and the GPU 100.00 % within 2 % of the CPU, the worst under 0.05 %. A level of 52
  brushes and 7 lamps in 4 groups, 15,120 probes at 1 m (2,220 invalid), 96 rays, 6 layers: 4.6 MB of block, 34.6 MB of bake work,
  2.3 million rays; the CPU in a Release build with 8 workers 1.2 s (Debug with ASan 2.5 to 3.8 s); the GPU 138 ms (Release),
  320 ms (Debug); 99.95 % within 2 %, the worst 11 % (probes about a hundredth as bright as the brightest, or a ray meeting
  another face at an edge). The GPU mix agrees with `probe3_mix` to 6e-8.
- **Left out:** terrain and models neither block light nor reflect it (only brushes do, and open brushes (clip) are ignored).
  Every ray is tested against every brush: fine for hundreds of brushes, but a level ten times larger (ten times the probes and
  brushes: about 46 MB of block, 350 MB of bake work) takes about a hundred times the CPU time, minutes, and needs a tree over the
  brushes, and the GPU bake, one dispatch of all rays, needs the trace and the passes split into chunks before it is used there
  (a driver's time limit and the desktop sharing the card). Grid edges are not blended: a read takes the finest grid holding the
  point. First-order harmonics soften a small, very bright patch seen close up, and the side facing away from it can read low.
  Light can creep round an edge the axis rays pass beside (a doorway's side).
- **Migration:** none (nothing a game supplies or calls changes).

## 0.170 (2026-12-19): shadows from lamps

- **May:** PLAN.md's M1. A spot or point lamp casts shadows: set `Depth3Lamp.shadow`, or `Depth3Scene.lamp_shadows.scene_lights`
  for every lamp the scene lists (`render3d/depth3d_lamp_shadow.h`; `Depth3LampShadows`: `max_lamps`, `atlas`, `softness`,
  `normal_bias`). The lamps' depth goes into one atlas (4096 texels a side by default, 64 MiB, `Depth3LampShadows.atlas` 512 to
  8192) cut into 8 tiles of 1024, 24 of 512 and 32 of 256 texels. A spot draws one face; a point lamp, or a spot wider than 60
  degrees, six, each with a guard band of 4 texels so that the six meet with no seam. The budget is not a number a game tunes: the
  lamps that ask and that the light pick kept are served in order of importance (`depth3_lamp_importance`: brightness, size,
  nearness to the eye), each at the tile size its place on the screen asks for or the next smaller with room; the first lamp
  without room, and every lamp after it, is refused (it lights without a shadow, as before), and a lamp near that edge fades its
  shadow out, with no memory kept, so a recorded run draws the same picture again. A lamp's tiles are cached under a key (its
  place, axis, reach, cone and tile size) and an order-independent sum of what casts inside its reach (streamed triangles, mesh
  copies and their refills, still model copies, morphing copies by their weights): a room that stands still draws no tile after
  its first frames. Models still, bending and morphing cast, a morphing copy its morphed shape; skinned copies, bending models and
  anything a compute shader writes redraw the tiles they reach every frame. Edges are soft, about 3 texels wide at the tile's
  size. `depth3_lamp_shadow_stats` reads tiles drawn, kept and lamps refused; `depth3_lamp_shadows_reset` is for a game that
  changes a model's vertices in place. A new lab, LAMP SHADOWS (group `lit`), with a budget scene; `PERDIA_BENCH_SKIP=lampcache`
  draws every tile every frame.
- **Limits:** terrain receives lamp shadows and does not cast them (its rings follow the eye). Blended quads, particles, water,
  height fields and volumes are lit by lamps without their shadows. A lamp new to its tiles is drawn on its first two frames
  before it is kept. No check reads the atlas back from the GPU; the lab is compared by eye and its rule checked headless.
- **Costs:** a game whose lamps never cast pays no atlas, no records and no pass, and these: `Depth3Lamp` is 4 bytes larger,
  `Depth3Cull` 516 bytes larger and `Depth3` a few pointers and counts, and `depth3_triangle` and `depth3_vertices` test one
  pointer a call. While a lamp casts: 64 MiB of GPU memory for the atlas at the default size, 2 x 21,504 bytes of records, a
  buffer of 2 x 2.6 MB for mesh copies in reach (made when a casting lamp first reaches one) and, for skinned copies, one of
  1.3 MB on the GPU, 1.3 MB for transfer and 393 KB on the CPU heap (made the first frame a casting lamp reaches one). The
  CPU tests and sums each streamed casting triangle every frame: Release, the halls' bot scene, about 10,200 casting triangles,
  about 0.06 ms a frame with 1 lamp and 0.17 ms with 8. GPU time in the LAMP SHADOWS lab at 1920 x 1080 (its budget window): about
  0.04 ms for reading three lamps' shadows and about 0.05 ms for drawing 13 faces of its small room in one set of runs, no
  difference in another (the sets disagree); a frame at 4K was not measured.
- **Changed:** the lit fragment shaders of textured models, bending and morphing ones too, declare one more sampler and one more
  storage buffer (the lamps' atlas and records); no change for a game.
- **Migration:** `Depth3Lamp` is 4 bytes larger (`bool shadow`; zeroed keeps today's pictures). A game that sizes a fixed block
  to hold many (a `Lamps3` holds 256: about 1 KiB more) may need room: the labs raised `LAB_STATE_BYTES` from 284 to 285 KiB.
  A game that describes its lamps (`core/describe.h`) adds `shadow` to the table, as `systems/describe3d.c` does.

## 0.169 (2026-12-19): the world laid open

- **May:** PLAN.md's A2. A game describes its World once, and the engine reads it back as text, as data, as a difference and
  as a fingerprint of every field, and says why the walkers decided what they did.
  - **The description** (`core/describe.h`): a table beside the structs (`DESC_FIELD`, `DESC_ENUM`, `DESC_STRUCT`,
    `DESC_SLOTS`, ...), not a rewrite of them. The macros check at compile time what C allows (a field's kind comes from its
    own type; a pool's element type, an int-sized enum, an `int` count and a `bool` flag are checked). `desc_check` holds a
    table to the struct's layout (fields in order, no overlap, every gap the padding alignment asks for), and
    `tools/check_describe.py` (`engine.describe_names`) compares the names a table gives with the names the struct declares,
    so a field added and not described is found. Two pool shapes: counted (the first n are live) and flagged (live where the
    element's flag is true). `DESC_SETUP` marks what is set up at the start (hashed, dumped only when asked for by name) and
    `DESC_CACHE` what is rebuilt or scratch (neither hashed nor dumped unless asked). The engine's own parts describe
    themselves (`systems/describe3d.h`: bodies, brushes, movers, doors, pickups, barrels, lamps, switches, lifts, areas,
    links, walkers and the path map; `core/describe.c`: random numbers, shake, modes; `core/world_open.h`: events and queues).
    A game describes only its own structs; halls describes its whole World (`halls/game/world_desc.c`) as the example.
  - **Dumps and difference** (`core/dump.h`): `dump_write` writes a World as text, one line a field (`walkers.items[2].state
    = WALKER3_CHASE`, floats printed so they read back to the same bits, enums by name) and as flat JSON (`{"tick": T, "type":
    "World", "fields": {"path": value}}`), of the whole World or of one part or slot; `dump_diff` lists what differs between two
    dumps. `dump_hash` is the fingerprint: FNV-1a, field by field, over the live values and the set-up parts, never free
    slots, caches, padding or pointers.
  - **One print** (`core/players.h`): `players_print`, the print every tool uses (tapes, `--replay`, playtests, the headless
    runs), folds `dump_hash` when the game names `GAME_WORLD_DESC`, so a print covers every described field of the World, not
    only what the inputs and events reached.
  - **Why** (`core/why.h`): a ring of 1024 notes held outside the World (a World never reads one, so a run with notes has the
    same print), idle when nothing is attached. A note holds the tick, how often the same decision repeated, the rule, who,
    the choice, the reason and three numbers. The walkers note every change of mind (`walker3_mind_rule`, reasons in
    `Walker3Why`) and every way not found (`walker3_path_rule`, `Walker3PathChoice`, `Walker3PathWhy`); `nav3d_why_unreached`
    notes its answer under `nav3d_why_rule`.
  - **Commands** (`core/world_open.h`, chosen with the playtest commands by one place, `startup_parse_args`, which answers the
    new `STARTUP_WORLD_OPEN`): `./<game> --dump DIR --at T1,T2 [--ticks N --seed S --part P --all]` runs headless, writes
    `DIR/world-T.txt`, `.json` and `why-T.txt` for each tick and prints `PRINT <hash> after N ticks, seed S`; `--why RULE WHO
    TICK` prints the note that explains a decision; `--diff A B` compares two dumps (exit 0 the same, 1 different);
    `--ticks N` prints the print only; `--playtest ... --dumps` writes each run's World and decisions at the tick it ended into
    `DIR/<run>-end/` (`PlaytestSpec.dump`, `world_open_write`). In a run in a window of a Debug build (or with
    `-DPERDIA_MEDIA=ON`), `PERDIA_DUMP=DIR PERDIA_DUMP_AT=T1,T2` (and `PERDIA_DUMP_PART`, `PERDIA_DUMP_ALL`) write the same
    files. Exit codes: 0 done, 1 a diff that differs, 2 a word not understood, 3 a file not written or read, 4 the game
    describes no World. One help text lists the playtest and the world commands.
  - **The hook**: the optional `GAME_WORLD_DESC` in `game/game_info.h`. A game without it builds as before; its dumps say it
    describes no World (exit 4) and its print is unchanged. The labs and the starter do not describe a World.
  - **The lab:** WORLD OPEN (group `world`): five walkers hunt a marker; the dump of the chosen walker and the last decisions
    are drawn as they change. New tests: `halls.describe`, `<game>.world_open` (a game's own), `engine.describe_names`.
- **Changed:** `players_print` of a game that names `GAME_WORLD_DESC` folds every live field, so halls' prints differ from
  0.168's (nothing stores one but a tape). A tape's head gains a `world` line, a key of the World's description (0 for a
  game that describes none), and `tape_fits` refuses a tape whose key differs, with the reason and exit code 4 from
  `--replay`: a print that folds other fields cannot be compared. Tapes recorded with 0.168 are refused by a game that
  describes its World. `world_open_asked` is gone: `startup_parse_args` is the one place that chooses a headless tool.
  `walker3_set_state` (internal) takes the pool, the slot and a reason.
- **Cost:** a Debug build (ASan, `-O0`) pays about 0.17 ms a tick for the print in halls; a 1200-tick headless halls run takes
  0.54 s.
- **Limits and doubts:** the ring is written to a file only at the dump ticks, so `--why` about an old tick can miss a note
  that was written over (it says so; 1024 notes held a whole 1200-tick halls run). There is no key in a Debug build to dump
  the World (every function key is taken). A playtest's report does not name the dump folder yet. The first tick's notes are
  not kept in a window run's dump. `Link3Set` bit sets dump as decimal words. Finding the first tick where a part changes is done
  by bisection (two headless runs and a diff of the dumps at chosen ticks).
- **Migration:** nothing to do. A game may describe its World (`core/describe.h`) and name it as `GAME_WORLD_DESC` in
  `game/game_info.h` to get dumps (`--dump`, `PERDIA_DUMP`) and a fingerprint of every field; a game that held a stored
  fingerprint of a described World records it again. A tape recorded before a game described its World, or before its
  description changed, is refused: record it again.

## 0.168 (2026-12-19): agents that play

- **May:** PLAN.md's A1. A tape is a file, a game's runs can be recorded and replayed in the window, and a game can offer
  playtests that an agent runs without a window.
  - **Tape files** (`input/tape_file.h`): `tape_write` and `tape_load` keep an `InputTape` as a file with a readable text head
    (game id and version, engine version, players, tick rate, the tick's shape, a key of every tuning number, the setup, the
    playtest's level, goal and agent, ticks, the fingerprint, whether the run was faithful and why not) and a compact binary
    body (the same bytes on every machine). `tape_fits` refuses a tape that does not fit the program and says why: another
    game, another game or engine version, another tick rate, another tick shape, another tuning, a player count the game does
    not have. On purpose: any version or tuning change makes older tapes unplayable, rather than replaying them wrongly.
  - **In the window** (`core/app_tape.h`): `PERDIA_TAPE=<file>` records every run played (the last run is in the file);
    `PERDIA_REPLAY=<file>` opens straight into a tape's run, every player played by the tape, and prints at its end whether it
    ended in the same World. A refused tape prints its reason and the program ends with exit code 4. A run is marked
    unfaithful in the head when a dev cheat, a change of game speed or a reload of the tuning happened while it was recorded.
  - **Playtests** (`core/playtest.h`): a game offers levels, goals (predicates on the World) and agents through the optional
    `GAME_PLAYTEST` hook in `game/game_info.h`. `./<game> --playtest [--level L --goal G --agent A --seeds N --seed S
    --seconds T --out DIR --list]` runs N seeds headless and writes a text report and a JSON report and a tape per run, and
    a `summary.txt`; `./<game> --replay <tape>` plays a tape headless and compares its fingerprint, and prints a playtest's
    report again. Exit codes: 0 done (a replay: the same World), 1 a replay that ended in another World, 2 usage, 3 files
    could not be read or written, 4 a tape refused. A report holds the goals met and when, deaths and their cause, damage
    taken and given, shots and hits, kills, pickups, the route, a track, where the player got stuck and why, the fingerprint
    and the tape. The engine's own agents are "random" and "idle" (and "bot", `players_bot`). A game without the hook says so
    to `--playtest`; the starter has none.
  - **The seeker** (`systems/seeker3d.h`): a first-person agent that walks a map of its own to a goal the game names and
    shoots what the game says; it reads a narrow `Seeker3Sees` the game fills, not the World. halls offers it with the
    goals exit, key, clear and survive on the levels halls and courtyard (`halls/game/playtest.c`), and the PLAYTEST lab
    (group `controls`) shows one crossing two rooms, with the report beside it.
- **Speed (headless, one core, Release, halls, five seeds each):** exit with the seeker 20 381 ticks a second (340 times real
  time), clear 6 346 (106 times), survive 76 557 (1 276 times); a random agent 60 227, an idle one 99 527. A Debug build
  (ASan and UBSan) runs 1 763 to 2 793 ticks a second on exit.
- **Limits and doubts:** halls hardly varies by seed (the seed reaches only the walkers' random numbers and the seeker draws
  none), so several seeds mostly confirm determinism. "Hits" is an approximation (ticks with a shot in which the foes' health
  fell). A tape cannot see what `GAME_READ_STATS`, `GAME_FRAME_INPUT` or `GAME_DEV_KEYS` change outside the `Input` (halls
  uses none). The campaign harness (a sequence of levels in one run) is not built.
- **Migration:** none needed: `GAME_PLAYTEST` is optional, and a game without it records and replays tapes as before. To
  offer playtests, copy `halls/game/playtest.c` and add the hook to `game/game_info.h`.

## 0.167 (2026-12-19): morph targets on models

- **May:** glTF morph targets, read, written, animated and drawn (PLAN.md M7, its last part). The reader
  (`systems/gltf_read.h`) takes position and normal deltas for each target of a mesh (sparse accessors too), the target
  names (`gltf_model_target` finds one by name) and the default weights, and reads "weights" channels into clips. The writer
  (`GltfDesc.targets`, `target_name`, `target_weight`, `target_delta`, and `GLTF_TARGET_WEIGHTS` channels) writes them. A
  `GltfPose` carries the weights (`weights`, `weight_count`, `weights_set`); clips sample them, crossfades and blends mix
  them, and override and additive layers carry the weights a layer sets. `GltfAnim` gains weights the game drives
  (`gltf_anim_rig_morph` gives a slot by target name, `GltfAnim.morph[]` holds its weight, goal and fade), added after the
  layers. The lit pass draws a morphed textured model, still or skinned, in the main and the shadow pass
  (`render3d/depth3d_model_morph.h`: `depth3_model_morph_put`, `depth3_model_draw_morphed`); `depth3_model_vertex_morphed`
  does the same sum on the CPU for passes that collect vertices. A new sample, `gltf_sample_face` (`face.glb` beside the
  labs), and a lab, MORPH (group `lit`): a head that talks (a weights clip) and nods (a rotation clip), blinks on ALT and
  swells a wound on FIRE, the GPU's head beside the CPU's.
- **Changed:** `depth3_gltf_draw` draws a file's non-zero default weights morphed (before: as made); "weights" channels are
  read into clips (before: counted in `skipped_channels`).
- **Limits and costs:** up to 64 targets a model, all active at once. A target costs 24 bytes a vertex on the GPU (one
  storage buffer bound whole, so a very large face can exceed what a device binds as one buffer) and the same again on the
  CPU. A second mesh's targets are not read and are counted in `skipped_targets`. Tangents are not morphed. A layer's mask
  does not reach weights. The GPU and CPU paths are compared by eye in the lab; no check reads the GPU's vertices back.
  `GltfPose` is about 5.4 KB (was 5 KB) and `GltfAnim` about 500 bytes.
- **Migration:** `depth3_gltf_draw_posed(d, g, in, pose)` becomes `depth3_gltf_draw_posed(d, g, in, pose, weights)`: pass a
  `GltfPose`'s `weights`, or NULL for the model as made. Code that builds a `GltfModelChannel` by position adds its `width`
  (0, or 3 or 4, for a joint's channel).

## 0.166 (2026-12-19): rigid bodies

- **May:** rigid bodies (`physics/rigid3d.h`, PLAN.md M8). Boxes, balls, pills and convex hulls (made from a `Brush3`) that fall,
  tumble, stack and sleep. A body is static (never moves), kinematic (moves as the game says, pushes what it meets) or dynamic
  (moved by the solver). Contacts have friction, bounce and rolling resistance, kept from step to step so a stack starts each
  step nearly solved; touching bodies form islands, and an island that has been still for 0.5 s sleeps and wakes as a whole when
  something awake touches it. Joints: ball, hinge (with a limit and a motor), distance (a rod, or a rope that only pulls) and
  fixed. `rigid3_add_brush` makes a level's brushes static bodies; `rigid3_trace_box` lets the walking body (`physics/pmove3d.h`)
  trace the bodies, and the player is also a kinematic box in the rigid world, so it pushes crates (with a push limit) and
  stands on them. `rigid3_raycast` and `rigid3_apply_impulse` give shots; `rigid3_pose` gives a body's place and facing between
  two steps for drawing. Everything is in one block the caller declares with `RIGID3_STORE(bodies, hulls, joints, manifolds)`,
  with no pointers and no padding: a `memcpy` of the block is a save and `memcmp` compares two worlds. A lab, RIGID BODIES
  (group `world`): a stack of ten boxes, a heap poured from a spout, a door on a hinge, a chain, a thrown ball and a blast.
- **Same every run:** two worlds with the same bytes stepped with the same calls have the same bytes after, on every run of a
  build, and between builds and machines with IEEE 754 single precision, no fast-math and `-ffp-contract=off` (the step uses only
  `+ - * /` and `sqrt`, fixed orders, no threads; its own `rigid3_atan2`). Hulls and turns made with the maths library at
  set-up (`brush3_prism` corners, `quat_from_axis_angle`) are not covered: once made, the step is the same. A test records a
  fingerprint of a busy scene after 480 steps.
- **Measured** (Release, on a shared machine; boxes of 0.5 m dropped in five layers): 100 boxes 0.45 ms a step while falling and
  about 0.01 ms once all sleep; 500 boxes 3.3 ms falling, 0.11 ms asleep; 1000 boxes 8 to 10 ms falling.
- **Left out:** no gyroscopic term (a body spinning about a non-principal axis does not keep its angular momentum exactly); no
  continuous collision past a speculative margin capped at 2 m a step (a body faster than about 120 m/s can pass a thin wall; the
  speed limit is 100 m/s); the player's weight is not applied to what it stands on (a plank does not tip under it); a body
  driven into the player (or a heavy one landing on it, past the push limit) overlaps the player's box until the player walks
  out; doors (`systems/doors3d.h`) are not kinematic bodies, a game adds one per door and moves it with
  `rigid3_move_kinematic`; pills in the walking body's traces count as their box; a hull is at most 32 corners and 24 faces.
  The solver runs on the CPU on purpose: bit-identical results on every machine need a fixed order of floating-point work,
  which a GPU does not give.
- **Migration:** none; nothing existing changed.

## 0.165 (2026-12-19): one mixer core, streamed music for games and hosts

- **May:** music for a host. `host_audio_music_play`, `_stop`, `_pause`, `_playing` and `_paused` (`audio/host_audio.h`) play a
  track under the voice and the sounds. A track is an Ogg Vorbis file streamed as it plays (any sample rate, mono or stereo,
  with an optional second file as a layer), samples in memory, or a generator (`audio/music_synth.h`: a loop of notes made as
  it plays, no file). Loop points are in the source's own frames and repeat sample-exactly. A change of track is an
  equal-power crossfade of a length the caller gives (at least 12 ms); pause and resume fade over 12 ms and continue from the
  same frame; the music is ducked while the voice speaks. `HostSettings.volume_music` (default 60, kept in the settings file;
  an older file reads with the default) and the sound page's MUSIC VOLUME slider set its level.
- **One core:** `audio/mixer.h` (with `mixer_voices.c`, `mixer_music.c`, `music_file.c`, `music_synth.c`) is the mixer under a
  game's sound (`audio/audio.h`) and a host's (`audio/host_audio.h`); the two fronts keep only their own data (a game's sound
  sets, music list and placed voices; a host's sound copies and narration switch). The game's mix, the host's mix and the
  duplicated voice pool are gone. Three music decks, 24 sound voices, four volumes (master, sounds, voice, music), the duck,
  live sources and the reverb are the core's, for both. A game's sound output is unchanged sample for sample.
- **Behaviour:** a game's music is streamed (no whole-track decoding, no loader thread, no 48 kHz limit), and a change of track
  is a 0.75 s crossfade (`AUDIO_MUSIC_CROSSFADE`) instead of a cut to the start of the new one. The calm layer is the core's
  layer. A music file that is not there is looked for once and the old track plays on. A host's sound pool is 24 voices (was
  16), and a host plays at most 3 copies of one sound started within 50 ms, as a game always did; a fourth is refused.
- **Limits:** only Ogg Vorbis files; three decks (a fourth `play` cuts the quietest); a ring of 0.34 s per open file, four files
  open at once (1 MB per mixer). The mix allocates nothing. The tests show the same calls give the same samples through either
  front on one machine and build; the same samples across machines are not proven (a flat sound's pan uses `SDL_sinf` and
  `SDL_cosf`, and a file at another rate goes through SDL's converter).
- The MUSIC lab (group `sound`): two generated tracks that crossfade, pause and duck under the voice, with every channel's level
  drawn in decibels. `tests/test_mixer.c` tests the core, including its threads (clean under ThreadSanitizer).
- Removed: `audio/music.h`, `audio/music_stream.h` (`MusicId` is in `audio/music_list.h`), `audio/audio_internal.h`,
  `HostAudioLiveFn`, `HostAudioPlaying`, `app_music_wanted`, `App.music_stream`.
- **Migration:**
  - `host_audio_set_volumes` takes a fifth argument, the music volume: `host_audio_set_volumes(a, master, voice, sounds, music)`.
  - A host's `HostAudio` fields moved into `HostAudio.mix` (a `Mixer`): `h->audio.voice` is `h->audio.mix.voice`, `.stream` is
    `.mix.stream`, `.master`, `.voice_volume` and `.sounds_volume` are `.mix.*`; `HostAudioLiveFn` is `MixerLiveFn`;
    `HOST_AUDIO_MAX_PLAYING` and `_MAX_LIVE` are `MIXER_MAX_VOICES` and `MIXER_MAX_LIVE` (24 and 4).
  - A game's `AudioVoice` is `MixerVoice` in `app->audio.mix.voices` (the `sound` pointer is `samples`); `AUDIO_MAX_VOICES`,
    `AUDIO_SAME_START` and `AUDIO_SAME_WINDOW` are `MIXER_*`; `audio_mix` is `mixer_mix(&a->mix, ...)`; `audio_init_offline`
    is new for tests; `audio_update(&app->audio)` runs once a frame (the App does it). `audio_load_music`, `audio_load_music_calm`,
    `audio_music_loaded`, `audio_adopt_music` and `audio_drop_music` are removed: nothing is loaded ahead.
  - `GAME_MUSIC_WANTED` still chooses the track, but only its first entry is used.
  - A game's music files may be any sample rate (they had to be 48 kHz).
  - No change for halls, the starter or the host starter's code.

## 0.164 (2026-12-19): a lit scene's own exposure

- **May:** `Depth3Scene.lens` (`render3d/depth3d_lens.h`): how bright the lit 3D picture is meant to be seen, set in the scene as
  the fog and the sun are. A dark hall and a yard in the noon sun differ by ten stops or more, and one exposure for the whole
  program suits only one of them.
  - **Set:** an exposure in stops (the picture times 2^EV). It costs nothing: it rides on the tint of the sprite that hands the
    lit picture to the 2D batch.
  - **Metered:** `depth3_lens_auto(tick)` fills a lens that measures the lit picture on the GPU (a histogram of its brightness,
    averaged between the 40th and 95th percentiles so a spark, a bulb or the sun's disc does not swing it), brings it to middle
    grey within `ev_min` and `ev_max`, with `ev` added as a compensation, and adapts over the game's fixed ticks (0.35 s towards
    light, 1.5 s towards dark; `tick` is the count of ticks the game has run), so a recorded run repeats and a frame drawn twice in
    one tick changes nothing. It adds two small compute steps and one full-screen triangle, in that mode only. Its GPU time has not
    been measured.
  - **Only the 3D picture is exposed:** anything 2D drawn afterwards, in the scene layer or the interface's, keeps its colours.
  - A zeroed lens (what `depth3_scene_default` sets) leaves every picture as before: no default changed.
- The glow (bloom) and the tone map stay the renderer's, for the whole program as before (`PostLook`), and see the exposed
  picture, so a lamp in a dark room, seen by an eye adapted to it, glows. A scene's own glow is not built: keeping it to the 3D
  picture alone needs a second blur chain of the lit picture.
- `Depth3BlackHole`, its types and `depth3_black_hole_default` moved from `render3d/depth3d.h` to
  `render3d/blackhole3d.h`, which `depth3d.h` includes (it is now 768 lines, under the 800 limit). No migration: a game that
  includes `depth3d.h` needs no change.
- The EXPOSURE lab (group `lit`): the room, the yard and the walk between them; FIRE turns adapting off and on, ALT walks out or
  back in. Its self-check runs with the group. `tests/test_depth3d_lens.c` tests the adaptation's clock and sums, the shader's sums and
  that 2D keeps its colours. Not there: a check of the GPU's meter against the C sums by read-back.

## 0.163 (2026-12-19): animation layers, IK and root motion

- **Must:** `mech3_ik2` and `Mech3Leg` are gone: call `ik2_solve(...)` from `systems/ik2.h` (included by `render3d/mech3d.h`),
  which returns an `Ik2` whose fields are `.middle` (was `.knee`), `.end` (was `.foot`) and `.reached`. It is the same
  solver, moved to the core part so a glTF rig and a machine share it.
- **May:** animation beyond clips over a glTF pose (`systems/gltf_anim.h`, with `gltf_layers.h`, `gltf_ik.h` and `ik2.h`): pure
  CPU code on a `GltfPose`, so what a World reads (root motion, where a hand is) is the same on every machine. The lit pass
  is unchanged: `depth3_gltf_put_pose` takes the result as before.
  - **Layers:** up to four, each a clip, or two clips mixed by a parameter, driven by one normalised phase (0 to 1) so a walk
    and a run stay in step for any mix. A layer overrides (a slerp per joint by weight times mask) or is additive (relative
    to the layer's own first key). Weights fade towards a goal at 1/fade a second. A mask is a weight per joint, built from a
    branch (a joint and all below it) by name, so it survives a re-export that renumbers joints; `gltf_anim_rig_mask_add`
    adds and feathers more branches.
  - **Two-bone IK** for feet and hands with a pole and a weight (`keep_end` keeps the end's world turn, for level feet), and
    **aiming**: one joint's own axis at a point, with an angle limit and a weight. Aims are applied first, then the limbs, so
    hands can go on a weapon placed on the aimed spine.
  - **Root motion** per fixed tick: the root joint's travel along x and z is taken out of every sampled clip, and
    `gltf_anim_step` returns each tick's travel, so the ticks of a loop sum to the clip's travel exactly (60 ticks of one walk
    give 1.2000 m to 1e-4). Translation only, no yaw; additive layers carry none.
  - **Two structs:** `GltfAnimRig` (set up once from joint names, read-only after) and `GltfAnim` (a small copyable value for
    the World: layers and goals). `gltf_anim_lerp` blends two World states for drawing. The scratch (`GltfAnimWork`, about
    23 KB) is the caller's; nothing is allocated.
  - `gltf_quat_mul`, `gltf_quat_slerp` and the other quaternion helpers are public in `systems/gltf_pose.h`.
- **May:** a third glTF sample written from code, a walking figure of 16 joints and 15 boxes with clips walk, run and aim
  (`gltf_sample_figure`, `labs/models/figure.glb`).
- The ANIMATION lab (group `lit`): the figure goes round a ring over steps; FIRE walks or runs (and anything between), ALT
  raises the weapon, which the upper body aims at an orb with the hands on it. Its self-check runs with the group.
- Measured: a planted foot slides 0.6 mm over a stance in the walk, 2.1 mm in the run, 3.6 mm in the two mixed half and half,
  and 7.3 mm while the mix rises at 0.6 a second (angles are blended, not reach). In the lab, over 10 s of the bot, a planted
  foot stands at most 4 mm off its ground across the steps.
- Limits: four layers, four masks, four limb chains and two aims (tuned for a person, not derived); a limb is assumed to have
  one scale along it; `keep_end` at a part weight is approximate (the end's world turn drifts while its weight fades, and is
  exact at 0 and 1); the run is the walk's steps scaled, with no flight phase; an aim pivots at its joint, so a weapon offset
  from it is aimed approximately. Not there: morph targets (the rest of PLAN.md M7).

## 0.162 (2026-12-19): players and the `Agent` interface

- **Must:** `world_update` takes the players' count: `void world_update(World *w, const Input *in, int players, float dt)`,
  where `in` points at `players` Inputs (`in[0]` is player 0's: a one-player game changes only the signature);
  `demo_bot_input` takes the player it plays: `void demo_bot_input(const World *w, int player, Input *in, Uint64 tick)`.
  A test that called `world_update(w, in, dt)` passes 1 before `dt`. halls, labs and the starter are changed.
- **May:** `GAME_PLAYERS` (`game/game_info.h`, optional, default 1): how many players the game has. A game with more than
  one defines it.
- **May:** `input/agent.h`: one `Agent` interface for whatever gives a player's input each tick. The person (`agent_devices`),
  a tape (`agent_tape`, a replay of recorded ticks) and the bot (`demo_bot_input`) are three agents of it, and the World
  cannot tell them apart: `agent_act` cuts every agent's output down to `InputTick`, the plain record of one tick's input
  (`input_tick_take`, `input_tick_give`), so the Input a World sees holds no latches, pending motion or gamepad pointers.
  An agent declares what it reads of the World (`AgentView`, `AgentSees`); a goal-driven agent is a scripted `Agent` with
  its state in `self`.
- **May:** `core/players.h`: `Players` (the count, the tick, each player's agent and Input, the run's tape), started with
  `players_start`, seated with `players_seat` and asked once a World tick by `players_tick`. The engine's own agents are
  `players_person`, `players_bot` and `players_tape`. The play screen and the attract mode both run `world_update` through
  `players_tick`; `app_start_setup` seats the person as player 0 and `app_start_demo` seats the bot as every player.
- **May:** tapes in memory (`InputTape`: a buffer of `InputTick`s, the players' count per tick) that record a run and replay
  it. A run's fingerprint (`players_print`) is built field by field, not from the World's bytes (struct padding made two equal
  Worlds differ): each player's tick, then the World's phase, its time and every event. `players_play` runs one headless run
  with the agents seated and returns its print.
- Autofire is part of the person's input, so a recorded run holds the autofire presses and plays back without the setting.
  At the dev speed cheat it is applied once per World tick (Debug only).
- The AGENTS lab (group `controls`) has two players in one world, the first played by the person, a script or a tape and
  the second by a script of its own; ALT replays the take and compares the two runs' prints. The engine test `players`
  (per game: `halls.players`, `labs.players`, `starter_game.players`) checks the agents, the tapes and the print.
- Not there yet: tapes have no file format and no environment variable (`PERDIA_RECORD`, `PERDIA_REPLAY`); the campaign
  harness (a list of runs with their reports); second local devices (the person is seated as player 0 only, and a seat
  nobody takes holds nothing). A tape replays faithfully only a run without dev cheats and at one game speed.
- **Migration:** `world_update` gains the players' count: `void world_update(World *w, const Input *in, int players, float dt)`,
  where `in` points at `players` Inputs (`in[0]` is player 0's: a one-player game changes only the signature);
  `demo_bot_input` gains the player it plays: `void demo_bot_input(const World *w, int player, Input *in, Uint64 tick)`; a
  test that called `world_update(w, in, dt)` passes 1 before `dt`. A game with more than one player defines `GAME_PLAYERS` in
  `game/game_info.h`. `DemoScreen.input` and `DemoScreen.ticks` are gone: code that read the attract-mode bot's Input or
  clock reads `App.players.input[0]` and `App.players.tick`.

## 0.161 (2026-12-19): GPU particles in the lit pass

- **May:** `render3d/depth3d_particles.h`: particles made, moved and collided by a compute shader and drawn in the lit pass's
  blended sub-pass. The CPU sends emitters only: `depth3_particles_clock` once a frame (the game's tick count and the
  frame's `alpha`), then `depth3_particles_burst` (`count` particles at a place at a tick, made once whatever the frame
  rate) and `depth3_particles_stream` (`rate` a second while it is given). Each takes a `Depth3ParticleKind` (life, size and
  colour over life, gravity, drag, wind, bounce, friction, die on a hit, lit alpha or added) and a `Depth3ParticleEmit`
  (place, direction, speed, tint, seed). A game that never clocks or emits pays nothing.
- **May:** a particle is stopped or bounced by what the picture shows: after each step it is looked up in the frame's opaque
  depth, and a step that went from in front of the solid to behind it is a hit. It is drawn as a blended quad by the quads'
  own pipeline, so it is lit by the sun, its shadow, the ambient light and (alpha kinds) the lamps, fogged, soft against
  solids and, if added, feeds the bloom. Particles are drawn after the point sets and before the sorted quads and volumes,
  oldest first, unsorted.
- **May:** ready-made calls for the common cases: `depth3_particles_smoke`, `_sparks`, `_dust`, `_blood`, `_muzzle` (and
  `depth3_particles_preset` for the kinds behind them); `depth3_particles_stats`, `depth3_particles_clear`, and
  `depth3_particles_check`, which holds the GPU's step to the C sums (the same sums the headless test uses). The PARTICLES
  lab (group `lit`) shows smoke, grinder sparks that bounce, a muzzle flash and a burst, with a self-check.
- Limits worth knowing: one ring of 65,536 particles (about 9.6 MB of GPU memory, made at the first frame with a particle
  in flight; the oldest are written over when more are alive, counted as `cut`); at most 12 ticks stepped a frame; 64 kinds;
  collision reads the frame's camera, so what the eye cannot see cannot be hit and all of a frame's ticks hit one picture;
  particles cast no shadow; a frame whose blended pass does not run (shadow map refused) loses its new particles; the
  count of particles in flight is an upper bound.
- halls draws its shots with the particles: a muzzle burst, sparks and dust where a shot lands on a surface, blood where it
  lands on a walker. Its World keeps a tick count and a short ring of shot landings, used only for drawing.
- Migration: none; a new optional feature. A collecting pass now makes the particles' plan in `depth3_end`, so headless
  stats match what a GPU pass would make.

## 0.160 (2026-12-19): levels that respond: links, switches, lifts, lamps that live, areas

- **Must:** a level-text `link` record is the engine's: name it with `LINKS3_LEVEL_RECORD("link", id)` in the record
  list and write its lines as `link <source> <event> <target> <act> [repeat|toggles] [delay s] [every s] [wait s] [count n]
  [value n] [name word]` (`systems/links3d_level.h`; `link lever used gate toggle toggles delay 0.5`; once unless said). `Doors3` grew (`Door3.held`),
  so a save that holds it answers `SNAP_MISMATCH` to a file written before.
- **May:** `systems/links3d.h`: a fixed table of links, stepped in the tick. A source (a switch used, an area entered
  or left, a door opened, walkers killed, a pickup taken, a lift arrived, the level's start, a timer, a game's own
  signal with `links3_signal`) drives a target (a door opens, closes, locks; a lift goes; a lamp turns on, off or
  changes; a switch; walkers wake; another link; a game's own target, which reaches the game as an event), once,
  repeating or toggling, after a delay. A link fires at most once a tick, so a cycle ends. The table is plain values:
  `snap_set_add` saves it whole.
- **May:** `systems/switches3d.h` (a lever used with the USE action, drawn by `render3d/props3d_controls.h`),
  `systems/lifts3d.h` (a platform on a `Mover3` with up to 4 stops, called, ridden or looping, that carries bodies and
  reverses or crushes on a blocker; its stops are in the walking map from the start and barred while it is away:
  `lifts3_floors`, `lifts3_relink`), `systems/lamps3d.h` (lamps with a state and a pattern, steady, flicker, pulse,
  strobe or fading, from the tick count and a seed, fed to the lit pass with `lamps3_feed`) and `systems/areas3d.h`
  (boxes that report who entered and left).
- **May:** `doors3_set_hold(ds, k, DOOR3_HELD_OPEN | DOOR3_HELD_SHUT | DOOR3_FREE)` holds a door whatever its key; a
  door held shut is a wall to the walking map, mended with `doors3_relink`.
- halls reads its lights, a switch, a lift, an area and their links from `halls/data/halls.level`: a closet behind a
  switched door, store lights that come on when the room is entered, a lift to a lookout. The LINKS lab has every
  source and target kind.
- Migration: move a level's `link` lines to the form above and drop the game's own code that acted on them.

## 0.159 (2026-12-19): sound at a point in the world

- **Must:** `GameEvent.x` is gone. An event says where it happened with `place` (`core/events.h`): a sound on the screen
  sets `.place = EVENT_PLACE_SCREEN, .screen_x = x`, one in the world `.place = EVENT_PLACE_WORLD, .at = point`. An
  event that names no place is heard centred (a zero `x` used to mean the screen's left edge).
- **May:** the hook `GAME_AUDIO_SCENE(world, &scene)` in `game/game_info.h` hands the mixer, once a tick, the listener
  (position, forward, up, near and far distances; from the camera), an occluder and the level's reverb zones
  (`AudioScene`, `audio/audio3d.h`). Sounds at world points are then faded with distance (1/d, reaching silence at the
  far distance), panned at constant power from their bearing (a sound behind is a little quieter and duller), muffled
  when the occluder says a wall is between (a low-pass and a level drop, glided so nothing clicks), and sent to the
  room's reverb, whose zones crossfade as the listener moves. Playing sounds follow the listener as it turns. Without
  the hook, or when it returns false, world sounds play centred.
- **May:** looping and long sounds at a point have handles (`audio_move`, `audio_stop`, `audio_playing`); the maths is
  on its own in `audio/sound3d.h`, the reverb in `audio/reverb.h`. A host's mixer does not place sounds yet.
- halls and the starter name the hook; halls' shots, walkers, doors, pickups and blasts are heard where they are, and
  the player's own news centred. The SOUND 3D lab shows emitters round the listener, a wall and a reverb zone.
- Migration: replace each `.x = x` in a `GameEvent` as the Must line says. `GameEvent` grew, so a replay fingerprint
  that hashes a World's bytes changes.

## 0.158 (2026-12-19): pictures checked against approved ones

- **May:** a game's `game.cmake` sets `PERDIA_GAME_PICTURES` (a views file, one view a line: `<name> <seconds>
  [VARIABLE=value ...] [masked_rows=...]`) and `PERDIA_GAME_APPROVED` (the folder of its approved pictures, default
  `approved`) to get the test `<id>.pictures` (labels slow and pictures): each view is rendered as a steady snapshot run
  at 960 x 540, reduced to 192 x 108 and compared with `<approved>/<GPU backend>/<view>.png`, tile by tile on a 16 x 9
  grid, by structure, light and colour under a tolerance (`core/picture_check.h`). A failure names the worst tiles and
  writes a difference picture (approved, fresh with the changed tiles outlined, difference). Approving is a deliberate
  step, `PERDIA_APPROVE=<view>|all ctest -R pictures`, and never follows from a failure. A backend with no approved set
  is skipped; a missing picture in a set that exists fails.
- **May:** `PERDIA_SNAP_STEADY=1` takes a snapshot run's stills on the game clock (each frame `1/PERDIA_SNAP_FPS` s,
  `PERDIA_SNAP_AT` in game seconds), so the same run saves the same frames on any machine (`core/snap.h`).
- **May:** `core/png_read.h` reads back the PNG files `core/png_write.h` makes.
- The engine's own set is five labs' views and one of halls, in `tests/approved/`.
- Migration: none.

## 0.157 (2026-12-19): a figure's proportions, an armour pickup, a ranged walker that claws, turned lettering

- **May:** `Props3Humanoid.build` (`Props3Proportions`: `upper_arm`, `forearm`, `thigh`, `shin`, `torso`, `head`,
  `arm_width`, `leg_width`, `torso_width`, `shoulders`, `hips`; 0 or 1 is the standard figure) draws a lanky or a squat
  figure from the same rig. The limbs' frames follow, and longer legs lift the hips so the feet stay on the ground.
- **May:** `props3_armour` and `props3_armour_default` (`Props3Armour`) beside `props3_health` and `props3_ammo`.
- **May:** a ranged walker kind (`fire_range` above 0) with `Walker3Config.claw_reach` and `claw_damage` closes on a
  target that near and strikes it (`WALKER3_EV_HIT`) in place of firing, does not step back (`keep_distance`) while it
  is there, and fires beyond; it leaves the claw only past 1.2 times `claw_reach`. Both attacks share the attack clock.
  0 is no claw, as before.
- **May:** `FontStyle.rotation` (radians, positive clockwise on the screen) turns a whole string about its anchor, its
  lean and shadow with it; `font_styled_width` is of the unturned string.
- `PERDIA_SAVE_DIR` is read as a home folder: the save goes in `<dir>/<org>/<app>/`. The comment in `core/app.h` and the
  guide say so.
- Migration: none (new fields; zero is the behaviour before).

## 0.156 (2026-12-19): budgets as tests

- **May:** `PERDIA_BUDGET=<ticks>` beside the variables that pick a scene (`PERDIA_SCENE`, `PERDIA_LAB`, a game's own
  views) plays that scene hidden and unattended on a fixed clock (one tick a frame) and prints one `BUDGET <part> <value>`
  line for each of its draw runs, vertices, lit-pass instances, vertices and lights, heap allocations, GPU memory in
  total and by owner, and its times (`core/budget.h`). `tools/budgets.cfg` holds the limits of each named scene and
  `tools/budget.py check` compares: a test for each scene (`ctest -R budget`) fails naming the part that grew, as
  `scene part measured limit`. Counts and bytes are judged everywhere; times only on the machine the file names
  (`PERDIA_BUDGET_MACHINE`, the tests labelled slow). `tools/budget.py record <build>` writes new limits with the file's
  headroom, and is never run by a test. The scenes exist in a Debug or `PERDIA_MEDIA` build. docs/guide/08-testing.md,
  "Budgets".
- Migration: none.

## 0.155 (2026-12-18): a game's own sounds on its front screens

- **May:** the optional hook `GAME_SCREEN_TICK(int screen, float time, float dt, struct ScreenSounds *sounds)` is called
  once a tick while a menu screen is up (never in play or the demo); it asks for sounds with
  `screen_sounds_add(sounds, id, volume, pan)` (at most `SCREEN_SOUNDS_MAX` a tick), which the engine plays at the
  settings' volume: a title's ambient stingers, a heartbeat in step with a drawn pulse. `time` is the draw hooks' clock
  (`app->ui_time`), so sound and picture keep step. On leaving a screen no new sound starts; one playing finishes.
  `app_screen_tick_hook_set`. Tests on the title: one call a tick, rising time, the sound reaching the mixer.
- Migration: none.

## 0.154 (2026-12-18): a screen's menu rows in a game's own style

- **May:** a MENU part's `look` (`MenuLook`: `chosen`, `item`, `marker`; zero is the theme's) restyles one screen's menu;
  `MENU_MARKER_NONE` and `UI_SELECT_NONE` draw no marker.
- **May:** `screen_menu_rows(rows, max)` gives, while a screen is drawn, each row's band, label place, words and `chosen`
  flag (0 otherwise), so a game's `GAME_SCREEN_DRAW` part can draw behind the chosen row; `screen_layout_rows` does the
  same for a layout in hand.
- **May:** the optional hook `GAME_SCREEN_ROW_DRAW(r, art, screen, const MenuRow *row, time)`: true when the game drew
  the row's words itself, false to leave them to the engine; hit-testing, input and sounds stay the engine's.
  `menu_draw_with`; lab `MENU ROWS`.
- The controls and achievements screens draw their own rows and are not reached by `look` or the hook.
- Migration: none.

## 0.153 (2026-12-18): walkers forget stale map nodes

- A walker's stored node numbers (its node, its goal, its wander node and next step) at or above the map's `node_count`,
  or negative, are treated as no node, so a map rebuilt smaller or a snapshot restored onto a smaller map cannot be read
  past its arrays; the walker finds its node again from where it stands. No change while the numbers are valid. Test
  `test_stale_nodes_after_rebuild` (under ASan).
- Migration: none.

## 0.152 (2026-12-18): snapshots by live size; the walking map's search state on its own

- **May:** `snap_set_add_live(set, name, data, size, live)` encodes only a block's front `live` bytes and the bound counts
  only those; decoding writes them and zeroes the rest; the layout is still checked by `size`. A pool saved up to its
  slots in use needs a buffer of its live size, not its whole size. Snapshot format 2.
- **May:** the walking map's search state is `Nav3d.search`, one row per node, saved, reset or copied alone:
  `nav3d_search_add`, `nav3d_search_restored` (checks the map's key and every number, and empties the state if they do
  not match), `nav3d_search_reset`, `nav3d_search_copy`, `nav3d_map_key`; `nav3d_build_map` and `nav3d_build_map_begin`
  build the map without touching the search state (`nav3d_build` empties it), for a load that builds the map after the
  decode. A map of 1,520 nodes: the search state 73,064 bytes live, 36,836 encoded. Walkers and crowds behave the same
  (a tick about 5 % slower with the new layout).
- **Must:** code that reads Nav3d's search fields directly uses `n->search.<field>` (`flows[s][u]` is
  `search.row[u].walk[s]`).
- Migration: snapshots of format 1 are refused (`SNAP_MISMATCH`).

## 0.151 (2026-12-18): walkers that pounce, bodies of their own size, walkers held and woken

- **May:** a pounce for a walker kind (`Walker3Config.leap_min`, `leap_max` (0: none), `leap_rise`, `leap_crouch`,
  `leap_height`, `leap_speed`, `leap_time`, `leap_reach`, `leap_below`, `leap_above`, `leap_damage`, `leap_recover`,
  `leap_cooldown`, `leap_jitter`): state `WALKER3_LEAP` with `Walker3.leap_phase` (crouch, air, land), events
  `WALKER3_EV_CROUCH`, `_LEAP`, `_BITE` (its damage) and `_LAND`. It flies against the level and a hit does not stop it in
  the air. A body resting on the floor is lifted two trace epsilons before it springs, so it leaves the floor.
- **May:** a body per kind (`body_half_width`, `body_height`) for the move, the separation and the default hit box;
  `Walker3World.kind_nav[kind]` gives a kind its own walking map, each following the target on its own.
- **May:** `walkers3_hold(ws, i, held)` keeps a walker in the pool but out of the tick, the separation and the targets
  (`targets3_on_line` skips it); `walkers3_wake(ws, i)` sets it chasing.
- Tests: a pounce crosses a gap and stops at a wall; a small kind passes a corridor a big one blocks; a held walker does
  not move, separate or count as a target, and chases once woken. The walkers lab's crawler pounces. `LAB_STATE_BYTES` is 92 KB.
- Migration: a table indexed by a walker state or event kind gains a row for `WALKER3_LEAP` and the four new events (all
  at the end of their enums).

## 0.150 (2026-12-18): the walking map mended round a door

- **May:** `nav3d_relink_box(n, w, lo, hi)` remakes the walking map's links, cuts and edge flags in the columns round a
  box, in build order, when a barrier there changes (a locked door opening or shutting); the nodes never change and a map
  not built is left alone. The result is byte for byte a full rebuild's (test: six seeds, open and shut, overlapping and
  border doors, moving slabs). A kept field that no walk crosses in those columns stays (and stays right); one that met
  them is emptied, and a followed field restarts at once. On a 254 x 254 map (63,000 nodes): a full build 52 ms, a relink
  0.04 ms (at worst 0.15), at -O2.
- A wanderer whose next link was cut picks another step.
- Migration: none; a game that rebuilt the whole map when a door changed calls this instead.

## 0.149 (2026-12-18): models from glTF files, lit and bent on the GPU

- **May:** `systems/gltf_read.h`: `gltf_model_load(&m, path)` / `gltf_model_read(&m, bytes, size)` read a glTF 2.0 file
  (.glb, or .gltf with its buffers inside or beside it) into a `GltfModel` (parts with 32-bit indices, materials with
  their decoded base colour picture, one skin's joints parents first, clips); `gltf_model_free`; `gltf_model_clip`,
  `gltf_model_joint` find by name. Never fatal: false, logged, a zeroed model. Through cgltf 1.15 (MIT, vendored in
  `src/third_party/cgltf.h`, THIRD-PARTY-NOTICES.md). Tests `engine.gltf_read`, `engine.gltf_samples`.
- **May:** `render3d/depth3d_gltf.h`: `depth3_gltf_init(&g, d, &m)` makes a model's parts and materials on the lit pass
  (textured models: lit, shadowed, culled); `depth3_gltf_draw(d, &g, &in)` draws a copy, any number a frame;
  `depth3_gltf_release` before `depth3_shutdown`.
- **May:** `systems/gltf_pose.h`: `gltf_pose_clip`, `gltf_pose_blend`, `gltf_pose_crossfade`, `gltf_pose_world`,
  `gltf_pose_skin`, `gltf_matrix_point`: poses from clips (linear, step, cubic spline), pure and deterministic.
  `depth3_gltf_put_pose` and `depth3_gltf_draw_posed` draw the skinned parts bent on the GPU. Test `engine.gltf_pose`.
- **May:** `render3d/depth3d_model_skin.h`: any textured model may bend: `depth3_model_skin_init` (joints and weights
  as a second vertex buffer), `depth3_model_draw_skinned(d, m, skin, mat, in, pose)` with a `skin3_put_pose` handle;
  `depth3_model_vertex_skinned`, `depth3_model_skin_bounds`, `depth3_model_skin_weights`.
- **May:** `skin3_put_pose` takes up to `SKIN3_MAX_POSE_BONES` (255) matrices (was `SKIN3_MAX_BONES`, 32); the frame's
  rows go to the GPU even in a frame with no skinned figure.
- **May:** `systems/gltf_write.h` writes TEXCOORD_0 (`uv`), a material a primitive (`materials`, `base_color[p]`,
  `textured[p]` with one PNG `texture`), a skin (`skin`, `joints`, `joint[]`: JOINTS_0, WEIGHTS_0, inverse binds) and
  clips (`clips`, `clip_name[]`, `channels`, `channel[]`); with none asked, the same bytes as before.
  `systems/gltf_samples.h` writes a textured box and a two-joint bar with three clips; `tools/gltf_samples.c`
  (`perdia_gltf_samples`) writes them, the build into `<build>/labs/models/`. Lab GLTF.
- **Must:** code that fills a `GltfVertex` with a positional initialiser gives the new fields (`uv`, `joints`,
  `weights`) or uses designated initialisers (else -Wmissing-field-initializers). `GltfDesc` is about 6.5 KB larger
  (a writer about 88 KB): keep it static or on the heap if stack is tight.
- Migration: otherwise none; the textured models' uniform block `Model` gained a sixth vec4 (`m_pose`), inside the
  engine's own shaders.

## 0.148 (2026-12-18): wanderers round corners again

- Wanders follow the walking map's links node by node, a few metres ahead, keeping a met wall on the right, so a wanderer
  goes round corners and through doorways; no search and no flood (a node lookup and at most two `nav3d_line` checks a
  tick); a held-up wander turns back. Mends 0.142's "a wanderer no longer wanders round a corner". `engine.crowd3d`: 101 of
  216 wanderers now reach another room (was 0), the longest stand 1.37 s (was 1.58), the same cost a tick (3.28 ms, Debug).
  New test: a wanderer goes along an L-shaped corridor into the far room (8 of 8 seeds).
- **Must:** a `wander_speed` or `speed` below the creep limit (about 1.24 m/s with the default tuning) is raised to
  1.55 m/s: below it a walker only crept (0.2 m/s).
- **May:** raise `wander_radius` (still 6 m from home) to let walkers roam a level.
- `Walker3` is 16 bytes larger; `LAB_STATE_BYTES` is 88 KB.
- Migration: raise a save version that holds pool bytes.

## 0.147 (2026-12-18): a prop's tight shapes

- **May:** `props3_<thing>_hulls(const Props3X *p, Vec3 base, float yaw, Brush3 *out, int max)`
  (`render3d/props3d_hulls.h`) gives a prop's tight hulls as `Brush3` (material 0), from the same parameters it is drawn
  with, for traces, shots and sight that stop at the prop's real shape rather than its clip box. It returns how many the
  prop has (writing at most `max`; `PROPS3_HULLS_TYPICAL` is 32). Crate, barrel, panel, pillar, arch, lamp, console,
  pipes, vent, locker, tank, ceiling light, railing, girder and truss, rubble and hull fragment; not doors, trees or rocks.
  Test `test_props3d_hulls` draws each prop and checks every vertex lies in a hull (within 4 cm), so the hulls cannot
  drift from the drawing unnoticed.
- Migration: a game with its own copy of a prop's hull numbers can drop it for these.

## 0.146 (2026-12-18): the screen tests no longer depend on the day

- **May:** `app_today_set_fixed(yyyymmdd)` (`core/app.h`), for tests only, pins the date `app_today()` gives (0 gives the
  clock back). The screen tests (`test_screens_menus`, `test_screens_pages`, `test_title`) pin 2026-12-04, so the Daily
  mode's dated line no longer makes `screens_menus` fail as the days pass.
- Migration: none.

## 0.145 (2026-12-18): a yes/no question from the title, in the game's words

- **May:** a title row's `GAME_FRONT_CHOSEN` answers `FRONT_ROUTE_ASK`; the new optional hook `GAME_FRONT_ASK(action,
  FrontQuestion *q)` fills the question with `front_question_set(q, heading, line, note, yes_action)`. The slot screen's
  overwrite panel shows it (`slot_list_ask`, `SLOT_LIST_ASK`): NO is chosen first; NO, Esc, BACK or a right click go back
  to the title in one step; YES goes back to the title and takes `yes_action` as if its row had been chosen (the game's
  `GAME_FRONT_CHOSEN` answers it with a route). Without the hook, or with an empty `line`, the choice is refused. Only
  title rows can ask; `GAME_PLAY_LEAVES` answering ASK only leaves play.
- `FRONT_ROUTE_COUNT` and `SlotList` grow by one value and one field.
- Migration: none.

## 0.144 (2026-12-18): read-only save slots; a menu row inserted anywhere

- **May:** `save_slots_set_writable(&slots, writable)` after `save_slots_init`, with the `writable` the GAME_STARTED_UP
  hook receives: a read-only set (`SaveSlots.read_only`) never writes or deletes (`save_slots_save` and
  `save_slots_delete` return false); scanning and loading still work. Test `test_read_only`.
- **May:** `front_menu_insert(m, index, words, value, action)` puts a row at `index` (clamped to 0..count), with the
  limits of `front_menu_add`: a CONTINUE row first, for example. Test `test_insert`.
- `PERDIA_SAVE_DIR` is documented as what it is: a home folder; the save goes in `<dir>/<org>/<app>/` (`kvfile.h`, `app.h`).
- Migration: none; a new `SaveSlots` is writable as before.

## 0.143 (2026-12-18): play can end at the title

- **May:** `FRONT_ROUTE_TITLE` (`ui/front_menu.h`, named "TITLE SCREEN"): a game's `GAME_PLAY_LEAVES` hook answers it to say
  play ends at the title (for example after a level's tally with no next level); a title row that answers it leaves the
  player on the title with the select sound. Test `engine.front` covers the route and its name.
- **Must:** a game whose own code switches over `FrontRoute` with no `default` gives `FRONT_ROUTE_TITLE` a case.
- Migration: none for games without such a switch.

## 0.142 (2026-12-18): crowds of walkers keep moving

- **Must:** `NAV3D_FLOW_SLOTS` is 4 (was 6); under a budget, `nav3d_select` begins at most `NAV3D_NEW_SEARCHES` (1) new
  searches a tick, so a pool's cost a tick is bounded.
- **May:** `nav3d_follow` (called once a tick by `walkers3_tick`) keeps two fields for one moving target: chasers read the
  newest whole field while the other is searched towards the target's new node; `nav3d_select_followed` gives a chaser the
  newer one as soon as the search has reached it. Every chaser shares one search, however the target moves.
- Wanderers pick only spots they can walk to in a straight line and give up a wander after 1 s without 0.2 m of progress.
  Test `engine.crowd3d`: 216 wanderers by the walls and 40 chasers in 16 rooms; on 0.141 no chaser reached the target and
  walkers stood for 8 s, now all 40 reach it, no walker stands longer than 1.6 s, and a tick costs 3.2 ms (was 8.4, Debug).
- **May:** `walkers3_bound`; `targets3_on_line` tests each target's bounding sphere before its box: 256 lines over 320
  targets in 1.8 ms (was 17.5, Debug), every answer checked against every box.
- `DOORS3_EVENTS` is `2 * DOORS3_MAX` (a door makes at most two events a tick; a compile-time check and a worst-tick test).
- `DEPTH3_MAX_LIGHTS` (16) only sizes `Depth3Scene`'s own array; `depth3_add_light` takes 4096 lights a frame. Only the sun
  casts shadows: shadowed lamps would need cube or atlas shadow maps (not done).
- Walkers play differently (straight wanders; chasers share one field): replays and saves holding pool bytes change.
  `Walkers3` is about 4 KB larger; `LAB_STATE_BYTES` is 84 KB. Known: a wanderer no longer wanders round a corner.
- Migration: a game chasing a moving target with `nav3d_select` uses `nav3d_follow` and `nav3d_select_followed`;
  raise a save version that holds pool bytes.

## 0.141 (2026-12-18): pools for large levels: 256 walkers, 512 pickups, 128 doors, 256 projectiles

- **May:** the world toolset's fixed pools hold a level of 30 to 40 minutes: `WALKERS3_MAX` 256 (was 32),
  `WALKERS3_EVENTS` 512 (was 64), `PICKUPS3_MAX` 512 (was 64), `PICKUPS3_EVENTS` 128 (was 32), `DOORS3_MAX` 128 (was 32),
  `DOORS3_EVENTS` 128 (was 32), `PROJECTILES3_MAX` 256 (was 64), `UNITS3_MAX` 64 (was 16), `UNITS3_EVENTS` 128 (was 64),
  `HAZARDS3_MAX` 256 (was 64) and `HAZARDS3_EVENTS` 256 (was 64). `TARGETS3_MAX` follows: 320, the units' numbers now
  start at 256. The sizes stay compile-time constants, the same for every game: the engine is built once with every game
  of a build, so a size chosen per game would give two layouts of one struct.
- Each pool's struct grows with it (`sizeof(Walkers3)` about 77 KB, `sizeof(Doors3)` about 94 KB): keep the pools in the World, in
  static memory, never on the stack. A game's own array sized by one of them (`Door3Body bodies[1 + WALKERS3_MAX]`)
  grows too: about 9 KB on the stack.
- `walkers3_separate` pairs only the living walkers (an index list first), in the same order as before, so a replay
  plays the same; `hazards3_trace_box` makes a barrel into a brush only when the quick box test says the move may touch
  it; the walking map's barriers (`nav3d_build`) cut links only in the columns round each barrier box, not over the
  whole map for each one (the same links are cut).
- Tests: `engine.walker3d` runs a full pool of walkers chasing round a wall (every SPOTTED event kept; the cost of a tick
  printed), `engine.units3d` both target pools full (units ticking), `engine.doors3d`, `engine.hazards3d`, `engine.pickups3d` and
  `engine.projectiles3d` their full pools ticking,
  `engine.nav3d` checks the barrier cuts link by link against the map built without it. The labs' arena
  (`LAB_STATE_BYTES`) is 80 KB (was 48 KB) for the walkers' lab.
- Migration: none in the code (a game that names a unit's target number as `WALKERS3_MAX + i` keeps working). A save
  file that holds target numbers, a pool's bytes or an array sized by one of these constants is not read by the new
  build: such a game raises its save version.

## 0.140 (2026-12-18): the GLOW row can be left off the settings screen

- **May:** `#define GAME_SETTINGS_NO_BLOOM` in `game/game_info.h` (no function) leaves the GLOW row off the settings
  screen, as `GAME_SETTINGS_NO_GRAPHICS`, `_NO_BACKGROUND` and `_NO_CRT` do their rows (`settings_rows`); the setting
  behind it is held at its default, `bloom` true, whatever the save file says (`save_settings_hold`).
  Test `engine.screens_menus` covers the row list and the held value when the switch is defined.
- Migration: none.

## 0.139 (2026-12-18): the brush grid takes levels of up to 8192 brushes

- **May:** `BRUSHGRID3_MAX_BRUSHES` is 8192 (was 1024) and `BRUSHGRID3_REFS` 131072 (was 32768), so a level of 8192 brushes
  over a 64 x 64 grid still builds. `BrushGrid3.first` is `Uint32` (offsets past 65535); brush numbers stay `Uint16`.
  `sizeof(BrushGrid3)` is about 274 KB (was about 75 KB): keep it static or in the World, never on the stack.
- `BrushSet3` is 1 KB and gains `words`, set by `brushset3_near` from the brush count; `brushset3_next` scans, and
  `brushgrid3_gather` and `brushset3_near` clear and copy, only `(count + 63) / 64` words, so a small level pays nothing for it.
  Test `engine.brush3d` has a level of 3000 boxes traced through the grid and by every brush.
- Migration: none for games; a game that built a `BrushSet3` by hand and walked it with `brushset3_next` sets `words`
  (or uses `brushset3_near`).

## 0.138 (2026-12-15): many bodies on Kepler orbits, placed on the GPU, with their orbit lines

- **May:** `render3d/kepler_cloud3d.h` (`KeplerCloud3`): up to some hundreds of thousands of bodies on two-body orbits
  placed by a compute shader from the date, one `KeplerBody3` (48 bytes: the orbit's two axes, the mean anomaly at the epoch,
  the mean motion, a brightness and a kind) each, and drawn as a point set through `kepler_cloud3_points`. `KeplerCloud3Look`
  gives a palette by kind, a radius and a gain, and the brightness law (`slope`, `h_zero`, `least`, `most`). The date is
  passed as two floats (high and low part) from a double, so a body keeps its place to about 4e-6 of its orbit's size.
  Pure parts for the tests: `kepler_cloud3_body_ok`, `_pack`, `_date`, and the double-precision reference `_place_cpu`.
- **May:** `render3d/kepler_lines3d.h` (`KeplerLines3`): up to 256 orbits of 8 to 8192 points each, filled from the orbit's
  axes and drawn as lines (`kepler_lines3_points`); `kepler_lines3_half_pixels` gives a line's width on the screen.
- **May:** `kepler_axes_from_elements` (`render3d/kepler.h`): the orbit's two axes from a semi-major axis, an eccentricity,
  an inclination, a node and a pericentre, in astronomy's convention, turned into the caller's axes by an optional 3 x 3
  matrix; `kepler_axes_at` gives the place at an eccentric anomaly.
- **May:** point sets draw LINES: `Depth3Points.strip` joins runs of that many points and `.closed` closes each run
  (shaders `engine_lines3d.vert` and `.frag`, in the same list, buffers, chunks and hooks as other point sets);
  `depth3_points_segments` and `depth3_points_segment` mirror the shader's indexing for tests.
- Lab KEPLER CLOUD (`labs/game/lab_kepler_cloud.c`); test `engine.kepler_cloud3d`, with the shader's maths compiled as C
  against the double reference (all within 4e-6 of the orbit's size for e up to 0.99) and, in the lab, read back from the GPU.
- Limits, on purpose: an orbit with e >= 0.99 is refused (`kepler_cloud3_body_ok`); a comet that eccentric is placed on the CPU,
  in doubles, as its own set. The date is two floats, so the place of a body is a two-body orbit's, not a full ephemeris.
- The internal block of a point set grew to 7 vec4s (112 bytes); `depth3_points_pack` takes the picture's height.
- Migration: none for games (nothing a game supplies or calls changed).

## 0.137 (2026-12-15): the host starter: a new project starts as a game or a viewer

- **May:** the host starter (`host_starter/`): a blank start for a viewer on the host runtime: one object lit by a sun, an
  orbit camera, a clock (Space pauses, `,` and `.` change the rate), a readout, the unattended runs `--check`,
  `--frames` with `--snap`, and `--rec`, and a headless test of its pure part. It is built and tested in the engine's
  default build, beside `view/` and `gen/`. Decided 2026-12-15: a new project starts as a game or as a viewer; this is the
  second viewer project, so the engine offers both.
- **May:** `tools/new_game.py --host` makes a viewer repository from the host starter (its `host.cmake`, `PERDIA_GAMES`
  empty, viewer texts); `--science [PATH]` links PerDia Science into a game or a viewer, with a version check.
- `tools/check_sizes.py` checks a project's `app/` folder too. `engine.new_game` builds a viewer (timeout 900 s).
- Migration: none for games (nothing a game supplies or calls changed).

## 0.136 (2026-12-15): the host kit: the pieces a host's world is made of

- **May:** generic pieces a host builds its worlds from, each with a test linked with `perdia` alone and a lab:
  - `render3d/orbitcam3d.h` (`OrbitCam3`): an orbit camera turned by a drag, the arrow keys and the wheel from a
    `HostInput`; its axes are right-handed (x right, y up, z towards the eye: a mirrored `Basis3`), so a cross product
    looks as on paper. Lab ORBIT CAMERA.
  - `render3d/ballcam3d.h` (`BallCam3`): a camera that flies over a ball, in the ball's radii, by pose (the ground under
    the eye, a heading, a height, a tilt), with a map's slide, turn and tilt, a wheel eased on a log scale, and flights
    between poses; the eye is never under the surface. It stays apart from `planet_cam3d.h` (a map camera over a planet
    in metres with a ground callback). Lab BALL CAMERA.
  - `ui/ui_names.h` (`UiName`): names put on points of the world, chosen by rank, size on the picture and crowding,
    with an arrow at the edge for those that ask, a fast thing's name held on a calm place of its path, and a name that
    is a button. (`ui_label` was already a panel's text piece.) Lab NAMES.
  - `render3d/smear3d.h` (`Smear3`): a body that moves many of its widths a frame is drawn as a streak of points along
    its path with its light kept. Lab SMEARS.
  - `render3d/material3d.h` (`MATERIAL3_*`): ten materials (woods, metals, enamel, rubber, a knurl, glass seen edge on)
    baked in code with no seam. `materials3_load` loads them as the lit pass's surfaces 1 to 10, so a program that uses
    them loads no surface set of its own. Lab MATERIALS.
  - `render3d/glow3d.h`: one retained mesh each for points of light, lit balls and rods, drawn as instances (one pass a
    program; released with the GPU).
  - `audio/tone_note.h` (`TonePlayer`, `ToneNote`, `TonePartial`): a live tone source for a host's mixer: a note of pure
    tones handed over each tick, with strikes, fades and glides and no click. Lab TONES.
  - Narration: `audio/narration_name.h` (which clip belongs to a text: the FNV-1a hash of its screen text),
    `audio/transcript.h` (the timed words of a clip, read from its JSON; a phrase found among them: cues) and
    `audio/voice_pace.h` (a breath after each sentence, the voice held in the clip's own silence). Lab NARRATION.
  - `tools/narration_bake.py`, with `narration_voice.py` and `narration_remote_worker.py`: the offline speech bake (a
    program's list of texts in; Ogg clips, timed transcripts and a manifest out, each clip judged). Its records say
    `group`; options `--group` and `--root`; a program names its own texts with `--program`.
- **Fixed:** `transcript_from_text` left stray bytes after each word's end, so two states compared byte for byte differed.
- Tests `engine.ui_names`, `.smear3d`, `.orbitcam3d`, `.ballcam3d`, `.tone_note`, `.material3d`, `.narration_text` (the
  vectors in `tests/data/`) and `.narration_bake` (the tool held to the same vectors); labs NAMES (`ui`), SMEARS, ORBIT
  CAMERA, BALL CAMERA, MATERIALS (`lit`), TONES, NARRATION (`sound`).
- Known: the MATERIALS lab shows plain boards after a lab that loaded its own surfaces (the labs have no way to restore
  another lab's set); a snapshot run's frames are too quick to show a smear, so the SMEARS lab's smearing is checked by
  its self-check only (TECH_DEBT.md TD-055, TD-056).
- Migration: none (all new).

## 0.135 (2026-12-13): close-up ground detail in the nearest planet's frame

- **Fixed:** with two planets drawn, the close-up ground detail used the frame of the last one drawn, so the near
  planet's ground was detailed in the other's frame: every face read as a cliff (bare rock with strata) and, when the
  other planet moved, the bands slid every frame. Each planet now offers its frame and `depth3_ground_choose`, once a
  frame, keeps the one whose ground is nearest the eye; one planet works as before.
- **Must** (only for a game that calls it directly): `depth3_ground_place` takes the planet's radius after its centre.
  `planet3_draw` calls it for every planet, so a game that draws planets through `planet3_draw` changes nothing.
- Test `test_nearest_planet` in `test_depth3d_ground`.

## 0.134 (2026-12-13): lakes in fresh water's colours

- **May:** raised water (lakes) has colours of its own: `Depth3Sea.lake_shallow`, `lake_deep`, `lake_colour_depth` and
  `lake_clarity` (fresh-water defaults: olive shallows, dark blue-green deep water, the bed seen through about 5 m). They
  take over from the sea's over the same 0.5 m of water level that calms the waves, so a lake meets the sea without a
  seam. `depth3_sea_raised` also returns the blended colours. Migration: none (`depth3_sea_default` fills them; a game
  that builds a `Depth3Sea` by hand sets them).

## 0.133 (2026-12-13): a host's water level: lakes above the sea

- **May:** a planet's ground can carry water above the sea's level. `Planet3Sample.water` (metres above the sea; default 0 = the
  sea, NaN refused) goes to the new `Depth3Vertex.water`, and the sea's shading draws everything below that level as under
  water: the bed seen through it, its colour by depth, the shore wet. Over raised water the surface is drawn per pixel with
  waves placed where the line of sight meets the flat water, so no mesh is needed and any number of lakes at different
  levels draw together, from orbit to the shore. Lakes are calm: `Depth3Sea.raised_waves` (the share of the sea's wave
  slope kept) and no surf or crest foam (`depth3_sea_raised`). A game with no sea drawn has no lakes.
- New pure helper `depth3_sea_surface_point`; lab PLANET LAKE (a lake 392 m up; FIRE changes the sun, ALT removes the water
  to show the basin); tests in `test_depth3d_sea` and `test_planet3d`.
- Cost: `Depth3Vertex` is 52 bytes (was 48), 8 % more vertex memory; a planet patch is 63 KB on the GPU (was 58).
- Migration: `Depth3Vertex` has a 13th float, `water` (0: the sea); a positional initialiser adds `0.0f`;
  `depth3_sea_handover` takes the water's level as a 4th argument.

## 0.132 (2026-12-09): volumes lit, coloured and marched at lower resolution

- **May:** a volume can be a LIT MEDIUM (`DEPTH3_VOLUME_MEDIUM`): single scattering of the sun and up to three lamps,
  Henyey-Greenstein phase, its own shadow through a light texture a compute shader refills each frame, and light
  shafts from the scene's shadow maps (fog, mist, a lit drop). Media take no share of the scene's shadow strength.
- **May:** a colour ramp for one-number fields (sign allowed), so a compute shader can write an orbital's density each
  frame; marching at one pixel in 2x2 or 4x4 with a depth-aware upsample; up to 8 volumes a frame.
- CPU reference of the optics (`depth3d_volume_optics.c`) held to closed forms in `test_depth3d_volume`; lab VOLUME
  LIGHT. At 4K on an RX 7900 XT a screen-filling medium costs about 2.8 ms marched at 2x2.
- Migration: none (new fields zero = the old behaviour).

## 0.131 (2026-12-09): air in any unit of length

- Depth3Air works in any unit of length: its floors are a share of its radius, not a metre (`test_depth3d_air`, any
  unit; a scaled-unit world's air was thousands of km thick).
- Migration: none.

## 0.130 (2026-12-09): water over a glass floor and a screen

- **May:** a height field's water can stand on a clear GLASS FLOOR over a SCREEN (`Depth3FieldWater.screen`,
  `screen_reach`, `frame`): the light goes on through the glass and is bent again out of the water; a lamp at H spreads
  the picture M times, so the screen is 1/M^2 as bright and the lens kd/M strong (light conserved). The eye sees the
  screen through the water; it is also drawn round the tank as one quad, with the frame's shadow and the lamp's own
  light past it. `depth3_field_screen_light` is the CPU sum, tested against the lens law; the FIELD lab's tank stands on
  legs over a screen.
- Migration: none (screen 0 is the old opaque floor).

## 0.129 (2026-12-09): meshes and instances written on the GPU

- **May:** meshes and instances written on the GPU: `depth3_mesh_init_gpu_written` (a mesh whose vertex buffer a
  compute shader writes), `depth3_instances_buffer_create`/`_upload`/`_release`, `depth3_gpu_instance` and
  `depth3_mesh_draw_gpu` (a run of copies from a shader-written buffer, one instanced draw a pass, shadows, culled by
  one sphere; at most 16 a frame). New `render3d/depth3d_gpu_run.h`; `Depth3Mesh.gpu_written`. Lab: GPU WRITTEN.
- Migration: none (added only).

## 0.128 (2026-12-09): height fields: water in a tank

- **May:** height fields in the lit pass (`render3d/depth3d_field.h`): a grid of values in a GPU buffer a compute shader
  may write, drawn by a vertex shader that reads it. Two looks: water in a tank (refraction to a lined floor, caustics
  by the lens law from a lamp or the sun, Beer-Lambert tint, Fresnel reflection of the sky cube and the studio, glints)
  and a coloured map. Pure CPU sums tested against the lens law (`tests/test_field3d.c`); the FIELD lab.
- Migration: none.

## 0.127 (2026-12-09): numbers scrubbed, typed and held

- **May:** every `ui_slider` and `ui_stepper` number can be SCRUBBED (press and move left or right: a range in 400
  units, faster with speed, Shift x0.1, Ctrl x10, on the step and in range, a left-right pointer; a click without
  movement is a click as before; touchpads too), TYPED (double click, or Enter on the focused number: a small field;
  Enter keeps, clamped and on the step; Esc cancels) and HELD (an arrow held repeats, accelerating to tens and
  hundreds where the range has room). `ui/ui_number.h`; the UI NUMBERS lab; `halls.ui_number`.
- `UiInput` gains fine, coarse, edit and text[]; `HostInput` and `Input` gain the typed keys (and Shift/Ctrl).
  The labs' demo may run longer (demo_seconds up to 3600; the labs use 1200).
- Migration: Enter on a focused stepper now opens its text field (a pad's confirm still adds one). A host that reads
  raw keys for its own shortcuts skips them while `ui_wants_keys()` is true.

## 0.126 (2026-12-09): mirrored camera bases

- **May:** `basis3_mirrored` and `basis3_is_mirrored` (`render3d/orient3d.h`) give a host whose world is right-handed
  (x right, y up, z towards the viewer) a camera that draws it as seen. The lit pass, the interface's views and vast
  views draw a mirrored `Depth3Scene.view` as given; camera-facing blended quads keep their pictures the right way
  round through one. No lab: two small helpers, tested in `test_render3d` and `test_depth3d_blend`.
- Migration: none (nothing changes for a game whose camera keeps right = up x forward).

## 0.125 (2026-12-09): graphs that never print "nan", clang quiet

- **May:** the top line of `ui_graph` and `ui_plot_xy` shows each series' newest FINITE value (for a plot, the newest
  pair with both values finite), and a dash "-" when there is none; it no longer prints "nan" after a bad sample. New:
  `ui_series_latest_finite` (the newest finite sample) and `ui_graph_format` (a value as the graphs write it: three
  significant figures, "-" for NaN or an infinity).
- Builds with zero warnings under clang 23: the `-Wenum-float-conversion` warnings in the traffic and flora3d files and
  the forest lab are gone (enum constants cast to the float type they already converted to; no change in behaviour).
  TD-050 resolved; TD-053 opened (other readouts that print with printf).
- Migration: none.

## 0.124 (2026-12-08): panels that scroll, text that fits, a quieter look

- **May:** PANELS THAT SCROLL (`ui/ui_scroll.h`; lab `UI SCROLL`, group ui; test `ui_scroll`). A panel whose rows are
  taller than the room the picture leaves it (its height less its margins; `ui_panel_max_height` gives it less) keeps
  the room's height and its rows scroll inside it, cut cleanly at its edges with a soft fade where there is more: the
  wheel or a touchpad over it (a slider or stepper under the pointer still takes the wheel first), a slim bar that is
  dragged or pressed, the keys and a pad (the focus walking to a piece out of sight scrolls to it; the bar is a focus
  stop of its own), eased, kept per panel. `ui_panel_footer` starts a foot that never scrolls (the coach card's
  buttons are one); `ui_scroll_to`, `ui_scroll_to_last` and `ui_last_panel` steer and read it. A spotlight or a lit
  formula part in such a panel is scrolled into view once. A piece out of sight is neither pointed at nor drawn. A
  panel that fits looks and draws exactly as before.
- **May:** CLIPS in the renderer (`render/layer.h`: `renderer_set_clip`, `renderer_put_clip`, `renderer_clip`,
  `renderer_run_clip`; `render/renderer_patch.h`: `renderer_rewrite_clip`): what is drawn while a clip is in force is
  cut to its box by a GPU scissor, with an optional fade at its top and bottom (ui.frag); a change of clip starts a run.
- **Must** (a game that used it): `UI_PARAGRAPH_LINES` is gone; `ui_paragraph` shows every line, however many (a long
  word breaks after a dash or a slash). `renderer_draw_runs` and `renderer_draw_overlay` take the target's size.
- Text that fits: card buttons (`ui_card_button`) show four lines of their words, then end at a word with "..." and
  carry the whole text as their tip; tips hold 20 lines, a coach task 8.
- The look (a game that keeps its own `UiStyle` is not changed): `UiStyle.text_title` (a panel's title: the top of a
  type scale, never below `text_heading`), `.title_bold` and `.shadow` (a soft shadow under a panel), also as
  `text_title`, `title_bold` and `shadow` in a style file. The clean and default (holo) looks have more padding and
  line height, round panels with a soft shadow, quieter rules and softly round buttons; the default's panels were
  square with a line round them. A game that built its `UiStyle` from zero gets no shadow and titles at the heading's
  size.

## 0.123 (2026-12-08): a GPU memory budget

- **May:** A GPU MEMORY BUDGET (`render/gpu_budget.h`; lab `GPU BUDGET`, group lit; test `perf`). Every buffer,
  texture and transfer buffer made through the ledger's wrappers (`gpu_create_buffer`, `_texture`, `_transfer`) is
  weighed BEFORE SDL is asked, and refused (NULL, SDL not called, nothing written as made) when the program's live GPU
  bytes would pass its budget (min(8 GB, 45 % of the card), `PERDIA_GPU_BUDGET_MB` overriding it) or the card would be
  left with less than 2.5 GB free (at most a quarter of the card; read from `/sys/class/drm/card*/device/mem_info_vram_*`
  at most every 100 ms, where amdgpu or xe writes them; elsewhere only the budget applies). The first refusal of each
  tag is logged with its numbers; all are counted: `GpuLedgerTotals.refused` and `.refused_bytes`,
  `GpuLedgerTag.refused`, `gpu_ledger_refused` (how many, and the latest tag, for a host to tell the person), the
  ledger's log line, and a third GPU line on the performance overlay when any were refused. The decision is pure
  (`gpu_budget_decide`, `gpu_budget_program_limit`, `gpu_budget_reserve`); `gpu_budget_set_program_limit` sets
  the budget from code.
- **Fixed:** a hidden run that captured (a snapshot, a recording, `--frames`) filled the card's memory in seconds,
  outside the GPU ledger: nothing held the CPU back, and every frame's download into the capture's transfer buffer,
  still in use by the GPU, made SDL add another buffer of the capture's size behind it (about 1 GB a second at
  1920 x 1080; SDL never gives them back). Each captured frame now waits for the one before it
  (`renderer_capture_download`), and an offscreen renderer that does not capture lets the GPU be at most two frames
  behind (`RENDERER_OFFSCREEN_IN_FLIGHT`). Measured with the kernel's per-process numbers: a hidden capture run of
  the labs stays at about 250 MB instead of passing 7 GB in six seconds.
- **Must** (a game or host that makes GPU objects through the wrappers): handle a NULL from every create (skip the
  pass, keep the CPU's answer, show nothing): a refusal by the budget returns NULL like a failure of the GPU.

## 0.122 (2026-12-08): hidden runs

- **May:** HIDDEN RUNS (`core/host.h`; test `hidden_run`): `PERDIA_HIDDEN=1` or `HostDesc.hidden` runs with no
  window on any screen and no way to take the focus: SDL's offscreen video driver, a hidden window never claimed by
  the GPU, every frame drawn into a texture (`renderer_init_offscreen`) that snapshots and recordings read; no
  waiting for the display, no input, no sound from a host, no startup dialog. The App runs every snapshot run hidden
  (`PERDIA_HIDDEN=0` shows it); `perdia_view` runs `--frames` and `--rec` hidden. Benchmarks and `--check` stay
  visible unless `PERDIA_HIDDEN=1` (a hidden benchmark does not time presenting).
- **Must** (a host calling `host_open_window_and_gpu` itself): it takes a `hidden` argument after `focusable`. A host
  sets `.hidden` in its `HostDesc` for its unattended runs, and must not start SDL's video itself before
  `host_init`.

## 0.121 (2026-12-08): a camera across vast ranges of scale

- **May:** A CAMERA AND DRAWING ACROSS VAST RANGES OF SCALE (`render3d/vast3d.h`, `render3d/depth3d_vast.h`; lab
  `VAST SCALE`, group lit; test `vast3d`), for a host that zooms from hundreds of megaparsecs to a planet. Places in
  two levels (an anchor and an offset in doubles: a point 1 m from the eye at 1e20 m drawn to a micrometre); a target
  camera keeping the logarithm of its distance (eased zoom at the same pace at every scale, zoom at a point, a fly-to
  on van Wijk and Nuij's zoom-out, pan, zoom-in path that can follow a moving goal, `vast3_camera_arrived`); the
  target rebased onto the nearest of a host's declared anchors (`vast3_camera_rebase_nearest`, `vast3_camera_rebase`);
  drawing relative to the eye in units of the view (`vast3_scene`, `vast3_points_frame`); scale layers cross-faded
  in log scale (`vast3_layer_weights`); a scale bar in AU, parsecs or light years (`vast3_scale_bar`,
  `vast3_format_length`). The lit pass is unchanged: its depth was already reversed with no far plane.
- **May:** POINT SETS IN CHUNKS (`Depth3Points.chunks`, `chunk_count`, `chunk_points`; `vast3_points_chunks`): a
  set split into runs of neighbouring points, each read with its own offset from a table worked out in doubles each
  frame, so a galaxy is steady seen from any of its stars (a neighbour off by 7 px in one frame, 0.12 px chunked, at
  4K). Sets without chunks are drawn as before.
- Migration: nothing to change for existing games; a host using the vast camera declares its anchors and calls
  `vast3_camera_rebase_nearest` after `vast3_camera_tick`.

## 0.120 (2026-12-08): a GPU neighbour grid and a GPU prefix sum

- **May:** A NEIGHBOUR GRID ON THE GPU (`render/gpu_neighbours.h`; lab `NEIGHBOURS`, group lit; test `neighbours`):
  particles counting-sorted into a uniform grid in a box or a hashed grid without bounds, rebuilt every frame (count
  with atomics, scan, scatter), leaving each cell's count and start, the particles' order and sorted positions; any
  compute shader searches the 27 cells round a point through `assets/shaders/engine_neighbours.glsl`
  (`NB_FOR_EACH_NEIGHBOUR`). A search's radius is at most `neighbour_grid_reach` (a hair under the cell; 3 % under
  for a hashed grid, whose particles stay within 65536 cells of its origin). About 0.2 ms to build and 0.8 ms to
  search a million particles on an RX 7900 XT. `gpu_neighbours_check` holds it to the CPU reference.
- **May:** `render/gpu_scan.h`: the exclusive prefix sum of a GPU buffer, up to 2^26 numbers. CPU references
  `core/neighbours.h` and `core/prefix_sum.h`; `gpu_compute_split_groups` for dispatches of more than 32768 groups.
- The engine's shader folder is now an include path of every shader (`perdia_add_shader`): a game's or host's shader
  may `#include "engine_neighbours.glsl"` and the other engine includes by name (a game's own `engine_*.glsl` would be
  taken first); a change to any of them recompiles every shader.
- Labs: the list of the labs' GPU releases (`lab_gpu_on_release`) grows instead of stopping at a fixed 16, so every
  lab the demo or NEXT LAB opens has its GPU objects freed at quit (a long demo ended with GPU LEAK lines);
  `LAB_GPU_MAX_RELEASES` is removed. Nothing a game supplies or calls changed.

Migration: nothing to change.

## 0.119 (2026-12-08): a Fourier transform and a Poisson solver on the GPU

- **May:** A FAST FOURIER TRANSFORM ON THE GPU (`render/gpu_fft.h`; lab `FFT`, group lit; test `fft`): complex to
  complex, 1D, 2D and 3D power-of-two grids (sides to 4096, at most 2^27 cells: 512^3 is 1 GiB), in place in a
  storage buffer of vec2 floats, forward and normalised inverse; one dispatch an axis, whole lines in shared memory,
  radix 4. `gpu_fft_run_real` reads every imaginary part as 0 on the first axis (real data). The 32 KB long-line
  shader (lines of 2048 and 4096) is optional: a GPU that refuses it keeps sides to 1024 (`gpu_fft_supports`).
  `gpu_fft_check` compares with the CPU, `gpu_fft_time` times it: about 2.8 ms for 256^3 there and back, 23 ms for
  512^3, on an RX 7900 XT. The test runs a C copy of the shader's index maths against the CPU transform on 14 shapes,
  and reads the shader files to keep its constants equal (`gpu_fft_uniforms`, `gpu_fft_twiddles`).
- **May:** A PERIODIC POISSON SOLVER ON THE GPU (`render/gpu_poisson.h`): phi_k = -4 pi G rho_k / k^2 with the
  mean's mode zeroed, the potential and optionally the pull (g_x, g_y, g_z), spectral or finite differences
  (`POISSON_SPECTRAL`, `POISSON_FINITE`); for a particle-mesh simulation. About 5 ms for 256^3 with the pull.
- **May:** the same in doubles on the CPU (`core/fft.h`, `core/poisson.h`), the reference the tests and checks use;
  `gpu_compute_submit_wait` and `gpu_compute_buffer_read` (`render/gpu_compute.h`) for checks that wait for the GPU.
- Nothing a game supplies or calls changed. A game built with `SHADERS` gets the new engine shaders beside it.

## 0.118 (2026-12-08): dragging pieces

- **May:** DRAGGING PIECES FOR THE INTERFACE (`ui/ui_drag.h`; lab `UI DRAG`, group ui; test `ui_drag`): cards that
  are picked up and slots that take them (in the layout with `ui_drag_card` / `ui_drag_slot`, or at a box the
  caller gives each pass with `ui_drag_slot_at`: a gap in a drawn formula, a place on a graph), and a row of cards
  put in order by dragging (`ui_drag_sort`). The caller owns which card lies where: `ui_drag_end` reports the drop,
  and the caller keeps it or calls `ui_drag_reject` (the card shakes and glides back); `UiDragAnswer` does the
  keeping for cards, slots and an answer key, with tries counted. Works with the pointer (held, or tap then tap), the
  keys and a gamepad; still with REDUCE FLASHING, and `UiDrag.still` takes the glides away. A card or a slot is lit
  by its name (`ui_spotlight`), so the coach card's arrow points at it. Nothing a game supplies or calls changed.

## 0.117 (2026-12-08): typeset maths

- **May:** TYPESET MATHS IN THE INTERFACE (lab `FORMULA`, group ui; tests `formula`, `ui_formula`).
  `render/formula.h`: a formula written as a line of TeX-like markup (fractions, powers and indices, roots, brackets
  that grow, Greek, dots, arrows, hats and bars over letters, sums, products and integrals with limits, the usual
  signs, words) is laid out as a textbook prints it into a caller-owned `Formula`, pure and without allocation
  (`formula_layout`), and drawn by `formula_draw`. `\part{name}{...}` names a part: lit by name, found by name or
  under a point. Too wide, a formula is made smaller, then broken at its outermost signs; malformed markup is shown as
  its plain text. `ui/ui_formula.h`: `ui_formula` (rows of a panel), `ui_formula_at` (a place and a size), a
  `UiFormula` of the boxes and the part under the pointer, `ui_formula_part` (a `UiRect`, as `ui_spotlight_at`
  takes), `ui_formula_tip` (a hover tip for one part). The real font now bakes Greek and the signs of mathematics
  Inter has (`SDFFONT_BAKED_EXTRA`, 74 more glyphs a face).
- **Must** (only code that reads the baked font tables itself): `SdfBakedKern.left` / `.right` are 16 bits, a pair's
  sort key is `left * 65536 + right`, `SDFFONT_BAKED_GLYPHS` is 265 (`SDFFONT_BAKED_BASIC` is the old 191).

## 0.116 (2026-12-08): an arrow from the coach card

- **May:** AN ARROW FROM THE COACH CARD, AND TARGETS THAT ARE NO PIECE (`ui/ui_teach.h`; lab `UI TEACH`, six steps;
  test `ui_teach`). `ui_coach` draws an arrow from the card to what is lit (the accent with a rim of the other
  lightness, nodding with the light, still with REDUCE FLASHING, over everything); `UiCoach.no_arrow` turns it off
  for a step. `ui_spotlight_at(ui, rect)` and `ui_point_at(ui, x, y, radius)` light a box or a point the caller
  gives each pass (a projected point of its world, a place on a graph), after its usual `ui_spotlight` call: lit and
  pointed at with no lag, the card standing still beside it while it moves. `ui_arrow_plan` is the arrow's geometry
  as a pure function, `ui_coach_arrow` the arrow of the pass. A target beyond the picture is pointed at up to the
  edge.
- **Must** (nothing to build; what is seen changes): a tour's card stands 88 units from its lit piece (was 26) with
  the arrow between; `.no_arrow = true` on a step keeps the old look. `UiCoach.spare` is two bytes (was three);
  `Ui.teach_spare` is gone.

## 0.115 (2026-12-08): sound for hosts

- **May:** SOUND FOR HOSTS (`audio/host_audio.h`; lab `HOST AUDIO`, group sound; tests `host_audio`,
  `host_settings`). `HostDesc.audio` opens a mixer into `Host.audio` (off, and every call a no-op, with no device
  and in unattended runs): a narrating VOICE (`host_audio_voice_play` / `_stop` / `_pause` / `_playing` /
  `_paused` / `_position` / `_length`: one Ogg Vorbis clip by path, decoded on a worker thread, replaced with a
  short fade that always completes; a clip counts as playing no longer than its length plus 2 s of real time, so a
  lost device cannot hold a host that waits for it), SOUNDS (`host_audio_sound_add` / `_load` / `_play`), LIVE
  SOURCES pulled on the audio thread (`host_audio_live_add` / `_set_gain` / `_remove`; samples that are not
  finite play as silence) and a DUCK that lowers the rest while an audible voice speaks (`host_audio_set_duck`,
  `audio/duck.h`). `HostSettings`: `volume_master`, `volume_voice`, `volume_sounds` (0..100) and `narration`,
  in `settings.cfg` (a file without them keeps 80, 100, 70 and on); `ui_settings_sound` and
  `ui_settings_sound_page`. `AUDIO_SAMPLE_RATE`, `AUDIO_CHANNELS` and `AUDIO_MIX_FRAMES` are now in
  `audio/audio_out.h` (`audio/audio.h` includes it); the game mixer's sound is unchanged.
- **Must** (only a host with a `UiSettingsWords` table of its own that shows the SOUND page): add `narration`,
  `volume_master`, `volume_voice`, `volume_sounds` and `sound_note`.

## 0.114 (2026-12-08): a volume drawn as a lit surface

- **May:** A VOLUME AS A LIT SURFACE (`render3d/depth3d_volume.h`, "A SURFACE"): `Depth3Volume.surface` (a level
  above 0), `surface_shine`, `surface_gloss`. The march stops where the texel's a times the density first reaches
  the level (the field's isosurface, refined by halving the last step five times); there the texel's rgb is the
  surface's colour, its normal is the field's gradient, and it is lit by the sun (with its own shadow on itself,
  from a short march towards the sun through the same field), the ambient light, a highlight and the scene's
  studio. For the skin of an orbital, a star or a drop from the texture a compute shader already fills. It is
  still drawn in the blended sub-pass and writes no depth. Lab `ISOSURFACE`.
- Migration: nothing to change.

## 0.113 (2026-12-08): ambient occlusion

- **May:** AMBIENT OCCLUSION in the lit pass: `Depth3Scene.ambient_occlusion` (its strength: 0 none, the default;
  1 as measured; up to 2) and `ambient_occlusion_radius` (metres a thing shades what is near it; 0.5). Corners,
  creases and the ground under a thing get less of the ambient light, so things stand on the floor instead of
  floating over it. Worked out from the opaque picture's depth at half size (`engine_ao3d.frag`: twelve samples
  on a turned spiral), blurred among pixels of like depth and multiplied into the opaque picture before the
  blended quads, volumes and point sets, whose light is not darkened; what glows is left alone. It rides on the
  blended sub-pass (a scene that asks for it runs that pass even with nothing blended). The LOW quality preset
  turns it off. Lab `AMBIENT OCCLUSION`.
- Migration: nothing to change.

## 0.112 (2026-12-08): the picture's look: a glow that spreads light, a neutral tone map, a studio to mirror

- **Behaves differently:** THE GLOW SPREADS LIGHT AND MAKES NONE. The bloom's levels were ADDED to each other, so a
  bright pixel came back up to six times over (once a level) and its glow drowned what was near it; they are now
  MIXED with weights that add up to 1 (`bloom_up.frag`), and `bloom_strength` is the share of a bright pixel's
  light laid round it as glow, whatever the number of levels. The glow also has a CEILING: a pixel counts for at
  most `bloom_ceiling` (12) in it, so a sharp highlight or a heap of additive points glows no wider than a lamp.
  A game whose look leaned on the old sum raises `bloom_strength` (below).
- **Behaves differently:** A HIGHLIGHT HAS A CEILING (`Depth3Scene.highlight_max`, 6 by `depth3_scene_default`; 0:
  none). A polished face's highlight was up to 65 times its light (a point of light in a mirror: a white flash);
  it is now cut off at the ceiling, as a light with a size is mirrored: a small even disc. Satin faces, whose peak
  is under it, are unchanged.
- **May:** `PostLook` (`render/postfx.h`) and `renderer_set_look` / `renderer_look` (`render/renderer.h`): the
  picture's look as a game's or a host's own choice: `bloom_strength`, `bloom_threshold`, `bloom_spread` (how much
  of the glow goes to the wider levels), `bloom_ceiling`, `exposure` and `tone`. `POST_TONE_FILM` is the curve as
  before; `POST_TONE_NEUTRAL` (the Khronos "PBR Neutral" curve) shows colours up to about 0.76 as they are and
  compresses brighter ones with their hue kept (a bright red stays red where the film curve turns it orange, then
  white): for a picture that must be read. Lab `LOOK`.
- **May:** `Depth3Scene.reflect_studio`: shiny faces mirror a photographer's studio (a dark floor, grey walls, a
  soft lamp overhead, a strip of light on one wall), a formula of the direction that needs no cube map: for a world
  under a black sky, where a mirror showed nothing but its highlights. Lab `REFLECTIONS` (FIRE: sky, studio, none).
- Migration: a game that read or wrote `PostFx.bloom_strength`, `bloom_threshold` or `exposure` uses
  `renderer_look` and `renderer_set_look`. For the old amount of glow, set `bloom_strength` to about 3.

## 0.111 (2026-12-08): point sets, drawn straight from a GPU buffer

- **May:** `render3d/depth3d_points.h`: POINT SETS in the lit pass. `depth3_points(d, &set)` draws `count` points of
  a storage buffer (`Depth3Point`, 32 bytes: place, radius, HDR light) as soft round spots facing the eye, their light
  added to the picture, depth-tested against the opaque scene and never written. The vertex shader reads each point
  from the buffer by its number, so the CPU lists nothing per point per frame and a set is one draw call: a million
  points where a retained mesh stops at 32,768 copies. The buffer is the caller's: `depth3_points_buffer_create` makes
  one a compute shader (`render/gpu_compute.h`) may write, `depth3_points_upload` fills one from the CPU. A point
  smaller than `min_pixels` is drawn at that size and dimmed so its light is kept; one larger than `max_pixels` is
  drawn at that size. Sets are drawn in the blended sub-pass, before the quads and the volumes or (`over`) after
  them; at most 16 a frame. A collecting pass keeps the frame's sets (`depth3_point_sets`). Lab `POINTS`: 400,000
  stars from one buffer.
- Decided 2026-12-08: the engine is GPU first (CLAUDE.md, "Working rules").
- Migration: nothing to change.

## 0.110 (2026-12-06): no line of the interface under a unit thick

- The interface's frames (a switch's box, the focus mark, the spotlight) and a panel's edge are never drawn thinner than one unit: a small interface (`ui_set_scale` 0.5 to 0.7) on a 1080p screen drew lines under a pixel wide, and the rasteriser kept some sides of a box and dropped others. No change for a game.

## 0.109 (2026-12-06): a titled panel's title row in ui_last_box

- `ui_last_box` just after a panel with a title opened gives its title row (it gave the thin rule under the title), so a caller can draw an icon in the title. No change for a game.

## 0.108 (2026-12-06): pieces that teach

- May: **pieces that teach** (`ui/ui_teach.h`; lab UI TEACH, group ui; test `ui_teach`): `ui_tip(ui, text)` gives the piece placed just before a hover tip (after `UI_TIP_DELAY` of the pointer resting on it, or while the keys' focus is on it; placed beside it, clear of the other panels; the words copied); `ui_more(ui, label)` is a row that opens and closes a section, kept open by the Ui (`ui_more_set`, `ui_more_is_open`); `ui_spotlight(ui, label)` lights up a piece, a readout or a panel by its label or title with a pulsing frame over everything (`ui_spotlight_box`); `ui_coach(ui, &card)` draws one step of a guided tour beside the lit-up piece (a step bar, a title, words, a task whose mark ticks when done, BACK / NEXT / END TOUR and an optional button of the caller's; the words in a `UiCoachWords` table) and returns what was pressed; `ui_card_button` is a tall button with a line of smaller words and a badge; `ui_last_box` gives the last piece's box. The `Ui` struct is larger (the state these keep). No change for a game.

## 0.107 (2026-12-06): panels a person moves and folds; the interface's size

- May: **panels a person arranges** (`ui/ui.h`; lab UI PANELS, group ui; test `ui_panel`): `ui_panel_begin_movable(ui, &place, anchor, mx, my, width, title)` opens a panel whose title row is a handle (dragged, the panel follows the pointer, kept inside the picture) with a fold mark at its right end (a click or confirm folds it to its title and opens it again); it returns false while folded, and the caller's `UiPanelPlace` (a move from the anchor, folded or not) is written only in a tick's pass. `ui_set_scale` / `ui_scale`: the interface's own size, 0.5 .. 2, times the large HUD's. No change for a game.

## 0.106 (2026-12-06): instances at speed in a Debug build

- A Debug build (`PERDIA_ENGINE_FAST_DEBUG`, on by default) compiles `render3d/depth3d_mesh.c` and `depth3d_cull.c` at -O2 too: a host drawing tens of thousands of instances a frame paid for each call at -O0 with the sanitizers (20,000 points: 32 ms a frame, now 24). No change for a game.

## 0.105 (2026-12-06): no clang warning from the graphs

- `ui/ui_graph.c` counts a grid's lines with a whole number (clang's -Wenum-float-conversion and a float loop counter). No change for a game.

## 0.104 (2026-12-06): host settings: an options screen like a game's

- May: **host settings** (`core/host_settings.h`; lab HOST SETTINGS, group ui; test `host_settings`). A host keeps a `HostSettings` (fullscreen, vsync on/off/mailbox, the monitor, the scene at most 1080p, bloom, a quality preset LOW..ULTRA, large text, reduced flashing) as `settings.cfg` in the program's own folder (`host_settings_load` / `_save`, the text through `host_settings_write` / `_parse`) and puts it into force with `host_settings_apply` (the window, the present mode, the renderer, the `Ui`); `host_settings_desc` opens the window on the saved monitor, fullscreen. `ui/ui_settings.h`: ready-made DISPLAY, GRAPHICS and ACCESS pages for a `UiScreen`, their words in a replaceable `UiSettingsWords` table. `depth3_scene_quality` turns the preset into the lit scene's shadow map, cube map and ground detail (HIGH is unchanged). `core/host.h`: `HostDesc.display`, `host_set_vsync`, `host_set_display`, `host_present_mode`, `host_display_id`. `render/renderer.h`: `renderer_set_bloom`, `renderer_set_cap_1080`. `systems/kvfile.c` is in the library `perdia`, with `kv_pref_path_in(org, app, ...)` for hosts.
- No warning in an optimised build from `ui/ui_graph.c` (a series' latest values zeroed first).
- Migration: Must, only for a caller of the window opener: `host_pick_display()` takes a monitor number (`host_pick_display(0)`: as before), and `host_open_window_and_gpu(title, w, h, focusable, out)` takes a monitor number before `out` (0: as before). A game changes nothing (`kv_pref_path` is unchanged, now in `systems/kvfile_pref.c`).

## 0.103 (2026-12-06): a host's shaders copied in order

- **A fresh build of a host in a project of its own no longer stops** with "No rule to make target .../shaders/shape.vert.spv"
  (Makefiles): `perdia_add_host ... SHADERS` copied the engine's compiled shaders without waiting for the target that
  compiles them (`perdia_shaders`, in the engine's folder). No change for a game.

## 0.102 (2026-12-06): GPU compute; a host's own shaders

- May: **GPU compute** (`render/gpu_compute.h`; lab COMPUTE, group lit; test `gpu_compute`): compute pipelines from a compiled .comp shader with the caller's counts of
  samplers, read-only/read-write storage textures and buffers, uniform buffers and its group size
  (`gpu_compute_load` / `_release`), one dispatch a compute pass on the frame's command buffer (`gpu_compute_dispatch`:
  false and nothing done with no GPU), 2D and 3D textures compute shaders write and any shader samples
  (`gpu_compute_texture_2d` / `_3d` / `_release`, `gpu_compute_texture_sprite` for the 2D batch), storage buffers
  (`gpu_compute_buffer`). The GPU ledger counts compute pipelines as a kind of their own (`GPU_KIND_COMPUTE`,
  `gpu_create_compute_pipeline` / `gpu_release_compute_pipeline`); its log line gains "N compute".
  `render/shader.h`: `shader_read`, the compiled file for another kind of GPU object.
- May: **a host's own shaders**: .comp shaders compile like the others (`perdia_add_shader`, compute stage on macOS); `perdia_add_host` takes
  `SHADER_SOURCES`, a host's own .vert/.frag/.comp compiled into `<build>/<FOLDER>/shaders/`; a project outside the engine
  builds hosts alone with `PERDIA_GAMES` empty (`tests/data/outside_host`, test `engine.outside_host`).
- Migration: nothing to change. A game that writes `GPU_KIND_COUNT`-sized tables, or parses the ledger's log line,
  sees one more kind ("compute pipeline") and ", N compute" after the pipelines; `GPU_LEDGER_LINE_LEN` is 288.

## 0.101 (2026-12-06): volumes in the lit pass

- May: **volumes in the lit pass** (`render3d/depth3d_volume.h`; lab VOLUME, group lit; test `depth3d_volume`). `depth3_volume(d, &v)` between depth3_begin and
  depth3_end draws a box (centre, Basis3 axes, half sizes) filled by a caller-owned 3D texture
  (`DEPTH3_VOLUME_FORMAT`, RGBA16F: rgb light per unit length, a extinction per unit length), scaled by
  brightness and density, ray-marched front to back (early stop, dithered start), cut off at the opaque
  depth, the eye outside or inside the box; up to `DEPTH3_MAX_VOLUMES` (8) a frame, drawn far to near with the
  blended quads, under bloom and tone mapping. `depth3_volume_texture_create` / `_release` / `_upload` make, free
  and fill such a texture (sampled; writable by a compute shader where the GPU allows). Volumes are their own light:
  not lit by the sun or lamps, no shadow.
  Migration: nothing to change (Depth3 gained the fields volume, volume_count and volume_dropped).

## 0.100 (2026-12-06): graphs in the interface

- May: **graphs in the interface** (`ui/ui_graph.h`; lab GRAPH, group ui; test `ui_graph`). `UiSeries` is a fixed ring buffer of the last 512 samples of a number
  (`ui_series_push` / `_clear` / `_at` / `_latest` / `_range`, no heap, no pointer); `ui_graph` draws one or more series against
  time in a panel row (the label, the latest values, faint grid lines at nice numbers with their values, the zero
  line), `ui_plot_xy` one series against another as a fading trail (a phase portrait), both auto-ranging when
  min >= max (`ui_graph_nice_step` / `ui_graph_nice_range`, pure). Reading pieces: called from both passes like the
  others. Migration: nothing to change; include "ui/ui_graph.h" to use them.

## 0.99 (2026-12-05): no skin through a skirt at the hips; the engine names no game

- **No skin shows through a skirt at the hips** (`render3d/skin3d_human.c`; test `skin3d`). Under the cloth the top of a thigh was drawn at its true width, as wide as the skirt there, and came through it as patches of skin when the leg swung. A skirt's wearer now has the top of each thigh drawn at 40 % of its width (nobody sees it), widening to its own width towards the hem. A walk showed 514 thigh points outside the cloth, now none (measured by the test, each point against the skirt's outline at its height). No change for a game.
- No change for a game: **the engine names no game built on it** (decided 2026-12-05). Which games run on an engine is each game's own business: a game says which engine version it needs (`PERDIA_GAME_NEEDS_ENGINE`), the engine says nothing of the games. The README shows the engine's own programs (halls, the labs, the hosts) and its hero clip is cut from them; the pictures and the shots file of an outside game are gone; this file, MIGRATION.md, HANDOVER.md and the comments say "a game" where they named one. The README is the one place that may show and name games (it is the showcase); it shows none for now.

## 0.98 (2026-12-05): a skirt follows the legs

- **A person's skirt follows the legs** (`render3d/skin3d_figure.h`, `skin3d_human.c`; test `skin3d`). Its hem followed each thigh by half, so a stride put the leg through the cloth. Now the cloth takes 30 % of a thigh's swing at the hips and 92 % at the hem, each side its own thigh's and a narrow middle strip shared by both, so it hangs between two striding legs. Walking, no leg point passes the hem at the two finer levels of detail (a new test measures it); running, a few at the longest stride. The same body gives the same vertices with other bone weights. No cloth simulation: the cloth has no lag or swing of its own. No change for a game.

## 0.97 (2026-12-05): no ring in the cloud deck seen from above

- **Looking down through or from inside the cloud deck, a pale ring round the picture's middle is gone** (`assets/shaders/engine_clouds3d_walk.glsl`). Where a ray's crossing of the deck grew long enough for a second look-up of the clouds (a fixed angle from straight down, so a circle on the picture), the second look took a whole octave less at once, and inside the deck the far haze began at once. Both now come in as the two looks part. No change for a game.

## 0.96 (2026-12-05): bare beaches of one width; the sea level right away from the world's top

- **A beach is a strip about 40 m across on any shore** (`render3d/planet_surface3d.h`, test `planet_surface3d`). Its top was 2 m above the sea, 8 m where the ground is flat, so a flat plain a few metres up was sand for kilometres inland. Now the top is the height the ground gains across 40 m (between 1.5 m, the waves' reach, and 4 m), and the sand fades into the land just above it. `planet_surface3_sand` (new) is the one answer to "is this sand?": the sample's colour and kind of ground use it (no grass blades drawn on sand-coloured ground), and so does `flora3_surface_rule`, which called everything under 2.5 % of the relief sandy: low plains now grow grass, hedges and woods, nothing stands on a beach, and palms stand behind it. The same seed gives different colours near the shore and different plants on low ground.
  May: a game's own rule or keep-out asks `planet_surface3_sand`.
- **The sea's near mesh curves about the world's top, not about the eye** (`render3d/depth3d_water.h`: `Depth3Water.curve_fixed`, `curve_x`, `curve_z`; `depth3_sea_near` sets them; test `depth3d_sea`). With the eye some kilometres from the top (a game that keeps the world turned below a town) the water was drawn too high by the eye's distance squared over twice the radius: 12 m at 6 km on a planet of 1,500 km, flooding the shore. The shaders' block `Water` has one more row (`curve_top`).
  Must (a game with its own pipeline on `engine_water3d.glsl`): none; the block is filled by the engine. May: a game's own curved water sets `curve_fixed`.

## 0.95 (2026-12-04): the cloud deck seen from above

- **The cloud deck seen from above** (`render3d/depth3d_clouds.h`, lab CLOUDS, test `depth3d_clouds`). A few kilometres above a scattered deck the picture was a flat, dithered grey; now white single clouds with clear gaps and their shadows on the ground. Coverage has two layers: the weather's share of cloud (`depth3_clouds_share`) and single clouds in it (`Depth3Clouds.cell`, 2 km), which far away blend into that share. The walk starts where the ray crosses the deck (`depth3_clouds_segment`), reads a few noise look-ups and takes many cheap steps between them, shades each cloud's far side, and swaps the 4x4 dither for interleaved gradient noise. Whiter tops; the default deck is 1.5 to 3.2 km, density 0.006. The coverage pattern differs for the same seed. Cost at 4K (rough, a shared GPU): about 1 ms from orbit, 0.5 ms on the ground, 2.4 to 3.4 ms 10 km above, 2.5 ms inside (was 4 to 5).
  May: set `clouds.cell` for larger or smaller single clouds; a game that pinned coverage values or relied on the old 4 km top updates them.

## 0.94 (2026-12-04): close-up detail on a planet's ground; beaches in metres

- **Close-up detail on a planet's ground, all procedural** (`render3d/depth3d_ground.h`, fps part, lab GROUND DETAIL, test `depth3d_ground`). A vertex names a kind of natural ground (sand, soil, grass, forest floor, rock, snow, blended in that order) in its `see_through` below 0 (`depth3_ground_code`; still solid, no vertex growth). The lit pass draws per pixel (`engine_ground3d.glsl`, the lit fragment shader's fourth block `Ground`): octaves of 3D noise with their gradients for colour and relief, a speckle of grains and blades, fields with crops, furrows and hedges, sand ripples, rock strata and cracks, and rock on steep faces, each faded by the pixel's footprint. It is anchored to the planet's frame (`depth3_ground_place`, called by `planet3_draw`) round a pattern origin snapped to 4,096 m. `Depth3Scene.ground` is the look (`depth3_ground_default`; strength 0: off). About 0.8 to 1.3 ms at 4K with the ground filling the screen. `Planet3Sample.ground` is new; `planet_surface3_sample` writes it and adds micro relief down to half a metre near the eye. Its beach is a band 2 to 8 m above the sea (flatter: wider), no longer 2.5 % of the relief, so low coastal plains are meadow, fields and wood. `DEPTH3_LIT_FRAGMENT_BLOCKS` is 4.
  May: a game's own `Planet3Surface` sets `out->ground` to give its ground detail; a game sets `scene.ground.strength = 0` to turn it off. Must (a game with its own pipeline on `engine_depth3d.frag`): take the shader from `depth3_load_lit_fragment`.

## 0.93 (2026-12-04): nature across a planet

- **Nature across a planet** (`render3d/flora3d.h`, fps part, lab FOREST, test `flora3d`). Forests, trees, bushes, rocks, grass, and fields with hedgerows round a town, all procedural and drawn thousands at a time by instancing. Cells by direction on a warped cube sphere, placement a pure function of the seed (a caller's rule, ground and per-kind keep-out; `flora3_surface_rule` for a `PlanetSurface3`: woods in clumps on gentle green ground, species by warmth and height, rocks on steep and high ground), levels NEAR, MID, FULL and THIN that fade into each other, cells built as jobs into fixed pools. `flora3_tint` colours a planet's ground to match. Cost and memory measured roughly on a busy machine: about 140 MB of GPU memory for the far pool by default (240 MB for forests to the horizon), frames of 6 to 16 ms at 4K with spikes; to be measured on a quiet machine.
  May: draw a planet's countryside with `flora3_init` / `flora3_update` / `flora3_draw` before `depth3_end_casters`, and call `flora3_tint` in its surface function.

## 0.92 (2026-12-04): fixed a lost GPU with skinned models

- **Fixed: a lost GPU (VK_ERROR_DEVICE_LOST) with skinned models since 0.90.** The lit pixel shader reads the sea's block (`render3d/depth3d_sea.h`) in every pixel, but the skinned models' pipeline (`render3d/skin3d.h`) still declared the shader's old two blocks: every skinned pixel read a descriptor never written, and the GPU was reset as soon as people or animals were in view, with or without a sea. Every pipeline now gets the shader from `depth3_load_lit_fragment` (its counts in `DEPTH3_LIT_FRAGMENT_*`, checked against the compiled shader by a test). Hard caps besides: the lights' lists on the GPU never loop past `LAMP_MAX` or their buffer; the sea's near mesh passes `depth3_sea_near_sane` or is refused (logged once, counted in `Depth3.sea_refused`, the sea then shaded alone), and an eye more than 100 km off the world's top gets none.
  May: read `Depth3.sea_refused` to see if a near sea mesh was ever refused. Must: nothing (a game that drew skinned models on 0.90 or 0.91 hung; it now works unchanged).

## 0.91 (2026-12-04): a planet's cloud deck

- **A planet's cloud deck** (`render3d/depth3d_clouds.h`, `Depth3Air.clouds`, lab CLOUDS, test `depth3d_clouds`). Clouds between two heights round a planet, drawn from orbit (weather systems lit through the air, red at the terminator, dark by night), from inside (a fog) and from below (darker bases, gold undersides at sunset), with their shadows on the ground. Coverage is 3D value noise in the planet's frame, sliding with a wind times the scene's time; `cover` runs from 0 (clear) to 1 (overcast). With the deck on, the ground's sky also gets the twilight's glow and stars by night, and its old flat cloud layer (`cloud_cover`) is off. CPU copies: `depth3_clouds_cover`, `_density`, `_cover_at`, `_sun`. The fragment uniform block grows by 8 rows (1920 bytes). Cost (measured roughly on a busy machine, at 4K): about 0.5 ms from orbit, 1.5 ms on the ground, 4 to 5 ms inside the deck.
  May: `depth3_clouds_default(&scene.air.clouds)` after `depth3_air_default`, `depth3_clouds_turn` with the planet's axes, then drive `cover` and `wind` over time.

## 0.90 (2026-12-04): a planet's sea from orbit to the beach

- **A planet's sea from orbit to the beach** (`render3d/depth3d_sea.h`, lab PLANET SEA, test `depth3d_sea`). `planet_surface3_set_seabed` gives a planet's sea a floor (a shelf along the coasts, then a slope down to the depth asked, within the relief; land heights, colours and sites unchanged; `planet_surface3_water_depth`). A `Depth3Sea` drawn with `depth3_sea_draw` shades every lit pixel below sea level as seen through the water (seabed dimmed by depth, turquoise shallows to deep blue, shore foam, wet sand, no seam at the coast) and adds the surface (sky reflection, a sun glint widened by the waves too small to see, none at night) beyond a near water mesh: the water's rings drawn surface only (`Depth3Water.surface_only`, `fade_from`, `fade_to`: new fields, zero keeps the old water). The lit pixel shader has a third uniform block (Sea, slot 2), pushed by `depth3_bind_lit`.
  May: a planet game turns on a seabed and draws a `Depth3Sea` (`depth3_sea_init` once, `depth3_sea_draw` each frame) in place of a flat painted sea.

## 0.89 (2026-12-04): skinned, animated people and animals

- **Skinned, animated people and animals in the lit pass.** `render3d/skin3d.h` (prefix `skin3_`): skeletons, poses as quaternions, meshes whose vertices follow up to four bones, drawn on the GPU (`engine_depth3d_skin.vert`, `engine_shadow3d_skin.vert`): the frame's poses and palettes in one storage buffer, each mesh's copies in one instanced draw, each copy with its own or a shared pose, culled per pass, shadows cast. `render3d/skin3d_figure.h`: people (`Skin3Body`: height, build, sex, age, hair, clothes) and dogs, cats, horses and deer (`Skin3Beast`) generated at three levels of detail, coloured per copy by a palette from a seed. `render3d/skin3d_gait.h`: walk, run, idle and sit or graze from a gait and a phase, mixed by speed. Lab PEOPLE, test `skin3d`.
  May: draw people and animals with `skin3_human_build` / `skin3_beast_build`, `skin3_mesh_init`, and each frame `skin3_human_pose`, `skin3_put_pose`, `skin3_put_palette`, `skin3_draw`. Must: nothing (the `Depth3` struct gains two fields, `skin` and `skin_count`).

## 0.88 (2026-12-04): life on a town's streets

- **Life on a town's streets** (`systems/traffic.h`, core part; `render3d/traffic3d.h`, fps part; lab STREETS, test `traffic`). `traffic_init` fills a `CityPlan`'s streets in fixed pools (2000 vehicles, 5000 people). Vehicles drive in lanes on the right or the left, keep their distance (the intelligent-driver rule and a hard gap), give way at junctions (the bigger road, then the longest wait; ways that don't cross go together; never blocking the box), are routed by Dijkstra, park on residential streets, and come and go by a demand curve (rush hours). People with a home and a workplace walk their day's trips door to door. Full simulation near an eye, coarse farther away; the same seed and steps give the same streets. `traffic3_draw` draws six procedural bodies and rigid walking figures in a `Town3`'s place, with levels of detail and lights by night; `Traffic3Desc.draw_person` lets other figures replace them. Labs: `demo_seconds` 600.
  May: a game with a town calls `traffic_init`, then `traffic_step` each tick and `traffic3_draw` after `town3_draw`.

## 0.87 (2026-12-04): a camera clear of buildings

- **A camera clear of buildings: town solids and planet-camera obstacles.** `render3d/town3d.h` gains a town's SOLIDS (pure, no GPU, `town3d_solids.c`): each building's masses as boxes cut by their roofs' slopes, its chimneys, plant, stacks and tanks as boxes, in a grid; `town3_height_at` (the highest point at a place), `town3_ray` (the first face a ray meets), `town3_solids_height` (exact, or a smooth cover with a spread), and `town3_solids_make` to make them from a join alone for a game's rules; a `Town3` makes its own (`Town3.solids`). `render3d/planet_cam3d.h`: an optional `obstacles` callback in `PlanetCam3Ground` (with `obstacle_top`, `obstacle_step`, `obstacle_clear`, `obstacle_rise`): the pick finds roofs and walls, so a zoom goes toward the roof and a grab drags the building, and `planet_cam3_pose` lifts the eye straight up over the obstacles' cover, climbing a ramp rather than jumping, never inside, without changing the camera's numbers. Lab: TOWN CAMERA.
  May: give the planet camera a town's solids as its obstacles (`town3_solids_height` in a `PlanetCam3ObstacleFn`).
  Must: a `PlanetCam3Ground` written as a positional initializer (`{ fn, ctx, top }`) becomes a designated one (`{ .ground = fn, .ctx = ctx, .top = top }`), or `-Wextra` warns of the new fields.

## 0.86 (2026-12-04): clang-tidy clean for the world generators

- **clang-tidy clean for the world generators.** `planet_surface3d`, `cityplan`, `building3d` and `town3d` pass the tidy target: their float loop counters are integer-counted loops (each float the same value as before, so the same seed gives the same bytes), and the analyzer's bounds are explicit (the city grid's cells clamped on the int; a junction that could not be made never becomes a road's end). Fixed: a terrace on a lot too narrow for a door read its front paths from an array never written; it now has none, and `test_building3d` checks every path leads to a door. `test_building3d` is in the engine's test list again (a merge had dropped it).
  May: nothing to change in a game.

## 0.85 (2026-12-04): a town drawn in the lit pass with levels of detail

- **A town drawn in the lit pass with levels of detail** (`render3d/town3d.h`, fps part, lab TOWN, test `town3d`). `town3_init(&town, d, &plan, &desc)` turns a `CityPlan` into a town seen from 25 km up to its pavements. The join (`town3_join`, pure): every lot with a building becomes a `Building3Lot`; semi-detached halves pair into one SEMI, terraced runs become rows of up to 8, attached shops parades of up to 4, a church, hall or school keeps its kind; parks, the square, car parks and allotments get none; shared fences are marked once. The ground (lots by use, carriageways, kerbed pavements, centre lines, the paved square) in square chunks; every building's FAR mesh merged per chunk, built as jobs on `desc.jobs`; MID and NEAR meshes for the buildings near the eye in fixed pools (`near_slots`, `mid_slots`), chosen with hysteresis (`town3_level_choose`), built as jobs and uploaded within `upload_vertices` a frame, a building never vanishing while a finer mesh is built. Lamp posts and street and park trees; `town3_draw(t, d, night)` lights the nearest `desc.lights` lamps by night. Placement by an origin and a yaw (`town3_place`, `town3_to_town`, `town3_to_world`) and an optional `drop` that bends a flat town onto a sphere. Fixed caller-owned memory (a `Town3` is about 4 MB: static); `town3_release` takes its jobs out of the queue first. `Building3Lot.civic` (`Building3Civic`) lets a civic lot name its kind (0: the seed chooses, as before).
  May: a game that streamed its town's lots and roads as polygons each frame draws it with `town3_init`, `town3_update` and `town3_draw` instead.

## 0.84 (2026-12-04): buildings that look real, from a lot and a use

- **Buildings that look real, from a lot and a use** (`render3d/building3d.h`, fps part, lab BUILDINGS, test `building3d`). `building3_plan` turns a `Building3Lot` (a polygon of up to 8 corners on a flat plane, its frontage edge, its ground height, a seed) and a `Building3Use` into a `Building3Spec`: detached and semi-detached houses, terraced rows, apartment blocks, shops with flats above, offices, civic buildings (hall, school, church), workshops, warehouses and heavy industry, by real rules (setbacks, storey heights, masses, roofs and features: bay windows, porches, dormers, shopfronts and awnings, balconies, loading docks, stacks, tanks and silos; fences, walls and hedges). `building3_mesh` writes its flat-shaded `Depth3Vertex` triangles in world metres at NEAR (real window openings with reveals, frames, glazing bars and sills), MID (flat panes) or FAR (masses and roofs); each level has a vertex budget it never exceeds, the caller's capacity is never overrun, and panes glow only by night (`depth3_material_night`). `building3_mesh_size`, `building3_bounds`, `building3_eaves_height` and `building3_ridge_height` help a game cull and place.
  May: a game that draws towns plans each lot once and keeps its meshes (`depth3_mesh_init`), choosing NEAR, MID or FAR by distance.

## 0.83 (2026-12-04): a town's plan from a seed

- **A town's plan from a seed** (`systems/cityplan.h`, core part, lab CITY PLAN, test `cityplan`). `cityplan_generate(&desc, &plan)` lays out a town as data, in metres on a flat local plane (x east, z north, the centre at the origin): roads (a planar graph of junctions and segments with a kind: main road, high street, street, lane, industrial road, footpath; carriageway and pavement widths), the blocks they enclose, and lots (convex polygons fronting one road, each with one of 16 uses: detached, semi-detached, terrace, apartments, shop, office, church, hall, school, light industry, warehouse, heavy industry, park, square, car park, allotment; storeys, a setback, shared walls and a seed of its own). The town grows as a real one did: a market place with its church and hall; main roads to other towns (`desc.arrivals`), the high street through the core; an old core of irregular streets; grids, then curved streets and cul-de-sacs; industry at the edge (towards `desc.coast`); parks and schools spread out. Lot sizes are real ones; density and height fall outward. The caller's `height` and `water` callbacks keep streets off water and steep ground. Fixed pools in a caller-owned `CityPlan` (about 4 MB: static); a full pool stops that kind and sets a bit in `plan.full`. `cityplan_road_at` and `cityplan_lot_at` answer "what is here?". The same seed gives the same bytes.
  May: a game lays a town out with `cityplan_generate` and builds on its lots.

## 0.82 (2026-12-04): a map-style camera over a planet

- **A map-style camera over a planet** (`render3d/planet_cam3d.h`, 3d part, lab PLANET CAMERA, test `planet_cam3d`). `PlanetCam3` is a plain value: a target direction on the ground, a distance (log scale, metres to radii), a heading and a tilt allowed only when low (`PlanetCam3Limits`, `planet_cam3_limits_default`). It flies as a map program does: `planet_cam3_grab_begin`/`_move`/`_end` keep the grabbed ground point under the pointer (off the planet it pans), `planet_cam3_zoom_at` zooms toward the pointer, `planet_cam3_orbit` turns and tilts about the target, `planet_cam3_fly` pans and zooms by keys or pad at a speed that grows with the height, and `planet_cam3_settle` keeps the eye a clearance above the ground. The ground is a callback with the planet's largest radius as a bound (`PlanetCam3Ground`), so no `Planet3` is needed. Picking is in doubles: `planet_cam3_ray`, `planet_cam3_project`, `planet_cam3_pick` (bounding sphere, march, bisection). `planet_cam3_pose` gives the eye and its basis in doubles, and `planet_cam3_lat_lon` feeds `planet3_turn_below` (a mirror: in the planet's frame the pose's right is cross(forward, up)).
  May: a world observer or map view uses `PlanetCam3` instead of a camera of its own.

## 0.81 (2026-12-04): a planet's ground in the library, with flat places for towns

- **A planet's ground in the library, with flat places for towns** (`render3d/planet_surface3d.h`, lab PLANET SURFACE, test `planet_surface3d`). The seeded planet surface `perdia_gen` and `perdia_view` draw is now the library's `PlanetSurface3` (`planet_surface3_init`, `planet_surface3_sample` as a `Planet3Surface`), so a game can use it; the same seed gives the same bytes. A game's rules ask it questions in doubles: `planet_surface3_height`, `_ground_radius`, `_natural_height`, `_is_sea`, `_slope`. It holds up to 32 sites (`planet_surface3_add_site`): a circle of perfectly flat ground and a smooth ring back to the terrain, with no step or seam; `planet_surface3_site_weight` says where a site is flat. `planet_surface3_find_sites` finds town places from a seed: on land, above the sea, gentle, near a coast, spread apart. `gen/planet_surface.c` is gone.
  May: build a planet on `PlanetSurface3` and level its towns' ground with sites. Must (a host that compiled `gen/planet_surface.c`): drop it from the host's sources, include `render3d/planet_surface3d.h`, and rename `GenSurface` to `PlanetSurface3`, `gen_surface_init` to `planet_surface3_init` and `gen_surface_sample` to `planet_surface3_sample`.

## 0.80 (2026-12-04): a planet seen from orbit to the street; night lights

- **A planet seen from orbit to the street** (`render3d/depth3d_air.h`, lab PLANET AIR, test `depth3d_air`). `Depth3Scene.air` is a shell of air round a planet (`depth3_air_default`: Earth-like, 60 km thick): the lit pass draws single scattering through it (Rayleigh and haze, the sun's way through the air by Schueler's Chapman approximation; the faces' share at their vertices, the sky's at its pixels; measured within the bench's noise at 4K): the limb glowing against space, the day side hazed blue, sunlight reddened near the terminator, the sky going black with height. The ground's own sky and fog show below `blend_low` (2 km) and give way to the shell's by `blend_high` (25 km); with the air on, the fog's height is measured from the planet's surface and without its 500 m cap on the eye, and the planet's shadow darkens slopes facing a sun under their horizon. `depth3_end` fits the scene to the eye's height each frame: sun shadows off above `shadow_height` (3 km), the sky box pushed beyond the planet; the sky's reflection cube is drawn again every 9 % of height. A planet sky's clouds no longer show overhead once the eye is above their layer. CPU copies of the arithmetic: `depth3_air_altitude`, `_space`, `_sunlight` (the sunlight's colour at a place), `_light`, `_night`. Faces can glow by night only: `depth3_material_night(code)` (`DEPTH3_CODE_NIGHT`, 2^21, above every shine and surface number; `depth3_material_is_night`). The lit pass's vertex uniform block grows (`Depth3VertexUniforms`, 320 bytes; the fragment block 1792): a game with its own lit vertex shader declares the new rows or keeps reading only the first 13. **Must:** a `Planet3Surface` is now `void (*)(const void *ctx, DVec3 dir, double detail, Planet3Sample *out)`: write `out->height` and `out->albedo` where it wrote `*height` and `*albedo` (the planet pre-fills a sample: height 0, grey, no glow); `out->glow` is new (the vertex's emissive; `Planet3Desc.glow` its colour, 0: the albedo's), and code that calls a surface itself passes a `Planet3Sample`.
- No change for a game: the engine, halls, labs, the starter and the tests build with no warnings with clang on Linux as with GCC (`-Wenum-float-conversion`: an anonymous enum constant met a float or double; it is now cast to that type first, so every result is the same); and `nav3d_why_stand` on a map never built returns `NAV3D_WHY_OUTSIDE` before it works out a column (it divided 0 by 0 and cast the NaN to `int`, which clang's UBSan reports).
- No change for a game: the README's "Make a game" picture is the lit starter's title as a new game shows it (`MY GAME`, the interface's words included: `PERDIA_SNAP_HUD=ui` in `docs/media/shots-new-game.cfg`), not the old arcade starter's.
- No change for a game: the README is a showcase (the layout of docs/README_STANDARD.md, section 5, shared with PerDia Arcade Engine's): a hero clip, a showreel, one part for each capability with a clip or still, the labs, tools and tests, how to make a game, how it is organised, status. Its media are made by `tools/capture_media.py` from `docs/media/shots-{halls,labs,view,showreel,new-game}.cfg`; the tool gains the `args:` token, which starts a host program (`perdia_view`) with command-line arguments and records through its own `--rec` (numbered BMP frames), so a shot of a host and a `join` of parts from several programs and repositories are made like any other. `tools/make_intro.py` and `docs/media/intro.cfg` are removed (one tool makes the media); `docs/README-3D.md` is folded into the README; DEVELOPERS.md says how to make the media.
- No change for a game: four more labs that belong to the arcade engine are removed (DVEC3, TRACKPAD, ROUTES and LAUNCH LINES); the headers that quoted them keep their examples as text.

## 0.79 (2026-12-04): the 2D and projected examples and labs are gone

- The 2D and projected example games (sample, arena, rooms, orbit), 17 labs of the 2D and projected parts, cookbook-2d, cookbook-projected and chapter 06 are removed (they live on in PerDia Arcade Engine). The default build is halls and labs; the engine's shared tests are built with halls (ctest names `halls.<test>`). The starter is a lit template (a walk through one room). Lab groups `core` and `input` are `basics` and `controls`. **Must:** a game's `PERDIA_GAMES` should name `halls` first; a game that took `sample` as its template starts from `starter/` or `halls/`; ctest names `sample.*`, `arena.*`, `rooms.*` and `orbit.*` are gone.

## 0.78 (2026-12-04): labs as one file, with groups

- Labs: a lab is one file (`labs/game/lab_<name>.c`) ending in `LAB_DEFINE(name, Type, title, line, group, check)`; `labs/game.cmake` globs `game/lab_*.c` and writes the table. `labs.def`, `lab_headers.h` and the `LabState` union are gone; the state lives in one arena (`LAB_STATE_BYTES`). Every lab has a group (core, ui, input, save, sound, 2d, lit, flight, world): tests `labs.<group>`, `PERDIA_LAB=group:<g>`, `PERDIA_LAB_GROUP=<g>`, headings in the L list. Each lab's own checks moved into its file; `labs.labs` tests the framework. Must: none for games; `lab_gpu.h` is now `labs_gpu.h`.

## 0.77 (2026-12-04): test tiers and a quiet check

- Test tiers: tests over a second and the document and generated-file checks carry the ctest label `slow` (`ctest -LE slow` is the quick tier). `tools/check.sh <build> [quick|full]` builds, runs ctest on every core and prints only warnings, failing tests and one summary line. A game lists its slow tests in the optional `PERDIA_GAME_SLOW_TESTS` (game.cmake). ccache is used when installed (`PERDIA_CCACHE=OFF` stops it). `CMakePresets.json` has `quick` and `full` test presets. Test `engine.test_tiers`. Must: none.

## 0.76 (2026-12-04): what the first game needed: units, projectiles, a pack, a slot list, rig pieces, the world toolset's gaps

All of it came from a game's workarounds; each part has a test and a lab.

- **Walkers fire from range and keep their distance:** `Walker3Config.fire_range`, `keep_distance`, `retreat_speed` and `muzzle_ahead`, a `WALKER3_EV_FIRE` event with `muzzle` and `aim` (the retreat is walked by the mind, on the map). `Walker3.walk` turns by the body's motion along its facing and runs back when it moves backwards. A walker's hit box is `box_half_x`, `box_half_z` and a centre offset, turned with the walker (`walkers3_box`). New `mech3_pose_strike` and `Mech3Pose.strike` for a blow from close. Lab WALKERS. **Must:** replace `Walker3Config.box_half` with `box_half_x` and `box_half_z`; a kind that fires from range sets `fire_range` and handles `WALKER3_EV_FIRE` where it handled `HIT`; a game that reads `Walker3Event` positionally should use designated initialisers.
- **Projectiles 3D** (`systems/projectiles3d.h`): shots that fly. A fixed pool of 64 points, each stepped every tick as a line through the game's trace callback, then its target callback; kinds with speed, life, radius and stand-off in a `Projectiles3Config`; the endings (HIT a body, BURST the level, EXPIRED) reach the game's event callback. Damage and blasts are the game's. Lab PROJECTILES.
- **Units that stand and turn, units that hover, one numbering for targets** (`systems/units3d.h`, `systems/targets3d.h`): turret-like and drone-like units with the walkers' kind of events (spotted, fire with muzzle and aim, hurt, died) and a muzzle callback; `Targets3` addresses walkers and units by one number. `events3_units` and `EVENTS3_UNITS` in `systems/events3d.h`. Lab UNITS.
- **The pack** (`ui/pack.h`, `ui/pack_draw.h`): slots with a kind, a param and a count; stacking to a limit; the cursor, use, drop and close of its screen reported to the game as results; an item as one number (`pack_code`); the grid drawn in a style the game sets. Lab PACK.
- **Save slots:** `ui/slot_list.h` and `states/slots.c` are the engine's list of save slots: NEW (a used slot asks "overwrite?", NO first) and LOAD (a refused row says why), keys, pad and pointer, in the theme; `FRONT_ROUTE_SLOTS`, `STATE_SLOTS`, hooks `GAME_SLOTS_OPEN`, `GAME_SLOTS_CHOSEN` and `GAME_PLAY_LEAVES`; `PERDIA_SCENE=slots`. `systems/slots.h`: words in a slot (`slot_data_set_str` / `_get_str`; `format = 2` only when a slot has words), two game numbers in `SlotSummary`, a filter on `slot_latest` / `save_slots_continue`, a first slot number; `SLOT_TEXT_MAX` is 6144. `core/events.h`: `EVT_MENU_MOVE`, `_PICK`, `_DENIED`, `_BACK` with the menus' sounds. Lab SLOT LIST. **Must:** `save_slots_init` gains `first` before `count` (0 keeps the old numbering); `slot_latest(list, count, accept, user)` and `save_slots_continue(s, accept, user)` take a filter (NULL, NULL); `slot_summary_make` takes the keys (NULL); `SlotData` has `string_count` and `strings` where `spare` was.
- **The world toolset:** the pickups' want callback is given the pickup's index, `pickups3_take` and `pickups3_remove` act by index, and a pickup gone for good gives its slot back; `brush3_top_at` and `brushgrid3_floors` answer the walking map's floors question from the brush grid; `systems/effects.h` keeps named timed effects (lab EFFECTS); the hook `GAME_BETWEEN_TICKS(world)` is called after every tick of play and the attract demo and when play is left for the title; `GAME_STARTED_UP` is handed a throwaway profile's folder, not writable, in an unattended run with `PERDIA_SAVE_DIR`. **Must:** a `Pickups3WantFn` gains a `pickup` argument after `body`; a `GAME_STARTED_UP` hook gains a second argument, `bool writable`.
- **Rigs and drawing pieces:** `mech3_burst` rests each part on the floor a `Mech3Floor` callback gives; `Mech3Look` has wear and skin tints; rigs and props leave out a surface that is not loaded and keep their own paint (`depth3_surface_usable`); new `mech3_turret_solid`, `mech3_turret_reach`, `shape_wear`, `shape_bare`, and `ui/hud_parts.h` (strokes, plates, segmented bars, meters). **Must:** `mech3_burst` takes `(Mech3Floor floor_at, const void *user)` where it took `float floor_y` (NULL, NULL for a flat floor at 0, or `mech3_floor_flat`).
- The `engine.bake_font` test runs the files it expects to be refused with core dumps off, so a stale tool cannot open a crash dialog.

## 0.75 (2026-12-04): snapshots: checkpoints and saving mid-level

- New: `systems/snapshot.h`, a running world kept as bytes, for a checkpoint (in memory, put back on a death) and a mid-level
  save (the same bytes in a file, put back by Continue or a quick-load). A game registers plain-data blocks of its World by
  name in a `SnapSet` on the stack (`snap_set_begin`, `snap_set_add`); `snap_encode` writes a header (magic, format, game
  version, a key, the length, a CRC) and each block zero-run encoded with its own CRC-32 (a mostly empty pool costs
  little: `snap_set_bound` sizes a fixed buffer); `snap_decode` is all or nothing, verifying the format, the version
  (older reads, newer is `SNAP_TOO_NEW`), the key (`snap_key`, `snap_key_add`: another level is `SNAP_MISMATCH`), the
  block names, order and sizes, every CRC and the exact length before it writes a byte, and never reads or writes outside
  its buffers. The bytes are this build's layout (a changed struct size is `SNAP_MISMATCH`, not a crash). The file half
  (`snap_save_file` atomic, `snap_load_file`, `snap_delete_file`) is quiet with no path (an unattended run). Pure,
  no malloc: a World may call it. Test `<id>.snapshot`; lab `snapshot`; guide: "Snapshots: checkpoints and saving
  mid-level" (03-rules-and-lists.md). May: nothing changes for an existing game.
- No change for a game: clang-tidy is clean with LLVM 23 (Linux). The tidy target reads the engine's tests (`tests/*.c`)
  only when they are built (`PERDIA_ENGINE_CHECKS`), so a game's own `tidy` no longer fails on them. `.clang-tidy`
  turns off two optional analyzer checks (Padding, EnumCastOutOfRange). Fixed: a one-byte overflow in `lab_level_text`'s
  line wrapping, the settings row bound to `Settings.game[]`, the achievements list clamped to its table, the depth
  pass's model loops safe against a missing model or material, and `sdffont`'s run with no text.
- No change for a game: the screen tests' recorded numbers (`<id>.title`, `<id>.screens_menus`, `<id>.screens_pages`)
  are eight weighted sums of the vertices' numbers compared with a tolerance (`st_sums`, `st_check_recorded` in
  `tests/screen_test.h`), not a hash of rounded values: a rounded value on a rounding boundary changed the hash between
  maths libraries (glibc 2.44's `sinf` against macOS's, on PerDia Orbit's launch screen). One recording holds on Linux
  and macOS; a mismatch names the screen, the case and the sum.
- No change for a game: `perdia_bake_font` (`tools/bake_font.c`) refuses a file that is not a font with a message and
  exit code 1 instead of crashing in stb_truetype (it checks the tag, the table directory, that every table lies inside
  the file, and the fields `stbtt_InitFont` reads); `engine.bake_font` requires exit code 1 for a text file, a cut-off
  table directory and tables past the end of the file.

## 0.74 (2026-12-04): surfaces loaded on worker threads

- May (`render3d/depth3d_surface.h`): `depth3_load_surfaces_begin` loads surfaces on worker threads without holding
  the frame (faces keep their colour and pattern until the first `depth3_begin` that finds all ready uploads them);
  `depth3_surfaces_loading` says whether a load is on its way. `depth3_load_surfaces` runs the same jobs and waits. A
  Debug build optimises `render/texture.c` (PNG decoding). Migration: none; a game that keeps `depth3_surface_loaded`
  from one frame should ask it each frame once it uses `_begin`.
- No change for a game: the engine, its examples and its tests build with zero warnings under GCC 16 (Linux):
  `-Wenum-compare` casts in compile-time checks, `FLT_MAX` as the rings' far limit (`src/render3d/sphere3d.c`),
  `snprintf` lengths checked in tests.

## 0.73 (2026-12-03): the level text format after its first whole level

- May (`systems/level3d_text.h`, docs/level_format.md): keys take numbers (a least and a most), one word of the key's
  OWN list, a name, a quoted text or nothing (a flag); a kind of thing has keys of its own; a text without a key is
  the first text key's. Records without a place (`Level3RecordKind`, `Level3.records`). `light` and `spot` take a
  `name` and the game's `light_keys`. The game's own check between the two passes (`Level3Words.check`,
  `level3_refuse`). `room`: `north`/`south`/`east`/`west <m>`, `roof <m>`, `lintel <d>`; `gap floor|ceil x z sx sz`;
  a `gap`'s own `lintel` and `trim`. New statements `wall`, `ramp`, `repeat`, `define`/`end`, `place`;
  `turn <degrees>` on solids and `steps` (`brush3_turn`).
- May (`systems/nav3d.h`): `nav3d_why_unreached`, `nav3d_why_stand`, `nav3d_why_link`, `nav3d_reason_text`: why a
  place is not reached on the walking map.
- `GAME_FRAME_INPUT` is also called on every drawn frame of the attract demo, with the bot's `Input`.
- The LEVEL TEXT lab shows all of it; `engine.level3d_format`.
- Must (migration, a game that reads levels): `Level3Words.values` / `value_count` are gone: each key that took a
  value word becomes `LEVEL3_KEY_WORD(word, id, LIST)` with its own `Level3Word` list (a WORD key no longer accepts a
  number, a NUMBERS key no longer a word). `Level3Key` rows are written with the macros: `{ "size", KEY_SIZE, 3 }`
  becomes `LEVEL3_KEY_NUMBERS("size", KEY_SIZE, 3, 3)`, a text setting `LEVEL3_KEY_TEXT("title", SET_TITLE)`
  (`LEVEL3_TEXT` is now a `Level3KeyKind`, not a count). `Level3Words.kinds` is `const Level3Kind *`:
  `{ "walker", THING_WALKER, NULL, 0 }` or with its own keys. `LEVEL3_THING_VALUES` is `LEVEL3_MAX_VALUES`. A `Level3`
  with `record_max > 0` needs `records`. `open north|south|east|west` now builds nothing outside the space on that
  side (two rooms side by side share one wall): a room that relied on its floor under a wall of boxes there uses
  `wall ... floor <m>`. New reserved words: `ramp`, `wall`, `repeat`, `define`, `end`, `place`; a game's light key may
  not be `radius`, `color`, `strength`, `dir`, `aim`, `cone`, `name`. A `gap`'s optional height and sill must start as
  numbers. Some mistakes' wording changed (unknown key, counts, word lists).

## 0.72 (2026-12-03): things as good as walls: skins, solids, fittings, machine rigs, a weapon's place in the view

- May: `render3d/depth3d_space.h`: a PATTERN SPACE for streamed faces (`depth3_set_space`): patterns, details and
  textured surfaces placed in a thing's own frame, so they ride with it. One more draw call a run of faces; nothing
  per vertex.
- May: `Props3Skin` in every built prop (crate, barrel, wall panel, pillar, arch, door, rock, health, ammo, lamp
  post): a surface for the body and one for the trim, a size, a shift, a tint. None by default: the look is unchanged.
- May: `props3_<thing>_solid` and `props3_solid_box`: the box that blocks, from the numbers the shape is drawn from.
- May: `render3d/props3d_fittings.h`: console, pipe run, vent, locker, tank, ceiling light (returns its light),
  railing, girder and truss, rubble, hull fragment; each skinnable, each with its solid.
- May: `render3d/shape3d.h`: `shape_chamfer_box_in`, `shape_block_in`, `shape_tube_in`.
- May: `render3d/mech3d.h`: rigs of rigid parts for machines: walker, crawler, turret, drone, strider. One
  `Mech3Pose` (walk, hover, fire, hurt, dead, mix), legs planted by `mech3_ik2` from `mech3_gait_step`,
  `mech3_<rig>_aim`, `Mech3Frames` with the eye and muzzle points, `mech3_<rig>_box`, `mech3_burst` to throw the
  parts apart.
- May: `systems/walker3d.h`: `Walker3Config.box_half`, `.box_height`: a kind's own hit box for `walkers3_box`.
- May: `render3d/viewmodel3d.h`: a first-person weapon's frame (sway, bob, kick, raise, roll) and its muzzle in the
  world.
- Labs: PROPS SKIN, MACHINES, WEAPON VIEW. The labs' baked surfaces are shared (`lab_surface_load`) and gain a fifth.
- Must (migration): nothing for a game that draws through the engine's props; every new field defaults to zero. A
  game that fills a `Props3*` struct or a `Walker3Config` with a POSITIONAL initialiser gains a trailing field (the
  skin; `box_half`, `box_height`): use the `*_default` function or designated initialisers. A game with its own
  vertex shader in place of `engine_depth3d.vert` declares the block `Space` (set 1, binding 1).

## 0.71 (2026-12-03): the lit pass blends, and highlights no longer glitter

- May: **blended quads in the lit pass** (`render3d/depth3d_blend.h`): smoke, fire, beams, flashes and glass, drawn
  after the solids and the water. They are depth-tested, not depth-written, sorted far to near by their centres,
  alpha or added, fogged, lit by the sun's shadow, the ambient light and optionally the lamps, and faded out within
  their `soft` metres of a solid. Their look is worked out in the shader (flat, glow, puff, flame, beam, flash,
  ring); no picture files. Helpers: `depth3_blend_puff`, `_glow`, `_flame`, `_beam`, `_flash`, `_ring`, `_pane`, and
  `depth3_blend_quad`. After `depth3_set_blend`, `shape_veil` and `shape_streak` are blended too. A frame with no
  quad costs nothing. The dither (`depth3_set_see_through`) stays for what casts a shadow. The BLEND lab
  (`PERDIA_LAB=blend`); `engine.depth3d_blend`.
- **Specular anti-aliasing:** `Depth3Scene.specular_aa` (1 in `depth3_scene_default`) widens a highlight where the
  normal changes within a pixel, for shiny faces, textured surfaces and models. The SURFACE lab switches it (W).
- Internal: the pass's default fillers moved to `depth3d_defaults.c`; the water's blending leaves the picture's
  alpha alone.
- Migration: none needed. A game that fills its `Depth3Scene` without `depth3_scene_default` sets
  `scene.specular_aa = 1.0f` to get the anti-aliasing. A game with its own lit-pass fragment shader writing into the
  pass's targets writes `opaque_alpha()` (`engine_lit3d.glsl`) as its alpha, so blended quads fade against it.

## 0.70 (2026-12-03): the interface as a game's own

- May: leave rows off the settings screen with `GAME_SETTINGS_NO_GRAPHICS`, `GAME_SETTINGS_NO_BACKGROUND`,
  `GAME_SETTINGS_NO_CRT` (`settings_rows`, `states/screen_tables.h`); the setting behind a row left out is held at
  its default (`save_settings_hold`).
- May: replace any word the engine's screens print: every heading, row, value, key hint, LOCKED / UNLOCKED is a
  `GAME_WORD_*` of `core/words.h` with the old word as its default (`GAME_WORD_HEAD_*`, `GAME_WORD_ROW_*`,
  `GAME_WORD_SET_*`, `GAME_WORD_ACCESS_*`, `GAME_WORD_CONTROLS_*`, `GAME_WORD_HINT_*`, `GAME_WORD_PLAY`,
  `GAME_WORD_QUIT_TO_TITLE`, `GAME_WORD_VERSION` ...). `engine.words` now fails on a capital word written into
  `src/states/`.
- May: keep one of the ENGINE's stats off the stats page by giving it the label "" (`GAME_WORD_STAT_TOTAL_SCORE`,
  `_BEST_SCORE`, `_DEATHS`, `_BEST_COMBO`, `_EXTRA_LIVES` ...); it is still counted and saved.
- May: `#define GAME_KIND_CAMPAIGN 1`: a third project kind (`PROJECT_CAMPAIGN`, `core/project.h`): PLAY and QUIT TO
  TITLE, the achievements shown, no score tables, name entry or attract demo, the launch screen only with a craft to
  choose. Naming it together with `GAME_KIND_GAME` stops the build.
- May: give an engine sound a new design without files: `GAME_SFX_REDESIGN(MENU_MOVE, { design })` in
  `game/sfx.def` (`sfx_redesigned`, `SFX_ENGINE_COUNT`).
- May: `PERDIA_SNAP_SIZE=1280x720` saves a snapshot run's frames at that size, drawn with that many pixels
  (`snap_parse_size`, `renderer_capture_set_size`, `renderer_capture_size`).
- `UiTheme` gains `row_panel`: the band under each row of HOW TO PLAY (both looks: the blue it always had).
- Fixed: with a theme that frames a menu or numbers its rows, the controls screen's numbers lay over the key table's
  words; the default table now has the menu as wide as the key table (the neon look is unchanged).
- Must (migration): a game that fills a `UiTheme` field by field without `ui_theme_defaults` / `ui_theme_neon` first
  sets `row_panel`. A `game/sfx.def` expanded by a game's own code or tool defines `GAME_SFX_REDESIGN(id, ...)`
  (empty) beside `GAME_SFX`. Code that switches over `ProjectKind` handles `PROJECT_CAMPAIGN`. A `GAME_SCREEN_LAYOUT`
  hook that widened the controls' MENU part to its table for a framed theme may drop that. A game that defined
  `GAME_WORLD_ACHIEVEMENTS` and `GAME_WORD_LEAVE "QUIT TO TITLE"` to pass for a campaign defines
  `GAME_KIND_CAMPAIGN` instead. Nothing else changes for a game that defines none of the new names.
- Examples: unchanged in look and sound; the labs' `sfx.def` redesigns `SFX_MEDAL` (played by no lab) for the test.

## 0.69 (2026-12-03): a level as a text file, read again when it is saved

- May: **a level as a text file** (`systems/level3d_text.h`, `core/filewatch.h`; the format: docs/level_format.md). A
  first-person level is written as text: `box`, `block`, `prism`, `cut` (ramps), `steps`, `room` (floor, ceiling and
  four walls round the space given, with `gap` for doorways and windows and `open` to leave sides out), `default`,
  `origin`, things (`<kind> x y z [yaw] [name] [<key> values]...`), `light`, `spot`, `spawn`, `point`, `area` and
  `set`. Materials, kinds of thing, their keys, value words and settings are the game's own words, handed in as
  tables (`Level3Words`) and mapped to the game's numbers; an unknown word is a mistake with file, line and reason.
  `level3_parse` (a string) and `level3_load` (a file) fill caller-owned arrays through a `Level3`, count what did not
  fit, and leave the level untouched after a mistake (the text is read twice). Each brush has a `Level3Surface` beside
  it (side, top and bottom materials; `level3_surface_material`). `FileWatch` polls one file's time and size and says
  "changed" once for each save that has settled, never for a missing file. The LEVEL TEXT lab
  (`PERDIA_LAB=level_text`, its level `labs/data/lab_level.level`); `engine.level3d_text`.
- Migration: none. A depth game may keep its levels in text files and reload them on save from its draw side.

## 0.68 (2026-12-03): textured surfaces for level geometry

- May: **textured surfaces** (`render3d/depth3d_surface.h`). A face drawn by `depth3_polygon` (or built as
  `Depth3Vertex`, a retained mesh, the ground's materials) may name a SURFACE: colour, relief (a normal picture),
  shine and glow read from pictures per pixel and lit by everything the lit pass has (sun and shadows, clustered lamps
  with highlights, fog, the sky's reflection). No texture coordinates: the shader lays the pictures by world position
  along the face's axis, in metres per repeat (`Depth3SurfaceLook.tile`), so adjoining brushes line up; slanted faces
  blend; the relief is turned with each reading. Up to 32 surfaces, the layers of two array textures with mipmaps,
  drawn in the batch the polygons already use. `depth3_load_surfaces` takes PNG files (colour, relief, shine or
  roughness, glow) or pixels in memory (`Depth3MaterialPixels`, as a model's); a missing colour picture is logged and
  the faces keep their colour and pattern. `depth3_set_surface` (reset by `depth3_begin`), `depth3_material_surface`
  for hand-built vertices, `depth3_surface_set_look`; `texture_array_from_texels` in `render/texture_array.h`. The
  SURFACE lab (`PERDIA_LAB=surface`); `engine.depth3d_surface`.
- Migration: none (`Depth3Vertex` is unchanged; a game that loads no surface draws as before). A surfaced face
  ignores `depth3_set_shine`: its look's `shine` and `gloss` say how it shines.

## 0.67 (2026-12-03): worlds first, and a holographic interface

- Must: a project that wants scores, lives, high scores and the attract demo defines `GAME_KIND_GAME` in its
  game_info.h; without it the engine treats it as a WORLD (decided 2026-12-03: the lit-3D engine is worlds first).
- In a WORLD (`core/project.h`: `project_kind`, `project_is_world`, `project_version_label`): the title's first row
  reads `GAME_WORD_ENTER` ("ENTER"); there is no HIGH SCORES row, hi-score line or name entry, no attract demo, no
  ACHIEVEMENTS row (`GAME_WORLD_ACHIEVEMENTS` keeps it), no launch screen with a single craft; the pause menu's way
  out reads `GAME_WORD_LEAVE` ("LEAVE"). `FrontFlags` gains `world` and `no_achievements`.
- The screens take a HOLOGRAPHIC HUD look by default: near-white, cyan-tinted words in the real font (Inter) on the
  interface layer (no bloom), thin cyan-white lines, a faceted frame round a menu, dim row numbers, a small triangle,
  a faint bar and a slow scan line on the selected row, slanted strokes round a heading, the version in the title's
  corner ("WORLD 0.67" or "VER 0.67"), a steady DEMO label; nothing pulses. `UiTheme` (ui/theme.h) gains `line`,
  `line_dim`, `selector` (`UI_SELECT_HOLO`, `UI_SELECT_CHEVRONS`, `UI_SELECT_BAR`), `frame`, `frame_chamfer`,
  `line_width`, `row_numbers`, `title_effects`, `heading_strokes`, `corner_label`; new `ui_faceted_frame`; thirteen
  `holo_*` tuning numbers. The interface's `ui_init(NULL)` takes the new `ui_style_holo` (assets/styles/holo.style).
- May: a game that wants the old neon arcade look sets `#define GAME_UI_THEME ui_theme_neon` (or calls
  `ui_theme_neon(theme)` first in its own GAME_UI_THEME); code that relied on `ui_init(ui, NULL)` meaning neon passes
  `ui_style_neon()`. A world renames its two verbs with `GAME_WORD_ENTER` / `GAME_WORD_LEAVE`.
- Examples: sample, arena, rooms and orbit declare `GAME_KIND_GAME` and keep the neon look; labs is a game in the
  new look (its backdrop a calm gradient); halls and the starter are worlds.

## 0.66 (2026-12-03): what a first world built, moved into the engine

Five pieces that PerDia Craft (a ring station by a wormhole) built for itself, made general. Nothing a game supplies or
calls has changed.
- May: `render3d/facet3d.h`, a FACETED SHAPE KIT for the lit pass. A `Facet3Build` writes whole triangles into the
  caller's `Depth3Vertex` array: strips and sweeps of a cross-section along x (`facet3_strip`, `facet3_sweep`), raised
  panels with chamfered borders (`facet3_panel`, `facet3_panel_bevel`), quads and fans lit on a hinted side
  (`facet3_quad`, `facet3_quad_glow`, `facet3_fan`, `facet3_tri`), and lathed prisms with chamfered corners
  (`facet3_lathe`). An optional `bend` (the caller's function and pointer) maps each point and normal as it is
  written, for example a flat deck bent round a ring. A FINISH TABLE (`facet3_finish_add`, `facet3_finish_code`)
  gives each colour its shine and gloss once. Test `facet3d`; lab FACETED SHAPES.
- May: `render3d/habitat3d.h`, a SPINNING HABITAT: a ring station, O'Neill cylinder or spinning drum whose rules run
  on a flat unrolled deck (x along the ring, y up towards the axis, z along it) while drawing bends it into a ring
  turning about the world's z. A `Habitat3` (radius, spin period, a point on the axis); `habitat3_point`,
  `habitat3_dir`, `habitat3_turn`, `habitat3_gravity` (at any height, falling towards the axis), `habitat3_wrap`,
  `habitat3_circumference`, `habitat3_units` (a whole number closing the ring), `habitat3_deck`/`habitat3_deck_x`
  (back from the world), `habitat3_instance` (a mesh built bent at deck x 0, placed), `habitat3_frame` (its spin as a
  `Flight3Frame`), `habitat3_rate`. Test `habitat3d`; lab SPINNING HABITAT.
- May: `physics/repeat3d.h`, SOLIDS BUILT ROUND EACH MOVE for a long repeating world: a `Repeat3Track` of `count`
  units along x that may wrap at a period, a callback giving a unit's boxes in its own space, `repeat3_units_near` and
  `repeat3_trace` (clips a begun trace by their boxes, built on the stack, under 3 KB); hit numbers stable across
  moves and the wrap (`repeat3_hit_unit`). Test `repeat3d`; lab REPEATING TRACK.
- May: `physics/sdf3d.h`, SIGNED DISTANCES to simple solids that may spin or move (a box in its own axes, a capsule,
  a section swept round an axis), each answer with the way out and the surface's velocity (`Sdf3Hit`);
  `sdf3_nearest`, `sdf3_push` (a ball pushed out, keeping its speed along the surface against the surface's own
  motion), `sdf3_list_distance`. And in `render3d/flight3d.h` the AUTOPILOT'S WAY ROUND obstacles:
  `flight3_way_clear` (a `Flight3Way` with a distance callback), `flight3_detour_candidates`, `flight3_detour` (one
  point clear both ways, else the first of two, else a step out from the nearest surface), `flight3_frame_still()`.
  Documented: `flight3_autopilot` reads its frame as the TARGET's motion at any weight: a fixed point takes
  `flight3_frame_still()`. Test `sdf3d`, more of `flight3d`; lab DISTANCES.
- May: SNAPSHOT STILLS ARE PNG: `PERDIA_SNAP` writes `<prefix>_<seconds>.png` (1920 x 1080 RGB, uncompressed)
  through `core/png_write.h`, a PNG writer with no library; `PERDIA_SNAP_FORMAT=raw` keeps the raw bytes; recordings
  stay raw. NAMED DEBUG VIEWS: `snap_view_name`, `snap_view_is`, `snap_view_arg` (`core/snap.h`) read `PERDIA_VIEW` in
  the builds with the scenes; `depth3_look_at` aims the lit pass's camera at a point. Test `png_write`.
- Inside: the labs' demo tour is 440 s (52 labs).

## 0.65 (2026-12-03): a flight assist

- May: `render3d/flight3d.h`, a FLIGHT ASSIST for a craft with full orientation. With `FLIGHT3_ASSIST_ON` the
  sticks hold a velocity in the craft's axes (`max_speed` ahead, `boost_speed` boosting, `strafe_speed` sideways and
  up), limited by each axis's thrust, relative to a `Flight3Frame` (a structure's centre, velocity and spin, and a
  weight saying how much of it the assist follows, faded with distance by `flight3_frame_weight`); the craft's
  attitude turns with the frame's spin, so a spinning station looks still from the cockpit (following a spin needs
  the centripetal push v^2 / r from the thrusters). With `FLIGHT3_ASSIST_OFF` the craft is Newtonian; BRAKE stops
  relative to the frame in both. Turning eases at `turn_ease` about the craft's own axes; auto-level rolls about the
  nose towards a given up. `flight3_autopilot` fills the sticks to fly to a point (still or moving with a frame),
  brake in time and hold station within `arrive`. HUD helpers: `flight3_closing_time`, `flight3_speed`; blending
  between ticks: `flight3_pos_at`, `flight3_basis_at`. The FLIGHT ASSIST lab; the test `flight3d`. Nothing a game
  must change.

## 0.64 (2026-12-03): reflections and shine

- May: SHINY MATERIALS. `depth3_material_shine(code, shine, gloss)` adds to a vertex's material code how much of the
  face is a mirror (`shine` 0..1) and how sharp the mirror is (`gloss` 0..1: satin to polished), in 7 steps each;
  `depth3_set_shine(d, shine, gloss)` does it for what `depth3_polygon` draws next (none each frame). A shiny face
  takes Blinn-Phong highlights from the sun and every lamp (thin and bright when polished, wide when satin), and
  mirrors more at a grazing angle (Schlick's Fresnel term); its albedo tints what it mirrors (a coloured metal). No
  vertex grows: the shine rides in the same float (`DEPTH3_CODE_SHINE`).
- May: REFLECTIONS OF THE SKY. `Depth3Scene.sky_cube` (texels a side; 0, the default: none) draws the engine's sky box
  into a cube map round the eye, with mipmaps, which shiny faces mirror along the reflected ray (a smaller mipmap the
  lower the gloss: a satin sheen). It is drawn again only when the sky changes (a hash of the uniform rows the sky
  reads): never for the eye's moving, so a static sky costs one bake. `reflect_strength` scales it (1 by default).
  Needs `sky_box`. The REFLECTIONS lab shows five shines from plain to mirror. Not yet: the room itself in the
  mirror (a cube map captured at a place), reflections on water or textured models.
- Inside: `engine_depth3d.frag` has a third sampler (the cube) and its storage buffers move to bindings 3 and 4; the
  highlight code of textured models (`highlight`, `lamps_shine`) moved into `engine_lit3d.glsl`, shared. A face with
  no shine is drawn as before.

## 0.63 (2026-12-03): a wormhole in the sky

- May: `Depth3Scene.wormhole` (`Depth3Wormhole`, `depth3_wormhole_default`), a WORMHOLE in space's sky: a sphere that
  shows another galaxy's sky through it (its own band, nebulae and stars, the whole of it crowded towards the edge),
  a thin ring at the edge where both skies wind round the throat, this sky bent a little round it, and a soft glow.
  Real optics (`render3d/wormhole3d.h`): the shape of a film's wormhole (James, von Tunzelmann, Franklin and Thorne,
  2015), its `lens` from a crisp sphere (0.05) to a wide halo of bent stars (1). The rays are traced on the CPU into a
  table of 256 bendings; tables for 24 sizes are made once for a lens (a third of a second or so) and each frame's is
  blended from them, so a wormhole growing on the screen costs nothing; the shader only reads it, so a pixel of sky
  pays a lookup. Space's sky only; it lights nothing (a game adds a lamp for its glow). The WORMHOLE lab
  shows it with three lenses. Nothing changes for a game that leaves it off.
- Inside: the space sky's galaxy, nebulae and stars are one function (`deep_sky` in `engine_depth3d.frag`), drawn
  once for this side and once for the far side of a wormhole; the fragment shader's scene block grows by 70 rows (the
  table). The pictures drawn without a wormhole are the same.

## 0.62 (2026-12-03): textured models in the lit pass

- May: `render3d/depth3d_model.h`, things whose detail is in PICTURES instead of vertices. A `Depth3Model` is vertices
  with a normal, a tangent and a place in a picture (u, v), and triangles as 32-bit vertex numbers
  (`depth3_model_tangents` works the tangents out; `depth3_model_init`; `depth3_model_refill` replaces the vertices,
  for a shape that is edited or morphed). A `Depth3Material` is two square pictures made from bytes the game bakes
  (`depth3_material_init`, `depth3_material_refill`): colour, and a surface picture holding the normal's lean
  (`depth3_model_lean_byte`), how much each texel shines and how much it glows; its `specular`, `gloss`, `glow` and
  `relief` are the game's to set. `depth3_model_draw(d, &model, &material, &instance)` adds a copy placed by a
  `Depth3Instance`: lit, shadowed, fogged and culled as everything else, with a Blinn-Phong highlight from the sun
  and every lamp. One draw a copy, at most `DEPTH3_MAX_MODEL_DRAWS` (1024) a frame. The MODEL lab shows one beside a
  plain mesh of the same triangles. Nothing changes for a game that makes no model.
- Inside: the lit pass's light and air (the scene's block, shadows, lamps, fog) moved from `engine_depth3d.frag` into
  `engine_lit3d.glsl`, included by it and by the models' fragment shader; the pictures drawn are the same.

## 0.61 (2026-12-03): the craft optional, the score through hooks, quiet sound sets, the game's accessibility notes

- Must: the score is the game's. A game with high-score tables names `#define GAME_SCORE_RUN my_score_run`
  (`bool my_score_run(const struct World *w, struct ScoreEntry *entry)`: fill `score`, `wave`, `ship`, `mark`, return
  whether the run counts) and `#define GAME_SCORE_BEST my_score_best` (`void my_score_best(struct World *w, int best)`:
  the table's best for the HUD, at every start) in `game/game_info.h`. The engine no longer reads `World.score`,
  `wave`, `ship`, `hi_score` or calls `world_hiscore_counts`. Without `GAME_SCORE_RUN` a game has no high scores (no
  row, hi-score line or name entry). `GAME_FRONT_NO_SCORES` and `GAME_SCORE_MARK` are gone (the mark is
  `entry->mark`). `app_score_rank(app, &entry)` and `app_submit_score(app, &entry, initials)` take the run's entry.
- Must: `world_cheat_skip_wave` returns `int`: the wave the game is at after the skip, 0 for a game without waves
  (`app_skip_to_wave`, PERDIA_WAVE, the benchmark).
- May: `game/ship.h` is optional. Without it the engine's default (`src/defaults/game/ship.h`: one unnamed craft,
  always open, drawn as nothing) takes its place. With `GAME_FRONT_NO_LAUNCH` the engine fills no `GameSetup.ship` or
  `cheat_ship`.
- May: the accessibility screen's notes are the game's words (`GAME_ACCESS_NOTE_FLASHING / _COLOUR_AID / _SPEED /
  _AUTOFIRE / _HUD_SIZE / _SHAKE`, defaults in `core/words.h`), and `GAME_ACCESS_NO_AUTOFIRE`,
  `GAME_ACCESS_NO_COLOUR_AID`, `GAME_ACCESS_NO_HUD_SIZE` leave out those rows. With `GAME_ACCESS_NO_AUTOFIRE` no
  `world_apply_autofire` is needed.
- A sound set (`GAME_SFX_SET`) logs one line with how many sounds it gave; a missing file is no longer logged, and a
  file that fails to load still is.
- Migration: a game that keeps score adds the two hooks (`world_score_run` filling the entry from its fields and
  answering `world_hiscore_counts`, `world_score_best` setting `hi_score`: see `sample/game/world.c`) and changes
  `world_cheat_skip_wave` to return `w->wave`. A game with `GAME_FRONT_NO_SCORES` deletes it and may drop
  `world_hiscore_counts` and the World's `score`, `wave`, `lives`, `hi_score`, `ship` fields (`world_cheat_skip_wave`
  returns 0). A game with no craft deletes `game/ship.h` and `ship.c`, and with `GAME_FRONT_NO_LAUNCH` drops
  `GameSetup.ship` and `cheat_ship`. A game without shooting adds `GAME_ACCESS_NO_AUTOFIRE` and deletes
  `world_apply_autofire`.

## 0.60 (2026-12-03): no sun disc when the light is no sun

- May: `Depth3Look.sun_disc` of 0 now leaves out the sun's disc and halo in the ATMOSPHERE sky too (before, it drew
  its own disc wherever `sun_dir` pointed, whatever its brightness): for a scene whose light is not a sun (a black
  hole's disc at night, a lamp-lit scene). Set the look with `depth3_set_look`.
- Migration: nothing to do (the default look keeps the disc).

## 0.59 (2026-12-03): a black hole in the sky

- May: `Depth3Scene.hole` (`Depth3BlackHole`: `dir`, `radius` in radians for the shadow, `disc_normal`, `disc_outer`
  in M, `brightness`, `temperature` in K, `mass` in suns, `clock` in seconds) draws a Schwarzschild black hole in
  either sky. Its rays are traced in the sky's shader (`engine_blackhole3d.glsl`): the shadow, the photon ring, the
  stars bent round it; a thin accretion disc seen direct and bent over and under the shadow, Doppler-boosted and
  redshifted, turning at Kepler's speeds by the clock. `depth3_black_hole_default` fills one; `render3d/blackhole3d.h`
  holds the same physics in C (`engine.blackhole3d`); the BLACK HOLE lab shows it. The lit pass's fragment uniform
  block grows to 37 rows.
- Migration: nothing to do. A zeroed `hole` (as `depth3_scene_default` leaves it) is no hole; a game that builds a
  `Depth3Scene` without `depth3_scene_default` should zero it.

## 0.58 (2026-12-03): a sound set of the game's own; back and pause sounds

- May: `#define GAME_SFX_SET "holo"` in `game/game_info.h` makes the App read `assets/sfx/holo/<sfx_name>.wav` into
  sound set 1 at start-up and play from it; a sound with no file keeps the synth's. New sounds `SFX_MENU_BACK`,
  `SFX_PAUSE_OPEN` and `SFX_PAUSE_CLOSE` ("menu_back", "pause_open", "pause_close"): every screen plays `menu_back`
  when it is left (the launch screen's back, which played `menu_move` before, too); the pause menu plays
  `pause_open` when it opens and `pause_close` on resume. Their synth sounds are `menu_select`'s two-note rise;
  pause close a softer one. New `audio_sound(a, id)` (`audio/audio.h`) gives the samples `audio_play` would start,
  and `audio_load_sfx_set` also fills an Audio with no device. The recipe: the cookbook, "The interface's sounds: a
  set of your own".
- Migration: nothing to do. A game that loaded its sound set by hand can use `GAME_SFX_SET` instead. A game that
  relied on the numeric values of its own `SfxId`s (from `game/sfx.def`) sees them move up by 3; names are unaffected.

## 0.57 (2026-12-03): fewer tests built with each change

- May: `PERDIA_TESTS` (CMake: `game`, `engine` or `full`) says how much of the test suite is built and run. A game's
  own repository now builds and runs only the game's own tests, its size limits and its tuning file's bake (`game`,
  the default there: 3 tests for a one-test game, not 84): the engine's tests are no longer compiled with every build
  of a game. `-DPERDIA_TESTS=full` brings them back; `tools/release/package.sh` sets it, so a release still runs them.
- The engine's own build defaults to `sample` and `labs` (`PERDIA_GAMES`) and `PERDIA_TESTS=engine`: the engine's
  tests with the first game, the quick checks, 90 tests. `tools/check_games.sh` builds every folder with
  `PERDIA_TESTS=full` (188 tests, as before).

## 0.56 (2026-12-02): the theme gives every screen's words their face and layer

- May: `UiTheme` (`ui/theme.h`) has `face`, `heading_face` (a `MenuFace` each) and `layer` (a `RenderLayer`): a game's
  `GAME_UI_THEME` sets them to draw every screen's words in another face, say the real font on the interface layer
  (crisp, no bloom), without a `GAME_SCREEN_LAYOUT`. They reach a table's parts (`screen_part` fills a HEADING, TEXT,
  MENU or HINT part's words from them), what the screens draw themselves (the score tables, the controls' keys, the
  help rows, the achievement list, the name entry's letters, the launch screen's craft), the DEMO label and the
  toast. The defaults are the display face in the scene: every screen draws exactly as before.
- May: `screen_text`, `screen_text_width` and `screen_words_theme` (`ui/screen_layout.h`): words in the theme's face and
  layer, for a game's own screens; `screen_face_of` turns a `MenuFace` into a `ScreenFace`.
- The THEME FACE lab: one screen's words in four looks, FIRE for the next.

## 0.55 (2026-12-02): the engine is PerDia Engine

- Must: the project is renamed PerDia Engine, in full, and the word "kit" for the engine is gone with it: the build's
  names, the environment variables, the programs, the tests and the documents. Nothing old is kept. A game's
  repository runs `../perdia-engine/tools/rename_perdia.py` at its top (on a branch; `--dry-run` first, `--keep WORD`
  for a name of its own that contains "neon"), sets `PERDIA_GAME_NEEDS_ENGINE 0.55`, and configures an empty build
  folder. What changes:

  | Was | Is |
  |---|---|
  | Neon Kit, `project(NeonKit ...)`, the folder `neon-kit` | PerDia Engine, `project(PerDiaEngine ...)`, the folder `perdia-engine` |
  | `NEON_KIT_DIR` (a game's `CMakeLists.txt`), `add_subdirectory(... kit)` | `PERDIA_ENGINE_DIR`, `add_subdirectory(... engine)`: a game's program is at `<build>/engine/<id>/` |
  | `NEON_GAME_*` in `game.cmake`, `NEON_GAME_NEEDS_KIT` | `PERDIA_GAME_*`, `PERDIA_GAME_NEEDS_ENGINE` |
  | `NEON_GAMES`, `NEON_KIT_PART_*`, `NEON_KIT_TESTS*`, every other `NEON_*` CMake name | `PERDIA_GAMES`, `PERDIA_ENGINE_PART_*`, `PERDIA_ENGINE_TESTS*`, `PERDIA_*` |
  | `neon_add_game`, `neon_add_host`, `neon_bake_text`, `neon_add_shader`, the targets `neon_core_<id>`, `neon_shaders`... | `perdia_add_game`, `perdia_add_host`, `perdia_bake_text`, `perdia_add_shader`, `perdia_core_<id>`, `perdia_shaders`... |
  | the library `neon_kit`, `neon_kit_shared` | `perdia`, `perdia_shared` |
  | the environment: `NEON_SCENE`, `NEON_SNAP*`, `NEON_LAB`, `NEON_BENCH*`, `NEON_SAVE_DIR`, `NEON_DISPLAY`, every `NEON_*` read with `SDL_getenv` | `PERDIA_SCENE`, `PERDIA_SNAP*`, `PERDIA_LAB`, `PERDIA_BENCH*`, `PERDIA_SAVE_DIR`, `PERDIA_DISPLAY`, `PERDIA_*` |
  | the macros `NEON_TUNING_FILE`, `NEON_KIT_TUNING_FILE`, `NEON_DEFAULT_ACTIONS`; the generated `neon_version.h` (`NEON_KIT_VERSION`, `NEON_KIT_COMMIT`) | `PERDIA_TUNING_FILE`, `PERDIA_ENGINE_TUNING_FILE`, `PERDIA_DEFAULT_ACTIONS`; `perdia_version.h` (`PERDIA_ENGINE_VERSION`, `PERDIA_ENGINE_COMMIT`) |
  | `src/core/tuning_kit.cfg`, `tuning_kit_list.h`; the shaders `kit_depth3d*`, `kit_shadow3d*`, `kit_terrain3d.glsl`, `kit_water3d.glsl` | `tuning_engine.cfg`, `tuning_engine_list.h`; `engine_depth3d*`, `engine_shadow3d*`, `engine_terrain3d.glsl`, `engine_water3d.glsl` |
  | the tests `kit.*` | `engine.*` |
  | the programs `neon_sample`, `neon_arena`, `neon_rooms`, `neon_orbit`, `neon_halls`, `neon_labs`, `neon_starter_game`, `neon_view`, `neon_gen` | `perdia_sample`, ... `perdia_starter_game`, `perdia_view`, `perdia_gen` |
  | the examples' names (NEON SAMPLE, Neon Orbit...) and save folders (`neonkit/neon-<name>`) | PERDIA SAMPLE, PerDia Orbit...; `perdia/perdia-<name>` |
  | `tools/new_game.py --kit`, `tools/kit_split.py`, `docs/guide/3d-world-kit.md`, `docs/media/shots-kit.cfg` | `--engine`, `tools/engine_split.py`, `docs/guide/3d-world-toolset.md` ("the 3D world toolset"), `shots-engine.cfg` |
  | `~/.local/neon-deps`, `NEON_DEPS_DIR` (macOS) | `~/.local/perdia-deps`, `PERDIA_DEPS_DIR`: move the folder, or point the variable at the old one |

  Kept: the words of the LOOK, which name a drawing style and not the project (`render/neon.h`, `neon_line`,
  `neon_ring`, `NEON_INTENSITY`, `ui_style_neon`, `assets/styles/neon.style`), and the games' own names.
  A game's own save folder is its own: the script changes `neonkit` (the examples'
  maker), so a real game whose `GAME_SAVE_ORG` was `"neonkit"` puts it back to keep its players' saves. The screens'
  recorded tables for the sample game and the starter were recorded again (their names are drawn); every bit-for-bit
  reference is unchanged.

## 0.54 (2026-12-02): the interface: layers, two kinds of font, the pieces, screens as tables of parts, camera rigs

- May: LAYERS of a frame (`render/layer.h`). `renderer_set_layer(r, RENDER_LAYER_UI)` sends the drawing calls that
  follow to the interface's layer, drawn over the finished picture after the post-effects, at the window's own pixels:
  no bloom, sharp under RENDER 1080P. `RENDER_LAYER_SHOW` is a second one, for an interface made for a recording.
  A game that changes nothing draws as before: everything is in the scene.
- May: what a saved frame takes. A snapshot or a recording takes the scene alone unless told: `NEON_SNAP_HUD=none|show|ui|all`
  for a game (`core/snap.h`), `HostDesc.capture_layers` for a host. Only what is drawn in the interface's layers is
  left out; a HUD drawn in the scene is still in the picture.
- May: `renderer_round_rect` (round corners with a one-pixel rim, in any layer), `renderer_triangle_uv`, and run
  KINDS (`renderer_set_kind`: plain, distance field, corner) drawn by the new `ui.frag`.
- May: lines SMOOTH THEMSELVES in an interface layer (there is no MSAA over the window): `renderer_line`, and so the
  vector font, `neon_line` and every stroke, are drawn with a one-pixel rim there. `neon_line` and the vector font are
  drawn at their true colour in an interface layer (`neon_intensity`), since nothing blooms there.
- May: STYLED vector text. `font_draw_styled` with a `FontStyle` (`render/font.h`): weight, slant, a gradient from
  the capitals' top to the baseline, a shadow, brightness and letter spacing, in either face.
  `font_style(face, color)` draws what `font_draw_face_text` draws.
  `FontStyle.round` gives strokes round ends (`renderer_capsule`, `render/layer.h`), so bold curves and corners join
  smoothly; left false, text has the square ends it always had.
- May: the vector font's THIRD FACE, `VECFONT_ROUND` (`render/vecfont.h`): proportional, with true curves (bowls
  and shoulders are arcs drawn as short chords on quarter units), open counters and a two-storey 'a', for worlds and
  longer interface text. Every `font_draw_face_*`, `font_draw_styled`, `vecfont_wrap` and measuring call takes it. Its
  table (`render/vecfont_glyphs_round.c`) is written by `tools/vecfont_round.py`. `VECFONT_MAX_SEGMENTS` is now 32
  (was 16) and `VECFONT_FACE_COUNT` 3: a game with its own array of 16 segments or of two faces sizes it with the
  macros. The VECFONT lab shows the three faces and a page of styled text.
- May: a REAL FONT, Inter, from a distance-field atlas (`render/sdffont.h`). Inter Regular and SemiBold (SIL OFL 1.1,
  `assets/fonts/`) are baked at build time by `tools/bake_font.c` into an atlas, a glyph table (ASCII and Latin-1),
  kerning pairs and line measures, compiled into the engine: no font file is opened at run time. `sdffont_draw_text`
  takes `font_draw_text`'s pos, size (the capitals' height) and align, so a call can swap fonts and keep its place;
  text is UTF-8, kerned, and `SDFFONT_TABULAR` keeps a changing number's digits in their columns. Sharp at any size,
  in the scene and in an interface layer. The build gains a host tool, `neon_bake_font`, built and run before the engine.
- May: the interface's PIECES (`ui/ui.h`). Panels, readouts and things to act on, as calls: `ui_panel_begin` /
  `ui_panel_end` at one of the nine anchors, with rows and `ui_row` columns. Reading pieces: `ui_heading`, `ui_label`,
  `ui_note`, `ui_value`, `ui_bar`, `ui_prompt`, `ui_text_at`. Acting pieces with pointer, keys, focus and the menus'
  parked-pointer rule: `ui_button`, `ui_toggle`, `ui_slider`, `ui_stepper`, `ui_list`. One fixed `Ui` owned by the
  host or game; a `UiInput` filled by `ui_input_from_host` or `ui_input_from_actions`; a `UiStyle` apart from layout,
  with `ui_style_neon` (the vector font, in the scene, bloomed) and `ui_style_clean` (Inter, round dark panels, in
  the interface's layer). The pieces run in a tick's pass (they act, nothing is drawn) and a frame's pass (they draw,
  nothing is acted on), so a result is never lost or doubled and is applied in the update. `ui_set_show` sends a
  second Ui to the SHOW layer. Everything but `ui_input_from_actions` is in the library `neon_kit`. `ui/hud.h` and
  the menus are unchanged.
- May: the interface's SCREENS. A `UiStyle` can be read from text: `ui_style_parse` (lines of `name = value`, one a
  field; a refusal names its line and changes nothing), `ui_style_load` for a host's file, `ui_style_write` for the
  way back; `assets/styles/neon.style` and `clean.style` are the two built-in looks written that way, and a game may
  bake a style into its program (`neon_bake_text`). `ui_pin` and `ui_pin_button` put a label on a point of the world
  through a `UiView`, with an arrow at the picture's edge when the point is out of it (`ui_set_pin_arrows`).
  `ui/ui_backdrop.h` draws what lies behind a screen in code: a gradient, stars, a grid to the horizon, a nebula, or
  a veil over the live world. `ui/ui_screen.h` is an options and help overlay: tabs, pages that are the caller's
  functions, a footer of prompts, a backdrop; `ui_help` and `ui_paragraph` lay out a help page, and `sdffont_wrap`
  breaks text for the real font. Every piece is used without a pointer: `UiInput.tab` (a pad's shoulders, Page Up /
  Page Down) turns a screen's pages, `ui_wants_keys` says the keys are the screen's, `ui_take_back` lets a page keep
  back for itself. Code that fills a `UiInput` field by field without zeroing it sets the new `tab` to 0.
- May: SCREENS AS TABLES OF PARTS; the title is the first. A screen is a `ScreenLayout` (`ui/screen_layout.h`): parts
  in drawing order (backdrop, heading, rule, sweep, text, menu, hint, a part the game draws), each with an anchor and
  offset, a size, an alignment and its words' face (three vector faces or the real font), style, colour by theme role
  and layer (scene or interface). The title is drawn from one (`ui/title_layout.h`: the default and three other
  layouts, `title_layout_left`, `_low`, `_poster`). Two optional hooks: `GAME_SCREEN_LAYOUT(screen, layout)` changes a
  screen's table each time it opens, `GAME_SCREEN_DRAW(renderer, art, screen, part_id, box, time)` draws a part of the
  game's own. A `Menu` can be placed and aligned (`x`, `align`, `face`: leave them zero for the menu as it was).
  Orbit's title uses them. A game naming neither hook has the same title, vertex for vertex; the title's tuned places
  are now read when the title opens, not every frame.
- The interface, after its first game. `ui_set_enabled(ui, false)` makes a HUD a READOUT while its host takes no
  interface input: nothing hot or in focus, no focus mark, acting pieces drawn as their values, the focus kept for
  later. `ui_choice` is one of a few on one row (click a segment; left / right with the focus on it). Acting pieces
  write through their pointers only in a tick's pass, on the tick the person changed the value, and never in a
  frame's pass: a draw with const state hands them locals (ui.h, "STATE THE DRAW MUST NOT WRITE"; the UI lab). A
  panel's height is remembered by its id, so a panel that comes and goes no longer moves a later panel's pointer
  boxes. `ui_note` and `ui_text_at` take a colour by role (`UiRole`). `UI_FACE_VECTOR_ROUND` (`face = vector_round`)
  and a third shipped style, `assets/styles/round.style`. Key prompts follow the bindings: `input_action_keys` /
  `input_action_buttons` name what an action is bound to, and `ui/ui_keys.h` (`ui_key_names_read` in the update,
  `ui_prompt_action` in the pieces) carries the names to a HUD. A screen's pages come through the Input: two fixed
  engine actions, `ACTION_MENU_PAGE_PREV` / `_NEXT` (Page Up / Page Down, LB / RB), so a bot and a replay turn pages.
  `rig3_fit(rig, radius)` sizes a rig's distances and limits for its subject. A pin's label slides clear of earlier
  pins' labels and of panels closed before it. Test: `ui_live`. A game that binds Page Up / Page Down or the pad's
  shoulders to its own actions ignores them while `ui_wants_keys`; `ui_stepper` no longer clamps a number nobody stepped.
- May: EVERY SCREEN IS A TABLE OF PARTS. Pause, settings, accessibility, controls, how to play, high scores,
  achievements and stats, the name entry and the launch screen are drawn from a `ScreenLayout`, as the title is. Each
  has a default table (`states/screen_tables.h`: `<screen>_layout_default`, its lines of words and its own kinds of
  part) handed to `GAME_SCREEN_LAYOUT(screen, layout)` each time it opens; `GAME_SCREEN_DRAW` draws a game's own part
  on any of them. New shared kinds `SCREEN_PART_VEIL` and `SCREEN_PART_PANEL`; roles `SCREEN_ROLE_WARNING`, `_BEST`,
  `_LETTER`; `ScreenWords.alpha`. A BACKDROP part with `SCREEN_BACKDROP_CODE` carries a `UiBackdrop`
  (`ScreenPart.code`). What only one screen has (the score table, the key columns, the how-to rows, the letters, the
  craft, the achievements list) is a part of that screen's own kind, drawn in the part's box: moved, resized
  (`screen_fit_begin`) or removed like any other. A menu's rows may be in the real font (`MenuFace`). Neon Orbit's
  pause menu and settings are down its left column. A game naming no hook has every screen as it was, vertex for
  vertex. Debug scenes `NEON_SCENE=pause`, `access`, `name`. Must (only a game that already has the hook or set
  `Menu.face`): a `GAME_SCREEN_LAYOUT` hook is handed a FILLED table for every screen, so it looks at `screen` before
  changing anything; `Menu.face` is a `MenuFace` (`MENU_FACE_READING` for `VECFONT_READING`).
- May: every Renderer can draw the real font (`sdffont_draw(r, face, ...)`): no `SdfFont` of one's own is needed.
  Its atlases are made the first time they are asked for, so a game that only uses the vector font never pays for them.
  `renderer_mark`, `renderer_rewrite_rect`, `renderer_rewrite_round_rect`, `renderer_shift` (`render/renderer_patch.h`).
- May: the interface's seam to the world, and camera rigs. `render/uiview.h`: a `UiView` is one small struct a host
  fills once a frame from whichever renderer drew the world (`ui_view_from_view3` / `_view3r`, `ui_view_from_depth3`,
  `ui_view_from_camera`, `ui_view_from_eyeview`; `_at` forms for a world drawn relative to an origin in doubles).
  `ui_view_project` says where a world point is on the screen, `ui_view_ray` what ray lies under a screen point,
  `ui_view_pick_nearest` which of a list of points is under the pointer. `render3d/rig3d.h`: a `Rig3` places a camera
  by one of four rules (first person, third person on a lagging boom, orbit, top), switched with a blend
  (`rig3_set_kind`), and gives the eye in doubles and a basis blended between ticks. `quat_from_basis` joins
  `render3d/orient3d.h`. `render3d/dvec3.h` is now in the core part (same path).
- `neon_view`: its readout and keys are panels made of the pieces. `--no-hud` is gone: a saved frame takes the world
  alone, and `--capture none|ui|show|all` says otherwise.
- The demo's Input carries the player's bindings (`input_copy_bindings`), so a HUD's key prompts name real keys
  while the demo plays. A title's GAME part may draw through a pass of its own (the lit pass) and nothing in the batch.
- Documents: the guide, ARCHITECTURE.md and DEVELOPERS.md cover the interface and engine 0.44 to 0.53: the layers of
  a frame, the fonts, a HUD from the pieces, an options screen, a screen as a table of parts, pins, camera rigs, how a
  screen's default is proven unchanged; TECH_DEBT.md TD-035 to TD-044.
- Labs: LAYERS, SDF FONT, UI, UI SCREEN, RIG 3D, TITLE LAYOUT, SCREEN LAYOUT; VECFONT shows three faces and styled
  text. Tests: `layer`, `sdffont`, `ui`, `ui_live`, `ui_screen`, `ui_backdrop`, `uiview`, `rig3d`, `screen_parts`,
  `kit.bake_font`; once a game: `title`, `screens_menus`, `screens_pages`; `labs.labs_interface`.
- Migration: nothing for a game that uses none of the new work. The "Must" lines above apply only to code written
  against this unreleased work or that sized arrays by the old `VECFONT_MAX_SEGMENTS` / `VECFONT_FACE_COUNT`.

## 0.53 (2026-12-02): a recorder for hosts, the viewer's tours, the README's intro clip

- May (hosts): a RECORDER in the host runtime. `HostDesc.rec_path`, `rec_start_frame`, `rec_frames` and `rec_fps`
  (`core/host.h`) save a run of frames as `<rec_path>_%05d.bmp` on a FIXED clock: every frame is exactly 1 / rec_fps
  seconds of ticks, whatever the real time it took, so a recording is the same on every run and a slow machine
  records as smoothly as a fast one. `Host.rec_failed` reports a failed write. Nothing to change in a game.
- `neon_view`: scripted cameras, `--tour orbit|descent|skim`, each a pure function of time (with `--lat`, `--lon`,
  `--heading`, `--sun`, `--no-hud`), and `--rec`, `--rec-start`, `--rec-frames`, `--rec-fps` to record one.
- `tools/make_intro.py` cuts the README's intro clip (`docs/media/kit-intro.webp`) from `docs/media/intro.cfg`:
  folders of recorded frames, a game's raw recording and stretches of existing clips. Python 3 with Pillow; no ffmpeg.

## 0.52 (2026-12-02): the runtime as a library, a host runtime, neon_view

- New: the runtime is a LIBRARY. `neon_kit` is the engine files that depend on no game (the renderer, the lit pass,
  render3d, physics, the generators; `src/` and SDL3 public), and `neon_add_host(<target> SOURCES ... [FOLDER]
  [INCLUDES] [SHADERS])` builds a program that is not a game on it. `neon_gen` links it and no game.
- New: `core/host.h`, a host runtime with no game: the window and the GPU (`host_open_window_and_gpu`, now the App's
  too), a fixed-step loop with update and draw callbacks (`host_run`), raw per-tick input (`HostInput`: keys by
  scancode, the mouse, the wheel), and for unattended runs a number of frames and a `.bmp` snapshot. Limits: vsync
  only (no frame-rate cap); the picture's logical size is the renderer's 1920 x 1080. Test `kit.host`.
- New: `neon_view` (`view/`), the first windowed host that is not a game: the seeded planet of `neon_gen`, live, with
  a free camera from orbit down to the ground, the seed and the relief changed while it runs, and export to glTF.
  `<build>/view/neon_view [--seed N] [--radius R] [--relief H] [--height M]`; `view/README.md` has the keys.
- `gen_planet_export` (`gen/gen_planet.h`) lets any host write a planet. `startup_fail` moved to
  `core/startup_fail.c` (the shared shader loader calls it). Nothing for a game to change: a game builds as before.

## 0.51 (2026-12-02): neon_gen, the first headless host: a planet to a glTF file

- New: `neon_gen` (`gen/`), the first headless host. `neon_gen planet --seed N --out FILE.glb [--level L] [--radius R]
  [--relief H] [--workers W] [--no-color]` writes a seeded planet as one glTF 2.0 binary mesh with no window and no
  GPU; the same seed gives the same bytes whatever `--workers` is. Built with the engine at `<build>/gen/neon_gen`;
  `gen/README.md` has the levels and how to open the file. Tests `kit.gen_planet`, `kit.gen_planet_same`.
- May: `render3d/planet3d.h` gives the pure part of the planet to any caller: `planet3_build_patch` (one patch's
  vertices, no `Depth3`, no GPU, the caller's `Planet3Scratch`), `planet3_patch_numbers`, `PLANET3_GRID_VERTICES` and
  `PLANET3_GRID_INDICES`. The planet's own jobs call the same function.
- May: `systems/gltf_write.h`, a streaming glTF binary writer (POSITION with its bounds, NORMAL, COLOR_0, 32-bit
  indices; a temporary file renamed when complete; the same input gives the same bytes). Nothing for a game to change.

## 0.50 (2026-12-02): a whole planet, built on the job queue

- May: `render3d/planet3d.h` (fps part; from an outside game), a whole planet for the lit pass: a cube sphere of patches
  in a quadtree, refined round the eye (the pixels a quad spans, the horizon, a view cone), built from the caller's
  pure surface function into a fixed pool of refilled indexed meshes, with skirts against cracks, placed in doubles.
  Its patches are built as jobs on the host's `core/jobs.h` queue (`Planet3Desc.jobs`, borrowed and shared; NULL builds
  them inside `planet3_update`): the planet starts no threads, and `planet3_release` takes its own jobs out of the
  queue. The surface is the same on every machine; which level of detail is drawn on a given frame depends on thread
  timing, except with no queue or 0 workers. The PLANET 3D lab (`planet3d`: a globe of `core/noise3d.h`); test
  `test_planet3d`.
- Migration: a game with its own copy of the planet deletes it, includes `render3d/planet3d.h`, replaces
  `.workers = n` with `.jobs = &queue` (a `Jobs` made with `jobs_init(&queue, n, ...)`), and shuts the queue down after
  `planet3_release`.

## 0.49 (2026-12-02): patterns anchored to a mesh

- May: patterns ANCHORED to a mesh. `depth3_mesh_set_anchored(&mesh, true)` (`render3d/depth3d_mesh.h`) places a
  retained mesh's patterns and detail pictures in the mesh's own space, so they ride with it (a mesh that moves or
  turns, a world drawn relative to the eye) and every copy shows the same. Off as made: nothing drawn before changes.
  `Depth3.instances_anchored` counts a frame's anchored copies. The ANCHORED lab (`anchored`); test
  `test_mesh_anchored`. Limits: an anchored pattern follows the copy's scale; lava's flow, the glass's ripple and the
  sky stay placed by the world and the clock.
- `render3d/depth3d.h` describes the convention for worlds larger than floats: places in doubles, an origin chosen
  each frame, everything drawn at `dvec3_relative(place, origin)`.
- Must (only for a game with its own vertex shader feeding `kit_depth3d.frag`): also write `v_pattern` (vec4, location
  7: xyz the world position, w 0) and `v_pattern_normal` (vec3, location 8: the world normal).

## 0.48 (2026-12-02): orbits stepped by hand, one set of orbit formulas

- May: `render3d/orbit3d.h` (3d part), orbits flown by hand, in doubles: bodies under one planet's gravity stepped by
  velocity Verlet (`orbit_step`, `orbit_body_step`, a push held through the tick), a frame locked to an orbit
  (`orbit_locked_basis`, `orbit_frame_at`: what a flight assist holds a craft to) and a planet's shadow with the sun's
  soft edge (`orbit_sunlight`). From an outside game. The ORBIT 3D lab (`orbit3d`); test `test_orbit3d`.
- May: `render3d/kepler.h` gains `kepler_mu_for_period`, `kepler_circular_speed` and `kepler_pull`, the one set of
  formulas the clock, the gravity wells and `orbit3d.h` share; `orbit_body_from_kepler` and `orbit_kepler_from_state`
  carry a body between the clock and the integrator. `kepler_mu_for` and a well's pull may differ from before in the
  last bit.
- Migration: a game with its own copy of `game/orbit.c/h` deletes it, includes `render3d/orbit3d.h`, and
  renames `orbit_gm_for_period` to `kepler_mu_for_period` and `orbit_circular_speed` to `kepler_circular_speed`.

## 0.47 (2026-12-02): lathe and sweep shapes

- May: `render3d/lathe3d.h` (fps part), hard-surface shapes from a few numbers, drawn into a `Depth3` (usually a
  collecting pass kept as a retained mesh): `lathe3_draw` turns a profile round the y axis (open or closed),
  `sweep3_draw` carries a tapering rectangular beam along a path with capped ends, `window3_row_draw` sets a row of lit
  and dark windows round a circle. From an outside game's station. The LATHE 3D lab (`lathe3d`) shows a tank, a dome, a
  ring and a pylon, FIRE changing the segments; test `test_lathe3d`.
- Migration: a game that kept its own copy (`game/render3d/lathe3d.c/h`) deletes it and includes
  `render3d/lathe3d.h`; the functions are unchanged.

## 0.46 (2026-12-02): a job queue

- May: `core/jobs.h`, a fixed job queue for work a frame cannot afford (building meshes, terrain, paths): up to 64 jobs
  run by up to 8 worker threads (`jobs_init`, `jobs_add`, `jobs_state`, `jobs_release`, `jobs_cancel`, `jobs_wait`,
  `jobs_busy`, `jobs_shutdown`). The caller owns the `Jobs` (fixed size, no allocation after `jobs_init`) and one
  thread calls it; a job is a function and the caller's data. With 0 workers every job runs inside `jobs_add`, in
  order: tests and headless runs use that. The queue decides no order the world can see: a caller that needs the same
  result on every machine takes results in slot order after `jobs_wait`. Test `test_jobs`. Nothing to change.
- Labs (no change for a game): the JOBS lab (`jobs`), a field built in row jobs that is the same with 0, 2, 4 or 8
  workers; `lab_on_leave` (`labs/game/lab.h`) lets a lab release what it owns that is not on the GPU when it is left.

## 0.45 (2026-12-02): 3D noise in doubles; the uniform structs checked at compile time

- May: `core/noise3d.h`, seeded 3D gradient noise in DOUBLES, for planet and terrain generators (a point on a globe
  thousands of kilometres across keeps its detail): `noise3d` (-1 to 1), `noise3d_fbm` (octaves, lacunarity, gain; -1
  to 1) and `noise3d_ridged` (0 to 1). Pure functions of the seed and the point, the same on every machine; no state,
  no allocation. `core/noise.h` (2D, float, wrapping) is unchanged. The NOISE 3D lab (`noise3d`) shows a slice moving
  through the field; test `test_noise3d`. Nothing to change.
- No change for a game: the C structs pushed as uniform data (the lit pass, water, ground rings, bloom, composite,
  flow) are checked against their shaders' std140 blocks when the code compiles (`_Static_assert` on each struct's
  size and every member's offset), and each hand-typed sampler, storage-buffer and uniform-block count names the
  shader declarations it mirrors. A struct and a shader that disagree now stop the build instead of drawing wrong
  pixels. Every struct and count was found correct.

## 0.44 (2026-12-02): a game's engine version is checked; the build records the engine's commit

- Must (only for a game that names a newer engine than it builds with): `NEON_GAME_NEEDS_KIT` is now a gate. A game
  whose `game.cmake` needs a newer engine than the one found stops the configure, with a message naming the game, both
  versions and the engine's folder (with several checkouts of the engine on one machine, a game could build against
  the wrong one and fail later, or not at all). Update the engine, or point `-DNEON_KIT_DIR` at a newer one. An older
  or equal need, or none, configures as before. Test `kit.needs_kit_refuses`.
- May: the build records which engine it was made from. The configure prints `Neon Kit <version>, commit <hash>, in
  <folder>`, and `--version` prints `<name> <game version> (Neon Kit <version>, commit <hash>)`; `-dirty` follows the
  hash when the engine's tracked files have uncommitted changes, and it is `unknown` without git (a release tarball).
  The commit is read when CMake configures, so it is as old as the last configure.

## 0.43 (2026-12-02): the engine draws the sky, last; labs in 3D; tidy for game repositories

- May: the `tidy` target reads every `.c` under a game's `game/`, subfolders included (`game/render3d/*.c` was never
  analysed before), and reads a file with no `.clang-tidy` in its folder or any folder above it with the engine's own
  settings (`--config-file`): a game in its own repository no longer stops with "no checks enabled". A game that keeps
  a `.clang-tidy` of its own is read with that one. Nothing to change; a game with code in subfolders of `game/` may
  see findings there for the first time.
- Labs (no change for a game): the labs can draw through the lit depth pass. `labs/game/lab_gpu.h`: `lab_depth3(r)`
  gives a lab the program's one shared `Depth3` (NULL with no GPU), `lab_gpu_on_release` registers a lab's function
  that releases its own GPU objects, and `labs_gpu_shutdown` (the labs' `GAME_GPU_SHUTDOWN`) calls those before it
  shuts the pass down. New lab MESH REFILL (`mesh_refill`): a pool of nine refilled meshes (0.41) drawn through shared
  indices (0.42), FIRE switching to plain triangles, ALT stopping the refills; test `test_lab_mesh_refill`.
- May (changes the picture of no game): the lit pass draws THE SKY ITSELF, after everything opaque. `Depth3Scene.sky_box`
  (default 10,000 km, from `depth3_scene_default`) is the distance of a box it draws round the eye in the sky pattern,
  last, so the depth test leaves out every sky pixel something nearer already covers before the sky's shader runs (in
  one game, half the screen is a planet). A game that draws its own box of `DEPTH3_PATTERN_SKY` faces may delete it
  (they were drawn first, so every sky pixel was shaded, then covered); kept, it still looks the same. `sky_box = 0`:
  no box of the engine's. `halls` no longer draws one.
- The space sky costs less per pixel, looking the same: the galaxy's clumps and dust are worked out only near its band,
  a nebula's wisps and colour only inside its clouds, the stars from the 2 x 2 nearest cells of each layer instead of
  3 x 3 (each star's glow now fades out by half a cell, so none is cut off), and the scene's planet only when it has
  a radius (`planet_radius` 0 left a faint glow where it pointed: now nothing, as documented).

## 0.42 (2026-12-02): shared indices for meshes

- May: SHARED INDICES for retained meshes (`render3d/depth3d_mesh.h`). `Depth3Indices` is a list of triangles as
  16-bit vertex numbers, made once (`depth3_indices_init`, `depth3_indices_release`) and shared by any number of meshes;
  `depth3_mesh_init_room_indexed(&m, pass, capacity, &numbers)` makes a room drawn through it, refilled as any room with
  its vertices only (each once, not once a triangle). Such a room on a GPU pass keeps no CPU copy. For a grid (a
  planet's patches) that is about 6 times fewer vertices to store and to shade, and with no CPU copy about 11 times less
  memory a mesh. New field `Depth3Mesh.indices`. A plain mesh, and every mesh on a collecting pass, is as before.

## 0.41 (2026-12-02): refillable meshes

- May: retained meshes that can be REFILLED (`render3d/depth3d_mesh.h`). `depth3_mesh_init_room(&m, pass, capacity)`
  makes a mesh with room for `capacity` vertices and none in it yet; `depth3_mesh_refill(&m, pass, vertices, count)`
  replaces all of its vertices (up to its room) with no allocation, its GPU buffer cycled so a frame in flight keeps the
  old ones, its culling sphere worked out again. A fixed pool of rooms streams geometry that changes now and then (a
  planet's patches refined round the eye) without allocating in the game loop. New field `Depth3Mesh.capacity`.
- Fixed: the lit pass's fog (`kit_depth3d.frag`, `kit_depth3d_water.frag`) gave NaN, drawn black and spread by the
  bloom, for a point far below the eye (tens of kilometres with the default `fog_falloff`: a planet's ground seen from
  orbit), even with `fog_density` 0. No fog now means no fog, and the height term is held finite.
- Engine-internal: `gpu_staging_upload_buffer` takes a `cycle` flag (`render/gpu_staging.h`); a game that calls it
  directly adds `false` for the old behaviour.

## 0.40 (2026-12-01): a new space sky; sharp on HiDPI

- May: a new space sky for the lit pass (`DEPTH3_SKY_SPACE`). Stars are round points about a pixel across at any
  resolution (they were squares about ten pixels wide at 1080p): three layers, few bright and many faint, coloured
  from blue-white to orange-red, denser along the galaxy's band, no longer twinkling. New: a galaxy band with clumps
  and dark dust lanes, clouds of nebula blending between two colours, and the sun's disc with its glare (the scene's
  `sun_dir` and `sun`). New `Depth3Look` fields: `star_colour`, `galaxy`, `galaxy_axis`, `galaxy_core`,
  `galaxy_width`, `galaxy_dust`, `nebula2`, `nebula_amount`, `sun_radius`, `sun_disc`, `sun_glare`. Changed meaning
  and defaults: `nebula` is the clouds' first colour (it was a faint band), `star_share` is the share of the finest
  layer's cells holding a star (0.25; it was 0.0035), `star_brightness` the brightest stars' (6; it was 2.5), `space`
  is darker. A game on the space sky sees the new one at once; one that set `star_share` itself sets it again on the
  new scale. A sun disc shows where `sun_dir` points: `sun_radius = 0` turns it off.
- May: `#define GAME_RENDER_NATIVE 1` in `game/game_info.h` starts new players with Settings > RENDER on NATIVE (the
  window's own pixels, sharp on HiDPI and 4K screens) instead of 1080P. Only the default: a saved choice still wins.

## 0.39 (2026-12-01): the lit pass may roll

- Must (only a game that uses the lit depth pass, `render3d/depth3d.h`): the camera of `Depth3Scene` is a full
  orientation, `Basis3 view` (`render3d/orient3d.h`: right, up and forward), in place of `float yaw, pitch`, so the
  lit pass can roll: a craft that banks, loops or flies upside down. Where a game wrote `scene.yaw = yaw;
  scene.pitch = pitch;` it writes `scene.view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);` (the same axes, so the
  same picture); a craft that keeps a `Quat` writes `scene.view = quat_to_basis(q);`.
  `depth3_camera_axes` is removed: `basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f)` gives the same three directions
  (`.forward`, `.right`, `.up`). `depth3_scene_default` sets the view to `basis3_identity()` (north, level); a scene
  filled with zeros by hand must set `view`, as a zero basis looks nowhere. The shaders, culling, shadows and lamp
  clusters follow the view as they followed the yaw and pitch. Changed with it: `halls/`. The starter, the other
  examples and the labs do not use the lit pass. No lab: the labs have no lit pass yet.

## 0.38 (2026-12-01): one blank starter, five more optional lists, a faster gate

A new game starts blank and is shaped in conversation; the engine asks less of a game.

- May: `game/events.def`, `game/stats.def`, `game/sounds.def`, `game/art.def` and `game/modes.def` are optional, like
  `sfx.def`, `music.def`, `actions.def` and `settings.def` before them. A game without one gets the engine's default
  in `src/defaults/game/`: no events, stats, sounds or images of its own, and the three modes in plain words. A game
  that has them changes nothing; one whose list is empty may delete it.
- New games: the three starters (`starters/2d`, `starters/projected`, `starters/depth`) are replaced by one,
  `starter/`: one shape that moves round an empty field, with the engine's menus round it. `tools/new_game.py` takes
  the title and nothing else (`tools/new_game.py "My Game"` makes `../my-game`); `--kind`, `--list` and the
  positional folder are gone (`--dir DIR` instead). The new game also gets two Claude Code subagents in
  `.claude/agents/` (gate-runner, Explore) and a CLAUDE.md section, "Starting the game". A game made from an older
  starter changes nothing.
- A build folder of the engine made before this version keeps the old `NEON_GAMES` (with `starters/...`) and stops at
  the configure: configure it again with `-U NEON_GAMES` (CLion: Tools > CMake > Reset Cache and Reload Project).
- The gate (`tools/check_games.sh`) builds the starter as it is and as a generated game; 2D and 3D are kept up by the
  examples and the labs.
- Faster builds of several games (the gate): the engine files that depend on no game (about 110 of 160) compile once,
  into the object library `neon_kit_shared` (`tools/kit_split.py` sorts them when CMake configures); the 37 engine
  tests that do not read a game's lists run once, with the first game of `NEON_GAMES`. A game's own build is the
  same. `NEON_GAME_DEFINITIONS` now reaches the game-dependent engine files and the game's own, not the shared ones.
  The gate runs without the outside game when it is not on the machine, with a warning that such a run is not the gate.
- The engine's own repository has the same subagents for its work (`.claude/agents/`: gate-runner, Explore,
  docs-checker).

## 0.37 (2026-12-01): the fixes of the 0.36 code review

A full read of the engine, the games, the labs and the tools found 68 defects; this entry is their fixes. Nothing new for
a game to use beyond the few names listed under "May".

- Must: CMake 3.26 or newer (it was 3.25; `cmake -E copy_directory_if_different`, which copies a game's data, is 3.26's).
  A game's own `CMakeLists.txt` and `CMakePresets.json` say 3.26 too: a game made earlier changes the two numbers.
- Must (only a game that calls them): `backdrop_lights_defaults()` is removed, call `backdrop_lights_default()`;
  `App.show_stats` is removed (the flag is `app->screens.achievements.show_stats`); `HOWTO_KEY_WIDTH` is removed
  (`howto_key_column`); `startup_format` takes a `StartupPlatform` first and `startup_check_frame` takes
  `(bool drawn, Uint64 now_ns)`.
- Must (only a game with save slots): `slot_data_set_text` is for the label only and now gives exactly what `slot_encode`
  accepts (a character past ASCII becomes '?'); the scene and the checkpoint are set with the new `slot_data_set_id`
  (a character outside the id alphabet becomes '_'; false when the text was altered). `SlotData.saved_at` must be
  0 to 4e18. A slot file with a line that is not "key = value", a value too long or a stamp out of range is
  `SLOT_DAMAGED` (it was read as good).
- Must (only a game that calls `kv_parse` and treats an unused result as an error): it returns the number of damaged
  lines (`int`, was `void`); write `(void)kv_parse(...)` to ignore it.
- Must (only a game made from the depth starter before this): `GameSetup.infinite_lives` was ignored. Add
  `World.cheat_infinite_lives`, set it in `world_start` and test it before `w->lives--`, as `starters/depth` now does,
  or the benchmark's scenes past wave 1 start again from wave 1.
- Behaves differently: the demo bot's `tick` is the demo's own count (1 on its first tick), not the program's uptime, so
  the attract demo and a benchmark scene play the same game for the same seed. `App.ui_time` (and the `t` given to
  `GAME_HOWTO_PICTURE`) starts again from 0 every 3600 s, so menu pulses never stall: use it for pulses, and
  `App.ui_ticks` to measure time.
- Behaves differently: `People2d.events` holds the events since the tick before, so the SET_OFF, BLOCKED or GAVE_UP of
  `people2d_go_now`, `_set_schedule`, `_resume` and `_place` is there after the next tick (it was thrown away);
  `People2d.dropped` is no longer reset each tick. Read the list once, after each tick.
- Behaves differently: `NEON_SNAP` alone is an ordinary run; a snapshot run needs `NEON_SNAP_AT` or `NEON_SNAP_REC`, and
  one that cannot start or cannot write a frame in full ends with exit code 5. `--check` counts drawn frames and ends
  with exit code 6 when none can be drawn for 10 s.
- Behaves differently: `fog2d_draw_darkness` draws nothing when `Fog2d.max_vertices` is under `FOG2D_MIN_VERTICES` (96;
  smaller budgets never returned or drew at infinity). `neon_dashed_line` with a `gap` of 0 or less draws one solid line
  and with a `dash` of 0 or less nothing (both looped forever). `tilemap_from_text` and `tilemap_blank` take a cell of 0
  or less as 1. A Kepler orbit whose `ecc` is not in 0 <= ecc < 1 is an orbit of no radius (it gave NaN).
  `depth3_vertices` refuses a count that is not a multiple of 3. An achievement whose `value` or `min_value` is not a
  number is skipped with a log line (it became a filter of 0). Stats stay in 0 to `STATS_VALUE_MAX`.
  `name_entry_repeat_step` is at least 0.01 and rooms' `map_room_min` at least 4.
- Behaves differently: Debug builds with the sanitizers stop at the first UBSan report
  (`-fno-sanitize-recover=undefined`): a test that printed "runtime error:" and passed now fails. Every target is
  compiled with `-ffp-contract=off` (no fused multiply-add), so a replay does not depend on the compiler; on arm64 with
  Clang replay fingerprints may differ once from earlier builds. `tools/bake_tuning.py` bakes the number it read:
  `010` is 10 (it was compiled as octal 8).
- May: `NEON_SAVE_DIR` (environment): a game keeps its files in `<NEON_SAVE_DIR>/<GAME_SAVE_ORG>/<GAME_SAVE_APP>/` on
  every system (`systems/kvfile.h`). `tools/capture_media.py` records with it, so a capture on macOS no longer reads the
  player's own save. `ground_water_stretches` and `ground_bridge_stretches` (`physics/ground.h`) lay a pool or a bridge
  by stretch number. `hud_column` and `hud_row` (`ui/hud.h`). `perf_overlay_gpu_lines`, `texture_array_total_bytes`,
  `audio_take_tuning`, `app_skip_to_wave`. `Depth3Mesh` has an `id` (fill one through `depth3_mesh_init`, or zero it).
- Fixed, input: a mouse click on a button bound to a confirming action no longer confirms the keyboard-selected menu
  row; a click shorter than a tick is no longer lost; an axis held by a mouse button reads as held; with several
  gamepads one pad's resting trigger no longer presses another's held one (`Input.trigger_down` is per pad, and a
  button event sets `Input.mouse_latched`).
- Fixed, screens and start-up: on macOS a failed start has its own words (Metal, no package-manager lines) and its
  message box; `NEON_WAVE` no longer hangs a game without waves; a present mode the swapchain refuses is followed by a
  real switch to VSYNC; a how-to table's `row_count` is held to `HOWTO_ROWS_MAX`; the performance overlay's GPU memory
  shows as two lines that fit its panel (`NEON_PERF_LOG=1` logs the long form).
- Fixed, saves and sound: `scores.cfg` is no longer rewritten on a run that changed no score; the mixer keeps its own
  copy of the tuning it reads (a dev reload raced the audio thread); a sound design with no length is logged and
  silent instead of turning all sound off, and its numbers are brought into range; a journal's time is written and
  read by one family of functions and a time that is not finite is refused.
- Fixed, drawing: back faces are culled along the camera's forward under an orthographic camera; a `shadow_map_size`
  outside 64 to 8192 filters with the texel of the map actually made; a shadow pipeline that cannot be made is logged
  once and that kind casts no shadow (the scene went blank); retained meshes draw in the order they were made, not by
  address; texture uploads report a failed submit and refuse sizes past 4 GB; the GPU ledger's totals stay right past
  16,384 live objects; a half-failed capture set-up keeps nothing; a dialogue line reached again in one update types
  again; an inventory bar with an anchor out of range sits at the top-left; a tile-map minimap far from its map draws
  nothing.
- Fixed, worlds: a wandering walker waits for an unfinished path search instead of standing as if arrived; generated
  pools are right far along a world whose spacing a float cannot hold exactly (land at arena's spacing is the same bit
  for bit); a spacing or cell of 0 no longer divides.
- Fixed, the example games: Orbit takes no input, scores nothing and says GAME OVER once when the ring is lost, and a
  seeker lets go of a foe whose slot was reused; in the arena a life lost between waves is handled there and the next
  wave waits; the labs' list keeps its own scroll under the pointer, their demo shows every lab (240 s), and a lab's
  bot no longer leaves its pointer to the next lab; halls' scene starts from `depth3_scene_default`.
- Fixed, tools and the gate: `tools/check_games.sh` builds with the sanitizers on every system, and with `<before>`
  fails when a fingerprint is missing on either side or nothing was compared; the two refusal tests match the tool's
  message (they passed on any failure); `tools/new_game.py` refuses an id that is an engine test's name and a program
  name that is a CMake or engine target; `tools/check_sizes.py` passes a file of exactly 800 lines;
  `tools/capture_media.py` holds a WebP clip to its playing time; the `tidy` target reads `src/main.c` and
  `tools/sfx_dump.c` and works from a path with a space; `tools/setup_macos.sh` fetches again after a failed fetch.
- Tests: one more engine test per game, `<id>.core` (start-up, the demo's clock, snapshots, pacing; a game does not name
  a test of its own `core`), and `kit.tuning_refuses_unknown`, `kit.tuning_refuses_range` and `kit.tuning_spelling`.
  `labs.labs` also checks that drawing a lab leaves its state as it was.

## 0.36 (2026-12-01): the labs, and the engine candidates of a space game and a story game

- Must (only a game with a test of its own named like a new engine test): the engine's tests are built once per game
  as `<id>.<name>`, and this release adds `names`, `poly2d`, `dvec3`, `kepler`, `eyeview`, `input`, `fog2d`, `sphere3d`,
  `pick3d`, `tilemap_minimap`, `route`, `speedfx3d`, `farscale3d`, `sfx`, `launch`, `cockpit`, `slots`, `places2d`,
  `vecfont`, `script`, `dialogue`, `front`, `people2d` and `journal`: a game whose `NEON_GAME_TESTS` lists one of them
  fails to configure (two targets of one name). A game that had its own copy of a module the engine now holds (its
  vector font, eye view, script runner, dialogue box or journal) deletes the copy and its test and uses the engine's;
  any other test is renamed.
- Must (only a game with lower case in its words): the vector font draws every printable ASCII character (32 to 126).
  `font_draw_text` draws lower case as lower case (it drew capitals) and now has the signs it lacked (the comma,
  apostrophe, quotes, brackets, question mark and the rest); a byte past ASCII is drawn as '?' (it was a gap) and a
  control character takes no room. Capitals, digits and the old signs draw exactly as before, vertex for vertex (the `<id>.vecfont` test). A game whose words were
  written in lower case and meant to show in capitals writes them in capitals (or `SDL_toupper`s them); the controls
  screen does so for SDL's key names.
- Must, for a game that uses `physics/ground.h`: its walking bodies are named after their module, so a game's own `Body`
  no longer clashes with the engine's (the engine's tests are built with each game's headers). Rename `Body` to
  `GroundBody`, `BodyMove` to `GroundBodyMove`, `body_step` to `ground_body_step` and `body_move_default` to
  `ground_body_move_default` (a search and replace of whole words; `blocks_collide` now takes a `GroundBody *`). The
  mixer's `Sound` and `Voice` (`audio/audio.h`) are `AudioSound` and `AudioVoice`: a game that reached into
  `Audio.sound_sets` or `Audio.voices` renames them too. The engine test `<id>.names` (`tests/test_names.c`) defines
  a game's `Body`, `BodyMove`, `body_step`, `Sound` and `Voice` before the engine headers that used those names, so
  a clash fails the build; do not name a game test `names`.
- Fixed: particles and 2D shots drawn inside a zoomed camera. `particles_draw` and `shot2d_draw_*` / `shots2d_draw`
  set the renderer's one scale to WORLD_SCALE (or the look's scale) and then reset it to 1, which threw away a camera's
  zoom: the particles came out unzoomed, and so did everything drawn after them before `camera_end`. They now draw
  through the new scales that nest and leave the scale as they found it.
- May: draw something smaller (or bigger) round its own place inside the scale in force: `RendererScale before =
  renderer_push_scale(r, center, scale)` ... `renderer_pop_scale(r, before)` (`render/renderer.h`, in
  `render/renderer_scale.c`). The lab PARTICLES shows particles bursting in a zooming camera with shapes drawn after
  them keeping the zoom (ALT: the old way). `renderer_set_scale` / `renderer_reset_scale` are unchanged: they replace
  the scale (what `camera_begin` / `camera_end` use).
- Must (only for a game that relied on the old reset): a game that drew its HUD after `particles_draw` or the shots
  INSIDE a camera without `camera_end` got it unzoomed by accident; it now comes out zoomed: call `camera_end` first.
  A game that drew its particles last inside the camera to dodge the bug may draw them in their natural place again.
  A game that called `renderer_set_scale` inside a camera itself has the same bug: use `renderer_push_scale` /
  `renderer_pop_scale` instead. The Renderer's `scale_center` field is now `scale_shift` (a point p comes out at
  p * scale + scale_shift); a game never read it.
- Fixed: the engine test `<id>.run` no longer needs a game action `ACTION_FIRE` (its autofire case holds the engine's
  `ACTION_CONFIRM`), so a game whose `game/actions.def` has no FIRE builds every engine test without a placeholder.
- May: see an engine feature on its own in the labs: `labs/`, one program (`neon_labs`, built by default) with a small
  world for each engine feature (Tab: the next lab, Page Up: the one before, L: a list to pick from; FIRE, ALT, WASD,
  the arrows, the pointer and the wheel for the lab). In a Debug build `NEON_LAB=<name>` opens one lab and keeps the
  demo on it (`NEON_SCENE=bot NEON_LAB=hello NEON_SNAP=/tmp/shot NEON_SNAP_AT=2 ./build/labs/neon_labs`). The first
  lab, HELLO, is the template the others are copied from. Every new engine feature comes with its lab (decided
  2026-12-01): docs/guide/09-engine-work.md, "An engine feature's lab". Nothing changes for a game.
- May: read a trackpad (closes the gap "horizontal scroll and pinch are ignored"). `Input.wheel_x` is the wheel
  sideways (right positive, fractions pass through, "natural" scrolling undone, like `Input.wheel`), and `Input.pinch`
  the pinch since the last tick, as the log of the zoom asked for (`zoom *= expf(in->pinch)`), from SDL 3.4's pinch
  events (`INPUT_HAS_PINCH`: 0 with an older SDL, and `pinch` stays 0). Four new mouse bindings for an action's mouse
  column: `INPUT_MOUSE_WHEEL_LEFT` / `_RIGHT`, `INPUT_MOUSE_PINCH_OPEN` / `_CLOSE`; the controls screen binds them
  when the player scrolls or pinches. One scroll event now presses only the way it went furthest, so a swipe up that
  drifts sideways is WHEEL UP alone (before, any up or down part pressed WHEEL UP / DOWN). `INPUT_MOUSE_BINDINGS` grew
  by four; the old values keep their numbers, so saved bindings stand. The TRACKPAD lab shows every reading (guide:
  04-controls-and-settings.md, "The trackpad"). A game that fills an Input by hand for a bot and clears `wheel` each
  tick may clear `wheel_x` and `pinch` too.
- May: steer by the pointer's place on a trackpad: `input/pointer_stick.h` (`pointer_stick_axes`,
  `pointer_stick_from_input`, `pointer_stick_amount`, `PointerStickStyle`, `pointer_stick_style_default`): its offset
  from the screen's middle (or a centre of the game's own) through a round dead zone, a reach and a curve, -1..1 per
  axis. And switch between captured mouse-look and a free pointer while running: name `GAME_MOUSE_LOOK_ON(world)` in
  `game/game_info.h` (asked every tick of play; `app_mouse_look_wanted`, `app_update_mouse_look` in `core/app.h`). A game
  with `GAME_MOUSE_LOOK` or neither behaves as before. Lab: POINTER STICK. Closes the gap "no pointer-as-joystick
  steering; mouse-look fixed at compile time". docs/guide/04-controls-and-settings.md.
- May: close a screen the World draws inside play (a journal, a map, an inventory) with the usual "back": the optional
  hook `GAME_WANTS_BACK(world)` in `game/game_info.h` answers a `GameBack` (`states/play_back.h`). While it answers
  `GAME_BACK_TO_WORLD`, Backspace and pad B (`ACTION_BACK`) go to the World's `Input` instead of pausing, and Esc and
  Start still pause; `GAME_BACK_AND_MENU_TO_WORLD` hands over Esc and Start too. `play_takes_back` is the decision, a
  pure function; `app_wants_back` (core/app.h) asks the hook. The labs' list now shuts with Backspace / pad B, and the
  lab WANTS BACK shows the hook. Nothing changes for a game without the hook.
- May: choose the launch screen's lines under a craft: the optional hook `GAME_LAUNCH_LINES(ship, lines, max)`
  (`states/launch_lines.h`) writes up to four lines, or none, so a game without shots no longer shows SPEED, SHOT SPEED
  and SHOTS; its `ShipDef` then needs no `speed`, `shot_speed` or `extra_shots`. Without the hook the screen prints the
  same line as before. The lines are built by a pure function (`launch_lines_for`), tested in `<id>.launch`; the lab
  LAUNCH LINES shows them, and the labs' own launch screen shows lines about the bench.
  Must (a game that names `GAME_SHIP_STATS`): the hook is replaced by `GAME_LAUNCH_LINES`; turn
  `void f(const ShipDef *def, char *text, size_t size)` into `int f(int ship, char lines[][LAUNCH_LINE_LEN], int max)`
  that writes `lines[0]` from `ship_def((ShipType)ship)` and returns 1 (the orbit and halls examples and the depth
  starter are changed).
- May: choose the title's menu and where each row leads (`ui/front_menu.h`, `core/app_front.c`): the gap "a front end
  for a story" (New Game, Continue, Load, a Debug chapter list; no launch screen, high scores or name entry). Optional
  hooks in `game/game_info.h`: `GAME_FRONT_MENU(menu, flags)` fills the rows (`FrontMenu`, `front_menu_add`),
  `GAME_FRONT_CHOSEN(action, setup)` answers for the game's own actions with a `FrontRoute` (PLAY changes the
  `GameSetup` it is handed); `GAME_FRONT_NO_LAUNCH`, `_NO_SCORES`, `_NO_DEMO` switch those parts off. The routing is
  one pure function, `front_route`. `app_start_game` is now `app_game_setup` + `app_start_setup` (both public). A game
  naming none of them keeps today's front end exactly (`tests/test_front.c`). Lab: STORY FRONT END. Nothing changes
  for a game.
- May: bake a text file into the program at build time (scripts, levels, dialogue read by the World's rules): list
  `<file> <C name>` pairs in `game.cmake`'s `NEON_GAME_BAKE_TEXT`, then `#include "baked/<C name>.h"` gives
  `const char <C name>[]` (the bytes and a `'\0'`) and `<C name>_size`. CMake alone (`tools/bake_text.cmake`, through
  `neon_bake_text`, which also takes a target); any byte comes through and no literal length limit applies; the file
  is baked again when it changes. A game with its own bake step (a `tools/bake_text.cmake` and an
  `add_custom_command` into `NEON_GAME_GENERATED`) may drop it for the list; its array is then declared in the
  generated header rather than by the game. Recipe: docs/guide/03-rules-and-lists.md, "A text file baked into the
  program"; the BAKE TEXT lab; the `kit.bake_text` test.
- May: `render/vecfont.h` (pure: no renderer): the glyphs in two faces, `VECFONT_DISPLAY` (the engine's look, one
  width) and `VECFONT_READING` (finer, proportional, for dialogue and notes); `vecfont_text_width` / `_span_width`,
  `vecfont_line_height`, `vecfont_wrap` (lines at most a width wide, into the caller's `VecFontSpan` array; it returns
  how many lines the whole text needs, so a box can page) and `vecfont_drawable` (a test's check of a game's words).
  `render/font.h` gains `font_draw_face_text` and `font_draw_face_span` (one wrapped line). Lab: VECFONT. The examples'
  and starters' "drawable" checks call `vecfont_drawable`; `tools/new_game.py` takes any printable ASCII title but `"`
  and `\`. Closes the font gap of a game with story text (lower case, punctuation, wrapping).
- May: dialogue, choices and cut-scenes as text: `systems/script.h` (core). A file of scenes (`say`, `choose` / `opt`,
  `wait`, `set` / `add`, `if` / `else` / `endif`, `label` / `goto`, `goal`, `checkpoint`, `end`; docs/script_format.md)
  is parsed by `script_parse` into a fixed-size `Script` (line-numbered errors, names interned into tables), and a
  `ScriptRun` plays a scene as a pure function of the flags and a `ScriptInput` (advance, choice, done), so the rules
  keep it and the tests play it headless. The runner owns the control flow; everything else is the game's own VERBS,
  listed with the shape of their arguments (`{ "walk", "actor mark", false }`) and handed back as `ScriptCmd`s, so a
  game adds verbs without changing the engine. Closes the gap "a script or cut-scene runner". The SCRIPT lab plays a
  scene beside its source. Nothing changes for a game.
- `systems/lineparse.h`: `lineparse_quoted` (the next word in "double quotes", spaces and `\"` kept) and
  `lineparse_peek` (the next word's first character). `lineparse_next_line` now keeps a `#` that is inside double
  quotes as text (it started a comment before): a game whose own files have a `"` before a `#` comment on one line
  reads that line differently.
- May: a dialogue box over the scene, `ui/dialogue.h` (core). A `Dialogue` (plain data in the World) plays scenes of
  a `Script` (systems/script.h) in a row: the line typed out (`chars_per_second`, a blip every few characters), paged by
  `vecfont_wrap` at the box's width (`lines` a page), the speaker's name and colour, a choice's options with a marker
  (up / down, or a pointer through `dialogue_option_at`), and auto-advance. Its rules are pure (`dialogue_update` with
  a `DialogueInput`: go on, move, point, done) and push the game's events: a `DialogueConfig` (from
  `dialogue_config_default`) names the game's speakers (`DialogueSpeaker` table), its events for a line, a blip, a
  choice moved and made, and its `sound` verb, whose event the box pushes by name; other commands stay in
  `run.cmds[]` for the game. `dialogue_draw` draws the box in the reading face. Lab: DIALOGUE. Closes the gap "a
  dialogue box" (only `ui/speech.h`'s one line over a point existed). Nothing changes for a game.
- May: keep a game's progress in save slots (`systems/slots.h`, core part): several slots, each a `SlotData` of named
  values (flags, counters, choices), the act, scene and checkpoint, the time played, a label and a caller's stamp for
  "when"; text written atomically (a temp renamed over), versioned (the format's and the game's own), a missing slot
  reported empty and a damaged or newer one reported and never half-loaded; Continue picks the newest. The pure half
  (`slot_encode` / `slot_decode`) is for the World and tests, the file half (`save_slots_*`) for the hooks, given the
  folder `GAME_STARTED_UP` gets (NULL in an unattended run: no file touched). Closes the gap "story state and save
  slots" (`systems/save.h` kept settings and craft only). Guide: 03-rules-and-lists.md, "Save slots: a story's
  progress"; lab `save_slots`. Nothing changes for an existing game.
- May: keep a journal or logbook of entries between sessions: `systems/journal.h` (a fixed list of 64 entries, each
  added once by its key, in categories of the game's own, with a time stamp, read and done marks; newest-first lists,
  unread counts; refuse or drop the oldest when full) and its text form (`journal_encode` / `journal_decode`, or
  `journal_decode_kv` from a game's own `kv_parse`), so it sits in the game's save file. `ui/journal_draw.h` draws it
  as a tabbed panel with a scrolling list and the chosen entry's words (wrapped by `vecfont_wrap` in the style's
  `text_face`, the reading face by default), and moves the reader's place (`JournalView`). The lab JOURNAL shows it. Nothing changes for a game.
- May: a synthesiser layer can start late and strike each note again (`audio/sfx_internal.h`). `.delay` is the seconds
  of silence before a layer starts (the sound lasts until its last layer ends); `.restrike`, with `.steps` above 1,
  gives every note the whole envelope again. A two-tone "ding-dong" now strikes its second tone (two layers, the
  second delayed) instead of stepping one held tone down; a bell can ring three times; a layer repeated later is an
  echo. Both fields come last in `Layer` and default to off: every existing design renders exactly as before (the new
  `<id>.sfx` test compares every sound with a frozen copy of the old synthesiser, bit for bit). Also new:
  `sfx_length` and `sfx_render` (`audio/sfx.h`: a sound into a buffer of the caller's, no allocation), and
  `sfx_design`, `sfx_design_length`, `sfx_design_render` (`audio/sfx_internal.h`: read a design, or make one written in
  place). The labs' SYNTH lab plays and draws three such sounds beside the same sounds without the fields; the labs
  gained `EVT_LAB_SOUND` (its value the sound to play) for it. Nothing changes for a game.
- May: collide turned shapes by their shape, not only their box: `physics/poly2d.h` (part 2d). A `Poly2` is a convex
  polygon of up to 8 corners held by value; `poly2_rect`, `poly2_triangle`, `poly2_regular` and `poly2_turned` build
  it turned and placed; `poly2_contains` (point inside), `poly2_points_inside` (the corners of one inside another),
  `poly2_overlap` (the separating axis test, with the least push-out), `poly2_circle` (a circle's push-out) and
  `poly2_ray` (where a segment enters, and the edge's normal). `core/math.h` gains `vec2_dot`, `vec2_cross`,
  `vec2_perp`, `vec2_rotate` and `vec2_normalise` (with a fallback, as `vec3_normalise`); a game that wrote its own
  under these names removes them. The POLY2D lab shows it. Closes the gaps "no 2D polygon collision" and "no
  vec2_rotate, vec2_dot or normalise".
- May: show a 2D world as an eye inside its plane sees it: `render/eyeview.h` (part 2d), a projection from 2D to 1D.
  `eyeview_cast` sends a ray per column from an eye against a fixed array of `EyeShape` polygons and keeps the nearest
  hit, dimmed by an `EyeViewFog` (clear up to one distance, dark past another); an `EyeShape` is a `Poly2`
  (`physics/poly2d.h`) and a brightness, built with poly2d's builders, so what the eye sees is what collides; `eyeview_profile` reads one shape out of the columns as numbers a bot can use
  (its run, its nearest point, how sharply it falls away from it); `eyeview_draw_strip` draws the columns as a band of
  light in each shape's colour. The EYEVIEW lab shows it. Closes the gap "a one-dimensional eye-view".
- May: darkness over a flat world, with lights (`render/fog2d.h`, part 2d): `fog2d_light` says how lit a point is
  (1 within a light's clear radius, falling smoothly to the fog's floor at its sight radius; overlapping lights take the
  brightest), `fog2d_fade` dims a colour by it, and `fog2d_draw_darkness` lays a see-through darkness over the view
  with holes round any number of lights (one grid of gradient quads, split at the holes' edges, within a vertex budget,
  in world units through `render/camera.h` at any zoom). Closes the gap "no 2D fog, darkness or light radius". The lab
  `fog2d` shows it. Nothing changes for a game.
- May: draw a 2D Tilemap's minimap: `ui/tilemap_minimap.h` (part 2d). `tilemap_minimap_fit` (the whole map) or
  `tilemap_minimap_follow` (centred on the player, at a scale), then the walls (`tilemap_draw_minimap`: one bar a run of
  wall cells that touch floor, so a whole map stays well inside the vertex budget; an optional `known` query draws
  unexplored walls dim or hides them), filled cells (`tilemap_minimap_cells`: the explored floor, a room lit), the
  camera's view, blips (`TilemapBlip`: squares, or diamonds held at the rim as arrows while off the map), the player's
  heading arrow and a frame; nothing is drawn outside the rectangle. Closes the gap that `ui/minimap.h` suits only square
  3D worlds that wrap: a top-down game no longer draws its own map from the Tilemap. Lab: `tilemap_minimap`. Nothing
  changes for a game.
- May: places of their own joined by doors, for a 2D game whose world is more than one map (the rooms of a house,
  the streets of a town): `systems/places2d.h` (2d part). A table of places (bounds, or a Tilemap's cells through
  `places2_add_place_map`) and doors (a rectangle in one place, an arrival point and facing in another, an optional key:
  `Keys2`, `keys2_with`, `keys2_has`); `places2_check`, the pure "which door does this box touch"; a `Travel2` per body
  ticked by `travel2_tick`: fade out, the place swapped (the `TRAVEL2_ARRIVED` step: the game puts the body at the
  door's `arrive`), black, fade in, with a locked door told once a visit and the re-arm rule (a door the body arrives
  standing in does not take it back until it has stepped out); `travel2_fade` and `places2_draw_fade` draw the fade.
  Recipe: docs/guide/06-2d-recipes.md, "Places joined by doors, with a fade between"; lab: DOORS2D. Closes the story
  games' gap "places joined by doors" (`systems/doors3d.h` is 3D only; `physics/tilemap.h` is one map). Nothing
  changes for a game.
- May: people who live in a top-down world, and a bot that walks to a goal: `systems/people2d.h` (part 2d). A fixed pool
  of people, each keeping a schedule of up to eight stops (a place, an arrive-by time of day or a stay, a facing, a bark
  id) on the game's own clock: each sets off in time, plans a path round a `Tilemap`'s walls (a breadth-first search,
  straightened), turns at a capped rate, plans again when a wall appears across the way, and when a stop is shut off
  tries again and then gives it up and goes on with the day. A script's order (`people2d_go_now`, held until
  `people2d_resume`); events out (set off, arrived with its bark, blocked, gave up); pure and deterministic.
  `people2d_steer_to` turns "walk to that spot" into a move input (-1..1), so a demo bot can walk the player to the
  next goal through a maze. Closes the gaps "people who live in the world" and "a bot that plays to goals" of a 2D
  story game. Seen in the lab PEOPLE2D. Nothing changes for a game.
- May: traffic on routes (`systems/route.h`, part core). A `Route` of up to 32 waypoints (a loop or one-way, a wait at
  each) and a `RouteFollower` per mover: far, moved exactly along the line by time (`route_far_update`, deterministic
  however the time is cut into ticks; `route_far_advance` by distance); near, a body (place and velocity) steered for a
  point ahead on the route, cutting corners a little and slowing into stops (`route_near_update`, a `RouteSteer`); the
  handovers without a jump (`route_to_near`, `route_to_far`); and a `RouteLod` that picks the near movers by distance
  with a band of hysteresis and a budget per tick (`route_lod_update`). Closes the gap "steering helpers but no route
  following and no cheap far simulation" a space game with traffic met. The ROUTES lab shows it. Nothing changes for a
  game.
- May: a world bigger than a float holds (a solar system, a long flight): `render3d/dvec3.h` (3d part, header only)
  gives `DVec3`, places in doubles with the basic operations, `dvec3_relative(p, origin)` (the difference taken in
  doubles, then made a float `Vec3` for the views), and `DVec3Origin`, a floating origin that rebases to the camera
  past its reach (`dvec3_origin_init`, `dvec3_origin_follow`, `dvec3_origin_local`, `dvec3_origin_world`), so
  `view3_*`, `view3r_*` and `painter3_*` only ever see small floats. A game with its own double vector can switch to
  it (names: `dvec3_to_vec3_from(p, o)` is `dvec3_relative(p, o)`). Recipe: docs/guide/07-3d-recipes.md; lab: DVEC3
  (plain floats against the origin, a billion metres out); test: `tests/test_dvec3.c`. Must (only a game with a
  `DVec3` or `dvec3_*` of its own): the engine's tests `<id>.dvec3` and `<id>.kepler` are built with the game's
  headers, so its own names clash; delete them and include `render3d/dvec3.h` (the same fields and operations).
- May: orbits from the clock (`render3d/kepler.h`, part 3d). A `KeplerOrbit` (semi-major axis, eccentricity, incline,
  node, periapsis, period, phase) gives a body's place and velocity at any time in doubles (`kepler_position`,
  `kepler_velocity`: worked out from the time, never stepped, so nothing drifts and the time may run at any speed),
  points along it (`kepler_point_at_angle`, `kepler_points`), Kepler's equation and third law
  (`kepler_eccentric_anomaly`, `kepler_period_for`, `kepler_mu_for`), its ring drawn cut at the near plane
  (`kepler_draw_orbit`, `kepler_draw_orbit_r` for a rolling camera), and gravity wells (`kepler_well_pull`: mu / d^2
  inside a radius, none outside; `kepler_well_find`: the innermost well holding a point). Closes the gap "nothing for
  orbits" a space game met. Places and velocities are `DVec3` (`render3d/dvec3.h`), a well's centre too, so they
  go straight into a floating origin. The KEPLER lab shows it. Nothing changes for a game.
- May: draw planets with `render3d/sphere3d.h` (part 3d): lit spheres through the 2D batch, any number of them.
  `sphere3_draw_lit` draws a dot, a 2D disc (night fill, steps of light to a terminator of chosen softness, bands of
  latitude, an atmosphere rim, an outline) or, once the sphere reaches the near plane or covers several screens, the
  ground, a grid and the horizon in 3D; `sphere3_draw_rings_back` / `_front` draw rings in two halves round it (split at
  the sphere's horizon plane, so the sphere hides the far half and the near half crosses it); `sphere3_project` says how
  a sphere is seen and where, `sphere3_surface_line` draws a game's own patterns on it. Closes the gap of a vector
  sphere (a `Mesh3` holds 48 points; the lit pass paints one backdrop planet). The lab SPHERES shows it. Nothing
  changes for a game.
- May: an orthographic camera and picking. `view3_set_ortho(&v, half_height)` (`render3d/view3d.h`) turns a `View3`
  (or a `View3R`'s base) orthographic, for a tilted map or a diorama: every view3_ drawing, clipping, particle and
  billboard path draws it unchanged, depths still sort and fog. `view3_scale(&v, depth)` is the screen units per world
  unit in either projection (use it where a game wrote `focal / depth`; the projected starter does); `view3_forward`,
  `view3_up`. New `render3d/pick3d.h`: `view3_screen_ray` / `view3r_screen_ray` (the pointer's ray, for
  `physics/collide3d.h`'s ray tests), `view3_screen_ground`, `view3_pick_nearest` / `view3r_pick_nearest` (the point
  projected nearest the pointer). The lab ORTHO PICK shows them. `View3` has a new field, `ortho`, set by `view3_init`:
  nothing changes for a game.
- May: show speed in a projected 3D game with `render3d/speedfx3d.h` (part 3d): `speedfx3_fov` / `speedfx3_fov_log` give
  the field of view a speed wants, a `SpeedFx3Fov` eases the view towards it tick by tick (`speedfx3_fov_follow`,
  `speedfx3_fov_at`), and a jump or warp draws a tunnel of rings and streaks along the view with its spool-up
  (`speedfx3_draw_spool`, `speedfx3_draw_jump`, `speedfx3_draw_tunnel`, a `SpeedFx3Tunnel` look from
  `speedfx3_tunnel_default(seed)`), deterministic from the seed and the time. Closes the gap of a fixed view and no
  jump tunnel (a game drawing its own can move to these). Speed streaks stay `sky3_draw_dust`. A lab, SPEED FX
  (`NEON_LAB=speedfx`): a ship through a field of markers, W/S the throttle, FIRE a jump. Nothing changes for a game.
- May: draw a solar system's bodies through the painter (`render3d/farscale3d.h`). `farscale3_body` moves a far body
  in along the line from the eye and shrinks it by the same share (the same place and size on the screen, from numbers
  no larger than a cap; the drawn distance never decreases as the true one grows). `farscale3_sphere_key` and
  `farscale3_point_key` are painter keys by distance from the eye, a sphere's being the distance to its outline: a
  ship in front of a planet's near side is drawn after it, a moon behind its edge before it, and a planet flown low
  over (its centre below the camera, its usual depth about 0) no longer covers the ship ahead. `farscale3_sphere_hides`
  is the exact test. Closes the "sorting at system scale" gap of a game drawn at that scale. The FAR BODIES lab shows
  it with and without. `Painter3` is unchanged: nothing changes for a game that does not use it.
- May: a cockpit round a cockpit eye: `ui/cockpit.h` (part 3d) draws, in screen units after the world, a canopy frame (two
  struts from the dash to the top corners, a bow across the top, the dash line with its hump, a dash panel and a tint over
  the glass, all from a `CockpitStyle`; `cockpit_style_default()` is a fighter's) and dash gauges made of neon lines (a
  speed tape, a throttle bar, an attitude ball from the pitch and roll: `cockpit_draw_gauges`, or each alone). A
  `CockpitPose` (a small roll and an offset) makes it all sway against the world; `cockpit_point` hangs a game's own
  instruments on it. Closes the "no cockpit frame" gap: a game with a rigid `chase3` cockpit eye no longer draws its
  canopy by hand. The COCKPIT lab flies through a field of markers from the cockpit. Nothing changes for a game.
- May: run clang-tidy on macOS. On Apple the `tidy` target also finds the clang-tidy bundled with JetBrains CLion and
  Homebrew's llvm (`-DCLANG_TIDY=<path>` names another), and passes what a clang-tidy not built by Apple needs: the
  target (`--target=<arch>-apple-macosx<version>`), the SDK when CMake does not, and Apple clang's own headers when
  the clang-tidy has none (with `-DSTBI_NO_SIMD`: those older headers' SIMD intrinsics do not parse in a newer
  clang). docs/BUILDING_ON_MACOS.md, "clang-tidy". Build tooling only: no lab.
- The newer clang-tidy's findings are fixed for every platform: the engine's tests compare values bit for bit through
  `same_bytes` (tests/test_common.h), which says why bytes and not members (a determinism check; 0 and -0 differ) and
  when it is safe (no padding, or padding zeroed); `test_perf.c` keeps its block when a `realloc` fails; the labs'
  `lab_info` takes an `int` index, so the list draws its rows without casting to the enum. A game's own tests may use
  `same_bytes` too; nothing changes for a game.
- May: one game with several kinds of view (a flat world, a line, a world in perspective): the kinds are starters,
  not limits, since every game is built with all the parts. The recipe: docs/guide/01-start.md, "One game, several
  kinds of view" (a mode per scene in one World, each drawn with its own camera, one input and one save; the labs are
  the worked example). Docs only: no lab.

## 0.35 (2026-12-01): macOS, drawing through Metal

- May: build on macOS (docs/BUILDING_ON_MACOS.md, `tools/setup_macos.sh`). On Apple the build also translates every
  SPIR-V shader to MSL (`shadercross`); `render/shader.c` loads the `.msl` when the GPU device takes MSL, and
  `core/app.c` asks for SPIR-V or MSL. A game's own shaders (`NEON_GAME_SHADERS`) get the same, with no change.
  On Apple the build searches `NEON_DEPS_DIR` (default `~/.local/neon-deps`), so CLion builds with no settings.
- On Apple, `NEON_SANITIZE` (ASan and UBSan in Debug builds) defaults to OFF: with them a 3D game's Debug build ran
  at a few frames a second on an Intel Mac (docs/BUILDING_ON_MACOS.md). `-DNEON_SANITIZE=ON` turns them on. Linux
  is unchanged.
- Fixed for Clang: three static shape tables initialised from `static const Color` variables (a GCC extension) in
  `sample/game/howto_pages.c` and the 2d starter's `ship.c` and `world_draw.c` now use macros; four `backdrop.h` files
  and `halls/game/world_draw.c` gained their final newline.
- Fixed: `systems/nav3d.c` zeroes each node before filling it, so two builds of a map are equal byte for byte with any
  compiler (Clang left the padding unset). `core/heapcount.h`'s `heapcount_rss_bytes` reports on macOS too.
- Fixed: the `kit.new_game` and `kit.optional_lists` tests pass the build's `CMAKE_MAKE_PROGRAM` to the CMake they
  run, so they pass where Ninja is not on the PATH (CLion's bundled Ninja).

## 0.34 (2026-11-30): water: a sea with waves, surf and shallows in the lit pass

**May: water in the lit pass** (`render3d/depth3d_water.h`). A `Depth3Water` (a plain value: a sea `level`, up to
eight Gerstner `Depth3Wave`s, the look) is drawn by `depth3_water_draw(d, &w, time)` between `depth3_begin` and
`depth3_end`, after `depth3_water_init(d)` once: nested rings of the ground's grid round the eye, the waves made in the
vertex shader, culled block by block, blended last in the main pass (no shadow cast; the sun's received). The look: deep
to shallow colour by the depth over a shore (`w.shore`, a `Depth3Terrain`), foam on crests and along the shore, a
fresnel mix of the sky and the sun's glint, the many lights, fog, the ground seen through the shallows; ripples
(`depth3_water_ripple`) for splashes and wakes. The rules read the same surface: `depth3_water_height_at` and
`depth3_water_normal_at` (a floating ship, a buoy), `depth3_water_height_seen` for drawing far things on the waves as
drawn. `depth3_water_sea(&w, storm, wind)` fills a natural sea from a calm-to-storm amount. Every GPU object goes
through the ledger ("water.*" tags); nothing is allocated per frame. halls: `NEON_HALLS_WATER_DEMO=1` (or
`NEON_HALLS_DEPTH_DEMO=water`) draws a beach, a sea, a boat, buoys and crates. Tests: `<id>.water3d`.

## 0.33 (2026-11-30): four times the mesh copies, a reach with a look, a World of any size

**May: four times the mesh copies, and a reach with a look.** `DEPTH3_MAX_INSTANCES` is 32768 a frame (was 8192: a
4 km city's buildings, lit windows, lamps and ground tiles together went past it); the instance buffers grow with it
(about 7.9 MB on the GPU for the three passes' regions, allocated once). `depth3_mesh_draw_reach_look` takes a
`Depth3Reach` and a `Depth3InstanceLook` together (a glowing lamp head left out past a distance); `depth3_mesh_draw`,
`_reach` and `_look` are it with NULLs. Tests: `<id>.lights3d` (the call with both, in a collecting pass).

**Fix: a World of any size.** `main` keeps the App (and so the game's World) in static storage, not on the stack: a
World past about 8 MB (a 4 km city with its citizens) overflowed the stack at start.

## 0.32 (2026-11-30): a frame-rate cap and a performance overlay, the GPU memory ledger, culling, many lights; the gate is the starters and one outside game

**The gate is the starters and one outside game; no compatibility shims** (decided 2026-11-30). `tools/check_games.sh` now
builds and tests the engine's examples, the three starters as they are AND as games generated from them by
`tools/new_game.py`, and one outside game (with its replay fingerprints); the other games on the
engine are samples, outside the gate. It builds and tests with
`NEON_CHECK_JOBS` threads (12 unless set). `NEON_GAME_NEEDS_KIT` is documentation: a newer one than the engine's is a
warning, no longer a stop. TECH_DEBT's port log is now the migration notes (what an older game does), not a merge rule.

**Progress may reset in 0.32:** a save written before engine 0.28 keeps its craft under the old keys
`ship_fast_unlocked` / `ship_heavy_unlocked`, which are no longer read (`systems/save.c`): those craft must be earned
again. Nothing else in a save changes.

**May: a frame-rate cap the player chooses, vsync on or off, and no frames for a window nobody sees.** The settings screen
gains FRAME RATE (DISPLAY, 30, 60, 75, 90, 120, 144, 165, 240 or UNLIMITED; 60 for a new player), VSYNC and PERFORMANCE,
saved as `frame_cap`, `vsync` and `show_perf` in `save.cfg` (`systems/save.h`). `core/pacing.h` keeps the cap: a
pure plan picks the swapchain's present mode (VSYNC when the cap is at the refresh, MAILBOX plus a timer under it,
IMMEDIATE plus the timer with vsync off), a deadline schedule that does not drift, and a sleep that ends in a short spin
(twice the OS sleep's measured lateness) so frames start on time; a frame within 4 % of its nominal length is handed to
the fixed tick as exactly that, so a 60 cap runs one tick a frame and a 30 cap two. A minimised or covered window draws
nothing and wakes `tune.pace_hidden_fps` (10) times a second; an unfocused one is capped at `tune.pace_unfocused_fps`
(30; 0 = no lower cap). A benchmark, a snapshot run and a `--check` are never paced, so their numbers and pictures are
unchanged. The settings screen's rows are a little shorter to fit three more. Tests: `<id>.helpers` (the plan, the
schedule, the spin, the snap to whole ticks, the settings through the save text).

**May: the performance overlay** (`ui/perf_overlay.h`). F12 in every build (F12 can no longer be bound), SETTINGS:
PERFORMANCE, or `NEON_PERF=1`: fps, average, p99 and worst frame over the last second, the CPU's own ms, the swapchain
wait and the pacer's sleep, the cap and its present mode, the depth pass's vertices, mesh instances and lights, and a graph
of the last 240 frames. The GPU's own ms with `NEON_PERF_GPU=1` (frames fenced one by one: SDL3's GPU API has no
timestamp queries, so that run is slower). `NEON_PERF_LOG=1` logs the summary once a second. Optional hook
`GAME_PERF_LINES` (`game/game_info.h`) adds up to three lines of the game's own. `RendererStats` gains
`pass_instances` and `pass_lights`, reported by `depth3_end` through the new `renderer_report_pass_counts`; the
swapchain wait (`RendererTiming.wait_ms`) is measured in every run. Tests: `<id>.helpers` (the summary and its p99
from a ring that wrapped, the GPU average over timed frames only).

**Docs: the sprite and billboard path is for 2D games.** In a 3D game, `render3d/billboard.h`,
`view3_textured_triangle` and the renderer's atlas mode are deprecated: draw vector shapes and meshes. Nothing is
removed and the games that use them keep working (`docs/MAKING_A_GAME.md`, `docs/guide/07-3d-recipes.md`).

**May: a GPU memory ledger, a leak check at shutdown, churn and heap counts in the benchmark, and a soak run.**
`render/gpu_ledger.h` (part core): every GPU object the engine makes (buffers, textures, transfer buffers, samplers,
pipelines, shaders) is made and released through small wrappers (`gpu_create_buffer` / `gpu_release_buffer`, and the
same for `_texture`, `_transfer`, `_sampler`, `_pipeline`, `_shader`) that write it in a ledger with a short tag
(`depth3.mesh`, `terrain.height`, `postfx.target`...): counts and bytes by kind and by tag, alive now, at the peak, and
made and released in the last frame (`gpu_ledger_frame_end`, called by the main loop). Pure accounting in static memory (a
hash table of up to 16384 live objects, 96 tags), no allocation; the core (`gpu_ledger_note_create` / `_release`) is
tested headless. To read it: `gpu_ledger_totals`, `gpu_ledger_live_bytes`, `gpu_ledger_live_count`, `gpu_ledger_tag`,
`gpu_ledger_format` (one line, for an overlay). **At shutdown**, after the game's `GAME_GPU_SHUTDOWN` and the engine's own
releases, every object still alive is logged by tag (`gpu_ledger_report_leaks`); a Debug build and every unattended run
(`--check`, `NEON_BENCH`, snapshots) then exits with code 3 (`GPU_LEDGER_EXIT_LEAK`), and so does a release of an object
the ledger never saw made. `core/heapcount.h`: `main` hands SDL counting memory functions first of all
(`heapcount_install`), so every `SDL_malloc` / `SDL_calloc` / `SDL_realloc` / `SDL_free` is counted (works under ASan);
`heapcount_last_frame`, `heapcount_live`, and the process's RSS and the card's VRAM in use (Linux). The benchmark's report
gains a line per scene: `gpu memory: ... | gpu objects created a frame: avg max (frames) | heap allocations a frame: avg
max` (`bench_format_memory`). `NEON_BENCH_SOAK=<minutes>` (with `NEON_BENCH=1`) plays the first game scene that long
and logs every 30 s (`NEON_BENCH_SOAK_EVERY`) the GPU ledger, RSS, heap blocks and allocations a frame, frame p50 / p99 and
the VRAM, then a verdict, STABLE, GROWING or CHURNING (`bench_soak_verdict`), exiting with code 4 on the last two
(`core/bench_soak.c`). Tests: `<id>.helpers` (`test_gpu_ledger`, `test_heapcount`, `test_sort`, `test_staging_size`,
`test_bench_memory`, `test_gpu_ledger_churn`: the same objects made and released 200 times, nothing grows),
`<id>.depth3d` (`test_mesh_leak`: a game that forgets `depth3_mesh_release` is reported; `test_steady_frame`: 100
headless frames of a mesh, a ground rectangle sent again and the ground drawn allocate nothing and make no GPU object).

**May: no GPU object made and no allocation in a steady frame.** `render/gpu_staging.h`: a transfer buffer kept for
uploads (grown to a power of two up to 1 MB, mapped with SDL's cycle flag); a bigger upload gets one of its own, released
at once. The depth pass (`Depth3.staging`: mesh uploads) and each `Depth3Terrain` (`staging`: heights and colours) use it,
so `depth3_terrain_upload` of a rectangle every frame (ground dug or flooded) makes nothing: measured in halls' proving
ground with `NEON_HALLS_DEPTH_DEMO_PULSE=1` (a 32 x 32 patch sent every frame), one transfer buffer and 13 heap allocations
a frame before, none after. `core/sort.h`: `sort_array`, a heapsort that never allocates, replaces `SDL_qsort` (which
allocates its pivot on every call) in the depth pass's instance sort and `painter3_sort`: one allocation a frame fewer for
every game that draws meshes or painter's faces (same order: both comparisons end with a tie-breaker).

**Must, only for a game that makes GPU objects of its own** (a pass of its own, released in `GAME_GPU_SHUTDOWN`):
release a shader returned by `shader_load` with `gpu_release_shader` instead of `SDL_ReleaseGPUShader` (it was counted
when made: released past the ledger it is reported as a leak, and a Debug run exits with code 3). Making its own objects
with the `gpu_create_...` wrappers is optional and recommended (they are then counted and their leaks reported). None of
the example games, starters or games in their own repositories makes GPU objects of its own.

**May: culling in the lit pass: mesh copies, ground blocks and shadow casters left out where they cannot be seen.**
`render3d/depth3d_cull.h` (part fps): `depth3_end` works out the camera's frustum (planes from the view-projection
matrix) and each shadow map's sides once a frame, then keeps each retained mesh copy (a sphere round the mesh, placed with
the copy) and each ground block (every ring is now drawn as 8 x 8 blocks of 16 x 16 cells, a box from the field's lowest
and highest heights, kept per 16-texel tile and updated with each upload) only in the passes that can show it: the main
pass when it is in view, a shadow map when it lies in that map's square AND its shadow, swept away from the sun and
widened by the map's filter and bias, can fall on something in view. Conservative: nothing visible is ever left out.
Nothing to change in a game: what was drawn before is drawn the same. New and optional: `depth3_mesh_draw_reach` with a
`Depth3Reach` (a copy drawn only within a distance, or while it spans enough pixels); `depth3_instance_bounds` and
`depth3_projected_radius` (to pick a level of detail); `depth3_set_culling(d, false)` to compare; the pure tests
`depth3_frustum_from_matrix`, `depth3_sphere_visible`, `depth3_box_visible`, `depth3_sweep_visible`,
`depth3_sphere_placed`; for the ground `depth3_terrain_height_range` and `depth3_terrain_block_box`. `Depth3Mesh` gains
`centre` and `radius`, `Depth3Terrain` `bounds` and `bound_levels` (allocated with the terrain), and the instance
buffer room for each pass's copies (three times the old size). A collecting pass culls nothing (tests count as before).

**May: the benchmark counts what culling kept, and splits the frame's time by part.** A scene drawn with the lit pass
gets "culling, a frame: mesh copies n, drawn n main, n shadow | ground blocks n, drawn n main, n shadow" (`depth3_end`
reports through the new `renderer_report_cull`; `RendererStats` gains `cull`, a `RendererCull`).
`NEON_BENCH_SKIP=shadow,meshes,terrain,stream,cull,depth,bloom` (any of them) leaves parts of the frame out for a whole
run (`RendererTiming.skip`, `RENDERER_SKIP_*` in `render/renderer.h`), and `NEON_BENCH_PARTS=1` does those runs itself:
each scene is measured whole, then once without each part, and one more line reads "where the time goes (gpu ms a frame):
whole x | shadow maps x | meshes x | ground x | streamed x | 3D pass x | bloom x | culling saves x" (`bench_format_parts`;
the GPU's own ms with `NEON_BENCH_GPU=1` too, since SDL3's GPU API has no timestamp queries). Halls' proving ground takes
`NEON_HALLS_DEPTH_DEMO_ROCKS=n` (up to 8000 rocks) to stress the culling. Tests: `<id>.depth3d` (`test_cull_shapes`,
`test_cull_passes`, `test_cull_terrain`), `<id>.helpers` (the culling line, `NEON_BENCH_SKIP`'s list, the parts line).

**May: many point and spot lights in the lit pass, clustered.** `render3d/depth3d_lights.h` (part fps): between
`depth3_begin` and `depth3_end`, `depth3_add_light(d, &lamp)` adds a `Depth3Lamp` (a copied value): a point light, or a
SPOT with a cone (`depth3_spot(pos, dir, radius, color, inner, outer)`: a torch, a headlight). Up to
`DEPTH3_MAX_FRAME_LIGHTS` (4096) a frame beside the scene's own `Depth3Scene.lights`, which go the same way (so the old
limit of 16 in the shader is gone; `DEPTH3_MAX_LIGHTS` stays 16 for the scene's array). Each frame `depth3_end` leaves out
the lights out of view, faded out, black or of no radius; keeps at most `DEPTH3_MAX_SHADED_LIGHTS` (1024), the most
important (brightest and nearest, `depth3_lamp_importance`); and lists, for each of 16 x 9 screen tiles x 24 slices of
distance ("clustered shading", 3456 boxes), the lights whose sphere (or cone) reaches it. A pixel loops over its own box's
list only. Lists are two storage buffers read by `kit_depth3d.frag`, made once by `depth3_init` (no allocation per frame;
at most `DEPTH3_MAX_LIGHT_REFS` (box, light) pairs, `light_refs_dropped` counts the rest). New
`Depth3Scene.light_fade_distance` (0: as before, never): lights fade out smoothly with their distance from the eye over
the last fifth of it, and it sets how deep the clusters reach; a `Depth3Lamp` may have its own `fade_distance`.
`Depth3` gains `lights_shaded`, `lights_dropped`, `light_refs_dropped`; the renderer gains `renderer_report_lights`
(`RendererStats.pass_lights`, `pass_lights_dropped`) and the benchmark's depth-pass line tells "lights shaded n (most
in a frame), dropped m" when a scene had lights. `render/shader.h` gains `shader_load_storage` (a shader with storage
buffers). No shadows from these lights (only the sun's). Pure helpers for tests: `depth3_light_grid`,
`depth3_light_slice`, `depth3_lamp_fade`, `depth3_lamp_sphere`, `depth3_lamp_cells`, `depth3_lamp_pick`. A game
that adds no light and sets no fade is lit exactly as before. Halls gains an opt-in proving ground,
`NEON_HALLS_LIGHTS=n` (any build, off by default; `halls/game/lights_demo.c`): the halls by night, lit by n moving
coloured lights, every sixth a sweeping spot, each with a glowing marker. Tests: `<id>.depth3d` (`test_light_cells`:
the grid, the boxes a point or spot light touches, never leaving out one it lights; `test_light_pick`: the fade,
importance and pick), `<id>.helpers` (the bench line).

**May: a glow colour and a see-through per mesh instance.** `render3d/depth3d_mesh.h`: `depth3_mesh_draw_look(d, &mesh,
&instance, &look)` with a `Depth3InstanceLook` (a glow colour: the copy glows in that colour instead of its tinted albedo's
and keeps casting its shadow; a see-through 0..1 joined with the faces' own, as `depth3_set_see_through`, over a half
casting no shadow). NULL or all zero is `depth3_mesh_draw`. A struct of its own so games' positional `Depth3Instance`
initialisers do not change. An instance is 80 bytes on the GPU (was 64). `depth3_instance_vertex_look` is the shader's
arithmetic on the CPU (a collecting pass draws with it). Tests: `<id>.depth3d` (`test_instance_look`).

## 0.31 (2026-11-30): geometry kept on the GPU (meshes by instancing, a height-field ground), the benchmark says CPU- or GPU-bound

**May: the benchmark says whether a frame waits for the CPU or the GPU, and how full the depth pass is.**
`NEON_BENCH=1` adds a line per scene: the CPU's own time a frame (update + draw + submit, less waiting), the time
spent waiting for a swapchain image, the share of frames that started with the GPU still on an earlier one, and
"bound by: the CPU / the GPU / the display (vsync on) / both" (`bench_bound_by`). SDL3's GPU API has no timestamp
queries, so the GPU's own time comes from a fence: `NEON_BENCH_GPU=1` (with `NEON_BENCH=1`) waits for each frame's
fence right after submitting it and reports "gpu ~x ms (submit to done)"; CPU and GPU no longer overlap then, so the
fps of that run is lower (`core/bench.h`, `render/renderer_timing.c`). A scene drawn with the lit depth pass also
gets "depth pass: vertices used / capacity, dropped": `depth3_end` reports them through the new
`renderer_report_pass` (`render/renderer.h`; `RendererStats` gains `pass_vertices`, `pass_capacity`,
`pass_dropped`). Normal and snapshot runs submit exactly as before. Tests: `<id>.helpers` (the bound-by decision,
the report lines), `<id>.depth3d` (the pass report).

**May: meshes kept on the GPU, drawn by instancing, in the lit pass.** `render3d/depth3d_mesh.h` (part fps): a
`Depth3Mesh` made once from an array of `Depth3Vertex` (`depth3_mesh_init`, copied into a GPU buffer of its own;
`depth3_mesh_release`), and each frame `depth3_mesh_draw(d, &mesh, &instance)` adds a copy placed by a `Depth3Instance`
(a position, three axes whose lengths scale it, a tint, a glow; `depth3_instance(pos, yaw, scale)`, `frame3_instance(&frame)`
in `render3d/shape3d.h`). `depth3_end` draws every mesh's copies in one instanced draw, in the main pass and in the shadow
pass; copies added after `depth3_end_casters` cast no shadow; normals follow any stretch (the inverse transpose). At most
`DEPTH3_MAX_INSTANCES` (8192) a frame, in a list allocated once with the first mesh (`instances_dropped` counts the rest). In
a collecting pass a mesh draw writes its moved vertices (`depth3_instance_vertex`), so tests count them as before. New
engine shaders `kit_depth3d_mesh.vert` and `kit_shadow3d_mesh.vert`. A game that makes no mesh pays nothing and draws
exactly as before. Halls gains an opt-in proving ground (`NEON_HALLS_DEPTH_DEMO=stream|gpu`, `halls/game/depth_demo.c`):
off by default, the game unchanged (with the ground below, it draws both kinds of GPU geometry). Tests: `<id>.depth3d` (`test_mesh_collect`).

**May: ground kept on the GPU, drawn round the eye in rings.** `render3d/depth3d_terrain.h` (part fps): a `Depth3Terrain`, a
square height field (a power of two of texels, 16 .. 8192, `metres_per_texel` apart, wrapping) kept on the GPU as a float
texture with a level per ring size, and an optional albedo texture of the same layout. `depth3_terrain_init`,
`depth3_terrain_upload` (all or a rectangle, from the game's float array), `depth3_terrain_upload_albedo`,
`depth3_terrain_release`; each frame `depth3_terrain_draw(d, &terrain, &look)`: nested rings of one fixed 128 x 128 grid
(geometry clipmaps), each twice the spacing of the one inside and snapped to its own grid, heights and normals read in the
vertex shader, morphing into the coarser ring over their outer cells (no cracks, no popping), drawn in the main pass and
the shadow pass (far rings left out of it). `Depth3TerrainLook` (`depth3_terrain_look_default`): a flat and a steep
material chosen per pixel by the slope with a dithered band, a tint, the number of rings, and an optional curve (the
ground drops by distance² / 2R; `depth3_terrain_drop` for things on it). Pure helpers for tests: `depth3_terrain_texel`,
`depth3_terrain_rings`, `depth3_terrain_vertex` (the vertex shader's arithmetic). New engine shaders
`kit_depth3d_terrain.vert`, `kit_shadow3d_terrain.vert` and the include `kit_terrain3d.glsl`; `kit_depth3d.frag` gains a
`terrain` uniform row read only for the ground's pixels (material -1), so every other face is drawn as before. Measured
in halls' proving ground (4K, Release): 700 rocks and a 128 x 128-cell ground built on the CPU, 6.35 ms of CPU a frame;
kept on the GPU, 0.07 ms (the frame 6.39 to 1.67 ms). Tests: `<id>.depth3d` (`test_terrain`: the levels, the rings, no
cracks where they meet). Limits: TECH_DEBT TD-029.

## 0.30 (2026-11-30): pathfinding, lasting world changes, HOW TO PLAY with the player's keys, the world kit's events, tidy over the tests

**May: the recorder's frame rate, a game's own scenes without `NEON_SCENE`, and a run that waits for the game's
moment** (TD-016). `NEON_SNAP_FPS=25` records at 25 frames a second of game time instead of 30 (1 to 120;
`snap_parse_fps`), and a shots file sets it with `rec_fps = 25` (`tools/capture_media.py`; its clips follow it unless
`clip_fps` is set). A game that defines `GAME_DEV_SCENE_ALWAYS` in `game/game_info.h` has its `GAME_DEV_SCENE` hook
called without `NEON_SCENE` too. A game that defines `GAME_SNAP_READY(world)` (a bool, from a const World) holds a
snapshot run until it returns true: stills and recordings count their times from that frame, and a moment that has
not come in 120 s is given up with a line in the log (`snap_wait`, `snap_waiting` in `core/snap.h`). A game without
the new hooks and a shots file without `rec_fps` work as before. Tests: `<id>.helpers` (the frame rate, the held
run), `kit.capture_media`.

**May: clang-tidy reads the tests, and `REQUIRE` for them.** The `tidy` target now analyses the kit's `tests/*.c` too, with the
same checks as the code, and a game's own `tests/*.c` when its `game.cmake` says `set(NEON_GAME_TIDY_TESTS ON)` (the
example games and the starters do, so a game made by `tools/new_game.py` does; a game without the line is analysed as
before). `tests/test_common.h` gains `REQUIRE(cond)`: a `CHECK` that, on a failure, also leaves the test function (which
returns `void`); use it where the next lines read through a pointer the check is about. `CHECK` is unchanged.

**May: changes to a generated world that last.** `systems/worldchanges.h` (part core): a `WorldChanges` record in the
World of what the player changed in a world made chunk by chunk from a seed, each change a chunk, the thing's number in
it and its new state (all the game's own numbers). `worldchanges_init` (with a forgetting policy), `worldchanges_set`,
`worldchanges_get`, `worldchanges_unset`, `worldchanges_of_chunk` (a chunk's changes as one sorted run),
`worldchanges_clear`. Fixed room for `WORLDCHANGES_MAX` (4096) changes, no allocation (about 96 KB: a World holding one
lives in static memory or the heap); when full, `WORLDCHANGES_FORGET_FARTHEST` forgets the change farthest from the
one being made, `_OLDEST` the one written longest ago, `_NOTHING` refuses the new one; `forgotten` counts them. The
arena keeps its broken crates in it (4096 of them, by chunk, the farthest forgotten first; it remembered 64, the oldest
first). Test: `<game>.systems` (`test_worldchanges`).

**May: a worked example of the land pieces, and checked diagrams.** `tests/test_land3d.c` (the `<id>.land3d` test, built
with every game) puts `physics/heightmap.h`, `physics/scatter.h`, `render3d/landdraw.h` and `ui/minimap.h` together as
a game would: a land and its woods from one seed, crashing into the ground or a standing tree, the land drawn far to near
with a tile look, and a map of the whole world. The projected cookbook's four recipes for them copy it (they copied
the test's copy of an outside game's code before). The diagrams in `docs/diagrams/` were rendered and corrected (the
layers, the parts, the contract, the frame), and `kit.docs` checks every Mermaid block's structure. Nothing to change
in a game.

**May: a rig's limb frames.** `props3_humanoid_limbs(d, &root, &look, &pose, &limbs)` draws the humanoid as
`props3_humanoid` does and fills a `Props3Limbs` with every part's frame (`Props3Limb`: pelvis, waist, chest, neck,
head, jaw, upper arms, forearms, hands, thighs, shins, feet), so a game hangs its own things on a limb;
`props3_quadruped_limbs` and `Props3QuadLimb` do the same for the quadruped. A NULL Depth3 works the frames out
without drawing. `props3_humanoid` and `props3_quadruped` draw exactly as before. Halls' shamblers carry a torch in
the right hand. Test: `<game>.props3d`.

**May: `tools/check_games.sh` from a git worktree.** Run from a linked worktree (`git worktree add`, made anywhere), it
looks for the outside games beside the main working tree (the folder above the one `git rev-parse --git-common-dir`
names) instead of beside the worktree, so it needs no `NEON_CHECK_GAMES` there. `NEON_CHECK_GAMES` still replaces the
list, and a missing folder is still an error.

**May: an optional list added to a built folder is picked up.** The engine now includes `game/sfx.def`, `music.def`,
`actions.def` and `settings.def` through one-line wrappers written into the build folder (`<build>/<id>/lists/game/`),
each naming the game's list or the engine's default; a `CONFIGURE_DEPENDS` glob re-runs the configure when one of the
four appears in or leaves `game/`. Before, a list added to a folder built without it left the engine files that had
included the default uncompiled, and the program mixed two lists (TD-020); a fresh build folder is no longer needed.
`src/defaults` is no longer on the include path (nothing included from it but these four). Nothing for a game to
change. Test: `kit.optional_lists`.

**May: the hooks are told more (TD-015).** All optional; a game that names none builds and runs as before.
- `GAME_ART_WANTED_ON(world, view, want, max)`: the streamed-pictures hook, handed a `const ScreenView *` instead of one
  flag. `state_view` (`states/state.h`) works it out from the screen stack: the `top`, `bottom` and `shown` screens,
  `game_shown`, `game_waiting` (a game on the stack under the menus: SETTINGS opened from the pause menu, the name
  entry), `backdrop_shown` and `title_loop_shown`. A game that keeps its pictures while `game_waiting` no longer has them
  let go and loaded again when SETTINGS is opened over a paused game. `GAME_ART_WANTED` is unchanged (`in_menus` is
  `title_loop_shown`) and is ignored when a game names both.
- `GAME_STARTED_UP(save_folder)`: called once by `app_init` before any player file is read, with the save folder (NULL
  in an unattended run), for files a game brings over from an older version of itself (`app_started_up`).
- `GAME_DAILY_LOCAL_DAY`: the Daily's day is the player's own date instead of UTC's (the default, unchanged); the launch
  and score screens then print the date without "UTC". New: `game_mode_daily_local`, `game_mode_daily_date`
  (`core/game_mode.h`).
- Moved, no change for a game: `app_today`, `app_music_for_world` and `app_music_wanted` are defined in the new
  `core/app_hooks.c` (still declared in `core/app.h`).
Tests: `<game>.systems` (`test_screen_view`: stacks made by hand, SETTINGS over a paused game; `test_daily_day`).

**May: no include crosses the parts' lines (TD-026).** `render3d/math3d.h` (the `Vec3` maths) is in the core part's
list now, beside `physics/wrap.h`, whose two `Vec3` forms need it; it keeps its path, so no include changes.
`render3d/sky3d.c` hashes its stars and dust by `core/hash.h`'s `hash_01` instead of `render/parallax.h`'s
`parallax_hash01` (the same numbers: the sky is unchanged). `kit.parts` has no written exceptions left. Nothing for a
game to do.

**May: HOW TO PLAY shows the player's own keys, and pictures of the game's vector shapes** (`states/howto.h`, TD-014).
A row whose icon is `HOWTO_KEYS_OF(ACTION_X)` is a KEYS row: it prints the keys and the mouse button bound to that
action at the moment the page is drawn ("HOLD LEFT CTRL OR Z": the row's name, if not `""`, goes in front), so a
rebinding on the controls screen shows at once. A row whose image is not loaded (no file, or GRAPHICS = VECTORS) asks
the new optional hook `GAME_HOWTO_PICTURE(r, row, x, y, size, time)` (`game/game_info.h`) to draw its vector
shape; without it, or when it answers false, the bright dot as before. A text row's key column is now as wide as the
page's widest key words plus `HOWTO_KEY_GAP` (48), not a fixed 420 (`HOWTO_KEY_WIDTH` stays, for a game's test that
reads it). New accessors: `howto_keys_action`, `howto_keys_words`, `howto_key_words`, `howto_key_column`.
Tables written before need no change (no field was added to `HowtoRow`). The sample (its FIRE and PAUSE rows, the
craft's hull and the pod's diamond), the arena (JUMP, FIRE, PAUSE) and the 2D and projected starters use them.
Tests: `<game>.parts` for every game, `sample.sample`, `arena.arena`.

**May: a body that finds its way through a maze.** `flow_direction_body(field, map, from, half)` (`physics/flow.h`) is
`flow_direction` for a square of half-size `half` instead of a point: it lines the body up with the row or column to
the next cell before going along it, so a thing following a flow field through corridors one cell wide never catches a
wall's corner. `tilemap_box_path_blocked(map, a, b, half)` (`physics/tilemap.h`) is `tilemap_path_blocked` for the
same square: whether it can walk straight from a to b. `flow_direction` gives the same directions as before. The
rooms example uses both for its crawlers in every mode: one that cannot walk straight to the hero follows the field round
the walls, and no longer wanders off when a corner stops it. Tests: `<game>.helpers` (a body through a winding maze, never
slowed by a wall), `rooms.rooms` (a crawler in a maze reaches the hero without wandering).

**May: a warning when a new game's save names are taken.** `tools/new_game.py` warns (and still makes the game) when the
`--save-org` / `--save-app` pair it writes to `GAME_SAVE_ORG` / `GAME_SAVE_APP` is already used on the machine: by a
`game/game_info.h` in a folder beside the new one, beside the engine or in it, or by a save folder that exists already
(`~/.local/share/<org>/<app>/`). Nothing changes for an existing game. Guide: [starting a game](docs/guide/01-start.md),
"The save names". Test: `kit.new_game`.

**May: billboards through a camera that rolls.** `billboard3_draw_roll` (`render3d/billboard.h`) takes a `View3R`: the
picture stands upright in the world and leans with the horizon, where `billboard3_draw` through `&view.base` stood it
where the un-rolled camera would see it. With no roll it draws what `billboard3_draw` draws. `billboard3_draw` is
unchanged. Test: `test_billboard_roll` in the render3d test (a level camera against `billboard3_draw`, a quarter-turn
roll against corners worked out by hand). TD-018 resolved.

**May: a shot that runs another program.** `tools/capture_media.py` takes `exe:PATH` on a still, a clip or the left of a
pair: that run starts PATH (relative to the folder of the program named on the command line) instead, so a `join` can
cut between several games of one build. The engine's README opens on such a reel (`docs/media/shots-kit.cfg`). Shots
files without it read and run as before. Test: `kit.capture_media`.

**May: the world kit's events through a table** (`systems/events3d.h`, in the fps part). A depth game turns the event
lists of `doors3d.h`, `pickups3d.h`, `hazards3d.h` and `walker3d.h` into its own events with one `Events3Row` a
kit event: the system, its kind, a type to match (`EVENTS3_ANY`), the game's event (`EVENTS3_NONE`: none), where the
value comes from (`EVENTS3_VALUE_ZERO`, `_TYPE`, `_AMOUNT`, `_INDEX`) and an optional act (the game's rule, run
first; it returns the value to emit). Every matching row is used, in the table's order. `events3_doors`,
`events3_pickups`, `events3_hazards` and `events3_walkers` read a list once after its tick; `events3_route` takes
one `Events3Event`. Reading the lists directly works as before. `halls/` and `starters/depth` use it (the same events,
in the same order). Test: `<id>.events3d` for every game (20 engine tests a game now).

**May: the starters, for steadier pictures and livelier bots.** Each starter has a `GAME_DEV_SCENE` hook
(`game/dev.c`) and a Debug scene variable `NEON_GAME_VIEW`: `horde` (2D: the wave's enemies in at once),
`swarm` (projected: the wave's drones in an arc ahead), `barrels`, `key`, `yard` (depth: the player placed); the
README's starter pictures are recorded from them (`docs/media/shots-starter_*.cfg`). The 2D and projected demos play
CLASSIC (`GAME_DEMO_MODE`), so the demo's HUD shows that table's best instead of its own score. The 2D starter has
its own `game/actions.def` (the engine's default moves and FIRE, with the left mouse button bound to FIRE, so it can
be rebound; JUMP, DASH and USE, unused, are gone), its enemies push each other apart, and its bot walks a round of
the room. The depth starter's bot shoots a barrel in sight with a walker in its blast (or with no walker in sight).
A game made from a starter before this keeps its own copy: nothing changes for it.

**May: box traces slide past slanted edges.** `physics/brush3d.h`: `brush3_cut` and `brush3_prism` now also find the
brush's EDGE bevels (Quake's: where two faces slanted off the axes meet, the plane through their edge parallel to an
axis), kept in the new `Brush3.bevels` and `bevel_count` (at most `BRUSH3_MAX_BEVELS`, 16) and tested by
`brush3_trace_clip` after the brush's planes and its box. A box passing near such an edge is no longer stopped early
(TD-024). Boxes, upright prisms and ramps cut along an axis have none and trace as before; a `Brush3` grows from about
420 to about 680 bytes. Nothing to change in a game. Test: `<id>.brush3d` (a box sliding past and into the edge of a
half octahedron).

## 0.29 (2026-11-29): starting a game, the guide by kind, a per-function reference, fixes

**May: start a new game with one command.** `tools/new_game.py DIR --kind 2d|projected|depth --name "My Game"` makes a
game repository from a starter: `starters/<kind>/` copied with the game's own id, program, title, window and save names,
`NEON_GAME_NEEDS_KIT` set to this engine's version, and a `CMakeLists.txt` that finds the engine at `../neon-kit` (or
`--kit`), `CMakePresets.json`, `.gitignore`, `CLAUDE.md` (the working rules for an AI agent), `HANDOVER.md`,
`README.md`, `CHANGELOG.md`, `DESIGN.md`, `TECH_DEBT.md` and `ENGINE_CANDIDATES.md`; `git init` unless the folder is
in a repository already or `--no-git` is given. DIR may already exist; nothing in it is ever overwritten (every file
that would be is listed and nothing is written). The title is checked against the vector font; `--list` shows the
kinds. Test: `kit.new_game` makes and configures a game from every starter.

**May: three starters, one for each kind of game,** in the default `NEON_GAMES` and in `tools/check_games.sh`, so every
engine change builds and tests them. Each is the smallest whole game of its kind, with every engine call named and the
places a game makes its own marked `/* YOUR GAME:`; each has a `starter.cfg` the script reads.
- `starters/2d`: top-down, a room written as text and bigger than the screen (`physics/tilemap.h`, `render/camera.h`),
  enemies in waves that find the way round the walls (`physics/flow.h`), shots (`physics/shots2d.h`), pictures made of
  parts (`render/shape.h`), points, extra lives and the combo (`systems/run.h`), shake and a HUD at anchors.
- `starters/projected`: 3D drawn through the 2D batch in perspective, the neon-vector look: a first-person walk on a
  grid between pillars with drones (`render3d/view3d.h`, `painter3d.h` far to near, `mesh3d.h`, `clip3d.h`, `fog3d.h`,
  `sky3d.h`, `particle3d.h`; `physics/collide3d.h` pushes and sweeps), mouse-look turned between ticks.
- `starters/depth`: first person in the lit depth-buffered pass: a room and a yard of brushes, Quake movement, a
  hitscan gun, and from the world kit trees, a bush, a rock, a crate, a door locked by a key in reach, health pickups,
  explosive barrels and two walkers on a walking map; an exit to reach.

**Docs.** The guide is organised by the kind of game: `docs/MAKING_A_GAME.md` starts with "Choose your kind" (2D, 3D
projected, 3D depth) and a table comparing them, then making a game with `tools/new_game.py` and a reading route per
kind. Four cookbooks in `docs/guide/` (`cookbook-2d.md`, `cookbook-projected.md`, `cookbook-depth.md`,
`cookbook-shared.md`): "I want X: use Y" tables (task, header, functions, the game that does it) and recipes whose
snippets are copied from real code. `docs/diagrams/`: seven Mermaid diagrams (layers, parts, the contract, a tick, a
frame, the three drawing paths, making a game). Every chapter has an introduction. New test `kit.docs`
(`tools/check_docs.py`): every relative link and anchor resolves, every snippet marked `<!-- from: path -->` is a
verbatim copy of that file, and the contents table lists each chapter's titles.

**The headers explain themselves.** Every public header opens with what it is for, the games that use it, its pattern
(a params struct with a default, a fixed pool with events, pure functions) and who owns what, and an Example taken from a
game (` * Example (from <file>):`). Every public function and type has a comment directly above it: what it does, what
each pointer is (in, out, borrowed, kept), what it returns, how long things live. Behaviour kept on purpose says so
("On purpose: ..."). Comments that had drifted from the code were corrected.

**The API reference is per function.** `docs/reference/`: a page for each public header (its job, prose and Example; each
type with its fields' comments; each function with its declaration and comment; `#if` conditions noted), an index page
per layer, and a front page by layer and by part. `tools/api_index.py --check` (`kit.api_reference`) fails when a page
differs from its header; `--missing` lists what has no comment. The parser has its own test, `kit.api_index_parse`.

**The engine's sources by part** (CMakeLists.txt): `NEON_KIT_PART_CORE`, `NEON_KIT_PART_2D`, `NEON_KIT_PART_3D` and
`NEON_KIT_PART_FPS` (the first-person kit), with `NEON_KIT_PART_CORE_PROGRAM` for the two files compiled into each
program. `NEON_KIT_SOURCES` is their union, so every game still compiles every file (the compile commands are identical).
New test `kit.parts` (`tools/check_parts.py`): every file of `src/` is in exactly one part, and no file includes a header
of a part its own does not need (core needs nothing; 2d and 3d need core; fps needs core and 3d), outside two written
exceptions (TD-026). `--list` prints each header's part. ARCHITECTURE.md has a "Parts" table.

**May: new functions beside the old** (nothing a game calls changed): `music_reload` (loads over a `Music` that holds a
track, freeing it), `map_generate_n` (`map_generate` with the caller's array size), `font_fit_size`, the kit tuning value
`title_logo_margin`, `mesh3_cut` (what the 48-point and 48-face drawing limits leave out), `Depth3.failed` (the last
`depth3_end` drew no scene), `Walkers3.ticked_events` and `Hazards3.ticked_events`.

**May: a default for every params struct.** `land_rules_default`, `map_rules_default`, `body_move_default`,
`ground_style_default`, `shot2d_look_default`, `parallax_ridge_default`, `inventory_bar_default`, `hud_bar_style_default`,
`depth3_scene_default`, `heightmap_shape_default`, `scatter_rules_default`, `aim3_shot_default`, `mesh3_style_default`,
`mesh3_oriented_style_default`, `landdraw_tile_look_default`, `chase3_offset_default`, `radar_style_default` and
`reticle_style_default` give the values an example game uses (each header names which): start from one and change a
field or two. `rack_set_slot` sets a slot's capacity and unlimited flag. The quadruped has pose makers like the
humanoid's (`props3_quad_pose_walk`, `_attack`, `_hurt`, `_dead`, `_mix`). `backdrop_lights_default` is the new name of
`backdrop_lights_defaults`, which still works. A mesh style with no palette draws nothing instead of reading through
NULL. Test: `<id>.defaults`.

**Fixed.**
- The world kit: events made between ticks (`walkers3_hurt`, `hazards3_hurt`, `hazards3_ignite`, `hazards3_blast`) are no
  longer cleared by the next tick: they are in the list after it, ahead of the tick's own, so a game that reads the lists
  once after each tick sees every event once. `walkers3_box`, `hazards3_box` and `hazards3_centre` answer an empty box
  at the origin for an index out of range. `nav3d_build` and `nav3d_build_begin` take NULL for the defaults.
  `props3_pose_mix` clamps k to 0..1. `landdraw_project` writes every field when it fails. `radar_begin` and
  `minimap_place` no longer divide by zero.
- The title screen shrinks a `GAME_NAME` too wide for the screen (titles that fit are drawn as before).
- An unloaded atlas clip's cell is empty (no divide by zero); `input_down`, `input_pressed` and `input_autofire` are
  range-checked; cellwall checks the wall number (`cellwall_cell` gives NULL out of range) and never reads past a short
  shape row; `rng_range` has no overflow for any two ints; `run_combo_hit_table` treats a zeroed struct as level 1, as
  `run_combo_hit` does; `sound_for_event` writes silence when it returns false; the stats, scores and achievements
  files' write buffers are sized for their worst case (a stat key longer than `KV_MAX_KEY - 1` characters is now a
  build error; the scores file could fail at 8 KB with every table full).
- A game with one craft (`SHIP_COUNT` 1) no longer makes Clang warn and clang-tidy fail in `core/app.c`.
- The how-to-play accessors are declared in `states/howto.h` (still seen through `states/state.h`); `core/tuning.c` and
  `render/particle.c` name their own paths.

Replay fingerprints of the outside games unchanged.

## 0.28 (2026-11-29): the 3D world kit and Neon Halls, the 3D pieces from a first-person game, the guide in chapters

### The 3D world kit, and Neon Halls
**Must:** nothing. Every game builds and plays as before; the kit is new headers a game may include.

**May**
- `render3d/props3d.h`: ready-made vector shapes for the lit pass, each from a params struct with an engine default
  (`props3_tree_default`...) and the caller's colours, its variation from a seed: trees (broadleaf, pine, palm, dead),
  bush, grass, mushroom, rock, crate, barrel (plain and hazard-striped), wall panel, pillar, arch, door slab
  (`props3_door`, `props3_door_frame`, `props3_door_strip_glow`), keycard, health and ammo boxes, a lamp post that
  returns its `Depth3Light`; rigs: `props3_humanoid` and `props3_quadruped` with poses (`props3_pose_walk`,
  `_attack`, `_hurt`, `_dead`, `props3_pose_mix`); `props3_hurt_paint` for a hit's flash.
- `systems/doors3d.h`: doors as movers that open for a body that may pass, keys by colour (`Keys3`), never closing on
  a body, events (opened, closed, locked-bump, blocked), `doors3_trace` and `doors3_barrier` for the walking map.
- `systems/pickups3d.h`: a pool of pickups (kind, amount, respawn), a collect test against a box with a callback for
  whether a body wants it, events, and the drawing's bob and spin.
- `systems/hazards3d.h`: explosive barrels with health and fuses, blasts with falloff, chain reactions that do not depend
  on the pool's order, damage through a callback, `hazards3_trace_box` and `hazards3_ray`.
- `systems/walker3d.h`: a ground unit (idle, wander, chase, attack, hurt, dead) moved by `pmove3d.h`, finding its way
  on a `nav3d.h` map, numbers per kind in a `Walker3Config`, its own randomness, events (spotted, swing, hit, hurt,
  died).
- A new example game, `halls/` (Neon Halls): a first-person walk through brush rooms and a courtyard built from the
  kit; in the default `NEON_GAMES` and in `tools/check_games.sh`.
- Guide: [docs/guide/3d-world-toolset.md](docs/guide/3d-world-toolset.md); the 3D chapters are linked from the contents.

### The guide in chapters, an API reference, and four gaps closed
**Must:** nothing. A game made on 0.27 builds and plays the same, and its players keep their saves.

**May**
- The guide is in chapters, `docs/guide/` (start, files and the tick, rules and lists, controls and settings, screens
  and HUD, 2D recipes, 3D recipes, testing, engine work, releases); `docs/MAKING_A_GAME.md` is their contents, so links
  to it still work. A first-person quick start, `docs/guide/3d-quick-start.md`.
- An API reference, `docs/reference/`: one page a layer with every public header's job, types and functions, made by
  `tools/api_index.py --write`; the test `kit.api_reference` fails when a header is missing from it.
- `ui/theme.h`: the colours of the screens round the game by role (`UiTheme`: heading, selected, hint...; the defaults
  are the colours they always had), and the optional hook `GAME_UI_THEME(theme)` for a game's own.
- `GAME_CONTROLS_VERSION` (optional, in `game/actions.def`; default 0): saved as `controls_version`; a save made under an
  older version gets every action's new default bindings (`save_controls_upgrade`).
- `SAVE_TEXT_MAX` (`systems/save.h`): how long a save file may grow for the game's lists; the engine's save tests format
  into a buffer that big, so a game with many actions no longer fails them.

**Fixed**
- The save file keeps the craft earned by position (`ship_2_unlocked`, `ship_3_unlocked`...), and still reads the old
  `ship_fast_unlocked` / `ship_heavy_unlocked` as the second and third: a game no longer has to name craft
  `SHIP_FAST` and `SHIP_HEAVY` (a game that does is unchanged).
- A snapshot run or a benchmark never pauses when its window has no focus (`NEON_SCENE=play` with `NEON_SNAP` showed only
  the pause menu): `app_pauses_on_focus_loss`.
- docs/RESTRUCTURE_PLAN.md: a plan (not done) for making the engine optional parts (core, 2D, 3D, a first-person kit).

### A walking map for 3D walkers
**Must:** nothing. A game that does not include it builds and plays the same.

**May**
- `systems/nav3d.h`: the walking map of a 3D world for monsters (moved in from a first-person game, made generic): built from the
  game's answers through callbacks (`Nav3dWorld`: `trace`, `floors`, optional `forbidden`, `region`, `barrier`)
  and its numbers (`Nav3dConfig`, `nav3d_config_default`); `nav3d_build`, or `nav3d_build_begin` and
  `nav3d_build_step` spread over ticks; `nav3d_find`, `nav3d_pos`, `nav3d_nearest`, `nav3d_nearest_reachable`,
  `nav3d_line`; flow fields `nav3d_select`, `nav3d_reach`, `nav3d_budget`, `nav3d_known`, `nav3d_flow`,
  `nav3d_walk`, `nav3d_downhill`; inline `nav3d_link_target` and `nav3d_step_cost` for a game's own search. A
  recipe: docs/guide/3d-walkers-nav.md. A test, `<id>.nav3d`.

### The lit 3D pass and posed shapes (from a first-person game)
**Must:** nothing. All of it is new and optional; a game made on 0.27 builds and plays the same.

**May**
- `render3d/depth3d.h`: a depth-buffered, lit 3D pass of a game's own on the frame's command buffer, drawn into the scene
  as one HDR picture (reversed infinite depth, 4x MSAA, sun, ambient and 16 point lights, fog and height fog, patterns,
  two skies, clouds, sun shadows in two cascades, triplanar detail pictures, screen-door see-through and veils), with a
  collecting mode and pure maths for headless tests. `Depth3Look` (`depth3_look_default`, `depth3_set_look`) makes
  the patterns', sky's and clouds' sizes and colours the game's choice. Shaders `kit_depth3d.*`, `kit_shadow3d.*`.
- `render3d/shape3d.h`: `Frame3` (a posed frame: `frame3_yaw`, `frame3_turn`, `frame3_move`...), `Paint`, and solids
  for the pass: `shape_box`, `shape_box_in`, `shape_taper_in`, `shape_prism_in`, `shape_spike_in`,
  `shape_quad_facing`, `shape_streak`, `shape_veil`. `render/color.h`: `color_mix` (a mix that keeps the opacity).
- `render/texture_array.h`: `texture_array_load` (picture files to one array texture, every mipmap made on the CPU, a
  flat layer where a file is missing, never an error; a caller's prepare function per layer), `texture_array_flat`,
  `texture_array_release`, and the pure helpers.
- `render/renderer.h`: `renderer_gpu`, `renderer_frame_commands`, `renderer_scene_width`, `renderer_is_collecting`, for a
  game's own GPU pass instead of reading `Renderer`'s fields.
- `NEON_KIT_FAST_DEBUG` (on): a Debug build compiles the pass, its shapes and the array loader at -O2.
- A guide, docs/guide/3d-lit-pass.md; a test, `<id>.depth3d`.

**Fixed:** the engine's shaders are copied beside a game by name, not as the whole `<build>/kit/shaders` folder, so an
old file left there (a game's shader compiled there before 0.26) no longer overwrites the game's own. A game's shader
named `kit_...` is refused (those names are the engine's).

### Brush solids, movers and Quake's movement (from a first-person game)
**Must:** nothing. Everything is new and optional; a game made on 0.27 builds and plays the same.

**May**
- `physics/brush3d.h`: convex solids of planes (`Brush3`, `Plane3`): `brush3_box`, `brush3_cut`, `brush3_prism`, `brush3_face`,
  `brush3_contains`, `brush3_polygon_area`, and Quake-style box traces (`Trace3`, `brush3_trace_begin` / `_clip` / `_finish`,
  `brush3_trace_may_touch`).
- `physics/mover3d.h`: brushes moved by an offset (doors, lifts), traced by shifting the move back, with a hit number of
  their own: `Mover3`, `mover3_init`, `mover3_clip`, `mover3_contains`, `mover3_trace`, `mover3_point_solid`,
  `mover3_index`, `mover3_slide_offset`. No door rules: who opens what stays the game's.
- `physics/brushgrid3d.h`: a grid so a trace tests only the brushes near its move, with the same results as testing all
  (`BrushGrid3`, `brushgrid3_build`, `brushgrid3_gather`, `brushgrid3_trace`, `BrushSet3`, `brushset3_near`, `brushset3_next`).
- `physics/pmove3d.h`: Quake's player movement for a box through a TRACE CALLBACK (`PmoveWorld`), its numbers in a
  `PmoveTuning` (`pmove3_default_tuning`): `PmoveBody`, `PmoveCmd`, `pmove3_spawn`, `pmove3_tick`, `pmove3_fly`,
  `pmove3_half`, `pmove3_centre`, `pmove3_box_fits`, `pmove3_ground_speed`.
- A recipe: `docs/guide/3d-solids-and-movement.md`. A test: `<id>.brush3d`. A first-person game is the worked example: it moved
  onto these with every tick of its bot's play, the player's and every monster's, the same to the bit.

## 0.27 (2026-11-29): the input between ticks, for drawing
**Must:** nothing. A game without the hook builds and plays the same.

**May**
- The hook `GAME_FRAME_INPUT(world, input)` (`game/game_info.h`): called every drawn frame of play before `world_draw`
  with the App's `Input`, so a first-person view can turn with the mouse's motion since the last tick
  (`mouse_dx_pending` / `mouse_dy_pending`) instead of lagging a tick behind it. A recipe, "Mouse-look between
  ticks" (docs/MAKING_A_GAME.md); a first-person game is the worked example.

## 0.26 (2026-11-29): a game's own GPU work
**Must:** nothing. Both are optional; a game made on 0.25 builds and plays the same.

**May**
- `NEON_GAME_SHADERS` in `game.cmake`: the game's own GLSL shaders, compiled to SPIR-V into its `shaders/` folder beside
  the engine's (so `shader_load` finds them, and a release takes them); a name of an engine shader is refused.
- The hook `GAME_GPU_SHUTDOWN(gpu)` (`game/game_info.h`): the game releases GPU objects of its own at shutdown, after
  `SDL_WaitForGPUIdle` and before the renderer and the device go (`core/app.c`).
- A recipe, "A GPU pass of your own" (docs/MAKING_A_GAME.md): a game's own render pass on the frame's command buffer, drawn
  into the scene as one picture. A first-person game's depth-buffered 3D pass is the worked example.
- `tools/check_games.sh` builds and tests that outside game too.

## 0.25.1 (2026-11-29): two fixes found by the release build
**Must:** nothing. A game made on 0.25 builds and plays the same.

**Fixed**
- `inventory_clear` sets every field again, as before 0.23. Since 0.23 it left `capacity` and `keep_in_hand` as they
  were, so clearing an `Inventory` just declared on the stack read whatever its memory held: an optimised build of
  GCC 11 then kept an item "in hand" after a removal (`<id>.physics` failed on the release build). A game with a
  capacity or a hand rule sets them with `inventory_setup`, after any clear.
- `tools/capture_media.py --dry-run` no longer asks for `ffmpeg`, which a dry run never starts (`kit.capture_media`
  failed where `ffmpeg` is not installed, as on the release build).

## 0.25 (2026-11-29): the 3D world pieces
**Fixed:** the launch screen's craft panel sits right of the middle, and a long line (the craft's numbers, its
description) ran off the screen's right edge at 1080p: each line is now drawn smaller when it would not fit
(`states/launch.c`, `fit_size`).

**Must:** nothing. Everything below is new and optional; a game made on 0.24 builds and plays the same. The orbit example
draws its radar, its lock sight and its fog through the new calls, vertex for vertex as before.

**May**
- `physics/heightmap.h`: a wrapping height map (`HeightMap`, up to 256 x 256 corners, a size in use; `HeightMapShape` for the
  numbers): `heightmap_generate` (fractal value noise stretched and shaped, a sea level, a flat home pad and outposts on dry
  land, far apart), `heightmap_corner`, `heightmap_height_at`, `heightmap_tile_is_sea`, `heightmap_pad_at`,
  `heightmap_near_pad`, `heightmap_world_size`, `heightmap_wrap`, `heightmap_delta`. An outside game's land generator: the
  same heights and pads, to the bit, for its numbers (`<id>.world3d` compares every corner for three seeds and its five worlds).
- `physics/scatter.h`: `scatter_plant` (props over a height map by a density noise, off the sea, steep ground, pads and a
  game's `avoid` callback, one per tile, into a caller-owned `ScatterSpot` array; an outside game's trees to the bit),
  `scatter_woods`, and `ScatterGrid` (`scatter_grid_build`, `scatter_grid_hit`: upright-cylinder hits round the wrapping
  world from the few buckets round a point, the same answer as `scatter_hit_scan` of every spot).
- `render3d/landdraw.h`: `landdraw_queue` (the visible tiles of a height map into a `Painter3`), `landdraw_tile` with a
  `LandTileStyle` callback filling a `LandTileLook`, `landdraw_project`, `landdraw_tile_look`, `landdraw_slope_light`,
  `landdraw_reach`, `landdraw_pack` / `unpack`, and on the ground `landdraw_ground_point`, `landdraw_ground_quad` (a
  shadow) and `landdraw_ground_marker` (an aim marker).
- `render3d/fog3d.h`: `fog3_linear(depth, start, end, floor)` (the orbit example's) and `fog3_linear_reach(depth, reach,
  start_share, end_share)` (an outside game's).
- `ui/blip.h` (`HudBlip`), `ui/minimap.h` (`minimap_place`, `_back`, `_cells` with a `MinimapCell` query, `_world`,
  `_corner`, `_blips`, `_frame`), `ui/radar.h` (`RadarStyle`, `radar_begin`, `radar_point`, `radar_segment`, `radar_blips`,
  `radar_marker`), `ui/reticle.h` (`ReticleStyle`, `reticle_progress`, `reticle_lead_point`, `reticle_brackets`,
  `reticle_lead`).

## 0.24 (2026-11-29): pieces that grew in one game
**Must:** nothing. A game made on 0.23 builds and plays the same: the new pieces are new files and new functions beside
the old ones, and nothing a game supplies or calls has changed (the outside games' replay fingerprints and
tests are as they were).

**May:** pieces that grew in one game, now the engine's, each tested in the new kit test `<id>.parts`
(`tests/test_parts.c`); docs/MAKING_A_GAME.md has a recipe for each.
- `physics/cellwall.h`: walls made of cells with hit points (a game's cover): built from rows of text, chipped by
  `cellwall_hit_box`, erased by `cellwall_erase_box` and `cellwall_erase_circle`, `cellwall_top_at`,
  `cellwall_covers_x`, growing back (`regen_time`), sliding (`cellwall_shift`). Cells are visited in a fixed order.
- `physics/shots2d.h`: a fixed pool of 2D shots (first free slot; `kind`, `user`, `last_hit`, `flags` for the game),
  drawn as a streak, a hot streak or a colour-aid arrow (a game's bullets).
- `physics/aim2d.h`: `aim2_x_at_y` and `aim2_arrival`, where and when a straight 2D flight reaches a height.
- `core/math.h`: `vec2_turn_towards`, a homing turn of at most an angle. `render3d/math3d.h`: `vec3_turn_towards`,
  `vec3_steer_keep_speed`, `vec3_steer_set_speed` (the orbit example's seekers and raiders, an outside game's seekers),
  each exactly the formula it replaces.
- `render/starfield.h`: a layered starfield (twinkle, warp streaks, shooting stars, comets, dust) with a
  `StarfieldStyle` and a `StarfieldView` the game owns.
- `render3d/sky3d.h`: hashed stars round a rolling 3D camera and dust in boxes round the eye (`sky3_sphere_point`).
- `render3d/chase3d.h`: a chase camera for a craft with a full orientation (`Chase3`, eased or rigid, blended between
  ticks).
- `render/atlas_clip.h`: a video clip from one atlas of frames (a game's video loops): `atlas_clip_parse / _load`,
  `atlas_clip_frame_at`, half-texel cells, a crossfade.
- `systems/lineparse.h`: the pieces of a text-file reader (a game's wave file): lines without `#` comments, words,
  comma items, whole and decimal numbers, keywords, the first mistake as "line N: ...".

**Changed in the example games:** `orbit/` draws its stars and dust with `render3d/sky3d.h`, follows the fighter with
`render3d/chase3d.h` (its World's camera is one `Chase3 cam` instead of four fields) and turns its seekers and raiders
with `render3d/math3d.h`'s steering: it plays exactly as before.

## 0.23 (2026-11-29): shared helpers
**Must:** nothing. A game made on 0.22 builds and plays the same: the example games' tests and the outside games'
replay fingerprints and tests are as they were. `Inventory` has two more fields (`capacity`,
`keep_in_hand`); a zeroed or cleared one behaves as before.

**Changed (no difference in what is drawn or played):** `parallax_hash01` is `core/hash.h`'s `hash_01` under its old name;
the engine's smoothsteps (title, ground ramps, parallax) call `smoothstepf`; the example games' menu backdrops are
`render/backdrop_lights.h` with their own style, and their HUDs use `hud_size`, `hud_bar` and `neon_ring_plain`. Every
moved sum is the original's, operation for operation: `tests/test_helpers.c` (`<id>.helpers`) checks most of them bit for
bit against a copy of the game code they came from.

**May**
- `core/hash.h`: `hash_01(a, b)` (the engine's and the example games' hash), `hash_mix_u32` / `hash_mix01` (a
  game's), `hash_lattice01(seed, salt, i, j)` (another game's).
- `core/noise.h`: value noise on a power-of-two grid that wraps: `noise_wrap_octave`, `noise_wrap`, `noise_wrap_fractal`,
  `noise_power_of_two_below` (a game's land noise, any grid size).
- `core/math.h`: `smoothstepf`, `approachf`, `ease_share(rate, dt)` (1 - e^(-rate dt)).
- `physics/wrap.h`: a world that wraps round: `wrap_floor`, `wrap_once`, `wrap_delta_round`, `wrap_delta_fmod` (right
  only above -1.5 widths), `wrap_near_round`, `wrap_shift_round`, `wrap_share`, `wrap_int_pow2`,
  `wrap_int_delta_pow2`, and the Vec3 forms `wrap_near_round_xz`, `wrap_shift_round_xz`.
- `render/neon.h`: `neon_ring`, `neon_ring_plain`, `neon_ngon`, `neon_arc` (a timer ring from the top), `neon_dome`.
  `render/color.h`: `color_lerp`.
- `ui/hud.h`: `hud_size(r, size, large_scale)`, `hud_size_scale`, `hud_grow`, and `hud_bar` with `HudBarStyle`.
- `ui/inventory.h`: `inventory_setup(inv, capacity, keep_in_hand)`, `inventory_set_capacity`, `inventory_capacity`,
  `inventory_cycle`, `inventory_selected_item`, `inventory_remove_selected`.
- `render/backdrop_lights.h`: the menus' drifting lights from a `BackdropLights` style: `backdrop_lights_draw`, or its
  parts `backdrop_lights_motes`, `_spores`, `_fireflies` with `backdrop_lights_time`; `backdrop_lights_defaults`.
- A game test must not be named `helpers` (the engine's new test, run for every game).

## 0.22 (2026-11-29): one README standard, one media tool
**Must:** nothing. A game made on 0.21 builds and plays the same; nothing it supplies or calls changed.

**May**
- **`docs/README_STANDARD.md`:** the layout every game's README follows (the sections in order, one hero clip, stills
  in tables with captions, controls and pitch copied from `ABOUT.md`, What's new from the game's changelog) and the
  engine README's variant. Recipe: MAKING_A_GAME.md, section 12.
- **`tools/capture_media.py`:** one media tool for every game, in place of each game's own `capture_media.sh`. A game
  lists its shots in `docs/media/shots.cfg` (stills, clips, side-by-side pairs, joined clips, each with its `NEON_`
  variables and save lines); the tool runs the game once per shot on a throwaway profile, several at once, and writes
  `docs/media/<game>-<shot>.jpg` (1280 wide) and `.webp` (800 wide, 30 fps; or MP4), checking each file. Stills are
  taken in game time now, so they are the same on every run. `tools/capture_media.py --check` reads a shots file
  without a game or a display; a game with `docs/media/shots.cfg` gets the test `<id>.shots`.
- **`-DNEON_MEDIA=ON`** (CMake, off by default): a Release build keeps the Debug scenes (`NEON_SCENE` and the rest,
  the game's `GAME_DEV_SCENE` hook) and the snapshot recorder, to record media at full speed without the sanitizers.
  `tools/release/package.sh` always builds with it off. In code, `NEON_DEV_SCENES` (`core/app.h`) marks what a
  Debug or media build compiles in.

**Changed:** `tools/capture_media.sh` (it named one game's files and scenes) is gone. The example games' shots are
`docs/media/shots-<game>.cfg`. New test: `kit.capture_media` (`tests/check_capture_media.py`), which also runs in a game's
build of the engine.

## 0.21 (2026-11-29): the run's rules and screen shake
**Must:** nothing. A game made on 0.24 builds and plays the same; the example games moved to the pieces below and play
exactly as before (`<id>.run` replays a long script through a copy of the old code and through the new and compares every
value, floats bit for bit, and every event).

**May**
- **`systems/run.h`: the run's rules** that every game repeated in its `world.c`: `run_points` (points times the
  difficulty's multiplier, rounded half up), `run_lives_due` and `run_life_won` (an extra life every N points, up to a
  most), `RunCombo` with `run_combo_reset`, `run_combo_hit` (one more per quick hit), `run_combo_hit_table` (a level
  from a table of hit counts), `run_combo_tick` and `run_combo_break`, and `run_speed_percent` and `run_cheat_switch`.
  Nothing there emits an event: each call returns what changed, and the game emits its own, with its own snapshot.
- **`render/shake.h`: screen shake.** A `Shake` (trauma, and two style fields: `wobble`, `SHAKE_WOBBLE_SINE` or
  `SHAKE_WOBBLE_LAYERED`, and `floor_zero`) with `shake_add` (the cap passed in), `shake_decay`, `shake_amount` and
  `shake_offset` (for `camera_begin` or `renderer_set_offset`); `render3d/shake3d.h`: `shake_offset3`, the same as a
  move of a 3D eye.
- **`input_autofire`** (`input/input.h`): holds an action for the player, pressed on the tick it goes down or on every tick.
- A new engine test, `<id>.run`, built for every game: a game must not name a test of its own `run`.

## 0.20.4 (2026-11-29): kit.release_files on CMake 3.x
**Must:** nothing.

**Fixed:** the `kit.release_files` test failed on CMake 3.x (the GitHub build has 3.31), so every release build there
stopped at its tests: `release_files.cmake` used `if(IN_LIST)`, which a CMake 3.x script run allows only with a policy
the test did not set. It uses `list(FIND)` now, and the test sets the build's policies. Checked with CMake 3.31.6.

## 0.20.3 (2026-11-29): release files keep their paths
**Must:** nothing. A game made on 0.20.2 builds and plays the same, and a release file listed by its bare name
(`LICENSE`) lands at the top as before.

**Changed:** each entry of `NEON_GAME_RELEASE_FILES` keeps its path from the game's folder: `assets/LICENSE` lands at
`<release>/assets/LICENSE` (it used to land at the top as `LICENSE`, over the game's own). An entry may be a folder
(`assets/licenses`). An entry outside the game's folder, missing, or in the place of the release's own parts
(`README.md`, `VERSION`, `game/`, `lib/`, `licenses/`, the launcher) stops the configure with a message. The rule is
`tools/release/release_files.cmake`, tested by `kit.release_files`.

**May:** a game that installed its art's licences with rules of its own can list them in
`NEON_GAME_RELEASE_FILES` instead.

## 0.20.2 (2026-11-29): a steadier release try
**Must:** nothing. A game made on 0.20.1 builds and plays the same.

**Fixed:** `tools/release/smoke.sh` starts Xvfb itself instead of through `xvfb-run`, whose own clean-up could fail
after the game had quit and replace the game's exit code with its own, failing a release that was right.

## 0.20.1 (2026-11-29): what a release tells the player
**Must:** nothing. A game made on 0.20 builds and plays the same.

**May**
- **`ABOUT.md`** beside a game's `game.cmake`: a paragraph about the game and its controls. A release's README (now
  `README.md`, from `tools/release/README.md`) starts with it, then says how to unpack and run the game, what the
  computer needs and what to install on each main distribution and version (Ubuntu, Mint, Debian, Fedora, Arch,
  openSUSE), what to do when it does not start, and where it keeps its files. `package.sh` also writes it beside the
  tarball as `<folder>.md`, and the GitHub workflow makes it the Release's notes.
- A tag with a suffix (`v1.0.0-alpha`, `v1.0.0-rc1`) is published as a pre-release. The example games here are
  published as one Release with four tarballs.

## 0.20 (2026-11-29): Linux releases
**Must:** nothing. A game made on 0.19.1 builds and plays the same: the example games' tests and the outside games'
replay fingerprints and tests are as they were.

**Changed:** a failed start exits with a code for its reason (10 to 16, `core/startup.h`) instead of 1, and says what
failed and what to try on stderr and in a message box. The program reads its command line: `--version`, `--check [N]`
(start, draw N frames, quit: exit code 0 means the computer runs it; unattended, like a snapshot run) and `--help`;
any other argument is refused with exit code 2. The shaders are compiled with `glslangValidator` where there is no
`glslc`.

**May**
- **A Linux release of the game:** `tools/release/package.sh <game folder>` makes the tarball (the program, its files,
  SDL 3, the licences, a launcher that checks the computer and explains a failure, a README); `smoke.sh` tries it.
  `.github/workflows/linux-release.yml` builds it on GitHub (Ubuntu 22.04: glibc 2.35 or newer), tries it on five
  distributions and attaches it to a tag's Release; a game calls it with a few lines (docs/MAKING_A_GAME.md, section 11).
- `NEON_GAME_VERSION` (the version `--version` prints and the release is named with; by default the top-level project's)
  and `NEON_GAME_RELEASE_FILES` (the game's files at the top of the release) in `game.cmake`.
- `cmake --install <build> --component <id> --prefix <folder>`: the game's program and files in `<folder>/game/`.

## 0.19.1 (2026-11-29): a mesh with no points, a wider gate
**Must:** nothing. A game made on 0.19 builds on 0.19.1 unchanged, and plays the same: the three example games' tests
and the outside games' replay fingerprints and tests are as they were.

**Fixed:** `mesh3_draw`, `mesh3_draw_oriented` and `mesh3_draw_oriented_roll` (`render3d/`) read the depth of a
mesh's first point to set the line width even when the mesh had no points, an uninitialised read. A mesh with no points
now draws nothing and reads nothing (`test_mesh_empty`).

**May**
- `tools/check_games.sh <build> [<before>]`: the example games and the games beside this folder that build on the engine,
  configured, built and tested in one build folder, with their replay fingerprints written and, given an earlier run,
  compared.
- The `tidy` target also analyses `src/render3d/`, and the headers of `render3d/` and `physics/`.

## 0.19 (2026-11-29): a bigger spreading grid
**Must:** nothing. A game made on 0.18 builds on 0.19 unchanged. A grid uses only its `w` x `h` cells, so a game's spread behaves as before.

**May:** `physics/spread.h`'s grid can be up to 256 x 256 cells (`SPREAD_MAX_W`, `SPREAD_MAX_H`; it was 128 x
128), for a game's lands of 256 x 256 tiles. A `Spread` is now about 128 KB: keep it in static memory, as
before.

## 0.18 (2026-11-29): marked high scores
**Must:** nothing. A game made on 0.17 builds on 0.18 unchanged, and its scores.cfg is read as before (an entry with no
mark has mark 0). Grown in a game built on the engine.

**May**
- **A mark on a high-score entry** (`systems/scores.h`): `ScoreEntry.mark` (0..99, 0: none) is stored with each entry,
  as the fifth number of its line in scores.cfg. A game sets it by naming `GAME_SCORE_MARK(world)` in
  `game/game_info.h` (called when a run enters a table), and the high-score screen prints the game's word for it,
  smaller and dimmer, after the craft's name: `GAME_SCORE_MARK_WORD(mark)` returns the word, or NULL for none. One
  table can then hold runs played in different ways and still tell them apart (for example ASSISTED, STEADY).

## 0.17 (2026-11-29): a campaign mode, records, the modes a game offers
**Must:** nothing. A game made on 0.16 builds on 0.17 unchanged: the three example games and the outside
games (the same replay fingerprints) do. A game whose `game/modes.def` has its three lines offers
exactly the three modes it did. Grown for a game's campaign.

**May**
- **A fourth mode, `MODE_CAMPAIGN`** (`core/game_mode.h`): a chain of missions the game makes by hand. It is offered
  only by a game whose `game/modes.def` has a `GAME_MODE(CAMPAIGN, "...", "...")` line; what a mission is, how one is
  chosen and what is kept of it are the game's (its `world.c`). The engine gives it what every mode has: a choice on
  the launch screen, its own high-score tables per difficulty (`campaign_<difficulty>_<n>` in the score file), the
  `mode = campaign` filter for achievements and `NEON_MODE=campaign` for snapshot runs.
- **The modes a game offers:** `game_mode_offered(mode)` is true for a mode the game's list names (`MODE_CLASSIC`
  always); `game_mode_step(mode, delta)` gives the next offered one, wrapping round. The launch and high-score screens
  step with it, so a mode a game leaves out is never shown; a saved mode the game no longer offers starts Classic.
  `game_mode_name` gives the engine's own word for a mode the list leaves out, never NULL.
- **Records** (`systems/stats.h`): a game stat labelled `""` in `game/stats.def` is kept and saved in `stats.cfg`
  like the others but left off the stats screen (`stats_shown`): a game's own memory of what the player has done
  (a campaign's best score for each mission), counted from events, so a cheated run counts nothing.
- **`GAME_READ_STATS(world, stats)`** (`game/game_info.h`): an optional hook the engine calls after `world_start`
  at the start of every played game (never the demo), with the player's stats read-only, for rules that depend on what
  was done before (which missions are open). The rules stay a function of the World and the input: the hook puts what
  they need into the World.

## 0.16 (2026-11-29): drawing through a camera that rolls, and a 3D example game
**Must:** nothing. A game made on 0.15 builds on 0.16 unchanged: the example games and the outside games
(the same replay fingerprints) do.

**May**
- **Clipping through a camera that rolls** (`render3d/clip3d.h`): `view3r_clip_segment`, `view3r_clip_triangle`,
  `view3r_line` and `view3r_triangle` are the `view3_` forms for a `View3R` (`render3d/orient3d.h`). Points are
  described from the rolled camera, so the near plane is still "ahead == near"; a point on it goes on the screen with
  `view3_project_camera(&view.base, ...)`. A game whose camera banks with its craft can now fly into big things (a
  station, a tunnel) and keep the part of each wall in front of the camera.
- **3D particles through a camera that rolls** (`render3d/particle3d.h`): `particle3_draw_roll`. Before, a rolled
  game had to draw its particles through the un-rolled `base`, where they land in the wrong place; add them to the
  painter with `&view.base` as before (its depths are exact).

**A new example game, `orbit/` (Neon Orbit, a working name)**, the engine's 3D example and the first in this
repository: a fighter that flies every way (yaw, pitch and roll, mouse-look) round a ring station in orbit round a gas
giant. It uses the rolling camera and the two additions above, oriented meshes with back-face culling, quaternions
(the fighter and tumbling rocks), 3D collisions (sliding along the station, swept shots, pushing rocks apart), aim3d
(raiders lead their shots; the target lock and its lead ring), the weapon rack, a spreading swarm on the ring's hull
(`physics/spread.h` on a torus: both edges wrap), the inventory (power cells carried to the dock), speech (the
station's radio), HUD anchors, the mouse wheel, analog triggers (thrust and brake), its own actions and settings,
`parallax_hash01` (stars and dust stored nowhere), and the menus' backdrop drawn in 3D. `cmake` builds it by default
(`NEON_GAMES` is now `sample;arena;rooms;orbit`).

## 0.15 (2026-11-28): scenery for side-view worlds
**Must:** nothing. A game made on 0.14 builds on 0.15 unchanged: the three example games and the outside
games (the same replay fingerprints) do.

**May**
- **Parallax ridges** (`render/parallax.h`): a `ParallaxRidge` is a line of far hills or peaks across the screen,
  filled below, that follows a share of the camera's movement (`factor`: 0 stands still, 1 moves with the world). Its
  shape is a pure function of its seed and the camera's place (value noise in octaves; `jagged` turns rounded hills
  into peaks), so nothing is stored and it never shimmers. `parallax_ridge_draw(r, &ridge, camera_x)`, in screen
  coordinates, the farthest layer first; `parallax_ridge_at` gives the crest's height at a place.
- **`parallax_hash01(a, b)`:** the repeatable "random" number behind them, for scattering looks-only things over a
  world by slot number (trees, grass, rocks) without storing any.

**The arena example** shows both, with vectors only: a sky in two blended bands, a ringed planet, three ridges,
three kinds of tree (pine, broad, bare), bushes, rocks, grass that leans in the wind, and layers under the land
(`arena/game/scenery.c`). Its figure is an armoured trooper with two-bone limbs that bend at the knee and the elbow
(`figure_draw`, which replaces `stickman_draw`; the muzzle is where it was, so the rules are unchanged). Its view is
zoomed in (`camera_zoom = 1.3`), and its demo bot walks towards an enemy that is still far off.

## 0.14 (2026-11-28): the mouse wheel, aiming a falling shot, a weapon rack, a faster tidy
**Must:** nothing. A game made on 0.13 builds on 0.14 unchanged: the three example games and the outside
games (the same replay fingerprints) do. Grown in a game, which had them game-side.

**May**
- **The mouse wheel** (`input/input.h`): `INPUT_MOUSE_WHEEL_UP` and `INPUT_MOUSE_WHEEL_DOWN` are two more mouse
  bindings (after the buttons; `INPUT_MOUSE_BINDINGS` counts them all). A notch presses the action bound to it for
  one tick, as a click would; it is never held. They go in `game/actions.def`'s mouse column, are rebound on the
  controls screen (turn the wheel when it asks), saved as `mouse_<name>` and shown as WHEEL UP / WHEEL DOWN.
  `Input.wheel` is the notches turned since the last tick (up positive, "natural" scrolling undone).
- **Aiming a falling shot** (`physics/aim3d.h`): `aim3_solution` gives the direction to fire a shot that falls
  (`Aim3Shot`: speed, gravity, life) and carries the shooter's velocity, so that it meets a moving target.
  `Aim3Lock` picks the candidate nearest the guns' line within a cone and a range, locks it after a time held, and
  solves for it each tick (`aim3_lock_update`); `aim3_fire_direction` turns a shot onto the solution by at most a
  given angle (none: the sight only).
- **A weapon rack** (`systems/rack.h`): up to `RACK_MAX` slots with rounds, a capacity, a level and an unlimited
  flag; one in hand; `rack_cycle` skips slots that cannot be used; `rack_spend` gives way to a fallback slot when
  the one in hand runs out. The bookkeeping only: what each weapon does is the game's.
- **A faster tidy:** the `tidy` target runs `NEON_TIDY_JOBS` clang-tidy processes side by side (default: the
  machine's threads less two), and still fails on any warning.

## 0.13 (2026-11-28): first person, any orientation, 3D collisions, drawing tests
**Must:** nothing. A game made on 0.12 builds on 0.13 unchanged: the three example games and the outside
games (the same replay fingerprints) do. Everything below is new files and new functions beside the
old ones; `View3`, `view3_project`, `mesh3_draw` and `Mesh3Style` are as they were.

**May**
- **Near-plane clipping** (`render3d/clip3d.h`). A line, triangle or mesh that reaches past the camera no longer has
  to be dropped whole. `view3_clip_segment` (and `view3_clip_segment_world`) shorten a segment to end on the near
  plane. `view3_clip_triangle` cuts a triangle to 0, 3 or 4 corners, blending texture coordinates along the cut.
  `view3_line`, `view3_triangle` and `view3_textured_triangle` clip, project and draw in one call and return whether
  anything was drawn. `mesh3_draw_clipped` takes the parameters of `mesh3_draw`, draws the identical picture when the
  mesh is wholly in front, and draws the part in front where `mesh3_draw` draws nothing.
- **Turn things any way round** (`render3d/orient3d.h`, `render3d/mesh3d_oriented.h`). An orientation is a `Quat`
  (kept in the game's state: combined with `quat_mul`, kept at length 1 with `quat_normalise`, blended with
  `quat_slerp` or `quat_nlerp`) or a `Basis3` (its right, up and forward in the world, for drawing: `quat_to_basis`,
  `basis3_from_yaw_pitch_roll`, `basis3_orthonormalise`). Yaw and pitch mean what `view3_init`'s do (yaw 0 north, a
  quarter turn east, pitch positive looking down); roll is positive banking right. `View3R` is a camera that can roll
  (`view3r_init` from an eye and a basis, `view3r_init_angles`, `view3r_from_view3`, then `view3r_project`,
  `view3r_from_camera`, `view3r_depth`, `view3r_sphere_visible`); with roll 0 it sees what a `View3` sees, and its
  `base` can be passed wherever a `View3` is wanted (depths are exact). `mesh3_draw_oriented` (through a `View3`) and
  `mesh3_draw_oriented_roll` (through a `View3R`) draw a `Mesh3` turned by a basis, with a `Mesh3OrientedStyle` that
  wraps `Mesh3Style` and adds `cull_back` (faces turned away from the camera are left out: closed shapes whose faces
  are all clockwise seen from outside) and `light_one_side`.
- **Collide in 3D** (`physics/collide3d.h`): pure functions on `Vec3` and small value types (`Sphere3`, `Aabb3`,
  `Ray3`, `Capsule3`, `Cylinder3`, and a `Hit3` result with time, point and normal). Overlap tests (point, ball, box,
  capsule, upright cylinder), closest points (segment, box, cylinder), rays (ball, box by the slab method, capsule,
  triangle one- or two-sided, level ground `y = h`), a ball swept over one tick against a ball, a box or a capsule
  (time of first contact 0..1 and the contact normal), and push-out of a ball sunk into a ball, a box or a cylinder,
  with `collide3_slide` for sliding along walls. Touching counts, a start already inside is a hit at time 0,
  degenerate input (zero-length rays and segments, parallel rays, triangles with no area) has a documented answer, and
  nothing divides by zero or returns NaN.
- **A renderer for tests** (`render/renderer.h`). `renderer_begin_collect(&r, buffer, capacity)` prepares a Renderer
  with no window and no GPU that writes its vertices and draw runs into an array of the caller's (borrowed; nothing to
  release), so a game's test can call its own drawing code and check the result. `renderer_collected` returns the
  vertices; `renderer_vertex_bounds`, `renderer_run_first`, `renderer_run_vertices` and `renderer_run_uses` answer
  where, how many and with which texture; `renderer_test_texture` makes a Texture that counts as loaded without a
  GPU. `renderer_begin_frame`, `renderer_end_frame` and `renderer_shutdown` are safe on such a renderer, and
  `renderer_stats` counts what did not fit the array in `dropped`. A normal renderer is unchanged (two fields at the
  end of `Renderer`, zero by default); a test that zeroed a Renderer and set `vertices` by hand keeps working.

## 0.12 (2026-11-28): a benchmark, craft opened by achievements, and what the second port needed
**Must:** nothing. A game made on 0.11.1 builds on 0.12 unchanged: the three example games and the outside games (the same replay
fingerprint) do. The second of the two games the engine grew from now
builds on it from its own repository with its rules unchanged (the same replay fingerprint); everything below is
what it needed that another game could use too.

**May**
- **A benchmark** (`core/bench.h`): start any build with `NEON_BENCH=1` and the game measures itself (fullscreen,
  vsync off, a list of scenes, each warmed up and then timed) and logs, per scene, the frame time (average,
  percentiles, worst), the cost of update, draw and submit, and the peak vertices and draw runs.
  `NEON_BENCH_SECONDS=n` measures each scene for n seconds; `NEON_BENCH_WINDOW=1` stays in a window. It is
  unattended like a snapshot run: no input read, no player file written. A game with no list of its own gets the
  title, its demo, and the demo with glow off, CRT on, vector graphics and RENDER 1080P. Its own scenes are two
  hooks in `game/game_info.h`: `GAME_BENCH_SCENES` (a function returning its table of `BenchScene`: a name, a
  mode, a difficulty, a wave to skip to, picture options) and `GAME_BENCH_FRAME(world, scene, seconds)`, called
  once a frame for whatever keeps a scene heavy.
- **Craft opened by achievements:** `GAME_SHIP_ACHIEVEMENT(ship)` (a hook) names the achievement that opens a
  craft, or NULL; the craft is then earned as soon as that achievement is unlocked, besides the event way
  (`ship_unlocked_by`). `achievements_is_unlocked(a, id)` asks by name.
- **Helpers shared by a game's tests:** `NEON_GAME_TEST_SOURCES` in `game.cmake` lists files of the game's own
  that are linked into every one of its tests.
- **A tuning list in parts:** `game/tuning_list.h` may hold `#include "game/tuning_list_<part>.h"` lines; the
  bake reads the parts in place and the build watches `game/tuning_list*.h`. For a game whose list would pass the
  800-line limit.
- **A snapshot run's picture options** (Debug builds, with `NEON_SNAP`): `NEON_VECTORS=1`, `NEON_CRT=1` and
  `NEON_COLOUR_AID=1` show the scene with GRAPHICS = VECTOR, the CRT filter and the colour aid, whatever the saved
  settings say. Nothing is saved.
- `demo_label_y` may be anywhere on the screen (its range was the top 400 units).

**Fixed**
- The engine's own tests named two numbers every game had to have (`wave_intro_time`, `grid_line_width`) and
  expected the engine's shot sound from every game: they now take the first numbers of the list, whatever they are
  called, and leave the shot's sound to a game that picks its sounds itself (`GAME_SOUND_FOR_EVENT`).

## 0.11.2 (2026-11-28): limits that say so
**Must:** nothing.

**May:** `renderer_stats(r)` (`render/renderer.h`): the vertices and draw runs in the frame's batch so far, and how
many vertices were refused because it was full. A 3D scene of many outlined tiles can fill the 65536 vertices; what
is lost is what was drawn last, the nearest things, so a game can watch `dropped` in a Debug build.

**Fixed**
- The save file's text was built in 4096 bytes, enough for about 27 actions: a game whose `game/actions.def` listed
  more could not save its settings. The room is now worked out from the game's action and settings lists.
- `angle_delta` (`render3d/math3d.h`) never returned for a difference that was infinite or too large for a float
  to take a turn off: it gives 0 for those. Every other result is unchanged, bit for bit.
- `painter3_add` refuses a depth that is not a number (counted in `dropped`): a NaN in the list made the order of
  the whole sort undefined.

## 0.11.1 (2026-11-28): crowded menus
**Must:** nothing.

**May:** `Menu.text_size` (smaller words for close rows), `Menu.gap_after` / `Menu.gap` (a space after one row) and
`menu_row_y` (where a row is drawn).

**Fixed:** with many actions the controls screen's column headings ran into the DEVICE row and RESET DEFAULTS into
BACK: the words now shrink with the rows and the headings have their own space. The settings screen's words shrink
with its rows too.

## 0.11 (2026-11-28): a game's own settings, analog triggers, 3D particles, spreading grids
**Must:** nothing. A game made on 0.10 builds on 0.11 unchanged (the three example games and an outside game do).

**May**
- **A game's own settings** in `game/settings.def` (systems/save.h has the format):
  `GAME_SETTING(ID, "save_name", "WORDS", count, default, "VALUE0|VALUE1|...")`, at most `SAVE_GAME_SETTINGS_MAX`
  (8). The settings screen shows them after RENDER, in the game's words or as a bar (`""`), with rows that tighten to
  fit; the save file keeps them as `game_<save_name>`; `Settings.game[GAME_SETTING_ID]` holds them, and the hook
  `GAME_APPLY_SETTINGS(world, values)` (game/game_info.h) receives them after every change and every start of a game.
  `save_game_settings`, `save_game_setting_name / label / count / default / word`. `NEON_SCENE=settings` opens
  the screen in a Debug build.
- **Analog triggers:** `input_amount(input, action)`, how far an action is pulled, 0..1. An action bound to a trigger
  gives the trigger's pull (even below the half way that makes it "down"); keys, buttons and the mouse give 1, and so
  does an action a bot or a test sets down by hand. (`Input.amount`.)
- **`render3d/particle3d.h`:** sparks, glows and smoke at points of a 3D world, in a caller-owned fixed pool with its
  own randomness, gravity, drag and an optional ground; drawn with shapes only (they share an atlas run), sorted with
  the scene through a Painter3 (`particles3_add_to_painter`, `particle3_draw`) or drawn over it. Ready-made:
  `particles3_explosion`, `particles3_exhaust`, `particles3_motes`.
- **`physics/spread.h`:** something spreading over a grid (a blight, fire, flood water): cells clear or taken,
  blocked cells, a seeded two-pass step, ages, clearing an area, wrapping or not. Moved from a game built on the engine.

## 0.10 (2026-11-28): the game decides its controls
**Must:** nothing. A game made on 0.9 builds on 0.10 unchanged: without a list of its own it gets the engine's default
list, the same actions, keys, pad buttons, words and save names as before (`GAME_NO_JUMP` included). The three example
games and an outside game pass unchanged, and its replay fingerprint is the same.

**May**
- **A game lists its own actions and axes** in `game/actions.def` (input/input.h has the format):
  `GAME_ACTION(ID, "save_name", "WORDS", flags, key1, key2, pad1, pad2, mouse)` and
  `GAME_AXIS(ID, NEGATIVE_ACTION, POSITIVE_ACTION, stick)`. The engine makes `ACTION_ID` and `AXIS_ID` from it, reads
  `Input.axis[AXIS_ID]` from the keys and sticks, and the controls screen shows the game's rows in the game's words. The
  first two axes are also `move_x` / `move_y`. The engine keeps only its own actions: pause, the fixed menu keys and
  the developer keys. Flags: `INPUT_ACTION_MOVES` (may share the menu directions' keys), `INPUT_ACTION_CONFIRMS` (also
  confirms in menus), `INPUT_ACTION_HIDDEN` (not on the controls screen), `INPUT_ACTION_FIXED` (not rebindable).
- **Mouse buttons are bindable** like keys and pad buttons (one per action; a third column on the keyboard page; saved
  as `mouse_<name>`). An action held by its mouse button never confirms in a menu (menus take clicks themselves).
- **The controls screen** is a table: the game's words, then KEY 1, KEY 2 and MOUSE (or BUTTON 1 and 2), with rows that
  fit however many actions the game lists. `NEON_SCENE=controls` (`NEON_CONTROLS_PAD=1`) opens it in a Debug build.
- `input_confirm_pressed`, `input_action_flags`, `input_action_save_name`, `input_axis_parts`, `input_bind_mouse`,
  `input_mouse_binding`, `input_mouse_name`.

**Fixed**
- **The controls screen could not be left** (BACK, Esc and the right mouse button saved but stayed): it now saves and
  goes back, in every game.

## 0.9 (2026-11-28): 3D games: pictures and mouse-look
**Must:** nothing. A game made on 0.8 builds on 0.9 unchanged (the three example games and an outside game do).

**May**
- **Textured triangles** (`render/renderer.h`): `renderer_textured_triangle` stretches part of a picture over any screen
  triangle (affine mapping), so a 3D game can lay generated textures on its projected surfaces.
- **The atlas mode** (`renderer_set_atlas`): with one picture holding all of a scene's textures and a white area, flat
  shapes take their white from the atlas, so a depth-sorted scene of textured surfaces and neon lines stays in one
  draw run instead of switching texture at every step (a frame allows `RENDERER_MAX_RUNS` switches). Reset each frame.
- **Billboards** (`render3d/billboard.h`): `billboard3_draw` stands a picture (or part of an atlas) upright at a 3D
  point, facing the camera and scaled by distance: trees, posts, anything that looks the same from every side.
- **Mouse-look** (`input/input.h`): `Input.mouse_dx` / `mouse_dy`, how far the mouse moved since the last tick (from SDL's
  motion events), and `#define GAME_MOUSE_LOOK 1` in `game/game_info.h` to have the engine capture the pointer while the
  game is played (free in every menu, the pause screen and the demo).
- **The right stick:** `Input.look_x` / `look_y`, -1..1 past the dead zone.
- All of these came from an outside game, which draws its land, sea, blight and pads as textured tiles and its trees as
  billboards, and is flown with mouse-look.

## 0.8 (2026-11-28)
**Must:** nothing. A game made on 0.7 builds on 0.8 unchanged (the three example games and an outside game do).

**May**
- **3D views** (`src/render3d/`), for a game that shows a world in perspective through the 2D renderer, drawn far to near as
  machines of the 1980s did, with no depth buffer. The parts came from a game built on the engine to find
  what it lacks:
  - `render3d/math3d.h`: `Vec3` and its helpers (`vec3_add`, `vec3_sub`, `vec3_scale`, `vec3_dot`, `vec3_cross`,
    `vec3_length`, `vec3_normalise`, `vec3_lerp`) and `angle_delta` (the short way between two angles).
  - `render3d/view3d.h`: a perspective camera with a yaw and a pitch (`view3_init`): `view3_project` (a point to the
    screen), `view3_depth`, `view3_from_camera`, `view3_forward_flat`, `view3_right`, and `view3_sphere_visible` to skip
    what cannot show.
  - `render3d/painter3d.h`: a fixed list of things to draw with their depths (`painter3_add`), sorted far to near
    (`painter3_sort`); the game draws them in that order.
  - `render3d/mesh3d.h`: 3D vector shapes as data (points, lines, triangle faces with chosen outlined edges and palette
    slots), drawn turned, scaled and lit (`mesh3_draw`).
- **A new engine test program** per game, `<game>.render3d`.

## 0.7 (2026-11-28)
**Must:** nothing. A game made on 0.6 builds on 0.7 unchanged (the three example games do).

Everything here is what a full-size game needed to move onto the engine: the game the engine was first taken
from, now builds on it from its own repository with its rules unchanged (the same replay fingerprint).

**May**
- **Streamed and 4K art** (`render/art.h`): `GAME_ART_STREAMED(ID, "file", "4K file")` in `game/art.def` lists a big image that is
  kept on the GPU only while wanted (a worker thread decodes it; it fades in); `art_stream`, `art_fade_in`, `art_is_streamed`.
  A sprite with a file beside it in a `4k/` folder is swapped for that one when the scene is drawn bigger than 1080p.
- **Hooks:** functions of the game's own that the engine calls when `game/game_info.h` names them:
  `GAME_ART_WANTED` (the streamed images wanted now), `GAME_DAILY_SEED` (its own seed for a date), `GAME_DEMO_MODE`,
  `GAME_SHIP_STATS` (the launch screen's line about a craft), `GAME_ACHIEVEMENT_ICON`, and in Debug builds `GAME_DEV_KEYS`,
  `GAME_DEV_SCENE` and `GAME_DEV_HELP` with four spare cheat keys (`ACTION_DEV_GAME_1..4`: F2, F3, F5, F11).
- **A game with no jump:** `#define GAME_NO_JUMP 1`: SPACE (and pad A) fires, JUMP has no key and no row on the controls screen.
- **In `game.cmake`:** `NEON_GAME_GENERATED` (files the game's own build steps make), `NEON_GAME_ASSET_FOLDERS` (more folders
  of `assets/` to copy), `NEON_GAME_DEFINITIONS`, `NEON_GAME_TOOLS` (`tools/<name>.c`, built on request as
  `neon_<id>_<name>`), and `NEON_GAME_DIR` to name the game's own folder.
- **A game in its own repository** can build the engine from its own `CMakeLists.txt` with `add_subdirectory`
  (docs/MAKING_A_GAME.md).

## 0.6 (2026-11-28)
**Must** (the three example games show each one)
- **Modes and difficulties are the engine's.** Delete the game's `game/mode.h`, `mode.c`, `difficulty.h` and `difficulty.c` and take
  them out of `game.cmake`; include `core/game_mode.h` and `core/difficulty.h` instead. Supply `game/modes.def`: one
  `GAME_MODE(CLASSIC, "CLASSIC", "one line about it")` for each of the three modes. The functions and types keep their names.
- **The engine's numbers leave the game's tuning list.** The numbers the engine's own code reads (the layout of its menus and
  screens, the difficulty rows, the screen shake: 251 of them) are now in `src/core/tuning_kit_list.h`, with defaults in
  `src/core/tuning_kit.cfg`. Remove them from `game/tuning_list.h` (the build names each one still there), and from
  `data/tuning.cfg` every line whose value is the default; a line that stays is that game's own value and wins. From now on a
  new engine number needs no line in any game.

**May**
- **The engine's nouns:** `GAME_WORD_WAVE`, `GAME_WORD_WAVES` and `GAME_WORD_CRAFT` in `game/game_info.h` replace "WAVE" and
  "CRAFT" on the launch screen, the score tables, the name entry, the statistics and the unlock message (`core/words.h`).

- **A game's own sounds and music** (all optional; a game without them is unchanged):
  - `game/sfx.def`: `GAME_SFX(ID, "name", { design })` adds a sound to the synth; `GAME_SFX_IMPORTANT(ID)` keeps it from being
    dropped. `game/music.def`: `GAME_MUSIC(ID, "stem")` lists the tracks (without it there is one, `MUSIC_GAME`).
  - In `game/game_info.h`, `#define GAME_MUSIC_WANTED my_function` lets the game choose the track by what is happening, and
    `#define GAME_SOUND_FOR_EVENT my_function` lets it change or silence an event's sound by the event's value.
  - `tune.music_gain` has 16 columns, one per track.
- **A stat fed by several events:** `GAME_STAT_ALSO(ID, EVENT, amount)` in `game/stats.def`.

**Fixed**
- The pointer in a menu no longer takes the selection from the keys: after a key is used, and when a menu opens, it selects
  nothing until it has moved `MENU_MOUSE_WAKE` (24) units. A click always counts.

## 0.5 (2026-11-28)
**Must:** no code to change. **Every game behaves differently in one way:** the engine's menus (title, launch, pause, settings,
accessibility, controls) take the mouse: moving the pointer onto a row selects it, a left click confirms it, the right button
goes back. (0.6 keeps a resting pointer from fighting the keys.)

**May**
- **Things carried:** `ui/inventory.h`: a small list of the game's own item numbers (`inventory_add`, `inventory_remove`,
  `inventory_count_of`), and a row of slots placed by a HUD anchor (`inventory_slot_center`, `inventory_slot_at` for the mouse,
  `inventory_draw_slots`). The game draws each item in its slot.
- **Words over things:** `ui/speech.h`: a line a character says for a few seconds (`speech_say`, `speech_update`, `speech_draw`),
  and `label_draw` for the name of the thing under the pointer.
- **The mouse in a menu of your own:** `menu_set_area` before `menu_update`; `menu_row_at`.

## 0.4 (2026-11-28)
**Must:** nothing. A game made on 0.3 builds on 0.4 unchanged (the sample and the arena do).

**May**
- **Bigger tile maps:** a `Tilemap` may be up to 128 x 72 cells (it was 48 x 27), so a top-down world can be several screens
  big. It is 9 KB now: keep it in the World or `static`, not on the stack. `tilemap_draw_view` draws only the part a camera sees.
- **Changing a map:** `tilemap_blank`, `tilemap_get`, `tilemap_set`, `tilemap_cell_at`: a door opened, a wall dug through, a chest
  taken. A cell may hold any character; only '#' is solid.
- **Generated maps:** `physics/mapgen.h`: rooms joined by corridors, a pure function of a seed and a few sizes; the game is told
  where the rooms are (`map_generate`, `map_room_center`). Every room can be reached from every other.
- A `FlowField` is 18 KB: like the `Tilemap`, keep it in the World or `static`, never a local variable.
- **Finding the way:** `physics/flow.h`: for one target, the number of steps to it from every cell (`flow_build`), and the way to
  go from anywhere (`flow_direction`, `flow_steps`). For enemies that come round the walls, and for click-to-walk.

## 0.3 (2026-11-28)
**Must:** nothing. A game made on 0.2 builds on 0.3 unchanged (the sample and the rooms game do).

**May**
- **Worlds bigger than the screen:** `render/camera.h`: a view with a place and a zoom, that follows something, stays inside the
  world's edges, and converts between world and screen (`camera_begin` / `camera_end` round the world's drawing; the HUD after).
- **Land you can build:** `physics/ground.h` gains kinds of ground: `ground_water` (a pool: a body falls in and `Body.in_water`
  says so) and `ground_bridge`; `ground_kind_at`; `ground_init` for a ground of any spacing and place; `ground_shift` to slide its
  window along a long world; `ground_draw_styled` (colours for land, water and bridges, a rippling water line, only the part in
  view). `ground_flat`, `ground_raise` and `ground_draw` work as before. The window is now 257 points (it was 97).
- **Land made up as the game moves:** `physics/landgen.h`: chunks of flat land, hills, plateaus, pools and bridged pools, each a pure
  function of a seed and the chunk's number (walk away and come back: the same land); `land_fill`, `land_follow`,
  `land_chunk_feature`. The game sets how tall and wide things may be, and how often each comes.
- **Objects from basic blocks:** `physics/blocks.h`: solid boxes placed in the world (`blocks_add`, `blocks_remove`): bodies stand on
  them, bump their heads, are stopped by their sides (`blocks_collide`); shots are stopped (`blocks_on_path`). `render/shape.h`: a
  picture made of lines, boxes, fills, rings and triangles, written as a table (`shape_draw`).
- **The mouse:** `Input.mouse_x / mouse_y` in game units, `mouse_down`, `mouse_pressed`, `mouse_moved`, `mouse_seen`;
  `renderer_window_to_game`; `camera_to_world` turns it into a place in the world.
- **A HUD that can be moved:** `ui/hud.h`: nine anchors (corners, edges, centre); `hud_place`, `hud_text`. Keep the anchors in
  the tuning file and the HUD is rearranged without a rebuild of the code.

## 0.2 (2026-11-28)
**Must**
- **Images are listed, not coded.** Delete the game's `game/art.h` and `game/art.c`; add `game/art.def` with one
  `GAME_ART(ID, "assets/...png")` line for each image; include `"render/art.h"` where `"game/art.h"` was; take `game/art.c` out of
  `game.cmake`. The ids keep their names (`ART_<ID>`), and `art_get` / `art_dot` are unchanged. The ten achievement icons and the
  dot are the engine's now (optional files `assets/sprites/icon_<name>.png`).
- **`game.cmake` sets `NEON_GAME_ID`** (a short id: the game's folder in the build tree and the prefix of its test names). The
  game's executable, data and assets are in `<build>/<id>/`.
- **The engine builds every folder in `NEON_GAMES`** (it was one folder, `NEON_GAME_DIR`).
- **Default keys:** Left Ctrl fires (it was Space), Space is the new JUMP action; gamepad: X fires, A jumps. A game's HOW TO PLAY
  text must say so. Players' saved bindings are kept.

**May**
- `NEON_GAME_NEEDS_KIT` in `game.cmake`: the oldest engine the game builds with.
- `physics/ground.h`: land as a height map, bodies with gravity, slopes, jumps.
- `physics/tilemap.h`: rooms of cells written as text, walls, sliding, line of sight.
- `core/math.h`: `segment_point_distance` (did a fast shot pass through that?).
- `render/art.h`: `art_strip_frame` and `art_strip_draw` for an animated image (frames side by side); `art_path`.
- `ACTION_JUMP` (`input_pressed(in, ACTION_JUMP)`); in menus it confirms, like FIRE.
- A snapshot run (`NEON_SNAP`) reads no keyboard or gamepad and writes no player files.

## 0.1 (2026-11-28)
The first version a game could be built on: the engine in `src/`, a game in its own folder with `game.cmake`, `game/`, `data/`,
`tests/`; the manifest `game_info.h`, `tuning_list.h`, `events.def`, `stats.def`, `sounds.def`; the contract in `ARCHITECTURE.md`.
