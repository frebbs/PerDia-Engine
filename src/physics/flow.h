/* =============================================================================
 * physics/flow.h: finding the way through a tile map
 *
 * "How does this get to that, round the walls?" A FlowField answers it for
 * EVERY cell of a Tilemap at once: for one target (the hero, a clicked
 * spot, a gate) it holds how many steps each open cell is from it, going
 * only through open cells. A thing anywhere on the map then just steps to
 * whichever neighbouring cell is nearer: no path is stored, and a hundred
 * things can follow the same field. flow_direction steers a point;
 * flow_direction_body a square thing, keeping it off the corners of a maze.
 *
 * It is built by a "breadth-first search": start at the target (0 steps),
 * give its open neighbours 1, their neighbours 2, and so on outwards like a
 * wave, until every reachable cell has its number. Building it looks at each
 * cell once, so it is cheap; build it again when the target changes cell.
 *
 * Memory: one fixed array of numbers (two bytes a cell): a FlowField is
 * 18 KB. Embed it in the World beside the Tilemap it is for, or make it
 * 'static': never a local variable of a function (the stack is small).
 * flow_build also uses one shared static queue of its own, so build fields
 * from one thread at a time (the World's rules run on one). The Tilemap is
 * only read, and no pointer to it is kept: pass the same map to every call.
 *
 * Example (from rooms/game/world.c, enemies that hunt the hero):
 *     int col = 0, row = 0;
 *     if (tilemap_cell_at(&w->room, w->player.pos, &col, &row) && (col != w->hero_col || row != w->hero_row)) {
 *         flow_build(&w->to_hero, &w->room, w->player.pos);   // only when he changes cell
 *         w->hero_col = col;
 *         w->hero_row = row;
 *     }
 *     const float half = tune.enemy_size * 0.5f;   // the crawler is a square, not a point
 *     const Vec2 way = flow_direction_body(&w->to_hero, &w->room, e->pos, half);
 *     e->pos = tilemap_move(&w->room, e->pos, half, vec2_scale(way, speed * dt));
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include "physics/tilemap.h"

/* A cell that cannot be reached from the target (a wall, or walled off). */
enum { FLOW_UNREACHABLE = 0xFFFF };

/* The steps to one target from every cell of a map. Plain data, owned by
 * whoever embeds it; flow_build fills all of it. */
typedef struct FlowField {
    unsigned short steps[TILEMAP_ROWS_MAX][TILEMAP_COLS_MAX];   /* steps[row][col]: cells to walk from there to the target ('unsigned short': 0..65535 in two bytes) */
    int  target_col, target_row;   /* the target's cell (step 0) */
    bool valid;                    /* false until built, or if the target was outside the map or not on open floor */
} FlowField;

/* Checked when this is compiled: if the map's biggest size is ever raised,
 * the build stops here until the "18 KB" above and in CHANGELOG.md is put right. */
_Static_assert(sizeof(FlowField) <= 20 * 1024, "FlowField grew: update the size its documentation gives");

/* Builds the field for getting to 'target' (a point on the map) over 'm'
 * (only read), overwriting all of '*f'. Moves are up, down, left and right
 * (not across corners, so nothing is sent through the gap between two
 * diagonal walls). Any cell that is not '#' counts as open. */
void flow_build(FlowField *f, const Tilemap *m, Vec2 target);

/* How many cells a thing at 'from' must walk to reach the target (0 in the
 * target's own cell), or FLOW_UNREACHABLE (also for a field that is not
 * valid, or 'from' outside the map). */
int flow_steps(const FlowField *f, const Tilemap *m, Vec2 from);

/* The way to go from 'from': a direction of length 1 towards the middle of
 * the neighbouring cell that is one step nearer the target. (0, 0) when
 * 'from' is already in the target's cell, or cannot reach it. */
Vec2 flow_direction(const FlowField *f, const Tilemap *m, Vec2 from);

/* The way to go for a BODY, a square of half-size 'half' (the 'half' it
 * gives tilemap_move), not a point. flow_direction heads for the next
 * cell's middle on a slant, so a body that is off-centre catches its
 * corner on the wall beside the way when it turns into a corridor one
 * cell wide. This one goes along the lane (the row or column from this
 * cell to the next) only once the whole body fits in it; until then it
 * goes straight across the lane, back towards its middle line. Every
 * direction is along an axis, of length 1; (0, 0) as for flow_direction.
 * On purpose: no corners are cut, so in an open room the way is a
 * staircase; a game sends a body that can see its target straight at it
 * (tilemap_box_path_blocked) and follows this only round the walls.
 * Keep the body narrower than a cell, and one move shorter than the
 * lane's spare width (a cell less the body), or it rocks across it. */
Vec2 flow_direction_body(const FlowField *f, const Tilemap *m, Vec2 from, float half);
