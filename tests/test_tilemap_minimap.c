/* =============================================================================
 * tests/test_tilemap_minimap.c: a Tilemap's minimap (ui/tilemap_minimap.h)
 *
 * Drawn with no window: the renderer's COLLECTING mode (render/renderer.h)
 * gathers the vertices into an array the test owns, and the checks read
 * them: how many (one quad a wall, not one a cell; inside the vertex
 * budget), where (nothing outside the map's rectangle; a blip at its
 * place) and in which colour (a known wall, an unknown one).
 *
 * The names start with tmm_ (TMM_): this test is built with every game, and
 * test_common.h brings in that game's headers, whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/mapgen.h"
#include "physics/tilemap.h"
#include "render/renderer.h"
#include "ui/tilemap_minimap.h"

static const Color TMM_WALL = { 0.4f, 0.6f, 1.0f, 1.0f }, TMM_DIM = { 0.1f, 0.15f, 0.3f, 0.5f };
static const Color TMM_HIDDEN = { 0.0f, 0.0f, 0.0f, 0.0f }, TMM_BLIP = { 1.0f, 0.3f, 0.8f, 1.0f };

/* Big things are static: a Renderer and a full vertex array do not belong on the stack. */
static Renderer g_tmm_r;
static Vertex   g_tmm_batch[RENDERER_MAX_VERTICES];
static Tilemap  g_tmm_map;

/* Starts collecting afresh. */
static void tmm_begin(void)
{
    renderer_begin_collect(&g_tmm_r, g_tmm_batch, RENDERER_MAX_VERTICES);
}

/* How many vertices were collected since tmm_begin. */
static Uint32 tmm_count(void)
{
    Uint32 n = 0;
    (void)renderer_collected(&g_tmm_r, &n);
    return n;
}

/* True if every vertex from 'first' on lies inside the map's rectangle
 * (a hair of rounding allowed). */
static bool tmm_inside(const TilemapMinimap *v, Uint32 first)
{
    Uint32 n = 0;
    const Vertex *vx = renderer_collected(&g_tmm_r, &n);
    const float e = 0.01f;
    for (Uint32 i = first; i < n; i++) {
        if (vx[i].x < v->lo.x - e || vx[i].x > v->hi.x + e || vx[i].y < v->lo.y - e || vx[i].y > v->hi.y + e) return false;
    }
    return true;
}

/* The middle of the vertices first .. first + count - 1. */
static Vec2 tmm_middle(Uint32 first, Uint32 count)
{
    Uint32 n = 0;
    const Vertex *vx = renderer_collected(&g_tmm_r, &n);
    Vec2 sum = vec2(0.0f, 0.0f);
    for (Uint32 i = first; i < first + count && i < n; i++) sum = vec2_add(sum, vec2(vx[i].x, vx[i].y));
    return vec2_scale(sum, 1.0f / (float)count);
}

/* A known query for the tests: the columns up to *(const int *)ctx are known. */
static bool tmm_known_left(const void *ctx, int col, int row)
{
    (void)row;
    return col <= *(const int *)ctx;   /* 'ctx' is the address of the test's int */
}

/* A cells query: every open cell. */
static bool tmm_floor(const void *ctx, int col, int row)
{
    return tilemap_get((const Tilemap *)ctx, col, row) != '#';
}

/* A cells query: every cell there is. */
static bool tmm_every(const void *ctx, int col, int row)
{
    (void)ctx;
    (void)col;
    (void)row;
    return true;
}

