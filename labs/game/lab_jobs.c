/* =============================================================================
 * game/lab_jobs.c: the JOBS lab (core/jobs.h, the job queue)
 *
 * What it shows: work split into jobs on worker threads, and a world that
 * stays the same whatever number of threads ran it. Each tick a field of
 * 32 rows (two moving ripples that cross) is split into one job a row; the
 * lab adds the 32 jobs, waits for them (jobs_wait), then takes the rows in
 * SLOT order and folds them into a hash. FIRE cycles the workers 0 / 2 / 4
 * / 8, making the queue again; the field and its hash do not change, while
 * the count of jobs each worker happened to run (drawn under the field)
 * changes from tick to tick. labs.labs plays and replays the lab, FIRE and
 * all, and compares the two states byte for byte.
 *
 * The queue itself is NOT in the state: it holds threads and semaphores
 * (pointers the lab owns), and the state owns no pointer and is compared
 * byte for byte. It is a file-scope static of lab_jobs.c, made by the
 * first update, and shut down when the lab is left (lab_on_leave,
 * game/lab.h): another lab opened, this one started again, or the end of
 * the program.
 *
 * The rules (start, update) build the field through the job queue and keep
 * only what is the same for any number of workers: the cells and their
 * hash. The queue, the jobs' own data and the count of jobs each worker
 * ran are file-scope statics: they are the machinery, not the world, and
 * the last of them differs from run to run on purpose (it is drawn, so the
 * difference can be seen next to a field that never differs).
 *
 * Why the world cannot tell how many workers ran it:
 *   - a row job reads only its own RowJob (the row and the time, copied in
 *     before it is added) and writes only its own row of cells: the same
 *     inputs, the same code, the same bits, on any thread;
 *   - the update waits for every job (jobs_wait) before it reads a result;
 *   - it takes the results in SLOT order, never in the order they ended,
 *     so the hash (which depends on the order it is fed) is the same too.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_WIDTH */
#include "core/jobs.h"
#include "core/math.h"
#include "render/color.h"   /* color_lerp */
#include "render/font.h"
#include "game/lab.h"   /* lab_on_leave */

/* The field's size, in cells. */
enum { LAB_JOBS_ROWS = 32, LAB_JOBS_COLS = 48 };

typedef struct LabJobs {
    int    choice;    /* which of the worker counts (0, 2, 4, 8) FIRE has picked */
    int    workers;   /* that count */
    int    jobs;      /* jobs run in the last tick */
    int    presses;   /* how many times FIRE changed the workers */
    Uint32 hash;      /* the field's rows, taken in slot order, hashed (the same for any worker count) */
    Uint8  cells[LAB_JOBS_ROWS][LAB_JOBS_COLS];   /* each cell's brightness, 0..255 */
} LabJobs;

/* Starts the lab: no workers yet (the first update makes the queue). */
static void lab_jobs_start(LabJobs *s, Uint64 seed);

/* One tick: FIRE picks the next worker count; the field is built in row
 * jobs, waited for and taken in slot order. */
static void lab_jobs_update(LabJobs *s, const LabTick *t);

/* The field as cells, the workers and jobs a tick, and the jobs each
 * worker ran last tick. */
static void lab_jobs_draw(const LabJobs *s, Renderer *r, float alpha, float time);

