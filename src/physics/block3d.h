/* =============================================================================
 * physics/block3d.h: a world of cells (a block grid): columns of 16 x 16 x 16
 *                    sections, each packed in as few bits as its kinds need
 *
 * A BLOCK WORLD is space cut into cubes one metre across, each holding one
 * CELL: a kind (air, stone, water ...: physics/block3d_kinds.h says what each
 * does) and a few bits of state (a facing, a growth stage, a water level).
 * Cells are named by whole-number coordinates (x east, y up, z north; cell
 * (x, y, z) fills the cube from (x, y, z) to (x + 1, y + 1, z + 1) metres).
 *
 * ---- How the world is cut up -------------------------------------------------
 *
 *   SECTION  16 x 16 x 16 cells (4096). The unit of packing, of change
 *            (the dirty record) and, later, of meshing and light.
 *   COLUMN   a stack of 'sections' sections (a game's height: 32 for 512 m)
 *            over a 16 x 16 cell square of ground. The unit of loading,
 *            unloading, saving (a blob) and generating. Column (cx, cz)
 *            holds the cells with floor(x / 16) == cx and floor(z / 16) == cz.
 *   GRID     the columns that are loaded now, anywhere in the world (they
 *            need not touch), found by position through a small table.
 *
 * Heights: y runs from cfg.y_min to cfg.y_min + 16 * sections - 1. Any y_min
 * may be used (a world 512 tall with its line between halves at 0 is
 * y_min = -256, sections = 32: y from -256 to 255). Above and below the
 * height and in a column not loaded, block3_get gives the config's 'above',
 * 'below' and 'unloaded' cells (so a body can stand on the world's floor).
 *
 * ---- How a section is packed (a PALETTE) -------------------------------------
 *
 * Most sections hold few kinds: the sky is all air, deep rock all stone, the
 * ground a few. So a section keeps a PALETTE, the list of cell values it
 * uses, and stores each cell as an INDEX into it, in as few bits as the
 * palette's length needs, from this ladder:
 *
 *     bits   palette    the section's cells cost         example
 *       0    1 value    nothing (the value is in the     sky, solid rock
 *                       section's header)
 *       1    2          512 bytes  (1 page)              stone with a vein
 *       2    4          1 KB       (2 pages)             ground: grass, dirt, stone, air
 *       4    16         2 KB       (4 pages)             a busy surface
 *       8    256        5 KB       (8 pages + palette + counts)
 *      16    none       8 KB       (16 pages: the cell value itself)
 *
 * Widths that divide 32 evenly, so an index never straddles two words. A new
 * value with no room in the palette RE-PACKS the section one step up; when
 * values die out (each palette entry counts its cells) it re-packs down once
 * the live entries fit a step at most a quarter of the size (a section of 2
 * values stays at 2 bits until one goes: so one cell set back and forth does
 * not re-pack each time), and always to 0 bits when one value is left: a
 * section filled, emptied and filled again returns to its smallest size. At
 * 16 bits there is no palette to count: the values are counted after every
 * 512 changes and the section re-packed down when 64 or fewer remain.
 *
 * ---- Where the bytes are (one block, no pointers) -----------------------------
 *
 * Everything lives in ONE block of the caller's, BLOCK3_BYTES(columns,
 * sections, pages) bytes long (from SDL_malloc once at the start, or a static
 * array), laid out as:
 *
 *     Block3Grid         this header: the config, counts, the hash, the clock
 *     Block3Column[c]    one per column slot
 *     Block3Section[c*s] section k of column slot j is number j * s + k
 *     Uint32 table[t]    position -> column slot (open addressing, t a
 *                        power of two at least 2 c)
 *     Uint32 free[p]     the free pages (a stack)
 *     page[p]            512 bytes each: the sections' packed cells
 *
 * Inside it everything is named by NUMBER (a column slot, a page number) and
 * found by byte offsets kept in the header, never by a pointer: copying the
 * block (memcpy) copies the whole grid, and the copy works. Nothing is
 * allocated after block3_init, ever: a load that needs a column slot or pages
 * the pools do not have is refused, and counted (refused_columns,
 * refused_cells), and the world is as it was.
 *
 * ---- The same bytes on every machine and run ----------------------------------
 *
 * The grid is game state. Every struct here is made of 8-, 4- and 2-byte
 * fields laid out so that no padding is left (checked at compile time), and
 * every loop runs in a fixed order (slots, then sections, then cells), so the
 * same calls give the same bytes. Two things do not depend on the order of
 * the calls at all, only on the cells:
 *   - the HASH (block3_hash, Block3Column.hash): a sum over cells of a mix of
 *     the cell's place and its value, kept up to date on every change;
 *     loading the same columns in another order, or reaching the same cells
 *     by other edits, gives the same hash;
 *   - the BLOB (block3_column_save, physics/block3d_blob.c): a column as
 *     bytes, its palettes written CANONICALLY (in order of first use, at the
 *     fewest bits), so the same cells always give the same bytes.
 *
 * ---- What changed (the dirty record) ------------------------------------------
 *
 * The grid has a clock, the EPOCH. block3_mark returns it and moves it on; a
 * change stamps the section with the epoch of the time: so "changed since my
 * mark m" is "stamped later than m". Each reader keeps its own mark (the
 * mesher, the light, the save), and block3_next_change lists the sections
 * stamped since it, in slot order. A section has two stamps: 'version' (its
 * own cells changed, or its column was loaded) and 'near_version' (a cell
 * just across one of its faces, edges or corners changed, or a neighbouring
 * column came or went: what a mesh or light must look at again).
 * A column also keeps 'edit_version', changed only by edits (not by a
 * load), and the flag BLOCK3_EDITED: a column that differs from what its
 * generator made. The line between generated and kept: a column never
 * edited is not saved (the generator makes it again); an edited one is
 * saved WHOLE as its blob (not as a list of edits: a mine dug out would be
 * thousands, and a blob does not depend on the generator staying the same).
 *
 * ---- Threads ------------------------------------------------------------------
 *
 * The grid is the main thread's. Loading, unloading, block3_set, the
 * region writes and block3_mark run there only. Safe on a job:
 *   - a generator filling a Block3Draft, and block3_draft_pack making it a
 *     blob (they touch only the draft and the bytes given: B3's way);
 *   - block3_blob_check;
 *   - reading columns (block3_near_padded, block3_section_read through slots
 *     found beforehand on the main thread) while the main thread neither
 *     edits nor unloads THOSE columns. Pin them (block3_pin) for the job's
 *     length: unloading a pinned column is refused; editing one is done (the
 *     world stays the same everywhere) but counted in pinned_writes, as a bug
 *     of the caller's, since the job may read a half-changed section (always
 *     inside the grid's memory: a reader never follows a number out of it).
 * Loading and unloading other columns while a job reads pinned ones is safe:
 * a job never reads the table, the free pages or another column.
 *
 * Limits: column positions -2^27 + 1 .. 2^27 - 2 (cells within about
 * 2,147,000 km of the origin; a cell's neighbours are always representable);
 * 1 to BLOCK3_MAX_SECTIONS sections (1024 m); up to BLOCK3_MAX_COLUMNS
 * columns and BLOCK3_MAX_PAGES pages; 4096 kinds and 16 states (a Block3Cell).
 *
 * Example (from labs/game/lab_blocks.c):
 *     const Block3Config cfg = block3_config(LAB_Y_MIN, LAB_SECTIONS, LAB_COLUMNS, LAB_PAGES);
 *     block3_init(grid(s), sizeof s->store, &cfg);
 *     block3_draft_begin(&g_draft, &cfg, cx, cz);
 *     block3_generate_layers(&LAYERS, seed, &g_draft);
 *     block3_column_load_draft(grid(s), &g_draft, false);
 *     ...
 *     if (block3_set(g, at.x, at.y, at.z, BLOCK3_CELL(KIND_LAMP, 0))) {
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>

/* The fixed sizes. */
enum {
    BLOCK3_EDGE = 16,                 /* a section is 16 cells along each side */
    BLOCK3_SECTION_CELLS = 4096,      /* 16 * 16 * 16 */
    BLOCK3_COLUMN_AREA = 256,         /* 16 * 16 cells of ground under a column */
    BLOCK3_MAX_SECTIONS = 64,         /* a column at most 1024 cells tall */
    BLOCK3_PAGE_BYTES = 512,          /* one page: 4096 bits, a whole section at 1 bit */
    BLOCK3_PAGE_WORDS = 128,          /* ... as 32-bit words */
    BLOCK3_SECTION_PAGES = 16,        /* the most a section holds (16 bits a cell) */
    BLOCK3_KIND_BITS = 12,            /* a cell: 12 bits of kind ... */
    BLOCK3_STATE_BITS = 4,            /* ... and 4 of state */
    BLOCK3_MAX_KINDS = 4096,
    BLOCK3_MAX_COLUMNS = 1 << 20,
    BLOCK3_MAX_PAGES = 1 << 26,       /* 32 GB of pages: past any machine's memory */
    BLOCK3_PADDED_EDGE = 18,          /* a section with a border of one cell (block3_near_padded) */
    BLOCK3_PADDED_CELLS = 18 * 18 * 18,
};

