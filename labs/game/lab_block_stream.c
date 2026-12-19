/* =============================================================================
 * game/lab_block_stream.c: the BLOCK STREAM lab: a block world without an
 * edge (physics/block3d_stream.h)
 *
 * What it shows: a camera flying over endless land, 512 cells tall (-256 to
 * 255), made from a seed column by column on worker threads as it comes into
 * the ring round the camera and unloaded behind it. The land is the plain
 * generator's (physics/block3d_gen.h) with taller, wider hills. Each loaded
 * column is drawn as four tiles at the height of its ground (the top of its
 * cells, read once when it loads: no mesher, which B4 brings), so two
 * thousand columns stay cheap to draw.
 *
 * The map at the top right is the ring seen from above, a square a column:
 *     dark      not wanted        blue      requested, no work yet
 *     yellow    in work (its store read or its job)
 *     white     ready, waiting to be loaded
 *     green     loaded            orange    loaded and edited since saved
 *     grey      loaded outside the ring, kept until it falls past 'keep'
 * MOVE flies (forward and sideways), LOOK turns, ALT steps the speed (10,
 * 50, 200 m/s), LOOK UP steps the radius (8, 16, 24 columns), FIRE scribbles:
 * a cross of lamps on the ground ahead. Fly away and back: the scribbles are
 * still there, read back from the store (the store in memory,
 * physics/block3d_store.h) and not made from the seed.
 *
 * The streamer runs STRICT (the World's rule): what is loaded at a tick
 * follows from the flight alone, so the labs test's two runs agree byte for
 * byte. The grid (tens of megabytes), the streamer, its job queue and the
 * store are file-scope statics, made by start and freed when the lab is left
 * (lab_on_leave); the state keeps the flight, the streamer's World state and
 * the grid's hash, so a replay is checked on all three.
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
#include "physics/block3d_store.h"
#include "physics/block3d_stream.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "game/labs_gpu.h"

/* The grid's shape and pools: room for a ring of radius 24 with its keep. */
enum {
    LAB_SECTIONS = 32,
    LAB_Y_MIN = -256,
    LAB_COLUMNS = 2600,              /* a disc of radius 26 is about 2150 columns */
    LAB_PAGES = LAB_COLUMNS * 26,    /* the land takes about 20 pages a column; the rest is room to build */
    LAB_SCRIBBLES = 16,
    LAB_WORKERS = 6,
    LAB_MAP_REACH = 28,              /* columns drawn each side of the camera on the map */
};

/* The kinds (the table below). */
enum { KIND_AIR, KIND_STONE, KIND_DIRT, KIND_GRASS, KIND_ORE, KIND_WATER, KIND_LAMP, LAB_KIND_COUNT };

typedef struct LabBlockStream {
    float             x, z, prev_x, prev_z;    /* the camera over the ground, metres */
    float             yaw, prev_yaw;           /* its heading, radians (0: north, +z) */
    int               speed_choice, radius_choice;
    int               scribble_count;          /* placed, ever */
    Block3Pos         scribbles[LAB_SCRIBBLES];   /* the newest crosses' middles */
    Uint64            hash;                    /* the grid's hash after the last tick */
    Block3StreamState stream;                  /* the streamer's World state after the last tick */
    Uint32            loaded_last_second, loaded_mark;   /* columns loaded in the last whole second */
    float             second;
    bool              made;
} LabBlockStream;

/* Makes the grid, the store, the queue and the streamer; the camera at the origin. */
static void lab_block_stream_start(LabBlockStream *s, Uint64 seed);

/* One tick: fly, step the speed and the radius, scribble; then the streamer's step. */
static void lab_block_stream_update(LabBlockStream *s, const LabTick *t);

/* The loaded columns' tiles, the scribbles' lamps, the map and the readout. */
static void lab_block_stream_draw(const LabBlockStream *s, Renderer *r, float alpha, float time);

/* Flies north, scribbling, turns, flies back over the scribbles. */
static void lab_block_stream_bot(const LabBlockStream *s, Input *in, Uint64 tick);