static void test_room(void)
{
    static const char *const rows[] = { "#####", "#...#", "#####" };
    REQUIRE(tilemap_from_text(&g_tmm_map, rows, 3, 10.0f, vec2(0.0f, 0.0f)));
    /* A 50 x 30 world in a 600 x 300 rectangle: 10 to the unit, narrowed to 500 x 300 and centred. */
    const TilemapMinimap v = tilemap_minimap_fit(&g_tmm_map, vec2(100.0f, 100.0f), vec2(700.0f, 400.0f));
    CHECK(SDL_fabsf(v.scale - 10.0f) < 1e-4f);
    CHECK(SDL_fabsf(v.lo.x - 150.0f) < 1e-3f && SDL_fabsf(v.hi.x - 650.0f) < 1e-3f && SDL_fabsf(v.lo.y - 100.0f) < 1e-3f);
    const Vec2 corner = tilemap_minimap_to_screen(&v, vec2(50.0f, 30.0f));
    CHECK(SDL_fabsf(corner.x - v.hi.x) < 1e-3f && SDL_fabsf(corner.y - v.hi.y) < 1e-3f);

    /* Two rows and two columns: four bars, two triangles each. */
    tmm_begin();
    const TilemapMinimapStyle style = { .wall = TMM_WALL, .wall_unknown = TMM_DIM, .width = 4.0f };
    CHECK(tilemap_draw_minimap(&g_tmm_map, &g_tmm_r, &v, &style) == 4);
    CHECK(tmm_count() == 24);
    CHECK(tmm_inside(&v, 0));

    /* Known up to column 1: the top and bottom rows split in two (known, dim), the
     * left column known, the right one dim; with unknown walls hidden only the known
     * three are drawn. */
    const int known_to = 1;
    TilemapMinimapStyle part = style;
    part.known = tmm_known_left;
    part.known_ctx = &known_to;
    tmm_begin();
    CHECK(tilemap_draw_minimap(&g_tmm_map, &g_tmm_r, &v, &part) == 6);
    part.wall_unknown = TMM_HIDDEN;
    tmm_begin();
    CHECK(tilemap_draw_minimap(&g_tmm_map, &g_tmm_r, &v, &part) == 3);

    /* The floor: one row run of three cells. */
    tmm_begin();
    tilemap_minimap_cells(&g_tmm_map, &g_tmm_r, &v, tmm_floor, &g_tmm_map, TMM_DIM);
    CHECK(tmm_count() == 6);
    const Vec2 mid = tmm_middle(0, 6), want = tilemap_minimap_to_screen(&v, vec2(25.0f, 15.0f));
    CHECK(SDL_fabsf(mid.x - want.x) < 1e-3f && SDL_fabsf(mid.y - want.y) < 1e-3f);
}

static void test_budget(void)
{
    /* A generated map: far fewer quads than wall cells. */
    MapRoom rooms[MAP_ROOMS_MAX];
    MapRules rules = map_rules_default();
    rules.seed = 11u;
    (void)map_generate(&g_tmm_map, &rules, 60.0f, vec2(0.0f, 0.0f), rooms);
    int walls = 0;
    for (int row = 0; row < g_tmm_map.rows; row++) {
        for (int col = 0; col < g_tmm_map.cols; col++) walls += tilemap_get(&g_tmm_map, col, row) == '#';
    }
    const TilemapMinimap v = tilemap_minimap_fit(&g_tmm_map, vec2(1400.0f, 120.0f), vec2(1880.0f, 390.0f));
    const TilemapMinimapStyle style = { .wall = TMM_WALL, .wall_unknown = TMM_DIM, .width = 1.5f };
    tmm_begin();
    const int bars = tilemap_draw_minimap(&g_tmm_map, &g_tmm_r, &v, &style);
    CHECK(bars > 6 && bars * 20 < walls);
    CHECK(tmm_count() == (Uint32)bars * 6u && tmm_inside(&v, 0));

    /* The worst map: the biggest, a checkerboard, every wall a lone square. It still fits. */
    tilemap_blank(&g_tmm_map, TILEMAP_COLS_MAX, TILEMAP_ROWS_MAX, 10.0f, vec2(0.0f, 0.0f), '.');
    for (int row = 0; row < TILEMAP_ROWS_MAX; row++) {
        for (int col = 0; col < TILEMAP_COLS_MAX; col++) {
            if ((row + col) % 2 == 0) tilemap_set(&g_tmm_map, col, row, '#');
        }
    }
    const TilemapMinimap all = tilemap_minimap_fit(&g_tmm_map, vec2(0.0f, 0.0f), vec2(1920.0f, 1080.0f));
    tmm_begin();
    CHECK(tilemap_draw_minimap(&g_tmm_map, &g_tmm_r, &all, &style) == TILEMAP_COLS_MAX * TILEMAP_ROWS_MAX / 2);
    CHECK(g_tmm_r.vertex_count < RENDERER_MAX_VERTICES);
}

