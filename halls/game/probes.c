/* =============================================================================
 * game/probes.c: the halls lit by baked irradiance probes (see game/probes.h)
 *
 * The bake's level: the halls' brushes (game/level.c) with each material's
 * colour as game/scene_draw.c draws it (clip brushes open: light passes
 * them), the World's lamps at full strength with their layers by the level
 * text's names and groups (systems/lamps3d_probes.h), and the frame's sun
 * and sky. The cache: probe3_load with the hash of that level and the
 * settings; when it is missing or stale, a bake on the GPU (render3d/
 * probe3d_gpu.h; on the CPU's job queue if the GPU's pipelines cannot be
 * made) and probe3_save (not in an unattended run).
 * ============================================================================= */
#include "game/probes.h"

#include <SDL3/SDL.h>
#include "core/bench.h"
#include "core/budget.h"
#include "core/jobs.h"
#include "core/paths.h"
#include "core/snap.h"
#include "core/startup.h"
#include "game/level_text.h"
#include "render3d/depth3d_probes.h"
#include "render3d/probe3d.h"
#include "render3d/probe3d_gpu.h"
#include "systems/lamps3d_probes.h"

static const char *const CACHE_FILE = "halls_probes.prb3";   /* beside the program */

/* Each material's light as game/scene_draw.c draws it (albedo; the patterns shade it a little round this). */
static const Probe3Material MATERIALS[MAT_COUNT] = {
    [MAT_FLOOR] = { .albedo = { 0.30f, 0.31f, 0.34f, 1 } },
    [MAT_WALL] = { .albedo = { 0.42f, 0.44f, 0.48f, 1 } },
    [MAT_CEILING] = { .albedo = { 0.20f, 0.21f, 0.24f, 1 } },
    [MAT_GROUND] = { .albedo = { 0.52f, 0.46f, 0.34f, 1 } },
    [MAT_STONE] = { .albedo = { 0.50f, 0.47f, 0.43f, 1 } },
    [MAT_TRIM] = { .albedo = { 0.36f, 0.38f, 0.42f, 1 } },
    [MAT_CLIP] = { .open = true },
    [MAT_DOOR] = { .albedo = { 0.40f, 0.40f, 0.42f, 1 } },
    [MAT_LIFT] = { .albedo = { 0.40f, 0.40f, 0.42f, 1 } },
};

static struct {
    int          on;       /* -1: not read yet */
    bool         tried;    /* the bake or the load was tried */
    bool         bound;    /* ... and bound: a pass that lost it (made again) binds again; a failure is not tried again */
    Lamps3Probes map;
} g_probes = { .on = -1 };

bool halls_probes_on(void)
{
    if (g_probes.on < 0) {
        const char *v = SDL_getenv("PERDIA_HALLS_PROBES");   /* borrowed: the environment's */
        g_probes.on = v != NULL && SDL_atoi(v) == 1 ? 1 : 0;
    }
    return g_probes.on == 1;
}

/* An unattended run plays by itself and writes no files. */
static bool unattended(void)
{
    return snap_requested() || bench_requested() || budget_requested() || startup_check_requested();
}

/* Bakes 'level' into '*out': on the GPU, else on the CPU's job queue. */
static bool bake(SDL_GPUDevice *gpu, const Probe3Level *level, const Probe3Settings *set, Probe3Block *out, bool *on_gpu)
{
    Probe3Gpu g;
    *on_gpu = gpu != NULL && probe3_gpu_load(&g, gpu);
    if (*on_gpu) {
        const bool ok = probe3_bake_gpu(&g, gpu, level, set, out, NULL);
        probe3_gpu_release(&g, gpu);
        return ok;
    }
    static Jobs jobs;   /* made and shut down round the bake */
    const int workers = SDL_clamp(SDL_GetNumLogicalCPUCores() - 1, 0, JOBS_WORKERS_MAX);
    const bool queued = workers > 0 && jobs_init(&jobs, workers, "halls probes");
    const bool ok = probe3_bake(level, set, queued ? &jobs : NULL, out, NULL);
    if (queued) jobs_shutdown(&jobs);
    return ok;
}

/* The first frame: the cached bake or a new one, bound to 'd'. */
static void make_and_bind(Depth3 *d, Renderer *r, const World *w, const Depth3Scene *scene)
{
    static Probe3Lamp lamps[LAMPS3_MAX];
    lamps3_probe_layers(&w->lamps, level_text_level(), &g_probes.map);
    const int lamp_count = lamps3_probe_lamps(&w->lamps, &g_probes.map, lamps, LAMPS3_MAX);
    const Probe3Level level = { .brushes = w->level.brushes, .brush_count = w->level.brush_count, .materials = MATERIALS,
                                .material_count = MAT_COUNT, .lamps = lamps, .lamp_count = lamp_count, .sun_dir = scene->sun_dir,
                                .sun = scene->sun, .sky_ambient = scene->ambient, .sky_up = scene->sky_up };
    Probe3Settings set;
    probe3_settings_default(&set);   /* a probe every metre, three bounces, 96 rays */
    char path[1024];
    const bool have_path = asset_path(path, sizeof path, CACHE_FILE);
    Probe3Block block;
    const Uint64 t0 = SDL_GetPerformanceCounter();
    const Probe3Load load = have_path ? probe3_load(&block, path, probe3_hash(&level, &set)) : PROBE3_MISSING;
    bool on_gpu = false, ok = load == PROBE3_LOADED;
    if (!ok) ok = bake(renderer_gpu(r), &level, &set, &block, &on_gpu);
    const double ms = (double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    if (!ok) {
        SDL_Log("halls: the probes could not be baked: the halls are lit by their ambient light");
        return;
    }
    if (load != PROBE3_LOADED && have_path && !unattended() && !probe3_save(&block, path)) SDL_Log("halls: %s not written", path);
    SDL_Log("halls: %d probes, %d layers (%d lamp groups), %s in %.0f ms", block.probe_count, block.layer_count, g_probes.map.groups,
            load == PROBE3_LOADED ? "read from the cache" : on_gpu ? "baked on the GPU" : "baked on the CPU", ms);
    g_probes.bound = depth3_probes_bind(d, &block, &level);
    probe3_free(&block);   /* the pass keeps its own GPU copy */
}

void halls_probes_frame(Depth3 *d, Renderer *r, const World *w, const Depth3Scene *scene, float alpha)
{
    if (!halls_probes_on() || d == NULL) return;
    if (!g_probes.tried || (g_probes.bound && !depth3_probes_bound(d))) {
        g_probes.tried = true;
        make_and_bind(d, r, w, scene);
    }
    lamps3_probes_feed(&w->lamps, &g_probes.map, d, alpha);   /* the lamp groups' bounce follows the lamps */
}
