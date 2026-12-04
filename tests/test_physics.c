/* =============================================================================
 * tests/test_physics.c: the engine's helpers that need no game and no window:
 * image lists and animation strips (render/art.h),
 * the height-map ground and its bodies (physics/ground.h), rooms of cells
 * (physics/tilemap.h), something spreading over a grid (physics/spread.h)
 * the point-to-segment distance (core/math.h)
 * and the 3D collision primitives (physics/collide3d.h)
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/ground.h"
#include "physics/landgen.h"
#include "physics/blocks.h"
#include "ui/hud.h"
#include "render/camera.h"
#include "input/input.h"
#include "physics/tilemap.h"
#include "physics/flow.h"
#include "core/tuning.h"
#include "ui/inventory.h"
#include "ui/menu.h"
#include "ui/speech.h"
#include "physics/mapgen.h"
#include "render/art.h"
#include "physics/spread.h"
#include "physics/aim3d.h"
#include "core/rng.h"
#include "physics/collide3d.h"

static const float WIDTH = 1920.0f, FLOOR = 900.0f;
static const float DT = 1.0f / 60.0f;

/* A body's numbers for these tests: feet 40 below its middle. */
static GroundBodyMove test_move(void)
{
    return (GroundBodyMove){ .gravity = 2400.0f, .max_fall = 1500.0f, .max_climb = 1.0f, .snap = 12.0f, .feet = 40.0f, .min_x = 30.0f, .max_x = WIDTH - 30.0f };
}

static void steps(GroundBody *b, const Ground *g, const GroundBodyMove *m, int count)
{
    for (int i = 0; i < count; i++) ground_body_step(b, g, m, DT);
}

static void test_ground_shape(void)
{
    Ground g;
    ground_flat(&g, WIDTH, FLOOR);
    CHECK(ground_y_at(&g, 0.0f) == FLOOR && ground_y_at(&g, 777.0f) == FLOOR && ground_y_at(&g, WIDTH) == FLOOR);
    CHECK(ground_y_at(&g, -500.0f) == FLOOR && ground_y_at(&g, WIDTH + 500.0f) == FLOOR);   /* past the ends: the end's height */
    /* A plateau 100 high from 800 to 1000 with ramps 200 wide. */
    ground_raise(&g, 800.0f, 1000.0f, 100.0f, 200.0f);
    CHECK(SDL_fabsf(ground_y_at(&g, 900.0f) - (FLOOR - 100.0f)) < 0.01f);   /* on top: 100 higher = a smaller y */
    CHECK(ground_y_at(&g, 400.0f) == FLOOR && ground_y_at(&g, 1400.0f) == FLOOR);   /* beyond the ramps: untouched */
    const float half_way = ground_y_at(&g, 700.0f);                         /* the middle of the left ramp */
    CHECK(half_way < FLOOR - 30.0f && half_way > FLOOR - 70.0f);
    /* The surface never jumps: between two points it is a straight line. */
    for (int i = 0; i < 640; i++) {
        const float x = (float)i * 3.0f;
        CHECK(SDL_fabsf(ground_y_at(&g, x + 3.0f) - ground_y_at(&g, x)) < 4.0f);
    }
    ground_raise(&g, 800.0f, 1000.0f, -100.0f, 200.0f);                     /* the same dug out again: flat */
    CHECK(SDL_fabsf(ground_y_at(&g, 900.0f) - FLOOR) < 0.01f);
}

static void test_falling_and_landing(void)
{
    Ground g;
    ground_flat(&g, WIDTH, FLOOR);
    GroundBodyMove m = test_move();
    GroundBody b = { .pos = { 500.0f, 200.0f } };
    ground_body_step(&b, &g, &m, DT);
    CHECK(!b.on_ground && b.vel.y > 0.0f && b.pos.y > 200.0f && b.prev_pos.y == 200.0f);
    float last_speed = 0.0f;
    for (int i = 0; i < 20; i++) {              /* it falls faster and faster... */
        last_speed = b.vel.y;
        ground_body_step(&b, &g, &m, DT);
        CHECK(b.vel.y > last_speed || b.on_ground);
    }
    steps(&b, &g, &m, 120);
    CHECK(b.on_ground && b.vel.y == 0.0f && b.pos.y == FLOOR - m.feet);   /* ...and stops with its feet on the surface */
    steps(&b, &g, &m, 600);
    CHECK(b.on_ground && b.pos.y == FLOOR - m.feet && b.pos.x == 500.0f);  /* standing still it stays put: no sinking, no drift */
    /* Never faster than max_fall, however far it falls. */
    GroundBody high = { .pos = { 500.0f, -50000.0f } };
    steps(&high, &g, &m, 300);
    CHECK(high.vel.y == m.max_fall);
    /* A jump: up it goes, then back to the same spot. */
    b.vel.y = -900.0f;
    ground_body_step(&b, &g, &m, DT);
    CHECK(!b.on_ground && b.pos.y < FLOOR - m.feet);
    float top = b.pos.y;
    for (int i = 0; i < 120 && !b.on_ground; i++) {
        ground_body_step(&b, &g, &m, DT);
        top = SDL_min(top, b.pos.y);
    }
    CHECK(b.on_ground && b.pos.y == FLOOR - m.feet && (FLOOR - m.feet) - top > 120.0f);
}

static void test_slopes(void)
{
    GroundBodyMove m = test_move();
    Ground g;
    /* A gentle hill (100 up over 300: at most 1 in 2): walked over, feet on the surface all the way. */
    ground_flat(&g, WIDTH, FLOOR);
    ground_raise(&g, 900.0f, 1000.0f, 100.0f, 300.0f);
    GroundBody b = { .pos = { 300.0f, FLOOR - m.feet }, .on_ground = true };
    bool always_on = true;
    for (int i = 0; i < 400 && b.pos.x < 1500.0f; i++) {
        b.vel.x = 300.0f;
        ground_body_step(&b, &g, &m, DT);
        always_on = always_on && b.on_ground && SDL_fabsf(b.pos.y + m.feet - ground_y_at(&g, b.pos.x)) < 0.01f;
    }
    CHECK(b.pos.x >= 1500.0f && always_on);

    /* A plateau with a steep side (150 up over 40): a wall when walked at... */
    ground_flat(&g, WIDTH, FLOOR);
    ground_raise(&g, 1000.0f, 1400.0f, 150.0f, 40.0f);
    b = (GroundBody){ .pos = { 700.0f, FLOOR - m.feet }, .on_ground = true };
    for (int i = 0; i < 300; i++) {
        b.vel.x = 300.0f;
        ground_body_step(&b, &g, &m, DT);
    }
    CHECK(b.pos.x < 1000.0f && b.on_ground && b.pos.y + m.feet > FLOOR - 40.0f);   /* stopped at its foot */
    /* ...but a jump gets onto it. */
    b.vel.y = -1000.0f;
    for (int i = 0; i < 300; i++) {
        b.vel.x = 300.0f;
        ground_body_step(&b, &g, &m, DT);
        if (b.pos.x > 1100.0f) break;
    }
    b.vel.x = 0.0f;                               /* stop there and let it settle */
    steps(&b, &g, &m, 120);
    CHECK(b.pos.x > 1000.0f && b.on_ground && SDL_fabsf(b.pos.y + m.feet - (FLOOR - 150.0f)) < 1.0f);
    /* Walking off the far side it falls (in the air for a while), then lands on the low ground. */
    bool was_in_air = false;
    for (int i = 0; i < 400 && b.pos.x < 1600.0f; i++) {
        b.vel.x = 300.0f;
        ground_body_step(&b, &g, &m, DT);
        was_in_air = was_in_air || !b.on_ground;
    }
    b.vel.x = 0.0f;
    steps(&b, &g, &m, 120);
    CHECK(was_in_air && b.on_ground && SDL_fabsf(b.pos.y + m.feet - FLOOR) < 0.01f);

    /* The stretch it may be in: never past min_x or max_x. */
    for (int i = 0; i < 600; i++) {
        b.vel.x = 900.0f;
        ground_body_step(&b, &g, &m, DT);
    }
    CHECK(b.pos.x == m.max_x);
    for (int i = 0; i < 1200; i++) {
        b.vel.x = -900.0f;
        b.vel.y = b.on_ground ? -1000.0f : b.vel.y;   /* hopping all the way back over the plateau */
        ground_body_step(&b, &g, &m, DT);
    }
    CHECK(b.pos.x == m.min_x);
}

/* core/math.h: the distance from a point to a segment (shots against things). */
static void test_segment_distance(void)
{
    const Vec2 a = { 0.0f, 0.0f }, b = { 10.0f, 0.0f };
    CHECK(segment_point_distance(a, b, vec2(5.0f, 3.0f)) == 3.0f);     /* beside the middle */
    CHECK(segment_point_distance(a, b, vec2(5.0f, 0.0f)) == 0.0f);     /* on it */
    CHECK(segment_point_distance(a, b, vec2(-4.0f, 3.0f)) == 5.0f);    /* past the start: the distance to the start (3-4-5) */
    CHECK(segment_point_distance(a, b, vec2(13.0f, -4.0f)) == 5.0f);   /* past the end */
    CHECK(segment_point_distance(a, a, vec2(3.0f, 4.0f)) == 5.0f);     /* a segment of no length is a point */
}

/* physics/tilemap.h: a room of cells, seen from above. */
static void test_tilemap(void)
{
    /* 8 x 5 cells of 100 units, its top-left corner at (50, 20):
     *   a pillar at column 4, row 2; the player's mark at column 2, row 2. */
    static const char *const ROOM[] = {
        "########",
        "#......#",
        "#.P.#..#",
        "#......#",
        "########",
    };
    Tilemap m;
    CHECK(tilemap_from_text(&m, ROOM, 5, 100.0f, vec2(50.0f, 20.0f)) && m.cols == 8 && m.rows == 5);
    /* Walls, floor, and the outside (solid, so nothing leaves the map). */
    CHECK(tilemap_solid_at(&m, vec2(60.0f, 30.0f)) && !tilemap_solid_at(&m, vec2(160.0f, 130.0f)));
    CHECK(tilemap_solid_at(&m, vec2(500.0f, 270.0f)) && tilemap_solid_at(&m, vec2(-5.0f, 100.0f)) && tilemap_solid_at(&m, vec2(100.0f, 9999.0f)));
    Vec2 start = { 0 };
    CHECK(tilemap_find(&m, 'P', &start) && start.x == 300.0f && start.y == 270.0f && !tilemap_find(&m, 'Z', &start));
    CHECK(tilemap_cell_center(&m, 0, 0).x == 100.0f && tilemap_cell_center(&m, 0, 0).y == 70.0f);
    /* A thing of half-size 30 walks right from the mark: the pillar stops it, flush against it. */
    Vec2 p = start;
    for (int i = 0; i < 100; i++) p = tilemap_move(&m, p, 30.0f, vec2(7.0f, 0.0f));
    CHECK(p.x > 400.0f && p.x <= 420.0f && p.y == start.y && !tilemap_box_blocked(&m, p, 30.0f));
    /* Pushing into the pillar at a slant, it slides down along it and on past it. */
    for (int i = 0; i < 100; i++) p = tilemap_move(&m, p, 30.0f, vec2(7.0f, 7.0f));
    CHECK(p.x > 550.0f && p.y > 300.0f && !tilemap_box_blocked(&m, p, 30.0f));
    /* It ends in the bottom-right corner of the floor and never enters a wall. */
    CHECK(p.x <= 720.0f && p.y <= 390.0f);
    /* Paths: across open floor is clear; through the pillar, or out through a wall, is blocked. */
    CHECK(!tilemap_path_blocked(&m, vec2(160.0f, 170.0f), vec2(740.0f, 170.0f)));
    CHECK(tilemap_path_blocked(&m, vec2(300.0f, 270.0f), vec2(700.0f, 270.0f)));
    CHECK(tilemap_path_blocked(&m, vec2(300.0f, 270.0f), vec2(300.0f, -200.0f)));
    /* A map that doesn't fit, or with ragged rows, is refused. */
    static const char *const RAGGED[] = { "####", "#.#" };
    CHECK(!tilemap_from_text(&m, RAGGED, 2, 100.0f, vec2(0.0f, 0.0f)) && m.cols == 0);
    CHECK(!tilemap_from_text(&m, ROOM, TILEMAP_ROWS_MAX + 1, 100.0f, vec2(0.0f, 0.0f)));
}

