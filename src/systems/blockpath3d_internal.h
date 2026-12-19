/* =============================================================================
 * systems/blockpath3d_internal.h: what the block paths' two files share
 *                                 (not for a game)
 *
 * systems/blockpath3d.c holds the rules (what a body can stand in, the
 * moves), the pool (requests, the round-robin, the mending) and reading a
 * path; systems/blockpath3d_search.c holds the A* search itself. This header
 * declares the few things they share. Nothing here keeps a pointer.
 * ============================================================================= */
#pragma once

#include "systems/blockpath3d.h"

/* A step as one byte: the direction in the low 3 bits, the climb (+) or the
 * drop (-) plus 16 in the top 5. */
static inline Uint8 blockpath3_step_code(int dir, int dy)
{
    return (Uint8)((dir & 7) | ((dy + 16) << 3));
}

/* The cell a step leads to from 'c'. */
static inline Block3Pos blockpath3_step_apply(Block3Pos c, Uint8 code)
{
    static const int DX[BLOCKPATH3_DIRS] = { 1, 1, 0, -1, -1, -1, 0, 1 };
    static const int DZ[BLOCKPATH3_DIRS] = { 0, 1, 1, 1, 0, -1, -1, -1 };
    const int dir = code & 7, dy = (int)(code >> 3) - 16;
    return (Block3Pos){ c.x + DX[dir], c.y + dy, c.z + DZ[dir] };
}

/* The combined hash of the columns cx0 .. cx0 + w - 1, cz0 .. cz0 + d - 1:
 * each loaded column's Block3Column.hash, each missing one a mark of its
 * own, mixed in a fixed order. Any edit, load or unload there changes it. */
Uint64 blockpath3_box_hash(const Block3Grid *g, Sint32 cx0, Sint32 cz0, int w, int d);

/* The watch box of the cells lo .. hi grown by one cell (what a move reads
 * beside them), as columns: into the four outs. The box is at most 8 x 8
 * columns for any search's cells (BLOCKPATH3_MAX_REACH). */
void blockpath3_box_of(Block3Pos lo, Block3Pos hi, Sint32 *cx0, Sint32 *cz0, Uint8 *w, Uint8 *d);

/* Checks every move of 'path' against the grid now; the number of cells
 * that still hold (count when all do: then nothing is changed). */
int blockpath3_check_moves(const Block3Frame *f, const BlockPath3 *path);

/* Searches slot p->search.slot's request, taking at most 'allowance' cells
 * out of its queue; when it ends (found, no way, a cap) the slot gets its
 * answer and p->search.slot becomes -1. Returns the cells taken. */
int blockpath3_search_run(BlockPaths3 *p, const Block3Frame *f, int allowance);

/* Begins the search of slot 'slot''s request (its start standable). */
void blockpath3_search_begin(BlockPaths3 *p, const Block3Frame *f, int slot);