static void test_follow(void)
{
    MapRoom rooms[MAP_ROOMS_MAX];
    MapRules rules = map_rules_default();
    rules.seed = 5u;
    const int count = map_generate(&g_tmm_map, &rules, 60.0f, vec2(0.0f, 0.0f), rooms);
    REQUIRE(count >= 2);
    const Vec2 self = map_room_center(&g_tmm_map, &rooms[0]);
    const Vec2 lo = vec2(1500.0f, 120.0f), hi = vec2(1860.0f, 390.0f);
    const TilemapMinimap whole = tilemap_minimap_fit(&g_tmm_map, lo, hi);
    const TilemapMinimap v = tilemap_minimap_follow(lo, hi, 0.4f, self);
    /* The player is in the middle. */
    const Vec2 at = tilemap_minimap_to_screen(&v, self);
    CHECK(SDL_fabsf(at.x - 1680.0f) < 1e-3f && SDL_fabsf(at.y - 255.0f) < 1e-3f);

    /* Everything cut off at the rectangle, and fewer walls than the whole map. */
    const TilemapMinimapStyle style = { .wall = TMM_WALL, .wall_unknown = TMM_DIM, .width = 2.0f };
    tmm_begin();
    const int whole_bars = tilemap_draw_minimap(&g_tmm_map, &g_tmm_r, &whole, &style);
    tmm_begin();
    tilemap_minimap_back(&v, &g_tmm_r, TMM_DIM);
    tilemap_minimap_cells(&g_tmm_map, &g_tmm_r, &v, tmm_floor, &g_tmm_map, TMM_DIM);
    const int bars = tilemap_draw_minimap(&g_tmm_map, &g_tmm_r, &v, &style);
    tilemap_minimap_view(&v, &g_tmm_r, vec2_sub(self, vec2(960.0f, 540.0f)), vec2_add(self, vec2(960.0f, 540.0f)), 1.0f, TMM_WALL);
    tilemap_minimap_heading(&v, &g_tmm_r, self, 0.7f, 16.0f, TMM_BLIP);
    CHECK(bars > 0 && bars < whole_bars);
    CHECK(tmm_count() > 30 && tmm_inside(&v, 0));

    /* Far off the map: nothing of the map at all, and no overflow. */
    const TilemapMinimap away = tilemap_minimap_follow(lo, hi, 0.4f, vec2(1e9f, -1e9f));
    tmm_begin();
    CHECK(tilemap_draw_minimap(&g_tmm_map, &g_tmm_r, &away, &style) == 0);

    /* Farther than an int can count cells, each way round, and a centre
     * that is not a number: still nothing, at once (a bound cast to an int
     * it does not fit would make the walk run over the whole int range). */
    const float far = 1e30f;
    const Vec2 centres[] = {
        { far, far }, { -far, -far }, { far, -far }, { -far, far }, { far, 0.0f }, { 0.0f, -far },
        { SDL_sqrtf(-1.0f), 0.0f }, { 0.0f, SDL_sqrtf(-1.0f) },   /* the square root of -1: NaN */
    };
    for (int i = 0; i < (int)SDL_arraysize(centres); i++) {
        const TilemapMinimap gone = tilemap_minimap_follow(lo, hi, 0.4f, centres[i]);
        tmm_begin();
        CHECK(tilemap_draw_minimap(&g_tmm_map, &g_tmm_r, &gone, &style) == 0);
        tilemap_minimap_cells(&g_tmm_map, &g_tmm_r, &gone, tmm_floor, &g_tmm_map, TMM_DIM);
        CHECK(tmm_count() == 0);
    }
    /* A window whose top-left is 30 units inside the map's far corner (or
     * whose bottom-right is 30 inside its near one) still shows the map's
     * last (first) cells: one run of cells, cut off at the rectangle. */
    const Vec2 corner = vec2((float)g_tmm_map.cols * g_tmm_map.cell, (float)g_tmm_map.rows * g_tmm_map.cell);
    const Vec2 half = vec2((hi.x - lo.x) * 0.5f / 0.4f, (hi.y - lo.y) * 0.5f / 0.4f);
    const Vec2 just_in[2] = { vec2(corner.x + half.x - 30.0f, corner.y + half.y - 30.0f), vec2(30.0f - half.x, 30.0f - half.y) };
    for (int i = 0; i < 2; i++) {
        const TilemapMinimap edge = tilemap_minimap_follow(lo, hi, 0.4f, just_in[i]);
        tmm_begin();
        tilemap_minimap_cells(&g_tmm_map, &g_tmm_r, &edge, tmm_every, NULL, TMM_DIM);
        CHECK(tmm_count() == 6 && tmm_inside(&edge, 0));
    }
}

