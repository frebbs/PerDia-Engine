/* =============================================================================
 * ui/tilemap_minimap.h: a map of a Tilemap in a corner of the HUD, for 2D games
 *
 * A top-down game's map (physics/tilemap.h) drawn small in a rectangle of
 * the screen: its walls, the places explored so far, a room picked out,
 * the camera's view, the things in it (blips) and the player as an arrow
 * pointing where he faces. Either the WHOLE map, fitted into the
 * rectangle, or a window of it CENTRED on the player at a chosen scale;
 * either way nothing is drawn outside the rectangle (what would stick out
 * is cut off, or left out), so the map never spills over the HUD.
 * (ui/minimap.h is the other map: a square 3D world that wraps, north up,
 * with Vec3 blips.)
 *
 * The parts, each optional, drawn in the order the game calls them:
 *   tilemap_minimap_back    a filled rectangle behind it all
 *   tilemap_minimap_cells   the cells a query of the game's says yes to,
 *                           filled (the explored floor, the room he is in)
 *   tilemap_draw_minimap    the walls
 *   tilemap_minimap_view    a world rectangle as an outline (the camera's view)
 *   tilemap_minimap_blips   things, as squares or diamonds; one marked
 *                           'edge' is held at the rim as an arrow when it
 *                           is off the map
 *   tilemap_minimap_heading the player: an arrowhead along his heading
 *   tilemap_minimap_frame   a neon frame round it
 *
 * THE WALLS are worked out from the Tilemap at each call, nothing kept: a
 * wall cell is drawn when it touches floor (one of its eight neighbours is
 * open), so thick rock is outlined, not filled. A RUN of such cells along a
 * row (or down a column) is one bar through their middles: two passes, the
 * rows then the columns, give every wall once, the corners meeting at a
 * cell's middle; a lone cell with nothing above, below or beside it is a
 * small square. So a wall costs one quad, not one per cell: a whole 128 x 72
 * map stays well inside the renderer's vertex budget. Only the cells inside
 * the rectangle are looked at. A wall one cell thick reads best (a house);
 * rock two cells thick between two rooms is drawn as a band.
 *
 * KNOWN: an optional query says which cells the player has seen. A run
 * stops where that changes, and an unknown wall is drawn in its own colour
 * (a dim one, or alpha 0 to leave it out): the map fills in as he explores.
 * The game keeps the mask (its own array, in its World) and says how to
 * read it.
 *
 * A TilemapMinimap is a small value (where the rectangle is and which part
 * of the world it shows), made each frame by tilemap_minimap_fit or
 * tilemap_minimap_follow; nothing is kept between frames and nothing is
 * allocated. The Tilemap, the blips and the query's context are only read
 * during each call. The pattern: pure drawing functions of a per-frame
 * value, the walls' look in a small style struct, the other parts' colours
 * and widths as arguments.
 *
 * A house map: the walls as runs, the lit room, the heading arrow, markers
 * held at the edge.
 *
 * Example (from labs/game/lab_tilemap_minimap.c):
 *     const TilemapMinimap v = s->centred
 *         ? tilemap_minimap_follow(lo, hi, s->zoom, self)
 *         : tilemap_minimap_fit(&s->map, lo, hi);
 *     tilemap_minimap_back(&v, r, MAP_BACK);
 *     tilemap_minimap_cells(&s->map, r, &v, known_floor, s, MAP_FLOOR);   // known_floor: a TilemapMinimapCell
 *     const TilemapMinimapStyle walls = { .wall = MAP_WALL, .wall_unknown = MAP_WALL_DIM, .width = 2.0f,
 *                                         .known = known_cell, .known_ctx = s };
 *     tilemap_draw_minimap(&s->map, r, &v, &walls);
 *     tilemap_minimap_view(&v, r, view_min, view_max, 1.0f, MAP_VIEW);
 *     tilemap_minimap_blips(&v, r, blips, count);   // a local TilemapBlip array
 *     tilemap_minimap_heading(&v, r, self, s->heading, 16.0f, SELF);
 *     tilemap_minimap_frame(&v, r, 1.5f, MAP_FRAME);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "physics/tilemap.h"
#include "render/renderer.h"

/* Where the map is on the screen and which part of the world it shows.
 * A small value made each frame (tilemap_minimap_fit or _follow) and only
 * read by the other calls: keep it on the stack. World point p is drawn at
 * lo + (p - world_min) x scale; the Tilemap's y grows down, as the
 * screen's does, so nothing is flipped. */
typedef struct TilemapMinimap {
    Vec2  lo, hi;       /* the rectangle on the screen: its top-left and bottom-right; nothing is drawn outside it */
    Vec2  world_min;    /* the world point drawn at 'lo' */
    float scale;        /* screen units per world unit */
} TilemapMinimap;

/* The whole of map 'm' (only read) in the rectangle lo .. hi, as big as it
 * fits. The rectangle is narrowed on one side to the map's shape and
 * centred in the one given, so a frame hugs the map. A map with no cells
 * (or a rectangle of no size) gives scale 1, so nothing divides by zero. */
