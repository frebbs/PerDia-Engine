/* =============================================================================
 * core/rng.h: a small, fast, SEEDED random number generator (PCG32)
 *
 * Why not the C library's rand()? rand() hides its state in a global
 * variable, its quality varies between systems, and we can't run two
 * independent streams. Here the state lives in a struct WE own. Seed it
 * with the same number and you get exactly the same sequence every time,
 * which is what will make replays and the "daily challenge" possible.
 *
 * The pattern: a small value type owned by the caller (usually a field of
 * the World, or a local), seeded with rng_seed before its first use. No
 * memory is allocated and nothing global is touched, so two Rngs never
 * disturb each other. Every example game's World keeps one (w->rng); the
 * engine's generators (physics/mapgen.c, physics/landgen.c) make their own
 * local one from a seed, so they never use up the World's numbers.
 *
 * Example (from sample/game/world.c; the last line from arena/game/world_enemies.c):
 *     rng_seed(&w->rng, s.seed, 1u);
 *     ...
 *     pod->home_x     = rng_float_range(&w->rng, margin, (float)GAME_WIDTH - margin);
 *     pod->sway_phase = rng_float_range(&w->rng, 0.0f, 2.0f * SDL_PI_F);
 *     PickupKind k    = (PickupKind)rng_range(&w->rng, 0, PICKUP_KIND_COUNT);
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>   /* Uint32, Uint64 */

/* The generator's whole state: 16 bytes, copied by value freely (a copy
 * then gives the same numbers as the original). Set it with rng_seed;
 * a zeroed Rng is not a valid stream. */
typedef struct Rng {
    Uint64 state;   /* changes on every call             */
    Uint64 inc;     /* selects the stream; must be odd   */
} Rng;

/* Starts 'rng' (out: written whole) at the sequence for 'seed'. 'stream'
 * picks one of many independent sequences for the same seed (a different
 * stream gives unrelated numbers). Same seed and stream: same numbers. */
void   rng_seed(Rng *rng, Uint64 seed, Uint64 stream);
/* The draws. Each takes the generator (in and out: it steps the state on)
 * and returns the next number. rng_range gives lo .. hi-1, and lo when
 * hi <= lo (drawing nothing then), for any two ints (even INT_MIN .. INT_MAX:
 * no overflow); rng_float_range gives lo .. just under hi. */
Uint32 rng_u32(Rng *rng);                          /* 0 .. 4294967295        */
int    rng_range(Rng *rng, int lo, int hi);        /* lo .. hi-1 (hi excluded) */
float  rng_float01(Rng *rng);                      /* 0.0 .. just under 1.0  */
float  rng_float_range(Rng *rng, float lo, float hi);