static const float  SPEEDS[] = { 10.0f, 50.0f, 200.0f };      /* m/s */
static const Uint32 RADII[] = { 8, 16, 24 };                  /* columns */
static const float  TURN_RATE = 1.4f;                         /* radians a second at a full push */
static const float  CAM_HEIGHT = 110.0f;                      /* metres above y = 0 */
static const float  CAM_PITCH = 0.55f;                        /* radians below the horizon */
static const float  AHEAD_SECONDS = 1.0f;                     /* the ring fills this far ahead first */
static const float  HUD_X = 40.0f, HUD_Y = 925.0f, HUD_SIZE = 17.0f, HUD_STEP = 28.0f;
static const float  MAP_CELL = 7.0f, MAP_X = 1480.0f, MAP_Y = 112.0f;   /* below the header strip */

static const Block3Kind KINDS[LAB_KIND_COUNT] = {
    [KIND_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [KIND_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.45f, 0.45f, 0.48f, 1.0f } } },
    [KIND_DIRT] = { .name = "dirt", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.45f, 0.30f, 0.18f, 1.0f } } },
    [KIND_GRASS] = { .name = "grass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.30f, 0.60f, 0.22f, 1.0f } } },
    [KIND_ORE] = { .name = "ore", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                   .look = { .colour = { 0.85f, 0.55f, 0.25f, 1.0f } } },
    [KIND_WATER] = { .name = "water", .flags = BLOCK3_LIQUID | BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2,
                     .look = { .colour = { 0.16f, 0.36f, 0.78f, 1.0f } } },
    [KIND_LAMP] = { .name = "lamp", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .light = 15, .dims = 15,
                    .look = { .colour = { 1.0f, 0.85f, 0.5f, 1.0f }, .glow = 2.0f } },
};

/* The land: hills up to 22 m either side of y = 4, 150 m across; lakes under y = 0. */
static const Block3Layers LAYERS = {
    .top = KIND_GRASS, .under = KIND_DIRT, .deep = KIND_STONE, .speck = KIND_ORE, .water = KIND_WATER,
    .ground_y = 4, .water_y = 0, .under_depth = 3, .hills = 22.0f, .hill_size = 150.0f, .speck_chance = 0.01f,
};

static const Color MAP_COLOURS[] = {
    [BLOCK3_STREAM_NONE] = { 0.05f, 0.06f, 0.08f, 0.8f },  [BLOCK3_STREAM_WANTED] = { 0.2f, 0.35f, 0.9f, 1.0f },
    [BLOCK3_STREAM_WORKING] = { 0.95f, 0.85f, 0.2f, 1.0f }, [BLOCK3_STREAM_READY] = { 1.0f, 1.0f, 1.0f, 1.0f },
    [BLOCK3_STREAM_LOADED] = { 0.2f, 0.75f, 0.3f, 1.0f },   [BLOCK3_STREAM_EDITED] = { 1.0f, 0.5f, 0.1f, 1.0f },
    [BLOCK3_STREAM_KEPT] = { 0.45f, 0.45f, 0.45f, 1.0f },
};
static const Color HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM = { 0.55f, 0.7f, 0.85f, 1.0f };

/* ---- The machinery (statics: see the top) --------------------------------------------- */

/* What is drawn of one column: four tiles' ground height and kind, read when it loads. */
typedef struct Tiles {
    Sint32 cx, cz;
    Sint16 top[4];
    Uint16 kind[4];
} Tiles;

static Block3Grid    *g_grid;            /* OWNED: SDL_malloc in start */
static Block3Stream   g_stream;
static Block3MemStore g_store;
static Block3Store    g_store_fns;
static Jobs           g_jobs;
static Tiles          g_tiles[LAB_COLUMNS];   /* per grid slot: derived from the cells, for the drawing */

static void release(void)
{
    block3_stream_free(&g_stream);
    jobs_shutdown(&g_jobs);
    block3_memstore_free(&g_store);
    SDL_free(g_grid);
    g_grid = NULL;
}

/* The top cell that is not air at (x, z), from y = 120 down (y = -100 if none). */
static Sint32 ground_at(const Block3Grid *g, Sint32 x, Sint32 z)
{
    for (Sint32 y = 120; y > -100; y--) {
        if (block3_kind_of(block3_get(g, x, y, z)) != KIND_AIR) return y;
    }
    return -100;
}

/* Reads column slot's four tiles (their middles' ground). */
static void read_tiles(const Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot)
{
    Tiles *t = &g_tiles[slot];
    t->cx = cx;
    t->cz = cz;
    for (int k = 0; k < 4; k++) {
        const Sint32 x = cx * 16 + (k % 2) * 8 + 4, z = cz * 16 + (k / 2) * 8 + 4;
        const Sint32 y = ground_at(g, x, z);
        t->top[k] = (Sint16)y;
        t->kind[k] = (Uint16)block3_kind_of(block3_get(g, x, y, z));
    }
}

