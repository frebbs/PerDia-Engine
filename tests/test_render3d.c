/* =============================================================================
 * tests/test_render3d.c: the 3D view helpers (render3d/), with no window
 *
 * The projection (view3d.h), the far-to-near list (painter3d.h), the 3D
 * shapes (mesh3d.h) and upright pictures (billboard.h, also through a rolled camera); and the renderer's
 * textured triangles and atlas mode, which pictures in a 3D view rely on. The shapes are drawn into a renderer that only
 * collects vertices (no window, no GPU), so the test can count what a
 * drawing call produced.
 * ============================================================================= */

#include <math.h>   /* INFINITY, NAN */
#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/parallax.h"
#include "render/renderer.h"
#include "render3d/billboard.h"
#include "render3d/clip3d.h"
#include "render3d/math3d.h"
#include "render3d/mesh3d.h"
#include "render3d/mesh3d_oriented.h"
#include "render3d/orient3d.h"
#include "render3d/painter3d.h"
#include "render3d/particle3d.h"
#include "render3d/view3d.h"

static const Vec2 SCREEN = { 1920.0f, 1080.0f };
static const Vec2 MIDDLE = { 960.0f, 540.0f };

static void test_projection(void)
{
    View3 v;
    const Vec2 mid = MIDDLE;
    view3_init(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, mid, 1.0f);   /* north, level, 90 degrees across */
    Vec2 s;
    float depth = 0.0f;
    /* Straight ahead: the middle of the screen, at its distance. */
    CHECK(view3_project(&v, vec3(0.0f, 0.0f, 100.0f), &s, &depth) && s.x == mid.x && s.y == mid.y && depth == 100.0f);
    /* 90 degrees across: a point 45 degrees to the right lands on the screen's right edge. */
    CHECK(view3_project(&v, vec3(100.0f, 0.0f, 100.0f), &s, NULL) && SDL_fabsf(s.x - 1920.0f) < 0.01f);
    /* Up in the world is up the screen (smaller y); twice as far is half as far from the middle. */
    CHECK(view3_project(&v, vec3(0.0f, 50.0f, 100.0f), &s, NULL) && s.y < mid.y);
    Vec2 far;
    CHECK(view3_project(&v, vec3(0.0f, 50.0f, 200.0f), &far, NULL) && SDL_fabsf((mid.y - far.y) * 2.0f - (mid.y - s.y)) < 0.01f);
    /* Behind the camera, or nearer than the near plane: not drawn. */
    CHECK(!view3_project(&v, vec3(0.0f, 0.0f, -10.0f), &s, NULL) && !view3_project(&v, vec3(0.0f, 0.0f, 0.5f), &s, NULL));
    /* Pitched down: a point below and ahead comes up towards the middle. */
    view3_init(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, SDL_PI_F / 4.0f, SDL_PI_F * 0.5f, SCREEN, mid, 1.0f);
    CHECK(view3_project(&v, vec3(0.0f, -100.0f, 100.0f), &s, NULL) && SDL_fabsf(s.y - mid.y) < 0.01f);
    /* Turned a quarter to face east: east is ahead, north is to the LEFT. */
    view3_init(&v, vec3(0.0f, 0.0f, 0.0f), SDL_PI_F * 0.5f, 0.0f, SDL_PI_F * 0.5f, SCREEN, mid, 1.0f);
    CHECK(view3_project(&v, vec3(100.0f, 0.0f, 0.0f), &s, &depth) && SDL_fabsf(s.x - mid.x) < 0.01f && SDL_fabsf(depth - 100.0f) < 0.01f);
    CHECK(view3_project(&v, vec3(100.0f, 0.0f, 50.0f), &s, NULL) && s.x < mid.x);
    CHECK(view3_depth(&v, vec3(0.0f, 0.0f, 100.0f)) < 0.01f);   /* due north is beside it, not ahead */
    const Vec3 f = view3_forward_flat(&v), r = view3_right(&v);
    CHECK(SDL_fabsf(f.x - 1.0f) < 0.001f && SDL_fabsf(r.z + 1.0f) < 0.001f);   /* facing east, its right is south */
    /* The cheap visibility test: in front and inside the view, yes; behind, beyond the reach or far off to a side, no. */
    CHECK(view3_sphere_visible(&v, vec3(500.0f, 0.0f, 0.0f), 10.0f, 1000.0f));
    CHECK(!view3_sphere_visible(&v, vec3(-500.0f, 0.0f, 0.0f), 10.0f, 1000.0f));
    CHECK(!view3_sphere_visible(&v, vec3(2000.0f, 0.0f, 0.0f), 10.0f, 1000.0f));
    CHECK(!view3_sphere_visible(&v, vec3(100.0f, 0.0f, 900.0f), 10.0f, 1000.0f));
    CHECK(view3_sphere_visible(&v, vec3(100.0f, 0.0f, 120.0f), 30.0f, 1000.0f));   /* reaching in from just off the edge */
    /* angle_delta takes the short way round. */
    CHECK(SDL_fabsf(angle_delta(3.0f, -3.0f) - (2.0f * SDL_PI_F - 6.0f)) < 0.001f);
    /* Many turns apart: still the short way. A difference that is infinite,
     * not a number, or too large for a float to take a turn off, gives 0
     * rather than a loop that never ends. */
    CHECK(SDL_fabsf(angle_delta(0.0f, 1.0f + 200.0f * SDL_PI_F) - 1.0f) < 0.01f);
    const float inf = INFINITY, nan = NAN;   /* from <math.h> */
    CHECK(angle_delta(0.0f, inf) == 0.0f && angle_delta(-inf, 0.0f) == 0.0f && angle_delta(0.0f, nan) == 0.0f);
    CHECK(angle_delta(0.0f, 1.0e30f) == 0.0f);
}

static void test_painter(void)
{
    static Painter3 p;   /* big: static */
    painter3_clear(&p);
    painter3_add(&p, 10.0f, 1, 100);
    painter3_add(&p, 50.0f, 2, 200);
    painter3_add(&p, 10.0f, 3, 300);
    painter3_add(&p, 30.0f, 4, 400);
    painter3_sort(&p);
    /* Far first; equal depths in the order they were added. */
    CHECK(p.count == 4 && p.items[0].index == 200 && p.items[1].index == 400 && p.items[2].index == 100 && p.items[3].index == 300);
    painter3_clear(&p);
    for (int i = 0; i < PAINTER3_MAX + 5; i++) painter3_add(&p, (float)i, 0, (Uint32)i);
    CHECK(p.count == PAINTER3_MAX && p.dropped == 5);
    /* A depth that is not a number has no place in the order: refused and counted. */
    painter3_clear(&p);
    CHECK(!painter3_add(&p, NAN, 1, 1) && painter3_add(&p, 5.0f, 1, 2) && p.count == 1 && p.dropped == 1);
}

static Renderer *collecting_renderer(void);   /* defined below, with the drawing tests */

/* The batch says how full it is, and counts what it had to refuse. */
static void test_renderer_stats(void)
{
    Renderer *r = collecting_renderer();
    const Vec2 a = vec2(0.0f, 0.0f), b = vec2(10.0f, 0.0f), c = vec2(0.0f, 10.0f);
    const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    renderer_triangle(r, a, b, c, white);
    renderer_line(r, a, b, 2.0f, white);
    RendererStats s = renderer_stats(r);
    CHECK(s.vertices == 9 && s.runs == 1 && s.dropped == 0);
    /* Two vertices short of full: a triangle does not fit and is counted, not drawn. */
    r->vertex_count = RENDERER_MAX_VERTICES - 2;
    renderer_triangle(r, a, b, c, white);
    renderer_line(r, a, b, 2.0f, white);
    s = renderer_stats(r);
    CHECK(s.vertices == RENDERER_MAX_VERTICES - 2 && s.dropped == 3 + 6);
}

/* A renderer that only collects vertices (no window, no GPU): enough to
 * count what a drawing call produced. */
static Renderer *collecting_renderer(void)
{
    static Renderer r;
    static Vertex vertices[RENDERER_MAX_VERTICES];
    renderer_begin_collect(&r, vertices, RENDERER_MAX_VERTICES);   /* the engine's own headless mode (renderer.h) */
    return &r;
}

