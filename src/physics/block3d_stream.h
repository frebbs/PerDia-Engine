/* =============================================================================
 * physics/block3d_stream.h: a block world without an edge: the columns round
 *                           a few points kept loaded as the points move
 *                           (a STREAMER)
 *
 * A block grid (physics/block3d.h) holds the columns that are loaded now.
 * The streamer decides WHICH: round each POINT a game names (a player, a
 * camera) it keeps a RING of columns loaded, a disc 'radius' columns across
 * its middle; columns coming into a ring are made and loaded, nearest first;
 * columns that fall behind are unloaded, edited ones saved first.
 *
 *          . . . o o o . . .        o  loaded, inside the ring (radius)
 *          . o o o o o o o .        k  loaded, outside the ring but inside
 *          o o o o o o o o k           'radius + keep': kept, so a player
 *          o o o o P o o o k           pacing the ring's edge does not load
 *          o o o o o o o o k           and unload one row over and over
 *          . o o o o o o o .        P  the point, moving east
 *          . . . o o o . . .
 *
 * ---- Where a column comes from ---------------------------------------------------
 *
 * A column wanted and not loaded gets a REQUEST. Its WORK runs off the
 * frame: the store (physics/block3d_store.h) is asked for its blob; if the
 * store has it (it was edited and saved), a job checks the blob
 * (block3_blob_check_seen); if not, a job makes it with the game's
 * generator, a pure function of the seed and the column's position
 * (physics/block3d_gen.h), packs it and checks it. The finished blob waits
 * in the work's buffer until the main thread loads it, which, the blob
 * checked on the job, costs a few microseconds (block3_column_load_seen).
 *
 * ---- THE RULE THAT KEEPS A WORLD THE SAME ON EVERY RUN --------------------------
 *
 * The grid is World state: a walker reads its cells, a body stands on them,
 * the World's hash sums them (block3_hash). So WHICH columns are loaded at a
 * tick must not depend on how fast the jobs ran, or two runs of the same
 * inputs part the moment a slow job leaves a hole in one. The rule:
 *
 *     What is loaded after block3_stream_step at tick T is a function of the
 *     points' positions up to T alone. Job speed changes only how long a
 *     step takes, never what it does.
 *
 * In STRICT mode (the default, for a World) each step:
 *   1. unloads every loaded column outside 'radius + keep' of every point
 *      (in slot order; an edited one is saved first);
 *   2. walks the wanted columns nearest first (by the squared distance in
 *      columns from the nearest point's priority centre, ties by cz then cx)
 *      and, for each not loaded: gives it a request stamped with this tick if
 *      it has none; loads it NOW if it is within 'must' of a point, or if it
 *      is due (its request is at least 'lead' ticks old) and fewer than
 *      'loads_per_tick' columns were loaded this step. A column due whose
 *      work is not finished is WAITED FOR (its job taken back and run here if
 *      no worker has started it, its store read flushed): the step takes
 *      longer, the World does not change.
 *   3. drops requests whose columns left every ring.
 * So the columns within 'must' of a point are always loaded when the step
 * returns (a simulation that reads only there never meets a hole), and the
 * rest fill in nearest first at 'loads_per_tick' a tick, 'lead' ticks after
 * they were first wanted, on every run alike. 'lead' is the time the jobs are
 * given: on a machine that keeps up, no step ever waits (the counts say).
 * A point that moves faster than 'loads_per_tick' can fill shows a lag at
 * its ring's edge, the same lag on every run; block3_stream_ready says
 * whether a point's ring is whole.
 * Eviction (a full pool) follows the same rule: the loaded column farthest
 * from every point goes first, pinned or not (see the hooks).
 *
 * LOOSE mode (a viewer, a host: nothing simulated from the cells): no lead
 * and no waiting; each step loads the columns whose work has finished,
 * nearest first, up to 'loads_per_tick' and 'loose_ms' of main-thread time.
 * Faster to fill, and NOT the same on every run.
 *
 * ---- Edits kept --------------------------------------------------------------------
 *
 * A column with BLOCK3_EDITED and edits since it was last saved is written
 * to the store before it is unloaded. block3_stream_save_begin starts a save
 * point (the edited columns are written a few a step: block3_stream_save_
 * done says when all are with the store); block3_stream_save_all writes
 * them all and flushes the store (quitting). A column never edited is just
 * dropped and made again from the seed when it is wanted.
 *
 * ---- Hooks for the mesher and the light (B4, B5) -----------------------------------
 *
 * A game or an engine system registers up to BLOCK3_STREAM_HOOKS hooks. In a
 * step they are called on the main thread, in this order:
 *   unloading(cx, cz, slot)  before a column is unloaded (and before it is
 *                            saved): drop what is kept for it, and FINISH OR
 *                            WAIT FOR the jobs that read it and unpin it
 *                            (block3_unpin) before returning: the unload
 *                            follows at once. Hooks in reverse order.
 *   loaded(cx, cz, slot, near) after a column is loaded; 'near' has bit k
 *                            set when neighbour k (k = (dz + 1) * 3 + dx + 1,
 *                            bit 4 its own) is loaded.
 *   whole(cx, cz, slot)      a loaded column's eight neighbours are all
 *                            loaded now (once each time it becomes so: for
 *                            the column loaded and each neighbour it made
 *                            whole), what a mesher waits for.
 *   settled()                every point's ring is whole and nothing is
 *                            requested (once each time it becomes so).
 * Cells changing, and a neighbour coming or going, are already in the grid's
 * own dirty record (block3_next_change: 'cells' and 'near' stamps): the hooks
 * say only what that record does not, a column's life.
 * A column still pinned after its unloading hooks is a hook's bug: it is not
 * unloaded that step (counted in pinned_unloads), so nothing deadlocks, and
 * the runs may part.
 *
 * ---- Threads: who touches what -----------------------------------------------------
 *
 * Every block3_stream_ call is the main thread's, and the grid, the store and
 * the hooks are touched only there. A job touches only its WORK (the column's
 * position, its buffer, its Block3BlobSeen), its worker's draft, and the
 * generator's parameters, which it only reads: they must not change while
 * the streamer runs. The main thread looks at a work only once the job
 * queue says the job is DONE (core/jobs.h: the atomic state is the fence),
 * and gives it a new job only then.
 *
 * ---- World state and what is not -----------------------------------------------------
 *
 * Block3StreamState is World state: the points, the tick, the requests with
 * the tick each was made, the counts that follow from them, and each grid
 * slot's save mark. The works, their buffers, the drafts, the job slots, the
 * waits and the times are machinery: they differ between runs and machines
 * and decide nothing (physics/block3d_stream.c says why).
 *
 * Ownership: the Block3Stream is the caller's; block3_stream_init allocates
 * its arrays and buffers ONCE (sizes in the notes of block3_stream_bytes);
 * nothing is allocated after; block3_stream_free waits for its jobs and frees
 * them. The grid, the store, the job queue and the generator's parameters
 * are BORROWED and must outlive it.
 *
 * Example (from labs/game/lab_block_stream.c):
 *     if (!block3_stream_init(&g_stream, &cfg, &gcfg)) return;
 *     (void)block3_stream_hook(&g_stream, &(Block3StreamHooks){ .loaded = on_loaded });
 *     ...
 *     block3_stream_point(&g_stream, 0, &(Block3StreamPoint){
 *         .x = (Sint32)SDL_floorf(s->x), .z = (Sint32)SDL_floorf(s->z), .ahead_x = (Sint32)(vx * AHEAD_SECONDS),
 *         .ahead_z = (Sint32)(vz * AHEAD_SECONDS), .radius = r, .keep = 2, .must = 1 });
 *     block3_stream_step(&g_stream, g_grid);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "core/jobs.h"
#include "physics/block3d.h"
#include "physics/block3d_blob.h"
#include "physics/block3d_gen.h"
#include "physics/block3d_store.h"

enum {
    BLOCK3_STREAM_POINTS = 8,          /* points at once (players, cameras) */
    BLOCK3_STREAM_HOOKS = 4,
    BLOCK3_STREAM_RADIUS_MAX = 64,     /* columns: a ring 2 km across */
    BLOCK3_STREAM_WORK_MAX = 128,      /* works (jobs and store reads) in flight */
    BLOCK3_STREAM_REQUESTS_MAX = 16384,
    BLOCK3_STREAM_JOBS = 32,           /* jobs of the queue's JOBS_MAX it holds at once: room is left for others */
};

