/* =============================================================================
 * core/budget.c: the budget run (PERDIA_BUDGET; see core/budget.h)
 *
 * It reuses what the benchmark already measures (core/bench.h's BenchStats
 * and bench_stats_add, the GPU ledger, the heap counter) and changes only the
 * way the run is driven: one tick a frame, a fixed number of frames, a hidden
 * window, and a plain text answer a script can read.
 * ============================================================================= */
#include "core/budget.h"

#include "core/app.h"
#include "core/config.h"   /* GAME_TICK_RATE */
#include "core/heapcount.h"
#include "render/gpu_ledger.h"

enum { BUDGET_TICKS_MAX = 100000 };   /* a longer run is a soak (core/bench.h), not a budget */

Uint32 budget_parse_ticks(const char *text)
{
    if (text == NULL || text[0] == '\0') return 0;
    Uint32 n = 0;
    for (const char *c = text; *c != '\0'; c++) {
        if (*c < '0' || *c > '9') return 0;   /* digits only: no sign, no "1e3" */
        n = n * 10u + (Uint32)(*c - '0');
        if (n > BUDGET_TICKS_MAX) return 0;
    }
    return n;
}

bool budget_requested(void)
{
    return budget_parse_ticks(SDL_getenv("PERDIA_BUDGET")) > 0;   /* (the string is borrowed: owned by the environment) */
}

double budget_fixed_step(const Budget *b)
{
    return b->active ? 1.0 / (double)GAME_TICK_RATE : 0.0;
}

bool budget_part_ok(const char *part)
{
    if (part == NULL || part[0] == '\0') return false;
    for (const char *c = part; *c != '\0'; c++) {
        if (*c <= ' ' || *c > '~') return false;   /* a space, a control character or past ASCII */
    }
    return true;
}

/* Adds one line. A name is copied (it may be built on the stack), its spaces
 * made '_' so a line always has exactly three words. Returns the new count. */
static int add_line(BudgetLine *out, int count, int max, const char *prefix, const char *name, double value, bool ms)
{
    if (count >= max) return count;
    BudgetLine *l = &out[count];
    SDL_snprintf(l->part, sizeof l->part, "%s%s", prefix, name);
    for (char *c = l->part; *c != '\0'; c++) {
        if (*c <= ' ' || *c > '~') *c = '_';
    }
    l->value = value;
    l->ms    = ms;
    return count + 1;
}

int budget_lines(const BenchStats *s, Uint32 max_instances, const GpuLedgerTotals *totals,
                 const GpuLedgerTag *tags, int tag_count, BudgetLine *out, int max)
{
    int n = 0;
    n = add_line(out, n, max, "", "vertices",       (double)s->max_vertices, false);
    n = add_line(out, n, max, "", "runs",           (double)s->max_runs, false);
    n = add_line(out, n, max, "", "pass_vertices",  (double)s->max_pass_vertices, false);
    n = add_line(out, n, max, "", "pass_instances", (double)max_instances, false);
    n = add_line(out, n, max, "", "lights",         (double)s->max_pass_lights, false);
    n = add_line(out, n, max, "", "heap_allocs",    (double)s->heap_allocs_max, false);
    n = add_line(out, n, max, "", "gpu_bytes",      (double)totals->bytes, false);
    n = add_line(out, n, max, "", "gpu_peak_bytes", (double)totals->peak_bytes, false);
    for (int i = 0; i < tag_count; i++) {
        if (tags[i].bytes > 0) n = add_line(out, n, max, "gpu.", tags[i].tag, (double)tags[i].bytes, false);
    }
    if (s->frames > 0) {
        n = add_line(out, n, max, "", "frame_ms_avg", s->frame_sum / (double)s->frames, true);
        n = add_line(out, n, max, "", "frame_ms_p95", bench_stats_percentile(s, 95), true);
    }
    if (s->gpu_frames > 0) n = add_line(out, n, max, "", "gpu_ms_avg", s->gpu_sum / (double)s->gpu_frames, true);
    return n;
}

void budget_start(App *app)
{
    Budget *b = &app->budget;
    b->ticks  = budget_parse_ticks(SDL_getenv("PERDIA_BUDGET"));
    b->active = b->ticks > 0;
    renderer_timing_start(&app->renderer, true);   /* fenced and serialised: the GPU's own time a frame (counts do not change) */
    SDL_Log("BUDGET: %u ticks after %d of warm-up, one tick a frame, hidden", (unsigned)b->ticks, BUDGET_WARMUP_TICKS);
}

/* Prints every line of the finished run. */
static void print_result(const App *app)
{
    const Budget *b = &app->budget;
    GpuLedgerTotals totals;
    gpu_ledger_totals(&totals);
    GpuLedgerTag tags[BUDGET_MAX_LINES];
    int tag_count = SDL_min(gpu_ledger_tag_count(), BUDGET_MAX_LINES);
    int kept = 0;
    for (int i = 0; i < tag_count; i++) {
        if (gpu_ledger_tag(i, &tags[kept])) kept++;
    }
    BudgetLine lines[BUDGET_MAX_LINES];
    const int n = budget_lines(&b->stats, b->max_instances, &totals, tags, kept, lines, BUDGET_MAX_LINES);
    for (int i = 0; i < n; i++) {
        if (lines[i].ms) SDL_Log("BUDGET %s %.3f", lines[i].part, lines[i].value);
        else             SDL_Log("BUDGET %s %.0f", lines[i].part, lines[i].value);
    }
    SDL_Log("BUDGET done %llu", (unsigned long long)b->stats.frames);
}

void budget_frame(App *app)
{
    Budget *b = &app->budget;
    if (!b->active) return;
    b->seen++;
    if (b->seen <= BUDGET_WARMUP_TICKS) return;
    /* The numbers the renderer and the counters closed for this frame (the main loop has just called
     * gpu_ledger_frame_end and heapcount_frame_end), as the benchmark takes them. */
    BenchFrame f;
    SDL_zero(f);
    const RendererStats rs = renderer_stats(&app->renderer);
    const RendererTiming *t = &app->renderer.timing;
    f.frame_ms      = app->bench.now.frame_ms;
    f.gpu_measured  = t->serial && t->gpu_ms >= 0.0;
    f.gpu_ms        = f.gpu_measured ? t->gpu_ms : 0.0;
    f.pass_vertices = rs.pass_vertices;
    f.pass_capacity = rs.pass_capacity;
    f.pass_lights   = rs.pass_lights;
    f.heap_allocs   = heapcount_last_frame();
    bench_stats_add(&b->stats, &f, app->renderer.vertex_count, app->renderer.run_count);
    b->max_instances = SDL_max(b->max_instances, rs.pass_instances);
    if (b->stats.frames >= b->ticks) {
        print_result(app);
        b->active = false;
        renderer_timing_stop(&app->renderer);
        app_quit(app);
    }
}
