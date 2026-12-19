/* =============================================================================
 * game/lab_block_world.c: the BLOCK WORLD lab: the block world's pieces
 *                         together, walked in first person
 *
 * What it shows, all at once for the first time:
 *   - the RING (physics/block3d_stream.h, STRICT): columns of land 128 cells
 *     tall made on jobs round the walker as it goes, unloaded behind;
 *   - the LIGHT (physics/blocklight3d.h, on the ring by
 *     blocklight3_stream_attach): sky light and block light in every cell;
 *   - the MESHES (render3d/depth3d_blocks.h, on the ring by
 *     depth3_blocks_stream_attach, fed the light): a column is meshed once it
 *     is whole and its light is ready, a section again when its cells or its
 *     light change;
 *   - a DAY that turns (systems/dayclock.h, daylight.h; the scene by
 *     day3_apply): a day of DAY_SECONDS, noon to midnight costing no meshing
 *     (the hour is the scene's ambient and sun: the meshes' sky term is the
 *     ambient times each cell's openness to the sky);
 *   - the WALKER (physics/pmove3d.h through block3_pmove_trace: it climbs one
 *     block, STEP_UP) and the EYE's ray (block3_ray): FIRE digs the cell
 *     looked at, ALT places stone in front of its face (the light mended by
 *     blocklight3_set, the sections meshed again in the next frame drawn).
 * The land is the grid's plain generator with what this lab's own generator
 * adds to each column (a pure function of the seed and the column): trees of
 * logs and cutout leaves, flowers and tufts, a lamp post beside the start,
 * and a tunnel dug east into the land from x = 22 (a cave mouth) with lamps
 * set in its wall every ten metres. MOVE walks, LOOK (or the mouse) turns.
 * The readout: the hour and the daylight, the columns loaded, the light's
 * queue and whether the walker's column is READY, the sections meshed and
 * waiting, quads and draw calls, the cell looked at.
 *
 * Kept a lab: no inventory, nothing saved to disk (the ring's store is in
 * memory). The grid, the ring, the light and their jobs are file-scope
 * statics made by start and freed when the lab is left (lab_on_leave); the
 * state keeps the walker, the clock, the counts, the ring's World state and
 * the grid's and the light's hashes, so a replay is checked on all of them.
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
#include "physics/block3d_ray.h"
#include "physics/block3d_store.h"
#include "physics/block3d_stream.h"
#include "physics/block3d_sweep.h"
#include "physics/block3d_trace.h"
#include "physics/blocklight3d.h"
#include "physics/blocklight3d_stream.h"
#include "physics/pmove3d.h"
#include "render/font.h"
#include "render3d/block3d_mesh.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_blocks.h"
#include "render3d/orient3d.h"
#include "systems/dayclock.h"
#include "systems/daylight.h"
#include "systems/daylight3d.h"
#include "game/labs_gpu.h"

enum {
    LAB_SECTIONS = 8,                 /* 128 cells tall: -64 .. 63 */
    LAB_Y_MIN = -64,
    LAB_RADIUS = 8,                   /* the ring's radius, in columns */
    LAB_COLUMNS = 560,                /* a disc of radius 8 + 2 kept is about 350 columns */
    LAB_PAGES = LAB_COLUMNS * 16,
    LAB_LIGHT_PAGES = LAB_COLUMNS * 6,
    LAB_WORKERS = 6,
};

enum {
    KIND_AIR, KIND_STONE, KIND_DIRT, KIND_GRASS, KIND_ORE, KIND_WATER, KIND_LOG, KIND_LEAVES, KIND_FLOWER, KIND_TUFT,
    KIND_LAMP, KIND_SAND, LAB_KIND_COUNT
};

typedef struct LabBlockWorld {
    PmoveBody         body;
    Block3Ray         look;                 /* the ray from the eye, after this tick's edits */
    DayClock          clock;
    Block3StreamState stream;               /* the ring's World state after the last tick */
    Uint64            hash, light_hash;     /* the grid's and the light's after the last tick */
    int               dug, placed, refused;
    bool              ready;                /* the walker's column's light was ready after the last tick */
    bool              made;
} LabBlockWorld;

