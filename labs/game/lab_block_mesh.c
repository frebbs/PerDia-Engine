/* =============================================================================
 * game/lab_block_mesh.c: the BLOCK MESHES lab: a block world drawn by the lit
 *                        pass, a mesh a section (render3d/depth3d_blocks.h)
 *
 * What it shows: a patch of block world, 4 x 4 columns (64 x 64 m) and 128
 * cells tall (-64 to 63), made by the grid's plain generator
 * (physics/block3d_gen.h) and then given what a block world shows: trees of
 * logs and CUTOUT leaves, flowers and tufts of grass (plants: crossed quads),
 * a lake of CLEAR water (its surface lowered a little under the bank), a wall
 * of clear glass and one of window frames (cutout) beside it, a grating, a
 * cave dug into a hill, and lamp blocks that glow, each with a lamp that casts
 * shadows. All of it is meshed by render3d/block3d_mesh.h on the lab's jobs
 * and drawn under the sun with its cascaded shadows.
 *
 * The CURSOR sits on the top cell under it: MOVE walks it, FIRE places a block
 * on top (stone, glass, leaves, a lamp, a window: one after another), ALT digs
 * the top cell out (the section and its neighbours are meshed again in the
 * frame drawn after). LOOK sideways turns the view; LOOK UP steps through the
 * MODES: lit; the WIREFRAME of the quads (merged faces are big quads); the
 * wireframe with merging OFF (every face its own quad); corner shading OFF.
 * The readout: sections with a mesh, quads by run and the unit faces they
 * cover (what an unmerged mesh would draw), vertices and bytes, the pool, the
 * draw calls, the sections waiting and the last frame's meshing time.
 *
 * MEASURING (draw side only, never the rules): PERDIA_BLOCK_RING=8 or 16 draws
 * instead a ring of that radius of columns 512 cells tall of plain land (a
 * grid of its own, made on the first frame with a GPU), and logs the counts
 * once every section is meshed; PERDIA_BLOCK_SKIP leaves passes out
 * (depth3_blocks_set_skip) to time them by difference. tools/budgets.cfg
 * has the scenes.
 *
 * The patch's grid lives in the state (about 200 KB), so the state is plain
 * data: copied, compared, replayed; the meshes are drawing state (statics).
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
#include "render/font.h"
#include "render3d/block3d_mesh.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_blocks.h"
#include "render3d/depth3d_lights.h"
#include "render3d/depth3d_lamp_shadow.h"
#include "game/labs_gpu.h"

/* The patch's grid. */
enum {
    LAB_SIDE = 4,                          /* columns along each side */
    LAB_COLUMNS = LAB_SIDE * LAB_SIDE,
    LAB_SECTIONS = 8,                      /* 128 cells tall */
    LAB_PAGES = 380,                       /* 190 KB of cells: the patch takes about 260 pages, the rest is room to build */
    LAB_Y_MIN = -64,
    LAB_LAMPS = 8,
    LAB_MODES = 4,                         /* lit, wireframe, wireframe unmerged, no corner shading */
};
#define LAB_GRID_BYTES BLOCK3_BYTES(LAB_COLUMNS, LAB_SECTIONS, LAB_PAGES)

enum {
    KIND_AIR, KIND_STONE, KIND_DIRT, KIND_GRASS, KIND_ORE, KIND_WATER, KIND_LOG, KIND_LEAVES, KIND_FLOWER, KIND_TUFT,
    KIND_GLASS, KIND_WINDOW, KIND_GRATE, KIND_LAMP, KIND_SAND, LAB_KIND_COUNT
};

typedef struct LabBlockMesh {
    Uint64    store[(LAB_GRID_BYTES + 7) / 8];   /* the grid's block (Uint64s: aligned to 8 bytes) */
    Block3Pos cursor;                  /* the top cell under the cursor */
    Block3Pos lamps[LAB_LAMPS];        /* the lamp blocks (the first few made with the patch) */
    int       lamp_count;              /* lamps placed, ever */
    float     yaw, prev_yaw;           /* the view's turn round the patch, radians */
    float     step_wait;               /* seconds until the cursor may step again */
    int       mode;                    /* 0 .. LAB_MODES - 1 */
    bool      look_up_held;            /* LOOK UP was held last tick (a new push steps the mode) */
    int       placed, dug, refused;    /* edits made, and refused (no pages) */
    int       next_kind;               /* the kind FIRE places next (an index into PLACE_KINDS) */
} LabBlockMesh;

/* Makes the patch. */
static void lab_block_mesh_start(LabBlockMesh *s, Uint64 seed);

/* One tick: the view turns, the cursor steps, FIRE places, ALT digs, LOOK UP steps the mode; the grid's clock moves. */
static void lab_block_mesh_update(LabBlockMesh *s, const LabTick *t);

/* The block world through the lit pass, the cursor, and the readout. */
static void lab_block_mesh_draw(const LabBlockMesh *s, Renderer *r, float alpha, float time);

