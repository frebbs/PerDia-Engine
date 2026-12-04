/* =============================================================================
 * physics/landgen.h: land that is made up as the game moves through it
 *
 * A side-view world can be far longer than the Ground's window
 * (physics/ground.h). This module fills the window with generated land:
 * flat stretches, hills, plateaus to jump onto, pools of water and bridges
 * over some of them, and slides the window along as the game's focus (the
 * player, the camera) moves, generating the part that comes into it.
 *
 * The world is cut into CHUNKS of LAND_CHUNK stretches. What is in chunk
 * number n is a PURE FUNCTION of the rules and n: the generator makes its
 * random choices from a seed mixed with the chunk's number, never from
 * what came before. So walking away and coming back finds the same land,
 * two players with the same seed see the same world, and a test can ask
 * for chunk 500 without building the 499 before it.
 *
 * Every chunk starts and ends flat at the rules' base height, so any two
 * chunks join without a step. Chunk 0 (the start of the world) is flat.
 * Features are kept walkable: a plateau is no higher than plateau_height
 * and a pool no wider than gap_width, which the game sets from how high and
 * far its player can jump.
 *
 * No globals and no allocation: the rules are a small struct of the game's
 * own numbers, passed in. land_rules_default gives the arena example's
 * land to start from; a game changes the fields it tunes (usually from its
 * tuning file). The Ground is the caller's; these functions write into it
 * and keep no pointer.
 *
 * Example (from arena/game/world.c):
 *     w->land = (LandRules){
 *         .seed = w->seed, .base_y = base,
 *         .hill_height = tune.land_hill_height, .plateau_height = tune.land_plateau_height,
 *         .gap_width = tune.land_gap_width, .water_depth = tune.land_water_depth,
 *         .flat_weight = tune.land_flat_weight, .hill_weight = tune.land_hill_weight,
 *         .plateau_weight = tune.land_plateau_weight, .pool_weight = tune.land_pool_weight,
 *         .bridge_chance = tune.land_bridge_chance,
 *     };
 *     ground_init(&w->ground, tune.land_spacing, 0.0f, base, 30.0f);
 *     land_fill(&w->ground, &w->land, 0);
 *     // every tick:
 *     if (land_follow(&w->ground, &w->land, w->camera.pos.x)) world_place_objects(w);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "physics/ground.h"

/* Stretches in one chunk. The window (GROUND_POINTS - 1 = 256) holds 8. */
enum { LAND_CHUNK = 32, LAND_WINDOW_CHUNKS = (GROUND_POINTS - 1) / LAND_CHUNK };

/* What one chunk holds (land_chunk_feature: for tests and for a game that
 * wants to put something special on, say, every plateau). */
typedef enum LandFeature { LAND_FLAT, LAND_HILL, LAND_PLATEAU, LAND_POOL, LAND_BRIDGED_POOL } LandFeature;

/* The game's numbers for its land. Read only (const pointer) by every
 * function here; a copy usually lives in the World beside the Ground. */
typedef struct LandRules {
    Uint64 seed;             /* the world: the same seed is the same land */
    float  base_y;           /* the height the land returns to between features */
    float  hill_height;      /* the tallest hill (gentle sides: walked over) */
    float  plateau_height;   /* the tallest plateau (steep sides: it must be jumpable) */
    float  gap_width;        /* the widest pool (it must be jumpable) */
    float  water_depth;      /* how deep the pools are dug */
    /* How often each feature comes, as weights: 2 comes twice as often as 1.
     * All zero gives flat land everywhere. */
    float  flat_weight, hill_weight, plateau_weight, pool_weight;
    float  bridge_chance;    /* 0..1: the share of pools that have a bridge */
} LandRules;

/* The arena example's land (its data/tuning.cfg), returned by value (a
 * small struct: a copy, nothing to free): seed 1 (arena's CLASSIC world),
 * the base 110 units above the bottom of a 1080-high screen (970), hills
 * up to 110, plateaus up to 150, pools up to 200 wide and 300 deep, flat,
 * hill, plateau and pool weights 2, 3, 2, 2, and a bridge on 40% of pools.
 * Pass it with a ground of spacing 20 (arena's land_spacing). A game sets
 * its own seed and base_y, and any field it tunes:
 *     LandRules land = land_rules_default();
 *     land.seed = w->seed;
 *     land.base_y = (float)GAME_HEIGHT - tune.ground_base; */
LandRules land_rules_default(void);

/* Which chunk world x 'x' is in, for a ground with that spacing (chunk 0
 * starts at world x = 0, whatever the window's origin; floor, so a
 * negative x is in a negative chunk; 0 for a ground with no spacing). */
long land_chunk_at(const Ground *g, float x);

/* What chunk number 'chunk' holds under these rules: the same answer the
 * generator gives, without touching a Ground. Chunk 0 and below: LAND_FLAT. */
LandFeature land_chunk_feature(const LandRules *rules, long chunk);

/* Makes the window start at chunk 'first_chunk' (0 if negative) and
 * generates every chunk in it. Call once when a game starts, after
 * ground_init (it keeps the spacing ground_init set). */
void land_fill(Ground *g, const LandRules *rules, long first_chunk);

/* Keeps world x 'focus_x' near the middle of the window: slides the window
 * a chunk at a time (never left of chunk 0) and generates what came in.
 * Call every tick with the player's or the camera's x. Returns true if the
 * window moved (never for a ground with no spacing: nothing is generated
 * on one). */
bool land_follow(Ground *g, const LandRules *rules, float focus_x);
