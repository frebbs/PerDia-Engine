/* =============================================================================
 * core/hash.h: repeatable "random" numbers from whole numbers (integer hashes)
 *
 * A HASH turns a few whole numbers into one that looks random: the same
 * inputs always give the same output, and inputs that differ by one give
 * outputs that have nothing to do with each other. That is what a game
 * wants for anything decided "at random" but never stored: where the
 * 50th star sits, how fast the 7th firefly blinks, which corner of a map
 * gets a tree. Ask again next frame and the answer is the same, so
 * nothing has to be kept in memory, and nothing drifts.
 *
 * Three hashes, each the one a game was built with. They give DIFFERENT
 * numbers for the same inputs, so a game keeps the one it has: changing
 * hash moves every star, tree and spark it places.
 *   hash_01         two 32-bit numbers in, 0..1 out. The engine's own
 *                   (parallax ridges, the 3D sky's stars and dust, the
 *                   example games' backdrops).
 *   hash_mix_u32    one 32-bit number in, a 32-bit number out ("lowbias32"
 *                   constants); hash_mix01 is it as 0..1 (the 2D
 *                   starfield's, render/starfield.c).
 *   hash_lattice01  a 64-bit seed, a salt and a grid point (i, j) in, 0..1
 *                   out. The height map's (core/noise.h uses it).
 *
 * All of them are 'static inline' (see core/math.h): tiny, so each file
 * that includes this header gets its own copy and no call is made.
 * Unsigned arithmetic wraps round on overflow (C defines that, unlike for
 * signed numbers), which is exactly what a hash wants.
 *
 * The 0..1 forms keep 24 bits of the hash: a float holds 24 bits of
 * precision, so every one of those values is exact and the result is
 * always below 1.
 *
 * Example (from render/backdrop_lights.c: mote i keeps the same speed,
 * start height and place every frame, with nothing stored):
 *     float speed = s->mote_speed * (0.4f + hash_01(i, 1));
 *     float y0    = hash_01(i, 2) * h;
 *     float x     = hash_01(i, 0) * (float)GAME_WIDTH;
 * ============================================================================= */
#pragma once

#include <SDL3/SDL_stdinc.h>   /* Uint32, Uint64 */

/* A number in 0 .. just under 1 for the pair (a, b). Multiply, shift and
 * mix until every input bit has touched every output bit. */
static inline float hash_01(Uint32 a, Uint32 b)
{
    Uint32 h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return (float)(h & 0xFFFFFFu) / (float)0x1000000u;   /* the low 24 bits: exact in a float */
}

/* One number in, a well-scrambled number out: 0, 1, 2... give unrelated
 * results. */
static inline Uint32 hash_mix_u32(Uint32 x)
{
    x ^= x >> 16;  x *= 0x7feb352dU;
    x ^= x >> 15;  x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

/* hash_mix_u32 as a number in 0 .. just under 1. */
static inline float hash_mix01(Uint32 x)
{
    return (float)(hash_mix_u32(x) & 0xFFFFFFu) / (float)0x1000000;
}

/* A number in 0 .. just under 1 for the grid point (i, j) of layer 'salt'
 * of the world made from 'seed'. 64-bit mixing (the "splitmix" family of
 * constants); i, j and salt may be negative: each is taken as its 32-bit
 * pattern first ((Uint32) of an int is defined for every value). */
static inline float hash_lattice01(Uint64 seed, int salt, int i, int j)
{
    Uint64 h = seed ^ 0x9E3779B97F4A7C15ull;
    h ^= (Uint64)(Uint32)salt * 0xBF58476D1CE4E5B9ull;
    h ^= (Uint64)(Uint32)i * 0x94D049BB133111EBull;
    h ^= (Uint64)(Uint32)j * 0xD6E8FEB86659FD93ull;
    h ^= h >> 31; h *= 0x7FB5D329728EA185ull;
    h ^= h >> 27; h *= 0x81DADEF4BC2DD44Dull;
    h ^= h >> 33;
    return (float)(h >> 40) / (float)(1ull << 24);   /* the top 24 bits: exact in a float */
}
