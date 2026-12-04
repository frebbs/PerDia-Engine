/* =============================================================================
 * core/jobs.h: a fixed queue of jobs that worker threads run
 *
 * THE JOB. Some work is slow and splits into pieces that do not touch each
 * other: the rows of a field, the patches of a planet, the tiles of a map.
 * A job queue hands such pieces to a few worker threads, so several run at
 * once on a machine with several cores. A job is a function and a pointer:
 * jobs_add(q, fn, data) puts it in a free SLOT; a worker later calls
 * fn(data, worker) and marks the slot DONE; the caller reads the result
 * (through its own 'data') and releases the slot.
 *
 * THE PATTERN. JOBS_MAX slots, each with a state that only moves one way:
 *     FREE -> WAITING -> RUNNING -> DONE -> FREE
 *             (jobs_add)  (a worker) (the worker)  (jobs_release)
 * A WAITING job can also go straight back to FREE (jobs_cancel). The state
 * is an atomic int (SDL_AtomicInt): one thread can change it while another
 * reads it, and SDL_CompareAndSwapAtomicInt ("set it to RUNNING only if it
 * is still WAITING") lets exactly one thread win a slot. One semaphore is
 * posted once for every waiting job; a sleeping worker wakes on it, looks
 * for a WAITING slot and claims it by compare-and-swap. A second semaphore
 * is posted once for every finished job; jobs_wait sleeps on it (it never
 * spins: see jobs.c). The state also says who may touch the slot's job:
 *     FREE, DONE      the owner alone (it reads the result, or reuses it)
 *     WAITING         the owner (to cancel it) or the worker that claims it
 *     RUNNING         that worker alone
 *
 * ONE OWNER. Only ONE thread (the owner, normally the main thread) calls
 * the jobs_* functions; the workers only run JobFns. Two threads adding to
 * one queue would race for the same free slot.
 *
 * FIXED MEMORY. A Jobs is one struct of fixed size, owned by the caller (a
 * static, or a field of something long-lived). Nothing is allocated after
 * jobs_init but what SDL itself allocates for the threads and the two
 * semaphores. The queue keeps no pointer to a job's result: the result is
 * wherever the job's 'data' points, which the caller owns.
 *
 * DETERMINISM, the engine's main principle: the world is a pure function of
 * its seed and its inputs, so a replay or another machine gives the same
 * world. Threads finish in an order nobody can predict (it depends on the
 * machine's cores, its load, the operating system), so the queue never
 * decides an order the world can see. A caller that needs the same result
 * on every machine either
 *   - adds its jobs, calls jobs_wait, then takes the results in SLOT order
 *     (0, 1, 2 ...: the order it added them in, not the order they ended), or
 *   - uses jobs only for work whose result does not depend on when it
 *     arrives (a mesh to draw, a cache to fill).
 * Each job must also compute the same bits whatever thread runs it: it
 * reads only its own 'data' (and its worker's scratch), never a shared
 * counter or a clock. With 0 workers every job runs inside jobs_add, in the
 * caller's thread, in order: the tests and headless runs use that, and the
 * world they see is the same as with 8 workers.
 *
 * MEMORY VISIBILITY. A worker runs on another core, whose view of memory
 * may lag. SDL's atomic operations are full barriers: every write the owner
 * made before setting a slot WAITING (the job's 'data') is seen by the
 * worker that reads WAITING; every write the worker made before setting
 * DONE (the result) is seen by the owner once it reads DONE.
 *
 * Ownership: the Jobs is the caller's and must not move in memory while it
 * is made (its threads hold its address). The threads and semaphores in it
 * are OWNED by it, released by jobs_shutdown. A job's 'data' is BORROWED
 * from the caller until the job's slot is released (or cancelled).
 *
 * Example (from labs/game/lab_jobs.c):
 *     for (int row = 0; row < LAB_JOBS_ROWS; row++) {
 *         ...
 *         const int slot = jobs_add(&g_jobs, row_job, job);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_atomic.h>
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_thread.h>

/* The queue's sizes: JOBS_MAX slots, at most JOBS_WORKERS_MAX threads. */
enum { JOBS_MAX = 64, JOBS_WORKERS_MAX = 8 };

