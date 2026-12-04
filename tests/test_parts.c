/* =============================================================================
 * tests/test_parts.c: the engine pieces that grew in one game, with no window
 *
 * Walls of cells (physics/cellwall.h), the 2D shot pool (physics/shots2d.h),
 * where a straight flight reaches a height (physics/aim2d.h), the homing
 * turns (core/math.h's vec2_turn_towards, render3d/math3d.h's
 * vec3_turn_towards and steering), the flat starfield (render/starfield.h),
 * the 3D stars and dust (render3d/sky3d.h), the chase camera
 * (render3d/chase3d.h), video clips from atlases (render/atlas_clip.h) and
 * the text-file reader's pieces (systems/lineparse.h), and scales that nest
 * inside a camera's zoom (render/renderer.h's renderer_push_scale, used by
 * particles_draw and the shots). Drawing goes into a
 * renderer that only collects vertices (no window, no GPU).
 *
 * Where a piece was moved out of a game, a test also checks that it gives
 * exactly (bit for bit, ==) what the game's own formula gave, written out
 * here as it was: the game's replays depend on it.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/math.h"
#include "audio/music.h"
#include "physics/aim2d.h"
#include "physics/cellwall.h"
#include "physics/mapgen.h"
#include "physics/shots2d.h"
#include "render/atlas_clip.h"
#include "render/camera.h"
#include "render/font.h"
#include "render/particle.h"
#include "render/renderer.h"
#include "render/starfield.h"
#include "render3d/chase3d.h"
#include "render3d/math3d.h"
#include "render3d/orient3d.h"
#include "render3d/sky3d.h"
#include "core/tuning.h"   /* tune.howto_name_size */
#include "ui/screen_layout.h"   /* screen_text_width: the how-to page measures in the theme's face */
#include "states/howto.h"   /* alone, without states/state.h: its accessors are declared here */
#include "systems/lineparse.h"

static Renderer g_r;                             /* static: a Renderer is big */
static Vertex   g_buffer[RENDERER_MAX_VERTICES];

/* Starts collecting afresh; returns the renderer. */
static Renderer *collect(void)
{
    renderer_begin_collect(&g_r, g_buffer, RENDERER_MAX_VERTICES);
    return &g_r;
}

static Uint32 collected(void)
{
    Uint32 n = 0;
    renderer_collected(&g_r, &n);
    return n;
}

/* ---- physics/cellwall.h -------------------------------------------------- */

static const char *const ARCH[3] = {   /* 4 wide, 3 high: a hole in the bottom middle */
    "####",
    "####",
    "#..#",
};

static void test_cellwall(void)
{
    static CellWall cw;   /* about 36 KB: static, not on the stack */
    cellwall_begin(&cw, 500.0f, 3, vec2(10.0f, 6.0f), 2.0f, 3);
    CHECK(cw.step_x == 12.0f && cw.step_y == 8.0f && cw.origin_y == 492.0f);
    CHECK(cw.top == 489.0f && cw.bottom == 511.0f);
    CHECK(cellwall_add(&cw, 100.0f, ARCH) == 0 && cellwall_add(&cw, 300.0f, ARCH) == 1);
    CHECK(cw.cols[0] == 4 && cw.origin_x[0] == 82.0f && cellwall_alive_count(&cw) == 20);
    CHECK(cellwall_alive_at(&cw, 0, 0, 0) && !cellwall_alive_at(&cw, 0, 2, 1) && !cellwall_alive_at(&cw, 0, 3, 0) && !cellwall_alive_at(&cw, 0, 0, 4));
    CHECK(cellwall_cell(&cw, 0, 1, 2)->pos.x == 106.0f && cellwall_cell(&cw, 0, 1, 2)->pos.y == 500.0f);

    /* A shot coming up the first column hits the LOWEST cell; one coming down the highest. */
    cw.flash_time = 0.25f;
    CellWallCell *hit = cellwall_hit_box(&cw, vec2(82.0f, 500.0f), vec2(2.0f, 40.0f), 1, true);
    REQUIRE(hit != NULL);
    CHECK(hit == cellwall_cell(&cw, 0, 2, 0) && hit->hp == 2 && hit->flash == 0.25f);
    CHECK(cellwall_hit_box(&cw, vec2(82.0f, 500.0f), vec2(2.0f, 40.0f), 0, false) == cellwall_cell(&cw, 0, 0, 0));
    CHECK(cellwall_cell(&cw, 0, 0, 0)->hp == 3);   /* damage 0: only a test */
    CHECK(cellwall_hit_box(&cw, vec2(82.0f, 300.0f), vec2(2.0f, 40.0f), 1, true) == NULL);   /* above the band */
    CHECK(cellwall_hit_box(&cw, vec2(94.0f, 508.0f), vec2(2.0f, 2.0f), 1, true) == NULL);    /* in the hole */
    /* Broken cells are remembered for the game's debris. */
    cellwall_hit_box(&cw, vec2(82.0f, 500.0f), vec2(2.0f, 40.0f), 5, true);
    CHECK(cellwall_cell(&cw, 0, 2, 0)->hp == 0 && cw.broken_count == 1 && cw.broken[0].x == 82.0f && cw.broken[0].y == 508.0f);

    /* Erasing: a box through the second wall, a blast round the first. */
    CHECK(cellwall_erase_box(&cw, vec2(300.0f, 500.0f), vec2(4.0f, 40.0f)) == 4);   /* the two middle columns, rows 0 and 1 */
    CHECK(cellwall_erase_circle(&cw, vec2(82.0f, 492.0f), 0.0f) == 0);
    CHECK(cellwall_erase_circle(&cw, vec2(82.0f, 492.0f), 9.0f) == 2);   /* (0,0) and (1,0), 8 away; (0,1) is 12 away */
    CHECK(cellwall_alive_count(&cw) == 20 - 1 - 4 - 2);

    /* The top of the wall over x, and cover. */
    CHECK(cellwall_top_at(&cw, 118.0f, 1.0f, 999.0f) == 489.0f);
    CHECK(cellwall_top_at(&cw, 82.0f, 1.0f, 999.0f) == 999.0f);      /* the whole first column is gone */
    CHECK(cellwall_top_at(&cw, 300.0f, 1.0f, 999.0f) == 999.0f);     /* only the hole's edges are left below */
    CHECK(cellwall_covers_x(&cw, 118.0f) && !cellwall_covers_x(&cw, 200.0f) && !cellwall_covers_x(&cw, 82.0f));

    /* Flashes fade; regrowth grows only cells of the shape next to living ones. */
    cellwall_update(&cw, 0.1f);
    CHECK(SDL_fabsf(cellwall_cell(&cw, 0, 2, 0)->flash - 0.15f) < 1.0e-6f);
    cw.regen_time = 1.0f;
    const int before = cellwall_alive_count(&cw);
    for (int i = 0; i < 9; i++) cellwall_update(&cw, 0.1f);
    CHECK(cellwall_alive_count(&cw) == before);
    cellwall_update(&cw, 0.11f);
    CHECK(cellwall_alive_count(&cw) == before + 2 && cw.regen_count == 2);   /* one in each wall */
    CHECK(!cellwall_alive_at(&cw, 0, 2, 1) && !cellwall_alive_at(&cw, 0, 2, 2));   /* the hole stays a hole */
    for (int i = 0; i < 200; i++) cellwall_update(&cw, 0.5f);
    CHECK(cellwall_alive_count(&cw) == 20);

    /* Sliding: every cell and the grid move together. */
    cellwall_shift(&cw, 5.0f);
    CHECK(cw.origin_x[0] == 87.0f && cellwall_cell(&cw, 0, 0, 0)->pos.x == 87.0f);
    CHECK(cellwall_hit_box(&cw, vec2(87.0f, 500.0f), vec2(2.0f, 40.0f), 0, true) == cellwall_cell(&cw, 0, 2, 0));

    /* No walls: nothing anywhere. */
    static CellWall none;   /* static: all zero */
    CHECK(cellwall_hit_box(&none, vec2(0.0f, 0.0f), vec2(10.0f, 10.0f), 1, true) == NULL);
    CHECK(cellwall_erase_circle(&none, vec2(0.0f, 0.0f), 10.0f) == 0 && !cellwall_covers_x(&none, 0.0f) && cellwall_alive_count(&none) == 0);
    /* Too wide a shape, or too many walls: refused. */
    static const char *const WIDE[1] = { "#################################" };   /* 33 */
    CHECK(cellwall_add(&cw, 0.0f, WIDE) == -1);
}

