/* =============================================================================
 * core/bench.c: the benchmark mode (see bench.h)
 * ============================================================================= */

#include "core/bench.h"
#include "game/game_info.h"   /* the game's optional hooks (GAME_BENCH_...) are named there */

#include "core/app.h"
#include "core/config.h"
#include "states/state.h"
#include "core/heapcount.h"     /* heap allocations a frame */
#include "render/gpu_ledger.h"  /* GPU objects and bytes */

#define WARMUP_SECONDS   3.0    /* not measured: the scene settles, caches warm up */
#define MEASURE_SECONDS 12.0    /* unless PERDIA_BENCH_SECONDS says otherwise */
#define BIN_MS          0.02
#define BENCH_SEED      2027    /* every benchmark game is the same game */
/* bench_bound_by's thresholds (bench.h says what they mean). */
#define BOUND_CLOSE      1.15   /* serialised: within 15 % of each other is "both" */
#define BOUND_WAIT_GPU   0.20   /* pipelined: waiting this share of the frame or more is the GPU */
#define BOUND_WAIT_CPU   0.05   /* ...and under this share, the CPU */
#define BOUND_BEHIND_CPU 0.50   /* ...if the GPU was done before at least half the frames were ready */

#ifndef GAME_BENCH_SCENES
/* The scenes of a game that lists none: what every game has. */
#ifdef GAME_DEMO_MODE
#define BENCH_DEMO_MODE GAME_DEMO_MODE
#else
#define BENCH_DEMO_MODE MODE_ENDLESS
#endif
static const BenchScene DEFAULT_SCENES[] = {
    { .name = "title screen", .title = true },
    { .name = "the demo",                  .mode = BENCH_DEMO_MODE, .difficulty = DIFFICULTY_NORMAL, .wave = 1 },
    { .name = "the demo, glow off",        .mode = BENCH_DEMO_MODE, .difficulty = DIFFICULTY_NORMAL, .wave = 1, .no_bloom = true },
    { .name = "the demo, CRT on",          .mode = BENCH_DEMO_MODE, .difficulty = DIFFICULTY_NORMAL, .wave = 1, .crt = true },
    { .name = "the demo, vector graphics", .mode = BENCH_DEMO_MODE, .difficulty = DIFFICULTY_NORMAL, .wave = 1, .vectors = true },
    { .name = "the demo, RENDER 1080P",    .mode = BENCH_DEMO_MODE, .difficulty = DIFFICULTY_NORMAL, .wave = 1, .render_1080 = true },
};
#endif

const BenchScene *bench_scenes(int *count)
{
#ifdef GAME_BENCH_SCENES
    return GAME_BENCH_SCENES(count);
#else
    *count = (int)SDL_arraysize(DEFAULT_SCENES);
    return DEFAULT_SCENES;
#endif
}

bool bench_requested(void)
{
    const char *v = SDL_getenv("PERDIA_BENCH");   /* borrowed: owned by the environment */
    return v != NULL && v[0] != '\0' && v[0] != '0';
}

bool bench_in_window(void)
{
    return bench_requested() && SDL_getenv("PERDIA_BENCH_WINDOW") != NULL;
}

void bench_stats_add(BenchStats *s, const BenchFrame *f, Uint32 vertices, Uint32 runs)
{
    const int bin = SDL_clamp((int)(f->frame_ms / BIN_MS), 0, BENCH_BINS - 1);
    s->hist[bin]++;
    s->frames++;
    s->frame_sum  += f->frame_ms;
    s->frame_max   = SDL_max(s->frame_max, f->frame_ms);
    s->update_sum += f->update_ms;  s->update_max = SDL_max(s->update_max, f->update_ms);
    s->ticks      += (Uint64)f->ticks;
    s->draw_sum   += f->draw_ms;    s->draw_max   = SDL_max(s->draw_max, f->draw_ms);
    s->submit_sum += f->submit_ms;  s->submit_max = SDL_max(s->submit_max, f->submit_ms);
    s->max_vertices = SDL_max(s->max_vertices, vertices);
    s->max_runs     = SDL_max(s->max_runs, runs);
    s->wait_sum += f->wait_ms;  s->wait_max = SDL_max(s->wait_max, f->wait_ms);
    if (f->gpu_measured) {
        s->gpu_sum += f->gpu_ms;  s->gpu_max = SDL_max(s->gpu_max, f->gpu_ms);
        s->gpu_frames++;
    }
    if (f->gpu_behind) s->behind_frames++;
    if (f->pass_vertices >= s->max_pass_vertices && f->pass_capacity > 0) {
        s->max_pass_vertices = f->pass_vertices;
        s->pass_capacity     = f->pass_capacity;
    }
    s->pass_dropped += f->pass_dropped;
    s->gpu_created_sum += f->gpu_created;
    s->gpu_created_max  = SDL_max(s->gpu_created_max, f->gpu_created);
    if (f->gpu_created > 0) s->gpu_churn_frames++;
    s->heap_allocs_sum += f->heap_allocs;
    s->heap_allocs_max  = SDL_max(s->heap_allocs_max, f->heap_allocs);
    for (int i = 0; i < 6; i++) s->cull_sum[i] += f->cull[i];
    s->max_pass_lights = SDL_max(s->max_pass_lights, f->pass_lights);
    s->pass_lights_dropped += f->pass_lights_dropped;
}

