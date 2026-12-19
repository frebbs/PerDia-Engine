/* =============================================================================
 * game/lab_face_looks.c: the FACE LOOKS lab: kinds whose top, sides and
 *                        bottom look different (physics/block3d_kinds.h,
 *                        Block3Look.top, .side, .bottom)
 *
 * What it shows: one column of block world (16 x 16 m) drawn by the lit pass
 * (render3d/depth3d_blocks.h): a floor of TURF (green on top, earth on its
 * sides, its roots under it) stepped into terraces so its sides show, a
 * CRATE with a lid and a base of their own round planked sides, a log lying
 * along x and one standing (a FACING kind with no look a face: its rings on
 * the two ends it faces along, as before looks a face), and a pale log whose
 * TOP (the end it faces) is given a look of its own while its other end keeps
 * the swapped rings. Two small walls of cut stone side by side on the low
 * terrace: ASHLAR with a SHADED EDGE (Block3Look.edge_width, .edge_light: a
 * band lighter along each block's upper edges and darker along the lower and
 * side ones; its top a wider rim of its own) and the same stone with none.
 *
 * FIRE switches between the kinds with their looks a face and the same kinds
 * with them taken away (every face its main look: grass green all round), to
 * compare; the pass meshes everything again for a new table. LOOK sideways
 * turns the view. Named views for pictures (PERDIA_VIEW): 'faces' a close
 * view, 'plain' the same view with the plain table, 'under' the lifted turf's
 * bottom from below, 'ends' the lying logs' west ends (their bottoms), 'edges'
 * the two walls, the shaded edge beside none.
 *
 * The grid lives in the state (about 20 KB), plain data: copied, compared,
 * replayed; the meshes are drawing state (statics).
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <SDL3/SDL.h>
#include "core/snap.h"   /* snap_view_is: named cameras for pictures */
#include "physics/block3d.h"
#include "physics/block3d_gen.h"   /* Block3Draft */
#include "physics/block3d_kinds.h"
#include "render/font.h"
#include "render3d/block3d_mesh.h"
#include "render3d/depth3d.h"
#include "render3d/depth3d_blocks.h"
#include "game/labs_gpu.h"

/* The column's grid. */
enum {
    LAB_SECTIONS = 2,                      /* 32 cells tall: y -16 .. 15 */
    LAB_PAGES = 40,                        /* 20 KB of cells: two sections of a handful of kinds take a few */
    LAB_Y_MIN = -16,
};
#define LAB_GRID_BYTES BLOCK3_BYTES(1, LAB_SECTIONS, LAB_PAGES)

enum { KIND_AIR, KIND_STONE, KIND_DIRT, KIND_TURF, KIND_CRATE, KIND_LOG, KIND_PALE_LOG, KIND_ASHLAR, KIND_ASHLAR_FLAT,
       LAB_KIND_COUNT };

typedef struct LabFaceLooks {
    Uint64 store[(LAB_GRID_BYTES + 7) / 8];   /* the grid's block (Uint64s: aligned to 8 bytes) */
    float  yaw, prev_yaw;                     /* the view's turn round the column, radians */
    bool   plain;                             /* the looks a face taken away (FIRE) */
    int    switches;                          /* times FIRE switched */
} LabFaceLooks;

/* Builds the column. */
static void lab_face_looks_start(LabFaceLooks *s, Uint64 seed);

/* One tick: the view turns, FIRE switches the table; the grid's clock moves. */
static void lab_face_looks_update(LabFaceLooks *s, const LabTick *t);

/* The column through the lit pass, and the readout. */
static void lab_face_looks_draw(const LabFaceLooks *s, Renderer *r, float alpha, float time);

/* Turns the view slowly and switches the table now and then. */
static void lab_face_looks_bot(const LabFaceLooks *s, Input *in, Uint64 tick);

/* The lab's numbers: metres, seconds, radians. */
static const float TURN_RATE = 0.8f;
static const float CAM_PITCH = 0.55f;
static const float CAM_DIST  = 21.0f;
static const Vec3  LOOK_AT   = { 8.0f, 1.0f, 8.0f };
static const float HUD_X = 40.0f, HUD_Y = 980.0f, HUD_SIZE = 17.0f, HUD_STEP = 32.0f;
static const Color HUD_TEXT = { 0.55f, 0.85f, 1.0f, 1.0f };
static const Color HUD_DIM = { 0.55f, 0.7f, 0.85f, 1.0f };