/* ---- physics/shots2d.h --------------------------------------------------- */

static void test_shots2d(void)
{
    static Shots2D pool;
    shots2d_clear(&pool);
    Shot2D *a = shots2d_spawn(&pool, vec2(100.0f, 100.0f), vec2(0.0f, -600.0f));
    Shot2D *b = shots2d_spawn(&pool, vec2(200.0f, 100.0f), vec2(300.0f, 400.0f));
    CHECK(a == &pool.items[0] && b == &pool.items[1] && a->last_hit == -1 && a->kind == 0 && a->flags == 0u);
    CHECK(a->prev_pos.x == 100.0f && shots2d_count(&pool) == 2);
    b->kind = 3;
    CHECK(shots2d_count_kind(&pool, 3) == 1 && shots2d_count_kind(&pool, 0) == 1);
    a->alive = false;
    CHECK(shots2d_spawn(&pool, vec2(1.0f, 1.0f), vec2(0.0f, 0.0f)) == &pool.items[0]);   /* the FIRST free slot again */
    pool.items[0].alive = false;
    /* Moving, and leaving the area. */
    shots2d_update(&pool, 0.5f, vec2(1920.0f, 1080.0f), 64.0f);
    CHECK(b->prev_pos.x == 200.0f && b->pos.x == 350.0f && b->pos.y == 300.0f && b->alive);
    for (int i = 0; i < 10; i++) shots2d_update(&pool, 0.5f, vec2(1920.0f, 1080.0f), 64.0f);
    CHECK(!b->alive && shots2d_count(&pool) == 0);
    /* Full: NULL. */
    for (int i = 0; i < SHOTS2D_MAX; i++) CHECK(shots2d_spawn(&pool, vec2(0.0f, 0.0f), vec2(0.0f, 1.0f)) != NULL);
    CHECK(shots2d_spawn(&pool, vec2(0.0f, 0.0f), vec2(0.0f, 1.0f)) == NULL);

    /* Drawing: a streak is one shape, a hot shot two, an arrow three; an arrow with no speed none. */
    const Shot2DLook look = { .scale = 0.7f, .width = 4.0f, .length = 28.0f, .core_width = 2.0f, .core_length = 22.0f,
                              .color = { 1.0f, 0.5f, 0.2f, 1.0f }, .core = { 2.0f, 2.0f, 2.0f, 1.0f } };
    Shot2D s = { .pos = vec2(500.0f, 500.0f), .prev_pos = vec2(500.0f, 500.0f), .vel = vec2(0.0f, 300.0f), .alive = true };
    Renderer *r = collect();
    shot2d_draw_streak(r, &s, 1.0f, &look);
    const Uint32 one = collected();
    CHECK(one > 0);
    r = collect();
    shot2d_draw_hot(r, &s, 1.0f, &look);
    CHECK(collected() == one * 2);
    r = collect();
    shot2d_draw_arrow(r, &s, 1.0f, &look);
    CHECK(collected() == one * 3);
    s.vel = vec2(0.0f, 0.0f);
    r = collect();
    shot2d_draw_arrow(r, &s, 1.0f, &look);
    CHECK(collected() == 0);
    r = collect();
    shots2d_draw(&pool, r, 0.5f, &look, SHOT2D_STREAK);
    CHECK(collected() == one * SHOTS2D_MAX);
}

