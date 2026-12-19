/* =============================================================================
 * physics/block3d_region.c: the block grid's calls over many cells at once
 *
 * A whole section read or written, a box filled, copied out or copied in,
 * and a section with its border of one cell (block3_near_padded). Each works
 * a SECTION at a time, never a cell at a time through the table: the cells
 * a box covers in one section are unpacked once (4096 cells), changed, and
 * packed again once (b3_write: a canonical re-pack), and a section the box
 * covers whole becomes one value without being read at all.
 *
 * Ownership: works on the caller's grid; each call's scratch (a section's
 * cells, 8 KB, and an encoding, about 9 KB) is on its own stack.
 * ============================================================================= */

#include "physics/block3d_internal.h"

#include <SDL3/SDL_stdinc.h>

void block3_section_read(const Block3Grid *g, Uint32 slot, Uint32 sy, Block3Cell out[BLOCK3_SECTION_CELLS])
{
    const Block3Section *s = block3_section(g, slot, sy);
    if (s == NULL) {
        for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) out[i] = g->cfg.unloaded;
        return;
    }
    b3_read(g, s, out);
}

int block3_section_write(Block3Grid *g, Uint32 slot, Uint32 sy, const Block3Cell in[BLOCK3_SECTION_CELLS])
{
    if (block3_section(g, slot, sy) == NULL) return -1;
    Block3Section *s = b3_section_at(g, slot, sy);
    const Uint64 before = s->hash;
    const int r = b3_write(g, s, in);
    if (r < 0) {
        g->refused_cells += (Uint32)-r;
        return -1;
    }
    if (r > 0) {
        g->edits += (Uint32)r;
        b3_section_changed(g, slot, sy, before, true);
        b3_stamp_round(g, slot, sy);
    }
    return r;
}

/* ---- Boxes --------------------------------------------------------------------------- */

/* A box with lo <= hi on every axis, its y cut to the grid's height. False
 * when nothing of it is inside the height. */
static bool order_box(const Block3Grid *g, Block3Pos *lo, Block3Pos *hi)
{
    Block3Pos a = *lo, b = *hi;
    *lo = (Block3Pos){ SDL_min(a.x, b.x), SDL_min(a.y, b.y), SDL_min(a.z, b.z) };
    *hi = (Block3Pos){ SDL_max(a.x, b.x), SDL_max(a.y, b.y), SDL_max(a.z, b.z) };
    const Sint64 top = (Sint64)g->cfg.y_min + (Sint64)g->cfg.sections * BLOCK3_EDGE - 1;
    if ((Sint64)hi->y < g->cfg.y_min || (Sint64)lo->y > top) return false;
    lo->y = (Sint32)SDL_max((Sint64)lo->y, (Sint64)g->cfg.y_min);
    hi->y = (Sint32)SDL_min((Sint64)hi->y, top);
    return true;
}

/* What a box write puts in: one value, or cells laid out as block3_copy_out's
 * from the box's own lo corner. */
typedef struct BoxSource {
    Block3Pos lo, hi;            /* the box as given (before its y was cut) */
    const Block3Cell *cells;     /* NULL: 'value' everywhere */
    Block3Cell value;
} BoxSource;

static Block3Cell source_at(const BoxSource *src, Sint64 x, Sint64 y, Sint64 z)
{
    if (src->cells == NULL) return src->value;
    const Sint64 w = (Sint64)src->hi.x - src->lo.x + 1, d = (Sint64)src->hi.z - src->lo.z + 1;
    return src->cells[((y - src->lo.y) * d + (z - src->lo.z)) * w + (x - src->lo.x)];
}

/* Writes the part of the box (lo .. hi, already ordered and cut) that falls in
 * section sy of column slot. The cells changed. */
