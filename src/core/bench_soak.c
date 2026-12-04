/* =============================================================================
 * core/bench_soak.c: the soak run (PERDIA_BENCH_SOAK; see core/bench.h, "SOAK")
 *
 * A soak plays one scene for minutes and asks one question: does anything
 * keep GROWING? It samples, every interval, the numbers that grow when
 * something leaks or churns: the GPU ledger (render/gpu_ledger.h), the
 * process's resident memory, the heap blocks alive (core/heapcount.h). The
 * verdict compares the first sample with the least of the last third: a
 * leak raises even the lowest values, a passing spike does not.
 *
 * The samples are a static array (BENCH_SOAK_MAX_SAMPLES): no allocation,
 * and not on the stack with the App.
 * ============================================================================= */
#include "core/bench.h"

#include "core/app.h"
#include "core/heapcount.h"
#include "render/gpu_ledger.h"

#define SOAK_EVERY_SECONDS 30.0           /* unless PERDIA_BENCH_SOAK_EVERY says otherwise */
#define MB (1024.0 * 1024.0)
/* The verdict's limits (bench.h, bench_soak_verdict). */
#define GROW_GPU_BYTES   (1024.0 * 1024.0)
#define GROW_GPU_OBJECTS 8
#define GROW_RSS_BYTES   (32.0 * 1024.0 * 1024.0)
#define GROW_HEAP_BLOCKS 1000
#define CHURN_SHARE      0.01              /* frames that make GPU objects, of the steady ones */

static BenchSoakSample g_samples[BENCH_SOAK_MAX_SAMPLES];
static int             g_count;

double bench_soak_seconds(void)
{
    const char *v = SDL_getenv("PERDIA_BENCH_SOAK");   /* borrowed: owned by the environment */
    const double minutes = v != NULL ? SDL_atof(v) : 0.0;
    return minutes > 0.0 ? minutes * 60.0 : 0.0;
}

const char *bench_soak_verdict_name(BenchSoakVerdict v)
{
    switch (v) {
    case BENCH_SOAK_STABLE:    return "STABLE";
    case BENCH_SOAK_GROWING:   return "GROWING";
    case BENCH_SOAK_CHURNING:  return "CHURNING";
    case BENCH_SOAK_TOO_SHORT: break;
    }
    return "TOO SHORT";
}

/* Appends to 'out' (its 0 kept at the end, never past 'size'). */
static void append(char *out, size_t size, const char *text)
{
    const size_t used = SDL_strlen(out);
    if (used + 1 < size) SDL_strlcpy(out + used, text, size - used);
}

BenchSoakVerdict bench_soak_verdict(const BenchSoakSample *x, int n, char *why, size_t size)
{
    if (size == 0) return BENCH_SOAK_TOO_SHORT;
    why[0] = '\0';
    if (x == NULL || n < 2) {
        SDL_snprintf(why, size, "%d sample(s): nothing to compare (run for more than two intervals)", n);
        return BENCH_SOAK_TOO_SHORT;
    }
    /* The least of the last third of the samples after the first. */
    const int tail = SDL_max(1, (n - 1) / 3);
    BenchSoakSample low = x[n - 1];
    for (int i = n - tail; i < n; i++) {
        low.gpu_bytes = SDL_min(low.gpu_bytes, x[i].gpu_bytes);
        low.gpu_objects = SDL_min(low.gpu_objects, x[i].gpu_objects);
        low.rss_bytes = SDL_min(low.rss_bytes, x[i].rss_bytes);
        low.heap_live = SDL_min(low.heap_live, x[i].heap_live);
    }
    const double gpu = (double)low.gpu_bytes - (double)x[0].gpu_bytes;
    const long long objects = (long long)low.gpu_objects - (long long)x[0].gpu_objects;
    const double rss = x[0].rss_bytes > 0 && low.rss_bytes > 0 ? (double)low.rss_bytes - (double)x[0].rss_bytes : 0.0;
    const long long heap = (long long)(low.heap_live - x[0].heap_live);
    Uint64 frames = 0, churn = 0, created = 0;
    for (int i = 1; i < n; i++) {
        frames += x[i].frames;
        churn += x[i].churn_frames;
        created += x[i].gpu_created;
    }
    const bool grew_gpu = gpu > GROW_GPU_BYTES || objects > GROW_GPU_OBJECTS;
    const bool grew_rss = rss > GROW_RSS_BYTES;
    const bool grew_heap = heap > GROW_HEAP_BLOCKS;
    const bool churning = frames > 0 && (double)churn > CHURN_SHARE * (double)frames;
    char part[160];
    SDL_snprintf(part, sizeof part, "gpu %+.2f MB, %+lld objects%s; ", gpu / MB, objects, grew_gpu ? " (GROWING)" : "");
    append(why, size, part);
    SDL_snprintf(part, sizeof part, "rss %+.1f MB%s; ", rss / MB, grew_rss ? " (GROWING)" : "");
    append(why, size, part);
    SDL_snprintf(part, sizeof part, "heap %+lld blocks%s; ", heap, grew_heap ? " (GROWING)" : "");
    append(why, size, part);
    SDL_snprintf(part, sizeof part, "gpu objects made in %llu of %llu steady frames (%llu objects)%s",
                 (unsigned long long)churn, (unsigned long long)frames, (unsigned long long)created, churning ? " (CHURNING)" : "");
    append(why, size, part);
    if (grew_gpu || grew_rss || grew_heap) return BENCH_SOAK_GROWING;
    return churning ? BENCH_SOAK_CHURNING : BENCH_SOAK_STABLE;
}