/* ---- render/renderer.h's scales: a push nests inside a camera's zoom ------ */

/* The box round the 'count' vertices from 'first': its width and its middle. */
static void box_of(Uint32 first, Uint32 count, float *width, Vec2 *middle)
{
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(&g_r, first, count, &lo, &hi));
    *width = hi.x - lo.x;
    *middle = vec2_scale(vec2_add(lo, hi), 0.5f);
}

static void test_scales_compose(void)
{
    /* The arithmetic: a push multiplies into the scale in force, a pop puts it back. */
    Renderer *r = collect();
    renderer_set_scale(r, vec2(100.0f, 100.0f), 2.0f);
    const RendererScale before = renderer_push_scale(r, vec2(10.0f, 0.0f), 0.5f);
    CHECK(before.scale == 2.0f && r->scale == 1.0f);
    renderer_triangle(r, vec2(10.0f, 0.0f), vec2(12.0f, 0.0f), vec2(10.0f, 4.0f), (Color){ 1.0f, 1.0f, 1.0f, 1.0f });
    const Vertex *v = renderer_collected(r, NULL);
    /* (10, 0) stays (10, 0) inside, then 100 + (10 - 100) * 2 = -80 outside; (12, 0) is 11 inside: -78. */
    CHECK(v[0].x == -80.0f && v[0].y == -100.0f && v[1].x == -78.0f && v[2].y == -96.0f);
    renderer_pop_scale(r, before);
    CHECK(r->scale == 2.0f && r->scale_shift.x == -100.0f && r->scale_shift.y == -100.0f);

    /* The bug this fixed: particles drawn inside a zoomed camera used to set
     * the scale to WORLD_SCALE and back to 1, so a shape drawn after them
     * (before camera_end) lost the zoom. A box drawn before and after the
     * particles must come out the same size in the same place. */
    static ParticleSystem ps;   /* static: a pool is big */
    particles_init(&ps, 1);
    CHECK(particle_spawn(&ps, PARTICLE_DOT, vec2(1000.0f, 500.0f)) != NULL);
    Camera cam;
    camera_init(&cam, vec2(1000.0f, 500.0f));
    cam.zoom = 2.0f;
    const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    r = collect();
    camera_begin(&cam, r, 1.0f, vec2(0.0f, 0.0f));
    renderer_rect(r, vec2(1100.0f, 500.0f), 10.0f, 10.0f, white);
    const Uint32 rect = collected();
    particles_draw(&ps, r, 1.0f, NULL);
    const Uint32 dot = collected() - rect;
    CHECK(dot > 0);
    renderer_rect(r, vec2(1100.0f, 500.0f), 10.0f, 10.0f, white);
    float w0, w1, wd;
    Vec2 m0, m1, md;
    box_of(0, rect, &w0, &m0);
    box_of(rect, dot, &wd, &md);
    box_of(rect + dot, rect, &w1, &m1);
    CHECK(w0 == 20.0f && m0.x == 960.0f + 200.0f && m0.y == 540.0f);   /* zoomed: twice the size, 200 right of the middle */
    CHECK(w1 == w0 && m1.x == m0.x && m1.y == m0.y);
    /* The particle itself: on the camera's middle, at size * WORLD_SCALE * zoom. */
    CHECK(SDL_fabsf(md.x - 960.0f) < 0.01f && SDL_fabsf(md.y - 540.0f) < 0.01f);
    CHECK(SDL_fabsf(wd - 3.0f * WORLD_SCALE * 2.0f) < 0.5f);

    /* The shots leave the scale as they found it too. */
    const Shot2DLook look = shot2d_look_default();
    const Shot2D s = { .pos = vec2(1000.0f, 500.0f), .prev_pos = vec2(1000.0f, 500.0f), .vel = vec2(0.0f, 300.0f), .alive = true };
    shot2d_draw_streak(r, &s, 1.0f, &look);
    shot2d_draw_hot(r, &s, 1.0f, &look);
    shot2d_draw_arrow(r, &s, 1.0f, &look);
    CHECK(r->scale == 2.0f);
    camera_end(r);
    CHECK(r->scale == 1.0f && r->scale_shift.x == 0.0f);
}

/* ---- physics/aim2d.h and the homing turns -------------------------------- */

