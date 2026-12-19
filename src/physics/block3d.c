/* =============================================================================
 * physics/block3d.c: the block grid's columns, cells, dirty record and hash
 *
 * The block's layout and the rules are in block3d.h; a section's packing is
 * in block3d_section.c, the region calls in block3d_region.c, the blob in
 * block3d_blob.c.
 *
 * THE TABLE: column positions are found through an open-addressing table of
 * table_size places (a power of two, at least twice the column slots, so it
 * is never more than half full). Each place holds a column slot + 1, or 0
 * when empty. A position's HOME place is a mix of (cx, cz); a lookup walks
 * from home to the next empty place ("linear probing"). Taking an entry out
 * moves the entries after it back into the gap where their home allows
 * ("backward shift"), so no "deleted" markers pile up and a lookup stays
 * short however many columns come and go.
 *
 * Ownership: everything is in the caller's block; nothing is allocated.
 * ============================================================================= */

#include "physics/block3d_internal.h"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_stdinc.h>

/* No padding anywhere in what is stored (block3d.h: the same bytes). */
_Static_assert(sizeof(Block3Config) == 24, "Block3Config has padding");
_Static_assert(sizeof(Block3Section) == 152, "Block3Section has padding");
_Static_assert(sizeof(Block3Column) == 40, "Block3Column has padding");
_Static_assert(sizeof(Block3Grid) == 128, "Block3Grid has padding");

Block3Config block3_config(Sint32 y_min, Uint32 sections, Uint32 columns, Uint32 pages)
{
    Block3Config c;
    SDL_zero(c);
    c.y_min = y_min;
    c.sections = sections;
    c.columns = columns;
    c.pages = pages;
    return c;
}

size_t block3_bytes(const Block3Config *cfg)
{
    return BLOCK3_BYTES(cfg->columns, cfg->sections, cfg->pages);
}

bool block3_init(Block3Grid *g, size_t bytes, const Block3Config *cfg)
{
    const Sint64 top = (Sint64)cfg->y_min + (Sint64)cfg->sections * BLOCK3_EDGE - 1;
    if (cfg->sections < 1 || cfg->sections > BLOCK3_MAX_SECTIONS || cfg->columns < 1 || cfg->columns > BLOCK3_MAX_COLUMNS ||
        cfg->pages > BLOCK3_MAX_PAGES || top > SDL_MAX_SINT32) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "block3_init: a config out of range (%u sections, %u columns, %u pages)",
                     (unsigned)cfg->sections, (unsigned)cfg->columns, (unsigned)cfg->pages);
        return false;
    }
    if (bytes < block3_bytes(cfg) || ((size_t)g & 7u) != 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "block3_init: the block is too small or not aligned (%zu of %zu bytes)", bytes,
                     block3_bytes(cfg));
        return false;
    }
    const size_t total = block3_bytes(cfg);
    SDL_memset(g, 0, total);   /* every byte known: two grids made alike are alike byte for byte */
    g->magic = BLOCK3_MAGIC;
    g->table_size = BLOCK3_TABLE_SIZE(cfg->columns);
    g->bytes = total;
    g->cfg = *cfg;
    g->at_columns = BLOCK3_ROUND8_(sizeof(Block3Grid));
    g->at_sections = g->at_columns + BLOCK3_ROUND8_(sizeof(Block3Column) * cfg->columns);
    g->at_table = g->at_sections + BLOCK3_ROUND8_(sizeof(Block3Section) * (size_t)cfg->columns * cfg->sections);
    g->at_free = g->at_table + BLOCK3_ROUND8_(sizeof(Uint32) * g->table_size);
    g->at_pages = g->at_free + BLOCK3_ROUND8_(sizeof(Uint32) * cfg->pages);
    g->epoch = 1;
    g->pages_free = cfg->pages;
    Uint32 *free_pages = b3_free(g);
    for (Uint32 k = 0; k < cfg->pages; k++) free_pages[k] = cfg->pages - 1u - k;   /* page 0 on top: handed out first */
    return true;
}

/* ---- The table ------------------------------------------------------------------- */

static Uint32 home_of(const Block3Grid *g, Sint32 cx, Sint32 cz)
{
    return (Uint32)b3_mix(((Uint64)(Uint32)cx << 32) | (Uint64)(Uint32)cz) & (g->table_size - 1u);
}