void bench_soak_format(const BenchSoakSample *s, char *out, size_t size)
{
    if (size == 0) return;
    const int minutes = (int)(s->seconds / 60.0), seconds = (int)s->seconds % 60;
    char vram[48] = "vram ?";
    if (s->vram_bytes > 0) SDL_snprintf(vram, sizeof vram, "vram %.2f GB (all programs)", (double)s->vram_bytes / (MB * 1024.0));
    SDL_snprintf(out, size,
                 "%3d:%02d | gpu %.1f MB in %u objects, %llu made | rss %.1f MB | heap %lld blocks, %.2f allocs a frame (max %u) | "
                 "frame p50 %.2f p99 %.2f ms | %s",
                 minutes, seconds, (double)s->gpu_bytes / MB, s->gpu_objects, (unsigned long long)s->gpu_created,
                 (double)s->rss_bytes / MB, (long long)s->heap_live, s->heap_per_frame, s->heap_max, s->p50_ms, s->p99_ms, vram);
}

void bench_soak_start(App *app)
{
    Bench *b = &app->bench;
    g_count = 0;
    const char *every = SDL_getenv("PERDIA_BENCH_SOAK_EVERY");   /* borrowed: owned by the environment */
    b->soak_every = every != NULL && SDL_atof(every) >= 1.0 ? SDL_atof(every) : SOAK_EVERY_SECONDS;
    b->soak_next = b->soak_every;
    int count = 0;
    const BenchScene *scenes = bench_scenes(&count);
    SDL_Log("SOAK: '%s' for %.1f minutes, a sample every %.0f s%s", scenes[b->scene].name, b->measure_seconds / 60.0,
            b->soak_every, heapcount_installed() ? "" : " (heap allocations not counted: heapcount_install did not run first)");
}

/* A sample of the interval just ended (app->bench.stats), logged and kept; the interval's numbers start again. */
static void take_sample(App *app, double measured)
{
    BenchStats *s = &app->bench.stats;
    GpuLedgerTotals t;
    gpu_ledger_totals(&t);
    const BenchSoakSample x = {
        .seconds = measured, .gpu_bytes = t.bytes, .gpu_objects = t.count, .gpu_created = s->gpu_created_sum,
        .frames = s->frames, .churn_frames = s->gpu_churn_frames, .rss_bytes = heapcount_rss_bytes(),
        .heap_live = heapcount_live(), .heap_per_frame = s->frames > 0 ? (double)s->heap_allocs_sum / (double)s->frames : 0.0,
        .heap_max = s->heap_allocs_max, .p50_ms = bench_stats_percentile(s, 50), .p99_ms = bench_stats_percentile(s, 99),
        .vram_bytes = heapcount_vram_used_bytes(),
    };
    const int at = g_count < BENCH_SOAK_MAX_SAMPLES ? g_count++ : BENCH_SOAK_MAX_SAMPLES - 1;
    g_samples[at] = x;
    char line[320];
    bench_soak_format(&x, line, sizeof line);
    SDL_Log("SOAK | %s", line);
    SDL_zerop(s);
}

void bench_soak_frame(App *app, double measured, bool last)
{
    Bench *b = &app->bench;
    if (measured >= b->soak_next) {
        take_sample(app, measured);
        b->soak_next += b->soak_every;
    } else if (last && (g_count == 0 || measured - (b->soak_next - b->soak_every) >= b->soak_every / 3.0)) {
        take_sample(app, measured);   /* the end, with a third of an interval or more since the last sample */
    }
    if (!last) return;
    char why[512];
    const BenchSoakVerdict v = bench_soak_verdict(g_samples, SDL_min(g_count, BENCH_SOAK_MAX_SAMPLES), why, sizeof why);
    SDL_Log("SOAK: %s | %s", bench_soak_verdict_name(v), why);
    b->exit_code = v == BENCH_SOAK_GROWING || v == BENCH_SOAK_CHURNING ? BENCH_EXIT_SOAK_FAILED : 0;
    b->active = false;
    renderer_timing_stop(&app->renderer);
    app_quit(app);
}
