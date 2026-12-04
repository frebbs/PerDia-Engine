/* =============================================================================
 * physics/tilemap.h: rooms made of square cells, seen from above
 *
 * For top-down games. A Tilemap is a grid of cells, each either SOLID (a
 * wall) or open floor. Things move over the floor and are stopped by the
 * walls; a thing that walks into a wall at a slant SLIDES along it instead
 * of sticking, because each move is tried one axis at a time.
 *
 * A room is written as text, one string per row, so a level can be read
 * (and edited) at a glance:
 *
 *     "########"
 *     "#..##..#"      '#' is a wall; anything else is floor (a game may use
 *     "#......#"      other letters for its own marks: 'P' where the player
 *     "########"      starts, say: tilemap_find finds them)
 *
 * Everything here is a pure function of its arguments: no globals, no
 * tuning file, no randomness. Outside the map counts as solid, so nothing
 * ever leaves it.
 *
 * Memory: one fixed array inside the struct. Embed a Tilemap in the game's
 * World; nothing to allocate or free. The row strings given to
 * tilemap_from_text are only read while it runs (the characters are
 * copied in), and no function keeps a pointer it was given. Out-parameters
 * ('*col', '*out') are written only when the function returns true.
 *
 * Example (from rooms/game/world.c and world_draw.c):
 *     tilemap_from_text(&w->room, LAYOUTS[world_room_layout(wave)], ROOM_ROWS, tune.room_cell,
 *                       vec2(0.0f, (float)GAME_HEIGHT - (float)ROOM_ROWS * tune.room_cell));
 *     if (!tilemap_find(&w->room, 'P', &p->pos)) p->pos = vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f);
 *     // each tick: the walls stop him, he slides along them
 *     p->pos = tilemap_move(&w->room, p->pos, player_half(w), vec2_scale(push, speed * dt));
 *     // drawing, only what the camera sees:
 *     tilemap_draw_view(&w->room, r, WALL_LINE, WALL_FILL, tune.vector_line_width * 0.8f, view_min, view_max);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"
#include "render/renderer.h"

/* The biggest map: 128 x 72 cells. At 60 units a cell that is 7680 x 4320:
 * four screens each way (a game scrolls over it with a camera,
 * render/camera.h). A map may be any size up to that. */
enum { TILEMAP_COLS_MAX = 128, TILEMAP_ROWS_MAX = 72 };

/* The grid. Plain data (about 9 KB: sizeof(char) is 1, so 'cells' is
 * 128 x 72 bytes), filled by tilemap_from_text, tilemap_blank or
 * physics/mapgen.h; only the cols x rows corner of 'cells' is used. */
typedef struct Tilemap {
    int   cols, rows;      /* cells across and down */
    float cell;            /* the side of one cell, units */
    Vec2  origin;          /* where the top-left corner of cell (0, 0) is on the screen */
    char  cells[TILEMAP_ROWS_MAX][TILEMAP_COLS_MAX];   /* cells[row][col]: the character the text had there */
} Tilemap;

/* Builds the map from 'row_count' strings (all the same length), copying
 * their characters: 'rows' is an array of row_count pointers to strings,
 * only read. Returns false, with an empty map (0 x 0, but 'cell' and
 * 'origin' set), if there are no rows, too many rows or columns, an empty
 * first row or rows that differ in length. A 'cell' of 0 or less is taken
 * as 1 (every question about the map divides by it). */
bool tilemap_from_text(Tilemap *m, const char *const *rows, int row_count, float cell, Vec2 origin);

/* A map of 'cols' x 'rows' cells, every one holding 'fill' ('#': solid rock
 * to carve rooms out of; '.': an open field). Sizes are kept between 1 and
 * the maximum; a 'cell' of 0 or less is taken as 1. */
void tilemap_blank(Tilemap *m, int cols, int rows, float cell, Vec2 origin, char fill);

/* The character in cell (col, row); '#' outside the map. */
char tilemap_get(const Tilemap *m, int col, int row);

/* Changes cell (col, row): how a game alters its world (a door opened, a
 * wall dug through, a chest taken). Nothing happens outside the map. */
void tilemap_set(Tilemap *m, int col, int row, char what);

/* Which cell point 'p' is in, into '*col' and '*row' (the caller's ints).
 * False (and nothing written) if it is outside the map. */
bool tilemap_cell_at(const Tilemap *m, Vec2 p, int *col, int *row);

/* True if the cell under point 'p' is a wall (or 'p' is outside the map). */
bool tilemap_solid_at(const Tilemap *m, Vec2 p);

/* True if a square of half-size 'half' centred on 'center' overlaps a wall
 * cell (or leaves the map); only touching a wall's edge does not count. */
bool tilemap_box_blocked(const Tilemap *m, Vec2 center, float half);

/* Moves a square thing of half-size 'half' from 'pos' by 'delta' and returns
 * where it ends up: each axis is tried on its own, so a wall stops the move
 * across it and leaves the move along it (a blocked axis is retried at half
 * the length, up to five times, so it ends close to the wall). Keep one
 * move shorter than a cell (speed x dt < cell), or it could step over a wall. */
Vec2 tilemap_move(const Tilemap *m, Vec2 pos, float half, Vec2 delta);

/* True if the straight path a-b crosses a wall (a shot's path of one tick,
 * or "can this see that"). Points along it are tested a quarter of a cell
 * apart, so the cost grows with the path's length. */
bool tilemap_path_blocked(const Tilemap *m, Vec2 a, Vec2 b);

/* The same for a square of half-size 'half' going from a to b: true if it
 * would touch a wall anywhere on the way ("can this body walk straight
 * there"), where tilemap_path_blocked asks only about its middle and lets
 * a body try a line that grazes a wall's corner. The square is tested at
 * points a quarter of a cell (or its own half-size, if smaller) apart; only
 * touching a wall's edge does not count, as in tilemap_box_blocked. */
bool tilemap_box_path_blocked(const Tilemap *m, Vec2 a, Vec2 b, float half);

/* The middle of cell (col, row), on the screen. */
Vec2 tilemap_cell_center(const Tilemap *m, int col, int row);

/* Finds the first cell holding character 'mark', row by row; true and its
 * middle in '*out' (the caller's Vec2) if there is one, else false and
 * '*out' untouched. */
bool tilemap_find(const Tilemap *m, char mark, Vec2 *out);

/* Draws the walls as vectors: each wall cell filled, with a neon line on
 * every side that faces floor. (A game with wall art draws its own sprites
 * over the same cells.) */
void tilemap_draw(const Tilemap *m, Renderer *r, Color line, Color fill, float line_width);

/* The same, but only the cells between world points 'view_min' and
 * 'view_max' (a camera's view: camera_view): a big map costs no more to draw
 * than what is on screen. */
void tilemap_draw_view(const Tilemap *m, Renderer *r, Color line, Color fill, float line_width, Vec2 view_min, Vec2 view_max);
