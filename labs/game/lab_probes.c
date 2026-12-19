/* =============================================================================
 * game/lab_probes.c: the PROBES lab: light that bounces, baked into probes
 * (render3d/probe3d.h)
 *
 * What it shows: two rooms side by side, seen from above with their
 * ceilings and near walls cut away. The west room has one warm lamp and a
 * red wall; a doorway leads into the east room, which has a skylight
 * open to a blue sky and a low sun. The bake (a pure function of the
 * brushes, the lamp, the sky and the sun) fills a grid of probes every 0.75
 * m; each probe is drawn as a small ball shaded by the light it holds,
 * side by side (a ball's side facing the red wall shows the red the wall
 * sends back). The rooms' faces show what the lit pass shows with the
 * probes bound (the PROBE LIGHT lab draws it with the pass itself): their
 * colour times the lamp's and the sun's own light (shadows traced here)
 * plus the probes' light read at that place (probe3_light_at, the sampling
 * rule the shaders run).
 *
 * Controls: ALT: bounces on and off (light after one bounce only, or after
 * four); FIRE: the lamp on and off (its layer's weight in the mix, nothing
 * baked again); MOVE UP: show the probes inside walls (invalid: magenta);
 * MOVE DOWN: shut or open a door in the doorway (the level changes: both
 * bakes are made again, on the GPU when there is one, as a game would when
 * its level changes while it runs); MOVE and LOOK left / right: turn the view.
 *
 * THE GPU: the first time the lab is drawn with a GPU, the level is baked
 * there too (render3d/probe3d_gpu.h), timed, and held to the CPU's bake
 * (probe3_compare); the readout says how near.
 *
 * Nothing 3D is drawn in the lit pass's own light: the scene has no lamps,
 * no sun and no ambient, and every face and ball is drawn by its glow
 * (albedo x emissive), so what is seen is exactly what this lab worked out.
 *
 * The bakes are drawing state, not the lab's state: they are a pure
 * function of this file's constants, made the first time the lab is drawn
 * (or checked) and kept in file-scope statics (g_bake); the state holds
 * only the switches and the view, so two runs from one seed match byte for
 * byte. The bake's time is measured there, never in the update.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/jobs.h"
#include "physics/brush3d.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/glow3d.h"
#include "render3d/orient3d.h"
#include "render3d/probe3d.h"
#include "render3d/probe3d_gpu.h"
#include "game/labs_gpu.h"
#include "render/gpu_compute.h"

typedef struct LabProbes {
    bool  bounces;           /* the bake with bounces (else light after one bounce only) */
    bool  lamp_on;
    bool  show_invalid;
    bool  door_shut;         /* a door in the doorway: the level changed, baked again (on the GPU when there is one) */
    float yaw, prev_yaw;     /* the view's turn, radians */
    int   toggles;           /* switches thrown (the check reads it) */
} LabProbes;

static void lab_probes_start(LabProbes *s, Uint64 seed);
static void lab_probes_update(LabProbes *s, const LabTick *t);
static void lab_probes_draw(const LabProbes *s, Renderer *r, float alpha, float time);
static void lab_probes_bot(const LabProbes *s, Input *in, Uint64 tick);

/* ---- The level: two rooms, a doorway, a red wall, a skylight -------------------- */

enum { MAT_FLOOR, MAT_WALL, MAT_RED, MAT_CEILING, MAT_COUNT };
enum { LAB_BRUSHES = 16, LAB_TILES = 4096, LAMP_LAYER = PROBE3_LAYER_LAMPS };

static const Probe3Material MATERIALS[MAT_COUNT] = {
    [MAT_FLOOR] = { .albedo = { 0.55f, 0.52f, 0.48f, 1 } },
    [MAT_WALL] = { .albedo = { 0.62f, 0.62f, 0.60f, 1 } },
    [MAT_RED] = { .albedo = { 0.70f, 0.08f, 0.06f, 1 } },
    [MAT_CEILING] = { .albedo = { 0.60f, 0.60f, 0.60f, 1 } },
};
static const Vec3  ROOM_A_LO = { -6.0f, 0.0f, -3.0f }, ROOM_A_HI = { 0.0f, 3.0f, 3.0f };      /* the lamp's room */
static const Vec3  ROOM_B_LO = { 0.25f, 0.0f, -3.0f }, ROOM_B_HI = { 6.25f, 3.0f, 3.0f };    /* the skylit room */
static const float THICK = 0.25f;           /* walls, floor and ceiling, metres */
static const float DOOR_HALF = 0.7f;        /* the doorway: z within this of 0 ... */
static const float DOOR_TOP = 2.2f;         /* ... and below this */
static const Vec3  SKY_LO = { 1.75f, 3.0f, -1.5f }, SKY_HI = { 4.75f, 3.25f, 1.5f };   /* the skylight's hole */
static const Vec3  LAMP_POS = { -4.2f, 2.5f, 1.0f };
static const float LAMP_RADIUS = 9.0f;
static const Color LAMP_COLOR = { 2.2f, 1.85f, 1.3f, 1 };
static const Vec3  SUN_DIR = { 0.25f, 1.0f, 0.35f };
static const Color SUN_COLOR = { 2.6f, 2.35f, 1.95f, 1 };
static const Color SKY_AMBIENT = { 0.06f, 0.08f, 0.14f, 1 };
static const Color SKY_UP = { 0.35f, 0.5f, 0.9f, 1 };
static const float PROBE_SPACING = 0.75f;   /* metres between probes */
static const int   BOUNCES = 3;             /* passes after the first in the bake with bounces */
static const int   RAY_SETS = 4;            /* 48 rays each: 192 a probe (the small bright skylight wants many) */
static const float TILE = 0.5f;             /* metres: the faces are drawn in squares this big */