/* STRICT: the same on every run (a World); LOOSE: as fast as it comes (a viewer). */
typedef enum Block3StreamMode { BLOCK3_STREAM_STRICT = 0, BLOCK3_STREAM_LOOSE } Block3StreamMode;

/* A point the rings follow. Positions in cells (a game rounds its own). */
typedef struct Block3StreamPoint {
    Sint32 x, z;          /* where it is */
    Sint32 ahead_x;       /* cells ahead of it (its velocity times a look-ahead): the ring is */
    Sint32 ahead_z;       /* ... filled nearest to x + ahead_x first; at most radius / 2 columns ahead */
    Uint32 radius;        /* columns: the disc loaded round it, 0 .. BLOCK3_STREAM_RADIUS_MAX */
    Uint32 keep;          /* columns more before a column behind it is unloaded */
    Uint32 must;          /* the disc of this radius round it is loaded before every step returns
                             (STRICT; 0: the column under it alone), <= radius */
    Uint32 live;          /* 1: in use (block3_stream_point sets it) */
} Block3StreamPoint;

/* A hook (see above). Any function may be NULL. */
typedef struct Block3StreamHooks {
    void *user;   /* BORROWED: handed back to each function */
    void (*unloading)(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot);
    void (*loaded)(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot, Uint32 near);
    void (*whole)(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot);
    void (*settled)(void *user, Block3Grid *g);
} Block3StreamHooks;