bool bench_gpu_serial(void)
{
    const char *v = SDL_getenv("PERDIA_BENCH_GPU");   /* borrowed: owned by the environment */
    return v != NULL && v[0] != '\0' && v[0] != '0';
}

double bench_cpu_ms(const BenchStats *s)
{
    if (s->frames == 0) return 0.0;
    const double busy = s->update_sum + s->draw_sum + s->submit_sum - s->wait_sum - s->gpu_sum;
    return SDL_max(busy, 0.0) / (double)s->frames;
}

BenchBound bench_bound_by(const BenchStats *s, bool uncapped)
{
    if (s->frames == 0) return BENCH_BOUND_UNKNOWN;
    const double cpu = bench_cpu_ms(s);
    if (s->gpu_frames > 0) {   /* serialised: the two times side by side */
        const double gpu = s->gpu_sum / (double)s->gpu_frames;
        if (gpu > cpu * BOUND_CLOSE) return BENCH_BOUND_GPU;
        if (cpu > gpu * BOUND_CLOSE) return BENCH_BOUND_CPU;
        return BENCH_BOUND_BOTH;
    }
    /* Pipelined: the CPU only waits (in the swapchain acquire) when the
     * frames it queued have not been shown yet. */
    const double wait_share   = s->frame_sum > 0.0 ? s->wait_sum / s->frame_sum : 0.0;
    const double behind_share = (double)s->behind_frames / (double)s->frames;
    if (wait_share >= BOUND_WAIT_GPU) return uncapped ? BENCH_BOUND_GPU : BENCH_BOUND_DISPLAY;
    if (wait_share < BOUND_WAIT_CPU && behind_share < BOUND_BEHIND_CPU) return BENCH_BOUND_CPU;
    return BENCH_BOUND_BOTH;
}

const char *bench_bound_name(BenchBound b)
{
    switch (b) {
    case BENCH_BOUND_CPU:     return "the CPU";
    case BENCH_BOUND_GPU:     return "the GPU";
    case BENCH_BOUND_DISPLAY: return "the display (vsync on)";
    case BENCH_BOUND_BOTH:    return "both (CPU and GPU close)";
    case BENCH_BOUND_UNKNOWN: break;
    }
    return "unknown";
}

void bench_format_gpu(const BenchStats *s, bool uncapped, char *out, size_t size)
{
    if (size == 0) return;
    const double n = s->frames > 0 ? (double)s->frames : 1.0;
    const char *bound = bench_bound_name(bench_bound_by(s, uncapped));
    if (s->gpu_frames > 0) {
        SDL_snprintf(out, size, "cpu %.2f ms a frame | gpu ~%.2f ms avg, max %.2f (submit to done; CPU and GPU serialised) | bound by: %s",
                     bench_cpu_ms(s), s->gpu_sum / (double)s->gpu_frames, s->gpu_max, bound);
        return;
    }
    const double wait_pct = s->frame_sum > 0.0 ? 100.0 * s->wait_sum / s->frame_sum : 0.0;
    SDL_snprintf(out, size, "cpu %.2f ms a frame | swapchain wait avg %.2f max %.2f ms (%.0f %% of the frame) | gpu still busy at %.0f %% of frames ready | bound by: %s",
                 bench_cpu_ms(s), s->wait_sum / n, s->wait_max, wait_pct, 100.0 * (double)s->behind_frames / n, bound);
}