/* Makes the grid, the ring, the light; loads the walker's disc; the walker on the ground at the start. */
static void lab_block_world_start(LabBlockWorld *s, Uint64 seed);

/* One tick: the ring's step, the walk, the eye's ray, FIRE digs, ALT places, the light's tick, the clock. */
static void lab_block_world_update(LabBlockWorld *s, const LabTick *t);

/* The world through the lit pass (meshed, lit, at the hour), the cell looked at, and the readout. */
static void lab_block_world_draw(const LabBlockWorld *s, Renderer *r, float alpha, float time);

/* Walks east towards the cave, turning a little, digging and placing now and then. */
static void lab_block_world_bot(const LabBlockWorld *s, Input *in, Uint64 tick);

static const float  STEP_UP = 1.05f;        /* the walker climbs a whole block (pmove3's default is 0.55 m) */
static const float  REACH = 6.0f;           /* the eye's ray */
static const float  TURN_RATE = 1.6f, MOUSE_TURN = 0.0025f, PITCH_MOST = 1.45f;
static const double DAY_SECONDS = 240.0;    /* a whole day */
static const double START_HOUR = 11.0;
static const Sint32 TUNNEL_X = 22, TUNNEL_Z = 7, TUNNEL_END = 70;
static const Sint32 POST_X = 14, POST_Z = 12;
static const float  HUD_X = 40.0f, HUD_Y = 915.0f, HUD_SIZE = 17.0f, HUD_STEP = 32.0f;
static const Color  LOOK_COLOR = { 0.4f, 1.0f, 0.9f, 1.0f };
static const Color  HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color  HUD_DIM = { 0.55f, 0.7f, 0.85f, 1.0f };

static const Block3Kind KINDS[LAB_KIND_COUNT] = {
    [KIND_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [KIND_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.46f, 0.46f, 0.48f, 1 }, .second = { 0.36f, 0.36f, 0.39f, 1 }, .pattern = DEPTH3_PATTERN_ROCK } },
    [KIND_DIRT] = { .name = "dirt", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.45f, 0.31f, 0.19f, 1 }, .second = { 0.38f, 0.25f, 0.15f, 1 }, .pattern = DEPTH3_PATTERN_SAND } },
    [KIND_GRASS] = { .name = "grass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.25f, 0.50f, 0.17f, 1 }, .second = { 0.32f, 0.58f, 0.20f, 1 } } },
    [KIND_ORE] = { .name = "ore", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                   .look = { .colour = { 0.85f, 0.55f, 0.25f, 1 }, .glow = 0.3f, .pattern = DEPTH3_PATTERN_ROCK } },
    [KIND_WATER] = { .name = "water", .flags = BLOCK3_LIQUID | BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2,
                     .state_use = BLOCK3_STATE_LEVEL, .look = { .colour = { 0.12f, 0.32f, 0.62f, 0.62f } } },
    [KIND_LOG] = { .name = "log", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15, .state_use = BLOCK3_STATE_FACING,
                   .look = { .colour = { 0.36f, 0.25f, 0.15f, 1 }, .second = { 0.62f, 0.48f, 0.30f, 1 }, .pattern = DEPTH3_PATTERN_PANELS } },
    [KIND_LEAVES] = { .name = "leaves", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CUTOUT, .dims = 1,
                      .look = { .colour = { 0.20f, 0.46f, 0.16f, 1 }, .second = { 0.28f, 0.55f, 0.18f, 1 } } },
    [KIND_FLOWER] = { .name = "flower", .flags = BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CUTOUT,
                      .look = { .colour = { 0.26f, 0.55f, 0.20f, 1 }, .second = { 0.95f, 0.30f, 0.35f, 1 } } },
    [KIND_TUFT] = { .name = "tuft", .flags = BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CUTOUT, .look = { .colour = { 0.34f, 0.62f, 0.22f, 1 } } },
    [KIND_LAMP] = { .name = "lamp", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .light = 15, .dims = 15,
                    .look = { .colour = { 1.0f, 0.82f, 0.5f, 1 }, .glow = 2.5f, .pattern = DEPTH3_PATTERN_GLASS } },
    [KIND_SAND] = { .name = "sand", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.78f, 0.70f, 0.48f, 1 }, .pattern = DEPTH3_PATTERN_SAND } },
};

