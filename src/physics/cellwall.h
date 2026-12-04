/* =============================================================================
 * physics/cellwall.h: walls made of small cells that are chipped, blown and
 * grown back
 *
 * Cover in a shooter (the bunkers between the player and the invaders), a
 * brick wall, an ice shelf: a WALL is a grid of small cells (rows x cols),
 * every cell has hit points, and what hits the wall takes cells away one
 * by one, so it gets notches and holes. A CellWall holds up to
 * CELLWALL_MAX_WALLS such walls standing side by side on the same rows.
 *
 *   cellwall_begin / _add    the walls, from rows of text ('#' = a cell)
 *   cellwall_hit_box         a shot: damages ONE cell (the nearest the side
 *                            it comes from) and says which
 *   cellwall_erase_box       something passing through: every cell it touches
 *   cellwall_erase_circle    a blast: every cell whose centre is in reach
 *   cellwall_top_at          the top edge of the wall over x (a laser stops there)
 *   cellwall_covers_x        is there a living cell right over x (shade, cover)
 *   cellwall_update          hit flashes fade; cells grow back if regen_time > 0
 *   cellwall_shift           the whole row moved sideways (walls that slide)
 *
 * Two things make it cheap: a box outside the walls' height band is turned
 * away at once, and for the rest the box's edges are turned into a range of
 * columns and rows by dividing by the grid step, so a shot tests a handful
 * of cells instead of all of them. Cells are always visited in the same
 * order (wall by wall, top row first, left to right), so a game's rules
 * that use them stay deterministic.
 *
 * What the walls LOOK like (colours, patterns, cracks), how strong they are
 * and where they stand is the game's: it builds them, then reads the cells
 * (cellwall_cell) to draw them.
 *
 * Ownership: a CellWall is plain data (fixed arrays, no malloc), about 36 KB:
 * embed it in the World, not on the stack. An all-zero CellWall has no walls
 * and every question about it says "nothing there". It sends no events:
 * the cells it breaks are listed in 'broken' for the game to collect.
 *
 * Example (from tests/test_parts.c; no example game uses it yet):
 *     static CellWall cw;                    // about 36 KB: static, not on the stack
 *     static const char *const ARCH[3] = { "####", "####", "#..#" };
 *     cellwall_begin(&cw, 500.0f, 3, vec2(10.0f, 6.0f), 2.0f, 3);
 *     cw.flash_time = 0.25f;
 *     cellwall_add(&cw, 100.0f, ARCH);
 *     CellWallCell *hit = cellwall_hit_box(&cw, shot_pos, vec2(2.0f, 40.0f), 1, true);
 *     if (hit != NULL) shot_alive = false;
 *     cellwall_update(&cw, dt);
 *     for (int i = 0; i < cw.broken_count; i++) particles_debris(&fx, cw.broken[i], SPARK, 4);
 *     cw.broken_count = 0;
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "core/math.h"

/* The fixed sizes of a CellWall's arrays. */
enum {
    CELLWALL_MAX_WALLS = 8,
    CELLWALL_MAX_COLS = 32,
    CELLWALL_MAX_ROWS = 8,
    /* Cells per wall in the array: [row * CELLWALL_MAX_COLS + col]. A wall
     * narrower or lower than the most leaves the rest empty (hp 0). */
    CELLWALL_CELLS = CELLWALL_MAX_COLS * CELLWALL_MAX_ROWS,
    CELLWALL_BROKEN_MAX = 192,   /* cells broken between two looks that are remembered (more are just gone) */
};

/* One cell of a wall. Read it (cellwall_cell) to draw it. */
typedef struct CellWallCell {
    Vec2  pos;     /* its centre */
    int   hp;      /* 0 = gone */
    float flash;   /* > 0: just hit (seconds left), for drawing it bright */
} CellWallCell;

/* Up to CELLWALL_MAX_WALLS walls on the same rows, all inside the struct.
 * cellwall_begin sets the layout; the game may set flash_time and
 * regen_time after it, and empties 'broken' itself. */