void bench_format_memory(const BenchStats *s, const GpuLedgerTotals *t, char *out, size_t size)
{
    if (size == 0) return;
    const double n = s->frames > 0 ? (double)s->frames : 1.0;
    const double mb = 1024.0 * 1024.0;
    SDL_snprintf(out, size,
                 "gpu memory: %.1f MB in %u buffers / %u textures / %u transfer (%.1f MB), peak %.1f MB | "
                 "gpu objects created a frame: avg %.2f max %u (%llu frames) | heap allocations a frame: avg %.2f max %u",
                 (double)t->bytes / mb, t->live[GPU_KIND_BUFFER], t->live[GPU_KIND_TEXTURE], t->live[GPU_KIND_TRANSFER],
                 (double)t->live_bytes[GPU_KIND_TRANSFER] / mb, (double)t->peak_bytes / mb,
                 (double)s->gpu_created_sum / n, s->gpu_created_max, (unsigned long long)s->gpu_churn_frames,
                 (double)s->heap_allocs_sum / n, s->heap_allocs_max);
}

int bench_exit_code(const Bench *b)
{
    return b->exit_code;
}

void bench_format_pass(const BenchStats *s, char *out, size_t size)
{
    if (size == 0) return;
    out[0] = '\0';
    if (s->pass_capacity == 0) return;   /* no depth pass this scene */
    const int len = SDL_snprintf(out, size, "depth pass: vertices %u / %u, dropped %llu",
                                 s->max_pass_vertices, s->pass_capacity, (unsigned long long)s->pass_dropped);
    if ((s->max_pass_lights > 0 || s->pass_lights_dropped > 0) && len > 0 && (size_t)len < size) {
        /* Only a scene with lights says so (render3d/depth3d_lights.h). */
        SDL_snprintf(out + len, size - (size_t)len, " | lights shaded %u (most in a frame), dropped %llu",
                     s->max_pass_lights, (unsigned long long)s->pass_lights_dropped);
    }
}

void bench_format_cull(const BenchStats *s, char *out, size_t size)
{
    if (size == 0) return;
    out[0] = '\0';
    if (s->frames == 0 || (s->cull_sum[0] == 0 && s->cull_sum[3] == 0)) return;
    const double n = (double)s->frames;
    SDL_snprintf(out, size, "culling, a frame: mesh copies %.0f, drawn %.0f main, %.0f shadow | ground blocks %.0f, drawn %.0f main, %.0f shadow",
                 (double)s->cull_sum[0] / n, (double)s->cull_sum[1] / n, (double)s->cull_sum[2] / n,
                 (double)s->cull_sum[3] / n, (double)s->cull_sum[4] / n, (double)s->cull_sum[5] / n);
}

Uint32 bench_parse_skip(const char *list)
{
    static const struct { const char *name; Uint32 bit; } PARTS[] = {
        { "shadow", RENDERER_SKIP_SHADOW }, { "meshes", RENDERER_SKIP_MESHES }, { "terrain", RENDERER_SKIP_TERRAIN },
        { "stream", RENDERER_SKIP_STREAM }, { "cull", RENDERER_SKIP_CULL },     { "depth", RENDERER_SKIP_DEPTH },
        { "bloom", RENDERER_SKIP_BLOOM },   { "lampcache", RENDERER_SKIP_LAMP_CACHE },
    };
    Uint32 bits = 0;
    const char *p = list;
    while (p != NULL && *p != '\0') {
        const char *end = SDL_strchr(p, ',');
        const size_t len = end != NULL ? (size_t)(end - p) : SDL_strlen(p);
        bool known = len == 0;   /* an empty name (",,"): nothing */
        for (size_t i = 0; i < SDL_arraysize(PARTS); i++) {
            if (SDL_strlen(PARTS[i].name) == len && SDL_strncmp(p, PARTS[i].name, len) == 0) {
                bits |= PARTS[i].bit;
                known = true;
            }
        }
        if (!known) SDL_Log("BENCH: PERDIA_BENCH_SKIP: no part called '%.*s'", (int)len, p);
        p = end != NULL ? end + 1 : NULL;
    }
    return bits;
}