static void test_aim2_and_turns(void)
{
    /* A shot from (100, 0) falling at (50, 200) reaches y = 400 in 2 s, at x = 200. */
    float t = 0.0f, x = 0.0f;
    CHECK(aim2_arrival(vec2(100.0f, 0.0f), vec2(50.0f, 200.0f), 400.0f, 1.0f, 0.0f, &t, &x) && t == 2.0f && x == 200.0f);
    CHECK(aim2_x_at_y(vec2(100.0f, 0.0f), vec2(50.0f, 200.0f), 400.0f) == 200.0f);
    CHECK(!aim2_arrival(vec2(100.0f, 0.0f), vec2(50.0f, -200.0f), 400.0f, 1.0f, 0.0f, &t, &x));   /* going up */
    CHECK(!aim2_arrival(vec2(100.0f, 500.0f), vec2(50.0f, 200.0f), 400.0f, 1.0f, 10.0f, &t, &x));  /* already below */
    /* The two forms as the bot and the danger marks wrote them. */
    const Vec2 p = vec2(311.7f, 93.1f), v = vec2(-73.3f, 412.9f);
    CHECK(aim2_x_at_y(p, v, 1003.7f) == p.x + v.x * (1003.7f - p.y) / v.y);
    CHECK(aim2_arrival(p, v, 1003.7f, 1.0f, 30.0f, &t, &x) && t == (1003.7f - p.y) / v.y && x == p.x + v.x * t);

    /* vec2_turn_towards: at most the angle given, the speed kept, all the way when it is near. */
    const Vec2 vel = vec2(0.0f, 300.0f);
    const Vec2 turned = vec2_turn_towards(vel, vec2(100.0f, 0.0f), 0.1f);
    CHECK(SDL_fabsf(vec2_length(turned) - 300.0f) < 0.01f && turned.x > 0.0f);
    CHECK(SDL_fabsf(SDL_atan2f(turned.x, turned.y) - 0.1f) < 1.0e-4f);
    const Vec2 near = vec2_turn_towards(vel, vec2(1.0f, 100.0f), 1.0f);
    CHECK(SDL_fabsf(near.x / near.y - 0.01f) < 1.0e-4f);
    const Vec2 same = vec2_turn_towards(vel, vec2(0.0f, 0.0f), 1.0f);
    CHECK(same.x == 0.0f && same.y == 300.0f);
    /* Bit for bit what a homing missile's own code did (a game's steer_missile). */
    {
        const Vec2 mv = vec2(123.4f, 456.7f), to = vec2(-321.0f, 87.6f);
        const float turn_rate = 2.7f, dt = 1.0f / 60.0f;
        const float cross = mv.x * to.y - mv.y * to.x, dot = mv.x * to.x + mv.y * to.y;
        const float turn = SDL_clamp(SDL_atan2f(cross, dot), -turn_rate * dt, turn_rate * dt);
        const float c = SDL_cosf(turn), s = SDL_sinf(turn);
        const Vec2 want = vec2(mv.x * c - mv.y * s, mv.x * s + mv.y * c);
        const Vec2 got = vec2_turn_towards(mv, to, turn_rate * dt);
        CHECK(got.x == want.x && got.y == want.y);
    }

    /* vec3: a share of the way, length 1; steering keeps or sets the speed. */
    const Vec3 north = vec3(0.0f, 0.0f, 1.0f), east = vec3(1.0f, 0.0f, 0.0f);
    const Vec3 half = vec3_turn_towards(north, east, 30.0f, 1.0f / 60.0f, north);
    CHECK(SDL_fabsf(half.x - half.z) < 1.0e-6f && SDL_fabsf(vec3_length(half) - 1.0f) < 1.0e-6f);
    const Vec3 all = vec3_turn_towards(north, east, 1000.0f, 1.0f, north);
    CHECK(all.x == 1.0f && all.z == 0.0f);
    const Vec3 back = vec3_turn_towards(north, vec3(0.0f, 0.0f, -1.0f), 30.0f, 1.0f / 60.0f, east);
    CHECK(back.x == 1.0f);   /* exactly opposite: no direction, the fallback */
    const Vec3 kept = vec3_steer_keep_speed(vec3(0.0f, 0.0f, 50.0f), vec3(100.0f, 0.0f, 0.0f), 2.0f, 0.1f);
    CHECK(SDL_fabsf(vec3_length(kept) - 50.0f) < 1.0e-3f && kept.x > 0.0f);
    const Vec3 set = vec3_steer_set_speed(vec3(0.0f, 0.0f, 50.0f), vec3(100.0f, 0.0f, 0.0f), 2.0f, 0.1f, 400.0f, north);
    CHECK(SDL_fabsf(vec3_length(set) - 400.0f) < 1.0e-2f && set.x > 0.0f);
    /* Bit for bit the formulas of the orbit example's seeker and of a second game's. */
    {
        const Vec3 sv = vec3(12.5f, -3.25f, 210.0f), to = vec3(-400.0f, 33.0f, 91.0f);
        const float rate = 3.5f, dt = 1.0f / 60.0f, speed = vec3_length(sv);
        Vec3 want = vec3_normalise(to, sv), now = vec3_normalise(sv, want);
        Vec3 dir = vec3_normalise(vec3_add(now, vec3_scale(vec3_sub(want, now), SDL_min(1.0f, rate * dt))), now);
        Vec3 got = vec3_steer_keep_speed(sv, to, rate, dt), exp = vec3_scale(dir, speed);
        CHECK(got.x == exp.x && got.y == exp.y && got.z == exp.z);
        want = vec3_normalise(to, north);
        now = vec3_normalise(sv, want);
        const float turn = SDL_min(1.0f, rate * dt);
        exp = vec3_scale(vec3_normalise(vec3_add(now, vec3_scale(vec3_sub(want, now), turn)), want), 640.0f);
        got = vec3_steer_set_speed(sv, to, rate, dt, 640.0f, north);
        CHECK(got.x == exp.x && got.y == exp.y && got.z == exp.z);
    }
}

/* ---- render/starfield.h -------------------------------------------------- */