static const Block3Layers LAYERS = {
    .top = KIND_GRASS, .under = KIND_DIRT, .deep = KIND_STONE, .speck = KIND_ORE, .water = KIND_WATER,
    .ground_y = 6, .water_y = 0, .under_depth = 3, .hills = 9.0f, .hill_size = 60.0f, .speck_chance = 0.01f,
};

/* ---- The land: the plain generator and this lab's additions (a pure function of seed and column) ---- */

static float cell_hash(Uint64 seed, Sint32 x, Sint32 z, Uint32 salt)
{
    Uint64 h = seed * 0x9E3779B97F4A7C15ull ^ ((Uint64)(Uint32)x << 32) ^ (Uint64)(Uint32)z ^ ((Uint64)salt << 48);
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBull;
    return (float)((h ^ (h >> 31)) >> 40) / 16777216.0f;
}

/* The tunnel's floor at x (it falls a cell every two east of its mouth). */
static Sint32 tunnel_floor(Uint64 seed, Sint32 x)
{
    return block3_layers_top(&LAYERS, seed, TUNNEL_X, TUNNEL_Z) - 1 - (x - TUNNEL_X) / 2;
}

/* A tree whose trunk stands at local (lx, lz) of the draft (2 .. 13: its leaves stay in the column). */
static void draft_tree(Block3Draft *d, Uint32 lx, Uint32 lz, Sint32 top, Sint32 height)
{
    for (Sint32 dy = -2; dy <= 2; dy++) {
        for (Sint32 dz = -2; dz <= 2; dz++) {
            for (Sint32 dx = -2; dx <= 2; dx++) {
                if (dx * dx + dy * dy + dz * dz > 5) continue;
                const Uint32 x = (Uint32)((Sint32)lx + dx), z = (Uint32)((Sint32)lz + dz);
                const Sint32 y = top + height + dy;
                if (block3_draft_get(d, x, y, z) == 0) block3_draft_set(d, x, y, z, BLOCK3_CELL(KIND_LEAVES, 0));
            }
        }
    }
    for (Sint32 y = top + 1; y <= top + height; y++) block3_draft_set(d, lx, y, lz, BLOCK3_CELL(KIND_LOG, 3));
}

/* The tunnel's part in this column, and its wall lamps. */
static void draft_tunnel(Block3Draft *d, Uint64 seed)
{
    for (Uint32 lx = 0; lx < 16; lx++) {
        const Sint32 x = d->cx * 16 + (Sint32)lx;
        if (x < TUNNEL_X - 2 || x > TUNNEL_END) continue;
        const Sint32 floor = tunnel_floor(seed, SDL_max(x, TUNNEL_X));
        for (Uint32 lz = 0; lz < 16; lz++) {
            const Sint32 z = d->cz * 16 + (Sint32)lz;
            if (z < TUNNEL_Z - 1 || z > TUNNEL_Z + 1) continue;
            for (Sint32 y = floor; y <= floor + 2; y++) block3_draft_set(d, lx, y, lz, 0);
            if (x < TUNNEL_X) for (Sint32 y = floor + 3; y < floor + 12; y++) block3_draft_set(d, lx, y, lz, 0);   /* the mouth: open above */
        }
        if (x % 10 == 0 && x > TUNNEL_X && block3_floor16(TUNNEL_Z - 2) == d->cz) {
            block3_draft_set(d, lx, floor + 2, (Uint32)block3_mod16(TUNNEL_Z - 2), BLOCK3_CELL(KIND_LAMP, 0));
        }
    }
}