/* PERDIA_BENCH_PARTS's runs, in order: what each leaves out and its name in the report. */
static const struct { Uint32 bit; const char *name; } PART_RUNS[BENCH_PARTS] = {
    { 0u, "whole" },
    { RENDERER_SKIP_SHADOW, "shadow maps" }, { RENDERER_SKIP_MESHES, "meshes" }, { RENDERER_SKIP_TERRAIN, "ground" },
    { RENDERER_SKIP_STREAM, "streamed" },    { RENDERER_SKIP_DEPTH, "3D pass" },  { RENDERER_SKIP_BLOOM, "bloom" },
    { RENDERER_SKIP_CULL, "culling" },
};

Uint32 bench_part_skip(int part)
{
    return part >= 0 && part < BENCH_PARTS ? PART_RUNS[part].bit : 0u;
}

const char *bench_part_name(int part)
{
    return part >= 0 && part < BENCH_PARTS ? PART_RUNS[part].name : "";
}

void bench_format_parts(const double ms[BENCH_PARTS], bool gpu, char *out, size_t size)
{
    if (size == 0) return;
    size_t at = 0;
    at += (size_t)SDL_snprintf(out, size, "where the time goes (%s ms a frame): whole %.2f", gpu ? "gpu" : "frame", ms[0]);
    for (int p = 1; p < BENCH_PARTS && at < size; p++) {
        /* A part costs what leaving it out saved; culling saves what turning it off costs. */
        const bool saves = PART_RUNS[p].bit == RENDERER_SKIP_CULL;
        const double cost = saves ? ms[p] - ms[0] : ms[0] - ms[p];
        at += (size_t)SDL_snprintf(out + at, size - at, " | %s%s %.2f", PART_RUNS[p].name, saves ? " saves" : "", cost);
    }
}

double bench_stats_percentile(const BenchStats *s, double pct)
{
    /* Walk the histogram from the fastest bin until 'pct' percent of the
     * frames have been passed: that bin's middle is the answer. */
    const Uint64 want = (Uint64)((double)s->frames * pct / 100.0);
    Uint64 seen = 0;
    for (int i = 0; i < BENCH_BINS; i++) {
        seen += s->hist[i];
        if (seen > want) return ((double)i + 0.5) * BIN_MS;
    }
    return (double)BENCH_BINS * BIN_MS;
}

/* Turns vsync off if the window can (IMMEDIATE: no waiting at all; MAILBOX:
 * no waiting, the newest image wins). Without either, vsync stays and the
 * numbers top out at the display's refresh rate. */
static bool uncap_frame_rate(App *app)
{
    const SDL_GPUPresentMode modes[2] = { SDL_GPU_PRESENTMODE_IMMEDIATE, SDL_GPU_PRESENTMODE_MAILBOX };
    for (int i = 0; i < 2; i++) {
        if (SDL_WindowSupportsGPUPresentMode(app->gpu, app->window, modes[i]) &&
            SDL_SetGPUSwapchainParameters(app->gpu, app->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, modes[i])) {
            SDL_Log("BENCH: vsync off (%s)", i == 0 ? "immediate" : "mailbox");
            return true;
        }
    }
    SDL_Log("BENCH: can't turn vsync off; frame times are capped by the display");
    return false;
}

static void setup_scene(App *app)
{
    int count = 0;
    const BenchScene *s = &bench_scenes(&count)[app->bench.scene];
    SDL_zero(app->bench.stats);
    app->bench.scene_time = 0.0;

    if (s->title) {
        app_apply_settings(app);   /* the picture options a scene before may have changed */
        state_reset(app, STATE_TITLE);
    } else {
        /* A demo (nothing counts), then the same World started again as the
         * scene's own fixed game with infinite lives, and skipped ahead. */
        app_start_demo(app);
        GameSetup setup = app->world.setup;   /* a copy: world_start wipes the World it is in */
        setup.mode = s->mode;
        setup.difficulty = s->difficulty;
        setup.seed = BENCH_SEED;
        setup.infinite_lives = true;
        world_start(&app->world, &setup);
        app_apply_settings(app);   /* after the start: it resets what the settings give the World */
        app_dispatch_events(app);
        (void)app_skip_to_wave(&app->world, s->wave);   /* (a game without waves stays at its first) */
        state_reset(app, STATE_DEMO);
    }
    /* The scene's picture options, over the saved settings. */
    if (s->no_bloom) app->renderer.postfx.bloom_enabled = false;
    if (s->crt)      app->renderer.postfx.crt_enabled   = true;
    if (s->vectors)  app->art.sprites_enabled           = false;
    app->renderer.cap_1080 = s->render_1080;
    if ((app->renderer.timing.skip & RENDERER_SKIP_BLOOM) != 0) app->renderer.postfx.bloom_enabled = false;
}

