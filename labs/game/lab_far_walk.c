/* =============================================================================
 * game/lab_far_walk.c: the FAR WALK lab: a block world walked ten thousand
 *                      kilometres from its start, the floats kept near zero
 *
 * What it shows (physics/block3d_origin.h, a FLOATING ORIGIN of whole cells):
 *   - the walker's place is the pair ORIGIN (a whole cell, Sint32 a side) and
 *     its floats from that cell; the origin follows the walker once it is more
 *     than LAB_REACH metres away along x or z (a REBASE: every float shifted by
 *     the same whole number of metres, exactly), so the floats never grow;
 *   - FIRE takes the walker 10 000 km east (and back again): the origin jumps,
 *     the ring (physics/block3d_stream.h) loads the land there, and the body
 *     walks, stands, steps up and is drawn exactly as at the start;
 *   - ALT draws the same world as PLAIN FLOATS, everything measured from the
 *     world's zero: out at 10 000 km the nearest floats are a metre apart, so
 *     the blocks crumble onto a metre grid and the eye shakes. Drawing only:
 *     the rules always walk from the origin.
 * The readout: the world place in kilometres (doubles), the origin, the feet
 * as floats from it, the step between two floats at that place (what each
 * float can still tell), the rebases and trips made, and the drawing's mode.
 * The land: the grid's plain generator with stone pillars every 32 cells,
 * each with a glowing lamp block on top, so the walk and the eye can be judged
 * against something still. MOVE walks (one block is climbed), LOOK (or the
 * mouse) turns; a shell glows round the cell the eye's ray meets.
 *
 * Kept a lab: no light grid (every cell is open to the sky), no edits, nothing
 * saved. The grid, the ring and its jobs are file-scope statics made by start
 * and freed when the lab is left (lab_on_leave); the state keeps the walker,
 * the origin, the counts, the ring's World state and the grid's hash, so a
 * replay is checked on all of them.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <SDL3/SDL.h>
#include "core/config.h"
#include "core/jobs.h"
#include "core/snap.h"   /* snap_view_is: named cameras for pictures */
#include "physics/block3d.h"
#include "physics/block3d_gen.h"
#include "physics/block3d_kinds.h"
#include "physics/block3d_origin.h"
#include "physics/block3d_ray.h"
#include "physics/block3d_store.h"
#include "physics/block3d_stream.h"
#include "physics/block3d_trace.h"
#include "physics/pmove3d.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_blocks.h"
#include "render3d/orient3d.h"
#include "systems/dayclock.h"
#include "systems/daylight.h"
#include "systems/daylight3d.h"
#include "game/labs_gpu.h"

enum {
    LAB_SECTIONS = 4,                 /* 64 cells tall: -32 .. 31 */
    LAB_Y_MIN = -32,
    LAB_RADIUS = 7,                   /* the ring's radius, in columns */
    LAB_COLUMNS = 600,                /* room for the disc at home and the one far out while the first unloads */
    LAB_PAGES = LAB_COLUMNS * 8,
    LAB_WORKERS = 6,
    PILLAR_EVERY = 32,                /* cells between two pillars, along x and z */
    PILLAR_HEIGHT = 5,
};

enum { KIND_AIR, KIND_STONE, KIND_DIRT, KIND_GRASS, KIND_SAND, KIND_WATER, KIND_LAMP, LAB_KIND_COUNT };

typedef struct LabFarWalk {
    PmoveBody         body;                 /* its places are floats from 'origin' */
    Block3Pos         origin;               /* the floating origin: World state, moved only by the tick */
    Block3Ray         look;                 /* the eye's ray after the last tick */
    Block3StreamState stream;               /* the ring's World state after the last tick */
    Uint64            hash;                 /* the grid's after the last tick */
    int               rebases, trips;
    bool              far;                  /* out at FAR_METRES east */
    bool              plain;                /* drawn as plain floats from the world's zero (ALT) */
    bool              made;
} LabFarWalk;

