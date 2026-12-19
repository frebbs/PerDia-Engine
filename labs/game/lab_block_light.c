/* =============================================================================
 * game/lab_block_light.c: the BLOCK LIGHT lab: light in a block grid
 * (physics/blocklight3d.h)
 *
 * What it shows: a patch of a block world, 3 x 3 columns (48 x 48 m) and 64
 * cells tall (-32 .. 31), made by its own generator: hills of grass, a cave
 * tunnel under them whose mouth opens to the sky at the west end, a stone
 * ledge hanging over the grass, a tree, a pond, and a lamp deep in the cave.
 * The patch is CUT through at z = 24 and drawn only on the near side, so the
 * cave, the ledge, the tree and the pond are seen in section. Each face is
 * drawn as bright as the light of the cell it looks into (its colour times
 * that light, with no other lighting at all), so what is seen IS the grid's
 * light: the sky's falling off into the cave's mouth and under the ledge,
 * through the leaves and the water, the lamps' diamonds in the dark.
 *
 * The cursor is a cell of the cut: MOVE walks it (left, right, up, down),
 * FIRE puts a lamp in an empty cell (on a lamp: stone), ALT digs the cell
 * out. LOOK UP shows both lights, the sky's alone, the blocks' alone; LOOK
 * DOWN turns the daylight dial (the sky's light times 1, 0.5, 0.15, 0: the
 * block light does not change with the hour). LOOK LEFT and RIGHT turn the
 * camera a little. The light is mended with a tiny budget (50 cell steps a
 * tick; a game's default is 65536) so a mend can be watched spreading; the readout shows the queues,
 * the cells lit and darkened and the time of the last tick, the light at the
 * cursor and whether its column is READY (blocklight3_ready: only the middle
 * column can be, the others have neighbours that are not loaded).
 *
 * The grid's and the light's blocks live in the state (about 250 KB, inside
 * the labs' arena), so the state is still plain data: copied, compared,
 * replayed. The light's work (its scratch) is a static beside it: not
 * state, as the header says.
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
#include "core/snap.h"   /* snap_view_is: named cameras and modes for pictures */
#include "physics/block3d.h"
#include "physics/block3d_gen.h"
#include "physics/block3d_kinds.h"
#include "physics/blocklight3d.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "game/labs_gpu.h"

/* The grid's shape, the light's pools. */
enum {
    LAB_SIDE = 3,
    LAB_COLUMNS = LAB_SIDE * LAB_SIDE,
    LAB_SECTIONS = 4,          /* 64 cells tall */
    LAB_Y_MIN = -32,
    LAB_PAGES = 128,           /* the grid's: 64 KB of cells */
    LAB_LIGHT_PAGES = 30,      /* the light's: 120 KB; the patch keeps about 20 */
    LAB_QUEUE = BLOCKLIGHT3_MIN_QUEUE,
    LAB_BUDGET = 50,           /* cell steps a tick: tiny, so a mend is seen spreading */
    CUT_Z = 24,                /* the patch is drawn on this side of z = 24 and cut there */
};

enum { KIND_AIR, KIND_STONE, KIND_DIRT, KIND_GRASS, KIND_WATER, KIND_LEAVES, KIND_LOG, KIND_LAMP, LAB_KIND_COUNT };

#define LAB_GRID_BYTES BLOCK3_BYTES(LAB_COLUMNS, LAB_SECTIONS, LAB_PAGES)
#define LAB_LIGHT_BYTES BLOCKLIGHT3_BYTES(LAB_COLUMNS, LAB_SECTIONS, LAB_KIND_COUNT, LAB_LIGHT_PAGES, LAB_QUEUE)

typedef struct LabBlockLight {
    Uint64    store[(LAB_GRID_BYTES + 7) / 8];          /* the grid's block (Uint64s: aligned to 8 bytes) */
    Uint64    light_store[(LAB_LIGHT_BYTES + 7) / 8];   /* the light's block */
    Block3Pos cursor;            /* a cell of the cut (z = CUT_Z) */
    int       show;              /* 0 both lights, 1 the sky's alone, 2 the blocks' alone */
    int       day;               /* which of DAYLIGHTS */
    float     yaw, prev_yaw;     /* the camera's turn, radians */
    float     step_wait;         /* seconds until the cursor may step again */
    int       placed, dug, refused;
} LabBlockLight;

