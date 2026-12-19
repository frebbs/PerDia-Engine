/* =============================================================================
 * physics/blocklight3d.h: light in a block grid: the light of the sky and the
 *                         light of glowing blocks, spread through the cells
 *                         and mended on every edit
 *
 * A block world (physics/block3d.h) needs to know how bright each empty cell
 * is: the mesher shades its faces by it, and a game's rules read it (things
 * that spawn only in the dark, things that burn in daylight). This file keeps
 * TWO LIGHTS a cell, each a whole number 0 (dark) to 15 (full):
 *
 *   SKY    15 in a cell OPEN to the sky: every cell from it straight up to
 *          the top of the world is clear (not opaque, dims 0: air, glass,
 *          flowers). Elsewhere it is what the neighbours pass on.
 *   BLOCK  given off by kinds that glow (Block3Kind.light: a lamp 15, a torch
 *          14), passed on the same way. One channel, no colour (coloured light
 *          is a later step).
 *
 * ---- The rule (the same for both) ----------------------------------------------
 *
 * Entering a cell costs 1 + its kind's dims (air 1, water with dims 2: 3); an
 * opaque kind, or one with dims 15, lets nothing in. A cell's light is the
 * larger of what it gives off itself (its SOURCE) and the best a neighbour
 * passes on (the neighbour's light minus this cell's cost):
 *
 *     L(c) = max( source(c), max over the 6 neighbours n of L(n) - cost(c) )
 *
 * and in a cell that lets nothing in, L(c) = source(c). The sky's source is
 * 15 in an open cell; a cell of the top layer that is not open still sees the
 * sky above the world and takes 15 - cost from it. Below the world, and in a
 * column whose light is not in yet (or not loaded), there is no light.
 * The light is the SMALLEST set of numbers that keeps this rule everywhere
 * (its least fixed point): light that has a source somewhere. So it depends
 * only on the cells, never on the order in which columns came or edits were
 * made, and a brute-force sweep of the rule over a region (the tests' way)
 * gives the very same bytes.
 *
 * Under a roof the sky's light falls by one a cell from the roof's edge; a
 * lamp of 14 in open air lights a diamond (a ball counted in steps along the
 * axes) out to 13 cells:
 *
 *          sky  15 15 15 15 15 15         .  .  .  .  .  .  .
 *     roof  ##  ## ## ## 15 15 15         .  .  .  1  .  .  .      a lamp of 4,
 *           11  12 13 14 15 15 15         .  .  1  2  1  .  .      seen from
 *     ground##  ## ## ## ## ## ##         .  1  2  3  2  1  .      above
 *                                         1  2  3  4  3  2  1
 *
 * ---- Spreading it: the FLOOD FILL ---------------------------------------------
 *
 * Light is spread BREADTH FIRST through a QUEUE of cells (a ring of numbers,
 * first in first out): set each source to its value and put it in the queue;
 * then, while the queue is not empty, take a cell out, and for each neighbour
 * that its light minus the neighbour's cost would raise, raise the neighbour
 * and put it in the queue. Each cell is looked at a few times at most; light
 * never travels further than 14 cells, so the work is local. The sky's open
 * cells are found by a COLUMN HEIGHT, 'top' for each (x, z): the lowest cell
 * from which everything up is clear. Cells at or above it are 15 at once, no
 * queue needed: only the edges of the open air are put in the queue.
 *
 * ---- Mending it on an edit: the TWO QUEUES ------------------------------------
 *
 * Adding light is easy (raise and spread). Taking it away is not: a cell does
 * not know which of its neighbours its light came from. So a mend runs two
 * queues, the REMOVE queue first (the "drop" ring) and then the ADD queue
 * (the "raise" ring):
 *
 *   1. The changed cell had light v: it is set to 0 and put in the remove
 *      queue with v. Taking a cell (with its old v) out of it: a neighbour
 *      whose light is above 0 and below v MAY have had it from this cell: it
 *      is set to 0 too and put in the remove queue with its own old value. A
 *      neighbour at v or above did not get its light from here: it is a
 *      SURVIVOR, and goes in the add queue to shine back into the dark.
 *      A source set to 0 on the way (a lamp, an open cell) takes its own
 *      light again at once and goes in the add queue.
 *   2. The add queue then spreads as at load, filling the hole from its
 *      edges and from the sources in it.
 *
 *     a lamp of 4 taken away:   remove:  4 3 2 1  ->  0 0 0 0   (all were below 4)
 *     beside a lamp of 3:       3 is not below 2: a survivor; it lights 2 1 0 again
 *
 * Opening a hole in a roof is the same: the cells that became open take 15
 * and go in the add queue; closing it puts the cells that stopped being open
 * in the remove queue with their 15. Each step of either queue is one CELL
 * STEP; a tick does at most 'budget' of them (the remove queue first) and the
 * rest waits for the next tick.
 *
 * ---- When a column's light is worked out, and why the same on every run -------
 *
 * The light is GAME STATE: a game's rules read it. So it must be the same at
 * every tick whatever the machine and however jobs are scheduled. The rule:
 *   - A column's OWN light (worked out from its own cells alone, as if its
 *     neighbours were dark) is a pure function of its cells. It may be
 *     worked out on a job (core/jobs.h) or on the main thread: the bytes are
 *     the same. It goes into the light at a FIXED TICK: the tick after
 *     blocklight3_column_loaded plus cfg.delay. A late job is waited for;
 *     one not started is cancelled and the work done on the main thread; a
 *     column edited meanwhile is worked out again on the main thread.
 *   - Everything else runs on the MAIN thread, in a fixed order, inside
 *     blocklight3_tick within 'budget' cell steps: joining a column's light
 *     to its neighbours' across its borders (JOINING), and the mends of
 *     edits. A budget in steps, not in time, so the cut falls at the same
 *     place on every machine.
 * The same calls at the same ticks therefore give the same light bytes at
 * every tick, with any number of workers and however late the jobs run
 * (tests/test_blocklight3d_flow.c checks 0, 1, 4 and 8 workers with
 * injected delays; core/jobs.h runs at most 8).
 *
 * WHAT A RULE MAY TRUST (blocklight3_ready): light reaches at most 14 cells,
 * so a column's light depends on its own cells and its 8 neighbours' alone.
 * A column is READY when it and its 8 neighbours are loaded, their own light
 * is in, their borders are joined, and no queued step lies in any of the 9:
 * then its light is the true light of the world and stays so until an edit.
 * A world that loads a ring of columns round a player (B3) keeps the player's
 * column and those round it ready by keeping its inner radius loaded and lit
 * one column wider than the area its rules read.
 *
 * WHAT A PLAYER SEES while a mend is spread over ticks: the remove queue runs
 * first, so a cell that should go dark keeps its old light for at most
 * (cells to remove / budget) ticks; then the hole fills again from its edges,
 * so the light is too DARK, never too bright, until the add queue is done.
 * Measured at -O2 (tests/test_blocklight3d_measure.h): a torch placed or
 * taken away in a cave is about 1 500 steps (under 0.1 ms), done within the
 * tick; the worst case, a cavern 480 cells tall and three columns wide
 * opened to the sky through a shaft (or closed again), is about 200 000
 * steps (5 ms): four ticks at the default budget, during which, when it is
 * closed, the old light lingers in the cavern.
 *
 * ---- Where the bytes are (one block, no pointers) -------------------------------
 *
 * Like the grid, everything is in ONE block of the caller's,
 * BLOCKLIGHT3_BYTES(...) bytes long, named by numbers, never by pointers, so
 * a copy of the block is a working light (a snapshot, a replay). It is KEYED
 * BY THE GRID'S COLUMN SLOTS: the light of section sy of the column in grid
 * slot s is section s * sections + sy here. Each section holds its light as
 * ONE BYTE A CELL (sky in the high four bits, block in the low four: see
 * BLOCKLIGHT3_BYTE) in a 4 KB PAGE from a pool, or, when every cell has the
 * same byte, no page at all (the byte is kept in the section's header): open
 * sky (0xF0) and solid rock or a cave no light reaches (0x00) cost nothing.
 * A section that becomes one value again gives its page back (a little
 * at a time, when the queues are empty). Measured with tests/
 * test_blocklight3d.c's measure(): see its printed line.
 *
 * Pools refuse cleanly: a column whose light needs more pages than are free
 * (keeping cfg.reserve back for mends) is put off and tried again later,
 * counted in refused_columns, and stays not ready. A mend that needs a page
 * when none is left cannot write its light, so that column may hold light
 * that is too bright: it is counted (starved), and once the queues are empty
 * it is taken out as an unload takes a column out (the light it gave its
 * neighbours taken away, its pages back) and lit again as at load (put off
 * while pages are short): too dark for a while, never too bright, never
 * ready meanwhile. A queue that fills is never allowed to give a wrong
 * result either: it is counted (overflows) and every column is lit again
 * from its cells, as at load.
 *
 * NOT SAVED: the light is a function of the cells and the kinds, so it is
 * worked out again when a column loads (a few hundred microseconds a column
 * on a job). Saving it would add a byte a cell to every save and be wrong
 * the day a kind's light or dims changes.
 *
 * Threads: everything here is the main thread's but the job that works out a
 * column's own light (it reads that column, pinned with block3_pin, and its
 * own scratch). A game edits a column through blocklight3_set, which first
 * waits for a job reading that column; a raw grid write (block3_fill and the
 * rest) is followed by blocklight3_changed, and a column a job may be
 * reading is made safe first with blocklight3_work_hold.
 *
 * Limits: up to BLOCKLIGHT3_MAX_COLUMNS column slots (a queue entry holds a
 * slot in 13 bits); the grid's height (up to 64 sections); 4096 kinds.
 *
 * Example (from labs/game/lab_block_light.c):
 *     const BlockLight3Config lcfg = blocklight3_config(cgrid(s), LAB_KIND_COUNT, LAB_LIGHT_PAGES, LAB_QUEUE);
 *     if (!blocklight3_init(light(s), sizeof s->light_store, &lcfg, KINDS)) return;
 *     blocklight3_column_loaded(light(s), &g_work, grid(s), cx, cz);
 *     blocklight3_settle(light(s), &g_work, grid(s), 100000);
 *     ...
 *     if (blocklight3_set(L, &g_work, g, c.x, c.y, c.z, put)) s->placed++;
 *     blocklight3_tick(L, &g_work, g);
 *     const float seen = blocklight3_seen(blocklight3_level(L, g, c.x, c.y, c.z), v.daylight);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "core/jobs.h"
#include "physics/block3d.h"
#include "physics/block3d_kinds.h"
#include "render3d/math3d.h"   /* Vec3 */