TilemapMinimap tilemap_minimap_fit(const Tilemap *m, Vec2 lo, Vec2 hi);

/* A window of the world, 'scale' screen units to the world unit, with world
 * point 'centre' (the player) in the middle of the rectangle lo .. hi. The
 * map scrolls under him and is cut off at the rectangle. A scale of 0 or
 * less (or NaN) counts as 1. */
TilemapMinimap tilemap_minimap_follow(Vec2 lo, Vec2 hi, float scale, Vec2 centre);

/* Where world point 'p' is drawn (it may be outside the rectangle). */
Vec2 tilemap_minimap_to_screen(const TilemapMinimap *v, Vec2 p);

/* Holds screen point 'p' inside the rectangle shrunk by 'inset' on every
 * side: false and 'p' itself in '*out' when it is inside already; true and
 * the point where the line from the rectangle's middle to 'p' crosses the
 * shrunk edge when it is not (where a marker off the map waits). '*out' is
 * the caller's Vec2, always written. */
bool tilemap_minimap_clamp(const TilemapMinimap *v, Vec2 p, float inset, Vec2 *out);

/* A filled rectangle behind the map, the whole of lo .. hi. */
void tilemap_minimap_back(const TilemapMinimap *v, Renderer *r, Color back);

/* A question about cell (col, row) of the map: yes or no. 'ctx' is the
 * game's, handed back as given (const: the query only reads it). */
typedef bool (*TilemapMinimapCell)(const void *ctx, int col, int row);

/* Fills, in 'color', every cell of 'm' that 'which' (not NULL) says yes
 * to: one rectangle for each run of them along a row, cut off at the
 * rectangle. Only the cells under the rectangle are asked about. For the
 * floor explored so far, or the room the player is in, lit. */
void tilemap_minimap_cells(const Tilemap *m, Renderer *r, const TilemapMinimap *v, TilemapMinimapCell which,
                           const void *ctx, Color color);

/* How the walls look, filled by the game and only read during the call. */
typedef struct TilemapMinimapStyle {
    Color wall;                /* a known wall (or every wall, with no 'known' query) */
    Color wall_unknown;        /* a wall not known yet: a dim colour, or alpha 0 to leave it out */
    float width;               /* the bars' width, screen units (a lone cell's square is twice it) */
    TilemapMinimapCell known;  /* which cells are known; NULL: all of them */
    const void *known_ctx;     /* handed to 'known' */
} TilemapMinimapStyle;

/* The walls of 'm' (only read) as bars through the runs of wall cells that
 * touch floor (see the top of this file), in style->wall or, for cells
 * the 'known' query says no to, style->wall_unknown; cut off at the
 * rectangle. Returns how many bars and squares it drew (a test reads it). */
int tilemap_draw_minimap(const Tilemap *m, Renderer *r, const TilemapMinimap *v, const TilemapMinimapStyle *style);

/* The outline of world rectangle view_min .. view_max (the camera's view:
 * render/camera.h's camera_view), 'width' wide, cut off at the rectangle. */
void tilemap_minimap_view(const TilemapMinimap *v, Renderer *r, Vec2 view_min, Vec2 view_max, float width, Color color);

/* A blip's shape. */
typedef enum TilemapBlipShape {
    TILEMAP_BLIP_SQUARE,    /* a filled square (a person, a thing); cut off at the rectangle */
    TILEMAP_BLIP_DIAMOND,   /* a diamond outline with a dot in it (a marker); left out unless wholly inside */
} TilemapBlipShape;

/* One thing on the map: a world place, a colour, a size and a shape. A
 * game fills an array of them each frame (a local array) and hands it
 * over; it is only read during the call. (ui/blip.h's HudBlip is the 3D
 * maps' kind, with a Vec3 place.) */
typedef struct TilemapBlip {
    Vec2  pos;      /* where it is in the world */
    Color color;
    float size;     /* the shape's side (a diamond's from tip to tip), screen units */
    int   shape;    /* a TilemapBlipShape */
    bool  edge;     /* true: when it is off the map, an arrowhead at the rim pointing out towards it; false: left out */
} TilemapBlip;

/* Draws 'count' blips at their world places, in the order given (the last
 * on top). */
void tilemap_minimap_blips(const TilemapMinimap *v, Renderer *r, const TilemapBlip *blips, int count);

/* The player: a filled arrowhead 'size' long at world point 'pos', its tip
 * along 'angle' (radians; 0 is +x, and +y is down, as on the screen).
 * Left out when any of it would be outside the rectangle. */
void tilemap_minimap_heading(const TilemapMinimap *v, Renderer *r, Vec2 pos, float angle, float size, Color color);

/* A neon frame round the rectangle, 'width' wide (centred on its edge, so
 * half of it lies outside). */
void tilemap_minimap_frame(const TilemapMinimap *v, Renderer *r, float width, Color color);