/* render/art.h: the parts that need no GPU. */
static void test_art(void)
{
    /* With no Art at all (as in every headless test) there is no picture: the caller draws vectors. */
    CHECK(art_get(NULL, ART_ICON_KILL) == NULL && art_dot(NULL) == NULL);
    /* An Art whose files were not found: still no picture, and never a crash. */
    static Art empty;   /* static: zeroed, and big (a texture per image) */
    empty.sprites_enabled = true;
    for (int i = 0; i < ART_COUNT; i++) CHECK(art_get(&empty, (ArtId)i) == NULL);
    CHECK(art_get(&empty, ART_COUNT) == NULL && art_get(&empty, (ArtId)-1) == NULL);
    /* Every image but the dot has a path under assets/, ending in .png; the icons keep their order. */
    for (int i = 0; i < ART_COUNT; i++) {
        const char *path = art_path((ArtId)i);
        if (i == ART_DOT) { CHECK(path == NULL); continue; }
        CHECK(path != NULL && SDL_strncmp(path, "assets/", 7) == 0 && SDL_strstr(path, ".png") != NULL);
    }
    CHECK(ART_ICON_SHIP - ART_ICON_KILL == 9 && art_path(ART_COUNT) == NULL);
    /* Animation strips: 4 frames at 10 a second. */
    CHECK(art_strip_frame(0.0f, 4, 10.0f, true) == 0 && art_strip_frame(0.05f, 4, 10.0f, true) == 0);
    CHECK(art_strip_frame(0.15f, 4, 10.0f, true) == 1 && art_strip_frame(0.35f, 4, 10.0f, true) == 3);
    CHECK(art_strip_frame(0.45f, 4, 10.0f, true) == 0);    /* looping: round again */
    CHECK(art_strip_frame(0.45f, 4, 10.0f, false) == 3 && art_strip_frame(99.0f, 4, 10.0f, false) == 3);   /* not looping: it stops on the last */
    CHECK(art_strip_frame(5.0f, 1, 10.0f, true) == 0 && art_strip_frame(-1.0f, 4, 10.0f, true) == 0 && art_strip_frame(1.0f, 4, 0.0f, true) == 0);
    for (int i = 0; i < 1000; i++) {                       /* never outside the strip */
        const int f = art_strip_frame((float)i * 0.037f, 6, 12.0f, true);
        CHECK(f >= 0 && f < 6);
    }
}

/* physics/ground.h: water, bridges, and sliding the window. */
static void test_water_and_bridges(void)
{
    GroundBodyMove m = test_move();
    m.max_x = 100000.0f;
    Ground g;
    ground_init(&g, 20.0f, 0.0f, FLOOR, 30.0f);              /* points 20 apart: the window is 5120 long */
    CHECK(ground_min_x(&g) == 0.0f && ground_max_x(&g) == 5120.0f && g.water_y == FLOOR + 30.0f);
    /* A pool from 1000 to 1200: nothing to stand on in between, the banks untouched. */
    ground_water(&g, 1000.0f, 1200.0f, 300.0f);
    CHECK(ground_kind_at(&g, 900.0f) == GROUND_LAND && ground_kind_at(&g, 1100.0f) == GROUND_WATER && ground_kind_at(&g, 1300.0f) == GROUND_LAND);
    CHECK(ground_y_at(&g, 1000.0f) == FLOOR && ground_y_at(&g, 1200.0f) == FLOOR && ground_y_at(&g, 1100.0f) > g.water_y + 200.0f);
    CHECK(ground_kind_at(&g, -50.0f) == GROUND_LAND && ground_kind_at(&g, 99999.0f) == GROUND_LAND);   /* outside the window */
    /* Walking into it: off the bank, into the air, and under the surface. */
    GroundBody b = { .pos = { 800.0f, FLOOR - m.feet }, .on_ground = true };
    bool fell = false;
    for (int i = 0; i < 200 && !b.in_water; i++) {
        b.vel.x = 300.0f;
        ground_body_step(&b, &g, &m, DT);
        fell = fell || !b.on_ground;
    }
    CHECK(b.in_water && fell && b.pos.x > 1000.0f && b.pos.x < 1200.0f && b.pos.y + m.feet > g.water_y);
    /* A running jump clears it and never touches the water. */
    b = (GroundBody){ .pos = { 800.0f, FLOOR - m.feet }, .on_ground = true };
    bool wet = false;
    for (int i = 0; i < 400 && b.pos.x < 1400.0f; i++) {
        b.vel.x = 420.0f;
        if (b.on_ground && b.pos.x > 960.0f && b.pos.x < 1000.0f) b.vel.y = -1000.0f;   /* jump from the edge of the bank */
        ground_body_step(&b, &g, &m, DT);
        wet = wet || b.in_water;
    }
    CHECK(!wet && b.pos.x >= 1400.0f && b.on_ground);
    /* A bridge over the same pool: walked straight across, dry, on the deck. */
    ground_bridge(&g, 1000.0f, 1200.0f);
    CHECK(ground_kind_at(&g, 1100.0f) == GROUND_BRIDGE && ground_y_at(&g, 1100.0f) == FLOOR);
    b = (GroundBody){ .pos = { 800.0f, FLOOR - m.feet }, .on_ground = true };
    bool always_on = true;
    for (int i = 0; i < 400 && b.pos.x < 1400.0f; i++) {
        b.vel.x = 300.0f;
        ground_body_step(&b, &g, &m, DT);
        always_on = always_on && b.on_ground && !b.in_water;
    }
    CHECK(always_on && b.pos.x >= 1400.0f);
    /* Sliding the window right by 50 points: the world stays where it was, the new end is flat land. */
    const float before = ground_y_at(&g, 1100.0f);
    ground_shift(&g, 50);
    CHECK(ground_min_x(&g) == 1000.0f && ground_max_x(&g) == 6120.0f);
    CHECK(ground_y_at(&g, 1100.0f) == before && ground_kind_at(&g, 1100.0f) == GROUND_BRIDGE && ground_kind_at(&g, 6000.0f) == GROUND_LAND);
    CHECK(ground_y_at(&g, 6000.0f) == FLOOR);
    ground_shift(&g, -50);                                   /* and back: what left on the left is flat land now */
    CHECK(ground_min_x(&g) == 0.0f && ground_kind_at(&g, 1100.0f) == GROUND_BRIDGE && ground_y_at(&g, 500.0f) == FLOOR);
}

/* The widest pool and the tallest plateau in a window (0 if none). */
static void measure(const Ground *g, const LandRules *rules, float *widest_pool, float *tallest)
{
    float run = 0.0f;
    *widest_pool = *tallest = 0.0f;
    for (int i = 0; i + 1 < GROUND_POINTS; i++) {
        run = g->kind[i] == GROUND_WATER ? run + g->spacing : 0.0f;
        *widest_pool = SDL_max(*widest_pool, run);
        if (g->kind[i] != GROUND_WATER) *tallest = SDL_max(*tallest, rules->base_y - g->y[i]);
    }
}

/* physics/landgen.h: land made up chunk by chunk. */
static void test_landgen(void)
{
    const LandRules rules = { .seed = 77, .base_y = FLOOR, .hill_height = 110.0f, .plateau_height = 150.0f, .gap_width = 200.0f, .water_depth = 300.0f,
                              .flat_weight = 1.0f, .hill_weight = 2.0f, .plateau_weight = 2.0f, .pool_weight = 2.0f, .bridge_chance = 0.5f };
    static Ground a, b;
    ground_init(&a, 20.0f, 0.0f, FLOOR, 30.0f);
    land_fill(&a, &rules, 0);
    const float chunk_w = 20.0f * (float)LAND_CHUNK;
    CHECK(land_chunk_at(&a, 0.0f) == 0 && land_chunk_at(&a, chunk_w + 1.0f) == 1 && land_chunk_at(&a, -1.0f) == -1);
    /* The start of the world is flat; every chunk begins and ends at the base height, on land. */
    CHECK(land_chunk_feature(&rules, 0) == LAND_FLAT);
    for (int i = 0; i <= LAND_CHUNK; i++) CHECK(a.y[i] == FLOOR);
    for (int c = 0; c <= LAND_WINDOW_CHUNKS; c++) CHECK(a.y[c * LAND_CHUNK] == FLOOR);
    for (int c = 0; c < LAND_WINDOW_CHUNKS; c++) CHECK(a.kind[c * LAND_CHUNK] == GROUND_LAND && a.kind[(c + 1) * LAND_CHUNK - 1] == GROUND_LAND);
    /* Walking the window far to the right, chunk by chunk: every kind of feature turns up,
     * and none is ever too wide or too tall to get past. */
    int seen[5] = { 0 };
    for (long c = 0; c < 400; c++) seen[land_chunk_feature(&rules, c)]++;
    CHECK(seen[LAND_FLAT] > 0 && seen[LAND_HILL] > 0 && seen[LAND_PLATEAU] > 0 && seen[LAND_POOL] > 0 && seen[LAND_BRIDGED_POOL] > 0);
    bool moved = false;
    /* Counted in half chunks, an int: a float counter that is added to may
     * drift (not here: every step is a whole number), so tidy wants an int. */
    for (int half = 0; half < 800; half++) {
        const float x = (float)half * chunk_w * 0.5f;
        moved = land_follow(&a, &rules, x) || moved;
        float pool, tall;
        measure(&a, &rules, &pool, &tall);
        CHECK(pool <= rules.gap_width + 0.01f && tall <= SDL_max(rules.hill_height, rules.plateau_height) + 0.01f);
        CHECK(x >= ground_min_x(&a) + chunk_w * 2.0f || ground_min_x(&a) == 0.0f);   /* the focus stays well inside the window... */
        CHECK(x <= ground_max_x(&a) - chunk_w * 2.0f);
    }
    CHECK(moved && ground_min_x(&a) > 300.0f * chunk_w);
    /* The same land whichever way you come to it: a fresh window put straight there matches,
     * point for point, the one that slid all the way. And another seed gives other land. */
    ground_init(&b, 20.0f, 0.0f, FLOOR, 30.0f);
    land_fill(&b, &rules, land_chunk_at(&a, ground_min_x(&a) + 1.0f));
    CHECK(ground_min_x(&b) == ground_min_x(&a) && same_bytes(a.y, b.y, sizeof a.y) && same_bytes(a.kind, b.kind, sizeof a.kind - 1));
    for (int half = 800; half > 0; half--) land_follow(&a, &rules, (float)half * chunk_w * 0.5f);   /* the same steps, back */
    land_fill(&b, &rules, 0);
    CHECK(ground_min_x(&a) == 0.0f && same_bytes(a.y, b.y, sizeof a.y));        /* ...and walking back finds the start as it was */
    LandRules other = rules;
    other.seed = 78;
    land_fill(&b, &other, 0);
    CHECK(!same_bytes(a.y, b.y, sizeof a.y));
    /* No weights at all: flat land everywhere. */
    const LandRules flat = { .seed = 1, .base_y = FLOOR };
    land_fill(&b, &flat, 40);
    for (int i = 0; i < GROUND_POINTS; i++) CHECK(b.y[i] == FLOOR);
}

/* render/camera.h: the arithmetic (drawing needs a window). */
static void test_camera(void)
{
    Camera c;
    camera_init(&c, vec2(5000.0f, 540.0f));
    Vec2 tl, br;
    camera_view(&c, &tl, &br);
    CHECK(tl.x == 4040.0f && br.x == 5960.0f && tl.y == 0.0f && br.y == 1080.0f);   /* a 1920 x 1080 view round its place */
    /* World <-> screen: its own place is the middle of the screen, and the two undo each other. */
    Vec2 s = camera_to_screen(&c, vec2(5000.0f, 540.0f));
    CHECK(s.x == 960.0f && s.y == 540.0f);
    s = camera_to_screen(&c, vec2(5100.0f, 500.0f));
    Vec2 back = camera_to_world(&c, s);
    CHECK(s.x == 1060.0f && s.y == 500.0f && back.x == 5100.0f && back.y == 500.0f);
    /* Zoomed out to half size it shows twice as much, and the mouse still finds the right place. */
    c.zoom = 0.5f;
    camera_view(&c, &tl, &br);
    CHECK(tl.x == 3080.0f && br.x == 6920.0f);
    back = camera_to_world(&c, camera_to_screen(&c, vec2(6000.0f, 100.0f)));
    CHECK(SDL_fabsf(back.x - 6000.0f) < 0.01f && SDL_fabsf(back.y - 100.0f) < 0.01f);
    c.zoom = 1.0f;
    /* Following: closer every tick, never past the target; a rate x dt of 1 goes straight there. */
    float gap = 1000.0f;
    for (int i = 0; i < 120; i++) {
        camera_follow(&c, vec2(6000.0f, 540.0f), 5.0f, DT);
        CHECK(6000.0f - c.pos.x < gap && c.pos.x <= 6000.0f && c.prev_pos.x < c.pos.x);
        gap = 6000.0f - c.pos.x;
    }
    CHECK(gap < 1.0f);
    camera_follow(&c, vec2(100.0f, 540.0f), 60.0f, DT);
    CHECK(c.pos.x == 100.0f);
    /* Clamped to a world from 0 to 10000 wide and one screen tall: the view never shows outside it. */
    camera_clamp(&c, vec2(0.0f, 0.0f), vec2(10000.0f, 1080.0f));
    CHECK(c.pos.x == 960.0f && c.pos.y == 540.0f);
    c.pos.x = 99999.0f;
    camera_clamp(&c, vec2(0.0f, 0.0f), vec2(10000.0f, 1080.0f));
    CHECK(c.pos.x == 10000.0f - 960.0f);
    camera_clamp(&c, vec2(0.0f, 0.0f), vec2(800.0f, 1080.0f));               /* a world narrower than the view: centred */
    CHECK(c.pos.x == 400.0f);
}