/* The range of column positions a grid accepts (cx and cz). */
#define BLOCK3_COLUMN_MIN (-(1 << 27) + 1)
#define BLOCK3_COLUMN_MAX ((1 << 27) - 2)

/* ONE CELL: the kind in the low 12 bits, the state in the top 4. The value
 * 0 (kind 0, state 0) is AIR, the empty cell: the grid counts the cells that
 * are not 0 (Block3Section.filled), and hashes 0 as nothing. What a state
 * means is the kind's (a facing, a stage, a level: block3d_kinds.h). */
typedef Uint16 Block3Cell;

/* A cell from a kind and a state: BLOCK3_CELL(KIND_LOG, 2). */
#define BLOCK3_CELL(kind, state) ((Block3Cell)((((Uint32)(state) & 15u) << 12) | ((Uint32)(kind) & 0x0FFFu)))

/* A cell's kind, 0 to 4095, and its state, 0 to 15. */
static inline Uint32 block3_kind_of(Block3Cell c) { return (Uint32)c & 0x0FFFu; }
static inline Uint32 block3_state_of(Block3Cell c) { return (Uint32)c >> 12; }

/* The floor of v / 16 and what is left (0 to 15), for any v, negative too.
 * (C rounds a division towards 0, and shifting a negative number right is
 * left to the compiler; this is neither: v minus its remainder is a multiple
 * of 16, so dividing it is exact.) */
