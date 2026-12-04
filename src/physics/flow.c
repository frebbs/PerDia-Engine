/* =============================================================================
 * physics/flow.c: finding the way through a tile map (see flow.h)
 * ============================================================================= */

#include "physics/flow.h"

#include <SDL3/SDL.h>

/* The four neighbours of a cell: right, left, down, up. */
static const int NEAR[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };

static bool open_cell(const Tilemap *m, int col, int row)
{
    return col >= 0 && row >= 0 && col < m->cols && row < m->rows && tilemap_get(m, col, row) != '#';
}

void flow_build(FlowField *f, const Tilemap *m, Vec2 target)
{
    /* The cells still to spread from, in the order they were reached: a
     * QUEUE (first in, first out), which is what makes the wave spread
     * evenly. Every cell goes in at most once, so the map's size is room
     * enough. 'static': 18 KB is a lot for the stack, and the game runs
     * its rules on one thread, so one shared copy is safe. */
    static unsigned short queue[TILEMAP_ROWS_MAX * TILEMAP_COLS_MAX][2];
    for (int row = 0; row < TILEMAP_ROWS_MAX; row++) {
        for (int col = 0; col < TILEMAP_COLS_MAX; col++) f->steps[row][col] = FLOW_UNREACHABLE;
    }
    f->valid = tilemap_cell_at(m, target, &f->target_col, &f->target_row) && open_cell(m, f->target_col, f->target_row);
    if (!f->valid) return;

    int head = 0, tail = 0;   /* queue[head..tail-1] is what is waiting */
    f->steps[f->target_row][f->target_col] = 0;
    queue[tail][0] = (unsigned short)f->target_col;
    queue[tail++][1] = (unsigned short)f->target_row;
    while (head < tail) {
        const int col = queue[head][0], row = queue[head][1];
        head++;
        const int next = f->steps[row][col] + 1;
        for (int n = 0; n < 4; n++) {
            const int c = col + NEAR[n][0], r = row + NEAR[n][1];
            if (!open_cell(m, c, r) || f->steps[r][c] != FLOW_UNREACHABLE) continue;   /* a wall, or reached already (by a way at least as short) */
            f->steps[r][c] = (unsigned short)next;
            queue[tail][0] = (unsigned short)c;
            queue[tail++][1] = (unsigned short)r;
        }
    }
}

int flow_steps(const FlowField *f, const Tilemap *m, Vec2 from)
{
    int col, row;
    if (!f->valid || !tilemap_cell_at(m, from, &col, &row)) return FLOW_UNREACHABLE;
    return f->steps[row][col];
}

/* The cell a thing at 'from' is in, into '*col' and '*row', and the
 * neighbour one step nearer the target, into '*next_col' and '*next_row'
 * (the caller's ints). False (and nothing to do) when the field is not
 * valid, 'from' is off the map, already in the target's cell or cut off. */
static bool step_nearer(const FlowField *f, const Tilemap *m, Vec2 from, int *col, int *row, int *next_col, int *next_row)
{
    if (!f->valid || !tilemap_cell_at(m, from, col, row)) return false;
    const int here = f->steps[*row][*col];
    if (here == 0 || here == FLOW_UNREACHABLE) return false;
    /* The neighbour with the fewest steps left (one with fewer than 'here'
     * always exists: the cell 'here' was reached from). */
    int best = here;
    *next_col = *col;
    *next_row = *row;
    for (int n = 0; n < 4; n++) {
        const int c = *col + NEAR[n][0], r = *row + NEAR[n][1];
        if (!open_cell(m, c, r) || f->steps[r][c] >= best) continue;
        best = f->steps[r][c];
        *next_col = c;
        *next_row = r;
    }
    return best < here;
}

/* 'v' scaled to length 1, or (0, 0) when it is (almost) nothing. */
static Vec2 unit_or_zero(Vec2 v)
{
    const float length = vec2_length(v);
    return length > 0.001f ? vec2_scale(v, 1.0f / length) : vec2(0.0f, 0.0f);
}

Vec2 flow_direction(const FlowField *f, const Tilemap *m, Vec2 from)
{
    int col, row, best_col, best_row;
    if (!step_nearer(f, m, from, &col, &row, &best_col, &best_row)) return vec2(0.0f, 0.0f);
    /* Towards that cell's MIDDLE (not just "left" or "up"): a thing that is
     * off-centre is drawn back to the middle of the corridor as it goes. */
    return unit_or_zero(vec2_sub(tilemap_cell_center(m, best_col, best_row), from));
}

Vec2 flow_direction_body(const FlowField *f, const Tilemap *m, Vec2 from, float half)
{
    int col, row, next_col, next_row;
    if (!step_nearer(f, m, from, &col, &row, &next_col, &next_row)) return vec2(0.0f, 0.0f);
    /* The next cell is beside this one (left or right: the lane is this
     * ROW) or above or below it (the lane is this COLUMN). 'off' is how far
     * the body's middle is from the lane's middle line, across the lane. */
    const Vec2 mid = tilemap_cell_center(m, col, row);
    const bool sideways = next_col != col;
    const float off = sideways ? from.y - mid.y : from.x - mid.x;
    /* How far off the middle line the body may be and still lie wholly
     * inside the lane: half a cell less half the body. Never less than a
     * twentieth of a cell, so a body as wide as the lane lines up on its
     * middle without rocking from side to side round it. */
    const float slack = SDL_max(m->cell * 0.5f - half, m->cell * 0.05f);
    if (SDL_fabsf(off) > slack) {
        /* It sticks out of the lane, over a cell that may be a wall: first
         * straight across the lane until it fits, not yet along it. */
        const float in_lane = SDL_clamp(off, -slack, slack);
        return unit_or_zero(sideways ? vec2(0.0f, in_lane - off) : vec2(in_lane - off, 0.0f));
    }
    /* It fits: straight along the lane, towards the next cell. */
    const Vec2 next = tilemap_cell_center(m, next_col, next_row);
    return unit_or_zero(sideways ? vec2(next.x - from.x, 0.0f) : vec2(0.0f, next.y - from.y));
}