/* input/input.h: the mouse. */
static void test_mouse(void)
{
    static Input in;   /* static: zeroed */
    input_set_mouse(&in, 500.0f, 300.0f, false, false, false);
    CHECK(!in.mouse_moved && !in.mouse_seen && in.mouse_x == 500.0f);        /* the first report only says where it is */
    input_set_mouse(&in, 500.0f, 300.0f, false, false, false);
    CHECK(!in.mouse_moved && !in.mouse_seen);
    input_set_mouse(&in, 520.0f, 300.0f, false, false, false);
    CHECK(in.mouse_moved && in.mouse_seen && in.mouse_x == 520.0f);
    input_set_mouse(&in, 520.0f, 300.0f, true, false, false);                /* the left button goes down: one fresh press */
    CHECK(!in.mouse_moved && in.mouse_down[INPUT_MOUSE_LEFT] && in.mouse_pressed[INPUT_MOUSE_LEFT] && !in.mouse_down[INPUT_MOUSE_RIGHT]);
    input_set_mouse(&in, 520.0f, 300.0f, true, true, false);                 /* held: no new press; the right one is new */
    CHECK(in.mouse_down[INPUT_MOUSE_LEFT] && !in.mouse_pressed[INPUT_MOUSE_LEFT] && in.mouse_pressed[INPUT_MOUSE_RIGHT]);
    input_set_mouse(&in, 520.0f, 300.0f, false, false, false);
    CHECK(!in.mouse_down[INPUT_MOUSE_LEFT] && !in.mouse_pressed[INPUT_MOUSE_LEFT] && in.mouse_was_down[INPUT_MOUSE_LEFT]);
}

/* physics/blocks.h: solid boxes placed in the world. */
static void test_blocks(void)
{
    GroundBodyMove m = test_move();
    Ground g;
    ground_flat(&g, WIDTH, FLOOR);
    static Blocks blocks;   /* static: zeroed, and too big for the stack to be comfortable */
    blocks_clear(&blocks);
    /* A crate 80 wide and 80 tall standing on the land at x = 1000, and a platform floating at x = 1400. */
    const int crate = blocks_add(&blocks, vec2(1000.0f, FLOOR - 40.0f), vec2(40.0f, 40.0f), 1, 7);
    const int ledge = blocks_add(&blocks, vec2(1400.0f, FLOOR - 220.0f), vec2(100.0f, 10.0f), 2, 0);
    CHECK(crate == 0 && ledge == 1 && blocks_count(&blocks) == 2 && blocks.items[crate].kind == 1 && blocks.items[crate].tag == 7);
    CHECK(blocks_at(&blocks, vec2(1010.0f, FLOOR - 50.0f)) == crate && blocks_at(&blocks, vec2(1100.0f, FLOOR - 50.0f)) == -1);
    /* Walking at the crate: stopped at its side, never inside it. */
    GroundBody b = { .pos = { 700.0f, FLOOR - m.feet }, .on_ground = true };
    for (int i = 0; i < 200; i++) {
        b.vel.x = 300.0f;
        ground_body_step(&b, &g, &m, DT);
        blocks_collide(&blocks, &b, 20.0f, 40.0f, m.feet);
        CHECK(blocks_at(&blocks, b.pos) == -1);
    }
    CHECK(b.pos.x == 1000.0f - 40.0f - 20.0f && b.on_ground);
    /* A jump onto it: he stands on its top, 80 above the land, and can jump again from there. */
    b.vel.y = -1000.0f;
    bool stood = false;
    for (int i = 0; i < 90; i++) {
        b.vel.x = b.pos.x < 995.0f ? 300.0f : 0.0f;
        ground_body_step(&b, &g, &m, DT);
        blocks_collide(&blocks, &b, 20.0f, 40.0f, m.feet);
    }
    stood = b.on_ground && SDL_fabsf(b.pos.y + m.feet - (FLOOR - 80.0f)) < 0.01f;
    CHECK(stood && b.pos.x > 960.0f && b.pos.x < 1040.0f);
    for (int i = 0; i < 30; i++) {                 /* standing still on it: it stays put */
        ground_body_step(&b, &g, &m, DT);
        blocks_collide(&blocks, &b, 20.0f, 40.0f, m.feet);
        CHECK(b.on_ground && SDL_fabsf(b.pos.y + m.feet - (FLOOR - 80.0f)) < 0.01f);
    }
    /* Under the platform, jumping straight up: he bumps his head and comes down again. */
    b = (GroundBody){ .pos = { 1400.0f, FLOOR - m.feet }, .on_ground = true, .vel = { 0.0f, -1000.0f } };
    float top = b.pos.y;
    for (int i = 0; i < 90; i++) {
        ground_body_step(&b, &g, &m, DT);
        blocks_collide(&blocks, &b, 20.0f, 40.0f, m.feet);
        top = SDL_min(top, b.pos.y);
    }
    CHECK(top - 40.0f >= FLOOR - 210.0f - 0.01f && b.on_ground && b.pos.y == FLOOR - m.feet);   /* his head never went above its underside */
    /* A path: one that crosses a block finds it; one over the crate and under the platform finds nothing. */
    CHECK(blocks_on_path(&blocks, vec2(800.0f, FLOOR - 40.0f), vec2(1600.0f, FLOOR - 40.0f)) == crate);
    CHECK(blocks_on_path(&blocks, vec2(1600.0f, FLOOR - 220.0f), vec2(1200.0f, FLOOR - 220.0f)) == ledge);
    /* Two blocks on one path: the one reached FIRST is found, whichever way the path runs. */
    const int far_crate = blocks_add(&blocks, vec2(1200.0f, FLOOR - 40.0f), vec2(40.0f, 40.0f), 1, 0);
    CHECK(blocks_on_path(&blocks, vec2(800.0f, FLOOR - 40.0f), vec2(1600.0f, FLOOR - 40.0f)) == crate);
    CHECK(blocks_on_path(&blocks, vec2(1600.0f, FLOOR - 40.0f), vec2(800.0f, FLOOR - 40.0f)) == far_crate);
    blocks_remove(&blocks, far_crate);
    CHECK(blocks_on_path(&blocks, vec2(800.0f, FLOOR - 120.0f), vec2(1200.0f, FLOOR - 120.0f)) == -1);
    CHECK(blocks_on_path(&blocks, vec2(1000.0f, 0.0f), vec2(1000.0f, FLOOR)) == crate);   /* straight down onto it */
    /* Taken out, it is gone: nothing in the way any more. */
    blocks_remove(&blocks, crate);
    CHECK(blocks_count(&blocks) == 1 && blocks_at(&blocks, vec2(1000.0f, FLOOR - 40.0f)) == -1);
    CHECK(blocks_on_path(&blocks, vec2(800.0f, FLOOR - 40.0f), vec2(1200.0f, FLOOR - 40.0f)) == -1);
    blocks_remove(&blocks, 9999);                  /* an index out of range: nothing happens */
    /* The pool is BLOCK_MAX big: one more than that is refused. */
    blocks_clear(&blocks);
    for (int i = 0; i < BLOCK_MAX; i++) CHECK(blocks_add(&blocks, vec2((float)i, 0.0f), vec2(1.0f, 1.0f), 0, 0) == i);
    CHECK(blocks_add(&blocks, vec2(0.0f, 0.0f), vec2(1.0f, 1.0f), 0, 0) == -1);
}

/* ui/hud.h: the nine anchors. */
static void test_hud(void)
{
    Vec2 p = hud_place(HUD_TOP_LEFT, 30.0f, 20.0f);
    CHECK(p.x == 30.0f && p.y == 20.0f && hud_align(HUD_TOP_LEFT) == FONT_ALIGN_LEFT);
    p = hud_place(HUD_TOP_RIGHT, 30.0f, 20.0f);
    CHECK(p.x == 1890.0f && p.y == 20.0f && hud_align(HUD_TOP_RIGHT) == FONT_ALIGN_RIGHT);
    p = hud_place(HUD_BOTTOM_CENTRE, 30.0f, 20.0f);
    CHECK(p.x == 960.0f && p.y == 1060.0f && hud_align(HUD_BOTTOM_CENTRE) == FONT_ALIGN_CENTER);
    p = hud_place(HUD_CENTRE, 30.0f, 20.0f);
    CHECK(p.x == 960.0f && p.y == 540.0f);
    p = hud_place(HUD_MIDDLE_RIGHT, 30.0f, 20.0f);
    CHECK(p.x == 1890.0f && p.y == 540.0f);
    /* NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange): a value outside the enum, on purpose */
    p = hud_place((HudAnchor)99, 30.0f, 20.0f);    /* out of range: the top-left */
    CHECK(p.x == 30.0f && p.y == 20.0f);
    for (int a = 0; a < HUD_ANCHOR_COUNT; a++) {   /* every anchor is on the screen */
        p = hud_place((HudAnchor)a, 30.0f, 20.0f);
        CHECK(p.x >= 0.0f && p.x <= 1920.0f && p.y >= 0.0f && p.y <= 1080.0f);
    }
}

/* physics/tilemap.h (changing a map) and physics/flow.h (finding the way). */
static void test_flow(void)
{
    /* A wall down the middle with one gap at the bottom: from the left side
     * the only way to the right side is round through the gap. */
    static const char *const ROOM[] = {
        "#########",
        "#...#...#",
        "#...#...#",
        "#...#...#",
        "#.......#",
        "#########",
    };
    static Tilemap m;       /* static: a Tilemap is 9 KB now, a FlowField 18 KB */
    static FlowField f;
    CHECK(tilemap_from_text(&m, ROOM, 6, 100.0f, vec2(0.0f, 0.0f)));
    CHECK(tilemap_get(&m, 4, 1) == '#' && tilemap_get(&m, 1, 1) == '.' && tilemap_get(&m, -1, 0) == '#' && tilemap_get(&m, 0, 99) == '#');
    int col = -1, row = -1;
    CHECK(tilemap_cell_at(&m, vec2(250.0f, 150.0f), &col, &row) && col == 2 && row == 1 && !tilemap_cell_at(&m, vec2(-5.0f, 5.0f), &col, &row));
    /* To the top-right room (cell 6, 1) from beside the wall on the other side (cell 3, 1): down 3, across 3, up 3 = 9 steps. */
    const Vec2 target = tilemap_cell_center(&m, 6, 1), from = tilemap_cell_center(&m, 3, 1);
    flow_build(&f, &m, target);
    CHECK(f.valid && flow_steps(&f, &m, target) == 0 && flow_steps(&f, &m, from) == 9);
    CHECK(flow_steps(&f, &m, tilemap_cell_center(&m, 4, 1)) == FLOW_UNREACHABLE);     /* inside the wall */
    /* The first move is DOWN (away from the target as the crow flies), and following the field gets there. */
    Vec2 way = flow_direction(&f, &m, from);
    CHECK(way.x == 0.0f && way.y == 1.0f);
    Vec2 p = from;
    int moves = 0;
    while (flow_steps(&f, &m, p) > 0 && moves < 2000) {
        p = tilemap_move(&m, p, 30.0f, vec2_scale(flow_direction(&f, &m, p), 7.0f));
        CHECK(!tilemap_box_blocked(&m, p, 30.0f));
        moves++;
    }
    CHECK(flow_steps(&f, &m, p) == 0 && moves < 400);
    way = flow_direction(&f, &m, p);
    CHECK(way.x == 0.0f && way.y == 0.0f);                                            /* there: nowhere to go */
    /* Changing the map: knock a hole in the wall and the way is 4 steps; wall the gap up as well and block the hole: unreachable. */
    tilemap_set(&m, 4, 1, '.');
    flow_build(&f, &m, target);
    CHECK(flow_steps(&f, &m, from) == 3 && flow_direction(&f, &m, from).x == 1.0f);
    tilemap_set(&m, 4, 1, '#');
    tilemap_set(&m, 4, 4, '#');
    flow_build(&f, &m, target);
    CHECK(flow_steps(&f, &m, from) == FLOW_UNREACHABLE && flow_direction(&f, &m, from).x == 0.0f);
    flow_build(&f, &m, vec2(50.0f, 50.0f));                                           /* a target inside a wall: no field */
    CHECK(!f.valid && flow_steps(&f, &m, from) == FLOW_UNREACHABLE);
    /* A blank map: all one thing, cut to the biggest size there is. */
    tilemap_blank(&m, 9999, 9999, 60.0f, vec2(0.0f, 0.0f), '.');
    CHECK(m.cols == TILEMAP_COLS_MAX && m.rows == TILEMAP_ROWS_MAX && tilemap_get(&m, TILEMAP_COLS_MAX - 1, TILEMAP_ROWS_MAX - 1) == '.');
}