/* The fixed sizes. */
enum {
    BLOCKLIGHT3_FULL = 15,                /* the brightest light */
    BLOCKLIGHT3_MAX_COLUMNS = 8192,       /* column slots a light can key (13 bits of a queue entry) */
    BLOCKLIGHT3_MIN_QUEUE = 4096,         /* the smallest queue: one border of a column joined at a time fits */
    BLOCKLIGHT3_PAGE_BYTES = 4096,        /* one section's light, a byte a cell */
    BLOCKLIGHT3_JOBS = 8,                 /* columns worked out on jobs at once (a scratch each) */
    BLOCKLIGHT3_DEFAULT_BUDGET = 65536,   /* cell steps a tick (about 1 ms at -O2) */
};

/* A section whose light is one value has no page: its page number is this. */
#define BLOCKLIGHT3_UNIFORM 0xFFFFFFFFu

/* One cell's light as a byte: sky in the high four bits, block in the low. */
#define BLOCKLIGHT3_BYTE(sky, block) ((Uint8)((((Uint32)(sky) & 15u) << 4) | ((Uint32)(block) & 15u)))
static inline Uint32 blocklight3_sky_of(Uint8 b) { return (Uint32)b >> 4; }
static inline Uint32 blocklight3_block_of(Uint8 b) { return (Uint32)b & 15u; }

