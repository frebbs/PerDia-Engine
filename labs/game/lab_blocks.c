/* =============================================================================
 * game/lab_blocks.c: the BLOCKS lab: a block grid (physics/block3d.h)
 *
 * What it shows: a patch of a block world, 3 x 3 columns (48 x 48 m) and 512
 * cells tall (-256 to 255, 32 sections a column), made by the engine's plain
 * generator (physics/block3d_gen.h): rolling grass over dirt and stone, ore
 * flecks deep down, a pond where the land dips under the water line. A
 * glowing cursor sits on the top cell under it: MOVE walks it, FIRE puts a
 * lamp on top, ALT digs the top cell out; LOOK turns the camera round. The
 * readout under it is the grid itself: its sections by width (how many at 0,
 * 1, 2, 4, 8, 16 bits), pages and bytes in use, the hash, and the dirty
 * record (the sections changed since the last mark, which the lab takes
 * every second, and how many of those only because a neighbour changed).
 *
 * The drawing is NOT a mesher (B4 brings that): every frame each section of
 * the band near the ground is read with its border (block3_near_padded) and
 * each face of a cell that has air (or water) beside it is drawn as one
 * polygon of the lit pass. Water draws its top only. Past the patch is air
 * (the grid's 'unloaded' cell), so the patch's sides show its layers down to
 * the bottom of the band drawn.
 *
 * The grid's block lives in the state (about 210 KB, inside the labs'
 * arena), so the state is still plain data: copied, compared, replayed.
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
#include "core/snap.h"   /* snap_view_is: named cameras for pictures */
#include "physics/block3d.h"
#include "physics/block3d_blob.h"
#include "physics/block3d_gen.h"
#include "physics/block3d_kinds.h"
#include "render/font.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_lights.h"
#include "game/labs_gpu.h"

/* The grid's shape and pools. */
enum {
    LAB_SIDE = 3,                          /* columns along each side */
    LAB_COLUMNS = LAB_SIDE * LAB_SIDE,
    LAB_SECTIONS = 32,                     /* 512 cells tall */
    LAB_PAGES = 320,                       /* 160 KB of cells: the patch takes about 190 pages, the rest is room to build */
    LAB_Y_MIN = -256,
    LAB_LAMPS = 8,                         /* the newest lamps shine */
};
#define LAB_GRID_BYTES BLOCK3_BYTES(LAB_COLUMNS, LAB_SECTIONS, LAB_PAGES)

/* The kinds (the table below). */
enum { KIND_AIR, KIND_STONE, KIND_DIRT, KIND_GRASS, KIND_ORE, KIND_WATER, KIND_LAMP, LAB_KIND_COUNT };

typedef struct LabBlocks {
    Uint64    store[(LAB_GRID_BYTES + 7) / 8];   /* the grid's block (Uint64s: aligned to 8 bytes) */
    Block3Pos cursor;                  /* the top cell under the cursor */
    Block3Pos lamps[LAB_LAMPS];        /* the newest lamps, a ring */
    int       lamp_count;              /* lamps placed, ever */
    float     yaw, prev_yaw;           /* the camera's turn round the patch, radians */
    float     step_wait;               /* seconds until the cursor may step again */
    int       placed, dug, refused;    /* edits made, and refused (no pages) */
    Uint32    mark;                    /* the dirty record's mark, taken every second */
    int       changed, near;           /* sections changed since the last mark, and of those near-only, at the mark */
    float     mark_clock;
} LabBlocks;

/* Makes the grid and generates the patch. */
static void lab_blocks_start(LabBlocks *s, Uint64 seed);

/* One tick: the camera turns, the cursor steps, FIRE places, ALT digs; the dirty record is read each second. */
static void lab_blocks_update(LabBlocks *s, const LabTick *t);

/* The patch's faces next to air, the cursor, and the readout. */
static void lab_blocks_draw(const LabBlocks *s, Renderer *r, float alpha, float time);

