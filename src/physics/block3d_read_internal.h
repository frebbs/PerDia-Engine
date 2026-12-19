/* =============================================================================
 * physics/block3d_read_internal.h: a quick reader of a block grid's cells for
 *                                  the ray walk and the box sweep
 *
 * Not for games: block3_get (physics/block3d.h) answers the same question
 * for one cell, but each call looks its column up in the grid's position
 * table. A ray or a sweep reads thousands of cells in a few columns, so this
 * reader keeps the last few columns it found (a tiny cache of four) and
 * reads a section's cell straight from it: a column is looked up once per
 * column the walk enters, not once per cell.
 *
 * The answers are block3_get's exactly: below the height the config's
 * 'below', above it 'above', in a column not loaded (or past the range of
 * Sint32 cells) 'unloaded'.
 *
 * Coordinates are Sint64 so a walk may step one cell past the Sint32 range
 * and read 'unloaded' there instead of wrapping round.
 *
 * Ownership: a B3Reader is a local of one call (a ray, a sweep); it borrows
 * the grid for that call and keeps nothing after.
 * ============================================================================= */
#pragma once

#include "physics/block3d_internal.h"
#include "physics/block3d_kinds.h"

enum { B3_READER_WAYS = 4 };   /* columns remembered: a box near a corner touches four */

typedef struct B3Reader {
    const Block3Grid *g;
    Sint32 cx[B3_READER_WAYS], cz[B3_READER_WAYS];
    Sint32 slot[B3_READER_WAYS];   /* -1: that column is not loaded */
    Uint32 used;                   /* entries filled, up to B3_READER_WAYS */
    Uint32 next;                   /* the entry the next new column replaces (round robin) */
    Uint32 finds;                  /* block3_find calls made (for the tests' and the readouts' counts) */
} B3Reader;

static inline void b3r_begin(B3Reader *r, const Block3Grid *g)
{
    r->g = g;
    r->used = 0;
    r->next = 0;
    r->finds = 0;
}

/* The slot of column (cx, cz), -1 when not loaded: from the cache, or found
 * and remembered. */
static inline Sint32 b3r_slot(B3Reader *r, Sint32 cx, Sint32 cz)
{
    for (Uint32 i = 0; i < r->used; i++) {
        if (r->cx[i] == cx && r->cz[i] == cz) return r->slot[i];
    }
    const Uint32 e = r->used < B3_READER_WAYS ? r->used++ : r->next;
    r->next = (e + 1u) % B3_READER_WAYS;
    r->cx[e] = cx;
    r->cz[e] = cz;
    r->slot[e] = block3_find(r->g, cx, cz);
    r->finds++;
    return r->slot[e];
}

/* The cell at (x, y, z), as block3_get gives it. */
static inline Block3Cell b3r_get(B3Reader *r, Sint64 x, Sint64 y, Sint64 z)
{
    const Block3Grid *g = r->g;
    const Sint64 ry = y - g->cfg.y_min;
    if (ry < 0) return g->cfg.below;
    if (ry >= (Sint64)g->cfg.sections * BLOCK3_EDGE) return g->cfg.above;
    if (x < SDL_MIN_SINT32 || x > SDL_MAX_SINT32 || z < SDL_MIN_SINT32 || z > SDL_MAX_SINT32) return g->cfg.unloaded;
    const Sint32 slot = b3r_slot(r, block3_floor16((Sint32)x), block3_floor16((Sint32)z));
    if (slot < 0) return g->cfg.unloaded;
    const Block3Section *s = b3_csection_at(g, (Uint32)slot, (Uint32)(ry >> 4));
    if (s->bits == 0) return s->palette[0];   /* a section of one value: no pages to read */
    return b3_get(g, s, block3_index(block3_mod16((Sint32)x), (Uint32)ry & 15u, block3_mod16((Sint32)z)));
}

/* The flags of a cell's kind (BLOCK3_SOLID ...), a kind past the table's
 * end read as block3_kind's UNKNOWN kind. Inline: the walks ask it per cell. */
static inline Uint32 b3r_flags(const Block3Kind *kinds, Uint32 count, Block3Cell c)
{
    const Uint32 k = block3_kind_of(c);
    return k < count ? kinds[k].flags : block3_kind(kinds, count, c)->flags;
}