/* Walks the cursor about, placing and digging, and steps through the modes. */
static void lab_block_mesh_bot(const LabBlockMesh *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians. */
static const float  STEP_EVERY = 0.12f;
static const float  TURN_RATE  = 1.0f;
static const float  CAM_PITCH  = 0.52f;
static const float  CAM_DIST   = 70.0f;
static const Vec3   LOOK_AT    = { 32.0f, 2.0f, 32.0f };
static const Sint32 BAND_HI    = 40;        /* the cursor's search for a top cell starts here */
static const Sint32 BAND_LO    = -40;
static const float  HUD_X = 40.0f, HUD_Y = 915.0f, HUD_SIZE = 17.0f, HUD_STEP = 32.0f;
static const float  LAMP_REACH = 10.0f;
static const Color  LAMP_LIGHT = { 3.2f, 2.3f, 1.3f, 1.0f };
static const Color  CURSOR_COLOR = { 0.4f, 1.0f, 0.9f, 1.0f };
static const Color  HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color  HUD_DIM = { 0.55f, 0.7f, 0.85f, 1.0f };

/* The kinds: a vector look (colours, patterns, glow), no pictures. */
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
    [KIND_TUFT] = { .name = "tuft", .flags = BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CUTOUT,
                    .look = { .colour = { 0.34f, 0.62f, 0.22f, 1 } } },
    [KIND_GLASS] = { .name = "glass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CLEAR,
                     .look = { .colour = { 0.70f, 0.85f, 0.90f, 0.28f }, .pattern = DEPTH3_PATTERN_GLASS } },
    [KIND_WINDOW] = { .name = "window", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CUTOUT,
                      .look = { .colour = { 0.30f, 0.30f, 0.34f, 1 }, .pattern = DEPTH3_PATTERN_GLASS } },
    [KIND_GRATE] = { .name = "grate", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CUTOUT,
                     .look = { .colour = { 0.40f, 0.38f, 0.36f, 1 }, .pattern = DEPTH3_PATTERN_GRATING } },
    [KIND_LAMP] = { .name = "lamp", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .light = 15, .dims = 15,
                    .look = { .colour = { 1.0f, 0.82f, 0.5f, 1 }, .glow = 2.5f, .pattern = DEPTH3_PATTERN_GLASS } },
    [KIND_SAND] = { .name = "sand", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.78f, 0.70f, 0.48f, 1 }, .pattern = DEPTH3_PATTERN_SAND } },
};

/* The land: hills round y = 4, water up to y = 1. */
static const Block3Layers LAYERS = {
    .top = KIND_GRASS, .under = KIND_DIRT, .deep = KIND_STONE, .speck = KIND_ORE, .water = KIND_WATER,
    .ground_y = 4, .water_y = 1, .under_depth = 3, .hills = 5.0f, .hill_size = 30.0f, .speck_chance = 0.01f,
};

/* What FIRE places, one after another. */
static const Uint32 PLACE_KINDS[5] = { KIND_STONE, KIND_GLASS, KIND_LEAVES, KIND_LAMP, KIND_WINDOW };
static const char *const MODE_NAMES[LAB_MODES] = { "LIT", "WIREFRAME OF THE QUADS", "WIREFRAME, MERGING OFF", "CORNER SHADING OFF" };

static Block3Draft g_draft;   /* 512 KB of scratch for generating (start, and the ring) */

static Block3Grid *grid(LabBlockMesh *s) { return (Block3Grid *)(void *)s->store; }
static const Block3Grid *cgrid(const LabBlockMesh *s) { return (const Block3Grid *)(const void *)s->store; }

/* ---- The patch -------------------------------------------------------------------------------------- */

/* A number 0..1 from a seed and a place (the patch's features: where trees and flowers go). */
static float place_hash(Uint64 seed, Sint32 x, Sint32 z, Uint32 salt)
{
    Uint64 h = seed * 0x9E3779B97F4A7C15ull ^ ((Uint64)(Uint32)x << 32) ^ (Uint64)(Uint32)z ^ ((Uint64)salt << 48);
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBull;
    return (float)((h ^ (h >> 31)) >> 40) / 16777216.0f;
}

/* Whether the cursor's top search passes through 'cell' (air, water, plants). */
static bool see_through(Block3Cell cell)
{
    const Uint32 k = block3_kind_of(cell);
    return k == KIND_AIR || k == KIND_WATER || k == KIND_FLOWER || k == KIND_TUFT;
}

/* The top cell at (x, z) that is not air, water or a plant (BAND_LO if none). */
static Sint32 top_at(const Block3Grid *g, Sint32 x, Sint32 z)
{
    for (Sint32 y = BAND_HI; y > BAND_LO; y--) {
        if (!see_through(block3_get(g, x, y, z))) return y;
    }
    return BAND_LO;
}