/* The colours of the kinds. */
#define GRASS_GREEN { 0.27f, 0.52f, 0.18f, 1 }
#define GRASS_LIGHT { 0.33f, 0.60f, 0.21f, 1 }
#define EARTH       { 0.45f, 0.31f, 0.19f, 1 }
#define EARTH_DARK  { 0.38f, 0.25f, 0.15f, 1 }
#define PLANK       { 0.58f, 0.42f, 0.24f, 1 }
#define PLANK_DARK  { 0.42f, 0.29f, 0.16f, 1 }
#define BARK        { 0.36f, 0.25f, 0.15f, 1 }
#define RINGS       { 0.62f, 0.48f, 0.30f, 1 }
#define SANDSTONE   { 0.70f, 0.62f, 0.48f, 1 }
#define SAND_TOP    { 0.76f, 0.69f, 0.55f, 1 }

/* The shaded edge of the ashlar's sides, and of its top (wider): shares of the cell, and how much lighter and darker
 * (the header's typical numbers; chosen by eye). */
static const float EDGE_WIDTH = 0.08f, EDGE_LIGHT = 0.15f;
static const float TOP_EDGE_WIDTH = 0.12f, TOP_EDGE_LIGHT = 0.2f;

/* The kinds with their looks a face. */
static const Block3Kind KINDS[LAB_KIND_COUNT] = {
    [KIND_AIR] = { .name = "air", .flags = BLOCK3_REPLACEABLE },
    [KIND_STONE] = { .name = "stone", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = { 0.46f, 0.46f, 0.48f, 1 }, .second = { 0.36f, 0.36f, 0.39f, 1 }, .pattern = DEPTH3_PATTERN_ROCK } },
    [KIND_DIRT] = { .name = "dirt", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = EARTH, .second = EARTH_DARK, .pattern = DEPTH3_PATTERN_SAND } },
    /* Grass: its main look green (what FIRE's plain table shows on every face); earth on its sides and under it. */
    [KIND_TURF] = { .name = "turf", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                    .look = { .colour = GRASS_GREEN, .second = GRASS_LIGHT,
                              .side = { .colour = EARTH, .second = EARTH_DARK, .pattern = DEPTH3_PATTERN_SAND },
                              .bottom = { .colour = EARTH_DARK, .second = EARTH, .pattern = DEPTH3_PATTERN_SAND } } },
    /* A crate: planked sides, a lid and a base of panels. */
    [KIND_CRATE] = { .name = "crate", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                     .look = { .colour = PLANK, .second = PLANK_DARK, .pattern = DEPTH3_PATTERN_STRIPES,
                               .top = { .colour = PLANK_DARK, .second = PLANK, .pattern = DEPTH3_PATTERN_PANELS },
                               .bottom = { .colour = PLANK_DARK, .pattern = DEPTH3_PATTERN_PANELS } } },
    /* A log with no look a face: its rings on both ends along its facing (a FACING kind's second colour). */
    [KIND_LOG] = { .name = "log", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15, .state_use = BLOCK3_STATE_FACING,
                   .look = { .colour = BARK, .second = RINGS, .pattern = DEPTH3_PATTERN_PANELS } },
    /* The same log with its TOP (the end it faces) given a pale cut of its own; its other end keeps the rings. */
    [KIND_PALE_LOG] = { .name = "pale log", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                        .state_use = BLOCK3_STATE_FACING,
                        .look = { .colour = BARK, .second = RINGS, .pattern = DEPTH3_PATTERN_PANELS,
                                  .top = { .colour = { 0.86f, 0.76f, 0.55f, 1 }, .second = RINGS } } },
    /* Cut stone with a shaded edge: the main look's on its sides and bottom, a top of its own with a wider rim. */
    [KIND_ASHLAR] = { .name = "ashlar", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                      .look = { .colour = SANDSTONE, .edge_width = EDGE_WIDTH, .edge_light = EDGE_LIGHT,
                                .top = { .colour = SAND_TOP, .edge_width = TOP_EDGE_WIDTH, .edge_light = TOP_EDGE_LIGHT } } },
    /* The same stone with no shaded edge, to compare. */
    [KIND_ASHLAR_FLAT] = { .name = "flat ashlar", .flags = BLOCK3_SOLID, .sight = BLOCK3_SIGHT_OPAQUE, .dims = 15,
                           .look = { .colour = SANDSTONE, .top = { .colour = SAND_TOP } } },
};