/* Makes the grid and the ring; loads the walker's disc; the walker on the ground at the start. */
static void lab_far_walk_start(LabFarWalk *s, Uint64 seed);

/* One tick: the rebase, the ring's step, the walk, a trip (FIRE), the drawing's mode (ALT), the eye's ray. */
static void lab_far_walk_update(LabFarWalk *s, const LabTick *t);

/* The world through the lit pass, from the origin or as plain floats, and the readout. */
static void lab_far_walk_draw(const LabFarWalk *s, Renderer *r, float alpha, float time);

/* Walks east, goes far out, looks at it as plain floats for a while, and back. */
static void lab_far_walk_bot(const LabFarWalk *s, Input *in, Uint64 tick);

static const float  LAB_REACH = 24.0f;          /* the origin follows past this (small, so a short walk shows rebases) */
static const Sint32 FAR_METRES = 10000000;      /* 10 000 km: a trip's length, east */
static const float  STEP_UP = 1.05f;            /* the walker climbs a whole block */
static const float  REACH = 6.0f;               /* the eye's ray */
static const float  TURN_RATE = 1.6f, MOUSE_TURN = 0.0025f, PITCH_MOST = 1.45f;
static const double HOUR = 10.5;                /* the light stays at mid-morning */
static const float  HUD_X = 40.0f, HUD_Y = 915.0f, HUD_SIZE = 17.0f, HUD_STEP = 32.0f;
static const Color  LOOK_COLOR = { 0.4f, 1.0f, 0.9f, 1.0f };
static const Color  HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color  HUD_DIM = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color  HUD_WARN = { 1.0f, 0.55f, 0.35f, 1.0f };
/* The named views for pictures (PERDIA_VIEW): "still", a fixed eye out at 10 000 km, from the state's origin;
 * "still_shifted", the same eye drawn from an origin SHIFTED away, as after a rebase; "still_flip", the same eye
 * drawn from the one and the other origin in turn, every frame (each frame is then the frame of a move: the
 * sections' places must move with the eye in that very frame). The three pictures match (the patterns by the
 * world place, the floats exact): what a rebase must not change. "close": the eye a hand's breadth over a corner
 * of the ground's cells (at home or far out), to judge the patterns' fine detail. */
static const Block3Pos SHIFTED = { 37, 0, -21 };

static const Block3Kind KINDS[LAB_KIND_COUNT] = {
    [KIND_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [KIND_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.46f, 0.46f, 0.48f, 1 }, .second = { 0.36f, 0.36f, 0.39f, 1 }, .pattern = DEPTH3_PATTERN_ROCK } },
    [KIND_DIRT] = { .name = "dirt", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.45f, 0.31f, 0.19f, 1 }, .second = { 0.38f, 0.25f, 0.15f, 1 }, .pattern = DEPTH3_PATTERN_SAND } },
    [KIND_GRASS] = { .name = "grass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.25f, 0.50f, 0.17f, 1 }, .second = { 0.32f, 0.58f, 0.20f, 1 } } },
    [KIND_SAND] = { .name = "sand", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.78f, 0.70f, 0.48f, 1 }, .pattern = DEPTH3_PATTERN_SAND } },
    [KIND_WATER] = { .name = "water", .flags = BLOCK3_LIQUID | BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2,
                     .state_use = BLOCK3_STATE_LEVEL, .look = { .colour = { 0.12f, 0.32f, 0.62f, 0.62f } } },
    [KIND_LAMP] = { .name = "lamp", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 1.0f, 0.82f, 0.5f, 1 }, .glow = 2.5f, .pattern = DEPTH3_PATTERN_GLASS } },
};

static const Block3Layers LAYERS = {
    .top = KIND_GRASS, .under = KIND_DIRT, .deep = KIND_STONE, .water = KIND_WATER,
    .ground_y = 4, .water_y = -1, .under_depth = 3, .hills = 6.0f, .hill_size = 50.0f,
};

/* ---- The land: the plain generator and the pillars (a pure function of seed and column) ---------- */