/* How the streamer works, set once (block3_stream_config gives the defaults). */
typedef struct Block3StreamConfig {
    Block3StreamMode   mode;
    Uint32             loads_per_tick;   /* columns loaded a step beyond 'must' (default 8) */
    Uint32             lead;             /* STRICT: ticks a request waits before it may load (default 6) */
    float              loose_ms;         /* LOOSE: main-thread milliseconds a step may spend loading (default 2) */
    Uint32             works;            /* works in flight, 1 .. BLOCK3_STREAM_WORK_MAX (default 32; a fast
                                            point wants loads_per_tick * (lead + 2)) */
    Uint32             requests;         /* requests at once, the largest wanted set (default 16384: a ring of radius 64 is 12,900) */
    size_t             blob_cap;         /* bytes of a work's buffer (default 128 KB; a bigger column is made on the main thread) */
    Uint32             saves_per_tick;   /* edited columns written a step during a save point (default 4) */
    Block3GenerateFn   generate;         /* the game's generator: a pure function of seed and position */
    const void        *params;           /* BORROWED: its parameters, unchanged while the streamer runs */
    Uint64             seed;
    const Block3Store *store;            /* BORROWED: where edited columns are kept (NULL: nowhere: edits lost on unload) */
    Jobs              *jobs;             /* BORROWED: the job queue (NULL or 0 workers: all on the main thread);
                                            it must stay made, unchanged, until block3_stream_free (a queue
                                            made again drops the streamer's waiting jobs) */
    void (*job_delay)(Sint32 cx, Sint32 cz, int worker);   /* tests: called in each job to slow it down; NULL */
} Block3StreamConfig;

/* One request: a column wanted and not yet loaded. */
typedef struct Block3StreamRequest {
    Sint32 cx, cz;
    Uint32 since;    /* the tick it was made */
    Uint32 reserved;
} Block3StreamRequest;

/* The streamer's World state (see above); its counts are read freely. */
typedef struct Block3StreamState {
    Block3StreamPoint points[BLOCK3_STREAM_POINTS];
    Uint32 tick;              /* steps taken */
    Uint32 request_count;     /* requests now */
    Uint32 loaded;            /* columns loaded, ever */
    Uint32 unloaded;          /* columns unloaded, ever (evictions included) */
    Uint32 evicted;           /* unloaded for room (the pool was full) */
    Uint32 refused;           /* loads the pool refused even after evicting (nothing farther to take) */
    Uint32 requests_full;     /* wanted columns given no request (the request table was full), ever */
    Uint32 saved;             /* columns written to the store, ever */
    Uint32 pinned_unloads;    /* unloads put off: still pinned after the hooks (a hook's bug) */
    Uint32 damaged;           /* blobs from the store that failed their check (made from the seed) */
    Uint32 settled;           /* 1: every ring whole and nothing requested */
    Uint32 save_left;         /* columns of the save point still to write */
} Block3StreamState;

/* What the streamer did that differs between runs (a readout; never World state). */
typedef struct Block3StreamMachinery {
    Uint64 jobs_run;          /* jobs finished by workers */
    Uint64 inline_runs;       /* works done on the main thread (no worker had started them) */
    Uint64 waits;             /* due columns whose work was not ready */
    Uint64 wait_ns;           /* time spent waiting for them */
    Uint64 cancelled;         /* works abandoned (their column left the rings first) */
    Uint64 store_reads;       /* asks the store answered FOUND */
    Uint64 jobs_full;         /* jobs the queue had no slot for (run later) */
    Uint64 store_busy;        /* puts the store turned away (then flushed and put again) */
    Uint64 step_ns;           /* the last step's main-thread time */
    Uint64 worst_step_ns;     /* the worst since block3_stream_init (or the last reset) */
    Uint64 load_ns;           /* the last step's time in loading */
    Uint64 worst_load_ns;
    Uint32 works_busy;        /* works in flight now */
    Uint32 works_ready;       /* finished, waiting to be loaded */
} Block3StreamMachinery;

/* What a column is now, for a map (machinery included: draw it, decide nothing by it). */
typedef enum Block3StreamColumn {
    BLOCK3_STREAM_NONE = 0,     /* not wanted, not loaded */
    BLOCK3_STREAM_WANTED,       /* requested, no work yet */
    BLOCK3_STREAM_WORKING,      /* its store read or its job runs */
    BLOCK3_STREAM_READY,        /* its blob waits to be loaded */
    BLOCK3_STREAM_LOADED,
    BLOCK3_STREAM_EDITED,       /* loaded, edited since its last save */
    BLOCK3_STREAM_KEPT,         /* loaded, outside every ring, inside 'keep': next to go */
} Block3StreamColumn;