/* The lab's generator: the plain land, then trees, plants, the lamp post and the tunnel. */
static void generate(const void *params, Uint64 seed, Block3Draft *d)
{
    (void)params;
    block3_generate_layers(&LAYERS, seed, d);
    const Sint32 x0 = d->cx * 16, z0 = d->cz * 16;
    if (cell_hash(seed, d->cx, d->cz, 1) < 0.55f) {
        const Uint32 lx = 2 + (Uint32)(cell_hash(seed, d->cx, d->cz, 2) * 12.0f), lz = 2 + (Uint32)(cell_hash(seed, d->cx, d->cz, 3) * 12.0f);
        const Sint32 top = block3_layers_top(&LAYERS, seed, x0 + (Sint32)lx, z0 + (Sint32)lz);
        if (top > LAYERS.water_y) draft_tree(d, lx, lz, top, 4 + (Sint32)(cell_hash(seed, d->cx, d->cz, 4) * 3.0f));
    }
    for (Uint32 lz = 0; lz < 16; lz++) {
        for (Uint32 lx = 0; lx < 16; lx++) {
            const Sint32 top = block3_layers_top(&LAYERS, seed, x0 + (Sint32)lx, z0 + (Sint32)lz);
            if (top <= LAYERS.water_y || block3_draft_get(d, lx, top + 1, lz) != 0) continue;
            const float h = cell_hash(seed, x0 + (Sint32)lx, z0 + (Sint32)lz, 5);
            if (h < 0.04f) block3_draft_set(d, lx, top + 1, lz, BLOCK3_CELL(KIND_FLOWER, 0));
            else if (h < 0.13f) block3_draft_set(d, lx, top + 1, lz, BLOCK3_CELL(KIND_TUFT, 0));
        }
    }
    if (block3_floor16(POST_X) == d->cx && block3_floor16(POST_Z) == d->cz) {   /* the lamp post */
        const Sint32 top = block3_layers_top(&LAYERS, seed, POST_X, POST_Z);
        const Uint32 lx = block3_mod16(POST_X), lz = block3_mod16(POST_Z);
        block3_draft_set(d, lx, top + 1, lz, BLOCK3_CELL(KIND_STONE, 0));
        block3_draft_set(d, lx, top + 2, lz, BLOCK3_CELL(KIND_LAMP, 0));
    }
    draft_tunnel(d, seed);
}

/* ---- The machinery (statics: see the top) ------------------------------------------------------- */

static Block3Grid      *g_grid;       /* OWNED: SDL_malloc in start */
static BlockLight3     *g_light;      /* OWNED */
static Uint8           *g_light_scratch;   /* OWNED: the light's jobs' scratch */
static BlockLight3Work  g_work;
static BlockLight3Ring  g_light_ring;
static Block3Stream     g_stream;
static Block3MemStore   g_store;
static Block3Store      g_store_fns;
static Jobs             g_jobs;
static Depth3BlocksRing g_mesh_ring;
static Depth3          *g_pass;       /* the labs' pass the meshes were attached to (borrowed) */

static void release(void)
{
    if (g_pass != NULL) depth3_blocks_release(g_pass);   /* its ring's hooks go with the streamer */
    g_pass = NULL;
    if (g_grid != NULL) blocklight3_work_finish(&g_work, g_grid);
    block3_stream_free(&g_stream);
    jobs_shutdown(&g_jobs);
    block3_memstore_free(&g_store);
    SDL_free(g_light_scratch);
    SDL_free(g_light);
    SDL_free(g_grid);
    g_light_scratch = NULL;
    g_light = NULL;
    g_grid = NULL;
}

static PmoveTuning lab_tuning(void)
{
    PmoveTuning t = pmove3_default_tuning();
    t.step_height = STEP_UP;
    return t;
}

static Block3Frame lab_frame(void)
{
    return (Block3Frame){ g_grid, KINDS, LAB_KIND_COUNT, { 0, 0, 0 } };
}

/* The ring's point at the walker. */
static void ring_step(const LabBlockWorld *s)
{
    block3_stream_point(&g_stream, 0, &(Block3StreamPoint){ .x = (Sint32)SDL_floorf(s->body.pos.x), .z = (Sint32)SDL_floorf(s->body.pos.z),
                                                            .radius = LAB_RADIUS, .keep = 2, .must = 1 });
    block3_stream_step(&g_stream, g_grid);
}

/* The light and its work, on the ring. False when they cannot be made. */
static bool make_light(void)
{
    BlockLight3Config lc = blocklight3_config(g_grid, LAB_KIND_COUNT, LAB_LIGHT_PAGES, 1u << 17);
    g_light = SDL_malloc(blocklight3_bytes(&lc));
    const size_t scratch = BLOCKLIGHT3_SCRATCH_BYTES(LAB_SECTIONS) * (BLOCKLIGHT3_JOBS + 1u);
    g_light_scratch = SDL_malloc(scratch);
    return g_light != NULL && g_light_scratch != NULL && blocklight3_init(g_light, blocklight3_bytes(&lc), &lc, KINDS) &&
           blocklight3_work_init(&g_work, &g_jobs, g_light_scratch, scratch, LAB_SECTIONS) &&
           blocklight3_stream_attach(&g_stream, &g_light_ring, g_light, &g_work);
}

