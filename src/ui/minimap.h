/* =============================================================================
 * ui/minimap.h: a map of a whole world that wraps, in a corner of the HUD
 *
 * A square on the screen showing the whole world at a glance, north up.
 * The world's x runs right and its z (north) up the map, so the map's y
 * grows the other way from the screen's: a row further north is drawn
 * higher.
 *
 * The parts, each optional, drawn in the order the game calls them:
 *   minimap_back    a filled square behind it all
 *   minimap_cells   a grid of 'cells' x 'cells' blocks; the game's query
 *                   says what is at block (x, y) and in what colour, or
 *                   nothing (a blight, the explored part, the sea)
 *   minimap_blips   things by their world place (ui/blip.h)
 *   minimap_frame   a neon frame round it
 * and two placings for a game's own marks: minimap_world (a world point:
 * a craft, an enemy) and minimap_corner (a corner of the world's grid: a
 * landing pad).
 *
 * A Minimap is a small value (where the square is and what world it
 * shows), made each frame with minimap_place; nothing is kept between
 * frames. The same world always gives the same vertices.
 *
 * No game in this repository calls it yet: tests/test_land3d.c is the
 * worked example (the cookbook's recipe), and tests/test_world3d.c checks
 * its vertices against a reference copy. The pattern: pure drawing
 * functions of a small value the game makes each frame; no style struct,
 * the colours and widths are arguments.
 *
 * Example (from tests/test_land3d.c):
 *     const Minimap map = minimap_place(right, top, 200.0f, h->map.size, heightmap_world_size(&h->map));
 *     minimap_back(&map, r, (Color){ 0.0f, 0.0f, 0.0f, 0.9f });
 *     minimap_cells(&map, r, HILLS_MAP_CELLS, hills_map_cell, &h->map);   // hills_map_cell: a MinimapCell
 *     for (int p = 0; p < h->map.pad_count; p++) {
 *         renderer_rect(r, minimap_corner(&map, h->map.pads_i[p], h->map.pads_j[p]), 5.0f, 5.0f, HILLS_PAD);
 *     }
 *     const HudBlip me = { .pos = craft, .color = HILLS_FRAME, .size = 6.0f };
 *     minimap_blips(&map, r, &me, 1);
 *     minimap_frame(&map, r, 1.5f, HILLS_FRAME);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "render/renderer.h"
#include "ui/blip.h"

/* Where the map is on the screen and what world it shows, made by
 * minimap_place and read by the other calls. A small value: keep it on the
 * stack for the frame. */
typedef struct Minimap {
    float left, top, size;   /* the square on the screen: its top left corner and its side */
    float right;             /* its right edge, as given (left + size can differ from it in the last bit) */
    int   corners;           /* the world's grid, corners across (a height map's size) */
    float world;             /* the world's width in world units (corners x tile) */
} Minimap;

/* A map 'size' across with its top RIGHT corner at (right, top), of a
 * world 'world' units across on a grid of 'corners'. Returned by value;
 * nothing is drawn. 'corners' below 1 counts as 1, and a 'world' of 0 or
 * less (or NaN) as 1, so no later call divides by zero. */
Minimap minimap_place(float right, float top, float size, int corners, float world);

/* A filled square behind the map. */
void minimap_back(const Minimap *m, Renderer *r, Color back);

/* What is at block (x, y) of the map's grid (0, 0 the south-west block;
 * y grows north): true and its colour, or false for nothing. */
typedef bool (*MinimapCell)(const void *ctx, int x, int y, Color *color);

/* Asks 'query' (not NULL) about each of the cells x cells blocks and draws a
 * square for each it answers. 'ctx' is the game's, handed back to the query
 * (const: the query only reads it). Nothing for cells <= 0. */
void minimap_cells(const Minimap *m, Renderer *r, int cells, MinimapCell query, const void *ctx);

/* Where the world point (x, z) is on the map: its share of the world
 * across (physics/wrap.h's wrap_share), so x and z should be inside the
 * world (0 .. world). */
Vec2 minimap_world(const Minimap *m, float x, float z);

/* Where corner (i, j) of the world's grid is on the map (0, 0 the south-west
 * corner; 'corners' of them across). */
Vec2 minimap_corner(const Minimap *m, int i, int j);

/* A square for each of 'count' blips at its world place (x and z; y is not
 * used). 'blips' is only read during the call. */
void minimap_blips(const Minimap *m, Renderer *r, const HudBlip *blips, int count);

/* A neon frame round the map, 'width' wide. */
void minimap_frame(const Minimap *m, Renderer *r, float width, Color color);
