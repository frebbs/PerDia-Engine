/* =============================================================================
 * physics/block3d_internal.h: what the block grid's own files share
 *
 * Not for games: the arrays of the grid's block found from their offsets, the
 * hash's pieces, a section's packing (block3d_section.c) and the canonical
 * encoding that a blob and a re-pack both use.
 *
 * THE HASH. A section's hash is the sum, over its cells, of
 *     weight(i) * value(cell)        (mod 2^64, as Uint64 arithmetic wraps)
 * where weight(i) is a mix of the cell's index made odd and value(0) is 0
 * (air adds nothing). A sum does not care in which order it is added up, so
 * the hash is a function of the cells alone; one cell changing from a to b
 * changes it by weight(i) * (value(b) - value(a)), which is never 0 for a != b
 * (an odd number times a non-zero one is not a multiple of 2^64), so the
 * update on an edit costs two mixes. A section of one value v sums to
 * value(v) * B3_UNIFORM_SUM, the sum of all 4096 weights (a constant: the
 * block3d test adds it up and checks it). A column's hash is the sum of
 * share(sy, section hash) over its sections, the world's the sum of
 * share(cx, cz, column hash) over its loaded columns: again sums, again
 * order-free.
 *
 * Ownership: nothing here owns memory; the pointers made from offsets point
 * into the caller's block and live as long as it does.
 * ============================================================================= */
#pragma once

#include "physics/block3d.h"

/* The arrays of the block (Block3Grid's offsets). The casts go through
 * void *: the block is plain bytes, laid out by block3_init. */
static inline Block3Column *b3_columns(Block3Grid *g) { return (Block3Column *)(void *)((Uint8 *)g + g->at_columns); }
static inline const Block3Column *b3_ccolumns(const Block3Grid *g) { return (const Block3Column *)(const void *)((const Uint8 *)g + g->at_columns); }
static inline Block3Section *b3_sections(Block3Grid *g) { return (Block3Section *)(void *)((Uint8 *)g + g->at_sections); }
static inline const Block3Section *b3_csections(const Block3Grid *g) { return (const Block3Section *)(const void *)((const Uint8 *)g + g->at_sections); }
static inline Uint32 *b3_table(Block3Grid *g) { return (Uint32 *)(void *)((Uint8 *)g + g->at_table); }
static inline const Uint32 *b3_ctable(const Block3Grid *g) { return (const Uint32 *)(const void *)((const Uint8 *)g + g->at_table); }
static inline Uint32 *b3_free(Block3Grid *g) { return (Uint32 *)(void *)((Uint8 *)g + g->at_free); }
static inline Uint32 *b3_page(Block3Grid *g, Uint32 n) { return (Uint32 *)(void *)((Uint8 *)g + g->at_pages + (size_t)n * BLOCK3_PAGE_BYTES); }
static inline const Uint32 *b3_cpage(const Block3Grid *g, Uint32 n) { return (const Uint32 *)(const void *)((const Uint8 *)g + g->at_pages + (size_t)n * BLOCK3_PAGE_BYTES); }

/* Section 'sy' of column slot 'slot'. */
static inline Block3Section *b3_section_at(Block3Grid *g, Uint32 slot, Uint32 sy) { return &b3_sections(g)[(size_t)slot * g->cfg.sections + sy]; }
static inline const Block3Section *b3_csection_at(const Block3Grid *g, Uint32 slot, Uint32 sy) { return &b3_csections(g)[(size_t)slot * g->cfg.sections + sy]; }

/* ---- The hash's pieces ------------------------------------------------------------ */

/* The sum of the 4096 cell weights (tests/test_block3d.c adds it up). */
#define B3_UNIFORM_SUM 0x5460E3FDA7FFB642ull

/* A 64-bit mix ("splitmix64"'s finish): inputs that differ by one give
 * outputs that look unrelated. */
static inline Uint64 b3_mix(Uint64 x)
{
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}

/* A cell index's weight: odd, so no change of value is lost. */
static inline Uint64 b3_weight(Uint32 i) { return b3_mix((Uint64)i + 0x243F6A8885A308D3ull) | 1u; }

/* A cell value's number: 0 for air. */
static inline Uint64 b3_value(Block3Cell v) { return v == 0 ? 0 : b3_mix((Uint64)v * 0x9E3779B97F4A7C15ull + 0x13198A2E03707344ull); }

/* A section's share of its column's hash (0 for a section of air). */
static inline Uint64 b3_section_share(Uint32 sy, Uint64 hash)
{
    return hash == 0 ? 0 : b3_mix(hash ^ ((Uint64)(sy + 1u) * 0xA4093822299F31D0ull));
}