/* A tree at (x, z): a trunk of logs standing up, a ball of leaves round its top. */
static void add_tree(Block3Grid *g, Sint32 x, Sint32 z, Sint32 height)
{
    const Sint32 y0 = top_at(g, x, z);
    if (block3_kind_of(block3_get(g, x, y0, z)) != KIND_GRASS) return;
    for (Sint32 dy = -2; dy <= 2; dy++) {
        for (Sint32 dz = -2; dz <= 2; dz++) {
            for (Sint32 dx = -2; dx <= 2; dx++) {
                if (dx * dx + dy * dy + dz * dz > 5) continue;
                const Sint32 cx = x + dx, cy = y0 + height + dy, cz = z + dz;
                if (block3_get(g, cx, cy, cz) == 0) block3_set(g, cx, cy, cz, BLOCK3_CELL(KIND_LEAVES, 0));
            }
        }
    }
    for (Sint32 y = y0 + 1; y <= y0 + height; y++) block3_set(g, x, y, z, BLOCK3_CELL(KIND_LOG, 3));   /* facing up: rings on top */
}

/* A lake: a round basin at (x, z) dug to 'floor', sand at its rim, water up to the generator's water line. */
static void add_lake(Block3Grid *g, Sint32 x, Sint32 z, Sint32 radius, Sint32 floor)
{
    for (Sint32 dz = -radius - 1; dz <= radius + 1; dz++) {
        for (Sint32 dx = -radius - 1; dx <= radius + 1; dx++) {
            const Sint32 d2 = dx * dx + dz * dz, px = x + dx, pz = z + dz;
            if (d2 > (radius + 1) * (radius + 1)) continue;
            const Sint32 top = top_at(g, px, pz);
            if (d2 > radius * radius) {   /* the rim: sand */
                if (top <= LAYERS.water_y + 1) block3_set(g, px, top, pz, BLOCK3_CELL(KIND_SAND, 0));
                continue;
            }
            const Sint32 bottom = floor + d2 / (radius * 2);
            for (Sint32 y = bottom + 1; y <= SDL_max(top, LAYERS.water_y); y++) {
                block3_set(g, px, y, pz, y <= LAYERS.water_y ? BLOCK3_CELL(KIND_WATER, 0) : 0);
            }
            block3_set(g, px, bottom, pz, BLOCK3_CELL(KIND_SAND, 0));
        }
    }
}

/* A glass wall and a wall of window frames side by side, a grating floor before them, at (x, z). */
static void add_glass(Block3Grid *g, Sint32 x, Sint32 z)
{
    const Sint32 y0 = top_at(g, x, z);
    for (Sint32 dx = 0; dx < 8; dx++) {
        for (Sint32 dy = 1; dy <= 3; dy++) block3_set(g, x + dx, y0 + dy, z, BLOCK3_CELL(dx < 4 ? KIND_GLASS : KIND_WINDOW, 0));
        block3_fill(g, (Block3Pos){ x + dx, y0 - 6, z - 3 }, (Block3Pos){ x + dx, y0 + 6, z - 1 }, 0);
        for (Sint32 dz = -3; dz <= -1; dz++) block3_set(g, x + dx, y0, z + dz, BLOCK3_CELL(KIND_GRATE, 0));
        block3_fill(g, (Block3Pos){ x + dx, y0 - 6, z - 3 }, (Block3Pos){ x + dx, y0 - 6, z - 1 }, BLOCK3_CELL(KIND_STONE, 0));
    }
}

/* A cave dug into the land at (x, z), going east and down, a lamp inside. Returns the lamp's cell. */
static Block3Pos add_cave(Block3Grid *g, Sint32 x, Sint32 z)
{
    const Sint32 y0 = top_at(g, x, z);
    Block3Pos lamp = { x, y0, z };
    for (Sint32 t = 0; t < 16; t++) {
        const Sint32 y = y0 - 1 - t / 2;
        block3_fill(g, (Block3Pos){ x + t, y, z - 1 }, (Block3Pos){ x + t, y + 2, z + 1 }, 0);
        if (t == 12) lamp = (Block3Pos){ x + t, y + 2, z + 1 };
    }
    block3_set(g, lamp.x, lamp.y, lamp.z, BLOCK3_CELL(KIND_LAMP, 0));
    return lamp;
}

/* Flowers and tufts on the grass, by the seed. */
static void add_plants(Block3Grid *g, Uint64 seed)
{
    for (Sint32 z = 0; z < LAB_SIDE * 16; z++) {
        for (Sint32 x = 0; x < LAB_SIDE * 16; x++) {
            const Sint32 y = top_at(g, x, z);
            if (block3_kind_of(block3_get(g, x, y, z)) != KIND_GRASS || block3_get(g, x, y + 1, z) != 0) continue;
            const float h = place_hash(seed, x, z, 2);
            if (h < 0.05f) block3_set(g, x, y + 1, z, BLOCK3_CELL(KIND_FLOWER, 0));
            else if (h < 0.16f) block3_set(g, x, y + 1, z, BLOCK3_CELL(KIND_TUFT, 0));
        }
    }
}

