/* =============================================================================
 * tests/test_jobs.c: the job queue (core/jobs.h), headless
 *
 * With 0 workers a job runs inside jobs_add, in the order added. With 4
 * workers 1000 jobs over many rounds each run exactly once, on a worker
 * 0..3, with the right result. A full queue returns -1; a waiting job can
 * be cancelled (and a running one cannot); released slots are reused,
 * lowest first; jobs_wait returns with nothing waiting or running; init and
 * shutdown repeat cleanly; shutdown drops waiting jobs and finishes the
 * running one.
 *
 * Holding a job RUNNING: a "gate" job (gate_job) spins, with SDL_Delay,
 * until the test opens its gate or a time limit passes. With one worker
 * busy in it, every job added after it stays WAITING for as long as the
 * test needs. The time limit keeps a failing test from hanging; the test
 * of a shutdown opens the gate from a second thread (open_gate_later),
 * since jobs_shutdown blocks the test's own thread.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/jobs.h"

enum { ROUNDS = 25, PER_ROUND = 40 };   /* 1000 jobs */

/* A counting job: what it reads (n), what it writes (result, runs, worker). */
typedef struct CountJob {
    int n;
    int result;    /* n * n + 7 */
    int runs;      /* how many times it ran: must end at 1 */
    int worker;    /* which worker ran it */
} CountJob;

static void count_job(void *data, int worker)
{
    CountJob *job = data;
    job->result = job->n * job->n + 7;
    job->runs++;
    job->worker = worker;
}

/* Inline jobs append their number to a log, to check the order. */
static int g_log[JOBS_MAX];
static int g_log_count;

static void log_job(void *data, int worker)
{
    (void)worker;
    g_log[g_log_count++] = *(const int *)data;
}

/* The gate: open (1) or shut (0); a gate job waits on it at most GATE_MS. */
static SDL_AtomicInt g_gate;
static SDL_AtomicInt g_gate_runs;
enum { GATE_MS = 2000 };

static void gate_job(void *data, int worker)
{
    (void)data;
    (void)worker;
    const Uint64 until = SDL_GetTicks() + GATE_MS;
    while (SDL_GetAtomicInt(&g_gate) == 0 && SDL_GetTicks() < until) SDL_Delay(1);
    (void)SDL_AddAtomicInt(&g_gate_runs, 1);
}

/* A thread that opens the gate after OPEN_AFTER_MS. */
enum { OPEN_AFTER_MS = 100 };

static int SDLCALL open_gate_later(void *data)
{
    (void)data;
    SDL_Delay(OPEN_AFTER_MS);
    SDL_SetAtomicInt(&g_gate, 1);
    return 0;
}

/* Waits (up to a second) until the job in 'slot' is RUNNING. */
static bool wait_running(const Jobs *q, int slot)
{
    for (int i = 0; i < 1000 && jobs_state(q, slot) != JOB_RUNNING; i++) SDL_Delay(1);
    return jobs_state(q, slot) == JOB_RUNNING;
}

static bool all_zero(const Jobs *q)
{
    static const Jobs zero;   /* static: zeroed whole, padding too */
    return same_bytes(q, &zero, sizeof zero);
}

static void test_inline(void)
{
    static Jobs q;
    REQUIRE(jobs_init(&q, 0, "test"));
    CHECK(jobs_workers(&q) == 0);
    static int numbers[10];
    g_log_count = 0;
    for (int i = 0; i < 10; i++) {
        numbers[i] = 100 + i;
        const int slot = jobs_add(&q, log_job, &numbers[i]);
        CHECK(slot == i);
        CHECK(jobs_state(&q, slot) == JOB_DONE);   /* done when jobs_add returns */
        CHECK(g_log_count == i + 1);               /* ... and in this thread, now */
    }
    jobs_wait(&q);
    for (int i = 0; i < 10; i++) CHECK(g_log[i] == 100 + i);
    CHECK(jobs_busy(&q) == 10);
    jobs_shutdown(&q);
    CHECK(all_zero(&q));
}

static void test_many_rounds(void)
{
    static Jobs q;
    static CountJob jobs[ROUNDS * PER_ROUND];
    REQUIRE(jobs_init(&q, 4, "test"));
    CHECK(jobs_workers(&q) == 4);
    for (int round = 0; round < ROUNDS; round++) {
        int slot_of[PER_ROUND];
        for (int i = 0; i < PER_ROUND; i++) {
            CountJob *job = &jobs[round * PER_ROUND + i];
            job->n = round * PER_ROUND + i;
            slot_of[i] = jobs_add(&q, count_job, job);
            CHECK(slot_of[i] == i);   /* the queue was empty: slots 0, 1, 2 ... */
        }
        jobs_wait(&q);
        for (int i = 0; i < PER_ROUND; i++) {
            CHECK(jobs_state(&q, slot_of[i]) == JOB_DONE);
            jobs_release(&q, slot_of[i]);
        }
        CHECK(jobs_busy(&q) == 0);
    }
    for (int i = 0; i < ROUNDS * PER_ROUND; i++) {
        CHECK(jobs[i].runs == 1);
        CHECK(jobs[i].result == i * i + 7);
        CHECK(jobs[i].worker >= 0 && jobs[i].worker < 4);
    }
    jobs_shutdown(&q);
}