/* Taps FIRE every two seconds: every worker count in ten seconds. */
static void lab_jobs_bot(const LabJobs *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units, cells and seconds. */
static const int   WORKER_CHOICES[] = { 0, 2, 4, 8 };   /* what FIRE cycles through */
enum { CHOICE_COUNT = sizeof WORKER_CHOICES / sizeof WORKER_CHOICES[0] };
static const float CELL       = 24.0f;    /* a cell's side */
static const float FIELD_X    = 384.0f;   /* the field's top left: (1920 - 48 * 24) / 2 */
static const float FIELD_Y    = 116.0f;   /* under the labs' header strip (92 units) */
static const float WAVE_K     = 0.9f;     /* radians of ripple a cell */
static const float WAVE_A     = 3.0f;     /* the first ripple's speed, radians a second */
static const float WAVE_B     = 2.4f;     /* the second's */
static const Uint8 DARK       = 24;       /* cells dimmer than this are not drawn */
static const float HUD_Y      = 912.0f;   /* the HUD's first line; the labs' DEMO line is below the last */
static const float HUD_STEP   = 34.0f;    /* from one HUD line to the next */
static const float HUD_SIZE   = 24.0f;
static const int   BOT_PERIOD = 120;      /* ticks between the bot's FIRE taps */

/* Colours: art direction, so they stay in code. */
static const Color LOW  = { 0.05f, 0.25f, 0.6f, 1.0f };
static const Color HIGH = { 0.4f, 1.0f, 0.95f, 1.0f };
static const Color HELP = { 0.55f, 0.7f, 0.85f, 1.0f };

/* One row's job: what it reads (row, time) and what it writes (out). The
 * update fills the inputs before jobs_add; the job's worker alone touches
 * the struct while the job runs; the update reads 'out' once it is DONE. */
typedef struct RowJob {
    int   row;
    float time;
    Uint8 out[LAB_JOBS_COLS];
} RowJob;

/* The machinery (see the top of this file). 'static': one of each for the
 * whole program, zeroed before main. */
static Jobs   g_jobs;                          /* the queue; zeroed = not made */
static RowJob g_rows[LAB_JOBS_ROWS];           /* each row's job, BORROWED by the queue while it runs */
static int    g_slot_row[JOBS_MAX];            /* which row the job in each slot builds */
static int    g_by_worker[JOBS_WORKERS_MAX];   /* jobs each worker ran this tick: worker i writes [i] only */
static int    g_shown_by_worker[JOBS_WORKERS_MAX];   /* the last tick's counts, for the drawing */

/* The leave function (lab_on_leave): stops the threads when the lab is left. */
static void release_queue(void)
{
    jobs_shutdown(&g_jobs);
}

/* A row job (a JobFn): two ripples spreading from two moving points,
 * added; bright where they meet in step. Pure: it reads its RowJob and
 * writes its RowJob, and its worker's count, nothing else. */
static void row_job(void *data, int worker)
{
    RowJob *job = data;   /* the void pointer back to what jobs_add was given */
    const float t = job->time;
    const float ax = 24.0f + 14.0f * SDL_sinf(0.7f * t), ay = 16.0f + 9.0f * SDL_cosf(0.5f * t);
    const float bx = 24.0f + 16.0f * SDL_cosf(0.4f * t), by = 16.0f + 10.0f * SDL_sinf(0.9f * t);
    const float y = (float)job->row + 0.5f;
    for (int c = 0; c < LAB_JOBS_COLS; c++) {
        const float x = (float)c + 0.5f;
        const float da = SDL_sqrtf((x - ax) * (x - ax) + (y - ay) * (y - ay));
        const float db = SDL_sqrtf((x - bx) * (x - bx) + (y - by) * (y - by));
        const float v = SDL_sinf(da * WAVE_K - WAVE_A * t) + SDL_sinf(db * WAVE_K - WAVE_B * t);   /* -2..2 */
        job->out[c] = (Uint8)SDL_clamp((v + 2.0f) * 0.25f * 255.0f, 0.0f, 255.0f);
    }
    g_by_worker[worker]++;   /* this worker's own counter: no other thread writes it */
}

/* Makes the queue again when the worker count changed (or it was never
 * made). If threads cannot be made the lab runs with none: slower, the
 * same world. */
static void ensure_queue(int workers)
{
    if (g_jobs.made && jobs_workers(&g_jobs) == workers) return;
    if (!jobs_init(&g_jobs, workers, "lab_jobs")) (void)jobs_init(&g_jobs, 0, "lab_jobs");
    lab_on_leave(release_queue);
}

/* FNV-1a over 'size' bytes, continuing from 'h': a hash that depends on
 * the order its bytes come in. */
static Uint32 hash_bytes(Uint32 h, const Uint8 *bytes, size_t size)
{
    for (size_t i = 0; i < size; i++) h = (h ^ bytes[i]) * 16777619u;
    return h;
}

/* One tick's field: a job a row, a wait, the rows taken in slot order. */
static void build_field(LabJobs *s, float time)
{
    SDL_memset(g_by_worker, 0, sizeof g_by_worker);
    for (int row = 0; row < LAB_JOBS_ROWS; row++) {
        RowJob *job = &g_rows[row];
        job->row = row;
        job->time = time;
        const int slot = jobs_add(&g_jobs, row_job, job);
        if (slot < 0) {
            row_job(job, 0);   /* no free slot (cannot happen with 32 rows and 64 slots): do it here */
            SDL_memcpy(s->cells[row], job->out, sizeof job->out);
            continue;
        }
        g_slot_row[slot] = row;
    }
    jobs_wait(&g_jobs);   /* every job DONE: their rows are written and visible */

    Uint32 h = 2166136261u;
    s->jobs = 0;
    for (int slot = 0; slot < JOBS_MAX; slot++) {   /* SLOT order: never the order the jobs ended in */
        if (jobs_state(&g_jobs, slot) != JOB_DONE) continue;
        const int row = g_slot_row[slot];
        SDL_memcpy(s->cells[row], g_rows[row].out, sizeof g_rows[row].out);
        h = hash_bytes(h, s->cells[row], sizeof s->cells[row]);
        jobs_release(&g_jobs, slot);   /* the result is taken: the slot is free for the next tick */
        s->jobs++;
    }
    s->hash = h;
    SDL_memcpy(g_shown_by_worker, g_by_worker, sizeof g_by_worker);
}

static void lab_jobs_start(LabJobs *s, Uint64 seed)
{
    (void)seed;   /* the field is a function of the clock alone */
    s->choice = 0;
    s->workers = WORKER_CHOICES[0];
}

static void lab_jobs_update(LabJobs *s, const LabTick *t)
{
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->choice = (s->choice + 1) % CHOICE_COUNT;
        s->workers = WORKER_CHOICES[s->choice];
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->choice, (float)GAME_WIDTH * 0.5f);
    }
    ensure_queue(s->workers);
    build_field(s, t->time + t->dt);   /* the field at the end of this tick */
}