/* True where a pillar stands: every PILLAR_EVERY cells on both axes (a floor modulo, so the same west of zero). */
static bool pillar_at(Sint32 x, Sint32 z)
{
    const Sint64 e = PILLAR_EVERY;
    return (((Sint64)x % e) + e) % e == 0 && (((Sint64)z % e) + e) % e == 0;
}

/* The highest solid cell of the column at (x, z): the land's top, or a pillar's lamp. */
static Sint32 land_top(Uint64 seed, Sint32 x, Sint32 z)
{
    const Sint32 top = block3_layers_top(&LAYERS, seed, x, z);
    return pillar_at(x, z) ? top + PILLAR_HEIGHT + 1 : top;
}

static void generate(const void *params, Uint64 seed, Block3Draft *d)
{
    (void)params;
    block3_generate_layers(&LAYERS, seed, d);
    for (Uint32 lz = 0; lz < 16; lz++) {
        for (Uint32 lx = 0; lx < 16; lx++) {
            const Sint32 x = d->cx * 16 + (Sint32)lx, z = d->cz * 16 + (Sint32)lz;
            if (!pillar_at(x, z)) continue;
            const Sint32 top = block3_layers_top(&LAYERS, seed, x, z);
            for (Sint32 y = top + 1; y <= top + PILLAR_HEIGHT; y++) block3_draft_set(d, lx, y, lz, BLOCK3_CELL(KIND_STONE, 0));
            block3_draft_set(d, lx, top + PILLAR_HEIGHT + 1, lz, BLOCK3_CELL(KIND_LAMP, 0));
        }
    }
}

/* ---- The machinery (statics: see the top) ------------------------------------------------------- */

static Block3Grid      *g_grid;       /* OWNED: SDL_malloc in start */
static Block3Stream     g_stream;
static Block3MemStore   g_store;
static Block3Store      g_store_fns;
static Jobs             g_jobs;
static Depth3BlocksRing g_mesh_ring;
static Depth3          *g_pass;       /* the labs' pass the meshes were attached to (borrowed) */
static Uint64           g_frames;     /* frames drawn (drawing state: the "still_flip" view's turn) */

static void release(void)
{
    if (g_pass != NULL) depth3_blocks_release(g_pass);   /* its ring's hooks go with the streamer */
    g_pass = NULL;
    block3_stream_free(&g_stream);
    jobs_shutdown(&g_jobs);
    block3_memstore_free(&g_store);
    SDL_free(g_grid);
    g_grid = NULL;
}

static PmoveTuning lab_tuning(void)
{
    PmoveTuning t = pmove3_default_tuning();
    t.step_height = STEP_UP;
    return t;
}

/* The grid as the rays and the body see it: floats measured from the state's origin. */
static Block3Frame lab_frame(const LabFarWalk *s)
{
    return (Block3Frame){ g_grid, KINDS, LAB_KIND_COUNT, s->origin };
}

/* The ring's point at the walker's world cell (whole numbers: never rounded, however far out). */
static void ring_step(const LabFarWalk *s)
{
    const Block3Pos at = block3_origin_cell(s->origin, s->body.pos);
    block3_stream_point(&g_stream, 0, &(Block3StreamPoint){ .x = at.x, .z = at.z, .radius = LAB_RADIUS, .keep = 2, .must = 1 });
    block3_stream_step(&g_stream, g_grid);
}

/* Puts the walker standing on the land at world cell (x, z), at that cell's middle, facing 'yaw'; the origin
 * becomes that cell (a load, a teleport: block3_origin_at). */
static void stand_at(LabFarWalk *s, Sint32 x, Sint32 z, float yaw)
{
    const double top = (double)land_top(g_stream.cfg.seed, x, z) + 1.0;
    const DVec3 feet = dvec3((double)x + 0.5, top, (double)z + 0.5);
    s->origin = block3_origin_at(feet);
    const PmoveTuning tuning = lab_tuning();
    pmove3_spawn(&s->body, &tuning, block3_origin_local(s->origin, feet), yaw);   /* prev_ places too: no smear */
}