static void lab_block_world_start(LabBlockWorld *s, Uint64 seed)
{
    if (!block3_kinds_check(KINDS, LAB_KIND_COUNT)) return;
    Block3Config gcfg = block3_config(LAB_Y_MIN, LAB_SECTIONS, LAB_COLUMNS, LAB_PAGES);
    gcfg.unloaded = BLOCK3_CELL(KIND_STONE, 0);   /* the walker cannot fall out of the loaded land */
    g_grid = SDL_malloc(block3_bytes(&gcfg));
    lab_on_leave(release);
    if (g_grid == NULL || !block3_init(g_grid, block3_bytes(&gcfg), &gcfg)) return;
    if (!block3_memstore_init(&g_store, 4096, 32u << 20)) return;
    g_store_fns = block3_memstore(&g_store);
    if (!jobs_init(&g_jobs, LAB_WORKERS, "block_world")) (void)jobs_init(&g_jobs, 0, "block_world");
    Block3StreamConfig cfg = block3_stream_config();
    cfg.generate = generate;
    cfg.params = NULL;
    cfg.seed = seed;
    cfg.store = &g_store_fns;
    cfg.jobs = &g_jobs;
    cfg.loads_per_tick = 12;
    cfg.lead = 2;
    cfg.works = 48;
    if (!block3_stream_init(&g_stream, &cfg, &gcfg) || !make_light()) return;
    const PmoveTuning tuning = lab_tuning();
    const Vec3 start = vec3(8.5f, (float)block3_layers_top(&LAYERS, seed, 8, 8) + 1.0f, 8.5f);
    pmove3_spawn(&s->body, &tuning, start, SDL_PI_F * 0.5f);   /* facing east, towards the cave */
    s->body.pitch = 0.15f;
    for (int i = 0; i < 4; i++) ring_step(s);   /* the walker's disc loaded before it moves */
    day_clock_init(&s->clock, day_clock_ticks_for(DAY_SECONDS));
    day_clock_set(&s->clock, 0, START_HOUR);
    s->made = true;
}

/* ---- The tick ----------------------------------------------------------------------------------- */

static Vec3 look_dir(float yaw, float pitch)
{
    return vec3(SDL_sinf(yaw) * SDL_cosf(pitch), -SDL_sinf(pitch), SDL_cosf(yaw) * SDL_cosf(pitch));
}

/* Steers and walks the body one tick. */
static void walk(LabBlockWorld *s, const LabTick *t)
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
    const Block3Frame frame = lab_frame();
    const PmoveCmd cmd = { .forward = -in->move_y, .side = in->move_x };
    const PmoveWorld pw = { block3_pmove_trace, (void *)&frame };
    pmove3_tick(b, &tuning, &pw, &cmd, t->dt);
}

/* FIRE digs the cell looked at; ALT places stone in front of its face (if empty and clear of the body). */
static void edit(LabBlockWorld *s, const Input *in)
{
    if (!s->look.hit || s->look.inside) return;
    if (input_pressed(in, ACTION_FIRE)) {
        if (blocklight3_set(g_light, &g_work, g_grid, s->look.cell.x, s->look.cell.y, s->look.cell.z, 0)) s->dug++;
        else s->refused++;
    }
    if (input_pressed(in, ACTION_ALT)) {
        const Block3Pos at = s->look.before;
        const PmoveTuning tuning = lab_tuning();
        const bool empty = (block3_kind(KINDS, LAB_KIND_COUNT, block3_get(g_grid, at.x, at.y, at.z))->flags & BLOCK3_REPLACEABLE) != 0;
        const Vec3 lo = vec3((float)at.x, (float)at.y, (float)at.z);
        const Vec3 mid = pmove3_centre(&tuning, s->body.pos, s->body.crouched), half = pmove3_half(&tuning, s->body.crouched);
        const bool clear = lo.x >= mid.x + half.x || lo.x + 1.0f <= mid.x - half.x || lo.y >= mid.y + half.y ||
                           lo.y + 1.0f <= mid.y - half.y || lo.z >= mid.z + half.z || lo.z + 1.0f <= mid.z - half.z;
        if (empty && clear && blocklight3_set(g_light, &g_work, g_grid, at.x, at.y, at.z, BLOCK3_CELL(KIND_STONE, 0))) s->placed++;
        else s->refused++;
    }
}