static void lab_jobs_draw(const LabJobs *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* the field is drawn as the last tick left it */
    (void)time;
    for (int row = 0; row < LAB_JOBS_ROWS; row++) {
        for (int c = 0; c < LAB_JOBS_COLS; c++) {
            const Uint8 v = s->cells[row][c];
            if (v < DARK) continue;
            const Vec2 at = vec2(FIELD_X + ((float)c + 0.5f) * CELL, FIELD_Y + ((float)row + 0.5f) * CELL);
            const float k = (float)v / 255.0f;
            renderer_rect(r, at, CELL - 2.0f, CELL - 2.0f, color_scale(color_lerp(LOW, HIGH, k), k));
        }
    }
    char text[128];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "WORKERS %d   JOBS A TICK %d   FIELD HASH %08X", s->workers, s->jobs, (unsigned)s->hash);
    font_draw_text(r, text, vec2((float)GAME_WIDTH * 0.5f, HUD_Y), HUD_SIZE, FONT_ALIGN_CENTER, HELP);
    /* The machinery, not the world: which worker ran how many rows changes every tick. */
    int n = snprintf(text, sizeof text, "JOBS EACH WORKER RAN:");
    const int shown = s->workers > 0 ? s->workers : 1;
    for (int i = 0; i < shown && n > 0 && n < (int)sizeof text; i++) {
        n += snprintf(text + n, sizeof text - (size_t)n, " %d", g_shown_by_worker[i]);
    }
    font_draw_text(r, text, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_CENTER, HELP);
    font_draw_text(r, "FIRE: 0 / 2 / 4 / 8 WORKERS - THE FIELD AND ITS HASH STAY THE SAME",
                   vec2((float)GAME_WIDTH * 0.5f, HUD_Y + 2.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_CENTER, HELP);
}

static void lab_jobs_bot(const LabJobs *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % (Uint64)BOT_PERIOD) < 3;   /* a short tap every two seconds */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(jobs, LabJobs, "JOBS", "A FIELD SPLIT INTO ROW JOBS ON WORKER THREADS: THE SAME WORLD WITH 0 OR 8. FIRE: WORKERS", "basics", NULL);