/* Walks the cursor about, placing lamps and digging. */
static void lab_blocks_bot(const LabBlocks *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians. */
static const float  STEP_EVERY = 0.12f;    /* the cursor's pace while MOVE is held */
static const float  TURN_RATE  = 1.2f;     /* the camera's turn at a full push */
static const float  CAM_PITCH  = 0.62f;
static const float  CAM_DIST   = 58.0f;
static const Vec3   LOOK_AT    = { 24.0f, 0.0f, 24.0f };
static const Sint32 BAND_LO    = -16;      /* the band of heights drawn: two sections either side of 0 */
static const Sint32 BAND_HI    = 31;
static const float  HUD_X      = 40.0f;
static const float  HUD_Y      = 915.0f;
static const float  HUD_SIZE   = 17.0f;
static const float  HUD_STEP   = 32.0f;

/* The kinds: a vector look (colours, glow), no pictures. */
static const Block3Kind KINDS[LAB_KIND_COUNT] = {
    [KIND_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [KIND_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.42f, 0.42f, 0.45f, 1.0f } } },
    [KIND_DIRT] = { .name = "dirt", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = { 0.45f, 0.30f, 0.18f, 1.0f } } },
    [KIND_GRASS] = { .name = "grass", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.30f, 0.62f, 0.22f, 1.0f } } },
    [KIND_ORE] = { .name = "ore", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                   .look = { .colour = { 0.85f, 0.55f, 0.25f, 1.0f }, .glow = 0.3f } },
    [KIND_WATER] = { .name = "water", .flags = BLOCK3_LIQUID | BLOCK3_REPLACEABLE, .sight = BLOCK3_SIGHT_CLEAR, .dims = 2,
                     .state_use = BLOCK3_STATE_LEVEL, .look = { .colour = { 0.15f, 0.35f, 0.75f, 1.0f } } },
    [KIND_LAMP] = { .name = "lamp", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .light = 15, .dims = 15,
                    .look = { .colour = { 1.0f, 0.85f, 0.5f, 1.0f }, .glow = 2.5f } },
};

/* The land: hills a few metres high round y = 2, a pond under y = 0. */
static const Block3Layers LAYERS = {
    .top = KIND_GRASS, .under = KIND_DIRT, .deep = KIND_STONE, .speck = KIND_ORE, .water = KIND_WATER,
    .ground_y = 2, .water_y = 0, .under_depth = 3, .hills = 4.0f, .hill_size = 36.0f, .speck_chance = 0.01f,
};

static const Color CURSOR_COLOR = { 0.4f, 1.0f, 0.9f, 1.0f };
static const Color LAMP_LIGHT   = { 2.6f, 2.0f, 1.3f, 1.0f };
static const Color HUD_TEXT     = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM      = { 0.55f, 0.7f, 0.85f, 1.0f };

static Block3Draft g_draft;   /* 512 KB of scratch for generating, used only inside start */

static Block3Grid *grid(LabBlocks *s) { return (Block3Grid *)(void *)s->store; }
static const Block3Grid *cgrid(const LabBlocks *s) { return (const Block3Grid *)(const void *)s->store; }

/* The top cell at (x, z) that is not air or water (the band's bottom if none). */
static Sint32 top_at(const Block3Grid *g, Sint32 x, Sint32 z)
{
    for (Sint32 y = BAND_HI; y > BAND_LO; y--) {
        const Uint32 k = block3_kind_of(block3_get(g, x, y, z));
        if (k != KIND_AIR && k != KIND_WATER) return y;
    }
    return BAND_LO;
}

static void lab_blocks_start(LabBlocks *s, Uint64 seed)
{
    if (!block3_kinds_check(KINDS, LAB_KIND_COUNT)) return;
    const Block3Config cfg = block3_config(LAB_Y_MIN, LAB_SECTIONS, LAB_COLUMNS, LAB_PAGES);
    if (!block3_init(grid(s), sizeof s->store, &cfg)) return;
    for (Sint32 cz = 0; cz < LAB_SIDE; cz++) {
        for (Sint32 cx = 0; cx < LAB_SIDE; cx++) {
            block3_draft_begin(&g_draft, &cfg, cx, cz);
            block3_generate_layers(&LAYERS, seed, &g_draft);
            block3_column_load_draft(grid(s), &g_draft, false);
        }
    }
    s->cursor = (Block3Pos){ 24, 0, 24 };
    s->cursor.y = top_at(cgrid(s), 24, 24);
    s->mark = block3_mark(grid(s));
}