/* The streamer's hook: a column came in. */
static void on_loaded(void *user, Block3Grid *g, Sint32 cx, Sint32 cz, Uint32 slot, Uint32 near)
{
    (void)user;
    (void)near;
    read_tiles(g, cx, cz, slot);
}

static void lab_block_stream_start(LabBlockStream *s, Uint64 seed)
{
    if (!block3_kinds_check(KINDS, LAB_KIND_COUNT)) return;
    const Block3Config gcfg = block3_config(LAB_Y_MIN, LAB_SECTIONS, LAB_COLUMNS, LAB_PAGES);
    g_grid = SDL_malloc(block3_bytes(&gcfg));
    lab_on_leave(release);
    if (g_grid == NULL || !block3_init(g_grid, block3_bytes(&gcfg), &gcfg)) return;
    if (!block3_memstore_init(&g_store, 4096, 64u << 20)) return;
    g_store_fns = block3_memstore(&g_store);
    if (!jobs_init(&g_jobs, LAB_WORKERS, "block_stream")) (void)jobs_init(&g_jobs, 0, "block_stream");
    Block3StreamConfig cfg = block3_stream_config();
    cfg.generate = block3_generate_layers;
    cfg.params = &LAYERS;
    cfg.seed = seed;
    cfg.store = &g_store_fns;
    cfg.jobs = &g_jobs;
    cfg.loads_per_tick = 12;
    cfg.lead = 4;
    cfg.works = 64;
    if (!block3_stream_init(&g_stream, &cfg, &gcfg)) return;
    (void)block3_stream_hook(&g_stream, &(Block3StreamHooks){ .loaded = on_loaded });
    s->x = s->prev_x = 8.0f;
    s->z = s->prev_z = 8.0f;
    s->made = true;
}

/* ---- The tick -------------------------------------------------------------------------- */

/* A cross of lamps two high on the ground under (x, z); its middle kept. */
static void scribble(LabBlockStream *s, Sint32 x, Sint32 z)
{
    const Sint32 y = ground_at(g_grid, x, z) + 1;
    for (int k = -3; k <= 3; k++) {
        for (int h = 0; h < 2; h++) {
            (void)block3_set(g_grid, x + k, y + h, z, BLOCK3_CELL(KIND_LAMP, 0));
            (void)block3_set(g_grid, x, y + h, z + k, BLOCK3_CELL(KIND_LAMP, 0));
        }
    }
    s->scribbles[s->scribble_count++ % LAB_SCRIBBLES] = (Block3Pos){ x, y, z };
    for (int dz = -1; dz <= 1; dz++) {   /* the tiles of the columns it touched */
        for (int dx = -1; dx <= 1; dx++) {
            const Sint32 cx = block3_floor16(x + dx * 3), cz = block3_floor16(z + dz * 3), slot = block3_find(g_grid, cx, cz);
            if (slot >= 0) read_tiles(g_grid, cx, cz, (Uint32)slot);
        }
    }
}

static void fly(LabBlockStream *s, const Input *in, float dt)
{
    s->prev_x = s->x;
    s->prev_z = s->z;
    s->prev_yaw = s->yaw;
    s->yaw += in->axis[AXIS_LOOK_X] * TURN_RATE * dt;
    if (input_pressed(in, ACTION_ALT)) s->speed_choice = (s->speed_choice + 1) % 3;
    if (input_pressed(in, ACTION_LOOK_UP)) s->radius_choice = (s->radius_choice + 1) % 3;
    const float v = SPEEDS[s->speed_choice] * dt, fx = SDL_sinf(s->yaw), fz = SDL_cosf(s->yaw);
    const float ahead = -in->axis[AXIS_MOVE_Y], side = in->axis[AXIS_MOVE_X];
    s->x += (fx * ahead - fz * side) * v;
    s->z += (fz * ahead + fx * side) * v;
}