void bench_start(App *app)
{
    Bench *b = &app->bench;
    b->active = true;
    b->scene  = 0;
    b->measure_seconds = MEASURE_SECONDS;
    const char *seconds = SDL_getenv("PERDIA_BENCH_SECONDS");
    if (seconds != NULL && SDL_atof(seconds) > 0.0) b->measure_seconds = SDL_atof(seconds);
    /* The real thing: fullscreen at native resolution (PERDIA_BENCH_WINDOW=1
     * keeps the window as it is, to try the benchmark beside other work: the
     * numbers are then the window's). Never saved: a benchmark is
     * unattended (App.unattended), so app_save does nothing. */
    app->save.settings.fullscreen    = !bench_in_window();
    app->save.settings.render_native = true;
    app->save.settings.game_speed    = 0;   /* full speed */
    app_apply_settings(app);
    b->uncapped = uncap_frame_rate(app);
    /* Fences on every frame from now on (render/renderer_timing.c); with
     * PERDIA_BENCH_GPU each one is waited for: the GPU's own time. */
    b->gpu_serial = bench_gpu_serial();
    renderer_timing_start(&app->renderer, b->gpu_serial);
    if (b->gpu_serial) SDL_Log("BENCH: PERDIA_BENCH_GPU: CPU and GPU serialised, the frame time is their sum");
    if (bench_soak_seconds() > 0.0) {
        /* A soak: the first game scene, for the soak's length (bench.h, "SOAK"). */
        int count = 0;
        const BenchScene *scenes = bench_scenes(&count);
        while (b->scene < count - 1 && scenes[b->scene].title) b->scene++;
        b->soak = true;
        b->measure_seconds = bench_soak_seconds();
        bench_soak_start(app);
    }
    /* PERDIA_BENCH_SKIP: parts left out, to see what each costs (bench.h, "where the time goes"). */
    b->base_skip = bench_parse_skip(SDL_getenv("PERDIA_BENCH_SKIP"));
    app->renderer.timing.skip = b->base_skip;
    if (b->base_skip != 0) SDL_Log("BENCH: PERDIA_BENCH_SKIP=%s: parts of the frame left out", SDL_getenv("PERDIA_BENCH_SKIP"));
    const char *parts = SDL_getenv("PERDIA_BENCH_PARTS");   /* borrowed: owned by the environment */
    b->parts = parts != NULL && parts[0] != '\0' && parts[0] != '0';
    b->part = 0;
    if (b->parts) SDL_Log("BENCH: PERDIA_BENCH_PARTS: each scene %d times, the whole frame and then without each part", BENCH_PARTS);
    setup_scene(app);
}

static void report(const App *app, const BenchScene *scene)
{
    const BenchStats *s = &app->bench.stats;
    if (s->frames == 0) return;
    const double n = (double)s->frames, avg = s->frame_sum / n;
    SDL_Log("BENCH | %-30s | %6.0f fps | frame avg %.2f  p50 %.2f  p95 %.2f  p99 %.2f  max %.2f ms",
            scene->name, 1000.0 / avg, avg, bench_stats_percentile(s, 50), bench_stats_percentile(s, 95),
            bench_stats_percentile(s, 99), s->frame_max);
    SDL_Log("BENCH |   update %.3f ms per tick (worst frame %.2f) | draw avg %.3f max %.2f | submit avg %.3f max %.2f ms | %ux%u",
            s->ticks ? s->update_sum / (double)s->ticks : 0.0, s->update_max, s->draw_sum / n, s->draw_max,
            s->submit_sum / n, s->submit_max, app->renderer.postfx.width, app->renderer.postfx.height);
    SDL_Log("BENCH |   peaks: vertices %u / %d, draw runs %u / %d",
            s->max_vertices, RENDERER_MAX_VERTICES, s->max_runs, RENDERER_MAX_RUNS);
    char line[256];
    bench_format_gpu(s, app->bench.uncapped, line, sizeof line);
    SDL_Log("BENCH |   %s", line);
    bench_format_pass(s, line, sizeof line);
    if (line[0] != '\0') SDL_Log("BENCH |   %s", line);
    GpuLedgerTotals totals;
    gpu_ledger_totals(&totals);
    bench_format_memory(s, &totals, line, sizeof line);
    SDL_Log("BENCH |   %s", line);
    bench_format_cull(s, line, sizeof line);
    if (line[0] != '\0') SDL_Log("BENCH |   %s", line);
}