/* A lamp block on top of (x, z): its cell. */
static Block3Pos add_lamp(Block3Grid *g, Sint32 x, Sint32 z)
{
    const Block3Pos at = { x, top_at(g, x, z) + 1, z };
    block3_set(g, at.x, at.y, at.z, BLOCK3_CELL(KIND_LAMP, 0));
    return at;
}

static void lab_block_mesh_start(LabBlockMesh *s, Uint64 seed)
{
    if (!block3_kinds_check(KINDS, LAB_KIND_COUNT)) return;
    const Block3Config cfg = block3_config(LAB_Y_MIN, LAB_SECTIONS, LAB_COLUMNS, LAB_PAGES);
    Block3Grid *g = grid(s);
    if (!block3_init(g, sizeof s->store, &cfg)) return;
    for (Sint32 cz = 0; cz < LAB_SIDE; cz++) {
        for (Sint32 cx = 0; cx < LAB_SIDE; cx++) {
            block3_draft_begin(&g_draft, &cfg, cx, cz);
            block3_generate_layers(&LAYERS, seed, &g_draft);
            block3_column_load_draft(g, &g_draft, false);
        }
    }
    add_lake(g, 44, 42, 8, -3);
    add_glass(g, 36, 30);
    for (int i = 0; i < 7; i++) {
        const Sint32 x = 6 + (Sint32)(place_hash(seed, i, 0, 1) * 24.0f), z = 6 + (Sint32)(place_hash(seed, i, 1, 1) * 22.0f);
        add_tree(g, x, z, 4 + i % 3);
    }
    add_plants(g, seed);
    s->lamps[s->lamp_count++] = add_cave(g, 6, 52);
    s->lamps[s->lamp_count++] = add_lamp(g, 34, 40);
    add_tree(g, 49, 16, 5);   /* a lamp in the open with a tree and a pillar beside it: their shadows at night */
    const Sint32 base = top_at(g, 41, 13);
    block3_fill(g, (Block3Pos){ 41, base + 1, 13 }, (Block3Pos){ 41, base + 3, 13 }, BLOCK3_CELL(KIND_STONE, 0));
    s->lamps[s->lamp_count++] = add_lamp(g, 44, 14);
    s->cursor = (Block3Pos){ 30, 0, 26 };
    s->cursor.y = top_at(g, s->cursor.x, s->cursor.z);
}

/* MOVE steps the cursor a cell at a time (screen up is north at yaw 0). */
static void step_cursor(LabBlockMesh *s, const Input *in, float dt)
{
    s->step_wait = SDL_max(0.0f, s->step_wait - dt);
    if (s->step_wait > 0.0f || (SDL_fabsf(in->move_x) < 0.5f && SDL_fabsf(in->move_y) < 0.5f)) return;
    const float c = SDL_cosf(s->yaw), sn = SDL_sinf(s->yaw);
    const float right = in->move_x, ahead = -in->move_y;   /* MOVE_Y is -1 for W */
    const float dx = right * c - ahead * sn, dz = right * sn + ahead * c;
    const Sint32 sx = SDL_fabsf(dx) >= 0.5f ? (dx > 0 ? 1 : -1) : 0, sz = SDL_fabsf(dz) >= 0.5f ? (dz > 0 ? 1 : -1) : 0;
    s->cursor.x = SDL_clamp(s->cursor.x + sx, 0, LAB_SIDE * 16 - 1);
    s->cursor.z = SDL_clamp(s->cursor.z + sz, 0, LAB_SIDE * 16 - 1);
    s->step_wait = STEP_EVERY;
}

/* FIRE places the next kind on top of the cursor's cell; ALT digs that cell out. */
static void edit(LabBlockMesh *s, Block3Grid *g, const Input *in)
{
    if (input_pressed(in, ACTION_FIRE)) {
        const Uint32 kind = PLACE_KINDS[s->next_kind];
        const Block3Pos at = { s->cursor.x, s->cursor.y + 1, s->cursor.z };
        if (block3_set(g, at.x, at.y, at.z, BLOCK3_CELL(kind, 0))) {
            if (kind == KIND_LAMP) s->lamps[s->lamp_count++ % LAB_LAMPS] = at;
            s->placed++;
        } else {
            s->refused++;
        }
        s->next_kind = (s->next_kind + 1) % (int)SDL_arraysize(PLACE_KINDS);
    }
    if (input_pressed(in, ACTION_ALT) && s->cursor.y > BAND_LO + 1) {
        if (block3_set(g, s->cursor.x, s->cursor.y, s->cursor.z, 0)) s->dug++;
        else s->refused++;
    }
}