static void lab_block_world_update(LabBlockWorld *s, const LabTick *t)
{
    if (!s->made || g_grid == NULL) return;
    if (t->mouse_look != NULL) *t->mouse_look = true;
    (void)block3_mark(g_grid);   /* the grid's clock moves each tick: the meshes' and the light's change lists */
    ring_step(s);
    walk(s, t);
    const Block3Frame frame = lab_frame();
    const Vec3 eye = vec3_add(s->body.pos, vec3(0.0f, s->body.eye, 0.0f));
    s->look = block3_ray(&frame, eye, look_dir(s->body.yaw, s->body.pitch), REACH, NULL);
    edit(s, t->in);
    blocklight3_tick(g_light, &g_work, g_grid);
    s->look = block3_ray(&frame, eye, look_dir(s->body.yaw, s->body.pitch), REACH, NULL);   /* after the edits */
    DayEvents ev;
    day_clock_step(&s->clock, &ev);
    s->stream = g_stream.state;
    s->hash = block3_hash(g_grid);
    s->light_hash = blocklight3_hash(g_light);
    s->ready = blocklight3_ready(g_light, g_grid, block3_floor16((Sint32)SDL_floorf(s->body.pos.x)),
                                 block3_floor16((Sint32)SDL_floorf(s->body.pos.z)));
}

/* ---- The draw side ---------------------------------------------------------------------------- */

/* The pass's sizes and its ring and light, once a pass with a GPU draws the lab. */
static void attach(Depth3 *d)
{
    if (g_pass == d) return;
    g_pass = d;
    Depth3BlocksConfig c = depth3_blocks_config_default();
    c.max_meshes = 2048;
    c.pool_megabytes = 32;
    c.sections_a_frame = 32;   /* the ring takes up to 32 of the queue's 64 slots */
    depth3_blocks_set_config(d, &c);
    const char *skip = SDL_getenv("PERDIA_BLOCK_SKIP");   /* measuring a pass by its absence (draw side only) */
    depth3_blocks_set_skip(d, skip != NULL ? (Uint32)SDL_atoi(skip) : 0u);
    (void)depth3_blocks_stream_attach(&g_stream, &g_mesh_ring, d);
}

/* The hour drawn: the clock's, or a named view's for pictures (noon, dusk, night, cave, wire). */
static void hour_light(const LabBlockWorld *s, float alpha, DayLight *out)
{
    DayClock c = s->clock;
    if (snap_view_is("noon") || snap_view_is("cave") || snap_view_is("wire")) day_clock_set(&c, 0, 12.5);
    if (snap_view_is("dusk")) day_clock_set(&c, 0, 18.9);
    if (snap_view_is("night")) day_clock_set(&c, 0, 0.5);
    const DayArc arc = day_arc_default();
    day_light(NULL, &arc, &c, alpha, out);
}