/* The view and the drawing. */
static const Vec3  VIEW_MIDDLE = { 0.1f, 0.4f, 0.4f };
static const float VIEW_DIST = 15.0f;
static const float VIEW_PITCH = 0.86f;      /* radians down */
static const float VIEW_FOV = 1.2f;
static const float TURN_RATE = 0.9f;        /* radians a second at a full push */
static const float BALL_RADIUS = 0.11f;
static const Color INVALID_COLOR = { 2.0f, 0.1f, 1.6f, 1 };
static const float HUD_X = 40.0f, HUD_Y = 850.0f, HUD_STEP = 34.0f, HUD_SIZE = 20.0f;
static const Color HUD_TEXT = { 0.85f, 0.92f, 1.0f, 1 }, HUD_DIM = { 0.55f, 0.65f, 0.75f, 1 };
static const Color WHITE = { 1, 1, 1, 1 }, BLACK = { 0, 0, 0, 1 };

/* The bot's times: one bounce until 4 s, bounces on at 4 s, the lamp off at 8 s, on with the invalid probes at
 * 12 s, the invalid probes off and the door shut at 16 s. */
enum { BOT_BOUNCES = GAME_TICK_RATE * 4, BOT_LAMP_OFF = GAME_TICK_RATE * 8, BOT_INVALID = GAME_TICK_RATE * 12,
       BOT_DOOR = GAME_TICK_RATE * 16 };

/* One square of a room's face as drawn: its corners, normal, albedo and
 * the lamp's and the sun's own light on its middle (shadows traced). */
typedef struct LabTile {
    Vec3  corner[4], middle, normal;
    Color albedo;
    Color lamp, sun;
} LabTile;

/* The bakes and the tiles: drawing state (see the file's head). */
static struct {
    bool           made, ok;
    bool           door_shut;             /* the level the bakes below are of */
    Brush3         brushes[LAB_BRUSHES];
    int            brush_count;
    Probe3Block    one, bounced;          /* bounces 0 and BOUNCES */
    Probe3Stats    stats;                 /* the bounced bake's */
    float          bake_ms, one_ms;       /* the CPU's time for each, milliseconds (the first bake) */
    int            workers;
    float         *mixed;                 /* probe3_mix_floats of the bounced bake (the same for both) */
    int            mixed_probes;          /* the probes 'mixed' has room for */
    LabTile        tiles[LAB_TILES];
    int            tile_count;
    /* The GPU's bake: the pipelines, its time, and how it compares with the CPU's. */
    Probe3Gpu      gpu;
    bool           gpu_checked, gpu_ok;
    float          gpu_ms, rebake_ms;     /* the GPU's bake of the first level; the last bake after the door moved */
    bool           rebake_on_gpu;
    Probe3Compare  diff;
    bool           mix_ok;
    float          mix_diff;              /* the largest difference of the GPU's mix from the CPU's */
    SDL_GPUDevice *gpu_device;            /* BORROWED: the device the pipelines were made on */
} g_bake;

static void add_box(Vec3 lo, Vec3 hi, int material)
{
    if (g_bake.brush_count < LAB_BRUSHES) brush3_box(&g_bake.brushes[g_bake.brush_count++], lo, hi, material);
}

