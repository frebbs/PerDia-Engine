/* =============================================================================
 * physics/tilemap.c: rooms made of square cells (see tilemap.h)
 * ============================================================================= */

#include "physics/tilemap.h"

#include <SDL3/SDL.h>
#include "render/neon.h"

static const char WALL = '#';

bool tilemap_from_text(Tilemap *m, const char *const *rows, int row_count, float cell, Vec2 origin)
{
    SDL_memset(m, 0, sizeof *m);   /* 'sizeof *m': the size of the Tilemap it points at, not of the pointer */
    m->cell = cell > 0.0f ? cell : 1.0f;   /* every question below divides by it: never 0 (nor a NaN: 'cell > 0' is false for one) */
    m->origin = origin;
    if (row_count <= 0 || row_count > TILEMAP_ROWS_MAX) return false;
    const size_t cols = SDL_strlen(rows[0]);
    if (cols == 0 || cols > TILEMAP_COLS_MAX) return false;
    for (int r = 0; r < row_count; r++) {
        if (SDL_strlen(rows[r]) != cols) return false;
        /* Copies the row's characters WITHOUT the '\0' that ends the string:
         * the map knows its width, so it doesn't need one. */
        SDL_memcpy(m->cells[r], rows[r], cols);
    }
    m->cols = (int)cols;
    m->rows = row_count;
    return true;
}

void tilemap_blank(Tilemap *m, int cols, int rows, float cell, Vec2 origin, char fill)
{
    SDL_memset(m, 0, sizeof *m);
    m->cols = SDL_clamp(cols, 1, TILEMAP_COLS_MAX);
    m->rows = SDL_clamp(rows, 1, TILEMAP_ROWS_MAX);
    m->cell = cell > 0.0f ? cell : 1.0f;   /* as tilemap_from_text */
    m->origin = origin;
    for (int row = 0; row < m->rows; row++) SDL_memset(m->cells[row], fill, (size_t)m->cols);   /* one call fills a whole row */
}

char tilemap_get(const Tilemap *m, int col, int row)
{
    if (col < 0 || row < 0 || col >= m->cols || row >= m->rows) return WALL;
    return m->cells[row][col];
}

void tilemap_set(Tilemap *m, int col, int row, char what)
{
    if (col < 0 || row < 0 || col >= m->cols || row >= m->rows) return;
    m->cells[row][col] = what;
}

bool tilemap_cell_at(const Tilemap *m, Vec2 p, int *col, int *row)
{
    const int c = (int)SDL_floorf((p.x - m->origin.x) / m->cell), r = (int)SDL_floorf((p.y - m->origin.y) / m->cell);
    if (c < 0 || r < 0 || c >= m->cols || r >= m->rows) return false;
    *col = c;   /* '*col': write into the caller's variable */
    *row = r;
    return true;
}

/* True if cell (col, row) is a wall; outside the map everything is. */
static bool solid_cell(const Tilemap *m, int col, int row)
{
    if (col < 0 || row < 0 || col >= m->cols || row >= m->rows) return true;
    return m->cells[row][col] == WALL;
}

bool tilemap_solid_at(const Tilemap *m, Vec2 p)
{
    /* SDL_floorf, not a plain cast: a cast rounds towards zero, so -0.5
     * would land in cell 0 instead of outside the map. */
    return solid_cell(m, (int)SDL_floorf((p.x - m->origin.x) / m->cell), (int)SDL_floorf((p.y - m->origin.y) / m->cell));
}

bool tilemap_box_blocked(const Tilemap *m, Vec2 center, float half)
{
    /* Every cell the square overlaps, from its top-left to its bottom-right.
     * (The tiny 0.001 keeps a square that only TOUCHES a wall's edge free.) */
    const int c0 = (int)SDL_floorf((center.x - half - m->origin.x) / m->cell);
    const int c1 = (int)SDL_floorf((center.x + half - 0.001f - m->origin.x) / m->cell);
    const int r0 = (int)SDL_floorf((center.y - half - m->origin.y) / m->cell);
    const int r1 = (int)SDL_floorf((center.y + half - 0.001f - m->origin.y) / m->cell);
    for (int row = r0; row <= r1; row++) {
        for (int col = c0; col <= c1; col++) {
            if (solid_cell(m, col, row)) return true;
        }
    }
    return false;
}