static void lab_block_mesh_update(LabBlockMesh *s, const LabTick *t)
{
    const Input *in = t->in;
    Block3Grid *g = grid(s);
    if (g->magic != BLOCK3_MAGIC) return;
    (void)block3_mark(g);   /* the clock moves each tick: what a tick changes is stamped after the frame drawn before it */
    s->prev_yaw = s->yaw;
    s->yaw += in->axis[AXIS_LOOK_X] * TURN_RATE * t->dt;
    const bool up = in->axis[AXIS_LOOK_Y] < -0.5f;   /* the up arrow */
    if (up && !s->look_up_held) s->mode = (s->mode + 1) % LAB_MODES;
    s->look_up_held = up;
    step_cursor(s, in, t->dt);
    s->cursor.y = top_at(g, s->cursor.x, s->cursor.z);
    edit(s, g, in);
    s->cursor.y = top_at(g, s->cursor.x, s->cursor.z);
}

/* ---- The draw side ---------------------------------------------------------------------------------- */

static Jobs        g_jobs;          /* the meshing jobs' queue (drawing state); zeroed: not made */
static bool        g_jobs_made;
static Depth3     *g_pass;          /* the labs' pass the meshes were made on (borrowed) */
static Block3Grid *g_ring;          /* PERDIA_BLOCK_RING's grid (owned; NULL: the patch is drawn) */
static int         g_ring_radius = -1;   /* its radius in columns; -1 not read yet, 0 none */
static bool        g_ring_logged;

/* lab_gpu_on_release: the meshes go before the pass, the jobs and the ring with them. */
static void release_world(void)
{
    if (g_pass != NULL) depth3_blocks_release(g_pass);
    g_pass = NULL;
    if (g_jobs_made) jobs_shutdown(&g_jobs);
    g_jobs_made = false;
    SDL_free(g_ring);
    g_ring = NULL;
    g_ring_radius = -1;
}

/* PERDIA_BLOCK_RING's ring: (2r + 1)^2 columns of plain land, 512 tall (y -256 .. 255), stone outside and below
 * (so its rim and floor show no faces). NULL (logged) when it cannot be made. */
static Block3Grid *make_ring(int r, Uint64 seed)
{
    const Uint32 side = (Uint32)(2 * r + 1), columns = side * side;
    Block3Config cfg = block3_config(-256, 32, columns, columns * 24u);
    cfg.below = cfg.unloaded = BLOCK3_CELL(KIND_STONE, 0);
    const size_t bytes = block3_bytes(&cfg);
    Block3Grid *g = SDL_malloc(bytes);
    if (g == NULL || !block3_init(g, bytes, &cfg)) {
        SDL_Log("lab block_mesh: a ring of radius %d could not be made", r);
        SDL_free(g);
        return NULL;
    }
    for (Sint32 cz = -r; cz <= r; cz++) {
        for (Sint32 cx = -r; cx <= r; cx++) {
            block3_draft_begin(&g_draft, &cfg, cx, cz);
            block3_generate_layers(&LAYERS, seed, &g_draft);
            if (block3_column_load_draft(g, &g_draft, false) != BLOCK3_LOADED) SDL_Log("lab block_mesh: a ring column was refused");
        }
    }
    return g;
}

/* The pass's sizes, the jobs, and (once) the ring: made the first time a frame with a GPU draws the lab. */
static void make_world(Depth3 *d)
{
    if (g_pass != d) {
        if (g_ring_radius < 0 || g_pass == NULL) {
            const char *ring = SDL_getenv("PERDIA_BLOCK_RING");
            g_ring_radius = ring != NULL ? SDL_clamp(SDL_atoi(ring), 0, 24) : 0;
        }
        g_pass = d;
        Depth3BlocksConfig c = depth3_blocks_config_default();
        if (g_ring_radius == 0) {   /* the patch: 128 sections at most */
            c.max_meshes = 256;
            c.pool_megabytes = 12;
            c.upload_kilobytes = 4096;
        } else {
            c.sections_a_frame = JOBS_MAX;
            c.pool_megabytes = g_ring_radius > 12 ? 128 : 48;
        }
        depth3_blocks_set_config(d, &c);
        const char *skip = SDL_getenv("PERDIA_BLOCK_SKIP");
        depth3_blocks_set_skip(d, skip != NULL ? (Uint32)SDL_atoi(skip) : 0u);
        (void)lab_gpu_on_release(release_world);
    }
    if (!g_jobs_made) {
        const int workers = SDL_clamp(SDL_GetNumLogicalCPUCores() - 1, 1, JOBS_WORKERS_MAX);
        g_jobs_made = jobs_init(&g_jobs, workers, "lab_block_mesh") || jobs_init(&g_jobs, 0, "lab_block_mesh");
    }
    if (g_ring_radius > 0 && g_ring == NULL) g_ring = make_ring(g_ring_radius, 1);
}

