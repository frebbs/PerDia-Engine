/* =============================================================================
 * systems/describe3d_blocklight.c: the descriptions (core/describe.h) of a
 * block light's header and config (physics/blocklight3d.h)
 *
 * A block light is one block of megabytes: a byte of light a cell, the two
 * queues, the column heights. Its description covers only the HEADER at the
 * block's start, BlockLight3: the config, the clock, the queues' heads and
 * counts and the counters, and 'hash', the light of every lit cell summed by
 * place and kept up to date on every write. So a dump or a fingerprint of a
 * World that holds a light's header shows in one number whether the light
 * differs, and the bytes themselves are never dumped. The arrays' offsets
 * and the block's size are DESC_CACHE (made again from the config), the
 * config DESC_SETUP.
 *
 * As with the grid's block (systems/describe3d_blocks.c), the light's block
 * usually lives beside the World, not in it: a game then dumps the header
 * with desc_blocklight3 itself, and hashes blocklight3_hash() into its
 * fingerprint.
 *
 * Ownership: static const tables, made at compile time.
 * ============================================================================= */

#include "systems/describe3d.h"

#include <stddef.h>
#include "physics/blocklight3d.h"

static const DescField BLOCKLIGHT3_CONFIG_FIELDS[] = {
    DESC_FIELD(BlockLight3Config, columns),
    DESC_FIELD(BlockLight3Config, sections),
    DESC_FIELD(BlockLight3Config, y_min),
    DESC_FIELD(BlockLight3Config, kinds),
    DESC_FIELD(BlockLight3Config, pages),
    DESC_FIELD(BlockLight3Config, reserve),
    DESC_FIELD(BlockLight3Config, queue),
    DESC_FIELD(BlockLight3Config, budget),
    DESC_FIELD(BlockLight3Config, delay),
    DESC_SKIP(BlockLight3Config, reserved, "always 0"),
};
const DescType desc_blocklight3_config = DESC_TYPE(BlockLight3Config, BLOCKLIGHT3_CONFIG_FIELDS);

static const DescField BLOCKLIGHT3_FIELDS[] = {
    DESC_FIELD(BlockLight3, magic),
    DESC_SKIP(BlockLight3, reserved0, "always 0"),
    DESC_FIELD_F(BlockLight3, bytes, DESC_CACHE),
    DESC_STRUCT_F(BlockLight3, cfg, BlockLight3Config, &desc_blocklight3_config, DESC_SETUP),
    DESC_FIELD_F(BlockLight3, at_info, DESC_CACHE),
    DESC_FIELD_F(BlockLight3, at_columns, DESC_CACHE),
    DESC_FIELD_F(BlockLight3, at_sections, DESC_CACHE),
    DESC_FIELD_F(BlockLight3, at_free, DESC_CACHE),
    DESC_FIELD_F(BlockLight3, at_pages, DESC_CACHE),
    DESC_FIELD_F(BlockLight3, at_raise, DESC_CACHE),
    DESC_FIELD_F(BlockLight3, at_drop, DESC_CACHE),
    DESC_FIELD_F(BlockLight3, at_drop_value, DESC_CACHE),
    DESC_FIELD(BlockLight3, hash),
    DESC_FIELD(BlockLight3, steps),
    DESC_FIELD(BlockLight3, tick),
    DESC_FIELD(BlockLight3, pages_free),
    DESC_FIELD(BlockLight3, raise_head),
    DESC_FIELD(BlockLight3, raise_count),
    DESC_FIELD(BlockLight3, drop_head),
    DESC_FIELD(BlockLight3, drop_count),
    DESC_FIELD(BlockLight3, raise_peak),
    DESC_FIELD(BlockLight3, drop_peak),
    DESC_FIELD(BlockLight3, columns_lit),
    DESC_FIELD(BlockLight3, columns_waiting),
    DESC_FIELD(BlockLight3, joins_waiting),
    DESC_FIELD(BlockLight3, join_from),
    DESC_FIELD(BlockLight3, collapse_at),
    DESC_FIELD(BlockLight3, overflowing),
    DESC_FIELD(BlockLight3, last_steps),
    DESC_FIELD(BlockLight3, last_dropped),
    DESC_FIELD(BlockLight3, last_raised),
    DESC_FIELD(BlockLight3, edits),
    DESC_FIELD(BlockLight3, overflows),
    DESC_FIELD(BlockLight3, refused_columns),
    DESC_FIELD(BlockLight3, starved),
    DESC_FIELD(BlockLight3, inline_columns),
    DESC_FIELD(BlockLight3, job_columns),
    DESC_FIELD(BlockLight3, starving),
};
const DescType desc_blocklight3 = DESC_TYPE(BlockLight3, BLOCKLIGHT3_FIELDS);