static void lab_block_stream_update(LabBlockStream *s, const LabTick *t)
{
    if (!s->made || g_grid == NULL) return;
    fly(s, t->in, t->dt);
    const float fx = SDL_sinf(s->yaw), fz = SDL_cosf(s->yaw);
    const float vx = (s->x - s->prev_x) / t->dt, vz = (s->z - s->prev_z) / t->dt;
    const Uint32 r = RADII[s->radius_choice];
    block3_stream_point(&g_stream, 0, &(Block3StreamPoint){
        .x = (Sint32)SDL_floorf(s->x), .z = (Sint32)SDL_floorf(s->z), .ahead_x = (Sint32)(vx * AHEAD_SECONDS),
        .ahead_z = (Sint32)(vz * AHEAD_SECONDS), .radius = r, .keep = 2, .must = 1 });
    block3_stream_step(&g_stream, g_grid);
    if (input_pressed(t->in, ACTION_FIRE)) scribble(s, (Sint32)SDL_floorf(s->x + fx * 60.0f), (Sint32)SDL_floorf(s->z + fz * 60.0f));
    s->stream = g_stream.state;
    s->hash = block3_hash(g_grid);
    s->second += t->dt;
    if (s->second >= 1.0f) {
        s->second -= 1.0f;
        s->loaded_last_second = s->stream.loaded - s->loaded_mark;
        s->loaded_mark = s->stream.loaded;
    }
}

/* ---- The draw side ---------------------------------------------------------------------- */

/* One tile: its top and the two sides facing the camera, 10 m deep. */
static void draw_tile(Depth3 *d, float x0, float z0, float y, Color c, Vec3 eye)
{
    const float x1 = x0 + 8.0f, z1 = z0 + 8.0f, lo = y - 10.0f;
    const Vec3 top[4] = { vec3(x0, y, z0), vec3(x0, y, z1), vec3(x1, y, z1), vec3(x1, y, z0) };
    depth3_polygon(d, top, 4, vec3(0, 1, 0), c, 0.0f, DEPTH3_PATTERN_PLAIN);
    const Color side = { c.r * 0.7f, c.g * 0.7f, c.b * 0.7f, 1.0f };
    const float sx = eye.x > x1 ? x1 : x0, sz = eye.z > z1 ? z1 : z0;
    const Vec3 xs[4] = { vec3(sx, lo, z0), vec3(sx, lo, z1), vec3(sx, y, z1), vec3(sx, y, z0) };
    const Vec3 zs[4] = { vec3(x0, lo, sz), vec3(x0, y, sz), vec3(x1, y, sz), vec3(x1, lo, sz) };
    depth3_polygon(d, xs, 4, vec3(eye.x > x1 ? 1.0f : -1.0f, 0, 0), side, 0.0f, DEPTH3_PATTERN_PLAIN);
    depth3_polygon(d, zs, 4, vec3(0, 0, eye.z > z1 ? 1.0f : -1.0f), side, 0.0f, DEPTH3_PATTERN_PLAIN);
}

/* The lamps of the scribbles still loaded, each cell a small glowing tile. */
static void draw_scribbles(const LabBlockStream *s, Depth3 *d, Vec3 eye)
{
    for (int i = 0; i < SDL_min(s->scribble_count, LAB_SCRIBBLES); i++) {
        const Block3Pos p = s->scribbles[i];
        if (block3_kind_of(block3_get(g_grid, p.x, p.y, p.z)) != KIND_LAMP) continue;
        for (int k = -3; k <= 3; k++) {
            const Color c = KINDS[KIND_LAMP].look.colour;
            const Vec3 a[4] = { vec3((float)(p.x + k), (float)p.y + 2.0f, (float)p.z), vec3((float)(p.x + k), (float)p.y + 2.0f, (float)p.z + 1.0f),
                                vec3((float)(p.x + k) + 1.0f, (float)p.y + 2.0f, (float)p.z + 1.0f), vec3((float)(p.x + k) + 1.0f, (float)p.y + 2.0f, (float)p.z) };
            const Vec3 b[4] = { vec3((float)p.x, (float)p.y + 2.0f, (float)(p.z + k)), vec3((float)p.x, (float)p.y + 2.0f, (float)(p.z + k) + 1.0f),
                                vec3((float)p.x + 1.0f, (float)p.y + 2.0f, (float)(p.z + k) + 1.0f), vec3((float)p.x + 1.0f, (float)p.y + 2.0f, (float)(p.z + k)) };
            depth3_polygon(d, a, 4, vec3(0, 1, 0), c, KINDS[KIND_LAMP].look.glow, DEPTH3_PATTERN_PLAIN);
            depth3_polygon(d, b, 4, vec3(0, 1, 0), c, KINDS[KIND_LAMP].look.glow, DEPTH3_PATTERN_PLAIN);
        }
    }
    (void)eye;
}