/* KINDS with every look a face taken away (made once; FIRE draws with it). */
static Block3Kind g_plain[LAB_KIND_COUNT];
static bool g_plain_made;

static const Block3Kind *plain_kinds(void)
{
    if (!g_plain_made) {
        for (int k = 0; k < LAB_KIND_COUNT; k++) {
            g_plain[k] = KINDS[k];
            g_plain[k].look.top = g_plain[k].look.side = g_plain[k].look.bottom = (Block3FaceLook){ 0 };
        }
        g_plain_made = true;
    }
    return g_plain;
}

static Block3Draft g_draft;   /* 512 KB of scratch: the empty column the start loads */

static Block3Grid *grid(LabFaceLooks *s) { return (Block3Grid *)(void *)s->store; }
static const Block3Grid *cgrid(const LabFaceLooks *s) { return (const Block3Grid *)(const void *)s->store; }

/* ---- The column ------------------------------------------------------------------------------------ */

/* The ground's height at (x, z): three terraces stepping down to the east, a mound in the north-west. */
static Sint32 ground_at(Sint32 x, Sint32 z)
{
    Sint32 h = x < 6 ? 2 : x < 11 ? 1 : 0;
    if (x >= 1 && x <= 3 && z >= 10 && z <= 12) h += 1;
    return h;
}

static void lab_face_looks_start(LabFaceLooks *s, Uint64 seed)
{
    (void)seed;   /* the column is built, not generated */
    if (!block3_kinds_check(KINDS, LAB_KIND_COUNT)) return;
    const Block3Config cfg = block3_config(LAB_Y_MIN, LAB_SECTIONS, 1, LAB_PAGES);
    Block3Grid *g = grid(s);
    if (!block3_init(g, sizeof s->store, &cfg)) return;
    block3_draft_begin(&g_draft, &cfg, 0, 0);   /* all air */
    if (block3_column_load_draft(g, &g_draft, false) != BLOCK3_LOADED) return;
    for (Sint32 z = 0; z < 16; z++) {
        for (Sint32 x = 0; x < 16; x++) {
            const Sint32 top = ground_at(x, z);
            block3_fill(g, (Block3Pos){ x, LAB_Y_MIN, z }, (Block3Pos){ x, top - 3, z }, BLOCK3_CELL(KIND_STONE, 0));
            block3_fill(g, (Block3Pos){ x, top - 2, z }, (Block3Pos){ x, top - 1, z }, BLOCK3_CELL(KIND_DIRT, 0));
            block3_set(g, x, top, z, BLOCK3_CELL(KIND_TURF, 0));
        }
    }
    /* A turf block lifted on a stone post: its bottom seen from the lower terrace. */
    block3_fill(g, (Block3Pos){ 13, 1, 3 }, (Block3Pos){ 13, 2, 3 }, BLOCK3_CELL(KIND_STONE, 0));
    block3_set(g, 13, 3, 3, BLOCK3_CELL(KIND_TURF, 0));
    block3_set(g, 14, 3, 3, BLOCK3_CELL(KIND_TURF, 0));
    /* Crates: two side by side, one on top. */
    block3_fill(g, (Block3Pos){ 7, 2, 3 }, (Block3Pos){ 8, 2, 3 }, BLOCK3_CELL(KIND_CRATE, 0));
    block3_set(g, 7, 3, 3, BLOCK3_CELL(KIND_CRATE, 0));
    /* Logs lying along x facing +x (state 1), one standing (state 3: up). */
    block3_fill(g, (Block3Pos){ 2, 3, 4 }, (Block3Pos){ 4, 3, 4 }, BLOCK3_CELL(KIND_LOG, 1));
    block3_fill(g, (Block3Pos){ 2, 3, 6 }, (Block3Pos){ 4, 3, 6 }, BLOCK3_CELL(KIND_PALE_LOG, 1));
    block3_fill(g, (Block3Pos){ 8, 2, 11 }, (Block3Pos){ 8, 4, 11 }, BLOCK3_CELL(KIND_LOG, 3));
    block3_fill(g, (Block3Pos){ 10, 2, 11 }, (Block3Pos){ 10, 4, 11 }, BLOCK3_CELL(KIND_PALE_LOG, 3));
    /* Two walls of cut stone, 2 x 2 x 2 blocks, side by side: with the shaded edge, and without. */
    block3_fill(g, (Block3Pos){ 12, 1, 6 }, (Block3Pos){ 13, 2, 7 }, BLOCK3_CELL(KIND_ASHLAR, 0));
    block3_fill(g, (Block3Pos){ 12, 1, 9 }, (Block3Pos){ 13, 2, 10 }, BLOCK3_CELL(KIND_ASHLAR_FLAT, 0));
}

