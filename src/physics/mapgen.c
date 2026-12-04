/* =============================================================================
 * physics/mapgen.c: a map of rooms and corridors from a seed (see mapgen.h)
 * ============================================================================= */

#include "physics/mapgen.h"

#include "core/rng.h"

/* True if room 'a', with a wall's thickness kept clear all round it, would
 * touch room 'b'. */
static bool rooms_touch(const MapRoom *a, const MapRoom *b)
{
    return a->col - 1 <= b->col + b->cols && a->col + a->cols + 1 >= b->col &&
           a->row - 1 <= b->row + b->rows && a->row + a->rows + 1 >= b->row;
}

/* Opens every cell of the rectangle from (c0, r0) to (c1, r1), both ends
 * included, in whichever order they are given; the map's outer ring of
 * cells is never opened, so the map stays walled in. */
static void carve(Tilemap *m, int c0, int r0, int c1, int r1)
{
    const int left = SDL_max(SDL_min(c0, c1), 1), right = SDL_min(SDL_max(c0, c1), m->cols - 2);
    const int top = SDL_max(SDL_min(r0, r1), 1), bottom = SDL_min(SDL_max(r0, r1), m->rows - 2);
    for (int row = top; row <= bottom; row++) {
        for (int col = left; col <= right; col++) tilemap_set(m, col, row, '.');
    }
}

/* A corridor 'wide' cells wide from the middle of room 'a' to the middle of
 * room 'b': along one axis, then the other (an "L"). Which axis goes first
 * is the caller's coin toss. */
static void join(Tilemap *m, const MapRoom *a, const MapRoom *b, int wide, bool across_first)
{
    const int ac = a->col + a->cols / 2, ar = a->row + a->rows / 2;
    const int bc = b->col + b->cols / 2, br = b->row + b->rows / 2;
    const int extra = wide - 1;
    if (across_first) {
        carve(m, ac, ar, bc, ar + extra);          /* across, on a's row... */
        carve(m, bc, ar, bc + extra, br);          /* ...then up or down, on b's column */
    } else {
        carve(m, ac, ar, ac + extra, br);
        carve(m, ac, br, bc, br + extra);
    }
}

int map_generate(Tilemap *m, const MapRules *rules, float cell, Vec2 origin, MapRoom *rooms)
{
    return map_generate_n(m, rules, cell, origin, rooms, MAP_ROOMS_MAX);
}

int map_generate_n(Tilemap *m, const MapRules *rules, float cell, Vec2 origin, MapRoom *rooms, int capacity)
{
    tilemap_blank(m, rules->cols, rules->rows, cell, origin, '#');
    if (rooms == NULL || capacity < 1) return 0;   /* nowhere to write a room: all rock */
    Rng rng;
    rng_seed(&rng, rules->seed, 13u);
    /* Never more than the caller's array holds (nor than MAP_ROOMS_MAX:
     * with the full capacity the map is exactly map_generate's). */
    const int wanted = SDL_clamp(rules->rooms, 1, SDL_min(capacity, (int)MAP_ROOMS_MAX));
    const int lo = SDL_max(rules->room_min, 2), hi = SDL_max(rules->room_max, lo);
    const int wide = SDL_clamp(rules->corridor, 1, 3);
    int count = 0;
    /* Throw rooms at the map; one that would touch a room already there is
     * thrown again. A fixed number of throws, so this always ends. */
    for (int tries = 0; tries < wanted * 30 && count < wanted; tries++) {
        MapRoom room;
        room.cols = SDL_min(rng_range(&rng, lo, hi + 1), m->cols - 2);
        room.rows = SDL_min(rng_range(&rng, lo, hi + 1), m->rows - 2);
        room.col = rng_range(&rng, 1, m->cols - room.cols);       /* rng_range's top is left out: the last column it can give still fits */
        room.row = rng_range(&rng, 1, m->rows - room.rows);
        const bool across_first = rng_range(&rng, 0, 2) == 0;
        bool fits = true;
        for (int i = 0; i < count && fits; i++) fits = !rooms_touch(&room, &rooms[i]);
        if (!fits) continue;
        carve(m, room.col, room.row, room.col + room.cols - 1, room.row + room.rows - 1);
        if (count > 0) join(m, &rooms[count - 1], &room, wide, across_first);
        rooms[count++] = room;   /* a struct is copied whole by '=' */
    }
    if (count == 0) {            /* (only with rules that leave no room at all: one room filling the map) */
        rooms[0] = (MapRoom){ .col = 1, .row = 1, .cols = m->cols - 2, .rows = m->rows - 2 };
        carve(m, 1, 1, m->cols - 2, m->rows - 2);
        count = 1;
    }
    return count;
}

Vec2 map_room_center(const Tilemap *m, const MapRoom *room)
{
    return tilemap_cell_center(m, room->col + room->cols / 2, room->row + room->rows / 2);
}

MapRules map_rules_default(void)
{
    return (MapRules){ .seed = 1u, .cols = 64, .rows = 36, .rooms = 6, .room_min = 5, .room_max = 10, .corridor = 2 };
}
