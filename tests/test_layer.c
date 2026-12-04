/* =============================================================================
 * tests/test_layer.c: the layers of a frame (render/layer.h)
 *
 * Headless, into a renderer that only collects vertices (no window, no GPU):
 * a frame starts in the scene layer and the plain kind; a change of layer or
 * of kind starts a new run and the run remembers both; the same layer and
 * kind keep one run; renderer_set_layer hands back the layer before it; a
 * layer or kind out of range is the scene, the plain kind; the vertices of a
 * layer are counted; the capture takes the world alone until told, the
 * window every layer; the words of a command line are read; a round
 * rectangle is 42 vertices inside its box with corner coordinates on the
 * unit square, and puts the kind back.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/layer.h"
#include "render/renderer.h"

static Renderer ly_r;            /* static: a Renderer is big (its run list) */
static Vertex   ly_buffer[2048];

static const Color WHITE = { 1.0f, 1.0f, 1.0f, 1.0f };

static Renderer *fresh(void)
{
    renderer_begin_collect(&ly_r, ly_buffer, SDL_arraysize(ly_buffer));
    return &ly_r;
}

static void test_a_frame_starts_in_the_scene(void)
{
    Renderer *r = fresh();
    CHECK(renderer_layer(r) == RENDER_LAYER_SCENE);
    renderer_rect(r, vec2(100.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_stats(r).runs == 1);
    CHECK(renderer_run_layer(r, 0) == RENDER_LAYER_SCENE);
    CHECK(renderer_run_kind(r, 0) == RENDER_KIND_PLAIN);
    /* A layer set in one frame does not leak into the next. */
    renderer_set_layer(r, RENDER_LAYER_UI);
    renderer_set_kind(r, RENDER_KIND_DISTANCE);
    CHECK(renderer_begin_frame(r));
    CHECK(renderer_layer(r) == RENDER_LAYER_SCENE);
    renderer_rect(r, vec2(100.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_run_kind(r, 0) == RENDER_KIND_PLAIN);
}

static void test_a_change_of_layer_starts_a_run(void)
{
    Renderer *r = fresh();
    renderer_rect(r, vec2(100.0f, 100.0f), 10.0f, 10.0f, WHITE);
    renderer_rect(r, vec2(200.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_stats(r).runs == 1);   /* same layer, same kind: one run */
    CHECK(renderer_set_layer(r, RENDER_LAYER_UI) == RENDER_LAYER_SCENE);
    renderer_rect(r, vec2(300.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_set_layer(r, RENDER_LAYER_SHOW) == RENDER_LAYER_UI);
    renderer_rect(r, vec2(400.0f, 100.0f), 10.0f, 10.0f, WHITE);
    renderer_rect(r, vec2(500.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_set_layer(r, RENDER_LAYER_SCENE) == RENDER_LAYER_SHOW);
    renderer_rect(r, vec2(600.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_stats(r).runs == 4);
    CHECK(renderer_run_layer(r, 0) == RENDER_LAYER_SCENE);
    CHECK(renderer_run_layer(r, 1) == RENDER_LAYER_UI);
    CHECK(renderer_run_layer(r, 2) == RENDER_LAYER_SHOW);
    CHECK(renderer_run_layer(r, 3) == RENDER_LAYER_SCENE);
    CHECK(renderer_run_layer(r, 99) == RENDER_LAYER_SCENE);   /* no such run */
    CHECK(renderer_layer_vertices(r, RENDER_LAYER_SCENE) == 18);
    CHECK(renderer_layer_vertices(r, RENDER_LAYER_UI) == 6);
    CHECK(renderer_layer_vertices(r, RENDER_LAYER_SHOW) == 12);
}

static void test_out_of_range_is_the_scene_and_plain(void)
{
    Renderer *r = fresh();
    renderer_set_layer(r, (RenderLayer)7);
    CHECK(renderer_layer(r) == RENDER_LAYER_SCENE);
    renderer_set_layer(r, (RenderLayer)-1);
    CHECK(renderer_layer(r) == RENDER_LAYER_SCENE);
    renderer_set_kind(r, (RenderKind)9);
    renderer_rect(r, vec2(100.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_run_kind(r, 0) == RENDER_KIND_PLAIN);
}

static void test_a_change_of_kind_starts_a_run(void)
{
    Renderer *r = fresh();
    renderer_rect(r, vec2(100.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_set_kind(r, RENDER_KIND_DISTANCE) == RENDER_KIND_PLAIN);
    renderer_rect(r, vec2(200.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_set_kind(r, RENDER_KIND_PLAIN) == RENDER_KIND_DISTANCE);
    renderer_rect(r, vec2(300.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_stats(r).runs == 3);
    CHECK(renderer_run_kind(r, 1) == RENDER_KIND_DISTANCE);
    CHECK(renderer_run_kind(r, 2) == RENDER_KIND_PLAIN);
}

static void test_what_the_window_and_a_capture_take(void)
{
    Renderer *r = fresh();
    CHECK(renderer_capture_layers(r) == RENDER_LAYERS_NONE);   /* a recording: the world alone */
    CHECK(r->layers_hidden == 0);                              /* the window: every layer */
    renderer_set_capture_layers(r, RENDER_LAYERS_SHOW);
    CHECK(renderer_capture_layers(r) == RENDER_LAYERS_SHOW);
    renderer_set_capture_layers(r, 0xffffffffu);               /* only the interface's bits are kept */
    CHECK(renderer_capture_layers(r) == RENDER_LAYERS_ALL);
    renderer_set_window_layers(r, RENDER_LAYERS_UI);
    CHECK(r->layers_hidden == RENDER_LAYERS_SHOW);
    renderer_set_window_layers(r, RENDER_LAYERS_ALL);
    CHECK(r->layers_hidden == 0);
    /* The choice outlives a frame. */
    renderer_set_capture_layers(r, RENDER_LAYERS_UI);
    CHECK(renderer_begin_frame(r));
    CHECK(renderer_capture_layers(r) == RENDER_LAYERS_UI);
}

static void test_words(void)
{
    Uint32 layers = 99;
    CHECK(render_layers_parse("none", &layers) && layers == RENDER_LAYERS_NONE);
    CHECK(render_layers_parse("show", &layers) && layers == RENDER_LAYERS_SHOW);
    CHECK(render_layers_parse("ui", &layers) && layers == RENDER_LAYERS_UI);
    CHECK(render_layers_parse("all", &layers) && layers == RENDER_LAYERS_ALL);
    layers = 99;
    CHECK(!render_layers_parse("hud", &layers) && layers == 99);
    CHECK(!render_layers_parse(NULL, &layers) && layers == 99);
}

static void test_round_rect(void)
{
    Renderer *r = fresh();
    renderer_set_layer(r, RENDER_LAYER_UI);
    renderer_round_rect(r, vec2(400.0f, 300.0f), 200.0f, 100.0f, 20.0f, WHITE);
    Uint32 n = 0;
    const Vertex *v = renderer_collected(r, &n);
    CHECK(n == 42);
    CHECK(renderer_stats(r).runs == 1);
    CHECK(renderer_run_kind(r, 0) == RENDER_KIND_CORNER);
    CHECK(renderer_run_layer(r, 0) == RENDER_LAYER_UI);
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(r, 0, n, &lo, &hi));
    CHECK(lo.x == 300.0f && hi.x == 500.0f && lo.y == 250.0f && hi.y == 350.0f);
    int outer = 0;   /* vertices at a corner's outer point: (1, 1), where the shader cuts */
    for (Uint32 i = 0; i < n; i++) {
        CHECK(v[i].u >= 0.0f && v[i].u <= 1.0f && v[i].v >= 0.0f && v[i].v <= 1.0f);
        if (v[i].u == 1.0f && v[i].v == 1.0f) {
            outer++;
            /* ...which is one of the rectangle's own four corners. */
            CHECK((v[i].x == 300.0f || v[i].x == 500.0f) && (v[i].y == 250.0f || v[i].y == 350.0f));
        }
    }
    CHECK(outer == 6);   /* once or twice a corner, as its box's diagonal runs: 2 + 1 + 2 + 1 */
    /* The kind in force is put back: what follows is a flat shape of the
     * interface's (the EDGE kind), in a new run. */
    renderer_rect(r, vec2(100.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_stats(r).runs == 2);
    CHECK(renderer_run_kind(r, 1) == RENDER_KIND_EDGE);
    /* No radius: a plain rectangle. A radius too big is cut to half the smaller side. */
    r = fresh();
    renderer_round_rect(r, vec2(400.0f, 300.0f), 200.0f, 100.0f, 0.0f, WHITE);
    CHECK(renderer_stats(r).vertices == 6);
    CHECK(renderer_run_kind(r, 0) == RENDER_KIND_PLAIN);
    r = fresh();
    renderer_round_rect(r, vec2(400.0f, 300.0f), 200.0f, 100.0f, 500.0f, WHITE);
    CHECK(renderer_vertex_bounds(r, 0, 42, &lo, &hi));
    CHECK(lo.x == 300.0f && hi.x == 500.0f && lo.y == 250.0f && hi.y == 350.0f);
    r = fresh();
    renderer_round_rect(r, vec2(400.0f, 300.0f), 0.0f, 100.0f, 10.0f, WHITE);
    CHECK(renderer_stats(r).vertices == 0);
}

/* A line in an interface layer smooths itself: a wider rectangle whose
 * (u, v) is -1..1 on the line's own edges; in the scene it is as it was. */
static void test_a_line_in_the_interface_has_a_rim(void)
{
    Renderer *r = fresh();
    renderer_line(r, vec2(100.0f, 100.0f), vec2(200.0f, 100.0f), 4.0f, WHITE);   /* the scene */
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(r, 0, 6, &lo, &hi));
    CHECK(lo.x == 98.0f && hi.x == 202.0f && lo.y == 98.0f && hi.y == 102.0f);
    CHECK(renderer_run_kind(r, 0) == RENDER_KIND_PLAIN);

    renderer_set_layer(r, RENDER_LAYER_UI);
    renderer_line(r, vec2(100.0f, 100.0f), vec2(200.0f, 100.0f), 4.0f, WHITE);
    renderer_rect(r, vec2(300.0f, 100.0f), 10.0f, 10.0f, WHITE);   /* a flat shape shares the run */
    CHECK(renderer_stats(r).runs == 2);
    CHECK(renderer_run_kind(r, 1) == RENDER_KIND_EDGE);
    const float pad = RENDERER_EDGE_PAD;
    CHECK(renderer_vertex_bounds(r, 6, 6, &lo, &hi));
    CHECK(SDL_fabsf(lo.x - (98.0f - pad)) < 1e-3f && SDL_fabsf(hi.x - (202.0f + pad)) < 1e-3f);
    CHECK(SDL_fabsf(lo.y - (98.0f - pad)) < 1e-3f && SDL_fabsf(hi.y - (102.0f + pad)) < 1e-3f);
    const Vertex *v = renderer_collected(r, NULL);
    for (Uint32 i = 6; i < 12; i++) {
        /* |u| = 1 falls on the line's own end, |v| = 1 on its own side:
         * the pushed corner is 'pad' beyond, in proportion. */
        CHECK(SDL_fabsf(SDL_fabsf(v[i].u) - (52.0f + pad) / 52.0f) < 1e-4f);
        CHECK(SDL_fabsf(SDL_fabsf(v[i].v) - (2.0f + pad) / 2.0f) < 1e-4f);
    }
    for (Uint32 i = 12; i < 18; i++) {
        CHECK(SDL_fabsf(v[i].u) < 1.0f && SDL_fabsf(v[i].v) < 1.0f);   /* the flat shape: inside the box, opaque */
    }
    /* A kind set by hand is left alone. */
    renderer_set_kind(r, RENDER_KIND_DISTANCE);
    renderer_rect(r, vec2(400.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_run_kind(r, 2) == RENDER_KIND_DISTANCE);
}

/* A capsule: 18 vertices of the CORNER kind, reaching the pad beyond its
 * round ends; a dot (a == b) is its two ends alone. */
static void test_capsule(void)
{
    Renderer *r = fresh();
    renderer_capsule(r, vec2(100.0f, 100.0f), vec2(200.0f, 100.0f), 10.0f, WHITE);
    CHECK(renderer_stats(r).vertices == 18 && renderer_stats(r).runs == 1);
    CHECK(renderer_run_kind(r, 0) == RENDER_KIND_CORNER);
    Vec2 lo, hi;
    const float out = 5.0f + RENDERER_EDGE_PAD;
    CHECK(renderer_vertex_bounds(r, 0, 18, &lo, &hi));
    CHECK(SDL_fabsf(lo.x - (100.0f - out)) < 1e-3f && SDL_fabsf(hi.x - (200.0f + out)) < 1e-3f);
    CHECK(SDL_fabsf(lo.y - (100.0f - out)) < 1e-3f && SDL_fabsf(hi.y - (100.0f + out)) < 1e-3f);
    const Vertex *v = renderer_collected(r, NULL);
    for (Uint32 i = 0; i < 6; i++) CHECK(v[i].u == 0.0f && SDL_fabsf(SDL_fabsf(v[i].v) - out / 5.0f) < 1e-4f);   /* the body: straight sides */
    renderer_rect(r, vec2(300.0f, 100.0f), 10.0f, 10.0f, WHITE);
    CHECK(renderer_run_kind(r, 1) == RENDER_KIND_PLAIN);   /* the kind is put back */
    r = fresh();
    renderer_capsule(r, vec2(100.0f, 100.0f), vec2(100.0f, 100.0f), 10.0f, WHITE);
    CHECK(renderer_stats(r).vertices == 12);   /* a dot */
    r = fresh();
    renderer_capsule(r, vec2(100.0f, 100.0f), vec2(200.0f, 100.0f), 0.0f, WHITE);
    CHECK(renderer_stats(r).vertices == 0);
}

int main(void)
{
    test_capsule();
    test_a_line_in_the_interface_has_a_rim();
    test_a_frame_starts_in_the_scene();
    test_a_change_of_layer_starts_a_run();
    test_out_of_range_is_the_scene_and_plain();
    test_a_change_of_kind_starts_a_run();
    test_what_the_window_and_a_capture_take();
    test_words();
    test_round_rect();
    return test_finish();
}