/* The eye: the walker's, or a named view's (from the land's own heights: the same on every run). */
static void place_eye(const LabBlockWorld *s, Depth3Scene *scene, float alpha)
{
    const PmoveBody *b = &s->body;
    const Vec3 feet = vec3_lerp(b->prev_pos, b->pos, alpha);
    const float yaw = b->prev_yaw + (b->yaw - b->prev_yaw) * alpha, pitch = b->prev_pitch + (b->pitch - b->prev_pitch) * alpha;
    scene->eye = vec3_add(feet, vec3(0.0f, b->prev_eye + (b->eye - b->prev_eye) * alpha, 0.0f));
    scene->view = basis3_from_yaw_pitch_roll(yaw, pitch, 0.0f);
    const Uint64 seed = g_stream.cfg.seed;
    const float t0 = (float)block3_layers_top(&LAYERS, seed, 8, 8);
    if (snap_view_is("noon") || snap_view_is("dusk")) depth3_look_at(scene, vec3(-4.0f, t0 + 14.0f, -8.0f), vec3(26.0f, t0 - 2.0f, 30.0f), vec3(0, 1, 0));
    if (snap_view_is("wire")) depth3_look_at(scene, vec3(2.0f, t0 + 9.0f, 0.0f), vec3(18.0f, t0 - 1.0f, 16.0f), vec3(0, 1, 0));
    if (snap_view_is("night")) {
        const float tp = (float)block3_layers_top(&LAYERS, seed, POST_X, POST_Z);
        depth3_look_at(scene, vec3((float)POST_X - 7.0f, tp + 5.0f, (float)POST_Z - 8.0f), vec3((float)POST_X + 1.0f, tp, (float)POST_Z + 2.0f), vec3(0, 1, 0));
    }
    if (snap_view_is("cave")) {
        const float floor = (float)tunnel_floor(seed, TUNNEL_X);
        depth3_look_at(scene, vec3((float)TUNNEL_X - 5.0f, floor + 3.2f, (float)TUNNEL_Z + 0.5f),
                       vec3((float)TUNNEL_X + 10.0f, floor - 2.0f, (float)TUNNEL_Z + 0.5f), vec3(0, 1, 0));
    }
}

/* A glowing shell round the cell looked at. */
static void draw_look(const LabBlockWorld *s, Depth3 *d)
{
    if (!s->look.hit || s->look.inside) return;
    static const float N[6][3] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
    const float g = 0.01f, x = (float)s->look.cell.x, y = (float)s->look.cell.y, z = (float)s->look.cell.z;
    const float lo[3] = { x - g, y - g, z - g }, hi[3] = { x + 1 + g, y + 1 + g, z + 1 + g };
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

static void draw_world(const LabBlockWorld *s, Depth3 *d, Renderer *r, float alpha, float time, const DayLight *light)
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
    scene.fog_density = 0.004f;
    scene.shadow_range = 40.0f;
    scene.shadow_far_range = 160.0f;
    scene.shadow_depth = 260.0f;
    scene.lens = (Depth3Lens){ .exposure = DEPTH3_EXPOSURE_MANUAL };
    day3_apply(light, &scene, DAY3_ALL);
    depth3_blocks_set_wire(d, snap_view_is("wire"));
    depth3_blocks_set_light(d, g_light);
    depth3_blocks_draw(d, g_grid, KINDS, LAB_KIND_COUNT, scene.eye, &g_jobs);
    draw_look(s, d);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabBlockWorld *s, Renderer *r, const DayLight *light, const Depth3BlocksStats *st, bool gpu)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.4f, (Color){ 0, 0, 0, 0.55f });
    char line[240], hour[32];
    const BlockLight3Usage lu = blocklight3_usage(g_light);
    SDL_snprintf(line, sizeof line, "%s  DAYLIGHT %.2f  COLUMNS %u  LIGHT QUEUED %u  HERE %s  DUG %d  PLACED %d",
                 day_clock_text(&s->clock, hour, sizeof hour), (double)light->daylight, (unsigned)g_grid->columns_live,
                 (unsigned)lu.queued, s->ready ? "LIT" : "NOT LIT YET", s->dug, s->placed);
    font_draw_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    if (gpu) {
        SDL_snprintf(line, sizeof line, "SECTIONS %u  WAITING %u  MESHED %u IN %.2f MS  QUADS %u FOR %u FACES  DRAW CALLS %u  POOL %.1f MB",
                     (unsigned)st->meshes, (unsigned)st->pending, (unsigned)st->meshed, st->mesh_ms,
                     (unsigned)(st->quads[0] + st->quads[1] + st->quads[2]), (unsigned)st->faces, (unsigned)st->draw_calls,
                     (double)st->pool_bytes / 1048576.0);
    } else {
        SDL_snprintf(line, sizeof line, "NO GPU: NOTHING IS MESHED OR DRAWN (THE TESTS)");
    }
    font_draw_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    SDL_snprintf(line, sizeof line, "LOOKING AT %d %d %d  MOVE: WALK  LOOK OR THE MOUSE: TURN  FIRE: DIG  ALT: PLACE STONE",
                 s->look.hit ? (int)s->look.cell.x : 0, s->look.hit ? (int)s->look.cell.y : 0, s->look.hit ? (int)s->look.cell.z : 0);
    font_draw_text(r, line, vec2(HUD_X, HUD_Y + 2.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_block_world_draw(const LabBlockWorld *s, Renderer *r, float alpha, float time)
{
    if (!s->made || g_grid == NULL) return;
    DayLight light;
    hour_light(s, alpha, &light);
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time, &light);
    const Depth3BlocksStats st = depth3_blocks_stats(d);
    const RenderLayer before = lab_ui_begin(r);   /* the readout is interface: a saved frame leaves it out (render/layer.h) */
    draw_hud(s, r, &light, &st, d != NULL);
    lab_ui_end(r, before);
}

static void lab_block_world_bot(const LabBlockWorld *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_MOVE_Y] = (tick % 200) < 150 ? -1.0f : 0.0f;        /* walk, stop, walk */
    in->axis[AXIS_LOOK_X] = (tick % 400) >= 300 ? 0.6f : 0.0f;        /* a turn now and then */
    in->axis[AXIS_LOOK_Y] = (tick % 120) < 10 ? 1.0f : (tick % 120) < 20 ? -1.0f : 0.0f;   /* a glance down and back */
    in->down[ACTION_FIRE] = (tick % 50) == 8;
    in->down[ACTION_ALT] = (tick % 50) == 30;
}