static void lab_face_looks_update(LabFaceLooks *s, const LabTick *t)
{
    Block3Grid *g = grid(s);
    if (g->magic != BLOCK3_MAGIC) return;
    (void)block3_mark(g);   /* the clock moves each tick */
    s->prev_yaw = s->yaw;
    s->yaw += t->in->axis[AXIS_LOOK_X] * TURN_RATE * t->dt;
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->plain = !s->plain;
        s->switches++;
    }
}

/* ---- The draw side ---------------------------------------------------------------------------------- */

static Depth3 *g_pass;   /* the labs' pass the meshes were made on (borrowed) */

/* lab_gpu_on_release: the meshes go before the pass. */
static void release_world(void)
{
    if (g_pass != NULL) depth3_blocks_release(g_pass);
    g_pass = NULL;
}

/* The camera: round the column by the yaw, or a named view for pictures (the header's). */
static void place_camera(const LabFaceLooks *s, Depth3Scene *scene, float alpha)
{
    const float yaw = s->prev_yaw + (s->yaw - s->prev_yaw) * alpha;
    const Vec3 back = vec3(SDL_sinf(yaw) * SDL_cosf(CAM_PITCH), SDL_sinf(CAM_PITCH), -SDL_cosf(yaw) * SDL_cosf(CAM_PITCH));
    depth3_look_at(scene, vec3_add(LOOK_AT, vec3_scale(back, CAM_DIST)), LOOK_AT, vec3(0, 1, 0));
    if (snap_view_is("faces") || snap_view_is("plain")) depth3_look_at(scene, vec3(17.0f, 9.0f, -4.0f), vec3(7.0f, 2.0f, 6.0f), vec3(0, 1, 0));
    if (snap_view_is("under")) depth3_look_at(scene, vec3(17.5f, 1.4f, 0.0f), vec3(14.0f, 3.2f, 3.5f), vec3(0, 1, 0));
    if (snap_view_is("edges")) depth3_look_at(scene, vec3(19.0f, 4.8f, 8.5f), vec3(12.8f, 1.8f, 8.5f), vec3(0, 1, 0));
    if (snap_view_is("ends")) depth3_look_at(scene, vec3(-0.8f, 4.4f, 2.6f), vec3(2.0f, 3.4f, 5.2f), vec3(0, 1, 0));
}