/* A column's share of the world's hash: its position and its cells. */
static inline Uint64 b3_column_share(Sint32 cx, Sint32 cz, Uint64 hash)
{
    const Uint64 at = ((Uint64)(Uint32)cx << 32) | (Uint64)(Uint32)cz;
    return b3_mix(hash + b3_mix(at ^ 0x082EFA98EC4E6C89ull));
}

/* ---- A section's packing (block3d_section.c) ---------------------------------------- */

/* One section encoded canonically: the palette in order of first use, at the
 * fewest bits of the ladder (16: no palette, the values themselves), the
 * indices packed into words as a section's pages hold them. About 9 KB: a
 * local of one call at a time. */
typedef struct B3Encoded {
    Uint32     bits;          /* 0, 1, 2, 4, 8 or 16 */
    Uint32     count;         /* palette entries (0 at 16 bits) */
    Uint32     filled;        /* cells that are not air */
    Uint32     reserved;
    Uint64     hash;          /* the section's hash */
    Block3Cell palette[256];
    Uint16     uses[256];     /* cells of each entry */
    Uint32     words[BLOCK3_SECTION_PAGES * BLOCK3_PAGE_WORDS];
} B3Encoded;

/* The number of 32-bit words a section's cells take at 'bits'. */
static inline Uint32 b3_words(Uint32 bits) { return bits * BLOCK3_PAGE_WORDS; }

/* Encodes 4096 cells canonically. */
void b3_encode(const Block3Cell in[BLOCK3_SECTION_CELLS], B3Encoded *e);

/* The section's hash, from the encoded palette and words (what b3_encode
 * puts in e->hash; the blob reader uses it on what it read). */
Uint64 b3_encoded_hash(const B3Encoded *e);

/* Makes section 's' hold what 'e' encodes: its old pages go back, new ones
 * are taken. False, and the section unchanged, when the pool has too few. */
bool b3_adopt(Block3Grid *g, Block3Section *s, const B3Encoded *e);

/* Makes 's' one value: its pages go back. */
void b3_uniform(Block3Grid *g, Block3Section *s, Block3Cell v);

/* Gives back the section's pages and leaves it all air (0 bits). */
void b3_release(Block3Grid *g, Block3Section *s);

/* Cell 'i' of a section. Never reads outside the block, whatever the header holds. */
Block3Cell b3_get(const Block3Grid *g, const Block3Section *s, Uint32 i);

/* All 4096 cells of a section. */
void b3_read(const Block3Grid *g, const Block3Section *s, Block3Cell out[BLOCK3_SECTION_CELLS]);

/* Sets cell 'i' to 'v' ('*old': what it was). 0: it held 'v' already;
 * 1: changed (the section's hash and counts kept); -1: a re-pack needed
 * pages the pool does not have (unchanged). Stamps nothing. */
int b3_set(Block3Grid *g, Block3Section *s, Uint32 i, Block3Cell v, Block3Cell *old);

/* Writes all 4096 cells (a canonical re-pack). The count of cells that
 * changed; minus that count when the pool had too few pages (unchanged). */
int b3_write(Block3Grid *g, Block3Section *s, const Block3Cell in[BLOCK3_SECTION_CELLS]);

/* ---- The grid's own bookkeeping (block3d.c) -------------------------------------------- */

/* After section 'sy' of column 'slot' changed from hash 'before': its column's
 * and the world's hashes follow, and the section is stamped as changed. */
void b3_section_changed(Block3Grid *g, Uint32 slot, Uint32 sy, Uint64 before, bool edit);

/* Stamps 'near_version' on every section within one section of (slot's
 * column, sy), across columns, but not the section itself. */
void b3_stamp_round(Block3Grid *g, Uint32 slot, Uint32 sy);

/* Makes a slot live at (cx, cz), all air; -1 when none is free. */
Sint32 b3_column_take(Block3Grid *g, Sint32 cx, Sint32 cz);

/* Gives a live slot back (its pages too) and takes it out of the table and
 * the hash; 'stamp': its neighbours are stamped (false for a load that failed
 * half way, which never stamped them either). */
void b3_column_drop(Block3Grid *g, Uint32 slot, bool stamp);

/* After a column's sections were filled by a load: its hash, its stamps, the
 * world's hash, its neighbours' stamps. */
void b3_column_loaded(Block3Grid *g, Uint32 slot, bool edited);