/* The four corners of face 'f' (-x +x -y +y -z +z) of the cell at (x, y, z) grown by 'grow', and its normal. */
static Vec3 face_corners(int f, float x, float y, float z, float grow, Vec3 p[4])
{
    static const float N[6][3] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
    const int axis = f / 2, u = (axis + 1) % 3, v = (axis + 2) % 3;
    const float lo[3] = { x - grow, y - grow, z - grow }, hi[3] = { x + 1 + grow, y + 1 + grow, z + 1 + grow };
    for (int k = 0; k < 4; k++) {
        float c[3];
        c[axis] = (f % 2) ? hi[axis] : lo[axis];
        c[u] = (k == 1 || k == 2) ? hi[u] : lo[u];
        c[v] = (k >= 2) ? hi[v] : lo[v];
        p[(f % 2) ? k : 3 - k] = vec3(c[0], c[1], c[2]);
    }
    return vec3(N[f][0], N[f][1], N[f][2]);
}

/* The sky, the sun (by day, or none at night), the light round and the shadows. */
static void light_scene(Depth3Scene *scene, bool night)
{
    scene->sky = DEPTH3_SKY_ATMOSPHERE;
    scene->sky_box = 600.0f;
    scene->fog_density = night ? 0.004f : 0.0025f;
    scene->fog_falloff = 0.01f;
    scene->shadow_range = 48.0f;
    scene->shadow_far_range = 220.0f;
    scene->shadow_depth = 300.0f;
    scene->sun_dir = vec3(0.45f, 0.72f, 0.38f);
    if (night) {
        scene->sun = (Color){ 0.05f, 0.06f, 0.11f, 1 };   /* the moon */
        scene->sun_dir = vec3(-0.3f, 0.8f, 0.5f);
        scene->ambient = (Color){ 0.015f, 0.018f, 0.03f, 1 };
        scene->sky_up = (Color){ 0.012f, 0.015f, 0.03f, 1 };
        scene->fog = (Color){ 0.01f, 0.012f, 0.02f, 1 };
        scene->sky_zenith = (Color){ 0.002f, 0.003f, 0.01f, 1 };
    } else {
        scene->sun = (Color){ 1.45f, 1.32f, 1.12f, 1 };
        scene->ambient = (Color){ 0.10f, 0.11f, 0.13f, 1 };
        scene->sky_up = (Color){ 0.14f, 0.17f, 0.24f, 1 };
        scene->fog = (Color){ 0.58f, 0.68f, 0.82f, 1 };
        scene->sky_zenith = (Color){ 0.20f, 0.36f, 0.70f, 1 };
    }
}

/* The camera: round the patch by the yaw, or a named view for pictures (PERDIA_VIEW: day, trees, lake, night,
 * wire), or over the ring's middle. */
static void place_camera(const LabBlockMesh *s, Depth3Scene *scene, float alpha)
{
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    if (g_ring != NULL) {
        const Vec3 at = vec3(SDL_sinf(yaw) * 60.0f, 4.0f, SDL_cosf(yaw) * 60.0f);
        depth3_look_at(scene, vec3(0.0f, 34.0f, 0.0f), at, vec3(0, 1, 0));
        return;
    }
    const Vec3 back = vec3(SDL_sinf(yaw) * SDL_cosf(CAM_PITCH), SDL_sinf(CAM_PITCH), -SDL_cosf(yaw) * SDL_cosf(CAM_PITCH));
    depth3_look_at(scene, vec3_add(LOOK_AT, vec3_scale(back, CAM_DIST)), LOOK_AT, vec3(0, 1, 0));
    if (snap_view_is("day")) depth3_look_at(scene, vec3(-8.0f, 30.0f, -10.0f), vec3(30.0f, 0.0f, 32.0f), vec3(0, 1, 0));
    if (snap_view_is("wire")) depth3_look_at(scene, vec3(46.0f, 20.0f, 14.0f), vec3(36.0f, 1.0f, 30.0f), vec3(0, 1, 0));
    if (snap_view_is("trees")) depth3_look_at(scene, vec3(2.0f, 7.0f, 2.5f), vec3(16.0f, 9.0f, 14.0f), vec3(0, 1, 0));
    if (snap_view_is("lake")) depth3_look_at(scene, vec3(34.0f, 9.0f, 20.0f), vec3(42.0f, 1.0f, 40.0f), vec3(0, 1, 0));
    if (snap_view_is("night")) {   /* the lamp among the trees, from beside it */
        const Vec3 lamp = vec3((float)s->lamps[2].x + 0.5f, (float)s->lamps[2].y + 0.5f, (float)s->lamps[2].z + 0.5f);
        depth3_look_at(scene, vec3_add(lamp, vec3(-7.0f, 5.5f, -9.0f)), vec3_add(lamp, vec3(1.0f, -1.5f, 2.0f)), vec3(0, 1, 0));
    }
}

