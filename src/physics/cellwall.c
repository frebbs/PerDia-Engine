/* =============================================================================
 * physics/cellwall.c: walls of cells (see cellwall.h)
 *
 * Every function that looks for cells goes through for_each_cell: the band
 * test, the range of columns and rows a box could touch, and the walk over
 * them, with what to DO with each living cell passed in as a function
 * pointer (a "visitor") and the numbers it needs as a 'void *'.
 * ============================================================================= */

#include "physics/cellwall.h"

#include <SDL3/SDL.h>

void cellwall_begin(CellWall *cw, float y, int rows, Vec2 cell, float gap, int max_hp)
{
    SDL_memset(cw, 0, sizeof *cw);   /* sizeof *cw: the whole struct, every array in it */
    cw->rows = SDL_clamp(rows, 1, (int)CELLWALL_MAX_ROWS);
    cw->cell = cell;
    cw->gap = gap;
    cw->step_x = cell.x + gap;
    cw->step_y = cell.y + gap;
    cw->max_hp = SDL_max(max_hp, 1);   /* a fresh cell is there: at least 1 hit point */
    cw->origin_y = y - (float)(cw->rows - 1) * 0.5f * cw->step_y;
    const float half_height = (float)(cw->rows - 1) * 0.5f * cw->step_y + cw->cell.y * 0.5f;
    cw->top = y - half_height;
    cw->bottom = y + half_height;
}

int cellwall_add(CellWall *cw, float centre_x, const char *const *shape)
{
    if (shape == NULL || shape[0] == NULL) return -1;
    const int cols = (int)SDL_strlen(shape[0]);
    if (cw->wall_count >= CELLWALL_MAX_WALLS || cols < 1 || cols > CELLWALL_MAX_COLS) return -1;
    const int w = cw->wall_count++;
    cw->cols[w] = cols;
    cw->origin_x[w] = centre_x - (float)(cols - 1) * 0.5f * cw->step_x;
    for (int row = 0; row < cw->rows; row++) {
        const char *line = shape[row];
        bool ended = (line == NULL);   /* past a short row's '\0': no more cells in it */
        for (int col = 0; col < cols; col++) {
            const int index = row * CELLWALL_MAX_COLS + col;
            CellWallCell *s = &cw->cells[w][index];
            s->pos = vec2(cw->origin_x[w] + (float)col * cw->step_x, cw->origin_y + (float)row * cw->step_y);
            if (!ended && line[col] == '\0') ended = true;   /* never read beyond the terminator */
            cw->solid[w][index] = !ended && line[col] == '#';
            s->hp = cw->solid[w][index] ? cw->max_hp : 0;
        }
    }
    return w;
}

bool cellwall_alive_at(const CellWall *cw, int w, int row, int col)
{
    if (w < 0 || w >= cw->wall_count || row < 0 || row >= cw->rows || col < 0 || col >= cw->cols[w]) return false;
    return cw->cells[w][row * CELLWALL_MAX_COLS + col].hp > 0;
}

/* Quick test first: most things are nowhere near the walls' height. */
static bool outside_band(const CellWall *cw, Vec2 center, float height)
{
    return cw->wall_count == 0 || center.y + height * 0.5f < cw->top || center.y - height * 0.5f > cw->bottom;
}

/* The columns and rows of wall 'w' that a box from (x0, y0) to (x1, y1)
 * COULD touch: the nearest cell to each edge, one more either side for
 * safety, clamped to the grid. False if none can. */
