/* =============================================================================
 * ui/tilemap_minimap.c: a map of a Tilemap in a HUD corner (see tilemap_minimap.h)
 *
 * Everything straight (a wall's bar, a run of cells, the view's outline) is
 * drawn as an axis-aligned box, so cutting it off at the rectangle is only
 * a matter of clamping its four edges: clip_box below. The shapes that are
 * not boxes (a diamond, an arrowhead) are drawn only when they fit inside.
 * ============================================================================= */

#include "ui/tilemap_minimap.h"

#include <SDL3/SDL.h>   /* SDL_floorf, SDL_fabsf, SDL_cosf, SDL_sinf, SDL_atan2f, SDL_min, SDL_max */
#include "render/neon.h"

/* The character of a wall cell (physics/tilemap.h: '#' is solid). */
static const char WALL = '#';

/* An arrowhead reaches at most this share of its length from its middle
 * (the tip; the back corners reach about 0.57): how far in from the rim one
 * must stay to be wholly inside. */
static const float ARROW_REACH = 0.6f;

/* ---- Placing ----------------------------------------------------------------- */

TilemapMinimap tilemap_minimap_fit(const Tilemap *m, Vec2 lo, Vec2 hi)
{
    TilemapMinimap v = { .lo = lo, .hi = hi, .world_min = m->origin, .scale = 1.0f };
    const float world_w = (float)m->cols * m->cell, world_h = (float)m->rows * m->cell;
    const float w = hi.x - lo.x, h = hi.y - lo.y;
    if (!(world_w > 0.0f && world_h > 0.0f && w > 0.0f && h > 0.0f)) return v;   /* '!(...)': NaN fails too */
    v.scale = SDL_min(w / world_w, h / world_h);
    /* The map's own size on the screen, centred in the rectangle given. */
    const Vec2 size = vec2(world_w * v.scale, world_h * v.scale);
    const Vec2 mid = vec2((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f);
    v.lo = vec2(mid.x - size.x * 0.5f, mid.y - size.y * 0.5f);
    v.hi = vec2(mid.x + size.x * 0.5f, mid.y + size.y * 0.5f);
    return v;
}

TilemapMinimap tilemap_minimap_follow(Vec2 lo, Vec2 hi, float scale, Vec2 centre)
{
    const float s = scale > 0.0f ? scale : 1.0f;
    /* The world the rectangle shows is its size / scale; 'centre' is in its middle. */
    const Vec2 half = vec2((hi.x - lo.x) * 0.5f / s, (hi.y - lo.y) * 0.5f / s);
    return (TilemapMinimap){ .lo = lo, .hi = hi, .world_min = vec2_sub(centre, half), .scale = s };
}

Vec2 tilemap_minimap_to_screen(const TilemapMinimap *v, Vec2 p)
{
    return vec2(v->lo.x + (p.x - v->world_min.x) * v->scale, v->lo.y + (p.y - v->world_min.y) * v->scale);
}

bool tilemap_minimap_clamp(const TilemapMinimap *v, Vec2 p, float inset, Vec2 *out)
{
    const Vec2 mid = vec2((v->lo.x + v->hi.x) * 0.5f, (v->lo.y + v->hi.y) * 0.5f);
    const float half_w = (v->hi.x - v->lo.x) * 0.5f - inset, half_h = (v->hi.y - v->lo.y) * 0.5f - inset;
    const Vec2 d = vec2_sub(p, mid);
    /* How far along the way from the middle to 'p' each pair of edges is
     * crossed: 1 or more means 'p' is inside on that axis. The smaller wins. */
    const float sx = SDL_fabsf(d.x) > 0.0f ? half_w / SDL_fabsf(d.x) : 1e30f;
    const float sy = SDL_fabsf(d.y) > 0.0f ? half_h / SDL_fabsf(d.y) : 1e30f;
    const float s = SDL_min(sx, sy);
    if (s >= 1.0f) {
        *out = p;
        return false;
    }
    *out = vec2_add(mid, vec2_scale(d, s > 0.0f ? s : 0.0f));
    return true;
}

/* ---- Small helpers ------------------------------------------------------------ */

/* The box x0..x1, y0..y1 (screen units) cut off at the rectangle and
 * filled; false (nothing drawn) when nothing of it is left. */
static bool clip_box(const TilemapMinimap *v, Renderer *r, float x0, float y0, float x1, float y1, Color c)
{
    x0 = SDL_max(x0, v->lo.x);
    y0 = SDL_max(y0, v->lo.y);
    x1 = SDL_min(x1, v->hi.x);
    y1 = SDL_min(y1, v->hi.y);
    if (!(x1 > x0 && y1 > y0)) return false;
    renderer_rect(r, vec2((x0 + x1) * 0.5f, (y0 + y1) * 0.5f), x1 - x0, y1 - y0, c);
    return true;
}

/* The cells of 'm' under the rectangle, one more on every side (so a run
 * that goes on past the edge is seen as going on), kept inside the map:
 * written into the caller's four ints. False if the map has no cells or
 * none of them is under the rectangle (a follow window far from the map). */
static bool cells_shown(const Tilemap *m, const TilemapMinimap *v, int *c0, int *r0, int *c1, int *r1)
{
    if (m->cols <= 0 || m->rows <= 0 || !(m->cell > 0.0f)) return false;
    const Vec2 wmax = vec2(v->world_min.x + (v->hi.x - v->lo.x) / v->scale, v->world_min.y + (v->hi.y - v->lo.y) / v->scale);
    const float fc0 = SDL_floorf((v->world_min.x - m->origin.x) / m->cell) - 1.0f;
    const float fr0 = SDL_floorf((v->world_min.y - m->origin.y) / m->cell) - 1.0f;
    const float fc1 = SDL_floorf((wmax.x - m->origin.x) / m->cell) + 1.0f;
    const float fr1 = SDL_floorf((wmax.y - m->origin.y) / m->cell) + 1.0f;
    const float last_col = (float)(m->cols - 1), last_row = (float)(m->rows - 1);
    /* Everything is settled while the numbers are still floats: casting a
     * float that does not fit an int is undefined in C (in practice a huge
     * negative number, and then a loop over two thousand million cells).
     * First, does the window touch the map at all? '!(...)' also turns away
     * a NaN, which fails every comparison. */
    if (!(fc0 <= last_col && fc1 >= 0.0f && fr0 <= last_row && fr1 >= 0.0f)) return false;
    /* Then each bound is held on BOTH sides, so every cast is of a whole
     * number between 0 and the map's last cell. */
    *c0 = (int)SDL_clamp(fc0, 0.0f, last_col);
    *r0 = (int)SDL_clamp(fr0, 0.0f, last_row);
    *c1 = (int)SDL_clamp(fc1, 0.0f, last_col);
    *r1 = (int)SDL_clamp(fr1, 0.0f, last_row);
    return *c0 <= *c1 && *r0 <= *r1;
}

/* The screen point of the middle of cell (col, row). */
static Vec2 cell_mid(const Tilemap *m, const TilemapMinimap *v, int col, int row)
{
    return tilemap_minimap_to_screen(v, tilemap_cell_center(m, col, row));
}

/* True for a wall cell that touches floor: inside the map, '#', and one of
 * its eight neighbours (inside the map) open. */
static bool wall_edge(const Tilemap *m, int col, int row)
{
    if (col < 0 || row < 0 || col >= m->cols || row >= m->rows || m->cells[row][col] != WALL) return false;
    for (int dr = -1; dr <= 1; dr++) {
        for (int dc = -1; dc <= 1; dc++) {
            const int c = col + dc, rr = row + dr;
            if (c < 0 || rr < 0 || c >= m->cols || rr >= m->rows) continue;
            if (m->cells[rr][c] != WALL) return true;
        }
    }
    return false;
}

/* What the style's query says about cell (col, row); everything is known without one. */
static bool cell_known(const TilemapMinimapStyle *s, int col, int row)
{
    return s->known == NULL || s->known(s->known_ctx, col, row);
}

/* A wall edge cell known as 'known' is: a run goes on through it. */
static bool same_wall(const Tilemap *m, const TilemapMinimapStyle *s, int col, int row, bool known)
{
    return wall_edge(m, col, row) && cell_known(s, col, row) == known;
}

/* The box round the bar from the middle of cell a to that of cell b (on one
 * row or one column), with square ends as renderer_line's; or, for a lone
 * cell, the square twice the width. Returns 1 if anything was drawn. */
static int wall_box(const Tilemap *m, const TilemapMinimap *v, Renderer *r, const TilemapMinimapStyle *s,
                    int ca, int ra, int cb, int rb, bool known)
{
    const Color c = known ? s->wall : s->wall_unknown;
    if (c.a <= 0.0f) return 0;
    const Vec2 a = cell_mid(m, v, ca, ra), b = cell_mid(m, v, cb, rb);
    const float h = (ca == cb && ra == rb) ? s->width : s->width * 0.5f;
    return clip_box(v, r, SDL_min(a.x, b.x) - h, SDL_min(a.y, b.y) - h, SDL_max(a.x, b.x) + h, SDL_max(a.y, b.y) + h, c) ? 1 : 0;
}

/* ---- The parts ---------------------------------------------------------------- */

void tilemap_minimap_back(const TilemapMinimap *v, Renderer *r, Color back)
{
    clip_box(v, r, v->lo.x, v->lo.y, v->hi.x, v->hi.y, back);
}

void tilemap_minimap_cells(const Tilemap *m, Renderer *r, const TilemapMinimap *v, TilemapMinimapCell which,
                           const void *ctx, Color color)
{
    int c0 = 0, r0 = 0, c1 = 0, r1 = 0;
    if (!cells_shown(m, v, &c0, &r0, &c1, &r1)) return;
    const float side = m->cell * v->scale;   /* a cell's side on the screen */
    for (int row = r0; row <= r1; row++) {
        int start = -1;   /* the first column of the run being walked, or -1 */
        /* One column past the last closes a run that reaches it. */
        for (int col = c0; col <= c1 + 1; col++) {
            if (col <= c1 && which(ctx, col, row)) {
                if (start < 0) start = col;
                continue;
            }
            if (start < 0) continue;
            const Vec2 top_left = tilemap_minimap_to_screen(v, vec2(m->origin.x + (float)start * m->cell, m->origin.y + (float)row * m->cell));
            clip_box(v, r, top_left.x, top_left.y, top_left.x + side * (float)(col - start), top_left.y + side, color);
            start = -1;
        }
    }
}

/* The rows' pass of the walls: a bar for each run of two or more, a square
 * for a lone cell that no column's run will cover. */
static int wall_rows(const Tilemap *m, Renderer *r, const TilemapMinimap *v, const TilemapMinimapStyle *s,
                     int c0, int r0, int c1, int r1)
{
    int drawn = 0;
    for (int row = r0; row <= r1; row++) {
        int start = -1;
        bool known = false;   /* the run's knownness: a change ends it */
        for (int col = c0; col <= c1 + 1; col++) {
            const bool edge = col <= c1 && wall_edge(m, col, row);
            const bool k = edge && cell_known(s, col, row);
            if (edge && start >= 0 && k == known) continue;
            if (start >= 0) {
                const int end = col - 1;
                if (end > start || (!same_wall(m, s, start, row - 1, known) && !same_wall(m, s, start, row + 1, known))) {
                    drawn += wall_box(m, v, r, s, start, row, end, row, known);
                }
                start = -1;
            }
            if (edge) {
                start = col;
                known = k;
            }
        }
    }
    return drawn;
}

/* The columns' pass: a bar for each run of two or more (a lone cell was the rows' pass's). */
static int wall_cols(const Tilemap *m, Renderer *r, const TilemapMinimap *v, const TilemapMinimapStyle *s,
                     int c0, int r0, int c1, int r1)
{
    int drawn = 0;
    for (int col = c0; col <= c1; col++) {
        int start = -1;
        bool known = false;
        for (int row = r0; row <= r1 + 1; row++) {
            const bool edge = row <= r1 && wall_edge(m, col, row);
            const bool k = edge && cell_known(s, col, row);
            if (edge && start >= 0 && k == known) continue;
            if (start >= 0 && row - 1 > start) drawn += wall_box(m, v, r, s, col, start, col, row - 1, known);
            start = edge ? row : -1;
            known = k;
        }
    }
    return drawn;
}

int tilemap_draw_minimap(const Tilemap *m, Renderer *r, const TilemapMinimap *v, const TilemapMinimapStyle *style)
{
    int c0 = 0, r0 = 0, c1 = 0, r1 = 0;
    if (!cells_shown(m, v, &c0, &r0, &c1, &r1)) return 0;
    return wall_rows(m, r, v, style, c0, r0, c1, r1) + wall_cols(m, r, v, style, c0, r0, c1, r1);
}

void tilemap_minimap_view(const TilemapMinimap *v, Renderer *r, Vec2 view_min, Vec2 view_max, float width, Color color)
{
    const Vec2 a = tilemap_minimap_to_screen(v, view_min), b = tilemap_minimap_to_screen(v, view_max);
    const float h = width * 0.5f;
    clip_box(v, r, a.x - h, a.y - h, b.x + h, a.y + h, color);   /* top */
    clip_box(v, r, a.x - h, b.y - h, b.x + h, b.y + h, color);   /* bottom */
    clip_box(v, r, a.x - h, a.y + h, a.x + h, b.y - h, color);   /* left, between the two */
    clip_box(v, r, b.x - h, a.y + h, b.x + h, b.y - h, color);   /* right */
}

/* A filled arrowhead 'size' long, its tip along 'angle', centred on 'at'
 * (screen units): the map's heading arrow. */
static void arrow(Renderer *r, Vec2 at, float angle, float size, Color c)
{
    const Vec2 f = vec2(SDL_cosf(angle), SDL_sinf(angle)), side = vec2(-f.y, f.x);
    const Vec2 tip = vec2_add(at, vec2_scale(f, size * 0.6f));
    const Vec2 back = vec2_sub(at, vec2_scale(f, size * 0.4f));
    renderer_triangle(r, tip, vec2_add(back, vec2_scale(side, size * 0.4f)), vec2_sub(back, vec2_scale(side, size * 0.4f)), c);
}

/* A diamond outline 'size' from tip to tip with a dot in it, at 'at'; only
 * when wholly inside. */
static void diamond(const TilemapMinimap *v, Renderer *r, Vec2 at, float size, Color c)
{
    const float half = size * 0.5f, line = SDL_max(size * 0.12f, 1.0f);
    Vec2 inside;
    if (tilemap_minimap_clamp(v, at, half + line, &inside)) return;
    const Vec2 n4[4] = { vec2(at.x, at.y - half), vec2(at.x + half, at.y), vec2(at.x, at.y + half), vec2(at.x - half, at.y) };
    for (int k = 0; k < 4; k++) renderer_line(r, n4[k], n4[(k + 1) % 4], line, c);
    renderer_rect(r, at, size * 0.25f, size * 0.25f, c);
}

void tilemap_minimap_blips(const TilemapMinimap *v, Renderer *r, const TilemapBlip *blips, int count)
{
    for (int i = 0; i < count; i++) {
        const TilemapBlip *b = &blips[i];   /* a pointer into the caller's array: read only */
        const Vec2 at = tilemap_minimap_to_screen(v, b->pos);
        Vec2 held;
        if (b->edge && tilemap_minimap_clamp(v, at, b->size * ARROW_REACH, &held)) {
            arrow(r, held, SDL_atan2f(at.y - held.y, at.x - held.x), b->size, b->color);
            continue;
        }
        if (b->shape == TILEMAP_BLIP_DIAMOND) {
            diamond(v, r, at, b->size, b->color);
        } else {
            const float h = b->size * 0.5f;
            clip_box(v, r, at.x - h, at.y - h, at.x + h, at.y + h, b->color);
        }
    }
}

void tilemap_minimap_heading(const TilemapMinimap *v, Renderer *r, Vec2 pos, float angle, float size, Color color)
{
    const Vec2 at = tilemap_minimap_to_screen(v, pos);
    Vec2 inside;
    if (tilemap_minimap_clamp(v, at, size * ARROW_REACH, &inside)) return;
    arrow(r, at, angle, size, color);
}

void tilemap_minimap_frame(const TilemapMinimap *v, Renderer *r, float width, Color color)
{
    const Vec2 frame[4] = { v->lo, vec2(v->hi.x, v->lo.y), v->hi, vec2(v->lo.x, v->hi.y) };
    neon_poly(r, frame, 4, vec2(0.0f, 0.0f), width, color);
}
