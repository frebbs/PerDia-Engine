/* =============================================================================
 * physics/blocklight3d_internal.h: what the block light's own files share
 *
 * Not for games: the arrays of the light's block found from their offsets,
 * a kind's light numbers packed in 16 bits, a cell named inside its column,
 * the read and write of one cell's light (with the hash and the stamps kept),
 * and the pieces each file offers the others.
 *
 * A CELL INSIDE ITS COLUMN is one number, idx = Y * 256 + z * 16 + x, with
 * Y the height counted from y_min (0 .. height - 1) and x, z 0 .. 15: its
 * section is idx >> 12 and its index in the section (block3_index's
 * order) idx & 4095. A neighbour up or down is idx +- 256, along z +- 16,
 * along x +- 1, until a border.
 *
 * A QUEUE ENTRY is a Uint32: slot << 19 | channel << 18 | idx (13, 1 and 18
 * bits); channel 0 is the sky, 1 the block light. The remove queue keeps the
 * old light beside each entry in a byte array of its own.
 *
 * Ownership: nothing here owns memory; the pointers made from offsets point
 * into the caller's blocks and live as long as they do.
 * ============================================================================= */
#pragma once

#include "physics/blocklight3d.h"
#include "physics/block3d_internal.h"

/* The two channels. */
enum { BL3_SKY = 0, BL3_BLOCK = 1 };

/* A kind's light numbers, packed (BlockLight3's info array, one a kind):
 * the cost to enter it in the low 5 bits (1 .. 15, or BL3_BLOCKED), BL3_BEAM
 * when the sky passes straight down through it, what it gives off in bits 8
 * to 11. */
enum { BL3_COST_MASK = 31u, BL3_BLOCKED = 16u, BL3_BEAM = 1u << 5, BL3_EMIT_SHIFT = 8 };

static inline Uint32 bl3_cost(Uint32 info) { return info & BL3_COST_MASK; }
static inline bool bl3_blocked(Uint32 info) { return (info & BL3_COST_MASK) >= BL3_BLOCKED; }
static inline Uint32 bl3_emit(Uint32 info) { return (info >> BL3_EMIT_SHIFT) & 15u; }

/* The arrays of the block. */
static inline Uint16 *bl3_info(BlockLight3 *L) { return (Uint16 *)(void *)((Uint8 *)L + L->at_info); }
static inline const Uint16 *bl3_cinfo(const BlockLight3 *L) { return (const Uint16 *)(const void *)((const Uint8 *)L + L->at_info); }
static inline BlockLight3Column *bl3_columns(BlockLight3 *L) { return (BlockLight3Column *)(void *)((Uint8 *)L + L->at_columns); }
static inline const BlockLight3Column *bl3_ccolumns(const BlockLight3 *L)
{
    return (const BlockLight3Column *)(const void *)((const Uint8 *)L + L->at_columns);
}
static inline BlockLight3Section *bl3_sections(BlockLight3 *L) { return (BlockLight3Section *)(void *)((Uint8 *)L + L->at_sections); }
static inline const BlockLight3Section *bl3_csections(const BlockLight3 *L)
{
    return (const BlockLight3Section *)(const void *)((const Uint8 *)L + L->at_sections);
}
static inline Uint32 *bl3_free(BlockLight3 *L) { return (Uint32 *)(void *)((Uint8 *)L + L->at_free); }
static inline Uint8 *bl3_page(BlockLight3 *L, Uint32 n) { return (Uint8 *)L + L->at_pages + (size_t)n * BLOCKLIGHT3_PAGE_BYTES; }
static inline const Uint8 *bl3_cpage(const BlockLight3 *L, Uint32 n) { return (const Uint8 *)L + L->at_pages + (size_t)n * BLOCKLIGHT3_PAGE_BYTES; }
static inline Uint32 *bl3_raise(BlockLight3 *L) { return (Uint32 *)(void *)((Uint8 *)L + L->at_raise); }
static inline Uint32 *bl3_drop(BlockLight3 *L) { return (Uint32 *)(void *)((Uint8 *)L + L->at_drop); }
static inline Uint8 *bl3_drop_value(BlockLight3 *L) { return (Uint8 *)L + L->at_drop_value; }

static inline BlockLight3Section *bl3_section(BlockLight3 *L, Uint32 slot, Uint32 sy) { return &bl3_sections(L)[(size_t)slot * L->cfg.sections + sy]; }
static inline const BlockLight3Section *bl3_csection(const BlockLight3 *L, Uint32 slot, Uint32 sy)
{
    return &bl3_csections(L)[(size_t)slot * L->cfg.sections + sy];
}

/* The light's height in cells. */
static inline Uint32 bl3_height(const BlockLight3 *L) { return L->cfg.sections * BLOCK3_EDGE; }

/* A cell's kind's packed numbers (a kind past the table: blocked, dark, as
 * the grid's UNKNOWN kind is solid). */