/* Where a column's light stands (BlockLight3Column.state). */
typedef enum BlockLight3State {
    BLOCKLIGHT3_ABSENT = 0,    /* not loaded, or the light was not told */
    BLOCKLIGHT3_WAITING = 1,   /* loaded; its own light goes in at tick 'due' */
    BLOCKLIGHT3_LIT = 2,       /* its light is in (its borders may still be joining) */
} BlockLight3State;

/* A column's flags. */
enum {
    BLOCKLIGHT3_PUT_OFF = 1u << 0,   /* its light was put off for want of pages (counted once) */
    BLOCKLIGHT3_STARVED = 1u << 1,   /* a write of its light found no page: it is lit again once the queues are empty */
};

/* The join cursor of a column whose borders are all joined. */
#define BLOCKLIGHT3_JOINED 0xFFFFFFFFu

/* What a light is: the grid's shape, the pools, the budget. Make one with
 * blocklight3_config and change budget, delay or reserve if the game wants. */
typedef struct BlockLight3Config {
    Uint32 columns;    /* the grid's column slots (the light is keyed by them) */
    Uint32 sections;   /* the grid's sections a column */
    Sint32 y_min;      /* the grid's lowest y */
    Uint32 kinds;      /* kinds in the table given to blocklight3_init */
    Uint32 pages;      /* 4 KB pages for sections whose light is not one value */
    Uint32 reserve;    /* pages a column's light may not take: kept for mends */
    Uint32 queue;      /* entries in each of the two queues (at least BLOCKLIGHT3_MIN_QUEUE) */
    Uint32 budget;     /* cell steps a tick (the queues' work and the joins) */
    Uint32 delay;      /* ticks after blocklight3_column_loaded's tick that a column's light goes in */
    Uint32 reserved;   /* 0 */
} BlockLight3Config;