static void lab_far_walk_start(LabFarWalk *s, Uint64 seed)
{
    if (!block3_kinds_check(KINDS, LAB_KIND_COUNT)) return;
    Block3Config gcfg = block3_config(LAB_Y_MIN, LAB_SECTIONS, LAB_COLUMNS, LAB_PAGES);
    gcfg.unloaded = BLOCK3_CELL(KIND_STONE, 0);   /* the walker cannot fall out of the loaded land */
    g_grid = SDL_malloc(block3_bytes(&gcfg));
    lab_on_leave(release);
    if (g_grid == NULL || !block3_init(g_grid, block3_bytes(&gcfg), &gcfg)) return;
    if (!block3_memstore_init(&g_store, 4096, 32u << 20)) return;
    g_store_fns = block3_memstore(&g_store);
    if (!jobs_init(&g_jobs, LAB_WORKERS, "far_walk")) (void)jobs_init(&g_jobs, 0, "far_walk");
    Block3StreamConfig cfg = block3_stream_config();
    cfg.generate = generate;
    cfg.seed = seed;
    cfg.store = &g_store_fns;
    cfg.jobs = &g_jobs;
    cfg.loads_per_tick = 12;
    cfg.lead = 2;
    cfg.works = 48;
    if (!block3_stream_init(&g_stream, &cfg, &gcfg)) return;
    stand_at(s, 4, 8, SDL_PI_F * 0.5f);   /* facing east */
    s->body.pitch = 0.12f;
    for (int i = 0; i < 4; i++) ring_step(s);   /* the walker's disc loaded before it moves */
    s->made = true;
}

/* ---- The tick ----------------------------------------------------------------------------------- */

static Vec3 look_dir(float yaw, float pitch)
{
    return vec3(SDL_sinf(yaw) * SDL_cosf(pitch), -SDL_sinf(pitch), SDL_cosf(yaw) * SDL_cosf(pitch));
}

/* Steers and walks the body one tick. */
static void walk(LabFarWalk *s, const LabTick *t)
{
    const Input *in = t->in;
    PmoveBody *b = &s->body;
    b->prev_pos = b->pos;
    b->prev_yaw = b->yaw;
    b->prev_pitch = b->pitch;
    b->prev_eye = b->eye;
    b->yaw += in->axis[AXIS_LOOK_X] * TURN_RATE * t->dt + in->mouse_dx * MOUSE_TURN;
    b->pitch = SDL_clamp(b->pitch + in->axis[AXIS_LOOK_Y] * TURN_RATE * t->dt + in->mouse_dy * MOUSE_TURN, -PITCH_MOST, PITCH_MOST);
    const PmoveTuning tuning = lab_tuning();
    const Block3Frame frame = lab_frame(s);
    const PmoveCmd cmd = { .forward = -in->move_y, .side = in->move_x };
    const PmoveWorld pw = { block3_pmove_trace, (void *)&frame };
    pmove3_tick(b, &tuning, &pw, &cmd, t->dt);
}

/* FIRE: 10 000 km east, or back west by as much, standing on the land there. */
static void trip(LabFarWalk *s)
{
    const Block3Pos here = block3_origin_cell(s->origin, s->body.pos);
    const Sint64 to = (Sint64)here.x + (s->far ? -(Sint64)FAR_METRES : (Sint64)FAR_METRES);
    stand_at(s, (Sint32)to, here.z, s->body.yaw);
    s->far = !s->far;
    s->trips++;
}

static void lab_far_walk_update(LabFarWalk *s, const LabTick *t)
{
    if (!s->made || g_grid == NULL) return;
    if (t->mouse_look != NULL) *t->mouse_look = true;
    /* FIRST: the rebase, before anything this tick reads or writes a float place (block3d_origin.h, the rules). */
    Vec3 shift;
    if (block3_origin_follow(&s->origin, s->body.pos, LAB_REACH, &shift)) {
        pmove3_shift(&s->body, shift);
        s->rebases++;
    }
    if (input_pressed(t->in, ACTION_FIRE)) trip(s);
    if (input_pressed(t->in, ACTION_ALT)) s->plain = !s->plain;
    (void)block3_mark(g_grid);
    ring_step(s);
    walk(s, t);
    const Block3Frame frame = lab_frame(s);
    const Vec3 eye = vec3_add(s->body.pos, vec3(0.0f, s->body.eye, 0.0f));
    s->look = block3_ray(&frame, eye, look_dir(s->body.yaw, s->body.pitch), REACH, NULL);
    s->stream = g_stream.state;
    s->hash = block3_hash(g_grid);
}