static void lab_block_light_start(LabBlockLight *s, Uint64 seed);
static void lab_block_light_update(LabBlockLight *s, const LabTick *t);
static void lab_block_light_draw(const LabBlockLight *s, Renderer *r, float alpha, float time);
static void lab_block_light_bot(const LabBlockLight *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians. */
static const float  STEP_EVERY = 0.05f;
static const float  TURN_RATE  = 0.8f;
static const float  TURN_MAX   = 0.9f;
static const float  CAM_PITCH  = 0.30f;
static const float  CAM_DIST   = 50.0f;
static const Vec3   LOOK_AT    = { 24.0f, -5.0f, 22.0f };
static const float  DAYLIGHTS[4] = { 1.0f, 0.5f, 0.15f, 0.0f };
static const float  SECTION_LIGHT = 0.28f;   /* how bright a face cut through (or at the patch's edge) is drawn */
static const float  HUD_X = 40.0f, HUD_Y = 915.0f, HUD_SIZE = 17.0f, HUD_STEP = 32.0f;

static const Block3Kind KINDS[LAB_KIND_COUNT] = {
    [KIND_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [KIND_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.55f, 0.55f, 0.58f, 1.0f } } },
    [KIND_DIRT] = { .name = "dirt", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.55f, 0.38f, 0.24f, 1.0f } } },
    [KIND_GRASS] = { .name = "grass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.36f, 0.70f, 0.28f, 1.0f } } },
    [KIND_WATER] = { .name = "water", .flags = BLOCK3_LIQUID | BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2,
                     .look = { .colour = { 0.20f, 0.42f, 0.85f, 1.0f } } },
    [KIND_LEAVES] = { .name = "leaves", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_CUTOUT, .dims = 1,
                      .look = { .colour = { 0.22f, 0.55f, 0.20f, 1.0f } } },
    [KIND_LOG] = { .name = "log", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                   .look = { .colour = { 0.45f, 0.32f, 0.20f, 1.0f } } },
    [KIND_LAMP] = { .name = "lamp", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .light = 15, .dims = 15,
                    .look = { .colour = { 1.0f, 0.85f, 0.5f, 1.0f }, .glow = 2.5f } },
};

/* The hills: a few metres round y = 5. */
static const Block3Layers HILLS = {
    .top = KIND_GRASS, .under = KIND_DIRT, .deep = KIND_STONE, .ground_y = 5, .under_depth = 3, .hills = 2.0f, .hill_size = 30.0f,
};

static const Color CURSOR_COLOR = { 0.4f, 1.0f, 0.9f, 1.0f };
static const Color HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM = { 0.55f, 0.7f, 0.85f, 1.0f };

static Block3Draft g_draft;   /* 512 KB of scratch for generating, used only inside start */
static _Alignas(8) Uint8 g_scratch[BLOCKLIGHT3_SCRATCH_BYTES(LAB_SECTIONS)];
static BlockLight3Work g_work;    /* the light's work: not state (see the file's head) */
static double g_tick_us;          /* the last tick's light, in microseconds: a readout, not state */

static Block3Grid *grid(LabBlockLight *s) { return (Block3Grid *)(void *)s->store; }
static const Block3Grid *cgrid(const LabBlockLight *s) { return (const Block3Grid *)(const void *)s->store; }
static BlockLight3 *light(LabBlockLight *s) { return (BlockLight3 *)(void *)s->light_store; }
static const BlockLight3 *clight(const LabBlockLight *s) { return (const BlockLight3 *)(const void *)s->light_store; }

/* ---- The patch ------------------------------------------------------------------------- */

/* The cave: a tunnel under the hills, z 19 .. 29, its floor at y = -14, and
 * its mouth climbing west to the surface. */