static void test_mesh(void)
{
    static const Vec3 POINTS[] = { { 0, 0, 0 }, { 0, 1, 0 }, { -1, 1, 0 }, { 1, 1, 0 }, { 0, 2, 0 } };
    static const Mesh3Line LINES[] = { { 0, 1, 0 } };
    static const Mesh3Face FACES[] = { { 2, 3, 4, 1, 0, MESH3_EDGES_ALL } };
    const Mesh3 mesh = { POINTS, 5, LINES, 1, FACES, 1 };
    const Color palette[2] = { { 1, 1, 1, 1 }, { 0.1f, 0.1f, 0.1f, 1 } };
    const Mesh3Style style = { .palette = palette, .line_width = 2.0f, .brightness = 1.0f };
    View3 v;
    view3_init(&v, vec3(0.0f, 1.0f, -10.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    Renderer *r = collecting_renderer();
    mesh3_draw(r, &v, &mesh, vec3(0.0f, 0.0f, 0.0f), 1.0f, 0.0f, &style);
    /* One line (6 vertices) and one face: its fill (3) and three outlines (18). */
    CHECK(r->vertex_count == 6 + 3 + 18);
    /* Behind the camera: nothing at all. */
    r = collecting_renderer();
    mesh3_draw(r, &v, &mesh, vec3(0.0f, 0.0f, -20.0f), 1.0f, 0.0f, &style);
    CHECK(r->vertex_count == 0);
}

static void test_vectors(void)
{
    const Vec3 east = vec3(1.0f, 0.0f, 0.0f), up = vec3(0.0f, 1.0f, 0.0f), north = vec3(0.0f, 0.0f, 1.0f);
    const Vec3 c = vec3_cross(up, north);   /* with x east, y up, z north: up x north = east */
    CHECK(c.x == east.x && c.y == 0.0f && c.z == 0.0f);
    CHECK(vec3_dot(east, north) == 0.0f && vec3_length(vec3(3.0f, 4.0f, 0.0f)) == 5.0f);
    const Vec3 n = vec3_normalise(vec3(0.0f, 0.0f, 0.0f), up);   /* no direction: the fallback */
    CHECK(n.y == 1.0f);
    const Vec3 half = vec3_lerp(vec3(0.0f, 0.0f, 0.0f), vec3(2.0f, 4.0f, 6.0f), 0.5f);
    CHECK(half.x == 1.0f && half.y == 2.0f && half.z == 3.0f);
}

/* A texture that counts as loaded: the renderer only compares the GPU
 * pointer, so any non-NULL address will do in a test that never draws. */
static Texture fake_texture(void)
{
    static int stand_in;
    return (Texture){ .gpu_texture = (SDL_GPUTexture *)(void *)&stand_in, .width = 512, .height = 512 };
}

static void test_textured(void)
{
    Renderer *r = collecting_renderer();
    const Texture tex = fake_texture();
    /* A textured triangle: three vertices with the given texture coordinates. */
    renderer_textured_triangle(r, &tex, vec2(0, 0), vec2(10, 0), vec2(0, 10), vec2(0.1f, 0.2f), vec2(0.3f, 0.2f), vec2(0.1f, 0.4f),
                               (Color){ 1, 1, 1, 1 });
    CHECK(r->vertex_count == 3 && r->vertices[1].u == 0.3f && r->vertices[2].v == 0.4f && r->run_count == 1);
    /* Not loaded: nothing. */
    const Texture none = { 0 };
    renderer_textured_triangle(r, &none, vec2(0, 0), vec2(1, 0), vec2(0, 1), vec2(0, 0), vec2(1, 0), vec2(0, 1), (Color){ 1, 1, 1, 1 });
    CHECK(r->vertex_count == 3);
    /* Without the atlas mode a line goes back to the white texture: a second run. */
    renderer_line(r, vec2(0, 0), vec2(5, 5), 1.0f, (Color){ 1, 1, 1, 1 });
    CHECK(r->run_count == 2 && r->vertices[3].u == 0.5f);
    /* In the atlas mode, lines and fills sample the atlas's white spot and share its run. */
    r = collecting_renderer();
    renderer_set_atlas(r, &tex, 0.9f, 0.95f);
    renderer_textured_triangle(r, &tex, vec2(0, 0), vec2(10, 0), vec2(0, 10), vec2(0, 0), vec2(1, 0), vec2(0, 1), (Color){ 1, 1, 1, 1 });
    renderer_line(r, vec2(0, 0), vec2(5, 5), 1.0f, (Color){ 1, 1, 1, 1 });
    renderer_triangle(r, vec2(0, 0), vec2(1, 0), vec2(0, 1), (Color){ 1, 0, 0, 1 });
    renderer_textured_triangle(r, &tex, vec2(0, 0), vec2(10, 0), vec2(0, 10), vec2(0, 0), vec2(1, 0), vec2(0, 1), (Color){ 1, 1, 1, 1 });
    CHECK(r->run_count == 1 && r->vertex_count == 3 + 6 + 3 + 3 && r->vertices[3].u == 0.9f && r->vertices[9].v == 0.95f);
    /* Leaving the atlas mode: shapes use the white texture again. */
    renderer_set_atlas(r, NULL, 0.0f, 0.0f);
    renderer_line(r, vec2(0, 0), vec2(5, 5), 1.0f, (Color){ 1, 1, 1, 1 });
    CHECK(r->run_count == 2 && r->vertices[15].u == 0.5f);
}

static void test_billboard(void)
{
    View3 v;
    view3_init(&v, vec3(0.0f, 50.0f, 0.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);   /* level, eye 50 up */
    const Texture tex = fake_texture();
    Renderer *r = collecting_renderer();
    /* A 20 x 100 picture standing on the ground 100 ahead: its bottom below the middle, its top above. */
    CHECK(billboard3_draw(r, &v, &tex, vec3(0.0f, 0.0f, 100.0f), 20.0f, 100.0f, vec2(0.25f, 0.0f), vec2(0.5f, 0.5f), (Color){ 1, 1, 1, 1 }));
    CHECK(r->vertex_count == 6);
    float top = 1.0e9f, bottom = -1.0e9f, left = 1.0e9f, right = -1.0e9f;
    for (Uint32 i = 0; i < r->vertex_count; i++) {
        top = SDL_min(top, r->vertices[i].y);
        bottom = SDL_max(bottom, r->vertices[i].y);
        left = SDL_min(left, r->vertices[i].x);
        right = SDL_max(right, r->vertices[i].x);
    }
    CHECK(bottom > MIDDLE.y && top < MIDDLE.y);
    /* 90 degrees across a 1920-wide screen: focal 960; 20 wide at 100 away is 192 on the screen. */
    CHECK(SDL_fabsf((right - left) - 192.0f) < 0.5f);
    /* The texture region's corners reach the picture's corners. */
    bool has_tl = false;
    for (Uint32 i = 0; i < r->vertex_count; i++) has_tl = has_tl || (r->vertices[i].u == 0.25f && r->vertices[i].v == 0.0f && r->vertices[i].y == top);
    CHECK(has_tl);
    /* Behind the camera, or not loaded: nothing. */
    r = collecting_renderer();
    const Texture none = { 0 };
    CHECK(!billboard3_draw(r, &v, &tex, vec3(0.0f, 0.0f, -100.0f), 20.0f, 100.0f, vec2(0, 0), vec2(1, 1), (Color){ 1, 1, 1, 1 }));
    CHECK(!billboard3_draw(r, &v, &none, vec3(0.0f, 0.0f, 100.0f), 20.0f, 100.0f, vec2(0, 0), vec2(1, 1), (Color){ 1, 1, 1, 1 }));
    CHECK(r->vertex_count == 0);
}

/* billboard3_draw_roll: through a level View3R, the same corners as
 * billboard3_draw; through a camera rolled a quarter turn right, corners
 * worked out by hand. */
static bool has_corner(const Renderer *r, Vec2 at, Vec2 uv)
{
    for (Uint32 i = 0; i < r->vertex_count; i++) {
        const bool here = SDL_fabsf(r->vertices[i].x - at.x) < 0.01f && SDL_fabsf(r->vertices[i].y - at.y) < 0.01f;
        if (here && r->vertices[i].u == uv.x && r->vertices[i].v == uv.y) return true;
    }
    return false;
}

static void test_billboard_roll(void)
{
    const Texture tex = fake_texture();
    const Color white = { 1, 1, 1, 1 };
    const Vec2 uv0 = vec2(0.25f, 0.0f), uv1 = vec2(0.5f, 0.5f);
    const Vec3 foot = vec3(0.0f, 0.0f, 100.0f);
    /* No roll: the six vertices of billboard3_draw, to a hundredth of a pixel. */
    View3 flat;
    view3_init(&flat, vec3(0.0f, 50.0f, 0.0f), 0.3f, 0.2f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    View3R level;
    view3r_from_view3(&level, &flat);
    Renderer *r = collecting_renderer();
    CHECK(billboard3_draw(r, &flat, &tex, foot, 20.0f, 100.0f, uv0, uv1, white));
    CHECK(billboard3_draw_roll(r, &level, &tex, foot, 20.0f, 100.0f, uv0, uv1, white) && r->vertex_count == 12);
    for (Uint32 i = 0; i < 6; i++) {
        CHECK(SDL_fabsf(r->vertices[i].x - r->vertices[i + 6].x) < 0.01f);
        CHECK(SDL_fabsf(r->vertices[i].y - r->vertices[i + 6].y) < 0.01f);
    }
    /* Rolled a quarter turn right, eye at the origin facing north, focal 960:
     * the camera's right is the world's down and its up the world's east.
     * The foot, straight ahead 100 away, lands on the middle (960, 540). The
     * top, 100 above it, is 100 to the camera's LEFT: 960 - 100 * 960 / 100
     * = 0, so (0, 540). The width runs east, the camera's up: half of 20 at
     * 100 away is 10 * 9.6 = 96 pixels, so the right side is 96 HIGHER on
     * the screen and the left side 96 lower. */
    View3R rolled;
    view3r_init_angles(&rolled, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    r = collecting_renderer();
    CHECK(billboard3_draw_roll(r, &rolled, &tex, foot, 20.0f, 100.0f, uv0, uv1, white) && r->vertex_count == 6);
    CHECK(has_corner(r, vec2(0.0f, 636.0f), uv0));                    /* top left */
    CHECK(has_corner(r, vec2(0.0f, 444.0f), vec2(uv1.x, uv0.y)));     /* top right */
    CHECK(has_corner(r, vec2(960.0f, 444.0f), uv1));                  /* bottom right */
    CHECK(has_corner(r, vec2(960.0f, 636.0f), vec2(uv0.x, uv1.y)));   /* bottom left */
    /* Behind the rolled camera, or not loaded: nothing. */
    r = collecting_renderer();
    const Texture none = { 0 };
    CHECK(!billboard3_draw_roll(r, &rolled, &tex, vec3(0.0f, 0.0f, -100.0f), 20.0f, 100.0f, uv0, uv1, white));
    CHECK(!billboard3_draw_roll(r, &rolled, &none, foot, 20.0f, 100.0f, uv0, uv1, white));
    CHECK(r->vertex_count == 0);
}

/* render3d/particle3d.h: the pool, the tick, the ground, the painter. */
static float flat_ground(const void *ctx, float x, float z)
{
    (void)x;
    (void)z;
    return *(const float *)ctx;
}

static void test_particles3(void)
{
    static Particles3 ps;   /* static: big */
    particles3_init(&ps, 7);
    CHECK(particles3_alive(&ps) == 0);
    Particle3 *p = particle3_spawn(&ps, PARTICLE3_SPARK, vec3(0.0f, 10.0f, 0.0f));
    CHECK(p != NULL && p->alive && p->life > 0.0f);
    p->vel = vec3(0.0f, -100.0f, 0.0f);
    Particle3 *s = particle3_spawn(&ps, PARTICLE3_SMOKE, vec3(5.0f, 10.0f, 0.0f));
    s->vel = vec3(0.0f, -100.0f, 0.0f);
    s->life = 10.0f;
    const float floor = 0.0f;
    for (int k = 0; k < 30; k++) particles3_update(&ps, 1.0f / 60.0f, flat_ground, &floor);
    CHECK(!ps.items[0].alive);                       /* the spark died on the ground */
    CHECK(ps.items[1].alive && ps.items[1].pos.y == 0.0f);   /* the smoke rests on it */
    /* Life runs out. */
    for (int k = 0; k < 700; k++) particles3_update(&ps, 1.0f / 60.0f, NULL, NULL);
    CHECK(particles3_alive(&ps) == 0);
    /* The pool fills and then refuses. */
    int made = 0;
    while (particle3_spawn(&ps, PARTICLE3_GLOW, vec3(0.0f, 0.0f, 0.0f)) != NULL && made <= PARTICLE3_MAX) made++;
    CHECK(made == PARTICLE3_MAX);
    particles3_clear(&ps);
    CHECK(particles3_alive(&ps) == 0);
    /* The effects make particles, the same ones from the same seed. */
    particles3_init(&ps, 7);
    particles3_explosion(&ps, vec3(0.0f, 50.0f, 100.0f), (Color){ 1.0f, 0.5f, 0.2f, 1.0f }, 10.0f, 12);
    const int n = particles3_alive(&ps);
    CHECK(n >= 12);
    static Particles3 again;
    particles3_init(&again, 7);
    particles3_explosion(&again, vec3(0.0f, 50.0f, 100.0f), (Color){ 1.0f, 0.5f, 0.2f, 1.0f }, 10.0f, 12);
    CHECK(same_bytes(&ps.items, &again.items, sizeof ps.items));
    /* Those in front of the camera go into the painter; those behind do not. */
    View3 v;
    view3_init(&v, vec3(0.0f, 50.0f, 0.0f), 0.0f, 0.0f, 1.0f, vec2(1920.0f, 1080.0f), vec2(960.0f, 540.0f), 1.0f);
    static Painter3 painter;
    painter3_clear(&painter);
    CHECK(particles3_add_to_painter(&ps, &painter, &v, 3, 0.0f, 1.0f) == n);
    particles3_clear(&ps);
    particle3_spawn(&ps, PARTICLE3_GLOW, vec3(0.0f, 50.0f, -100.0f));   /* behind */
    painter3_clear(&painter);
    CHECK(particles3_add_to_painter(&ps, &painter, &v, 3, 0.0f, 1.0f) == 0);
    particles3_motes(&ps, vec3(0.0f, 0.0f, 0.0f), (Color){ 0.5f, 1.0f, 0.5f, 1.0f }, 2.0f, 5);
    CHECK(particles3_alive(&ps) == 6);
}
/* render3d/clip3d.h: lines and triangles cut at the near plane. */
static void test_clip_segment(void)
{
    View3 v;
    view3_init(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);   /* north, level, near plane 1 ahead */
    View3Point a, b;
    /* Crossing the plane: the end behind is moved exactly onto it, half way along here; the other end stays. */
    CHECK(view3_clip_segment(&v, vec3(4.0f, 2.0f, -1.0f), vec3(0.0f, 0.0f, 3.0f), &a, &b));
    CHECK(a.ahead == v.near && SDL_fabsf(a.right - 2.0f) < 0.0001f && SDL_fabsf(a.up - 1.0f) < 0.0001f);
    CHECK(b.right == 0.0f && b.up == 0.0f && b.ahead == 3.0f);
    /* The other way round: the ends keep their order. */
    CHECK(view3_clip_segment(&v, vec3(0.0f, 0.0f, 3.0f), vec3(4.0f, 2.0f, -1.0f), &a, &b));
    CHECK(a.ahead == 3.0f && b.ahead == v.near && SDL_fabsf(b.right - 2.0f) < 0.0001f);
    /* Wholly in front: untouched. */
    CHECK(view3_clip_segment(&v, vec3(-5.0f, 1.0f, 2.0f), vec3(7.0f, -3.0f, 50.0f), &a, &b));
    CHECK(a.right == -5.0f && a.up == 1.0f && a.ahead == 2.0f && b.right == 7.0f && b.up == -3.0f && b.ahead == 50.0f);
    /* Wholly behind (or nearer than the plane): rejected, the outputs left alone. */
    a.ahead = 77.0f;
    CHECK(!view3_clip_segment(&v, vec3(0.0f, 0.0f, -5.0f), vec3(3.0f, 0.0f, 0.5f), &a, &b) && a.ahead == 77.0f);
    /* The world form: the same cut, as world points; with a turned and pitched camera the cut end is on the plane. */
    Vec3 wa = vec3(4.0f, 2.0f, -1.0f), wb = vec3(0.0f, 0.0f, 3.0f);
    CHECK(view3_clip_segment_world(&v, &wa, &wb));
    CHECK(SDL_fabsf(wa.x - 2.0f) < 0.0001f && SDL_fabsf(wa.y - 1.0f) < 0.0001f && SDL_fabsf(wa.z - 1.0f) < 0.0001f && wb.z == 3.0f);
    view3_init(&v, vec3(10.0f, 5.0f, -3.0f), 0.7f, 0.3f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 2.0f);
    wa = vec3_sub(v.eye, vec3_scale(view3_forward_flat(&v), 30.0f));   /* behind the camera */
    wb = vec3_add(v.eye, vec3_scale(view3_forward_flat(&v), 40.0f));   /* ahead of it */
    const Vec3 ahead = wb;
    CHECK(view3_clip_segment_world(&v, &wa, &wb) && SDL_fabsf(view3_depth(&v, wa) - v.near) < 0.001f);
    CHECK(wb.x == ahead.x && wb.y == ahead.y && wb.z == ahead.z);
    wa = vec3_sub(v.eye, vec3_scale(view3_forward_flat(&v), 30.0f));
    wb = wa;
    wb.x += 1.0f;
    CHECK(!view3_clip_segment_world(&v, &wa, &wb));
    /* Drawing: a crossing line is one line (6 vertices) whose every vertex is a sane place; one behind is nothing. */
    view3_init(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    Renderer *r = collecting_renderer();
    CHECK(view3_line(r, &v, vec3(1.0f, -1.0f, -4.0f), vec3(1.0f, -1.0f, 20.0f), 2.0f, (Color){ 1, 1, 1, 1 }) && r->vertex_count == 6);
    bool sane = true;
    for (Uint32 i = 0; i < r->vertex_count; i++) sane = sane && SDL_fabsf(r->vertices[i].x) < 10000.0f && SDL_fabsf(r->vertices[i].y) < 10000.0f;
    CHECK(sane);
    CHECK(!view3_line(r, &v, vec3(1.0f, -1.0f, -4.0f), vec3(1.0f, -1.0f, -2.0f), 2.0f, (Color){ 1, 1, 1, 1 }) && r->vertex_count == 6);
    /* A line wholly in front lands where view3_project puts its ends: the same vertices as drawing it by hand. */
    Vec2 sa = { 0.0f, 0.0f }, sb = { 0.0f, 0.0f };
    CHECK(view3_project(&v, vec3(-3.0f, 2.0f, 10.0f), &sa, NULL) && view3_project(&v, vec3(5.0f, 1.0f, 30.0f), &sb, NULL));
    r = collecting_renderer();
    renderer_line(r, sa, sb, 2.0f, (Color){ 1, 1, 1, 1 });
    CHECK(view3_line(r, &v, vec3(-3.0f, 2.0f, 10.0f), vec3(5.0f, 1.0f, 30.0f), 2.0f, (Color){ 1, 1, 1, 1 }) && r->vertex_count == 12);
    CHECK(same_bytes(&r->vertices[0], &r->vertices[6], 6 * sizeof r->vertices[0]));
}

static bool near_uv(Vec2 uv, float u, float w)
{
    return SDL_fabsf(uv.x - u) < 0.0001f && SDL_fabsf(uv.y - w) < 0.0001f;
}

static void test_clip_triangle(void)
{
    View3 v;
    view3_init(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    const Vec2 uvs[3] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f } };
    Clip3Vertex out[CLIP3_MAX_VERTICES];
    /* All in front: the triangle as it was. */
    const Vec3 front[3] = { { 0.0f, 0.0f, 5.0f }, { -1.0f, 0.0f, 3.0f }, { 1.0f, 0.0f, 3.0f } };
    CHECK(view3_clip_triangle(&v, front, uvs, out) == 3 && out[0].at.ahead == 5.0f && out[1].at.right == -1.0f && near_uv(out[2].uv, 0.0f, 1.0f));
    /* One corner behind: it is cut off, leaving four corners. Each cut is half way along its edge here (from 3 ahead to 1 behind, the plane at 1). */
    const Vec3 one[3] = { { 0.0f, 0.0f, -1.0f }, { -1.0f, 0.0f, 3.0f }, { 1.0f, 0.0f, 3.0f } };
    CHECK(view3_clip_triangle(&v, one, uvs, out) == 4);
    CHECK(out[0].at.ahead == v.near && near_uv(out[0].uv, 0.5f, 0.0f) && SDL_fabsf(out[0].at.right + 0.5f) < 0.0001f);   /* on the edge to the second corner */
    CHECK(out[1].at.ahead == 3.0f && near_uv(out[1].uv, 1.0f, 0.0f) && out[2].at.ahead == 3.0f && near_uv(out[2].uv, 0.0f, 1.0f));
    CHECK(out[3].at.ahead == v.near && near_uv(out[3].uv, 0.0f, 0.5f) && SDL_fabsf(out[3].at.right - 0.5f) < 0.0001f);    /* on the edge from the third */
    /* Two corners behind: the tip in front is left, three corners. */
    const Vec3 two[3] = { { 0.0f, 0.0f, 3.0f }, { -1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, -1.0f } };
    CHECK(view3_clip_triangle(&v, two, uvs, out) == 3);
    CHECK(out[0].at.ahead == 3.0f && near_uv(out[0].uv, 0.0f, 0.0f));
    CHECK(out[1].at.ahead == v.near && near_uv(out[1].uv, 0.5f, 0.0f) && out[2].at.ahead == v.near && near_uv(out[2].uv, 0.0f, 0.5f));
    /* A cut a quarter of the way: the texture coordinates follow. No coordinates given: zeros. */
    const Vec3 quarter[3] = { { 0.0f, 0.0f, 2.0f }, { 0.0f, 4.0f, -2.0f }, { 1.0f, 0.0f, 2.0f } };
    CHECK(view3_clip_triangle(&v, quarter, uvs, out) == 4 && out[1].at.ahead == v.near && near_uv(out[1].uv, 0.25f, 0.0f) && SDL_fabsf(out[1].at.up - 1.0f) < 0.0001f);
    CHECK(view3_clip_triangle(&v, quarter, NULL, out) == 4 && near_uv(out[1].uv, 0.0f, 0.0f));
    /* All behind: nothing. */
    const Vec3 behind[3] = { { 0.0f, 0.0f, -3.0f }, { -1.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, 0.5f } };
    CHECK(view3_clip_triangle(&v, behind, uvs, out) == 0);
    /* Drawing: 3 corners are one triangle, 4 are two; flat and textured. */
    const Color white = { 1, 1, 1, 1 };
    Renderer *r = collecting_renderer();
    CHECK(view3_triangle(r, &v, front[0], front[1], front[2], white) && r->vertex_count == 3);
    CHECK(view3_triangle(r, &v, one[0], one[1], one[2], white) && r->vertex_count == 3 + 6);
    CHECK(view3_triangle(r, &v, two[0], two[1], two[2], white) && r->vertex_count == 3 + 6 + 3);
    CHECK(!view3_triangle(r, &v, behind[0], behind[1], behind[2], white) && r->vertex_count == 3 + 6 + 3);
    /* A cut corner is projected from the plane: the first one above sits 0.5 left at 1 ahead, focal 960. */
    CHECK(SDL_fabsf(r->vertices[3].x - (MIDDLE.x - 480.0f)) < 0.01f && SDL_fabsf(r->vertices[3].y - MIDDLE.y) < 0.01f);
    const Texture tex = fake_texture();
    const Texture none = { 0 };
    r = collecting_renderer();
    CHECK(view3_textured_triangle(r, &v, &tex, one[0], one[1], one[2], uvs[0], uvs[1], uvs[2], white) && r->vertex_count == 6);
    CHECK(SDL_fabsf(r->vertices[0].u - 0.5f) < 0.0001f && r->vertices[1].u == 1.0f && r->vertices[2].v == 1.0f && SDL_fabsf(r->vertices[5].v - 0.5f) < 0.0001f);
    CHECK(!view3_textured_triangle(r, &v, &none, one[0], one[1], one[2], uvs[0], uvs[1], uvs[2], white));
    CHECK(!view3_textured_triangle(r, &v, &tex, behind[0], behind[1], behind[2], uvs[0], uvs[1], uvs[2], white) && r->vertex_count == 6);
}

static void test_mesh_clipped(void)
{
    static const Vec3 POINTS[] = { { 0, 0, 0 }, { 0, 1, 0 }, { -1, 1, 0 }, { 1, 1, 0 }, { 0, 2, 0 } };
    static const Mesh3Line LINES[] = { { 0, 1, 0 } };
    static const Mesh3Face FACES[] = { { 2, 3, 4, 1, 0, MESH3_EDGES_ALL } };
    const Mesh3 mesh = { POINTS, 5, LINES, 1, FACES, 1 };
    const Color palette[2] = { { 1, 1, 1, 1 }, { 0.1f, 0.1f, 0.1f, 1 } };
    const Vec3 light = vec3(0.0f, 0.6f, 0.8f);
    const Mesh3Style style = { .palette = palette, .line_width = 2.0f, .line_ref_depth = 20.0f, .brightness = 0.9f, .light = &light, .ambient = 0.3f };
    View3 v;
    view3_init(&v, vec3(0.0f, 1.0f, -10.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    /* Fully in front: the same picture as mesh3_draw, vertex for vertex. */
    enum { WHOLE = 6 + 3 + 18 };
    Vertex plain[WHOLE];
    Renderer *r = collecting_renderer();
    mesh3_draw(r, &v, &mesh, vec3(0.5f, 0.0f, 0.0f), 1.5f, 0.4f, &style);
    CHECK(r->vertex_count == WHOLE);
    SDL_memcpy(plain, r->vertices, sizeof plain);
    r = collecting_renderer();
    mesh3_draw_clipped(r, &v, &mesh, vec3(0.5f, 0.0f, 0.0f), 1.5f, 0.4f, &style);
    CHECK(r->vertex_count == WHOLE && same_bytes(plain, r->vertices, sizeof plain));
    /* Turned a quarter beside the camera, the shape reaches from in front
     * of the near plane to behind it: mesh3_draw gives up, the clipped
     * draw shows the part in front. */
    const Vec3 beside = vec3(0.3f, 0.0f, -8.7f);   /* its points are 2.3, 1.3 and 0.3 ahead: one corner of the face is behind */
    r = collecting_renderer();
    mesh3_draw(r, &v, &mesh, beside, 1.0f, SDL_PI_F * 0.5f, &style);
    CHECK(r->vertex_count == 0);
    mesh3_draw_clipped(r, &v, &mesh, beside, 1.0f, SDL_PI_F * 0.5f, &style);
    /* The line (in front: 6), the face with one corner cut off (four corners: 6) and its three outlines, two of them shortened (18). */
    CHECK(r->vertex_count == 6 + 6 + 18);
    bool sane = true;
    for (Uint32 i = 0; i < r->vertex_count; i++) sane = sane && SDL_fabsf(r->vertices[i].x) < 10000.0f && SDL_fabsf(r->vertices[i].y) < 10000.0f;
    CHECK(sane);
    /* Wholly behind: nothing from either. */
    r = collecting_renderer();
    mesh3_draw_clipped(r, &v, &mesh, vec3(0.0f, 0.0f, -20.0f), 1.0f, 0.0f, &style);
    CHECK(r->vertex_count == 0);
}

/* The renderer's collecting mode (renderer_begin_collect): shapes land in
 * the test's own array, in order, split into runs by texture. */
static void test_collect_shapes(void)
{
    static Renderer r;          /* static: a Renderer is big (its run list) */
    static Vertex buffer[64];   /* the test owns this; the renderer borrows it */
    const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    r.gpu = (SDL_GPUDevice *)(void *)buffer;   /* rubbish from "before": begin_collect must clear it */
    renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
    CHECK(r.gpu == NULL && r.window == NULL && r.collecting && r.scale == 1.0f && r.offset.x == 0.0f && r.shape_texture == NULL);
    Uint32 count = 99;
    CHECK(renderer_collected(&r, &count) == buffer && count == 0);
    /* A rectangle: two triangles, in one run of flat shapes. */
    renderer_rect(&r, vec2(100.0f, 50.0f), 20.0f, 10.0f, white);
    const Vertex *v = renderer_collected(&r, &count);
    CHECK(v == buffer && count == 6 && v[0].x == 90.0f && v[0].y == 45.0f && v[2].x == 110.0f && v[2].y == 55.0f && v[0].u == 0.5f);
    CHECK(renderer_collected(&r, NULL) == buffer);   /* the count is optional */
    /* A picture starts a second run; a second picture a third; shapes after it a fourth. */
    const Texture tex = renderer_test_texture(0, 64, 32), other = renderer_test_texture(1, 8, 8);
    CHECK(tex.gpu_texture != NULL && tex.gpu_texture != other.gpu_texture && tex.width == 64 && tex.height == 32);
    CHECK(renderer_test_texture(RENDERER_TEST_TEXTURES, 1, 1).gpu_texture == tex.gpu_texture);   /* higher indices wrap */
    renderer_sprite(&r, &tex, vec2(500.0f, 500.0f), 64.0f, 32.0f, 0.0f, white);
    renderer_textured_triangle(&r, &other, vec2(0, 0), vec2(4, 0), vec2(0, 4), vec2(0, 0), vec2(1, 0), vec2(0, 1), white);
    renderer_set_offset(&r, vec2(1000.0f, 0.0f));
    renderer_line(&r, vec2(0.0f, 0.0f), vec2(10.0f, 0.0f), 2.0f, white);
    const RendererStats s = renderer_stats(&r);
    CHECK(s.vertices == 6 + 6 + 3 + 6 && s.runs == 4 && s.dropped == 0);
    v = renderer_collected(&r, &count);
    CHECK(count == 21 && v[6].u == 0.0f && v[8].u == 1.0f && v[8].v == 1.0f && v[15].x >= 999.0f);
    /* A zeroed renderer that is NOT collecting has nothing to give. */
    static Renderer plain;
    count = 99;
    CHECK(renderer_collected(&plain, &count) == NULL && count == 0);
}

/* A small array is honoured: what does not fit is counted, not written. */
static void test_collect_capacity(void)
{
    static Renderer r;
    static Vertex buffer[16];
    const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    const Vec2 a = vec2(0.0f, 0.0f), b = vec2(10.0f, 0.0f), c = vec2(0.0f, 10.0f);
    /* The renderer is told about 8 of the 16: the rest must stay as it is. */
    for (int i = 8; i < 16; i++) buffer[i].x = -777.0f;
    renderer_begin_collect(&r, buffer, 8);
    renderer_rect(&r, vec2(5.0f, 5.0f), 2.0f, 2.0f, white);   /* 6: fits */
    renderer_triangle(&r, a, b, c, white);                    /* 3 more: does not */
    RendererStats s = renderer_stats(&r);
    CHECK(s.vertices == 6 && s.runs == 1 && s.dropped == 3);
    renderer_glow(&r, a, 5.0f, white);                        /* 72: refused whole */
    const Texture tex = renderer_test_texture(0, 4, 4);
    renderer_sprite(&r, &tex, a, 4.0f, 4.0f, 0.0f, white);    /* 6: refused, and no run is started for it */
    renderer_flow_sprite(&r, &tex, a, 4.0f, 4.0f, white, 0.0f, 0.0f, 0.0f);   /* 6: the flow path has the same limit */
    s = renderer_stats(&r);
    CHECK(s.vertices == 6 && s.runs == 1 && s.dropped == 3 + 72 + 6 + 6);
    bool untouched = true;
    for (int i = 8; i < 16; i++) untouched = untouched && buffer[i].x == -777.0f;
    CHECK(untouched);
    /* What still fits is still drawn: two vertices are free, a triangle needs three, so nothing more goes in... */
    Uint32 count = 0;
    renderer_collected(&r, &count);
    CHECK(count == 6);
    /* ...and starting again empties the batch and the count of the dropped. */
    renderer_begin_collect(&r, buffer, 8);
    renderer_triangle(&r, a, b, c, white);
    renderer_triangle(&r, a, b, c, white);
    renderer_triangle(&r, a, b, c, white);
    s = renderer_stats(&r);
    CHECK(s.vertices == 6 && s.dropped == 3);
    /* No array, or room for nothing: drawing does nothing (as outside a frame), and nothing is collected. */
    renderer_begin_collect(&r, NULL, 8);
    renderer_triangle(&r, a, b, c, white);
    count = 99;
    CHECK(renderer_collected(&r, &count) == NULL && count == 0 && renderer_stats(&r).vertices == 0);
    renderer_begin_collect(&r, buffer, 0);
    renderer_triangle(&r, a, b, c, white);
    CHECK(renderer_collected(&r, NULL) == NULL && renderer_stats(&r).vertices == 0);
}

/* The read-only helpers: the box around vertices, a run's size and texture. */
static void test_collect_helpers(void)
{
    static Renderer r;
    static Vertex buffer[64];
    const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    const Texture tex = renderer_test_texture(2, 16, 16), other = renderer_test_texture(3, 16, 16), none = { 0 };
    renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
    Vec2 lo = vec2(1.0f, 1.0f), hi = vec2(1.0f, 1.0f);
    CHECK(!renderer_vertex_bounds(&r, 0, 6, &lo, &hi) && lo.x == 0.0f && hi.y == 0.0f);   /* nothing drawn yet */
    CHECK(renderer_run_vertices(&r, 0) == 0 && renderer_run_first(&r, 0) == 0 && !renderer_run_uses(&r, 0, NULL));
    renderer_rect(&r, vec2(100.0f, 50.0f), 20.0f, 10.0f, white);                         /* run 0: vertices 0..5 */
    renderer_triangle(&r, vec2(0.0f, 0.0f), vec2(3.0f, 0.0f), vec2(0.0f, 4.0f), white);  /*        vertices 6..8 */
    renderer_sprite(&r, &tex, vec2(400.0f, 300.0f), 40.0f, 20.0f, 0.0f, white);          /* run 1: vertices 9..14 */
    CHECK(renderer_stats(&r).runs == 2);
    CHECK(renderer_run_first(&r, 0) == 0 && renderer_run_vertices(&r, 0) == 9);
    CHECK(renderer_run_first(&r, 1) == 9 && renderer_run_vertices(&r, 1) == 6);
    CHECK(renderer_run_first(&r, 2) == 0 && renderer_run_vertices(&r, 2) == 0);          /* no such run */
    /* Which texture: NULL asks for flat shapes. */
    CHECK(renderer_run_uses(&r, 0, NULL) && !renderer_run_uses(&r, 0, &tex));
    CHECK(renderer_run_uses(&r, 1, &tex) && !renderer_run_uses(&r, 1, &other) && !renderer_run_uses(&r, 1, NULL));
    CHECK(!renderer_run_uses(&r, 0, &none) && !renderer_run_uses(&r, 2, &tex) && !renderer_run_uses(&r, 2, NULL));
    /* The box around the rectangle alone, around a run, and around everything. */
    CHECK(renderer_vertex_bounds(&r, 0, 6, &lo, &hi) && lo.x == 90.0f && lo.y == 45.0f && hi.x == 110.0f && hi.y == 55.0f);
    CHECK(renderer_vertex_bounds(&r, 6, 3, &lo, &hi) && lo.x == 0.0f && lo.y == 0.0f && hi.x == 3.0f && hi.y == 4.0f);
    CHECK(renderer_vertex_bounds(&r, renderer_run_first(&r, 1), renderer_run_vertices(&r, 1), &lo, &hi));
    CHECK(lo.x == 380.0f && lo.y == 290.0f && hi.x == 420.0f && hi.y == 310.0f);
    CHECK(renderer_vertex_bounds(&r, 0, 0xFFFFFFFFu, &lo, &hi) && lo.x == 0.0f && lo.y == 0.0f && hi.x == 420.0f && hi.y == 310.0f);
    /* A range past the end is cut; one that starts past it, or is empty, has no box. */
    CHECK(renderer_vertex_bounds(&r, 14, 100, &lo, &hi) && lo.x == hi.x && lo.y == hi.y);
    CHECK(!renderer_vertex_bounds(&r, 15, 1, &lo, &hi) && !renderer_vertex_bounds(&r, 0, 0, &lo, &hi));
    /* In the atlas mode shapes share the picture's run, and are no longer "flat shapes". */
    renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
    renderer_set_atlas(&r, &tex, 0.9f, 0.9f);
    renderer_rect(&r, vec2(10.0f, 10.0f), 2.0f, 2.0f, white);
    renderer_sprite(&r, &tex, vec2(40.0f, 30.0f), 4.0f, 2.0f, 0.0f, white);
    CHECK(renderer_stats(&r).runs == 1 && renderer_run_vertices(&r, 0) == 12 && renderer_run_uses(&r, 0, &tex) && !renderer_run_uses(&r, 0, NULL));
}

/* The frame calls and shutdown are safe on a collecting renderer: no GPU call is made. */
static void test_collect_frame_calls(void)
{
    static Renderer r;
    static Vertex buffer[32];
    const Color white = { 1.0f, 1.0f, 1.0f, 1.0f };
    const Texture tex = renderer_test_texture(0, 4, 4);
    renderer_begin_collect(&r, buffer, SDL_arraysize(buffer));
    renderer_rect(&r, vec2(5.0f, 5.0f), 2.0f, 2.0f, white);
    /* end_frame sends nothing anywhere: the vertices stay readable. */
    renderer_end_frame(&r);
    Uint32 count = 0;
    CHECK(renderer_collected(&r, &count) == buffer && count == 6 && r.cmd == NULL);
    /* begin_frame empties the batch and undoes the per-frame settings, as a real frame start does. */
    renderer_set_offset(&r, vec2(7.0f, 7.0f));
    renderer_set_scale(&r, vec2(1.0f, 1.0f), 3.0f);
    renderer_set_atlas(&r, &tex, 0.5f, 0.5f);
    for (int i = 0; i < 10; i++) renderer_rect(&r, vec2(5.0f, 5.0f), 2.0f, 2.0f, white);   /* some are dropped */
    CHECK(renderer_stats(&r).dropped > 0);
    CHECK(renderer_begin_frame(&r));
    const RendererStats s = renderer_stats(&r);
    CHECK(s.vertices == 0 && s.runs == 0 && s.dropped == 0 && r.offset.x == 0.0f && r.scale == 1.0f && r.shape_texture == NULL);
    renderer_triangle(&r, vec2(0.0f, 0.0f), vec2(1.0f, 0.0f), vec2(0.0f, 1.0f), white);
    renderer_end_frame(&r);
    CHECK(renderer_collected(&r, &count) == buffer && count == 3 && buffer[1].x == 1.0f);
    /* shutdown lets go of the array (it is the test's: nothing is freed); twice is fine. */
    renderer_shutdown(&r);
    renderer_shutdown(&r);
    count = 99;
    CHECK(renderer_collected(&r, &count) == NULL && count == 0);
    renderer_triangle(&r, vec2(0.0f, 0.0f), vec2(1.0f, 0.0f), vec2(0.0f, 1.0f), white);   /* does nothing now */
    renderer_end_frame(&r);
    CHECK(renderer_stats(&r).vertices == 0 && !renderer_begin_frame(&r) && buffer[1].x == 1.0f);
}

/* ---- render3d/orient3d.h and mesh3d_oriented.h ------------------------------ */

static bool near3(Vec3 a, Vec3 b, float tolerance)
{
    return SDL_fabsf(a.x - b.x) < tolerance && SDL_fabsf(a.y - b.y) < tolerance && SDL_fabsf(a.z - b.z) < tolerance;
}

/* True if the three directions have length 1 and are at right angles, the
 * right way round (right = up x forward). */
static bool orthonormal(const Basis3 *b, float tolerance)
{
    return SDL_fabsf(vec3_length(b->right) - 1.0f) < tolerance && SDL_fabsf(vec3_length(b->up) - 1.0f) < tolerance
        && SDL_fabsf(vec3_length(b->forward) - 1.0f) < tolerance && SDL_fabsf(vec3_dot(b->right, b->up)) < tolerance
        && SDL_fabsf(vec3_dot(b->up, b->forward)) < tolerance && SDL_fabsf(vec3_dot(b->forward, b->right)) < tolerance
        && near3(vec3_cross(b->up, b->forward), b->right, tolerance);
}

/* A MIRRORED basis (a right-handed host's camera): its right turned round,
 * told apart from the engine's own by the sign of the triple product, and
 * mirrored twice it is the basis again. For any yaw and pitch the engine's
 * basis is not mirrored and its mirror is. */
static void test_mirrored_basis(void)
{
    for (int i = 0; i < 8; i++) {
        const Basis3 b = basis3_from_yaw_pitch_roll((float)i * 0.9f - 3.0f, (float)i * 0.3f - 1.1f, (float)i * 0.4f);
        const Basis3 m = basis3_mirrored(&b), back = basis3_mirrored(&m);
        CHECK(!basis3_is_mirrored(&b) && basis3_is_mirrored(&m) && !basis3_is_mirrored(&back));
        CHECK(near3(m.right, vec3_scale(b.right, -1.0f), 1e-6f) && near3(m.up, b.up, 1e-6f) && near3(m.forward, b.forward, 1e-6f));
        CHECK(near3(m.right, vec3_cross(m.forward, m.up), 1e-5f));   /* right = forward x up */
        CHECK(near3(back.right, b.right, 1e-6f));
    }
    /* Looking along -z from +z, level and mirrored: x is to the right, y up, z towards the eye. */
    const Basis3 facing_south = basis3_from_yaw_pitch_roll(SDL_PI_F, 0.0f, 0.0f);
    const Basis3 textbook = basis3_mirrored(&facing_south);
    CHECK(near3(textbook.right, vec3(1.0f, 0.0f, 0.0f), 1e-5f) && near3(textbook.up, vec3(0.0f, 1.0f, 0.0f), 1e-5f) &&
          near3(textbook.forward, vec3(0.0f, 0.0f, -1.0f), 1e-5f));
}

static void test_rotations(void)
{
    const Vec3 east = vec3(1.0f, 0.0f, 0.0f), up = vec3(0.0f, 1.0f, 0.0f), north = vec3(0.0f, 0.0f, 1.0f);
    const float quarter = SDL_PI_F * 0.5f;
    /* The identity turns nothing. */
    const Basis3 id = quat_to_basis(quat_identity()), id2 = basis3_identity();
    CHECK(near3(id.right, east, 1e-6f) && near3(id.up, up, 1e-6f) && near3(id.forward, north, 1e-6f));
    CHECK(near3(id2.right, east, 1e-6f) && near3(id2.up, up, 1e-6f) && near3(id2.forward, north, 1e-6f));
    /* The conventions: a quarter yaw faces east; a quarter pitch looks straight down; a quarter roll
     * (banking right) drops the right wing and brings the top over to the right. */
    CHECK(near3(quat_rotate(quat_from_yaw_pitch_roll(quarter, 0.0f, 0.0f), north), east, 1e-5f));
    CHECK(near3(quat_rotate(quat_from_yaw_pitch_roll(0.0f, quarter, 0.0f), north), vec3(0.0f, -1.0f, 0.0f), 1e-5f));
    CHECK(near3(quat_rotate(quat_from_yaw_pitch_roll(0.0f, 0.0f, quarter), east), vec3(0.0f, -1.0f, 0.0f), 1e-5f));
    CHECK(near3(quat_rotate(quat_from_yaw_pitch_roll(0.0f, 0.0f, quarter), up), east, 1e-5f));
    /* Positive turns about the axes: about up north goes east, about forward right goes up. */
    CHECK(near3(quat_rotate(quat_from_axis_angle(vec3(0.0f, 5.0f, 0.0f), quarter), north), east, 1e-5f));
    CHECK(near3(quat_rotate(quat_from_axis_angle(north, quarter), east), up, 1e-5f));
    CHECK(near3(quat_rotate(quat_from_axis_angle(vec3(0.0f, 0.0f, 0.0f), 1.0f), east), east, 1e-6f));   /* no axis: no turn */
    /* A quaternion from a yaw turns a point exactly as mesh3_draw's yaw does. */
    const Vec3 p = vec3(1.5f, -0.7f, 2.25f);
    for (int i = -4; i <= 4; i++) {
        const float yaw = (float)i * 0.9f;
        const float sy = SDL_sinf(yaw), cy = SDL_cosf(yaw);
        CHECK(near3(quat_rotate(quat_from_yaw_pitch_roll(yaw, 0.0f, 0.0f), p), vec3(p.x * cy + p.z * sy, p.y, -p.x * sy + p.z * cy), 1e-5f));
    }
    /* The quaternion and the basis of the same three angles agree, and the basis is orthonormal. */
    for (int i = 0; i < 6; i++) {
        const float yaw = (float)i * 1.1f - 2.0f, pitch = (float)i * 0.5f - 1.2f, roll = 2.5f - (float)i * 0.8f;
        const Basis3 a = basis3_from_yaw_pitch_roll(yaw, pitch, roll), b = quat_to_basis(quat_from_yaw_pitch_roll(yaw, pitch, roll));
        CHECK(near3(a.right, b.right, 1e-5f) && near3(a.up, b.up, 1e-5f) && near3(a.forward, b.forward, 1e-5f) && orthonormal(&a, 1e-5f));
        CHECK(near3(basis3_to_world(&a, p), quat_rotate(quat_from_yaw_pitch_roll(yaw, pitch, roll), p), 1e-5f));
        CHECK(near3(basis3_to_local(&a, basis3_to_world(&a, p)), p, 1e-5f));
    }
    /* q times its conjugate is the identity; a * b is b first, then a. */
    const Quat q = quat_from_yaw_pitch_roll(0.7f, -0.4f, 1.9f);
    const Quat one = quat_mul(q, quat_conjugate(q));
    CHECK(SDL_fabsf(one.x) < 1e-6f && SDL_fabsf(one.y) < 1e-6f && SDL_fabsf(one.z) < 1e-6f && SDL_fabsf(one.w - 1.0f) < 1e-6f);
    const Quat qa = quat_from_axis_angle(up, 0.8f), qb = quat_from_axis_angle(east, -0.6f);
    CHECK(near3(quat_rotate(quat_mul(qa, qb), p), quat_rotate(qa, quat_rotate(qb, p)), 1e-5f));
    /* Many small turns, normalised each time: the length stays 1 and the basis orthonormal. */
    Quat spin = quat_identity();
    const Quat step = quat_from_yaw_pitch_roll(0.013f, -0.021f, 0.034f);
    for (int i = 0; i < 20000; i++) spin = quat_normalise(quat_mul(spin, step));
    const Basis3 spun = quat_to_basis(spin);
    CHECK(orthonormal(&spun, 1e-5f));
    CHECK(SDL_fabsf(spin.x * spin.x + spin.y * spin.y + spin.z * spin.z + spin.w * spin.w - 1.0f) < 1e-5f);
    const Quat zero = { 0.0f, 0.0f, 0.0f, 0.0f };
    CHECK(quat_normalise(zero).w == 1.0f);
    /* A bent basis is straightened: forward keeps its direction. */
    const Basis3 bent = { .right = { 9.0f, 9.0f, 9.0f }, .up = { 0.1f, 2.0f, 0.3f }, .forward = { 0.0f, 0.0f, 3.0f } };
    const Basis3 straight = basis3_orthonormalise(&bent);
    CHECK(orthonormal(&straight, 1e-5f) && near3(straight.forward, north, 1e-6f) && straight.up.y > 0.9f);
    const Basis3 upward = { .right = east, .up = up, .forward = up };   /* up along forward: still a basis */
    const Basis3 fixed = basis3_orthonormalise(&upward);
    CHECK(orthonormal(&fixed, 1e-5f) && near3(fixed.forward, up, 1e-6f));
    /* Blending: the ends are the ends, halfway of a yaw is half the yaw, and the short way round is taken. */
    const Quat from = quat_from_yaw_pitch_roll(0.2f, 0.0f, 0.0f), to = quat_from_yaw_pitch_roll(1.2f, 0.0f, 0.0f);
    const Vec3 half = quat_rotate(quat_from_yaw_pitch_roll(0.7f, 0.0f, 0.0f), north);
    CHECK(near3(quat_rotate(quat_slerp(from, to, 0.0f), north), quat_rotate(from, north), 1e-5f));
    CHECK(near3(quat_rotate(quat_slerp(from, to, 1.0f), north), quat_rotate(to, north), 1e-5f));
    CHECK(near3(quat_rotate(quat_slerp(from, to, 0.5f), north), half, 1e-5f) && near3(quat_rotate(quat_nlerp(from, to, 0.5f), north), half, 1e-5f));
    const Quat other = { -to.x, -to.y, -to.z, -to.w };   /* the same orientation, written the other way */
    CHECK(near3(quat_rotate(quat_slerp(from, other, 0.5f), north), half, 1e-5f) && near3(quat_rotate(quat_nlerp(from, other, 0.5f), north), half, 1e-5f));
    CHECK(near3(quat_rotate(quat_slerp(from, to, 0.25f), north), quat_rotate(quat_from_yaw_pitch_roll(0.45f, 0.0f, 0.0f), north), 1e-5f));
}

static void test_view_roll(void)
{
    static const Vec3 POINTS[] = { { 0, 0, 100 }, { 40, 10, 120 }, { -80, 35, 60 }, { 15, -60, 200 }, { 300, 5, -40 },
                                   { -20, 90, -150 }, { 5, 5, 5 }, { -400, -30, 250 }, { 0, 200, 10 } };
    static const float ANGLES[][2] = { { 0.0f, 0.0f }, { 0.6f, 0.2f }, { -1.3f, 0.5f }, { 2.8f, -0.4f }, { 4.0f, 1.0f }, { -0.2f, -1.2f } };
    const Vec3 eye = vec3(12.0f, 30.0f, -45.0f);
    const float fov = 1.2f;
    int compared = 0;
    /* With no roll the rolling camera is the old one: every point lands on the same place, at the same depth. */
    for (size_t a = 0; a < SDL_arraysize(ANGLES); a++) {
        View3 flat;
        View3R byangles, bybasis, copied;
        view3_init(&flat, eye, ANGLES[a][0], ANGLES[a][1], fov, SCREEN, MIDDLE, 1.0f);
        view3r_init_angles(&byangles, eye, ANGLES[a][0], ANGLES[a][1], 0.0f, fov, SCREEN, MIDDLE, 1.0f);
        const Basis3 basis = quat_to_basis(quat_from_yaw_pitch_roll(ANGLES[a][0], ANGLES[a][1], 0.0f));
        view3r_init(&bybasis, eye, &basis, fov, SCREEN, MIDDLE, 1.0f);
        view3r_from_view3(&copied, &flat);
        const View3R *views[3] = { &byangles, &bybasis, &copied };
        for (size_t i = 0; i < SDL_arraysize(POINTS); i++) {
            Vec2 want = { 0.0f, 0.0f };
            float want_depth = 0.0f;
            const bool shown = view3_project(&flat, POINTS[i], &want, &want_depth);
            const View3Point wc = view3_from_camera(&flat, POINTS[i]);
            for (int k = 0; k < 3; k++) {
                Vec2 got = { 0.0f, 0.0f };
                float got_depth = 0.0f;
                /* Screen places are compared on and around the screen (within two screens' width
                 * of the middle). A float holds about 7 digits, so a point thrown tens of screens
                 * off the side has no thousandths left to compare: for those the camera's right,
                 * up and ahead below are the check. Through a basis made from a quaternion the
                 * rounding differs a little more. */
                const bool around = shown && SDL_fabsf(want.x - MIDDLE.x) < 2.0f * SCREEN.x && SDL_fabsf(want.y - MIDDLE.y) < 2.0f * SCREEN.x;
                const float tolerance = k == 1 ? 0.02f : 1e-3f;
                compared += around ? 1 : 0;
                CHECK(view3r_project(views[k], POINTS[i], &got, &got_depth) == shown);
                if (around) CHECK(SDL_fabsf(got.x - want.x) < tolerance && SDL_fabsf(got.y - want.y) < tolerance && SDL_fabsf(got_depth - want_depth) < 1e-3f);
                const View3Point c = view3r_from_camera(views[k], POINTS[i]);
                CHECK(SDL_fabsf(c.right - wc.right) < 1e-3f && SDL_fabsf(c.up - wc.up) < 1e-3f && SDL_fabsf(c.ahead - wc.ahead) < 1e-3f);
                CHECK(SDL_fabsf(view3r_depth(views[k], POINTS[i]) - view3_depth(&flat, POINTS[i])) < 1e-3f);
                CHECK(view3r_sphere_visible(views[k], POINTS[i], 8.0f, 180.0f) == view3_sphere_visible(&flat, POINTS[i], 8.0f, 180.0f));
                /* The embedded View3 gives the same depths: what the painter and the particles sort by. */
                CHECK(SDL_fabsf(view3_depth(&views[k]->base, POINTS[i]) - want_depth) < 0.01f || !shown);
            }
        }
    }
    CHECK(compared >= 3 * 15);   /* enough of the points were in view for the comparison to mean something */
    /* A quarter roll to the right: a point on the right of the view is straight UP from the middle
     * (smaller y), one above it is to the LEFT; the depth is unchanged. To the left, the reverse. */
    View3R v;
    view3r_init_angles(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    Vec2 s;
    float depth = 0.0f;
    CHECK(view3r_project(&v, vec3(10.0f, 0.0f, 100.0f), &s, &depth) && SDL_fabsf(s.x - MIDDLE.x) < 0.01f && SDL_fabsf(s.y - (MIDDLE.y - 96.0f)) < 0.01f);
    CHECK(SDL_fabsf(depth - 100.0f) < 1e-3f);
    CHECK(view3r_project(&v, vec3(0.0f, 10.0f, 100.0f), &s, NULL) && SDL_fabsf(s.x - (MIDDLE.x - 96.0f)) < 0.01f && SDL_fabsf(s.y - MIDDLE.y) < 0.01f);
    view3r_init_angles(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, -SDL_PI_F * 0.5f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    CHECK(view3r_project(&v, vec3(10.0f, 0.0f, 100.0f), &s, NULL) && SDL_fabsf(s.x - MIDDLE.x) < 0.01f && SDL_fabsf(s.y - (MIDDLE.y + 96.0f)) < 0.01f);
    /* Rolled, pitched and turned: the same camera from angles and from the quaternion's basis. */
    View3R w;
    const Basis3 basis = quat_to_basis(quat_from_yaw_pitch_roll(0.9f, 0.3f, -0.7f));
    view3r_init_angles(&v, eye, 0.9f, 0.3f, -0.7f, fov, SCREEN, MIDDLE, 1.0f);
    view3r_init(&w, eye, &basis, fov, SCREEN, MIDDLE, 1.0f);
    Vec2 s2;
    CHECK(view3r_project(&v, vec3(60.0f, 20.0f, 40.0f), &s, NULL) && view3r_project(&w, vec3(60.0f, 20.0f, 40.0f), &s2, NULL));
    CHECK(SDL_fabsf(s.x - s2.x) < 0.02f && SDL_fabsf(s.y - s2.y) < 0.02f);
    /* The cheap visibility test turns with the roll: a ball off the top of the un-rolled view (the view
     * is wider than tall) is inside after a quarter roll; behind stays behind. */
    view3r_init_angles(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    CHECK(!view3r_sphere_visible(&v, vec3(0.0f, 80.0f, 100.0f), 5.0f, 1000.0f));
    view3r_init_angles(&v, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, -SDL_PI_F * 0.5f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    CHECK(view3r_sphere_visible(&v, vec3(0.0f, 80.0f, 100.0f), 5.0f, 1000.0f));
    CHECK(!view3r_sphere_visible(&v, vec3(0.0f, 0.0f, -100.0f), 5.0f, 1000.0f) && !view3r_project(&v, vec3(0.0f, 0.0f, -100.0f), &s, NULL));
}

/* A closed cube, corners at +-1, every face CLOCKWISE seen from outside:
 * what back-face culling asks for. Point i has +x if bit 0 is set, +y if
 * bit 1, +z if bit 2. No outlines, so a drawn face is exactly 3 vertices. */
static const Vec3 CUBE_POINTS[8] = { { -1, -1, -1 }, { 1, -1, -1 }, { -1, 1, -1 }, { 1, 1, -1 },
                                     { -1, -1, 1 },  { 1, -1, 1 },  { -1, 1, 1 },  { 1, 1, 1 } };
static const Mesh3Face CUBE_FACES[12] = {
    { 0, 2, 3, 1, 0, 0 }, { 0, 3, 1, 1, 0, 0 },   /* south */
    { 4, 5, 7, 1, 0, 0 }, { 4, 7, 6, 1, 0, 0 },   /* north */
    { 1, 3, 7, 1, 0, 0 }, { 1, 7, 5, 1, 0, 0 },   /* east */
    { 0, 4, 6, 1, 0, 0 }, { 0, 6, 2, 1, 0, 0 },   /* west */
    { 2, 6, 7, 1, 0, 0 }, { 2, 7, 3, 1, 0, 0 },   /* top */
    { 0, 1, 5, 1, 0, 0 }, { 0, 5, 4, 1, 0, 0 },   /* bottom */
};

/* A shape with no points draws nothing, through every mesh call, and reads
 * no depth it never wrote (the line width is set from the first point's). */
static void test_mesh_empty(void)
{
    static const Mesh3Line LINES[] = { { 0, 1, 0 } };   /* names points the shape doesn't have: skipped */
    const Mesh3 empty = { NULL, 0, LINES, 1, NULL, 0 };
    const Color palette[1] = { { 1, 1, 1, 1 } };
    const Mesh3Style style = { .palette = palette, .line_width = 2.0f, .line_ref_depth = 12.0f, .brightness = 1.0f };
    const Mesh3OrientedStyle oriented = { .base = style };
    const Basis3 level = basis3_identity();
    View3 v;
    View3R vr;
    view3_init(&v, vec3(0.0f, 1.0f, -10.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    view3r_from_view3(&vr, &v);
    Renderer *r = collecting_renderer();
    mesh3_draw(r, &v, &empty, vec3(0.0f, 0.0f, 0.0f), 1.0f, 0.0f, &style);
    mesh3_draw_clipped(r, &v, &empty, vec3(0.0f, 0.0f, 0.0f), 1.0f, 0.0f, &style);
    mesh3_draw_oriented(r, &v, &empty, vec3(0.0f, 0.0f, 0.0f), 1.0f, &level, &oriented);
    mesh3_draw_oriented_roll(r, &vr, &empty, vec3(0.0f, 0.0f, 0.0f), 1.0f, &level, &oriented);
    CHECK(r->vertex_count == 0);
    CHECK(mesh3_cut(&empty) == 1);   /* the line naming points it does not have */
}

/* A shape bigger than the drawing's arrays: mesh3_cut counts what is left
 * out (the points and faces past the limits, the faces naming such points). */
static void test_mesh_cut(void)
{
    static Vec3 points[MESH3_MAX_POINTS + 2];
    static Mesh3Face faces[MESH3_MAX_FACES + 3];
    static const Mesh3Line LINES[] = { { 0, 1, 0 }, { 0, MESH3_MAX_POINTS + 1, 0 } };
    for (int i = 0; i < MESH3_MAX_FACES + 3; i++) faces[i] = (Mesh3Face){ 0, 1, 2, 0, 0, MESH3_EDGES_ALL };
    faces[1].c = MESH3_MAX_POINTS;   /* a point past the limit: this face is left out too */
    Mesh3 m = { points, 3, LINES, 1, faces, 1 };
    CHECK(mesh3_cut(&m) == 0);
    m = (Mesh3){ points, MESH3_MAX_POINTS + 2, LINES, 2, faces, MESH3_MAX_FACES + 3 };
    CHECK(mesh3_cut(&m) == 2 + 3 + 1 + 1);   /* points, faces, the far line, the face naming a far point */
}

static void test_mesh_oriented(void)
{
    static const Vec3 POINTS[] = { { 0, 0, 0 }, { 0, 1, 0 }, { -1, 1, 0.5f }, { 1, 1, -0.5f }, { 0.2f, 2, 0.8f } };
    static const Mesh3Line LINES[] = { { 0, 1, 0 } };
    static const Mesh3Face FACES[] = { { 2, 3, 4, 1, 0, MESH3_EDGES_ALL }, { 0, 2, 3, 1, 0, MESH3_EDGE_AB } };
    static Vertex kept[64];
    const Mesh3 mesh = { POINTS, 5, LINES, 1, FACES, 2 };
    const Color palette[2] = { { 1, 1, 1, 1 }, { 0.1f, 0.1f, 0.1f, 1 } };
    const Vec3 light = vec3(0.0f, 0.6f, -0.8f);
    const Mesh3OrientedStyle style = { .base = { .palette = palette, .line_width = 2.0f, .line_ref_depth = 12.0f, .brightness = 0.9f,
                                                 .light = &light, .ambient = 0.3f } };
    View3 v;
    View3R vr;
    view3_init(&v, vec3(0.5f, 2.0f, -12.0f), 0.2f, 0.1f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    view3r_from_view3(&vr, &v);
    const Vec3 pos = vec3(1.0f, 0.5f, 2.0f);
    /* The basis of a yaw alone: the vertices mesh3_draw makes, through either camera. */
    for (int i = -2; i <= 3; i++) {
        const float yaw = (float)i * 0.8f;
        Renderer *r = collecting_renderer();
        mesh3_draw(r, &v, &mesh, pos, 1.5f, yaw, &style.base);
        const Uint32 count = r->vertex_count;
        CHECK(count == 6 + 3 + 18 + 3 + 6);
        REQUIRE(count <= SDL_arraysize(kept));   /* the copy below fits */
        SDL_memcpy(kept, r->vertices, count * sizeof kept[0]);   /* the next drawing reuses the renderer's array */
        const Basis3 basis = basis3_from_yaw_pitch_roll(yaw, 0.0f, 0.0f);
        for (int camera = 0; camera < 2; camera++) {
            r = collecting_renderer();
            if (camera == 0) mesh3_draw_oriented(r, &v, &mesh, pos, 1.5f, &basis, &style);
            else mesh3_draw_oriented_roll(r, &vr, &mesh, pos, 1.5f, &basis, &style);
            CHECK(r->vertex_count == count);
            bool same = r->vertex_count == count;
            for (Uint32 k = 0; same && k < count; k++) {
                same = SDL_fabsf(r->vertices[k].x - kept[k].x) < 0.01f && SDL_fabsf(r->vertices[k].y - kept[k].y) < 0.01f
                    && SDL_fabsf(r->vertices[k].r - kept[k].r) < 0.001f;
            }
            CHECK(same);
        }
    }
    /* Behind the camera: nothing at all. */
    const Basis3 level = basis3_identity();
    Renderer *r = collecting_renderer();
    mesh3_draw_oriented(r, &v, &mesh, vec3(0.0f, 0.0f, -30.0f), 1.0f, &level, &style);
    mesh3_draw_oriented_roll(r, &vr, &mesh, vec3(0.0f, 0.0f, -30.0f), 1.0f, &level, &style);
    CHECK(r->vertex_count == 0);
    /* The cube is wound as the culling needs: every face's cross(b - a, c - a) points away from the middle. */
    const Mesh3 cube = { CUBE_POINTS, 8, NULL, 0, CUBE_FACES, 12 };
    for (int i = 0; i < 12; i++) {
        const Vec3 a = CUBE_POINTS[CUBE_FACES[i].a], b = CUBE_POINTS[CUBE_FACES[i].b], c = CUBE_POINTS[CUBE_FACES[i].c];
        CHECK(vec3_dot(vec3_cross(vec3_sub(b, a), vec3_sub(c, a)), vec3_add(vec3_add(a, b), c)) > 0.0f);
    }
    Mesh3OrientedStyle all = style, culled = style;
    culled.cull_back = true;
    view3_init(&v, vec3(0.0f, 0.0f, -10.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    view3r_init_angles(&vr, vec3(0.0f, 0.0f, -10.0f), 0.0f, 0.0f, 0.6f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    /* Square on from the south only the south side faces the camera: 2 triangles of the 12. */
    r = collecting_renderer();
    mesh3_draw_oriented(r, &v, &cube, vec3(0.0f, 0.0f, 0.0f), 1.0f, &level, &all);
    CHECK(r->vertex_count == 36);
    r = collecting_renderer();
    mesh3_draw_oriented(r, &v, &cube, vec3(0.0f, 0.0f, 0.0f), 1.0f, &level, &culled);
    CHECK(r->vertex_count == 6);
    /* Tumbled any way round, a cube shows three sides at most, never none; the same through a rolled camera. */
    for (int i = 1; i <= 8; i++) {
        const Basis3 tumbled = quat_to_basis(quat_from_yaw_pitch_roll((float)i * 0.71f, (float)i * 0.37f, (float)i * 1.13f));
        r = collecting_renderer();
        mesh3_draw_oriented(r, &v, &cube, vec3(0.3f, -0.2f, 0.0f), 1.0f, &tumbled, &all);
        CHECK(r->vertex_count == 36);
        r = collecting_renderer();
        mesh3_draw_oriented(r, &v, &cube, vec3(0.3f, -0.2f, 0.0f), 1.0f, &tumbled, &culled);
        const Uint32 shown = r->vertex_count;
        CHECK(shown >= 6 && shown <= 18 && shown % 6 == 0);
        r = collecting_renderer();
        mesh3_draw_oriented_roll(r, &vr, &cube, vec3(0.3f, -0.2f, 0.0f), 1.0f, &tumbled, &culled);
        CHECK(r->vertex_count == shown);
    }
    /* One-sided light: the south side, lit from the north, keeps only the ambient share; two-sided it is fully lit. */
    const Vec3 from_north = vec3(0.0f, 0.0f, 1.0f);
    culled.base.light = &from_north;
    culled.base.brightness = 1.0f;
    r = collecting_renderer();
    mesh3_draw_oriented(r, &v, &cube, vec3(0.0f, 0.0f, 0.0f), 1.0f, &level, &culled);
    CHECK(r->vertex_count == 6 && SDL_fabsf(r->vertices[0].r - 0.1f) < 1e-4f);
    culled.light_one_side = true;
    r = collecting_renderer();
    mesh3_draw_oriented(r, &v, &cube, vec3(0.0f, 0.0f, 0.0f), 1.0f, &level, &culled);
    CHECK(r->vertex_count == 6 && SDL_fabsf(r->vertices[0].r - 0.03f) < 1e-4f);
}

/* Back-face culling under an orthographic camera, which sees every face
 * along its forward, not along the line from the eye. One triangle far to
 * the side (a = (500, 0, 0)) whose outward normal is (0.6, 0, -0.8): turned
 * towards a camera looking north, so it is drawn, though the line from the
 * eye (0, 0, -100) to it agrees with the normal (the perspective rule, which
 * leaves it out). Through either kind of camera. */
static void test_mesh_cull_ortho(void)
{
    const Color palette[2] = { { 1, 1, 1, 1 }, { 0.1f, 0.1f, 0.1f, 1 } };
    const Mesh3OrientedStyle culled = { .base = { .palette = palette, .line_width = 2.0f, .brightness = 1.0f }, .cull_back = true };
    const Basis3 level = basis3_identity();
    View3 v;
    View3R vr;
    static const Vec3 SIDE_POINTS[3] = { { 500, 0, 0 }, { 500, 1, 0 }, { 504, 0, 3 } };
    static const Mesh3Face SIDE_FACES[1] = { { 0, 1, 2, 1, 0, 0 } };
    const Mesh3 side = { SIDE_POINTS, 3, NULL, 0, SIDE_FACES, 1 };
    const Vec3 side_out = vec3_cross(vec3_sub(SIDE_POINTS[1], SIDE_POINTS[0]), vec3_sub(SIDE_POINTS[2], SIDE_POINTS[0]));
    CHECK(side_out.z < 0.0f && SDL_fabsf(side_out.x * 0.8f + side_out.z * 0.6f) < 1e-4f);   /* along (0.6, 0, -0.8) */
    view3_init(&v, vec3(0.0f, 0.0f, -100.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    view3r_init_angles(&vr, vec3(0.0f, 0.0f, -100.0f), 0.0f, 0.0f, 0.6f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    Renderer *r = collecting_renderer();
    mesh3_draw_oriented(r, &v, &side, vec3(0.0f, 0.0f, 0.0f), 1.0f, &level, &culled);
    mesh3_draw_oriented_roll(r, &vr, &side, vec3(0.0f, 0.0f, 0.0f), 1.0f, &level, &culled);
    CHECK(r->vertex_count == 0);   /* perspective: seen from so far to the side, it shows its back */
    view3_set_ortho(&v, 600.0f);
    view3_set_ortho(&vr.base, 600.0f);
    r = collecting_renderer();
    mesh3_draw_oriented(r, &v, &side, vec3(0.0f, 0.0f, 0.0f), 1.0f, &level, &culled);
    CHECK(r->vertex_count == 3);
    mesh3_draw_oriented_roll(r, &vr, &side, vec3(0.0f, 0.0f, 0.0f), 1.0f, &level, &culled);
    CHECK(r->vertex_count == 6);
    /* The same face turned to look away (a half turn about the up axis) is left out by both. */
    const Basis3 about = basis3_from_yaw_pitch_roll(SDL_PI_F, 0.0f, 0.0f);
    r = collecting_renderer();
    mesh3_draw_oriented(r, &v, &side, vec3(0.0f, 0.0f, 0.0f), 1.0f, &about, &culled);
    mesh3_draw_oriented_roll(r, &vr, &side, vec3(0.0f, 0.0f, 0.0f), 1.0f, &about, &culled);
    CHECK(r->vertex_count == 0);
}

/* render/parallax.h: far hills from a seed. */
static void test_parallax(void)
{
    /* The hash is repeatable and stays in 0 .. 1; neighbours are unrelated. */
    CHECK(parallax_hash01(7u, 3u) == parallax_hash01(7u, 3u) && parallax_hash01(7u, 3u) != parallax_hash01(8u, 3u));
    for (Uint32 i = 0; i < 200; i++) CHECK(parallax_hash01(i, 1u) >= 0.0f && parallax_hash01(i, 1u) < 1.0f);

    ParallaxRidge ridge = { .seed = 5, .factor = 0.25f, .base_y = 800.0f, .height = 300.0f, .wavelength = 400.0f, .jagged = 0.5f,
                            .fill = { 0.1f, 0.1f, 0.2f, 1.0f }, .line = { 1.0f, 1.0f, 1.0f, 1.0f }, .line_width = 2.0f, .bottom = 1080.0f, .step = 32.0f };
    /* The crest stays between the foot and the full height, anywhere (left of the world's start too), and is not flat. */
    float low = 1.0f, high = 0.0f;
    for (int i = -400; i < 400; i++) {
        const float h = parallax_ridge_at(&ridge, (float)i * 13.0f);
        CHECK(h >= 0.0f && h <= 1.0f);
        low = SDL_min(low, h);
        high = SDL_max(high, h);
    }
    CHECK(high - low > 0.3f);
    CHECK(parallax_ridge_at(&ridge, 1234.5f) == parallax_ridge_at(&ridge, 1234.5f));

    /* Drawn: the same camera gives the same vertices; every vertex is on or
     * below the highest crest and on or above the bottom; nothing dropped. */
    static Renderer r;
    static Vertex first[4096], second[4096];
    renderer_begin_collect(&r, first, SDL_arraysize(first));
    parallax_ridge_draw(&r, &ridge, 1000.0f);
    const RendererStats s1 = renderer_stats(&r);
    Vec2 lo, hi;
    CHECK(s1.vertices > 0 && s1.dropped == 0 && s1.vertices % 15 == 0);   /* three triangles and a line a step */
    CHECK(renderer_vertex_bounds(&r, 0, s1.vertices, &lo, &hi) && lo.y >= ridge.base_y - ridge.height - 2.0f && hi.y <= ridge.bottom + 0.01f);
    CHECK(lo.x <= 0.0f && hi.x >= 1920.0f);                              /* it covers the screen's whole width */
    renderer_begin_collect(&r, second, SDL_arraysize(second));
    parallax_ridge_draw(&r, &ridge, 1000.0f);
    CHECK(renderer_stats(&r).vertices == s1.vertices && SDL_memcmp(first, second, s1.vertices * sizeof first[0]) == 0);

    /* The camera moved one step of the LAYER (step / factor in the world):
     * the same hills, one step to the left. A crest point keeps its height. */
    renderer_begin_collect(&r, second, SDL_arraysize(second));
    parallax_ridge_draw(&r, &ridge, 1000.0f + ridge.step / ridge.factor);
    CHECK(SDL_fabsf(second[0].y - first[15].y) < 0.01f && SDL_fabsf(second[0].x - first[0].x) < 0.01f);

    /* No line: 9 vertices a step. A factor of 0 never moves. */
    ridge.line.a = 0.0f;
    renderer_begin_collect(&r, second, SDL_arraysize(second));
    parallax_ridge_draw(&r, &ridge, 0.0f);
    CHECK(renderer_stats(&r).vertices % 9 == 0);
    ridge.factor = 0.0f;
    renderer_begin_collect(&r, first, SDL_arraysize(first));
    parallax_ridge_draw(&r, &ridge, 0.0f);
    renderer_begin_collect(&r, second, SDL_arraysize(second));
    parallax_ridge_draw(&r, &ridge, 5000.0f);
    CHECK(SDL_memcmp(first, second, renderer_stats(&r).vertices * sizeof first[0]) == 0);
}

/* Engine 0.16: clipping and particles through a camera that can roll. With
 * no roll they draw exactly what the View3 forms draw; through a camera
 * rolled a quarter turn right, a thing on the right of the picture shows
 * straight up from its middle. */
static void test_roll_draw(void)
{
    View3 flat;
    view3_init(&flat, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    View3R level, rolled;
    view3r_from_view3(&level, &flat);
    view3r_init_angles(&rolled, vec3(0.0f, 0.0f, 0.0f), 0.0f, 0.0f, SDL_PI_F * 0.5f, SDL_PI_F * 0.5f, SCREEN, MIDDLE, 1.0f);
    const Color white = { 1, 1, 1, 1 };
    /* A line crossing the near plane: the same six vertices both ways; one wholly behind: nothing. */
    Renderer *r = collecting_renderer();
    CHECK(view3_line(r, &flat, vec3(1.0f, -1.0f, -4.0f), vec3(1.0f, -1.0f, 20.0f), 2.0f, white));
    CHECK(view3r_line(r, &level, vec3(1.0f, -1.0f, -4.0f), vec3(1.0f, -1.0f, 20.0f), 2.0f, white) && r->vertex_count == 12);
    CHECK(same_bytes(&r->vertices[0], &r->vertices[6], 6 * sizeof r->vertices[0]));
    CHECK(!view3r_line(r, &rolled, vec3(0.0f, 0.0f, -5.0f), vec3(1.0f, 0.0f, -2.0f), 2.0f, white) && r->vertex_count == 12);
    /* A triangle with one corner behind: four corners, two triangles, the same both ways. */
    const Vec3 one[3] = { { 0.0f, 0.0f, -1.0f }, { -1.0f, 0.0f, 3.0f }, { 1.0f, 0.0f, 3.0f } };
    r = collecting_renderer();
    CHECK(view3_triangle(r, &flat, one[0], one[1], one[2], white) && view3r_triangle(r, &level, one[0], one[1], one[2], white));
    CHECK(r->vertex_count == 12 && same_bytes(&r->vertices[0], &r->vertices[6], 6 * sizeof r->vertices[0]));
    Clip3Vertex out[CLIP3_MAX_VERTICES];
    CHECK(view3r_clip_triangle(&rolled, one, NULL, out) == 4 && out[0].at.ahead == rolled.base.near);
    /* Rolled: a point 5 to the right is 5 up, and the end behind is cut onto the plane. */
    View3Point a, b;
    CHECK(view3r_clip_segment(&rolled, vec3(5.0f, 0.0f, 10.0f), vec3(5.0f, 0.0f, -10.0f), &a, &b));
    CHECK(SDL_fabsf(a.up - 5.0f) < 0.001f && SDL_fabsf(a.right) < 0.001f && a.ahead == 10.0f && b.ahead == rolled.base.near);
    /* A glow: drawn the same through the level camera; rolled, above the middle. */
    static Particles3 ps;
    particles3_init(&ps, 9);
    Particle3 *p = particle3_spawn(&ps, PARTICLE3_GLOW, vec3(5.0f, 0.0f, 10.0f));
    CHECK(p != NULL);
    const int slot = (int)(p - ps.items);   /* a pointer minus the array's start: its index */
    r = collecting_renderer();
    particle3_draw(&ps, slot, r, &flat, 0.0f, NULL);
    const Uint32 once = r->vertex_count;
    particle3_draw_roll(&ps, slot, r, &level, 0.0f, NULL);
    CHECK(once > 0 && r->vertex_count == once * 2 && SDL_memcmp(&r->vertices[0], &r->vertices[once], once * sizeof r->vertices[0]) == 0);
    r = collecting_renderer();
    particle3_draw_roll(&ps, slot, r, &rolled, 0.0f, NULL);
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(r, 0, r->vertex_count, &lo, &hi));
    CHECK(SDL_fabsf((lo.x + hi.x) * 0.5f - MIDDLE.x) < 1.0f && (lo.y + hi.y) * 0.5f < MIDDLE.y - 400.0f);
    particle3_draw_roll(&ps, -1, r, &rolled, 0.0f, NULL);   /* out of range: nothing, no crash */
}

int main(void)
{
    printf("test_render3d\n");
    test_particles3();
    test_vectors();
    test_projection();
    test_painter();
    test_renderer_stats();
    test_mesh();
    test_textured();
    test_billboard();
    test_billboard_roll();
    test_collect_shapes();
    test_collect_capacity();
    test_collect_helpers();
    test_collect_frame_calls();
    test_clip_segment();
    test_clip_triangle();
    test_mesh_clipped();
    test_rotations();
    test_mirrored_basis();
    test_view_roll();
    test_mesh_oriented();
    test_mesh_cull_ortho();
    test_mesh_empty();
    test_mesh_cut();
    test_parallax();
    test_roll_draw();
    return test_finish();
}
