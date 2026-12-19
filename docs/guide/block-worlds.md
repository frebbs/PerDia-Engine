# Block worlds: a grid of cells, and how the pieces use it

Part of the guide to making a game on PerDia Engine: [the contents](../MAKING_A_GAME.md). For a **3D depth** game whose
world is a grid of cells (blocks) that the player digs and builds. The plan for the whole group is PLAN.md's "Block
worlds"; this chapter says what exists and how the pieces call each other.

## The grid

`physics/block3d.h` holds the cells. A cell is a `Uint16`: 12 bits of kind (4096 kinds, 0 is air) and 4 bits of state (a
facing, a growth stage, a water level: what the 4 bits mean is the kind's `state_use`). Cells live in 16 x 16 x 16
sections, stacked in columns of 1 to 64 sections over a height the game sets (`y_min` is any whole number; 512 cells,
32 sections, is a usual choice). A section keeps a palette of the values it holds and an index of 0, 1, 2, 4, 8 or 16
bits a cell, in a pool of 512-byte pages, so empty sky and solid rock cost only a 152-byte header and typical ground
about 1.2 KB. Coordinates are `Sint32` cells; a column is found by `(cx, cz)` through `block3_find`, and
`block3_floor16` and `block3_mod16` turn a cell into a column and a place in it (floor division, never a shift of a
negative number).

The grid is one block of memory the caller owns (`BLOCK3_BYTES(columns, sections, pages)`), with offsets inside it and
no pointers, so a copy of the block is a working grid. When a pool is full a load refuses with a count
(`refused_columns`, `refused_cells`) and the grid is left as it was. `block3_hash()` is a sum over every cell that is
kept up to date on each edit, so a game puts it into its fingerprint.

The kinds table (`physics/block3d_kinds.h`) is a runtime array the game fills: solid, liquid, replaceable, how the
kind is seen (`BLOCK3_SIGHT_*`: empty, opaque, clear, cutout), the light it gives (0 to 15) and how much it dims
light (0 to 15), and a `Block3Look` of colours, a pattern, a glow and a picture for each of the six faces. Since 0.189 a look may also give its top, sides and bottom looks of their own (`.top`, `.side`, `.bottom`, each a `Block3FaceLook`); one left all zero takes the main look, and `block3_face_look` says on the CPU which look a face takes (lab FACE LOOKS).
`block3d_gen.h` is the hook a game's generator fills a column through (`Block3GenerateFn` into a `Block3Draft`), with a
plain layered generator as an example.

## What reads and writes the grid

Reading a cell is `block3_get(grid, x, y, z)`: above and below the height range it answers the config's `above` and
`below` kinds, and in an unloaded column its `unloaded` kind. A game that wants bodies to stop at the edge of loaded
land sets `unloaded` to a solid kind. `block3_is_solid(kinds, count, cell)` asks the table. A trace that walks a ray
through cells (a `Pmove3TraceFn`'s user pointer can carry the grid and the table) should find the column once for each
column it crosses (`block3_find`, then `block3_section(slot, sy)`), because `block3_get` makes a table look-up on each
call (10 to 20 ns).

Loading and saving: A column's bytes are a blob (`physics/block3d_blob.h`), a canonical little-endian layout of
version 1 that checks itself: a changed byte, a short blob or another version is refused. A column for a wanted
position is made on a job with `block3_draft_begin`, the generator and `block3_draft_pack` into a blob buffer (a
`Block3Draft` and a blob buffer for each worker), and is loaded on the main thread with `block3_column_load`
(`BLOCK3_NO_ROOM` and the other refusals change nothing). A column that has been edited carries `BLOCK3_EDITED`:
only such columns are saved, as a whole blob each (`block3_column_save` by position on the main thread, or
`block3_column_save_slot` on a job with the slot pinned), and a loaded blob is adopted the same way as a generated one.
A column that was never edited is not saved; it is generated again from the seed. To unload a column that was edited
since the last save, save it first (`edit_version` against the saver's own mark); `block3_column_unload` refuses a
column that is pinned.

Meshes and light: the dirty record: `block3_mark(grid)` returns an epoch and advances it; every change stamps the
epoch. Each section has two stamps: `version` (its own cells changed, or its column was loaded) and `near_version` (a
cell in its one-cell border changed, or a neighbouring column came or went, diagonals included). A consumer keeps its own
mark and lists the sections that changed since with `block3_next_change`, which gives them in slot order. To read a
section with its border, `block3_near(grid, cx, cz)` on the main thread finds the nine slots and `block3_near_padded`
fills an 18 x 18 x 18 block of cells (outside cells as `block3_get` answers them). A job that meshes pins the nine slots
with `block3_pin` before and unpins them after, and the columns are not edited while it runs. A section with
`filled == 0` has nothing to mesh. The grid stores no light: a light pass keeps its own arrays keyed by `(slot, sy)` and
drops them when a column unloads (unloading stamps the neighbours' `near_version`).

Paths: A path map reads with `block3_get`, `block3_copy_out` (a box of cells into a flat array, one table look-up for
each column it crosses) or `block3_near_padded`, and mends itself from the change list: `cells` changed for what a section
holds, `near` changed when the path looks across section borders.

Threads: Everything that changes the grid runs on the main thread. A job may run a generator into a draft,
`block3_draft_pack`, `block3_blob_check`, and read pinned columns through slots found on the main thread.

## Saving a block world

The grid gives a column as a blob (`block3_column_save`, `block3_column_load`); the saves give a place to keep blobs. They meet
at a pair of byte strings and nothing else. A blob is 232 bytes to `BLOCK3_BLOB_MAX(sections)`, well under the store's limit
(`REGION_BLOB_MAX`, 1 MB). It is not compressed by the grid: the store packs each blob with LZ4 and keeps it stored when that
does not help. A blob and the store are both little-endian bytes with no struct written raw.

One `ChunkStore` serves an open world. It is about 250 KB, must not move while open, and takes 32 MB of ring and about 2 MB of
region tables at `chunkstore_open(&store, "<save folder>/<world>/regions", game_id, game_version, writable, &why)`, with
`writable` false in an unattended run. Everything below is called on the game's thread, never from a mesher's job.

Each frame, `chunkstore_answer(&store, &a)` is called until it says no. `a.tag` says which slot asked and `a.status` what
happened: `REGION_READ_OK` means decode `a.len` bytes from `a.dst` (with `block3_column_load`); `REGION_READ_MISSING` means it
was never saved, so generate the column from the seed; `DAMAGED`, `STALE`, `TOO_NEW` and `REFUSED` mean generate it from the
seed and log it (the edits there are lost). To load a column, `chunkstore_ask(&store, cx, cz, buffer, cap, tag)`: the buffer
is borrowed until its answer and `cap` must be at least the largest blob (else `REGION_READ_TOO_SMALL` gives the length needed).
`QUEUED` and `ANSWERED` mean wait for the answer; `BUSY` means ask again next frame.

To unload a column that was edited (`BLOCK3_EDITED`, `edit_version` past the saver's mark), save it with `block3_column_save`
and `chunkstore_put(&store, cx, cz, bytes, len)`: the bytes are copied at once, and BUSY means keep the column and put again
next frame. An unedited column need not be saved; `chunkstore_remove` forgets saved edits. At a save point or on quitting,
`worldrec_encode(&desc_world, w, game_id, game_version, buf, cap, &why)` then `chunkstore_put_file(&store, "world.rec", buf,
len)`, then `chunkstore_flush(&store, &why)`, which waits and says whether anything failed since the last flush. In a quiet
moment `chunkstore_compact(&store, 0.25f)` gives fragmented space back, and `chunkstore_close` flushes. To load the world,
reset the World to its defaults and call `worldrec_load("<folder>/world.rec", &desc_world, w, game_id, game_version, &rep,
&why)`; `rep.game_version` is for the game's own migration. A crash loses at most the writes since the store's last commit
(its queue and up to 64 writes); each such chunk reads as it was at that commit.

## A world without an edge

`physics/block3d_stream.h` keeps a ring of columns loaded round each point (a player, a camera; up to 8) and unloads them behind
as the point moves. A column is read from the store if it was edited and saved, otherwise made by the game's generator
(`Block3GenerateFn`, a pure function of seed and position), both on `core/jobs` and checked there, so the main thread only copies
the checked words into pages (about 5 us a column, against about 190 us for `block3_column_load` on its own).

The rule in STRICT mode (the default, for a World): after `block3_stream_step`, which columns are loaded depends only on the
points' movement up to that tick, never on how fast a job or the disk ran. Every loaded column is World state (the grid's hash
sums them all), so any looser rule would make the hash, and every ray or body that reaches past the nearest columns, differ
between runs. A request waits `lead` ticks before it may load, and at most `loads_per_tick` columns load a step; a due column whose
work has not finished is waited for, so a slow machine gets a longer step (counted in `machinery.waits`) and never a different
World. The `must` disc of a point is loaded before the step returns, and a game's simulation reads only there. LOOSE mode, for a
viewer, loads what is ready within `loose_ms` and never waits; two runs may differ.

A game sets, for each point, `radius` (columns: the disc loaded; a column is in it when dx^2 + dz^2 <= r^2 + r), `keep`
(columns more before a column behind is unloaded: a point standing on an edge does not make columns flicker), `must` (0 is the
column under the point), and `ahead_x`, `ahead_z` (the velocity times a look-ahead, so the front fills first). In the
configuration it sets `loads_per_tick` (a count, not a time: a time would break the rule), `lead`, `works` (a fast point wants
about `loads_per_tick` x (`lead` + 2) of them, or due columns are waited for), the generator, its parameters and its seed, the
store and the job queue. The pool must hold a disc of `radius + keep` and a margin (a full pool unloads the column farthest from
every point, and refuses a load that would take one nearer). Each tick, in order: set the points, `block3_stream_step`, then
simulate, then mesh. `block3_stream_ready(g, x, z, r)` says whether a disc is whole; a point faster than `loads_per_tick` leaves
the ring's far edge a row behind, the same on every run.

A mesher and a light pass use hooks (`block3_stream_hook`, up to 4, all on the main thread): `loaded` (with a mask of neighbours
present), `whole` (a column's eight neighbours are present: mesh it, or spread light across its borders, pinning the nine slots of
`block3_near` for the job), `unloading` (before a column goes: finish or wait for your jobs that read it and `block3_unpin`,
then drop what you made for it: slots are reused) and `settled` (every ring whole, nothing requested). Columns load during the step
only, so mesh after it.

Edits are kept by the stream: a column edited since it was loaded or last saved is written to the store before it unloads, and
`block3_stream_dirty` says which are. A save point is `block3_stream_save_begin`, then steps (each writes `saves_per_tick` columns)
until `block3_stream_save_done`; quitting is `block3_stream_save_all`, which writes the rest and flushes the store.

The store is a `Block3Store` (`physics/block3d_store.h`): `ask`, `answer`, `put` and `flush` as a table of functions, so a store may
answer late. `block3_memstore` is one in memory for tests and labs. `block3_chunkstore(&chunkstore)`
(`physics/block3d_chunkstore.h`) is the table for the chunk store above (regions on disk, LZ4, its own thread); open the
`ChunkStore` as in "Saving a block world", pass the table to the configuration, and call `chunkstore_close` after
`block3_stream_free`. A put that the store turns away (BUSY) makes the stream flush and put again, so an unload never waits
in a way the World can see.

## Rays and bodies in the grid

Everything here is in one frame: a `Block3Frame { grid, kinds, kind_count, origin }` names the grid, the game's kind table and a
whole cell that float positions are measured from. A float cannot hold millimetres much beyond a few kilometres, so a game
with a world that wide keeps the frame's `origin` near the player and moves it by whole cells as the player goes, shifting every
float position it holds (the body's `pos` and `prev_pos`, a camera, a shot) by the same cells; results do not change by a bit.
A body stays within about 4 km of the origin; a ray works in whole cells from its start's own cell and is exact at any
distance.

**Looking at, digging and placing.** `block3_ray(&frame, eye, direction, reach, filter)` returns the first cell the filter accepts
(`NULL` is solid cells): `.cell` is the one to dig, `.face` the side the ray entered by, `.point` and `.distance` where it met
it, and `.before` the cell in front of that face, where a placed block goes. A game digs with `block3_set` of `.cell` to air and
places in `.before`, but first checks that `.before` is empty (a ray slipping exactly between three solid cells has an accepted
`before`) and that the body's box does not overlap it (`block3_box_overlaps`), or the body is left inside a block;
`block3_free_place` moves it out if it is.

**Walking.** `pmove3d` walks a block world unchanged: `PmoveWorld pw = { block3_pmove_trace, &frame }`. The trace sweeps the
body's box through the solid cells, and a solid cell's face counts only when the cell across it is not solid, so the body slides
over the seams between blocks and does not catch on them at any speed. **The default step height of 0.55 m cannot climb a 1 m
block.** A game sets `PmoveTuning.step_height` to a little over 1 m (1.05 in the lab) to walk up single blocks, or the body must
jump. `PmoveBody.ground_hit` is the kind of the block stood on, for footsteps; `block3_stand` says what the feet stand on and are
in and what the eye is in (water to the eyes, a head in a block). A game that mixes a block world with brushes and lifts writes
one trace callback: `brush3_trace_begin`, `block3_trace_clip`, `mover3_clip`, finish. A shot uses `block3_point_trace`
as `Projectiles3World.trace`.

Not here yet: rigid bodies (`rigid3d`) pass through the grid, lifts made of world blocks and blocks that are not whole cubes
(slabs, stairs) are not built. Swimming is in (0.190): a game gives `PmoveCmd.liquid` each tick, and `block3_liquid_depth` measures it from the column under the feet (lab SWIM); walkers stay dry. The cost is about 7 ns a cell for a ray and under a microsecond
for a body's tick.

## Light in the grid

Each cell has two lights, sky and block, each 0 to 15, kept in `physics/blocklight3d.h` beside the grid and keyed by its column
slots. A cell open to the sky (it and every cell above it clear) has sky light 15; a kind with `Block3Kind.light` gives block
light; both fall by 1 plus the kind's `dims` a cell, and opaque kinds let nothing in. The same cells always give the same light,
whatever order columns came in or edits were made. A game makes the light with `blocklight3_config` (columns as the grid's, pages
about 2 a column for open land and 10 for caves, a queue of 2^16 to 2^18 entries) and a `BlockLight3Work` with scratch for up to
8 jobs, which may share the streamer's `Jobs`.

Feeding it is three calls. On a ring, `blocklight3_stream_attach(&stream, &ring, light, &work)` registers the hooks that light
each column once its eight neighbours are loaded and take its light away before it is unloaded (a game not on the ring calls
`blocklight3_column_loaded` after a load and `blocklight3_column_unloading` before an unload itself). Every edit goes through
`blocklight3_set` (or `blocklight3_changed` after a raw region write). Once a tick, after the streamer's step and the edits, the
game calls `blocklight3_tick`: it puts in the light of columns that fall due, joins borders and mends edits within a budget of cell
steps (65536 by default, counted in steps and not time so every run cuts at the same place).

A column's light goes in a few ticks after it is loaded (`delay` + 1) and its borders are joined after that, so a rule that
reads light, such as spawning in the dark, asks `blocklight3_ready(cx, cz)` first: it is true when the column and its eight
neighbours are lit, joined and have no queued step, and the light there is then exactly the world's light until an edit. Keep the
streamer's inner radius one column wider than what a rule reads. Where a column is not ready its light may be too dark, never too
bright, and an unlit column reads as 0. A mend spreads over ticks when it is large: the worst case measured, a cavern 481 cells
tall opened to the sky through a shaft, takes four ticks at the default budget; a torch placed or taken away is done within one.

A mesher reads light through the grid's own stamps: it keeps one mark, lists `block3_next_change` and `blocklight3_next_change`
against it, and re-meshes a section either lists. `blocklight3_near_padded` copies a section's light with a one-cell border in the
layout of `block3_near_padded` (main thread; the light changes on ticks, so copy it into the job's input). A face takes the byte of
the cell it looks into: sky is `b >> 4`, block `b & 15`, and the sky term is multiplied by the daylight in the shader, so nothing is
mended at dusk. The spawner takes `blocklight3_spawn_light` as `Spawn3Game.light` with a `BlockLight3SpawnSource { light, grid }`
as its `user`: it answers `{sky, block}` from 0 to 1, the sky not multiplied by the hour (the spawner does that);
`blocklight3_seen(level, daylight)` is the larger of the block light and the sky times the daylight, for a game's own rules.

The light is not saved: it is worked out again when a column loads (about 61 us on open land and 197 us in a busy cave on a
job). One channel of block light is kept, so lamps give no colour yet.

## Items and blocks

A block that can be carried and an item that can be placed meet by number. `ItemKind.block` (`systems/items.h`) is the block
kind the item places, 0 for none; `Block3Kind.drop` and `drop_count` say which item kind a dug block gives and how many, 0 for
nothing. Both are the game's tables, each pointing at the other by number, neither header includes the other, and they are
separate on purpose: dug stone may give cobblestone and grass may give dirt, so "places" belongs to the item and "drops" to the
block. How hard a block is (`hardness`) is the block's, and a tool's strength is a number of its own in `ItemKind.value`. A game
digs by `block3_get`, `block3_set` to air and `container_add` of the drop, and places by the held stack's `block`.

## Meshes in the lit pass

`render3d/depth3d_blocks.h` draws a grid in the lit pass, a mesh a section (16 x 16 x 16 cells). The game calls
`depth3_blocks_draw(d, grid, kinds, kind_count, eye, jobs)` once a frame between `depth3_begin` and `depth3_end`, and calls
`block3_mark` once a tick; nothing else is needed. The pass finds what changed from the grid's change list (and from columns that
came or went), meshes the sections nearest the eye first on the caller's `Jobs` (at most `sections_a_frame` a frame; the main thread
waits for its own jobs only, so a queue shared with the streamer's long jobs does not hold the frame), and keeps the old mesh drawn
until the new one is uploaded, so an edit shows in the first frame drawn after it. A section is meshed again only when the cells it
reads (itself and the 26 round it) or its light changed.

A kind's `Block3Look` is worked out per pixel in the shader: its colour, a second colour mottled across it, its pattern at block
scale, a thin dark line where two cells meet, its glow. A kind's `sight` says how it is drawn. Opaque kinds hide the faces
behind them. Cutout kinds (leaves, gratings, plants) are cut by the pattern with `discard`, in the lit pass and in both shadow
passes, so a leaf's shadow has holes; a cutout kind that is not solid is a plant (two crossed quads). Clear kinds (water, glass)
are drawn in the blended sub-pass, far to near with the blended quads and volumes. A frame with a clear section in view runs the
whole sub-pass, as one with a blended quad does. Corner shading darkens the ambient light at the corners of a block; merging
only joins faces whose four corners agree, so it never changes a pixel.

The pass's sizes are `depth3_blocks_set_config`: `max_meshes` (sections with faces; about 1,100 for a ring of radius 16 of plain
land, more with caves), `pool_megabytes` (the GPU buffer of every vertex, 8 bytes a vertex and 4 vertices a quad: about 8 MB for 1,000
surface sections, plus room to grow), `sections_a_frame` (at most 64) and `upload_kilobytes`. A mesh that finds no room in the
pool is refused and counted (`stats.refused`, which should stay 0), and is tried again when another gives blocks back.

With the light, `depth3_blocks_set_light(d, light)` each frame. The sky light stands in for the ambient light (times the
daylight), the sun is shut out where the sky light is below 3, and block light is added, warm and unshadowed; a game with its own
`Depth3Lamp` at a lamp block counts the lamp twice if it also gives block light. The hour costs no meshing: a game that applies
the hour to the scene (`day3_apply`) leaves `depth3_blocks_set_daylight` at 1. On a ring, `depth3_blocks_stream_attach` meshes a
column once it is whole and its light is ready, at the cost that the outermost columns of the ring (about 2 deep) are not drawn.

Not here yet: water that flows between levels, slabs and stairs, picture packs, a lake's surface seen from under
the water, sorting two clear kinds in one section, particles drawn after clear sections, and a world far from the origin.

## Paths through blocks

A walker in a block world has no map built beforehand: its way is searched in the grid, a little each tick, and mended when blocks
change (`systems/blockpath3d.h`). A game that uses `systems/walker3d.h` gives its `Walker3World` two more fields and nothing
else changes; walker `i` owns path slot `i`:

```c
static BlockPaths3 paths;   /* about 150 KB of plain data: static, or in a World, never on the stack */
blockpath3_init(&paths, NULL);   /* NULL: the engine's numbers (blockpath3_config_default) */
const Walker3World ww = { .move = { block3_pmove_trace, (void *)&frame }, .tuning = &tuning,
                          .paths = &paths, .blocks = &frame };
walkers3_tick(&walkers, &ww, target, true, dt);   /* calls blockpath3_step first */
```

A chase goes to the cell under the target, a wander to a floor near its spot. What a body may do comes from
`BlockPath3Rules`: `height` (cells of room it needs), `climb` (cells one move may step up), `drop` (cells one move may fall off a
ledge) and the kinds it keeps out of (`avoid_flags`: `BLOCK3_LIQUID`; `avoid_tags`: the game's own bits). For a walker the climb
comes from its body: **the default `step_height` of 0.55 m climbs no block**, so a game sets it to a little over 1 m (1.05) for
walkers to climb single blocks, as it does for the player (see "Rays and bodies in the grid"), and a walker faced with a
step it cannot climb goes round. A walker is planned as one cell wide: a body wider than a cell may stop at a gap one cell wide.

The cost is a budget: a search stays in a box round its start (`reach`, 32 cells each way), meets at most `nodes` cells (4096), and
all the searches together take at most `budget` cells (2048) out of their queues a tick, served round-robin, so a crowd costs the
same however many ask. The numbers are in `BlockPaths3.cfg` and may change between steps. The answer is the same, cell for cell,
however the work is spread over ticks.

A search that cannot reach its goal still gives a path: PARTIAL, to the cell it met nearest the goal, and `why` says why (no way
at all, the box, the node cap, the edge of the loaded world). The walker walks it and asks again from where it comes to. Each
step compares the column hashes under every kept path (the grid keeps them current on every edit), and checks the moves again of
any path that changed: one cut by a block put in the way, a floor dug from under it or an unloaded column is shortened to its
first broken move and marked STALE, and its owner asks again (a walker does so itself). A PARTIAL path is marked STALE on any
change in its box, so a way dug open is found. Paths are not game state: they are not saved, and are empty after a load.

A game with creatures of its own calls `blockpath3_request`, `blockpath3_step` and `blockpath3_get` itself. The BLOCK PATHS lab
(`labs/game/lab_block_paths.c`) shows it: six walkers chase a beacon through a wall with a gate that shuts, over a stile, up
stairs and round a trench, while the player digs and builds.

## Far from the origin

A float keeps about seven digits: ten thousand kilometres out, neighbouring floats are a metre apart. So a block world kept far
from its start keeps a FLOATING ORIGIN, a whole cell (`Block3Pos`) that is part of the World, and every float place (the body, the
eye, a ray's start) is measured from it (`physics/block3d_origin.h`). A place in the world is the pair; in doubles it is
`block3_origin_world(origin, local)`. The FAR WALK lab (`labs/game/lab_far_walk.c`) walks 10 000 km out and back.

Each tick, first, before anything reads or writes a float place, the game follows the walker; when the origin moved (a REBASE) it
subtracts the shift from every float it keeps from one tick to the next:

```c
Vec3 shift;
if (block3_origin_follow(&s->origin, s->body.pos, BLOCK3_ORIGIN_REACH, &shift)) {
    pmove3_shift(&s->body, shift);        /* pos and prev_pos both */
    spawn3_shift(&s->spawner, shift);     /* the spawner's things and notes */
    walkers3_shift(&s->walkers, shift);   /* walkers' places, aims, homes and goals */
}
```

Only x and z move, and only once the walker is more than the reach away, so a rebase comes about every half kilometre. The origin
is World state: saved, dumped and compared by a replay, and never moved by drawing. Each frame the same origin goes to the three
places that read it:

- `Block3Frame.origin` for rays and the walking body's trace, and `depth3_blocks_set_origin(d, origin)` for the meshes (placed by
  it; their patterns are drawn by the world place wrapped every 4096 cells, so a block looks the same after a rebase);
- `Depth3Scene.origin = block3_origin_world(origin, zero)`, so the shadow maps step in whole texels of the world and hold still;
- `AudioScene.origin`, the same doubles: the sounds playing move with it.

What the game must move itself, with the same shift, because the engine does not keep them for it: projectiles
(`systems/projectiles3d.h`), particles, decals, rigid bodies, lamps and marks. Two limits remain. The sky's cloud deck is placed by
the floats and jumps at a rebase (a game with clouds hides it, or has `cloud_cover` at 0). The smooth noises of a pattern start
afresh on lines every 4096 m: a seam, not a jump. A ring point jumped 10 000 km waits for the column under it, a pause of a few
milliseconds.

## Putting it together

The BLOCK WORLD lab (`labs/game/lab_block_world.c`) is the whole of the above walked in first person; read it from `start`.
Its order each tick is: `block3_mark` (the grid's clock), the ring's step (`block3_stream_point` then `block3_stream_step`), the
walking body (`pmove3_tick` with `block3_pmove_trace`), the eye's ray, the edits (`blocklight3_set` for a dug or placed block, so
the light is mended with it), `blocklight3_tick`, and the ray again after the edits.

<!-- from: labs/game/lab_block_world.c -->
```c
    (void)block3_mark(g_grid);   /* the grid's clock moves each tick: the meshes' and the light's change lists */
    ring_step(s);
    walk(s, t);
    const Block3Frame frame = lab_frame();
    const Vec3 eye = vec3_add(s->body.pos, vec3(0.0f, s->body.eye, 0.0f));
    s->look = block3_ray(&frame, eye, look_dir(s->body.yaw, s->body.pitch), REACH, NULL);
    edit(s, t->in);
    blocklight3_tick(g_light, &g_work, g_grid);
```

Once, when a pass with a GPU first draws, the meshes are attached to the ring beside the light, which was attached when the lab
started (`blocklight3_stream_attach`); the pass's sizes are set before that:

<!-- from: labs/game/lab_block_world.c -->
```c
    (void)depth3_blocks_stream_attach(&g_stream, &g_mesh_ring, d);
```

Each frame, the scene takes the hour, then the pass is given the light and draws the grid before the pass ends:

<!-- from: labs/game/lab_block_world.c -->
```c
    day3_apply(light, &scene, DAY3_ALL);
    depth3_blocks_set_wire(d, snap_view_is("wire"));
    depth3_blocks_set_light(d, g_light);
    depth3_blocks_draw(d, g_grid, KINDS, LAB_KIND_COUNT, scene.eye, &g_jobs);
    draw_look(s, d);
    depth3_end(d, r, &scene);
```

The order matters in two places: the light's tick comes after the edits of the tick, so the mend starts at once, and
`depth3_blocks_set_light` comes before `depth3_blocks_draw`, which reads the light of every section it meshes. A game that walks far
from its start follows the origin first of all (see "Far from the origin"), before the walking body moves.

## Costs

A column of 512 cells made by the plain generator and packed to a blob takes about 0.4 to 0.9 ms on a job; a blob loaded
into the grid takes about 0.3 to 0.4 ms on the main thread (checked, hash verified, pages copied), so a game that loads on the main thread loads a few
a frame; a blob checked on a job (`block3_blob_check_seen`) loads in about 5 us (`block3_column_load_seen`). A ring of 1089 columns (radius 16) of the plain land uses about 15 MB. These were measured on a loaded machine
(gcc, `-O2`); `tests/test_block3d_blob.c` prints them on every run.