static void test_starfield(void)
{
    StarfieldStyle st;
    starfield_style_default(&st, vec2(1920.0f, 1080.0f));
    CHECK(st.layer_count == 3 && st.layers[0].count == 300 && st.dust_count == 36);
    const StarfieldView view = { .travel = 1234.5f, .sway = 40.0f, .speed = 1.0f, .time = 17.25f, .tint = { 1.0f, 1.0f, 1.0f, 1.0f } };
    /* No dot: every star is a little square; no comets, no dust. */
    Renderer *r = collect();
    starfield_draw_stars(r, &st, &view, NULL);
    const Uint32 squares = collected();
    CHECK(squares > 0 && squares % (300 + 140 + 54) == 0);
    r = collect();
    starfield_draw_comets(r, &st, &view, NULL);
    starfield_draw_dust(r, &st, &view, NULL);
    CHECK(collected() == 0);
    /* Stateless: the same moment draws the same vertices; every star stays on the screen's rows. */
    r = collect();
    starfield_draw_stars(r, &st, &view, NULL);
    Uint32 n = 0;
    const Vertex *v = renderer_collected(r, &n);
    static Vertex first[(300 + 140 + 54) * 6];
    CHECK(n == squares && n <= SDL_arraysize(first));
    if (n <= SDL_arraysize(first)) SDL_memcpy(first, v, n * sizeof *v);   /* sizeof *v: one Vertex */
    r = collect();
    starfield_draw_stars(r, &st, &view, NULL);
    v = renderer_collected(r, &n);
    CHECK(n == squares && SDL_memcmp(first, v, n * sizeof *v) == 0);
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(r, 0, n, &lo, &hi) && lo.x >= -4.0f && hi.x <= 1924.0f && lo.y >= -44.0f && hi.y <= 1124.0f);
    /* With a dot: warp stretches every star (taller sprites), dust and (some time) a comet. */
    const Texture dot = renderer_test_texture(0, 16, 16);
    r = collect();
    starfield_draw_stars(r, &st, &view, &dot);
    renderer_vertex_bounds(r, 0, 6, &lo, &hi);
    const float calm = hi.y - lo.y;
    StarfieldView warp = view;
    warp.speed = 25.0f;
    r = collect();
    starfield_draw_stars(r, &st, &warp, &dot);
    renderer_vertex_bounds(r, 0, 6, &lo, &hi);
    CHECK(hi.y - lo.y > calm * 2.0f);
    r = collect();
    starfield_draw_dust(r, &st, &view, &dot);
    CHECK(collected() == 36u * 6u);
    bool comet = false, shooting = false;
    for (int s = 0; s < 4000 && !(comet && shooting); s += 3) {
        StarfieldView later = view;
        later.time = (float)s;
        r = collect();
        starfield_draw_comets(r, &st, &later, &dot);
        comet = comet || collected() > 0;
        r = collect();
        starfield_draw_shooting_stars(r, &st, &later);
        shooting = shooting || collected() > 0;
    }
    CHECK(comet && shooting);
    CHECK(starfield_wrap(-10.0f, 100.0f) == 90.0f && starfield_wrap(250.0f, 100.0f) == 50.0f);
}

/* ---- render3d/sky3d.h and chase3d.h -------------------------------------- */

static void test_sky3(void)
{
    for (int i = 0; i <= 10; i++) {
        const Vec3 p = sky3_sphere_point((float)i / 10.0f, (float)(i * 7 % 10) / 10.0f);
        CHECK(SDL_fabsf(vec3_length(p) - 1.0f) < 1.0e-5f);
    }
    CHECK(sky3_sphere_point(1.0f, 0.0f).y == 1.0f && sky3_sphere_point(0.0f, 0.3f).y == -1.0f);
    View3R v;
    view3r_init_angles(&v, vec3(1000.0f, 50.0f, -300.0f), 0.4f, 0.1f, 0.3f, 1.4f, vec2(1920.0f, 1080.0f), vec2(960.0f, 540.0f), 1.0f);
    const Sky3Stars stars = sky3_stars_default(90000.0f);
    Renderer *r = collect();
    sky3_draw_stars(r, &v, &stars, 1.0f, 3.0f);
    const Uint32 seen = collected();
    CHECK(seen > 0);
    /* Far away: flying (moving the eye) shows the same sky. */
    view3r_init_angles(&v, vec3(-5000.0f, 900.0f, 7000.0f), 0.4f, 0.1f, 0.3f, 1.4f, vec2(1920.0f, 1080.0f), vec2(960.0f, 540.0f), 1.0f);
    r = collect();
    sky3_draw_stars(r, &v, &stars, 1.0f, 3.0f);
    CHECK(collected() == seen);
    /* Dust: lines round the eye; none without a box. */
    Sky3Dust dust = sky3_dust_default(150.0f, 0.04f);
    r = collect();
    sky3_draw_dust(r, &v, &dust, vec3(0.0f, 0.0f, 300.0f));
    CHECK(collected() > 0);
    dust.box = 0.0f;
    r = collect();
    sky3_draw_dust(r, &v, &dust, vec3(0.0f, 0.0f, 300.0f));
    CHECK(collected() == 0);
}