/* ---- The lab's own checks (labs.world runs them) ------------------------------------------------ */

static void lab_block_world_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("block_world"), 1, LAB_TEST_TICKS);
    const LabBlockWorld *s = LAB_CONST_AS(LabBlockWorld, &run.state);
    REQUIRE(s->made && g_grid != NULL && g_light != NULL);
    CHECK(s->stream.loaded > 200 && s->stream.refused == 0 && s->ready && s->body.on_ground);
    CHECK(s->dug > 0 && s->placed > 0 && g_light->overflows == 0);
    /* The first tunnel lamp's section, meshed with its light: faces lit by the lamp's block light, and faces in
     * the tunnel the sky's light reaches only falling off from the mouth. */
    const Sint32 lx = TUNNEL_X + (10 - TUNNEL_X % 10), ly = tunnel_floor(g_stream.cfg.seed, lx) + 2;
    const Sint32 cx = block3_floor16(lx), cz = block3_floor16(TUNNEL_Z);
    REQUIRE(block3_kind_of(block3_get(g_grid, lx, ly, TUNNEL_Z - 2)) == KIND_LAMP && blocklight3_ready(g_light, g_grid, cx, cz));
    static Block3Cell cells[BLOCK3_PADDED_CELLS];
    static Uint8 bytes[BLOCK3_PADDED_CELLS];
    static Block3MeshVertex out[BLOCK3_MESH_MAX_VERTICES];
    static Block3MeshScratch scratch;
    const Block3Near near = block3_near(g_grid, cx, cz);
    const Uint32 sy = (Uint32)block3_floor16(ly - LAB_Y_MIN);
    block3_near_padded(g_grid, &near, sy, cells);
    blocklight3_near_padded(g_light, &near, sy, bytes);
    const Block3MeshInput in = { .cells = cells, .light = bytes, .kinds = KINDS, .kind_count = LAB_KIND_COUNT };
    const Block3MeshCounts n = block3_mesh_section(&in, out, &scratch);
    int lamp_lit = 0, dark = 0;
    for (Uint32 v = 0; v < block3_mesh_total(&n) * 4u; v++) {
        const Block3MeshCorner c = block3_mesh_unpack(out[v]);
        lamp_lit += c.light >= 10;
        dark += c.sky < 12;   /* under cover: the sky's light falls off into the tunnel */
    }
    CHECK(lamp_lit > 0 && dark > 0);
}

/* ---- Registration: this file is the whole lab ------------------------------------------------- */
LAB_DEFINE(block_world, LabBlockWorld, "BLOCK WORLD", "A RING OF LAND, LIT, MESHED, UNDER A TURNING DAY: WALK, DIG, PLACE", "world",
           lab_block_world_check);