static inline Sint32 block3_floor16(Sint32 v) { return (Sint32)(((Sint64)v - (Sint64)((Uint32)v & 15u)) / 16); }
static inline Uint32 block3_mod16(Sint32 v) { return (Uint32)v & 15u; }

/* The index of cell (lx, ly, lz) inside its section (each 0..15): y outermost,
 * then z, then x, so a horizontal layer is 256 cells side by side. */
static inline Uint32 block3_index(Uint32 lx, Uint32 ly, Uint32 lz) { return (ly << 8) | (lz << 4) | lx; }

/* A cell's position. */
typedef struct Block3Pos {
    Sint32 x, y, z;
} Block3Pos;

/* What a grid is: its height and the sizes of its pools. Make one with
 * block3_config and change the three outside cells if the game wants. */
typedef struct Block3Config {
    Sint32     y_min;      /* the lowest cell's y */
    Uint32     sections;   /* sections a column: 1 .. BLOCK3_MAX_SECTIONS */
    Uint32     columns;    /* column slots: how many may be loaded at once */
    Uint32     pages;      /* pages of 512 bytes for the sections' cells */
    Block3Cell below;      /* what block3_get gives below y_min (default 0, air) */
    Block3Cell above;      /* ... above the top (air) */
    Block3Cell unloaded;   /* ... in a column not loaded (air) */
    Uint16     reserved;   /* 0 */
} Block3Config;

