/* =============================================================================
 * physics/blocklight3d_stream.h: the block light on a ring of columns, and
 *                                the light as the spawner reads it
 *
 * Two small joins between pieces that are made apart:
 *
 *   1. THE RING. A Block3Stream (physics/block3d_stream.h) loads and unloads
 *      columns as its points move; the light (physics/blocklight3d.h) must be
 *      told of each. blocklight3_stream_attach registers a hook pair with the
 *      streamer: 'whole' (a column's eight neighbours are loaded) lights the
 *      column (blocklight3_column_loaded); 'unloading' calls
 *      blocklight3_column_unloading, which finishes or cancels the light's jobs
 *      that read the column and unpins it before it returns, as the ring
 *      requires. The game still calls blocklight3_tick once a tick, after
 *      block3_stream_step and its edits.
 *
 *      A column is lit only once its neighbours are loaded, so the column a
 *      point stands in is READY (blocklight3_ready) a few ticks after the ring
 *      round it is whole: its own light goes in 'delay' + 1 ticks after that.
 *      A game that moves a point slower than the ring fills keeps the discs it
 *      reads ready, as the 'must' disc of the point is loaded at once but its
 *      light needs the columns three further out.
 *
 *   2. THE SPAWNER. systems/spawn3d.h asks its game for the light at a spot as
 *      { sky, block }, each 0 to 1. blocklight3_spawn_light has the shape of
 *      that callback and answers from the light: the sky is how open the place
 *      is (the cell's sky level over 15), NOT multiplied by the hour: the
 *      spawner does that with the clock's daylight. A column whose light is not
 *      in reads as dark (0, 0): a game refuses to spawn where
 *      blocklight3_ready is false.
 *
 * Ownership: a BlockLight3Ring and a BlockLight3SpawnSource only BORROW the
 * light, its work, the grid; they must outlive the streamer's steps and the
 * spawner's calls. Nothing here allocates.
 *
 * Example (from tests/test_blocklight3d_stream.c):
 *     REQUIRE(blocklight3_stream_attach(&s, &ring, L, &work));
 * ============================================================================= */
#pragma once
#include <stdbool.h>
#include "physics/block3d_stream.h"
#include "physics/blocklight3d.h"
#include "systems/spawn3d.h"

/* What the ring's hooks need: the light and its work, borrowed. */
typedef struct BlockLight3Ring {
    BlockLight3     *light;
    BlockLight3Work *work;
} BlockLight3Ring;

/* Registers the light with the streamer's hooks (the ring is filled in here
 * and must stay where it is as long as the streamer steps). False when the
 * streamer has no hook left (BLOCK3_STREAM_HOOKS). */
bool blocklight3_stream_attach(Block3Stream *s, BlockLight3Ring *ring, BlockLight3 *light, BlockLight3Work *work);

/* What the spawner's light callback needs: the light and the grid, borrowed. */
typedef struct BlockLight3SpawnSource {
    const BlockLight3 *light;
    const Block3Grid  *grid;
} BlockLight3SpawnSource;

/* The shape of Spawn3Game.light: 'user' is a BlockLight3SpawnSource. The
 * light at the cell holding 'at' (see above). */
Spawn3Light blocklight3_spawn_light(void *user, Vec3 at);