/* The rooms' brushes (all boxes): floor, ceilings round the skylight, walls, the wall with the doorway (and its door). */
static void build_level(bool door_shut)
{
    const float x0 = ROOM_A_LO.x - THICK, x1 = ROOM_B_HI.x + THICK, z0 = ROOM_A_LO.z - THICK, z1 = ROOM_A_HI.z + THICK;
    const float top = ROOM_A_HI.y, wall = ROOM_A_HI.x;   /* the dividing wall runs from x 0 to 0.25 */
    g_bake.brush_count = 0;
    add_box(vec3(x0, -THICK, z0), vec3(x1, 0.0f, z1), MAT_FLOOR);
    add_box(vec3(x0, top, z0), vec3(ROOM_B_LO.x, top + THICK, z1), MAT_CEILING);
    add_box(vec3(ROOM_B_LO.x, top, z0), vec3(x1, top + THICK, SKY_LO.z), MAT_CEILING);
    add_box(vec3(ROOM_B_LO.x, top, SKY_HI.z), vec3(x1, top + THICK, z1), MAT_CEILING);
    add_box(vec3(ROOM_B_LO.x, top, SKY_LO.z), vec3(SKY_LO.x, top + THICK, SKY_HI.z), MAT_CEILING);
    add_box(vec3(SKY_HI.x, top, SKY_LO.z), vec3(x1, top + THICK, SKY_HI.z), MAT_CEILING);
    add_box(vec3(x0, 0.0f, z0), vec3(ROOM_A_LO.x, top, z1), MAT_WALL);                       /* west */
    add_box(vec3(ROOM_B_HI.x, 0.0f, z0), vec3(x1, top, z1), MAT_WALL);                       /* east */
    add_box(vec3(ROOM_A_LO.x, 0.0f, z0), vec3(ROOM_B_HI.x, top, ROOM_A_LO.z), MAT_WALL);     /* south */
    add_box(vec3(ROOM_A_LO.x, 0.0f, ROOM_A_HI.z), vec3(wall, top, z1), MAT_RED);             /* north of the lamp's room */
    add_box(vec3(wall, 0.0f, ROOM_A_HI.z), vec3(ROOM_B_HI.x, top, z1), MAT_WALL);            /* north of the other */
    add_box(vec3(wall, 0.0f, ROOM_A_LO.z), vec3(ROOM_B_LO.x, top, -DOOR_HALF), MAT_WALL);    /* the doorway's sides */
    add_box(vec3(wall, 0.0f, DOOR_HALF), vec3(ROOM_B_LO.x, top, ROOM_A_HI.z), MAT_WALL);
    add_box(vec3(wall, DOOR_TOP, -DOOR_HALF), vec3(ROOM_B_LO.x, top, DOOR_HALF), MAT_WALL);  /* its lintel */
    if (door_shut) add_box(vec3(wall, 0.0f, -DOOR_HALF), vec3(ROOM_B_LO.x, DOOR_TOP, DOOR_HALF), MAT_WALL);
}

static Probe3Lamp lab_lamp(void)
{
    const Depth3Lamp lamp = { .light = { .pos = LAMP_POS, .radius = LAMP_RADIUS, .color = LAMP_COLOR } };
    return probe3_lamp(&lamp, LAMP_LAYER);
}

static Probe3Level lab_level(const Probe3Lamp *lamp)
{
    return (Probe3Level){ .brushes = g_bake.brushes, .brush_count = g_bake.brush_count, .materials = MATERIALS,
                          .material_count = MAT_COUNT, .lamps = lamp, .lamp_count = 1, .sun_dir = SUN_DIR,
                          .sun = SUN_COLOR, .sky_ambient = SKY_AMBIENT, .sky_up = SKY_UP };
}

/* ---- The faces as drawn: squares with their direct light --------------------------- */

static bool in_room(Vec3 p)
{
    const bool a = p.x > ROOM_A_LO.x && p.x < ROOM_A_HI.x && p.y > ROOM_A_LO.y && p.y < ROOM_A_HI.y && p.z > ROOM_A_LO.z && p.z < ROOM_A_HI.z;
    const bool b = p.x > ROOM_B_LO.x && p.x < ROOM_B_HI.x && p.y > ROOM_B_LO.y && p.y < ROOM_B_HI.y && p.z > ROOM_B_LO.z && p.z < ROOM_B_HI.z;
    const bool door = !g_bake.door_shut && p.x >= ROOM_A_HI.x && p.x <= ROOM_B_LO.x && SDL_fabsf(p.z) < DOOR_HALF && p.y < DOOR_TOP;
    return a || b || door;
}

/* Does anything stand between 'from' and 'to'? (A point traced through the brushes.) */
static bool shadowed(Vec3 from, Vec3 to)
{
    Trace3 t;
    const Vec3 zero = vec3(0.0f, 0.0f, 0.0f);
    brush3_trace_begin(&t);
    for (int i = 0; i < g_bake.brush_count; i++) {
        if (brush3_trace_may_touch(&g_bake.brushes[i], from, to, zero)) brush3_trace_clip(&t, &g_bake.brushes[i], i, from, to, zero);
    }
    return t.fraction < 1.0f || t.start_solid;
}

/* The lamp's light on a face (the lit pass's rule, engine_lit3d.glsl) and the sun's, shadows traced. */
static void tile_light(LabTile *tile)
{
    const Vec3 at = vec3_add(tile->middle, vec3_scale(tile->normal, 0.01f));
    const Vec3 to = vec3_sub(LAMP_POS, at);
    const float len = vec3_length(to);
    const float fall = SDL_max(0.0f, 1.0f - len / LAMP_RADIUS);
    const float facing = SDL_max(0.0f, vec3_dot(tile->normal, vec3_scale(to, 1.0f / SDL_max(len, 1e-4f))));
    const float k = shadowed(at, LAMP_POS) ? 0.0f : fall * fall * facing;
    tile->lamp = color_scale(LAMP_COLOR, k);
    const Vec3 sun = vec3_normalise(SUN_DIR, vec3(0, 1, 0));
    const float sun_facing = SDL_max(0.0f, vec3_dot(tile->normal, sun));
    const bool lit = sun_facing > 0.0f && !shadowed(at, vec3_add(at, vec3_scale(sun, 40.0f)));
    tile->sun = color_scale(SUN_COLOR, lit ? sun_facing : 0.0f);
}