/* One section's header (the grid's own: read it, change it through the calls).
 * Its cells are in pages; at 0 bits it has none. */
typedef struct Block3Section {
    Uint64     hash;          /* its cells' share of the hash (0: all air) */
    Uint32     version;       /* the epoch its own cells last changed (or its column was loaded) */
    Uint32     near_version;  /* the epoch a cell across its border last changed */
    Uint16     bits;          /* 0, 1, 2, 4, 8 or 16 bits a cell */
    Uint16     used;          /* palette entries in use (below 16 bits) */
    Uint16     filled;        /* cells that are not air, 0 .. 4096 */
    Uint16     scan;          /* at 16 bits: changes since its values were last counted */
    Block3Cell palette[16];   /* the palette, at 0 to 4 bits (at 8 bits it is in page[8]) */
    Uint16     count[16];     /* cells using each entry (at 8 bits: page[9]) */
    Uint32     page[BLOCK3_SECTION_PAGES];   /* the pages: cells first, then at 8 bits the palette and the counts */
} Block3Section;

/* A column's flags. */
enum {
    BLOCK3_EDITED = 1u << 0,   /* it differs from what its generator made: save it */
};

/* One column slot (the grid's own). */
typedef struct Block3Column {
    Uint64 hash;           /* its sections' hashes, combined (block3_column_hash) */
    Sint32 cx, cz;         /* its position, in columns */
    Uint32 live;           /* 1: loaded; 0: a free slot */
    Uint32 flags;          /* BLOCK3_EDITED */
    Uint32 version;        /* the latest stamp of any of its sections (either kind) */
    Uint32 edit_version;   /* the epoch an edit last changed one of its cells (loads do not count) */
    Uint32 pins;           /* readers on jobs (block3_pin): 0 to unload */
    Uint32 reserved;
} Block3Column;

/* The grid: the header at the start of the caller's block. Read the counts
 * freely; change nothing but through the calls. */
typedef struct Block3Grid {
    Uint32       magic;             /* BLOCK3_MAGIC once made */
    Uint32       table_size;        /* slots of the position table: a power of two */
    Uint64       bytes;             /* the block's size */
    Block3Config cfg;
    Uint64       at_columns;        /* byte offsets of the arrays, from the block's start */
    Uint64       at_sections;
    Uint64       at_table;
    Uint64       at_free;
    Uint64       at_pages;
    Uint64       hash;              /* the loaded world's hash (block3_hash) */
    Uint32       epoch;             /* the clock of the dirty record */
    Uint32       columns_live;
    Uint32       pages_free;
    Uint32       column_hint;       /* no free column slot below this one */
    Uint32       edits;             /* cells changed by edits, ever (wraps) */
    Uint32       repacks;           /* sections re-packed to another width, ever */
    Uint32       refused_cells;     /* cells an edit could not change: no pages */
    Uint32       refused_columns;   /* loads refused: no slot, no pages */
    Uint32       pinned_writes;     /* edits of a pinned column (a caller's bug) */
    Uint32       reserved;
} Block3Grid;

#define BLOCK3_MAGIC 0x33424C4Bu   /* "KLB3" in memory: made */

/* Byte counts of the block's parts, rounded up to 8 bytes (constant
 * expressions, so a static array can be sized with them). */
#define BLOCK3_ROUND8_(n) ((((size_t)(n)) + 7u) & ~(size_t)7u)
/* Every bit below v's highest set bit set too: v shifted by each of 1 .. 31
 * places and joined (one level of OR, so v is written once per shift). */
