/* =============================================================================
 * render3d/landdraw.h: drawing a height map through a 3D view
 *
 * The land (physics/heightmap.h) is drawn TILE BY TILE, mixed with
 * everything else in the scene in one far-to-near list (painter3d.h):
 * landdraw_queue adds the tiles the camera can see, and when the sorted
 * list reaches one, landdraw_tile draws it.
 *
 * Which tiles: a square of 'tiles_ahead' tiles each way round the camera
 * (it can face any way), less those whose ball is off the screen or past
 * the REACH (tiles_ahead x tile: how far the land is drawn; a fog,
 * render3d/fog3d.h, should be 0 there). The land wraps, so that square can
 * sit anywhere: heights are read with wrapped indices, but each tile is
 * placed at its UNWRAPPED place near the camera, the copy the camera sees.
 * The tile's (i, j) go into the item's index, packed (landdraw_pack).
 *
 * How a tile looks stays the game's: landdraw_tile projects its corners
 * and hands the tile (its heights, its corners on the screen, its depth) to
 * the game's LandTileStyle callback, which fills a LandTileLook (flat fill
 * or a picture, an outline) or says "not this one". Lighting by the slope
 * (landdraw_slope_light) is here for the callback to use.
 *
 * Two helpers for things laid ON the ground, each corner at the land's
 * height there: landdraw_ground_quad (a craft's shadow) and
 * landdraw_ground_marker (where shots would land: a square and a cross).
 *
 * Everything here only READS the height map. tests/test_world3d.c checks
 * the items queued and the vertices drawn, bit for bit, against a
 * reference copy of the drawing code these were made from.
 *
 * Used by tests/test_land3d.c (a small game's land, put together as a game
 * would). Pure functions of their arguments (no state kept between calls);
 * the look is the game's, through a callback with the game's own context
 * pointer.
 *
 * Example (from tests/test_land3d.c):
 *     // while queueing the scene into the painter:
 *     landdraw_queue(p, &h->map, v, HILLS_TILES_AHEAD, HILLS_KIND_TILE);
 *     // when the sorted list reaches an item of that kind:
 *     const HillsLook look = { .map = &h->map, .time = time };
 *     if (item->kind == HILLS_KIND_TILE) landdraw_tile(r, &h->map, v, item->index, hills_tile_look, &look);
 *     // hills_tile_look(ctx, t, look) fills *look, or returns false to leave it out
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/heightmap.h"
#include "render/renderer.h"
#include "render/texture.h"
#include "render3d/painter3d.h"
#include "render3d/view3d.h"

/* How far the land is drawn: tiles_ahead x tile. */
float landdraw_reach(int tiles_ahead, float tile);

/* A tile's unwrapped (i, j) packed into a Painter3 index as two 16-bit
 * halves, and back (negative numbers survive the trip). */
Uint32 landdraw_pack(int i, int j);
void landdraw_unpack(Uint32 index, int *i, int *j);

/* Adds every tile the view can see to 'p' as items of 'kind'; returns how
 * many were added (fewer than seen if the painter fills up: those are
 * counted in p->dropped). 'm' and 'v' are only read. */
int landdraw_queue(Painter3 *p, const HeightMap *m, const View3 *v, int tiles_ahead, Uint16 kind);

/* One tile, projected. Corners: a (i, j), b (i+1, j), c (i, j+1),
 * d (i+1, j+1); i and j unwrapped (wrap them to look things up). */
typedef struct LandTile {
    int   i, j;
    float h00, h10, h01, h11;   /* the corners' heights: h10 is corner (i+1, j) */
    Vec2  a, b, c, d;           /* the corners on the screen */
    float depth;                /* corner a's depth along the view (for the fog) */
} LandTile;

/* Projects the tile a queued item names into '*t' (the caller's). False if
 * a corner is nearer than the near plane (the tile is not drawn); '*t' then
 * still has its i, j and heights (what landdraw_slope_light reads), and its
 * corners and depth are 0: it is not to be drawn. Either way every field of
 * '*t' is written. */
bool landdraw_project(const HeightMap *m, const View3 *v, Uint32 index, LandTile *t);

/* How brightly a light from direction 'light' (length 1, towards the
 * light) falls on the tile, from its slope: 0 (facing away) .. 1. */
float landdraw_slope_light(const LandTile *t, float tile, Vec3 light);

/* How to draw a tile: filled with 'fill', or with 'texture' between the
 * corners' texture coordinates uv[4] (for a, b, c, d) times 'tint'; then,
 * if 'outline', its four edges in 'line', 'line_width' wide.
 * landdraw_tile_look_default gives one to start from, for the game's
 * LandTileStyle callback to change. */
typedef struct LandTileLook {
    Color          fill;
    const Texture *texture;   /* NULL: a flat fill */
    Vec2           uv[4];
    Color          tint;
    bool           outline;
    Color          line;
    float          line_width;
} LandTileLook;

/* A look to start a LandTileStyle from, returned by value: a dark green
 * fill (0.03, 0.10, 0.05) under a green outline (0.3, 0.9, 0.5) 2.5 wide,
 * no texture, and for a texture the whole picture on the tile (uv a
 * (0, 0), b (1, 0), c (0, 1), d (1, 1)) at a white tint. The callback
 * changes what its tile needs:
 *     *look = landdraw_tile_look_default();
 *     look->line = color_scale(look->line, landdraw_slope_light(t, tile, light));
 *     return true; */
LandTileLook landdraw_tile_look_default(void);

/* The game's look for tile 't': fills '*look' and returns true, or false to
 * leave the tile out (lost in the fog). 'ctx' is the game's, handed back. */
typedef bool (*LandTileStyle)(const void *ctx, const LandTile *t, LandTileLook *look);

/* Draws a projected tile with a look: two triangles (a b d, a d c), then
 * the outline (a b, b d, d c, c a). */
void landdraw_tile_look(Renderer *r, const LandTile *t, const LandTileLook *look);

/* Draws the tile a queued item names, in the look 'style' gives it: it
 * projects the tile (nothing if that fails), asks 'style' with 'ctx' (the
 * game's pointer, handed back as it is) to fill a look that starts as an
 * opaque black fill with everything else zero, and draws it. */
void landdraw_tile(Renderer *r, const HeightMap *m, const View3 *v, Uint32 index, LandTileStyle style, const void *ctx);

/* The ground point under (x, z), 'lift' units above the land, on the
 * screen, into '*screen' (the caller's). False if it is nearer than the
 * near plane: then '*screen' is not set. */
bool landdraw_ground_point(const HeightMap *m, const View3 *v, float x, float z, float lift, Vec2 *screen);

/* A four-cornered shape laid on the ground (a shadow): corners (xz[k].x,
 * xz[k].y) as world x and z, each at the land's height plus 'lift'. Two
 * triangles (0 1 2, 0 2 3) in 'fill', then a neon rim 'rim_width' wide in
 * 'rim'. Nothing is drawn unless every corner projects. */
void landdraw_ground_quad(Renderer *r, const HeightMap *m, const View3 *v, const Vec2 xz[4], float lift, Color fill, float rim_width, Color rim);

/* A ground marker round 'at' (x and z; its y is not used): a square
 * 'half' each way and a cross of arms 'arm' each way, hugging the land
 * 'lift' above it, in neon lines 'width' wide. The square is drawn only if
 * all its corners project, each arm if both its ends do. */
void landdraw_ground_marker(Renderer *r, const HeightMap *m, const View3 *v, Vec3 at, float half, float arm, float lift, float width, Color c);
