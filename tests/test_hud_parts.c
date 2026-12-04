/* =============================================================================
 * tests/test_hud_parts.c: the pieces of a drawn display (ui/hud_parts.h), no window
 *
 * Drawn into a collecting renderer (render/renderer.h) and read back as
 * vertices: a stroke table draws one line a row, scaled and centred as
 * asked (the corners of a line are the stroke's ends, give or take half its
 * width); the count macro counts a table's rows; a stroke's width is thin
 * but never under 2; a plate stays inside its box, with a cut corner left
 * empty; a segmented bar lights as many cells as its share says; a meter's
 * fill grows with its share; an outline, the corner marks and a tick box
 * draw inside their box; empty boxes and zero shares draw what they should.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "render/renderer.h"
#include "ui/hud_parts.h"

enum { HP_BATCH = 4000 };

/* static: a Renderer is too big for the stack. */
static Renderer hp_r;
static Vertex   hp_v[HP_BATCH];

static void hp_begin(void)
{
    renderer_begin_collect(&hp_r, hp_v, HP_BATCH);
}

static Uint32 hp_count(void)
{
    Uint32 n = 0;
    (void)renderer_collected(&hp_r, &n);
    CHECK(renderer_stats(&hp_r).dropped == 0);
    return n;
}

/* The box the vertices drawn so far span, into 'lo' and 'hi'. */
static void hp_span(Vec2 *lo, Vec2 *hi)
{
    const Uint32 n = hp_count();
    *lo = vec2(1e9f, 1e9f);
    *hi = vec2(-1e9f, -1e9f);
    for (Uint32 i = 0; i < n; i++) {
        lo->x = SDL_min(lo->x, hp_v[i].x);
        lo->y = SDL_min(lo->y, hp_v[i].y);
        hi->x = SDL_max(hi->x, hp_v[i].x);
        hi->y = SDL_max(hi->y, hp_v[i].y);
    }
}

static const Color HP_WHITE = { 1, 1, 1, 1 };

static void test_strokes(void)
{
    static const float TABLE[][4] = { { -1.0f, 0.0f, 1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f, 1.0f }, { -0.5f, -0.5f, 0.5f, 0.5f } };
    CHECK(HUD_STROKES(TABLE) == 3);
    hp_begin();
    hud_strokes(&hp_r, TABLE, 0, vec2(100, 100), 10.0f, 2.0f, HP_WHITE);
    CHECK(hp_count() == 0);   /* no rows: nothing */
    const Uint32 one = (hp_begin(), hud_strokes(&hp_r, TABLE, 1, vec2(100, 100), 10.0f, 2.0f, HP_WHITE), hp_count());
    CHECK(one > 0);
    hp_begin();
    hud_strokes(&hp_r, TABLE, HUD_STROKES(TABLE), vec2(300, 200), 40.0f, 2.0f, HP_WHITE);
    CHECK(hp_count() == 3 * one);   /* one line a row, each the same number of vertices */
    Vec2 lo, hi;
    hp_span(&lo, &hi);
    /* The square -1..1 scaled by 40 about (300, 200): the lines reach its edges, within a stroke's width of them. */
    CHECK(lo.x > 260.0f - 2.0f && lo.x < 260.0f + 2.0f && hi.x > 340.0f - 2.0f && hi.x < 340.0f + 2.0f);
    CHECK(lo.y > 160.0f - 2.0f && lo.y < 160.0f + 2.0f && hi.y > 240.0f - 2.0f && hi.y < 240.0f + 2.0f);
    CHECK(hud_stroke_width(10.0f) == 2.0f && hud_stroke_width(0.0f) == 2.0f);
    CHECK(SDL_fabsf(hud_stroke_width(100.0f) - 9.0f) < 1e-4f);
}

