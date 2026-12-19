/* =============================================================================
 * systems/describe3d_stream.c: the descriptions (core/describe.h) of a block
 * world's streamer's World state (physics/block3d_stream.h)
 *
 * What a streamer decides that the World depends on is in Block3StreamState:
 * the points the rings follow, the tick, how many requests wait, and the
 * counts that follow from them (loaded, unloaded, evicted, saved ...). It is
 * plain data in the Block3Stream, beside the grid, not in a World (both are
 * megabytes of machinery round a few hundred bytes of state): a game dumps
 * it with desc_block3_stream_state and folds its counts into its
 * fingerprint beside block3_hash. The requests themselves (each column's
 * tick), the save marks and the works are not described: the requests are
 * summed up in request_count and the grid's hash, and the works are
 * machinery, different on every run by design.
 *
 * Ownership: static const tables, made at compile time.
 * ============================================================================= */

#include "systems/describe3d.h"

#include <stddef.h>
#include "physics/block3d_stream.h"

static const DescField BLOCK3_STREAM_POINT_FIELDS[] = {
    DESC_FIELD(Block3StreamPoint, x),
    DESC_FIELD(Block3StreamPoint, z),
    DESC_FIELD(Block3StreamPoint, ahead_x),
    DESC_FIELD(Block3StreamPoint, ahead_z),
    DESC_FIELD(Block3StreamPoint, radius),
    DESC_FIELD(Block3StreamPoint, keep),
    DESC_FIELD(Block3StreamPoint, must),
    DESC_FIELD(Block3StreamPoint, live),
};
const DescType desc_block3_stream_point = DESC_TYPE(Block3StreamPoint, BLOCK3_STREAM_POINT_FIELDS);

static const DescField BLOCK3_STREAM_STATE_FIELDS[] = {
    DESC_STRUCTS(Block3StreamState, points, Block3StreamPoint, &desc_block3_stream_point),
    DESC_FIELD(Block3StreamState, tick),
    DESC_FIELD(Block3StreamState, request_count),
    DESC_FIELD(Block3StreamState, loaded),
    DESC_FIELD(Block3StreamState, unloaded),
    DESC_FIELD(Block3StreamState, evicted),
    DESC_FIELD(Block3StreamState, refused),
    DESC_FIELD(Block3StreamState, requests_full),
    DESC_FIELD(Block3StreamState, saved),
    DESC_FIELD(Block3StreamState, pinned_unloads),
    DESC_FIELD(Block3StreamState, damaged),
    DESC_FIELD(Block3StreamState, settled),
    DESC_FIELD(Block3StreamState, save_left),
};
const DescType desc_block3_stream_state = DESC_TYPE(Block3StreamState, BLOCK3_STREAM_STATE_FIELDS);