static void draw_world(const LabBlockStream *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const float x = s->prev_x + (s->x - s->prev_x) * alpha, z = s->prev_z + (s->z - s->prev_z) * alpha;
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    const float fx = SDL_sinf(yaw), fz = SDL_cosf(yaw);
    Vec3 eye = vec3(x - fx * 60.0f, CAM_HEIGHT, z - fz * 60.0f);
    Vec3 at = vec3(x + fx * 140.0f, CAM_HEIGHT - 140.0f * SDL_tanf(CAM_PITCH), z + fz * 140.0f);
    if (snap_view_is("high")) {   /* the whole ring from above */
        eye = vec3(x, 560.0f, z - 330.0f);
        at = vec3(x, 0.0f, z + 40.0f);
    }
    depth3_look_at(&scene, eye, at, vec3(0, 1, 0));
    scene.time = time;
    scene.fog = (Color){ 0.62f, 0.72f, 0.85f, 1.0f };
    scene.fog_density = snap_view_is("high") ? 0.0002f : 0.0012f;
    for (Uint32 slot = 0; slot < g_grid->cfg.columns; slot++) {
        if (block3_column(g_grid, slot) == NULL) continue;
        const Tiles *t = &g_tiles[slot];
        const bool edited = block3_stream_dirty(&g_stream, g_grid, slot);
        for (int k = 0; k < 4; k++) {
            Color c = KINDS[t->kind[k] < LAB_KIND_COUNT ? t->kind[k] : KIND_STONE].look.colour;
            const float shade = 0.8f + 0.2f * SDL_clamp(((float)t->top[k] + 18.0f) / 40.0f, 0.0f, 1.0f);
            c = (Color){ c.r * shade, c.g * shade, c.b * shade, 1.0f };
            if (edited) c = (Color){ c.r * 0.6f + 0.4f, c.g * 0.6f + 0.2f, c.b * 0.6f, 1.0f };
            draw_tile(d, (float)(t->cx * 16 + (k % 2) * 8), (float)(t->cz * 16 + (k / 2) * 8), (float)t->top[k] + 1.0f, c, eye);
        }
    }
    draw_scribbles(s, d, eye);
    depth3_end(d, r, &scene);
}

/* The map of column states round the camera (north up). */
static void draw_map(const LabBlockStream *s, Renderer *r)
{
    const Sint32 ccx = block3_floor16((Sint32)SDL_floorf(s->x)), ccz = block3_floor16((Sint32)SDL_floorf(s->z));
    const float side = MAP_CELL * (2 * LAB_MAP_REACH + 1);
    renderer_rect(r, vec2(MAP_X + side * 0.5f, MAP_Y + side * 0.5f), side + 8.0f, side + 8.0f, (Color){ 0, 0, 0, 0.6f });
    for (Sint32 dz = -LAB_MAP_REACH; dz <= LAB_MAP_REACH; dz++) {
        for (Sint32 dx = -LAB_MAP_REACH; dx <= LAB_MAP_REACH; dx++) {
            const Block3StreamColumn st = block3_stream_column(&g_stream, g_grid, ccx + dx, ccz + dz);
            if (st == BLOCK3_STREAM_NONE) continue;
            const Vec2 at = vec2(MAP_X + ((float)(dx + LAB_MAP_REACH) + 0.5f) * MAP_CELL, MAP_Y + ((float)(LAB_MAP_REACH - dz) + 0.5f) * MAP_CELL);
            renderer_rect(r, at, MAP_CELL - 1.0f, MAP_CELL - 1.0f, MAP_COLOURS[st]);
        }
    }
    const Vec2 me = vec2(MAP_X + ((float)LAB_MAP_REACH + 0.5f) * MAP_CELL, MAP_Y + ((float)LAB_MAP_REACH + 0.5f) * MAP_CELL);
    renderer_rect(r, me, MAP_CELL * 0.6f, MAP_CELL * 0.6f, (Color){ 1.0f, 0.2f, 0.4f, 1.0f });
}