Sint32 block3_find(const Block3Grid *g, Sint32 cx, Sint32 cz)
{
    const Uint32 *t = b3_ctable(g);
    const Block3Column *cols = b3_ccolumns(g);
    const Uint32 mask = g->table_size - 1u;
    for (Uint32 h = home_of(g, cx, cz);; h = (h + 1u) & mask) {
        const Uint32 e = t[h];
        if (e == 0) return -1;
        const Block3Column *c = &cols[e - 1u];
        if (c->cx == cx && c->cz == cz) return (Sint32)(e - 1u);
    }
}

static void table_insert(Block3Grid *g, Uint32 slot)
{
    const Block3Column *c = &b3_columns(g)[slot];
    Uint32 *t = b3_table(g);
    const Uint32 mask = g->table_size - 1u;
    Uint32 h = home_of(g, c->cx, c->cz);
    while (t[h] != 0) h = (h + 1u) & mask;
    t[h] = slot + 1u;
}

static void table_remove(Block3Grid *g, Uint32 slot)
{
    const Block3Column *cols = b3_columns(g);
    Uint32 *t = b3_table(g);
    const Uint32 mask = g->table_size - 1u;
    Uint32 i = home_of(g, cols[slot].cx, cols[slot].cz);
    while (t[i] != slot + 1u) i = (i + 1u) & mask;
    /* Backward shift: an entry after the gap moves into it unless its home
     * lies (cyclically) after the gap and at or before where it stands. */
    for (Uint32 j = (i + 1u) & mask; t[j] != 0; j = (j + 1u) & mask) {
        const Block3Column *c = &cols[t[j] - 1u];
        const Uint32 k = home_of(g, c->cx, c->cz);
        const bool stays = (i <= j) ? (i < k && k <= j) : (i < k || k <= j);
        if (stays) continue;
        t[i] = t[j];
        i = j;
    }
    t[i] = 0;
}

/* ---- Columns ----------------------------------------------------------------------- */

const Block3Column *block3_column(const Block3Grid *g, Uint32 slot)
{
    if (slot >= g->cfg.columns) return NULL;
    const Block3Column *c = &b3_ccolumns(g)[slot];
    return c->live ? c : NULL;
}

const Block3Section *block3_section(const Block3Grid *g, Uint32 slot, Uint32 sy)
{
    if (block3_column(g, slot) == NULL || sy >= g->cfg.sections) return NULL;
    return b3_csection_at(g, slot, sy);
}

/* Stamps 'near_version' on every section of a live column (it gained or lost a neighbour). */
static void stamp_whole(Block3Grid *g, Sint32 cx, Sint32 cz)
{
    const Sint32 slot = block3_find(g, cx, cz);
    if (slot < 0) return;
    for (Uint32 sy = 0; sy < g->cfg.sections; sy++) b3_section_at(g, (Uint32)slot, sy)->near_version = g->epoch;
    b3_columns(g)[slot].version = g->epoch;
}

static void stamp_neighbour_columns(Block3Grid *g, Sint32 cx, Sint32 cz)
{
    for (Sint32 dz = -1; dz <= 1; dz++)
        for (Sint32 dx = -1; dx <= 1; dx++)
            if (dx != 0 || dz != 0) stamp_whole(g, cx + dx, cz + dz);
}

Sint32 b3_column_take(Block3Grid *g, Sint32 cx, Sint32 cz)
{
    Block3Column *cols = b3_columns(g);
    Uint32 slot = g->column_hint;
    while (slot < g->cfg.columns && cols[slot].live) slot++;
    if (slot >= g->cfg.columns) return -1;
    g->column_hint = slot + 1u;
    Block3Column *c = &cols[slot];
    SDL_zerop(c);
    c->live = 1;
    c->cx = cx;
    c->cz = cz;
    c->version = g->epoch;
    for (Uint32 sy = 0; sy < g->cfg.sections; sy++) {
        Block3Section *s = b3_section_at(g, slot, sy);
        SDL_zerop(s);
        s->used = 1;
        s->count[0] = BLOCK3_SECTION_CELLS;
        s->version = g->epoch;
    }
    table_insert(g, slot);
    g->columns_live++;
    g->hash += b3_column_share(cx, cz, 0);
    return (Sint32)slot;
}

void b3_column_drop(Block3Grid *g, Uint32 slot, bool stamp)
{
    Block3Column *c = &b3_columns(g)[slot];
    for (Uint32 sy = 0; sy < g->cfg.sections; sy++) {
        Block3Section *s = b3_section_at(g, slot, sy);
        b3_release(g, s);
        SDL_zerop(s);
    }
    table_remove(g, slot);
    g->hash -= b3_column_share(c->cx, c->cz, c->hash);
    const Sint32 cx = c->cx, cz = c->cz;
    SDL_zerop(c);
    g->columns_live--;
    if (slot < g->column_hint) g->column_hint = slot;
    if (stamp) stamp_neighbour_columns(g, cx, cz);
}