static bool in_cave(Sint32 x, Sint32 y, Sint32 z)
{
    if (z >= 19 && z <= 29 && x >= 10 && x <= 42 && y >= -14 && y <= -8) return true;
    if (z >= 21 && z <= 27 && x >= 1 && x < 10) {
        const Sint32 floor = -14 + (10 - x) * 2;
        return y >= floor && y <= floor + 5;
    }
    return false;
}

/* The cell at (x, y, z) of the patch: a pure function of its place. */
static Block3Cell patch_cell(Uint64 seed, Sint32 x, Sint32 y, Sint32 z)
{
    const Sint32 top = block3_layers_top(&HILLS, seed, x, z), tree_top = block3_layers_top(&HILLS, seed, 28, 24);
    const bool pond = x >= 35 && x <= 44 && z >= 17 && z <= 31;
    const Sint32 ground = pond ? -2 : top;
    if (in_cave(x, y, z)) return (x == 38 && y == -14 && z == 24) ? KIND_LAMP : KIND_AIR;
    if (z >= 17 && z <= 31 && x >= 13 && x <= 14 && y <= 11) return KIND_STONE;               /* the ledge's pillar */
    if (z >= 17 && z <= 31 && x >= 13 && x <= 21 && y >= 10 && y <= 11) return KIND_STONE;   /* the ledge */
    if (x == 28 && z == 24 && y > tree_top && y <= tree_top + 5) return KIND_LOG;
    const int dx = x - 28, dy = y - (tree_top + 6), dz = z - 24;
    if (SDL_abs(dx) + SDL_abs(dy) + SDL_abs(dz) <= 3 && y > tree_top + 2) return KIND_LEAVES;
    if (y > ground) return (pond && y <= 2) ? KIND_WATER : KIND_AIR;
    if (y == ground) return pond ? KIND_DIRT : KIND_GRASS;
    return y >= ground - 3 ? KIND_DIRT : KIND_STONE;
}

static void lab_block_light_start(LabBlockLight *s, Uint64 seed)
{
    (void)seed;   /* the patch is the same every run: the pictures compare */
    if (!block3_kinds_check(KINDS, LAB_KIND_COUNT)) return;
    const Block3Config cfg = block3_config(LAB_Y_MIN, LAB_SECTIONS, LAB_COLUMNS, LAB_PAGES);
    if (!block3_init(grid(s), sizeof s->store, &cfg)) return;
    const BlockLight3Config lcfg = blocklight3_config(cgrid(s), LAB_KIND_COUNT, LAB_LIGHT_PAGES, LAB_QUEUE);
    if (!blocklight3_init(light(s), sizeof s->light_store, &lcfg, KINDS)) return;
    light(s)->cfg.budget = LAB_BUDGET;
    blocklight3_work_finish(&g_work, grid(s));
    if (!blocklight3_work_init(&g_work, NULL, g_scratch, sizeof g_scratch, LAB_SECTIONS)) return;
    for (Sint32 cz = 0; cz < LAB_SIDE; cz++) {
        for (Sint32 cx = 0; cx < LAB_SIDE; cx++) {
            block3_draft_begin(&g_draft, &cfg, cx, cz);
            for (Sint32 y = LAB_Y_MIN; y < LAB_Y_MIN + LAB_SECTIONS * 16; y++) {
                for (Uint32 z = 0; z < 16; z++) {
                    for (Uint32 x = 0; x < 16; x++) block3_draft_set(&g_draft, x, y, z, patch_cell(1, cx * 16 + (Sint32)x, y, cz * 16 + (Sint32)z));
                }
            }
            block3_column_load_draft(grid(s), &g_draft, false);
            blocklight3_column_loaded(light(s), &g_work, grid(s), cx, cz);
        }
    }
    blocklight3_settle(light(s), &g_work, grid(s), 100000);
    s->cursor = (Block3Pos){ 20, -14, CUT_Z };
}