static Sint64 write_section_part(Block3Grid *g, Uint32 slot, Uint32 sy, Block3Pos lo, Block3Pos hi, const BoxSource *src)
{
    const Block3Column *c = &b3_columns(g)[slot];
    const Sint64 x0 = (Sint64)c->cx * 16, z0 = (Sint64)c->cz * 16, y0 = (Sint64)g->cfg.y_min + (Sint64)sy * 16;
    const Sint64 ax = SDL_max((Sint64)lo.x, x0), bx = SDL_min((Sint64)hi.x, x0 + 15);
    const Sint64 ay = SDL_max((Sint64)lo.y, y0), by = SDL_min((Sint64)hi.y, y0 + 15);
    const Sint64 az = SDL_max((Sint64)lo.z, z0), bz = SDL_min((Sint64)hi.z, z0 + 15);
    if (ax > bx || ay > by || az > bz) return 0;
    Block3Section *s = b3_section_at(g, slot, sy);
    const Uint64 before = s->hash;
    const bool whole = ax == x0 && bx == x0 + 15 && ay == y0 && by == y0 + 15 && az == z0 && bz == z0 + 15;
    Block3Cell cells[BLOCK3_SECTION_CELLS];
    b3_read(g, s, cells);
    int changed = 0;
    if (whole && src->cells == NULL) {
        for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) changed += cells[i] != src->value;
        if (changed == 0) return 0;
        b3_uniform(g, s, src->value);
    } else {
        for (Sint64 y = ay; y <= by; y++)
            for (Sint64 z = az; z <= bz; z++)
                for (Sint64 x = ax; x <= bx; x++)
                    cells[block3_index((Uint32)(x - x0), (Uint32)(y - y0), (Uint32)(z - z0))] = source_at(src, x, y, z);
        changed = b3_write(g, s, cells);
        if (changed < 0) {
            g->refused_cells += (Uint32)-changed;
            return 0;
        }
        if (changed == 0) return 0;
    }
    g->edits += (Uint32)changed;
    b3_section_changed(g, slot, sy, before, true);
    b3_stamp_round(g, slot, sy);
    return changed;
}

/* Writes a box, column slot by column slot (only loaded columns are visited,
 * so a box far larger than the loaded world costs no more than the world). */
static Sint64 write_box(Block3Grid *g, Block3Pos lo, Block3Pos hi, const BoxSource *src)
{
    if (!order_box(g, &lo, &hi)) return 0;
    const Sint32 cx0 = block3_floor16(lo.x), cx1 = block3_floor16(hi.x);
    const Sint32 cz0 = block3_floor16(lo.z), cz1 = block3_floor16(hi.z);
    const Uint32 sy0 = (Uint32)(((Sint64)lo.y - g->cfg.y_min) >> 4), sy1 = (Uint32)(((Sint64)hi.y - g->cfg.y_min) >> 4);
    Sint64 changed = 0;
    for (Uint32 slot = 0; slot < g->cfg.columns; slot++) {
        const Block3Column *c = block3_column(g, slot);
        if (c == NULL || c->cx < cx0 || c->cx > cx1 || c->cz < cz0 || c->cz > cz1) continue;
        for (Uint32 sy = sy0; sy <= sy1; sy++) changed += write_section_part(g, slot, sy, lo, hi, src);
    }
    return changed;
}

Sint64 block3_fill(Block3Grid *g, Block3Pos lo, Block3Pos hi, Block3Cell cell)
{
    const BoxSource src = { lo, hi, NULL, cell };
    return write_box(g, lo, hi, &src);
}

/* The number of cells in the box lo .. hi (ordered), or -1 past 2^40. */
static Sint64 box_cells(Block3Pos lo, Block3Pos hi)
{
    const Sint64 w = (Sint64)hi.x - lo.x + 1, h = (Sint64)hi.y - lo.y + 1, d = (Sint64)hi.z - lo.z + 1;
    if (w <= 0 || h <= 0 || d <= 0 || w > (1 << 20) || h > (1 << 20) || d > (1 << 20)) return -1;
    const Sint64 n = w * h * d;
    return n > ((Sint64)1 << 40) ? -1 : n;
}

Sint64 block3_copy_in(Block3Grid *g, Block3Pos lo, Block3Pos hi, const Block3Cell *in, size_t count)
{
    const Sint64 n = box_cells(lo, hi);
    if (n < 0 || (Uint64)n > (Uint64)count || in == NULL) return 0;
    const BoxSource src = { lo, hi, in, 0 };
    return write_box(g, lo, hi, &src);
}