/* MOVE steps the cursor a cell at a time (screen up is north at yaw 0). */
static void step_cursor(LabBlocks *s, const Input *in, float dt)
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

static void lab_blocks_update(LabBlocks *s, const LabTick *t)
{
    const Input *in = t->in;
    Block3Grid *g = grid(s);
    if (g->magic != BLOCK3_MAGIC) return;
    s->prev_yaw = s->yaw;
    s->yaw += in->axis[AXIS_LOOK_X] * TURN_RATE * t->dt;
    step_cursor(s, in, t->dt);
    s->cursor.y = top_at(g, s->cursor.x, s->cursor.z);
    if (input_pressed(in, ACTION_FIRE)) {
        const Block3Pos at = { s->cursor.x, s->cursor.y + 1, s->cursor.z };
        if (block3_set(g, at.x, at.y, at.z, BLOCK3_CELL(KIND_LAMP, 0))) {
            s->lamps[s->lamp_count++ % LAB_LAMPS] = at;
            s->placed++;
        } else {
            s->refused++;
        }
    }
    if (input_pressed(in, ACTION_ALT) && s->cursor.y > BAND_LO + 1) {
        if (block3_set(g, s->cursor.x, s->cursor.y, s->cursor.z, BLOCK3_CELL(KIND_AIR, 0))) s->dug++;
        else s->refused++;
    }
    s->cursor.y = top_at(g, s->cursor.x, s->cursor.z);
    s->mark_clock += t->dt;
    if (s->mark_clock >= 1.0f) {   /* each second: what changed since the last mark, then a new mark */
        s->mark_clock -= 1.0f;
        Uint32 cursor = 0;
        Block3Change c;
        s->changed = s->near = 0;
        while (block3_next_change(g, s->mark, &cursor, &c)) {
            s->changed++;
            s->near += !c.cells;
        }
        s->mark = block3_mark(g);
    }
}

/* ---- The draw side ---------------------------------------------------------------- */

/* The four corners of face 'f' (-x +x -y +y -z +z) of the cell at (x, y, z), and its normal. */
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
        p[(f % 2) ? k : 3 - k] = vec3(c[0], c[1], c[2]);   /* the winding turned on the low faces: each faces out */
    }
    return vec3(N[f][0], N[f][1], N[f][2]);
}

/* Whether a face toward 'next' is seen: next is not opaque (air, water). */
static bool face_shows(Block3Cell next)
{
    return block3_sight(KINDS, LAB_KIND_COUNT, next) != BLOCK3_SIGHT_OPAQUE;
}

/* One section of the band: every face next to a cell that is not opaque. */
static void draw_section(Depth3 *d, const Block3Grid *g, const Block3Near *near, Uint32 sy)
{
    static Block3Cell pad[BLOCK3_PADDED_CELLS];   /* 11 KB: static, as draw runs on one thread */
    static const int STEP[6][3] = { { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 } };
    block3_near_padded(g, near, sy, pad);
    const float y0 = (float)(LAB_Y_MIN + (Sint32)sy * 16);
    for (int y = 0; y < 16; y++) {
        for (int z = 0; z < 16; z++) {
            for (int x = 0; x < 16; x++) {
                const Block3Cell c = pad[((y + 1) * 18 + (z + 1)) * 18 + (x + 1)];
                const Uint32 k = block3_kind_of(c);
                if (k == KIND_AIR) continue;
                const Block3Kind *kind = block3_kind(KINDS, LAB_KIND_COUNT, c);
                for (int f = 0; f < 6; f++) {
                    const Block3Cell n = pad[((y + 1 + STEP[f][1]) * 18 + (z + 1 + STEP[f][2])) * 18 + (x + 1 + STEP[f][0])];
                    if (k == KIND_WATER ? (f != 3 || block3_kind_of(n) != KIND_AIR) : !face_shows(n)) continue;
                    Vec3 p[4];
                    const Vec3 nrm = face_corners(f, (float)(near->cx * 16 + x), y0 + (float)y, (float)(near->cz * 16 + z), 0.0f, p);
                    if (k == KIND_WATER) for (int q = 0; q < 4; q++) p[q].y -= 0.15f;   /* the surface a little below the brim */
                    const Block3FaceLook look = block3_face_look(kind, block3_face_group(kind, (Uint32)f, block3_state_of(c)));
                    depth3_polygon(d, p, 4, nrm, look.colour, look.glow, DEPTH3_PATTERN_PLAIN);
                }
            }
        }
    }
}