/* ---- The draw side ---------------------------------------------------------------------------- */

/* The pass's sizes and its ring, once a pass with a GPU draws the lab. */
static void attach(Depth3 *d)
{
    if (g_pass == d) return;
    g_pass = d;
    Depth3BlocksConfig c = depth3_blocks_config_default();
    c.max_meshes = 2048;
    c.pool_megabytes = 32;
    c.sections_a_frame = 32;
    depth3_blocks_set_config(d, &c);
    (void)depth3_blocks_stream_attach(&g_stream, &g_mesh_ring, d);
}

/* Where the drawing's floats are measured from: the state's origin, or (plain) the world's zero. */
static Block3Pos draw_origin(const LabFarWalk *s)
{
    if (snap_view_is("still_shifted") || (snap_view_is("still_flip") && (g_frames & 1u) != 0)) {
        return (Block3Pos){ s->origin.x + SHIFTED.x, s->origin.y, s->origin.z + SHIFTED.z };
    }
    return s->plain ? (Block3Pos){ 0, 0, 0 } : s->origin;
}

/* A named view's fixed eye and target (world places in quarters: exact as floats), into 'scene'. */
static void view_eye(const LabFarWalk *s, Depth3Scene *scene)
{
    const Block3Pos o = draw_origin(s);
    const double east = s->far ? (double)FAR_METRES : 0.0;
    DVec3 from = dvec3(east + 70.25, 16.5, -6.75), to = dvec3(east + 96.0, 4.0, 32.0);
    if (snap_view_is("close")) {   /* a hand's breadth over the corner of cell (90, 4)'s top, looking down at it */
        const double top = (double)block3_layers_top(&LAYERS, g_stream.cfg.seed, (Sint32)(east + 90.0), 4) + 1.0;
        from = dvec3(east + 90.75, top + 0.25, 4.75);
        to = dvec3(east + 91.0, top, 5.0);
    }
    depth3_look_at(scene, block3_origin_local(o, from), block3_origin_local(o, to), vec3(0.0f, 1.0f, 0.0f));
}

/* The eye between the two ticks, as floats from the drawing's origin. Plain: the world place made a float
 * (rounded to the nearest float there, which is what plain floats would hold). */
static void place_eye(const LabFarWalk *s, Depth3Scene *scene, float alpha)
{
    const PmoveBody *b = &s->body;
    const Vec3 feet = vec3_lerp(b->prev_pos, b->pos, alpha);
    const Vec3 eye = vec3_add(feet, vec3(0.0f, b->prev_eye + (b->eye - b->prev_eye) * alpha, 0.0f));
    scene->eye = s->plain ? dvec3_to_vec3(block3_origin_world(s->origin, eye)) : eye;
    const float yaw = b->prev_yaw + (b->yaw - b->prev_yaw) * alpha, pitch = b->prev_pitch + (b->pitch - b->prev_pitch) * alpha;
    scene->view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    if (snap_view_is("still") || snap_view_is("still_shifted") || snap_view_is("still_flip") || snap_view_is("close")) {
        view_eye(s, scene);
    }
}