void b3_column_loaded(Block3Grid *g, Uint32 slot, bool edited)
{
    Block3Column *c = &b3_columns(g)[slot];
    Uint64 h = 0;
    for (Uint32 sy = 0; sy < g->cfg.sections; sy++) {
        Block3Section *s = b3_section_at(g, slot, sy);
        h += b3_section_share(sy, s->hash);
        s->version = g->epoch;
    }
    g->hash += b3_column_share(c->cx, c->cz, h) - b3_column_share(c->cx, c->cz, c->hash);
    c->hash = h;
    c->version = g->epoch;
    c->flags = edited ? BLOCK3_EDITED : 0u;
    stamp_neighbour_columns(g, c->cx, c->cz);
}

bool block3_column_unload(Block3Grid *g, Sint32 cx, Sint32 cz)
{
    const Sint32 slot = block3_find(g, cx, cz);
    if (slot < 0 || b3_columns(g)[slot].pins > 0) return false;
    b3_column_drop(g, (Uint32)slot, true);
    return true;
}

void block3_pin(Block3Grid *g, Uint32 slot)
{
    if (block3_column(g, slot) != NULL) b3_columns(g)[slot].pins++;
}

void block3_unpin(Block3Grid *g, Uint32 slot)
{
    if (block3_column(g, slot) != NULL && b3_columns(g)[slot].pins > 0) b3_columns(g)[slot].pins--;
}

/* ---- Change bookkeeping --------------------------------------------------------------- */

void b3_section_changed(Block3Grid *g, Uint32 slot, Uint32 sy, Uint64 before, bool edit)
{
    Block3Column *c = &b3_columns(g)[slot];
    Block3Section *s = b3_section_at(g, slot, sy);
    const Uint64 col_before = c->hash;
    c->hash += b3_section_share(sy, s->hash) - b3_section_share(sy, before);
    g->hash += b3_column_share(c->cx, c->cz, c->hash) - b3_column_share(c->cx, c->cz, col_before);
    s->version = g->epoch;
    c->version = g->epoch;
    if (edit) {
        c->edit_version = g->epoch;
        c->flags |= BLOCK3_EDITED;
        if (c->pins > 0) g->pinned_writes++;
    }
}

/* Stamps the sections at offsets dx, dy, dz (each within its range, not all
 * 0) from section sy of column (cx, cz): their near_version. */
static void stamp_offsets(Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 sy, const Sint32 lo[3], const Sint32 hi[3])
{
    for (Sint32 dz = lo[2]; dz <= hi[2]; dz++) {
        for (Sint32 dx = lo[0]; dx <= hi[0]; dx++) {
            const Sint32 slot = block3_find(g, cx + dx, cz + dz);
            if (slot < 0) continue;
            bool any = false;
            for (Sint32 dy = lo[1]; dy <= hi[1]; dy++) {
                const Sint64 ny = (Sint64)sy + dy;
                if ((dx == 0 && dy == 0 && dz == 0) || ny < 0 || ny >= (Sint64)g->cfg.sections) continue;
                b3_section_at(g, (Uint32)slot, (Uint32)ny)->near_version = g->epoch;
                any = true;
            }
            if (any) b3_columns(g)[slot].version = g->epoch;
        }
    }
}

void b3_stamp_round(Block3Grid *g, Uint32 slot, Uint32 sy)
{
    const Block3Column *c = &b3_columns(g)[slot];
    const Sint32 lo[3] = { -1, -1, -1 }, hi[3] = { 1, 1, 1 };
    stamp_offsets(g, c->cx, c->cz, sy, lo, hi);
}

/* Stamps the sections a cell at (lx, ly, lz) of a section borders: those
 * whose one-cell border it is in. */
static void stamp_cell(Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 sy, Uint32 lx, Uint32 ly, Uint32 lz)
{
    const Sint32 lo[3] = { lx == 0 ? -1 : 0, ly == 0 ? -1 : 0, lz == 0 ? -1 : 0 };
    const Sint32 hi[3] = { lx == 15 ? 1 : 0, ly == 15 ? 1 : 0, lz == 15 ? 1 : 0 };
    if (lo[0] == 0 && lo[1] == 0 && lo[2] == 0 && hi[0] == 0 && hi[1] == 0 && hi[2] == 0) return;   /* inside: nothing across */
    stamp_offsets(g, cx, cz, sy, lo, hi);
}

