/* =============================================================================
 * core/jobs.c: a fixed queue of jobs that worker threads run (see jobs.h)
 *
 * Three counters tie the owner and the workers together, all of them
 * SDL atomics or semaphores (no mutex):
 *   slot state   FREE / WAITING / RUNNING / DONE, changed by compare-and-swap
 *                where two threads may want the same slot (WAITING);
 *   'pending'    how many jobs are WAITING or RUNNING: the owner adds one
 *                in jobs_add, a worker takes one off when it finishes, the
 *                owner takes one off when it cancels or drops a job;
 *   'wake'       posted once for every job added: a worker sleeps on it;
 *   'finished'   posted once for every job a worker finishes: jobs_wait
 *                sleeps on it.
 *
 * HOW jobs_wait WAITS (no hot spin, no polling clock). It loops:
 *     while (pending > 0) wait on 'finished';
 * A worker finishes a job in this order: state DONE, pending - 1, post
 * 'finished'. So whenever the owner sees pending > 0, the worker that will
 * bring it down has not posted yet, and its post will wake the owner: no
 * wake-up can be missed. A post can be left over (the owner saw pending
 * reach 0 before taking the last post): the next jobs_wait then goes round
 * its loop once more for nothing, which is harmless. A semaphore was chosen
 * over a short SDL_Delay loop because it wakes the owner the moment the
 * last job ends, where a delay loop would add up to a whole delay to every
 * wait (a tick's jobs take far less than a millisecond).
 *
 * The order of the memory: SDL's atomic operations (SDL_SetAtomicInt,
 * SDL_GetAtomicInt, SDL_CompareAndSwapAtomicInt, SDL_AddAtomicInt) are full
 * barriers. The owner writes a slot's 'fn' and 'data' BEFORE it sets the
 * slot WAITING, so a worker that reads WAITING also sees them; a worker
 * writes its result BEFORE it sets DONE, so the owner that reads DONE also
 * sees the result.
 * ============================================================================= */

#include "core/jobs.h"

#include <SDL3/SDL.h>

/* SDL_GetAtomicInt takes a non-const pointer (an atomic load is a read, but
 * SDL declares it that way). The const functions below cast the const away
 * to read: they never write through the pointer. */
static int read_state(const JobSlot *slot)
{
    return SDL_GetAtomicInt((SDL_AtomicInt *)&slot->state);
}

/* A worker thread: sleeps until a job waits, claims one (compare-and-swap:
 * one worker a job), runs it, marks it DONE; until told to stop. A wake may
 * find no job (another worker took it, or it was cancelled): it sleeps
 * again. */
static int SDLCALL worker_main(void *arg)
{
    const JobsWorker *me = arg;   /* lives in the queue, as long as this thread */
    Jobs *q = me->queue;
    for (;;) {
        SDL_WaitSemaphore(q->wake);
        if (SDL_GetAtomicInt(&q->stop) != 0) return 0;
        for (int i = 0; i < JOBS_MAX; i++) {
            JobSlot *slot = &q->slots[i];
            if (!SDL_CompareAndSwapAtomicInt(&slot->state, JOB_WAITING, JOB_RUNNING)) continue;
            slot->fn(slot->data, me->index);           /* 'fn' and 'data' were published by WAITING */
            SDL_SetAtomicInt(&slot->state, JOB_DONE);  /* publishes the job's result */
            (void)SDL_AddAtomicInt(&q->pending, -1);
            SDL_SignalSemaphore(q->finished);
        }
    }
}

bool jobs_init(Jobs *q, int workers, const char *name)
{
    jobs_shutdown(q);   /* a queue already made is stopped first; a zeroed one is only zeroed again */
    q->workers = SDL_clamp(workers, 0, (int)JOBS_WORKERS_MAX);
    q->made = true;
    if (q->workers == 0) return true;   /* no threads: jobs_add runs each job itself */

    q->wake = SDL_CreateSemaphore(0);
    q->finished = SDL_CreateSemaphore(0);
    if (q->wake == NULL || q->finished == NULL) {
        SDL_Log("jobs: no semaphore: %s", SDL_GetError());
        jobs_shutdown(q);
        return false;
    }
    for (int i = 0; i < q->workers; i++) {
        q->worker[i] = (JobsWorker){ q, i };
        q->threads[i] = SDL_CreateThread(worker_main, name != NULL ? name : "jobs", &q->worker[i]);
        if (q->threads[i] == NULL) {
            SDL_Log("jobs: no thread %d: %s", i, SDL_GetError());
            jobs_shutdown(q);   /* joins the threads already made */
            return false;
        }
    }
    return true;
}

