/* =============================================================================
 * physics/block3d_chunkstore.h: a block world's edited columns kept in region
 *                               files, on a disk thread (a Block3Store backed
 *                               by systems/chunkstore.h)
 *
 * The streamer (physics/block3d_stream.h) keeps edited columns in a STORE, a
 * table of functions (physics/block3d_store.h). This file makes the table for
 * the engine's own store of chunks: region files with checked blobs, LZ4, a
 * queue the frame never waits on and a disk thread of its own
 * (systems/chunkstore.h). The game opens the ChunkStore as it opens it for
 * anything else (its World's record goes into the same store with
 * chunkstore_put_file), and hands the streamer the table made here:
 *
 *     block3_stream  --ask/put/answer/flush-->  Block3Store  -->  ChunkStore
 *                                      (this file: renames the results)
 *
 * The four calls are the chunk store's with the names of the streamer's
 * results: QUEUED and ANSWERED pass through, BUSY is passed through too (a
 * full queue: the streamer flushes and tries the put again), a blob the
 * store cannot take is REFUSED. An answer's status becomes FOUND, MISSING,
 * TOO_SMALL, or DAMAGED for every other way a read can fail (a failed
 * checksum, a stale index, a blob written by a newer game). The column's
 * blob goes in as the grid makes it: the chunk store compresses it.
 *
 * Part: 3d (it may include core, where systems/chunkstore.h is).
 *
 * Ownership: the table borrows the ChunkStore ('self' points at it): keep it
 * open and where it is until block3_stream_free, then chunkstore_close it (a
 * save at quitting is block3_stream_save_all first, which flushes). Nothing
 * here allocates.
 *
 * Example (from tests/test_block3d_chunkstore.c):
 *     REQUIRE(chunkstore_open(&g_cs, folder, "block-test", 1, true, &why));
 *     const Block3Store store = block3_chunkstore(&g_cs);
 *     Block3StreamConfig cfg = config_for(&store, &g_q);
 * ============================================================================= */
#pragma once

#include "physics/block3d_store.h"
#include "systems/chunkstore.h"

/* The streamer's store of 'cs' (open, and kept so until the streamer is freed). */
Block3Store block3_chunkstore(ChunkStore *cs);
