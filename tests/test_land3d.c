/* =============================================================================
 * tests/test_land3d.c: a land of hills and sea, written as a game writes it
 *
 * The worked example of the engine's land pieces, and the source of the
 * cookbook's snippets for them (docs/guide/cookbook-projected.md: "A land of
 * hills and sea", "Drawing the land", "Props on the land", "A map of the
 * whole world"):
 *   physics/heightmap.h   the land from a seed: heights, sea, landing pads
 *   physics/scatter.h     trees planted on it, and hitting them
 *   render3d/landdraw.h   the land drawn tile by tile through a 3D view
 *   render3d/fog3d.h      far tiles fading out
 *   ui/minimap.h          the whole wrapping world in a corner of the HUD
 * No example game in this repository flies over a land, so the pieces are
 * put together here as one small game would, and checked with no window:
 * the renderer's COLLECTING mode (render/renderer.h) gathers the vertices
 * into an array the test owns.
 * tests/test_world3d.c checks something else: that the same pieces give
 * the numbers of reference copies of the original code to the last bit.
 *
 * The names start with hills_ (Hills, HILLS_): this test is built with every
 * game, and test_common.h brings in that game's headers, whose names (a
 * Land, a Tree...) must not clash with ours.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "physics/heightmap.h"
#include "physics/scatter.h"
#include "render/renderer.h"
#include "render3d/fog3d.h"
#include "render3d/landdraw.h"
#include "render3d/painter3d.h"
#include "render3d/view3d.h"
#include "ui/blip.h"
#include "ui/minimap.h"

/* ---- the game's side: what a World would hold and do ---------------------- */

enum {
    HILLS_TREE_MAX    = 4096,   /* room for the trees scatter_plant may plant */
    HILLS_TILES_AHEAD = 24,     /* how far the land is drawn, in tiles */
    HILLS_KIND_TILE   = 1,      /* the Painter3 kind of a land tile (a game has more kinds) */
    HILLS_MAP_CELLS   = 32,     /* the minimap's blocks across */
};
static const float HILLS_TREE_RADIUS = 40.0f, HILLS_TREE_HEIGHT = 160.0f;
static const Color HILLS_PAD = { 1.0f, 0.72f, 0.2f, 1.0f };
static const Color HILLS_SEA_LINE = { 0.2f, 0.5f, 1.0f, 1.0f }, HILLS_SEA_FILL = { 0.0f, 0.05f, 0.12f, 1.0f };
static const Color HILLS_MAP_SEA = { 0.05f, 0.15f, 0.4f, 1.0f }, HILLS_FRAME = { 0.3f, 0.9f, 1.0f, 1.0f };

/* The land part of a game's World. A HeightMap alone is 256 KB, so a Hills
 * (like the World round it) lives in static memory, never on the stack. */
typedef struct Hills {
    HeightMap   map;
    ScatterSpot trees[HILLS_TREE_MAX];   /* where each tree stands: the game's array */
    int         tree_count;
    ScatterGrid grid;                    /* the trees sorted into buckets, for hit tests */
    bool        burnt[HILLS_TREE_MAX];   /* the game's own state of each tree */
} Hills;

static Hills g_hills;

/* A new land and its woods from one seed: the same seed, the same world. */
static void hills_make(Hills *h, Uint64 seed)
{
    HeightMapShape shape = heightmap_shape_default();   /* a green, rolling world... */
    shape.size = 128;                                   /* ...made smaller, */
    shape.sea_share = 0.2f;                             /* with more sea */
    shape.outposts = 4;                                 /* and fewer landing pads */
    heightmap_generate(&h->map, seed, &shape);

    ScatterRules rules = scatter_rules_default();       /* woods, made thinner */
    rules.density = 0.4f;
    h->tree_count = scatter_plant(h->trees, HILLS_TREE_MAX, &h->map, seed, &rules);
    scatter_grid_build(&h->grid, h->trees, h->tree_count, &h->map, 4, HILLS_TREE_RADIUS);
    SDL_memset(h->burnt, 0, sizeof h->burnt);
}

/* What a tree is for a hit test: none once burnt, else an upright cylinder. */
static bool hills_tree_solid(const void *ctx, int n, float *radius, float *top)
{
    const Hills *h = ctx;
    if (h->burnt[n]) return false;
    *radius = HILLS_TREE_RADIUS;
    *top = h->trees[n].pos.y + HILLS_TREE_HEIGHT;
    return true;
}