/* The lamp blocks still standing, each with a lamp that casts. */
static void add_lamps(const LabBlockMesh *s, Depth3 *d, const Block3Grid *g)
{
    for (int i = 0; i < SDL_min(s->lamp_count, LAB_LAMPS); i++) {
        const Block3Pos at = s->lamps[i];
        if (block3_kind_of(block3_get(g, at.x, at.y, at.z)) != KIND_LAMP) continue;
        Depth3Lamp lamp = { .light = { vec3((float)at.x + 0.5f, (float)at.y + 0.5f, (float)at.z + 0.5f), LAMP_REACH, LAMP_LIGHT } };
        lamp.shadow = true;
        depth3_add_light(d, &lamp);
    }
}

/* The ring's counts, logged once when every section of it is meshed (the budget's numbers to read). */
static void log_ring(const Depth3BlocksStats *st)
{
    if (g_ring == NULL || g_ring_logged || st->meshes == 0 || st->pending > 0) return;
    g_ring_logged = true;
    const Uint32 quads = st->quads[0] + st->quads[1] + st->quads[2];
    SDL_Log("lab block_mesh: ring %d: %u sections meshed, quads %u (opaque %u, cutout %u, clear %u) for %u faces; "
            "vertices %u (%.1f MB), unmerged %u (%.1f MB); pool %.1f of %.1f MB; GPU %.1f MB; drawn %u main, %u shadow, %u lamp, "
            "%u clear; %u draw calls",
            g_ring_radius, (unsigned)st->meshes, (unsigned)quads, (unsigned)st->quads[0], (unsigned)st->quads[1],
            (unsigned)st->quads[2], (unsigned)st->faces, (unsigned)(quads * 4u), (double)quads * 32.0 / 1048576.0,
            (unsigned)(st->faces * 4u), (double)st->faces * 32.0 / 1048576.0, (double)st->pool_bytes / 1048576.0,
            (double)st->pool_capacity / 1048576.0, (double)st->gpu_bytes / 1048576.0, (unsigned)st->draws[0],
            (unsigned)st->draws[1], (unsigned)st->draws[2], (unsigned)st->draws[3], (unsigned)st->draw_calls);
}

static void draw_world(const LabBlockMesh *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    make_world(d);
    if (!depth3_begin(d, r)) return;
    const bool night = snap_view_is("night");
    const bool picture = snap_view_is("day") || snap_view_is("trees") || snap_view_is("lake") || night;
    const int mode = snap_view_is("wire") ? 1 : picture ? 0 : s->mode;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    light_scene(&scene, night);
    place_camera(s, &scene, alpha);
    scene.time = time;
    depth3_blocks_set_wire(d, mode == 1 || mode == 2);
    depth3_blocks_set_mesh_flags(d, mode == 2 ? BLOCK3_MESH_NO_MERGE : mode == 3 ? BLOCK3_MESH_NO_SHADE : 0u);
    const Block3Grid *g = g_ring != NULL ? g_ring : cgrid(s);
    depth3_blocks_draw(d, g, KINDS, LAB_KIND_COUNT, scene.eye, g_jobs_made ? &g_jobs : NULL);
    if (g_ring == NULL) {
        add_lamps(s, d, g);
        for (int f = 0; f < 6; f++) {   /* the cursor: a glowing shell round the top cell */
            Vec3 p[4];
            const Vec3 n = face_corners(f, (float)s->cursor.x, (float)s->cursor.y, (float)s->cursor.z, 0.04f, p);
            depth3_set_see_through(d, 0.6f);
            depth3_polygon(d, p, 4, n, CURSOR_COLOR, 1.5f, DEPTH3_PATTERN_PLAIN);
        }
        depth3_set_see_through(d, 0.0f);
    }
    depth3_end(d, r, &scene);
    const Depth3BlocksStats st = depth3_blocks_stats(d);
    log_ring(&st);
}

