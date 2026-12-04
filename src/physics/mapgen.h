/* =============================================================================
 * physics/mapgen.h: a map of rooms and corridors, made up from a seed
 *
 * For top-down games: fills a Tilemap (physics/tilemap.h) with solid rock
 * and carves ROOMS out of it, each joined to the one before by a CORRIDOR,
 * so every room can be reached from every other. The game is told where the
 * rooms are and decides what goes in them (where the hero starts, where the
 * monsters wait, where the treasure is).
 *
 * The map is a PURE FUNCTION of the rules: the same seed and sizes always
 * give the same map, so a level can be named by a number, a daily challenge
 * is the same for everyone, and a test can check a map it has never seen.
 *
 * No globals and no allocation: the rules are a small struct of the game's
 * own numbers, and the rooms go into an array the caller owns.
 * map_rules_default gives the rooms example's numbers to start from; a game
 * changes the fields it tunes (map_generate clamps the ones that are out of
 * range).
 *
 * Example (from rooms/game/world.c):
 *     const MapRules rules = {
 *         .seed = w->seed ^ ((Uint64)wave * 0x9E3779B97F4A7C15ull),
 *         .cols = tune.map_cols, .rows = tune.map_rows, .rooms = SDL_min(tune.map_rooms_base + wave, MAP_ROOMS_MAX),
 *         .room_min = tune.map_room_min, .room_max = tune.map_room_max, .corridor = tune.map_corridor,
 *     };
 *     w->room_count = map_generate(&w->room, &rules, tune.room_cell, vec2(0.0f, 0.0f), w->rooms);
 *     int col = 0, row = 0;
 *     if (tilemap_cell_at(&w->room, map_room_center(&w->room, &w->rooms[0]), &col, &row)) tilemap_set(&w->room, col, row, 'P');
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>
#include "physics/tilemap.h"

/* The most rooms one map has: the size of the caller's MapRoom array. */
enum { MAP_ROOMS_MAX = 24 };

/* A room: its open floor, in cells (the walls are the rock round it). */
typedef struct MapRoom {
    int col, row;      /* its top-left floor cell */
    int cols, rows;    /* how many cells across and down */
} MapRoom;

/* The game's numbers for one map, passed by const pointer and only read. */
typedef struct MapRules {
    Uint64 seed;       /* the map: the same seed is the same map */
    int cols, rows;    /* the map's size in cells (up to TILEMAP_COLS_MAX x TILEMAP_ROWS_MAX) */
    int rooms;         /* how many rooms to try for (up to MAP_ROOMS_MAX; a crowded map gets fewer) */
    int room_min, room_max;   /* a room's side, in cells: between these (room_min at least 2) */
    int corridor;      /* how wide the corridors are, in cells (1 to 3) */
} MapRules;

/* The rooms example's map (its data/tuning.cfg), returned by value: seed 1,
 * 64 x 36 cells, 6 rooms of 5 to 10 cells a side, corridors 2 cells wide.
 * A game sets its own seed and whatever it tunes:
 *     MapRules rules = map_rules_default();
 *     rules.seed = w->seed ^ (Uint64)wave;
 *     rules.rooms = SDL_min(6 + wave, MAP_ROOMS_MAX); */
MapRules map_rules_default(void);

/* Makes the map into 'm' (cells 'cell' units big, its top-left at 'origin';
 * all of '*m' is overwritten) and writes the rooms into 'rooms', an array of
 * MAP_ROOMS_MAX that the CALLER owns (an array argument arrives as a pointer
 * to its first element, so the size cannot be checked here). Returns how
 * many rooms were made: at least 1. The rooms are in the order they were
 * joined up: rooms[0] is one end of the chain, rooms[count - 1] the other.
 * The map's outer ring of cells always stays rock. It writes at most
 * MAP_ROOMS_MAX rooms (rules->rooms is clamped to it), so an array of
 * MAP_ROOMS_MAX is always big enough; for a smaller one use map_generate_n. */
int map_generate(Tilemap *m, const MapRules *rules, float cell, Vec2 origin, MapRoom *rooms);

/* map_generate with the size of the caller's array: at most 'capacity'
 * rooms are written into 'rooms' (and at most MAP_ROOMS_MAX), so the array
 * can be checked here. With a capacity of MAP_ROOMS_MAX or more the map is
 * exactly map_generate's. 'rooms' NULL or 'capacity' below 1: the map is
 * all rock and 0 is returned. (engine 0.29) */
int map_generate_n(Tilemap *m, const MapRules *rules, float cell, Vec2 origin, MapRoom *rooms, int capacity);

/* The middle of a room, as a point on the map: the centre of its middle
 * cell (rounded down for an even size). Both pointers are only read. */
Vec2 map_room_center(const Tilemap *m, const MapRoom *room);