static void test_blips(void)
{
    tilemap_blank(&g_tmm_map, 20, 10, 10.0f, vec2(0.0f, 0.0f), '.');
    const TilemapMinimap v = tilemap_minimap_fit(&g_tmm_map, vec2(100.0f, 100.0f), vec2(300.0f, 200.0f));   /* 1 unit = 1 */
    const TilemapBlip blips[4] = {
        { .pos = { 50.0f, 40.0f }, .color = TMM_BLIP, .size = 6.0f, .shape = TILEMAP_BLIP_SQUARE },
        { .pos = { 900.0f, 40.0f }, .color = TMM_BLIP, .size = 6.0f, .shape = TILEMAP_BLIP_SQUARE },          /* off the map: left out */
        { .pos = { 900.0f, 50.0f }, .color = TMM_BLIP, .size = 10.0f, .shape = TILEMAP_BLIP_DIAMOND, .edge = true },   /* held at the rim */
        { .pos = { 199.0f, 50.0f }, .color = TMM_BLIP, .size = 10.0f, .shape = TILEMAP_BLIP_DIAMOND },        /* half out: left out */
    };
    tmm_begin();
    tilemap_minimap_blips(&v, &g_tmm_r, blips, 1);
    CHECK(tmm_count() == 6);
    const Vec2 mid = tmm_middle(0, 6);
    CHECK(SDL_fabsf(mid.x - 150.0f) < 1e-3f && SDL_fabsf(mid.y - 140.0f) < 1e-3f);

    tmm_begin();
    tilemap_minimap_blips(&v, &g_tmm_r, blips, 4);
    CHECK(tmm_count() == 6 + 3);   /* the square and the arrow; the other two left out */
    CHECK(tmm_inside(&v, 0));
    const Vec2 arrow = tmm_middle(6, 3);
    CHECK(arrow.x > 290.0f && SDL_fabsf(arrow.y - 150.0f) < 1.0f);   /* on the right edge, level with it */

    /* A diamond inside: four lines and its dot. */
    const TilemapBlip marker = { .pos = { 100.0f, 50.0f }, .color = TMM_BLIP, .size = 10.0f, .shape = TILEMAP_BLIP_DIAMOND };
    tmm_begin();
    tilemap_minimap_blips(&v, &g_tmm_r, &marker, 1);
    CHECK(tmm_count() == 5u * 6u);

    /* The heading: a triangle, left out at the edge. */
    tmm_begin();
    tilemap_minimap_heading(&v, &g_tmm_r, vec2(100.0f, 50.0f), 0.0f, 10.0f, TMM_BLIP);
    CHECK(tmm_count() == 3);
    tilemap_minimap_heading(&v, &g_tmm_r, vec2(198.0f, 50.0f), 0.0f, 10.0f, TMM_BLIP);
    CHECK(tmm_count() == 3);

    Vec2 out;
    CHECK(!tilemap_minimap_clamp(&v, vec2(150.0f, 150.0f), 5.0f, &out) && out.x == 150.0f);
    CHECK(tilemap_minimap_clamp(&v, vec2(200.0f, 400.0f), 5.0f, &out) && SDL_fabsf(out.y - 195.0f) < 1e-3f);
}

int main(void)
{
    printf("test_tilemap_minimap\n");
    test_room();
    test_budget();
    test_follow();
    test_blips();
    return test_finish();
}
