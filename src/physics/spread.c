/* =============================================================================
 * physics/spread.c: the spreading grid (see spread.h)
 *
 * A step runs in two passes over the grid. The first visits every cell
 * that was taken BEFORE the step and may mark a neighbour as "taken this
 * step" (NEW, a value no aged cell has). The second ages the old cells and
 * turns the NEW marks into age 1. Two passes keep the result the same
 * whichever order the cells are visited in: a cell taken this step cannot
 * spread again until the next.
 * ============================================================================= */

#include "physics/spread.h"

#include <SDL3/SDL.h>

/* The mark of a cell taken during the current step (above any real age). */
enum { NEW = 255 };

/* The four neighbours, as steps in x and y. */
static const int DX[4] = { 1, -1, 0, 0 };
static const int DY[4] = { 0, 0, 1, -1 };

void spread_init(Spread *s, int w, int h, bool wrap)
{
    SDL_memset(s, 0, sizeof *s);
    s->w = SDL_clamp(w, 1, (int)SPREAD_MAX_W);
    s->h = SDL_clamp(h, 1, (int)SPREAD_MAX_H);
    s->wrap = wrap;
}

/* Puts (x, y) inside the grid: wrapped round, or false if it is outside. */
static bool locate(const Spread *s, int *x, int *y)
{
    if (s->wrap) {
        *x = ((*x % s->w) + s->w) % s->w;   /* '%' of a negative number is negative in C: add w and take it again */
        *y = ((*y % s->h) + s->h) % s->h;
        return true;
    }
    return *x >= 0 && *x < s->w && *y >= 0 && *y < s->h;
}

bool spread_taken(const Spread *s, int x, int y)
{
    return locate(s, &x, &y) && s->age[y][x] != 0;
}

int spread_age(const Spread *s, int x, int y)
{
    return locate(s, &x, &y) ? s->age[y][x] : 0;
}

void spread_block(Spread *s, int x, int y, bool blocked)
{
    if (!locate(s, &x, &y)) return;
    s->blocked[y][x] = blocked;
    if (blocked && s->age[y][x] != 0) {
        s->age[y][x] = 0;
        s->count--;
    }
}

bool spread_take(Spread *s, int x, int y)
{
    if (!locate(s, &x, &y) || s->blocked[y][x]) return false;
    if (s->age[y][x] == 0) s->count++;
    s->age[y][x] = 1;
    return true;
}

bool spread_clear(Spread *s, int x, int y)
{
    if (!locate(s, &x, &y) || s->age[y][x] == 0) return false;
    s->age[y][x] = 0;
    s->count--;
    return true;
}

int spread_clear_area(Spread *s, int x, int y, int radius)
{
    int cleared = 0;
    for (int dy = -radius; dy <= radius; dy++) {
        for (int dx = -radius; dx <= radius; dx++) cleared += spread_clear(s, x + dx, y + dy);
    }
    return cleared;
}

int spread_step(Spread *s, Rng *rng, float chance)
{
    int fresh = 0;
    for (int y = 0; y < s->h; y++) {
        for (int x = 0; x < s->w; x++) {
            const Uint8 a = s->age[y][x];
            if (a == 0 || a == NEW) continue;            /* clear, or taken during this step */
            const int d = rng_range(rng, 0, 4);         /* every taken cell draws the same numbers, chance or not */
            const bool passes = rng_float01(rng) < chance;
            int nx = x + DX[d], ny = y + DY[d];
            if (!passes || !locate(s, &nx, &ny) || s->blocked[ny][nx] || s->age[ny][nx] != 0) continue;
            s->age[ny][nx] = NEW;
            fresh++;
        }
    }
    for (int y = 0; y < s->h; y++) {
        for (int x = 0; x < s->w; x++) {
            Uint8 *a = &s->age[y][x];
            if (*a == NEW) *a = 1;
            else if (*a != 0 && *a < SPREAD_AGE_MAX) (*a)++;
        }
    }
    s->count += fresh;
    return fresh;
}