/* One section's light (the light's own: read it through the calls). */
typedef struct BlockLight3Section {
    Uint64 hash;           /* its cells' share of the light's hash */
    Uint32 page;           /* its page, or BLOCKLIGHT3_UNIFORM: every cell holds 'uniform' */
    Uint32 version;        /* the grid's epoch when its own light last changed */
    Uint32 near_version;   /* ... when light just across its border changed */
    Uint8  uniform;        /* every cell's byte, at BLOCKLIGHT3_UNIFORM */
    Uint8  reserved[3];
} BlockLight3Section;

/* One column's light, at the grid's slot (the light's own). */
typedef struct BlockLight3Column {
    Sint32 cx, cz;          /* its position, in columns */
    Uint32 state;           /* a BlockLight3State */
    Uint32 due;             /* WAITING: the tick its own light goes in */
    Uint32 edit_seen;       /* the grid column's edit_version when its cells were read */
    Uint32 pending;         /* queue entries in it now */
    Uint32 join;            /* LIT: the next border slab to join, BLOCKLIGHT3_JOINED when done */
    Uint32 flags;           /* BLOCKLIGHT3_PUT_OFF */
    Sint32 near[9];         /* the slots of it and its 8 neighbours known to the light, (dz+1)*3+(dx+1); -1 none */
    Uint32 version;         /* the latest stamp of any of its sections (either kind) */
    Uint16 top[256];        /* for each (x, z), z * 16 + x: the lowest open cell, counted from y_min (0 .. height) */
} BlockLight3Column;

/* The light: the header at the start of the caller's block. Read the counts
 * freely; change nothing but through the calls. */