static void test_chase3(void)
{
    const Chase3Offset behind = { 0.0f, 20.0f, -80.0f };
    Chase3 c;
    const Quat q = quat_from_yaw_pitch_roll(SDL_PI_F * 0.5f, 0.0f, 0.0f);   /* facing east */
    chase3_place(&c, q, vec3(0.0f, 0.0f, 0.0f), behind);
    CHECK(SDL_fabsf(c.pos.x + 80.0f) < 1.0e-3f && SDL_fabsf(c.pos.y - 20.0f) < 1.0e-3f && c.prev_pos.x == c.pos.x);
    /* The same as the orbit example's camera_eye wrote it. */
    const Basis3 b = quat_to_basis(q);
    const Vec3 want = vec3_add(vec3(5.0f, 6.0f, 7.0f), vec3_add(vec3_scale(b.forward, -80.0f), vec3_scale(b.up, 20.0f)));
    const Vec3 got = chase3_eye(q, vec3(5.0f, 6.0f, 7.0f), behind);
    CHECK(got.x == want.x && got.y == want.y && got.z == want.z);
    /* Eased: a turn of the craft swings the camera round a share at a time. */
    const Quat north = quat_identity();
    chase3_begin_tick(&c);
    chase3_follow(&c, north, vec3(0.0f, 0.0f, 0.0f), behind, 5.0f, false, 1.0f / 60.0f);
    const Basis3 now = quat_to_basis(c.q);
    CHECK(now.forward.x > 0.5f && now.forward.z > 0.0f);   /* still mostly east, coming round */
    const Quat k = quat_nlerp(q, north, 1.0f - SDL_expf(-5.0f * (1.0f / 60.0f)));
    CHECK(c.q.w == k.w && c.q.x == k.x && c.q.y == k.y && c.q.z == k.z);
    for (int i = 0; i < 600; i++) {
        chase3_begin_tick(&c);
        chase3_follow(&c, north, vec3(0.0f, 0.0f, 0.0f), behind, 5.0f, false, 1.0f / 60.0f);
    }
    CHECK(SDL_fabsf(c.pos.z + 80.0f) < 0.01f);
    /* Rigid: at once. Between ticks: blended. */
    chase3_begin_tick(&c);
    chase3_follow(&c, q, vec3(100.0f, 0.0f, 0.0f), behind, 5.0f, true, 1.0f / 60.0f);
    CHECK(c.q.w == q.w && c.q.y == q.y);
    const Vec3 mid = chase3_eye_at(&c, 0.5f);
    CHECK(SDL_fabsf(mid.x - (c.prev_pos.x + c.pos.x) * 0.5f) < 1.0e-3f);
    const Basis3 at0 = chase3_basis_at(&c, 0.0f);
    CHECK(SDL_fabsf(at0.forward.z - 1.0f) < 1.0e-3f);
}

/* ---- render/atlas_clip.h ------------------------------------------------- */

static void test_atlas_clip(void)
{
    AtlasClip clip;
    CHECK(atlas_clip_parse(&clip, "6 8 48 12 384 216\n") && clip.cols == 6 && clip.frames == 48 && clip.frame_h == 216);
    CHECK(!atlas_clip_parse(&clip, "6 8 49 12 384 216") && clip.cols == 0);   /* more frames than cells */
    CHECK(!atlas_clip_parse(&clip, "6 8 48 12 384") && !atlas_clip_parse(&clip, "6 -8 48 12 384 216") && !atlas_clip_parse(&clip, "6 8 48 12 9000 216"));
    CHECK(!atlas_clip_load(&clip, "assets/video/no_such_clip.txt") && clip.frames == 0);
    atlas_clip_parse(&clip, "4 2 6 10 100 50");
    CHECK(atlas_clip_length(&clip) == 0.6f);
    float blend = 0.0f;
    CHECK(atlas_clip_frame_at(&clip, 0.25f, true, &blend) == 2 && SDL_fabsf(blend - 0.5f) < 1.0e-5f);
    CHECK(atlas_clip_frame_at(&clip, 0.65f, true, &blend) == 0 && SDL_fabsf(blend - 0.5f) < 1.0e-4f);   /* round again */
    CHECK(atlas_clip_frame_at(&clip, 0.65f, false, &blend) == 5 && blend == 0.0f);                     /* held on the last */
    CHECK(atlas_clip_frame_at(&clip, -1.0f, false, &blend) == 0 && blend == 0.0f);
    /* Frame 5: column 1, row 1; half a texel in from each edge. */
    float u0, v0, u1, v1;
    atlas_clip_cell_uv(&clip, 5, &u0, &v0, &u1, &v1);
    CHECK(u0 == 100.5f / 400.0f && v0 == 50.5f / 100.0f && u1 == 199.5f / 400.0f && v1 == 99.5f / 100.0f);
    /* Drawing: one cell, or two while crossfading; nothing without a picture. */
    const Texture tex = renderer_test_texture(1, 400, 100);
    Renderer *r = collect();
    atlas_clip_draw(r, &tex, &clip, 0.2f, true, vec2(960.0f, 540.0f), 1920.0f, 1080.0f, (Color){ 1.0f, 1.0f, 1.0f, 1.0f });
    const Uint32 one = collected();
    r = collect();
    atlas_clip_draw(r, &tex, &clip, 0.25f, true, vec2(960.0f, 540.0f), 1920.0f, 1080.0f, (Color){ 1.0f, 1.0f, 1.0f, 1.0f });
    CHECK(one > 0 && collected() == one * 2);
    r = collect();
    atlas_clip_draw(r, NULL, &clip, 0.25f, true, vec2(960.0f, 540.0f), 1920.0f, 1080.0f, (Color){ 1.0f, 1.0f, 1.0f, 1.0f });
    CHECK(collected() == 0);
}

/* ---- systems/lineparse.h ------------------------------------------------- */