static void draw_world(const LabBlocks *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    const Vec3 back = vec3(SDL_sinf(yaw) * SDL_cosf(CAM_PITCH), SDL_sinf(CAM_PITCH), -SDL_cosf(yaw) * SDL_cosf(CAM_PITCH));
    depth3_look_at(&scene, vec3_add(LOOK_AT, vec3_scale(back, CAM_DIST)), LOOK_AT, vec3(0, 1, 0));
    const Vec3 cur = vec3((float)s->cursor.x + 0.5f, (float)s->cursor.y + 0.5f, (float)s->cursor.z + 0.5f);
    if (snap_view_is("close")) depth3_look_at(&scene, vec3_add(cur, vec3(-9.0f, 8.0f, -11.0f)), cur, vec3(0, 1, 0));
    if (snap_view_is("low")) depth3_look_at(&scene, vec3(-6.0f, 6.0f, -6.0f), vec3(30.0f, -2.0f, 30.0f), vec3(0, 1, 0));
    scene.time = time;
    const Block3Grid *g = cgrid(s);
    const Uint32 sy0 = (Uint32)((BAND_LO - LAB_Y_MIN) / 16), sy1 = (Uint32)((BAND_HI - LAB_Y_MIN) / 16);
    for (Sint32 cz = 0; cz < LAB_SIDE; cz++) {
        for (Sint32 cx = 0; cx < LAB_SIDE; cx++) {
            const Block3Near near = block3_near(g, cx, cz);
            for (Uint32 sy = sy0; sy <= sy1; sy++) draw_section(d, g, &near, sy);
        }
    }
    for (int f = 0; f < 6; f++) {   /* the cursor: a glowing shell round the top cell */
        Vec3 p[4];
        const Vec3 n = face_corners(f, (float)s->cursor.x, (float)s->cursor.y, (float)s->cursor.z, 0.04f, p);
        depth3_polygon(d, p, 4, n, CURSOR_COLOR, 1.5f, DEPTH3_PATTERN_PLAIN);
    }
    for (int i = 0; i < SDL_min(s->lamp_count, LAB_LAMPS); i++) {
        const Block3Pos at = s->lamps[i];
        if (block3_kind_of(block3_get(g, at.x, at.y, at.z)) != KIND_LAMP) continue;
        depth3_add_light(d, &(Depth3Lamp){ .light = { vec3((float)at.x + 0.5f, (float)at.y + 1.2f, (float)at.z + 0.5f), 7.0f, LAMP_LIGHT } });
    }
    depth3_end(d, r, &scene);
}