typedef struct BlockLight3 {
    Uint32            magic;          /* BLOCKLIGHT3_MAGIC once made */
    Uint32            reserved0;
    Uint64            bytes;          /* the block's size */
    BlockLight3Config cfg;
    Uint64            at_info;        /* byte offsets of the arrays, from the block's start */
    Uint64            at_columns;
    Uint64            at_sections;
    Uint64            at_free;
    Uint64            at_pages;
    Uint64            at_raise;
    Uint64            at_drop;
    Uint64            at_drop_value;
    Uint64            hash;           /* every lit cell's light, summed by place: the same light gives the same number */
    Uint64            steps;          /* cell steps, ever */
    Uint32            tick;           /* the light's clock: blocklight3_tick moves it on */
    Uint32            pages_free;
    Uint32            raise_head, raise_count;   /* the add queue (a ring) */
    Uint32            drop_head, drop_count;     /* the remove queue (a ring) */
    Uint32            raise_peak, drop_peak;     /* the most either held, ever */
    Uint32            columns_lit, columns_waiting;
    Uint32            joins_waiting;  /* lit columns whose borders are not all joined */
    Uint32            join_from;      /* no column below this slot has a join waiting */
    Uint32            collapse_at;    /* where the search for sections to give pages back stands */
    Uint32            overflowing;    /* 1: a queue filled this tick; every column is lit again */
    Uint32            last_steps;     /* cell steps in the last tick */
    Uint32            last_dropped;   /* cells taken to 0 by the remove queue in the last tick */
    Uint32            last_raised;    /* cells raised in the last tick */
    Uint32            edits;          /* cells changed through blocklight3_set or _changed, ever */
    Uint32            overflows;      /* queues that filled, ever (each re-lit everything) */
    Uint32            refused_columns;/* columns put off for want of pages, ever */
    Uint32            starved;        /* light writes that found no page, ever (their columns were lit again) */
    Uint32            inline_columns; /* columns worked out on the main thread (no job, not started, or edited) */
    Uint32            job_columns;    /* columns whose light came from a job */
    Uint32            starving;       /* 1: a column lost a write for want of a page (BLOCKLIGHT3_STARVED) */
} BlockLight3;

#define BLOCKLIGHT3_MAGIC 0x3354474Cu   /* "LGT3" in memory: made */

/* Byte counts of the block's parts, rounded up to 8 bytes (constant
 * expressions, so a static array can be sized with them). */
#define BLOCKLIGHT3_ROUND8_(n) ((((size_t)(n)) + 7u) & ~(size_t)7u)
#define BLOCKLIGHT3_BYTES(columns, sections, kinds, pages, queue)                                             \
    (BLOCKLIGHT3_ROUND8_(sizeof(BlockLight3)) + BLOCKLIGHT3_ROUND8_(sizeof(Uint16) * (size_t)(kinds)) +       \
     BLOCKLIGHT3_ROUND8_(sizeof(BlockLight3Column) * (size_t)(columns)) +                                    \
     BLOCKLIGHT3_ROUND8_(sizeof(BlockLight3Section) * (size_t)(columns) * (size_t)(sections)) +              \
     BLOCKLIGHT3_ROUND8_(sizeof(Uint32) * (size_t)(pages)) + (size_t)BLOCKLIGHT3_PAGE_BYTES * (size_t)(pages) + \
     BLOCKLIGHT3_ROUND8_(sizeof(Uint32) * (size_t)(queue)) * 2u + BLOCKLIGHT3_ROUND8_((size_t)(queue)))

/* ---- Making a light ------------------------------------------------------------- */

/* A config for grid 'g' (its slots, height), a kinds table of 'kinds'
 * entries, 'pages' pages and queues of 'queue' entries; budget
 * BLOCKLIGHT3_DEFAULT_BUDGET, delay 1, reserve pages / 16 (at least 1). */
BlockLight3Config blocklight3_config(const Block3Grid *g, Uint32 kinds, Uint32 pages, Uint32 queue);

/* The block's size for 'cfg' (BLOCKLIGHT3_BYTES). */
size_t blocklight3_bytes(const BlockLight3Config *cfg);

/* Makes an empty light in the block at 'L', 'bytes' long (at least
 * blocklight3_bytes(cfg); aligned to 8 bytes), reading what it needs of the
 * kinds table (light, dims, sight: kept in the block, so the table may go).
 * False, and nothing made, when the config is out of range, the block too
 * small or the table wrong (logged). */
bool blocklight3_init(BlockLight3 *L, size_t bytes, const BlockLight3Config *cfg, const Block3Kind *kinds);

/* ---- The work beside it (not game state) -------------------------------------------- */

/* The scratch one column's own light is worked out in: its cells, its light,
 * a queue and a flag a cell, the kinds and the column heights. */