static void draw_hud(const LabBlockStream *s, Renderer *r)
{
    const Block3Grid *g = g_grid;
    const Block3StreamMachinery *m = &g_stream.machinery;
    const Block3StreamState *st = &s->stream;
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + 1.5f * HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 4.4f, (Color){ 0, 0, 0, 0.55f });
    char line[200];
    SDL_snprintf(line, sizeof line, "SPEED %.0f M/S (ALT)   RADIUS %u (LOOK UP)   COLUMNS %u/%u   PAGES %u/%u   %s   HASH %08X",
                 (double)SPEEDS[s->speed_choice], (unsigned)RADII[s->radius_choice], (unsigned)g->columns_live, (unsigned)g->cfg.columns,
                 (unsigned)(g->cfg.pages - g->pages_free), (unsigned)g->cfg.pages, st->settled ? "SETTLED" : "FILLING", (unsigned)(s->hash >> 32));
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    SDL_snprintf(line, sizeof line, "LOADED %u (%u LAST SECOND)   UNLOADED %u   REQUESTS %u   WORKS %u BUSY %u READY",
                 (unsigned)st->loaded, (unsigned)s->loaded_last_second, (unsigned)st->unloaded, (unsigned)st->request_count,
                 (unsigned)m->works_busy, (unsigned)m->works_ready);
    lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    SDL_snprintf(line, sizeof line, "STEP %.2f MS (WORST %.2f)   LOADING %.2f MS (WORST %.2f)   WAITS %llu (%.0f MS)   JOBS %llu   HERE %llu",
                 (double)m->step_ns / 1e6, (double)m->worst_step_ns / 1e6, (double)m->load_ns / 1e6, (double)m->worst_load_ns / 1e6,
                 (unsigned long long)m->waits, (double)m->wait_ns / 1e6, (unsigned long long)m->jobs_run, (unsigned long long)m->inline_runs);
    lab_text(r, line, vec2(HUD_X, HUD_Y + 2.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    SDL_snprintf(line, sizeof line, "FIRE: SCRIBBLE (%d)   SAVED %u   READ FROM THE STORE %llu   ABANDONED %llu",
                 s->scribble_count, (unsigned)st->saved, (unsigned long long)m->store_reads, (unsigned long long)m->cancelled);
    lab_text(r, line, vec2(HUD_X, HUD_Y + 3.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_block_stream_draw(const LabBlockStream *s, Renderer *r, float alpha, float time)
{
    if (!s->made || g_grid == NULL) return;
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    draw_map(s, r);
    draw_hud(s, r);
}

/* Ten seconds: north at 50 m/s scribbling twice, on past the ring's keep (about 200 m), a half turn, back
 * south over the scribbles, which by then were saved, unloaded and read back from the store. */
static void lab_block_stream_bot(const LabBlockStream *s, Input *in, Uint64 tick)
{
    in->axis[AXIS_MOVE_Y] = -1.0f;
    in->down[ACTION_ALT] = s->speed_choice != 1 && tick % 2 == 0;     /* to 50 m/s and stay */
    in->axis[AXIS_LOOK_X] = (tick >= 300 && tick < 300 + 135) ? 1.0f : 0.0f;   /* a half turn (1.4 rad/s for 2.25 s) */
    in->down[ACTION_FIRE] = tick == 30 || tick == 60;
    in->down[ACTION_LOOK_UP] = tick == 400;   /* radius 16 for the last seconds */
}

/* ---- The lab's own checks (labs.world runs them) ------------------------------------------ */

static void lab_block_stream_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("block_stream"), 1, LAB_TEST_TICKS);
    const LabBlockStream *s = LAB_CONST_AS(LabBlockStream, &run.state);
    REQUIRE(s->made && g_grid != NULL);
    const Block3StreamState *st = &s->stream;
    CHECK(s->scribble_count == 2 && st->saved >= 1 && st->unloaded > 100 && st->loaded > 400);
    CHECK(g_stream.machinery.store_reads >= 1 && st->refused == 0 && st->pinned_unloads == 0);
    CHECK(block3_stream_ready(g_grid, (Sint32)s->x, (Sint32)s->z, 1));   /* the must disc, always */
    for (int i = 0; i < s->scribble_count; i++) {   /* flown away from and back over: read back from the store */
        const Block3Pos p = s->scribbles[i];
        CHECK(block3_kind_of(block3_get(g_grid, p.x, p.y, p.z)) == KIND_LAMP);
        CHECK(block3_kind_of(block3_get(g_grid, p.x + 3, p.y + 1, p.z)) == KIND_LAMP);
    }
}

/* ---- Registration: this file is the whole lab ---------------------------------------------- */
LAB_DEFINE(block_stream, LabBlockStream, "BLOCK STREAM", "A WORLD WITHOUT AN EDGE: COLUMNS MADE ON JOBS ROUND A MOVING POINT", "world",
           lab_block_stream_check);