static void draw_world(const LabFaceLooks *s, Depth3 *d, Renderer *r, float alpha, float time)
{
    if (g_pass != d) {
        g_pass = d;
        (void)lab_gpu_on_release(release_world);
    }
    if (!depth3_begin(d, r)) return;
    Depth3Scene scene;
    depth3_scene_default(&scene);
    scene.sky = DEPTH3_SKY_ATMOSPHERE;
    scene.sky_box = 600.0f;
    scene.fog_density = 0.002f;
    scene.shadow_range = 40.0f;
    scene.sun_dir = vec3(0.45f, 0.72f, 0.38f);
    scene.sun = (Color){ 1.45f, 1.32f, 1.12f, 1 };
    scene.ambient = (Color){ 0.10f, 0.11f, 0.13f, 1 };
    scene.sky_up = (Color){ 0.14f, 0.17f, 0.24f, 1 };
    scene.fog = (Color){ 0.58f, 0.68f, 0.82f, 1 };
    scene.sky_zenith = (Color){ 0.20f, 0.36f, 0.70f, 1 };
    place_camera(s, &scene, alpha);
    scene.time = time;
    const bool plain = snap_view_is("plain") || (s->plain && !snap_view_is("faces") && !snap_view_is("edges"));
    depth3_blocks_draw(d, cgrid(s), plain ? plain_kinds() : KINDS, LAB_KIND_COUNT, scene.eye, NULL);
    depth3_end(d, r, &scene);
}

static void lab_face_looks_draw(const LabFaceLooks *s, Renderer *r, float alpha, float time)
{
    if (cgrid(s)->magic != BLOCK3_MAGIC) return;
    Depth3 *d = lab_depth3(r);   /* NULL in the tests: no GPU */
    if (d != NULL) draw_world(s, d, r, alpha, time);
    renderer_rect(r, vec2((float)GAME_WIDTH * 0.5f, HUD_Y + HUD_STEP * 0.5f), (float)GAME_WIDTH, HUD_STEP * 2.4f, (Color){ 0, 0, 0, 0.55f });
    font_draw_text(r, s->plain ? "EVERY FACE THE MAIN LOOK OF ITS KIND (THE LOOKS A FACE TAKEN AWAY)"
                               : "LOOKS A FACE: TURF GREEN ON TOP AND EARTH ROUND IT, A CRATE WITH A LID, A LOG WITH A TOP END",
                   vec2(HUD_X, HUD_Y), HUD_SIZE, FONT_ALIGN_LEFT, HUD_TEXT);
    font_draw_text(r, d != NULL ? "FIRE: WITH AND WITHOUT THE LOOKS A FACE  LOOK SIDEWAYS: TURN  STONE WALLS: SHADED EDGES (-Z), NONE (+Z)"
                              : "NO GPU: NOTHING IS MESHED OR DRAWN (THE TESTS)",
                   vec2(HUD_X, HUD_Y + HUD_STEP), HUD_SIZE, FONT_ALIGN_LEFT, HUD_DIM);
}

static void lab_face_looks_bot(const LabFaceLooks *s, Input *in, Uint64 tick)
{
    (void)s;
    in->axis[AXIS_LOOK_X] = 0.3f;
    in->down[ACTION_FIRE] = (tick % 180) == 120;
}

/* ---- The lab's own checks (labs.lit runs them) --------------------------------------------------------- */

/* Every quad of the column's sections through the mesher, each with the look the lit pass picks for its face:
 * counts turf's tops into 'top' (green) and its other faces into 'side' (earth, or green with 'kinds' plain). */
static void check_faces(const Block3Grid *g, const Block3Kind *kinds, int *top, int *side)
{
    static Block3Cell pad[BLOCK3_PADDED_CELLS];
    static Block3MeshVertex out[BLOCK3_MESH_MAX_VERTICES];
    static Block3MeshScratch scratch;
    const Block3Near near = block3_near(g, 0, 0);
    for (Uint32 sy = 0; sy < LAB_SECTIONS; sy++) {
        block3_near_padded(g, &near, sy, pad);
        const Block3MeshInput in = { .cells = pad, .kinds = kinds, .kind_count = LAB_KIND_COUNT };
        const Block3MeshCounts n = block3_mesh_section(&in, out, &scratch);
        for (Uint32 q = 0; q < block3_mesh_total(&n); q++) {
            const Block3MeshCorner c = block3_mesh_unpack(out[q * 4]);
            if (c.kind != KIND_TURF) continue;
            const Block3FaceLook l = block3_face_look(&kinds[c.kind], block3_face_group(&kinds[c.kind], c.face, c.state));
            const bool green = l.colour.g > l.colour.r;
            if (c.face == 3) {
                (*top)++;
                CHECK(green);
            } else {
                (*side)++;
                CHECK(green == (kinds != KINDS));   /* earth with its looks a face; green all round without */
            }
        }
    }
}

