/* =============================================================================
 * tests/test_ui_backdrop.c: the backdrops drawn in code (ui/ui_backdrop.h), with
 * no window and no GPU
 *
 * Each backdrop is drawn into the renderer's COLLECTING mode
 * (render/renderer.h) and its vertices read back. What is checked:
 *   - THE BUDGET: no kind, at any 'amount', pushes more than
 *     UI_BACKDROP_MAX_VERTICES; a gradient and a veil are one rectangle;
 *   - DETERMINISM: the same description and time give the same vertices,
 *     bit for bit; another time or another seed gives others (what moves
 *     moves, what is seeded differs);
 *   - THE LAYER: pictures go to the scene, the veil to the interface's
 *     layer (or the scene when asked), and the layer in force comes back;
 *   - 'reduce_flashing' holds the stars' twinkle still;
 *   - the veil fades in over its time.
 *
 * The names start with bdt_: test_common.h brings in a game's headers,
 * whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/layer.h"
#include "render/renderer.h"
#include "ui/ui_backdrop.h"

/* Two renderers and two batches: one drawing is compared with another. */
static Renderer g_bdt_r[2];
static Vertex   g_bdt_batch[2][RENDERER_MAX_VERTICES];

/* Draws 'b' at 'time' into batch 'which'; returns how many vertices it took. */
static Uint32 bdt_draw(int which, const UiBackdrop *b, float time, bool reduce_flashing)
{
    renderer_begin_collect(&g_bdt_r[which], g_bdt_batch[which], RENDERER_MAX_VERTICES);
    g_bdt_r[which].style.reduce_flashing = reduce_flashing;
    ui_backdrop_draw(&g_bdt_r[which], b, time);
    CHECK(renderer_stats(&g_bdt_r[which]).dropped == 0);
    return renderer_stats(&g_bdt_r[which]).vertices;
}

/* Are the two batches' first 'count' vertices the same, bit for bit? */
static bool bdt_same(Uint32 count)
{
    return same_bytes(g_bdt_batch[0], g_bdt_batch[1], (size_t)count * sizeof(Vertex));
}

/* One of each kind, as the makers give them. */
static UiBackdrop bdt_kind(int kind)
{
    const Color top = { 0.1f, 0.0f, 0.2f, 1.0f }, bottom = { 0.0f, 0.1f, 0.1f, 1.0f };
    switch (kind) {
    case UI_BACKDROP_GRADIENT: return ui_backdrop_gradient(top, bottom);
    case UI_BACKDROP_STARS:    return ui_backdrop_stars(11u);
    case UI_BACKDROP_GRID:     return ui_backdrop_grid();
    case UI_BACKDROP_NEBULA:   return ui_backdrop_nebula(11u);
    case UI_BACKDROP_DIM:      return ui_backdrop_dim(0.6f, 0.5f);
    default: {
        UiBackdrop none;
        SDL_zero(none);
        return none;
    }
    }
}

static void test_budget(void)
{
    for (int kind = 0; kind < UI_BACKDROP_KIND_COUNT; kind++) {
        UiBackdrop b = bdt_kind(kind);
        /* From nothing to more than everything: 'amount' is clamped. */
        const float amounts[4] = { 0.0f, 0.5f, 1.0f, 50.0f };
        for (int a = 0; a < 4; a++) {
            b.amount = amounts[a];
            for (int step = 0; step < 3; step++) {
                const float time = 13.37f * (float)step;   /* 0, 13.37 and 26.74 seconds */
                const Uint32 count = bdt_draw(0, &b, time, false);
                CHECK(count <= UI_BACKDROP_MAX_VERTICES);
                if (count > UI_BACKDROP_MAX_VERTICES) fprintf(stderr, "  kind %d amount %g: %u vertices\n", kind, (double)b.amount, (unsigned)count);
                if (kind == UI_BACKDROP_NONE) CHECK(count == 0);
                if (kind == UI_BACKDROP_GRADIENT) CHECK(count == 6);
                if (kind == UI_BACKDROP_DIM) CHECK(count == (time > 0.0f ? 6u : 0u));   /* at time 0 it is not on yet */
                if (kind == UI_BACKDROP_STARS || kind == UI_BACKDROP_GRID || kind == UI_BACKDROP_NEBULA) CHECK(count > 200);
                /* Everything is inside or near the picture: a glow reaches over the edge, the floor's
                 * lines start beside it, nothing is flung far. */
                Vec2 lo, hi;
                if (count > 0 && renderer_vertex_bounds(&g_bdt_r[0], 0, count, &lo, &hi)) {
                    CHECK(lo.x > -3000.0f && lo.y > -1500.0f && hi.x < 5000.0f && hi.y < 2600.0f);
                }
            }
        }
        /* More 'amount' is more to draw, for the kinds that have a number of things. */
        if (kind == UI_BACKDROP_STARS || kind == UI_BACKDROP_GRID || kind == UI_BACKDROP_NEBULA) {
            b.amount = 0.1f;
            const Uint32 few = bdt_draw(0, &b, 1.0f, false);
            b.amount = 0.9f;
            CHECK(bdt_draw(0, &b, 1.0f, false) > few);
        }
    }
    /* A kind out of range draws nothing. */
    UiBackdrop odd = bdt_kind(UI_BACKDROP_STARS);
    odd.kind = (UiBackdropKind)99;
    CHECK(bdt_draw(0, &odd, 1.0f, false) == 0);
}