Vec2 tilemap_move(const Tilemap *m, Vec2 pos, float half, Vec2 delta)
{
    /* One axis at a time: if the sideways part of the move ends in a wall
     * it is dropped, and the up-and-down part is still tried. That is what
     * makes a thing slide along a wall. */
    /* A blocked move is tried again at half the length, a few times: so the
     * thing ends close against the wall instead of a whole step short of it. */
    for (int axis = 0; axis < 2; axis++) {
        Vec2 step = axis == 0 ? vec2(delta.x, 0.0f) : vec2(0.0f, delta.y);
        for (int tries = 0; tries < 5; tries++) {
            const Vec2 to = vec2_add(pos, step);
            if (!tilemap_box_blocked(m, to, half)) {
                pos = to;
                break;
            }
            step = vec2_scale(step, 0.5f);
        }
    }
    return pos;
}

bool tilemap_path_blocked(const Tilemap *m, Vec2 a, Vec2 b)
{
    /* Look at points along the path, a quarter of a cell apart: close
     * enough that no wall (a whole cell thick) can be stepped over. */
    const float length = vec2_length(vec2_sub(b, a));
    const int steps = (int)(length / (m->cell * 0.25f)) + 1;
    for (int i = 0; i <= steps; i++) {
        if (tilemap_solid_at(m, vec2_lerp(a, b, (float)i / (float)steps))) return true;
    }
    return false;
}

bool tilemap_box_path_blocked(const Tilemap *m, Vec2 a, Vec2 b, float half)
{
    /* As tilemap_path_blocked, but the whole square at each point. The
     * points are close enough that the square never jumps past a wall
     * (a whole cell wide) nor past more than a sliver of one. The gap is
     * never less than a twentieth of a cell, so a square of half-size 0
     * still costs only what a point does. */
    const float gap = SDL_max(SDL_min(m->cell * 0.25f, half), m->cell * 0.05f);
    const float length = vec2_length(vec2_sub(b, a));
    const int steps = (int)(length / gap) + 1;
    for (int i = 0; i <= steps; i++) {
        if (tilemap_box_blocked(m, vec2_lerp(a, b, (float)i / (float)steps), half)) return true;
    }
    return false;
}

Vec2 tilemap_cell_center(const Tilemap *m, int col, int row)
{
    return vec2(m->origin.x + ((float)col + 0.5f) * m->cell, m->origin.y + ((float)row + 0.5f) * m->cell);
}

bool tilemap_find(const Tilemap *m, char mark, Vec2 *out)
{
    for (int row = 0; row < m->rows; row++) {
        for (int col = 0; col < m->cols; col++) {
            if (m->cells[row][col] != mark) continue;
            *out = tilemap_cell_center(m, col, row);   /* '*out': write into the caller's variable */
            return true;
        }
    }
    return false;
}

void tilemap_draw_view(const Tilemap *m, Renderer *r, Color line, Color fill, float line_width, Vec2 view_min, Vec2 view_max)
{
    const float s = m->cell;
    /* The cells the view covers, one more all round, kept inside the map. */
    const int c0 = SDL_max((int)SDL_floorf((view_min.x - m->origin.x) / s) - 1, 0), c1 = SDL_min((int)SDL_floorf((view_max.x - m->origin.x) / s) + 1, m->cols - 1);
    const int r0 = SDL_max((int)SDL_floorf((view_min.y - m->origin.y) / s) - 1, 0), r1 = SDL_min((int)SDL_floorf((view_max.y - m->origin.y) / s) + 1, m->rows - 1);
    for (int row = r0; row <= r1; row++) {
        for (int col = c0; col <= c1; col++) {
            if (!solid_cell(m, col, row)) continue;
            const Vec2 c = tilemap_cell_center(m, col, row);
            const float x0 = c.x - s * 0.5f, x1 = c.x + s * 0.5f, y0 = c.y - s * 0.5f, y1 = c.y + s * 0.5f;
            /* A wall cell with wall on all four sides is deep rock: nothing
             * to see, and nothing drawn (most of a carved-out map is this). */
            const bool up = solid_cell(m, col, row - 1), down = solid_cell(m, col, row + 1), left = solid_cell(m, col - 1, row), right = solid_cell(m, col + 1, row);
            renderer_rect(r, c, s, s, fill);
            /* A line only where the wall meets floor: neighbouring wall
             * cells join into one shape with one outline. */
            if (!up)    neon_line(r, vec2(x0, y0), vec2(x1, y0), line_width, line);
            if (!down)  neon_line(r, vec2(x0, y1), vec2(x1, y1), line_width, line);
            if (!left)  neon_line(r, vec2(x0, y0), vec2(x0, y1), line_width, line);
            if (!right) neon_line(r, vec2(x1, y0), vec2(x1, y1), line_width, line);
        }
    }
}

void tilemap_draw(const Tilemap *m, Renderer *r, Color line, Color fill, float line_width)
{
    const Vec2 far_corner = vec2(m->origin.x + (float)m->cols * m->cell, m->origin.y + (float)m->rows * m->cell);
    tilemap_draw_view(m, r, line, fill, line_width, m->origin, far_corner);
}