/* The shaded edge as the lit pass draws it (block3_edge_shade, the shader's CPU twin), for every face group of
 * the two cut-stone kinds: with no edge every face's colour is left exactly as it was (the multiplier is exactly 1
 * all over the cell); with one, a side's upper edge is lighter than its lower and side edges, a top is a light rim
 * and a bottom a dark one, and the middle of the face is untouched. */
static void check_edges(void)
{
    for (int g = 0; g < BLOCK3_FACE_GROUPS; g++) {
        const Block3FaceLook flat = block3_face_look(&KINDS[KIND_ASHLAR_FLAT], (Block3FaceGroup)g);
        for (Uint32 f = 0; f < 6; f++) {
            for (int i = 0; i <= 20; i++) {
                for (int j = 0; j <= 20; j++) CHECK(block3_edge_shade(&flat, f, (float)i / 20.0f, (float)j / 20.0f) == 1.0f);
            }
        }
        /* Every other kind of the lab gives no edge: its faces are drawn as before there were edges. */
        for (int k = 0; k < KIND_ASHLAR; k++) CHECK(block3_face_look(&KINDS[k], (Block3FaceGroup)g).edge_width == 0.0f);
    }
    const Block3FaceLook side = block3_face_look(&KINDS[KIND_ASHLAR], BLOCK3_FACES_SIDE);
    const Block3FaceLook top = block3_face_look(&KINDS[KIND_ASHLAR], BLOCK3_FACES_TOP);
    const Block3FaceLook bottom = block3_face_look(&KINDS[KIND_ASHLAR], BLOCK3_FACES_BOTTOM);
    CHECK(side.edge_width == EDGE_WIDTH && top.edge_width == TOP_EDGE_WIDTH && bottom.edge_width == EDGE_WIDTH);
    for (Uint32 f = 0; f < 6; f++) {
        if (f == 2 || f == 3) continue;   /* the four sides (+-x, +-z): v is up */
        const float upper = block3_edge_shade(&side, f, 0.5f, 0.98f), lower = block3_edge_shade(&side, f, 0.5f, 0.02f);
        CHECK(upper > 1.0f && lower < 1.0f && upper > lower);
        CHECK(block3_edge_shade(&side, f, 0.02f, 0.5f) < 1.0f && block3_edge_shade(&side, f, 0.98f, 0.5f) < 1.0f);
        CHECK(block3_edge_shade(&side, f, 0.5f, 0.5f) == 1.0f);
    }
    for (int e = 0; e < 4; e++) {   /* the four edges of the top (a light rim) and of the bottom (a dark one) */
        const float u = e == 0 ? 0.02f : e == 1 ? 0.98f : 0.5f, v = e == 2 ? 0.02f : e == 3 ? 0.98f : 0.5f;
        CHECK(block3_edge_shade(&top, 3, u, v) > 1.0f && block3_edge_shade(&bottom, 2, u, v) < 1.0f);
    }
    CHECK(block3_edge_shade(&top, 3, 0.5f, 0.5f) == 1.0f);
}

static void lab_face_looks_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("face_looks"), 1, LAB_TEST_TICKS);
    LabFaceLooks *s = LAB_AS(LabFaceLooks, &run.state);
    const Block3Grid *g = cgrid(s);
    REQUIRE(g->magic == BLOCK3_MAGIC);
    CHECK(g->columns_live == 1 && g->refused_cells == 0 && s->switches > 0);
    CHECK(block3_kinds_check(plain_kinds(), LAB_KIND_COUNT));
    int top = 0, side = 0;
    check_faces(g, KINDS, &top, &side);
    CHECK(top > 0 && side > 0);
    top = side = 0;
    check_faces(g, plain_kinds(), &top, &side);
    CHECK(top > 0 && side > 0);
    check_edges();
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(face_looks, LabFaceLooks, "FACE LOOKS", "A KIND WITH ITS OWN TOP, SIDES AND BOTTOM: TURF, A CRATE, LOGS, SHADED EDGES", "lit",
           lab_face_looks_check);