/* PERDIA_BENCH_PARTS: notes this run's time a frame and starts the scene
 * again without the next part (true); false when the scene's runs are done
 * (the "where the time goes" line logged, the parts back as they were). */
static bool next_part(App *app)
{
    Bench *b = &app->bench;
    if (!b->parts) return false;
    const BenchStats *s = &b->stats;
    const bool gpu = s->gpu_frames > 0;
    b->part_ms[b->part] = gpu ? s->gpu_sum / (double)s->gpu_frames : s->frames > 0 ? s->frame_sum / (double)s->frames : 0.0;
    b->part++;
    if (b->part < BENCH_PARTS) {
        app->renderer.timing.skip = b->base_skip | bench_part_skip(b->part);
        setup_scene(app);   /* the same scene again: stats and time reset */
        return true;
    }
    char line[512];
    bench_format_parts(b->part_ms, gpu, line, sizeof line);
    SDL_Log("BENCH |   %s", line);
    b->part = 0;
    app->renderer.timing.skip = b->base_skip;
    return false;
}

/* Copies what the renderer measured this frame into app->bench.now. */
static void take_renderer_numbers(App *app)
{
    BenchFrame *f = &app->bench.now;
    const RendererTiming *t = &app->renderer.timing;
    const RendererStats rs = renderer_stats(&app->renderer);
    f->wait_ms      = t->wait_ms;
    f->gpu_measured = t->serial && t->gpu_ms >= 0.0;
    f->gpu_ms       = f->gpu_measured ? t->gpu_ms : 0.0;
    f->gpu_behind   = t->gpu_behind;
    f->pass_vertices = rs.pass_vertices;
    f->pass_capacity = rs.pass_capacity;
    f->pass_dropped  = rs.pass_dropped;
    GpuLedgerTotals totals;
    gpu_ledger_totals(&totals);   /* the frame gpu_ledger_frame_end just closed */
    f->gpu_created = totals.frame_created;
    f->heap_allocs = heapcount_last_frame();
    const Uint32 cull[6] = { rs.cull.instances, rs.cull.instances_main, rs.cull.instances_shadow,
                             rs.cull.blocks, rs.cull.blocks_main, rs.cull.blocks_shadow };
    SDL_memcpy(f->cull, cull, sizeof cull);
    f->pass_lights   = rs.pass_lights;
    f->pass_lights_dropped = rs.pass_lights_dropped;
}

void bench_frame(App *app)
{
    Bench *b = &app->bench;
    if (!b->active) return;
    int count = 0;
    const BenchScene *scenes = bench_scenes(&count);
    take_renderer_numbers(app);
    const BenchFrame *f = &b->now;
    b->scene_time += f->frame_ms / 1000.0;
    app->screens.demo.time = 0.0f;   /* a demo normally ends after tune.demo_seconds; a benchmark decides itself */
#ifdef GAME_BENCH_FRAME
    if (!scenes[b->scene].title) GAME_BENCH_FRAME(&app->world, b->scene, f->frame_ms / 1000.0);
#endif
    if (b->scene_time > WARMUP_SECONDS) {
        bench_stats_add(&b->stats, f, app->renderer.vertex_count, app->renderer.run_count);
    }
    if (b->soak) {
        if (b->scene_time > WARMUP_SECONDS) {
            const bool last = b->scene_time >= WARMUP_SECONDS + b->measure_seconds;
            bench_soak_frame(app, b->scene_time - WARMUP_SECONDS, last);   /* a sample when due; at the end the verdict, and quits */
        }
        return;
    }
    if (b->scene_time >= WARMUP_SECONDS + b->measure_seconds) {
        if (b->part == 0) report(app, &scenes[b->scene]);   /* the whole frame's; the later runs only time it */
        if (next_part(app)) return;
        b->scene++;
        if (b->scene >= count) {
            SDL_Log("BENCH: done");
            b->active = false;
            renderer_timing_stop(&app->renderer);
            app_quit(app);
            return;
        }
        setup_scene(app);
    }
}
