/* =============================================================================
 * physics/spread.h: something that spreads over a grid of cells, step by
 * step
 *
 * A blight over farmland, fire through a forest, water flooding rooms, a
 * rumour through a crowd: each cell is either clear or TAKEN, and at every
 * STEP each taken cell may pass it on to one neighbour. Some cells can be
 * BLOCKED (the sea, a safe pad, a wall): they are never taken.
 *
 * What a step does is decided by the game's numbers and its random
 * generator only, so the same seed always spreads the same way (the
 * World's rules stay deterministic). Cells taken during a step only start
 * spreading at the next one, so the order in which cells are visited does
 * not matter.
 *
 * Each taken cell also has an AGE (how many steps since it was taken, up to
 * SPREAD_AGE_MAX), for the drawing: a fresh patch can look different from
 * an old one.
 *
 * Ownership: a Spread is plain data (fixed arrays, no malloc), embedded in
 * the caller's struct; about 128 KB at the largest size, so keep it in
 * static memory or inside another such struct, not on the stack. The Rng
 * passed to spread_step is the caller's and is advanced by it. No events go
 * out: the counts returned say what changed.
 *
 * Example (from orbit/game/station.c and arms.c, a swarm over a ring's hull):
 *     spread_init(&s->swarm, HULL_U, HULL_V, true);   // a torus: both ways wrap
 *     spread_take(&s->swarm, u, v);                   // a source
 *     // every tune.swarm_step seconds:
 *     if (spread_step(&s->swarm, &w->rng, chance) > 0) s->pulse = 0.0f;
 *     // a shot scrubs the hull where it hits:
 *     const int cleared = spread_clear_area(&w->station.swarm, u, v, tune.shot_scrub);
 *     // drawing: spread_taken(swarm, u, k) per cell
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "core/rng.h"

/* The largest grid: 256 x 256 cells (since 0.19; it was 128 x 128). A
 * grid uses only the w x h corner of its arrays, so a smaller one costs
 * no more time, only the memory. */
enum { SPREAD_MAX_W = 256, SPREAD_MAX_H = 256, SPREAD_AGE_MAX = 120 };

/* The grid. Fill it with spread_init; read 'count' directly, the cells
 * through spread_taken and spread_age (they handle wrapping). */
typedef struct Spread {
    int   w, h;           /* the grid's size in use (at most SPREAD_MAX_W x SPREAD_MAX_H) */
    bool  wrap;           /* true: the edges join (a world that wraps); false: they stop it */
    int   count;          /* how many cells are taken now */
    Uint8 age[SPREAD_MAX_H][SPREAD_MAX_W];      /* [y][x]: 0 = clear, 1.. = taken, that many steps ago (+1) */
    bool  blocked[SPREAD_MAX_H][SPREAD_MAX_W];  /* [y][x]: never taken */
} Spread;

/* An empty grid of w x h cells (kept between 1 and the maximum), nothing
 * blocked. Overwrites all of '*s'. */
void spread_init(Spread *s, int w, int h, bool wrap);

/* Blocks or unblocks a cell. Blocking a taken cell clears it. On a wrapping
 * grid a coordinate outside is wrapped in; otherwise it is ignored. */
void spread_block(Spread *s, int x, int y, bool blocked);

/* True if cell (x, y) is taken. Outside the grid (when it does not wrap): false. */
bool spread_taken(const Spread *s, int x, int y);

/* The age of cell (x, y): 0 = clear, 1 = taken this step, up to
 * SPREAD_AGE_MAX for an old one. Outside the grid (no wrap): 0. */
int spread_age(const Spread *s, int x, int y);

/* Takes cell (x, y) now (a source), its age set to 1 (also when it was
 * taken already); false if it is blocked or outside. */
bool spread_take(Spread *s, int x, int y);

/* Clears cell (x, y); true if it was taken. */
bool spread_clear(Spread *s, int x, int y);

/* Clears every cell within 'radius' cells of (x, y) (a square 2 * radius + 1
 * cells across, wrapped on a wrapping grid); returns how many were taken. */
int spread_clear_area(Spread *s, int x, int y, int radius);

/* One step: each taken cell picks one of its four neighbours at random
 * and, with chance 'chance' (0..1), takes it if it is clear and not
 * blocked. Ages every taken cell by one (up to SPREAD_AGE_MAX). Returns how
 * many cells were newly taken. Every taken cell draws two numbers from
 * '*rng' whatever happens, so the draws depend only on the grid. */
int spread_step(Spread *s, Rng *rng, float chance);