static void draw_hud(const LabBlocks *s, Renderer *r)
{
    const Block3Grid *g = cgrid(s);
    if (g->magic != BLOCK3_MAGIC) return;
    const Block3Usage u = block3_usage(g);
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP), (float)GAME_WIDTH, HUD_STEP * 3.4f, (Color){ 0, 0, 0, 0.55f });
    char line[220];
    SDL_snprintf(line, sizeof line, "COLUMNS %u  SECTIONS %u  AT BITS 0:%u 1:%u 2:%u 4:%u 8:%u 16:%u  PAGES %u/%u  %.1f KB  HASH %08X",
                 (unsigned)u.columns, (unsigned)u.sections, (unsigned)u.by_bits[0], (unsigned)u.by_bits[1], (unsigned)u.by_bits[2],
                 (unsigned)u.by_bits[3], (unsigned)u.by_bits[4], (unsigned)u.by_bits[5], (unsigned)u.pages, (unsigned)g->cfg.pages,
                 (double)u.bytes / 1024.0, (unsigned)(block3_hash(g) >> 32));
    lab_text(r, line, vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    SDL_snprintf(line, sizeof line, "CHANGED IN THE LAST SECOND: %d SECTIONS, %d BY A NEIGHBOUR  EDITS %u  REPACKS %u  LAMPS %d  DUG %d  REFUSED %d",
                 s->changed, s->near, (unsigned)g->edits, (unsigned)g->repacks, s->placed, s->dug, s->refused);
    lab_text(r, line, vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
    SDL_snprintf(line, sizeof line, "MOVE: THE CURSOR (%d %d %d)   FIRE: A LAMP ON TOP   ALT: DIG   LOOK: TURN", (int)s->cursor.x,
                 (int)s->cursor.y, (int)s->cursor.z);
    lab_text(r, line, vec2(HUD_X, HUD_Y + 2.0f * HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_blocks_draw(const LabBlocks *s, Renderer *r, float alpha, float time)
{
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL && cgrid(s)->magic == BLOCK3_MAGIC) draw_world(s, d, r, alpha, time);
    draw_hud(s, r);
}

static void lab_blocks_bot(const LabBlocks *s, Input *in, Uint64 tick)
{
    (void)s;
    const Uint64 leg = (tick / 90) % 4;   /* a square walk: east, north, west, south */
    in->axis[AXIS_MOVE_X] = leg == 0 ? 1.0f : leg == 2 ? -1.0f : 0.0f;
    in->axis[AXIS_MOVE_Y] = leg == 1 ? -1.0f : leg == 3 ? 1.0f : 0.0f;
    in->axis[AXIS_LOOK_X] = 0.12f;
    in->down[ACTION_FIRE] = (tick % 40) == 5;
    in->down[ACTION_ALT] = (tick % 40) == 25 || (tick % 40) == 30;
}

/* ---- The lab's own checks (labs.world runs them) ----------------------------------------- */

static void lab_blocks_check(void)
{
    static LabRun run;
    static Uint8 blob[BLOCK3_BLOB_MAX(LAB_SECTIONS)];
    run_lab(&run, lab_find("blocks"), 1, LAB_TEST_TICKS);
    LabBlocks *s = LAB_AS(LabBlocks, &run.state);
    Block3Grid *g = grid(s);
    REQUIRE(g->magic == BLOCK3_MAGIC);
    CHECK(g->columns_live == LAB_COLUMNS && s->placed > 0 && s->dug > 0 && s->refused == 0 && s->changed > 0);
    CHECK(g->refused_cells == 0 && g->refused_columns == 0);
    /* Every column through a blob and back: the hash returns, and edited columns say so. */
    const Uint64 hash = block3_hash(g);
    int edited = 0;
    for (Sint32 cz = 0; cz < LAB_SIDE; cz++) {
        for (Sint32 cx = 0; cx < LAB_SIDE; cx++) {
            edited += (block3_column(g, (Uint32)block3_find(g, cx, cz))->flags & BLOCK3_EDITED) != 0;
            const size_t n = block3_column_save(g, cx, cz, blob, sizeof blob);
            CHECK(n > 0 && block3_column_unload(g, cx, cz) && block3_column_load(g, blob, n) == BLOCK3_LOADED);
        }
    }
    CHECK(edited > 0 && block3_hash(g) == hash);
    /* A lamp placed by the bot stands where it was put. */
    const Block3Pos at = s->lamps[(s->lamp_count - 1) % LAB_LAMPS];
    CHECK(s->lamp_count > 0 && block3_kind_of(block3_get(g, at.x, at.y, at.z)) == KIND_LAMP);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(blocks, LabBlocks, "BLOCKS", "A BLOCK GRID: SECTIONS, PALETTES, PAGES, THE DIRTY RECORD", "world", lab_blocks_check);