void jobs_shutdown(Jobs *q)
{
    if (q->made) {
        /* Drop the waiting jobs first, so no worker starts one; a running
         * job cannot be stopped from outside and is finished. */
        for (int i = 0; i < JOBS_MAX; i++) (void)jobs_cancel(q, i);
        SDL_SetAtomicInt(&q->stop, 1);
        for (int i = 0; i < JOBS_WORKERS_MAX; i++) {
            if (q->threads[i] != NULL) SDL_SignalSemaphore(q->wake);   /* one wake each, so every sleeper sees 'stop' */
        }
        for (int i = 0; i < JOBS_WORKERS_MAX; i++) {
            if (q->threads[i] != NULL) SDL_WaitThread(q->threads[i], NULL);   /* blocks until that thread has returned */
        }
        if (q->wake != NULL) SDL_DestroySemaphore(q->wake);
        if (q->finished != NULL) SDL_DestroySemaphore(q->finished);
    }
    SDL_memset(q, 0, sizeof *q);   /* every pointer NULL, every slot FREE: "not made" */
}

int jobs_add(Jobs *q, JobFn fn, void *data)
{
    if (!q->made || fn == NULL) return -1;
    int s = 0;
    while (s < JOBS_MAX && read_state(&q->slots[s]) != JOB_FREE) s++;   /* the lowest free slot */
    if (s == JOBS_MAX) return -1;
    JobSlot *slot = &q->slots[s];
    slot->fn = fn;     /* a FREE slot is the owner's alone: plain writes */
    slot->data = data;
    if (q->workers == 0) {
        /* No threads: run it here, now, in the caller's thread and order. */
        SDL_SetAtomicInt(&slot->state, JOB_RUNNING);
        fn(data, 0);
        SDL_SetAtomicInt(&slot->state, JOB_DONE);
        return s;
    }
    (void)SDL_AddAtomicInt(&q->pending, 1);       /* counted before a worker can finish it */
    SDL_SetAtomicInt(&slot->state, JOB_WAITING);  /* publishes 'fn' and 'data' */
    SDL_SignalSemaphore(q->wake);
    return s;
}

bool jobs_cancel(Jobs *q, int slot)
{
    if (slot < 0 || slot >= JOBS_MAX) return false;
    /* A worker may be claiming it this instant: the compare-and-swap lets
     * exactly one of the two win. The worker's wake stays posted; it finds
     * nothing and sleeps again. */
    if (!SDL_CompareAndSwapAtomicInt(&q->slots[slot].state, JOB_WAITING, JOB_FREE)) return false;
    (void)SDL_AddAtomicInt(&q->pending, -1);
    return true;
}

JobState jobs_state(const Jobs *q, int slot)
{
    if (slot < 0 || slot >= JOBS_MAX) return JOB_FREE;
    return (JobState)read_state(&q->slots[slot]);
}

void jobs_release(Jobs *q, int slot)
{
    if (slot < 0 || slot >= JOBS_MAX) return;
    /* DONE belongs to the owner alone (no worker touches a DONE slot), so a
     * check and a set are enough: no compare-and-swap needed. */
    if (read_state(&q->slots[slot]) == JOB_DONE) SDL_SetAtomicInt(&q->slots[slot].state, JOB_FREE);
}

int jobs_busy(const Jobs *q)
{
    int busy = 0;
    for (int i = 0; i < JOBS_MAX; i++) busy += read_state(&q->slots[i]) != JOB_FREE ? 1 : 0;
    return busy;
}

void jobs_wait(Jobs *q)
{
    if (!q->made || q->workers == 0) return;   /* inline jobs are done when jobs_add returns */
    while (SDL_GetAtomicInt(&q->pending) > 0) SDL_WaitSemaphore(q->finished);
}

int jobs_workers(const Jobs *q)
{
    return q->workers;
}
