/* =============================================================================
 * systems/describe3d_blocks.c: the descriptions (core/describe.h) of the
 * block grid's header and of a block kind
 *
 * A block grid (physics/block3d.h) is one block of millions of cells. Its
 * description covers only the HEADER at the block's start, Block3Grid: the
 * config, the counts, the clock, and 'hash', the hash of every loaded cell,
 * kept up to date on every edit. So a dump or a fingerprint of a World that
 * holds a grid's header shows in one number whether the cells differ, and
 * the cells themselves are never dumped (a column's blob, physics/
 * block3d_blob.h, is the way to look at those). The arrays' offsets and the
 * free-slot hint are DESC_CACHE (made again from the config), the config
 * and a kind table DESC_SETUP where a game holds them.
 *
 * The grid's block is usually beside the World, not in it (it is megabytes,
 * and a World is copied for snapshots): a game then dumps the header with
 * desc_block3_grid itself, and hashes block3_hash() into its fingerprint.
 *
 * Ownership: static const tables, made at compile time.
 * ============================================================================= */

#include "systems/describe3d.h"

#include <stddef.h>
#include "physics/block3d.h"
#include "physics/block3d_kinds.h"

static const DescField BLOCK3_CONFIG_FIELDS[] = {
    DESC_FIELD(Block3Config, y_min),
    DESC_FIELD(Block3Config, sections),
    DESC_FIELD(Block3Config, columns),
    DESC_FIELD(Block3Config, pages),
    DESC_FIELD(Block3Config, below),
    DESC_FIELD(Block3Config, above),
    DESC_FIELD(Block3Config, unloaded),
    DESC_SKIP(Block3Config, reserved, "always 0"),
};
const DescType desc_block3_config = DESC_TYPE(Block3Config, BLOCK3_CONFIG_FIELDS);

static const DescField BLOCK3_GRID_FIELDS[] = {
    DESC_FIELD(Block3Grid, magic),
    DESC_FIELD_F(Block3Grid, table_size, DESC_CACHE),
    DESC_FIELD_F(Block3Grid, bytes, DESC_CACHE),
    DESC_STRUCT_F(Block3Grid, cfg, Block3Config, &desc_block3_config, DESC_SETUP),
    DESC_FIELD_F(Block3Grid, at_columns, DESC_CACHE),
    DESC_FIELD_F(Block3Grid, at_sections, DESC_CACHE),
    DESC_FIELD_F(Block3Grid, at_table, DESC_CACHE),
    DESC_FIELD_F(Block3Grid, at_free, DESC_CACHE),
    DESC_FIELD_F(Block3Grid, at_pages, DESC_CACHE),
    DESC_FIELD(Block3Grid, hash),
    DESC_FIELD(Block3Grid, epoch),
    DESC_FIELD(Block3Grid, columns_live),
    DESC_FIELD(Block3Grid, pages_free),
    DESC_FIELD_F(Block3Grid, column_hint, DESC_CACHE),
    DESC_FIELD(Block3Grid, edits),
    DESC_FIELD(Block3Grid, repacks),
    DESC_FIELD(Block3Grid, refused_cells),
    DESC_FIELD(Block3Grid, refused_columns),
    DESC_FIELD(Block3Grid, pinned_writes),
    DESC_SKIP(Block3Grid, reserved, "always 0"),
};
const DescType desc_block3_grid = DESC_TYPE(Block3Grid, BLOCK3_GRID_FIELDS);

static const DescField BLOCK3_FACE_LOOK_FIELDS[] = {
    DESC_STRUCT(Block3FaceLook, colour, Color, &desc_color),
    DESC_STRUCT(Block3FaceLook, second, Color, &desc_color),
    DESC_FIELD(Block3FaceLook, pattern),
    DESC_FIELD(Block3FaceLook, glow),
    DESC_FIELD(Block3FaceLook, edge_width),
    DESC_FIELD(Block3FaceLook, edge_light),
};
const DescType desc_block3_face_look = DESC_TYPE(Block3FaceLook, BLOCK3_FACE_LOOK_FIELDS);

static const DescField BLOCK3_LOOK_FIELDS[] = {
    DESC_STRUCT(Block3Look, colour, Color, &desc_color),
    DESC_STRUCT(Block3Look, second, Color, &desc_color),
    DESC_FIELD(Block3Look, pattern),
    DESC_FIELD(Block3Look, glow),
    DESC_FIELD(Block3Look, edge_width),
    DESC_FIELD(Block3Look, edge_light),
    DESC_STRUCT(Block3Look, top, Block3FaceLook, &desc_block3_face_look),
    DESC_STRUCT(Block3Look, side, Block3FaceLook, &desc_block3_face_look),
    DESC_STRUCT(Block3Look, bottom, Block3FaceLook, &desc_block3_face_look),
    DESC_ARRAY(Block3Look, picture),
};
const DescType desc_block3_look = DESC_TYPE(Block3Look, BLOCK3_LOOK_FIELDS);

static const char *const BLOCK3_FLAG_NAMES[] = { "BLOCK3_SOLID", "BLOCK3_LIQUID", "BLOCK3_REPLACEABLE" };
static const DescNames BLOCK3_FLAGS_NAMED = DESC_NAMES(BLOCK3_FLAG_NAMES);

static const DescField BLOCK3_KIND_FIELDS[] = {
    DESC_TEXT(Block3Kind, name),
    DESC_FLAGS(Block3Kind, flags, &BLOCK3_FLAGS_NAMED),
    DESC_FIELD(Block3Kind, sight),
    DESC_FIELD(Block3Kind, light),
    DESC_FIELD(Block3Kind, dims),
    DESC_FIELD(Block3Kind, state_use),
    DESC_STRUCT(Block3Kind, look, Block3Look, &desc_block3_look),
    DESC_FIELD(Block3Kind, hardness),
    DESC_FIELD(Block3Kind, drop),
    DESC_FIELD(Block3Kind, drop_count),
    DESC_FIELD(Block3Kind, tags),
};
const DescType desc_block3_kind = DESC_TYPE(Block3Kind, BLOCK3_KIND_FIELDS);