static inline Uint32 bl3_info_of(const BlockLight3 *L, Block3Cell c)
{
    const Uint32 k = block3_kind_of(c);
    return k < L->cfg.kinds ? bl3_cinfo(L)[k] : BL3_BLOCKED;
}

/* The grid's cell at idx of column slot 'slot' (main thread, or a job with it pinned). */
static inline Block3Cell bl3_cell(const Block3Grid *g, Uint32 slot, Uint32 idx)
{
    return b3_get(g, b3_csection_at(g, slot, idx >> 12), idx & 4095u);
}

/* The light byte at idx of column slot 'slot'. */
static inline Uint8 bl3_get(const BlockLight3 *L, Uint32 slot, Uint32 idx)
{
    const BlockLight3Section *s = bl3_csection(L, slot, idx >> 12);
    return s->page == BLOCKLIGHT3_UNIFORM ? s->uniform : bl3_cpage(L, s->page)[idx & 4095u];
}

/* One channel of a byte, and a byte with one channel replaced. */
static inline Uint32 bl3_chan(Uint8 b, Uint32 ch) { return ch == BL3_SKY ? (Uint32)b >> 4 : (Uint32)b & 15u; }
static inline Uint8 bl3_with(Uint8 b, Uint32 ch, Uint32 v)
{
    return ch == BL3_SKY ? (Uint8)((b & 0x0Fu) | (v << 4)) : (Uint8)((b & 0xF0u) | v);
}

/* A queue entry and its parts. */
static inline Uint32 bl3_entry(Uint32 slot, Uint32 ch, Uint32 idx) { return (slot << 19) | (ch << 18) | idx; }
static inline Uint32 bl3_entry_slot(Uint32 e) { return e >> 19; }
static inline Uint32 bl3_entry_ch(Uint32 e) { return (e >> 18) & 1u; }
static inline Uint32 bl3_entry_idx(Uint32 e) { return e & 0x3FFFFu; }

/* ---- The hash (blocklight3d.c) ---------------------------------------------------- */

/* A section's weight in the hash: a mix of its column's place and its height, made odd. */
Uint64 bl3_section_weight(Sint32 cx, Sint32 cz, Uint32 sy);

/* A light byte's number (0 for 0) and a cell index's weight (odd). */
Uint64 bl3_value(Uint8 b);
Uint64 bl3_cell_weight(Uint32 i);

/* The hash share of a section of 4096 bytes, and of one holding 'u' everywhere. */
Uint64 bl3_page_hash(const Uint8 *bytes, Uint64 weight);
Uint64 bl3_uniform_hash(Uint8 u, Uint64 weight);

/* ---- Storage (blocklight3d.c) --------------------------------------------------------- */

/* Writes the byte at idx of lit column 'slot': the page taken if the
 * section was one value, the hash kept, the section stamped with the grid's
 * epoch (and its neighbours' near stamps when the cell is on its border).
 * False when a page was needed and none was free (counted in starved). */
bool bl3_write(BlockLight3 *L, const Block3Grid *g, Uint32 slot, Uint32 idx, Uint8 b);

/* Gives back the pages of column 'slot' and takes its share out of the hash. */
void bl3_column_clear(BlockLight3 *L, Uint32 slot);

/* Stamps every section of column 'slot' as changed, and its 8 neighbours'
 * sections as changed near (a column came, went or was lit). */
void bl3_stamp_column(BlockLight3 *L, const Block3Grid *g, Uint32 slot);

/* Links column 'slot' (cx, cz) to the neighbours the light knows, both
 * ways; with 'unlink', takes it out of theirs. */
void bl3_link(BlockLight3 *L, const Block3Grid *g, Uint32 slot, bool unlink);

/* Gives back the pages of up to 'count' sections that became one value; the steps used. */
Uint32 bl3_collapse_some(BlockLight3 *L, Uint32 count);

/* ---- A column's own light (blocklight3d_column.c) --------------------------------------- */

/* Works out the own light of column 'slot' into 'scratch' (job-safe: reads
 * that column, pinned, and the kinds copied into the scratch's start). */
void bl3_column_compute(const Block3Grid *g, Uint32 slot, Uint32 sections, Uint32 kinds, Uint8 *scratch);

/* Puts a worked-out column's light into the light; false when the pages are
 * too few (then nothing changed). */
bool bl3_column_apply(BlockLight3 *L, const Block3Grid *g, Uint32 slot, const Uint8 *scratch);

/* The columns due this tick take their light (slot order). */
void bl3_apply_due(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g);

/* Starts column 'slot' on a job if one is free (nothing otherwise). */
void bl3_dispatch(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Uint32 slot);

/* Drops the job of column 'slot', if any: waited for, unpinned, its result dropped. */
void bl3_drop_job(BlockLight3Work *w, Block3Grid *g, Uint32 slot);

/* ---- The queues (blocklight3d_flow.c) -------------------------------------------------- */

/* Runs the queues and the joins for up to 'budget' steps (no limit when
 * 'budget' is 0); then, if a queue filled, lights every column again. */
void bl3_run(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Uint32 budget);