static void test_lineparse(void)
{
    char error[64];
    LineParse lp;
    lineparse_init(&lp, error, sizeof error);
    const char *text = "wave coils=10L,4R  # a comment\n\nguardian wyrm\t palette=3\r\nthis-line-is-far-too-long-for-the-buffer";
    char line[32];
    bool too_long = true;
    CHECK(lineparse_next_line(&lp, &text, line, sizeof line, &too_long) && SDL_strcmp(line, "wave coils=10L,4R  ") == 0 && !too_long && lp.line == 1);
    char *rest = line;
    CHECK(SDL_strcmp(lineparse_word(&rest), "wave") == 0);
    char *field = lineparse_word(&rest);
    CHECK(SDL_strcmp(field, "coils=10L,4R") == 0 && lineparse_word(&rest) == NULL);
    char *items = field + 6;
    CHECK(SDL_strcmp(lineparse_item(&items), "10L") == 0 && SDL_strcmp(lineparse_item(&items), "4R") == 0);
    CHECK(items == NULL && lineparse_item(&items) == NULL);
    CHECK(lineparse_next_line(&lp, &text, line, sizeof line, &too_long) && line[0] == '\0' && lp.line == 2);
    CHECK(lineparse_next_line(&lp, &text, line, sizeof line, &too_long) && lp.line == 3);
    rest = line;
    lineparse_word(&rest);
    CHECK(SDL_strcmp(lineparse_word(&rest), "wyrm") == 0 && SDL_strcmp(lineparse_word(&rest), "palette=3") == 0 && lineparse_word(&rest) == NULL);
    CHECK(lineparse_next_line(&lp, &text, line, sizeof line, &too_long) && too_long && SDL_strlen(line) == sizeof line - 1);
    CHECK(!lineparse_next_line(&lp, &text, line, sizeof line, &too_long) && lp.line == 4);
    /* Numbers fill the whole word, within their range. */
    int whole = 0;
    float dec = 0.0f;
    CHECK(lineparse_whole("-42", &whole) && whole == -42 && !lineparse_whole("12x", &whole) && !lineparse_whole("", &whole) && !lineparse_whole("100001", &whole));
    CHECK(lineparse_decimal("3.5", &dec) && dec == 3.5f && !lineparse_decimal("nan", &dec) && !lineparse_decimal("2e7", &dec) && !lineparse_decimal("1.5s", &dec));
    static const char *const KEYS[3] = { "moth", "sower", "wisp" };
    CHECK(lineparse_key("sower", KEYS, 3) == 1 && lineparse_key("Sower", KEYS, 3) == -1);
    /* The first mistake is kept, with its line. */
    CHECK(!lineparse_fail(&lp, "unknown creature '%s'", "bee") && lp.failed);
    lineparse_fail(&lp, "a later mistake");
    CHECK(SDL_strcmp(error, "line 4: unknown creature 'bee'") == 0);
    LineParse quiet;
    lineparse_init(&quiet, NULL, 0);
    CHECK(!lineparse_fail(&quiet, "no buffer: %d", 1) && quiet.failed);
}

/* ---- Fixes from reading the headers -------------------------------------
 * Each of these crashed, leaked, read past an array or answered wrongly
 * before (the sanitizers report the crashes and leaks). */
static void test_header_fixes(void)
{
    /* A cell wall checks the wall's number and a short row of its shape. */
    static CellWall cw;
    static const char *const SHORT[3] = { "####", "##", NULL };   /* row 1 ends early, row 2 has none */
    cellwall_begin(&cw, 500.0f, 3, vec2(10.0f, 6.0f), 2.0f, 0);
    CHECK(cw.max_hp == 1);                                         /* raised: a fresh cell is there */
    CHECK(cellwall_add(&cw, 100.0f, SHORT) == 0 && cw.cols[0] == 4 && cellwall_alive_count(&cw) == 6);
    CHECK(cellwall_alive_at(&cw, 0, 1, 1) && !cellwall_alive_at(&cw, 0, 1, 2) && !cellwall_alive_at(&cw, 0, 2, 0));
    CHECK(!cellwall_alive_at(&cw, -1, 0, 0) && !cellwall_alive_at(&cw, 1, 0, 0) && !cellwall_alive_at(&cw, CELLWALL_MAX_WALLS, 0, 0));
    CHECK(cellwall_cell(&cw, 0, 0, 3) != NULL && cellwall_cell(&cw, 0, 0, 4) == NULL && cellwall_cell(&cw, 1, 0, 0) == NULL);
    CHECK(cellwall_cell(&cw, 0, 3, 0) == NULL && cellwall_cell(&cw, -1, 0, 0) == NULL && cellwall_cell(&cw, 0, -1, 0) == NULL);
    static const char *const NO_ROW[1] = { NULL };
    CHECK(cellwall_add(&cw, 0.0f, NO_ROW) == -1 && cellwall_add(&cw, 0.0f, NULL) == -1);

    /* An unloaded clip's cell: an empty rectangle, no division by zero. */
    const AtlasClip none = { 0 };
    float u0 = 1.0f, v0 = 1.0f, u1 = 1.0f, v1 = 1.0f;
    atlas_clip_cell_uv(&none, 3, &u0, &v0, &u1, &v1);
    CHECK(u0 == 0.0f && v0 == 0.0f && u1 == 0.0f && v1 == 0.0f);
    AtlasClip clip;
    atlas_clip_parse(&clip, "4 2 6 10 100 50");
    float a0, b0, a1, b1;
    atlas_clip_cell_uv(&clip, -3, &u0, &v0, &u1, &v1);            /* clamped to frame 0 */
    atlas_clip_cell_uv(&clip, 0, &a0, &b0, &a1, &b1);
    CHECK(u0 == a0 && v0 == b0 && u1 == a1 && v1 == b1);
    atlas_clip_cell_uv(&clip, 99, &u0, &v0, &u1, &v1);            /* clamped to frame 5 */
    atlas_clip_cell_uv(&clip, 5, &a0, &b0, &a1, &b1);
    CHECK(u0 == a0 && v0 == b0 && u1 == a1 && v1 == b1);

    /* map_generate_n writes no more rooms than the caller's array holds,
     * and with room for all it is exactly map_generate. */
    static Tilemap full_map, capped_map;
    MapRoom full[MAP_ROOMS_MAX], capped[4];
    const MapRules rules = { .seed = 1234u, .cols = 60, .rows = 40, .rooms = 12, .room_min = 3, .room_max = 7, .corridor = 1 };
    capped[3] = (MapRoom){ .col = -77 };                            /* must stay untouched */
    const int few = map_generate_n(&capped_map, &rules, 32.0f, vec2(0.0f, 0.0f), capped, 3);
    CHECK(few >= 1 && few <= 3 && capped[3].col == -77);
    const int all = map_generate(&full_map, &rules, 32.0f, vec2(0.0f, 0.0f), full);
    CHECK(all > 3 && map_generate_n(&capped_map, &rules, 32.0f, vec2(0.0f, 0.0f), capped, 0) == 0);
    MapRoom again[MAP_ROOMS_MAX];
    CHECK(map_generate_n(&capped_map, &rules, 32.0f, vec2(0.0f, 0.0f), again, MAP_ROOMS_MAX) == all);
    CHECK(same_bytes(again, full, sizeof(MapRoom) * (size_t)all) && same_bytes(&capped_map, &full_map, sizeof full_map));

    /* music_reload frees the track a Music held (LeakSanitizer would report
     * it otherwise), even when the new file is missing. */
    Music m = { .frames = SDL_malloc(4 * sizeof(Sint16)), .frame_count = 2 };
    CHECK(m.frames != NULL && !music_reload(&m, "assets/music/no_such_track.ogg") && m.frames == NULL && m.frame_count == 0);

    /* The title's logo is fitted to the screen: a long name shrinks to the
     * room, a short one keeps its size exactly (every game's title as before). */
    const char *const LONG = "PERDIA STARTER PROJECTED";
    const float fitted = font_fit_size(LONG, 130.0f, 1720.0f);
    CHECK(fitted < 130.0f && SDL_fabsf(font_text_width(LONG, fitted) - 1720.0f) < 0.01f);
    CHECK(font_fit_size("PERDIA SAMPLE", 130.0f, 1720.0f) == 130.0f && font_fit_size(LONG, 130.0f, 0.0f) == 130.0f);

    /* HOW TO PLAY's accessors, from states/howto.h alone. */
    CHECK(howto_page_count() >= 1 && howto_title(-1)[0] == '\0');
}