/* physics/mapgen.h: rooms and corridors from a seed. */
static void test_mapgen(void)
{
    static Tilemap a, b;
    static FlowField f;
    MapRoom rooms[MAP_ROOMS_MAX], other[MAP_ROOMS_MAX];
    for (Uint64 seed = 1; seed <= 20; seed++) {
        const MapRules rules = { .seed = seed, .cols = 64, .rows = 36, .rooms = 10, .room_min = 5, .room_max = 11, .corridor = 2 };
        const int count = map_generate(&a, &rules, 60.0f, vec2(0.0f, 0.0f), rooms);
        CHECK(count >= 3 && count <= 10 && a.cols == 64 && a.rows == 36);
        /* Walled in all round; every room open floor, inside the map, the size asked for. */
        for (int c = 0; c < a.cols; c++) CHECK(tilemap_get(&a, c, 0) == '#' && tilemap_get(&a, c, a.rows - 1) == '#');
        for (int r = 0; r < a.rows; r++) CHECK(tilemap_get(&a, 0, r) == '#' && tilemap_get(&a, a.cols - 1, r) == '#');
        for (int i = 0; i < count; i++) {
            CHECK(rooms[i].cols >= 5 && rooms[i].cols <= 11 && rooms[i].rows >= 5 && rooms[i].rows <= 11);
            CHECK(rooms[i].col >= 1 && rooms[i].row >= 1 && rooms[i].col + rooms[i].cols <= a.cols - 1 && rooms[i].row + rooms[i].rows <= a.rows - 1);
            CHECK(!tilemap_solid_at(&a, map_room_center(&a, &rooms[i])));
        }
        /* Every room can be reached from the first. */
        flow_build(&f, &a, map_room_center(&a, &rooms[0]));
        for (int i = 0; i < count; i++) CHECK(flow_steps(&f, &a, map_room_center(&a, &rooms[i])) != FLOW_UNREACHABLE);
        /* The same seed is the same map, cell for cell; another seed is another map. */
        CHECK(map_generate(&b, &rules, 60.0f, vec2(0.0f, 0.0f), other) == count && SDL_memcmp(a.cells, b.cells, sizeof a.cells) == 0);
        MapRules next = rules;
        next.seed = seed + 1000;
        map_generate(&b, &next, 60.0f, vec2(0.0f, 0.0f), other);
        CHECK(SDL_memcmp(a.cells, b.cells, sizeof a.cells) != 0);
    }
    /* Rules that leave no room for rooms still give a map with one. */
    const MapRules tiny = { .seed = 5, .cols = 6, .rows = 5, .rooms = 8, .room_min = 9, .room_max = 12, .corridor = 1 };
    CHECK(map_generate(&a, &tiny, 60.0f, vec2(0.0f, 0.0f), rooms) >= 1 && !tilemap_solid_at(&a, map_room_center(&a, &rooms[0])));
}

/* ui/inventory.h, ui/speech.h and the mouse in ui/menu.h. */
static void test_point_and_click(void)
{
    enum { KEY = 3, ROPE = 7 };
    Inventory inv;
    inventory_clear(&inv);
    CHECK(inv.count == 0 && inv.selected == -1 && !inventory_remove(&inv, KEY) && inventory_count_of(&inv, KEY) == 0);
    CHECK(inventory_add(&inv, KEY) && inventory_add(&inv, ROPE) && inventory_add(&inv, KEY) && inv.count == 3 && inventory_count_of(&inv, KEY) == 2);
    inv.selected = 1;
    CHECK(inventory_remove(&inv, KEY) && inv.count == 2 && inv.items[0] == ROPE && inv.items[1] == KEY && inv.selected == -1);   /* the rest close up; the hand is emptied */
    while (inventory_add(&inv, ROPE)) { }
    CHECK(inv.count == INVENTORY_MAX && !inventory_add(&inv, KEY));
    /* The bar: 4 slots of 80 with 10 between, growing in from each kind of anchor. */
    InventoryBar bar = { .anchor = HUD_BOTTOM_LEFT, .margin_x = 20.0f, .margin_y = 20.0f, .slot = 80.0f, .gap = 10.0f, .slots = 4 };
    Vec2 c = inventory_slot_center(&bar, 0);
    CHECK(c.x == 60.0f && c.y == (float)GAME_HEIGHT - 60.0f && inventory_slot_center(&bar, 1).x == 150.0f);
    CHECK(inventory_slot_at(&bar, vec2(61.0f, (float)GAME_HEIGHT - 30.0f)) == 0 && inventory_slot_at(&bar, vec2(330.0f, (float)GAME_HEIGHT - 60.0f)) == 3);
    CHECK(inventory_slot_at(&bar, vec2(105.0f, (float)GAME_HEIGHT - 60.0f)) == -1 && inventory_slot_at(&bar, vec2(60.0f, (float)GAME_HEIGHT - 150.0f)) == -1);   /* the gap; above the row */
    bar.anchor = HUD_TOP_RIGHT;
    c = inventory_slot_center(&bar, 3);
    CHECK(c.x == (float)GAME_WIDTH - 60.0f && c.y == 60.0f);
    bar.anchor = HUD_BOTTOM_CENTRE;
    CHECK(SDL_fabsf((inventory_slot_center(&bar, 1).x + inventory_slot_center(&bar, 2).x) * 0.5f - (float)GAME_WIDTH * 0.5f) < 0.01f);

    /* A line said for two seconds; a long one is cut, never overrun. */
    Speech s = { 0 };
    CHECK(!speech_active(&s));
    speech_say(&s, "LOCKED", 2.0f);
    CHECK(speech_active(&s) && strcmp(s.text, "LOCKED") == 0);
    for (int t = 0; t < 119; t++) speech_update(&s, 1.0f / 60.0f);
    CHECK(speech_active(&s));
    for (int t = 0; t < 3; t++) speech_update(&s, 1.0f / 60.0f);
    CHECK(!speech_active(&s) && s.time_left == 0.0f);
    char big[200];
    memset(big, 'A', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    speech_say(&s, big, 1.0f);
    CHECK(strlen(s.text) == SPEECH_TEXT_MAX - 1);
    speech_say(&s, "", 1.0f);
    CHECK(!speech_active(&s));

    /* A menu of 4 rows from y = 400: the mouse selects, clicks and goes back; a menu never told where it is ignores it. */
    Menu m = { 0 };
    Input in;
    memset(&in, 0, sizeof in);
    menu_init(&m, 4, 0);
    const float row = tune.menu_row_height, mid = tune.menu_text_size * 0.5f, cx = (float)GAME_WIDTH * 0.5f;
    input_set_mouse(&in, cx + 5.0f, 400.0f + mid + row * 2.0f, false, false, false);
    input_set_mouse(&in, cx, 400.0f + mid + row * 2.0f, false, false, false);      /* moved onto row 2 */
    CHECK(in.mouse_seen && in.mouse_moved && menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_NONE && m.selected == 0);
    menu_set_area(&m, 400.0f, 0.0f);
    /* The menu has just opened with the pointer lying on row 2: a nudge selects nothing; a real move does. */
    CHECK(menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_NONE && m.selected == 0);
    input_set_mouse(&in, cx + 1.0f, 400.0f + mid + row * 2.0f, false, false, false);
    CHECK(in.mouse_moved && menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_NONE && m.selected == 0);
    input_set_mouse(&in, cx + MENU_MOUSE_WAKE + 1.0f, 400.0f + mid + row * 2.0f, false, false, false);
    CHECK(menu_row_at(&m, cx, 400.0f + mid) == 0 && menu_row_at(&m, cx, 400.0f + mid + row * 3.0f) == 3);
    CHECK(menu_row_at(&m, cx, 400.0f + mid + row * 4.0f) == -1 && menu_row_at(&m, cx, 300.0f) == -1 && menu_row_at(&m, 20.0f, 400.0f + mid) == -1);
    CHECK(menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_MOVED && m.selected == 2);
    input_set_mouse(&in, cx, 400.0f + mid + row * 2.0f, false, false, false);      /* lying still: nothing more */
    CHECK(menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_NONE);
    input_set_mouse(&in, cx, 400.0f + mid + row, true, false, false);              /* a click on row 1 */
    CHECK(menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_CONFIRM && m.selected == 1);
    input_set_mouse(&in, cx, 400.0f + mid + row, true, false, false);              /* still held: not another click */
    CHECK(menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_NONE);
    input_set_mouse(&in, cx, 100.0f, false, true, false);                          /* the right button, anywhere: back */
    CHECK(menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_BACK && m.selected == 1);
    /* The keys keep the last word: DOWN with the pointer lying on row 3, then a 1-unit twitch: the keys' row stays. A 30-unit move takes it. */
    input_set_mouse(&in, cx, 400.0f + mid + row * 3.0f, false, false, false);
    CHECK(menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_MOVED && m.selected == 3);
    in.menu_y = -1.0f;                                                             /* UP on the keys: to row 2 */
    input_set_mouse(&in, cx, 400.0f + mid + row * 3.0f, false, false, false);
    CHECK(menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_MOVED && m.selected == 2);
    in.menu_y = 0.0f;
    input_set_mouse(&in, cx + 1.0f, 400.0f + mid + row * 3.0f, false, false, false);
    CHECK(in.mouse_moved && menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_NONE && m.selected == 2);
    input_set_mouse(&in, cx + 30.0f, 400.0f + mid + row * 3.0f, false, false, false);
    CHECK(menu_update(&m, &in, 1.0f / 60.0f) == MENU_EVENT_MOVED && m.selected == 3);
}

/* physics/spread.h: something spreading over a grid, step by step. */
static void test_spread(void)
{
    static Spread s, t;
    Rng rng, rng2;
    spread_init(&s, 16, 8, false);
    CHECK(s.w == 16 && s.h == 8 && s.count == 0);
    /* Blocked cells are never taken; outside a grid that does not wrap is nothing. */
    spread_block(&s, 3, 3, true);
    CHECK(!spread_take(&s, 3, 3) && !spread_take(&s, -1, 0) && !spread_taken(&s, 99, 0));
    CHECK(spread_take(&s, 5, 4) && s.count == 1 && spread_age(&s, 5, 4) == 1);
    /* With chance 1 it grows every step, never into the blocked cell, and the count stays true. */
    rng_seed(&rng, 7, 1);
    for (int k = 0; k < 40; k++) spread_step(&s, &rng, 1.0f);
    int counted = 0;
    for (int y = 0; y < s.h; y++) {
        for (int x = 0; x < s.w; x++) counted += spread_taken(&s, x, y);
    }
    CHECK(counted == s.count && s.count > 1 && !spread_taken(&s, 3, 3) && s.count <= 16 * 8 - 1);
    CHECK(spread_age(&s, 5, 4) > 1);   /* the first cell has aged */
    /* With chance 0 nothing new is taken. */
    const int before = s.count;
    CHECK(spread_step(&s, &rng, 0.0f) == 0 && s.count == before);
    /* Clearing an area. */
    const int cleared = spread_clear_area(&s, 5, 4, 1);
    CHECK(cleared > 0 && s.count == before - cleared && !spread_taken(&s, 5, 4));
    /* Blocking a taken cell clears it. */
    spread_take(&s, 10, 1);
    const int c2 = s.count;
    spread_block(&s, 10, 1, true);
    CHECK(s.count == c2 - 1 && !spread_taken(&s, 10, 1));
    /* A grid that wraps: the cell left of 0 is the last one. */
    spread_init(&t, 8, 8, true);
    CHECK(spread_take(&t, -1, 0) && spread_taken(&t, 7, 0));
    /* The same seed spreads the same way. */
    spread_init(&s, 32, 32, true);
    spread_init(&t, 32, 32, true);
    spread_take(&s, 4, 4);
    spread_take(&t, 4, 4);
    rng_seed(&rng, 99, 1);
    rng_seed(&rng2, 99, 1);
    for (int k = 0; k < 30; k++) {
        spread_step(&s, &rng, 0.4f);
        spread_step(&t, &rng2, 0.4f);
    }
    CHECK(same_bytes(&s, &t, sizeof s) && s.count > 1);
    /* The largest grid, 256 x 256: its far corner is in it, and it wraps to the first cell. */
    spread_init(&s, 1000, 1000, true);
    CHECK(s.w == 256 && s.h == 256 && s.w == SPREAD_MAX_W && s.h == SPREAD_MAX_H);
    CHECK(spread_take(&s, 255, 255) && spread_taken(&s, -1, -1) && spread_take(&s, 256, 256) && spread_taken(&s, 0, 0));
    CHECK(spread_clear_area(&s, 0, 0, 1) == 2 && s.count == 0);
}

/* --- physics/collide3d.h: 3D collision primitives ----------------------------- */

static bool c3_nearf(float a, float b)
{
    return SDL_fabsf(a - b) < 0.001f;
}

static bool c3_near(Vec3 a, Vec3 b)
{
    return c3_nearf(a.x, b.x) && c3_nearf(a.y, b.y) && c3_nearf(a.z, b.z);
}

static bool c3_nan(Vec3 v)
{
    return SDL_isnanf(v.x) || SDL_isnanf(v.y) || SDL_isnanf(v.z);
}

/* The box from -1 to 1 on every axis, which most of these tests use. */
static Aabb3 c3_unit_box(void)
{
    return (Aabb3){ { -1.0f, -1.0f, -1.0f }, { 1.0f, 1.0f, 1.0f } };
}

static void test_collide3d_overlap(void)
{
    const Sphere3 ball = { { 1.0f, 2.0f, 3.0f }, 2.0f };
    const Aabb3 box = c3_unit_box();
    /* A point: inside, exactly on the surface (counts), outside. */
    CHECK(point3_in_sphere(vec3(1.0f, 3.0f, 3.0f), ball) && point3_in_sphere(vec3(3.0f, 2.0f, 3.0f), ball));
    CHECK(!point3_in_sphere(vec3(3.01f, 2.0f, 3.0f), ball));
    /* A radius of zero holds only its middle; one below zero is zero. */
    CHECK(point3_in_sphere(ball.center, (Sphere3){ ball.center, 0.0f }) && point3_in_sphere(ball.center, (Sphere3){ ball.center, -5.0f }));
    CHECK(!point3_in_sphere(vec3(1.0f, 2.5f, 3.0f), (Sphere3){ ball.center, -5.0f }));
    CHECK(point3_in_aabb(vec3(0.0f, 0.0f, 0.0f), box) && point3_in_aabb(vec3(1.0f, -1.0f, 1.0f), box));
    CHECK(!point3_in_aabb(vec3(0.0f, 1.01f, 0.0f), box) && !point3_in_aabb(vec3(-1.01f, 0.0f, 0.0f), box));
    /* Two balls: overlapping, just touching, apart. */
    CHECK(sphere3_overlap_sphere(ball, (Sphere3){ { 1.0f, 2.0f, 6.0f }, 1.5f }));
    CHECK(sphere3_overlap_sphere(ball, (Sphere3){ { 1.0f, 2.0f, 6.0f }, 1.0f }));
    CHECK(!sphere3_overlap_sphere(ball, (Sphere3){ { 1.0f, 2.0f, 6.0f }, 0.99f }));
    /* A ball and a box: over a face, touching it, and past a CORNER, where
     * the distance is the diagonal (root 3 = 1.732 from the corner (1,1,1) to (2,2,2)). */
    CHECK(sphere3_overlap_aabb((Sphere3){ { 1.5f, 0.0f, 0.0f }, 0.6f }, box));
    CHECK(sphere3_overlap_aabb((Sphere3){ { 2.0f, 0.0f, 0.0f }, 1.0f }, box));
    CHECK(!sphere3_overlap_aabb((Sphere3){ { 2.0f, 0.0f, 0.0f }, 0.99f }, box));
    CHECK(sphere3_overlap_aabb((Sphere3){ { 2.0f, 2.0f, 2.0f }, 1.75f }, box));
    CHECK(!sphere3_overlap_aabb((Sphere3){ { 2.0f, 2.0f, 2.0f }, 1.7f }, box));
    CHECK(sphere3_overlap_aabb((Sphere3){ { 0.2f, 0.0f, 0.0f }, 0.0f }, box));   /* its middle inside */
    /* Two boxes: overlapping, sharing a face, apart on one axis only. */
    CHECK(aabb3_overlap_aabb(box, (Aabb3){ { 0.5f, 0.5f, 0.5f }, { 3.0f, 3.0f, 3.0f } }));
    CHECK(aabb3_overlap_aabb(box, (Aabb3){ { 1.0f, -1.0f, -1.0f }, { 3.0f, 1.0f, 1.0f } }));
    CHECK(!aabb3_overlap_aabb(box, (Aabb3){ { -1.0f, 1.1f, -1.0f }, { 1.0f, 3.0f, 1.0f } }));
    /* A box with min above max holds nothing; the two makers never build one. */
    const Aabb3 inside_out = { { 1.0f, 1.0f, 1.0f }, { -1.0f, -1.0f, -1.0f } };
    CHECK(!point3_in_aabb(vec3(0.0f, 0.0f, 0.0f), inside_out) && !sphere3_overlap_aabb((Sphere3){ { 0.0f, 0.0f, 0.0f }, 5.0f }, inside_out));
    CHECK(!aabb3_overlap_aabb(box, inside_out));
    const Aabb3 sorted = aabb3_from_corners(vec3(1.0f, -2.0f, 3.0f), vec3(-1.0f, 2.0f, -3.0f));
    CHECK(c3_near(sorted.min, vec3(-1.0f, -2.0f, -3.0f)) && c3_near(sorted.max, vec3(1.0f, 2.0f, 3.0f)));
    const Aabb3 around = aabb3_from_center(vec3(1.0f, 1.0f, 1.0f), vec3(1.0f, 2.0f, -3.0f));
    CHECK(c3_near(around.min, vec3(0.0f, -1.0f, 1.0f)) && c3_near(around.max, vec3(2.0f, 3.0f, 1.0f)));
    /* A ball and a capsule: beside its middle, beyond its end, and one of no length (a ball). */
    const Capsule3 pill = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 4.0f, 0.0f }, 0.5f };
    CHECK(sphere3_overlap_capsule((Sphere3){ { 1.0f, 2.0f, 0.0f }, 0.5f }, pill) && !sphere3_overlap_capsule((Sphere3){ { 1.0f, 2.0f, 0.0f }, 0.49f }, pill));
    CHECK(sphere3_overlap_capsule((Sphere3){ { 0.0f, 5.0f, 0.0f }, 0.5f }, pill) && !sphere3_overlap_capsule((Sphere3){ { 0.0f, 5.1f, 0.0f }, 0.5f }, pill));
    const Capsule3 dot = { { 2.0f, 2.0f, 2.0f }, { 2.0f, 2.0f, 2.0f }, 1.0f };
    CHECK(sphere3_overlap_capsule((Sphere3){ { 2.0f, 4.0f, 2.0f }, 1.0f }, dot) && !sphere3_overlap_capsule((Sphere3){ { 2.0f, 4.1f, 2.0f }, 1.0f }, dot));
}