#define BLOCK3_SMEAR8_(v, k) ((v) >> (k) | (v) >> ((k) + 1) | (v) >> ((k) + 2) | (v) >> ((k) + 3) | \
                              (v) >> ((k) + 4) | (v) >> ((k) + 5) | (v) >> ((k) + 6) | (v) >> ((k) + 7))
#define BLOCK3_SMEAR_(v) ((v) | BLOCK3_SMEAR8_(v, 1) | BLOCK3_SMEAR8_(v, 9) | BLOCK3_SMEAR8_(v, 17) | \
                          (v) >> 25 | (v) >> 26 | (v) >> 27 | (v) >> 28 | (v) >> 29 | (v) >> 30 | (v) >> 31)
/* The table's size for 'columns': the smallest power of two at least 2 * columns. */
#define BLOCK3_TABLE_SIZE(columns) ((Uint32)BLOCK3_SMEAR_((Uint32)(2u * (Uint32)(columns) - 1u)) + 1u)
/* The block's size for these pools. */
#define BLOCK3_BYTES(columns, sections, pages)                                                  \
    (BLOCK3_ROUND8_(sizeof(Block3Grid)) + BLOCK3_ROUND8_(sizeof(Block3Column) * (size_t)(columns)) + \
     BLOCK3_ROUND8_(sizeof(Block3Section) * (size_t)(columns) * (size_t)(sections)) +            \
     BLOCK3_ROUND8_(sizeof(Uint32) * (size_t)BLOCK3_TABLE_SIZE(columns)) +                       \
     BLOCK3_ROUND8_(sizeof(Uint32) * (size_t)(pages)) + (size_t)BLOCK3_PAGE_BYTES * (size_t)(pages))

/* ---- Making a grid ------------------------------------------------------------ */

/* A config: this height and these pools, air outside. */
Block3Config block3_config(Sint32 y_min, Uint32 sections, Uint32 columns, Uint32 pages);

/* The block's size for 'cfg' (BLOCK3_BYTES). */
size_t block3_bytes(const Block3Config *cfg);

/* Makes an empty grid in the block at 'g', 'bytes' long (at least
 * block3_bytes(cfg); its start aligned to 8 bytes). False, and nothing made,
 * when the config is out of range or the block too small (logged). */
bool block3_init(Block3Grid *g, size_t bytes, const Block3Config *cfg);

/* ---- Cells ---------------------------------------------------------------------- */

/* The cell at (x, y, z), or the config's 'below', 'above' or 'unloaded'. */
Block3Cell block3_get(const Block3Grid *g, Sint32 x, Sint32 y, Sint32 z);

/* True when (x, y, z) is inside the height and its column is loaded. */
bool block3_has(const Block3Grid *g, Sint32 x, Sint32 y, Sint32 z);

/* Sets one cell: an EDIT (stamps the section and its neighbours, marks the
 * column BLOCK3_EDITED, keeps the hash). True when the cell holds 'cell'
 * after (it may have already); false outside the height, in a column not
 * loaded, or when a re-pack needed pages the pool does not have (counted in
 * refused_cells; the cell is unchanged). */
bool block3_set(Block3Grid *g, Sint32 x, Sint32 y, Sint32 z, Block3Cell cell);

/* The six neighbours of (x, y, z), across section and column borders, in the
 * order -x, +x, -y, +y, -z, +z (outside cells as block3_get gives them). */
void block3_neighbours(const Block3Grid *g, Sint32 x, Sint32 y, Sint32 z, Block3Cell out[6]);

/* ---- Columns ---------------------------------------------------------------------- */

/* The slot of column (cx, cz), or -1 when it is not loaded. */
Sint32 block3_find(const Block3Grid *g, Sint32 cx, Sint32 cz);

/* Column slot 'slot' (0 .. cfg.columns - 1), or NULL when it is free or out of range. */
const Block3Column *block3_column(const Block3Grid *g, Uint32 slot);