/* MOVE steps the cursor about the cut. */
static void step_cursor(LabBlockLight *s, const Input *in, float dt)
{
    s->step_wait = SDL_max(0.0f, s->step_wait - dt);
    if (s->step_wait > 0.0f || (SDL_fabsf(in->move_x) < 0.5f && SDL_fabsf(in->move_y) < 0.5f)) return;
    const Sint32 sx = in->move_x > 0.5f ? 1 : in->move_x < -0.5f ? -1 : 0, sy = in->move_y < -0.5f ? 1 : in->move_y > 0.5f ? -1 : 0;
    s->cursor.x = SDL_clamp(s->cursor.x + sx, 0, LAB_SIDE * 16 - 1);
    s->cursor.y = SDL_clamp(s->cursor.y + sy, LAB_Y_MIN + 1, LAB_Y_MIN + LAB_SECTIONS * 16 - 1);
    s->step_wait = STEP_EVERY;
}

static void lab_block_light_update(LabBlockLight *s, const LabTick *t)
{
    const Input *in = t->in;
    Block3Grid *g = grid(s);
    BlockLight3 *L = light(s);
    if (g->magic != BLOCK3_MAGIC || L->magic != BLOCKLIGHT3_MAGIC) return;
    s->prev_yaw = s->yaw;
    s->yaw = SDL_clamp(s->yaw + in->axis[AXIS_LOOK_X] * TURN_RATE * t->dt, -TURN_MAX, TURN_MAX);
    if (input_pressed(in, ACTION_LOOK_UP)) s->show = (s->show + 1) % 3;
    if (input_pressed(in, ACTION_LOOK_DOWN)) s->day = (s->day + 1) % 4;
    step_cursor(s, in, t->dt);
    const Block3Pos c = s->cursor;
    const Uint32 kind = block3_kind_of(block3_get(g, c.x, c.y, c.z));
    if (input_pressed(in, ACTION_FIRE) && (kind == KIND_AIR || kind == KIND_LAMP)) {
        const Block3Cell put = BLOCK3_CELL(kind == KIND_AIR ? KIND_LAMP : KIND_STONE, 0);
        if (blocklight3_set(L, &g_work, g, c.x, c.y, c.z, put)) s->placed++;
        else s->refused++;
    }
    if (input_pressed(in, ACTION_ALT) && kind != KIND_AIR) {
        if (blocklight3_set(L, &g_work, g, c.x, c.y, c.z, BLOCK3_CELL(KIND_AIR, 0))) s->dug++;
        else s->refused++;
    }
    const Uint64 t0 = SDL_GetPerformanceCounter();
    blocklight3_tick(L, &g_work, g);
    g_tick_us = (double)(SDL_GetPerformanceCounter() - t0) * 1e6 / (double)SDL_GetPerformanceFrequency();
}

/* ---- The draw side ------------------------------------------------------------------- */

/* What the pictures and the readout show: the mode and the daylight (a
 * named view, PERDIA_VIEW, may choose them for a picture). */
typedef struct Shown {
    int   show;
    float daylight;
} Shown;

static Shown shown(const LabBlockLight *s)
{
    Shown v = { s->show, DAYLIGHTS[s->day] };
    if (snap_view_is("day") || snap_view_is("mend")) v = (Shown){ 0, 1.0f };
    if (snap_view_is("sky")) v = (Shown){ 1, 1.0f };
    if (snap_view_is("night")) v = (Shown){ 2, 0.0f };
    return v;
}

/* How bright a light byte is drawn, 0 .. 1. */
static float brightness(Uint8 b, Shown v)
{
    const float sky = (float)blocklight3_sky_of(b) / 15.0f * v.daylight, blk = (float)blocklight3_block_of(b) / 15.0f;
    const float f = v.show == 1 ? sky : v.show == 2 ? blk : SDL_max(sky, blk);
    return 0.02f + 0.98f * SDL_powf(f, 1.6f);
}

/* The four corners of face 'f' (-x +x -y +y -z +z) of the cell at (x, y, z), and its normal. */
static Vec3 face_corners(int f, float x, float y, float z, float grow, Vec3 p[4])
{
    static const float N[6][3] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
    const int axis = f / 2, u = (axis + 1) % 3, w = (axis + 2) % 3;
    const float lo[3] = { x - grow, y - grow, z - grow }, hi[3] = { x + 1 + grow, y + 1 + grow, z + 1 + grow };
    for (int k = 0; k < 4; k++) {
        float c[3];
        c[axis] = (f % 2) ? hi[axis] : lo[axis];
        c[u] = (k == 1 || k == 2) ? hi[u] : lo[u];
        c[w] = (k >= 2) ? hi[w] : lo[w];
        p[(f % 2) ? k : 3 - k] = vec3(c[0], c[1], c[2]);
    }
    return vec3(N[f][0], N[f][1], N[f][2]);
}