static void test_collide3d_closest(void)
{
    const Vec3 a = { 0.0f, 0.0f, 0.0f }, b = { 10.0f, 0.0f, 0.0f };
    /* Beside the middle, before the start, past the end, on the segment. */
    CHECK(c3_near(segment3_closest_point(a, b, vec3(4.0f, 3.0f, 0.0f)), vec3(4.0f, 0.0f, 0.0f)));
    CHECK(c3_near(segment3_closest_point(a, b, vec3(-3.0f, 4.0f, 0.0f)), a) && c3_near(segment3_closest_point(a, b, vec3(13.0f, 0.0f, 4.0f)), b));
    CHECK(c3_nearf(segment3_point_distance(a, b, vec3(4.0f, 3.0f, 0.0f)), 3.0f) && c3_nearf(segment3_point_distance(a, b, vec3(-3.0f, 4.0f, 0.0f)), 5.0f));
    CHECK(c3_nearf(segment3_point_distance(a, b, vec3(13.0f, 0.0f, 4.0f)), 5.0f) && segment3_point_distance(a, b, vec3(7.0f, 0.0f, 0.0f)) == 0.0f);
    /* A segment of no length is its one point. */
    CHECK(c3_near(segment3_closest_point(b, b, vec3(1.0f, 2.0f, 3.0f)), b) && c3_nearf(segment3_point_distance(b, b, vec3(10.0f, 3.0f, 4.0f)), 5.0f));
    /* A box: inside is the point itself; outside it is held to a face, an edge or a corner. */
    const Aabb3 box = c3_unit_box();
    CHECK(c3_near(aabb3_closest_point(box, vec3(0.3f, -0.4f, 0.5f)), vec3(0.3f, -0.4f, 0.5f)));
    CHECK(c3_near(aabb3_closest_point(box, vec3(5.0f, 0.2f, 0.3f)), vec3(1.0f, 0.2f, 0.3f)));
    CHECK(c3_near(aabb3_closest_point(box, vec3(5.0f, -7.0f, 0.3f)), vec3(1.0f, -1.0f, 0.3f)));
    CHECK(c3_near(aabb3_closest_point(box, vec3(-5.0f, 6.0f, 7.0f)), vec3(-1.0f, 1.0f, 1.0f)));
    /* Numbers whose squares do not fit a float: never NaN. */
    const Vec3 far = { 1.0e30f, -1.0e30f, 1.0e30f }, far2 = { -3.0e38f, 3.0e38f, 0.0f }, far3 = { 3.0e38f, -3.0e38f, 0.0f };
    CHECK(!c3_nan(segment3_closest_point(a, far, vec3(1.0f, 1.0f, 1.0f))) && !c3_nan(segment3_closest_point(far2, far3, far)));
    CHECK(!SDL_isnanf(segment3_point_distance(far2, far3, far)) && !SDL_isnanf(segment3_point_distance(a, far, far2)));
    CHECK(!c3_nan(aabb3_closest_point(box, far)) && !c3_nan(cylinder3_closest_point((Cylinder3){ a, 1.0f, 2.0f }, far)));
}