typedef struct CellWall {
    /* A 2D array per wall: cells[wall][row * CELLWALL_MAX_COLS + col]. In
     * memory it is one block of CELLWALL_MAX_WALLS * CELLWALL_CELLS structs. */
    CellWallCell cells[CELLWALL_MAX_WALLS][CELLWALL_CELLS];
    /* Which cells belong to a wall's shape at all, so a wall that grows back
     * only grows what was there. */
    bool  solid[CELLWALL_MAX_WALLS][CELLWALL_CELLS];
    int   wall_count;                    /* walls in use (0 = none)            */
    int   rows;                          /* rows of every wall                 */
    int   cols[CELLWALL_MAX_WALLS];      /* each wall's width in cells         */
    float origin_x[CELLWALL_MAX_WALLS];  /* centre x of each wall's column 0   */
    float origin_y;                      /* centre y of row 0                  */
    Vec2  cell;                          /* one cell's size                    */
    float gap;                           /* the space between two cells        */
    float step_x, step_y;                /* centre to centre: cell + gap       */
    float top, bottom;                   /* the band the walls stand in        */
    int   max_hp;                        /* hit points of a fresh cell         */
    float flash_time;                    /* seconds a hit cell flashes         */
    float regen_time;                    /* seconds between regrown cells, per wall (0 = never) */
    float regen_clock[CELLWALL_MAX_WALLS];   /* seconds since each wall last grew a cell */
    unsigned regen_count;                /* cells regrown so far (spreads the picks) */
    /* Cells broken since the game last looked: it turns them into debris
     * (or anything else) and sets broken_count back to 0. */
    Vec2  broken[CELLWALL_BROKEN_MAX];
    int   broken_count;
} CellWall;

/* Empties '*cw' (no walls) and sets up the rows: 'rows' rows (kept between
 * 1 and CELLWALL_MAX_ROWS) of cells of size 'cell' with 'gap' between them,
 * centred on height 'y', each fresh cell with 'max_hp' hit points (raised
 * to 1 if less: a cell with 0 would be gone from the start). flash_time and
 * regen_time start at 0: set them after, if wanted. */
void cellwall_begin(CellWall *cw, float y, int rows, Vec2 cell, float gap, int max_hp);

/* Adds a wall centred on 'centre_x', its shape 'rows' strings (as many as
 * cellwall_begin was given: the array's length cannot be checked), top row
 * first: '#' is a cell, anything else none. The wall's width is the first
 * string's length; a shorter row has no cells past its end (it is never
 * read past its terminating '\0'), a longer one's extra characters are not
 * used, and a NULL row is a row of no cells. The strings are only read.
 * Returns its index, or -1 if there is no room, or 'shape' or its first
 * row is NULL, empty or too wide. */
int cellwall_add(CellWall *cw, float centre_x, const char *const *shape);

/* Cell (row, col) of wall 'w'. A pointer INTO the array, valid as long as
 * the CellWall; NULL when 'w' is not a wall (0 .. wall_count - 1) or
 * (row, col) is outside that wall's grid (rows x cols[w]). */
static inline CellWallCell *cellwall_cell(CellWall *cw, int w, int row, int col)
{
    if (w < 0 || w >= cw->wall_count || row < 0 || row >= cw->rows || col < 0 || col >= cw->cols[w]) return NULL;
    return &cw->cells[w][row * CELLWALL_MAX_COLS + col];
}

/* Is cell (row, col) of wall w there and alive? Not a wall, or outside
 * the grid: no. */
bool cellwall_alive_at(const CellWall *cw, int w, int row, int col);

/* If a box (centre + full size) touches a living cell, damages one of them
 * by 'damage' and returns it (a pointer INTO the array); otherwise NULL.
 * 'from_below': the thing moves UP, so the lowest cell it touches is the one
 * it reached first; otherwise the highest. damage 0 = only a test. A cell
 * brought to 0 is noted in 'broken'. */
CellWallCell *cellwall_hit_box(CellWall *cw, Vec2 center, Vec2 size, int damage, bool from_below);

/* Removes every living cell the box (centre + full size) touches, noting
 * each in 'broken'. Returns how many. */
int cellwall_erase_box(CellWall *cw, Vec2 center, Vec2 size);

/* Removes every living cell whose centre is within 'radius' of 'center'
 * (0 or less: none), noting each in 'broken'. Returns how many. */
int cellwall_erase_circle(CellWall *cw, Vec2 center, float radius);

/* The top edge of the highest living cell within 'half' of x (its centre
 * at most half + half a cell away), or 'none' if there is none. */
float cellwall_top_at(const CellWall *cw, float x, float half, float none);

/* True if a living cell's column (with the gaps either side) is over x:
 * cellwall_top_at with 'gap' as the half-width. */
bool cellwall_covers_x(const CellWall *cw, float x);

/* Living cells in all walls. */
int cellwall_alive_count(const CellWall *cw);

/* Fades the hit flashes and, if regen_time > 0, grows one lost cell of each
 * wall back every regen_time seconds: only a cell of the shape that touches
 * a living one (walls grow from what is left). */
void cellwall_update(CellWall *cw, float dt);

/* Moves every wall and cell 'dx' sideways. Add only the change since the
 * last move, so the places never drift from rounding. */
void cellwall_shift(CellWall *cw, float dx);