static const int STEP[6][3] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };

/* Whether a face of a cell of kind k toward cell n shows, and whether it is
 * a CUT face (toward the far side of the cut, or out of the patch). */
static bool face_shows(Uint32 k, Uint32 nk, bool cut)
{
    if (cut) return true;
    if (k == KIND_WATER || k == KIND_LEAVES) return nk == KIND_AIR;   /* a lit volume: its skin toward air */
    return block3_sight(KINDS, LAB_KIND_COUNT, (Block3Cell)nk) != BLOCK3_SIGHT_OPAQUE;
}

/* One section of one column: every face that shows, as bright as its light. */
static void draw_section(Depth3 *d, const LabBlockLight *s, const Block3Near *near, Uint32 sy, Shown v)
{
    static Block3Cell pad[BLOCK3_PADDED_CELLS];   /* static: draw runs on one thread */
    static Uint8 lit[BLOCK3_PADDED_CELLS];
    block3_near_padded(cgrid(s), near, sy, pad);
    blocklight3_near_padded(clight(s), near, sy, lit);
    const float y0 = (float)(LAB_Y_MIN + (Sint32)sy * 16);
    for (int y = 0; y < 16; y++) {
        for (int z = 0; z < 16; z++) {
            const Sint32 wz = near->cz * 16 + z;
            if (wz > CUT_Z) break;
            for (int x = 0; x < 16; x++) {
                const int at = ((y + 1) * 18 + (z + 1)) * 18 + (x + 1);
                const Uint32 k = block3_kind_of(pad[at]);
                if (k == KIND_AIR) continue;
                const Sint32 wx = near->cx * 16 + x;
                const Block3Kind *kind = block3_kind(KINDS, LAB_KIND_COUNT, pad[at]);
                for (int f = 0; f < 6; f++) {
                    const int n = ((y + 1 + STEP[f][1]) * 18 + (z + 1 + STEP[f][2])) * 18 + (x + 1 + STEP[f][0]);
                    const Sint32 nx = wx + STEP[f][0], nz = wz + STEP[f][2];
                    const bool cut = nz > CUT_Z || nx < 0 || nx >= LAB_SIDE * 16 || nz < 0;
                    if (!face_shows(k, block3_kind_of(pad[n]), cut)) continue;
                    const bool own = k == KIND_WATER || k == KIND_LEAVES;   /* lit volumes take their own light */
                    float b = cut && !own ? SECTION_LIGHT : brightness(own ? lit[at] : lit[n], v);
                    if (k == KIND_LAMP) b = kind->look.glow;
                    Vec3 p[4];
                    const Vec3 nrm = face_corners(f, (float)wx, y0 + (float)y, (float)wz, 0.0f, p);
                    depth3_polygon(d, p, 4, nrm, kind->look.colour, b, DEPTH3_PATTERN_PLAIN);
                }
            }
        }
    }
}