struct Block3StreamWork;   /* one work (physics/block3d_stream.c) */

/* The streamer. 'state' is World state; the rest is its machinery (OWNED
 * arrays, BORROWED config pointers). Change it through the calls. */
typedef struct Block3Stream {
    Block3StreamState       state;
    Block3StreamConfig      cfg;
    Block3Config            grid;           /* the grid's shape (a work's draft follows it) */
    Block3StreamHooks       hooks[BLOCK3_STREAM_HOOKS];
    Uint32                  hook_count;
    Block3StreamMachinery   machinery;
    Block3StreamRequest    *requests;       /* OWNED: cfg.requests */
    Uint32                 *request_table;  /* OWNED: position -> request + 1 (0 empty), table_size places */
    Uint32                  table_size;
    Uint32                 *saved_at;       /* OWNED: per grid slot, the epoch of its last save (World state) */
    Uint32                 *save_list;      /* OWNED: the save point's slots still to write */
    Sint16                 *spiral;         /* OWNED: dx, dz pairs, nearest first, out to the largest ring */
    Uint32                  spiral_count;
    struct Block3StreamWork *works;         /* OWNED: cfg.works */
    Block3Draft            *drafts;         /* OWNED: JOBS_WORKERS_MAX for the workers, and the main thread's last */
    int                     draft_count;
    Uint8                  *main_blob;      /* OWNED: BLOCK3_BLOB_MAX(sections): the main work's buffer */
    Uint8                  *save_blob;      /* OWNED: BLOCK3_BLOB_MAX(sections): a column being saved */
    bool                    made;
} Block3Stream;

/* The defaults: STRICT, 8 loads a tick, a lead of 6, 32 works, 16384
 * requests, 128 KB buffers, 4 saves a tick; then set generate, params,
 * seed, store and jobs. */
Block3StreamConfig block3_stream_config(void);

/* The bytes block3_stream_init allocates for 'cfg' and a grid of 'grid'
 * (the works' buffers, the drafts, the tables): a readout. */
size_t block3_stream_bytes(const Block3StreamConfig *cfg, const Block3Config *grid);

/* Makes the streamer for grids of shape 'grid' (its columns size the save
 * marks), allocating once. False (logged, nothing kept) if 'cfg' is out of
 * range or there is no memory. */
bool block3_stream_init(Block3Stream *s, const Block3StreamConfig *cfg, const Block3Config *grid);

/* Waits for its jobs and store reads, frees its memory; '*s' is zeroed.
 * Does not save: call block3_stream_save_all first to keep edits. */
void block3_stream_free(Block3Stream *s);

/* Adds a hook (called as above). False when BLOCK3_STREAM_HOOKS are in use. */
bool block3_stream_hook(Block3Stream *s, const Block3StreamHooks *hooks);

/* Sets point 'index' (0 .. BLOCK3_STREAM_POINTS - 1); NULL removes it. The
 * values are clamped (radius to BLOCK3_STREAM_RADIUS_MAX, must to radius).
 * Call it in the World's tick, before block3_stream_step. */
void block3_stream_point(Block3Stream *s, int index, const Block3StreamPoint *p);

/* One tick (main thread): collects finished work, unloads, requests, loads
 * as the rule above says, starts new work, saves a few columns if a save
 * point runs, calls the hooks. */
void block3_stream_step(Block3Stream *s, Block3Grid *g);

/* True when every column within 'radius' columns of cell (x, z) is loaded
 * (the same answer on every run in STRICT mode). */
bool block3_stream_ready(const Block3Grid *g, Sint32 x, Sint32 z, Uint32 radius);

/* What column (cx, cz) is now (for a map). */
Block3StreamColumn block3_stream_column(const Block3Stream *s, const Block3Grid *g, Sint32 cx, Sint32 cz);

/* True when the loaded column in 'slot' has edits not yet written to the store. */
bool block3_stream_dirty(const Block3Stream *s, const Block3Grid *g, Uint32 slot);

/* Starts a save point: the columns edited since their last save are listed
 * now and written 'saves_per_tick' a step (edits after this call wait for
 * the next save). A save point already running goes on with the new list. */
void block3_stream_save_begin(Block3Stream *s, Block3Grid *g);

/* True when the save point's columns are all with the store (then a game
 * may flush the store, or let it write in its own time). */
bool block3_stream_save_done(const Block3Stream *s);

/* Writes every column edited since its last save now and flushes the store
 * (quitting; it waits). False if the store reported a failure. */
bool block3_stream_save_all(Block3Stream *s, Block3Grid *g);

/* Forgets the worst times (a readout's reset). */
void block3_stream_reset_worst(Block3Stream *s);