/* Rays against a ball, a box and a capsule. */
static void test_collide3d_rays(void)
{
    const Sphere3 ball = { { 0.0f, 0.0f, 0.0f }, 1.0f };
    const Vec3 east = { 1.0f, 0.0f, 0.0f }, none = { 0.0f, 0.0f, 0.0f };
    Hit3 h = { .t = -7.0f };
    /* Head on; a dir twice as long halves the time; a graze (exactly one radius beside) counts. */
    CHECK(ray3_sphere((Ray3){ { -5.0f, 0.0f, 0.0f }, east }, ball, &h) && c3_nearf(h.t, 4.0f) && c3_near(h.point, vec3(-1.0f, 0.0f, 0.0f)) && c3_near(h.normal, vec3(-1.0f, 0.0f, 0.0f)));
    CHECK(ray3_sphere((Ray3){ { -5.0f, 0.0f, 0.0f }, { 2.0f, 0.0f, 0.0f } }, ball, &h) && c3_nearf(h.t, 2.0f));
    CHECK(ray3_sphere((Ray3){ { -5.0f, 1.0f, 0.0f }, east }, ball, &h) && c3_nearf(h.t, 5.0f) && c3_near(h.normal, vec3(0.0f, 1.0f, 0.0f)));
    /* Passing beside, pointing away, no direction: misses, and h is left alone. */
    h.t = -7.0f;
    CHECK(!ray3_sphere((Ray3){ { -5.0f, 1.01f, 0.0f }, east }, ball, &h) && !ray3_sphere((Ray3){ { 5.0f, 0.0f, 0.0f }, east }, ball, &h));
    CHECK(!ray3_sphere((Ray3){ { 5.0f, 0.0f, 0.0f }, none }, ball, &h) && h.t == -7.0f);
    /* From inside: at once, with the nearest way out; from the very middle, up. A NULL result is allowed. */
    CHECK(ray3_sphere((Ray3){ { 0.0f, 0.0f, 0.5f }, east }, ball, &h) && h.t == 0.0f && c3_near(h.normal, vec3(0.0f, 0.0f, 1.0f)));
    CHECK(ray3_sphere((Ray3){ none, none }, ball, &h) && h.t == 0.0f && c3_near(h.normal, vec3(0.0f, 1.0f, 0.0f)) && ray3_sphere((Ray3){ none, east }, ball, NULL));

    const Aabb3 box = c3_unit_box();
    CHECK(ray3_aabb((Ray3){ { -5.0f, 0.5f, 0.5f }, east }, box, &h) && c3_nearf(h.t, 4.0f) && c3_near(h.point, vec3(-1.0f, 0.5f, 0.5f)) && c3_near(h.normal, vec3(-1.0f, 0.0f, 0.0f)));
    CHECK(ray3_aabb((Ray3){ { 0.0f, 9.0f, 0.0f }, { 0.0f, -2.0f, 0.0f } }, box, &h) && c3_nearf(h.t, 4.0f) && c3_near(h.normal, vec3(0.0f, 1.0f, 0.0f)));
    /* Slanting in: the face entered LAST is the one hit (here the top, at x = -1 .. 1). */
    CHECK(ray3_aabb((Ray3){ { -3.0f, 4.0f, 0.0f }, { 1.0f, -1.0f, 0.0f } }, box, &h) && c3_nearf(h.t, 3.0f) && c3_near(h.point, vec3(0.0f, 1.0f, 0.0f)) && c3_near(h.normal, vec3(0.0f, 1.0f, 0.0f)));
    /* Parallel to a slab: along a face counts, beside it misses. Behind, beside and no direction miss. */
    CHECK(ray3_aabb((Ray3){ { -5.0f, 1.0f, 0.0f }, east }, box, &h) && c3_nearf(h.t, 4.0f) && !ray3_aabb((Ray3){ { -5.0f, 1.01f, 0.0f }, east }, box, &h));
    CHECK(!ray3_aabb((Ray3){ { 5.0f, 0.0f, 0.0f }, east }, box, &h) && !ray3_aabb((Ray3){ { -5.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 0.0f } }, box, &h));
    CHECK(!ray3_aabb((Ray3){ { -5.0f, 0.0f, 0.0f }, none }, box, &h));
    /* From inside: at once, with the nearest face (the top when all are as near). */
    CHECK(ray3_aabb((Ray3){ { 0.0f, 0.0f, -0.9f }, east }, box, &h) && h.t == 0.0f && c3_near(h.normal, vec3(0.0f, 0.0f, -1.0f)));
    CHECK(ray3_aabb((Ray3){ none, none }, box, &h) && h.t == 0.0f && c3_near(h.normal, vec3(0.0f, 1.0f, 0.0f)));

    /* A capsule standing from y = 0 to 4: its side, its round top, along its axis, a miss past the end. */
    const Capsule3 pill = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 4.0f, 0.0f }, 0.5f };
    CHECK(ray3_capsule((Ray3){ { -5.0f, 2.0f, 0.0f }, east }, pill, &h) && c3_nearf(h.t, 4.5f) && c3_near(h.normal, vec3(-1.0f, 0.0f, 0.0f)));
    CHECK(ray3_capsule((Ray3){ { 0.0f, 9.0f, 0.0f }, { 0.0f, -1.0f, 0.0f } }, pill, &h) && c3_nearf(h.t, 4.5f) && c3_near(h.normal, vec3(0.0f, 1.0f, 0.0f)));
    CHECK(ray3_capsule((Ray3){ { -5.0f, 4.3f, 0.0f }, east }, pill, &h) && c3_nearf(h.t, 4.6f) && c3_near(h.point, vec3(-0.4f, 4.3f, 0.0f)));
    CHECK(!ray3_capsule((Ray3){ { -5.0f, 4.51f, 0.0f }, east }, pill, &h) && !ray3_capsule((Ray3){ { 0.6f, 9.0f, 0.0f }, { 0.0f, -1.0f, 0.0f } }, pill, &h));
    CHECK(ray3_capsule((Ray3){ { 0.2f, 2.0f, 0.0f }, none }, pill, &h) && h.t == 0.0f && c3_near(h.normal, east));
    /* A capsule of no length is a ball. */
    CHECK(ray3_capsule((Ray3){ { -5.0f, 0.0f, 0.0f }, east }, (Capsule3){ none, none, 1.0f }, &h) && c3_nearf(h.t, 4.0f));
}

/* Rays against a triangle and the level ground, and numbers too big for a float. */
static void test_collide3d_ray_surfaces(void)
{
    /* A triangle in the plane z = 0 whose front (anticlockwise side) faces +z. */
    const Vec3 a = { 0.0f, 0.0f, 0.0f }, b = { 4.0f, 0.0f, 0.0f }, c = { 0.0f, 4.0f, 0.0f };
    const Vec3 south = { 0.0f, 0.0f, -1.0f }, north = { 0.0f, 0.0f, 1.0f }, none = { 0.0f, 0.0f, 0.0f };
    Hit3 h = { .t = -7.0f };
    /* At the front: hit either way. At the back: only two-sided, and the normal faces the ray. */
    CHECK(ray3_triangle((Ray3){ { 1.0f, 1.0f, 5.0f }, south }, a, b, c, false, &h) && c3_nearf(h.t, 5.0f) && c3_near(h.point, vec3(1.0f, 1.0f, 0.0f)) && c3_near(h.normal, north));
    CHECK(ray3_triangle((Ray3){ { 1.0f, 1.0f, 5.0f }, south }, a, b, c, true, &h) && c3_near(h.normal, north));
    CHECK(ray3_triangle((Ray3){ { 1.0f, 1.0f, -5.0f }, north }, a, b, c, false, &h) && c3_nearf(h.t, 5.0f) && c3_near(h.normal, south));
    h.t = -7.0f;
    CHECK(!ray3_triangle((Ray3){ { 1.0f, 1.0f, -5.0f }, north }, a, b, c, true, &h) && h.t == -7.0f);
    /* An edge and a corner count; just outside the long edge (x + y = 4) misses. */
    CHECK(ray3_triangle((Ray3){ { 2.0f, 0.0f, 5.0f }, south }, a, b, c, false, &h) && ray3_triangle((Ray3){ { 0.0f, 0.0f, 5.0f }, south }, a, b, c, false, &h));
    CHECK(ray3_triangle((Ray3){ { 1.9f, 1.9f, 5.0f }, south }, a, b, c, false, &h) && !ray3_triangle((Ray3){ { 2.1f, 2.1f, 5.0f }, south }, a, b, c, false, &h));
    CHECK(!ray3_triangle((Ray3){ { -0.1f, 1.0f, 5.0f }, south }, a, b, c, false, &h));
    /* Pointing away, parallel (beside the plane and in it), no direction, and triangles with no area. */
    CHECK(!ray3_triangle((Ray3){ { 1.0f, 1.0f, 5.0f }, north }, a, b, c, false, &h) && !ray3_triangle((Ray3){ { -5.0f, 1.0f, 1.0f }, { 1.0f, 0.0f, 0.0f } }, a, b, c, false, &h));
    CHECK(!ray3_triangle((Ray3){ { -5.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } }, a, b, c, false, &h) && !ray3_triangle((Ray3){ { 1.0f, 1.0f, 5.0f }, none }, a, b, c, false, &h));
    CHECK(!ray3_triangle((Ray3){ { 1.0f, 0.0f, 5.0f }, south }, a, b, b, false, &h) && !ray3_triangle((Ray3){ { 1.0f, 0.0f, 5.0f }, south }, a, b, vec3(8.0f, 0.0f, 0.0f), false, &h));
    CHECK(!ray3_triangle((Ray3){ { 0.0f, 0.0f, 5.0f }, south }, a, a, a, false, &h));
    /* A small triangle is still a triangle, and a slanting ray's time is in its own lengths. */
    CHECK(ray3_triangle((Ray3){ { 0.002f, 0.002f, 5.0f }, south }, a, vec3(0.01f, 0.0f, 0.0f), vec3(0.0f, 0.01f, 0.0f), true, &h) && c3_nearf(h.t, 5.0f));
    CHECK(ray3_triangle((Ray3){ { 0.0f, 1.0f, 2.0f }, { 1.0f, 0.0f, -2.0f } }, a, b, c, false, &h) && c3_nearf(h.t, 1.0f) && c3_near(h.point, vec3(1.0f, 1.0f, 0.0f)));

    /* The ground y = 2: from above, from below, away from it, level, starting on it. */
    CHECK(ray3_ground((Ray3){ { 1.0f, 10.0f, 1.0f }, { 1.0f, -2.0f, 0.0f } }, 2.0f, &h) && c3_nearf(h.t, 4.0f) && c3_near(h.point, vec3(5.0f, 2.0f, 1.0f)) && c3_near(h.normal, vec3(0.0f, 1.0f, 0.0f)));
    CHECK(ray3_ground((Ray3){ { 0.0f, -1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } }, 2.0f, &h) && c3_nearf(h.t, 3.0f) && c3_near(h.normal, vec3(0.0f, -1.0f, 0.0f)));
    CHECK(!ray3_ground((Ray3){ { 0.0f, 10.0f, 0.0f }, { 0.0f, 1.0f, 0.0f } }, 2.0f, &h) && !ray3_ground((Ray3){ { 0.0f, 10.0f, 0.0f }, { 1.0f, 0.0f, 1.0f } }, 2.0f, &h));
    CHECK(!ray3_ground((Ray3){ { 0.0f, 2.0f, 0.0f }, { 1.0f, 0.0f, 0.0f } }, 2.0f, &h) && !ray3_ground((Ray3){ { 0.0f, 2.0f, 0.0f }, none }, 2.0f, &h));
    CHECK(ray3_ground((Ray3){ { 3.0f, 2.0f, 0.0f }, { 0.0f, -1.0f, 0.0f } }, 2.0f, &h) && h.t == 0.0f && ray3_ground((Ray3){ { 3.0f, 9.0f, 0.0f }, south }, 2.0f, NULL) == false);

    /* Numbers whose squares overflow: whatever the answer, nothing in it is NaN. */
    const Vec3 far = { 1.0e30f, 2.0e30f, -1.0e30f }, back = { -1.0e30f, -2.0e30f, 1.0e30f };
    const Ray3 wild = { far, back };
    const Sphere3 ball = { { 0.0f, 0.0f, 0.0f }, 1.0f };
    Vec3 push;
    h = (Hit3){ 0 };
    (void)ray3_sphere(wild, ball, &h);
    (void)ray3_aabb(wild, c3_unit_box(), &h);
    (void)ray3_capsule(wild, (Capsule3){ a, far, 1.0e20f }, &h);
    (void)ray3_triangle(wild, a, far, back, false, &h);
    (void)ray3_ground(wild, 0.0f, &h);
    (void)sweep3_sphere_sphere((Sphere3){ far, 1.0e20f }, back, ball, &h);
    (void)sweep3_sphere_aabb((Sphere3){ far, 1.0e20f }, vec3_scale(back, 2.0f), c3_unit_box(), &h);
    (void)sweep3_sphere_capsule((Sphere3){ far, 1.0f }, back, (Capsule3){ back, a, 3.0e38f }, &h);
    CHECK(!SDL_isnanf(h.t) && !c3_nan(h.point) && !c3_nan(h.normal));
    (void)sphere3_resolve_sphere((Sphere3){ far, 3.0e38f }, (Sphere3){ back, 3.0e38f }, &push);
    CHECK(!c3_nan(push));
    (void)sphere3_resolve_aabb((Sphere3){ far, 3.0e38f }, c3_unit_box(), &push);
    CHECK(!c3_nan(push));
    (void)sphere3_resolve_cylinder((Sphere3){ far, 3.0e38f }, (Cylinder3){ back, 1.0e30f, 3.0e38f }, &push);
    CHECK(!c3_nan(push));
}

/* One obstacle of any of the three kinds a ball can be swept against, so
 * one checking function serves all three. 'kind' says which member is used. */
typedef struct C3Shape {
    int      kind;      /* 0 ball, 1 box, 2 capsule */
    Sphere3  ball;
    Aabb3    box;
    Capsule3 pill;
} C3Shape;

/* The gap between a ball and the obstacle: below zero when they overlap. */
static float c3_gap(Sphere3 s, const C3Shape *o)
{
    if (o->kind == 0) return vec3_length(vec3_sub(s.center, o->ball.center)) - s.radius - o->ball.radius;
    if (o->kind == 1) return vec3_length(vec3_sub(s.center, aabb3_closest_point(o->box, s.center))) - s.radius;
    return segment3_point_distance(o->pill.a, o->pill.b, s.center) - s.radius - o->pill.radius;
}

static bool c3_sweep(Sphere3 s, Vec3 move, const C3Shape *o, Hit3 *h)
{
    if (o->kind == 0) return sweep3_sphere_sphere(s, move, o->ball, h);
    if (o->kind == 1) return sweep3_sphere_aabb(s, move, o->box, h);
    return sweep3_sphere_capsule(s, move, o->pill, h);
}