/* True when a craft at 'p' has hit the ground or a standing tree. */
static bool hills_crashed(const Hills *h, Vec3 p)
{
    if (p.y <= heightmap_height_at(&h->map, p.x, p.z)) return true;
    return scatter_grid_hit(&h->grid, h->trees, p, hills_tree_solid, h) >= 0;
}

/* What the tile look reads: handed to landdraw_tile as its 'ctx'. */
typedef struct HillsLook {
    const HeightMap *map;
    float            time;   /* seconds: the sea's lines shimmer with it */
} HillsLook;

/* The look of one land tile (a LandTileStyle): pads gold, the sea blue and
 * shimmering, hills green lit by their slope, all faded by the fog. */
static bool hills_tile_look(const void *ctx, const LandTile *t, LandTileLook *look)
{
    const HillsLook *c = ctx;
    const HeightMap *m = c->map;
    const float lit = fog3_linear_reach(t->depth, landdraw_reach(HILLS_TILES_AHEAD, m->tile), 0.55f, 1.0f);
    if (lit <= 0.0f) return false;   /* lost in the fog: not drawn */
    *look = landdraw_tile_look_default();
    const float slope = landdraw_slope_light(t, m->tile, vec3(-0.45f, 0.8f, 0.4f));
    if (heightmap_pad_at(m, t->i, t->j) >= 0) {
        look->line = HILLS_PAD;
    } else if (heightmap_tile_is_sea(m, t->i, t->j)) {
        const float wave = 0.55f + 0.45f * SDL_sinf(c->time * 1.3f + (float)t->i * 0.7f + (float)t->j * 0.45f);
        look->line = color_scale(HILLS_SEA_LINE, wave);
        look->fill = HILLS_SEA_FILL;
    } else {
        look->line = color_scale(look->line, 0.4f + 0.6f * slope);
    }
    look->fill = color_scale(look->fill, lit);
    look->fill.a = 1.0f;   /* the fog dims the colour, never the cover */
    look->line = color_scale(look->line, lit);
    return true;
}

/* One frame of the land: queue the tiles, sort far to near, draw each. */
static void hills_draw(Renderer *r, Painter3 *p, const Hills *h, const View3 *v, float time)
{
    painter3_clear(p);
    landdraw_queue(p, &h->map, v, HILLS_TILES_AHEAD, HILLS_KIND_TILE);
    /* ...the game's craft, trees and shots are added here too, each by its depth... */
    painter3_sort(p);
    const HillsLook look = { .map = &h->map, .time = time };
    for (int k = 0; k < p->count; k++) {
        const Painter3Item *item = &p->items[k];
        if (item->kind == HILLS_KIND_TILE) landdraw_tile(r, &h->map, v, item->index, hills_tile_look, &look);
    }
}

/* The minimap's question: is block (x, y) sea? (Land is left dark.) */
static bool hills_map_cell(const void *ctx, int x, int y, Color *color)
{
    const HeightMap *m = ctx;
    const int step = m->size / HILLS_MAP_CELLS;   /* corners per block */
    if (!heightmap_tile_is_sea(m, x * step, y * step)) return false;
    *color = HILLS_MAP_SEA;
    return true;
}

/* The whole world in the HUD's top right corner: sea, pads, the craft. */
static void hills_minimap(Renderer *r, const Hills *h, Vec3 craft, float right, float top)
{
    const Minimap map = minimap_place(right, top, 200.0f, h->map.size, heightmap_world_size(&h->map));
    minimap_back(&map, r, (Color){ 0.0f, 0.0f, 0.0f, 0.9f });
    minimap_cells(&map, r, HILLS_MAP_CELLS, hills_map_cell, &h->map);
    for (int p = 0; p < h->map.pad_count; p++) {
        renderer_rect(r, minimap_corner(&map, h->map.pads_i[p], h->map.pads_j[p]), 5.0f, 5.0f, HILLS_PAD);
    }
    const HudBlip me = { .pos = craft, .color = HILLS_FRAME, .size = 6.0f };
    minimap_blips(&map, r, &me, 1);
    minimap_frame(&map, r, 1.5f, HILLS_FRAME);
}

/* ---- the checks ------------------------------------------------------------- */

enum { HILLS_BATCH = 1 << 17 };
static Renderer g_r;                   /* static: a Renderer is big */
static Vertex   g_batch[HILLS_BATCH];  /* the test owns it; the renderer borrows it */
static Painter3 g_painter;
static Hills    g_other;               /* a second land, to compare with */

static Uint32 collected(void)
{
    Uint32 n = 0;
    (void)renderer_collected(&g_r, &n);
    return n;
}