/* A glowing shell round the cell looked at, placed from the drawing's origin. */
static void draw_look(const LabFarWalk *s, Depth3 *d)
{
    if (!s->look.hit || s->look.inside) return;
    static const float N[6][3] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
    const Vec3 at = block3_origin_place(draw_origin(s), s->look.cell.x, s->look.cell.y, s->look.cell.z);
    const float g = 0.01f;
    const float lo[3] = { at.x - g, at.y - g, at.z - g }, hi[3] = { at.x + 1 + g, at.y + 1 + g, at.z + 1 + g };
    depth3_set_see_through(d, 0.75f);
    for (int f = 0; f < 6; f++) {
        const int axis = f / 2, u = (axis + 1) % 3, v = (axis + 2) % 3;
        Vec3 p[4];
        for (int k = 0; k < 4; k++) {
            float c[3];
            c[axis] = (f % 2) ? hi[axis] : lo[axis];
            c[u] = (k == 1 || k == 2) ? hi[u] : lo[u];
            c[v] = (k >= 2) ? hi[v] : lo[v];
            p[(f % 2) ? k : 3 - k] = vec3(c[0], c[1], c[2]);
        }
        depth3_polygon(d, p, 4, vec3(N[f][0], N[f][1], N[f][2]), LOOK_COLOR, 1.2f, DEPTH3_PATTERN_PLAIN);
    }
    depth3_set_see_through(d, 0.0f);
}

static void draw_world(const LabFarWalk *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    attach(d);
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    place_eye(s, &scene, alpha);
    scene.time = time;
    scene.fov_x = 1.45f;
    scene.near = 0.05f;
    scene.sky = DEPTH3_SKY_ATMOSPHERE;
    scene.sky_box = 600.0f;
    scene.fog_density = 0.006f;
    scene.shadow_range = 40.0f;
    scene.shadow_far_range = 120.0f;
    scene.shadow_depth = 200.0f;
    scene.lens = (Depth3Lens){ .exposure = DEPTH3_EXPOSURE_MANUAL };
    DayClock clock;
    day_clock_init(&clock, day_clock_ticks_for(240.0));
    day_clock_set(&clock, 0, HOUR);
    const DayArc arc = day_arc_default();
    DayLight light;
    day_light(NULL, &arc, &clock, 0.0f, &light);
    day3_apply(&light, &scene, DAY3_ALL);
    scene.cloud_cover = 0.0f;   /* the cloud deck is placed by the floats' world point: it would jump at a rebase */
    /* The same origin as the rules' frame (plain: the world's zero), for the meshes and for the shadows' texels. */
    scene.origin = block3_origin_world(draw_origin(s), vec3(0.0f, 0.0f, 0.0f));
    depth3_blocks_set_origin(d, draw_origin(s));
    depth3_blocks_draw(d, g_grid, KINDS, LAB_KIND_COUNT, scene.eye, &g_jobs);
    draw_look(s, d);
    depth3_end(d, r, &scene);
}

/* The distance between two neighbouring floats at 'x' metres from zero (what a float there can still tell). */
static double float_step(double x)
{
    double p = 1.0;
    const double m = SDL_fabs(x);
    while (p * 2.0 <= m) p *= 2.0;
    while (p > m && p > 1e-30) p *= 0.5;
    return p / 8388608.0;   /* 2^23: a float's 24-bit mantissa */
}