/* Section 'sy' (0 at the bottom) of column slot 'slot', or NULL. */
const Block3Section *block3_section(const Block3Grid *g, Uint32 slot, Uint32 sy);

/* Why a load did or did not happen. */
typedef enum Block3Load {
    BLOCK3_LOADED = 0,
    BLOCK3_ALREADY_LOADED,   /* that column is in the grid already: nothing changed */
    BLOCK3_OUT_OF_RANGE,     /* its position is outside BLOCK3_COLUMN_MIN .. MAX */
    BLOCK3_NO_ROOM,          /* no free column slot, or not enough pages (refused_columns) */
    BLOCK3_WRONG_SHAPE,      /* a blob or draft of another height (y_min or sections) */
    BLOCK3_WRONG_VERSION,    /* a blob of another layout version */
    BLOCK3_BAD_BLOB,         /* a blob damaged or cut short: its sizes or its hash do not hold */
} Block3Load;

/* Unloads column (cx, cz): its slot and pages go back to the pools, its
 * neighbours are stamped. False when it is not loaded or is pinned. Save an
 * edited column first (its flags say). */
bool block3_column_unload(Block3Grid *g, Sint32 cx, Sint32 cz);

/* Pins and unpins column slot 'slot' for a reader on a job (see Threads). */
void block3_pin(Block3Grid *g, Uint32 slot);
void block3_unpin(Block3Grid *g, Uint32 slot);

/* ---- A column as plain cells (a DRAFT) ----------------------------------------------- */

/* A whole column, one Block3Cell a cell, no packing: what a generator fills
 * (on a job), and what block3_column_read copies a column out to. 512 KB
 * (BLOCK3_MAX_SECTIONS sections), so never on a stack: a static, or one per
 * job worker. cell[sy][block3_index(lx, ly, lz)]. */
typedef struct Block3Draft {
    Sint32     cx, cz;      /* the column's position */
    Sint32     y_min;       /* its height, as the grid's config */
    Uint32     sections;
    Block3Cell cell[BLOCK3_MAX_SECTIONS][BLOCK3_SECTION_CELLS];
} Block3Draft;

/* Starts a draft of column (cx, cz) for a grid of 'cfg': every cell air. */
void block3_draft_begin(Block3Draft *d, const Block3Config *cfg, Sint32 cx, Sint32 cz);

/* The cell at (lx, y, lz) of a draft: lx, lz 0..15 across the column, y a
 * world height. Outside: ignored (set) or air (get). */
void block3_draft_set(Block3Draft *d, Uint32 lx, Sint32 y, Uint32 lz, Block3Cell cell);
Block3Cell block3_draft_get(const Block3Draft *d, Uint32 lx, Sint32 y, Uint32 lz);

/* Loads a column from a draft (main thread). 'edited': whether the column
 * differs from its generator's (false for a generator's draft). The column's
 * sections are stamped, its neighbours' facing sections too. */
Block3Load block3_column_load_draft(Block3Grid *g, const Block3Draft *d, bool edited);

/* Copies loaded column (cx, cz) out to a draft. False when it is not loaded. */
bool block3_column_read(const Block3Grid *g, Sint32 cx, Sint32 cz, Block3Draft *out);

/* ---- Sections and regions --------------------------------------------------------------- */

/* All 4096 cells of a section, unpacked, in block3_index order. */
void block3_section_read(const Block3Grid *g, Uint32 slot, Uint32 sy, Block3Cell out[BLOCK3_SECTION_CELLS]);

/* Writes all 4096 cells of a section (an edit). The number of cells that
 * changed, or -1 when it needed pages the pool does not have (unchanged). */
int block3_section_write(Block3Grid *g, Uint32 slot, Uint32 sy, const Block3Cell in[BLOCK3_SECTION_CELLS]);