static void test_full_and_reuse(void)
{
    static Jobs q;
    static CountJob jobs[JOBS_MAX];
    REQUIRE(jobs_init(&q, 0, "test"));
    for (int i = 0; i < JOBS_MAX; i++) CHECK(jobs_add(&q, count_job, &jobs[i]) == i);
    CountJob extra = { 0 };
    CHECK(jobs_add(&q, count_job, &extra) == -1 && extra.runs == 0);   /* full: nothing ran */
    CHECK(jobs_busy(&q) == JOBS_MAX);
    /* Release two; the next adds get the lowest freed slot first. */
    jobs_release(&q, 40);
    jobs_release(&q, 7);
    CHECK(jobs_state(&q, 7) == JOB_FREE && jobs_busy(&q) == JOBS_MAX - 2);
    CHECK(jobs_add(&q, count_job, &jobs[7]) == 7);
    CHECK(jobs_add(&q, count_job, &jobs[40]) == 40);
    CHECK(jobs_add(&q, count_job, &extra) == -1);
    CHECK(jobs[7].runs == 2 && jobs[40].runs == 2);
    jobs_release(&q, 7);
    jobs_release(&q, 7);   /* a FREE slot: nothing happens */
    CHECK(jobs_busy(&q) == JOBS_MAX - 1);
    CHECK(jobs_state(&q, -1) == JOB_FREE && jobs_state(&q, JOBS_MAX) == JOB_FREE);
    jobs_shutdown(&q);
}

static void test_cancel_and_wait(void)
{
    static Jobs q;
    static CountJob jobs[5];
    REQUIRE(jobs_init(&q, 1, "test"));
    SDL_SetAtomicInt(&g_gate, 0);
    const int gate = jobs_add(&q, gate_job, NULL);
    REQUIRE(gate == 0 && wait_running(&q, gate));
    for (int i = 0; i < 5; i++) CHECK(jobs_add(&q, count_job, &jobs[i]) == i + 1);
    CHECK(jobs_state(&q, 3) == JOB_WAITING);    /* the one worker is held at the gate */
    CHECK(jobs_cancel(&q, 3));                  /* waiting: cancelled, the slot free */
    CHECK(jobs_state(&q, 3) == JOB_FREE);
    CHECK(!jobs_cancel(&q, 3));                 /* free already */
    CHECK(!jobs_cancel(&q, gate));              /* running: cannot */
    CHECK(!jobs_cancel(&q, JOBS_MAX));
    SDL_SetAtomicInt(&g_gate, 1);
    jobs_wait(&q);
    /* Nothing waiting or running: every slot FREE or DONE. */
    for (int s = 0; s < JOBS_MAX; s++) {
        const JobState st = jobs_state(&q, s);
        CHECK(st == JOB_FREE || st == JOB_DONE);
    }
    CHECK(jobs_state(&q, gate) == JOB_DONE);
    for (int i = 0; i < 5; i++) CHECK(jobs[i].runs == (i == 2 ? 0 : 1));   /* slot 3 held jobs[2] */
    CHECK(jobs_busy(&q) == 5);
    jobs_wait(&q);   /* again, with nothing pending: returns at once */
    jobs_shutdown(&q);
}

static void test_shutdown_drops_waiting(void)
{
    static Jobs q;
    static CountJob jobs[20];
    SDL_SetAtomicInt(&g_gate, 0);
    SDL_SetAtomicInt(&g_gate_runs, 0);
    REQUIRE(jobs_init(&q, 1, "test"));
    const int gate = jobs_add(&q, gate_job, NULL);
    REQUIRE(wait_running(&q, gate));
    for (int i = 0; i < 20; i++) CHECK(jobs_add(&q, count_job, &jobs[i]) >= 0);
    /* Shut down with the gate shut: the 20 are dropped at once, while the
     * worker is still held; a second thread opens the gate a little later,
     * so the running gate job ends and jobs_shutdown can join its worker. */
    SDL_Thread *opener = SDL_CreateThread(open_gate_later, "opener", NULL);
    jobs_shutdown(&q);
    if (opener != NULL) SDL_WaitThread(opener, NULL);
    CHECK(opener != NULL);
    CHECK(all_zero(&q));
    CHECK(SDL_GetAtomicInt(&g_gate_runs) == 1);   /* the running job was finished */
    int ran = 0;
    for (int i = 0; i < 20; i++) ran += jobs[i].runs;
    CHECK(ran == 0);   /* the waiting ones were dropped, never run */
    jobs_shutdown(&q);   /* safe on a zeroed queue */
    CHECK(all_zero(&q));
}

static void test_repeat(void)
{
    static Jobs q;
    static CountJob jobs[8];
    for (int round = 0; round < 20; round++) {
        const int workers = round % (JOBS_WORKERS_MAX + 1);
        REQUIRE(jobs_init(&q, workers, "test"));
        CHECK(jobs_workers(&q) == workers);
        for (int i = 0; i < 8; i++) {
            jobs[i] = (CountJob){ .n = i };
            CHECK(jobs_add(&q, count_job, &jobs[i]) == i);
        }
        jobs_wait(&q);
        for (int i = 0; i < 8; i++) CHECK(jobs[i].runs == 1 && jobs[i].result == i * i + 7);
        if (round % 2 == 0) jobs_shutdown(&q);   /* odd rounds: jobs_init shuts the made queue down itself */
    }
    jobs_shutdown(&q);
    CHECK(all_zero(&q));
    CHECK(jobs_init(&q, 99, "test") && jobs_workers(&q) == JOBS_WORKERS_MAX);   /* clamped */
    jobs_shutdown(&q);
    CHECK(jobs_add(&q, count_job, &jobs[0]) == -1);   /* not made */
}

int main(void)
{
    test_inline();
    test_many_rounds();
    test_full_and_reuse();
    test_cancel_and_wait();
    test_shutdown_drops_waiting();
    test_repeat();
    return test_finish();
}
