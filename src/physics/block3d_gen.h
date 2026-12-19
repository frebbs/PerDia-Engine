/* =============================================================================
 * physics/block3d_gen.h: the hook by which a game's generator fills a block
 *                        grid's column, and a plain one of the engine's
 *
 * A world made from a seed is a PURE FUNCTION of the seed and the position:
 * column (cx, cz) of seed S is always the same cells, on any machine, made in
 * any order, on any thread. So a GENERATOR is just a function that fills a
 * Block3Draft (physics/block3d.h: a column as plain cells), given its
 * parameters and the seed:
 *
 *     void my_land(const void *params, Uint64 seed, Block3Draft *d);
 *
 * d->cx, d->cz, d->y_min and d->sections say which column and how tall
 * (block3_draft_begin set them, and every cell to air). The generator reads
 * nothing else: no clock, no global, no grid (a column must not depend on
 * which others happen to be loaded), and writes nothing but the draft. Then
 * it can run on a job (core/jobs.h), several at once, while the main thread
 * plays on. The world without an edge (B3) does, for each column it wants:
 *
 *     on a job:   block3_draft_begin(draft, &cfg, cx, cz);
 *                 gen(params, seed, draft);
 *                 n = block3_draft_pack(draft, false, blob, cap);   (block3d_blob.h)
 *     then main:  block3_column_load(grid, blob, n);
 *
 * one draft (512 KB) and one blob buffer (BLOCK3_BLOB_MAX) a worker. A column
 * the player changed is loaded from its saved blob instead, through the same
 * block3_column_load.
 *
 * THE PLAIN GENERATOR, block3_generate_layers: rolling land of a few layers,
 * for tests, labs and a first look. Its parameters are a Block3Layers: the
 * mean height, how far hills rise and fall and how wide they are (the
 * engine's 3D noise, core/noise3d.h, read on the plane y = 0), a top cell
 * (grass), a few cells of 'under' (dirt), 'deep' below (stone) with rare
 * 'speck' cells in it (ore), and 'water' filling the air up to water_y.
 *
 * Ownership: a generator owns nothing; the draft and the parameters are the
 * caller's.
 *
 * Example (from labs/game/lab_blocks.c):
 *     block3_draft_begin(&g_draft, &cfg, cx, cz);
 *     block3_generate_layers(&LAYERS, seed, &g_draft);
 *     block3_column_load_draft(grid(s), &g_draft, false);
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>
#include "physics/block3d.h"

/* A game's generator (see above). */
typedef void (*Block3GenerateFn)(const void *params, Uint64 seed, Block3Draft *d);

/* The plain generator's parameters. */
typedef struct Block3Layers {
    Block3Cell top;          /* the top cell of the land (grass) */
    Block3Cell under;        /* the cells under it (dirt) */
    Block3Cell deep;         /* everything below those (stone) */
    Block3Cell speck;        /* rare cells in 'deep' (ore); 0: none */
    Block3Cell water;        /* fills air at or below water_y; 0: none */
    Uint16     reserved;
    Sint32     ground_y;     /* the land's mean top, a cell's y */
    Sint32     water_y;      /* the water's top cell */
    Uint32     under_depth;  /* cells of 'under' below the top */
    float      hills;        /* metres the land rises and falls from ground_y */
    float      hill_size;    /* metres across a hill; 0: flat */
    float      speck_chance; /* the share of 'deep' cells that are 'speck', 0..1 */
} Block3Layers;

/* The top cell's y of the plain land at cell column (x, z). */
Sint32 block3_layers_top(const Block3Layers *p, Uint64 seed, Sint32 x, Sint32 z);

/* The plain generator (a Block3GenerateFn: 'params' is a Block3Layers). */
void block3_generate_layers(const void *params, Uint64 seed, Block3Draft *d);