bool block3_copy_out(const Block3Grid *g, Block3Pos lo, Block3Pos hi, Block3Cell *out, size_t cap)
{
    const Sint64 n = box_cells(lo, hi);
    if (n < 0 || (Uint64)n > (Uint64)cap || out == NULL) return false;
    Sint32 at_cx = 0, at_cz = 0, at_slot = -1;
    bool known = false;
    size_t k = 0;
    for (Sint64 y = lo.y; y <= hi.y; y++) {
        const Sint64 ry = y - g->cfg.y_min;
        for (Sint64 z = lo.z; z <= hi.z; z++) {
            for (Sint64 x = lo.x; x <= hi.x; x++, k++) {
                if (ry < 0) { out[k] = g->cfg.below; continue; }
                if (ry >= (Sint64)g->cfg.sections * 16) { out[k] = g->cfg.above; continue; }
                const Sint32 cx = block3_floor16((Sint32)x), cz = block3_floor16((Sint32)z);
                if (!known || cx != at_cx || cz != at_cz) {   /* one table look a column run, not a cell */
                    at_cx = cx;
                    at_cz = cz;
                    at_slot = block3_find(g, cx, cz);
                    known = true;
                }
                if (at_slot < 0) { out[k] = g->cfg.unloaded; continue; }
                const Block3Section *s = b3_csection_at(g, (Uint32)at_slot, (Uint32)(ry >> 4));
                out[k] = b3_get(g, s, block3_index(block3_mod16((Sint32)x), (Uint32)ry & 15u, block3_mod16((Sint32)z)));
            }
        }
    }
    return true;
}

/* ---- A section with its border ------------------------------------------------------------ */

Block3Near block3_near(const Block3Grid *g, Sint32 cx, Sint32 cz)
{
    Block3Near n;
    n.cx = cx;
    n.cz = cz;
    for (Sint32 dz = -1; dz <= 1; dz++)
        for (Sint32 dx = -1; dx <= 1; dx++)
            n.slot[(dz + 1) * 3 + (dx + 1)] = block3_find(g, cx + dx, cz + dz);
    return n;
}

/* One cell of the padded block: x, y, z from -1 to 16 round section sy. */
static Block3Cell padded_cell(const Block3Grid *g, const Block3Near *near, Uint32 sy, int x, int y, int z)
{
    const int dx = x < 0 ? -1 : x > 15 ? 1 : 0, dy = y < 0 ? -1 : y > 15 ? 1 : 0, dz = z < 0 ? -1 : z > 15 ? 1 : 0;
    const Sint64 ny = (Sint64)sy + dy;
    if (ny < 0) return g->cfg.below;
    if (ny >= (Sint64)g->cfg.sections) return g->cfg.above;
    const Sint32 slot = near->slot[(dz + 1) * 3 + (dx + 1)];
    if (slot < 0 || (Uint32)slot >= g->cfg.columns) return g->cfg.unloaded;
    const Block3Section *s = b3_csection_at(g, (Uint32)slot, (Uint32)ny);
    return b3_get(g, s, block3_index((Uint32)(x - dx * 16), (Uint32)(y - dy * 16), (Uint32)(z - dz * 16)));
}

void block3_near_padded(const Block3Grid *g, const Block3Near *near, Uint32 sy, Block3Cell out[BLOCK3_PADDED_CELLS])
{
    enum { E = BLOCK3_PADDED_EDGE };
    Block3Cell inner[BLOCK3_SECTION_CELLS];
    const Sint32 mid = near->slot[4];
    if (mid >= 0 && (Uint32)mid < g->cfg.columns && sy < g->cfg.sections) {
        b3_read(g, b3_csection_at(g, (Uint32)mid, sy), inner);
    } else {
        for (Uint32 i = 0; i < BLOCK3_SECTION_CELLS; i++) inner[i] = sy < g->cfg.sections ? g->cfg.unloaded : g->cfg.above;
    }
    for (int y = -1; y <= 16; y++) {
        for (int z = -1; z <= 16; z++) {
            Block3Cell *row = &out[((y + 1) * E + (z + 1)) * E];
            const bool inside_yz = y >= 0 && y <= 15 && z >= 0 && z <= 15;
            for (int x = -1; x <= 16; x++) {
                row[x + 1] = (inside_yz && x >= 0 && x <= 15) ? inner[block3_index((Uint32)x, (Uint32)y, (Uint32)z)]
                                                              : padded_cell(g, near, sy, x, y, z);
            }
        }
    }
}