/* ---- Cells -------------------------------------------------------------------------- */

/* Where a cell is: its slot (-1: not loaded), section and index. 1: in the
 * grid; 0: below; 2: above; 3: in a column not loaded. */
typedef struct CellAt {
    Sint32 slot;
    Uint32 sy, i;
    Uint32 lx, ly, lz;
    Sint32 cx, cz;
} CellAt;

static int locate(const Block3Grid *g, Sint64 x, Sint64 y, Sint64 z, CellAt *at)
{
    const Sint64 ry = y - g->cfg.y_min;
    if (ry < 0) return 0;
    if (ry >= (Sint64)g->cfg.sections * BLOCK3_EDGE) return 2;
    if (x < SDL_MIN_SINT32 || x > SDL_MAX_SINT32 || z < SDL_MIN_SINT32 || z > SDL_MAX_SINT32) return 3;
    at->cx = block3_floor16((Sint32)x);
    at->cz = block3_floor16((Sint32)z);
    at->slot = block3_find(g, at->cx, at->cz);
    if (at->slot < 0) return 3;
    at->lx = block3_mod16((Sint32)x);
    at->lz = block3_mod16((Sint32)z);
    at->ly = (Uint32)ry & 15u;
    at->sy = (Uint32)(ry >> 4);
    at->i = block3_index(at->lx, at->ly, at->lz);
    return 1;
}

static Block3Cell get64(const Block3Grid *g, Sint64 x, Sint64 y, Sint64 z)
{
    CellAt at;
    switch (locate(g, x, y, z, &at)) {
    case 0: return g->cfg.below;
    case 2: return g->cfg.above;
    case 3: return g->cfg.unloaded;
    default: return b3_get(g, b3_csection_at(g, (Uint32)at.slot, at.sy), at.i);
    }
}

Block3Cell block3_get(const Block3Grid *g, Sint32 x, Sint32 y, Sint32 z)
{
    return get64(g, x, y, z);
}

bool block3_has(const Block3Grid *g, Sint32 x, Sint32 y, Sint32 z)
{
    CellAt at;
    return locate(g, x, y, z, &at) == 1;
}

bool block3_set(Block3Grid *g, Sint32 x, Sint32 y, Sint32 z, Block3Cell cell)
{
    CellAt at;
    if (locate(g, x, y, z, &at) != 1) return false;
    Block3Section *s = b3_section_at(g, (Uint32)at.slot, at.sy);
    const Uint64 before = s->hash;
    Block3Cell old;
    const int r = b3_set(g, s, at.i, cell, &old);
    if (r < 0) {
        g->refused_cells++;
        return false;
    }
    if (r == 0) return true;
    g->edits++;
    b3_section_changed(g, (Uint32)at.slot, at.sy, before, true);
    stamp_cell(g, at.cx, at.cz, at.sy, at.lx, at.ly, at.lz);
    return true;
}

void block3_neighbours(const Block3Grid *g, Sint32 x, Sint32 y, Sint32 z, Block3Cell out[6])
{
    out[0] = get64(g, (Sint64)x - 1, y, z);
    out[1] = get64(g, (Sint64)x + 1, y, z);
    out[2] = get64(g, x, (Sint64)y - 1, z);
    out[3] = get64(g, x, (Sint64)y + 1, z);
    out[4] = get64(g, x, y, (Sint64)z - 1);
    out[5] = get64(g, x, y, (Sint64)z + 1);
}

/* ---- The dirty record, the hash, the usage -------------------------------------------------- */

Uint32 block3_mark(Block3Grid *g)
{
    return g->epoch++;
}

bool block3_next_change(const Block3Grid *g, Uint32 since, Uint32 *cursor, Block3Change *out)
{
    const Uint32 per = g->cfg.sections;
    for (Uint32 at = *cursor; at < g->cfg.columns * per;) {
        const Uint32 slot = at / per, sy = at % per;
        const Block3Column *c = &b3_ccolumns(g)[slot];
        if (!c->live || c->version <= since) { at = (slot + 1u) * per; continue; }
        const Block3Section *s = b3_csection_at(g, slot, sy);
        at++;
        if (s->version <= since && s->near_version <= since) continue;
        out->slot = slot;
        out->cx = c->cx;
        out->cz = c->cz;
        out->sy = sy;
        out->cells = s->version > since;
        out->near = s->near_version > since;
        *cursor = at;
        return true;
    }
    *cursor = g->cfg.columns * per;
    return false;
}