static bool cell_range(const CellWall *cw, int w, float x0, float y0, float x1, float y1, int *c0, int *c1, int *r0, int *r1)
{
    if (!(cw->step_x > 0.0f) || !(cw->step_y > 0.0f)) return false;   /* cells and gaps of no size: no grid to look in (and no dividing by 0) */
    *c0 = SDL_max((int)SDL_floorf((x0 - cw->origin_x[w]) / cw->step_x + 0.5f) - 1, 0);
    *c1 = SDL_min((int)SDL_floorf((x1 - cw->origin_x[w]) / cw->step_x + 0.5f) + 1, cw->cols[w] - 1);
    *r0 = SDL_max((int)SDL_floorf((y0 - cw->origin_y) / cw->step_y + 0.5f) - 1, 0);
    *r1 = SDL_min((int)SDL_floorf((y1 - cw->origin_y) / cw->step_y + 0.5f) + 1, cw->rows - 1);
    return *c0 <= *c1 && *r0 <= *r1;
}

static void note_broken(CellWall *cw, const CellWallCell *s)
{
    if (cw->broken_count < CELLWALL_BROKEN_MAX) cw->broken[cw->broken_count++] = s->pos;
}

typedef void (*CellVisitor)(CellWall *cw, CellWallCell *s, void *ctx);

/* Calls 'visit' for every LIVING cell whose grid square could touch the
 * box (x0, y0)-(x1, y1); the visitor tests each one exactly. */
static void for_each_cell(CellWall *cw, float x0, float y0, float x1, float y1, CellVisitor visit, void *ctx)
{
    for (int w = 0; w < cw->wall_count; w++) {
        int c0, c1, r0, r1;
        if (!cell_range(cw, w, x0, y0, x1, y1, &c0, &c1, &r0, &r1)) continue;
        for (int row = r0; row <= r1; row++) {
            for (int col = c0; col <= c1; col++) {
                CellWallCell *s = &cw->cells[w][row * CELLWALL_MAX_COLS + col];
                if (s->hp > 0) visit(cw, s, ctx);
            }
        }
    }
}

typedef struct HitSearch {
    Vec2 center, size;
    bool from_below;
    CellWallCell *best;
} HitSearch;

static void visit_hit(CellWall *cw, CellWallCell *s, void *ctx)
{
    HitSearch *h = ctx;   /* a void * converts to any object pointer without a cast in C */
    if (!aabb_overlap(h->center, h->size, s->pos, cw->cell)) return;
    if (h->best == NULL || (h->from_below ? s->pos.y > h->best->pos.y : s->pos.y < h->best->pos.y)) h->best = s;
}

CellWallCell *cellwall_hit_box(CellWall *cw, Vec2 center, Vec2 size, int damage, bool from_below)
{
    if (outside_band(cw, center, size.y)) return NULL;
    HitSearch h = { .center = center, .size = size, .from_below = from_below, .best = NULL };
    for_each_cell(cw, center.x - size.x * 0.5f, center.y - size.y * 0.5f,
                  center.x + size.x * 0.5f, center.y + size.y * 0.5f, visit_hit, &h);
    if (h.best != NULL && damage > 0) {
        h.best->hp = SDL_max(h.best->hp - damage, 0);
        h.best->flash = cw->flash_time;
        if (h.best->hp == 0) note_broken(cw, h.best);
    }
    return h.best;
}

typedef struct EraseArea {
    Vec2  center, size;   /* the box               */
    float radius;         /* > 0: a circle instead */
    int   removed;
} EraseArea;

static void visit_erase(CellWall *cw, CellWallCell *s, void *ctx)
{
    EraseArea *e = ctx;
    const bool inside = (e->radius > 0.0f) ? vec2_length(vec2_sub(s->pos, e->center)) <= e->radius
                                           : aabb_overlap(e->center, e->size, s->pos, cw->cell);
    if (!inside) return;
    s->hp = 0;
    note_broken(cw, s);
    e->removed++;
}

int cellwall_erase_box(CellWall *cw, Vec2 center, Vec2 size)
{
    if (outside_band(cw, center, size.y)) return 0;
    EraseArea e = { .center = center, .size = size };
    for_each_cell(cw, center.x - size.x * 0.5f, center.y - size.y * 0.5f,
                  center.x + size.x * 0.5f, center.y + size.y * 0.5f, visit_erase, &e);
    return e.removed;
}