/* HOW TO PLAY's KEYS rows and key column (engine 0.30, TD-014), for
 * whichever game this is built with: the words come from the Input handed
 * in, so a rebinding shows; the column fits the widest key words. */
static void test_howto_keys(void)
{
    Input in;
    SDL_zero(in);   /* nothing bound at all */
    char words[64];
    CHECK(SDL_strcmp(howto_keys_words(&in, ACTION_MENU, words, sizeof words), "-") == 0);
    in.keys[ACTION_MENU][0] = SDL_SCANCODE_P;
    CHECK(SDL_strcmp(howto_keys_words(&in, ACTION_MENU, words, sizeof words), "P") == 0);
    in.keys[ACTION_MENU][1] = SDL_SCANCODE_LCTRL;
    CHECK(SDL_strcmp(howto_keys_words(&in, ACTION_MENU, words, sizeof words), "P OR LEFT CTRL") == 0);
    in.mice[0] = INPUT_MOUSE_LEFT + 1;   /* the first game action: stored + 1 */
    in.keys[0][0] = SDL_SCANCODE_SPACE;
    CHECK(SDL_strcmp(howto_keys_words(&in, (Action)0, words, sizeof words), "SPACE OR MOUSE LEFT") == 0);
    char tiny[4];   /* cut short, never past the buffer, always ended */
    CHECK(SDL_strcmp(howto_keys_words(&in, ACTION_MENU, tiny, sizeof tiny), "P O") == 0);
    CHECK(SDL_strcmp(howto_keys_words(&in, ACTION_COUNT, words, sizeof words), "-") == 0);
    /* A KEYS icon is a text row, never an image, and gives its action back. */
    /* NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange): a KEYS icon is past ART_COUNT on purpose */
    CHECK(HOWTO_KEYS_OF(ACTION_MENU) > ART_COUNT && HOWTO_KEYS_OF((Action)0) > ART_COUNT);
    Action a = ACTION_COUNT;
    CHECK(!howto_keys_action(-1, 0, &a) && a == ACTION_COUNT && howto_key_words(&in, -1, 0, words, sizeof words)[0] == '\0');
    /* Every page of this game: the key column is as wide as its widest key
     * words plus the gap, and 0 on a page with no text rows. */
    input_init(&in);
    for (int p = 0; p < howto_page_count(); p++) {
        const float column = howto_key_column(&in, p);
        float widest = -1.0f;
        for (int l = 0; l < howto_line_count(p); l++) {
            howto_key_words(&in, p, l, words, sizeof words);
            if (howto_has_icon(p, l)) {
                CHECK(words[0] == '\0' && !howto_keys_action(p, l, &a));
                continue;
            }
            widest = SDL_max(widest, screen_text_width(words, tune.howto_name_size));   /* in the theme's face, as the screen measures */
        }
        CHECK(widest < 0.0f ? column == 0.0f : SDL_fabsf(column - (widest + (float)HOWTO_KEY_GAP)) < 0.01f);
    }
    input_shutdown(&in);
}

int main(void)
{
    printf("test_parts\n");
    test_header_fixes();
    test_howto_keys();
    test_cellwall();
    test_shots2d();
    test_scales_compose();
    test_aim2_and_turns();
    test_starfield();
    test_sky3();
    test_chase3();
    test_atlas_clip();
    test_lineparse();
    return test_finish();
}