#define BLOCKLIGHT3_SCRATCH_BYTES(sections) ((size_t)8192u + 512u + (size_t)(sections) * BLOCK3_SECTION_CELLS * 8u)

/* One column being worked out on a job (the work's own). */
typedef struct BlockLight3Job {
    const Block3Grid *grid;      /* BORROWED: read on the job, the column pinned */
    Uint8            *scratch;   /* BORROWED: this job's part of the work's scratch */
    Sint32            jobs_slot; /* its slot in the Jobs, -1: none */
    Uint32            slot;      /* the column's grid slot */
    Sint32            cx, cz;
    Uint32            edit_seen; /* the column's edit_version when the job read it */
    Uint32            sections, kinds;
    Uint32            delay_ns;  /* tests: the job sleeps this long first */
    bool              busy;
} BlockLight3Job;

/* What a light needs beside its block to work out columns: a job queue (or
 * none) and scratch memory. NOT game state: it holds pointers and jobs in
 * flight; a light copied or replayed is given a work made afresh, and gives
 * the same bytes (a column whose job is not found is worked out on the main
 * thread). Owned by the caller (a static, or a field of something
 * long-lived); the scratch is borrowed (BLOCKLIGHT3_SCRATCH_BYTES(sections)
 * for the main thread, and one more for each job wanted, up to
 * BLOCKLIGHT3_JOBS). */
typedef struct BlockLight3Work {
    Jobs          *jobs;          /* BORROWED: NULL, every column on the main thread */
    Uint8         *scratch;       /* BORROWED */
    size_t         scratch_bytes; /* one scratch's size */
    Uint32         sections;
    Uint32         count;         /* job records in use: 0 .. BLOCKLIGHT3_JOBS */
    Uint32         test_delay_ns; /* tests: each job sleeps up to this long, so jobs finish late and out of order */
    Uint32         test_counter;
    BlockLight3Job job[BLOCKLIGHT3_JOBS];
} BlockLight3Work;

/* Makes a work for a grid of 'sections' sections: 'scratch' is 'bytes' long
 * (at least one scratch: then every column is worked out on the main
 * thread); 'jobs' may be NULL. False when the scratch is too small. */
bool blocklight3_work_init(BlockLight3Work *w, Jobs *jobs, void *scratch, size_t bytes, Uint32 sections);

/* Waits for every job of the work, unpins their columns and drops their
 * results (the columns are then worked out on the main thread when due).
 * Call it before the grid or the light is thrown away or replaced. */
void blocklight3_work_finish(BlockLight3Work *w, Block3Grid *g);

/* Makes column (cx, cz) safe to write raw: waits for a job reading it (its
 * result is dropped). blocklight3_set does this itself. */
void blocklight3_work_hold(BlockLight3Work *w, Block3Grid *g, Sint32 cx, Sint32 cz);

/* ---- Columns coming and going (B3's events) ------------------------------------------- */

/* Column (cx, cz) was loaded into the grid: its own light is started (on a
 * job if the work has one free) and goes in at tick + delay + 1 (the next
 * blocklight3_tick when delay is 0). Nothing when it is not in the grid. */
void blocklight3_column_loaded(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Sint32 cx, Sint32 cz);

/* Column (cx, cz) is about to be unloaded from the grid (call it BEFORE
 * block3_column_unload: a job may have the column pinned). The queues are
 * run to the end, the light it gave its neighbours is taken away (the
 * remove queue, run by later ticks) and its pages go back. */
void blocklight3_column_unloading(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Sint32 cx, Sint32 cz);

/* ---- Ticks ---------------------------------------------------------------------------- */

/* Once a tick, after the tick's loads and edits: the clock moves on, the
 * columns due take their light (in slot order), then up to cfg.budget cell
 * steps of the queues and the joins. */
void blocklight3_tick(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g);

/* Nothing is waiting: no column's light is due, no join, no queued step. */
bool blocklight3_idle(const BlockLight3 *L);

/* Ticks until idle (a loading screen, a test), at most 'max_ticks' ticks;
 * the number of ticks run. Columns put off for want of pages do not count. */
Uint32 blocklight3_settle(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Uint32 max_ticks);