static void test_determinism(void)
{
    for (int kind = UI_BACKDROP_GRADIENT; kind < UI_BACKDROP_KIND_COUNT; kind++) {
        const UiBackdrop b = bdt_kind(kind);
        /* The same moment twice: the same bytes, also when drawn after another moment. */
        (void)bdt_draw(1, &b, 99.0f, false);
        const Uint32 first = bdt_draw(0, &b, 7.25f, false);
        const Uint32 second = bdt_draw(1, &b, 7.25f, false);
        CHECK(first == second && bdt_same(first));
        const bool moves = kind == UI_BACKDROP_STARS || kind == UI_BACKDROP_GRID || kind == UI_BACKDROP_NEBULA;
        /* Another moment: a moving kind differs, a still one does not. */
        const Uint32 later = bdt_draw(1, &b, 8.0f, false);
        if (moves) CHECK(!(later == first && bdt_same(first)));
        if (kind == UI_BACKDROP_GRADIENT) CHECK(later == first && bdt_same(first));
        /* Another seed: other stars, other glows. */
        if (kind == UI_BACKDROP_STARS || kind == UI_BACKDROP_NEBULA) {
            UiBackdrop other = b;
            other.seed = b.seed + 1u;
            const Uint32 seeded = bdt_draw(1, &other, 7.25f, false);
            CHECK(seeded == first && !bdt_same(first));
        }
    }
}

static void test_layers(void)
{
    for (int kind = UI_BACKDROP_GRADIENT; kind < UI_BACKDROP_KIND_COUNT; kind++) {
        UiBackdrop b = bdt_kind(kind);
        for (int from = 0; from < RENDER_LAYER_COUNT; from++) {
            renderer_begin_collect(&g_bdt_r[0], g_bdt_batch[0], RENDERER_MAX_VERTICES);
            renderer_set_layer(&g_bdt_r[0], (RenderLayer)from);
            ui_backdrop_draw(&g_bdt_r[0], &b, 5.0f);
            CHECK(renderer_layer(&g_bdt_r[0]) == (RenderLayer)from);   /* put back */
            const Uint32 scene = renderer_layer_vertices(&g_bdt_r[0], RENDER_LAYER_SCENE);
            const Uint32 ui = renderer_layer_vertices(&g_bdt_r[0], RENDER_LAYER_UI);
            if (kind == UI_BACKDROP_DIM) CHECK(scene == 0 && ui == 6);
            else CHECK(scene > 0 && ui == 0);
            CHECK(renderer_layer_vertices(&g_bdt_r[0], RENDER_LAYER_SHOW) == 0);
        }
    }
    /* A veil for an interface drawn in the scene goes to the scene. */
    UiBackdrop veil = ui_backdrop_dim(0.5f, 0.0f);
    veil.in_scene = true;
    (void)bdt_draw(0, &veil, 0.0f, false);
    CHECK(renderer_layer_vertices(&g_bdt_r[0], RENDER_LAYER_SCENE) == 6 && renderer_layer_vertices(&g_bdt_r[0], RENDER_LAYER_UI) == 0);
}

/* With 'reduce_flashing' stars that do not drift are the same at any
 * moment; without it they twinkle. */
static void test_reduce_flashing(void)
{
    UiBackdrop b = ui_backdrop_stars(5u);
    b.speed = 0.0f;
    const Uint32 count = bdt_draw(0, &b, 1.0f, true);
    CHECK(bdt_draw(1, &b, 2.7f, true) == count && bdt_same(count));
    (void)bdt_draw(0, &b, 1.0f, false);
    CHECK(bdt_draw(1, &b, 2.7f, false) == count && !bdt_same(count));
}

/* The veil: nothing at first, half way darker, at its strength from its
 * fade time on; with no fade time, on at once. */
static void test_dim(void)
{
    const UiBackdrop b = ui_backdrop_dim(0.6f, 0.5f);
    CHECK(bdt_draw(0, &b, 0.0f, false) == 0);
    CHECK(bdt_draw(0, &b, 0.25f, false) == 6);
    const float half = g_bdt_batch[0][0].a;
    CHECK(half > 0.1f && half < 0.5f);
    CHECK(bdt_draw(0, &b, 0.5f, false) == 6 && g_bdt_batch[0][0].a == 0.6f);
    CHECK(bdt_draw(0, &b, 60.0f, false) == 6 && g_bdt_batch[0][0].a == 0.6f);
    /* It covers the whole picture. */
    Vec2 lo, hi;
    CHECK(renderer_vertex_bounds(&g_bdt_r[0], 0, 6, &lo, &hi) && lo.x <= 0.0f && lo.y <= 0.0f && hi.x >= 1920.0f && hi.y >= 1080.0f);
    const UiBackdrop at_once = ui_backdrop_dim(2.0f, 0.0f);   /* a strength above 1 is 1 */
    CHECK(bdt_draw(0, &at_once, 0.0f, false) == 6 && g_bdt_batch[0][0].a == 1.0f);
}

int main(void)
{
    test_budget();
    test_determinism();
    test_layers();
    test_reduce_flashing();
    test_dim();
    return test_finish();
}