static void test_land(void)
{
    hills_make(&g_hills, 7u);
    hills_make(&g_other, 7u);
    CHECK(same_bytes(&g_hills.map, &g_other.map, sizeof g_hills.map));   /* one seed, one world */
    CHECK(g_hills.tree_count == g_other.tree_count && g_hills.tree_count > 100);
    const HeightMap *m = &g_hills.map;
    CHECK(m->size == 128 && m->pad_count >= 2 && m->pad_count <= 5);
    int sea = 0;
    for (int j = 0; j < m->size; j++) {
        for (int i = 0; i < m->size; i++) sea += heightmap_tile_is_sea(m, i, j);
    }
    CHECK(sea > 0 && sea < m->size * m->size);
    int wet = 0;
    for (int n = 0; n < g_hills.tree_count; n++) {
        wet += heightmap_tile_is_sea(m, g_hills.trees[n].i, g_hills.trees[n].j) || heightmap_pad_at(m, g_hills.trees[n].i, g_hills.trees[n].j) >= 0;
    }
    CHECK(wet == 0);   /* no tree in the sea or on a pad */
    hills_make(&g_other, 8u);
    CHECK(!same_bytes(&g_hills.map, &g_other.map, sizeof g_hills.map));
}

static void test_crash(void)
{
    hills_make(&g_hills, 7u);
    const ScatterSpot tree = g_hills.trees[0];
    const Vec3 in_tree = vec3(tree.pos.x, tree.pos.y + HILLS_TREE_HEIGHT * 0.5f, tree.pos.z);
    CHECK(hills_crashed(&g_hills, in_tree));
    CHECK(scatter_grid_hit(&g_hills.grid, g_hills.trees, in_tree, hills_tree_solid, &g_hills) == 0);
    g_hills.burnt[0] = true;   /* a burnt tree no longer counts */
    CHECK(scatter_grid_hit(&g_hills.grid, g_hills.trees, in_tree, hills_tree_solid, &g_hills) != 0);
    const float x = 1000.0f, z = 2000.0f, ground = heightmap_height_at(&g_hills.map, x, z);
    CHECK(hills_crashed(&g_hills, vec3(x, ground - 1.0f, z)));
    CHECK(!hills_crashed(&g_hills, vec3(x, g_hills.map.height_max + HILLS_TREE_HEIGHT + 10.0f, z)));
}

static View3 hills_view(Vec3 eye, float yaw)
{
    View3 v;
    view3_init(&v, eye, yaw, 0.5f, 1.1f, vec2(1920.0f, 1080.0f), vec2(960.0f, 450.0f), 50.0f);
    return v;
}

static void test_draw(void)
{
    hills_make(&g_hills, 7u);
    const HeightMap *m = &g_hills.map;
    const float world = heightmap_world_size(m);
    const float home_x = (float)m->pads_i[0] * m->tile, home_z = (float)m->pads_j[0] * m->tile;
    const Vec3 eye = vec3(home_x, m->height_max * 1.2f, home_z);
    renderer_begin_collect(&g_r, g_batch, HILLS_BATCH);
    const View3 v = hills_view(eye, 0.6f);
    hills_draw(&g_r, &g_painter, &g_hills, &v, 0.0f);
    const Uint32 here = collected();
    CHECK(here > 1000 && g_painter.count > 200 && g_painter.dropped == 0);
    /* The land wraps: one world width east, the same picture. */
    renderer_begin_collect(&g_r, g_batch, HILLS_BATCH);
    const View3 moved = hills_view(vec3(eye.x + world, eye.y, eye.z), 0.6f);
    hills_draw(&g_r, &g_painter, &g_hills, &moved, 0.0f);
    const Uint32 there = collected();
    CHECK(there + here / 100 >= here && there <= here + here / 100);   /* the same, give or take a tile at the edge */
}

static void test_minimap(void)
{
    hills_make(&g_hills, 7u);
    renderer_begin_collect(&g_r, g_batch, HILLS_BATCH);
    hills_minimap(&g_r, &g_hills, vec3(100.0f, 500.0f, 200.0f), 1900.0f, 20.0f);
    const Uint32 first = collected();
    CHECK(first > 0);
    renderer_begin_collect(&g_r, g_batch, HILLS_BATCH);
    hills_minimap(&g_r, &g_hills, vec3(100.0f, 500.0f, 200.0f), 700.0f, 300.0f);
    CHECK(collected() == first);   /* the same map, somewhere else on the screen */
}

int main(void)
{
    printf("test_land3d\n");
    test_land();
    test_crash();
    test_draw();
    test_minimap();
    return test_finish();
}