/* A sweep checked the slow way: the ball is put at 2000 places along its
 * movement. Before the reported time it must nowhere overlap; AT that time
 * it must just touch; after a reported miss it must nowhere overlap at all.
 * Returns what the sweep said. */
static bool c3_check_sweep(Sphere3 s, Vec3 move, const C3Shape *o)
{
    enum { SAMPLES = 2000 };
    const float slack = 0.004f;
    Hit3 h = { 0 };
    const bool hit = c3_sweep(s, move, o, &h);
    bool clear = true;
    for (int i = 0; i <= SAMPLES; i++) {
        const float t = (float)i / (float)SAMPLES;
        if (hit && t >= h.t) break;
        const Sphere3 at = { vec3_add(s.center, vec3_scale(move, t)), s.radius };
        if (c3_gap(at, o) < -slack) clear = false;
    }
    CHECK(clear);
    if (!hit) return false;
    const Sphere3 at = { vec3_add(s.center, vec3_scale(move, h.t)), s.radius };
    CHECK(h.t >= 0.0f && h.t <= 1.0f && c3_nearf(vec3_length(h.normal), 1.0f));
    CHECK(h.t > 0.0f ? SDL_fabsf(c3_gap(at, o)) < slack : c3_gap(at, o) < slack);
    CHECK(c3_nearf(vec3_length(vec3_sub(h.point, at.center)), s.radius));   /* the touching point is on the ball */
    if (h.t > 0.0f) CHECK(vec3_dot(move, h.normal) < 0.001f);               /* the surface faces the ball's way in */
    return true;
}

/* A number from lo to hi, the next of a fixed series ('state' is the caller's). */
static float c3_random(unsigned *state, float lo, float hi)
{
    *state = *state * 1664525u + 1013904223u;
    return lo + (hi - lo) * (float)(*state >> 8) / 16777216.0f;
}

/* Three of them as a vector, drawn x, then y, then z. One statement each:
 * C does not say in which order a call's arguments are worked out, so
 * vec3(c3_random(..), c3_random(..), c3_random(..)) could give another
 * compiler another vector from the same series. */
static Vec3 c3_random_vec3(unsigned *state, float lo, float hi)
{
    const float x = c3_random(state, lo, hi);
    const float y = c3_random(state, lo, hi);
    const float z = c3_random(state, lo, hi);
    return vec3(x, y, z);
}

static void test_collide3d_sweeps(void)
{
    Hit3 h = { .t = -7.0f };
    const Sphere3 still = { { 0.0f, 0.0f, 0.0f }, 1.0f };
    const Sphere3 ball = { { -5.0f, 0.0f, 0.0f }, 1.0f };
    /* Ball on ball, head on: the middles are two radii apart at x = -2, after 3 of 10. */
    CHECK(sweep3_sphere_sphere(ball, vec3(10.0f, 0.0f, 0.0f), still, &h) && c3_nearf(h.t, 0.3f) && c3_near(h.point, vec3(-1.0f, 0.0f, 0.0f)) && c3_near(h.normal, vec3(-1.0f, 0.0f, 0.0f)));
    /* Stopping short, moving away, not moving: misses that leave h alone. A graze counts. */
    h.t = -7.0f;
    CHECK(!sweep3_sphere_sphere(ball, vec3(2.9f, 0.0f, 0.0f), still, &h) && !sweep3_sphere_sphere(ball, vec3(-10.0f, 0.0f, 0.0f), still, &h));
    CHECK(!sweep3_sphere_sphere(ball, vec3(0.0f, 0.0f, 0.0f), still, &h) && h.t == -7.0f);
    CHECK(sweep3_sphere_sphere((Sphere3){ { -5.0f, 2.0f, 0.0f }, 1.0f }, vec3(10.0f, 0.0f, 0.0f), still, &h) && c3_nearf(h.t, 0.5f) && c3_near(h.normal, vec3(0.0f, 1.0f, 0.0f)));
    CHECK(!sweep3_sphere_sphere((Sphere3){ { -5.0f, 2.01f, 0.0f }, 1.0f }, vec3(10.0f, 0.0f, 0.0f), still, &h));
    /* Already overlapping: time 0 whichever way it moves, even not at all. */
    CHECK(sweep3_sphere_sphere((Sphere3){ { 0.0f, 0.0f, 1.5f }, 1.0f }, vec3(0.0f, 0.0f, 9.0f), still, &h) && h.t == 0.0f && c3_near(h.normal, vec3(0.0f, 0.0f, 1.0f)));
    CHECK(sweep3_sphere_sphere((Sphere3){ { 0.0f, 0.0f, 1.5f }, 1.0f }, vec3(0.0f, 0.0f, 0.0f), still, NULL));

    /* Ball (radius 0.5) on box: a face, at x = -1.5 after 3.5 of 10. */
    const Aabb3 box = c3_unit_box();
    const Sphere3 small = { { -5.0f, 0.0f, 0.0f }, 0.5f };
    CHECK(sweep3_sphere_aabb(small, vec3(10.0f, 0.0f, 0.0f), box, &h) && c3_nearf(h.t, 0.35f) && c3_near(h.point, vec3(-1.0f, 0.0f, 0.0f)) && c3_near(h.normal, vec3(-1.0f, 0.0f, 0.0f)));
    /* Straight at an EDGE: it stops half a radius-diagonal short, and the normal is the diagonal. */
    const float d = 0.70710678f;
    CHECK(sweep3_sphere_aabb((Sphere3){ { -5.0f, 5.0f, 0.0f }, 0.5f }, vec3(4.0f, -4.0f, 0.0f), box, &h) && c3_nearf(h.t, 1.0f - 0.5f * d / 4.0f) && c3_near(h.normal, vec3(-d, d, 0.0f)) && c3_near(h.point, vec3(-1.0f, 1.0f, 0.0f)));
    /* Past a CORNER: the bigger box is entered but the rounded corner is missed (a gap a plain box test would call a hit). */
    CHECK(!sweep3_sphere_aabb((Sphere3){ { -1.45f, 1.45f, 5.0f }, 0.5f }, vec3(0.0f, 0.0f, -10.0f), box, &h));
    CHECK(sweep3_sphere_aabb((Sphere3){ { -1.3f, 1.3f, 5.0f }, 0.5f }, vec3(0.0f, 0.0f, -10.0f), box, &h) && h.t > 0.35f && h.t < 0.4f);
    /* Sliding along a face it just touches is a touch at time 0; a hair above is a miss. */
    CHECK(sweep3_sphere_aabb((Sphere3){ { -5.0f, 1.5f, 0.0f }, 0.5f }, vec3(10.0f, 0.0f, 0.0f), box, &h) && c3_near(h.normal, vec3(0.0f, 1.0f, 0.0f)));
    CHECK(!sweep3_sphere_aabb((Sphere3){ { -5.0f, 1.51f, 0.0f }, 0.5f }, vec3(10.0f, 0.0f, 0.0f), box, &h) && !sweep3_sphere_aabb(small, vec3(3.4f, 0.0f, 0.0f), box, &h));
    /* Starting sunk in, and with the middle inside the box (nearest face: west). A point (radius 0) works too. */
    CHECK(sweep3_sphere_aabb((Sphere3){ { 0.0f, 1.2f, 0.0f }, 0.5f }, vec3(1.0f, 0.0f, 0.0f), box, &h) && h.t == 0.0f && c3_near(h.normal, vec3(0.0f, 1.0f, 0.0f)));
    CHECK(sweep3_sphere_aabb((Sphere3){ { -0.9f, 0.0f, 0.0f }, 0.5f }, vec3(0.0f, 0.0f, 0.0f), box, &h) && h.t == 0.0f && c3_near(h.normal, vec3(-1.0f, 0.0f, 0.0f)));
    CHECK(sweep3_sphere_aabb((Sphere3){ { 0.0f, 5.0f, 0.0f }, 0.0f }, vec3(0.0f, -8.0f, 0.0f), box, &h) && c3_nearf(h.t, 0.5f) && c3_near(h.point, vec3(0.0f, 1.0f, 0.0f)));

    /* Ball on capsule: against its side, and onto its round end. */
    const Capsule3 pill = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 4.0f, 0.0f }, 0.5f };
    CHECK(sweep3_sphere_capsule((Sphere3){ { -5.0f, 2.0f, 0.0f }, 0.5f }, vec3(10.0f, 0.0f, 0.0f), pill, &h) && c3_nearf(h.t, 0.4f) && c3_near(h.point, vec3(-0.5f, 2.0f, 0.0f)));
    CHECK(sweep3_sphere_capsule((Sphere3){ { 0.0f, 9.0f, 0.0f }, 0.5f }, vec3(0.0f, -8.0f, 0.0f), pill, &h) && c3_nearf(h.t, 0.5f) && c3_near(h.normal, vec3(0.0f, 1.0f, 0.0f)));
    CHECK(!sweep3_sphere_capsule((Sphere3){ { -5.0f, 5.01f, 0.0f }, 0.5f }, vec3(10.0f, 0.0f, 0.0f), pill, &h));
}

/* The three sweeps against the slow way, 300 made-up cases each: balls
 * starting 3 to 9 away and aimed near the obstacle, so about half hit. */
static void test_collide3d_sweeps_sampled(void)
{
    unsigned seed = 2026u;
    int hits[3] = { 0, 0, 0 };
    for (int i = 0; i < 900; i++) {
        C3Shape o = { .kind = i % 3 };
        o.ball.center = c3_random_vec3(&seed, -1.0f, 1.0f);   /* every draw in a statement (or declarator) of its own: see c3_random_vec3 */
        o.ball.radius = c3_random(&seed, 0.2f, 1.5f);
        const float hx = c3_random(&seed, 0.0f, 2.0f), hy = c3_random(&seed, 0.1f, 2.0f), hz = c3_random(&seed, 0.1f, 2.0f);
        o.box = aabb3_from_center(o.ball.center, vec3(hx, hy, hz));
        o.pill = (Capsule3){ o.box.min, o.box.max, c3_random(&seed, 0.0f, 0.8f) };
        Vec3 from = c3_random_vec3(&seed, -1.0f, 1.0f);
        from = vec3_scale(vec3_normalise(from, vec3(0.0f, 1.0f, 0.0f)), c3_random(&seed, 3.0f, 9.0f));
        const Vec3 aim = c3_random_vec3(&seed, -2.5f, 2.5f);
        const Sphere3 s = { from, i % 7 == 0 ? 0.0f : c3_random(&seed, 0.1f, 1.2f) };
        hits[o.kind] += c3_check_sweep(s, vec3_scale(vec3_sub(aim, from), c3_random(&seed, 0.3f, 2.0f)), &o);
        if (i % 10 == 0) CHECK(!c3_check_sweep(s, vec3(0.0f, 0.0f, 0.0f), &o));  /* not moving, and apart */
        if (i % 10 == 5) (void)c3_check_sweep((Sphere3){ aim, s.radius }, from, &o);   /* often starting inside */
    }
    /* The cases really are a mix: each kind is hit, and missed, at least 60 times of 300. */
    for (int k = 0; k < 3; k++) {
        CHECK(hits[k] >= 60 && hits[k] <= 240);
    }
}