/* ---- Edits ------------------------------------------------------------------------------- */

/* Sets one cell (block3_set) and mends the light round it: the steps are
 * queued now and run by the next ticks. block3_set's answer. */
bool blocklight3_set(BlockLight3 *L, BlockLight3Work *w, Block3Grid *g, Sint32 x, Sint32 y, Sint32 z, Block3Cell cell);

/* The cells of the box lo .. hi were written raw (block3_fill, block3_copy_in,
 * block3_section_write): every cell in it is mended as changed. */
void blocklight3_changed(BlockLight3 *L, const Block3Grid *g, Block3Pos lo, Block3Pos hi);

/* ---- Reading it ---------------------------------------------------------------------------- */

/* A cell's two lights, 0 .. 15. */
typedef struct BlockLight3Value {
    Uint8 sky, block;
} BlockLight3Value;

/* A cell's two lights as 0 .. 1, the form a spawner's light callback takes
 * (systems/spawn3d.h's Spawn3Light has the same two fields): the sky's is
 * how open the place is to the sky, NOT multiplied by the hour. */
typedef struct BlockLight3Level {
    float sky, block;
} BlockLight3Level;

/* The light of cell (x, y, z): above the world the open sky (15, 0), below it
 * and in a column not lit (0, 0). A column not ready may still change. */
BlockLight3Value blocklight3_get(const BlockLight3 *L, const Block3Grid *g, Sint32 x, Sint32 y, Sint32 z);

/* The same as 0 .. 1 (each divided by 15). */
BlockLight3Level blocklight3_level(const BlockLight3 *L, const Block3Grid *g, Sint32 x, Sint32 y, Sint32 z);

/* The light at a point in metres: the cell it is in. */
BlockLight3Level blocklight3_level_at(const BlockLight3 *L, const Block3Grid *g, Vec3 p);

/* What is seen by: the larger of the block light and the sky's times
 * 'daylight' (0 night .. 1 noon: systems/daylight.h's DayLight.daylight),
 * as the spawner reckons it. 0 .. 1. */
float blocklight3_seen(BlockLight3Level level, float daylight);

/* Whether column (cx, cz)'s light can be trusted by rules: it and its 8
 * neighbours lit and joined, with no queued step in any of them. */
bool blocklight3_ready(const BlockLight3 *L, const Block3Grid *g, Sint32 cx, Sint32 cz);

/* Section 'sy' of near->cx, cz's light with a border one cell deep, laid
 * out as block3_near_padded lays out cells (out[((y + 1) * 18 + (z + 1)) *
 * 18 + (x + 1)]): what a mesher reads with the cells. Above the world 0xF0,
 * below it and in a column not lit 0. Main thread (copy it to a job). */
void blocklight3_near_padded(const BlockLight3 *L, const Block3Near *near, Uint32 sy, Uint8 out[BLOCK3_PADDED_CELLS]);

/* The next section whose light was stamped later than 'since' (a mark of
 * the GRID's, block3_mark: one mark covers cells and light), after '*cursor'
 * (start at 0). 'cells': its own light changed; 'near': light across its
 * border did. In slot order, then from the bottom up. */
bool blocklight3_next_change(const BlockLight3 *L, Uint32 since, Uint32 *cursor, Block3Change *out);

/* The light's hash (BlockLight3.hash): a sum over lit cells of a mix of the
 * cell's place and its byte. The same light in the same places gives the
 * same number whatever order the columns came in. Costs nothing to read. */
Uint64 blocklight3_hash(const BlockLight3 *L);

/* What the light holds now, counted (for a readout; it walks every section). */
typedef struct BlockLight3Usage {
    Uint32 columns_lit;
    Uint32 sections;     /* in lit columns */
    Uint32 uniform;      /* ... of them one value (no page) */
    Uint32 pages;        /* pages in use */
    Uint64 bytes;        /* the block's size */
    Uint32 queued;       /* steps waiting in the two queues */
    Uint32 reserved;
} BlockLight3Usage;

BlockLight3Usage blocklight3_usage(const BlockLight3 *L);