static void draw_hud(const LabFarWalk *s, Renderer *r)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.4f, (Color){ 0, 0, 0, 0.55f });
    char line[240];
    const DVec3 w = block3_origin_world(s->origin, s->body.pos);
    SDL_snprintf(line, sizeof line, "WORLD X %.4f KM  Z %.4f KM  ORIGIN %d %d %d  FEET %.3f %.3f %.3f  REBASES %d  TRIPS %d",
                 w.x / 1000.0, w.z / 1000.0, (int)s->origin.x, (int)s->origin.y, (int)s->origin.z, (double)s->body.pos.x,
                 (double)s->body.pos.y, (double)s->body.pos.z, s->rebases, s->trips);
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    if (s->plain) {
        SDL_snprintf(line, sizeof line, "DRAWN AS PLAIN FLOATS FROM THE WORLD'S ZERO: THE NEAREST FLOATS HERE ARE %.6f M APART",
                     float_step(w.x));
    } else {
        SDL_snprintf(line, sizeof line, "DRAWN FROM THE ORIGIN: THE NEAREST FLOATS AT THE FEET ARE %.9f M APART (PLAIN: %.6f M)",
                     float_step(s->body.pos.x), float_step(w.x));
    }
    lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, s->plain ? HUD_WARN : HUD_DIM);
    SDL_snprintf(line, sizeof line, "COLUMNS %u  MOVE: WALK  LOOK OR THE MOUSE: TURN  FIRE: %s  ALT: %s", (unsigned)g_grid->columns_live,
                 s->far ? "BACK 10 000 KM WEST" : "GO 10 000 KM EAST", s->plain ? "DRAW FROM THE ORIGIN" : "DRAW AS PLAIN FLOATS");
    lab_text(r, line, vec2(HUD_X, HUD_Y + 2.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_far_walk_draw(const LabFarWalk *s, Renderer *r, float alpha, float time)
{
    if (!s->made || g_grid == NULL) return;
    g_frames++;
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_hud(s, r);
}

static void lab_far_walk_bot(const LabFarWalk *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_MOVE_Y] = (tick % 240) < 200 ? -1.0f : 0.0f;       /* walk, stop, walk */
    in->axis[AXIS_LOOK_X] = (tick % 360) >= 330 ? 0.5f : (tick % 360) >= 300 ? -0.5f : 0.0f;   /* a look aside and back */
    in->axis[AXIS_LOOK_Y] = (tick % 150) < 8 ? 1.0f : (tick % 150) < 16 ? -1.0f : 0.0f;       /* a glance down and back */
    in->down[ACTION_FIRE] = tick == 180;                               /* out to 10 000 km */
    in->down[ACTION_ALT] = tick == 420 || tick == 470;                 /* plain floats for a moment, then back */
}

/* ---- The lab's own checks (labs.world runs them) ------------------------------------------------ */

static void lab_far_walk_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("far_walk"), 1, LAB_TEST_TICKS);
    const LabFarWalk *s = LAB_CONST_AS(LabFarWalk, &run.state);
    REQUIRE(s->made && g_grid != NULL);
    /* Out at 10 000 km, walked on: the origin followed more than once, and the floats stayed within its reach. */
    const DVec3 w = block3_origin_world(s->origin, s->body.pos);
    CHECK(s->trips == 1 && s->far && w.x > (double)FAR_METRES && s->rebases >= 2 && !s->plain);
    CHECK(SDL_fabsf(s->body.pos.x) <= LAB_REACH + 1.0f && SDL_fabsf(s->body.pos.z) <= LAB_REACH + 1.0f && s->origin.y == 0);
    /* Standing on the land there: on the ground, the feet on a block's top (a whole number of metres, less the
     * sweep's hair of a gap), no column refused. */
    CHECK(s->body.on_ground && SDL_fabs(w.y - SDL_round(w.y)) < 0.05 && s->stream.refused == 0);
    /* The eye's ray far out meets the land just ahead of the feet, east and down, in whole world cells. */
    const Block3Pos cell = block3_origin_cell(s->origin, s->body.pos);
    const Block3Frame frame = lab_frame(s);
    const Vec3 eye = vec3_add(s->body.pos, vec3(0.0f, s->body.eye, 0.0f));
    const Block3Ray down = block3_ray(&frame, eye, vec3(0.3f, -1.0f, 0.0f), 8.0f, NULL);
    CHECK(down.hit && !down.inside && down.cell.x >= cell.x && down.cell.x <= cell.x + 1);
    CHECK(down.cell.y <= cell.y && down.cell.y >= cell.y - 2 && block3_kind_of(block3_get(g_grid, down.cell.x, down.cell.y, down.cell.z)) != KIND_AIR);
}

/* ---- Registration: this file is the whole lab ------------------------------------------------- */
LAB_DEFINE(far_walk, LabFarWalk, "FAR WALK", "A BLOCK WORLD WALKED 10 000 KM FROM ITS START, ITS FLOATS KEPT NEAR ZERO", "world",
           lab_far_walk_check);