static void test_collide3d_resolve(void)
{
    const Aabb3 box = c3_unit_box();
    Vec3 push = { 9.0f, 9.0f, 9.0f };
    /* Sunk half a unit into the east face: out by that much, and then just touching. */
    CHECK(sphere3_resolve_aabb((Sphere3){ { 1.5f, 0.0f, 0.0f }, 1.0f }, box, &push) && c3_near(push, vec3(0.5f, 0.0f, 0.0f)));
    /* Apart, and only touching: no push. */
    CHECK(!sphere3_resolve_aabb((Sphere3){ { 2.5f, 0.0f, 0.0f }, 1.0f }, box, &push) && c3_near(push, vec3(0.0f, 0.0f, 0.0f)));
    CHECK(!sphere3_resolve_aabb((Sphere3){ { 2.0f, 0.0f, 0.0f }, 1.0f }, box, &push) && sphere3_resolve_aabb((Sphere3){ { 1.5f, 0.0f, 0.0f }, 1.0f }, box, NULL));
    /* At a corner the push is along the diagonal, and leaves the ball exactly one radius away. */
    const Sphere3 at_corner = { { 1.3f, 1.3f, 1.3f }, 1.0f };
    CHECK(sphere3_resolve_aabb(at_corner, box, &push) && push.x > 0.0f && c3_nearf(push.x, push.y) && c3_nearf(push.y, push.z));
    CHECK(c3_nearf(vec3_length(vec3_sub(vec3_add(at_corner.center, push), vec3(1.0f, 1.0f, 1.0f))), 1.0f));
    /* The middle inside the box: out through the nearest face, plus the radius; dead centre goes up. */
    CHECK(sphere3_resolve_aabb((Sphere3){ { 0.0f, 0.0f, -0.9f }, 0.5f }, box, &push) && c3_near(push, vec3(0.0f, 0.0f, -0.6f)));
    CHECK(sphere3_resolve_aabb((Sphere3){ { 0.0f, 0.0f, 0.0f }, 0.5f }, box, &push) && c3_near(push, vec3(0.0f, 1.5f, 0.0f)));
    /* Ball out of ball; the same middle: pushed apart upwards. */
    const Sphere3 other = { { 0.0f, 0.0f, 0.0f }, 1.0f };
    CHECK(sphere3_resolve_sphere((Sphere3){ { 0.0f, 0.0f, 1.5f }, 1.0f }, other, &push) && c3_near(push, vec3(0.0f, 0.0f, 0.5f)));
    CHECK(sphere3_resolve_sphere(other, other, &push) && c3_near(push, vec3(0.0f, 2.0f, 0.0f)));
    CHECK(!sphere3_resolve_sphere((Sphere3){ { 0.0f, 0.0f, 2.0f }, 1.0f }, other, &push) && c3_near(push, vec3(0.0f, 0.0f, 0.0f)));
    /* Sliding: a move into a wall facing west keeps only its part along the wall; one leading away is kept whole. */
    CHECK(c3_near(collide3_slide(vec3(1.0f, 0.0f, 1.0f), vec3(-1.0f, 0.0f, 0.0f)), vec3(0.0f, 0.0f, 1.0f)));
    CHECK(c3_near(collide3_slide(vec3(-1.0f, 2.0f, 1.0f), vec3(-1.0f, 0.0f, 0.0f)), vec3(-1.0f, 2.0f, 1.0f)));
    CHECK(c3_near(collide3_slide(vec3(0.0f, 0.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f)), vec3(0.0f, 0.0f, 0.0f)));
    /* A ball pressed slantwise against the box's west face for a second: moved,
     * then pushed out, each tick. It never sinks in and still travels north. */
    Sphere3 walker = { { -1.6f, 0.0f, -0.9f }, 0.5f };
    for (int tick = 0; tick < 60; tick++) {
        walker.center = vec3_add(walker.center, vec3(0.02f, 0.0f, 0.02f));
        if (sphere3_resolve_aabb(walker, box, &push)) walker.center = vec3_add(walker.center, push);
        CHECK(!sphere3_resolve_aabb(walker, box, NULL));
    }
    CHECK(c3_nearf(walker.center.x, -1.5f) && c3_nearf(walker.center.z, 0.3f));
}

static void test_collide3d_cylinder(void)
{
    /* A trunk: radius 1, standing on y = 0 at (10, 0, 10), 5 high. */
    const Cylinder3 trunk = { { 10.0f, 0.0f, 10.0f }, 1.0f, 5.0f };
    Vec3 push = { 9.0f, 9.0f, 9.0f };
    CHECK(point3_in_cylinder(vec3(10.5f, 2.0f, 10.5f), trunk) && point3_in_cylinder(vec3(11.0f, 5.0f, 10.0f), trunk) && point3_in_cylinder(trunk.base, trunk));
    CHECK(!point3_in_cylinder(vec3(10.8f, 2.0f, 10.8f), trunk) && !point3_in_cylinder(vec3(10.0f, 5.1f, 10.0f), trunk) && !point3_in_cylinder(vec3(10.0f, -0.1f, 10.0f), trunk));
    /* The nearest point: on the side, on the top's rim, on the top, the point itself inside. */
    CHECK(c3_near(cylinder3_closest_point(trunk, vec3(14.0f, 2.0f, 10.0f)), vec3(11.0f, 2.0f, 10.0f)));
    CHECK(c3_near(cylinder3_closest_point(trunk, vec3(10.0f, 9.0f, 7.0f)), vec3(10.0f, 5.0f, 9.0f)));
    CHECK(c3_near(cylinder3_closest_point(trunk, vec3(10.2f, 9.0f, 10.0f)), vec3(10.2f, 5.0f, 10.0f)));
    CHECK(c3_near(cylinder3_closest_point(trunk, vec3(10.2f, 3.0f, 9.7f)), vec3(10.2f, 3.0f, 9.7f)));
    /* A ball: against the side, touching it, clear of it; resting on top; past the rim on the diagonal. */
    CHECK(sphere3_overlap_cylinder((Sphere3){ { 11.4f, 2.0f, 10.0f }, 0.5f }, trunk) && sphere3_overlap_cylinder((Sphere3){ { 11.5f, 2.0f, 10.0f }, 0.5f }, trunk));
    CHECK(!sphere3_overlap_cylinder((Sphere3){ { 11.6f, 2.0f, 10.0f }, 0.5f }, trunk) && sphere3_overlap_cylinder((Sphere3){ { 10.0f, 5.4f, 10.0f }, 0.5f }, trunk));
    CHECK(!sphere3_overlap_cylinder((Sphere3){ { 11.4f, 5.4f, 10.0f }, 0.5f }, trunk) && sphere3_overlap_cylinder((Sphere3){ { 11.3f, 5.3f, 10.0f }, 0.5f }, trunk));
    /* Pushed out level from the side (a walker slides round the trunk), up from the top. */
    CHECK(sphere3_resolve_cylinder((Sphere3){ { 11.2f, 2.0f, 10.0f }, 0.5f }, trunk, &push) && c3_near(push, vec3(0.3f, 0.0f, 0.0f)));
    CHECK(sphere3_resolve_cylinder((Sphere3){ { 10.0f, 5.2f, 10.0f }, 0.5f }, trunk, &push) && c3_near(push, vec3(0.0f, 0.3f, 0.0f)));
    CHECK(!sphere3_resolve_cylinder((Sphere3){ { 11.6f, 2.0f, 10.0f }, 0.5f }, trunk, &push) && c3_near(push, vec3(0.0f, 0.0f, 0.0f)));
    /* The middle inside: the shortest way out is the side here (0.4 against 2 or 3), east from the axis itself. */
    CHECK(sphere3_resolve_cylinder((Sphere3){ { 10.0f, 2.0f, 9.4f }, 0.5f }, trunk, &push) && c3_near(push, vec3(0.0f, 0.0f, -0.9f)));
    CHECK(sphere3_resolve_cylinder((Sphere3){ { 10.0f, 2.0f, 10.0f }, 0.5f }, trunk, &push) && c3_near(push, vec3(1.5f, 0.0f, 0.0f)));
    CHECK(sphere3_resolve_cylinder((Sphere3){ { 10.0f, 4.8f, 10.0f }, 0.5f }, trunk, &push) && c3_near(push, vec3(0.0f, 0.7f, 0.0f)));
    /* No height: a disc on the ground. Below zero counts as zero; no radius: a pole of no thickness. */
    const Cylinder3 disc = { { 0.0f, 0.0f, 0.0f }, 2.0f, -3.0f }, pole = { { 0.0f, 0.0f, 0.0f }, 0.0f, 4.0f };
    CHECK(point3_in_cylinder(vec3(1.0f, 0.0f, 1.0f), disc) && !point3_in_cylinder(vec3(1.0f, -1.0f, 1.0f), disc) && sphere3_overlap_cylinder((Sphere3){ { 0.0f, 0.4f, 0.0f }, 0.5f }, disc));
    CHECK(point3_in_cylinder(vec3(0.0f, 2.0f, 0.0f), pole) && sphere3_overlap_cylinder((Sphere3){ { 0.5f, 2.0f, 0.0f }, 0.5f }, pole) && !sphere3_overlap_cylinder((Sphere3){ { 0.6f, 2.0f, 0.0f }, 0.5f }, pole));
}

/* physics/aim3d.h: a falling shot meets a moving target; the lock takes its time; the turn is limited. */
static void test_aim3(void)
{
    const Aim3Shot shot = { 900.0f, 380.0f, 3.0f };
    const Vec3 from = vec3(1000.0f, 800.0f, 1000.0f), carry = vec3(120.0f, 0.0f, 0.0f);
    const Vec3 target = vec3(1500.0f, 700.0f, 1900.0f), tv = vec3(-150.0f, 0.0f, 60.0f);
    Vec3 dir;
    CHECK(aim3_solution(from, carry, target, tv, shot, &dir));
    CHECK(SDL_fabsf(vec3_length(dir) - 1.0f) < 0.001f);
    /* Fly it: falling, carrying the shooter's speed, it passes the target where it has moved to. */
    Vec3 p = from, v = vec3_add(carry, vec3_scale(dir, shot.speed)), q = target;
    float closest = 1.0e9f;
    for (int t = 0; t < 180; t++) {
        v.y -= shot.gravity / 60.0f;
        p = vec3_add(p, vec3_scale(v, 1.0f / 60.0f));
        q = vec3_add(q, vec3_scale(tv, 1.0f / 60.0f));
        closest = SDL_min(closest, vec3_length(vec3_sub(p, q)));
    }
    CHECK(closest < 40.0f);
    CHECK(!aim3_solution(from, carry, vec3(1000.0f + shot.speed * shot.life * 2.0f, 800.0f, 1000.0f), tv, shot, &dir));   /* out of reach */
    /* The lock: the candidate straight ahead, not the one off to the side nor an inactive one. */
    Aim3Candidate c[3] = {
        { vec3(1000.0f, 800.0f, 2000.0f), vec3(0.0f, 0.0f, 0.0f), true },
        { vec3(2000.0f, 800.0f, 1000.0f), vec3(0.0f, 0.0f, 0.0f), true },
        { vec3(1000.0f, 800.0f, 1500.0f), vec3(0.0f, 0.0f, 0.0f), false },
    };
    Aim3Lock lock;
    aim3_lock_clear(&lock);
    CHECK(lock.target == -1 && !lock.locked);
    const Vec3 gun = vec3_normalise(vec3(0.05f, 0.0f, 1.0f), vec3(0.0f, 0.0f, 1.0f));
    const float cone = 10.0f * SDL_PI_F / 180.0f, need = 0.5f;
    aim3_lock_update(&lock, c, 3, from, vec3(0.0f, 0.0f, 0.0f), gun, cone, 5000.0f, need, shot, 1.0f / 60.0f);
    CHECK(lock.target == 0 && !lock.locked && lock.solved);
    CHECK(vec3_dot(aim3_fire_direction(&lock, gun, 1.0f), gun) > 0.9999f);    /* not locked yet: the guns' own way */
    for (int t = 0; t < 60; t++) aim3_lock_update(&lock, c, 3, from, vec3(0.0f, 0.0f, 0.0f), gun, cone, 5000.0f, need, shot, 1.0f / 60.0f);
    CHECK(lock.locked);
    CHECK(vec3_dot(aim3_fire_direction(&lock, gun, 0.3f), lock.aim) > 0.9999f);   /* locked: onto the target */
    CHECK(vec3_dot(aim3_fire_direction(&lock, gun, 0.0f), gun) > 0.9999f);        /* no turn allowed */
    aim3_lock_update(&lock, c, 3, from, vec3(0.0f, 0.0f, 0.0f), vec3(0.0f, 0.0f, -1.0f), cone, 5000.0f, need, shot, 1.0f / 60.0f);
    CHECK(lock.target == -1 && !lock.locked);                                       /* pointing away */
    aim3_lock_update(&lock, c, 3, from, vec3(0.0f, 0.0f, 0.0f), gun, 0.0f, 5000.0f, need, shot, 1.0f / 60.0f);
    CHECK(lock.target == -1);                                                       /* a cone of 0: off */
    aim3_lock_update(&lock, c, 3, from, vec3(0.0f, 0.0f, 0.0f), gun, cone, 500.0f, need, shot, 1.0f / 60.0f);
    CHECK(lock.target == -1);                                                       /* out of range */
}

int main(void)
{
    printf("test_physics\n");
    test_point_and_click();
    test_spread();
    test_aim3();
    test_flow();
    test_mapgen();
    test_blocks();
    test_hud();
    test_water_and_bridges();
    test_landgen();
    test_camera();
    test_mouse();
    test_art();
    test_tilemap();
    test_segment_distance();
    test_ground_shape();
    test_falling_and_landing();
    test_slopes();
    test_collide3d_overlap();
    test_collide3d_closest();
    test_collide3d_rays();
    test_collide3d_ray_surfaces();
    test_collide3d_sweeps();
    test_collide3d_sweeps_sampled();
    test_collide3d_resolve();
    test_collide3d_cylinder();
    return test_finish();
}