static void test_boxes(void)
{
    const HudBox b = { 100.0f, 50.0f, 240.0f, 36.0f };
    Vec2 lo, hi;
    hp_begin();
    hud_fill(&hp_r, b, HP_WHITE);
    hp_span(&lo, &hi);
    CHECK(hp_count() > 0 && lo.x == 100.0f && hi.x == 340.0f && lo.y == 50.0f && hi.y == 86.0f);
    hp_begin();
    hud_fill(&hp_r, (HudBox){ 1, 1, 0, 5 }, HP_WHITE);
    hud_fill(&hp_r, (HudBox){ 1, 1, 5, -1 }, HP_WHITE);
    CHECK(hp_count() == 0);
    /* A plate lies inside its box (its lines' width aside), left or right cut; the cut corner is empty of fill. */
    for (int left = 0; left < 2; left++) {
        hp_begin();
        hud_plate(&hp_r, b, 14.0f, left != 0, (Color){ 0, 0, 0, 1 }, HP_WHITE);
        hp_span(&lo, &hi);
        CHECK(hp_count() > 0 && lo.x > b.x - 2.0f && hi.x < b.x + b.w + 2.0f && lo.y > b.y - 2.0f && hi.y < b.y + b.h + 2.0f);
        const float corner = left != 0 ? b.x + 3.0f : b.x + b.w - 3.0f;   /* a point well inside the cut corner, off its line */
        for (Uint32 i = 0; i + 2 < hp_count(); i += 3) {
            if (hp_v[i].r != 0.0f) continue;   /* only the dark fill's triangles */
            const bool all_in = SDL_fabsf(hp_v[i].x - corner) < 1.0f && SDL_fabsf(hp_v[i].y - (b.y + 3.0f)) < 1.0f;
            CHECK(!all_in);
        }
    }
    hp_begin();
    hud_outline(&hp_r, b, 2.0f, HP_WHITE);
    hp_span(&lo, &hi);
    CHECK(hp_count() > 0 && lo.x > b.x - 2.0f && hi.x < b.x + b.w + 2.0f);
    const Uint32 outline = hp_count();
    hp_begin();
    hud_corners(&hp_r, b, 8.0f, 2.0f, HP_WHITE);
    hp_span(&lo, &hi);
    CHECK(hp_count() == 2 * outline && lo.x > b.x - 2.0f && hi.y < b.y + b.h + 2.0f);   /* eight lines to the outline's four */
    hp_begin();
    hud_tick_box(&hp_r, 10.0f, 10.0f, 20.0f, false, HP_WHITE);
    const Uint32 empty = hp_count();
    hp_begin();
    hud_tick_box(&hp_r, 10.0f, 10.0f, 20.0f, true, HP_WHITE);
    CHECK(empty > 0 && hp_count() == empty + 2 * (outline / 4));   /* the tick is two more lines */
}

/* Vertices drawn at the bar's brightest alpha: the lit cells. */
static Uint32 hp_lit(float alpha)
{
    Uint32 n = 0;
    for (Uint32 i = 0; i < hp_count(); i++) n += hp_v[i].a >= alpha ? 1u : 0u;
    return n;
}

static void test_bars(void)
{
    const HudBox b = { 0.0f, 0.0f, 300.0f, 20.0f };
    hp_begin();
    hud_segment_bar(&hp_r, b, 0.0f, 10, HP_WHITE);
    const Uint32 dim_only = hp_count();
    CHECK(dim_only == 10 * 6 && hp_lit(0.9f) == 0);   /* ten cells, six vertices each, all dim */
    hp_begin();
    hud_segment_bar(&hp_r, b, 1.0f, 10, HP_WHITE);
    CHECK(hp_count() == 2 * dim_only && hp_lit(0.9f) == dim_only);   /* every cell lit over its dim one */
    hp_begin();
    hud_segment_bar(&hp_r, b, 0.55f, 10, HP_WHITE);
    CHECK(hp_lit(0.9f) == 6 * 6);   /* five whole cells and half of the sixth */
    hp_begin();
    hud_segment_bar(&hp_r, b, 2.0f, 0, HP_WHITE);   /* a share past 1 and no cells: one cell, full */
    CHECK(hp_lit(0.9f) == 6);
    /* The meter: a dim box and a fill whose width follows the share. */
    hp_begin();
    hud_meter(&hp_r, b, 0.0f, HP_WHITE);
    CHECK(hp_count() == 6);
    hp_begin();
    hud_meter(&hp_r, b, 0.25f, HP_WHITE);
    Vec2 lo, hi;
    float fill_right = 0.0f;
    for (Uint32 i = 0; i < hp_count(); i++) {
        if (hp_v[i].a >= 0.9f) fill_right = SDL_max(fill_right, hp_v[i].x);
    }
    hp_span(&lo, &hi);
    CHECK(hp_count() == 12 && SDL_fabsf(fill_right - 75.0f) < 1e-3f && hi.x == 300.0f);
}

int main(void)
{
    printf("test_hud_parts\n");
    test_strokes();
    test_boxes();
    test_bars();
    return test_finish();
}