/* The work of one job. 'data' is the caller's (BORROWED until the job is
 * released); 'worker' is the number of the thread running it, 0 to
 * workers-1 (0 when run with no workers), so a caller can keep one scratch
 * area a worker. Must touch nothing but what 'data' reaches and its
 * worker's scratch: no engine call, no GPU, no logging in a loop. */
typedef void (*JobFn)(void *data, int worker);

/* Where a slot's job stands (the pattern above). */
typedef enum JobState { JOB_FREE, JOB_WAITING, JOB_RUNNING, JOB_DONE } JobState;

/* One slot: its state (a JobState, atomic) and the job in it. 'fn' and
 * 'data' are written by the owner while the slot is FREE, then read by the
 * worker that claims it. */
typedef struct JobSlot {
    SDL_AtomicInt state;
    JobFn         fn;
    void         *data;   /* BORROWED from the caller */
} JobSlot;

struct Jobs;

/* What a worker thread is handed: its queue and its number. Lives in the
 * Jobs itself, as long as the thread. */
typedef struct JobsWorker {
    struct Jobs *queue;   /* BORROWED: the queue that made the thread */
    int          index;   /* 0 to workers-1 */
} JobsWorker;

/* The queue: caller-owned, fixed size, zeroed = not made. The fields are
 * the queue's own: read and change it through the jobs_* functions. */
typedef struct Jobs {
    bool           made;
    int            workers;                        /* threads running: 0 to JOBS_WORKERS_MAX */
    SDL_AtomicInt  stop;                           /* 1: the workers leave at their next wake */
    SDL_AtomicInt  pending;                        /* jobs WAITING or RUNNING */
    SDL_Semaphore *wake;                           /* OWNED: posted once for every waiting job */
    SDL_Semaphore *finished;                       /* OWNED: posted once for every job a worker finishes */
    SDL_Thread    *threads[JOBS_WORKERS_MAX];      /* OWNED */
    JobsWorker     worker[JOBS_WORKERS_MAX];
    JobSlot        slots[JOBS_MAX];
} Jobs;

/* Makes the queue and starts 'workers' threads (0 to JOBS_WORKERS_MAX;
 * outside that range it is clamped). With 0 workers no thread is made and
 * a job runs inside jobs_add. 'name' names the threads (seen in a
 * debugger). A queue already made is shut down first. False if a thread or
 * semaphore could not be made (logged; 'q' is left zeroed). */
bool jobs_init(Jobs *q, int workers, const char *name);

/* Waiting jobs are dropped, running ones finished, the threads joined and
 * the semaphores released; then 'q' is zeroed. Safe on a zeroed queue. */
void jobs_shutdown(Jobs *q);

/* Puts fn(data, worker) in the lowest free slot and returns the slot,
 * 0 to JOBS_MAX-1, or -1 when every slot is taken (or the queue is not
 * made). With 0 workers the job has run, and is DONE, when this returns. */
int jobs_add(Jobs *q, JobFn fn, void *data);

/* True: the job was still waiting and its slot is FREE again (the job never
 * runs). False: it is running or done (release it once it is done), or the
 * slot was free already. */
bool jobs_cancel(Jobs *q, int slot);

/* Where the job in 'slot' stands (JOB_FREE for a slot out of range). */
JobState jobs_state(const Jobs *q, int slot);

/* A DONE slot becomes FREE: the caller has taken the result. Does nothing
 * to a slot in any other state. */
void jobs_release(Jobs *q, int slot);

/* How many slots are not FREE (waiting, running or done). */
int jobs_busy(const Jobs *q);

/* Blocks until no job is WAITING or RUNNING (every slot FREE or DONE).
 * Sleeps on the finished-jobs semaphore; returns at once with 0 workers. */
void jobs_wait(Jobs *q);

/* How many worker threads the queue runs (0: jobs run inside jobs_add). */
int jobs_workers(const Jobs *q);