static void draw_world(const LabBlockLight *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    const Shown v = shown(s);
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.sun = scene.ambient = scene.sky_up = (Color){ 0, 0, 0, 1 };   /* no light but the grid's */
    scene.fog = (Color){ 0.30f * v.daylight + 0.01f, 0.45f * v.daylight + 0.01f, 0.70f * v.daylight + 0.03f, 1.0f };
    scene.fog_density = 0.0f;
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    const Vec3 back = vec3(SDL_sinf(yaw) * SDL_cosf(CAM_PITCH), SDL_sinf(CAM_PITCH), SDL_cosf(yaw) * SDL_cosf(CAM_PITCH));
    depth3_look_at(&scene, vec3_add(LOOK_AT, vec3_scale(back, CAM_DIST)), LOOK_AT, vec3(0, 1, 0));
    if (snap_view_is("mend") || snap_view_is("night")) depth3_look_at(&scene, vec3(25.0f, -2.0f, 52.0f), vec3(25.0f, -9.0f, 22.0f), vec3(0, 1, 0));
    scene.time = time;
    for (Sint32 cz = 0; cz <= CUT_Z / 16; cz++) {
        for (Sint32 cx = 0; cx < LAB_SIDE; cx++) {
            const Block3Near near = block3_near(cgrid(s), cx, cz);
            for (Uint32 sy = 0; sy < LAB_SECTIONS; sy++) draw_section(d, s, &near, sy, v);
        }
    }
    depth3_set_see_through(d, 0.55f);
    for (int f = 0; f < 6; f++) {   /* the cursor: a glowing shell round its cell, half see-through */
        Vec3 p[4];
        const Vec3 n = face_corners(f, (float)s->cursor.x, (float)s->cursor.y, (float)s->cursor.z, 0.05f, p);
        depth3_polygon(d, p, 4, n, CURSOR_COLOR, 1.2f, DEPTH3_PATTERN_PLAIN);
    }
    depth3_set_see_through(d, 0.0f);
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabBlockLight *s, Renderer *r)
{
    const BlockLight3 *L = clight(s);
    const Block3Grid *g = cgrid(s);
    if (L->magic != BLOCKLIGHT3_MAGIC) return;
    static const char *const SHOWN[3] = { "BOTH", "SKY ALONE", "BLOCK ALONE" };
    const Shown v = shown(s);
    const Block3Pos c = s->cursor;
    const BlockLight3Value at = blocklight3_get(L, g, c.x, c.y, c.z);
    const float seen = blocklight3_seen(blocklight3_level(L, g, c.x, c.y, c.z), v.daylight);
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.4f, (Color){ 0, 0, 0, 0.55f });
    char line[240];
    SDL_snprintf(line, sizeof line, "SHOWN: %s  DAYLIGHT %.2f  CURSOR (%d %d %d): SKY %u BLOCK %u SEEN %.2f  COLUMN %s",
                 SHOWN[v.show], (double)v.daylight, (int)c.x, (int)c.y, (int)c.z, (unsigned)at.sky, (unsigned)at.block, (double)seen,
                 blocklight3_ready(L, g, block3_floor16(c.x), block3_floor16(c.z)) ? "READY" : "NOT READY");
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    const BlockLight3Usage u = blocklight3_usage(L);
    SDL_snprintf(line, sizeof line, "QUEUES: ADD %u REMOVE %u (PEAKS %u %u)  TICK: %u STEPS %u LIT %u DARKENED %.0f US  PAGES %u/%u  OVERFLOWS %u",
                 (unsigned)L->raise_count, (unsigned)L->drop_count, (unsigned)L->raise_peak, (unsigned)L->drop_peak, (unsigned)L->last_steps,
                 (unsigned)L->last_raised, (unsigned)L->last_dropped, g_tick_us, (unsigned)u.pages, (unsigned)L->cfg.pages, (unsigned)L->overflows);
    lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    lab_text(r, "MOVE: CURSOR  FIRE: LAMP (ON A LAMP: STONE)  ALT: DIG  UP: LIGHT SHOWN  DOWN: DAYLIGHT  LEFT, RIGHT: TURN",
                   vec2(HUD_X, HUD_Y + 2.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_block_light_draw(const LabBlockLight *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL && cgrid(s)->magic == BLOCK3_MAGIC && clight(s)->magic == BLOCKLIGHT3_MAGIC) draw_world(s, d, r, alpha, time);
    draw_hud(s, r);
}

/* ---- The bot: lamps in the cave, a shaft dug down into it and closed again ------------- */

typedef struct BotStep {
    Sint32 x, y;       /* the cursor's target in the cut (y below 100: a height; 100 + k: k cells under the surface) */
    int    action;     /* 0 none, 1 FIRE, 2 ALT */
    int    ticks;      /* how long the step lasts; the action is pressed 5 ticks before its end */
} BotStep;

static const BotStep BOT[] = {
    { 20, -14, 1, 70 },  { 31, -13, 1, 60 },                          /* two lamps in the cave */
    { 34, 100, 2, 100 }, { 34, 101, 2, 16 }, { 34, 102, 2, 16 }, { 34, 103, 2, 16 }, { 34, 104, 2, 16 },
    { 34, 105, 2, 16 },  { 34, 106, 2, 16 }, { 34, 107, 2, 16 }, { 34, 108, 2, 16 }, { 34, 109, 2, 16 },
    { 34, 110, 2, 16 },  { 34, 111, 2, 16 }, { 34, 112, 2, 16 }, { 34, 113, 2, 16 }, { 34, 114, 2, 40 },   /* a shaft down into the cave */
    { 34, 100, 1, 60 },  { 34, 100, 1, 16 },                          /* closed again: a lamp, then stone */
    { 20, -14, 2, 90 },                                               /* a lamp taken away */
};

static void lab_block_light_bot(const LabBlockLight *s, Input *in, Uint64 tick)
{
    Uint64 start = 0;
    size_t i = 0;
    while (i < SDL_arraysize(BOT) && tick >= start + (Uint64)BOT[i].ticks) start += (Uint64)BOT[i++].ticks;
    in->axis[AXIS_LOOK_X] = SDL_sinf((float)tick * 0.01f) * 0.3f;
    if (i >= SDL_arraysize(BOT)) return;
    const BotStep *b = &BOT[i];
    const Sint32 top = block3_layers_top(&HILLS, 1, b->x, CUT_Z);
    const Sint32 ty = b->y >= 100 ? top - (b->y - 100) : b->y;
    const Sint32 dx = b->x - s->cursor.x, dy = ty - s->cursor.y;
    in->axis[AXIS_MOVE_X] = dx > 0 ? 1.0f : dx < 0 ? -1.0f : 0.0f;
    in->axis[AXIS_MOVE_Y] = dy > 0 ? -1.0f : dy < 0 ? 1.0f : 0.0f;   /* MOVE_Y is -1 for up */
    const bool act = tick == start + (Uint64)b->ticks - 5u;
    in->down[ACTION_FIRE] = act && b->action == 1;
    in->down[ACTION_ALT] = act && b->action == 2;
}

/* ---- The lab's own checks (labs.world runs them) ------------------------------------------- */

static void lab_block_light_check(void)
{
    static LabRun run;
    static Uint64 fresh_store[(LAB_LIGHT_BYTES + 7) / 8];
    run_lab(&run, lab_find("block_light"), 1, LAB_TEST_TICKS);
    LabBlockLight *s = LAB_AS(LabBlockLight, &run.state);
    Block3Grid *g = grid(s);
    BlockLight3 *L = light(s);
    REQUIRE(g->magic == BLOCK3_MAGIC && L->magic == BLOCKLIGHT3_MAGIC);
    CHECK(s->placed >= 2 && s->dug >= 10 && s->refused == 0);
    CHECK(L->overflows == 0 && L->starved == 0 && L->refused_columns == 0);
    blocklight3_settle(L, &g_work, g, 100000);
    /* The light mended through the bot's edits equals a light made afresh from the same cells. */
    BlockLight3 *fresh = (BlockLight3 *)(void *)fresh_store;
    const BlockLight3Config lcfg = L->cfg;
    REQUIRE(blocklight3_init(fresh, sizeof fresh_store, &lcfg, KINDS));
    for (Sint32 c = 0; c < LAB_COLUMNS; c++) blocklight3_column_loaded(fresh, &g_work, g, c % LAB_SIDE, c / LAB_SIDE);
    blocklight3_settle(fresh, &g_work, g, 100000);
    CHECK(blocklight3_hash(fresh) == blocklight3_hash(L));
    /* The bot's other lamp shines in the cave; the middle column is ready. */
    CHECK(block3_kind_of(block3_get(g, 31, -13, CUT_Z)) == KIND_LAMP && blocklight3_get(L, g, 30, -13, CUT_Z).block == 14);
    CHECK(blocklight3_ready(L, g, 1, 1));
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(block_light, LabBlockLight, "BLOCK LIGHT", "SKY LIGHT AND BLOCK LIGHT IN A BLOCK GRID, MENDED ON EVERY EDIT", "world",
           lab_block_light_check);