int cellwall_erase_circle(CellWall *cw, Vec2 center, float radius)
{
    if (outside_band(cw, center, radius * 2.0f)) return 0;
    if (radius <= 0.0f) return 0;   /* nothing to blow out (and keeps visit_erase in circle mode) */
    EraseArea e = { .center = center, .radius = radius };
    for_each_cell(cw, center.x - radius, center.y - radius, center.x + radius, center.y + radius, visit_erase, &e);
    return e.removed;
}

float cellwall_top_at(const CellWall *cw, float x, float half, float none)
{
    float top = none;
    for (int w = 0; w < cw->wall_count; w++) {
        int c0, c1, r0, r1;
        if (!cell_range(cw, w, x - half, cw->top, x + half, cw->bottom, &c0, &c1, &r0, &r1)) continue;
        for (int col = c0; col <= c1; col++) {
            for (int row = 0; row < cw->rows; row++) {   /* top row first: the first living one is the highest */
                const CellWallCell *s = &cw->cells[w][row * CELLWALL_MAX_COLS + col];
                if (s->hp <= 0 || SDL_fabsf(s->pos.x - x) > half + cw->cell.x * 0.5f) continue;
                top = SDL_min(top, s->pos.y - cw->cell.y * 0.5f);
                break;
            }
        }
    }
    return top;
}

bool cellwall_covers_x(const CellWall *cw, float x)
{
    return cellwall_top_at(cw, x, cw->gap, 1.0e9f) < 1.0e9f;
}

int cellwall_alive_count(const CellWall *cw)
{
    int n = 0;
    for (int w = 0; w < cw->wall_count; w++) {
        for (int i = 0; i < CELLWALL_CELLS; i++) n += (cw->cells[w][i].hp > 0) ? 1 : 0;
    }
    return n;
}

/* Grows one lost cell of wall 'w' back: one of the shape that touches a
 * living cell. The search starts somewhere different every time (a step
 * of 37, which shares no factor with the usual cell counts), so the wall
 * heals all over rather than always in its top-left corner. */
static void regrow_one(CellWall *cw, int w)
{
    const int cols = cw->cols[w], n = cols * cw->rows;
    if (n <= 0) return;
    const int start = (int)((cw->regen_count * 37u) % (unsigned)n);
    for (int k = 0; k < n; k++) {
        const int j = (start + k) % n, row = j / cols, col = j % cols;
        const int index = row * CELLWALL_MAX_COLS + col;
        CellWallCell *s = &cw->cells[w][index];
        if (!cw->solid[w][index] || s->hp > 0) continue;
        if (!cellwall_alive_at(cw, w, row - 1, col) && !cellwall_alive_at(cw, w, row + 1, col) &&
            !cellwall_alive_at(cw, w, row, col - 1) && !cellwall_alive_at(cw, w, row, col + 1)) continue;
        s->hp = cw->max_hp;
        s->flash = cw->flash_time;   /* a blink as it appears */
        cw->regen_count++;
        return;
    }
}

void cellwall_update(CellWall *cw, float dt)
{
    for (int w = 0; w < cw->wall_count; w++) {
        for (int i = 0; i < CELLWALL_CELLS; i++) {
            CellWallCell *s = &cw->cells[w][i];
            s->flash = SDL_max(s->flash - dt, 0.0f);
        }
        if (cw->regen_time > 0.0f) {
            cw->regen_clock[w] += dt;
            if (cw->regen_clock[w] >= cw->regen_time) {
                cw->regen_clock[w] -= cw->regen_time;
                regrow_one(cw, w);
            }
        }
    }
}

void cellwall_shift(CellWall *cw, float dx)
{
    for (int w = 0; w < cw->wall_count; w++) {
        cw->origin_x[w] += dx;   /* cell_range divides by the grid from here */
        for (int i = 0; i < CELLWALL_CELLS; i++) cw->cells[w][i].pos.x += dx;
    }
}
