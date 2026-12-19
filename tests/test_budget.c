/* =============================================================================
 * tests/test_budget.c: the budget run's arithmetic (core/budget.h), with no window and no GPU
 *
 * The pure parts only: the tick count read from PERDIA_BUDGET, the name of
 * a part, and the lines a run prints from its numbers (their order, the
 * ledger's owners, a GPU time only when one was measured). The run itself is
 * checked by the tests of tools/budgets.cfg (ctest -R budget), which need a GPU.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/budget.h"

/* The value of the line named 'part', or -1 if there is none. */
static double value_of(const BudgetLine *lines, int count, const char *part)
{
    for (int i = 0; i < count; i++) {
        if (SDL_strcmp(lines[i].part, part) == 0) return lines[i].value;
    }
    return -1.0;
}

static void test_parse_ticks(void)
{
    CHECK(budget_parse_ticks("240") == 240);
    CHECK(budget_parse_ticks("1") == 1);
    CHECK(budget_parse_ticks("100000") == 100000);
    CHECK(budget_parse_ticks("100001") == 0);   /* a soak is another thing (core/bench.h) */
    CHECK(budget_parse_ticks("0") == 0);
    CHECK(budget_parse_ticks("-5") == 0 && budget_parse_ticks("1e3") == 0 && budget_parse_ticks("12 ") == 0);
    CHECK(budget_parse_ticks("") == 0 && budget_parse_ticks(NULL) == 0);
    CHECK(budget_parse_ticks("99999999999999999999") == 0);   /* too long to be a count: no overflow into a small one */
}

static void test_part_names(void)
{
    CHECK(budget_part_ok("vertices") && budget_part_ok("gpu.depth3.mesh") && budget_part_ok("frame_ms_avg"));
    CHECK(!budget_part_ok("") && !budget_part_ok(NULL) && !budget_part_ok("two words") && !budget_part_ok("tab\there"));
}

static void test_lines(void)
{
    static BenchStats s;   /* static: a BenchStats holds a histogram, too big for the stack */
    SDL_zero(s);
    BenchFrame f;
    SDL_zero(f);
    f.frame_ms = 2.0;
    f.pass_vertices = 500;  f.pass_capacity = 1000;  f.pass_lights = 7;  f.heap_allocs = 3;
    bench_stats_add(&s, &f, 1200, 4);
    f.frame_ms = 4.0;  f.heap_allocs = 1;
    bench_stats_add(&s, &f, 900, 6);
    GpuLedgerTotals totals;
    SDL_zero(totals);
    totals.bytes = 3000;  totals.peak_bytes = 4000;
    GpuLedgerTag tags[3];
    SDL_zero(tags);
    tags[0].tag = "a.mesh";        tags[0].bytes = 1000;
    tags[1].tag = "empty one";     tags[1].bytes = 0;      /* nothing alive: no line */
    tags[2].tag = "with space";    tags[2].bytes = 2000;   /* a space becomes '_': a line has three words */
    BudgetLine lines[BUDGET_MAX_LINES];
    const int n = budget_lines(&s, 42, &totals, tags, 3, lines, BUDGET_MAX_LINES);
    CHECK(value_of(lines, n, "vertices") == 1200.0 && value_of(lines, n, "runs") == 6.0);   /* the most of any frame */
    CHECK(value_of(lines, n, "pass_vertices") == 500.0 && value_of(lines, n, "pass_instances") == 42.0);
    CHECK(value_of(lines, n, "lights") == 7.0 && value_of(lines, n, "heap_allocs") == 3.0);
    CHECK(value_of(lines, n, "gpu_bytes") == 3000.0 && value_of(lines, n, "gpu_peak_bytes") == 4000.0);
    CHECK(value_of(lines, n, "gpu.a.mesh") == 1000.0 && value_of(lines, n, "gpu.with_space") == 2000.0);
    CHECK(value_of(lines, n, "gpu.empty_one") < 0.0);
    CHECK(value_of(lines, n, "frame_ms_avg") == 3.0);   /* (2 + 4) / 2 */
    CHECK(value_of(lines, n, "gpu_ms_avg") < 0.0);      /* no GPU time was measured */
    for (int i = 0; i < n; i++) CHECK(budget_part_ok(lines[i].part));
    /* A GPU time, once measured. */
    f.gpu_measured = true;  f.gpu_ms = 1.5;
    bench_stats_add(&s, &f, 10, 1);
    const int m = budget_lines(&s, 42, &totals, tags, 3, lines, BUDGET_MAX_LINES);
    CHECK(value_of(lines, m, "gpu_ms_avg") == 1.5);
    /* Room for fewer lines than there are: it stops, it does not overrun. */
    CHECK(budget_lines(&s, 42, &totals, tags, 3, lines, 3) == 3);
    /* The fixed clock: one tick a frame while a run is active, none otherwise. */
    Budget b;
    SDL_zero(b);
    CHECK(budget_fixed_step(&b) == 0.0);
    b.active = true;
    CHECK(budget_fixed_step(&b) > 0.0 && budget_fixed_step(&b) < 0.1);
}

int main(void)
{
    printf("test_budget\n");
    test_parse_ticks();
    test_part_names();
    test_lines();
    return test_finish();
}