/* Cuts face 'plane' of brush 'i' (a rectangle square to the axes) into squares facing into the rooms. */
static void add_face_tiles(int i, int plane)
{
    Vec3 pts[BRUSH3_MAX_FACE_POINTS];
    const Brush3 *b = &g_bake.brushes[i];
    if (brush3_face(b, plane, pts) != 4) return;
    const Vec3 n = b->planes[plane].normal;
    const Vec3 u = vec3_sub(pts[1], pts[0]), v = vec3_sub(pts[3], pts[0]);
    const int nu = SDL_max(1, (int)SDL_ceilf(vec3_length(u) / TILE)), nv = SDL_max(1, (int)SDL_ceilf(vec3_length(v) / TILE));
    for (int a = 0; a < nu; a++) {
        for (int c = 0; c < nv && g_bake.tile_count < LAB_TILES; c++) {
            LabTile *t = &g_bake.tiles[g_bake.tile_count];
            const float a0 = (float)a / (float)nu, a1 = (float)(a + 1) / (float)nu;
            const float c0 = (float)c / (float)nv, c1 = (float)(c + 1) / (float)nv;
            t->corner[0] = vec3_add(pts[0], vec3_add(vec3_scale(u, a0), vec3_scale(v, c0)));
            t->corner[1] = vec3_add(pts[0], vec3_add(vec3_scale(u, a1), vec3_scale(v, c0)));
            t->corner[2] = vec3_add(pts[0], vec3_add(vec3_scale(u, a1), vec3_scale(v, c1)));
            t->corner[3] = vec3_add(pts[0], vec3_add(vec3_scale(u, a0), vec3_scale(v, c1)));
            t->middle = vec3_scale(vec3_add(t->corner[0], t->corner[2]), 0.5f);
            t->normal = n;
            if (!in_room(vec3_add(t->middle, vec3_scale(n, 0.05f)))) continue;   /* a face no one inside sees */
            t->albedo = MATERIALS[b->material].albedo;
            tile_light(t);
            g_bake.tile_count++;
        }
    }
}

/* The settings of both bakes ('bounces' passes after the first). */
static Probe3Settings lab_settings(int bounces)
{
    Probe3Settings set;
    probe3_settings_default(&set);
    set.spacing = PROBE_SPACING;
    set.ray_sets = RAY_SETS;
    set.bounces = bounces;
    return set;
}

/* Both bakes of the level as it is on the CPU, on a job queue made for them; milliseconds each. */
static bool bake_cpu(const Probe3Level *level, float *one_ms, float *bounced_ms)
{
    static Jobs jobs;   /* made and shut down round the bakes */
    g_bake.workers = SDL_clamp(SDL_GetNumLogicalCPUCores() - 1, 0, JOBS_WORKERS_MAX);
    const bool queued = g_bake.workers > 0 && jobs_init(&jobs, g_bake.workers, "probe bake");
    const Probe3Settings one = lab_settings(0), bounced = lab_settings(BOUNCES);
    const Uint64 t0 = SDL_GetPerformanceCounter();
    bool ok = probe3_bake(level, &one, queued ? &jobs : NULL, &g_bake.one, NULL);
    const Uint64 t1 = SDL_GetPerformanceCounter();
    ok = ok && probe3_bake(level, &bounced, queued ? &jobs : NULL, &g_bake.bounced, &g_bake.stats);
    const Uint64 t2 = SDL_GetPerformanceCounter();
    if (queued) jobs_shutdown(&jobs);
    const double tick_ms = 1000.0 / (double)SDL_GetPerformanceFrequency();
    *one_ms = (float)((double)(t1 - t0) * tick_ms);
    *bounced_ms = (float)((double)(t2 - t1) * tick_ms);
    return ok;
}

