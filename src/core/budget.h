/* =============================================================================
 * core/budget.h: the budget run, a named scene measured for a fixed number of ticks
 *
 * A budget is a ceiling on what a scene costs: its draw runs, its vertices,
 * its GPU memory by owner, its heap allocations, and (on the reference
 * machine only) its times. The ceilings live in a text file (tools/budgets.cfg)
 * and tools/budget.py compares them with what this run measured; this file is
 * the MEASURING half. See docs/guide/08-testing.md, "Budgets".
 *
 * THE RUN. Start a program with the environment variable PERDIA_BUDGET=<ticks>
 * beside the variables that pick a scene (PERDIA_SCENE, PERDIA_LAB, a game's
 * own views):
 *     cd build/labs && PERDIA_BUDGET=240 PERDIA_SCENE=bot PERDIA_LAB=hello ./perdia_labs
 * It is a HIDDEN, UNATTENDED run (like a snapshot run: no window on any screen,
 * no input read, no player file written) with a FIXED CLOCK: every frame is
 * exactly one game tick, however long it took, so what the scene draws is the
 * same on every machine and every run. The first BUDGET_WARMUP_TICKS frames
 * are not measured (pipelines and buffers are made then). After 'ticks'
 * measured frames it prints the numbers and quits.
 *
 * THE OUTPUT: one line a number, a fixed form, so a script can read it:
 *     BUDGET <part> <value>
 * <part> is one word (no spaces); <value> is a whole number (counts and
 * bytes) or a number with three decimals (milliseconds, the parts ending
 * "_ms"). The parts, in order:
 *     vertices          the most vertices in the 2D batch in one frame
 *     runs              the most draw runs (draw calls of the batch) in one frame
 *     pass_vertices     the lit pass's fullest frame, in vertices
 *     pass_instances    the most mesh instances the lit pass drew in one frame
 *     lights            the most lights the lit pass shaded in one frame
 *     heap_allocs       the most heap allocations (core/heapcount.h) in one frame
 *     gpu_bytes         the GPU ledger's live bytes at the end (render/gpu_ledger.h)
 *     gpu_peak_bytes    the most it ever held at once
 *     gpu.<tag>         the live bytes of each owner (each ledger tag, spaces made "_")
 *     frame_ms_avg, frame_ms_p95   the frame time (the clock is fixed, so this is
 *                       the time the CPU and the GPU took, not the pace)
 *     gpu_ms_avg        the GPU's own time a frame (fenced, one frame at a time)
 * and the last line, "BUDGET done <frames>", says the run finished. The
 * counts and the bytes are DETERMINISTIC; the times are not (they are judged
 * only on the reference machine: tools/budget.py).
 * Lit-pass draw calls are not counted one by one (the pass reports its
 * mesh instances, vertices and lights: renderer_report_pass and its kin), so
 * "pass_instances" is the figure that grows when a scene draws more of them.
 *
 * OWNERSHIP. The Budget lives inside the App (App.budget) for the whole
 * program; it owns nothing. Only budget_lines, budget_parse_ticks and
 * budget_part_ok are pure (no App, no GPU): the tests call them directly.
 *
 * Example (from src/core/app.c, the main loop):
 *     if (budget_requested()) budget_start(app);
 *     // ... once per rendered frame, after gpu_ledger_frame_end and heapcount_frame_end:
 *     budget_frame(app);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL.h>
#include "core/bench.h"   /* BenchStats: the same accumulators as the benchmark's */

struct App;   /* app.h includes this file */

enum {
    BUDGET_WARMUP_TICKS = 60,    /* frames before the measuring starts (a second of game time) */
    BUDGET_MAX_LINES    = 96,    /* the most lines a run prints (the fixed parts and one per ledger tag) */
    BUDGET_PART_CHARS   = 64,    /* a part's name, with its end 0 */
};

/* One printed number. 'ms' is true for a time (printed with decimals). */
typedef struct BudgetLine {
    char   part[BUDGET_PART_CHARS];
    double value;
    bool   ms;
} BudgetLine;

/* The run's state, embedded in the App. All zero (active false) unless budget_start ran. */
typedef struct Budget {
    bool       active;
    Uint32     ticks;           /* measured frames asked for (PERDIA_BUDGET) */
    Uint32     seen;            /* frames so far, warm-up included */
    Uint32     max_instances;   /* the lit pass's most mesh instances in a frame */
    BenchStats stats;           /* the measured frames' numbers (core/bench.h) */
} Budget;

/* The ticks PERDIA_BUDGET asks for: a whole number from 1 to 100000, else 0
 * (not a budget run). 'text' may be NULL. Pure. */
Uint32 budget_parse_ticks(const char *text);

/* True if PERDIA_BUDGET is set to a valid tick count. */
bool budget_requested(void);

/* The length of a frame of a budget run, in seconds: exactly one game tick
 * when 'b' is running, else 0 (the clock is not fixed). */
double budget_fixed_step(const Budget *b);

/* Starts the run: reads PERDIA_BUDGET, times the GPU frame by frame. 'app' is borrowed. */
void budget_start(struct App *app);

/* Called once per rendered frame: after the warm-up adds the frame to the
 * numbers, and after the last prints them and quits. Does nothing when no
 * budget run is active. */
void budget_frame(struct App *app);

/* The numbers as lines, in the order the header lists them, into 'out' (room
 * for 'max'); returns how many. 'tags' (of 'tag_count') are the ledger's
 * owners. A line for the GPU's time appears only if the run measured it. Pure. */
int budget_lines(const BenchStats *s, Uint32 max_instances, const GpuLedgerTotals *totals,
                 const GpuLedgerTag *tags, int tag_count, BudgetLine *out, int max);

/* True if 'part' is a word of printable characters with no space (what a
 * line may name). Pure. */
bool budget_part_ok(const char *part);