/* Fills the box of cells lo .. hi (both corners inside it) with 'cell' (an
 * edit). Whole sections become one value at once. Cells outside the height
 * or in columns not loaded are left. The number of cells changed; cells that
 * needed pages the pool does not have stay and are counted in refused_cells. */
Sint64 block3_fill(Block3Grid *g, Block3Pos lo, Block3Pos hi, Block3Cell cell);

/* Copies the box lo .. hi out to 'out', x fastest, then z, then y
 * (out[((y - lo.y) * depth + (z - lo.z)) * width + (x - lo.x)]); 'cap' is
 * out's length in cells. False (nothing written) when the box is empty or
 * bigger than 'cap'. Cells outside as block3_get gives them. */
bool block3_copy_out(const Block3Grid *g, Block3Pos lo, Block3Pos hi, Block3Cell *out, size_t cap);

/* Writes the box lo .. hi from 'in' (laid out as block3_copy_out's), an edit.
 * The number of cells changed (cells outside the height or unloaded left). */
Sint64 block3_copy_in(Block3Grid *g, Block3Pos lo, Block3Pos hi, const Block3Cell *in, size_t count);

/* A column and its eight neighbours, found once on the main thread so a job
 * can read them without the table: slot[(dz + 1) * 3 + (dx + 1)], -1 where
 * not loaded. */
typedef struct Block3Near {
    Sint32 cx, cz;
    Sint32 slot[9];
} Block3Near;

/* Finds column (cx, cz) and its neighbours (main thread). */
Block3Near block3_near(const Block3Grid *g, Sint32 cx, Sint32 cz);

/* Section 'sy' of near->cx, cz with a border one cell deep from the 26
 * sections round it: out[((y + 1) * 18 + (z + 1)) * 18 + (x + 1)] for x, y, z
 * from -1 to 16 (what a mesher and a light spreader read). Safe on a job
 * while those columns are pinned and not edited (see Threads). */
void block3_near_padded(const Block3Grid *g, const Block3Near *near, Uint32 sy, Block3Cell out[BLOCK3_PADDED_CELLS]);

/* ---- The dirty record ---------------------------------------------------------------- */

/* The epoch now, and moves the clock on: what changes after this call is
 * stamped later than the number returned. */
Uint32 block3_mark(Block3Grid *g);

/* One changed section. */
typedef struct Block3Change {
    Uint32 slot;    /* its column's slot */
    Sint32 cx, cz;  /* its column's position */
    Uint32 sy;      /* the section, 0 at the bottom */
    bool   cells;   /* its own cells changed (or its column was loaded) */
    bool   near;    /* a cell across its border changed (or a neighbour came or went) */
} Block3Change;

/* The next section stamped later than 'since', after '*cursor' (start it at
 * 0; it is moved on). False when there are no more. In slot order, then
 * from the bottom up. */
bool block3_next_change(const Block3Grid *g, Uint32 since, Uint32 *cursor, Block3Change *out);

/* ---- Hashes and memory ----------------------------------------------------------------- */

/* The loaded world's hash: every loaded column, its position and its cells.
 * The same cells in the same columns give the same number, whatever order
 * they were loaded and edited in. Kept up to date: costs nothing to read. */
Uint64 block3_hash(const Block3Grid *g);

/* What the grid holds now, counted (for a readout; it walks every section). */
typedef struct Block3Usage {
    Uint32 columns;          /* loaded */
    Uint32 sections;         /* in loaded columns */
    Uint32 by_bits[6];       /* sections at 0, 1, 2, 4, 8, 16 bits */
    Uint32 pages;            /* pages in use */
    Uint64 bytes;            /* headers of loaded columns and sections, and their pages */
    Uint64 filled;           /* cells that are not air */
} Block3Usage;

Block3Usage block3_usage(const Block3Grid *g);

/* The pages a section at 'bits' holds (0, 1, 2, 4, 10 or 16). */
Uint32 block3_section_pages(Uint32 bits);