Uint64 block3_hash(const Block3Grid *g)
{
    return g->hash;
}

Block3Usage block3_usage(const Block3Grid *g)
{
    Block3Usage u;
    SDL_zero(u);
    for (Uint32 slot = 0; slot < g->cfg.columns; slot++) {
        if (block3_column(g, slot) == NULL) continue;
        u.columns++;
        u.bytes += sizeof(Block3Column);
        for (Uint32 sy = 0; sy < g->cfg.sections; sy++) {
            const Block3Section *s = b3_csection_at(g, slot, sy);
            const int rung = s->bits == 0 ? 0 : s->bits == 1 ? 1 : s->bits == 2 ? 2 : s->bits == 4 ? 3 : s->bits == 8 ? 4 : 5;
            u.sections++;
            u.by_bits[rung]++;
            u.pages += block3_section_pages(s->bits);
            u.filled += s->filled;
            u.bytes += sizeof(Block3Section) + (Uint64)block3_section_pages(s->bits) * BLOCK3_PAGE_BYTES;
        }
    }
    return u;
}

/* ---- Drafts ----------------------------------------------------------------------------- */

void block3_draft_begin(Block3Draft *d, const Block3Config *cfg, Sint32 cx, Sint32 cz)
{
    d->cx = cx;
    d->cz = cz;
    d->y_min = cfg->y_min;
    d->sections = SDL_min(cfg->sections, (Uint32)BLOCK3_MAX_SECTIONS);
    SDL_memset(d->cell, 0, sizeof d->cell[0] * d->sections);
}

void block3_draft_set(Block3Draft *d, Uint32 lx, Sint32 y, Uint32 lz, Block3Cell cell)
{
    const Sint64 ry = (Sint64)y - d->y_min;
    if (lx > 15 || lz > 15 || ry < 0 || ry >= (Sint64)d->sections * BLOCK3_EDGE) return;
    d->cell[ry >> 4][block3_index(lx, (Uint32)ry & 15u, lz)] = cell;
}

Block3Cell block3_draft_get(const Block3Draft *d, Uint32 lx, Sint32 y, Uint32 lz)
{
    const Sint64 ry = (Sint64)y - d->y_min;
    if (lx > 15 || lz > 15 || ry < 0 || ry >= (Sint64)d->sections * BLOCK3_EDGE) return 0;
    return d->cell[ry >> 4][block3_index(lx, (Uint32)ry & 15u, lz)];
}

Block3Load block3_column_load_draft(Block3Grid *g, const Block3Draft *d, bool edited)
{
    if (d->y_min != g->cfg.y_min || d->sections != g->cfg.sections) return BLOCK3_WRONG_SHAPE;
    if (d->cx < BLOCK3_COLUMN_MIN || d->cx > BLOCK3_COLUMN_MAX || d->cz < BLOCK3_COLUMN_MIN || d->cz > BLOCK3_COLUMN_MAX) return BLOCK3_OUT_OF_RANGE;
    if (block3_find(g, d->cx, d->cz) >= 0) return BLOCK3_ALREADY_LOADED;
    const Sint32 slot = b3_column_take(g, d->cx, d->cz);
    if (slot < 0) {
        g->refused_columns++;
        return BLOCK3_NO_ROOM;
    }
    B3Encoded e;   /* about 9 KB, one section at a time */
    for (Uint32 sy = 0; sy < g->cfg.sections; sy++) {
        b3_encode(d->cell[sy], &e);
        Block3Section *s = b3_section_at(g, (Uint32)slot, sy);
        if (e.bits == 0) {
            b3_uniform(g, s, e.palette[0]);
        } else if (!b3_adopt(g, s, &e)) {
            b3_column_drop(g, (Uint32)slot, false);   /* every page it took goes back; no stamps */
            g->refused_columns++;
            return BLOCK3_NO_ROOM;
        }
    }
    b3_column_loaded(g, (Uint32)slot, edited);
    return BLOCK3_LOADED;
}

bool block3_column_read(const Block3Grid *g, Sint32 cx, Sint32 cz, Block3Draft *out)
{
    const Sint32 slot = block3_find(g, cx, cz);
    if (slot < 0) return false;
    block3_draft_begin(out, &g->cfg, cx, cz);
    for (Uint32 sy = 0; sy < g->cfg.sections; sy++) b3_read(g, b3_csection_at(g, (Uint32)slot, sy), out->cell[sy]);
    return true;
}