/* The level with or without its door, baked (on 'gpu' when given, else on the CPU), its faces cut. */
static bool bake_level(bool door_shut, SDL_GPUDevice *gpu)
{
    probe3_free(&g_bake.one);
    probe3_free(&g_bake.bounced);
    g_bake.door_shut = door_shut;
    build_level(door_shut);
    const Probe3Lamp lamp = lab_lamp();
    const Probe3Level level = lab_level(&lamp);
    bool ok;
    if (gpu != NULL) {
        const Probe3Settings one = lab_settings(0), bounced = lab_settings(BOUNCES);
        const Uint64 t0 = SDL_GetPerformanceCounter();
        ok = probe3_bake_gpu(&g_bake.gpu, gpu, &level, &one, &g_bake.one, NULL) &&
             probe3_bake_gpu(&g_bake.gpu, gpu, &level, &bounced, &g_bake.bounced, &g_bake.stats);
        g_bake.rebake_ms = (float)((double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency());
    } else {
        float one_ms = 0.0f, bounced_ms = 0.0f;
        ok = bake_cpu(&level, &one_ms, &bounced_ms);
        g_bake.rebake_ms = one_ms + bounced_ms;
        if (!g_bake.made) {
            g_bake.one_ms = one_ms;
            g_bake.bake_ms = bounced_ms;
        }
    }
    g_bake.rebake_on_gpu = gpu != NULL;
    g_bake.tile_count = 0;
    for (int i = 0; i < g_bake.brush_count; i++) {
        for (int p = 0; p < g_bake.brushes[i].plane_count; p++) add_face_tiles(i, p);
    }
    return ok;
}

/* The first bake, on the CPU: the reference. Once. */
static bool lab_probes_bake(void)
{
    if (g_bake.made) return g_bake.ok;
    const bool ok = bake_level(false, NULL);
    g_bake.made = true;
    g_bake.mixed = ok ? SDL_malloc(sizeof(float) * probe3_mix_floats(&g_bake.bounced)) : NULL;
    g_bake.mixed_probes = g_bake.bounced.probe_count;
    g_bake.ok = ok && g_bake.mixed != NULL;
    return g_bake.ok;
}

/* lab_gpu_on_release: the bake's pipelines go before the device. */
static void release_gpu_bake(void)
{
    SDL_GPUDevice *gpu = g_bake.gpu.trace.pipeline != NULL ? g_bake.gpu_device : NULL;
    if (gpu != NULL) probe3_gpu_release(&g_bake.gpu, gpu);
    g_bake.gpu_checked = false;
}

/* The CPU's bake mixed on the GPU (what the lit pass reads) and read back: how far from probe3_mix. */
static void check_gpu_mix(SDL_GPUDevice *gpu)
{
    Probe3GpuBlock up;
    if (!probe3_gpu_upload(&up, gpu, &g_bake.bounced)) return;
    Color weights[PROBE3_MAX_LAYERS];
    for (int i = 0; i < PROBE3_MAX_LAYERS; i++) weights[i] = (Color){ 1.0f, 0.5f + 0.1f * (float)i, 0.25f, 1 };
    const size_t floats = probe3_mix_floats(&g_bake.bounced);
    float *gpu_mixed = SDL_malloc(sizeof(float) * floats);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(gpu);
    const bool ok = gpu_mixed != NULL && cmd != NULL && probe3_gpu_mix(&g_bake.gpu, cmd, &up, weights);
    if (ok && gpu_compute_submit_wait(gpu, cmd) &&
        gpu_compute_buffer_read(gpu, up.read, 16u * up.light_row, gpu_mixed, (Uint32)(sizeof(float) * floats))) {
        probe3_mix(&g_bake.bounced, weights, g_bake.mixed);
        g_bake.mix_diff = 0.0f;
        for (size_t i = 0; i < floats; i++) g_bake.mix_diff = SDL_max(g_bake.mix_diff, SDL_fabsf(gpu_mixed[i] - g_bake.mixed[i]));
        g_bake.mix_ok = true;
    } else if (cmd != NULL && !ok) {
        SDL_CancelGPUCommandBuffer(cmd);
    }
    SDL_free(gpu_mixed);
    probe3_gpu_block_release(&up, gpu);
}

/* With a GPU: once, the first level baked there too, timed, and held to the CPU's bake. */
static void check_gpu(SDL_GPUDevice *gpu)
{
    if (g_bake.gpu_checked || gpu == NULL) return;
    g_bake.gpu_checked = true;
    g_bake.gpu_device = gpu;
    if (!probe3_gpu_load(&g_bake.gpu, gpu)) return;
    (void)lab_gpu_on_release(release_gpu_bake);
    const Probe3Lamp lamp = lab_lamp();
    const Probe3Level level = lab_level(&lamp);
    const Probe3Settings set = lab_settings(BOUNCES);
    Probe3Block baked;
    const Uint64 t0 = SDL_GetPerformanceCounter();
    g_bake.gpu_ok = probe3_bake_gpu(&g_bake.gpu, gpu, &level, &set, &baked, NULL);
    g_bake.gpu_ms = (float)((double)(SDL_GetPerformanceCounter() - t0) * 1000.0 / (double)SDL_GetPerformanceFrequency());
    if (g_bake.gpu_ok) g_bake.diff = probe3_compare(&g_bake.bounced, &baked, PROBE3_GPU_TOLERANCE);
    if (g_bake.gpu_ok && g_bake.diff.within < PROBE3_GPU_SAME_SHARE) {
        SDL_Log("PROBES lab: the GPU's bake is out of tolerance: %.4f of probes within %.2f (want %.4f), worst %.3f",
                (double)g_bake.diff.within, (double)PROBE3_GPU_TOLERANCE, (double)PROBE3_GPU_SAME_SHARE, (double)g_bake.diff.worst);
    }
    probe3_free(&baked);
    check_gpu_mix(gpu);
}

/* In the draw: the bakes made, checked on the GPU, and made again when the door moved. */
static bool lab_probes_refresh(const LabProbes *s, Renderer *r)
{
    if (!lab_probes_bake()) return false;
    SDL_GPUDevice *gpu = lab_depth3(r) != NULL ? renderer_gpu(r) : NULL;
    if (gpu != NULL && !g_bake.door_shut) check_gpu(gpu);
    if (s->door_shut != g_bake.door_shut) {
        g_bake.ok = bake_level(s->door_shut, g_bake.gpu.made && gpu != NULL ? gpu : NULL);
        /* The mixed block was made for the first bake's probes: a level whose box changed would need another. */
        g_bake.ok = g_bake.ok && g_bake.bounced.probe_count == g_bake.mixed_probes;
    }
    return g_bake.ok;
}

/* ---- The rules ------------------------------------------------------------------------ */

static void lab_probes_start(LabProbes *s, Uint64 seed)
{
    (void)seed;   /* nothing random: the bake is a function of the level */
    s->lamp_on = true;
}

static void lab_probes_update(LabProbes *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_yaw = s->yaw;
    if (input_pressed(in, ACTION_ALT)) { s->bounces = !s->bounces; s->toggles++; }
    if (input_pressed(in, ACTION_FIRE)) { s->lamp_on = !s->lamp_on; s->toggles++; }
    if (input_pressed(in, ACTION_MOVE_UP)) { s->show_invalid = !s->show_invalid; s->toggles++; }
    if (input_pressed(in, ACTION_MOVE_DOWN)) { s->door_shut = !s->door_shut; s->toggles++; }
    const float turn = in->axis[AXIS_MOVE_X] + in->axis[AXIS_LOOK_X];
    s->yaw = SDL_clamp(s->yaw + SDL_clamp(turn, -1.0f, 1.0f) * TURN_RATE * t->dt, -1.2f, 1.2f);
}

/* ---- The drawing ------------------------------------------------------------------------- */

enum { BALL_TRIS = 32 };
static Vec3 g_ball[BALL_TRIS][3];   /* a ball of radius 1: an octahedron's faces cut in four, pushed out */
static bool g_ball_made;
static bool g_meshes;               /* glow3d's meshes made on the labs' pass (released through lab_gpu_on_release) */

static void make_ball(void)
{
    static const Vec3 X = { 1, 0, 0 }, Y = { 0, 1, 0 }, Z = { 0, 0, 1 };
    int k = 0;
    for (int f = 0; f < 8; f++) {
        const float sx = (f & 1) ? -1.0f : 1.0f, sy = (f & 2) ? -1.0f : 1.0f, sz = (f & 4) ? -1.0f : 1.0f;
        const Vec3 a = vec3_scale(X, sx);
        Vec3 b = vec3_scale(Y, sy), c = vec3_scale(Z, sz);
        if (sx * sy * sz < 0.0f) { const Vec3 swap = b; b = c; c = swap; }   /* the same way round seen from outside */
        const Vec3 ab = vec3_normalise(vec3_add(a, b), X), bc = vec3_normalise(vec3_add(b, c), X), ca = vec3_normalise(vec3_add(c, a), X);
        const Vec3 tris[4][3] = { { a, ab, ca }, { ab, b, bc }, { ca, bc, c }, { ab, bc, ca } };
        for (int t = 0; t < 4; t++, k++) {
            for (int v = 0; v < 3; v++) g_ball[k][v] = tris[t][v];
        }
    }
    g_ball_made = true;
}

/* A colour as the lit pass's glow: an albedo of at most 1 times an emissive. */
static Depth3Vertex glow_vertex(Vec3 p, Vec3 n, Color c)
{
    const float m = SDL_max(SDL_max(c.r, c.g), SDL_max(c.b, 1e-6f));
    return (Depth3Vertex){ .x = p.x, .y = p.y, .z = p.z, .nx = n.x, .ny = n.y, .nz = n.z, .r = c.r / m, .g = c.g / m,
                           .b = c.b / m, .emissive = m, .pattern = depth3_material_code(DEPTH3_PATTERN_PLAIN, 0, 0.0f) };
}

/* Probe 'p' as a ball, each point of it shaded by the light the probe holds for that side. */
static void draw_probe_ball(Depth3 *d, const float *light, int p, Vec3 at)
{
    for (int t = 0; t < BALL_TRIS; t++) {
        Depth3Vertex v[3];
        for (int k = 0; k < 3; k++) {
            const Vec3 n = g_ball[t][k];
            v[k] = glow_vertex(vec3_add(at, vec3_scale(n, BALL_RADIUS)), n, probe3_probe_light(light, p, n));
        }
        depth3_triangle(d, &v[0], &v[1], &v[2]);
    }
}

/* The faces facing the eye: albedo x (the lamp's and the sun's own light + the probes' light here). */
static void draw_tiles(const LabProbes *s, Depth3 *d, Vec3 eye, const Probe3Block *b)
{
    for (int i = 0; i < g_bake.tile_count; i++) {
        const LabTile *t = &g_bake.tiles[i];
        if (vec3_dot(t->normal, vec3_sub(eye, t->middle)) <= 0.0f) continue;   /* its back is to us: cut away */
        Color light = { t->sun.r, t->sun.g, t->sun.b, 1 };
        if (s->lamp_on) light = (Color){ light.r + t->lamp.r, light.g + t->lamp.g, light.b + t->lamp.b, 1 };
        Color probes;
        if (probe3_light_at(b, g_bake.mixed, t->middle, t->normal, &probes)) {
            light = (Color){ light.r + probes.r, light.g + probes.g, light.b + probes.b, 1 };
        }
        const Color c = { t->albedo.r * light.r, t->albedo.g * light.g, t->albedo.b * light.b, 1 };
        const float m = SDL_max(SDL_max(c.r, c.g), SDL_max(c.b, 1e-6f));
        depth3_polygon(d, t->corner, 4, t->normal, (Color){ c.r / m, c.g / m, c.b / m, 1 }, m, DEPTH3_PATTERN_PLAIN);
    }
}

/* lab_gpu_on_release: glow3d's shared meshes go before the pass. */
static void release_meshes(void)
{
    glow3_release();
    g_meshes = false;
}

static void draw_world(const LabProbes *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!glow3_ready(d)) return;
    if (!g_meshes) {
        g_meshes = true;
        (void)lab_gpu_on_release(release_meshes);
    }
    if (!depth3_begin(d, r)) return;
    if (!g_ball_made) make_ball();
    const Probe3Block *b = s->bounces ? &g_bake.bounced : &g_bake.one;
    Color weights[PROBE3_MAX_LAYERS];
    for (int i = 0; i < PROBE3_MAX_LAYERS; i++) weights[i] = WHITE;
    weights[LAMP_LAYER] = s->lamp_on ? WHITE : BLACK;
    probe3_mix(b, weights, g_bake.mixed);   /* the layers as lit now: cheap, every frame */

    Depth3Scene scene;
    depth3_scene_default(&scene);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    scene.view = basis3_from_yaw_pitch_roll(yaw, VIEW_PITCH, 0.0f);
    scene.eye = vec3_sub(VIEW_MIDDLE, vec3_scale(scene.view.forward, VIEW_DIST));
    scene.fov_x = VIEW_FOV;
    scene.time = time;
    scene.sky = DEPTH3_SKY_SPACE;
    scene.sky_box = 0.0f;       /* no sky drawn: the rooms on black */
    scene.planet_radius = 0.0f;
    scene.fog_density = 0.0f;
    scene.sun = BLACK;          /* nothing lit by the pass itself: every face shows its glow */
    scene.fog = BLACK;
    scene.ambient = BLACK;
    scene.sky_up = BLACK;
    draw_tiles(s, d, scene.eye, b);
    for (int p = 0; p < b->probe_count; p++) {
        Vec3 at;
        bool valid;
        if (!probe3_probe(b, p, &at, &valid)) continue;
        if (valid) {
            draw_probe_ball(d, g_bake.mixed, p, at);
        } else if (s->show_invalid) {
            glow3_point(d, at, BALL_RADIUS * 0.8f, INVALID_COLOR);
        }
    }
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabProbes *s, Renderer *r, bool drawn)
{
    char line[160];
    float y = HUD_Y;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 2.0f), (float)GAME_WIDTH, HUD_STEP * 5.6f, (Color){ 0, 0, 0, 0.55f });
    const Probe3Stats *st = &g_bake.stats;
    snprintf(line, sizeof line, "PROBES: %d EVERY %.2f M, %d INSIDE WALLS, %d RAYS EACH, %d LAYERS, %.0f KB",
             st->probes, (double)PROBE_SPACING, st->invalid, st->rays, g_bake.bounced.layer_count, (double)st->bytes / 1024.0);
    lab_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    snprintf(line, sizeof line, "BAKED ON THE CPU (%d WORKERS): %.0f MS WITH %d BOUNCES, %.0f MS WITH ONE",
             g_bake.workers, (double)g_bake.bake_ms, BOUNCES + 1, (double)g_bake.one_ms);
    lab_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    y += HUD_STEP;
    if (g_bake.gpu_ok) {
        snprintf(line, sizeof line, "ON THE GPU: %.0f MS, %.2f%% OF PROBES WITHIN %.0f%% OF THE CPU (%s), ITS MIX TO %.0E",
                 (double)g_bake.gpu_ms, (double)(g_bake.diff.within * 100.0f), (double)(PROBE3_GPU_TOLERANCE * 100.0f),
                 g_bake.diff.within >= PROBE3_GPU_SAME_SHARE ? "AS IT MUST" : "OUT OF TOLERANCE",
                 (double)(g_bake.mix_ok ? g_bake.mix_diff : -1.0f));
    } else {
        snprintf(line, sizeof line, "NO GPU BAKE HERE");
    }
    lab_text(r, line, vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    y += HUD_STEP;
    snprintf(line, sizeof line, "%s   LAMP %s%s%s", s->bounces ? "LIGHT AFTER FOUR BOUNCES" : "LIGHT AFTER ONE BOUNCE ONLY",
             s->lamp_on ? "ON" : "OFF", s->door_shut ? "   DOOR SHUT" : "", s->show_invalid ? "   MAGENTA: PROBES INSIDE WALLS" : "");
    if (s->door_shut && g_bake.door_shut) {
        const size_t used = SDL_strlen(line);
        snprintf(line + used, sizeof line - used, " (BAKED AGAIN ON THE %s: %.0f MS)", g_bake.rebake_on_gpu ? "GPU" : "CPU",
                 (double)g_bake.rebake_ms);
    }
    lab_text(r, drawn ? line : "NO LIT PASS HERE (NO GPU): NOTHING 3D IS DRAWN", vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    y += HUD_STEP;
    lab_text(r, "ALT: BOUNCES   FIRE: THE LAMP   MOVE UP: PROBES IN WALLS   MOVE DOWN: THE DOOR   ARROWS: TURN",
                   vec2(HUD_X, y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_probes_draw(const LabProbes *s, Renderer *r, float alpha, float time)
{
    const bool baked = lab_probes_refresh(s, r);
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL && baked) draw_world(s, d, r, alpha, time);
    draw_hud(s, r, d != NULL && baked);
}

static void lab_probes_bot(const LabProbes *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_ALT] = tick >= BOT_BOUNCES && tick < BOT_BOUNCES + 3;
    in->down[ACTION_FIRE] = (tick >= BOT_LAMP_OFF && tick < BOT_LAMP_OFF + 3) || (tick >= BOT_INVALID && tick < BOT_INVALID + 3);
    in->down[ACTION_MOVE_UP] = (tick >= BOT_INVALID && tick < BOT_INVALID + 3) || (tick >= BOT_DOOR && tick < BOT_DOOR + 3);
    in->down[ACTION_MOVE_DOWN] = tick >= BOT_DOOR && tick < BOT_DOOR + 3;
}

/* ---- The lab's own checks ------------------------------------------------------------------ */

/* The light a probe-read surface gets from the lamp's layer alone. */
static float lamp_light(const Probe3Block *b, Vec3 at, Vec3 n, float *red_share)
{
    Color c = { 0, 0, 0, 1 };
    (void)probe3_light_at(b, b->light + (size_t)LAMP_LAYER * probe3_mix_floats(b), at, n, &c);
    if (red_share != NULL) *red_share = c.r / SDL_max(c.g, 1e-6f);
    return c.r + c.g + c.b;
}

/* The bot's switches; the bake's counts; bounces brighten the far room;
 * the red wall tints what faces it; a second bake is the same bytes. */
static void lab_probes_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("probes"), 1, LAB_TEST_TICKS);
    const LabProbes *s = LAB_AS(LabProbes, &run.state);
    CHECK(s->bounces && !s->lamp_on && !s->show_invalid && s->toggles == 2);
    REQUIRE(lab_probes_bake());
    const Probe3Stats *st = &g_bake.stats;
    CHECK(st->probes == g_bake.bounced.probe_count && st->invalid > 0 && st->invalid < st->probes / 2);
    CHECK(g_bake.tile_count > 0 && g_bake.tile_count < LAB_TILES);
    /* The far corner of the skylit room, on the floor: brighter with bounces. */
    const Vec3 corner = vec3(5.8f, 0.0f, 2.6f), up = vec3(0, 1, 0);
    CHECK(lamp_light(&g_bake.bounced, corner, up, NULL) > 1.2f * lamp_light(&g_bake.one, corner, up, NULL));
    /* Beside the red wall, facing it, the light is redder than facing away. */
    float towards = 0.0f, away = 0.0f;
    (void)lamp_light(&g_bake.bounced, vec3(-3.0f, 1.2f, 2.0f), vec3(0, 0, 1), &towards);
    (void)lamp_light(&g_bake.bounced, vec3(-3.0f, 1.2f, 2.0f), vec3(0, 0, -1), &away);
    CHECK(towards > 1.3f * away);
    /* The same level bakes to the same bytes on one thread. */
    const Probe3Lamp lamp = lab_lamp();
    const Probe3Level level = lab_level(&lamp);
    Probe3Settings set;
    probe3_settings_default(&set);
    set.spacing = PROBE_SPACING;
    set.ray_sets = RAY_SETS;
    set.bounces = BOUNCES;
    Probe3Block again;
    REQUIRE(probe3_bake(&level, &set, NULL, &again, NULL));
    CHECK(again.hash == g_bake.bounced.hash &&
          SDL_memcmp(again.light, g_bake.bounced.light, sizeof(float) * probe3_mix_floats(&again) * (size_t)again.layer_count) == 0);
    probe3_free(&again);
    /* The door shut: the level is baked again, and the lamp no longer reaches the far room. */
    const float open = lamp_light(&g_bake.bounced, corner, up, NULL);
    const Uint64 open_hash = g_bake.bounced.hash;
    REQUIRE(bake_level(true, NULL));
    CHECK(g_bake.bounced.probe_count == g_bake.mixed_probes);
    CHECK(g_bake.door_shut && g_bake.bounced.hash != open_hash);
    CHECK(open > 0.0f && lamp_light(&g_bake.bounced, corner, up, NULL) == 0.0f);
    /* (The next draw bakes the open level again: the state's door is open.) */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(probes, LabProbes, "PROBES", "LIGHT THAT BOUNCES: PROBES BAKED FROM THE LEVEL", "lit", lab_probes_check);
