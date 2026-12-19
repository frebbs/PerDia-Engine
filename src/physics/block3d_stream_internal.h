/* =============================================================================
 * physics/block3d_stream_internal.h: what the streamer's two files share
 *
 * Not for games. block3d_stream.c holds the World side (points, requests,
 * the walk nearest first, the step); block3d_stream_work.c the machinery
 * (works, jobs, the store's answers) and the grid's side of a column's life
 * (loading, evicting, unloading, saving).
 *
 * A WORK is one column's trip from the store or the generator to a checked
 * blob. Its stages, and who may touch it in each:
 *
 *     FREE      the main thread's: unused
 *     ASK       the main thread's; its buffer is the STORE'S until the answer
 *     JOB_WAIT  the main thread's: a job is to be added (the queue was full)
 *     JOB       the WORKER'S from jobs_add until jobs_state says DONE
 *     READY     the main thread's: a checked blob waits to be loaded
 *     BIG       the main thread's: the column is too big for the buffer; it
 *               is made again on the main thread, in the main work
 *
 * 'abandoned' (main thread only): the column left every ring while the work
 * was the store's or a worker's; the work is freed when they give it back.
 *
 * Ownership: works, drafts and buffers are the stream's (block3d_stream.c
 * allocates and frees them).
 * ============================================================================= */
#pragma once

#include "physics/block3d_stream.h"

typedef enum WorkStage { WORK_FREE = 0, WORK_ASK, WORK_JOB_WAIT, WORK_JOB, WORK_READY, WORK_BIG } WorkStage;

typedef struct Block3StreamWork {
    /* Written by the main thread before the job, read by it: */
    Sint32           cx, cz;
    bool             from_store;     /* 'buf' holds 'len' bytes from the store: check them */
    Block3GenerateFn generate;
    const void      *params;
    Uint64           seed;
    Block3Config     grid;
    Block3Draft     *drafts;         /* the stream's: the job uses drafts[worker] */
    void (*delay)(Sint32 cx, Sint32 cz, int worker);
    Uint8           *buf;            /* the stream's: 'cap' bytes */
    size_t           cap;
    /* Written by the job, read by the main thread after DONE: */
    size_t           len;            /* the blob's bytes in 'buf' */
    bool             damaged;        /* the store's blob failed its check: generated instead */
    bool             store_damaged;  /* the store answered DAMAGED (main thread) */
    bool             too_big;        /* the generated column did not fit 'buf' */
    Block3BlobSeen   seen;           /* the check's record (block3_column_load_seen) */
    /* The main thread's alone: */
    int              stage;          /* a WorkStage */
    int              job;            /* its job slot while JOB */
    bool             abandoned;
    Uint32           generation;     /* counts its uses, so an old store answer is known as old */
} Block3StreamWork;

/* The main thread's own work: index cfg.works of the works array. */
static inline Block3StreamWork *b3s_main_work(Block3Stream *s) { return &s->works[s->cfg.works]; }

/* ---- block3d_stream.c ---------------------------------------------------------------- */

/* The squared distance in columns from (cx, cz) to the nearest point's
 * priority centre (UINT64_MAX with no point): eviction's order. */
Uint64 b3s_priority(const Block3Stream *s, Sint32 cx, Sint32 cz);

/* Removes the request of (cx, cz), if any. */
void b3s_request_remove(Block3Stream *s, Sint32 cx, Sint32 cz);

/* ---- block3d_stream_work.c ----------------------------------------------------------- */

/* The work for column (cx, cz) not abandoned, or NULL. */
Block3StreamWork *b3s_work_of(Block3Stream *s, Sint32 cx, Sint32 cz);

/* Starts work 'w' on column (cx, cz): a store ask, or the job. False when
 * the store was busy (the work stays free). */
bool b3s_work_start(Block3Stream *s, Block3StreamWork *w, Sint32 cx, Sint32 cz);

/* Gives up a work whose column is no longer wanted (freed now, or when the
 * store or the worker gives it back). */
void b3s_work_abandon(Block3Stream *s, Block3StreamWork *w);

/* Collects the store's answers and the finished jobs; retries jobs the
 * queue had no room for. */
void b3s_collect(Block3Stream *s);

/* STRICT: makes the column's work READY, waiting or doing it here; a column
 * with no work gets the main work. The work, READY. */
Block3StreamWork *b3s_work_finish(Block3Stream *s, Sint32 cx, Sint32 cz);

/* Loads the READY work 'w' into the grid, making room by evicting columns
 * farther than it; frees the work and the request, calls the hooks. False
 * when there was no room (counted in refused): the request stays. */
bool b3s_load(Block3Stream *s, Block3Grid *g, Block3StreamWork *w);

/* Unloads the column in 'slot': hooks, saved if dirty, unloaded. False when
 * it was still pinned (counted, left loaded). */
bool b3s_unload(Block3Stream *s, Block3Grid *g, Uint32 slot);

/* Writes the column in 'slot' to the store (it must be loaded). */
void b3s_save_slot(Block3Stream *s, Block3Grid *g, Uint32 slot);

/* Waits for or cancels every work and drains the store (block3_stream_free). */
void b3s_works_drain(Block3Stream *s);