static void draw_hud(const LabBlockMesh *s, Renderer *r, const Depth3BlocksStats *st, bool gpu)
{
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.4f, (Color){ 0, 0, 0, 0.55f });
    char line[240];
    const Uint32 quads = st->quads[0] + st->quads[1] + st->quads[2];
    if (gpu) {
        SDL_snprintf(line, sizeof line, "SECTIONS %u  QUADS %u (OPAQUE %u CUTOUT %u CLEAR %u) FOR %u FACES  VERTICES %u  %.2f MB  POOL %.1f/%.0f MB  DRAW CALLS %u",
                     (unsigned)st->meshes, (unsigned)quads, (unsigned)st->quads[0], (unsigned)st->quads[1], (unsigned)st->quads[2],
                     (unsigned)st->faces, (unsigned)(quads * 4u), (double)quads * 32.0 / 1048576.0, (double)st->pool_bytes / 1048576.0,
                     (double)st->pool_capacity / 1048576.0, (unsigned)st->draw_calls);
    } else {
        SDL_snprintf(line, sizeof line, "NO GPU: NOTHING IS MESHED OR DRAWN (THE TESTS)");
    }
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    SDL_snprintf(line, sizeof line, "WAITING %u  MESHED LAST FRAME %u IN %.2f MS  REFUSED %u  DRAWN: %u MAIN %u SHADOW %u LAMP %u CLEAR  EDITS %d DUG %d",
                 (unsigned)st->pending, (unsigned)st->meshed, st->mesh_ms, (unsigned)st->refused, (unsigned)st->draws[0],
                 (unsigned)st->draws[1], (unsigned)st->draws[2], (unsigned)st->draws[3], s->placed, s->dug);
    lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    SDL_snprintf(line, sizeof line, "%s  MOVE: CURSOR (%d %d %d)  FIRE: PLACE %s  ALT: DIG  LOOK UP: NEXT MODE  LOOK SIDEWAYS: TURN",
                 MODE_NAMES[s->mode], (int)s->cursor.x, (int)s->cursor.y, (int)s->cursor.z, KINDS[PLACE_KINDS[s->next_kind]].name);
    for (char *c = line; *c != '\0'; c++) *c = (char)SDL_toupper((unsigned char)*c);
    lab_text(r, line, vec2(HUD_X, HUD_Y + 2.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_block_mesh_draw(const LabBlockMesh *s, Renderer *r, float alpha, float time)
{
    if (cgrid(s)->magic != BLOCK3_MAGIC) return;
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    const Depth3BlocksStats st = depth3_blocks_stats(d);
    draw_hud(s, r, &st, d != NULL);
}

static void lab_block_mesh_bot(const LabBlockMesh *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 leg = (tick / 80) % 4;   /* a square walk: east, north, west, south */
    in->axis[AXIS_MOVE_X] = leg == 0 ? 1.0f : leg == 2 ? -1.0f : 0.0f;
    in->axis[AXIS_MOVE_Y] = leg == 1 ? -1.0f : leg == 3 ? 1.0f : 0.0f;
    in->axis[AXIS_LOOK_X] = 0.1f;
    in->axis[AXIS_LOOK_Y] = (tick % 300) == 150 ? -1.0f : 0.0f;   /* a mode now and then */
    in->down[ACTION_FIRE] = (tick % 45) == 5;
    in->down[ACTION_ALT] = (tick % 45) == 25 || (tick % 45) == 30;
}

/* ---- The lab's own checks (labs.lit runs them) --------------------------------------------------------- */

/* Every section of the patch through the mesher, merged and not: the same unit faces each way; and the totals
 * by run into 'runs'. */
static void check_meshes(const Block3Grid *g, Uint32 runs[BLOCK3_MESH_OUTPUTS])
{
    static Block3Cell pad[BLOCK3_PADDED_CELLS];
    static Block3MeshVertex out[BLOCK3_MESH_MAX_VERTICES];
    static Block3MeshScratch scratch;
    for (Sint32 cz = 0; cz < LAB_SIDE; cz++) {
        for (Sint32 cx = 0; cx < LAB_SIDE; cx++) {
            const Block3Near near = block3_near(g, cx, cz);
            for (Uint32 sy = 0; sy < LAB_SECTIONS; sy++) {
                block3_near_padded(g, &near, sy, pad);
                Block3MeshInput in = { .cells = pad, .kinds = KINDS, .kind_count = LAB_KIND_COUNT };
                const Block3MeshCounts merged = block3_mesh_section(&in, out, &scratch);
                in.flags = BLOCK3_MESH_NO_MERGE;
                const Block3MeshCounts each = block3_mesh_section(&in, out, &scratch);
                for (int r = 0; r < BLOCK3_MESH_OUTPUTS; r++) {
                    CHECK(merged.faces[r] == each.faces[r] && each.quads[r] == each.faces[r] && merged.quads[r] <= each.quads[r]);
                    runs[r] += merged.quads[r];
                }
            }
        }
    }
}

static void lab_block_mesh_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("block_mesh"), 1, LAB_TEST_TICKS);
    LabBlockMesh *s = LAB_AS(LabBlockMesh, &run.state);
    const Block3Grid *g = cgrid(s);
    REQUIRE(g->magic == BLOCK3_MAGIC);
    CHECK(g->columns_live == LAB_COLUMNS && g->refused_cells == 0 && g->refused_columns == 0);
    CHECK(s->placed > 0 && s->dug > 0 && s->refused == 0 && s->mode != 0);
    Uint32 runs[BLOCK3_MESH_OUTPUTS] = { 0, 0, 0 };
    check_meshes(g, runs);
    CHECK(runs[BLOCK3_MESH_OPAQUE] > 0 && runs[BLOCK3_MESH_CUTOUT] > 0 && runs[BLOCK3_MESH_CLEAR] > 0);   /* land, leaves, water */
    CHECK(block3_kind_of(block3_get(g, s->lamps[0].x, s->lamps[0].y, s->lamps[0].z)) == KIND_LAMP);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(block_mesh, LabBlockMesh, "BLOCK MESHES", "A BLOCK WORLD IN THE LIT PASS: MERGED FACES, CORNER SHADING, CUTOUT, WATER",
           "lit", lab_block_mesh_check);
